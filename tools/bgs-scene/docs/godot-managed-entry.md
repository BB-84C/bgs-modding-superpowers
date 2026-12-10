# 受管 Godot 开发入口

当前源码级入口已完成受控本地端到端测量，并通过独立运行时复核。测量覆盖一个明确的 Starfield CPU 场景包、同进程控制与恢复、五帧原生 2560×1440 捕获及各层退出；最终接受与发布评定尚未完成，不扩大为完整世界、其它游戏或安装后的 MCP 支持。

本文命令均为参数模板，不是本文执行记录。所有路径占位符必须替换成调用方实际选择的普通本地绝对路径。

## 1. 准备源码与解释器

运行基线是 Windows x64、Python 标准库、原生受管叶节点、合格 Godot GUI EXE，以及已完成的 CPU 场景包。Godot 不读取 ESP/ESM，也不借 Creation Kit 或游戏进程渲染。Python 启动器和原 SessionClient 不要求 NumPy；独立测试或图像分析环境的库配置不是产品安装依赖。

选择一个明确的 Python EXE，用它启动下文所有 Python 命令。manager 和 witness 随后由该进程的 `sys.executable -B` 派生；launch JSON 没有 `python`、`--python` 或解释器 fallback 字段。入口路径、EXE hash、`sys.executable` 与实际执行的 OS image 不能未经核对就视为等价。

`-B` 只禁止写 pyc，不关闭正常 site 初始化。已安装环境的 `.pth`、sitecustomize 和 import finders 可能带入额外 Python 来源。产品只使用标准库，不等于启动环境已不含其它来源；有来源核验要求的部署应记录实际 PID、creation（FILETIME）、image 和可观察模块来源，而不是只比 EXE hash。

本地实验曾对一份专用小型复制解释器完成正常 site、非 redirector 的 CPU 资格核验。它仍共享已安装的 base 标准库／extensions，不是用户必装组件、安装器或可移植 Python 发行包。本文不要求用户复制它，也不假设普通 venv／redirector 会得到相同的进程身份。不能用未经验证的 `-S`、`-I` 或 site override 冒充另一份资格。

### 保持最终源码布局

```text
<SOURCE_PARENT>/bgs-scene/       完整、同一版本的产品源码
<OWNED_BASE>/build/             新构建目录
<OWNED_BASE>/inputs/            launch/capture 等输入
<OWNED_BASE>/work/              已存在、非浅层的专用 work_root
<OWNED_BASE>/process-tmp/        构建／CLI 的独立 TEMP/TMP/TMPDIR
<ABS_CPU_PACKAGE_ROOT>/         已完成且保持不变的 CPU 包
<ABS_GODOT_DIRECTORY>/          registry 合格的 GUI EXE 所在目录
```

`product_root` 必须指向末级名为 **bgs-scene**、含 `godot/project.godot` 的源码根，而不是仓库根或任意临时名。Godot 入口与实际依赖闭包由 `scripts/godot_sources.py` 的 `WORKER_ROOTS` 决定；六个 host/client 模块与同 scripts 目录的 registry 分别以 `PRODUCT_SCRIPT_MODULES`、`PRODUCT_REGISTRY` 为准，不另抄固定复制清单。在最终路径生成源码快照和哈希记录，之后不改根名。

`instance_root` 是已有 `work_root` 的严格新后代，父目录已存在，实例本身尚不存在。不要预建 instance、home、worker 或 requests/responses。它不能与源码、native/runtime 输入目录、CPU 包或 provider/source 双向重叠，也不能写入 Game/Data/存档、系统／已知云盘／Temp 保护树。调用方仍负责识别实际保护区；这些检查不是抵抗恶意同机写者的文件系统沙箱。

构建／CLI 的临时目录要与 work 分开，不能把 work 或其祖先设成 TEMP。可在调用方 PowerShell 进程中设置下列环境，不使用全局配置或安装步骤：

```powershell
$env:TEMP = "<ABS_EXISTING_OWNED_PROCESS_TMP>"
$env:TMP = $env:TEMP
$env:TMPDIR = $env:TEMP
```

## 2. 从当前 CMake 构建原生 target

需要 CMake 3.27+、Visual Studio 2022 的 MSVC C++ 工具链及 Windows SDK。当前 CMake 要求 Windows/MSVC/x64、C++20、静态 CRT。下列配置仅构建产品所需 target，不开启额外测试；选择新的专用构建目录，保留配置／构建日志并监督构建：

```text
cmake -S "<PRODUCT_SOURCE>" -B "<ABS_NEW_BUILD>" -G "Visual Studio 17 2022" -A x64 -DBGS_SCENE_BUILD_TESTS=OFF
cmake --build "<ABS_NEW_BUILD>" --config Release --target bgs-scene-worker-native --parallel 2 -- /nodeReuse:false
```

该生成器下的产物为 `<ABS_NEW_BUILD>/Release/bgs-scene-worker-native.exe`。记录实际源码、构建日志及产物 bytes/SHA，再填写 native descriptor。并行量2是示例，不是产品运行限制。

`CMakeLists.txt` 直接列出 managed C++ 源码和私有 header，链接同次从源码生成的 `bgs_scene_core` 及 Windows 系统库。core 定义在 `cmake/BgsSceneCore.cmake`；不传旧 `.lib` 路径／hash，不依赖外部生成链，也不必为此构建旧 D3D11/WARP 聚合 renderer。编译、CPU 检查与渲染测量分别记录，编译成功不代替运行证明。

## 3. 选择 runtime、设备与 CPU 包

descriptor 精确为 `{path,bytes,sha256}`：普通绝对路径、实际正整数长度、原始文件 SHA-256 的64个小写十六进制字符。格式化 JSON 或改变换行后必须重算 pin，语义相同不替代原字节相同。

| 输入 | 取值与边界 |
|---|---|
| native | 本次合格构建的 EXE；副本最大20 MiB，分块复制、hash与读回后锁定 |
| runtime | `scripts/godot_runtime_profiles.json` 中明确支持的 profile 和 GUI AMD64 EXE；新版本不自动放行 |
| scene | 完整 CPU 包的 `scene.json` descriptor，不是目录、插件或场景摘要；成员和 sidecar 仍由 worker 验证 |
| capture_config | 独立 UTF-8 JSON 的实际 descriptor；显式 matching device.kind 与 MSAA |
| device | 本次 inventory 的完整 adapter tuple，不是文件 byte pin，不按名称或 GPU0 猜测 |

包的生产与成员规则见[CPU 场景包指南](scene-package.md)。保持入口和 sidecars 不变，不能拿一个 scene.json hash 宣称整个包已得到认证。

原生 inventory 是已有原子入口，不是 managed 子命令：

```text
"<ABS_NATIVE_EXE>" --mode inventory --owned-root "<ABS_EXISTING_OWNED_ROOT>" --out "<ABS_NEW_INVENTORY_JSON>"
```

它枚举 DXGI，不创建 GPU device、不启动 Godot；回执 schema 为 `bgs-scene-managed-native/v1`，读取 `data.orders` 中实际可用顺序的完整 adapter 行。profile 使用 `high_performance`；只有现有 Factory6 缺失兼容分支才使用 `enum_adapters1`。填入实际 index、LUID high/low、vendor/device/subsystem/revision、精确 name、flags 与 order。

硬件 flags 必须0；软件回归必须2且唯一。remote／未知位、重复物理 tuple、顺序或 LUID 漂移会拒绝，不自动 fallback。native 在 Godot 创建前重核 tuple 和三格式样本能力；BDF/UUID/PnP 对应关系由调用方取证，tuple／来源记录不是物理身份认证。

### 捕获配置

这是文件形状示例，不保证任意包／设备均能通过预算和能力检查：

```json
{
  "schema": "bgs-scene-capture-settings/v1",
  "device": {"kind": "hardware"},
  "resolution": {"width": 2560, "height": 1440},
  "antialiasing": {"msaa_samples": 4}
}
```

最终 worker 支持 MSAA 0/2/4/8。入口子集通过不是最终采用成功；相机、捕获预算和包语义仍由 worker 完整验证。不添加不存在的 capture 文件 `aa_compare` 或额外 worker CLI flags。本入口要求显式 kind/MSAA，不改变旧直接 consumer 的默认合同。

### launch JSON 模板

schema 为 `bgs-scene-managed-launch/v1`。下方是**替换后才是 JSON** 的 text 模板，未加引号的数值占位符须替换成实际十进制整数，不是字符串或 bool。runtime 固定 bytes/SHA 来自当前 registry，不是任意版本允许表。

```text
{
  "schema": "bgs-scene-managed-launch/v1",
  "session_id": "<NEW_CALLER_SESSION_ID>",
  "work_root": "<ABS_EXISTING_OWNED_WORK_ROOT>",
  "instance_root": "<ABS_NEW_INSTANCE_DIRECTORY>",
  "product_root": "<ABS_PRODUCT_SOURCE_bgs-scene>",
  "native": {"path": "<ABS_CURRENT_NATIVE_EXE>", "bytes": <ACTUAL_NATIVE_BYTES_INT>, "sha256": "<ACTUAL_NATIVE_SHA256_HEX64>"},
  "runtime": {
    "profile": "godot-4.7.2-win64-d3d12/v1",
    "executable": {
      "path": "<ABS_QUALIFIED_GODOT_GUI_EXE>",
      "bytes": 180858888,
      "sha256": "ab1824f85bfd8e0e4128182c000c4003a3e042245b2967848d089b2a04b22424"
    }
  },
  "scene": {"path": "<ABS_COMPLETE_PACKAGE_SCENE_JSON>", "bytes": <ACTUAL_SCENE_BYTES_INT>, "sha256": "<ACTUAL_SCENE_SHA256_HEX64>"},
  "capture_config": {"path": "<ABS_CAPTURE_JSON>", "bytes": <ACTUAL_CAPTURE_BYTES_INT>, "sha256": "<ACTUAL_CAPTURE_SHA256_HEX64>"},
  "device": {
    "kind": "hardware",
    "adapter": {
      "order": "<ACTUAL_SUPPORTED_ORDER>",
      "index": <ACTUAL_INDEX_UINT32>,
      "luid_high": <ACTUAL_LUID_HIGH_INT32>,
      "luid_low": <ACTUAL_LUID_LOW_UINT32>,
      "vendor_id": <ACTUAL_VENDOR_UINT32>,
      "device_id": <ACTUAL_DEVICE_UINT32>,
      "subsystem_id": <ACTUAL_SUBSYSTEM_UINT32>,
      "revision": <ACTUAL_REVISION_UINT32>,
      "name": "<ACTUAL_EXACT_DEVICE_NAME>",
      "flags": 0
    }
  },
  "package_limits": {},
  "control_limits": {},
  "execution": {"budget_ms": null, "terminate_owned_on_expiry": false},
  "admission": {"witness_timeout_ms": 30000}
}
```

除 admission 可整项省略外，根字段全部必需；未知字段／重复键拒绝。kind 只允许 hardware 或 software-regression，order 只允许 high_performance 或 enum_adapters1。软件回归须使用真实软件 tuple、flags=2 与 matching capture 文件，不能只改标签。

package_limits/control_limits 可为空采用原默认值，但对象不可省略或混用字段。session_id 为非空、无控制字符、最多256 UTF-8字节的调用方 ID。launch/capture 各限65536 bytes；scene 在启动器有64 MiB读取上限，worker 仍另行执行 package manifest 等实际预算。launch 的 descriptor长度和 budget 不接受 bool/float；Godot 数字重序列化的语义比较不能替代 byte pin。

## 4. 短 CLI 与原 SessionClient

以下为 PowerShell 参数模板：

```powershell
& "<ABS_PYTHON_EXE>" -B "<PRODUCT_SOURCE>/scripts/godot_managed.py" start --request "<ABS_LAUNCH_JSON>"
& "<ABS_PYTHON_EXE>" -B "<PRODUCT_SOURCE>/scripts/godot_managed.py" status --instance "<ABS_INSTANCE_ROOT>" --session-id "<SESSION_ID>"
```

start 完成输入核验、源码 staging 和放行前 witness ACK 后返回 `status=DISPATCHED`，不等 worker ready 或渲染。status 是一次文件／OS查询，不是等待、重启或接管。没有 managed close/wait/restart/install 命令，内部 manager/witness 脚本也不是用户控制入口。

先用实际 ready 核对 session、scene、startup/capture/源码 pins、采用状态和设备，再使用同版原 client。模块从 `<PRODUCT_SOURCE>/scripts` 进入调用方 import path；**不能从 instance/scripts 装载后操作同一 instance/worker**：当前 client 将模块 parent.parent 作为保护树，这种摆放会重叠。manager 执行 staged host 与调用方使用原 client 是两件事。

```python
from godot_session import SessionClient
client = SessionClient(instance_root, worker_output, session_id, ready["scene"], protected_paths=protected_inputs)
client.submit(original_request_bytes, sequence=N)
client.result(N)
```

worker_output 取 start 回执，当前为 instance/worker。ready 是实际校验后的文件对象；N 和 state_revision 取实际响应，不从初始 ready 反复推测。submit 返回不表示 worker 已接受，检查 response.ok/status/error。完整 payload、矩阵、序号和重试规则见[文件会话指南](godot-session.md#3-ready请求与状态身份)。

| 顺序 | 原 op | 调用方读回 |
|---|---|---|
| 初始 | state.get，保存实际 camera/placements | adopted state、当前 revision／下一 sequence |
| 基线 | capture | baseline PNG/raw/pins |
| 相机 | state.apply 传完整绝对 camera；随后 capture | applied、新 revision、相机帧 |
| 相机恢复 | state.apply 传保存的 camera；随后 capture | camera-restored 帧，与基线核对 |
| 实例 | state.apply 传已知 instance 的完整绝对矩阵；随后 capture | 目标帧，不用增量猜回读 |
| 全恢复 | state.apply 传保存的原 placement；随后 capture | all-restored 帧和原状态 |
| 关闭 | session.close，空 payload | 原 response、closed；之后另核各 OS 退出层 |

state.apply/capture 使用当前 expected_state_revision，每次 apply 后才以新 revision 捕获。恢复采用初始真实值，不猜逆 delta。client 没有 cancel，不因暂未响应自动换 sequence 重发 apply。成功 managed CLI 在 stdout 写 JSON；已捕获 OSError/ValueError/ImportError 返回 ERROR／非零，其它异常可能走 stderr traceback。保留 stdout/stderr，不保证任意失败都有相同错误封套。

## 5. 时间与资源政策

| 输入 | 读回与行为 |
|---|---|
| execution={budget_ms:null,terminate_owned_on_expiry:false} | 普通会话无总期限／idle auto-close；execution_origin=launch_request.execution；包、请求、捕获和输出资源限制仍生效 |
| 正整数 budget_ms + terminate_owned_on_expiry=true | 从 native spawn 前的 monotonic 总量计时，请求不重置；到期只处置所属 Job，记 execution_budget_expired／forced_job_zero，不冒自然成功 |
| admission 整项省略 | witness_timeout_ms=30000，origin=default |
| 显式 admission.witness_timeout_ms 正整数 | origin=launch_request.admission.witness_timeout_ms；实际分派回执为 admission_timeout={effective_ms,origin}；只控制放行前握手，不追杀已运行会话 |

完整模板显式提供30000，因此 origin 仍是 request 路径，不是 default。有限执行若未同时允许 owned 到期清理就拒绝；没有旧实验时长上限。调用方有限观察预算不属于产品普通会话寿命。

## 6. 各层事实不能互相替代

成功 start 的 schema 是 `bgs-scene-managed-dispatched/v1`，内层 dispatch 为 `bgs-scene-managed-dispatch/v1`，status 为 `bgs-scene-managed-status/v1`。源码 manifest 为 `bgs-scene-godot-managed-stage/v1`，manager-status/final 共用 `bgs-scene-managed-manager/v1`。

| 层 | 实际意义 | 不代表 |
|---|---|---|
| dispatch / owner / manifest | 已创建身份、源码/input pin、分派与配置来源 | worker ready、认证、正常退出 |
| witness-admission ACK / context descriptor | 验证原继承 HANDLE 后发布；manager 调用共享 validated_witness_admission 核 actual own identity 与 exact context | 最终 witness 退出、Godot采用或认证 |
| status files / manager_os_observation | 单次文件事实及匹配 PID/creation 的 fresh query HANDLE；不是 SAME-held | 原 Job 连续持有或 crash adoption |
| ready / state.get | ready 为初始采用；state.get 为当前采用 | 始终存活、各 OS 层完成 |
| closed | session.close 已发表退出意图 | 进程退出或 Job ZERO |
| native data.child / retained root / Job journal / witness.json | Godot child、原生 root、Job、manager witness 的各自退出读回 | 一层 exit0 不能替其它缺失层补0 |

ACK 为 `bgs-scene-managed-witness-admission/v1`，context 为 `bgs-scene-managed-witness-context/v1`，最终 witness.json 为 `bgs-scene-managed-witness/v1`。原九字段 Godot startup 由 manager 生成，不能把 launch JSON 或 ACK 混入 worker wire。

root0 但后代仍活时继续 drain，root0 不等于 Job0。终态 image 可以是原 retained HANDLE 上先前成功捕获的 image；PID/creation/Wait/exit 必须有实际同 HANDLE 读回。首次捕获前对象已退出且 image 查询失败时仍拒绝，不借 expected path 或其它 HANDLE 补造。

native root 非零／专用 launch-failed 文件触发 startup_failure 后，只清理所属 Job 并继续 drain；child retained exit 缺失就标 unavailable。预算到期、异常 KillOnClose 和强制 ZERO 不是普通正常关闭。manager crash 不接管旧实例；新 worker 使用新 session_id 和尚不存在的 instance，保留失败与日志，不覆盖旧 owner/admission。

## 7. 不变输入与观察边界

stager 在分配前资格化实际依赖图及 host/client/registry，小源码副本独占写入并读回；manager 执行 staged code，不追随变动 checkout。native 有有界小副本，runtime 不整份复制。源码/native/runtime 的读共享锁与 pin 不等于全部外部数据都已成为 OS 快照；包和 capture 等仍由调用方按不变输入合同保护，worker 另核完整 sidecars。

native 实际子环境恰好13项：SystemRoot、WINDIR、SystemDrive、PATH、APPDATA、LOCALAPPDATA、TEMP、TMP、TMPDIR、USERPROFILE、HOME、ProgramData、ALLUSERSPROFILE。父环境／registry 不临时改写；同 EXE probe 查 flags=0 LocalAppData，必须为 owned 标准 Local。LocalLow 则只观察，实际共享是允许的边界，不声称隔离 GPU、驱动缓存、ProgramData 或整个文件系统。

来源观察只覆盖所声明时间窗／线程中的 Python calls、import/module inventory 与相关 Python 文件／数据库事件。启动前 imports 可能只有 inventory，native extensions 的 IO 不完整可见，atexit 收集不是 OS exit。observer 是验证仪器，不是产品依赖；origin/producer/provider 字段不是认证、当前 VFS winner 或通用 OS 安全证明。

渲染成功不保证解释器启动来源满足部署的核验要求。若启动 finders 带入声明范围外来源，应保留失败，不能用正常图像覆盖来源检查；也不能据一台机器的结果判定所有已安装环境不合格。更换解释器后的 CPU 资格不能改写旧失败，仍需该环境下的实际运行和退出证据。

## 8. 已测量范围与未完成范围

一个明确 Starfield 包的受控本地测量已完成11个原协议操作和5帧原生2560×1440捕获。每张 PNG 解码数据与对应 RGBA RAW 一致；相机恢复帧、全部恢复帧的 RAW 与基线逐字节相同。相机变化39,447像素，目标变化16,235像素；保守源几何投影范围外变化为0，参照对象区域不变。这些数值属于该输入与设备下的测量，不是任意场景保证或性能基线。

该测量分别读回了 Godot child、原生 root、产品 Job、独立 witness，以及调用侧原始受管进程树的正常退出；实际源码／consumer pins 和各 Python 角色来源也有对应记录。独立运行时复核支持该有界本地结果。最终接受与发布评定尚未完成，不能由截图、单层 exit0 或本文代替。

当前 native 构建、同 EXE CPU 检查及原14项真实 Win32 机制测试另有通过记录。CPU 检查不证明全部 OS 后代的独立身份或 absence；本地复制解释器的有界资格也不是完整 DLL 闭包、可移植分发或用户必装组件。

尚未交付 MCP 安装／注册、自动 xEdit 采集、完整 CELL/world 或各游戏输入线的统一 Godot 接受。REFR 接入仍按[原接入指南](godot-ref-ingress.md)的来源边界；这份受管入口文档不扩张旧历史接受或新增安装、AA、通用 renderer 工作。
