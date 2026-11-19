# DeepSeek Harness adapter (Windows)

This adapter reuses the three portable MCP servers, bundled core KB and domain skills. It does not run the other clients' startup hooks or register a standalone BGS tool. The generated Cordis bundle is local-only and its four entries are disabled by default. Load `using-bgs-modding-superpowers` on demand in an allowed workspace.

## Requirements

- The **materialized** `plugins/bgs-modding-superpowers` product (or an extracted copy of that subtree), not the development `tools/` tree. Keep the three MCP runtimes and their bundled `node_modules`, `skills/`, the PowerShell client and broker, and `knowledge/bgs-kb/packs/core/` together. No Node MCP build or npm dependency install is needed for that distribution.
- Windows, Node ≥22, PowerShell 7 (`pwsh` on the DSH child's PATH), DSH ≥0.2.2-rc.2 in the 0.2 line, and compatible enabled BBFF Widgets/family root and Scope. The adapter uses DSH's stock MCP and filesystem skill-provider rows.
- Existing MO2 installation, explicit test profile, installed Python control-plane plugin and broker. For asset tools, the `python` that DSH resolves must be ≥3.11 with `mo2-mcp-sidecar` (`pyfomod>=1.1.0`, `py7zr>=0.21`) and `mo2-assets-engine` (`typer>=0.15`, `pydantic>=2.10`). The adapter does not install any of these or change MO2 configuration.
- For xEdit, use the automation-capable executable configured for the selected MO2 installation, that profile's `plugins.txt`, the exact game mode, and the MO2 instance's actual game `Data` path. Do not substitute an arbitrary source build or write to game data.

## Prepare a local bundle

Copy [instance.example.json](instance.example.json) to a private file outside the product checkout and replace the nulls. Use full local Windows paths; `mo2Profile` is one profile directory name. `workspaceRoot` is the **allowed root session directory**, not the product install or the MO2 root. `productRoot` is the materialized subtree itself. Prefer an existing dedicated test profile, not a personal play profile.

Run the following from the directory containing [prepare.mjs](prepare.mjs). Set `$instance` to the private JSON file and `$output` to a new absolute directory under that workspace's `.dsh/artifacts` with an existing, non-aliased parent.

```powershell
node ./prepare.mjs $instance $output
if ($LASTEXITCODE) { throw 'Adapter preparation failed' }
$env:TEMP = $env:TMP = $env:TMPDIR = Join-Path $output 'runtime'
npm pack (Join-Path $output 'local-bundle') --offline --ignore-scripts --cache (Join-Path $output 'npm-cache') --pack-destination $output
```

The generator writes only in the new output directory, creates private runtime scratch directories, and launches nothing. Package only `local-bundle`, never the whole output directory. Keep the generated `scope-candidates.json`, private configuration and tarball out of version control and releases. Leave the materialized product at its configured path for the life of the local bundle.

## Set Scope before enabling the bundle

1. Inspect Scope's existing rules and exposed names. Its rule editor can add a rule for each `scope-candidates.json` entry; do not replace the existing rules document. For the documented Scope API, create with `upsert` using `rule: { kind, name, workspaces }` **without** `id`; edit only with the actual ID returned by Scope. A `check-rule` success does not prove an edit exists. Use the current rules revision, re-read after each change, and stop on conflicts rather than replacing or expanding existing rules. One rule per server covers current and future namespaced tools and their MCP instruction/resource entries; one rule per skill covers the actual skill name. There is no separate `tool` rule because this adapter adds no standalone tools. If a skill name is already used by another workspace, resolve that collision before enabling; Scope rules operate on names.
2. Read back rules as active and not ignored. Preserve unrelated rules and settings, including `unknownCwd`. Scope gates Agent visibility and invocation for normally resolved roots; it is not a filesystem sandbox and does not stop profile-level MCP processes. Its rules use the initial root session path (including subdirectories), not a later working-directory change or a realpath lookup of aliases. With the existing `unknownCwd=open` setting, a fresh unresolved root is not guaranteed to be isolated.
3. Use DSH's bundle installer with the absolute local `.tgz` path; no build script is required. Read back the four effective rows as disabled before enabling them. If upgrading a previously enabled installation, existing profile overrides can win over these defaults: confirm lifecycle safety and disable the old rows before replacing the bundle. Enable only the new `bgs-mo2-mcp`, `bgs-xedit-mcp`, `bgs-kb-mcp`, and `bgs-product-skills` entries after the rules are in force. `restart-required` is not activation. MO2 binding may start its Python sidecar immediately; its `read-only` ceiling is not filesystem sandboxing.

## Check the installed configuration

- From a fresh allowed root, use `mcp__bgs-mo2__mo2_session({})` and `mcp__bgs-mo2__mo2_status({})`. Compare instance, bound profile, plugin counts, broker connection and sidecar status. The bound profile is a disk selection, **not** proof of the running Organizer's active profile. Independently verify the live profile via the broker before an in-VFS xEdit launch; if it differs, stop rather than silently switching. Verify a core KB query and one skill body from this root.
- First read `mcp__bgs-xedit__xedit_status({})`. Only with authorization for a new managed xEdit process, invoke `mcp__bgs-xedit__xedit_start` without mutation consent (`starfieldRedPill: false` for a read-only Starfield smoke test). `xedit_start` acknowledges the background launch with `starting`; `xedit_status` reads that job's state, not a blocking launch. Poll at spaced intervals, stop on `failed`, and verify health, a nonempty loaded file list and the identity and fields of a known record. `xedit_session` can auto-start, so do not use it as the initial probe. If a shared daemon already exists, do not restart, flush, stop, or adopt it without authorization.
- The 900 s PowerShell readiness window is separate from the 180 s post-launch verification window; both happen in the background. Allow both windows plus launch and cleanup overhead in the smoke test's overall polling plan. The 240000 ms DSH `toolCallTimeoutMs` applies to one RPC, with headroom for multi-call operations; it does **not** bound the duration of the background launch. Likewise `startupTimeoutMs` covers the MCP handshake, not xEdit's cold startup. Do not infer readiness from `starting`, an MCP tool list, or an empty file list.
- From a fresh **different** root directory, check that the BGS tools, skills and MCP sections are absent and that direct calls by known tool/skill name and related MCP resource dispatch are rejected or unavailable. Check that an unrelated capability is still available. A similarly prefixed sibling path is a useful negative control. Keep both root resolutions and results; catalog previews alone do not prove isolation.
