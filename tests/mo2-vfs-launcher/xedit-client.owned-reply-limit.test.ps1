param([Parameter(Mandatory)][string]$ArtifactRoot)
# The owned-read pipe client used to hard-fail any reply over 4 MiB and the MCP
# adapter then latched identityFailure for the whole session. The cap is now
# configurable (default 64 MiB) and an oversized reply must surface as a
# structured reply_too_large refusal that leaves the session usable.
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($ArtifactRoot)
if (-not $IsWindows -or -not [IO.Directory]::Exists($root) -or $root -notmatch '[\\/]\.dsh[\\/]artifacts[\\/]') { throw 'Use an existing private workspace artifact directory on Windows' }
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $repo 'tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1')
. (Join-Path $repo 'tools/mo2-vfs-launcher/lib/xedit-client.owned.ps1')

function Assert($Condition, [string]$Message) { if (-not $Condition) { throw $Message } }

# --- configurable cap -----------------------------------------------------------------
$saved = $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES
try {
    Remove-Item Env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES -ErrorAction SilentlyContinue
    Assert ((Get-XeditClientOwnedReplyMaxBytes) -eq 64MB) 'default reply cap must be 64 MiB'
    $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES = '1048576'
    Assert ((Get-XeditClientOwnedReplyMaxBytes) -eq 1048576) 'explicit reply cap must be honoured'
    $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES = '1'
    Assert ((Get-XeditClientOwnedReplyMaxBytes) -eq 64MB) 'too-small override must fall back to the default'
    $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES = 'nonsense'
    Assert ((Get-XeditClientOwnedReplyMaxBytes) -eq 64MB) 'non-numeric override must fall back to the default'
} finally {
    if ($null -eq $saved) { Remove-Item Env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES -ErrorAction SilentlyContinue }
    else { $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES = $saved }
}

# --- live pipe exchange: over cap -> structured refusal, under cap -> parsed reply -----
$script = Join-Path $root 'owned-reply-server.ps1'
@'
param([Parameter(Mandatory)][string]$PipeName, [Parameter(Mandatory)][int]$ReplyBytes)
$server = [IO.Pipes.NamedPipeServerStream]::new($PipeName, [IO.Pipes.PipeDirection]::InOut, 1,
    [IO.Pipes.PipeTransmissionMode]::Message, [IO.Pipes.PipeOptions]::None, 65536, 65536)
try {
    $server.WaitForConnection()
    $buffer = [byte[]]::new(4096)
    $null = $server.Read($buffer, 0, $buffer.Length)
    if ($ReplyBytes -le 0) {
        $text = '{"ok":true,"command":"system.ping","result":{"status":"ok"}}'
        $bytes = [Text.Encoding]::UTF8.GetBytes($text)
    } else {
        $text = '{"ok":true,"command":"system.ping","result":{"blob":"' + ('A' * $ReplyBytes) + '"}}'
        $bytes = [Text.Encoding]::UTF8.GetBytes($text)
    }
    $server.Write($bytes, 0, $bytes.Length)
    $server.Flush()
} finally { $server.Dispose() }
'@ | Set-Content -Path $script -Encoding utf8

function Test-Pipe([int]$ReplyBytes, [int]$Limit) {
    $pipeName = 'xedit-owned-limit-' + [guid]::NewGuid().ToString('N')
    $child = Start-Process -FilePath (Get-Command pwsh).Source `
        -ArgumentList @('-NoProfile', '-NonInteractive', '-File', $script, '-PipeName', $pipeName, '-ReplyBytes', "$ReplyBytes") `
        -PassThru -WindowStyle Hidden
    try {
        $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES = "$Limit"
        $watch = [Diagnostics.Stopwatch]::StartNew()
        while (-not ([IO.Directory]::GetFiles('\\.\pipe\') -contains $pipeName) -and $watch.ElapsedMilliseconds -lt 5000) { Start-Sleep -Milliseconds 50 }
        return Invoke-XeditClientOwnedPipe -Owner ([Diagnostics.Process]::GetProcessById($child.Id)) -PipeName $pipeName `
            -Json '{"command":"system.ping","args":{}}' -TimeoutMs 8000
    } finally {
        if (-not $child.HasExited) { $child.Kill(); $child.WaitForExit(5000) | Out-Null }
    }
}

try {
    $small = Test-Pipe -ReplyBytes 0 -Limit 1048576
    Assert ($small.ok -eq $true -and $small.result.status -eq 'ok') 'a reply under the cap must parse normally'

    $threw = $null
    try { $null = Test-Pipe -ReplyBytes (2MB) -Limit (1MB) } catch { $threw = $_.Exception.Message }
    Assert ($null -ne $threw) 'a reply over the cap must throw'
    Assert ($threw -like 'reply_too_large:bytes=*:limit=1048576') "unexpected oversize message: $threw"
    $parts = $threw.Split(':')
    $bytes = [int]($parts[1] -replace '^bytes=', '')
    Assert ($bytes -gt 1MB) "reported byte count must exceed the cap (got $bytes)"

    # A larger configured cap must let the same reply through.
    $large = Test-Pipe -ReplyBytes (2MB) -Limit (8MB)
    Assert ($large.ok -eq $true) 'a reply within a raised cap must parse normally'
} finally {
    Remove-Item $script -Force -ErrorAction SilentlyContinue
    if ($null -eq $saved) { Remove-Item Env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES -ErrorAction SilentlyContinue }
    else { $env:BGS_XEDIT_OWNED_REPLY_MAX_BYTES = $saved }
}

Write-Host 'owned reply limit: PASS'
