# Render your first scene in DeepSeek Harness

This example renders the Sleeping Giant Inn from an unmodified Skyrim Special Edition installation. It reads the game files without opening the game or saving a plugin.

Install and enable the scene and xEdit tools for your DSH workspace using the [Windows adapter guide](../scripts/dsh/README.md). For this example, configure the trusted xEdit executable (`stockExecutable`), allow the Skyrim installation directory (`allowedStockRoots`), and configure the scene renderer and GPU. In a fresh session in that workspace, check that `xedit_status` and `scene_view` are available. DSH prefixes tool names; use the names shown in your session's tool list. The examples below use the short tool names.

## Before your first call

- For a source checkout, install the dependencies **in the four server packages** using `pwsh -File scripts/install-mcp-runtime-deps.ps1`, then run `pwsh -File scripts/verify-plugin-bundle.ps1`. A release tree needs the matching native tools as well as Node packages. Verify `tools/bgs-scene/bin/bgs-scene-export.exe`, a compatible Godot GUI executable and an available GPU. The archive reader must resolve as `bgs-archive` on the host's PATH. Test this in the environment that starts DSH, not just in a different terminal.
- Use the local archive created by the [adapter guide](../scripts/dsh/README.md). Keep the archive at a stable private location while the profile depends on it. In DSH's bundle installer for the intended profile, install that archive after configuring BBFF Scope. Enable the four MCP entries and `bgs-product-skills` only in the scoped setup. In the target DSH shell, check `& $env:DSH_NODE_EXECUTABLE (Join-Path $env:DSH_INSTALL_DIR 'lib/bin.js') --profile <profile> --dump-config` for all five entries and no missing-entry warning. The CLI can rewrite the profile root file; run it only with permission to prepare that profile. A dump is not proof of tool registration. The xEdit and scene rows must share the same `BGS_XEDIT_SESSION_REGISTRY` and `BGS_XEDIT_EXPORT_ROOT`; their `TEMP` directories should differ. Never paste a local deployment manifest or configuration dump into public issues.
- Start a **new** DSH session in that workspace. `bgs_kb_status({})` should show the core pack; `xedit_status({})` should respond without starting a game or editor. Confirm the tools are unavailable outside the allowed workspace. Stop here if scope or prerequisites are wrong.
- This example uses Stock. An MO2 preview instead needs its profile, Python control plane and broker. Managed cold launch additionally requires a host-provided desktop launcher, adjacent slot helper and private state directory. Without those, use an already running Organizer verified on the correct profile; do not pass a different profile expecting an automatic switch.

## 1. Open the game's Data directory read-only

Replace `<absolute Skyrim Data path>` with the absolute path to the `Data` directory containing `Skyrim.esm`. Use `SkyrimSE` for both classic SE and the current Steam version.

```text
xedit_start({"launchMode":"stock-read-only","gameMode":"SkyrimSE","dataPath":"<absolute Skyrim Data path>"})
```

Keep the returned `xs_…` session ID. Call `xedit_status({"session":"<xs id>"})` at intervals until `data.status` is `ready`, then call `xedit_session({"session":"<xs id>"})`. If another process holds the same Data directory, wait for its owner to close it. Do not stop someone else's session.

## 2. Render one cell

```text
scene_view({"session":"<xs id>","cell":"000133C6"})
```

The first reply with an image shows the inn. No scene package or asset directory is required. The tool closes its one-shot renderer after capturing. To keep a PNG on disk without a JSON sidecar, add `"out":"<absolute output directory>","receipt":"inline"` to the call. The receipt remains in the tool response.

## 3. Change the viewpoint

To move the camera without rebuilding the scene for each shot, start a resident scene from the same xEdit session:

```text
scene_start({"session":"<xs id>","cell":"000133C6","preset":"interior"})
scene_camera({"session":"<sc id>","orbit":{"yaw":25,"pitch":6}})
scene_capture({"session":"<sc id>"})
```

Wait for the first frame **before** the last two calls. A long `scene_start` may return `data.status: "starting"` and an `sc_…` ID. Keep xEdit running, poll `scene_status({"session":"<sc id>"})` until ready, then call `scene_start({"session":"<sc id>"})` with the ID alone for the receipt. Open `data.png.path` before closing. Do not start the same room again. If the new `xs_…` returns `unknown_session`, verify both services' registry paths and the xEdit process instead of starting duplicates.

Use the `sc_…` ID returned by `scene_start` in the last two calls. Compare the first frame with the new capture. Camera moves do not avoid walls or props; if something fills the frame, call `scene_camera` with `preset: "interior"` to reset. When finished, call `scene_close` with the `sc_…` ID, then `xedit_stop` with the `xs_…` ID you started.

See [using-bgs-scene](../skills/using-bgs-scene/SKILL.md) for Fallout 4 interiors, exterior grids, and additional camera controls.
