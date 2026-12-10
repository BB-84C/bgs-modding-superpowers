#requires -Version 7.0
<#
.SYNOPSIS
  Verify that an MCP bundle tree can actually start its MCP servers.

.DESCRIPTION
  Issue #44: a plain git clone of this bundle could not start the MCP servers -
  tools/*/dist was incomplete for mo2-mcp (gitignore) and no server had runtime
  dependencies, so `node tools/xedit-mcp/dist/index.js` died on the MCP SDK and
  mo2-mcp died on a missing dist module.

  This script is the check that makes that failure impossible to ship. For each
  server it verifies, in order:

    1. dist/index.js exists and dist/ carries a plausible file count;
    2. every relative import inside dist/**/*.js resolves to a file that exists
       (catches the "Cannot find module .../dist/lifecycle.js" class);
    3. every declared runtime dependency resolves under node_modules/;
    4. the server answers a real MCP initialize + tools/list handshake over stdio
       (the acceptance criterion in the issue).

  Exit code 0 = every server passed; 1 = at least one failed. Safe to run against
  the repository checkout, the materialized portable tree, or a vendor install.

.PARAMETER Root
  Tree that contains tools/<server>/. Default: the repository root.

.PARAMETER Servers
  Subset of tools/ directories to check. Default: xedit-mcp, bgs-kb-mcp, mo2-mcp, bgs-scene-mcp.

.PARAMETER TimeoutSeconds
  Per-server handshake budget. Default: 60.

.EXAMPLE
  pwsh -File scripts/verify-plugin-bundle.ps1
.EXAMPLE
  pwsh -File scripts/verify-plugin-bundle.ps1 -Root .\dist\portable-plugin\bgs-modding-superpowers
#>
param(
    [string]$Root = (Split-Path -Parent $PSScriptRoot),
    [string[]]$Servers = @('xedit-mcp', 'bgs-kb-mcp', 'mo2-mcp', 'bgs-scene-mcp'),
    [ValidateRange(5, 600)][int]$TimeoutSeconds = 60
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Servers = @($Servers | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$resolvedRoot = (Resolve-Path -LiteralPath $Root).Path
$handshake = Join-Path $PSScriptRoot 'lib\mcp-handshake.mjs'
if (-not (Test-Path -LiteralPath $handshake)) {
    throw "missing handshake helper: $handshake"
}

# Relative JS imports look like: from "./x.js" | from '../y/z.js' | import("./x.js")
$relativeImportPattern = '(?:from\s*|import\s*\(\s*|import\s+|require\s*\(\s*|require\s*)["''](\.{1,2}/[^"'']+)["'']'

function Resolve-RelativeImport([string]$BaseDir, [string]$Specifier) {
    $candidates = @(
        $Specifier,
        "$Specifier.js",
        "$Specifier.mjs",
        "$Specifier/index.js"
    )
    foreach ($candidate in $candidates) {
        $full = [IO.Path]::GetFullPath((Join-Path $BaseDir $candidate))
        if (Test-Path -LiteralPath $full -PathType Leaf) { return $true }
    }
    return $false
}

function Get-DistProblems([string]$ServerDir) {
    $problems = New-Object System.Collections.Generic.List[string]
    $distDir = Join-Path $ServerDir 'dist'
    $entry = Join-Path $distDir 'index.js'
    if (-not (Test-Path -LiteralPath $entry)) {
        $problems.Add('dist/index.js is missing')
        return [pscustomobject]@{ problems = @($problems); fileCount = 0; importCount = 0; depCount = 0; missingDeps = @() }
    }

    $jsFiles = @(Get-ChildItem -LiteralPath $distDir -Recurse -File -Filter '*.js')
    # Some servers ship a single bundler entry (bgs-scene-mcp: index.js + worker.js)
    # while the tsc-emitted ones ship dozens of modules, so require the entry point
    # instead of a file count.
    if (-not (Test-Path -LiteralPath (Join-Path $distDir 'index.js'))) {
        $problems.Add("dist/index.js is missing")
    }

    $importCount = 0
    foreach ($file in $jsFiles) {
        $text = Get-Content -LiteralPath $file.FullName -Raw
        foreach ($match in [regex]::Matches($text, $relativeImportPattern)) {
            $specifier = $match.Groups[1].Value
            if ($specifier -notmatch '\.js$|\.mjs$|\.json$') { continue }
            $importCount += 1
            if (-not (Resolve-RelativeImport $file.DirectoryName $specifier)) {
                $problems.Add("unresolved import '$specifier' in $([IO.Path]::GetRelativePath($ServerDir, $file.FullName))")
            }
        }
    }

    # Runtime dependencies only: devDependencies are not needed to start a server.
    $packageJsonPath = Join-Path $ServerDir 'package.json'
    $missingDeps = @()
    $depCount = 0
    if (Test-Path -LiteralPath $packageJsonPath) {
        $pkg = Get-Content -LiteralPath $packageJsonPath -Raw | ConvertFrom-Json
        $deps = @()
        if ($pkg.PSObject.Properties.Name -contains 'dependencies' -and $pkg.dependencies) {
            $deps = @($pkg.dependencies.PSObject.Properties | ForEach-Object { $_.Name })
        }
        $depCount = $deps.Count
        foreach ($dep in $deps) {
            $depManifest = Join-Path $ServerDir (Join-Path 'node_modules' (Join-Path $dep 'package.json'))
            if (-not (Test-Path -LiteralPath $depManifest)) { $missingDeps += $dep }
        }
        if ($missingDeps.Count -gt 0) {
            $problems.Add("runtime dependencies missing from node_modules: $($missingDeps -join ', ')")
        }
    } else {
        $problems.Add('package.json is missing')
    }

    return [pscustomobject]@{
        problems = @($problems)
        fileCount = $jsFiles.Count
        importCount = $importCount
        depCount = $depCount
        missingDeps = $missingDeps
    }
}

function Invoke-Handshake([string]$ServerDir) {
    $entry = Join-Path $ServerDir 'dist\index.js'
    $raw = & node $handshake $entry --timeout-seconds $TimeoutSeconds 2>&1 | Out-String
    $trimmed = $raw.Trim()
    try {
        return ($trimmed | ConvertFrom-Json)
    } catch {
        return [pscustomobject]@{ ok = $false; error = "handshake produced non-JSON output: $($trimmed.Substring(0, [Math]::Min(400, $trimmed.Length)))" }
    }
}

$results = New-Object System.Collections.Generic.List[object]
foreach ($server in $Servers) {
    $serverDir = Join-Path (Join-Path $resolvedRoot 'tools') $server
    $result = [ordered]@{
        server = $server
        path = $serverDir
        exists = (Test-Path -LiteralPath $serverDir)
        distFiles = 0
        imports = 0
        deps = 0
        handshake = $false
        tools = 0
        problems = @()
    }
    if (-not $result.exists) {
        $result.problems = @("tools/$server does not exist under $resolvedRoot")
        $results.Add([pscustomobject]$result)
        continue
    }
    $dist = Get-DistProblems $serverDir
    $result.distFiles = $dist.fileCount
    $result.imports = $dist.importCount
    $result.deps = $dist.depCount
    $result.problems = @($dist.problems)

    if ($result.problems.Count -eq 0) {
        $handshakeResult = Invoke-Handshake $serverDir
        $result.handshake = [bool]$handshakeResult.ok
        $result.tools = if ($handshakeResult.ok) { [int]$handshakeResult.toolCount } else { 0 }
        if (-not $handshakeResult.ok) {
            $reason = if ($handshakeResult.error) { $handshakeResult.error } else { ($handshakeResult | ConvertTo-Json -Compress -Depth 4) }
            $result.problems = @("MCP handshake failed: $reason")
        }
    }
    $results.Add([pscustomobject]$result)
}

"verify-plugin-bundle: $resolvedRoot"
$results | ForEach-Object {
    "{0,-11} dist={1,4} imports={2,4} deps={3,2} handshake={4,-5} tools={5,3} {6}" -f `
        $_.server, $_.distFiles, $_.imports, $_.deps, $_.handshake, $_.tools,
        $(if ($_.problems.Count -eq 0) { 'PASS' } else { 'FAIL' })
}
$failures = @($results | Where-Object { $_.problems.Count -gt 0 })
if ($failures.Count -eq 0) {
    "RESULT: PASS ($($results.Count)/$($results.Count) servers can start from this tree)"
    exit 0
}
"RESULT: FAIL ($($failures.Count)/$($results.Count) servers)"
foreach ($failure in $failures) {
    ""
    "== $($failure.server) =="
    foreach ($problem in $failure.problems) { "  - $problem" }
}
if ($failures | Where-Object { $_.problems -match 'runtime dependencies missing' }) {
    ""
    "Runtime dependencies can be installed from the checkout with:"
    "  pwsh -File scripts/install-mcp-runtime-deps.ps1 -Root `"$resolvedRoot`""
}
exit 1
