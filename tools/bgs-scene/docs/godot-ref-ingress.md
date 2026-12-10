# Starfield 未保存 REFR 状态接入 Godot：Python 调用指南

当前源码可将完整 xEdit 采集记录准备成场景来源，生成 CPU 导出计划，再把选中 REFR
的绝对 placement 交给已载入该包的持久 Godot worker。调用方必须关联实际采用回执和
捕获回执。这里说明的是现有 Python API，不是新增 CLI、MCP 注册或安装后的服务。
现有文件会话的启动、单次提交、关闭和预算见[会话指南](godot-session.md)。

本入口限定 Starfield 已资格化的物理 frozen-root 资源及显式选中的支持子集。它不解析
插件文件，不要求保存插件，不保存、flush 或重启 xEdit，也不启动 exporter、Godot、CK
或游戏。采集时需要调用方通过受管 xEdit automation 取得真实内存值；离线准备和之后的
渲染不要求保持编辑器运行。产品不依赖 OpenCode 会话数据库。私有验证助手从该数据库
提取工具记录只是采集方式之一，不能成为产品输入合同或必需安装项。

## 1. 模块职责与兼容边界

| 入口 | 输入与结果 | 不负责的工作 |
|---|---|---|
| [starfield_ref_source.prepare](../scripts/starfield_ref_source.py) | snapshot、bindings、受保护的预定输出路径；返回 `bgs-scene-starfield-ref-data-v1` 完整来源数据 | 不要求旧 renderer 文件，不执行、不创建输出 |
| [starfield_ref_preview.prepare](../scripts/starfield_ref_preview.py) | 原 snapshot/bindings/renderer/out 和原 budgets/render_options；仍返回 `bgs-scene-starfield-ref-prepared-v1` | 不改旧 WARP CLI、参数或输出合同，不作为 Godot 运行依赖 |
| [starfield_ref_godot](../scripts/starfield_ref_godot.py) | CPU 导出计划、初始包关联、apply/capture 的原始请求 bytes 及实际回执关联 | 不提交、不等待、不管理进程，不代替完整包 validator |
| [godot_session.SessionClient](../scripts/godot_session.py) | 单次 `submit` / `result` / `status` | 不自动选最新响应、不启动 worker、不自动重放 |

“准备”指没有输出或执行副作用，不是没有文件 IO。来源入口读取并校验 snapshot、完整
captures、bindings 和 CDB/NIF；Godot 适配器会重新资格化来源，并流式核对资源闭包。
旧 preview 仍只附加旧 renderer pin、原 `render-lit-scene` argv 及引用预览字段。
其原 CLI 和错误路径保留；不要把新 `source.prepare` 的 Python 参数写成不存在的命令。

## 2. 完整采集输入

snapshot 与 bindings 的逐字段合同沿用[REFR 来源合同](starfield-ref-preview-contract.md)。
snapshot 的根键恰好为 `schema,session,metadata_before,metadata_after,fields,selected`，
schema 为 `bgs-scene-starfield-ref-snapshot-v1`。descriptor 是 `{path,bytes,sha256}`；
相对路径按所属 snapshot 或 bindings 文件目录解释。每份 capture 恰好包含
`request,response`，request 为 `tool,command,args`，response 保留完整工具信封。
不能只摘 native data、显示值或成功摘要。

每次采集保留以下实际读取，而不是按某个验证案例的固定调用总数组装：

- 前后各一组 `xedit_status` 与 `xedit_session`，args 为空，command 为 null。
  两端必须 ready，PID/readySince/Starfield gameMode 一致。当前只资格化 contract `0.26`。
- 前后各一份实际 `scripts.run` 完整 capture。两个 metadata packet 必须相等，包含
  CELL/cellWinner/cellFlags、完整物理成员行、选中与未选中行以及 refused 行。
  未选对象不渲染，但其身份、状态、flags、NAME/base/MODL 与存在性信息不能丢掉。
- 显式 `selected=[{file,formId}, ...]` 指向 captured CELL 的物理成员。每个成员通过
  metadata 解析到 winning REFR，再向该 winner 发七次实际 `elements.get`，均带
  `includeValueDetails=true`。数量为 `7 × selected_count`，不得重复或用其他记录代替。

七个字段为 `DATA\Position\X/Y/Z`、`DATA\Rotation\X/Y/Z` 和 `XSCL`，其中 X/Y/Z
表示三个独立路径，不是一个带斜线的请求。`valueDetails` 必须是 schemaVersion 1 的
`current-element-payload` f32，`originalFileBytesClaim=false`，四字节 little-endian
payloadHex 与 bitsHex、classification、signBit、roundTripText 一致。普通角度 getter
可能换算并舍入，不能用其显示值重建 raw f32。

完整来源结果保留 `provenance,input_pins,membership,models,instances,budgets,
exporter_member_budget,expected_frame_mapping`，并增加完整 `metadata`、原 `selected`
及 `resources={resource_root,cdb}`。`native_invoked` 与 `output_created` 均为 false。
来源预算通过 `budgets` 覆盖并逐项返回 caller/default；它不设置 worker 执行租期。

### 选区和物理资源的资格

当前支持同一 interior CELL 中非删除、非 initially-disabled、具备原生 NAME/base/MODL
链和 resolved STAT base 的 winning REFR。选中记录必须有显式、有限、正 XSCL，且无
XLMS；缺少 XSCL 时拒绝，不补 1。refused/不支持的未选中行继续留在 metadata 中。
这不构成完整 CELL、可见性、world 或其他游戏支持。

bindings 为 `bgs-scene-starfield-ref-bindings-v1`，含 `resource_root,cdb,models`。
每个选中 native base 恰有一份 binding，模型项含 `base,logical_nif,root_block,nif,
provider_claim`。NIF 的物理路径须位于 root 下并匹配逻辑路径、实际 bytes/SHA；CDB
单独 pin。`root_block` 来自调用方显式资格化，不从 CELL 推断，也不默认选 0。
`provider_claim` 固定为 `explicit-frozen-provider-not-runtime-winner`。
这里证明的是固定物理资源，不是当前 MO2 VFS winner；不要把 native base winner 当成
归档/纹理资源的运行时覆盖赢家。

## 3. CPU 导出计划与初始 scene binding

以下为实际 Python 签名，参数中的路径由调用方提供，不附带进程启动步骤：

```text
starfield_ref_source.prepare(snapshot, bindings, out, *, budgets=None) -> dict
starfield_ref_godot.prepare_export(source, exporter, out, work_root, dataset_id,
    revision, source_manifest, *, protected_roots=(), export_options=()) -> ExportPlan
starfield_ref_godot.bind_scene(source, scene, export_receipt, ready,
    *, export_plan) -> SceneBinding
```

`source` 必须是完整来源结果，不是自己投影的字段子集。适配器会用其 snapshot/bindings
pins 重新调用来源资格化并比较，拒绝调用方改写过的结果。`out` 是尚不存在的输出目录，
其父目录必须存在；`work_root` 是已存在的非盘根 owned 目录，输出在其下。保护列表应
包含调用方真实游戏、存档及其他输入；已知路径守卫不是所有权认证或 OS sandbox。

`prepare_export` 返回的 `ExportPlan` 含 `source,argv,producer,exporter_pin,
source_manifest_pin,out,dataset_id,revision`。argv 使用现有 CPU-only
`export-scene-package`，含原 model ID、REFR ID 及 16 项 `matrix_text` 的
`--model` / `--place-matrix` 组。不需要 WARP EXE 或 frame sidecar。
`export_options` 只接受源码 `LIMITS` 中的现有 CPU 预算 flag/value 对，例如
`--max-manifest-bytes`；不接受相机、light、view 或 device 渲染参数。
完整包格式与导出器职责见[场景包指南](scene-package.md)。

调用方将 `plan.argv` 原样交给已有受管 CPU runner 执行并留存原始 argv/JSON 回执；
之后由已有父控启动 worker。准备函数本身不执行这两步。`bind_scene` 的输入为：

- `scene`：最终 `scene.json` 的实际 descriptor。函数打开文件并核 bytes/SHA，路径须
  对应本次 plan.out 下的 `scene.json`，不能拿旧包替换。
- `export_receipt`：CPU exporter 原始 JSON envelope，不是其 data 子对象。
- `ready`：原 worker ready JSON，不是 `SessionClient.status()` 的外层对象。
- 必填 `export_plan`：连接本次导出意图、EXE pin 与 source manifest pin。原 exporter
  回执自身不带这两个 producer 哈希，不能只凭回执声称它们已关联。

初始关联检查 schema/artifact/game/coordinate contract、dataset/revision/entry pin、
producer/provider、NIF/CDB/root-block、原选择和初始 placement，按 ID 连接
instances/models/assets/draws。多个 model 可共享一个 asset，不能按数组下标或数量相等
推对应。ready 必须反映初始采用 revision 0/next_sequence 1，并带实际成员、资源和
consumer dependency pins。父控另须将这些 pins 和 worker PID 与自己的受管创建身份
核对；此 Python 检查不认证进程。

完整 `package.sources` 均保留并按物理文件流式核对，不能只摘 NIF/CDB。ready 与包的
sources 比较仅对已验证 schema 的副本将 `bytes` 规范为整数，接受 Godot JSON 的 `N.0`
写法。域限非 bool、有限、整数值且在 `[0,9007199254740991]` 内；source ID、origin、
逻辑/物理路径、SHA 与行顺序仍严格比较，不改原文或证据哈希，也不全局放宽数值比较。
几何、纹理、mip、材质与实际矩阵乘积仍由原 worker validator 负责。

## 4. 更新与捕获必须关联实际上一响应

```text
prepare_apply(source, admission_head, binding, current_response, request_id) -> PreparedRequest
bind_apply(prepared, response) -> SceneBinding
prepare_capture(binding, current_response, request_id) -> PreparedRequest
bind_capture(prepared, response) -> {binding, frame, provenance}
```

这些函数均在 `starfield_ref_godot` 中。`PreparedRequest` 包含 `raw,request,provenance,
binding,expected_state`。`raw` 是要提交的 exact request bytes；provenance 是独立调用方
证据，不增加 Godot v1 wire 字段。

`admission_head` 是调用方从本轮完整采集确定的 snapshot descriptor，必填，不能由候选
source 自己选择默认 head。更新前重新核对 source 与该 head、初始关联的 daemon epoch、
完整 metadata（含未选/refused 行）、selection、base/model/root、bindings pin、预算及
物理资源资格。只允许所选原始 transform payload 及其 capture pins 随本次采集变化。
每次准备 apply/capture 都再次校验完整 package.sources 的实际文件。

`current_response` 必须来自本会话实际最近的成功 worker response，例如首次
`state.get`，或上一步已关联的 apply/capture。传 `client.result(N)['response']`，
不传外层结果、不传启动 ready，也不从 ready 的初始 sequence/revision 一直递增猜数。
适配器核 session/scene、响应结果、序列水位、已关联 revision、采用值及成员/资源身份。
`status()` 不提供最新采用状态。已消费的拒绝也占序列；不能拿拒绝回执充成功采用。

`prepare_apply` 使用实际 response.next_sequence 和实际 state_revision，发送**所有
选中实例**的绝对 placements，不只发目标的增量；payload 不含 camera，当前相机必须
保持不变。`bind_apply` 逐项核原请求 SHA/ID/sequence、`status=applied`、revision+1、
实际 adopted placements、资源与未变节点读回，返回新的 binding。

`prepare_capture` 只接受已关联采用的 revision；capture 不隐式 apply。
`bind_capture` 核原请求、实际 revision/state、capture 的 before/after/full members、
资源及 PNG/raw descriptor，并返回更新后的 binding、frame 和独立 provenance。
**每次都用返回的新 binding 替换旧值。** `pixel_bytes_verified=false` 是明确限制：
它没有打开 PNG/raw，没有独立解码或核像素，不以 descriptor 或成功 ACK 代替画面验收。

### 参数化调用片段

以下是接口顺序模板，不是可直接运行的采集/启动脚本。各 `*_path`/`*_root` 变量由
调用方传入已资格化绝对路径，`source_guard_out` 为父目录已存在的未创建叶。
`dataset_id`、包 revision、request ID 均由调用方提供，模型/实例 ID 从来源与包读取。
不假定任何 fixture 名称、固定 FormID、固定模型或实例数量。

```python
import starfield_ref_source as source_api
import starfield_ref_godot as ingress
from godot_session import SessionClient

initial_source = source_api.prepare(snapshot_path, bindings_path, source_guard_out)
plan = ingress.prepare_export(
    initial_source, exporter_path, package_out, work_root, dataset_id,
    package_revision, source_manifest_path, protected_roots=protected_roots,
)
# 调用方受管执行 plan.argv，取得 export_receipt、scene_descriptor，
# 再按会话指南启动 worker，核对并取得原 ready；这些步骤不在准备 API 内。
binding = ingress.bind_scene(
    initial_source, scene_descriptor, export_receipt, ready, export_plan=plan,
)
client = SessionClient(
    work_root, session_dir, binding.session_id, binding.scene,
    protected_paths=protected_roots,
)
```

首次按会话指南提交并读回真正的 `state.get` 后，令 `current_response` 为其 response。
下一段只展示一次更新和一次捕获；新 snapshot 必须在本轮实际采集后准备，不能提前
采好几个未来批次再延迟提交并称为 live：

```python
source = source_api.prepare(current_snapshot_path, bindings_path, source_guard_out)
prepared = ingress.prepare_apply(
    source, admission_head, binding, current_response, apply_request_id,
)
sequence = prepared.request['sequence']
client.submit(prepared.raw, sequence=sequence)
result = client.result(sequence)
if result['status'] != 'responded':
    raise RuntimeError('Read this original sequence again in the caller supervisor')
# binder 继续检查实际 response 是否成功；拒绝不作为采用。
binding = ingress.bind_apply(prepared, result['response'])
current_response = result['response']

prepared = ingress.prepare_capture(binding, current_response, capture_request_id)
sequence = prepared.request['sequence']
client.submit(prepared.raw, sequence=sequence)
result = client.result(sequence)
if result['status'] != 'responded':
    raise RuntimeError('Read this original sequence again in the caller supervisor')
captured = ingress.bind_capture(prepared, result['response'])
binding = captured['binding']
current_response = result['response']
```

上例两次 `result` 都只是单读，未返回成功 response 时必须停止执行后续 binder，由外层
监督稍后读取原序列；不要直接整段重跑。不得从 `prepared.request` 重新序列化后提交，
即使 JSON 意义相同也不是 provenance 绑定的 exact bytes。保留原请求与原响应文件，
适配器内部规范化 JSON 的 provenance 哈希不冒充原响应文件字节哈希。

单 caller 串行推进 head → prepare → submit → actual response → bind。head 推进后
旧未提交请求失效；binding 的序列水位只能拒绝已知旧响应，无法发现调用方隐瞒的后续
操作或故意回退旧 binding。显式 head 只证明匹配本次 admission，不证明 xEdit 此刻
最新、采集原子性、来源认证或绕过适配器直接发送普通 wire 时的保护。

## 5. 身份、数学与恢复的证据层次

旧 ID 算法保留：locator 为 `(file.casefold(), full_runtime_FormID.upper())`，
以 `json.dumps(tuple, ensure_ascii=True)` 的原默认分隔符编码 UTF-8 后 SHA-256，
model/ref 分别加原前缀。`fileFormId` 随 metadata 保留，但不替换哈希输入；不改 ID
算法来迁就某个新包。placements 唯一来自[原数学实现](../scripts/starfield_ref_math.py)：
原始位置 1:1、角度为 radians、binary64 顺序计算 Rz·Ry·Rx，线性部为其转置乘 XSCL，
最后一次舍入 f32。`matrix_text` 为九位有效数字 round-trip 文本；source_world 已含
NIF root 一次，沿用 placement × source_world，不再乘 root，不在 Godot 适配器重算 Euler。

恢复先由调用方经受管 xEdit 操作恢复原 raw f32 bits，再重新完整采集并按本接口 apply。
原始七字段的 bit restoration、Python 矩阵 bits、Godot 采用数值、最终帧 raw 相等是
四个独立检查。Godot 关联器只比较转为 f32 后的数值，不承诺负零位模式保留，也不声称
引擎指令级 bit parity。source 中 raw bits 恢复不能自动推出恢复帧逐字节相同。

## 6. 当前运行证据与主控有界接受（2026-11-16）

本轮后续真实运行已留存基线、未保存位移、恢复三组捕获，以及原父控正常关闭/退出码 0
的读回。两条被测 REFR 的十四个 raw f32 字段已恢复，插件磁盘 bytes/SHA 未变，没有
save/flush/restart，xEdit 保持原有驻留状态。首次 20 分钟 child 租期到期的失败永久保留，
不用于补齐后续成功运行；后续运行显式选择 40 分钟外层 child 租期。两者都是调用方
执行预算，不是产品默认值、idle timeout 或 worker 固定寿命。

主控已签署 **`ACCEPT_BOUNDED_FRESH_XEDIT_GODOT_INGRESS`**。独立终审无接受阻断项，
独立读回及主控复跑已核 actual adoption、完整成员/资源、原请求与回执、PNG/raw 字节和
分层生命周期；核验器保留 `final_PASS=false` 是将最终裁决交给主控，不是未通过数据核验。

接受仅覆盖本次 Starfield 两条明确选中、STAT base 的 REFR：目标位置 X 为
`-2 → -1.2999999523162842 → -2`，在同一 worker、恒定相机下取得三帧原生
2560×1440 捕获。PNG 解码逐字节对应各自 RGBA8 raw，基线与恢复 raw 逐字节相同。
位移改变 16,235 个像素；独立几何推导的保守目标投影并集为 27,072 个像素单元，并集外
变化 0。比较对象候选区含非背景样本，共 19,902 个像素单元，变化 0。这些是保守范围，
不是 silhouette 或 exact visibility。原 child、native root、manager 正常退出码均为 0，
原 Job 活动进程为 0；不以 closed 的退出意图替代这些证明。

此前持久控制、有限包及研究原型的接受各自保留原范围。此次接受不扩大为所有 STAT、
未选 transform、完整 CELL/world、当前 VFS winner、其他游戏、安装发布或完整画面保真，
不关闭全 G2，`S4Complete=false`。正例数量和取景数值不构成固定 fixture 或 API 合同。
