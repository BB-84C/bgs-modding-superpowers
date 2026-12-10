param(
    [Parameter(Mandatory = $true)][string]$ArtifactRoot,
    [ValidateSet('All', 'Response', 'Wrapper', 'ResponseWriteReject', 'ResponseWriteSuccess')][string]$Case = 'All'
)
$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1') -PathType Leaf)) { throw 'Invalid repository root' }
if (-not [IO.Path]::IsPathFullyQualified($ArtifactRoot) -or -not (Test-Path -LiteralPath $ArtifactRoot -PathType Container)) { throw 'Supply an existing owned artifact directory' }
$artifactDirectory = (Get-Item -LiteralPath $ArtifactRoot).FullName
if ($artifactDirectory -eq [IO.Path]::GetPathRoot($artifactDirectory)) { throw 'Drive roots are not test directories' }
$rootBefore = @{}
foreach ($drive in @('C:/', 'D:/')) { $rootBefore[$drive] = @([IO.Directory]::EnumerateFileSystemEntries($drive) | Sort-Object) }
$testRoot = Join-Path $artifactDirectory ('launch-diagnostics-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $testRoot
$checks = [Collections.Generic.List[string]]::new()

function Assert-True([bool]$Value, [string]$Message) {
    if (-not $Value) { throw $Message }
    $checks.Add($Message)
}
function New-FixtureSession([string]$Name) {
    $path = Join-Path $testRoot $Name
    $null = New-Item -ItemType Directory -Path $path
    return [pscustomobject]@{ SessionPath = $path; SessionId = "fixture-$Name"; SessionPluginsFilePath = (Join-Path $path 'plugins.txt'); EnvironmentVariables = @{} }
}
function Invoke-MockWrapper([string]$Path) {
    # Separate in-process PowerShell scope: exit cannot end this test runner.
    # The generated wrapper invokes ONLY the fixture .ps1, never MO2/native code.
    $ps = [powershell]::Create()
    try {
        $null = $ps.AddCommand($Path)
        $output = @($ps.Invoke())
        Assert-True ($ps.Streams.Error.Count -eq 0) 'wrapper contains fixture exceptions without an unhandled error stream'
        return $output
    }
    finally { $ps.Dispose() }
}

try {
    . (Join-Path $repoRoot 'tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1')
    # Fail closed if a tested path accidentally escapes the transport mock.
    function Start-Process { throw 'Native process launch forbidden in source tests' }
    function Invoke-Mo2ControlPlaneClientRequest { param($Request, $LiveRoot) return $script:FixtureResponse }
    function Wait-XeditClientMo2ArtifactFile {
        param([string]$Path)
        $script:WaitCalls++
        throw 'Native organizer must not wait for launcher state'
    }
    if ($Case -in @('All', 'Response')) {
        $session = New-FixtureSession 'response'
        $request = New-XeditClientMo2LaunchRequest -Profile 'Fixture' -SandboxRoot $testRoot -TargetPath (Join-Path $session.SessionPath 'not-launched.exe') -TargetArguments @('-SF1') -TargetWorkingDirectory $session.SessionPath -Session $session
        $script:ResponsePath = $request.artifacts.response_file
        $script:FixtureResponse = @{ ok = $true; request_id = 'correlated-ok'; result = @{ pid = 123; launch_id = 'fixture-launch'; artifacts = @{ backend = 'organizer'; profile = 'Fixture' } } }
        $script:WaitCalls = 0
        $failure = $null
        try { $result = Invoke-XeditClientMo2LaunchStart -LaunchRequest $request } catch { $failure = $_ }
        Assert-True (Test-Path -LiteralPath $script:ResponsePath -PathType Leaf) 'native success reply is retained without launcher state'
        Assert-True ($null -eq $failure -and $result.ProcessId -eq 123) 'native success returns its validated PID without waiting'
        Assert-True ($script:WaitCalls -eq 0 -and -not (Test-Path -LiteralPath (Join-Path $session.SessionPath 'mo2-launch-state.json'))) 'native launch neither waits for nor creates launcher state'
        Copy-Item -LiteralPath $script:ResponsePath -Destination (Join-Path $artifactDirectory 'native-success-response.sample.json')

        $script:FixtureResponse = @{ ok = $false; request_id = 'correlated-negative'; error = @{ message = 'fixture rejected' } }
        $script:WaitCalls = 0
        try { $null = Invoke-XeditClientMo2LaunchStart -LaunchRequest $request; throw 'Expected rejection' } catch { $failure = $_ }
        $saved = Get-Content -LiteralPath $script:ResponsePath -Raw | ConvertFrom-Json
        Assert-True (-not $saved.ok -and $saved.request_id -eq 'correlated-negative') 'negative transport reply is retained before rejection'
        Assert-True ($script:WaitCalls -eq 0 -and $failure.Exception.Message -like '*fixture rejected*') 'negative reply does not wait or change rejection behavior'
        Copy-Item -LiteralPath $script:ResponsePath -Destination (Join-Path $artifactDirectory 'negative-response.sample.json')

        $script:FixtureResponse = @{ ok = $true; request_id = 'correlated-success'; result = @{ pid = 123; artifacts = @{ backend = 'organizer'; profile = 'Fixture' } } }
        $result = Invoke-XeditClientMo2LaunchStart -LaunchRequest $request
        Assert-True ($result.ProcessId -eq 123 -and [object]::ReferenceEquals($result.Response, $script:FixtureResponse)) 'success returns validated ProcessId and original response identity'
        Assert-True ($result.PSObject.Properties.Name -notcontains 'State') 'native diagnostics do not introduce a synthetic State'
    }

    foreach ($writeFailureCase in @('ResponseWriteReject', 'ResponseWriteSuccess')) {
        if ($Case -notin @('All', $writeFailureCase)) { continue }
        $session = New-FixtureSession $writeFailureCase
        $request = New-XeditClientMo2LaunchRequest -Profile 'Fixture' -SandboxRoot $testRoot -TargetPath (Join-Path $session.SessionPath 'not-launched.exe') -TargetArguments @('-SF1') -TargetWorkingDirectory $session.SessionPath -Session $session
        $originalWriter = (Get-Command Write-XeditClientMo2LaunchResponseArtifact).ScriptBlock
        $originalWait = (Get-Command Wait-XeditClientMo2ArtifactFile).ScriptBlock
        $originalStderr = [Console]::Error
        $warningSink = [IO.StringWriter]::new()
        $script:WriteCalls = 0
        $script:WaitCalls = 0
        $isRejection = $writeFailureCase -eq 'ResponseWriteReject'
        $script:FixtureResponse = @{ ok = -not $isRejection; error = @{ message = 'fixture original rejection' }; result = @{ pid = 123; artifacts = @{ backend = 'organizer'; profile = 'Fixture' } } }
        function Write-XeditClientMo2LaunchResponseArtifact {
            param($LaunchRequest, $LaunchResponse)
            $script:WriteCalls++
            throw [InvalidOperationException]::new('fixture sensitive write payload')
        }
        function Wait-XeditClientMo2ArtifactFile {
            param([string]$Path)
            $script:WaitCalls++
            throw 'Native organizer must not wait for launcher state'
        }
        $failure = $null
        $output = @()
        try {
            [Console]::SetError($warningSink)
            try { $output = @(Invoke-XeditClientMo2LaunchStart -LaunchRequest $request) } catch { $failure = $_ }
        }
        finally {
            [Console]::SetError($originalStderr)
            Set-Item -LiteralPath Function:Write-XeditClientMo2LaunchResponseArtifact -Value $originalWriter
            Set-Item -LiteralPath Function:Wait-XeditClientMo2ArtifactFile -Value $originalWait
        }
        $warningText = $warningSink.ToString()
        $warningSink.Dispose()
        $originalOutcome = if ($isRejection) { $null -ne $failure -and $failure.Exception.Message -ceq 'MO2 control-plane launch.start failed: fixture original rejection' -and $output.Count -eq 0 } else { $null -eq $failure -and $output.Count -eq 1 -and $output[0].ProcessId -eq 123 }
        $expectedWarning = '{"component":"xedit-client","event":"mo2-launch-response-artifact-write-failed"}'
        Assert-True ($originalOutcome -and $script:WaitCalls -eq 0 -and $script:WriteCalls -eq 1 -and $warningText -ceq ($expectedWarning + [Environment]::NewLine)) "${writeFailureCase}: writer failure preserves native rejection/success, one fixed stderr warning, no diagnostic stdout, no wait or retry"
        @{ case = $writeFailureCase; original_outcome_preserved = $originalOutcome; wait_calls = $script:WaitCalls; write_calls = $script:WriteCalls; result_count = $output.Count; stderr = $warningText } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $artifactDirectory "$writeFailureCase.sample.json")
    }

    if ($Case -in @('All', 'Wrapper')) {
        $session = New-FixtureSession "wrapper's space"
        $fixture = Join-Path $session.SessionPath 'fixture-launcher.ps1'
        $secret = 'DO-NOT-LOG-fixture-credential-734982'
        $arguments = @('--target-path', 'fixture only', '--target-arg', "space and ' quote", '--env', "FIXTURE_TOKEN=$secret")
        @'
@($args) | ConvertTo-Json -AsArray | Set-Content -LiteralPath (Join-Path $PSScriptRoot 'args.json')
exit 0
'@ | Set-Content -LiteralPath $fixture
        $wrapper = Write-XeditClientMo2LaunchWrapperScript -LauncherScriptPath $fixture -LauncherArguments $arguments -Session $session
        $diagnosticPath = Join-Path $session.SessionPath 'mo2-launch-diagnostics.jsonl'
        $output = @(Invoke-MockWrapper $wrapper)
        Assert-True (Test-Path -LiteralPath $diagnosticPath -PathType Leaf) 'wrapper records entry before calling fixture'
        $events = @(Get-Content -LiteralPath $diagnosticPath | ForEach-Object { $_ | ConvertFrom-Json })
        Assert-True ($events[0].phase -eq 'wrapper-enter' -and $events[0].session_id -eq $session.SessionId -and $events[0].pid -eq $PID -and $events[0].powershell_version) 'entry identifies session, PID and PowerShell version'
        $actualArgs = @(Get-Content -LiteralPath (Join-Path $session.SessionPath 'args.json') -Raw | ConvertFrom-Json)
        Assert-True (($actualArgs | ConvertTo-Json -Compress) -ceq ($arguments | ConvertTo-Json -Compress)) 'wrapper forwards identical ordered arguments including quotes and env values'
        Assert-True ($events[-1].phase -eq 'wrapper-return' -and $events[-1].exit_code -eq 0) 'success records launcher return code without changing it'
        Assert-True ($output.Count -eq 0) 'diagnostics do not write to stdout'

        $earlyImport = Join-Path $session.SessionPath 'fixture-early-import.ps1'
        "throw [System.InvalidOperationException]::new('$secret')" | Set-Content -LiteralPath $earlyImport
        # Use a literal source string, not expansion of the test runner's path.
        '. (Join-Path $PSScriptRoot ''fixture-early-import.ps1'')' | Set-Content -LiteralPath $fixture
        $null = Invoke-MockWrapper $wrapper
        $events = @(Get-Content -LiteralPath $diagnosticPath | ForEach-Object { $_ | ConvertFrom-Json })
        $errorEvent = $events[-1]
        Assert-True ($errorEvent.phase -eq 'wrapper-error' -and $errorEvent.exception_type -eq 'System.InvalidOperationException') 'early imported exception is recorded with its type'
        Assert-True ($errorEvent.script_path -eq $earlyImport -and $errorEvent.script_line -eq 1) 'early imported exception records script path and line, not source text'
        Assert-True ($errorEvent.fully_qualified_error_id_omitted -and $null -eq $errorEvent.fully_qualified_error_id) 'message-shaped error IDs are omitted rather than leaking credentials'

        'Get-Item -LiteralPath (Join-Path $PSScriptRoot ''missing-fixture'') -ErrorAction Stop' | Set-Content -LiteralPath $fixture
        $null = Invoke-MockWrapper $wrapper
        $events = @(Get-Content -LiteralPath $diagnosticPath | ForEach-Object { $_ | ConvertFrom-Json })
        Assert-True ($events[-1].fully_qualified_error_id -eq 'PathNotFound,Microsoft.PowerShell.Commands.GetItemCommand') 'structured PowerShell command error ID remains available'

        # An arbitrary throw string may look exactly like a command FQID.
        "throw 'sensitiveValue,Microsoft.PowerShell.Commands.GetItemCommand'" | Set-Content -LiteralPath $fixture
        $null = Invoke-MockWrapper $wrapper
        $events = @(Get-Content -LiteralPath $diagnosticPath | ForEach-Object { $_ | ConvertFrom-Json })
        Assert-True ($events[-1].fully_qualified_error_id_omitted) 'a forged command-shaped throw ID is not treated as command metadata'
        $text = Get-Content -LiteralPath $diagnosticPath -Raw
        Assert-True (-not $text.Contains($secret) -and -not $text.Contains('sensitiveValue') -and -not $text.Contains('FIXTURE_TOKEN') -and -not $text.Contains('--env')) 'diagnostics exclude credential values, environment names and argument dumps'
        $allowed = @('phase', 'session_id', 'pid', 'powershell_version', 'timestamp_utc', 'exit_code', 'exception_type', 'fully_qualified_error_id', 'fully_qualified_error_id_omitted', 'script_path', 'script_line')
        Assert-True (@($events | ForEach-Object { $_.PSObject.Properties.Name } | Where-Object { $_ -notin $allowed }).Count -eq 0) 'diagnostic schema contains no raw error, source, parameters or environment fields'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $session.SessionPath 'mo2-launch-state.json'))) 'wrapper does not fabricate launcher state for early failures'

        $otherSession = New-FixtureSession 'relocated'
        $relocated = Join-Path $otherSession.SessionPath 'mo2-launch-wrapper.ps1'
        Copy-Item -LiteralPath $wrapper -Destination $relocated
        $before = [IO.File]::ReadAllText($diagnosticPath)
        $null = Invoke-MockWrapper $relocated
        Assert-True ([IO.File]::ReadAllText($diagnosticPath) -ceq $before) 'relocated wrapper cannot write diagnostics back to another session'
        Assert-True (-not (Test-Path -LiteralPath (Join-Path $otherSession.SessionPath 'mo2-launch-diagnostics.jsonl'))) 'relocated wrapper does not create a diagnostic destination'

        $blockedSession = New-FixtureSession 'blocked-log'
        $blockedFixture = Join-Path $blockedSession.SessionPath 'fixture.ps1'
        'exit 23' | Set-Content -LiteralPath $blockedFixture
        $blockedWrapper = Write-XeditClientMo2LaunchWrapperScript -LauncherScriptPath $blockedFixture -LauncherArguments @() -Session $blockedSession
        $null = New-Item -ItemType Directory -Path (Join-Path $blockedSession.SessionPath 'mo2-launch-diagnostics.jsonl')
        $output = @(Invoke-MockWrapper $blockedWrapper)
        Assert-True ($output.Count -eq 0) 'diagnostic I/O failure is silent and does not throw over launcher return'

        'exit 23' | Set-Content -LiteralPath $fixture
        $null = Invoke-MockWrapper $wrapper
        $events = @(Get-Content -LiteralPath $diagnosticPath | ForEach-Object { $_ | ConvertFrom-Json })
        Assert-True ($events[-1].phase -eq 'wrapper-return' -and $events[-1].exit_code -eq 23) 'nonzero launcher return is preserved, not converted to an exception or success'
        Copy-Item -LiteralPath $diagnosticPath -Destination (Join-Path $artifactDirectory 'wrapper-events.sample.jsonl')

        $missingSession = [pscustomobject]@{ SessionPath = (Join-Path $testRoot 'not-created'); SessionId = 'invalid' }
        $failure = $null
        try { $null = Write-XeditClientMo2LaunchWrapperScript -LauncherScriptPath $fixture -LauncherArguments $arguments -Session $missingSession } catch { $failure = $_ }
        Assert-True ($null -ne $failure -and -not (Test-Path -LiteralPath $missingSession.SessionPath)) 'wrapper refuses an absent session without creating a new root'
        $rootSession = [pscustomobject]@{ SessionPath = [IO.Path]::GetPathRoot($testRoot); SessionId = 'invalid-root' }
        $failure = $null
        try { $null = Write-XeditClientMo2LaunchWrapperScript -LauncherScriptPath $fixture -LauncherArguments $arguments -Session $rootSession } catch { $failure = $_ }
        Assert-True ($null -ne $failure -and $failure.Exception.Message -like '*drive root*') 'wrapper refuses a drive-root session before any write'
    }
    @{ case = $Case; checks = @($checks); count = $checks.Count; target_processes_started = 0 } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $artifactDirectory "result-$Case.json")
    Write-Host "PASS: $($checks.Count) source/mock checks ($Case); no native launch"
}
finally {
    if (Test-Path -LiteralPath $testRoot) { Remove-Item -LiteralPath $testRoot -Recurse -Force }
    foreach ($drive in @('C:/', 'D:/')) {
        $after = @([IO.Directory]::EnumerateFileSystemEntries($drive) | Sort-Object)
        if (Compare-Object $rootBefore[$drive] $after) { throw "Drive root entries changed: $drive" }
    }
}
