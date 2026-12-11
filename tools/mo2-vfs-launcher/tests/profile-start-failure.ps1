# Exercise the actual supervisor/receipt path, never launch a real organizer.
# Run when the host's MO2 slot is idle (the supervisor refuses any running MO2).
param([Parameter(Mandatory)][string]$Scratch)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../lib/mo2-profile-ini.ps1')
$fixture = Join-Path $Scratch ('startup-failure-' + [guid]::NewGuid().ToString('N'))
$state = Join-Path $fixture 'receipts'
$null = [IO.Directory]::CreateDirectory($state)
$ini = Join-Path $fixture 'ModOrganizer.ini'
[IO.File]::WriteAllText($ini, "[General]`r`nselected_profile=@ByteArray(Original Profile)`r`n[Settings]`r`npreserved=1`r`n")
[IO.File]::WriteAllBytes((Join-Path $fixture 'ModOrganizer.exe'), [byte[]]@())
$slot = @'
import pathlib, sys
p = pathlib.Path(__file__).with_name('slot-events.txt')
with p.open('a', encoding='utf-8') as f:
    print(sys.argv[1], file=f)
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
$helper = Join-Path $PSScriptRoot '../mo2-profile-launch.ps1'
$receipt = (& pwsh -NoProfile -File $helper -Action Ensure -Mo2Root $fixture -Profile 'Next Profile' -Restore no) | ConvertFrom-Json
if ($receipt.ok -or $receipt.restoration -cne 'restored' -or $receipt.error -notlike '*test launch failure*') { throw "Expected failed start with restore, got $($receipt | ConvertTo-Json -Compress)" }
if ((Read-Mo2SelectedProfile $ini) -cne '@ByteArray(Original Profile)' -or !([IO.File]::ReadAllText($ini).Contains('launcherTouched=1'))) { throw 'Recovery lost original profile or unrelated write' }
if (([IO.File]::ReadAllLines((Join-Path $fixture 'slot-events.txt')) -join ',') -cne 'acquire,release') { throw 'Slot not held through rollback' }
'PASS: startup failure restores only selected_profile even with restore disabled, then releases the slot'
