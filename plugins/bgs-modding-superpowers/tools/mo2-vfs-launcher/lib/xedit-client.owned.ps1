# Owner-attested Stock read-only lifecycle. Never use the legacy PID-only close helpers.

function Initialize-XeditClientOwnedNative {
    if (-not $IsWindows) { throw 'Owned lifecycle requires Windows' }
    if (-not ('XeditOwnedNative' -as [type])) {
        Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class XeditOwnedNative {
    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe, out uint pid);
}
'@
    }
}

function Get-XeditClientOwnedFullPath([string]$Path) {
    # A caller that pastes a Windows path often brings a wrapping quote, trailing
    # space or a doubled separator along ("<APPLICATIONS_ROOT>\...\Data\", '\"C:\...\Data\"').
    # Normalize those before the fully-qualified test instead of refusing a path
    # that is in fact absolute; the error still names what was rejected.
    $candidate = $Path
    if ($null -ne $candidate) {
        $candidate = $candidate.Trim()
        while ($candidate.Length -ge 2 -and (($candidate[0] -eq '"' -and $candidate[-1] -eq '"') -or ($candidate[0] -eq "'" -and $candidate[-1] -eq "'"))) {
            $candidate = $candidate.Substring(1, $candidate.Length - 2).Trim()
        }
    }
    if ([string]::IsNullOrWhiteSpace($candidate) -or -not [IO.Path]::IsPathFullyQualified($candidate) -or $candidate -match '[\x00-\x1f]') {
        $shown = if ([string]::IsNullOrWhiteSpace($Path)) { '<empty>' } elseif ($Path.Length -gt 160) { $Path.Substring(0, 160) + '...' } else { $Path }
        throw "Invalid owned lifecycle path (expected an absolute Windows path): '$shown'"
    }
    # Collapse doubled separators and mixed slashes before comparison; the identity
    # checks compare case-insensitively because Windows paths are case-insensitive.
    return [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($candidate.Replace('/', '\')))
}

function Assert-XeditClientOwnedNoFixtures {
    if (Get-ChildItem Env: | Where-Object Name -like 'MO2_CONTROL_PLANE_FAKE*') { throw 'Owned lifecycle does not accept broker fixtures' }
}

function Assert-XeditClientOwnerToken([string]$Token) {
    if ($Token -cnotmatch '^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$') { throw 'Invalid owner token' }
}

function Get-XeditClientOwnedSessionPath([string]$SessionId) {
    if ($SessionId -cnotmatch '^xedit-client-([0-9a-f]{32})$') { throw 'Invalid owned session id' }
    $sessionName = $Matches[1]
    $basePath = Get-XeditClientOwnedFullPath (Get-XeditClientSessionBasePath -TempPath $env:TEMP)
    if ($basePath -eq [IO.Path]::GetPathRoot($basePath)) { throw 'Unsafe owned session base' }
    return Join-Path $basePath $sessionName
}

function Get-XeditClientOwnedPluginLines([string]$Path, [string]$ExpectedHash) {
    if ($ExpectedHash -notmatch '^[0-9a-f]{64}$') { throw 'Invalid plugins SHA-256' }
    $bytes = [IO.File]::ReadAllBytes((Get-XeditClientOwnedFullPath $Path))
    $actual = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
    if ($actual -ine $ExpectedHash) { throw 'Owned launch plugin-list SHA-256 mismatch' }
    $text = [Text.UTF8Encoding]::new($false, $true).GetString($bytes).TrimStart([char]0xfeff)
    return Resolve-XeditClientPluginLinesFromValues -PluginLines ($text -split '\r?\n')
}

function Get-XeditClientOwnedProcessImagePath($Process, [int]$BudgetMs = 2000) {
    # Process.Start returns before the loader has published the main module, so the
    # first MainModule read can be empty even though the process is alive and correct.
    # Measured 2026-12-12 on the shared xEdit: one empty FileName at ~7 ms after Start,
    # readable again by ~12 ms (about one start in eight). The single unchecked read
    # used to turn that race into "Invalid owned lifecycle path ... '<empty>'" and a
    # refused launch, so retry inside a bounded identity budget instead.
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $last = 'no main module read'
    while ($true) {
        if ($Process.HasExited) { throw 'Cannot pin live process identity' }
        try {
            $image = $Process.MainModule.FileName
            if (-not [string]::IsNullOrWhiteSpace($image)) { return $image }
            $last = 'empty main module path'
        }
        catch { $last = $_.Exception.Message }
        if ($watch.ElapsedMilliseconds -ge $BudgetMs) { throw "Cannot pin live process identity: $last" }
        Start-Sleep -Milliseconds 25
    }
}

function Get-XeditClientOwnedProcessStartTicks($Process, [int]$BudgetMs = 2000) {
    # The same early-start window can make StartTime unreadable for a moment.
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $last = 'no start time read'
    while ($true) {
        if ($Process.HasExited) { throw 'Cannot pin live process identity' }
        try { return $Process.StartTime.ToUniversalTime().Ticks.ToString([Globalization.CultureInfo]::InvariantCulture) }
        catch { $last = $_.Exception.Message }
        if ($watch.ElapsedMilliseconds -ge $BudgetMs) { throw "Cannot pin live process identity: $last" }
        Start-Sleep -Milliseconds 25
    }
}

function Open-XeditClientOwnedProcess([int]$ProcessId, [string]$Image, [string]$CreatedTicks) {
    try { $process = [Diagnostics.Process]::GetProcessById($ProcessId) }
    catch [ArgumentException] { return $null }
    try {
        # Retain the original OS handle until the caller has finished inspecting
        # / waiting on it. Do not reacquire a process for the close or the wait.
        $null = $process.SafeHandle
        if ($process.HasExited) { throw 'Cannot pin live process identity' }
        $observedImage = Get-XeditClientOwnedFullPath (Get-XeditClientOwnedProcessImagePath $process)
        $observedTicks = Get-XeditClientOwnedProcessStartTicks $process
        if ($observedImage -ine $Image -or ($CreatedTicks -and $observedTicks -cne $CreatedTicks) -or $process.HasExited) {
            throw 'Owned process image/creation identity does not match'
        }
        return [pscustomobject]@{ Process = $process; CreatedTicks = $observedTicks }
    }
    catch { $process.Dispose(); throw }
}

function Get-XeditClientOwnedReplyMaxBytes {
    # Bounded reply cap for one owned pipe exchange. 64 MiB by default (the old
    # hard 4 MiB refused legitimate large conflict_status replies); hosts may
    # lower it for tests or raise it for bigger native answers.
    $default = 64MB
    $raw = $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES
    if ([string]::IsNullOrWhiteSpace($raw)) { return $default }
    $parsed = 0
    if (-not [int]::TryParse($raw, [ref]$parsed) -or $parsed -lt 4096 -or $parsed -gt (1024MB)) { return $default }
    return $parsed
}

function Invoke-XeditClientOwnedPipe {
    param([Diagnostics.Process]$Owner, [string]$PipeName, [string]$Json, [int]$TimeoutMs, [switch]$Line, [switch]$AsText, [long]$ReplyLimit = 0)
    Initialize-XeditClientOwnedNative
    if ($TimeoutMs -le 0 -or $Owner.HasExited) { throw 'identity_mismatch: No remaining verified pipe budget' }
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $client = [IO.Pipes.NamedPipeClientStream]::new('.', $PipeName, [IO.Pipes.PipeDirection]::InOut,
        [IO.Pipes.PipeOptions]::Asynchronous, [Security.Principal.TokenImpersonationLevel]::Identification)
    try {
        $client.Connect($TimeoutMs)
        [uint32]$serverPid = 0
        if (-not [XeditOwnedNative]::GetNamedPipeServerProcessId($client.SafePipeHandle, [ref]$serverPid) -or
            $serverPid -ne $Owner.Id -or $Owner.HasExited) { throw 'identity_mismatch: Named pipe is not owned by the pinned process' }
        if (-not $Line) { $client.ReadMode = [IO.Pipes.PipeTransmissionMode]::Message }
        else { $Json += "`n" }
        $remaining = $TimeoutMs - $watch.ElapsedMilliseconds
        if ($remaining -le 0) { throw 'Pipe identity verification used all remaining budget' }
        $deadline = [Threading.CancellationTokenSource]::new([int]$remaining)
        $output = [IO.MemoryStream]::new()
        try {
            $utf8 = [Text.UTF8Encoding]::new($false, $true)
            $bytes = $utf8.GetBytes($Json)
            $null = $client.WriteAsync($bytes, 0, $bytes.Length, $deadline.Token).GetAwaiter().GetResult()
            $buffer = [byte[]]::new(4096)
            while ($true) {
                $count = $client.ReadAsync($buffer, 0, $buffer.Length, $deadline.Token).GetAwaiter().GetResult()
                if ($count -le 0) { throw 'Incomplete verified pipe reply' }
                $replyLimit = if ($ReplyLimit -gt 0) { $ReplyLimit } else { Get-XeditClientOwnedReplyMaxBytes }
                if ($output.Length + $count -gt $replyLimit) {
                    throw ('reply_too_large:bytes=' + ($output.Length + $count) + ':limit=' + $replyLimit)
                }
                if ($Line) {
                    $newline = [Array]::IndexOf($buffer, [byte]10, 0, [int]$count)
                    if ($newline -ge 0) { $output.Write($buffer, 0, $newline); break }
                }
                $output.Write($buffer, 0, $count)
                if (-not $Line -and $client.IsMessageComplete) { break }
            }
            if ($Owner.HasExited) { throw 'identity_mismatch: Verified pipe owner exited before reply' }
            $replyText = $utf8.GetString($output.ToArray())
            if ($AsText) { return $replyText }
            return $replyText | ConvertFrom-Json -AsHashtable -ErrorAction Stop
        }
        finally { $output.Dispose(); $deadline.Dispose() }
    }
    finally { $client.Dispose() }
}

function Invoke-XeditClientOwnedDaemonCall([Diagnostics.Process]$Process, [string]$Command, [int]$TimeoutMs) {
    $request = @{ command = $Command; args = @{} } | ConvertTo-Json -Compress
    # Readiness probes are not user reads: a lowered read cap must not stop a launch.
    $reply = Invoke-XeditClientOwnedPipe -Owner $Process -PipeName "xedit-$($Process.Id)" -Json $request -TimeoutMs $TimeoutMs -ReplyLimit (64MB)
    if ($reply.command -cne $Command -or $reply.ok -isnot [bool] -or -not $reply.ok -or $reply.result -isnot [Collections.IDictionary]) {
        throw 'Verified xEdit pipe did not confirm this read-only probe'
    }
    return $reply.result
}

function Assert-XeditClientOwnedDaemon([Diagnostics.Process]$Process, [string]$DataPath, [string]$Mode, [int]$TimeoutMs, [switch]$RequireClean, [switch]$MutationConsent) {
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $describe = Invoke-XeditClientOwnedDaemonCall $Process 'system.describe' $TimeoutMs
    # An early describe can answer before it carries a Data path; say that plainly and
    # let the readiness loop retry instead of surfacing a bogus "<empty>" path refusal.
    if ([string]::IsNullOrWhiteSpace([string]$describe.dataPath)) { throw 'Native describe has no Data path yet' }
    if ($describe.gameMode -cne $Mode -or (Get-XeditClientOwnedFullPath $describe.dataPath) -ine $DataPath) { throw 'Native game mode/Data identity not confirmed' }
    $caps = Invoke-XeditClientOwnedDaemonCall $Process 'system.capabilities' ($TimeoutMs - $watch.ElapsedMilliseconds)
    foreach ($consent in @($caps.supports.elementsMutation.iKnowWhatImDoing, $caps.supports.scripts.execution.iKnowWhatImDoing)) {
        if ($consent -isnot [bool]) { throw 'Native mutation consent is unknown' }
        # Read-only Stock must prove consent is off; the explicit edit mode must prove it is on.
        if ($MutationConsent -and -not $consent) { throw 'Native mutation consent is disabled' }
        if (-not $MutationConsent -and $consent) { throw 'Native mutation consent is enabled or unknown' }
    }
    if ($RequireClean) {
        $dirty = Invoke-XeditClientOwnedDaemonCall $Process 'session.get_dirty_state' ($TimeoutMs - $watch.ElapsedMilliseconds)
        if ($dirty.dirty -isnot [bool] -or $dirty.dirty -or
            ($dirty.unsavedChangeCount -isnot [int] -and $dirty.unsavedChangeCount -isnot [long]) -or $dirty.unsavedChangeCount -ne 0 -or
            ($dirty.pendingShutdownCount -isnot [int] -and $dirty.pendingShutdownCount -isnot [long]) -or $dirty.pendingShutdownCount -ne 0 -or
            $dirty.dirtyFiles -isnot [array] -or $dirty.dirtyFiles.Count -ne 0 -or
            $dirty.pendingShutdownFiles -isnot [array] -or $dirty.pendingShutdownFiles.Count -ne 0) {
            throw 'Native dirty/pending state is not explicitly clean with zero pending saves'
        }
    }
}

function Write-XeditClientOwnerFields($Receipt, [string]$ReceiptPath) {
    Write-Host "owner-token: $($Receipt.ownerToken)"
    Write-Host "owner-receipt: $ReceiptPath"
    Write-Host "session-id: $($Receipt.sessionId)"
    Write-Host "owner-created-utc-ticks: $($Receipt.createdUtcTicks)"
    Write-Host "xedit-executable-path: $($Receipt.executablePath)"
    Write-Host "mo2-launch-id: $($Receipt.launchId)"
    Write-Host "xedit-pid: $($Receipt.pid)"
}

function Assert-XeditClientOwnedRegularPath([string]$Path) {
    $item = Get-Item -LiteralPath $Path -Force -ErrorAction Stop
    while ($null -ne $item) {
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Owned Stock does not follow reparse points' }
        if ($item -is [IO.FileInfo]) { $item = $item.Directory } else { $item = $item.Parent }
    }
}

function Get-XeditClientOwnedNormalizedPath([string]$Path) {
    if ([string]::IsNullOrWhiteSpace($Path)) { return $null }
    try { return [IO.Path]::GetFullPath($Path).TrimEnd('\', '/').ToLowerInvariant() } catch { return $null }
}

function Get-XeditClientOwnedSwitchValue([string]$CommandLine, [string]$Letter) {
    # Read a -X:value switch without a full command-line parser: accept
    # -D:plain, -D:"quoted path", and a whole-argument quoted "-D:path with space".
    if ([string]::IsNullOrWhiteSpace($CommandLine)) { return $null }
    $needle = '-' + $Letter + ':'
    $idx = $CommandLine.IndexOf($needle, [StringComparison]::OrdinalIgnoreCase)
    if ($idx -lt 0) { return $null }
    if ($idx -gt 0) {
        $prev = $CommandLine[$idx - 1]
        if ($prev -ne ' ' -and $prev -ne "`t" -and $prev -ne '"') { return $null }
    }
    $start = $idx + $needle.Length
    $wholeQuoted = $idx -gt 0 -and $CommandLine[$idx - 1] -eq '"'
    if (-not $wholeQuoted -and $start -lt $CommandLine.Length -and $CommandLine[$start] -eq '"') {
        $end = $CommandLine.IndexOf('"', $start + 1)
        if ($end -lt 0) { return $null }
        return $CommandLine.Substring($start + 1, $end - $start - 1)
    }
    if ($wholeQuoted) {
        $end = $CommandLine.IndexOf('"', $start)
        if ($end -lt 0) { $end = $CommandLine.Length }
        return $CommandLine.Substring($start, $end - $start)
    }
    $end = $start
    while ($end -lt $CommandLine.Length -and -not [char]::IsWhiteSpace($CommandLine[$end]) -and $CommandLine[$end] -ne '"') { $end++ }
    return $CommandLine.Substring($start, $end - $start)
}

function Resolve-XeditClientOwnedStockConflict {
    # The old gate refused a Stock launch whenever ANY editor or game was running
    # on the machine, which is broader than reality: two editors only conflict
    # when they hold the same Data tree or the same plugin roster. Resolve each
    # candidate's effective target instead of blocking on its process name.
    param([object[]]$Processes, [string]$DataPath, [string]$PluginsFile)
    $targetData = Get-XeditClientOwnedNormalizedPath $DataPath
    $targetPlugins = Get-XeditClientOwnedNormalizedPath $PluginsFile
    $out = @()
    foreach ($p in $Processes) {
        if ($null -eq $p) { continue }
        $name = [string]$p.Name
        if ($name -notmatch '^(?:[a-z0-9]*edit(?:64|-x64)?|creationkit(?:64)?|fallout4|starfield|skyrimse|skyrimvr)\.exe$') { continue }
        $cmd = [string]$p.CommandLine
        $exe = [string]$p.ExecutablePath
        $pdata = Get-XeditClientOwnedNormalizedPath (Get-XeditClientOwnedSwitchValue $cmd 'D')
        $pplugins = Get-XeditClientOwnedNormalizedPath (Get-XeditClientOwnedSwitchValue $cmd 'P')
        if (-not $pdata -and $exe) {
            $dir = Split-Path -Path $exe -Parent
            if ($dir) { $pdata = Get-XeditClientOwnedNormalizedPath (Join-Path $dir 'Data') }
        }
        if ($targetData -and $pdata -and $pdata -ceq $targetData) {
            $out += "pid $($p.ProcessId) $name holds the same Data directory ($pdata)"
            continue
        }
        if ($targetPlugins -and $pplugins -and $pplugins -ceq $targetPlugins) {
            $out += "pid $($p.ProcessId) $name holds the same plugin roster ($pplugins)"
        }
    }
    return $out
}

function Invoke-XeditClientProcessLaunchOwned([string[]]$Arguments) {
    $process = $null; $receipt = $null; $session = $null; $residual = 'none'
    try {
        Assert-XeditClientOwnedNoFixtures
        # --mutation-consent and --build-refs are value-less switches: strip them
        # before the strict pair parsing.
        $mutationConsent = @($Arguments | Where-Object { $_ -ieq '--mutation-consent' }).Count -gt 0
        if ($mutationConsent) { $Arguments = @($Arguments | Where-Object { $_ -ine '--mutation-consent' }) }
        $buildRefs = @($Arguments | Where-Object { $_ -ieq '--build-refs' }).Count -gt 0
        if ($buildRefs) { $Arguments = @($Arguments | Where-Object { $_ -ine '--build-refs' }) }
        $names = @('--launcher-path','--executable-sha256','--game-mode','--native-mode','--plugins-file','--plugins-sha256','--data-path','--owner-token')
        $o = ConvertTo-XeditClientOptionMap -Arguments $Arguments -AllowedNames $names
        if ($o.Count -ne $names.Count -or $Arguments.Count -ne $names.Count*2) { throw 'Requires explicit Stock target pins and no other flags' }
        Assert-XeditClientOwnerToken $o['--owner-token']
        $img = Get-XeditClientOwnedFullPath $o['--launcher-path']; $data = Get-XeditClientOwnedFullPath $o['--data-path']
        $pluginList = Get-XeditClientOwnedFullPath $o['--plugins-file']
        foreach ($f in @($img,$data,$pluginList,$env:TEMP)) { Assert-XeditClientOwnedRegularPath $f }
        if ([IO.Path]::GetExtension($img) -ine '.exe' -or -not (Test-XeditClientExecutablePathLooksLikeXedit $img) -or -not [IO.Directory]::Exists($data) -or [IO.Path]::GetFileName($data) -ine 'Data') { throw 'Owned Stock requires a native xEdit executable and explicit Data' }
        if ($o['--executable-sha256'] -cnotmatch '^[0-9a-f]{64}$' -or (Get-FileHash -LiteralPath $img).Hash -ine $o['--executable-sha256']) { throw 'Owned Stock executable differs from host pin' }
        if ($o['--native-mode'] -cnotmatch '^gm[A-Za-z0-9]+$') { throw 'Expected exact native game mode' }
        $mode = Get-XeditClientValidatedGameModeArgument -GameMode $o['--game-mode']; if (-not $mode) { throw 'Unsupported xEdit game mode' }
        $seconds = 900
        if ($env:BGS_XEDIT_READY_TIMEOUT_SECONDS -and (-not [int]::TryParse($env:BGS_XEDIT_READY_TIMEOUT_SECONDS,[ref]$seconds) -or $seconds -lt 1 -or $seconds -gt 900)) { throw 'Readiness timeout must be 1–900 seconds' }
        $null = Get-XeditClientOwnedSessionPath ('xedit-client-' + '0' * 32)
        $lines = @(Get-XeditClientOwnedPluginLines $pluginList $o['--plugins-sha256'])
        $conflicts = @(Resolve-XeditClientOwnedStockConflict -Processes @(Get-CimInstance Win32_Process -ErrorAction Stop) -DataPath $data -PluginsFile $pluginList)
        if ($conflicts.Count) { throw ('Another editor/game already holds this target; no Stock process was started: ' + ($conflicts -join '; ')) }
        $session = New-XeditClientSessionContext -PluginLines $lines; $sp = $session.SessionPath
        foreach ($k in @('output','backup','scripts','profile','saves')) { $null = [IO.Directory]::CreateDirectory((Join-Path $sp $k)) }
        foreach ($name in @('local.ini','local-custom.ini')) { [IO.File]::WriteAllText((Join-Path $sp $name),"[General]`r`nsLanguage=ENGLISH`r`n") }
        $settings = if ($o['--game-mode'] -ieq 'SkyrimSE') { '.sseviewsettings' } elseif ($o['--game-mode'] -ieq 'Fallout4') { '.fo4viewsettings' } else { $null }
        if ($settings) { [IO.File]::WriteAllText([IO.Path]::ChangeExtension($session.SessionPluginsFilePath,$settings),"[Options]`r`nSimpleRecords=0`r`n") }
        $receiptPath = Join-Path $sp 'owner-lifecycle.json';$psi = [Diagnostics.ProcessStartInfo]::new($img)
        $psi.UseShellExecute = $false; $psi.WorkingDirectory = $sp; $psi.CreateNoWindow = $true
        foreach ($arg in @($mode,'-automation-serve') + $(if ($mutationConsent) { @('-IKnowWhatImDoing') } else { @('-View') }) + $(if ($buildRefs) { @('-buildrefs') } else { @() }) + @('-DontCache',('-D:'+$data+'\'),('-P:'+$session.SessionPluginsFilePath),"-T:$sp","-B:$sp\backup","-O:$sp\output","-S:$sp\scripts","-M:$sp\profile","-G:$sp\saves","-I:$sp\local.ini","-CustomIni:$sp\local-custom.ini","-R:$sp\xedit.log")) { $psi.ArgumentList.Add($arg) }
        # Distinguish a private, non-persisting Stock daemon from MO2 edit mode.
        if ($mutationConsent) { $psi.ArgumentList.Add('-automation-stock-owned-edit') }
        # This flag is host-owned, never a client-supplied command argument.
        $exports = $env:BGS_XEDIT_EXPORT_ROOT
        if ($exports -and [IO.Path]::IsPathFullyQualified($exports) -and [IO.Directory]::Exists($exports)) {
            $psi.ArgumentList.Add('-automation-export-root:' + [IO.Path]::GetFullPath($exports).TrimEnd('\'))
        }
        $residual = 'unknown'; $process = [Diagnostics.Process]::Start($psi)
        if ($null -eq $process) { throw 'No owned process handle' }
        $pin = Open-XeditClientOwnedProcess -ProcessId $process.Id -Image $img
        if ($null -eq $pin) { throw 'No original process identity' }; $pin.Process.Dispose(); $residual = 'owned-running'
        $receipt = [ordered]@{schema='xedit-stock-owned-v1';sessionId=$session.SessionId;ownerToken=$o['--owner-token'];executablePath=$img;dataPath=$data;nativeMode=$o['--native-mode'];pid=$process.Id;createdUtcTicks=$pin.CreatedTicks;ready=$false;mutationConsent=[bool]$mutationConsent;launchId=('launch-'+[guid]::NewGuid().ToString('N'))}
        [IO.File]::WriteAllText($receiptPath,($receipt | ConvertTo-Json -Compress))
        $watch = [Diagnostics.Stopwatch]::StartNew();$last = ''
        while (-not $process.HasExited -and $watch.ElapsedMilliseconds -lt $seconds*1000L) {
            try { Assert-XeditClientOwnedDaemon $process $data $receipt.nativeMode ([int][Math]::Min(5000,$seconds*1000L-$watch.ElapsedMilliseconds)) -MutationConsent:$mutationConsent; $receipt.ready = $true; break }
            catch { $last=$_.Exception.Message; Start-Sleep -Milliseconds 150 }
        }
        if (-not $receipt.ready -or $process.HasExited) { throw "Owned Stock readiness failed: $last" }
        $next = "$receiptPath.ready"; [IO.File]::WriteAllText($next,($receipt|ConvertTo-Json -Compress)); [IO.File]::Move($next,$receiptPath,$true)
        Write-Host 'status: ok'; Write-Host 'owned-launch-mode: stock-read-only'; Write-Host ('mutation-consent: ' + $(if ($mutationConsent) {'enabled'} else {'disabled'})); Write-XeditClientOwnerFields $receipt $receiptPath;return 0
    } catch {
        # A start that never reached readiness can still be running and holding the
        # Data directory. Close it here in the same call: close-owned refuses a
        # not-ready receipt, so this is the only place that can reap it, and the
        # pid goes into the refusal so a leftover is never anonymous.
        $reaped = 'no'
        if ($null -ne $process) {
            try {
                if ($process.HasExited) { $reaped = 'yes' }
                else {
                    $process.Kill()
                    if ($process.WaitForExit(10000)) { $reaped = 'yes' }
                }
            } catch { $reaped = 'no' }
        }
        if ($reaped -ceq 'yes') { $residual = 'none' }
        if ($null -ne $receipt -and [IO.File]::Exists($receiptPath)) { Write-XeditClientOwnerFields $receipt $receiptPath }
        # The receipt already carries xedit-pid; printing it twice would make the
        # caller's strict receipt parser reject the refusal as a duplicate field.
        if ($null -eq $receipt -and $null -ne $process) { Write-Host "xedit-pid: $($process.Id)" }
        Write-Host "reaped: $reaped"
        Write-Host 'status: refused';Write-Host "residual: $residual";Write-Host "reason: $($_.Exception.Message)";Write-Host $_.Exception.Message;return 1
    } finally { if ($null -ne $process) { $process.Dispose() } }
}

function Read-XeditClientOwnerReceipt([string]$SessionId, [string]$Token, [string]$Path) {
    Assert-XeditClientOwnerToken $Token
    $receipt = [IO.File]::ReadAllText($Path) | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    if ($receipt.schema -cne 'xedit-stock-owned-v1' -or $receipt.sessionId -cne $SessionId -or $receipt.ownerToken -cne $Token -or
        $receipt.launchId -cnotmatch '^launch-[0-9a-f]{32}$' -or $receipt.createdUtcTicks -isnot [string] -or $receipt.createdUtcTicks -notmatch '^\d{18}$' -or
        ($receipt.pid -isnot [int] -and $receipt.pid -isnot [long]) -or $receipt.pid -le 0 -or $receipt.pid -gt [int]::MaxValue -or
        $receipt.ready -isnot [bool] -or (Get-XeditClientOwnedFullPath $receipt.executablePath) -ine $receipt.executablePath -or
        -not (Test-XeditClientExecutablePathLooksLikeXedit $receipt.executablePath)) { throw 'Owned lifecycle receipt is invalid or does not match' }
    return $receipt
}

function Assert-XeditClientOwnedReadRequest($Request, [bool]$MutationConsent = $false) {
    if ($Request -isnot [Collections.IDictionary] -or $Request.command -isnot [string] -or
        $Request.args -isnot [Collections.IDictionary] -or $Request.requestId -isnot [string] -or
        $Request.requestId -notmatch '^[^\x00-\x1f]{1,256}$' -or
        @($Request.Keys | Where-Object { $_ -cnotin @('requestId', 'command', 'args') }).Count -ne 0) {
        throw 'Invalid owned read envelope'
    }
    # Reads and the in-memory reference index must pass both this policy and xedit-mcp's STOCK_READ.
    $allowed = @('system.ping','system.describe','system.capabilities','system.build_references','session.get_dirty_state','files.list','files.get','files.get_header','files.get_masters','records.find_by_editor_id','records.find_by_form_id','records.get','records.list','records.base_record','records.winning_override','records.conflict_status','records.referenced_by','records.references','records.children','records.master_or_self','records.apply_filter','records.diff_against_master','elements.get','elements.children','cell.references','terrain.land_layers','world.large_references','actor.appearance','world.cell_summary','world.export_placements','world.export_terrain','records.subrecord_bytes')
    # An owned-edit session may also change records in memory. Saving/writing stays impossible:
    # only this fixed edit set is admitted, and the daemon never receives a save command.
    $allowedEdit = @('elements.set_value','elements.set_values','records.create','records.copy_into','records.delete','records.mark_deleted','files.create','terrain.set_heights','terrain.paint_layer')
    if ($Request.command -cnotin $allowed) {
        if (-not $MutationConsent -or $Request.command -cnotin $allowedEdit) { throw 'Not an allowed owned Stock read command' }
    }

}

function Invoke-XeditClientAutomationReadOwned([string[]]$Arguments) {
    $owner = $null
    try {
        Assert-XeditClientOwnedNoFixtures
        $names = @('--owner-token', '--session-id', '--request-file', '--response-file', '--timeout-seconds')
        $options = ConvertTo-XeditClientOptionMap -Arguments $Arguments -AllowedNames $names
        if ($options.Count -ne $names.Count -or $Arguments.Count -ne $names.Count * 2) { throw 'Owned read requires exactly its declared options' }
        $timeout = 0
        if (-not [int]::TryParse($options['--timeout-seconds'], [ref]$timeout) -or $timeout -lt 1 -or $timeout -gt 900) { throw 'Owned read timeout must be 1–900 seconds' }
        $requestPath = Get-XeditClientOwnedFullPath $options['--request-file']
        $responsePath = Get-XeditClientOwnedFullPath $options['--response-file']
        $scratchParent = [IO.Path]::GetDirectoryName($requestPath)
        $tempRoot = Get-XeditClientOwnedFullPath ([IO.Path]::GetTempPath())
        $relative = [IO.Path]::GetRelativePath($tempRoot, $scratchParent)
        if ([IO.Path]::IsPathRooted($relative) -or $relative -eq '..' -or $relative.StartsWith('..\') -or
            $requestPath -notmatch '^[a-z]:\\[^:]+$' -or $responsePath -notmatch '^[a-z]:\\[^:]+$' -or
            $requestPath -ieq $responsePath -or $scratchParent -ine [IO.Path]::GetDirectoryName($responsePath) -or [IO.File]::Exists($responsePath)) {
            throw 'Owned read requires a new response file beside the request under the service temp root'
        }
        $requestInfo = [IO.FileInfo]::new($requestPath)
        if ($requestInfo.Length -gt 64KB) { throw 'Owned read request is too large' }
        $request = [IO.File]::ReadAllText($requestPath) | ConvertFrom-Json -AsHashtable -ErrorAction Stop
        $sessionId = $options['--session-id']
        $receiptPath = Join-Path (Get-XeditClientOwnedSessionPath $sessionId) 'owner-lifecycle.json'
        $receipt = Read-XeditClientOwnerReceipt $sessionId $options['--owner-token'] $receiptPath
        if (-not $receipt.ready) { throw 'Owned read requires verified daemon readiness' }
        # The receipt decides whether this session may edit in memory; a read-only
        # receipt still rejects every edit command.
        Assert-XeditClientOwnedReadRequest $request ([bool]$receipt.mutationConsent)
        if ($timeout -gt 60 -and $request.command -cne 'system.build_references' -and
            !($request.command -cin @('world.export_placements', 'world.export_terrain') -and $timeout -le 210)) {
            throw 'Command exceeds its owned read budget'
        }
        # Serialize the checked object, not untrusted file bytes (including duplicate keys).
        $wire = $request | ConvertTo-Json -Compress -Depth 8
        $owner = Open-XeditClientOwnedProcess $receipt.pid $receipt.executablePath $receipt.createdUtcTicks
        if ($null -eq $owner) { throw 'identity_mismatch: Original owned daemon is absent' }
        $watch = [Diagnostics.Stopwatch]::StartNew()
        # Keep the original process pinned. The actual request is sent on the
        # connection whose Windows pipe peer was verified, not via a PID CLI.
        $raw = Invoke-XeditClientOwnedPipe -Owner $owner.Process -PipeName "xedit-$($owner.Process.Id)" -Json $wire -TimeoutMs ($timeout * 1000 - $watch.ElapsedMilliseconds) -AsText
        $reply = $raw | ConvertFrom-Json -AsHashtable -ErrorAction Stop
        if ($reply -isnot [Collections.IDictionary] -or $reply.command -isnot [string] -or $reply.command -cne $request.command -or
            $reply.requestId -isnot [string] -or $reply.requestId -cne $request.requestId -or $reply.ok -isnot [bool] -or
            # A permitted read may legitimately answer ok with a null result
            # (no winning override / no base record / no conflict status).
            # PowerShell reports $null -isnot [IDictionary] as $true, so the old
            # check refused those reads and latched identityFailure for the whole
            # session (2026-12-09). Match the MCP contract: result may be null.
            ($reply.ok -and $null -ne $reply.result -and $reply.result -isnot [Collections.IDictionary]) -or
            (-not $reply.ok -and $reply.error -isnot [Collections.IDictionary]) -or $owner.Process.HasExited) {
            throw 'Verified pipe reply does not match the owned read'
        }
        $stream = [IO.File]::Open($responsePath, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
        try { $replyBytes = [Text.Encoding]::UTF8.GetBytes($raw); $stream.Write($replyBytes, 0, $replyBytes.Length) }
        finally { $stream.Dispose() }
        Write-Host 'automation read-owned'; Write-Host 'status: ok'
        Write-XeditClientOwnerFields $receipt $receiptPath
        return 0
    }
    catch {
        $message = [string]$_.Exception.Message
        Write-Host 'status: refused'
        if ($message -like 'reply_too_large:bytes=*') {
            $parts = $message.Split(':')
            $bytes = ($parts[1] -replace '^bytes=', '')
            $limit = ($parts[2] -replace '^limit=', '')
            Write-Host 'code: reply_too_large'
            Write-Host "bytes: $bytes"
            Write-Host "limit: $limit"
            Write-Host $message
        }
        elseif ($message -like 'identity_mismatch:*') {
            Write-Host 'code: identity_mismatch'
            Write-Host $message
        }
        else {
            Write-Host 'code: owned_read_failed'
            Write-Host $message
        }
        return 1
    }
    finally {
        if ($null -ne $owner) { $owner.Process.Dispose() }
    }
}

function Invoke-XeditClientOwnedCloseWindow([Diagnostics.Process]$Process, [int]$TimeoutMs) {
    if ($Process.HasExited) { return 'exited' }
    if ($TimeoutMs -le 0) { return 'timeout' }
    # .NET uses normal WM_CLOSE for the main window, not process termination.
    # It also declines absent/disabled main windows. Check the original handle.
    if (-not $Process.CloseMainWindow()) { if ($Process.HasExited) { return 'exited' }; return 'no-window' }
    if ($Process.WaitForExit($TimeoutMs)) { return 'exited' }
    return 'timeout'
}

function Invoke-XeditClientProcessOwnedLifecycle([string[]]$Arguments, [switch]$Close) {
    $process = $null
    $residual = 'unknown'
    try {
        Assert-XeditClientOwnedNoFixtures
        $names = @('--owner-token', '--session-id')
        if ($Close) { $names += '--timeout-seconds' }
        $options = ConvertTo-XeditClientOptionMap -Arguments $Arguments -AllowedNames $names
        if ($options.Count -ne $names.Count -or $Arguments.Count -ne $names.Count * 2) { throw 'Owned lifecycle requires exactly its declared options' }
        $timeout = 0
        if ($Close -and (-not [int]::TryParse($options['--timeout-seconds'], [ref]$timeout) -or $timeout -lt 1 -or $timeout -gt 60)) { throw 'Owned close timeout must be 1–60 seconds' }
        $sessionId = $options['--session-id']
        $receiptPath = Join-Path (Get-XeditClientOwnedSessionPath $sessionId) 'owner-lifecycle.json'
        $receipt = Read-XeditClientOwnerReceipt $sessionId $options['--owner-token'] $receiptPath
        $pin = Open-XeditClientOwnedProcess -ProcessId $receipt.pid -Image $receipt.executablePath -CreatedTicks $receipt.createdUtcTicks
        Write-XeditClientOwnerFields $receipt $receiptPath
        if ($null -eq $pin) {
            Write-Host 'status: exited'; Write-Host 'residual: none'; return 0
        }
        $process = $pin.Process
        $residual = 'owned-running'
        if (-not $Close) { Write-Host "status: $residual"; Write-Host "residual: $residual"; return 0 }
        if (-not $receipt.ready) { throw 'Owned launch did not reach verified readiness; no close was sent' }
        if ($receipt.mutationConsent) {
            # An owned-edit session exists to look at in-memory edits; closing it discards them.
            # Terminating our own pinned handle avoids xEdit's save prompt (which would need input)
            # and cannot write anything to disk.
            try { $process.Kill() } catch { }
            if ($process.WaitForExit(5000)) { Write-Host 'status: exited'; Write-Host 'residual: none'; return 0 }
            Write-Host 'status: timeout'; Write-Host 'residual: owned-running'; Write-Host 'recovery: manual-inspect-owned-daemon'; return 1
        }
        $watch = [Diagnostics.Stopwatch]::StartNew()
        # Fresh owner-matched native dirty and pending evidence is required before normal close.
        # An owned-edit session is closed without saving: the caller explicitly chose
        # in-memory edits, so a dirty native state does not block the normal close.
        Assert-XeditClientOwnedDaemon $process $receipt.dataPath $receipt.nativeMode ([int][Math]::Min(5000, $timeout * 1000 - $watch.ElapsedMilliseconds)) -RequireClean:(-not $receipt.mutationConsent) -MutationConsent:([bool]$receipt.mutationConsent)
        $outcome = Invoke-XeditClientOwnedCloseWindow $process ($timeout * 1000 - $watch.ElapsedMilliseconds)
        if ($outcome -ceq 'exited') { Write-Host 'status: exited'; Write-Host 'residual: none'; return 0 }
        if ($outcome -ceq 'timeout') {
            Write-Host 'status: timeout'; Write-Host 'residual: owned-running'; Write-Host 'recovery: manual-inspect-owned-daemon'; return 1
        }
        throw 'Owned daemon has no normally closeable main window; preserved'
    }
    catch {
        if ($null -ne $process -and $process.HasExited) { Write-Host 'status: exited'; Write-Host 'residual: none'; return 0 }
        Write-Host 'status: refused'; Write-Host "residual: $residual"; Write-Host 'recovery: manual-inspect-no-force'
        Write-Host $_.Exception.Message
        return 1
    }
    finally {
        if ($null -ne $process) { $process.Dispose() }
    }
}
