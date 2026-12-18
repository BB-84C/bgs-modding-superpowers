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

### TES5 NG 室内人物（2026-12-12 首版）

`skyrim-ng` + `--frame interior` 时，`view` 与 `roster` 会先把该 CELL 里**已启用**的 ACHR
解析成人物部件，再和室内的 REFR 一起交给同一个 `build_cell_scene`（`cell.actors` 记录解析
结果）。一个 ACHR 的部件是：

- FaceGen 头：`meshes/actors/character/facegendata/facegeom/<定义插件>/<本地 FormID 8 位
  小写 hex>.nif`（`FE xxx` 轻插件取 12 位本地号）；
- 服装/皮肤：`NPC_.DOFT` → OTFT `INAM` → ARMO `Armature` → ARMA，按性别取
  `Biped Model\Male\MOD2` 或 `Biped Model\Female\MOD3`；ARMA 的 `BOD2`/`BODT`
  First Person Flags 决定被覆盖的槽位，未被覆盖的槽位用 `NPC_.WNAM`（或 `RACE.WNAM`）
  皮肤 ARMO 的部件补上；
- 身高/体重按 `RACE.DATA` 与 `NPC_.NAM6`/`NAM7` 直接相乘（体重不插值，取记录值）。

实例 id 是 `actor-<8 位 ACHR>-<部件序号 02>`，位置/朝向直接取 ACHR：朝向是 CK 的顺时针
`Z` 角，按列向量矩阵转换时 `Z` 取负一次、`X`/`Y` 原样换算弧度。骨架不评估，所有部件用
NIF 的静态绑定姿态，回执标 `actor_bind_pose_approx`。单个部件导不出或记录不完整只会降级
该 ACHR（`cell.actors[].degraded`），不牵连整室。

未做且不要当成已做：动画/骨架姿态、FaceTint 合成、体重形变、头发物理。BC1 和 BC3 的
裁切阈值取自 `NiAlphaProperty`；没有阈值的旧包仍用 0.5。

### FO4 室内人物（2026-12-12 首版）

`fallout4` + `--frame interior` 走同一条人物通路，读记录用的是 FO4 的字段形状：

- 性别取 `NPC_.ACBS\Flags` 的 `Female`；身高取 `NAM4`（Height Max，缺失时 `NAM6`）乘
  `RACE.DATA` 的 `Male Height`/`Female Height`，再乘 ACHR 的 scale（范围值不插值，取记录上限）；
- 服装：`DOFT` → OTFT `INAM` → ARMO，ARMO 通过 **`Models` 数组**（每项 `INDX` + `MODL`→ARMA）
  给出其 addon，不是 TES5 的 `Armature` 列表；ARMA 仍按 `Biped Model\Male\MOD2` /
  `Female\MOD3` 取网格、`BOD2` First Person Flags 决定覆盖槽，未被覆盖的槽用 `WNAM`
  （或 `RACE.WNAM`）皮肤 ARMO 补；
- FaceGen 头同样是 `meshes/actors/character/facegendata/facegeom/<plugin>/<id>.nif`；
- 朝向和实例 id 与 TES5 一致，回执为 `actor_bind_pose`；所有部件共用同一个 ACHR 变换，
  不再按部件类型抬高。

在支持 `fo4_facegen_v1` 的导出器上，`--place-matrix-file` 的 FaceGeom 模型行后可紧跟一行：
`facegen MODEL (none|INDEX|rgb R G B) HAIR_TOP_COVERED "SKELETON" "BASE" "LUT"`。三个路径是
冻结目录中的逻辑路径，缺失时用 `""`。由当前 xEdit 记录生成，输入也进场景包缓存键：

- `RACE.ANAM` 的男女字段同名，按性别取对应骨架。装备占用 `30 - Hair Top` 时不再画穿过帽子的头发，
  保留发际线和胡须。完整角色不画 `NeckGore` 断口，眼球湿润反射层不投成实心灰壳。
- `RACE.DFTM/DFTF` → TXST 的 `Textures (RGB/A)\\TX00`，或 `MNAM` 指向的 BGSM 的 diffuse。
  FaceGen 的 `FaceCustomization` 色页本身已含妆容与肤色，并非白底遮罩；预览将基础头部页相对
  低频底色的细节乘进去，不把两张完整的肤色重复压暗。缺页时只画已有的色页。
- `NPC_.HCLF` → CLFM。`FNAM` 有 `Remapping Index` 时，`CNAM` 是 0–1 的 Y 坐标，头发灰度作 X；
  `HNAM` 指向发色表，扩展表取 `HLTX`。没有普通表时可用 NIF 纹理组第 3 槽。直接颜色则取 `rgba` 的 RGB。
- BGSM `bAlphaTest` 或 NIF `NiAlphaProperty` 测试位决定裁切；`iAlphaTestRef` 或 NIF 的阈值字节
  写为 `raster.alpha_test_ref`。BC1、BC3 不再按材质路径筛选。作者只声明 source-over 的睫毛、毛发
  按原图 alpha 混合，不把透明度当成裁切阈值。

### FO4 蒙皮绑定姿态（2026-12-12）

FO4 的蒙皮不在 `NiSkinInstance` 里：shape 的 skin 引用指向 `BSSkin::Instance`，它给出骨骼顺序
和 `BSSkin::BoneData`；后者每根骨一个 `NiTransform`（NiBound 16 + Matrix33 36 + Vector3 12 +
float 4 = 68 字节）。顶点侧的骨骼权重/索引在 BSVertexData 的 `Skinned`（0x40）位之后：四个
hfloat 权重加四个 byte 索引，共 12 字节，位置在 vertex colour 之后、eye data 之前。

读法是 `bind_i = world(bone_i) * row_i`，按作者权重混合后乘 `inverse(world(shape))` 回到
shape 局部空间，避免下游重复施加节点变换。关键是骨架的来源：身体、衣服和手的骨节点含有旋转，
FaceGeom 的同名节点却可能只是单位旋转的占位。头部必须按名字取 `RACE.ANAM` 骨架累乘出的
模型空间矩阵。Third Rail 的男性居民 `001D1F48` 在占位矩阵下各骨变换差到 37 BU，使用骨架后
差值小于 0.001，头与颈部转正。骨架缺少动态发束节点时，发束跟随同形状的头绑定。眼球跟踪的
`BSEyeCenterExtraData` 不影响静态几何，不因该块丢弃整个头。`metadata.skin` 记录骨数、匹配数、
离散度和已混合顶点数。衣服的分段尾部只记录，不做动画、物理或 TRI 形变；也不从 `PNAM`/`HDPT`
单独重建缺失的 FaceGen。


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


## Bound the interior asset search

For Starfield, an exporter that supports `--collect-missing REPORT.json` is queried in scan-only
mode until its `bgs-scene-missing-assets/v1` report has no new paths. A successful scan does
not write a package: the worker reserves time for one ordinary export after discovery. Older
exporters still use the skip ledger, including logical paths containing spaces, and preserve the
last usable package while trying a new round.

`view --cell` defaults to 24 rounds and a 240 s asset-stage budget. For diagnostics, override
with `--asset-max-rounds` and `--asset-time-budget` (seconds). If the search reaches a cap and a
usable package can be produced, it still renders and the view receipt carries
`degraded: "asset_convergence_cap"` and `assets.unresolved[]` (the known outstanding paths,
not a claim that all missing assets have been discovered). A capped package is never published
as a complete package-cache hit. No usable package is still an error, not an empty render.

Stock Starfield cells reuse the exterior freezer's grouped exact-member extraction for NIFs and
scan-discovered dependencies. The archive index still decides the winning member; batching does
not widen a filter or allow the same logical asset from a losing archive to overwrite it.

The default Starfield interior camera uses the centre of the dominant same-height cluster of
navmesh seed markers, with a 1.65 m eye offset, and faces the densest cone of nearby props. It falls
back to furniture/door locations when no navmesh seeds are available. This is a preview heuristic,
not decoded NAVM geometry or a collision guarantee; explicit cameras are unchanged.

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
  cell.roster_source. The daemon reports DEGREES (`cell.references`, contract 0.33 marks it `rotationUnit: "degrees"`); the package dialect wants radians, so the worker converts exactly once.
- An empty or invalid shading frame degrades instead of failing: the worker publishes the frame,
  sets capture.diagnostic.degraded / diagnostic_degraded with covered/invalid counts and
  keeps the session alive. A resident session therefore survives edits that move every object out
  of the camera; callers must read the coverage numbers to tell "nothing in frame" from
  "renderer broke". Only genuine contract violations (wrong size/revision/PNG bytes) still fail.
- The cached interior camera is keyed by a CAMERA_LOGIC_VERSION; bump it whenever the framing
  math changes so warm packages do not replay an old camera.
## REFR list 单位约定（2026-12-10 定）

`--refr-list` 每行是 `instance_id logical_nif x y z rotx roty rotz scale`，其中**旋转的单位是弧度**。

- 数据源头 `cell.references` 给的是**角度**（契约 0.33 起回复里带 `rotationUnit: "degrees"` 显式标出），
  所以写 refr-list 的那一步必须把角度转成弧度，**恰好转一次**。
- exporter 的 `native_placement(Vec3 translation, Vec3 rotation_radians, float scale)` 按弧度直接用，
  **不做任何单位转换**。漏转 = 所有朝向几乎不转；转两次 = 朝向 ×57.3。
- `--place-matrix` 走的是十六个已经带好旋转的矩阵元素，不受这条约定影响。

## TES5 折射材质

TES5 `BSLightingShaderProperty` 的 `Refraction` / `Fire_Refraction` 标志或非零 `refractionStrength`
表示该面需要读取背后的场景颜色。当前单层材质不模拟折射，只跳过这个面，在导出证据记为
`refraction_not_drawn:block N`；同一 NIF 的普通表面照常导出。不按模型或贴图名过滤。

## 灯光与 cell lighting（2026-12-10 定）

`export-scene-package --light-list <file>`（`bgs-scene-light-list/v1`）把 cell 的灯和照明带进
`scene.json`：`lights[]`、`cell_lighting`、`counts.lights`。**不带这个参数时三个键都不出现**，
所以其余适配器和既有包字节不变。

- 每行 `light <id> <refr> <ligh> <kind> <x> <y> <z> <rx> <ry> <rz> <scale> <radius> <r> <g> <b> <flags>`
  后面可选三列 flicker `period intensity movement`（17 列或 20 列都接受）；另有 `cell ...` 行给
  `file/formId/editorId/interior/ambient/directional/fog`。
- 单位：位置与半径是**原生 BU**，角度是**度**，颜色 0..1（游戏内存 0..255，除以 255，不做色彩空间变换）。
  `flags` 透传 xEdit 的原始整数，不按游戏共用位表解释；JSON 也保留 xEdit 的 `flagsBinary` 文本。
  旧 daemon 只给 flag 名称时，JSON 保留名称、原始整数留空；旧文本格式的整数列用 0 占位。
- 生成器 `scripts/cell_lights.py` 用 `cell.references {includeLightRadius:true}` 收集 TES5/FO4；
  一页足够时只调用一次。用行内 `baseLight` 和 `lightRadius`，已知 `XRDS` 有效时取绝对值覆盖原型半径；
  只有旧 daemon 没给对应字段时才回退到 `elements.children`。
- `bgs-scene-lights/v1` JSON 保留 xEdit 已合并继承关系的 `cellLighting.effective` 和 local/template，
  包括 FO4 的高度范围、高处雾色和密度/衰减比例。现有 `--light-list` 文本行用 effective 投影到
  ambient/directional/普通 fog；不承载高度雾。已用 FO4 `Fallout4.esm:00001E44` 的 0.38 回包验证 14 盏灯。

### 灯光 NIF 附着点（规则已定，TES5 不实现）

规则：**只有 LIGH base 自己带 `MODL` 时**，才把该 NIF 里 `AttachLight`/`NiPointLight` 节点的局部变换
乘进 REFR 变换；`model` 为空的 LIGH 是设计师单独摆的光源，位置就取 REFR 变换。**不做**"把 LIGH 关联到
附近某个物件 REFR"的推断。

TES5 实测没有对象，因此不实现（2026-12-10，lead 裁定）：

- 抽查 175 条 LIGH（分页覆盖 `Skyrim.esm` LIGH 集合 0–1250 / 约 1700，另加 40 条按 torch/lantern/
  candle/fire/lamp 命名的记录），**没有一条带 `MODL`**。
- 蜡烛吊灯 `candlehornchandelier01.nif`、壁烛 `candlehornwall01.nif`、火塘 `farmintlhfirepit03.nif`
  三个 NIF 里也没有 `NiPointLight`/`NiSpotLight`/`AttachLight`/`NiLight` 任何光源节点。

所以 TES5 的灯 = 纯 LIGH 记录 + REFR 变换。等 FO4/Starfield（那边 `LIGH`+`MODL` 常见）真正需要时，
在共享 exporter 里实现一次，并拿真实资产验收，不写没有验收对象的代码。

### Preview lighting

- For native interiors with a nonempty authored light set, the synthetic directional key and fill
  do not contribute specular light. Their established diffuse energy and the authored lights are
  unchanged. The runtime setup receipt reports the two lights' effective settings under
  `preview_synthetic_lights`. Unlit packages, exteriors and Starfield retain their existing values.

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
