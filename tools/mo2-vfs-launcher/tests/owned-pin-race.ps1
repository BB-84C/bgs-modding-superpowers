# Regression: the owned Stock launcher must not refuse a launch because the first
# MainModule read after Process.Start came back empty.
#
# Measured 2026-12-12 (shared xEdit, 8 starts): about one start in eight returned an
# empty Process.MainModule.FileName at ~7 ms after Start and the real path by ~12 ms.
# The single unchecked read turned that into
#   "Invalid owned lifecycle path (expected an absolute Windows path): '<empty>'"
# plus a killed, perfectly healthy xEdit, i.e. the first user call of a session failed.
#
# Cases 1-4 are deterministic and need no game install. Case 5 launches the real
# shared xEdit once from a completely empty state (fresh TEMP, no prior session) and
# asserts one successful attempt; it is opt-in because it needs a Stock Data dir.
param(
    [Parameter(Mandatory)][string]$Scratch,
    [switch]$RealColdStart,
    [ValidateSet('Fallout4', 'SkyrimSE')][string]$GameMode = 'Fallout4',
    [string]$StockData = $env:BGS_XEDIT_TEST_STOCK_DATA,
    [string]$StockExe = $env:BGS_XEDIT_STOCK_EXECUTABLE
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../lib/xedit-client.common.ps1')
. (Join-Path $PSScriptRoot '../lib/xedit-client.owned.ps1')

$fixture = Join-Path $Scratch ('owned-pin-' + [guid]::NewGuid().ToString('N'))
$null = [IO.Directory]::CreateDirectory($fixture)
$failures = @()

function New-FakeProcess([int]$EmptyReads, [bool]$Exited = $false, [string]$Image = 'D:\fake\xEdit.exe') {
    $script:fakeReads = 0
    $script:fakeEmptyReads = $EmptyReads
    $script:fakeImage = $Image
    $script:fakeExited = $Exited
    $process = [pscustomobject]@{ Id = 4242 }
    $process | Add-Member -MemberType ScriptProperty -Name HasExited -Value { $script:fakeExited }
    $process | Add-Member -MemberType ScriptProperty -Name MainModule -Value {
        $script:fakeReads++
        if ($script:fakeReads -le $script:fakeEmptyReads) { return [pscustomobject]@{ FileName = '' } }
        return [pscustomobject]@{ FileName = $script:fakeImage }
    }
    return $process
}

function Assert-Case([string]$Name, [scriptblock]$Body) {
    try {
        & $Body
        "PASS $Name"
    }
    catch {
        "FAIL $Name : $($_.Exception.Message)"
        $script:failures += $Name
    }
}

# 1. The empty read that used to kill the launch is retried and the real path wins.
Assert-Case 'empty main module read is retried' {
    $process = New-FakeProcess -EmptyReads 3
    $image = Get-XeditClientOwnedProcessImagePath $process 2000
    if ($image -cne 'D:\fake\xEdit.exe') { throw "unexpected image '$image'" }
    if ($script:fakeReads -ne 4) { throw "expected 4 reads (3 empty + 1 real), got $($script:fakeReads)" }
}

# 2. A healthy first read is not delayed and is used directly.
Assert-Case 'readable main module returns on the first read' {
    $process = New-FakeProcess -EmptyReads 0
    $image = Get-XeditClientOwnedProcessImagePath $process 2000
    if ($image -cne 'D:\fake\xEdit.exe') { throw "unexpected image '$image'" }
    if ($script:fakeReads -ne 1) { throw "expected 1 read, got $($script:fakeReads)" }
}

# 3. A budget that never sees a path still fails closed, with the identity message
#    instead of the misleading "<empty>" path refusal.
Assert-Case 'budget exhaustion fails closed' {
    $process = New-FakeProcess -EmptyReads 100000
    try { $null = Get-XeditClientOwnedProcessImagePath $process 150; throw 'expected a refusal' }
    catch {
        if ($_.Exception.Message -notlike 'Cannot pin live process identity*') { throw "unexpected message: $($_.Exception.Message)" }
    }
}

# 4. A process that already exited is named as such, not as a bad path.
Assert-Case 'exited process is refused as identity' {
    $process = New-FakeProcess -EmptyReads 0 -Exited $true
    try { $null = Get-XeditClientOwnedProcessImagePath $process 150; throw 'expected a refusal' }
    catch {
        if ($_.Exception.Message -cne 'Cannot pin live process identity') { throw "unexpected message: $($_.Exception.Message)" }
    }
}

# 5. Real cold start: fresh TEMP, no prior session, one launch-owned attempt.
if (-not $RealColdStart) {
    "SKIP real cold start (pass -RealColdStart with -StockData and -StockExe to run it)"
}
else {
    if (-not $StockData -or -not (Test-Path -LiteralPath $StockData -PathType Container) -or [IO.Path]::GetFileName($StockData) -ine 'Data') {
        throw "StockData must be a real game Data directory: '$StockData'"
    }
    if (-not $StockExe -or -not (Test-Path -LiteralPath $StockExe -PathType Leaf)) { throw "StockExe must be xEdit.exe: '$StockExe'" }
    $official = switch ($GameMode) {
        'Fallout4' { @('Fallout4.esm', 'DLCRobot.esm', 'DLCworkshop01.esm', 'DLCCoast.esm', 'DLCworkshop02.esm', 'DLCworkshop03.esm', 'DLCNukaWorld.esm') }
        'SkyrimSE' { @('Skyrim.esm', 'Update.esm', 'Dawnguard.esm', 'HearthFires.esm', 'Dragonborn.esm') }
    }
    $present = @($official | Where-Object { Test-Path -LiteralPath (Join-Path $StockData $_) })
    if (-not $present.Count) { throw "no official plugin of $GameMode exists under $StockData" }
    $roster = Join-Path $fixture 'cold-plugins.txt'
    Set-Content -LiteralPath $roster -Value (($present | ForEach-Object { "*$_" }) -join "`r`n") -Encoding ascii
    $imageSha = (Get-FileHash -LiteralPath $StockExe -Algorithm SHA256).Hash.ToLowerInvariant()
    $rosterSha = (Get-FileHash -LiteralPath $roster -Algorithm SHA256).Hash.ToLowerInvariant()
    $coldTemp = Join-Path $fixture 'cold-temp'
    $null = [IO.Directory]::CreateDirectory($coldTemp)
    $client = Join-Path $PSScriptRoot '../xedit-client.ps1'
    $saved = @{ TEMP = $env:TEMP; TMP = $env:TMP; TMPDIR = $env:TMPDIR; SESSION_BASE = $env:XEDIT_CLIENT_SESSION_BASE_PATH; READY = $env:BGS_XEDIT_READY_TIMEOUT_SECONDS }
    $xeditPid = $null
    try {
        $env:TEMP = $coldTemp
        $env:TMP = $coldTemp
        $env:TMPDIR = $coldTemp
        Remove-Item Env:XEDIT_CLIENT_SESSION_BASE_PATH -ErrorAction SilentlyContinue
        $env:BGS_XEDIT_READY_TIMEOUT_SECONDS = '240'
        $token = [guid]::NewGuid().ToString()
        $nativeMode = if ($GameMode -eq 'Fallout4') { 'gmFO4' } else { 'gmSSE' }
        $out = & $client 'process' 'launch-owned' '--launcher-path' $StockExe '--game-mode' $GameMode `
            '--native-mode' $nativeMode '--executable-sha256' $imageSha '--data-path' $StockData `
            '--plugins-file' $roster '--plugins-sha256' $rosterSha '--owner-token' $token *>&1
        $text = ($out | ForEach-Object { "$_" }) -join "`n"
        if ($text -notmatch '(?m)^status:\s*ok$') { throw "cold start did not report status ok:`n$text" }
        $sessionId = ([regex]::Match($text, '(?m)^session-id:\s*(xedit-client-[0-9a-f]{32})$')).Groups[1].Value
        $xeditPid = [int](([regex]::Match($text, '(?m)^xedit-pid:\s*(\d+)$')).Groups[1].Value)
        if (-not $sessionId -or $xeditPid -le 0) { throw "cold start omitted the session id or pid:`n$text" }
        $close = & $client 'process' 'close-owned' '--owner-token' $token '--session-id' $sessionId '--timeout-seconds' '20' *>&1
        $closeText = ($close | ForEach-Object { "$_" }) -join "`n"
        if ($closeText -notmatch '(?m)^status:\s*exited$') { throw "close did not report status exited:`n$closeText" }
        "PASS real cold start (pid $xeditPid, session $sessionId)"
    }
    finally {
        $env:TEMP = $saved.TEMP
        $env:TMP = $saved.TMP
        $env:TMPDIR = $saved.TMPDIR
        if ($null -ne $saved.SESSION_BASE) { $env:XEDIT_CLIENT_SESSION_BASE_PATH = $saved.SESSION_BASE }
        if ($null -ne $saved.READY) { $env:BGS_XEDIT_READY_TIMEOUT_SECONDS = $saved.READY } else { Remove-Item Env:BGS_XEDIT_READY_TIMEOUT_SECONDS -ErrorAction SilentlyContinue }
        if ($xeditPid -and (Get-Process -Id $xeditPid -ErrorAction SilentlyContinue)) {
            # Only our own just-started pid: the launcher already failed to close it.
            Stop-Process -Id $xeditPid -Force -ErrorAction SilentlyContinue
        }
    }
}

if ($failures.Count) { throw ("owned pin race regression failed: " + ($failures -join ', ')) }
"owned pin race regression passed"
