# Render your first scene in DeepSeek Harness

This example renders the Sleeping Giant Inn from an unmodified Skyrim Special Edition installation. It reads the game files without opening the game or saving a plugin.

Install and enable the scene and xEdit tools for your DSH workspace using the [Windows adapter guide](../scripts/dsh/README.md). For this example, configure the trusted xEdit executable (`stockExecutable`), allow the Skyrim installation directory (`allowedStockRoots`), and configure the scene renderer and GPU. In a fresh session in that workspace, check that `xedit_status` and `scene_view` are available. DSH prefixes tool names; use the names shown in your session's tool list. The examples below use the short tool names.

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

Use the `sc_…` ID returned by `scene_start` in the last two calls. Compare the first frame with the new capture. Camera moves do not avoid walls or props; if something fills the frame, call `scene_camera` with `preset: "interior"` to reset. When finished, call `scene_close` with the `sc_…` ID, then `xedit_stop` with the `xs_…` ID you started.

See [using-bgs-scene](../skills/using-bgs-scene/SKILL.md) for Fallout 4 interiors, exterior grids, and additional camera controls.
