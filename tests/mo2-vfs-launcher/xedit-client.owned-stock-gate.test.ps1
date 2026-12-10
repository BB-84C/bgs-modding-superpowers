param([Parameter(Mandatory)][string]$ArtifactRoot)
# The owned Stock launcher used to refuse whenever ANY editor or game was running
# on the machine. Two editors only conflict when they hold the same Data tree or
# the same plugin roster, so the gate resolves each candidate's target instead of
# matching a process name. This proves the resolver, not the process table.
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($ArtifactRoot)
if (-not $IsWindows -or -not [IO.Directory]::Exists($root) -or $root -notmatch '[\\/]\.dsh[\\/]artifacts[\\/]') { throw 'Use an existing private workspace artifact directory on Windows' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $repo 'tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1')
. (Join-Path $repo 'tools/mo2-vfs-launcher/lib/xedit-client.owned.ps1')

function Assert($Condition, [string]$Message) { if (-not $Condition) { throw $Message } }

$targetData = 'B:\SteamLibrary\steamapps\common\Skyrim Special Edition\Data'
$targetPlugins = 'D:\RE\.dsh\artifacts\probe\plugins.txt'
function Proc([string]$name, [long]$processId, [string]$commandLine, [string]$executablePath = '') {
    return [pscustomobject]@{ Name = $name; ProcessId = $processId; CommandLine = $commandLine; ExecutablePath = $executablePath }
}

$cases = @(
    @{ label = 'other-game editor with its own Data'; expect = 0; processes = @(
        Proc 'SSEEdit.exe' 101 '-D:C:\softwares\TES Skyrim JL V3\Mod Organizer 2\Stock Game\Skyrim Special Edition\Data\ -P:C:\x\plugins.txt') }
    @{ label = 'unrelated process names are ignored'; expect = 0; processes = @(
        Proc 'notepad.exe' 102 '-D:B:\SteamLibrary\steamapps\common\Skyrim Special Edition\Data\') }
    @{ label = 'same Data via quoted -D: is a conflict'; expect = 1; processes = @(
        Proc 'SSEEdit64.exe' 103 '-D:"B:\SteamLibrary\steamapps\common\Skyrim Special Edition\Data\" -P:C:\x\p.txt') }
    @{ label = 'same Data via whole-quoted -D: token is a conflict'; expect = 1; processes = @(
        Proc 'SSEEdit64.exe' 111 '"-D:B:\SteamLibrary\steamapps\common\Skyrim Special Edition\Data\" -P:C:\x\p.txt') }
    @{ label = 'same Data with different case and slashes is a conflict'; expect = 1; processes = @(
        Proc 'SF1Edit64.exe' 104 '-D:"b:/SteamLibrary/steamapps/common/skyrim special edition/Data\"') }
    @{ label = 'same Data inferred from a game executable is a conflict'; expect = 1; processes = @(
        Proc 'SkyrimSE.exe' 105 '' 'B:\SteamLibrary\steamapps\common\Skyrim Special Edition\SkyrimSE.exe') }
    @{ label = 'same plugin roster is a conflict'; expect = 1; processes = @(
        Proc 'SSEEdit.exe' 106 ('-D:C:\other\Data\ -P:' + $targetPlugins)) }
    @{ label = 'same game install, other Data tree, other roster is allowed'; expect = 0; processes = @(
        Proc 'SSEEdit.exe' 107 '-D:B:\SteamLibrary\steamapps\common\Skyrim Special Edition\Data.bak\ -P:C:\y\p.txt'
        Proc 'CreationKit.exe' 108 '' 'D:\Starfield MO2\tools\CreationKit\CreationKit.exe') }
    @{ label = 'two conflicts are all reported'; expect = 2; processes = @(
        Proc 'SSEEdit.exe' 109 ('-D:"' + $targetData + '\"')
        Proc 'SSEEdit64.exe' 110 ('-P:' + $targetPlugins)) }
)

$evidence = @()
foreach ($case in $cases) {
    $found = @(Resolve-XeditClientOwnedStockConflict -Processes $case.processes -DataPath $targetData -PluginsFile $targetPlugins)
    Assert ($found.Count -eq $case.expect) ("{0}: expected {1} conflict(s), got {2} ({3})" -f $case.label, $case.expect, $found.Count, ($found -join ' | '))
    $evidence += [ordered]@{ case = $case.label; conflicts = $found.Count; detail = $found }
}
# Empty/absent inputs must stay closed, not silently allow.
Assert (@(Resolve-XeditClientOwnedStockConflict -Processes @() -DataPath $targetData -PluginsFile $targetPlugins).Count -eq 0) 'no processes must be allowed'
Assert (@(Resolve-XeditClientOwnedStockConflict -Processes @($null) -DataPath $targetData -PluginsFile $targetPlugins).Count -eq 0) 'null row must be ignored'
ConvertTo-Json -InputObject @($evidence) | Set-Content -LiteralPath (Join-Path $root 'stock-gate-proof.json') -Encoding utf8
'owned Stock conflict gate scopes to Data directory and plugin roster'
