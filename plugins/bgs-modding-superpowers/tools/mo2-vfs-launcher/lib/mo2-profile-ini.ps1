# Patch only the selected_profile value in [General]; Latin1 is a byte-preserving view.
function Get-Mo2SelectedProfileField([string]$Text) {
    $sections = [regex]::Matches($Text, '(?m)^[ \t]*\[([^\r\n\]]+)\][^\r\n]*')
    $general = @($sections | Where-Object { $_.Groups[1].Value -ieq 'General' })
    if ($general.Count -ne 1) { throw 'ModOrganizer.ini must contain exactly one [General] section' }
    $start = $general[0].Index + $general[0].Length
    $end = @($sections | Where-Object { $_.Index -gt $start } | Select-Object -First 1)
    $length = $(if ($end.Count) { $end[0].Index } else { $Text.Length }) - $start
    $fields = [regex]::Matches($Text.Substring($start, $length), '(?im)^[ \t]*selected_profile[ \t]*=[ \t]*([^\r\n]+)')
    if ($fields.Count -ne 1) { throw 'ModOrganizer.ini [General] must contain exactly one selected_profile' }
    $value = $fields[0].Groups[1]
    return @{ value = $value.Value; index = $start + $value.Index; length = $value.Length }
}

function ConvertTo-Mo2ProfileByteArray([string]$Profile) {
    $payload = if ($Profile -cmatch '^[a-zA-Z0-9 _.-]+$') { $Profile } else {
        # Escape the entire UTF-8 payload when needed, so no hex digit can be
        # interpreted as part of the previous QSettings escape.
        ([Text.Encoding]::UTF8.GetBytes($Profile) | ForEach-Object { '\x{0:x2}' -f $_ }) -join ''
    }
    return "@ByteArray($payload)"
}

function ConvertFrom-Mo2ProfileValue([string]$Value) {
    $v = $Value.Trim().Trim('"')
    if ($v -notmatch '^@ByteArray\((.*)\)$') { return $v }
    $payload = $Matches[1]
    $buf = [Collections.Generic.List[byte]]::new()
    foreach ($m in [regex]::Matches($payload, '\\x[0-9a-fA-F]{2}|\\\\|.')) {
        if ($m.Value.StartsWith('\x') -and $m.Length -eq 4) { $buf.Add([Convert]::ToByte($m.Value.Substring(2), 16)) }
        elseif ($m.Value -ceq '\\') { $buf.Add(92) }
        else { $buf.Add([byte][char]$m.Value) }
    }
    return [Text.Encoding]::UTF8.GetString($buf.ToArray())
}

function Read-Mo2SelectedProfile([string]$Path) {
    (Get-Mo2SelectedProfileField ([Text.Encoding]::Latin1.GetString([IO.File]::ReadAllBytes($Path)))).value
}

function Set-Mo2SelectedProfile([string]$Path, [string]$Expected, [string]$Value) {
    $enc = [Text.Encoding]::Latin1
    $before = $enc.GetString([IO.File]::ReadAllBytes($Path))
    $field = Get-Mo2SelectedProfileField $before
    if ($field.value -ceq $Value) { return }
    if ($field.value -cne $Expected) { throw 'selected_profile changed outside this operation; no INI bytes overwritten' }
    $next = $before.Substring(0, $field.index) + $Value + $before.Substring($field.index + $field.length)
    # Replace atomically on the same volume. Never restore a whole INI snapshot.
    $temp = Join-Path ([IO.Path]::GetDirectoryName($Path)) ('.mo2-profile-' + [guid]::NewGuid().ToString('N') + '.tmp')
    try {
        [IO.File]::WriteAllBytes($temp, $enc.GetBytes($next))
        if ($enc.GetString([IO.File]::ReadAllBytes($Path)) -cne $before) { throw 'ModOrganizer.ini changed before atomic replace' }
        [IO.File]::Replace($temp, $Path, [NullString]::Value)
        if ($enc.GetString([IO.File]::ReadAllBytes($Path)) -cne $next) { throw 'ModOrganizer.ini readback differed from the single-field update' }
    } finally {
        if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) }
    }
}
