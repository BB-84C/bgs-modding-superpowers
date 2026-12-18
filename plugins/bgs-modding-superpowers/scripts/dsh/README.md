# DeepSeek Harness adapter (Windows)

Use one configuration-only bundle for the BGS toolkit. It registers `bgs-mo2`, `bgs-xedit`, `bgs-kb`, `bgs-scene`, and the product's skill catalog. It does not ship executables, copy the xEdit launcher, or activate the other harnesses' hooks. Nothing in the bundle selects a game, a game install, or an MO2 profile.

## Prepare

- Use Windows, Node 22 or newer, PowerShell 7 (`pwsh` on PATH), DSH 0.2.x (from 0.2.2-rc.2) or 0.3.x (from 0.3.0-rc.3), and compatible BBFF Scope. Keep the product tree and shared PowerShell client at a stable path. Install **all four** servers' dependencies; the repository root is not an npm workspace. Prefer a source checkout, or use a fully materialized portable build with relative MCP paths. Do not mix a portable subset with scripts, skills or generated modules from another release.

From the **source checkout root**, choose the product root once. A plain clone has tracked `dist` files but needs the runtime packages. A complete portable distribution already contains them. For a portable tree missing just the SDK, point both commands at that tree, not the surrounding checkout:

```powershell
$product = (Resolve-Path .).Path  # or the absolute root of your prepared portable distribution
pwsh -NoProfile -File scripts/install-mcp-runtime-deps.ps1 -Root $product
if ($LASTEXITCODE) { throw 'MCP dependency installation failed' }
pwsh -NoProfile -File scripts/verify-plugin-bundle.ps1 -Root $product
if ($LASTEXITCODE) { throw 'MCP handshake failed' }
```

The installer uses `npm ci` when a lockfile exists and `npm install` otherwise, with `--omit=dev --ignore-scripts`. It does not rebuild stale code. If the portable tree lacks `tools/xedit-mcp/dist/session-registry.js`, `tools/mo2-assets-engine/src/mo2_assets_engine/asset_resolver.py`, or `skills/using-bgs-scene/SKILL.md`, use the source root or a fresh complete build; installing the SDK cannot repair a partial checkout. The handshake confirms discovery, **not** that a game or GPU is ready.
- Copy [deployment.example.json](deployment.example.json) into a private directory and fill in the four local paths. `productRoot` is the chosen product tree. `workspaceRoot` is the allowed DSH ROOT session directory. `nodeExe` is the full path to `node.exe`. `runtimeRoot` is a stable writable directory under the workspace's `.dsh`, separate from the output archive and from the game or MO2 installs. Its parent must already exist. Optionally set `stockExecutable` to one trusted, installed xEdit executable and `allowedStockRoots` to the corresponding list of permitted physical game directories (parents of `Data`). Set both or neither. The generator does not use the system temp directory.

- The adapter precreates two distinct shared directories for **only** xEdit and scene: `<runtimeRoot>\xedit-sessions` (`BGS_XEDIT_SESSION_REGISTRY`, where a live `xs_…` is published) and `<runtimeRoot>\bgs-xedit\exports` (`BGS_XEDIT_EXPORT_ROOT`, for authorized world snapshots). Keep per-server temporary directories separate. A common export root alone does not make session IDs visible. Keep the runtime separate from releases and artifacts; export consumers own and clean only their fresh per-call subdirectories. Do not launch a second independent adapter against a live registry.
- For the [first Stock render](../../docs/dsh-quickstart.md), use an automation-capable xEdit, the paired Stock settings, `pythonExe`, `sceneGodot`, `sceneAdapterIndex` and `sceneDeviceName`. Install `bgs-archive` on the DSH host's `PATH` before starting the host. A source checkout needs the matching native scene tools: follow the [native build instructions](../../tools/bgs-scene/README.md), then stage the Release executables (including `bgs-scene-export.exe`) in `tools/bgs-scene/bin/` in your own deployment, not a version-controlled tree. Do not assume an npm dependency install supplies native binaries.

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

## Verify the public configuration before enabling

For a release check, do not substitute your private overlay. From the source checkout, set the following variables to absolute paths. Use a disposable test workspace inside the provided scratch parent. The test requires a real Stock Skyrim SE installation as the **only** `allowedStockRoots` entry and a trusted `stockExecutable`. Close other users of that Data directory first. The test generates its own runtime and bundle; it does not modify DSH settings or install anything.

```powershell
$env:BGS_SCENE_TEST_ROOT = $scratch  # existing, caller-owned test parent outside the product
# From the target Host shell, use its Node and installation, not a global npm shim.
$env:BGS_DSH_PACKAGE_JSON = Join-Path $env:DSH_INSTALL_DIR 'package.json'
$env:BGS_DSH_TEST_PRODUCT_ROOT = $product
$env:BGS_DSH_TEST_DEPLOYMENT = $deployment
$env:BGS_DSH_TEST_RENDER = '1'  # requires a qualified GPU and the native prerequisites above
& $env:DSH_NODE_EXECUTABLE --test scripts/dsh/prepare.test.mjs scripts/dsh/public-session.test.mjs
```

Outside a Host shell, set `DSH_INSTALL_DIR` to the directory of the target `@deepseek-ai/dsh` package and `DSH_NODE_EXECUTABLE` to its Node binary. `BGS_DSH_PACKAGE_JSON` alone is also accepted as a package anchor; conflicting paths fail before any server starts. The driver resolves the scrubber from that installation's MCP client. The child command remains the one in the generated row. Check that nothing was skipped. Without `BGS_DSH_TEST_RENDER=1` the live probe verifies session discovery only: a selector-less `scene_start` should ask for a record/cell/worldspace, **not** report `unknown_session`. With rendering enabled, inspect the Sleeping Giant Inn PNG and verify session shutdown. The printed scratch workspace contains private paths, cache and receipts; inspect and clean only that workspace when done. Regenerate and reinstall earlier adapters missing the common registry rather than sharing `TEMP`.

## Set Scope before enabling

1. Inspect existing Scope rules before using [prepare.mjs](prepare.mjs)'s `scope-candidates.json`. Ensure one `mcp` rule for each of the four server names and one `skill` rule for each listed skill, scoped to the intended workspace. Keep unrelated rules and settings. For a new rule omit `id`; for edits use the current rule ID and revision. Do not replace the whole rules file. Scope gates Agent visibility and calls, not process lifetime or filesystem permissions. Check the actual ROOT resolution and the separately configured behavior for unresolved ROOTs.
2. Install the archive using the DSH bundle installer. The five entries default to disabled, but existing profile overrides can take precedence. When replacing an older deployment, check that nobody is using an attached or dirty xEdit daemon, and confirm the effective rows and their new paths. Enable only `bgs-mo2-mcp`, `bgs-xedit-mcp`, `bgs-kb-mcp`, `bgs-scene-mcp`, and `bgs-product-skills` after Scope is in force. Uninstall any superseded tool bundles before deleting the corresponding old Scope rules, since removing a rule from a still-loaded server can broaden access.
3. From a fresh allowed ROOT, fetch a skill body, check `bgs_kb_status`, and retrieve a real core KB record. Check that `mo2_session({})` is unbound and `xedit_status({})` has not started a daemon. From a fresh outside ROOT, BGS tools, MCP resources, instructions, and skills should be absent or refused. Include an unrelated control that remains available.

## Select an instance at runtime

- Store deployments' MO2 roots, profile names, xEdit executable paths, game modes, Data directories, `plugins.txt` paths, the qualified Godot executable and one qualified GPU adapter as private data, not as server names, patches, or launcher copies. Use `mo2_session({ mo2Root, profile })` to select one instance, then read back `mo2_status`. The binding is shared by clients of the server. Coordinate access before rebinding or running MO2; do not treat the selected disk profile as proof of the Organizer's live profile. The bundle keeps MO2's `read-only` ceiling.
- For MO2, use `xedit_start` with the explicit `moRoot`, `moProfile`, `launcherPath`, `gameMode`, `dataPath`, and, when needed, `pluginsFile` fields appropriate to that instance. For a custom MO2 profile directory that cannot be resolved reliably from the instance, pass its verified `pluginsFile` explicitly rather than falling back to a same-named default directory. This bundle requires explicit target selection even if the DSH host inherited target defaults. Changing MO2's binding does not retarget an xEdit daemon. Verify the live profile separately before an in-VFS launch. Start without mutation consent for read-only work. Do not directly start the executable or PowerShell helper from a shell and do not silently stop, switch, or adopt a shared daemon.
- `launchMode: "stock-read-only"` is a distinct xEdit route for an explicit Data path, plug-in roster, executable and game mode. It does not accept an MO2 root/profile or mutation consent. One trusted executable and a private list of allowed physical game roots constrain this route. The tool validates the supplied `Data` directory and read-only roster against that policy when called. See the [xEdit MCP launch contract](../../tools/xedit-mcp/README.md) for accepted inputs and verification. No target is selected at startup, and switching between allowed roots does not require a new bundle. If the paired stock settings are omitted, the adapter does not inherit an approval policy from the DSH process.
- `xedit_start` acknowledges a background launch. Poll `xedit_status` at intervals, then verify health, the actual load order, and a known record. The 900 s readiness budget is separate from the verification window, MCP handshake, and individual tool-call timeout. After failed readiness an editor may still be running: consult the launch receipt and process identity before retrying.

- The scene server is a thin wrapper over `tools/bgs-scene/scripts/bgs_scene_worker.py`. `scene_start({ package })` launches one resident Godot worker per session and returns its session id; `scene_camera`, `scene_capture` (returns the PNG inline), `scene_apply_records`, `scene_status`, `scene_close` and `scene_world_capture` address that id. Without a selector a tool only defaults to the single live session; several sessions require an explicit id. Capture defaults to 1280x720 with MSAA 0, so the image an agent receives is already 720p. `sceneGodot`, `sceneAdapterIndex` and `sceneDeviceName` in the deployment file pin the Godot executable and the qualified GPU adapter; they are private host data, not bundle defaults.