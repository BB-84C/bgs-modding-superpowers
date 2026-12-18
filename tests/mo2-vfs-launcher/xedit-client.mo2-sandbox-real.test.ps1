param(
    [switch]$AllowLiveSandbox,
    [switch]$RestartMo2,
    [int]$TimeoutSeconds = 30,
    [int]$PollIntervalMilliseconds = 500
)

$ErrorActionPreference = "Stop"

Set-StrictMode -Version Latest

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$liveMo2Root = $env:BGS_MO2_LIVE_SANDBOX_ROOT
$profileName = "Default"
$mo2ExecutablePath = Join-Path $liveMo2Root "ModOrganizer.exe"
$modOrganizerIniPath = Join-Path $liveMo2Root "ModOrganizer.ini"
$runtimeRoot = Join-Path $liveMo2Root "plugins\Mo2AgentControl\bootstrap\runtime"
$cliPath = Join-Path $repoRoot "tools/mo2-vfs-launcher/xedit-client.ps1"
$realXeditLauncherPath = Join-Path $liveMo2Root "Stock Game\Fallout 4\Tools\OpenCodeXEdit\xEdit.exe"
$runtimeFilePaths = @(
    (Join-Path $runtimeRoot "status.json"),
    (Join-Path $runtimeRoot "capabilities.json"),
    (Join-Path $runtimeRoot "endpoint.json")
)

. (Join-Path $repoRoot "tools/mo2-control-plane/broker/lib/common.ps1")
. (Join-Path $repoRoot "tools/mo2-control-plane/broker/lib/protocol.ps1")
. (Join-Path $repoRoot "tools/mo2-control-plane/broker/lib/session.ps1")
. (Join-Path $repoRoot "tools/mo2-control-plane/broker/lib/launch.ps1")
. (Join-Path $repoRoot "tools/mo2-control-plane/broker/lib/ipc-client.ps1")
. (Join-Path $repoRoot "tools/mo2-control-plane/broker/lib/live-bootstrap.ps1")
. (Join-Path $repoRoot "tools/mo2-control-plane/broker/lib/client.ps1")
. (Join-Path $repoRoot "tests/mo2-control-plane/live-sandbox.ps1")

function Assert-Equal {
    param($Actual, $Expected, [string]$Message)
    if ($Actual -ne $Expected) { throw "$Message`nExpected: $Expected`nActual: $Actual" }
}

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (-not $Condition) { throw $Message }
}

function Get-RequiredOutputValue {
    param([string]$Output, [string]$FieldName)

    if ($Output -notmatch ("(?m)^" + [regex]::Escape($FieldName) + ":\s*(.+)$")) {
        throw "Missing output field: $FieldName`nActual output:`n$Output"
    }

    return $Matches[1].Trim()
}

function Assert-NativeOrganizerLaunchEvidence {
    param([string]$Output, [string]$ExpectedTargetPath, [string]$ExpectedProfile, [string]$ExpectedModeArgument)

    # Read only fields actually emitted by xedit-client. Actual profile is a
    # response property, not a CLI tag and not an echo of the requested profile.
    $requestFilePath = Get-RequiredOutputValue -Output $Output -FieldName 'mo2-launch-request-file'
    $responseFilePath = Get-RequiredOutputValue -Output $Output -FieldName 'mo2-launch-response-file'
    $launchId = Get-RequiredOutputValue -Output $Output -FieldName 'mo2-launch-id'
    $pidText = Get-RequiredOutputValue -Output $Output -FieldName 'xedit-pid'
    $sessionPath = Get-RequiredOutputValue -Output $Output -FieldName 'session-path'
    $pluginsPath = Get-RequiredOutputValue -Output $Output -FieldName 'session-plugins-file'
    Assert-True -Condition ((Get-RequiredOutputValue -Output $Output -FieldName 'mo2-launch-runner') -ceq 'NativeOrganizer') -Message 'xEdit launch should report the native organizer runner'
    Assert-True -Condition ((Get-RequiredOutputValue -Output $Output -FieldName 'mo2-launch-backend') -ceq 'organizer') -Message 'xEdit launch should report the actual organizer backend'
    Assert-True -Condition ($Output -notmatch '(?m)^mo2-launch-state-file:') -Message 'Native organizer launch must not advertise a wrapper-state artifact'
    foreach ($path in @($requestFilePath, $responseFilePath)) {
        Assert-True -Condition (Test-Path -LiteralPath $path -PathType Leaf) -Message 'Native launch should retain its request and response artifacts'
    }
    foreach ($name in @('mo2-launch-wrapper.ps1', 'mo2-launch-state.json')) {
        Assert-True -Condition (-not (Test-Path -LiteralPath (Join-Path $sessionPath $name))) -Message 'Wrapper and wrapper-state files are not applicable to native organizer launch'
    }

    $request = Get-Content -LiteralPath $requestFilePath -Raw | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    $response = Get-Content -LiteralPath $responseFilePath -Raw | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    $payload = $request.request.payload
    $transport = $payload.transport
    $expectedCwd = Split-Path -Path $ExpectedTargetPath -Parent
    Assert-True -Condition ([IO.Path]::GetExtension($ExpectedTargetPath) -ceq '.exe' -and $transport.target_path -ceq $ExpectedTargetPath -and $payload.target.path -ceq $ExpectedTargetPath) -Message 'MO2 transport must target the expected native xEdit, not a PowerShell wrapper'
    Assert-True -Condition ($transport.cwd -ceq $expectedCwd -and $payload.target.cwd -ceq $expectedCwd) -Message 'Native launch must preserve the target working directory'
    Assert-True -Condition ($transport.env -is [Collections.IDictionary] -and $transport.env.Count -eq 0 -and $payload.target.env -is [Collections.IDictionary] -and $payload.target.env.Count -eq 0) -Message 'Native organizer transport must declare empty environment overrides'
    Assert-True -Condition ($transport.required_backend -ceq 'organizer' -and $transport.expected_profile -ceq $ExpectedProfile -and $payload.profile -ceq $ExpectedProfile) -Message 'Native request must require organizer and the requested dedicated profile'
    Assert-True -Condition ($payload.runner -ceq 'NativeOrganizer' -and -not $payload.ContainsKey('state') -and -not $request.artifacts.ContainsKey('state_file') -and -not $request.artifacts.ContainsKey('wrapper_file')) -Message 'Native request must not contain legacy wrapper-state metadata'
    # Preserve the original harness mode and session-plugin binding as separate
    # arguments; do not accept additional tokens, joining or alternate -P paths.
    $expectedArgs = @($ExpectedModeArgument, '-automation-serve', ('-P:' + $pluginsPath))
    foreach ($arguments in @($transport.args, $payload.target.args)) {
        Assert-True -Condition ($arguments -is [Array] -and $arguments.Count -eq $expectedArgs.Count) -Message 'Native launch arguments must retain the exact original array shape'
        for ($index = 0; $index -lt $expectedArgs.Count; $index++) {
            Assert-True -Condition ($arguments[$index] -is [string] -and $arguments[$index] -ceq $expectedArgs[$index]) -Message 'Native launch arguments must preserve mode, automation flag and session plugins binding'
        }
    }
    $parsedPid = 0
    Assert-True -Condition ([int]::TryParse($pidText, [ref]$parsedPid) -and $parsedPid -gt 0) -Message 'CLI must report a positive native xEdit PID'
    Assert-True -Condition ($response.ok -is [bool] -and $response.ok) -Message 'Native response must preserve boolean ok=true'
    Assert-True -Condition ($response.result.launch_id -is [string] -and $response.result.launch_id -ceq $launchId) -Message 'Native response launch id must match the actual CLI tag'
    Assert-True -Condition ($response.result.artifacts.backend -is [string] -and $response.result.artifacts.backend -ceq 'organizer') -Message 'Native response must preserve actual organizer backend evidence'
    Assert-True -Condition ($response.result.artifacts.profile -is [string] -and $response.result.artifacts.profile -ceq $ExpectedProfile) -Message 'Native response must confirm the actual profile at result.artifacts.profile'
    $responsePid = $response.result.pid
    Assert-True -Condition (($responsePid -is [int] -or $responsePid -is [long]) -and $responsePid -gt 0 -and $responsePid -le [int]::MaxValue -and $responsePid -eq $parsedPid) -Message 'Native response must contain the same integer PID as the CLI, not a string or boolean'
    return [pscustomobject]@{
        LaunchId = $launchId
        ProcessId = $parsedPid
        Backend = $response.result.artifacts.backend
        ActualProfile = $response.result.artifacts.profile
        # This is harness evidence, not an invented xedit-client output tag.
        WrapperState = 'not_applicable_native_organizer'
    }
}

function Invoke-Cli {
    param([string[]]$Arguments)

    $records = @(& pwsh -NoProfile -File $cliPath @Arguments 2>&1)
    $output = ($records | ForEach-Object { $_.ToString() }) -join [Environment]::NewLine

    return [pscustomobject]@{ ExitCode = $LASTEXITCODE; Output = $output }
}

function Test-RuntimeFilesPresent {
    foreach ($path in $runtimeFilePaths) {
        if (-not (Test-Path $path -PathType Leaf)) { return $false }
    }
    return $true
}

function Wait-ForRuntimeFiles {
    param($FreshnessThreshold = $null)

    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        if (Test-RuntimeFilesPresent) {
            $isFresh = $true
            if ($null -ne $FreshnessThreshold) {
                foreach ($path in $runtimeFilePaths) {
                    if ((Get-Item $path).LastWriteTimeUtc -lt $FreshnessThreshold) {
                        $isFresh = $false
                        break
                    }
                }
            }
            if ($isFresh) { return }
        }

        Start-Sleep -Milliseconds $PollIntervalMilliseconds
    }

    if (-not (Test-RuntimeFilesPresent)) { throw "Expected live bootstrap runtime files under $runtimeRoot" }
    throw "Expected live bootstrap runtime files under $runtimeRoot to be freshly recreated after restart"
}

if (-not $AllowLiveSandbox) {
    throw "This test touches a real harness. Set BGS_MO2_LIVE_SANDBOX_ROOT to your sandbox and pass -AllowLiveSandbox."
}
if (!$liveMo2Root -or ![IO.Path]::IsPathFullyQualified($liveMo2Root)) {
    throw "Set BGS_MO2_LIVE_SANDBOX_ROOT to an absolute sandbox path."
}

foreach ($requiredPath in @($liveMo2Root, $mo2ExecutablePath, $modOrganizerIniPath, $cliPath, $realXeditLauncherPath)) {
    if (-not (Test-Path $requiredPath)) { throw "Missing required path: $requiredPath" }
}

$modOrganizerIni = Get-Content -Path $modOrganizerIniPath -Raw
if ($modOrganizerIni -notmatch [regex]::Escape("selected_profile=@ByteArray($profileName)")) {
    throw "The project-local MO2 sandbox must be configured to use profile $profileName before this real probe runs."
}

$sandboxHarnessMutex = Enter-SandboxHarnessLock -Path $mo2ExecutablePath -TimeoutSeconds $TimeoutSeconds
$tempRoot = Join-Path $env:TEMP ("xedit-client-mo2-sandbox-real-" + [guid]::NewGuid().ToString("N"))
$previousSessionBasePath = $env:XEDIT_CLIENT_SESSION_BASE_PATH
$xeditLaunchId = $null
$xeditPid = $null

try {
    $env:XEDIT_CLIENT_SESSION_BASE_PATH = Join-Path $tempRoot 'xedit-client-sessions'
    $freshnessThreshold = $null
    if ($RestartMo2) {
        $freshnessThreshold = [DateTime]::UtcNow
        Stop-SandboxMo2FromPath -Path $mo2ExecutablePath -TimeoutSeconds $TimeoutSeconds -PollIntervalMilliseconds $PollIntervalMilliseconds
        $null = Start-Process -FilePath $mo2ExecutablePath -PassThru
    }

    if ($null -eq $freshnessThreshold) { Wait-ForRuntimeFiles } else { Wait-ForRuntimeFiles -FreshnessThreshold $freshnessThreshold }

    $null = New-Item -ItemType Directory -Path $tempRoot -Force

    $cliLaunch = Invoke-Cli -Arguments @(
        'process', 'launch',
        '--launcher-path', $realXeditLauncherPath,
        '--game-mode', 'Fallout4',
        '--mo-profile', $profileName
    )
    Set-Content -Path (Join-Path $tempRoot 'xedit-client-launch-output.txt') -Value $cliLaunch.Output

    Assert-Equal -Actual $cliLaunch.ExitCode -Expected 0 -Message "xedit-client process launch should succeed under the real MO2 sandbox"
    $xeditLaunchId = Get-RequiredOutputValue -Output $cliLaunch.Output -FieldName 'mo2-launch-id'
    $xeditPid = [int](Get-RequiredOutputValue -Output $cliLaunch.Output -FieldName 'xedit-pid')
    $nativeEvidence = Assert-NativeOrganizerLaunchEvidence -Output $cliLaunch.Output -ExpectedTargetPath $realXeditLauncherPath -ExpectedProfile $profileName -ExpectedModeArgument '-FO4'
    $nativeEvidence | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $tempRoot 'native-organizer-evidence.json')

    $requestPath = Join-Path $tempRoot 'system-describe.request.json'
    $responsePath = Join-Path $tempRoot 'system-describe.response.json'
    Set-Content -Path $requestPath -Value '{"command":"system.describe","args":{}}'

    $call = Invoke-Cli -Arguments @(
        'automation', 'call',
        '--xedit-pid', $xeditPid,
        '--request-file', $requestPath,
        '--response-file', $responsePath,
        '--timeout-seconds', '30'
    )

    Assert-Equal -Actual $call.ExitCode -Expected 0 -Message 'native automation call should succeed against the launched daemon'
    $response = Get-Content -Path $responsePath -Raw | ConvertFrom-Json -AsHashtable
    Assert-True -Condition ($response.ok -eq $true) -Message 'system.describe response should be ok'
    Assert-True -Condition ($response.ContainsKey('result')) -Message 'system.describe response should include result'

    Write-Host "xedit-client real MO2 sandbox native serve/call passed for profile $profileName."
    Write-Host "evidence-root: $tempRoot"
}
finally {
    $env:XEDIT_CLIENT_SESSION_BASE_PATH = $previousSessionBasePath
    if (-not [string]::IsNullOrWhiteSpace($xeditLaunchId)) {
        try {
            $stopResponse = Invoke-Mo2ControlPlaneClientRequest -LiveRoot $runtimeRoot -Request (New-Mo2ControlPlaneRequest -SessionId "cleanup-$xeditLaunchId" -Command "launch.stop" -Payload @{ launch_id = $xeditLaunchId })
            $null = $stopResponse
        } catch {}
    }

    if ($xeditPid -gt 0) { Stop-Process -Id $xeditPid -Force -ErrorAction SilentlyContinue }

    if ($null -ne $sandboxHarnessMutex) {
        $sandboxHarnessMutex.ReleaseMutex()
        $sandboxHarnessMutex.Dispose()
    }

    if (Test-Path $tempRoot -PathType Container) {
        Remove-Item -Path $tempRoot -Recurse -Force -ErrorAction SilentlyContinue
    }
}

exit 0
