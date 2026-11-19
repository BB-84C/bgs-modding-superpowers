# Source-only: extract the launch functions; broker and process observations are mocked.
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot '../../tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1'
$tokens = $null; $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors -join '; ') }
$defs = $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false)
foreach ($def in $defs) { . ([scriptblock]::Create($def.Extent.Text)) }
function Assert([bool]$condition, [string]$message) { if (!$condition) { throw $message } }
function Reject([scriptblock]$probe, [string]$pattern) {
    $caught = $null
    try { & $probe | Out-Null } catch { $caught = $_.Exception.Message }
    Assert ($caught -like "*$pattern*") "Expected rejection '$pattern', got '$caught'"
}
$root = Join-Path $PSScriptRoot 'mock-outer-root'
$target = Join-Path $root 'tools/xEdit/TestEdit.exe'
$cwd = Split-Path $target -Parent
$session = [pscustomobject]@{ SessionId = 'test-session'; SessionPath = $root; SessionPluginsFilePath = (Join-Path $root 'plugins.txt'); EnvironmentVariables = @{} }
function Get-XeditClientPwshPath { throw 'Unexpected legacy PowerShell transport' }
$launch = New-XeditClientMo2LaunchRequest -Profile 'fixture' -SandboxRoot $root -TargetPath $target -TargetArguments @('-SF1', '-D:example\') -TargetWorkingDirectory $cwd -Session $session -Native
$t = $launch.request.payload.transport
Assert ($t.target_path -ceq $target -and $t.required_backend -ceq 'organizer' -and $t.expected_profile -ceq 'fixture') 'Wrong native contract'
Assert ($launch.runner -ceq 'NativeOrganizer' -and !$launch.artifacts.Contains('wrapper_file')) 'Expected no wrapper'
Assert (($t.args -join '|') -ceq ('-SF1|-D:example\|-automation-serve|-P:' + $session.SessionPluginsFilePath)) 'Native argument array changed'
function Write-XeditClientMo2LaunchResponseArtifact { param($LaunchRequest,$LaunchResponse) }
$script:paired = $true
$script:previous = @(72)
$script:made = 0
$script:good = [ordered]@{ ok = $true; request_id = $launch.request.request_id; session_id = $launch.request.session_id; result = @{ pid = 315; launch_id = 'launch-mock'; artifacts = @{ backend = 'organizer'; profile = 'fixture' } } }
function Assert-XeditClientPairedOrganizer { param($SandboxRoot,$RuntimeRoot)
    if (!$script:paired) { throw 'paired bridge mismatch' }
}
function Get-XeditClientLaunchPidSnapshot { return $script:previous }
function Invoke-Mo2ControlPlaneClientRequest { throw 'Unexpected legacy/local broker path' }
function Invoke-Mo2ControlPlaneLiveBootstrapRequest { param($Request,$LiveRoot)
    ++$script:made; return $script:good
}
$script:pathResult = $target
$script:stale = $false
function Get-XeditClientProcessById { param($ProcessId)
    $when = if ($script:stale) { [datetime]::UtcNow.AddDays(-1) } else { [datetime]::UtcNow }
    return [pscustomobject]@{ ProcessId = [int]$ProcessId; ExecutablePath = $script:pathResult; CreationDate = $when }
}
$script:paired = $false
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'paired bridge mismatch'
Assert ($script:made -eq 0) 'A preflight refusal dispatched launch'
$script:paired = $true
$r = Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch
Assert ($r.ProcessId -eq 315 -and $script:made -eq 1) 'No fresh native receipt'
$script:good.result.artifacts.profile = 'other'
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'actual profile'
$script:good.result.artifacts.profile = 'fixture'
$script:good.result.artifacts.backend = 'subprocess'
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'required organizer backend'
$script:good.result.artifacts.backend = 'organizer'
$script:good.result.pid = '315'
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'invalid native PID'
$script:good.result.pid = 315
$script:previous = @(72,315)
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'fresh xEdit process'
$script:previous = @(72)
$script:stale = $true
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'fresh xEdit process'
$script:stale = $false
$script:pathResult = (Join-Path $cwd 'other.exe')
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'fresh xEdit process'
$script:pathResult = $target
$script:good.request_id = 'other-request'
Reject { Invoke-XeditClientMo2LaunchStart -LaunchRequest $launch } 'match this launch request'
Write-Output 'Native organizer launch contract checks passed; no process or endpoint was started.'
