# Test-only: never calls process launch. Uses candidate-owned fixture roots.
param([Parameter(Mandatory)][string]$Scratch)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../lib/xedit-client.launch.ps1')
$fixtures=Join-Path $Scratch 'MO2 Profiles 325'
$default=Join-Path $fixtures 'profiles/Same Name';$custom=Join-Path $fixtures 'New Profiles/Same Name'
$null=New-Item -ItemType Directory -Force -Path $default,$custom
$old=Join-Path $default 'plugins.txt';$new=Join-Path $custom 'plugins.txt';$ini=Join-Path $fixtures 'ModOrganizer.ini'
[IO.File]::WriteAllText($old,'*Old.esm');[IO.File]::WriteAllText($new,'*New.esm')
[IO.File]::WriteAllText($ini,"[Settings]`nprofiles_directory=%BASE_DIR%/New Profiles`n")
$p=Get-XeditClientResolvedPluginSource @{} 'SkyrimSE' 'Same Name' $fixtures
if($null -ne $p -and ($p.PluginLines -join ',') -ne '*New.esm'){throw 'Same-name stale default profile used'}
if($null -eq $p){"custom=refused-without-explicit-list"}else{"custom=config-resolved"}
$p=Get-XeditClientResolvedPluginSource @{'--plugins-file'=$new} 'SkyrimSE' 'Same Name' $fixtures
if(($p.PluginLines -join ',') -ne '*New.esm'){throw 'Explicit list did not override custom profile discovery'}
[IO.File]::WriteAllText($ini,"[Settings]`nprofiles_directory=%BASE_DIR%/profiles`n")
$p=Get-XeditClientResolvedPluginSource @{} 'SkyrimSE' 'Same Name' $fixtures
if(($p.PluginLines -join ',') -ne '*Old.esm'){throw 'Default profiles directory regressed'}
[IO.File]::WriteAllText($ini,"[Settings]`nbase_directory=C:/Some Custom Base`n")
$p=Get-XeditClientResolvedPluginSource @{} 'SkyrimSE' 'Same Name' $fixtures
if($null -ne $p){throw 'Custom base directory silently used old portable default'}
"PROFILE325_GREEN"
