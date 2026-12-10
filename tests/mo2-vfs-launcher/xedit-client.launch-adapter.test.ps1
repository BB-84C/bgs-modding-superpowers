param([Parameter(Mandatory = $true)][string]$ArtifactRoot)
$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1') -PathType Leaf)) { throw 'Invalid repository root' }
if (-not [IO.Path]::IsPathFullyQualified($ArtifactRoot) -or -not (Test-Path -LiteralPath $ArtifactRoot -PathType Container)) { throw 'Supply an existing owned artifact directory' }
$artifactDirectory = (Get-Item -LiteralPath $ArtifactRoot).FullName
if ($artifactDirectory -eq [IO.Path]::GetPathRoot($artifactDirectory)) { throw 'Drive roots are not test directories' }
$rootBefore = @{}
foreach ($drive in @('C:/', 'D:/')) { $rootBefore[$drive] = @([IO.Directory]::EnumerateFileSystemEntries($drive) | Sort-Object) }
$testRoot = Join-Path $artifactDirectory ('native-organizer-' + [guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $testRoot
$previousSessionBase = $env:XEDIT_CLIENT_SESSION_BASE_PATH
$previousMo2Root = $env:BGS_MO2_ROOT
$previousReadiness = $env:BGS_XEDIT_READY_TIMEOUT_SECONDS
$previousTemp = $env:TEMP
$previousTmp = $env:TMP
$checks = [Collections.Generic.List[string]]::new()
function Assert-True([bool]$Value, [string]$Message) { if (-not $Value) { throw $Message }; $checks.Add($Message) }
function Assert-SameArray($Actual, $Expected, [string]$Message) {
    Assert-True ((ConvertTo-Json -InputObject @($Actual) -Compress) -ceq (ConvertTo-Json -InputObject @($Expected) -Compress)) $Message
}
function Invoke-ProcessLaunchWithOutput([string[]]$Arguments) {
    $records = @(& { Invoke-XeditClientProcessLaunch -Arguments $Arguments } 6>&1)
    return [pscustomobject]@{ Result = [int]($records | Where-Object { $_ -is [int] } | Select-Object -Last 1); Output = (($records | Where-Object { $_ -isnot [int] } | ForEach-Object { $_.ToString() }) -join "`n") }
}
try {
    . (Join-Path $repoRoot 'tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1')
    $env:TEMP = $testRoot
    $env:TMP = $testRoot
    $env:XEDIT_CLIENT_SESSION_BASE_PATH = $null
    $env:BGS_MO2_ROOT = $testRoot
    $env:BGS_XEDIT_READY_TIMEOUT_SECONDS = '900'
    $session = New-XeditClientSessionContext -PluginLines @('*Fixture.esm')
    $targetDir = Join-Path $testRoot "native xEdit's folder"
    $null = New-Item -ItemType Directory -Path $targetDir
    $target = Join-Path $targetDir 'SF1Edit64.exe'
    # Placeholder bytes only; executable identity is mocked and nothing is run.
    Set-Content -LiteralPath $target -Value 'source-test placeholder'
    $pluginsArg = '-P:' + $session.SessionPluginsFilePath
    $nativeArgs = @('-SF1', '-automation-serve', $pluginsArg, '-D:C:\Game Files\Data\', '-IKnowWhatImDoing', '-ThisIsFine', 'quoted "value"', '-moprofile:remove')
    $expectedArgs = @($nativeArgs | Where-Object { $_ -notmatch '^-moprofile:' })
    function Get-XeditClientPwshPath { throw 'Native organizer must not resolve pwsh' }
    function Get-XeditClientMo2VfsLauncherScriptPath { throw 'Native organizer must not resolve generic launcher' }
    function Write-XeditClientMo2LaunchWrapperScript { throw 'Native organizer must not create a wrapper' }
    function Wait-XeditClientMo2ArtifactFile { throw 'Native organizer must not wait for a state file' }
    function Start-Process { throw 'Host-shell/native fallback forbidden' }
    function Get-CimInstance { return @() } # No live process enumeration in source tests.
    $script:DispatchCalls = 0
    function Invoke-Mo2ControlPlaneClientRequest {
        param($Request, $LiveRoot)
        $script:DispatchCalls++
        $script:CapturedRequest = $Request
        return $script:Reply
    }

    $request = New-XeditClientMo2LaunchRequest -Profile 'Fixture profile' -SandboxRoot $testRoot -TargetPath $target -TargetArguments $nativeArgs -TargetWorkingDirectory $targetDir -Session $session
    $transport = $request.request.payload.transport
    Assert-True ($transport.target_path -ceq $target) 'transport targets the native executable, never pwsh'
    Assert-SameArray $transport.args $expectedArgs 'native transport preserves ordered arguments with spaces, quotes and trailing backslash'
    Assert-True ($transport.cwd -ceq $targetDir -and $transport.env.Count -eq 0) 'native cwd is preserved and transport env is explicitly empty'
    Assert-True ($transport.required_backend -ceq 'organizer' -and $transport.expected_profile -ceq 'Fixture profile') 'backend and expected profile requirements are explicit'
    Assert-True ($request.runner -ceq 'NativeOrganizer' -and $request.request.payload.runner -ceq 'NativeOrganizer') 'runner metadata describes native organizer dispatch'
    Assert-True (-not $request.artifacts.Contains('state_file') -and -not $request.artifacts.Contains('wrapper_file') -and -not $request.request.payload.Contains('state')) 'native request has no wrapper or launcher-state metadata'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $session.SessionPath 'mo2-launch-wrapper.ps1')) -and -not (Test-Path -LiteralPath (Join-Path $session.SessionPath 'mo2-launch-state.json'))) 'native construction creates no wrapper or state file'
    $added = New-XeditClientMo2LaunchRequest -Profile 'Fixture profile' -SandboxRoot $testRoot -TargetPath $target -TargetArguments @('-SF1') -TargetWorkingDirectory $targetDir -Session $session
    Assert-SameArray $added.request.payload.transport.args @('-SF1', '-automation-serve', $pluginsArg) 'required native flags remain separate tokens and are added exactly once'
    $session.EnvironmentVariables = @{ FIXTURE_TOKEN = 'must-not-be-forwarded' }
    $failure = $null
    try { $null = New-XeditClientMo2LaunchRequest -Profile 'Fixture profile' -SandboxRoot $testRoot -TargetPath $target -TargetArguments @('-SF1') -TargetWorkingDirectory $targetDir -Session $session } catch { $failure = $_ }
    Assert-True ($null -ne $failure -and $script:DispatchCalls -eq 0 -and -not $failure.Exception.Message.Contains('must-not-be-forwarded')) 'nonempty environment overrides are rejected explicitly before dispatch without leaking values'
    $session.EnvironmentVariables = @{}

    $script:Reply = @{ ok = $true; result = @{ pid = [long]12345; launch_id = 'native-fixture'; artifacts = @{ backend = 'organizer'; profile = 'Fixture profile' } } }
    $result = Invoke-XeditClientMo2LaunchStart -LaunchRequest $request
    Assert-True ($result.ProcessId -eq 12345 -and $result.ProcessId -is [int] -and [object]::ReferenceEquals($result.Response, $script:Reply)) 'valid native reply returns one validated ProcessId and the original Response'
    Assert-True ($result.PSObject.Properties.Name -notcontains 'State') 'native result never fabricates State'
    $saved = Get-Content -LiteralPath $request.artifacts.response_file -Raw | ConvertFrom-Json
    Assert-True ($saved.result.pid -eq 12345 -and $saved.result.artifacts.profile -ceq 'Fixture profile') 'actual reply is retained immediately without a state artifact'
    Copy-Item -LiteralPath $request.artifacts.response_file -Destination (Join-Path $artifactDirectory 'native-response.sample.json')
    $request | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath (Join-Path $artifactDirectory 'native-request.sample.json')

    $invalid = @(
        @{ name = 'false ok'; ok = $false; pid = 12345; backend = 'organizer'; profile = 'Fixture profile' },
        @{ name = 'string ok'; ok = 'true'; pid = 12345; backend = 'organizer'; profile = 'Fixture profile' },
        @{ name = 'numeric ok'; ok = 1; pid = 12345; backend = 'organizer'; profile = 'Fixture profile' },
        @{ name = 'missing ok'; ok = $null; pid = 12345; backend = 'organizer'; profile = 'Fixture profile' },
        @{ name = 'fallback backend'; ok = $true; pid = 12345; backend = 'subprocess'; profile = 'Fixture profile' },
        @{ name = 'missing backend'; ok = $true; pid = 12345; backend = $null; profile = 'Fixture profile' },
        @{ name = 'backend case'; ok = $true; pid = 12345; backend = 'Organizer'; profile = 'Fixture profile' },
        @{ name = 'wrong profile'; ok = $true; pid = 12345; backend = 'organizer'; profile = 'Other' },
        @{ name = 'missing actual profile'; ok = $true; pid = 12345; backend = 'organizer'; profile = $null },
        @{ name = 'profile case'; ok = $true; pid = 12345; backend = 'organizer'; profile = 'fixture profile' }
    )
    foreach ($badPid in @($null, 0, -1, $true, $false, '12345', 12345.0, [decimal]12345, [long]2147483648, @(1, 2))) {
        $invalid += @{ name = 'invalid PID ' + $(if ($null -eq $badPid) { 'null' } else { $badPid.GetType().Name + ':' + [string]$badPid }); ok = $true; pid = $badPid; backend = 'organizer'; profile = 'Fixture profile' }
    }
    foreach ($item in $invalid) {
        $script:Reply = @{ ok = $item.ok; error = @{ message = 'fixture rejected' }; result = @{ pid = $item.pid; artifacts = @{ backend = $item.backend; profile = $item.profile } } }
        $failure = $null
        $callsBefore = $script:DispatchCalls
        try { $null = Invoke-XeditClientMo2LaunchStart -LaunchRequest $request } catch { $failure = $_ }
        Assert-True ($null -ne $failure -and $script:DispatchCalls -eq $callsBefore + 1) ('invalid reply rejected without retry/fallback: ' + $item.name)
    }
    # A requested profile echoed elsewhere must not replace an observed profile.
    $script:Reply = @{ ok = $true; result = @{ pid = 12345; profile = 'Fixture profile'; artifacts = @{ backend = 'organizer' } } }
    $failure = $null
    try { $null = Invoke-XeditClientMo2LaunchStart -LaunchRequest $request } catch { $failure = $_ }
    Assert-True ($null -ne $failure) 'actual profile must come specifically from result.artifacts.profile'

    # Existing process-launch consumers: mock every launch/readiness/cleanup boundary.
    function Test-XeditClientExecutablePathLooksLikeXedit { param([string]$Path) return ([IO.Path]::GetFileName($Path) -eq 'SF1Edit64.exe') }
    $callerPlugins = Join-Path $testRoot 'caller-plugins.txt'
    Set-Content -LiteralPath $callerPlugins -Value @('*Fixture.esm', '*Patch.esp')
    function Wait-XeditClientAutomationReady {
        param([string]$XeditExecutablePath, [int]$XeditPid, [string]$SessionPath, [int]$TimeoutSeconds)
        $script:Readiness = $PSBoundParameters
        if ($script:ReadinessFails) { throw 'fixture readiness failure' }
        return @{ ok = $true }
    }
    function Invoke-Mo2ControlPlaneClientRequest {
        param($Request, $LiveRoot)
        $script:CapturedRequest = $Request
        $script:CapturedLiveRoot = $LiveRoot
        return @{ ok = $true; result = @{ pid = 54321; launch_id = 'process-fixture'; artifacts = @{ backend = 'organizer'; profile = 'Fixture profile' } } }
    }
    # The MCP binds the session to the launched process identity, so the client now
    # requires a resolvable observation row for the PID the organizer reported.
    function Get-XeditClientProcessById {
        param($ProcessId)
        return [pscustomobject]@{ ProcessId = [int]$ProcessId; ExecutablePath = $target; CreationDate = [datetime]::UtcNow }
    }
    # Launch pins the original process handle and reports its identity from the pin.
    $script:HeldProcess = [Diagnostics.Process]::GetCurrentProcess()
    function Get-XeditClientOwnedFullPath { param([string]$Path) return $Path }
    function Open-XeditClientOwnedProcess {
        param([int]$ProcessId, [string]$Image, [string]$CreatedTicks)
        return [pscustomobject]@{
            Process = $script:HeldProcess
            CreatedTicks = $(if ($CreatedTicks) { $CreatedTicks } else { [datetime]::UtcNow.Ticks.ToString([Globalization.CultureInfo]::InvariantCulture) })
        }
    }
    $launchArgs = @('--launcher-path', $target, '--game-mode', 'Starfield', '--plugins-file', $callerPlugins, '--mo-profile', 'Fixture profile', '--data-path', 'C:/Game Files/Data', '--i-know-what-im-doing', '1')
    $invocation = Invoke-ProcessLaunchWithOutput $launchArgs
    Assert-True ($invocation.Result -eq 0 -and $script:Readiness.XeditPid -eq 54321 -and $script:Readiness.TimeoutSeconds -eq 900) 'consumer uses the validated native PID and unchanged configured 900-second readiness'
    Assert-True ($script:CapturedRequest.payload.transport.target_path -ceq $target -and $script:CapturedLiveRoot -ceq (Join-Path $testRoot 'plugins/Mo2AgentControl/bootstrap/runtime')) 'process path uses the existing broker endpoint and native target'
    $expectedProcessArgs = @('-SF1', '-automation-serve', ('-P:' + $script:Readiness.SessionPath + '\plugins.txt'), '-D:C:\Game Files\Data\', '-IKnowWhatImDoing', '-ItJustWorksTM', '-ThisIsFine', '-GiveMeTheRedPill')
    Assert-SameArray $script:CapturedRequest.payload.transport.args $expectedProcessArgs 'process path preserves mode, P/D, consent and RedPill arguments without joining'
    Assert-True ($invocation.Output.Contains('xedit-pid: 54321') -and $invocation.Output.Contains('mo2-launch-runner: NativeOrganizer') -and -not $invocation.Output.Contains('mo2-launch-state-file:')) 'output reports native PID/runner without a fake launcher state path'
    $identityLines = @($invocation.Output -split "`r?`n" | Where-Object { $_ -like 'xedit-executable-path:*' -or $_ -like 'xedit-created-utc-ticks:*' })
    Assert-True ($identityLines.Count -eq 2 -and ($identityLines -join ' ') -match 'xedit-created-utc-ticks: \d{18}') 'process launch reports the pinned image and 18-digit creation ticks the MCP binds to'
    Assert-True (-not (Test-Path -LiteralPath (Join-Path $script:Readiness.SessionPath 'mo2-launch-wrapper.ps1'))) 'process launch never creates the old VFS PowerShell wrapper'
    $originalRequestWriter = (Get-Command Write-XeditClientMo2LaunchRequestArtifact).ScriptBlock
    $originalStderr = [Console]::Error
    $warningSink = [IO.StringWriter]::new()
    function Write-XeditClientMo2LaunchRequestArtifact { param($LaunchRequest) throw 'fixture write failure' }
    try {
        [Console]::SetError($warningSink)
        $invocation = Invoke-ProcessLaunchWithOutput $launchArgs
    }
    finally {
        [Console]::SetError($originalStderr)
        Set-Item -LiteralPath Function:Write-XeditClientMo2LaunchRequestArtifact -Value $originalRequestWriter
    }
    Assert-True ($invocation.Result -eq 0 -and $script:Readiness.XeditPid -eq 54321 -and $warningSink.ToString() -ceq ('{"component":"xedit-client","event":"mo2-launch-request-artifact-write-failed"}' + [Environment]::NewLine) -and -not $invocation.Output.Contains('artifact-write-failed')) 'request artifact failure does not block native launch or contaminate stdout'
    $warningSink.Dispose()
    $script:ReadinessFails = $true
    $script:Stopped = @()
    function Get-XeditClientValidatedLiveProcess { param([string]$ProcessId) return [pscustomobject]@{ ProcessId = [int]$ProcessId } }
    function Stop-Process { param([int]$Id, [switch]$Force, $ErrorAction) $script:Stopped += $Id }
    $invocation = Invoke-ProcessLaunchWithOutput $launchArgs
    $failureIdentity = @($invocation.Output -split "`r?`n" | Where-Object { $_ -like 'xedit-executable-path:*' -or $_ -like 'xedit-created-utc-ticks:*' })
    Assert-True ($invocation.Result -eq 1 -and $invocation.Output.Contains('fixture readiness failure') -and $script:Stopped.Count -eq 0) 'a startup failure reports the held identity and never kills a PID-only process'
    Assert-True ($failureIdentity.Count -eq 2 -and ($failureIdentity -join ' ') -match 'xedit-created-utc-ticks: \d{18}') 'a startup failure still reports the pinned identity so the MCP can retain it'
    $script:ReadinessFails = $false

    # Legacy non-MO2 helper parsing remains supported but entirely mocked here.
    $helper = Join-Path $targetDir 'helper.exe'
    Set-Content -LiteralPath $helper -Value 'fixture only'
    $wrapper = Join-Path $targetDir 'runSF.cmd'
    Set-Content -LiteralPath $wrapper -Value @('@echo off', 'helper.exe SF1Edit64.exe')
    $normalized = Get-XeditClientNormalizedLauncherCommand -LauncherPath $wrapper -GameModeArgument '-SF1'
    Assert-SameArray $normalized.NativeArgumentList @('-SF1') 'legacy helper normalization excludes the positional native executable from native args'
    Assert-SameArray $normalized.ArgumentList @('SF1Edit64.exe', '-SF1') 'non-MO2 helper launch retains its positional executable'
    function Start-XeditClientLauncherProcess {
        param([string]$LauncherPath, [string[]]$ArgumentList, [string]$WorkingDirectory, [hashtable]$EnvironmentVariables)
        $script:Direct = $PSBoundParameters
        return [pscustomobject]@{ Id = 100 }
    }
    function Get-XeditClientLaunchedProcessId { param($WrapperProcess, $LauncherPath, $StartedAt, $KnownProcessIds) return 24680 }
    $invocation = Invoke-ProcessLaunchWithOutput @('--launcher-path', $wrapper, '--game-mode', 'Starfield', '--plugins-file', $callerPlugins, '--no-starfield-redpill', '1')
    Assert-True ($invocation.Result -eq 0 -and $script:Direct.LauncherPath -ceq $helper -and $script:Readiness.XeditPid -eq 24680) 'non-MO2 route retains helper selection and discovered PID readiness'
    Assert-True ($script:Direct.ArgumentList -notcontains '-ThisIsFine') 'explicit RedPill opt-out remains unchanged'
    @{ count = $checks.Count; checks = @($checks); target_processes_started = 0 } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $artifactDirectory 'adapter-result.json')
    Write-Host "PASS: $($checks.Count) native-organizer source/mock checks; no target processes"
}
finally {
    $env:XEDIT_CLIENT_SESSION_BASE_PATH = $previousSessionBase
    $env:BGS_MO2_ROOT = $previousMo2Root
    $env:BGS_XEDIT_READY_TIMEOUT_SECONDS = $previousReadiness
    $env:TEMP = $previousTemp
    $env:TMP = $previousTmp
    if (Test-Path -LiteralPath $testRoot) { Remove-Item -LiteralPath $testRoot -Recurse -Force }
    foreach ($drive in @('C:/', 'D:/')) {
        if (Compare-Object $rootBefore[$drive] @([IO.Directory]::EnumerateFileSystemEntries($drive) | Sort-Object)) { throw "Drive root changed: $drive" }
    }
}
