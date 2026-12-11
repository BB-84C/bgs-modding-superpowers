# 便携世界取帧 job（world-capture，T5 同族）

一个**有限 job**：装载一次按 pin 固定的便携世界（自包含 GLB）或原生外景，按机位表连拍 1–16 张 PNG，
写 `capture.json`，退出。它不是常驻 worker，没有 ready/response 往返；进程契约（owned
work root、stage 闭包、自有 profile、隐藏窗口、真实 exit code 证明、输出全 pin）复用
T5 `bgs_scene_worker.py` 的实现，argv 不复用常驻 worker 的：本 job 要**正常渲染循环**
（`--disable-render-loop` 下启动后新挂的几何不渲染），所以不带 `--disable-render-loop`、
不带 `--render-thread safe`。

- Godot 端：`godot/world_capture.gd`（入口 `--script res://world_capture.gd -- --world-capture <config> <bytes> <sha256>`）
- CPU 侧合同：`scripts/world_capture_contract.py`（准入、机位归一、世界 pin、回执校验）
- 测试：`tests/godot/test_world_capture.py`（不需要 Godot 与设备）

## 1. job config（schema `bgs-scene-world-capture/v1`）

```json
{"schema":"bgs-scene-world-capture/v1",
 "world":{"path":"<abs>.glb","bytes":N,"sha256":"<64-hex>"},
 "resolution":{"width":1280,"height":720},
 "antialiasing":{"msaa_samples":0},
 "device":{"kind":"hardware"},
 "device_name":"NVIDIA GeForce RTX 4090",
 "output":"<abs 输出目录>",
 "camera_limits":{"near":5.0,"far":2000000.0},
 "frames_per_pose":4,
 "poses":[{"id":"pose-01","camera":{"eye":[0,200,500],"look_at":[0,0,-500],"up":[0,1,0],"fov":62}}]}
```

硬规则（两侧同一套，任何一条不满足，CLI 在发作业前就拒）：

- `world` 必须是绝对路径 + 正整数字节数 + 小写 64-hex sha256；文件必须是 glTF 2.0 二进制
  （`glTF` magic / version 2 / 声明长度等于实际字节 / 首个 chunk 为 JSON）。`verify_world_pin` 做这三项校验。
- `resolution` 每维 64..8192；`antialiasing.msaa_samples ∈ {0,2,4,8}`；`device.kind` 只有 `hardware`
  （WARP 只做显式回归，不走这个 job）；`camera_limits` 满足 `0 < near < far`。
- `poses` 1..16 条，`id` 是 1..64 个 `[A-Za-z0-9_-]` 且不重复。
- 机位相机形如 T5 的绝对相机（`eye/look_at/up`），**额外**要求 `span` 与 `fov` 二选一：
  - `span`：正交相机（T5 现有形状；实测 Godot 正交 `size` 是**半高**，有效竖直范围 = 2×span）。
  - `fov`：透视相机，1..179 度。
  - `look_at - eye` 与 `up` 不能平行。
- `device_name` 与 worker 在 ready 时读到的适配器名逐字比对；不符即失败（无 fallback）。
- 输出目录由 CLI 传绝对路径，worker 自己创建 `output/`。

可选字段（有默认值）：`frames_per_pose`（默认 4，每机位先空转这么多帧再取图）、`water_material`
（把层名 `WATER_*` 的网格换成半透明水材质，默认 true）、`bto_tint`（把 `BTO_*` 的 stock cutout
图集染色，默认 true）、`ambient_energy`/`exposure`/`fog_density`、`sun_rotation_degrees`/`sun_energy`/`sun_shadow`。

## 2. 回执（schema `bgs-scene-world-capture-result/v1`）

`<output>/capture.json`：

- `schema`、`ok:true`
- `device{name,driver,method,adapter_type,api_version,render_loop_enabled,rd_present}`（运行值，不是配置值）
- `viewport{width,height,instance_id,msaa_samples}`、`camera{instance_id,owner_viewport,near,far}`
- `frames[]`：每张 `{id, width, height, png{path,bytes,sha256}, camera{...实际应用值}, render_info{objects,primitives,draw_calls}}`
- `world{layer_nodes{...}}`、`frames_processed`、`elapsed_ms`、`color_space`、`scope`

失败时 worker 写 `<output>/failed.json`（`ok:false`、`code`、`detail`）并以
64（参数/pin/形状）、65（世界装载/seam）、70（设备）、73（输出/写盘）、74（取图/回读）之一退出。

CLI 侧校验：`check_receipt(receipt, job, verify_files=True)` 复核设备名、d3d12、视口尺寸、
逐帧 id 顺序、PNG 字节数/sha256 与 IHDR 尺寸。

## 3. 设备与图形前提

- 硬件 D3D12 + Mobile 方法 + 离散适配器 + 精确设备名 + 无 fallback；`RenderingDevice` 必须存在。
- 真窗口（`root.unfocusable` + `WINDOW_FLAG_NO_FOCUS`），不做 headless：headless 树不渲染，存不出 PNG。
- 取帧视口与相机必须同属一棵树：job 自己建唯一一个 SubViewport 与唯一一台 Camera3D，世界挂进去。
- 视口回读是**线性**色；写 PNG 前转 sRGB（否则整图偏暗）。
- 设备序号由调用方给（本机 `--gpu-index 1` = PCI bus 15 / 0F:00.0，桌面卡是 index 0）。

## 4. 它不是 scene package 会话

批处理不套 `state.apply`/`capture` 请求-响应协议：一次 job 装载一次，连拍 1..16 个机位，写回执、退出。需要实时临时调机位的室内会话仍走 T5 常驻 worker。

## 5. 原生外景输入（`scene_world_capture`）

也可传 `exterior_job_build.py` 输出的 `bgs-scene-exterior-view/v1` job。保留现有地形、物件包、LOD 页 pin，将 `poses` 换成 1..16 个透视机位。每个 pose 可选 `ground_offset_bu`（大于 5、至多 5000）：从实际 LAND/已裁切与缝合的 LOD 网格求地面高度，垂直平移 eye 与 look-at，保持航向和俯仰；没有地面命中则拒绝该机位。裙边、物件不充当地面。FO4/TES5 请求超过单个原生对象包上限（512 个不同模型或 4096 条放置）时，builder 按空间顺序拆完整的 REFR，冻结根、地形与 LOD 页仍只装配一次。

一次 `scene_world_capture {configPath}` 只起一个 Godot 进程，全部机位复用同一视口和相机，不重复装配。回执含进程号和退出码、首机位前装配耗时 `ready_ms`、逐帧实际相机、需求设置时的地面来源与高度，以及从该机位设置到 PNG 写完的 `elapsed_ms`（含暖帧、读回、编码，不含首装配）。输出帧顺序、字节数、SHA-256 与分辨率由 CLI 读回验证。
