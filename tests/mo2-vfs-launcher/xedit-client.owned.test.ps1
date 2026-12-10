param(
    [Parameter(Mandatory)][string]$ArtifactRoot,
    [ValidateSet('verify','desktop','window-close','window-timeout','window-none')][string]$Mode = 'verify',
    [string]$DesktopName
)
$ErrorActionPreference = 'Stop'
if (-not $IsWindows) { throw 'Owned lifecycle integration tests require Windows' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$root = [IO.Path]::GetFullPath($ArtifactRoot)
if (-not [IO.Directory]::Exists($root) -or $root -notmatch '[\\/]\.dsh[\\/]artifacts[\\/]' -or $root -eq [IO.Path]::GetPathRoot($root)) {
    throw 'Pass an existing, exclusively owned workspace artifact directory'
}
$env:TEMP = $root; $env:TMP = $root; $env:TMPDIR = $root
$entry = Join-Path $repo 'tools/mo2-vfs-launcher/xedit-client.ps1'
$lib = Join-Path $repo 'tools/mo2-vfs-launcher/lib'
$psExe = Join-Path $PSHOME 'pwsh.exe'

function Assert([bool]$Condition, [string]$Why) { if (-not $Condition) { throw $Why } }

if ($Mode -like 'window-*') {
    $mark = Join-Path $root "$Mode.reason"
    if ($Mode -eq 'window-none') {
        [IO.File]::WriteAllText((Join-Path $root "$Mode.ready"), 'no-window')
        Start-Sleep -Seconds 3
        [IO.File]::WriteAllText($mark, 'self-timeout')
        exit 0
    }
    # Zero-area, offscreen, no-activation, no-taskbar top-level window. WS_VISIBLE
    # is needed by Process.CloseMainWindow's discovery; it has no visible pixels.
    Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;
public static class OwnedTestWindow {
    delegate IntPtr Proc(IntPtr h, uint message, IntPtr w, IntPtr l);
    [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)] struct Klass {
        public uint style; public Proc proc; public int cls, instance; public IntPtr module, icon, cursor, brush;
        public string menu, name;
    }
    [StructLayout(LayoutKind.Sequential)] struct Msg { public IntPtr h; public uint msg; public IntPtr w,l; public uint time; public int x,y; public uint priv; }
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int left,top,right,bottom; }
    [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern ushort RegisterClass(ref Klass k);
    [DllImport("user32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern IntPtr CreateWindowEx(uint ex, string k, string title, uint style, int x,int y,int w,int h,IntPtr parent,IntPtr menu,IntPtr module,IntPtr arg);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern IntPtr DefWindowProc(IntPtr h,uint m,IntPtr w,IntPtr l);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h,out Rect r);
    [DllImport("user32.dll")] static extern bool DestroyWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h,int how);
    [DllImport("user32.dll")] static extern UIntPtr SetTimer(IntPtr h,UIntPtr id,uint ms,IntPtr p);
    [DllImport("user32.dll")] static extern bool KillTimer(IntPtr h,UIntPtr id);
    [DllImport("user32.dll")] static extern void PostQuitMessage(int code);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetMessage(out Msg m,IntPtr h,uint a,uint b);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern IntPtr DispatchMessage(ref Msg m);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)] static extern IntPtr GetModuleHandle(string name);
    public static void Run(string root,string mode) {
        var module = GetModuleHandle(null);
        var number = (UIntPtr)1;
        Proc proc = (h,m,w,l) => {
            if (m == 0x10 || m == 0x113) {
                if (m == 0x10 && mode == "window-timeout") {
                    File.WriteAllText(Path.Combine(root,mode+".close-request"),"normal-close-refused"); return IntPtr.Zero;
                }
                File.WriteAllText(Path.Combine(root,mode+".reason"),m == 0x10 ? "normal-close" : "self-timeout");
                KillTimer(h,number); DestroyWindow(h); PostQuitMessage(0); return IntPtr.Zero;
            }
            return DefWindowProc(h,m,w,l);
        };
        var k = new Klass { name="BgsOwnedTestWindow", module=module, proc=proc };
        if (RegisterClass(ref k) == 0) throw new System.ComponentModel.Win32Exception();
        var hnd = CreateWindowEx(0x08000080,k.name,"",0x80000000,-32000,-32000,0,0,IntPtr.Zero,IntPtr.Zero,module,IntPtr.Zero);
        if (hnd == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
        try {
            Rect rect;
            if (!GetWindowRect(hnd,out rect) || rect.top != rect.bottom || rect.left != rect.right) throw new InvalidOperationException("Fixture is not zero area");
            ShowWindow(hnd,4);
            if (SetTimer(hnd,number,4500,IntPtr.Zero) == UIntPtr.Zero) throw new System.ComponentModel.Win32Exception();
            File.WriteAllText(Path.Combine(root,mode+".ready"),"zero-area-no-activate");
            Msg msg;
            while (GetMessage(out msg,IntPtr.Zero,0,0)>0) DispatchMessage(ref msg);
        } finally { DestroyWindow(hnd); GC.KeepAlive(proc); }
    }
}
'@
    [OwnedTestWindow]::Run($root, $Mode)
    exit 0
}

. (Join-Path $lib 'xedit-client.launch.ps1')
. (Join-Path $lib 'xedit-client.owned.ps1')

if ($Mode -eq 'desktop') {
    $observations = @()
    foreach ($case in @('window-close', 'window-timeout', 'window-none')) {
        $info = [Diagnostics.ProcessStartInfo]::new($psExe)
        $info.UseShellExecute = $false
        $info.CreateNoWindow = $true
        foreach ($arg in @('-NoProfile', '-Sta', '-File', $PSCommandPath, '-ArtifactRoot', $root, '-Mode', $case)) { $info.ArgumentList.Add($arg) }
        $child = [Diagnostics.Process]::Start($info)
        $pin = $null
        try {
            $watch = [Diagnostics.Stopwatch]::StartNew()
            while (-not (Test-Path -LiteralPath (Join-Path $root "$case.ready")) -and -not $child.HasExited -and $watch.ElapsedMilliseconds -lt 5000) { Start-Sleep -Milliseconds 20 }
            Assert ((Test-Path -LiteralPath (Join-Path $root "$case.ready")) -and -not $child.HasExited) "$case did not become ready"
            $mismatch = $false
            try { $null = Open-XeditClientOwnedProcess $child.Id $psExe '1' }
            catch { $mismatch = $_.Exception.Message -like '*creation identity*' }
            Assert $mismatch 'Creation mismatch was not refused'
            $pin = Open-XeditClientOwnedProcess $child.Id $psExe ($child.StartTime.ToUniversalTime().Ticks.ToString())
            Assert ($null -ne $pin) 'Failed to hold the actual owned process'
            $outcome = Invoke-XeditClientOwnedCloseWindow $pin.Process 600
            $stillRunning = -not $pin.Process.HasExited
            $expect = @{ 'window-close' = 'exited'; 'window-timeout' = 'timeout'; 'window-none' = 'no-window' }[$case]
            Assert ($outcome -ceq $expect) "$case expected $expect, got $outcome"
            Assert ($stillRunning -eq ($case -ne 'window-close')) "$case wrong original-handle state after close"
            Assert $child.WaitForExit(6500) "$case did not naturally exit on its own"
            Assert ($child.ExitCode -eq 0) "$case nonzero exit"
            $reason = [IO.File]::ReadAllText((Join-Path $root "$case.reason"))
            if ($case -eq 'window-close') { Assert ($reason -ceq 'normal-close') 'Normal exit used fallback timer' }
            else { Assert ($reason -ceq 'self-timeout') 'Negative process did not run until its own timer' }
            if ($case -eq 'window-timeout') { Assert (Test-Path -LiteralPath (Join-Path $root "$case.close-request")) 'No observed close request' }
            $observations += [ordered]@{ case = $case; pid = $child.Id; outcome = $outcome; originalRunningAtReturn = $stillRunning; exitCode = $child.ExitCode; reason = $reason }
        }
        finally {
            if ($null -ne $pin) { $pin.Process.Dispose() }
            if (-not $child.HasExited) { $null = $child.WaitForExit(6500) }
            $child.Dispose()
        }
    }
    ConvertTo-Json -InputObject @($observations) -Depth 4 | Set-Content -LiteralPath (Join-Path $root 'actual-window.json') -Encoding utf8
    exit 0
}

# Rejection checks through the real launcher entrypoint; no real MO2/daemon.
$token = [guid]::NewGuid().ToString()
$sid = 'xedit-client-' + [guid]::NewGuid().ToString('N')
$result = @(& $psExe -NoProfile -File $entry process close-owned --owner-token $token --session-id $sid --timeout-seconds 1)
Assert ($LASTEXITCODE -eq 1 -and $result -contains 'status: refused' -and $result -contains 'residual: unknown') 'Missing owner receipt must preserve unknown process'
$env:MO2_CONTROL_PLANE_FAKE_IPC_RESPONSE_PATH = Join-Path $root 'fixture-not-used.json'
try {
    $result = @(& $psExe -NoProfile -File $entry process launch-owned)
    Assert ($LASTEXITCODE -eq 1 -and $result -contains 'residual: none' -and $result -contains 'Owned lifecycle does not accept broker fixtures') 'A test fixture hint must refuse before launch'
} finally { Remove-Item Env:MO2_CONTROL_PLANE_FAKE_IPC_RESPONSE_PATH }
$result = @(& $psExe -NoProfile -File $entry process stop --owner-token $token)
Assert ($LASTEXITCODE -eq 1 -and ($result -join ' ') -like '*Unexpected option*') 'An owned argument must never be taken by legacy stop'

# Probe schema against the exact implementation, without opening any socket or
# referring to a foreign process. The mock is scoped to this invocation only.
& {
    $me = [Diagnostics.Process]::GetCurrentProcess()
    try {
        function Invoke-XeditClientOwnedDaemonCall($Process, $Command, $TimeoutMs) {
            switch ($Command) {
                'system.describe' { return @{gameMode='gmSSE';dataPath=$root} }
                'system.capabilities' { return @{supports=@{elementsMutation=@{iKnowWhatImDoing=$false};scripts=@{execution=@{iKnowWhatImDoing=$false}}}} }
                'session.get_dirty_state' { return $dirty }
                default { throw 'Unexpected RPC in close probe' }
            }
        }
        $dirty = @{dirty=$false;dirtyFiles=@();unsavedChangeCount=0;pendingShutdownCount=0;pendingShutdownFiles=@()}
        Assert-XeditClientOwnedDaemon $me $root 1000 -RequireClean
        foreach ($key in @('dirty','dirtyFiles','unsavedChangeCount','pendingShutdownCount','pendingShutdownFiles')) {
            $value = $dirty[$key]; $dirty.Remove($key)
            $caught = $false
            try { Assert-XeditClientOwnedDaemon $me $root 1000 -RequireClean } catch { $caught = $_.Exception.Message -like '*not explicitly clean*' }
            Assert $caught "Missing $key was accepted as clean"
            $dirty[$key] = $value
        }
        $dirty.pendingShutdownCount = 1
        $caught = $false
        try { Assert-XeditClientOwnedDaemon $me $root 1000 -RequireClean } catch { $caught = $_.Exception.Message -like '*not explicitly clean*' }
        Assert $caught 'Pending write was accepted as clean'
    } finally { $me.Dispose() }
}

# Inject the broker boundary only, then fail readiness after an actual, exact
# benign PID has been captured. Verify the default forced cleanup is unreachable.
$env:BGS_XEDIT_READY_TIMEOUT_SECONDS = '1'
$pluginIntent = Join-Path $root 'fixture-plugins.txt'
[IO.File]::WriteAllText($pluginIntent, "*Skyrim.esm`n")
$intentHash = (Get-FileHash -LiteralPath $pluginIntent -Algorithm SHA256).Hash
$script:launchFixture = $null
try {
    $failedLaunch = @(& {
        function Test-XeditClientExecutablePathLooksLikeXedit($Path) { return $Path -ieq $psExe }
        function Open-XeditClientOwnedBroker($Mo2Root, $Ticks) {
            $self = [Diagnostics.Process]::GetCurrentProcess()
            return @{ Process=$self; CreatedTicks=$self.StartTime.ToUniversalTime().Ticks.ToString(); RuntimeRoot=$root }
        }
        function Invoke-XeditClientOwnedBrokerCall($Broker, $Request, $TimeoutMs) {
            Assert ($Request.command -ceq 'launch.start' -and $Request.payload.transport.required_backend -ceq 'organizer') 'Strict launch sent the wrong request'
            $childInfo = [Diagnostics.ProcessStartInfo]::new($psExe)
            $childInfo.UseShellExecute = $false; $childInfo.CreateNoWindow = $true
            foreach ($arg in @('-NoProfile','-File',$PSCommandPath,'-ArtifactRoot',$root,'-Mode','window-none')) { $childInfo.ArgumentList.Add($arg) }
            $script:launchFixture = [Diagnostics.Process]::Start($childInfo)
            return @{result=@{launch_id=('launch-' + [guid]::NewGuid().ToString('N'));pid=$script:launchFixture.Id;status='running';started_at='fixture';artifacts=@{backend='organizer';profile='Fixture'}}}
        }
        function Assert-XeditClientOwnedDaemon { throw 'Fixture never reaches readiness' }
        function Invoke-XeditClientOwnedCloseWindow { throw 'Unexpected close on launch failure' }
        function Stop-Process { throw 'Unexpected force path' }
        Invoke-XeditClientProcessLaunchOwned -Arguments @('--launcher-path',$psExe,'--game-mode','SkyrimSE','--mo2-root',$root,
            '--mo-profile','Fixture','--data-path',$root,'--plugins-file',$pluginIntent,'--plugins-sha256',$intentHash,'--owner-token',$token)
    } 6>&1 | ForEach-Object ToString)
    Assert ($failedLaunch -contains '1' -and $failedLaunch -contains 'residual: owned-running' -and
        $null -ne $script:launchFixture -and -not $script:launchFixture.HasExited) 'Strict readiness failure did not preserve the pinned child'
    $receiptLine = $failedLaunch | Where-Object { $_.StartsWith('owner-receipt: ') }
    $fixtureReceipt = $receiptLine.Substring('owner-receipt: '.Length)
    $readback = Get-Content -LiteralPath $fixtureReceipt -Raw | ConvertFrom-Json -AsHashtable
    Assert ($readback.ready -eq $false -and $readback.pid -eq $script:launchFixture.Id) 'Failed launch emitted an eligible receipt'
    $prod = @(& $psExe -NoProfile -File $entry process status-owned --owner-token $token --session-id $readback.sessionId)
    Assert ($LASTEXITCODE -eq 1 -and $prod -contains 'status: refused') 'Real entry accepted test identity as deployment credentials'
    Assert ($script:launchFixture.WaitForExit(6000) -and $script:launchFixture.ExitCode -eq 0) 'Non-ready fixture did not finish naturally'
    $failedLaunch | Set-Content -LiteralPath (Join-Path $root 'no-ready.txt') -Encoding utf8
} finally {
    if ($null -ne $script:launchFixture) { $null = $script:launchFixture.WaitForExit(6500); $script:launchFixture.Dispose() }
    Remove-Item Env:BGS_XEDIT_READY_TIMEOUT_SECONDS
}

# Exercise the OS-authenticated asynchronous pipe transport with this test
# process as the sole server. Neither fixture uses a product endpoint name.
Add-Type -TypeDefinition @'
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
public static class OwnedTestPipe {
    public static async Task<string> Serve(string name, bool line) {
        using var cancel = new CancellationTokenSource(4000);
        using var pipe = new NamedPipeServerStream(name, PipeDirection.InOut, 1,
            line ? PipeTransmissionMode.Byte : PipeTransmissionMode.Message, PipeOptions.Asynchronous);
        await pipe.WaitForConnectionAsync(cancel.Token);
        var bytes = new byte[1024];
        int n = await pipe.ReadAsync(bytes,0,bytes.Length,cancel.Token);
        var reply = Encoding.UTF8.GetBytes("{\"marker\":\"owned-test\"}" + (line ? "\n" : ""));
        await pipe.WriteAsync(reply,0,reply.Length,cancel.Token);
        await pipe.FlushAsync(cancel.Token);
        return Encoding.UTF8.GetString(bytes,0,n);
    }
}
'@
$self = [Diagnostics.Process]::GetCurrentProcess()
try {
    foreach ($line in @($true, $false)) {
        $name = 'bgs-owned-test-' + [guid]::NewGuid().ToString('N')
        $served = [OwnedTestPipe]::Serve($name, $line)
        $reply = Invoke-XeditClientOwnedPipe -Owner $self -PipeName $name -Json '{"probe":true}' -TimeoutMs 1000 -Line:$line
        Assert ($reply -is [Collections.IDictionary] -and $reply.marker -ceq 'owned-test') 'OS-authenticated pipe reply not decoded'
        $expected = '{"probe":true}' + $(if ($line) { "`n" } else { '' })
        Assert ($served.GetAwaiter().GetResult() -ceq $expected) 'Verified pipe sent the wrong framing'
    }
} finally { $self.Dispose() }

& $psExe -NoProfile -File $PSCommandPath -ArtifactRoot $root -Mode desktop
Assert ($LASTEXITCODE -eq 0 -and (Test-Path -LiteralPath (Join-Path $root 'actual-window.json'))) 'Invisible-window regression failed'
'owned lifecycle checks passed; inspect actual-window.json'
