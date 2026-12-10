param([Parameter(Mandatory)][string]$ArtifactRoot)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($ArtifactRoot)
if (-not $IsWindows -or -not [IO.Directory]::Exists($root) -or $root -notmatch '[\\/]\.dsh[\\/]artifacts[\\/]') { throw 'Use an existing private workspace artifact directory on Windows' }
$env:TEMP = $root; $env:TMP = $root; $env:TMPDIR = $root
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$lib = Join-Path $repo 'tools/mo2-vfs-launcher/lib'
. (Join-Path $lib 'xedit-client.launch.ps1')
. (Join-Path $lib 'xedit-client.owned.ps1')

function Assert($Condition, [string]$Message) { if (-not $Condition) { throw $Message } }
function Validate([string]$Command, [string]$ArgsJson) {
    $envelope = ('{{"command":"{0}","requestId":"fixture","args":{1}}}' -f $Command, $ArgsJson) | ConvertFrom-Json -AsHashtable
    Assert-XeditClientOwnedReadRequest $envelope
}
foreach ($name in @('system.describe','system.ping','system.capabilities','files.list','session.get_dirty_state')) { Validate $name '{}' }
Validate 'records.find_by_editor_id' '{"editorId":"Tamriel","signature":"WRLD"}'
Validate 'records.find_by_form_id' '{"file":"Skyrim.esm","formId":"3C"}'
Validate 'records.get' '{"file":"Skyrim.esm","formId":"3C","includeParents":true}'
Validate 'records.winning_override' '{"file":"Skyrim.esm","formId":"3C"}'
Validate 'records.apply_filter' '{"files":["Skyrim.esm"],"parentFormId":"3C","signatures":["LAND"],"offset":0,"limit":4}'
Validate 'elements.get' '{"file":"Skyrim.esm","formId":"3C","path":"VHGT","includeValueDetails":true}'
Validate 'elements.children' '{"file":"Skyrim.esm","formId":"3C","path":"VHGT","limit":100}'
$badRows = @(
    @('session.flush','{}'), @('elements.set_value','{}'), @('scripts.run','{}'),
    @('files.list','{"files":["Custom.esp"]}'), @('system.ping','{"":true}'),
    @('records.get','{"file":"Other.esm","formId":"3C"}'),
    @('records.find_by_editor_id','{"editorId":["Tamriel"],"signature":"WRLD"}'),
    @('records.apply_filter','{"files":["Skyrim.esm"],"parentFormId":"3C","signatures":["LAND"],"limit":5}'),
    @('elements.children','{"file":"Skyrim.esm","formId":"3C","path":"VHGT","limit":"100"}')
)
foreach ($row in $badRows) {
    $rejected = $false
    try { Validate $row[0] $row[1] } catch { $rejected = $true }
    Assert $rejected "Bad read was accepted: $($row[0]) $($row[1])"
}

Add-Type -TypeDefinition @'
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
public static class OwnedReadFixture {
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

$req = Join-Path $root 'request.json'
[IO.File]::WriteAllText($req, '{"command":"records.get","requestId":"fixture","args":{"file":"Skyrim.esm","formId":"3C"}}')
$token = [guid]::NewGuid().ToString()
$sid = 'xedit-client-' + [guid]::NewGuid().ToString('N')
$psExe = Join-Path $PSHOME 'pwsh.exe'
$testReply = '{"ok":true,"command":"records.get","requestId":"fixture","result":{"value":"2001-01-01T00:00:00Z"}}'
$childConfig = [Diagnostics.ProcessStartInfo]::new($psExe)
$childConfig.UseShellExecute = $false; $childConfig.CreateNoWindow = $true
foreach ($arg in @('-NoProfile','-Command','Start-Sleep -Seconds 7')) { $childConfig.ArgumentList.Add($arg) }
$child = [Diagnostics.Process]::Start($childConfig)
try {
    $evidence = @()
    foreach ($case in @('same-peer','wrong-peer','wrong-reply-id')) {
        # Mock only durable record/registry lookup within this test scope. Keep
        # process handles, Windows pipe ownership, RPC bytes and file IO real.
        $targetId = if ($case -eq 'wrong-peer') { $child.Id } else { $PID }
        $wireReply = if ($case -eq 'wrong-reply-id') { $testReply.Replace('"requestId":"fixture"','"requestId":"wrong"') } else { $testReply }
        $server = [OwnedReadFixture]::Serve("xedit-$targetId", $wireReply)
        $resPath = Join-Path $root "$case.response.json"
        $records = @(& {
            function Read-XeditClientOwnerReceipt {
                $p = [Diagnostics.Process]::GetProcessById($targetId)
                try { return @{schema='fixture';ready=$true;sessionId=$sid;ownerToken=$token;pid=$targetId;executablePath=$psExe;createdUtcTicks=$p.StartTime.ToUniversalTime().Ticks.ToString();mo2Root=$root;launchId='fixture'} }
                finally { $p.Dispose() }
            }
            function Open-XeditClientOwnedBroker { return @{ Process=[Diagnostics.Process]::GetCurrentProcess() } }
            function Assert-XeditClientOwnedRegistry { }
            Invoke-XeditClientAutomationReadOwned -Arguments @('--owner-token',$token,'--session-id',$sid,'--timeout-seconds','1','--request-file',$req,'--response-file',$resPath)
        } 6>&1 | ForEach-Object ToString)
        $seen = $server.GetAwaiter().GetResult()
        $responseExists = [IO.File]::Exists($resPath)
        if ($case -eq 'same-peer') {
            Assert ($records -contains '0' -and $responseExists) 'Positive owned read refused'
            Assert (([IO.File]::ReadAllText($resPath)) -ceq $testReply) 'Owned read did not retain native response text'
            $seenRequest = $seen | ConvertFrom-Json -AsHashtable
            Assert ($seenRequest.command -ceq 'records.get' -and $seenRequest.args.formId -ceq '3C') 'Matched peer did not get the exact domain command'
        } elseif ($case -eq 'wrong-peer') {
            Assert ($records -contains '1' -and -not $responseExists -and $seen.Length -eq 0 -and ($records -join ' ') -like '*not owned by the pinned process*') 'Wrong peer received bytes or was not explicitly refused'
        } else {
            Assert ($records -contains '1' -and -not $responseExists -and $seen.Length -gt 0) 'Mismatched reply was published'
        }
        $evidence += [ordered]@{case=$case; sentBytes=[Text.Encoding]::UTF8.GetByteCount($seen); replyPublished=$responseExists}
    }
    Assert ($child.WaitForExit(8000) -and $child.ExitCode -eq 0) 'Task-owned negative fixture did not self-exit'
} finally { if (-not $child.HasExited) { $null = $child.WaitForExit(8000) }; $child.Dispose() }
$entry = Join-Path $repo 'tools/mo2-vfs-launcher/xedit-client.ps1'
$output = @(& $psExe -NoProfile -File $entry automation read-owned --owner-token $token --session-id $sid --timeout-seconds 1 --request-file $req --response-file (Join-Path $root 'must-not-exist.json'))
Assert ($LASTEXITCODE -eq 1 -and $output -contains 'status: refused' -and -not [IO.File]::Exists((Join-Path $root 'must-not-exist.json'))) 'Entrypoint accepted absent receipt'
ConvertTo-Json -InputObject @($evidence) | Set-Content -LiteralPath (Join-Path $root 'read-proof.json') -Encoding utf8
'owned read allowlist and OS-authenticated same-connection checks passed'
