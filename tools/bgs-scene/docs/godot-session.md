# Godot 开发态文件会话操作指南

一个 agent 可直接调用的常驻入口（后台启动、换相机、取帧、关闭）见
[Godot 常驻 worker 控制合同](godot-worker-control-contract.md)，实现为
[`scripts/bgs_scene_worker.py`](../scripts/bgs_scene_worker.py)；它复用本页的 wire，
不新增协议。

从源码启动与观察进程见[受管开发入口](godot-managed-entry.md)。用户 launch JSON
不是本页九字段 worker startup；原 SessionClient、控制与 close 合同保持不变。

当前源码提供一个可连续操作的 Godot worker：一次载入已完成的 CPU 场景包，随后在
同一进程中查询状态、替换绝对相机或实例矩阵、捕获画面并有序关闭。文件通道不需要
Creation Kit 或游戏进程。主控已正式作出
`ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL`，接受当前 Starfield 已资格化物理包的
同进程开发态文件控制及对应集成核验。[所属路线图](../../../docs/internal/roadmap.md)
负责关联本地正式接受记录；本指南提供可移植操作说明，不把有界接受扩大为全 G2 或发布接受。

这不是安装后的启动服务、MCP 工具、网络端口、数据库或 GDExtension。没有跨进程
恢复、自动重放、场景包替换、实例增删或任意 actor 修改器。当前输入仍是 Starfield
物理 frozen-root 包，不证明当前 MO2 VFS winner，也没有接入产品侧新鲜 xEdit 状态。
FO4/TES5 Godot 适配、完整 CELL/world、完整游戏 PBR、滤波精度、画面忠实度与性能
基线不在本指南的已验证范围内，`S4Complete=false`。

### 新增 Starfield REFR 来源接入（2026-11-16）

产品侧现有 Python 来源准备、CPU 导出计划及 apply/capture 回执关联接口见
[未保存 REFR 接入指南](godot-ref-ingress.md)。它复用本页文件会话，不增加 wire 字段、
CLI/MCP 注册、进程启动器或数据库依赖。来源更新带显式 caller admission head，保留
完整 metadata 与全部选中 raw f32 字段；sequence/revision 来自实际最近成功响应，
不是启动 ready。提交使用准备结果的原始 bytes，采用与捕获后必须接替新的 binding。

本页此前“尚未接入”的描述保留其持久控制接受时点；本轮主控已签署
`ACCEPT_BOUNDED_FRESH_XEDIT_GODOT_INGRESS`，独立终审无接受阻断项。接受仅覆盖本次
Starfield 两条明确选中、STAT base 的 REFR，经完整来源、CPU 包、同一 worker 采用和
三帧原生 2560×1440 捕获到正常关闭的链路。独立核验确认十四个 raw 字段恢复、插件盘
字节不变、PNG/raw 对应、恢复帧相同及分层正常退出；具体像素边界见新指南。
首次 20 分钟外层 child 租期失败仍为失败，后续显式选择 40 分钟；不是产品默认值或
空闲超时。本页原持久控制接受、其他未实现范围及 `S4Complete=false` 不变，不关闭全 G2。

## 1. 调用方准备与源码闭包

先按[场景包说明](scene-package.md)取得最终 `scene.json` 的绝对路径、实际字节数和
小写 SHA-256。不要消费尚未发布的 stage。调用方提供并核实 Godot 可执行文件、产品
源码和 staged 副本的 pins，准备普通本地、非盘根的 owned work root。源码、输入包、
原始资源、游戏安装、存档、临时目录和云盘都不能成为会话输出。保护目录由调用方显式
提供；路径守卫不认证所有权，也不是 OS sandbox 或对恶意同机写者的 no-follow 事务。

常驻 worker 的 shader 和其 include 都属于产品闭包，保持 `res://` 相对位置：

```text
project.godot
scene_worker.gd
scene_session_io.gd
scene_control.gd
scene_runtime.gd
scene_capture_config.gd
scene_package_validation.gd
scene_json_admission.gd
scene_residency_capture.gd
scene_residency_package.gd
scene_cell_residency.gd
bgs_preview.gdshader
position_contrast.gdshaderinc
```

有限入口另用 `scene_import.gd`，其当前产品闭包共七份，详见
[staging 说明](scene-package.md#源码-staging-与父控启动前提)。完整测试选择目前观察到
十份产品源加七份 GDScript 测试，共十七份；这是所选依赖图的结果，不是固定数量合同。
`prepare_tests.py` 根据所选 suite 根、字面资源引用与已声明依赖生成闭包和
`test-plan.json`；默认选择不等于全测试选择。以当次 manifest 的实际名单和 pins 为准。
不从源码 checkout 启动引擎，不继承旧 `.godot` 缓存。

### Starfield 室内分层材质

`fixed-opaque-two-layer-v1` 保持一个 PositionContrast 阶段；`fixed-opaque-n-layer-v1`
接收恰好三层和两个有序阶段。后一个阶段以第一个阶段的复合结果为输入。两者共享
[`position_contrast.gdshaderinc`](../godot/position_contrast.gdshaderinc) 与
[数值向量](position-contrast-v1-vectors.json)。每层和每张 mask 均验证实际 UV 流；
各阶段独立选择 RGBA 通道和作用的材质分量，禁用的 vertex/detail 因子取 1。

三层使用独立的 Forward+ 不透明变体：15 个材质纹理槽、2 个 blender mask 和
1 个 global detail mask，无额外 emissive 槽。纹理描述符和采样器状态不是同一预算。
Ready 的 `setup.layered_materials` 给出实际选用的表面数、RendererDevice 的限制读回
以及变体状态；不能接入时仍用该材质自身的 Layer0（保留其 UV、色彩和纹理），不会
丢掉表面。报告的负 per-stage limit 代表驱动没有给出该限制，不是物理纹理数。

### 批量机位抓图

`scene_capture` 的 `poses` 接收 1–8 个绝对 `{eye,look_at,fov?}`。一个常驻包 IPC
`capture` 传 `poses`（同时要求 `compact:true` 和 `fast:true`），消耗一个 request
sequence、按张计 capture budget。整批在第一张之前过输入、数量和累计输出预算；按
数组顺序逐帧渲染、校验 RGBA8 pin、无损编码，然后返回 `data.frames`。真实 GPU
或输出故障不会以成功的部分列表返回。用完恢复采用的 eye、look_at、span、up
及透视 FOV，不增状态 revision；可选 FOV 只对这一帧生效。不要在已经启动的旧版
worker 上假定支持，ready `setup.max_capture_poses` 是能力信号。

批量输出是文件，不含 inline PNG；`out` 的每张复制结果单独标注，未复制的原路径
随 `scene_close` 清理。单张不传 `poses` 时保留原行为。`scene_camera` 的 `ipc`
与 `phase_us` 分别记录传输和 worker 相机应用核验耗时；worker 数据是 IPC wait 的
组成部分，不加到总耗时第二次。

## 2. 启动配置与父控边界

### 精确九字段启动 JSON

入口 schema 为 `bgs-scene-godot-session/v1`。根字段**恰好九个**，全部必需；两个 limits
对象可为空，其内部字段可省略以取默认值。下面是占位模板，不是可直接提交的文件：

```json
{
  "schema": "bgs-scene-godot-session/v1",
  "session_id": "caller-generated-fresh-id",
  "scene": {"path": "<ABS_FINAL_SCENE_JSON>", "bytes": 123, "sha256": "<ACTUAL_64_LOWER_HEX>"},
  "capture_config": {"path": "<ABS_CAPTURE_JSON>", "bytes": 123, "sha256": "<ACTUAL_64_LOWER_HEX>"},
  "expected_device_name": "<EXACT_FRESH_QUALIFIED_DEVICE_NAME>",
  "work_root": "<ABS_EXISTING_OWNED_ROOT>",
  "output": "<ABS_NONEXISTENT_CHILD_SESSION_DIRECTORY>",
  "package_limits": {},
  "control_limits": {}
}
```

启动文件上限 65536 字节；路径/pin/严格 UTF-8 JSON/重复键/未知字段检查先于采用。
`scene` 和 `capture_config` 的 pin 形状精确为 `path,bytes,sha256`，长度在分配前核对，
一次读取后核对实际 SHA。`package_limits` 使用既有场景包 validator 的本地预算名称，
不混入控制或捕获预算。`output` 必须尚不存在，其父目录已存在且位于 owned root 下；
由 worker 创建会话目录，调用方不预建 `requests/responses/captures`。

捕获配置必须是 pinned 对象，schema 为 `bgs-scene-capture-settings/v1`。最小文件：

```json
{"schema":"bgs-scene-capture-settings/v1"}
```

默认 hardware、2560×1440、MSAA4、`aa_compare=false`。显式软件回归可用：

```json
{"schema":"bgs-scene-capture-settings/v1","device":{"kind":"software-regression"}}
```

此时未覆盖的尺寸/MSAA 取 640×360/MSAA0；父控仍须选择并核实软件适配器。
硬件不合格不会自动退到软件、低尺寸或其它后端。底层 CaptureConfig 支持
CLI > pinned 文件 > profile > 默认值，但 worker 实际调用 `resolve({}, file, {})`，
只采用文件及默认值，没有相机/尺寸/profile 的额外 worker CLI flags。各提供层先验证，
非法值不会被优先级覆盖而隐藏。`aa_compare` 不属于文件字段，worker 不调度 AA 比较。
启动相机沿用 CaptureConfig 的完整校验，包含其有限入口用的 `changed_eye` 一致性约束；
运行请求的相机只有 `eye/look_at/up/span`，不包含 `changed_eye`。

### 受管 Godot argv 模板

以下是**交给已有受管父控的参数模板，不是直接 shell 启动指令或已安装 launcher**。
替换全部占位符并保存原始 argv；`--` 后严格只有三个 flag/value 对，共六个参数：

```text
<QUALIFIED_GODOT_GUI> --path <ABS_STAGED_OWNED_PROJECT>
  --rendering-driver d3d12 --rendering-method mobile --gpu-index <FRESH_QUALIFIED_ORDINAL>
  --xr-mode off --disable-render-loop --script res://scene_worker.gd
  --log-file <ABS_OWNED_LOG>
  -- --session <ABS_STARTUP_JSON> --session-bytes <ACTUAL_STARTUP_BYTES>
  --session-sha256 <ACTUAL_STARTUP_SHA256>
```

当前资格化基线为官方 Godot 4.7.2 stable 标准 Windows、D3D12/Mobile；不自动升级，
也不是永远锁死该版本的产品政策。`--headless`/Dummy 只适合相应 CPU 测试，不证明渲染。
设备初始化可能早于脚本检查；脚本中的 no-focus 设置不能代替父控的桌面资格。

父控负责实际进程创建身份、原 Job/retained handle、私有非输入桌面、不抢焦点、物理
GPU 到 DXGI ordinal 的新鲜映射、精确设备名、格式/MSAA 能力、文件日志、执行租期和
正常退出证明。不要用设备名区分同名物理 GPU。私有开发验证 harness 只是一例受管
集成，不是此仓库已发布的通用启动器。

若隔离 `USERPROFILE`，父控必须在创建进程前准备其 `AppData/Local` 和
`AppData/LocalLow`，并在待用环境验证 flags=0 的 LocalAppData KnownFolder 成功、
非空、路径符合预期。单设环境变量或建空 profile 不足。目录重定向和 Job 不等于完整
文件系统隔离；本次环境资格只覆盖当前受管开发案例，不授权其它实例或全局驱动修改。
目录事项和当前 AA 取舍已关闭，本接口不引入新驱动、AA 或全局设置工作。

**执行租期属于调用方/父控配置，不是启动 JSON 的第十字段，也不属于 `control_limits`。**
当前 canary 分别采用 session child 20 分钟、finite child 4 分钟的显式执行预算；这是
一次实验的配置，不是产品硬上限或常驻服务寿命。等待到期、停止读文件和进程已经退出也不是同一件事。

### 常驻会话的父进程与空闲退出

`bgs_scene_worker.py start` 启动的 Godot 在独立 Windows Job 内。守护进程持有原始进程 HANDLE，
不重新按 PID 寻找进程：若 MCP 主机退出，或启动脚本尚未发布 `control.json` 就退出，守护进程
请求 `parent_exited`，给 Godot 约 1.7 秒写终结回执，然后关闭 Job。成功启动后，一次性 `start`
命令正常返回不等于 MCP 主机退出。普通不保留会话的 `view` 在命令期间持续依附启动脚本。
独立 CLI 可用 `--owner-pid PID` 指定长寿命宿主。

空闲超时默认 1,800 秒；可用 `start --idle-timeout-seconds N` 或环境变量
`BGS_SCENE_IDLE_TIMEOUT_SECONDS` 配置，MCP 会将环境变量传给 worker。时钟从 ready 开始，执行
中的命令不会被空闲计时中断，命令完成后重新计时；只读登记状态不保活。到时发布 `closed.json`
（`reason: "idle_timeout"`）并正常退出。MCP 确认进程已退出后在登记中保存 `closeReason`，
不再把它当作可操作会话；可用显式 `scene_close` 清理会话目录。终结回执本身仍不是 OS 退出证明。

## 3. ready、请求与状态身份

worker 完成包验证、实际设备/质量检查、全 mip 上传、装配和初始绝对状态应用后才
发布 `ready.json`，schema 为 `bgs-scene-godot-ready/v1`。调用方核对：

- `session_id/worker_pid` 与父控 retained 创建身份；PID 本身不是连续性证明。
- `scene={dataset_id,revision,entry_sha256}`、`scene_pin`、`package_revision` 与原包。
- `startup_pin/capture_config_pin`、`consumer_pins/dependency_pins` 与当次 staged 源。
- `initial_state`、`members`、`device/quality/setup`、资源上传与预算采用值/来源。
- 初始 `state_revision=0`、`next_sequence=1`。ready 是初始记录，不是持续更新的状态页。

包的 `revision` 全会话不变。`state_revision` 只在实际成功的 `state.apply` 后加一，
即使重复应用完全相同的状态也加一。`sequence` 是已消费正式请求文件的序号，从 1
开始；`request_id` 是回显/去重标识，不是文件名或 NodePath。

每个请求 schema 为 `bgs-scene-godot-control/v1`，根键精确为：

```json
{
  "schema": "bgs-scene-godot-control/v1",
  "session_id": "<READY_SESSION_ID>",
  "sequence": 1,
  "request_id": "query-initial-state",
  "scene": {"dataset_id":"<READY_DATASET_ID>","revision":1,"entry_sha256":"<ENTRY_SHA256>"},
  "op": "state.get",
  "payload": {}
}
```

scene 三字段必须与已载包完全对应。每次明确填写实际下一序列及需要的当前 revision，
不要从 ready 的初始值反复推测。调用方 ID 使用非空、无控制字符、最多 256 UTF-8 字节
字符串；ID 不用于路径。数字必须为有限安全 JSON 整数或相应有限 f32，不以 bool/字符串
代替数字。

| op | payload 精确形状 | 采用与绘制 |
|---|---|---|
| `state.get` | `{}` | 返回当前采用值和实际 runtime members，不修改或绘制 |
| `state.apply` | `expected_state_revision`，以及 `camera`、`placements` 至少一个；可选 `compact` 布尔 | 验证后应用绝对状态；只移动相机时复用已验证的 placement；成功 revision+1，不自动截图 |
| `capture` | `expected_state_revision`；可选 `compact` 布尔 | 捕获当前实际状态，不修改相机/实例、不重新上传 |
| `session.close` | `{}` | 发布响应及 closed，随后请求正常退出 |

camera 必须完整包含 `eye/look_at/up` 三分量数组及正 `span`。它是 source preview
坐标中的绝对正交相机，span 是垂直范围，水平范围由画幅比决定；eye 与 look_at 不重合，
up 非零且不平行视线。placements 是已知 `instance_id` 到 16 分量矩阵数组的非空对象。
新 worker 在 ready 的 `setup.compact_interaction_receipts` 声明支持精简回执。交互式镜头及截图用此能力：仅返回相机、状态版本、画质、校验的 draw 数和截图钉，不重复序列化整份网格/实例列表。`state.get`、默认协议以及记录更新仍可读完整状态。底层 `capture` 默认保留诊断/彩色双绘制和 PNG 解码逐字节核对。新版 MCP 的 `scene_capture` 默认请求单次彩色绘制，Python 校验实际 RGBA8 的尺寸与 SHA-256 后用 zlib level 1 输出无损 PNG。`diagnostic: true` 可明确请求原来的审计；不纂造 `covered` 或 `invalid` 数字。`delivery: "file"` 只返回 host-local 路径和钉；需要跨机器查看时仍可默认 inline；文件要跨 `scene_close` 保存就另给 `out`。`phase_us` 分列 worker 诊断、编码/解码、Python 校验/编码和 worker 请求往返；MCP 另报文件复制/发布及 inline base64。截图回执的 `render_performance` 记录 viewport CPU/GPU 渲染时间、draw calls 和 Godot 进程显存；手动绘制模式下 `engine_fps` 是引擎循环计数，**不是画面帧率**，也不等同于 MCP 往返耗时。

矩阵为 row-major、column-vector、有限 f32、仿射末行 `[0,0,0,1]`、正行列式。
平移位于索引 3/7/11，不是 Euler 或增量命令。

未提供的相机/实例保持现值。任何一项非法则整次请求不应用；有效候选检查所有关联 draw
的 `placement_source * surface.source_world`，保留既有 f32 乘法次序。source_world 已含
NIF root 一次，不重乘 root、不倒置乘序、不累计 delta。Godot 坐标变换沿用场景包定义。

## 4. 单次调用的 Python client 和 CLI

[`scripts/godot_session.py`](../scripts/godot_session.py) 不启动、停止、轮询等待或重放
worker。Python 调用面（模块放在调用方 import path 中）：

```python
from godot_session import SessionClient
client = SessionClient(work_root, session_dir, session_id, scene, protected_paths=())
client.submit(raw, sequence=N)  # raw 必须是原始 bytes
client.result(N)
client.status()
```

`scene` 是 ready 的三字段 scene 对象。所有路径由调用方提供绝对 owned 路径；把游戏、
存档、包/源输入保护路径传入 `protected_paths` 或 CLI `--protected-path`。client 还检查
自身产品树、环境 temp/云盘等已知保护树，但不自动发现所有真实安装。
`submit` 的 sequence 默认读取 ready 的初始 next_sequence，因此连续操作和重试都应
**显式传原请求 N**，不能把省略参数当作自动分配序列器。

下面均为单次 CLI 参数模板，续行合为一个 argv，所有占位符都须替换：

```text
python -B <PRODUCT>/scripts/godot_session.py submit
  --work-root <ABS_OWNED_ROOT> --session-dir <ABS_SESSION_DIR> --session-id <SESSION_ID>
  --dataset-id <DATASET_ID> --revision <PACKAGE_REVISION> --entry-sha256 <ENTRY_SHA256>
  --protected-path <ABS_PROTECTED_INPUT> --sequence <N> --request <ABS_ORIGINAL_REQUEST_JSON>

python -B <PRODUCT>/scripts/godot_session.py result
  --work-root <ABS_OWNED_ROOT> --session-dir <ABS_SESSION_DIR> --session-id <SESSION_ID>
  --dataset-id <DATASET_ID> --revision <PACKAGE_REVISION> --entry-sha256 <ENTRY_SHA256>
  --protected-path <ABS_PROTECTED_INPUT> --sequence <N>

python -B <PRODUCT>/scripts/godot_session.py status
  --work-root <ABS_OWNED_ROOT> --session-dir <ABS_SESSION_DIR> --session-id <SESSION_ID>
  --dataset-id <DATASET_ID> --revision <PACKAGE_REVISION> --entry-sha256 <ENTRY_SHA256>
  --protected-path <ABS_PROTECTED_INPUT>
```

`submit` 校验原 bytes，写 `.NNNNNNNN.json.pending`、flush/fsync、读回后 rename 为
`requests/NNNNNNNN.json`。不重新序列化，不覆盖已有叶，不清理另一写者的 pending。
worker 只看下一 ordinal，不 glob “最新文件”，不读 pending；未来序列文件不提前执行。
同序列同 bytes 重试只读原结果，不再次执行；不同 bytes 为 `sequence_conflict`。
新序列复用已消费的 request_id 会被 worker 拒绝，包括此前可恢复拒绝中已恢复的 ID。

`result(N)` 单读返回 `not_submitted`、`pending` 或 `responded`。普通回执核对实际原请求
SHA、schema/session/scene/sequence/request_id。`status()` 单读 ready/closed；其
`ready/closed` 是文件状态，不是 OS liveness，也不返回最新 adopted state。client 的
命令退出零不表示 worker 接受操作，必须读 `response.ok/status/error`。

已发布请求不会因调用方停止等待而撤销。没有 cancel 操作：client 拒绝未知 op；绕过
client 写入的 cancel 也只会得到 worker 拒绝，不能撤回先前已受理请求。不要为“没等到
响应”自动换 sequence 重发 apply；先读原 response，再按需要发 `state.get`。
重启必须使用新 session_id、新输出目录，不能沿用旧 ready/response 冒充恢复成功。

### 一次正常操作的顺序

1. 父控完成上述入场并启动 worker，读取并核对 ready 与原进程身份。
2. 用 sequence=1、唯一 request_id 提交 `state.get`，单次读取结果；未响应则由调用方
   在自己的监督循环中稍后再读同一个 N，不在 client 内等待。保存实际采用状态作为恢复值。
3. 发 `capture`，payload 为 `{"expected_state_revision":0}`，读回当前 baseline pins。
4. 用实际下一 sequence/当前 revision 发 `state.apply`。例如只换相机的 payload 可为
   `{"expected_state_revision":0,"camera":{"eye":[7,-5,6],"look_at":[0,0,0],"up":[0,0,1],"span":8}}`。
   这些数值只是合法形状示例，不是对任意包都合适的取景。检查 `status=applied` 和实际
   revision/members，再用该新 revision 发 capture。
5. 需要单实例变化时，placements 的键取自已加载包/ready；值是完整的16分量绝对矩阵。
   再次读取实际采用和 capture。恢复时提交第2步保存的相机和全部 placements，不猜逆增量。
6. 最后读回恢复状态/画面，发 `session.close` 并读取原响应和 closed；父控另外核实
   retained child 正常退出、原 Job 无活动进程及 root/manager/held-exit 收口。

每个已消费文件都推进 sequence，包括拒绝；上面的数字只示范无前序拒绝的起点。
runtime 状态在内存中，ready/历史响应不会因下一次操作而改写。

## 5. 回执、帧与拒绝

响应文件为 `responses/%08d.json`，schema 为 `bgs-scene-godot-control-result/v1`。
精确根字段为 `schema,session_id,scene,sequence,request_id,request_sha256,ok,status,error,
state_revision,next_sequence,result`。成功 status 为 `applied` 或 `completed`，error 为
`{}`；可恢复拒绝为 `rejected/ok=false`、非空 error、`result={}`。正式文件即使坏 JSON
也消耗一个 sequence；拒绝不推进 state_revision，不应用候选或增加 capture 数。
会话/scene/序列/旧 revision/重复 ID/未知实例/非法相机矩阵/未知字段均在变更前拒绝，
随后合法请求仍可继续。完整读到的坏 JSON 保留真实 SHA，request_id 可能为 null。

过长的未知实例名称先在固定 `$/payload/placements` 路径验证 ID，不将未界定的名称
直接拼入拒绝路径。模型拒绝的 `error.path` 和 `error.message` 各按
`JSON.stringify(value).to_utf8_buffer().size()` 检查，**超过 256 个编码字节**时才改为
固定摘要：path 为 `$request`，message 为
`Request rejected; diagnostic exceeds encoded-byte limit`。界限包含 JSON 引号/转义，
不是字符数或原字符串 UTF-8 长度；不截断整份 JSON，不改 error code、原请求 SHA、
可恢复的 request_id、sequence/revision 或采用状态。这项拒绝修补已经完成并取得真实
CPU/文件 IO 资格，不是待处理问题。

未完整读取的超限/不可读/已知路径守卫拒绝有专门的 `request_io_admission` wrapper，
`detail` 保留原 code/path/message，request_id 与 request_sha256 为 null。
client 只有在明确 `rejected`、`result={}`、该 wrapper 及有效 detail.code 下允许
`request_binding="io_admission_unavailable"`，不打开超限原文件补 hash。此时原字节绑定
不可用，不是已验证；成功、普通拒绝或空字符串 SHA 都不能借用这个例外。

成功 result 包含 `adopted_state`、实际 `members`、`device/quality`、capture 数、实际
revision/next_sequence 和 `session_output_bytes_before_response`。adopted source 值
不是从像素反推；members 的 camera transform、node 的 applied_source_world/Godot
矩阵、viewport/world/mesh/material/texture RIDs 是另一层实际读回。判断是否同一场景资源
需核对这些成员及 pins，不能只看 PID 或 ACK。

每个 capture 顺序做 normal diagnostic 和 colour **两次 draw**。捕获期间不消费下一
请求。实际只发布 `captures/%08d/colour.png` 和 `colour.rgba8` 一对文件，目录由独立
capture 序号生成，不由 request_id 生成。result.capture 绑定原请求 sequence/ID、实际
state_revision/scene、members_before/after、quality_before/after、尺寸、PNG/raw pins、
解码后的 raw SHA 与预算。PNG 必须实际解码并与 RGBA8 raw 逐字节一致；不是线性 HDR。

diagnostic 仅保留 invalid/covered 计数、hash、质量与耗时，不发布诊断 raw 或图片，
不能声称独立重算过诊断像素。正常成员/质量/格式漂移、实际 draw/upload 或输出发布
失败为 terminal，不用上一张图充成功，不声称状态/输出已回滚。partial 输出可保留。
有序 close 的 `closed.json` schema 为 `bgs-scene-godot-closed/v1`，含 reason、最后
sequence、实际 revision、exit_code_intent、累计量及一致性标记。它记录退出意图，
**正常退出仍由原父控 Job、retained identity 与 held-exit 证据证明**。

## 6. 控制预算与执行租期分开

`control_limits` 采用启动字段 > 源默认值；ready 中 `control_limits` 和
`control_limit_origins` 逐项返回生效值及 `session/default` 来源。纯 SceneControl 模型
单独 configure 时的来源名为 `caller/default`，不要与 wire IO 的来源名混写。

| 字段 | 源默认值 | 可选域与计量对象 |
|---|---:|---|
| poll_ms | 50 | 1..1000；process 事件查看下一正式文件的间隔，不 sleep 主线程 |
| max_requests | 512 | 1..100000；已消费正式请求总量，含拒绝 |
| max_request_bytes | 65536 | 1..1048576；完整读取/JSON 分配前长度上限 |
| max_response_bytes | 1048576 | 4096..16777216；完整响应及 terminal JSON 上限 |
| max_captures | 32 | 1..100000；实际新建 capture 序号数量 |
| max_session_output_bytes | 1073741824 | 1048576..9007199254740991；worker 实际写出累计量 |

ready、普通响应、PNG/raw 以及失败时已写出的 pending bytes 都按实际长度计账，
请求文件由 caller 写入，不计入 worker 输出。普通操作需能预留本次完整
max_response_bytes 加最终一个 max_response_bytes；配置不得小于两份响应预留。
apply/capture 先检查保守 future-state 响应上界，get/close 则测完整实际候选 JSON。
不截断 JSON 来适配限额。

捕获配置 `limits.max_output_bytes` 只约束单次图像及其响应，场景包预算、捕获估算、
会话累计 cap 与父控执行租期各自独立。worker 保留 CaptureConfig 的四图**保守预检**，
故 `capture_preflight.planned_images=4` 不代表一次 capture 发布四图。每次先用
`raw_bytes + png_reserve_bytes + max_response_bytes` 检查单次及会话剩余空间，实际只扣
一对 colour 文件与实际响应。估算不是 RSS/VRAM，也不是实际已写出字节。

处理第 max_requests 个请求并发布响应后，若不是成功 close，worker 以
`request_limit` 写有界 closed 并请求非零退出，不消费下一个文件。只预留/写一份
terminal closed，不同时追加 failed.json。写失败本身 terminal；若 closed 写不出，
日志仍需如实保留，不能伪造成功关闭。没有“无限操作”或自动续期语义。

## 7. 有界接受依据与保留边界

最终拒绝修补后的八条真实 CPU/headless 路由均已通过：有限入口与 worker 两次 parse，
admission 68、capture-config 703、filesystem 15、control 1492、session-admission
223 项检查和 runtime-contract API 检查。它们证明各自解析/纯逻辑/文件接缝，不能代替
GPU 采用、画面或生命周期证明；本次文档编辑没有重跑它们。

拒绝边界的真实文件 IO 案例中，50,361 字节 ASCII 请求得到 505 字节拒绝，60,371 字节
escaping/Unicode 请求得到 515 字节拒绝；后续 get 分别为 778/779 字节且修订仍为0。
独立最终差异审查已认可该修补，主控将它纳入上述有界接受。

此前同一 worker 的真实硬件案例包含十八个有序请求、四对原生 2560×1440/MSAA4
PNG/raw、六个可恢复负例及一次完全相同状态的 apply。实际状态应用、同 viewport/world
与资源成员、PNG/raw 对应、内部恢复均有留存读回；目标变化为 15,716 像素，保守目标
投影并集外为零，Anchor 变化为零。原父控 session 与 finite 的 Job、retained child、
root/manager 和 SAME-held 正常退出均由主控取得成功读回，不以 closed 的意图替代。

硬件案例后的十份产品引擎源中九份逐字节不变；唯一产品变化是控制模型的前置 ID 守卫
及拒绝诊断边界，另更新了相关测试。已配置 ID 原先已通过相同谓词，旧成功请求会通过
新守卫，且成功路径不调用 `_deny`。commit、矩阵、snapshot、renderer、worker、IO、
shader、validator、捕获配置和 portable caller 未变。最终 CPU 资格化新拒绝路径，
硬件正例证据据此保留；**不声称补丁后又运行了 GPU**，不将 CPU 负例扩大为全部硬件故障矩阵。

拒绝响应的 result 是 `{}`，没有逐条拒绝时的 RID 观察；连续性只由第 10/17 个成功
请求的成员前后读回夹定，不能改写为逐负例直接测得。child 原生 LUID 和 attachment
采样数仍为 null；MSAA4 资格来自固定源码规则、父控所选适配器格式能力与实际 viewport
字段的联合推导，不是直接附件测量。

新源码有限入口另外跑过四阶段 PNG/raw 与生命周期回归，保留其原有限基线及内部恢复。
**persistent 与 finite 的跨入口像素相等尚未资格化**：当前两个基线 raw SHA 不同，
不能写“全部图片一致”，也不据此新增修图任务。高分辨率供结构判读，少量锯齿可以接受，
不扩展 TAA/DLSS 工作。

人读页面的四张 PNG 与十八条真实请求记录已在 1280×720 和 390×720 两个空隔离上下文
核验：fit 双轴完整、native 恢复原尺寸、六个控件可用、表格及底部可达，console/page/
requestfailed/HTTP(S) 异常计数均为0。这里引用已有 UI 核验，不表示本次文档编辑运行过浏览器。

主控已将最终 SOURCE 差异、CPU 资格、此前 GPU 采用/资源/恢复、原父控正常退出和独立
审核关联后作出有界接受。历史失败记录未改签，历史 stager 的旧路径虽已随开发改变，
其精确旧字节副本保留，未重写旧 pin 或覆盖源码来制造历史验证。后续按既定计划接入
产品侧新鲜 xEdit；完整世界、其它游戏适配、安装启动器与 MCP 仍属未来工作。旧 G2A/
硬件质量接受保持各自历史范围，本接受不关闭全 G2/S4。

## 8. 实现索引

- [scene_worker.gd](../godot/scene_worker.gd)：主线程调度、采用/捕获/结果与 terminal。
- [scene_session_io.gd](../godot/scene_session_io.gd)：九字段入场、owned 新叶、pin、预算与发布。
- [scene_control.gd](../godot/scene_control.gd)：纯 prepare/commit/snapshot、去重与修订。
- [scene_runtime.gd](../godot/scene_runtime.gd)：一次 initialize、绝对状态、成员及异步 draw 回调；不持有 transport 或 quit。
- [godot_session.py](../scripts/godot_session.py)：一次 submit/result/status，不负责进程生命周期。
- [测试说明](../tests/godot/README.md)：suite 选择、闭包、CPU 与 GPU 证明面的区别。
