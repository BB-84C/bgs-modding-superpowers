$ErrorActionPreference = "Stop"

# Validate every shipped skill instead of a fixed name list: the list drifts, the
# convention does not. Each skills/<dir>/SKILL.md must carry YAML frontmatter whose
# `name` matches its directory and a trigger-bearing `description`, plus a title and
# a non-empty body.
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$skillsRoot = Join-Path $repoRoot "skills"
if (-not (Test-Path $skillsRoot)) { throw "Missing skills directory: $skillsRoot" }

$skillFiles = Get-ChildItem $skillsRoot -Directory | ForEach-Object {
    $file = Join-Path $_.FullName "SKILL.md"
    if (-not (Test-Path $file)) { throw "Skill directory without SKILL.md: $($_.Name)" }
    $file
}
if ($skillFiles.Count -lt 10) { throw "Expected the shipped skill set, found $($skillFiles.Count) SKILL.md files" }

foreach ($file in $skillFiles) {
    $content = Get-Content $file -Raw
    $match = [regex]::Match($content, "(?s)^---\r?\n(.*?)\r?\n---\r?\n(.*)$")
    if (-not $match.Success) { throw "$file has no YAML frontmatter" }

    $frontmatter = @{}
    foreach ($line in ($match.Groups[1].Value -split "\r?\n")) {
        $entry = [regex]::Match($line, "^([a-z_]+):\s*(.*)$")
        if ($entry.Success) { $frontmatter[$entry.Groups[1].Value] = $entry.Groups[2].Value.Trim() }
    }

    $directory = Split-Path (Split-Path $file -Parent) -Leaf
    if ($frontmatter["name"] -ne $directory) {
        throw "$file frontmatter name '$($frontmatter["name"])' does not match its directory '$directory'"
    }
    if ([string]::IsNullOrWhiteSpace($frontmatter["description"]) -or $frontmatter["description"].Length -lt 40) {
        throw "$file needs a real description (what it is for and when to load it)"
    }

    $body = $match.Groups[2].Value
    if ($body -notmatch "(?m)^##\s+\S") { throw "$file has no section headings" }
    if (($body -replace "\s", "").Length -lt 400) { throw "$file body is too thin to be useful" }
}

Write-Host "Skill bootstrap checks passed ($($skillFiles.Count) skills)."
