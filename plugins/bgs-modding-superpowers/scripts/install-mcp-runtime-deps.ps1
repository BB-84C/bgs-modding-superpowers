#requires -Version 7.0
<#
.SYNOPSIS
  Install the runtime dependencies the MCP servers need, from a repository checkout.

.DESCRIPTION
  Issue #44: a git clone ships the source and (after the packaging fix) a complete
  built dist/ for every MCP server, but not node_modules - so the servers cannot
  start until their runtime dependencies exist. This is the documented one-step
  install for that case.

  Per server it runs:

    npm ci --omit=dev --ignore-scripts     (when a package-lock.json exists)
    npm install --omit=dev --ignore-scripts (otherwise)

  --omit=dev skips dev-only type packages and --ignore-scripts skips the `prepare`
  build, which would fail without devDependencies. dist/ is committed, so no build
  step is needed; run `npm run build` only when you changed the TypeScript sources.

.PARAMETER Root
  Repository checkout root. Default: the repository this script lives in.

.PARAMETER Servers
  Subset of tools/ directories. Default: xedit-mcp, bgs-kb-mcp, mo2-mcp, bgs-scene-mcp.

.PARAMETER Force
  Reinstall even when node_modules already satisfies the declared dependencies.

.EXAMPLE
  pwsh -File scripts/install-mcp-runtime-deps.ps1
#>
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [string[]]$Servers = @('xedit-mcp', 'bgs-kb-mcp', 'mo2-mcp', 'bgs-scene-mcp'),
    [switch]$Force
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Servers = @($Servers | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$resolvedRoot = (Resolve-Path -LiteralPath $Root).Path

function Test-RuntimeDepsPresent([string]$ServerDir) {
    $packageJsonPath = Join-Path $ServerDir 'package.json'
    if (-not (Test-Path -LiteralPath $packageJsonPath)) { return $false }
    $pkg = Get-Content -LiteralPath $packageJsonPath -Raw | ConvertFrom-Json
    if (-not ($pkg.PSObject.Properties.Name -contains 'dependencies') -or -not $pkg.dependencies) { return $true }
    foreach ($dep in @($pkg.dependencies.PSObject.Properties | ForEach-Object { $_.Name })) {
        if (-not (Test-Path -LiteralPath (Join-Path $ServerDir (Join-Path 'node_modules' (Join-Path $dep 'package.json'))))) {
            return $false
        }
    }
    return $true
}

$summary = New-Object System.Collections.Generic.List[object]
foreach ($server in $Servers) {
    $serverDir = Join-Path (Join-Path $resolvedRoot 'tools') $server
    $row = [ordered]@{ server = $server; action = ''; ok = $false; note = '' }
    if (-not (Test-Path -LiteralPath $serverDir)) {
        $row.action = 'skip'
        $row.note = "tools/$server does not exist under $resolvedRoot"
        $summary.Add([pscustomobject]$row)
        continue
    }
    if (-not $Force -and (Test-RuntimeDepsPresent $serverDir)) {
        $row.action = 'already-present'
        $row.ok = $true
        $summary.Add([pscustomobject]$row)
        continue
    }

    $hasLock = Test-Path -LiteralPath (Join-Path $serverDir 'package-lock.json')
    $npmArgs = if ($hasLock) {
        @('ci', '--omit=dev', '--ignore-scripts', '--no-audit', '--no-fund')
    } else {
        @('install', '--omit=dev', '--ignore-scripts', '--no-audit', '--no-fund')
    }
    Write-Host "[install-mcp-runtime-deps] $server : npm $($npmArgs -join ' ')"
    Push-Location -LiteralPath $serverDir
    try {
        $output = & npm @npmArgs 2>&1 | Out-String
        $exit = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    $row.action = if ($hasLock) { 'npm ci' } else { 'npm install' }
    $row.ok = ($exit -eq 0 -and (Test-RuntimeDepsPresent $serverDir))
    if (-not $row.ok) {
        $tail = ($output -split "`n" | Select-Object -Last 8) -join ' | '
        $row.note = "npm exited $exit; $tail"
    }
    $summary.Add([pscustomobject]$row)
}

"install-mcp-runtime-deps: $resolvedRoot"
$summary | ForEach-Object { "{0,-11} {1,-15} {2} {3}" -f $_.server, $_.action, $(if ($_.ok) { 'OK' } else { 'FAIL' }), $_.note }
$failed = @($summary | Where-Object { -not $_.ok })
if ($failed.Count -gt 0) {
    "RESULT: FAIL ($($failed.Count)/$($summary.Count) servers)"
    exit 1
}
"RESULT: OK - runtime dependencies present for $($summary.Count) server(s)"
"Next: pwsh -File scripts/verify-plugin-bundle.ps1 -Root `"$resolvedRoot`""
exit 0
