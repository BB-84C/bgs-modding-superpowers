# Run with a fresh, caller-owned artifact directory. No installed MO2 is accessed.
param([Parameter(Mandatory)][string]$Scratch)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../lib/mo2-profile-ini.ps1')
$enc = [Text.Encoding]::Latin1
$ini = Join-Path $Scratch 'profile-ini-fixture.ini'
$old = '@ByteArray(BGS Classic 342 Isolation)'
$new = '@ByteArray(JueLun V3)'
$head = "[General]`r`nselected_profile="
$tail = "`r`n[Settings]`nselected_profile=not-the-general-field`nnonUtf8=" + [char]255
$original = $head + $old + $tail
[IO.File]::WriteAllBytes($ini, $enc.GetBytes($original))
Set-Mo2SelectedProfile $ini $old $new
if ($enc.GetString([IO.File]::ReadAllBytes($ini)) -cne ($head + $new + $tail)) { throw 'Switch changed bytes outside the value' }
# Simulate normal MO2 shutdown changing other keys and spelling the current profile differently.
$updatedTail = $tail + "`r`nnewSetting=fromMO2`r`n"
$qt = ConvertTo-Mo2ProfileByteArray '测试2'
if ((ConvertFrom-Mo2ProfileValue $qt) -cne '测试2') { throw 'UTF-8 profile did not round-trip' }
if ((ConvertFrom-Mo2ProfileValue '@ByteArray(\xe6\xb5\x8b\xe8\xaf\x95\x32)') -cne '测试2') { throw 'Qt escaped profile not decoded' }
[IO.File]::WriteAllBytes($ini, $enc.GetBytes($head + $new + $updatedTail))
Set-Mo2SelectedProfile $ini $new $old
if ($enc.GetString([IO.File]::ReadAllBytes($ini)) -cne ($head + $old + $updatedTail)) { throw 'Restoration clobbered unrelated changes' }
$refused = $false
try { Set-Mo2SelectedProfile $ini $new '@ByteArray(Another Profile)' } catch { $refused = $_.Exception.Message -like '*changed outside*' }
if (!$refused -or (Read-Mo2SelectedProfile $ini) -cne $old) { throw 'Stale compare-and-set was not refused' }
$refused = $false
try { $null = Get-Mo2SelectedProfileField "[General]`nselected_profile=x`nselected_profile=y`n" } catch { $refused = $true }
if (!$refused) { throw 'Duplicate selection was accepted' }
'PASS: exact field patch, Qt escape, field-only restoration, stale/duplicate refusal'
