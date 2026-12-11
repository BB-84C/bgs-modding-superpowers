# `view`：一条命令从 xEdit 当前会话取到一张帧

`bgs_scene_worker.py view` 是产品主线的入口：给定一个正在跑的 xEdit automation daemon、一组 REFR、
一个机位，它自己完成「读记录 → 导出包 → 起 worker → 取帧」，返回 PNG 与回执。不经过 MO2，不经过
共享 MCP。

## 用法

```text
python tools/bgs-scene/scripts/bgs_scene_worker.py view \
  --work-root <DIR> --session-id <ID> \
  --game starfield|fallout4|skyrim-se-classic|skyrim-ng \
  --xedit-pid <PID> --record <FILE>:<FORMID> [--record ...] \
  --root <FROZEN_ASSET_ROOT> [--cdb <FILE>]  # --cdb 仅 starfield，必填
  --exporter <bgs-scene-export.exe> [--diagnostic <bgs-scene.exe>] \
  [--camera '<one JSON object>']   # 不传则按加载实例的包围盒自动取景
  --out <DIR> \
  --device hardware --adapter-index <N> --device-name "<exact adapter>" \
  [--godot PATH] [--width N --height N --msaa N] [--root-block N] \
  [--keep-session] [--keep-package]
```

成功：stdout 一条 `bgs-scene-view/v1` JSON（`png` / `records` / `package` / `manifest` / `worker`），
并在 `--out` 下写 `<session_id>-view.png` 与 `<session_id>-view.json`。失败：stderr
`{"ok":false,"error","code"}`，非零退出。

## 步骤（全部有证据落盘）

1. **读 xEdit**：`scripts/xedit_pipe.py` 直连 `\\.\pipe\xedit-<pid>`，逐条 `system.ping` /
   `files.list` / `records.get` / `elements.get`。
   - 7 个 REFR 叶按 `REFR_FIELDS` 顺序读；较新 contract 有 `valueDetails` 时用 `bitsHex`（逐位精确），
     旧 contract（如 0.21）没有时从 `elements.get` 的显示值反推 f32 bits，回执标
     `bit_source:"display-value"`。
   - REFR 自己没有 `XSCL` 子记录时按引擎默认 1.0 补 `3F800000`，回执标 `bit_source:"engine-default"`。
   - base 记录从显示名 `... [STAT:XXXXXXXX]` 取，模型文件名从 base 的 `Model\MODL` 读；逻辑路径统一成
     `meshes/<小写>/...nif`（导出器的 root 相对写法）。
2. **导出**：把读到的记录写成 `bgs-scene-view-manifest/v1`（xEdit pid/文件表/记录/相机），作为
   `--source-manifest` 传给 exporter——它的 sha256 会进包里的 `producer.source_manifest_sha256`，
   所以「这帧来自哪次读」是可追溯的。位姿用 `starfield_ref_math` 按包 `game` 选读法
   （starfield = 引擎逆旋转；native dialect = 导出器直接 `Rz(θ)`）。
3. **渲染**：复用 `start` 的内部实现（stage 闭包校验、GPU 序号/名字校验、ready 校验），再
   `camera` + `capture`，随后 `close`（除非 `--keep-session`）。
4. **产物**：PNG 复制到 `--out`；包目录和 manifest 默认删除（`--keep-package` 保留），避免运行目录膨胀。

## 当前边界

- 只支持「给定已加载的 xEdit 会话」；daemon 的启动/加载等待不在 `view` 里（隔离 daemon 见
  `docs/04-xedit-isolated-daemon.md`）。
- 一个 `--record` 是 REQU 的 FormID 定位；CELL 级批量列举（按 cell 自动收集 REFR）还没做。
- `--record` 是 REFR 的 FormID 定位；`--cell <FORMID>` 读整个 CELL（见下节）。

## `--cell`：整室取景

```text
python tools/bgs-scene/scripts/bgs_scene_worker.py view --work-root W --session-id inn \
  --game skyrim-se-classic --xedit-pid PID --cell 000133C6 --root FROZEN_ROOT \
  --asset-archive "...\Data\Skyrim - Meshes0.bsa" --asset-archive "...\Data\Skyrim - Textures3.bsa" \
  --bgs-archive ...\bgs-archive.exe \
  --exporter ...\bgs-scene-export.exe --out OUT --adapter-index 1 --device-name "NVIDIA GeForce RTX 4090"
```

步骤：① 把仓内 `scripts/xedit/bgs_cell_roster.pas` 写进 daemon，对目标 CELL 自己的
Persistent/Temporary 子组跑一遍，得到 `ROSTER|refr|base|MODL|pos|rot|scale`；② 丢掉 marker
（名字含 `marker`、`markers/` 前缀）；③ 给了 `--asset-archive` 就按逻辑路径从 BSA/BA2 冻结
NIF 与依赖纹理到一个会话根（`bgs-archive`），没给就用 `--root` 里的现成资产；④ 对每个不同
NIF 做单模型预检，导不出的对象**降级剔除**并写进回执 `cell.degraded`（每对象一条 reason）；
⑤ 用 `--refr-list` 交给 exporter（会话镜像给带空格的目录名加下划线别名，避免 `--refr-list`
的空白分隔）；⑥ `--frame interior`（默认）按房间包围盒在胸口高度取景，`auto` 回退到外部
三分之四机位。

回执 `bgs-scene-view/v1` 的 `cell` 含 `rows/markers/models/instances/degraded`，另有
`refr_list`、`asset_mirror`、`asset_archives` 供复核。

### 契约配对

exporter 与 Godot product 必须来自同一次构建：包里的 `budgets` 会与 product 的默认上限对齐，
混用得到 `default_limit` / `budget_exceeded`（exit 65）。当前上限 4096 models / 4096 instances /
65536 draws（scene-data 的整室预算，`b90be73`）；换 exporter 就同步重建 product。

### 未覆盖

预检剔除的大头在 exporter 侧：未解释的 NIF block tail、没有 BSLightingShaderProperty 的
shape、非 BC1/DXT 纹理格式（mod 的 BC7）、顶点布局变体、非不透明多层材质。按仓内规则这些应
逐项降级而不是整对象拒绝；本仓只加了 BS100 lighting 非 0 子型按默认 diffuse+normal 投影。
`view --cell` 先把不可导对象列进 `cell.degraded`，保证场景先看得到。


## Merge smoke test

	ests/godot/test_runtime_smoke.py starts the real Godot product on a generated package and
asserts 
eady + one capture. The CPU suites never execute scene_runtime.gd, so a merge that
drops a runtime function (
ormal_source() was lost this way once) stays invisible to them.
Set BGS_SCENE_SMOKE_WORK, BGS_SCENE_EXPORTER, BGS_SCENE_GODOT and
BGS_SCENE_SMOKE_NATIVE_ROOT (a frozen classic root); the Starfield case additionally needs
BGS_SCENE_SMOKE_STARFIELD_ROOT and BGS_SCENE_SMOKE_CDB. Without them each case skips.

## Cell freezing from the skipped ledger

iew --cell no longer runs a per-model preflight against an older exporter. The roster export
reports every skipped model as <nif>:<code>:<message>; when the message ends with a logical
path, iew freezes that path into the asset root and re-exports until no new dependency shows
up. cell.degraded in the receipt is that ledger, and cell.frozen_dependencies lists what the
freezer added.


## Persistent session and warm path

iew --keep-session is the stable interactive interface: the worker stays alive after the first
frame and the existing camera, capture, pply-records, status and close subcommands drive
it with the same --work-root and --session-id. Do not change that contract for performance work.

iew also keeps a content-addressed cache under <work-root>/view-cache:

- mo2-assets/ backs mo2-assets --cache-dir, so repeated MO2 scans are seconds;
- materialized/<key> reuses a resolved asset root for the same --asset-source and roster;
- packages/<key> reuses an export for the same exporter, roster, budgets and asset tree;
- cameras/ and workers/ remember the computed interior camera and a live worker, so a second
  iew of the same room is a camera + capture (about five seconds) instead of a full start.

iew --reuse-worker opts into that last behaviour: the worker started by the first view is left
alive, and later views of the same cached package drive it directly. Receipts carry a 	imings
object with one entry per phase plus cache_hit_* flags.

## Interior defaults, rosters and empty frames

- An interior iew --cell renders with a perspective camera at 75 degrees vertical FOV unless
  --projection/--fov say otherwise; outside --cell, or with --frame auto, the preview keeps
  the orthographic default. The preview side file is written through command_start, so the
  projection only takes effect when start actually receives it (a bug fixed 2026-12-10: earlier
  frames claimed perspective but were staged without preview.json and rendered orthographic).
- The roster comes from the daemon's cell.references command (contract 0.31+); the Pascal
  gs_cell_roster.pas script is only the fallback for older runtimes and the receipt records
  cell.roster_source. The daemon reports raw radians, the package dialect wants degrees.
- An empty or invalid shading frame degrades instead of failing: the worker publishes the frame,
  sets capture.diagnostic.degraded / diagnostic_degraded with covered/invalid counts and
  keeps the session alive. A resident session therefore survives edits that move every object out
  of the camera; callers must read the coverage numbers to tell "nothing in frame" from
  "renderer broke". Only genuine contract violations (wrong size/revision/PNG bytes) still fail.
- The cached interior camera is keyed by a CAMERA_LOGIC_VERSION; bump it whenever the framing
  math changes so warm packages do not replay an old camera.

## Lighting (package `lights[]` + `cell_lighting`)

`view --cell` lights a cell from the cell itself; no flag is needed.

- The exporter carries an optional `lights[]` table (`id`, `formId`, `base`, `kind: "omni"`,
  `position`, `rotationDegrees`, `scale`, `radius`, `color`, `flags`, optional `flicker`) and a
  `cell_lighting` block (`cell`, `ambient`, `directional`, `fog`, `units`). A package exported without
  them is byte-identical to before, and the validator admits the tables only when present.
- The worker builds the exporter's `--light-list` from the roster it already read, through the
  product module `cell_lights` (`bgs-scene-light-list/v1`). Order: `--light-list`, then
  `BGS_SCENE_LIGHT_LIST`, then the module. Only a daemon with `cell.references` can build it.
- The runtime maps the nearest N lights (8 by default, `light_limit` in the preview side file) onto
  `OmniLight3D`, and takes ambient colour/energy, the directional tint and fog from `cell_lighting`.
  Authored LIGH radii are engine-local spheres (a candle is ~10 BU); the preview widens them to a
  readable pool (`clamp(radius * 10, 320, 1100)`) and the receipt states how many lights came from
  the package (`cell.lights`, `cell.cell_lighting`).
- For native interiors with a nonempty authored light set, the synthetic directional key and fill
  do not contribute specular light. Their established diffuse energy and the authored lights are
  unchanged. The runtime setup receipt reports the two lights' effective settings under
  `preview_synthetic_lights`. Unlit packages, exteriors and Starfield retain their existing values.
- Flicker is carried by the contract but not animated yet; the worker hands the exporter the
  17-column arm and drops the optional flicker triples.

### Fallout 4 height-fog preview

For the ordinary distance fog and lights, give `view --cell FORMID --light-list LIGHTS.txt` to
an exporter with light-list support. To project authored height fog, also pass
`--fo4-height-fog LIGHTING.json` to `view`, or to `start --scene SCENE.json` on an already lit
package. The sidecar is `bgs-scene-lights/v1` with `game: "fallout4"` and matching interior
`cell.file` / `cell.formId`. It augments preview settings without rewriting the package. The
worker uses `cellLighting.effective`, not the unmerged local lighting or template by itself.

- `Environment.fog_height` = mean of `nearHeightMid` and `farHeightMid`. Source Z and Godot Y
  align with the same sign and scale, so the numeric height is unchanged by the basis conversion.
- `Environment.fog_height_density` = `(low - high) / max(mean(nearHeightRange, farHeightRange), 1 BU)`
  clamped to ±0.02, where `low` is the mean of `fogNearScale` and `fogFarScale` and `high` is
  `highDensityScale` times the mean of `fogHighNearScale` and `fogHighFarScale`. Two zero ranges
  or equal densities contribute no height dependence. Positive values thicken fog below the plane.
- This is a single [Godot Environment fog](https://docs.godotengine.org/en/stable/classes/class_environment.html#class-environment-property-fog-height-density),
  not FO4's independent near/far height ramps, four fog colors or volumetric scattering. The
  distance preview keeps the package's near color and density `clamp(0.22 / fogFar, 0.00002, 0.02)`.
  `start.cell_fog` reports Godot's adopted settings; `view.cell.height_fog` reports the mapping.
  Earl Sterling’s House (`00001E44`) has identical low/high scales: it retains ordinary distance
  fog, with zero additional height density.
