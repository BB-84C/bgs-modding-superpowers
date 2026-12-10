#requires -Version 7.0
<#
.SYNOPSIS
Attaches to a verified existing MO2, or explicitly opens the user's original Windows shortcut once.
.DESCRIPTION
Cold start is opt-in. Profile is an assertion, not an argument or a request to change profiles.
No environment overrides, elevation, process cleanup, focus changes, or xEdit dispatch.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$MO2Root,
    [Parameter(Mandatory)][string]$DesktopShortcut,
    [Parameter(Mandatory)][string]$ExpectedProfile,
    [int]$ExpectedPid,
    [string]$ExpectedBirthFileTime,
    [switch]$AllowColdLaunch,
    [string]$DispatchReceipt,
    [ValidateRange(5,45)][int]$WaitSeconds=20
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
if(!$IsWindows){throw 'Windows desktop required.'}
$pinPid=$PSBoundParameters.ContainsKey('ExpectedPid')
$pinBirth=$PSBoundParameters.ContainsKey('ExpectedBirthFileTime')
if($pinPid -ne $pinBirth -or ($pinPid -and ($ExpectedPid -le 0 -or $ExpectedBirthFileTime -notmatch '^\d{17,19}$'))){throw 'Pass a positive ExpectedPid and exact ExpectedBirthFileTime together.'}
if($AllowColdLaunch -and ($pinPid -or [string]::IsNullOrWhiteSpace($DispatchReceipt))){throw 'Cold dispatch requires a stable DispatchReceipt and no existing-epoch pin.'}
if(!$AllowColdLaunch -and $PSBoundParameters.ContainsKey('DispatchReceipt')){throw 'DispatchReceipt requires -AllowColdLaunch.'}
if($ExpectedProfile -match '[<>:"/\\|?*\x00-\x1f]' -or $ExpectedProfile -in '.', '..' -or $ExpectedProfile.TrimEnd(' ','.') -cne $ExpectedProfile){throw 'ExpectedProfile must be a valid single profile name.'}

function Get-Physical([string]$Path,[bool]$Directory){
    if(![IO.Path]::IsPathFullyQualified($Path) -or $Path -notmatch '^[A-Za-z]:[\\/]'){throw "Expected an absolute local path: $Path"}
    $full=[IO.Path]::GetFullPath($Path)
    for($p=$full;$p;$p=[IO.Path]::GetDirectoryName($p)){
        if([int][IO.File]::GetAttributes($p)-band 0x441400){throw "Unexpected reparse/offline path: $p"}
    }
    $item=Get-Item -LiteralPath $full -Force
    if($item.PSIsContainer -ne $Directory){throw "Wrong path type: $full"}
    return $item.FullName
}
function Same-Path([string]$a,[string]$b){[string]::Equals($a,$b,[StringComparison]::OrdinalIgnoreCase)}
$root=Get-Physical $MO2Root $true
$exe=Get-Physical (Join-Path $root 'ModOrganizer.exe') $false
$profileDir=Get-Physical (Join-Path $root "profiles\$ExpectedProfile") $true
$link=Get-Physical $DesktopShortcut $false
if([IO.Path]::GetExtension($link) -ine '.lnk'){throw 'The desktop entry must be a physical Shell Link (.lnk).'}
$linkHash=$null
function Confirm-Shortcut {
    $stream=[IO.File]::Open($link,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::Read)
    try{
        if($stream.Length -lt 76 -or $stream.Length -gt 65536){throw 'Unrecognized shortcut size.'}
        $bytes=[byte[]]::new([int]$stream.Length);$stream.ReadExactly($bytes,0,$bytes.Length)
        if([BitConverter]::ToUInt32($bytes,0) -ne 76 -or [Convert]::ToHexString($bytes[4..19]) -cne '0114020000000000C000000000000046' -or ([BitConverter]::ToUInt32($bytes,20) -band 0x2000)){throw 'Unexpected Shell Link header or RunAsUser flag.'}
        $record=(New-Object -ComObject WScript.Shell).CreateShortcut($link)
        if(!(Same-Path (Get-Physical $record.TargetPath $false) $exe) -or $record.Arguments -cne '' -or !(Same-Path (Get-Physical $record.WorkingDirectory $true) $root) -or $record.WindowStyle -ne 1){throw 'Shortcut changed: expected exact MO2, empty argv, Start in equal to install root, Normal window.'}
        return [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)).ToLowerInvariant()
    } finally {$stream.Dispose()}
}
$linkHash=Confirm-Shortcut
$session=(Get-Process -Id $PID).SessionId
function Get-Owners {
    # CIM absence must be a successful inventory, not a hidden AccessDenied.
    @(Get-CimInstance Win32_Process -Filter "Name='ModOrganizer.exe'" -Property ProcessId,ParentProcessId,CreationDate,SessionId,ExecutablePath,CommandLine -OperationTimeoutSec 3)
}
function Read-Owner($row,[string]$Disposition){
    if(!$row.ExecutablePath -or !(Same-Path $row.ExecutablePath $exe) -or [int]$row.SessionId -ne $session){throw 'A different/unknown organizer owns the live slot; nothing was started or switched.'}
    $owner=Get-Process -Id $row.ProcessId
    try{
        $null=$owner.SafeHandle
        $birth=$owner.StartTime.ToUniversalTime().ToFileTimeUtc().ToString()
        if($owner.HasExited -or !(Same-Path $owner.Path $exe) -or [math]::Abs([long]$birth-$row.CreationDate.ToUniversalTime().ToFileTimeUtc()) -gt 10 -or ($ExpectedPid -and ($owner.Id -ne $ExpectedPid -or $birth -cne $ExpectedBirthFileTime))){throw 'Exact image/epoch changed.'}
        if(!$owner.MainWindowHandle.ToInt64()){throw 'Live organizer has no verified window yet; re-observe without starting again.'}
        # Query only native profile ValuePattern; do not activate or focus a window.
        Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes,WindowsBase
        $ui=[Windows.Automation.AutomationElement];$top=$ui::FromHandle($owner.MainWindowHandle)
        if($top.Current.ProcessId -ne $owner.Id){throw 'Window is not owned by the observed process.'}
        $type=[Windows.Automation.PropertyCondition]::new($ui::ControlTypeProperty,[Windows.Automation.ControlType]::ComboBox)
        $profiles=@(foreach($box in $top.FindAll([Windows.Automation.TreeScope]::Descendants,$type)){
            if($box.Current.ProcessId -ne $owner.Id -or $box.Current.AutomationId -notmatch '(?:^|\.)profileBox$'){continue}
            $value=$null;if($box.TryGetCurrentPattern([Windows.Automation.ValuePattern]::Pattern,[ref]$value)){$value.Current.Value}
        })
        if($profiles.Count -ne 1 -or $profiles[0] -cne $ExpectedProfile){throw 'Current live profile could not be verified or differs; no profile switch or launch.'}
        $owner.Refresh();$after=@(Get-Owners)
        if($owner.HasExited -or $owner.StartTime.ToUniversalTime().ToFileTimeUtc().ToString() -cne $birth -or $after.Count -ne 1 -or $after[0].ProcessId -ne $owner.Id -or !(Same-Path $after[0].ExecutablePath $exe) -or $after[0].CreationDate -ne $row.CreationDate){throw 'Owner changed during observation.'}
        [ordered]@{state=$Disposition;openedShortcut=($Disposition -eq 'desktop_launch_verified');pid=$owner.Id;birthFileTime=$birth;image=$owner.Path;session=$session;parentPid=[int]$row.ParentProcessId;actualProfile=$profiles[0];profileSource='same-epoch native UIA profileBox (not broker or VFS)';shortcut=$link;shortcutSHA256=$linkHash;shortcutArguments='';shortcutStartIn=$root;expectedProfilePath=$profileDir}
    }finally{$owner.Dispose()}
}

# Serialize cooperating launchers; a manual race still needs exact post-dispatch readback.
$mutex=[Threading.Mutex]::new($false,'Global\BGS.MO2.DesktopOpening.v1');$locked=$false
try{
    try{$locked=$mutex.WaitOne(0)}catch [Threading.AbandonedMutexException]{$locked=$true;throw 'Prior launcher did not finish cleanly. Re-observe without dispatch.'}
    if(!$locked){throw 'Another launch is in progress. Nothing dispatched.'}
    $owners=@(Get-Owners)
    if($owners.Count -gt 1){throw 'Multiple organizer processes exist; no launch or reuse.'}
    if($owners.Count -eq 1){Read-Owner $owners[0] 'attached_existing';return}
    if(!$AllowColdLaunch){throw 'No organizer is running. No launch was requested; coordinate one cold dispatch.'}

    $receipt=[IO.Path]::GetFullPath($DispatchReceipt);$recordDir=Get-Physical ([IO.Path]::GetDirectoryName($receipt)) $true
    if(![IO.Path]::IsPathFullyQualified($DispatchReceipt) -or [IO.Path]::GetExtension($receipt) -ine '.json' -or [IO.Path]::GetFileName($receipt) -notmatch '^[A-Za-z0-9][A-Za-z0-9_-]*\.json$' -or (Same-Path $recordDir $root) -or $recordDir.StartsWith($root.TrimEnd('\')+'\',[StringComparison]::OrdinalIgnoreCase) -or (Same-Path $recordDir ([IO.Path]::GetPathRoot($recordDir))) -or (Same-Path $recordDir ([IO.Path]::GetDirectoryName($link)))){throw 'Choose a dedicated launch receipt outside the install, desktop, or drive root.'}
    if(Test-Path -LiteralPath $receipt){throw 'A dispatch receipt already exists. Re-observe, do not resend an ambiguous launch.'}
    $sh=New-Object -ComObject Shell.Application;$hwnd=0;$desktop=$sh.Windows().FindWindowSW(0,0,8,[ref]$hwnd,1)
    if(!$desktop){throw 'No interactive Explorer desktop broker; no direct-launch fallback.'}
    $app=$desktop.Document.Application
    if(!$app -or (Confirm-Shortcut) -cne $linkHash -or @(Get-Owners).Count){throw 'Owner or shortcut changed before launch; nothing dispatched.'}
    # Durable dispatch intent before the only ShellExecute. It is not a readiness receipt.
    $before=[DateTime]::UtcNow
    $bytes=[Text.Encoding]::UTF8.GetBytes((@{state='dispatch_pending_or_submitted';utc=$before.ToString('O');target=$exe;shortcut=$link;shortcutSHA256=$linkHash}|ConvertTo-Json -Compress))
    $file=[IO.File]::Open($receipt,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read)
    try{$file.Write($bytes);$file.Flush($true)}finally{$file.Dispose()}
    $app.ShellExecute($link,'',$root,'open',1)

    $deadline=$before.AddSeconds($WaitSeconds);$last='new process not found'
    do {
        $owners=@(Get-Owners)
        if($owners.Count -gt 1){throw "After dispatch: multiple owners. Verify only; do not resend. Receipt: $receipt"}
        if($owners.Count -eq 1){
            $row=$owners[0];if(!$row.ExecutablePath -or !(Same-Path $row.ExecutablePath $exe) -or $row.CreationDate.ToUniversalTime() -lt $before){throw "After dispatch: unexpected/existing owner. Do not resend. Receipt: $receipt"}
            $parent=Get-CimInstance Win32_Process -Filter "ProcessId=$([int]$row.ParentProcessId)" -Property ExecutablePath,SessionId,CreationDate -OperationTimeoutSec 3
            if(!$parent -or !(Same-Path $parent.ExecutablePath (Join-Path $env:WINDIR 'explorer.exe')) -or $parent.SessionId -ne $row.SessionId -or $parent.CreationDate -gt $row.CreationDate -or $row.CommandLine -inotmatch ('^(?:"'+[regex]::Escape($exe)+'"|'+[regex]::Escape($exe)+')\s*$')){throw "After dispatch: Explorer ancestry / empty args not evidenced. Do not resend. Receipt: $receipt"}
            try{Read-Owner $row 'desktop_launch_verified';return}catch{$last=$_.Exception.Message}
        }
        Start-Sleep -Milliseconds 250
    }while([DateTime]::UtcNow -lt $deadline)
    throw "Dispatch not verified: $last; re-observe without relaunch. Receipt: $receipt"
}finally{if($locked){$mutex.ReleaseMutex()};$mutex.Dispose()}
