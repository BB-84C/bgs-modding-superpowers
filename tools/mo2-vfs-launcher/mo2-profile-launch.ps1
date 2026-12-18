#requires -Version 7.0
# Host-configured canonical desktop launcher; both MCP servers use this transaction.
[CmdletBinding()]
param(
    [ValidateSet('Switch','Ensure','Worker','Abort','Commit')][string]$Action = 'Ensure',
    [string]$Mo2Root,
    [string]$Profile,
    [ValidateSet('yes','no')][string]$Restore = 'yes',
    [ValidatePattern('^[0-9a-f]{32}$')][string]$Token
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'lib/mo2-profile-ini.ps1')

function Write-JsonFile($Path, $Value) {
    $temp = "$Path.new"
    [IO.File]::WriteAllText($temp, ($Value | ConvertTo-Json -Depth 12 -Compress))
    [IO.File]::Move($temp, $Path, $true)
}
function Read-JsonFile($Path) { (Get-Content -LiteralPath $Path -Raw -Encoding utf8) | ConvertFrom-Json }
function Emit($Value) { $Value | ConvertTo-Json -Depth 12 -Compress }
function Get-Organizers {
    @(Get-CimInstance Win32_Process -Filter "Name='ModOrganizer.exe'" -Property ProcessId, ExecutablePath, CreationDate -OperationTimeoutSec 8)
}
function Pin-Organizer($Row, $Exe) {
    if (!$Row.ExecutablePath -or $Row.ExecutablePath -ine $Exe) { throw 'Another MO2 instance is running; refusing lifecycle changes' }
    $p = [Diagnostics.Process]::GetProcessById([int]$Row.ProcessId)
    try {
        $null = $p.SafeHandle
        # CIM time has microsecond precision; Process.StartTime is FILETIME.
        if ($p.HasExited -or $p.Path -ine $Exe -or [math]::Abs(($p.StartTime.ToUniversalTime() - $Row.CreationDate.ToUniversalTime()).Ticks) -gt 10) {
            throw 'MO2 process identity changed during lookup'
        }
        return $p
    } catch { $p.Dispose(); throw }
}
function Request-NormalClose($Process) {
    if ($Process.HasExited) { return $true }
    $Process.Refresh()
    if (!$Process.CloseMainWindow()) { return $false }
    return $Process.WaitForExit(15000)
}
function Invoke-Slot([string]$Verb, [string]$Holder) {
    $extra = if ($Verb -eq 'acquire') { @('--minutes', '480', '--note', 'Managed MO2 profile launch') } else { @() }
    $PSNativeCommandUseErrorActionPreference = $false
    # A reader can briefly deny Delete sharing on the Windows lease file.
    # Retrying through the holder-checked API is safe; do not force release,
    # retry another owner's refusal, or re-acquire after a failed release.
    $delays = if ($Verb -eq 'release') { @(100, 200, 400, 800) } else { @() }
    for ($attempt = 1; ; $attempt++) {
        try {
            $output = & python -B $slot $Verb mo2 --holder $Holder @extra 2>&1
            $code = $LASTEXITCODE
            $detail = $output -join ' '
        } catch {
            $code = -1
            $detail = $_.Exception.Message
        }
        if ($code -eq 0) {
            if ($Verb -eq 'release') { return @{released=$true; attempts=$attempt; error=$null} }
            return
        }
        if ($attempt -le $delays.Count -and $code -eq 1 -and $detail -match '\[WinError 32\]') {
            Start-Sleep -Milliseconds $delays[$attempt - 1]
            continue
        }
        $message = "MO2 slot $Verb failed (exit $code): $detail"
        if ($Verb -eq 'release') { return @{released=$false; attempts=$attempt; error=$message} }
        throw $message
    }
}

try {
    if (!$IsWindows) { throw 'Canonical MO2 desktop launch requires Windows' }
    $launcher = $env:BGS_MO2_DESKTOP_LAUNCHER
    $state = $env:BGS_MO2_PROFILE_STATE_DIR
    if (!$launcher -or ![IO.Path]::IsPathFullyQualified($launcher) -or !(Test-Path -LiteralPath $launcher -PathType Leaf) -or
        !$state -or ![IO.Path]::IsPathFullyQualified($state) -or !(Test-Path -LiteralPath $state -PathType Container)) {
        throw 'Set host BGS_MO2_DESKTOP_LAUNCHER (canonical mo2-launch.ps1) and BGS_MO2_PROFILE_STATE_DIR (existing private state directory)'
    }
    $slot = Join-Path (Split-Path -LiteralPath $launcher) 'live-slot.py'
    if (!(Test-Path -LiteralPath $slot -PathType Leaf)) { throw 'Canonical launcher must have its live-slot.py beside it' }
    if ($Action -notin @('Worker','Abort','Commit')) { $Token = [guid]::NewGuid().ToString('N') }
    if (!$Token) { throw 'Profile lease token required' }
    $dir = Join-Path $state $Token
    $requestFile = Join-Path $dir 'request.json'
    $readyFile = Join-Path $dir 'ready.json'
    $doneFile = Join-Path $dir 'done.json'
    $abortFile = Join-Path $dir 'abort'
    $commitFile = Join-Path $dir 'commit'

    if ($Action -in @('Abort','Commit')) {
        if (!(Test-Path -LiteralPath $requestFile -PathType Leaf)) { throw 'Unknown MO2 profile lease token' }
        if ($Action -eq 'Commit') {
            if ((Test-Path -LiteralPath $doneFile) -or !(Read-JsonFile $readyFile).ok) { throw 'MO2 profile lease is no longer active' }
            [IO.File]::WriteAllText($commitFile, '')
            Emit @{ok=$true}; exit 0
        }
        [IO.File]::WriteAllText($abortFile, '')
        $deadline = [datetime]::UtcNow.AddSeconds(20)
        while (!(Test-Path -LiteralPath $doneFile) -and [datetime]::UtcNow -lt $deadline) { Start-Sleep -Milliseconds 250 }
        if (Test-Path -LiteralPath $doneFile) { Emit (Read-JsonFile $doneFile); exit 0 }
        Emit @{ok=$false; restoration='pending_until_exit'; leaseToken=$Token; error='Owned MO2 has not exited; the lease stays held until normal exit'}
        exit 0
    }

    if ($Action -ne 'Worker') {
        if ([string]::IsNullOrWhiteSpace($Profile) -or $Profile -cne $Profile.Trim() -or $Profile -match '[\x00-\x1f<>:"/\\|?*]' -or $Profile.EndsWith('.')) { throw 'Invalid MO2 profile name' }
        if (!$Mo2Root -or ![IO.Path]::IsPathFullyQualified($Mo2Root)) { throw 'MO2 root must be fully qualified' }
        $root = (Get-Item -LiteralPath $Mo2Root).FullName
        $null = [IO.Directory]::CreateDirectory($dir)
        Write-JsonFile $requestFile @{ root=$root; profile=$Profile; restore=$Restore; action=$Action }
        $psExe = (Get-Process -Id $PID).Path
        # Explicitly decline HANDLE inheritance: redirecting the worker's own
        # stdio with Start-Process still leaked the MCP's inherited pipes.
        Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
public static class BgsMo2ProfileWorker {
    [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
    private struct Startup {
        public int Size;
        public string Reserved, Desktop, Title;
        public int X, Y, XSize, YSize, XChars, YChars, Fill, Flags;
        public short Show, ReservedLength;
        public IntPtr ReservedPtr, Input, Output, Error;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct ProcessInfo { public IntPtr Process, Thread; public int Pid, Tid; }
    [DllImport("kernel32.dll", ExactSpelling=true, CharSet=CharSet.Unicode, SetLastError=true)]
    private static extern bool CreateProcessW(string image, StringBuilder command, IntPtr pa, IntPtr ta,
        bool inheritHandles, uint flags, IntPtr env, string cwd, ref Startup startup, out ProcessInfo info);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);
    public static int Start(string image, string script, string token) {
        var startup = new Startup { Size = Marshal.SizeOf<Startup>() };
        var cmd = new StringBuilder("\"" + image + "\" -NoProfile -NonInteractive -File \"" + script + "\" -Action Worker -Token " + token);
        if (!CreateProcessW(image, cmd, IntPtr.Zero, IntPtr.Zero, false, 0x08000000, IntPtr.Zero, null, ref startup, out var info))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        CloseHandle(info.Thread);
        CloseHandle(info.Process);
        return info.Pid;
    }
}
'@
        $workerId = [BgsMo2ProfileWorker]::Start($psExe, $PSCommandPath, $Token)
        $watch = Get-Process -Id $workerId -ErrorAction SilentlyContinue
        try {
            $deadline = [datetime]::UtcNow.AddSeconds(195)
            while (!(Test-Path -LiteralPath $readyFile)) {
                if (!$watch -or $watch.HasExited -or [datetime]::UtcNow -ge $deadline) {
                    [IO.File]::WriteAllText($abortFile, '')
                    throw "MO2 startup supervisor did not return a receipt; see $dir (lease $Token)"
                }
                Start-Sleep -Milliseconds 200
            }
            Emit (Read-JsonFile $readyFile); exit 0
        } finally { if ($watch) { $watch.Dispose() } }
    }

    $request = Read-JsonFile $requestFile
    $holder = 'mo2-mcp-' + $Token.Substring(0,20)
    $ini = Join-Path $request.root 'ModOrganizer.ini'
    $exe = (Get-Item -LiteralPath (Join-Path $request.root 'ModOrganizer.exe')).FullName
    if ((Get-Item -LiteralPath $ini -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Refusing a reparse-point ModOrganizer.ini' }
    $held = $false; $ownsRun = $false; $original = $null; $desired = $null; $changed = $false
    $started = $null; $failure = $null; $launch = $null
    try {
        if ($request.action -eq 'Ensure') {
            $live = @(Get-Organizers)
            if ($live.Count -eq 1 -and $live[0].ExecutablePath -ieq $exe -and
                (ConvertFrom-Mo2ProfileValue (Read-Mo2SelectedProfile $ini)) -ceq $request.profile) {
                # Do not take responsibility for an already-running organizer. The
                # xEdit broker still independently requires the actual live profile.
                Write-JsonFile $readyFile @{ok=$true; reused=$true; pid=[int]$live[0].ProcessId; profile=$request.profile}
                return
            }
            if ($live.Count) { throw 'MO2 is already running with another target; close it or use mo2_switch_profile first' }
        }
        Invoke-Slot acquire $holder; $held=$true
        $renewAt = [datetime]::UtcNow.AddMinutes(30)
        $live = @(Get-Organizers)
        if ($live.Count) {
            if ($request.action -ne 'Switch' -or $live.Count -ne 1) { throw 'MO2 is already running; refusing to change the selected profile' }
            $old = Pin-Organizer $live[0] $exe
            try { if (!(Request-NormalClose $old)) { throw 'Existing MO2 did not close normally; no profile change made' } }
            finally { $old.Dispose() }
        }
        if (@(Get-Organizers).Count) { throw 'MO2 reappeared before the profile switch' }
        $original = Read-Mo2SelectedProfile $ini
        $desired = ConvertTo-Mo2ProfileByteArray $request.profile
        # Journal exact value before any mutation to enable recovery after host loss.
        Write-JsonFile (Join-Path $dir 'profile.json') @{ old=$original; intended=$desired; holder=$holder; root=$request.root }
        if ((ConvertFrom-Mo2ProfileValue $original) -cne $request.profile) {
            $changed = $true
            Set-Mo2SelectedProfile $ini $original $desired
        }
        if (Test-Path -LiteralPath $abortFile) { throw 'MO2 launch canceled before dispatch' }
        $started = [datetime]::UtcNow
        $raw = & pwsh -NoProfile -NonInteractive -File $launcher -Instance $request.root -Holder $holder -Minutes 480 -WaitSeconds 120 -Note 'Managed MO2 profile launch' 2>&1
        $launch = ($raw -join "`n") | ConvertFrom-Json
        if (!$launch.ok -or $launch.state -ne 'desktop_launch_verified') {
            throw "Canonical MO2 launch failed: $($launch.state) $($launch.error)"
        }
        $live = @(Get-Organizers)
        if ($live.Count -ne 1 -or $live[0].ProcessId -ne $launch.pid) { throw 'Canonical launch PID is not the sole live organizer' }
        $run = Pin-Organizer $live[0] $exe
        if ($run.StartTime.ToUniversalTime().ToFileTimeUtc().ToString() -cne [string]$launch.birthFileTime -or $run.StartTime.ToUniversalTime() -lt $started) {
            $run.Dispose(); throw 'Canonical launch process birth time did not match its receipt'
        }
        $ownsRun = $true
        Write-JsonFile $readyFile @{ok=$true; profile=$request.profile; previousProfile=(ConvertFrom-Mo2ProfileValue $original); pid=$run.Id; leaseToken=$Token; slotHolder=$holder; restoreOnExit=($request.restore -eq 'yes'); launch=$launch}
    } catch {
        $failure = $_.Exception.Message
        if ($started -and !$ownsRun) {
            # Failed startup may still own a modal window. Pin only the sole process
            # from this dispatch; never handle a foreign or unproven process.
            $live = @(Get-Organizers)
            if ($live.Count -eq 1 -and $live[0].ExecutablePath -ieq $exe -and $live[0].CreationDate.ToUniversalTime() -ge $started -and
                (!$launch.pid -or $live[0].ProcessId -eq $launch.pid)) {
                $run = Pin-Organizer $live[0] $exe; $ownsRun = $true
            }
        }
        if ($ownsRun) {
            Write-JsonFile $readyFile @{ok=$false; error=$failure; launch=$launch; pid=$run.Id; leaseToken=$Token; slotHolder=$holder; restoration='pending_until_exit'}
        }
    }

    if ($ownsRun) {
        try {
            $closeTried = $false
            while (!$run.HasExited) {
                if (!$closeTried -and ($failure -or (Test-Path -LiteralPath $abortFile))) {
                    $closeTried = $true
                    # A consequential modal is not accepted or killed. If closing
                    # is blocked, continue guarding the original PID until it exits.
                    try { $null = Request-NormalClose $run } catch { }
                }
                if ([datetime]::UtcNow -ge $renewAt) { Invoke-Slot acquire $holder; $renewAt = [datetime]::UtcNow.AddMinutes(30) }
                $null = $run.WaitForExit(1000)
            }
        } finally { $run.Dispose() }
    }
    $restoration = 'unchanged'
    if ($changed -and ($failure -or $request.restore -eq 'yes' -or !(Test-Path -LiteralPath $commitFile) -or (Test-Path -LiteralPath $abortFile))) {
        if (@(Get-Organizers).Count) { throw 'An organizer is still live; refusing to restore the INI until it exits' }
        $current = Read-Mo2SelectedProfile $ini
        # Qt may normalize its own escape spelling at shutdown. Accept only the
        # intended profile or the original exact value, never clobber a third one.
        if ($current -cne $original -and (ConvertFrom-Mo2ProfileValue $current) -cne $request.profile) {
            throw 'A different profile was selected independently; not overwriting it'
        }
        Set-Mo2SelectedProfile $ini $current $original
        $restoration = 'restored'
    } elseif ($changed) { $restoration = 'kept' }
    $release = if ($held) { Invoke-Slot release $holder } else { @{released=$false; attempts=0; error=$null} }
    $terminal = @{ok=(!$release.error); restoration=$restoration; slotReleased=$release.released;
        slotReleaseAttempts=$release.attempts; slotReleaseError=$release.error; slotHolder=$holder;
        leaseToken=$Token}
    if ($release.error) { $terminal.error = $release.error }
    Write-JsonFile $doneFile $terminal
    if (!(Test-Path -LiteralPath $readyFile)) {
        $ready = $terminal.Clone()
        $ready.ok = $false
        $ready.error = $failure
        $ready.launch = $launch
        Write-JsonFile $readyFile $ready
    }
    if ($release.error) { exit 1 }
} catch {
    $errorResult = @{ok=$false; error=$_.Exception.Message; leaseToken=$Token}
    if ($Action -eq 'Worker' -and $dir) {
        $errorResult.restoration = 'unconfirmed'
        Write-JsonFile $doneFile $errorResult
        if (!(Test-Path -LiteralPath $readyFile)) { Write-JsonFile $readyFile $errorResult }
    } else { Emit $errorResult }
    exit 1
}
