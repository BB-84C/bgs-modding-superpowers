# DeepSeek Harness adapter (Windows)

Use one configuration-only bundle for the BGS toolkit. It registers `bgs-mo2`, `bgs-xedit`, `bgs-kb`, and the product's skill catalog. It does not ship executables, copy the xEdit launcher, or activate the other harnesses' hooks. Nothing in the bundle selects a game, a game install, or an MO2 profile.

## Prepare

- Use the materialized `plugins/bgs-modding-superpowers` tree built with relative MCP paths, or a source checkout with all three MCP servers already built and their dependencies present. Keep the product tree and its shared PowerShell client at a stable path. Use Windows, Node 22 or newer, PowerShell 7 (`pwsh` on PATH), a supported DSH 0.2 release, and compatible BBFF Scope.
- Copy [deployment.example.json](deployment.example.json) into a private directory and fill in the four local paths. `productRoot` is the chosen product tree. `workspaceRoot` is the allowed DSH ROOT session directory. `nodeExe` is the full path to `node.exe`. `runtimeRoot` is a stable writable directory under the workspace's `.dsh`, separate from the output archive and from the game or MO2 installs. Its parent must already exist. Optionally set `stockExecutable` to one trusted, installed xEdit executable and `allowedStockRoots` to the corresponding list of permitted physical game directories (parents of `Data`). Set both or neither. The generator does not use the system temp directory.

- For MO2 asset reads, optionally set `pythonExe` to an absolute path to a Python 3.11+ executable, for example one in a dedicated virtual environment. If omitted, the MO2 sidecar uses the DSH host's `python` on `PATH`. Install the runtime dependencies into that interpreter or virtual environment (`pyfomod>=1.1.0`, `py7zr>=0.21`, `typer>=0.15`, `pydantic>=2.10`). The generated MO2 row loads the two Python packages from the selected product tree and replaces the host's `PYTHONPATH` for that row alone. It does not use the workspace as a Python import root or depend on user-site installs. No Python installation or package download runs during adapter preparation.

From the directory containing [prepare.mjs](prepare.mjs), set `$deployment` to that JSON file and `$output` to a new absolute directory below the workspace's `.dsh/artifacts`, with an existing parent. Use the actual path rather than a junction or symlink alias.

```powershell
node ./prepare.mjs $deployment $output
if ($LASTEXITCODE) { throw 'Adapter preparation failed' }
$env:TEMP = $env:TMP = $env:TMPDIR = $output
npm pack (Join-Path $output 'local-bundle') --offline --ignore-scripts --cache (Join-Path $output 'npm-cache') --pack-destination $output
if ($LASTEXITCODE) { throw 'Adapter packaging failed' }
```

The archive contains only the npm manifest and the Cordis patch. Scope candidates and local deployment paths are private. Keep all generated files out of version control. The bundle points to the product and runtime directories, not to the archive's staging tree. KB uses the normal home cache and any `BGS_KB_USER_PACKS` configured by the user.

## Set Scope before enabling

1. Inspect existing Scope rules before using [prepare.mjs](prepare.mjs)'s `scope-candidates.json`. Ensure one `mcp` rule for each of the three server names and one `skill` rule for each listed skill, scoped to the intended workspace. Keep unrelated rules and settings. For a new rule omit `id`; for edits use the current rule ID and revision. Do not replace the whole rules file. Scope gates Agent visibility and calls, not process lifetime or filesystem permissions. Check the actual ROOT resolution and the separately configured behavior for unresolved ROOTs.
2. Install the archive using the DSH bundle installer. The four entries default to disabled, but existing profile overrides can take precedence. When replacing an older deployment, check that nobody is using an attached or dirty xEdit daemon, and confirm the effective rows and their new paths. Enable only `bgs-mo2-mcp`, `bgs-xedit-mcp`, `bgs-kb-mcp`, and `bgs-product-skills` after Scope is in force. Uninstall any superseded tool bundles before deleting the corresponding old Scope rules, since removing a rule from a still-loaded server can broaden access.
3. From a fresh allowed ROOT, fetch a skill body, check `bgs_kb_status`, and retrieve a real core KB record. Check that `mo2_session({})` is unbound and `xedit_status({})` has not started a daemon. From a fresh outside ROOT, BGS tools, MCP resources, instructions, and skills should be absent or refused. Include an unrelated control that remains available.

## Select an instance at runtime

- Store deployments' MO2 roots, profile names, xEdit executable paths, game modes, Data directories and `plugins.txt` paths as private data, not as server names, patches, or launcher copies. Use `mo2_session({ mo2Root, profile })` to select one instance, then read back `mo2_status`. The binding is shared by clients of the server. Coordinate access before rebinding or running MO2; do not treat the selected disk profile as proof of the Organizer's live profile. The bundle keeps MO2's `read-only` ceiling.
- For MO2, use `xedit_start` with the explicit `moRoot`, `moProfile`, `launcherPath`, `gameMode`, `dataPath`, and, when needed, `pluginsFile` fields appropriate to that instance. For a custom MO2 profile directory that cannot be resolved reliably from the instance, pass its verified `pluginsFile` explicitly rather than falling back to a same-named default directory. This bundle requires explicit target selection even if the DSH host inherited target defaults. Changing MO2's binding does not retarget an xEdit daemon. Verify the live profile separately before an in-VFS launch. Start without mutation consent for read-only work. Do not directly start the executable or PowerShell helper from a shell and do not silently stop, switch, or adopt a shared daemon.
- `launchMode: "stock-read-only"` is a distinct xEdit route for an explicit Data path, plug-in roster, executable and game mode. It does not accept an MO2 root/profile or mutation consent. One trusted executable and a private list of allowed physical game roots constrain this route. The tool validates the supplied `Data` directory and read-only roster against that policy when called. See the [xEdit MCP launch contract](../../tools/xedit-mcp/README.md) for accepted inputs and verification. No target is selected at startup, and switching between allowed roots does not require a new bundle. If the paired stock settings are omitted, the adapter does not inherit an approval policy from the DSH process.
- `xedit_start` acknowledges a background launch. Poll `xedit_status` at intervals, then verify health, the actual load order, and a known record. The 900 s readiness budget is separate from the verification window, MCP handshake, and individual tool-call timeout. After failed readiness an editor may still be running: consult the launch receipt and process identity before retrying.
