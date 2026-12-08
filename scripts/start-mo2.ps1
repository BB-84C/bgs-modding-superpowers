<#
.SYNOPSIS
Starts MO2 with a visible GUI window so the user can see and interact with it.

.DESCRIPTION
Starts MO2 in a visible window. The default route starts the executable with
an explicit profile. On Windows with PowerShell 7+, -DesktopShortcut instead
uses the user's existing Shell Link and treats the profile as a readback check.

Only the default route offers to terminate a process with no main window.
The desktop route does not terminate or focus existing processes.

.PARAMETER MO2Root
Absolute path to the MO2 install root (contains ModOrganizer.exe). Required.

.PARAMETER Profile
Profile to activate on the default route (defaults to "Default"). Required
with -DesktopShortcut, where it asserts the actual profile without switching it.

.PARAMETER KillStale
Without prompting, terminate any existing MO2 process that has no visible
main window (zombie / background-launched MO2).

.PARAMETER WaitForWindowSeconds
Defaults to 30. On the default route, 0 skips the main-window wait.
With -DesktopShortcut, use 5 to 45 seconds for cold-start verification.

.PARAMETER DesktopShortcut
Open an existing Windows Shell Link only when -AllowColdLaunch is explicit.
Otherwise this mode verifies and attaches to the one running organizer only.
The link must have an empty argument list and an explicit MO2 working directory.
Profile is required and checked after observation; it is never passed to the link.

.PARAMETER AllowColdLaunch
Opt in to one desktop launch when no organizer exists. Requires a dedicated
DispatchReceipt file path. Do not clear a pending receipt merely after a timeout.

.PARAMETER DispatchReceipt
New absolute JSON path in an existing caller-owned directory. Required for
-DesktopShortcut -AllowColdLaunch; the receipt marks intent, not success.

.PARAMETER ExpectedPid
Optional attach-only pin. Supply it together with -ExpectedBirthFileTime.

.PARAMETER ExpectedBirthFileTime
Exact Windows creation FILETIME of the existing process, in decimal.

.EXAMPLE
.\scripts\start-mo2.ps1 -MO2Root 'D:\ModOrganizer2'

.EXAMPLE
.\scripts\start-mo2.ps1 -MO2Root 'D:\ModOrganizer2' -Profile 'Default' -DesktopShortcut 'C:\Path\To\MO2.lnk'
Verifies the existing process and profile without launching or bringing it forward.

.EXAMPLE
.\scripts\start-mo2.ps1 -MO2Root 'D:\ModOrganizer2' -Profile 'Default' -DesktopShortcut 'C:\Path\To\MO2.lnk' -AllowColdLaunch -DispatchReceipt 'D:\MyLaunchReceipts\mo2-start-01.json'
Uses the shortcut once if no organizer exists, then verifies the new owner.
#>
param(
    [Parameter(Mandatory = $true)]
    [string]$MO2Root,
    [string]$Profile = "Default",
    [switch]$KillStale,
    [int]$WaitForWindowSeconds = 30,
    [string]$DesktopShortcut,
    [switch]$AllowColdLaunch,
    [string]$DispatchReceipt,
    [int]$ExpectedPid,
    [string]$ExpectedBirthFileTime
)

$ErrorActionPreference = "Stop"

# Shortcut mode is deliberately before legacy stale-process handling.
# The shortcut supplies argv and Start in. Profile is only a live assertion.
$desktopOptions = @('AllowColdLaunch', 'DispatchReceipt', 'ExpectedPid', 'ExpectedBirthFileTime')
if ($PSBoundParameters.ContainsKey('DesktopShortcut')) {
    if ([string]::IsNullOrWhiteSpace($DesktopShortcut)) {
        throw 'DesktopShortcut must name an existing Shell Link; it cannot be blank.'
    }
    if ($PSBoundParameters.ContainsKey('KillStale') -or !$PSBoundParameters.ContainsKey('Profile')) {
        throw 'DesktopShortcut requires an explicit expected -Profile and does not accept -KillStale.'
    }
    if (!$AllowColdLaunch -and $PSBoundParameters.ContainsKey('DispatchReceipt')) {
        throw 'DispatchReceipt requires -AllowColdLaunch.'
    }
    $desktopArgs = @{
        MO2Root = $MO2Root
        DesktopShortcut = $DesktopShortcut
        ExpectedProfile = $Profile
        WaitSeconds = $WaitForWindowSeconds
    }
    foreach ($option in $desktopOptions) {
        if ($PSBoundParameters.ContainsKey($option)) { $desktopArgs[$option] = $PSBoundParameters[$option] }
    }
    & (Join-Path $PSScriptRoot 'start-mo2-desktop.ps1') @desktopArgs
    return
}
foreach ($option in $desktopOptions) {
    if ($PSBoundParameters.ContainsKey($option)) { throw "-$option requires -DesktopShortcut." }
}

# --- Validate -------------------------------------------------------------

$resolvedRoot = (Resolve-Path -Path $MO2Root -ErrorAction Stop).Path
$mo2Exe = Join-Path $resolvedRoot "ModOrganizer.exe"
if (-not (Test-Path $mo2Exe -PathType Leaf)) {
    throw "MO2 root does not contain ModOrganizer.exe: $resolvedRoot"
}

$profilesDir = Join-Path $resolvedRoot ("profiles\" + $Profile)
if (-not (Test-Path $profilesDir -PathType Container)) {
    throw "MO2 profile '$Profile' not found at $profilesDir. Use -Profile <name> to specify another, or initialize the profile in MO2 first."
}

# --- Detect existing MO2 processes ----------------------------------------

$existingProcs = @(Get-Process -Name "ModOrganizer" -ErrorAction SilentlyContinue)
$visibleProcs = @($existingProcs | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero })
$zombieProcs = @($existingProcs | Where-Object { $_.MainWindowHandle -eq [IntPtr]::Zero })

Write-Host ""
Write-Host "bgs-modding-superpowers: start MO2"
Write-Host "  MO2 root:  $resolvedRoot"
Write-Host "  Profile:   $Profile"
Write-Host ""

if ($visibleProcs.Count -gt 0) {
    Write-Host "[INFO] A visible MO2 is already running:" -ForegroundColor Yellow
    foreach ($p in $visibleProcs) {
        Write-Host ("       PID {0}  Window: '{1}'  Started: {2}" -f $p.Id, $p.MainWindowTitle, $p.StartTime)
    }
    Write-Host "Not launching a new one. Bring it to the foreground or exit it first if you need a fresh start."
    return
}

if ($zombieProcs.Count -gt 0) {
    Write-Host "[WARN] Found $($zombieProcs.Count) zombie MO2 process(es) (running but no GUI window):" -ForegroundColor Yellow
    foreach ($p in $zombieProcs) {
        Write-Host ("       PID {0}  Started: {1}" -f $p.Id, $p.StartTime)
    }
    Write-Host "These are usually from a previous botched background launch and must be terminated before"
    Write-Host "a new MO2 can start cleanly (only one MO2 per instance)."
    Write-Host ""
    if ($KillStale) {
        foreach ($p in $zombieProcs) {
            Write-Host ("  Killing zombie PID {0}..." -f $p.Id)
            Stop-Process -Id $p.Id -Force
        }
        Start-Sleep -Seconds 1
    } else {
        $reply = Read-Host "Kill the zombie process(es) and continue? [y/N]"
        if ($reply -notmatch '^[yY]') {
            Write-Host "Aborted. Re-run with -KillStale to skip the prompt." -ForegroundColor Red
            return
        }
        foreach ($p in $zombieProcs) {
            Write-Host ("  Killing zombie PID {0}..." -f $p.Id)
            Stop-Process -Id $p.Id -Force
        }
        Start-Sleep -Seconds 1
    }
}

# --- Launch MO2 visibly ---------------------------------------------------

# MO2 accepts -p <profile> to activate a profile on launch. Use Start-Process
# with -WindowStyle Normal so the GUI is visible AND the launcher process is
# fully detached (we do not block waiting for MO2 to exit).
$arguments = @("-p", $Profile)

Write-Host ""
Write-Host "Launching MO2 (visible GUI)..."
Write-Host "  Command: `"$mo2Exe`" $($arguments -join ' ')"
$proc = Start-Process -FilePath $mo2Exe -ArgumentList $arguments -WindowStyle Normal -PassThru
Write-Host ("  Started PID: {0}" -f $proc.Id)

# --- Wait for main window to appear ---------------------------------------

if ($WaitForWindowSeconds -gt 0) {
    Write-Host "Waiting up to ${WaitForWindowSeconds}s for the MO2 main window..."
    $deadline = (Get-Date).AddSeconds($WaitForWindowSeconds)
    $windowSeen = $false
    while ((Get-Date) -lt $deadline) {
        $live = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
        if (-not $live) {
            Write-Host "[ERROR] MO2 process exited unexpectedly before showing a window." -ForegroundColor Red
            return
        }
        $live.Refresh()
        if ($live.MainWindowHandle -ne [IntPtr]::Zero) {
            $windowSeen = $true
            Write-Host ("  Window appeared after {0:F1}s: '{1}'" -f (((Get-Date) - $live.StartTime).TotalSeconds), $live.MainWindowTitle)
            break
        }
        Start-Sleep -Milliseconds 500
    }
    if (-not $windowSeen) {
        Write-Host "[WARN] MO2 process is running (PID $($proc.Id)) but no window appeared within ${WaitForWindowSeconds}s." -ForegroundColor Yellow
        Write-Host "       Check the taskbar / system tray, or use Task Manager to confirm state."
    }
}

Write-Host ""
Write-Host "[OK] MO2 launched. Bootstrap runtime files will appear at:" -ForegroundColor Green
Write-Host ("     {0}\plugins\Mo2AgentControl\bootstrap\runtime\" -f $resolvedRoot)
Write-Host "Once status.json reports state='ok' there, the agent's xEdit MCP can drive xEdit."
