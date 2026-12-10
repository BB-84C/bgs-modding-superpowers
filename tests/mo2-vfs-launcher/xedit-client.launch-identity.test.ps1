# Source-only: the launched-process identity contract the MCP binds a session to.
# The client must report the resolved image and the creation time in UTC ticks; a
# PID-only receipt is what produced "xedit-client launch did not supply its process
# identity" on long-loading Starfield launches.
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot '../../tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1'
$tokens = $null; $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors -join '; ') }
$defs = $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false)
foreach ($def in $defs) { . ([scriptblock]::Create($def.Extent.Text)) }
function Assert([bool]$condition, [string]$message) { if (!$condition) { throw $message } }

$image = 'D:\MO2\tools\xEdit\SF1Edit64.exe'
$live = [pscustomobject]@{ ProcessId = 4242; ExecutablePath = $image; CreationDate = [datetime]::UtcNow }
$identity = Get-XeditClientLaunchedIdentity -ProcessRow $live -FallbackImage 'D:\fallback\xEdit.exe'
Assert ($null -ne $identity) 'A live process row must produce an identity'
Assert ($identity.Image -ceq $image) 'Identity must use the observed image, not the fallback'
Assert ($identity.CreatedUtcTicks -match '^\d{18}$') 'Creation ticks must be 18 digits'
Assert ([long]$identity.CreatedUtcTicks -gt 0) 'Creation ticks must be positive'
# Same domain the owned target uses: DateTime.ToUniversalTime().Ticks, not FILETIME.
Assert ([long]$identity.CreatedUtcTicks -eq $live.CreationDate.ToUniversalTime().Ticks) 'Ticks must equal the observed creation time in UTC ticks'

$fallback = Get-XeditClientLaunchedIdentity -ProcessRow ([pscustomobject]@{ ProcessId = 4242; CreationDate = [datetime]::UtcNow }) -FallbackImage $image
Assert ($null -ne $fallback -and $fallback.Image -ceq $image) 'A row without an executable path may use the launch fallback image'

Assert ($null -eq (Get-XeditClientLaunchedIdentity -ProcessRow ([pscustomobject]@{ ProcessId = 4242 }) -FallbackImage $image)) 'A row without creation time must fail closed'
Assert ($null -eq (Get-XeditClientLaunchedIdentity -ProcessRow ([pscustomobject]@{ ProcessId = 4242; CreationDate = [datetime]::UtcNow }) -FallbackImage '')) 'A row without any image must fail closed'
Assert ($null -eq (Get-XeditClientLaunchedIdentity -ProcessRow $null -FallbackImage '')) 'No row and no image must fail closed'
Write-Output 'Launched-identity contract checks passed; no process was started.'
