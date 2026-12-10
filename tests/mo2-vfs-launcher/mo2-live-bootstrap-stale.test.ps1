# Source-only: a stale runtime bootstrap from a dead MO2 must not fail the launch
# while a MO2 at that root is alive and about to republish it.
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot '../../tools/mo2-control-plane/broker/lib/live-bootstrap.ps1'
$tokens = $null
$errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors -join '; ') }
$defs = $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false)
foreach ($def in $defs) { . ([scriptblock]::Create($def.Extent.Text)) }
function Assert([bool]$condition, [string]$message) { if (!$condition) { throw $message } }

# This fixture exercises the stale/republish decision only; the named-pipe discovery
# helper lives in the IPC module and is stubbed to a field check.
function Get-Mo2ControlPlaneIpcDiscoveryValue {
    param($Endpoint)
    if ([string]::IsNullOrWhiteSpace([string]$Endpoint.endpoint)) { throw 'Missing ipc endpoint' }
    return [string]$Endpoint.endpoint
}

function New-StaleRuntime([string]$root, [int]$deadPid) {
    $runtime = Join-Path $root 'plugins/Mo2AgentControl/bootstrap/runtime'
    $null = New-Item -ItemType Directory -Path $runtime -Force
    Set-Content -LiteralPath (Join-Path $runtime 'status.json') -Value (@{ schemaVersion = 1; state = 'ok'; mo2Pid = $deadPid } | ConvertTo-Json) -Encoding utf8
    Set-Content -LiteralPath (Join-Path $runtime 'endpoint.json') -Value (@{ schemaVersion = 1; transport = 'named-pipe'; endpoint = "mo2-control-plane-$deadPid" } | ConvertTo-Json) -Encoding utf8
    return $runtime
}

$scratch = Join-Path $PSScriptRoot 'stale-bootstrap-fixture'
if (Test-Path $scratch) { Remove-Item -Recurse -Force $scratch }
$null = New-Item -ItemType Directory -Path $scratch -Force
try {
    # 1. Dead pid and no MO2 at that root: keep the explicit stale refusal.
    $deadRoot = Join-Path $scratch 'dead-instance'
    $runtime = New-StaleRuntime -root $deadRoot -deadPid 999999
    $caught = $null
    try { $null = Get-Mo2ControlPlaneLiveBootstrapRuntime -LiveRoot $runtime } catch { $caught = $_.Exception.Message }
    Assert ($caught -like 'Stale live bootstrap file: status.json') "Expected stale refusal, got '$caught'"

    # 2. Dead pid while a MO2 at that root is alive: wait for the republish instead of failing.
    $liveRoot = Join-Path $scratch 'live-instance'
    $runtime = New-StaleRuntime -root $liveRoot -deadPid 999998
    $livePid = $PID
    function Test-Mo2ControlPlaneLiveBootstrapMo2AtRoot { param([string]$Mo2Root) return $true }
    $writer = Start-Job -ScriptBlock {
        param($statusPath, $pidValue)
        Start-Sleep -Milliseconds 700
        Set-Content -LiteralPath $statusPath -Value (@{ schemaVersion = 1; state = 'ok'; mo2Pid = $pidValue } | ConvertTo-Json) -Encoding utf8
    } -ArgumentList (Join-Path $runtime 'status.json'), $livePid
    $env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS = '10'
    try {
        $resolved = Get-Mo2ControlPlaneLiveBootstrapRuntime -LiveRoot $runtime
        Assert ([int]$resolved.status.mo2Pid -eq $livePid) 'The republished runtime must be returned'
        Assert ([string]$resolved.endpoint.transport -eq 'named-pipe') 'Endpoint must be validated from the republished runtime'
    }
    finally {
        Remove-Item Env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS -ErrorAction SilentlyContinue
        Wait-Job $writer -Timeout 5 | Out-Null
        Remove-Job $writer -Force -ErrorAction SilentlyContinue
    }

    # 3. A running MO2 that never republishes must time out with a pointer to the log.
    $runtime = New-StaleRuntime -root (Join-Path $scratch 'never-instance') -deadPid 999997
    function Test-Mo2ControlPlaneLiveBootstrapMo2AtRoot { param([string]$Mo2Root) return $true }
    $env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS = '1'
    $caught = $null
    try { $null = Get-Mo2ControlPlaneLiveBootstrapRuntime -LiveRoot $runtime } catch { $caught = $_.Exception.Message }
    Remove-Item Env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS -ErrorAction SilentlyContinue
    Assert ($caught -like 'Stale live bootstrap file: status.json (the running MO2*mo_interface.log*') "Expected a republish timeout, got '$caught'"


    # 4. No status.json at all while a MO2 at that root is alive: wait, do not throw immediately.
    $missingRoot = Join-Path $scratch 'missing-instance'
    $runtimeMissing = Join-Path $missingRoot 'plugins/Mo2AgentControl/bootstrap/runtime'
    $null = New-Item -ItemType Directory -Path $runtimeMissing -Force
    Set-Content -LiteralPath (Join-Path $runtimeMissing 'endpoint.json') -Value (@{ schemaVersion = 1; transport = 'named-pipe'; endpoint = 'mo2-control-plane-1234567' } | ConvertTo-Json) -Encoding utf8
    function Test-Mo2ControlPlaneLiveBootstrapMo2AtRoot { param([string]$Mo2Root) return $true }
    $env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS = '1'
    $caught = $null
    try { $null = Get-Mo2ControlPlaneLiveBootstrapRuntime -LiveRoot $runtimeMissing } catch { $caught = $_.Exception.Message }
    Remove-Item Env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS -ErrorAction SilentlyContinue
    Assert ($caught -like 'Stale live bootstrap file: status.json (the running MO2*') "Expected a republish wait for a missing status, got '$caught'"
    Write-Output 'Live-bootstrap stale handling checks passed; no MO2 process was started.'
}
finally {
    Remove-Item -Recurse -Force $scratch -ErrorAction SilentlyContinue
}
