# Godot 常驻 worker 控制合同（T5，≤2 页）

一个 agent 可用的常驻渲染 worker：一条 CLI 命令在后台启动它（命令返回不等待进程结束），
之后每条命令发一个文件请求（载入已完成的 CPU 场景包、换绝对相机、取一帧、关闭）。
线协议、ready/closed 与拒绝语义由既有 `scene_session_io.gd` / `scene_control.gd` 拥有，
本文件只定义**入口命令、消息形状、生命周期与错误面**；实现见
[`scripts/bgs_scene_worker.py`](../scripts/bgs_scene_worker.py)，完整操作说明见
[Godot 文件会话](godot-session.md)。边界：Launcher 不申请 Job/私有桌面/全局设备资格，
也不做跨重启恢复；它使用调用方给定的设备序号与设备名，设备不符由 worker 自己拒绝。

## 1. 命令

CLI：`python -B tools/bgs-scene/scripts/bgs_scene_worker.py <cmd> …`。所有路径为绝对路径。

| 命令 | 作用 | 阻塞语义 |
|---|---|---|
| `start` | 校验输入、把 9 份 Godot 闭包源码 stage 到新 session 目录、写 startup/capture JSON、后台启动 worker | 只等到 `ready.json` 发布（默认 300 s），进程继续常驻 |
| `camera` | 提交 `state.apply`，只换绝对相机（`eye/look_at/up/span`） | 等到本次 response 或超时 |
| `capture` | 提交 `capture`，取当前状态一帧 PNG+RGBA | 等到本次 response 或超时 |
| `apply-records` | 提交一批 xEdit 记录更新（7 个 REFR 原始 f32 叶，见[记录更新批量消息](godot-record-updates.md)），CLI 推导位姿后一次 `state.apply` | 等到本次 response 或超时 |
| `reconnect` | 提交一次 xEdit 会话观察，状态机决定 attach/refresh/reconnect/noop/stale/reject（见[会话重连](godot-reconnect.md)），需要时应用同一批形状的记录更新 | 等到本次 response 或超时 |
| `status` | 只读 ready/closed/control，不改会话 | 单次读 |
| `close` | 提交 `session.close`，等进程真实退出并记录退出码 | 等到进程退出（默认 60 s） |
| `demo` | `start` → 换相机取帧 → 再换相机取帧 → `close` 串成一次验收 | 同各步 |

`start` 打印 `{ok, session_id, pid, session_dir, stage, ready, device, scene}` 后退出 0；
调用方此后用同一 `--work-root/--session-id` 调 `camera|capture|status|close`。
`--capture-config` 可由调用方给现成文件；不给时由 `--device/--width/--height/--msaa/--camera` 生成。
产品默认设备是硬件 GPU（`--device` 默认 `hardware`，尺寸默认 2560×1440）；软件 WARP 只在显式
回归时用 `--device software-regression`。设备序号与精确设备名始终由调用方给（CLI 不猜），
序号/名字不符由 worker 在 ready 时拒绝。

## 2. 消息格式

**startup（入口，9 字段，`bgs-scene-godot-session/v1`）**：`schema, session_id,
scene{path,bytes,sha256}, capture_config{path,bytes,sha256}, expected_device_name,
work_root, output, package_limits, control_limits`。`work_root` 是本 session 目录，
`output` 是其下**尚不存在**的 `worker/`（worker 自己创建 requests/responses/captures）。

**capture settings（`bgs-scene-capture-settings/v1`）**：`device{kind}`、
`resolution{width,height}`、`antialiasing{msaa_samples}`、`camera{eye,look_at,up,span}`
（可省字段取该 device kind 的默认值）。720p = `width:1280,height:720,msaa_samples:0`。

**请求（`bgs-scene-godot-control/v1`）**：`schema, session_id, sequence, request_id, scene
{dataset_id,revision,entry_sha256}, op, payload`。`op ∈ state.get | state.apply |
capture | session.close`。`state.apply` 的 payload 为 `expected_state_revision` 加
`camera` 和/或 `placements`（16 分量 row-major 绝对矩阵）；`capture`/`session.close` 只带
`expected_state_revision`/空对象。`sequence` 从 1 递增，**每个被消费的请求（含拒绝）都推进**。

**响应（`bgs-scene-godot-control-result/v1`）**：`ok,status(error 面),state_revision,
next_sequence,result{capture?}`；`capture.result.capture` 含 `png{path,bytes,sha256}`、
`png_decoded_size`、`raw{...}`，`png.path` 相对 session 目录。

## 3. 生命周期

```text
start ──(stage+startup+capture pin)──> 后台 Godot 进程
      └─ 等 worker 发布 worker/ready.json（含 worker_pid、scene 三方 pin、
         device/quality、consumer_pins、control_limits、初始 state_revision=0, next_sequence=1）
camera/capture×N ── requests/NNNNNNNN.json ──> responses/NNNNNNNN.json（+ captures/NNNNNNNN/）
close ── session.close ──> worker/closed.json（exit_code_intent）──> 进程退出 0
```

- 一次成功 `state.apply` 使 `state_revision+1`（即使状态相同）；`capture` 不改状态；
  被拒绝的请求不改 revision，但消耗一个 sequence。
- ready 之后没有空闲超时；worker 不自动退出，直到收到 `session.close` 或被外部终止。
- 一个 session 目录只属于一次进程生命周期；重启必须换新 `--session-id` 与新目录，
  不得复用旧 ready/response。
- CLI 持有的是进程 PID；`close` 用 `WaitForSingleObject` 拿真实退出码，`closed.json`
  只是退出意图，不算退出证明。

## 4. 错误怎么报

三层，互不冒充：

1. **worker 拒绝（可恢复）**：`status=rejected`、`ok=false`、非空 `error{code,path,message}`、
   `result={}`；sequence 仍推进、revision 不变；会话继续可用。CLI 打印该 error 到 stderr，
   退出码 `3`。
2. **CLI 校验失败（未发出）**：参数/路径/pin/JSON 形状不合法、`output` 已存在、session
   目录冲突等，CLI 在发请求前拒绝，stderr 为 `code: message`，退出码 `2`。注意调用方自己的
   `TEMP/TMP/TMPDIR` 属于受保护树：把它指到 work root 的祖先（或任何被包含关系）会让
   `SessionClient` 以 `protected_path` 拒绝，与 worker 无关，改用默认 TEMP 或并列目录。
3. **进程/等待失败**：ready 超时、worker 启动即退出、响应等待超时、关闭后进程不退出。
   CLI 报 `timeout`/`process` 类错误并附 `pid`、`exit_code`、日志路径，退出码 `4`（等待）
   或 `5`（进程失败）。worker 自己写 `BGS_*` 行到 `--log-file`，CLI 把 tail 打到 stderr。

每个命令只写自己的新文件（`control.json` 由 CLI 原子覆盖），不清理别人的 pending、
不重放旧 sequence、不把上一张图当成功；`start` 失败时会话目录保留现场供排查。

## 5. 不做的事

MCP/网络端口/数据库/GDExtension；跨进程恢复或自动重放；实例增删、任意 actor 编辑；
替调用方申请 Job/私有桌面/GPU 资格；把产品入口变成安装后的启动服务（Phase 6）。
