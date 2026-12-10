param([Parameter(Mandatory)][string]$ArtifactRoot)
# Focused regression: an owned Stock read may answer ok:true with a null result
# (no winning override / no base record / no conflict status). PowerShell reports
# `$null -isnot [Collections.IDictionary]` as $true, so the previous reply check
# refused those reads and latched identityFailure for the rest of the session
# (2026-12-09 live repro through xedit_read_record).
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($ArtifactRoot)
if (-not $IsWindows -or -not [IO.Directory]::Exists($root) -or $root -notmatch '[\\/]\.dsh[\\/]artifacts[\\/]') { throw 'Use an existing private workspace artifact directory on Windows' }
$env:TEMP = $root; $env:TMP = $root; $env:TMPDIR = $root
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$lib = Join-Path $repo 'tools/mo2-vfs-launcher/lib'
. (Join-Path $lib 'xedit-client.launch.ps1')
. (Join-Path $lib 'xedit-client.owned.ps1')

function Assert($Condition, [string]$Message) { if (-not $Condition) { throw $Message } }

Add-Type -TypeDefinition @'
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
public static class OwnedReadNullFixture {
    public static async Task<string> Serve(string name, string reply) {
        using var cancel = new CancellationTokenSource(4500);
        using var server = new NamedPipeServerStream(name, PipeDirection.InOut, 1, PipeTransmissionMode.Message, PipeOptions.Asynchronous);
        await server.WaitForConnectionAsync(cancel.Token);
        var b = new byte[4096];
        int n;
        try { n = await server.ReadAsync(b, 0, b.Length, cancel.Token); }
        catch (IOException) { return ""; }
        if (n == 0) return "";
        var output = Encoding.UTF8.GetBytes(reply);
        await server.WriteAsync(output, 0, output.Length, cancel.Token);
        return Encoding.UTF8.GetString(b, 0, n);
    }
}
'@

$req = Join-Path $root 'null-request.json'
[IO.File]::WriteAllText($req, '{"command":"records.winning_override","requestId":"fixture","args":{"file":"Skyrim.esm","formId":"3C"}}')
$token = [guid]::NewGuid().ToString()
$sid = 'xedit-client-' + [guid]::NewGuid().ToString('N')
$psExe = Join-Path $PSHOME 'pwsh.exe'
$nullReply = '{"ok":true,"command":"records.winning_override","requestId":"fixture","result":null}'
$objectReply = '{"ok":true,"command":"records.winning_override","requestId":"fixture","result":{"formId":"0000003C"}}'

$evidence = @()
foreach ($case in @(@('null-result', $nullReply, '0'), @('object-result', $objectReply, '0'))) {
    $name, $wireReply, $expected = $case
    $resPath = Join-Path $root "$name.response.json"
    if ([IO.File]::Exists($resPath)) { Remove-Item -LiteralPath $resPath -Force }
    $server = [OwnedReadNullFixture]::Serve("xedit-$PID", $wireReply)
    $records = @(& {
        function Read-XeditClientOwnerReceipt {
            $p = [Diagnostics.Process]::GetProcessById($PID)
            try { return @{schema='fixture';ready=$true;sessionId=$sid;ownerToken=$token;pid=$PID;executablePath=$psExe;createdUtcTicks=$p.StartTime.ToUniversalTime().Ticks.ToString();mo2Root=$root;launchId='fixture'} }
            finally { $p.Dispose() }
        }
        function Open-XeditClientOwnedBroker { return @{ Process=[Diagnostics.Process]::GetCurrentProcess() } }
        function Assert-XeditClientOwnedRegistry { }
        Invoke-XeditClientAutomationReadOwned -Arguments @('--owner-token',$token,'--session-id',$sid,'--timeout-seconds','1','--request-file',$req,'--response-file',$resPath)
    } 6>&1 | ForEach-Object ToString)
    $seen = $server.GetAwaiter().GetResult()
    $published = [IO.File]::Exists($resPath)
    Assert ($records -contains $expected) "$name was not accepted (records: $($records -join ' | '))"
    Assert $published "$name did not publish a response"
    Assert (([IO.File]::ReadAllText($resPath)) -ceq $wireReply) "$name did not retain the native reply text"
    Assert ($seen.Length -gt 0) "$name sent no request to the pinned peer"
    $evidence += [ordered]@{case=$name; accepted=$published; reply=$wireReply}
}
ConvertTo-Json -InputObject @($evidence) | Set-Content -LiteralPath (Join-Path $root 'null-result-proof.json') -Encoding utf8
'owned read accepts a null result and still retains the native reply'
