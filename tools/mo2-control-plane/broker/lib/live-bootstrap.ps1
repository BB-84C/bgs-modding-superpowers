function Get-Mo2ControlPlaneLiveBootstrapSupportedCommands {
    return @(
        "system.ping",
        "system.capabilities",
        "launch.start",
        "launch.status",
        "launch.wait",
        "launch.stop"
    )
}

function Test-Mo2ControlPlaneLiveBootstrapCommand {
    param(
        [string]$Command
    )

    return (Get-Mo2ControlPlaneLiveBootstrapSupportedCommands) -contains $Command
}

function Get-Mo2ControlPlaneLiveBootstrapSupportedSchemaVersion {
    return 1
}

function Resolve-Mo2ControlPlaneLiveBootstrapRoot {
    param(
        [string]$Path
    )

    if ([string]::IsNullOrWhiteSpace($Path)) {
        throw "Missing live bootstrap root"
    }

    try {
        return (Resolve-Path -Path $Path -ErrorAction Stop).Path
    }
    catch {
        throw "Live bootstrap root not found: $Path"
    }
}

function Read-Mo2ControlPlaneLiveBootstrapJsonFile {
    param(
        [string]$RuntimeRoot,
        [string]$FileName,
        [string[]]$RequiredFields
    )

    $path = Join-Path $RuntimeRoot $FileName
    if (-not (Test-Path $path -PathType Leaf)) {
        throw "Missing live bootstrap file: $FileName"
    }

    try {
        $document = Get-Content -Path $path -Raw | ConvertFrom-Json -AsHashtable -ErrorAction Stop
    }
    catch {
        throw "Malformed live bootstrap file: $FileName"
    }

    foreach ($field in $RequiredFields) {
        if (-not $document.ContainsKey($field) -or $null -eq $document[$field]) {
            throw "Malformed live bootstrap file: $FileName"
        }
    }

    if ([string]$document.schemaVersion -ne [string](Get-Mo2ControlPlaneLiveBootstrapSupportedSchemaVersion)) {
        throw "Unsupported live bootstrap schemaVersion in ${FileName}: $($document.schemaVersion)"
    }

    return $document
}

function Test-Mo2ControlPlaneLiveBootstrapProcess {
    param(
        [object]$ProcessId
    )

    $parsedProcessId = 0
    if (-not [int]::TryParse([string]$ProcessId, [ref]$parsedProcessId)) {
        return $false
    }

    if ($parsedProcessId -le 0) {
        return $false
    }

    return $null -ne (Get-Process -Id $parsedProcessId -ErrorAction SilentlyContinue)
}

function Get-Mo2ControlPlaneLiveBootstrapMo2Root {
    param(
        [string]$RuntimeRoot
    )

    # <MO2 root>\plugins\Mo2AgentControl\bootstrap\runtime
    $pluginDir = Split-Path -Parent (Split-Path -Parent $RuntimeRoot)
    $pluginsDir = Split-Path -Parent $pluginDir
    return (Split-Path -Parent $pluginsDir)
}

function Test-Mo2ControlPlaneLiveBootstrapMo2AtRoot {
    param(
        [string]$Mo2Root
    )

    try {
        $running = Get-CimInstance Win32_Process -Filter "Name = 'ModOrganizer.exe'" -ErrorAction Stop |
            Where-Object { $_.ExecutablePath -and ((Split-Path -Parent $_.ExecutablePath) -ieq $Mo2Root) } |
            Select-Object -First 1
        return ($null -ne $running)
    }
    catch {
        return $false
    }
}

function Get-Mo2ControlPlaneLiveBootstrapRepublishTimeout {
    $timeout = 20
    if ($env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS -and [int]::TryParse($env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS, [ref]$null)) {
        $parsed = [int]$env:BGS_XEDIT_MO2_BOOTSTRAP_WAIT_SECONDS
        if ($parsed -ge 0 -and $parsed -le 300) { $timeout = $parsed }
    }
    return $timeout
}

function Get-Mo2ControlPlaneLiveBootstrapRuntime {
    param(
        [string]$LiveRoot
    )

    $runtimeRoot = Resolve-Mo2ControlPlaneLiveBootstrapRoot -Path $LiveRoot
    $status = $null
    try {
        $status = Read-Mo2ControlPlaneLiveBootstrapJsonFile -RuntimeRoot $runtimeRoot -FileName "status.json" -RequiredFields @("schemaVersion", "state", "mo2Pid")
    }
    catch {
        $status = $null
    }

    if ($null -eq $status -or -not (Test-Mo2ControlPlaneLiveBootstrapProcess -ProcessId $status.mo2Pid)) {
        # A MO2 that just restarted leaves the previous process's runtime files behind until
        # the plugin publishes its own. Treat a dead mo2Pid as "not published yet" while a
        # MO2 at this root is alive and wait for it, instead of failing the whole launch.
        $mo2Root = Get-Mo2ControlPlaneLiveBootstrapMo2Root -RuntimeRoot $runtimeRoot
        $timeoutSeconds = Get-Mo2ControlPlaneLiveBootstrapRepublishTimeout
        $deadline = (Get-Date).AddSeconds($timeoutSeconds)
        # A missing or mid-write status.json is equally "not published yet"; only refuse
        # outright when no MO2 at this root could ever publish one.
        if (-not (Test-Mo2ControlPlaneLiveBootstrapMo2AtRoot -Mo2Root $mo2Root)) {
            throw "Stale live bootstrap file: status.json"
        }
        while ($true) {
            if ($null -ne $status -and (Test-Mo2ControlPlaneLiveBootstrapProcess -ProcessId $status.mo2Pid)) { break }
            if ((Get-Date) -ge $deadline) {
                throw "Stale live bootstrap file: status.json (the running MO2 at $mo2Root did not publish a live runtime within ${timeoutSeconds}s; check $mo2Root\logs\mo_interface.log for plugin init errors)"
            }
            Start-Sleep -Milliseconds 500
            try {
                $status = Read-Mo2ControlPlaneLiveBootstrapJsonFile -RuntimeRoot $runtimeRoot -FileName "status.json" -RequiredFields @("schemaVersion", "state", "mo2Pid")
            }
            catch {
                $status = $null
            }
        }
    }

    $endpoint = Read-Mo2ControlPlaneLiveBootstrapJsonFile -RuntimeRoot $runtimeRoot -FileName "endpoint.json" -RequiredFields @("schemaVersion", "transport")
    $capabilities = $null

    if ([string]::IsNullOrWhiteSpace([string]$status.state)) {
        throw "Malformed live bootstrap file: status.json"
    }

    if ([string]::IsNullOrWhiteSpace([string]$endpoint.transport)) {
        throw "Malformed live bootstrap file: endpoint.json"
    }

    if ([string]$endpoint.transport -eq "named-pipe") {
        $null = Get-Mo2ControlPlaneIpcDiscoveryValue -Endpoint $endpoint
    }
    elseif ([string]$endpoint.transport -eq "stdio") {
        $capabilities = Read-Mo2ControlPlaneLiveBootstrapJsonFile -RuntimeRoot $runtimeRoot -FileName "capabilities.json" -RequiredFields @("schemaVersion", "methods")

        if ($capabilities.methods -isnot [System.Collections.IEnumerable] -or $capabilities.methods -is [string]) {
            throw "Malformed live bootstrap file: capabilities.json"
        }

        foreach ($methodName in $capabilities.methods) {
            if ([string]::IsNullOrWhiteSpace([string]$methodName)) {
                throw "Malformed live bootstrap file: capabilities.json"
            }
        }
    }
    else {
        throw "Unsupported live bootstrap transport: $($endpoint.transport)"
    }

    return [ordered]@{
        root = $runtimeRoot
        status = $status
        capabilities = $capabilities
        endpoint = $endpoint
    }
}

function Invoke-Mo2ControlPlaneLiveBootstrapRequest {
    param(
        [hashtable]$Request,
        [string]$LiveRoot
    )

    try {
        $runtime = Get-Mo2ControlPlaneLiveBootstrapRuntime -LiveRoot $LiveRoot

        if ([string]$runtime.endpoint.transport -eq "named-pipe") {
            return Invoke-Mo2ControlPlaneNamedPipeRequest -Request $Request -Endpoint $runtime.endpoint
        }

        if ($runtime.capabilities.methods -notcontains $Request.command) {
            throw "Live bootstrap does not advertise command: $($Request.command)"
        }

        switch ($Request.command) {
            "system.ping" {
                $result = [ordered]@{
                    status = [string]$runtime.status.state
                }
            }
            "system.capabilities" {
                $result = [ordered]@{
                    commands = @(
                        foreach ($commandName in (Get-Mo2ControlPlaneLiveBootstrapSupportedCommands)) {
                            if ($runtime.capabilities.methods -contains $commandName) {
                                $commandName
                            }
                        }
                    )
                }
            }
            default {
                $error = New-Mo2ControlPlaneError -Code "unsupported_command" -Message "Live bootstrap does not support command: $($Request.command)"
                return New-Mo2ControlPlaneResponse -Request $Request -Ok $false -Error $error
            }
        }

        return New-Mo2ControlPlaneResponse -Request $Request -Ok $true -Result $result
    }
    catch {
        $error = New-Mo2ControlPlaneError -Code "transport_error" -Message $_.Exception.Message
        return New-Mo2ControlPlaneResponse -Request $Request -Ok $false -Error $error
    }
}
