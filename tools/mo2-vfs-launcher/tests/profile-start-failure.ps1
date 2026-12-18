# Exercise the actual supervisor/receipt path, never launch a real organizer.
# Isolate process enumeration and slot storage in the fixture; no shared slot is used.
param(
    [Parameter(Mandatory)][string]$Scratch,
    [ValidateSet('clean','sharing-once','sharing-persistent','foreign-holder')][string]$ReleaseCase = 'clean'
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../lib/mo2-profile-ini.ps1')
$fixture = Join-Path $Scratch ('startup-failure-' + [guid]::NewGuid().ToString('N'))
$state = Join-Path $fixture 'receipts'
$null = [IO.Directory]::CreateDirectory($state)
$ini = Join-Path $fixture 'ModOrganizer.ini'
[IO.File]::WriteAllText($ini, "[General]`r`nselected_profile=@ByteArray(Original Profile)`r`n[Settings]`r`npreserved=1`r`n")
[IO.File]::WriteAllBytes((Join-Path $fixture 'ModOrganizer.exe'), [byte[]]@())
$slot = @'
import os, pathlib, sys
p = pathlib.Path(__file__).with_name('slot-events.txt')
prior = p.read_text(encoding='utf-8').splitlines() if p.exists() else []
assert sys.argv[2:4] == ['mo2', '--holder'] and '--force' not in sys.argv
entry = f'{sys.argv[1]} {sys.argv[4]}'
with p.open('a', encoding='utf-8') as f:
    print(entry, file=f)
if sys.argv[1] == 'release':
    assert prior[0].split()[1] == sys.argv[4]
    mode = os.environ['BGS_TEST_SLOT_RELEASE_CASE']
    if mode == 'foreign-holder':
        print('resource belongs to another holder', file=sys.stderr)
        sys.exit(2)
    if mode == 'sharing-persistent' or mode == 'sharing-once' and len(prior) == 1:
        print('[WinError 32] The process cannot access the file because it is being used by another process', file=sys.stderr)
        sys.exit(1)
'@
[IO.File]::WriteAllText((Join-Path $fixture 'live-slot.py'), $slot)
$adapter = @'
param($Instance, $Holder, $Minutes, $WaitSeconds, $Note)
$ini = Join-Path $Instance 'ModOrganizer.ini'
$before = [IO.File]::ReadAllText($ini)
if (!$before.Contains('selected_profile=@ByteArray(Next Profile)')) { throw 'Profile not staged before dispatch' }
[IO.File]::AppendAllText($ini, "launcherTouched=1`r`n")
'{"ok":false,"state":"not_ready","error":"test launch failure"}'
exit 1
'@
$env:BGS_MO2_DESKTOP_LAUNCHER = Join-Path $fixture 'mo2-launch.ps1'
$env:BGS_MO2_PROFILE_STATE_DIR = $state
[IO.File]::WriteAllText($env:BGS_MO2_DESKTOP_LAUNCHER, $adapter)
# The actual supervisor runs in a separate process. Use a private copy with
# only the OS inventory function replaced, so the test is independent of who
# currently holds the real MO2 slot. There is no test override in production.
$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../mo2-profile-launch.ps1')).Path
$tokens = $null; $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseFile($source, [ref]$tokens, [ref]$errors)
$probe = $ast.FindAll({param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Get-Organizers'}, $false)
if ($errors -or $probe.Count -ne 1) { throw 'Cannot isolate the fixture process probe' }
$text = [IO.File]::ReadAllText($source)
$helper = Join-Path $fixture 'profile-supervisor.ps1'
$span = $probe[0].Extent
[IO.File]::WriteAllText($helper, $text.Substring(0, $span.StartOffset) + 'function Get-Organizers { @() }' + $text.Substring($span.EndOffset))
$lib = [IO.Directory]::CreateDirectory((Join-Path $fixture 'lib')).FullName
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '../lib/mo2-profile-ini.ps1') -Destination $lib
$env:BGS_TEST_SLOT_RELEASE_CASE = $ReleaseCase
$receipt = (& pwsh -NoProfile -File $helper -Action Ensure -Mo2Root $fixture -Profile 'Next Profile' -Restore no) | ConvertFrom-Json
if ($receipt.ok -or $receipt.restoration -cne 'restored' -or $receipt.error -notlike '*test launch failure*') { throw "Expected failed start with restore, got $($receipt | ConvertTo-Json -Compress)" }
if ((Read-Mo2SelectedProfile $ini) -cne '@ByteArray(Original Profile)' -or !([IO.File]::ReadAllText($ini).Contains('launcherTouched=1'))) { throw 'Recovery lost original profile or unrelated write' }
$done = Get-ChildItem -LiteralPath $state -Filter done.json -Recurse | Get-Content -Raw | ConvertFrom-Json
$attempts = @{clean=1; 'sharing-once'=2; 'sharing-persistent'=5; 'foreign-holder'=1}[$ReleaseCase]
$released = $ReleaseCase -in @('clean','sharing-once')
if ($receipt.slotReleased -ne $released -or $done.ok -ne $released -or $done.slotReleased -ne $released -or $done.restoration -cne 'restored' -or $done.slotReleaseAttempts -ne $attempts) {
    throw "Unexpected release receipt: $($done | ConvertTo-Json -Compress)"
}
if (!$released -and (!$done.slotReleaseError -or $receipt.slotReleaseError -cne $done.slotReleaseError)) { throw 'Release error not carried separately from profile restoration' }
$phases = [IO.File]::ReadAllLines((Join-Path $fixture 'slot-events.txt')) | ForEach-Object { $_.Split(' ')[0] }
$expected = @('acquire') + (@('release') * $attempts)
if (($phases -join ',') -cne ($expected -join ',')) { throw 'Unexpected release retry count' }
"PASS [$ReleaseCase]: original field restored; slotReleased=$released after $attempts attempt(s)"
