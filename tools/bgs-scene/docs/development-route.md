# Scene-renderer development route

> 当前硬件原生捕获质量已于2026-11-15获有界接受；独立整审、正式画廊核验与任务范围现场收尾已完成。
> 下方 G1/G2A 接受属于各自历史软件范围；有限捕获见本页“当前运行入口”，文件会话见[持久控制操作指南](godot-session.md)。主控已作出 `ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL`，只关闭同进程开发态控制及对应集成核验，不关闭全 G2。

## Decision and product goal

On 2026-11-13 the owner selected Godot as the primary backend. The product will
use one independent Godot worker as its shared main renderer. BGS-specific
resource parsing, material interpretation and scene assembly remain our work.
Godot does not understand BGS formats without those adapters.

The intended workflow is an agent editing a cell through xEdit, exporting the
editor's latest in-memory state including unsaved changes, and viewing the
result in an independent renderer with controllable camera position and
orientation. Rendering must not require Creation Kit or a running game. That
independence is a process and data-ownership boundary, not a requirement to
write a GPU engine from scratch or reproduce each game's renderer 1:1.

The product goal covers Fallout 4, TES5 classic, TES5 NG and Starfield. Each
input line needs its own resource, material and scene qualification. A shared
backend does not make evidence from one game apply to another.

## Responsibilities and intended data flow

| Layer | Responsibility |
|---|---|
| xEdit native export | Read current in-memory records, including unsaved values, and preserve record identity and source authority through the guarded xEdit automation path. |
| BGS resource parsers | Decode the supported raw resource formats and retain source identity, dependencies and explicit unsupported cases. Existing parsers remain assets of the product. |
| Per-game material and scene adapters | Interpret game-specific material and placement semantics and map the qualified subset into the shared renderer. Godot must not guess these semantics. |
| Independent Godot worker | Own the shared rendering backend, camera and frame production after receiving qualified scene data. It does not use CK or a game as a hidden rendering worker. |
| Agent-facing integration | Connect edits, exports, updates and returned frames once the production interface has been designed and verified. It is not supplied by the prototype inbox. |
| Frozen native CLI | Preserve existing inspection commands, bounded reference previews and regression evidence. It is not a parallel product renderer under active expansion. |

The intended flow is:

```text
Agent edits through xEdit automation
  -> xEdit native export of current in-memory records
  -> game-specific scene interpretation
       + BGS resource parsing and material adaptation
  -> independent shared Godot worker
  -> frame and source/state readback to the agent
```

上图说明职责，不直接定义协议。已实现的 CPU 场景包与有限捕获见
[scene-package.md](scene-package.md)；其 2026-11-14 的
`ACCEPT_BOUNDED_G2A_CPU_PACKAGE_GODOT_ENTRY` 保留历史范围。当前另已实现
[开发态文件会话](godot-session.md)：一次加载后可绝对更新相机/实例、查询、捕获和关闭。
它不是原型 inbox，也不是已安装的生产 transport/lifecycle API；进程仍由已有受管父控
持有。既有 native 接口保持各自合同，场景包不重定义它们。

当前源码级 start/status、显式输入和各层退出见[受管开发入口](godot-managed-entry.md)。
已测得受控本地端到端结果并完成独立运行时复核；最终接受与发布评定尚未完成，
不据此扩大为安装后的 MCP、完整世界或其它游戏适配接受。

The process reading MO2's effective virtual Data must use the appropriate
guarded VFS/provider route and retain winner, provider and byte-source evidence.
A Godot worker consuming already decoded scene, texture and update data may
start independently under managed lifecycle control; it need not inherit MO2's
VFS. Successful rendering does not establish resource-provider qualification or
permit bypassing xEdit automation.

## 当前运行入口：硬件原生捕获质量（2026-11-14）

**硬件原生捕获质量已于2026-11-15获有界接受。**
SOURCE/运行证据整审、正式画廊浏览器及任务范围现场收尾已完成；这不是完整产品接受。此前
`ACCEPT_BOUNDED_G2A_CPU_PACKAGE_GODOT_ENTRY` 仍是其软件开发入口的历史有界接受，
不因硬件测试而改写。这里记录已实现的产品捕获配置和独立开发测试，不是安装后
可直接调用的正常启动器，也没有交付 MCP。新增的开发态文件会话及其证据边界见
[操作指南](godot-session.md)，不能将本节旧硬件质量接受当作持久控制接受。

- 当前 `CaptureConfig` 默认选择 hardware、2560x1440、MSAA4；1920x1080 也是有效
  原生尺寸。显式 `software-regression` 使用 640x360、MSAA0，默认关闭 AA 比较；
  硬件不满足条件时拒绝，不自动改用软件设备、低分辨率或其它后端。
- 配置按 CLI > 已 pin JSON 文件 > profile > 默认值逐字段采用，回执保留生效值
  与来源。每层先严格验证，非法低优先级输入不能被上层覆盖而隐藏。纯配置接口有
  profile 参数；当前有限 CLI 传入空 profile，不新增不存在的 profile 命令选项。
- 捕获像素数、PNG/raw/回执输出量和额外内存估算有独立 caps，在包读取及资源上传前
  先做配置预算预检，再按实际设备能力准入。旧 720p 业务尺寸上限不再是当前入口的
  限制。原生 viewport 的 render scale 固定 1，FXAA 关闭、TAA=false、HDR2D=false。
  这些字段与实际质量读回见[当前操作说明](scene-package.md#当前硬件捕获操作2026-11-14)。

真实 Starfield Mixed 包仍为 17 纹理、187 原 mip。已有两组硬件结果：

| 案例 | 实际输出与控制 | 已核对的变化 |
|---|---|---|
| 1920x1080，MSAA0 | 四对 PNG/raw，8 次手动 draw；全部 PNG 解码与 raw 对应 | 帧1→2相机变化 35,920 像素；帧2→3同相机目标变化 10,202，保守目标投影并集外为0；Anchor 的9,603个非背景像素变化0；帧4→1恢复变化0。此例不证明 AA 质量。 |
| 2560x1440，MSAA4，显式 AA 对照 | 九对 PNG/raw，12 次手动 draw；4/off/4 共用同一 viewport、相机、节点和资源成员 | 帧1→2相机变化65,860像素；帧2→3目标变化18,965，保守并集外0；Anchor 的17,358个非背景像素变化0；帧4→1恢复变化0。八个预锁ROI的中间覆盖像素合计221/0/221；AA颜色与诊断恢复变化均0。 |

MSAA 有效4×来自固定官方源码的格式掩码/采样裁剪规则、父控对所选适配器三种
格式的实际能力查询，以及实际 viewport 设置的联合推导。它不是 attachment
sample count 的直接测量；child LUID 与 attachment samples 的未观察值保持 null。
PNG/raw、相机、绝对实例变化和恢复支持上述有界结果，不证明完整游戏 PBR、滤波
精度、性能基线或全文件系统隔离。

隔离 `USERPROFILE` 时，父控必须在启动引擎前准备标准 `AppData/Local` 与
`AppData/LocalLow`，并验证 flags=0 的 LocalAppData KnownFolder 查询成功且路径
符合预期。只设置环境变量或创建一个空 profile 不够：NVIDIA 缓存初始化可能在
KnownFolder 失败后使用空根并遍历当前盘。旧不安全入口继续阻挡；本轮成功实例
不是通用解禁，也不授权修改全局驱动配置。历史目录事项已由 owner 关闭，不再调查、
恢复、清理或列为待裁；旧封存记录不改写。私有非输入桌面、Job 和环境目录重定向
均不构成完整文件系统隔离。

给人或 agent 判断细节时使用原生1080p/1440p成品及1:1裁切。fit 图只供导航，
不把640p放大或低清代理当成高分辨率证据。正式画廊的原尺寸、fit双轴、48个1:1裁切及
62张展示引用的尺寸/哈希/加载已在隔离浏览器核验；重复baseline引用不充作独立样本。当前同进程文件控制及集成核验已获主控有界接受，之后
才接入产品侧新鲜 xEdit；三游戏、完整 CELL/world、安装发布保持未完成，
`S4Complete=false`。

### 当前开发态文件会话（2026-11-16）

共享 `scene_runtime.gd` 由有限入口和持久 worker 共同使用。当前有限产品闭包为七份，
worker 为九份，完整测试选择观察到十七份；这不是固定 roster 合同。九字段启动 JSON、
三个 pinned CLI 参数对、单次 Python caller、预算来源与正常退出要求集中在
[godot-session.md](godot-session.md)。源码安装路径和私有验证 harness 不作为公共启动器。

当前主控决定为 **`ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL`**，本地正式记录由
[所属路线图](../../../docs/internal/roadmap.md)关联。最终八条 CPU 路由均通过：两次
parse、admission 68、capture-config 703、filesystem 15、control 1492、session-admission
223 及 runtime API。此前真实硬件十八请求/四帧会话含六个可恢复负例和同状态 apply；
四帧 PNG/raw、实际采用/资源成员、内部恢复及原父控退出均有留存读回。新有限入口也完成
原有限基线的回归。拒绝没有逐条 RID 观察，只有成功请求的前后夹定；原生 child LUID/
附件采样数未观察，persistent/finite 跨入口像素相等未资格化。硬件运行后只修控制模型
前置 ID 守卫与256编码字节的拒绝诊断边界，十份产品引擎源中九份未变；最终 CPU 验证
新拒绝路径，成功状态/数学/渲染路径保持，不声称补丁后重跑 GPU。四PNG/十八请求页面
另已在1280×720和390×720实际核验通过。下一步为产品侧新鲜 xEdit 接入；不声称
已安装服务、全游戏 PBR、性能基线或全 G2/S4 完成。

### 新鲜 REFR 产品接入：实现与主控有界接受（2026-11-16）

本页此前“下一步为新鲜 xEdit 接入”的文字保留其接受时点；当前新增的只读 Python
来源准备、CPU 导出计划、初始 scene/export producer/ready 关联，以及带显式 admission
head 的绝对 placement 更新与 capture 回执关联，已在源码实现。
可移植 API 与调用顺序见[未保存 REFR 接入指南](godot-ref-ingress.md)。旧 WARP
prepare/CLI、ID 哈希和数学语义保留，不引入插件解析、保存/重启或 OpenCode DB 运行依赖，
不新增 MCP/CLI 注册。资源资格仍是固定物理 frozen-root，不是当前 VFS winner。

主控已签署 **`ACCEPT_BOUNDED_FRESH_XEDIT_GODOT_INGRESS`**，独立终审无接受阻断项。
本次两条明确选中、STAT base 的 Starfield REFR 已完成完整采集、CPU 包关联、同一 worker
实际采用、位移和恢复三帧原生 2560×1440 捕获及正常关闭。十四个 raw f32 字段恢复、
插件盘字节不变、PNG/raw 对应、保守目标范围外与比较对象零变化、恢复帧相同及分层
正常退出已独立核验并由主控复跑确认。核验器 `final_PASS=false` 有意保留最终主控裁决权。
首次 20 分钟 child 租期失败不改签，后续 40 分钟是显式外层预算，不是产品默认值或
idle timeout。旧接受及下方历史表不改签，不扩展为完整 CELL/world、当前 VFS winner、
其他游戏或安装发布，不关闭全 G2，`S4Complete=false`。本轮仅更新文档状态，无启动或安装行为。

## G2A 历史有界接受与能力表

以下能力表及 G1/G2A 数值保留各自软件接受时点的范围；当前硬件配置与施工状态
以上节为准，不从旧软件记录推出本轮整体接受。

| Capability | Status at G2A bounded acceptance, 2026-11-14 | Qualification boundary |
|---|---|---|
| Shared Godot main renderer | Selected product direction; finite package consumer implemented | Not an installed product or persistent worker. |
| Internal CPU scene package | Bounded Starfield development entry accepted | Separate CPU-only target; Starfield frozen-root inputs, not current VFS/winner or live xEdit collection. |
| Finite Godot package capture | Real mixed-package loop and synthetic alternate-mip supplement accepted | Standard Windows software D3D12/Mobile; four-frame controls, not production IPC or full G2 completion. |
| Native CLI | Implemented and available | Existing bounded inspection and rendering commands remain documented in the [README](../README.md). |
| Native fixed two-layer reference | Bounded slice accepted | Reference evidence only; not general shaders, complete game appearance or Godot acceptance. |
| Godot Starfield prototype | Bounded real-resource feasibility exercised | Two actual assets, six source surfaces, three instances, eleven draws, seventeen textures with all eleven mip levels, and six frames. |
| Prototype material controls | Pixel response observed | Response to an intervention, not visual accuracy or parity with a game image. |
| Prototype camera and one-instance updates | Earlier feasibility controls exercised with raw-baseline restoration | Fresh unsaved export is separately qualified by the G1 result below, not inferred from these earlier controls. |
| Fresh unsaved xEdit state to Godot | **Accepted bounded Starfield research loop** | Two owned REFRs; three post-ACK captures of twenty actual MCP calls each; target-only position change and restoration in the same Godot process. Not a production-worker acceptance. |
| Godot FO4, TES5 classic and TES5 NG adapters | Not implemented | Native acceptance on these lines cannot qualify a Godot adapter. |
| Godot full CELL and complex-world assembly | Not implemented | Selected prototype objects are not full CELL/world coverage. |
| Godot product promotion and installation | Bounded internal development entry accepted; installation not implemented | No shipped worker, installed integration or portable distribution is claimed. |

The prototype used CPU-only software D3D12 with Godot's Mobile renderer. It
does not establish hardware performance or a production performance baseline.
Godot 4.7.2 is the qualified prototype baseline. It is neither permission to
upgrade automatically nor a permanent requirement to use that version forever;
a later version or rendering configuration requires its own qualification.

G1 closes the previously unmeasured fresh unsaved-state path for the bounded
Starfield research prototype. Three snapshots each contain twenty actual
read-only MCP calls, collected after the preceding acknowledgement, for sixty
unique calls. The same Godot process and scene span four acknowledgements and
eight manual draws. The two owned REFRs map explicitly to the target and
comparison instances; the third instance and camera remain fixed.

Target Position X changes from raw float32 `C0000000` to `BFB33333` and back to
`C0000000`. The seven Anchor fields and the other six Target fields remain
unchanged; all fourteen fields restore bit-for-bit. Fresh-baseline frame 2 and
restored frame 4 have identical raw RGBA bytes. The changed frame differs at
2,534 of 230,400 pixels, all within the union of the target's independently
projected before/after geometry bounds, with no added padding or tolerance.
The conservative Anchor comparison region has zero changed pixels. These
bounds are not an exact silhouette or visibility mask.

The dedicated plugin remains 470 bytes with unchanged SHA-256 across capture
and closeout. No save or flush was performed. Restored values do not imply a
clean editor flag: the recorded final state still has one unsaved change and
zero pending saves. That is a historical readback, not a claim about the next
session's state. The accepted rendering path remains CPU-only software
D3D12/Mobile on the qualified Godot 4.7.2 baseline; it does not establish full
material accuracy, hardware performance or full CELL/world support.

The launch-tool repair uses MO2's native organizer API through bundled MCP,
guarding the actual organizer backend and profile before process creation and
rejecting unsupported environment overrides or silent fallback. This supplied
the working launch path. The underlying PowerShell/usvfs `0xC0000005` failure
was not repaired, and no specific faulting DLL is established by this result.
Earlier failed attempts and the original no-live feasibility acceptance remain
historical records; this success does not change their outcomes. Private
execution evidence and machine details remain in the local coordination
workspace, not in portable product documentation.

## G2A construction and recorded evidence

The new `bgs-scene-export` leaf links the CPU scene/parser/export libraries, not
the aggregate `bgs-scene` CLI or its D3D11/WARP renderer. It publishes the internal
`bgs-scene-cpu-package/v1` format. The finite product-source Godot consumer reads
that package directly. It no longer needs the research prototype's fixed asset
roster, old WARP frame sidecars, source checkout paths or session database.
See [scene-package.md](scene-package.md) for the actual invocation and format.

The controller's final decision is **`ACCEPT_BOUNDED_G2A_CPU_PACKAGE_GODOT_ENTRY`**
(2026-11-14), after fresh independent whole-change review and the executed
alternate-mip supplement. The supplied `actual-cpu05`, `actual-godot03`,
`actual-remaining03` and `actual-dynamic04` reports support the bounded result;
raw evidence and review identities stay in the local coordination workspace:

- CPU qualification built 13 targets and completed all 17 planned roots with
  exit zero. Two configure/build operations used explicitly qualified owned SDK
  telemetry cleanup; the other 15 completed naturally. Retention, package and
  real-wire mesh-admission tests reported 203, 73 and 45 checks respectively.
  Actual exporter PE imports were only `bcrypt.dll` and `KERNEL32.dll`. These
  static facts do not prove absence of dynamic module loading or cache setup.
- The mixed package has 2 assets, 6 shared surfaces, 3 instances, 11 draws,
  17 purpose-qualified textures and 187 original mips. Its 41 payload files
  total 192,017,280 bytes; `scene.json` is 84,191 bytes. Counts are observations,
  not format constants. Source receipts identify qualified physical frozen-root
  resources, not the current MO2 VFS or winners.
- Actual Godot 4.7.2 standard Windows software D3D12/Mobile consumption produced
  four 640x360 PNG/raw pairs. Image/RD format, dimensions, mip counts and full
  uploaded payload hashes matched the package. Camera change affected 3,909
  pixels; target-only absolute placement affected 1,180; restoration affected
  zero. All placement-change pixels fell inside the independently projected
  conservative target union of 1,699 pixels. The isolated Anchor region had
  1,267 pixels, including 1,062 non-background pixels, and zero changes. These
  bounds are not silhouettes or visibility masks.
- That capture recorded 9,396,669 microseconds total consumer time, including
  7,304,508 microseconds for load/validate/upload. OS peak working set was
  642,859,008 bytes. These are software-run measurements, not GPU timings or
  hardware performance. Separate decode/upload/wait/GPU times remain unobserved.
- The native texel comparison covered 17 real textures, 187 mips and 47,535,434
  components with zero mismatches against the existing CPU decoder/probe. An
  owned-copy negative had exactly one mismatch and exit 3. This is not an
  independent codec or GPU-sampling proof. Four frozen WARP mechanism suites
  passed with 125 saved metadata records and 12 wrapper/view byte-identity pairs;
  this is compatibility evidence, not a runtime dependency of the package path.

The additional generated typed fixture executed actual software GPU capture
with color 4x2/3 mips RGBAF, normal 1x1/1 mip RGF, and two independent 4x4/3-mip
RF purpose masks: 4 textures and 10 mips, distributed 3/1/3/3. It has 1 shared
asset, 2 model aliases, 2 surfaces, 2 instances and 4 draws. Actual Image/RD
upload guards checked dimensions/formats/mips and full RD payload bytes matched
the package. Sampler mip-count assignments are source-bound and supported by
execution, not direct GPU uniform queries or independent dimension telemetry.
Four 640x360 PNG/raw pairs restore byte-exactly; camera change affected 1,158
pixels and target placement 679, all within the independent conservative target
union. The isolated Anchor's 371 non-background pixels changed zero. This is
synthetic typed geometry with no NIF/game parsing, not another real-game asset
or qualification of real nonzero UV2. Product/consumer source remained unchanged
from the real capture. No persistent IPC, fresh product xEdit integration,
full G2 completion, installation, all-game Godot qualification, hardware baseline
or complete game PBR follows. The internal v1 schema is not a published registry
or shipping API; `S4Complete=false` remains unchanged.

## Retained components and native freeze

Keep the BGS resource parsers, the xEdit native in-memory record-export path,
and game-specific material and scene interpretation. Their existing contracts
remain authoritative for implemented behavior. Reuse does not imply that their
current preview output is already the production Godot input format.

Freeze D3D11/WARP as the reference and regression backend. Do not expand it
into a generic engine, introduce a new RHI, or build a full shader pipeline.
The only exception is a bounded, explicitly scoped repair of a strict reference
defect that affects validity. That exception is not permission to maintain a
second product engine. Existing reference evidence and commands stay available.

Acceptance of the Godot path must check source identity, geometry, material
mapping, placement and controlled responses within each declared scope. It
does not require pixel equality with the old WARP renderer across backends.
Such equality would conflate different rendering implementations with the
semantic properties that need verification. Existing within-native regression
comparisons retain their original meaning and are not weakened by this change.

## Transition sequence

These stages define direction and acceptance intent. Detailed implementation
plans for later stages are written only after the preceding stage supplies
evidence. They do not authorize speculative protocol or framework construction.

| Stage | Work and acceptance intent | Current state |
|---|---|---|
| G1: fresh unsaved-state control | Fresh in-memory export, target-only change, fixed comparison and restoration were verified in one Godot process, with unchanged plugin disk bytes and no save. | Accepted bounded Starfield research loop; not a shipped product. |
| G2: product-worker promotion | CPU 包与有限入口已实现；同进程文件控制及集成核验已获有界接受，见[操作指南](godot-session.md)。新鲜产品 xEdit 集成仍须单独施工。 | `ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL` 已由主控作出；G2A 历史接受不变。全 G2 未完成。 |
| G3: per-game adapters | Qualify Starfield, FO4, TES5 classic and TES5 NG separately on real supported resources and scene/material semantics. Report unsupported features explicitly. | Godot product adapters not qualified; FO4/TES5 adapters not implemented. |
| G4: complex-world assembly | Extend beyond selected objects toward full CELL and world scenes using evidence about membership, placement and dependencies. Scope each increment before claiming coverage. | Not implemented. |
| G5: packaging | Define and verify distribution and installation for the qualified product worker and its dependencies. | Deferred; no installation claim. |

Resource caches, performance optimization and binary packaging are future work,
not prerequisites to be invented during this documentation adoption. Their
designs and acceptance criteria depend on the preceding integration evidence.

## Document authority and history

The [owning roadmap](../../../docs/internal/roadmap.md) records G1 acceptance and
an appended dated G2A construction/evidence checkpoint and final bounded
acceptance block. All older blocks,
including the 2026-11-13 Godot decision and G2A entry status, remain unchanged.
The route decision is closed. Earlier unmeasured/no-live statements describe
their original milestones, not the current G1 result. Older blocks, including
ones labelled "current", retain their historical scope and do not direct the
next worker to resume native-engine expansion. Existing native contracts and
recorded acceptance remain intact, and `S4Complete=false` remains unchanged.
Research-loop acceptance does not complete product-worker promotion.

The G1 coordination plan is named
`2026-11-13-godot-primary-backend-integration.md`. The continuing G2 plan
is named `2026-11-14-godot-product-worker-entry.md`. Both belong to the local
coordination workspace and are named without machine-specific paths or
unresolvable relative links. This document and the README provide the portable
product-side route, alongside [scene-package.md](scene-package.md). This closeout
changes documentation only; it records existing source/runtime evidence without
starting builds or changing runtime state or installation, and grants no commit
or release authority. 文件会话与 stdio 的比较已完成，当前只实现 owned 文件会话，
操作见[持久控制指南](godot-session.md)。文件会话及对应集成核验已获主控有界接受；
本地正式接受记录由所属路线图关联。新鲜产品 xEdit 集成尚未完成，下一阶段按既定计划
接入此控制面。历史报告与旧接受不改写，全 G2 仍未完成。
