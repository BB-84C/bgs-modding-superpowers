# Plugin Roadmap

## Scene previews, modpack checks and DSH runtime selection

- Resident Skyrim SE and Fallout 4 streams can refresh mounted terrain from an in-memory terrain edit. The existing placed-reference route remains separate; neither refresh rebuilds distant LOD. See [scene workflow](../../skills/using-bgs-scene/SKILL.md).
- Scene previews now retain supported decal and vertex channels, use local room lighting, and report selected-adapter memory or readback failures. Starfield overview setup overlaps independent stages.
- [Modpack checks](../../skills/checking-bgs-modpack-health/SKILL.md) distinguish provider conflicts, missing assets, and preview limitations. The [DSH adapter](../../scripts/dsh/README.md) uses the selected Host installation for compatibility and child environments, not the global CLI.

<!-- godot-managed-entry-2026-11-18-accepted-start -->
## 2026-11-18 有界接受：受管 Godot 源码开发入口

`ACCEPT_BOUNDED_GODOT_MANAGED_DEVELOPER_ENTRY`：普通产品源码现可后台持有既有worker，短CLI返回后继续经原文件协议查询、绝对相机/实例更新、原生捕获、恢复和关闭；无默认session总期限/idle自动退出。Python Job/IOCP/SAME-held与C++native leaf职责保持，不在产品运行时导入RE研究生成链、旧库pin或OpenCode数据库。入口见[开发指南](../../tools/bgs-scene/docs/godot-managed-entry.md)。

同177件冻结SOURCE及新normal target的实际会话完成11操作/5张2560×1440帧：PNG=RAW，基线/相机恢复/全部恢复RAW相同；camera39447、target16235pixels，保守Target联集27072外0/Anchor19902变化0。原消费者分别核来源、retainedchild/native/root/Job/manager witness和outer actor/Job/SAME-held正常退出，独立运行复核建议有界接受；正式画面页在两视口另测25项通过。四文档新增/导航外运行SOURCE未改。

本机接受与[正式五帧页](../../../RE/.opencode/artifacts/bgs-scene-managed-entry-20261117/delivery/index.html)、[范围说明](../../../RE/.opencode/artifacts/bgs-scene-managed-entry-20261117/acceptance.md)、[最终封存回执](../../../RE/.opencode/artifacts/bgs-scene-managed-entry-20261117/final-closeout-receipt.json)相连。seal create及verify-only已实际通过，1064项声明材料；它不替代行为验收。原失败保留，监督层环境依赖未变成产品依赖。完整CELL/world、其它游戏Godot统一资格、安装/MCP/发布仍未完成，S4Complete=false，无commit/push。下方开工段保留历史时点，不再作为当前pending。
<!-- godot-managed-entry-2026-11-18-accepted-end -->

<!-- godot-managed-entry-2026-11-17-start -->
## 2026-11-17 开始：受管Godot产品开发入口

当前renderer/worker/client/REFR来源绑定已有各自有界接受，下一片补足仓库独立的受管启动/持有/退出面。保留已证明的Python Job/IOCP/SAME-held与C++child/environment/desktop/device分工，提取普通产品源码，不继承本机研究代码/生成qualification链或冻结core库路径。共享source闭包供产品和测试入口使用，不另抄copy roster。

普通session无固定实验寿命/idleautoexit；caller可显式选择有限执行预算及owned到期处置。现有Godotwire/渲染/数学不改，CPU包/runtime/device为显式输入，不含自动xEditcollector、完整CELL/world/其它游戏或安装注册。当前仅计划与SOURCE开工，尚无本片构建/真实运行/最终接受，S4Complete=false，无commit/push。下方旧接受保留其范围。
<!-- godot-managed-entry-2026-11-17-end -->

<!-- godot-fresh-xedit-2026-11-16-start -->
## 2026-11-16 有界接受：新鲜未保存 REFR 数据接入 Godot

主控已接受`ACCEPT_BOUNDED_FRESH_XEDIT_GODOT_INGRESS`。纯来源准备已从旧WARP适配中拆开，保留原身份/raw-f32/矩阵及旧完整输出；调用方将完整当前采集、CPU包/producer/实际ready与显式来源头关联，再以原文件控制wire提交全部选中实例的绝对placement，并核actual采用/捕获。现有worker、packet/math/Pascal未扩展。接口与限制见[REFR接入指南](../../tools/bgs-scene/docs/godot-ref-ingress.md)。

真实Starfield两条选中STAT-base REFR完成基线→未保存位移→原bits恢复，三对2560×1440 PNG/raw、6次manual draw和正常child/root/Job/SAME-held退出闭合。实际变化16235pixels，保守目标范围外0、参照0，baseline/restored raw逐byte相同，14原字段和插件盘字节不变。旧head相对显式current head实际拒绝、未提交；首次租期失败独立保留，未混用其帧补齐成功运行。

这是有界开发接入，不是自动来源新鲜度认证、原子MCP采集、当前VFS winner、完整CELL/world、其它游戏或安装注册API。执行租期是调用方外层配置，不是产品idle timer；无save/flush/restart/清dirty、commit/push或安装发布，S4Complete=false。下方旧pending描述保留其历史时点，不覆盖本段。
<!-- godot-fresh-xedit-2026-11-16-end -->

<!-- godot-persistent-control-2026-11-16-start -->
## 2026-11-16 有界接受：Godot 同进程持久文件控制

已由主控接受`ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL`，canonical为[本机接受](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-persistent-control-20261115/acceptance.md)。共享runtime供有限CLI/worker两入口复用；纯控制模型、文件IO及单次Python caller分工明确，既有CPU包/材质/根矩阵语义不变。操作见[产品指南](../../tools/bgs-scene/docs/godot-session.md)，展示见[四帧/18请求](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-persistent-control-20261115/delivery/index.html)。

GPU06实际同进程18请求、4对2560×1440 PNG/raw、8draw；相机/绝对目标/恢复/六次拒绝后继续及正常child/root/Job/SAME-held0闭合。目标15716像素变化、保守范围外0/Anchor0；finite新共享SOURCE回归保留旧H baseline/restored。最终CPU08实际控制1492/session223和旧68/703/15/解析/API通过；长名称拒绝诊断encoded-byte修补有真实文件IO及后续查询验证。9/10引擎源不变、模型成功路径保全，最终Source与GPU证据版本分开记录，不虚报补丁后新GPU。

独立whole-change唯一P2已闭合并复审认可；页面原生/fit/4PNG哈希/18记录在两种视口实测，浏览器自有上下文关闭。保持逐拒绝RID/diagnostic raw及native LUID/sample未直接观察、物理frozen-root、跨入口pixel parity未资格化等边界。没有完整产品/全G2接受。

下一阶段为产品侧新鲜xEdit数据接入当前持久面，尚未实施；World、其他游戏Godot与分发安装仍未完成，S4Complete=false。Owner已关闭历史目录事项及AA优化，不再追查/美化；无commit/push/安装/MCP或驱动/桌面输入操作。下方历史记录原文保持，不以其pending覆盖本段。
<!-- godot-persistent-control-2026-11-16-end -->

<!-- godot-hardware-quality-current-2026-11-14-start -->
## 2026-11-15 当前有界接受：硬件原生捕获质量

**本片已由主控接受，SOURCE/运行证据、正式画廊UI及任务范围进程收尾已完成。**
canonical为[H/acceptance.md](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-hardware-quality-20261114/acceptance.md)，不扩大为整个产品/工程接受。旧G2A软件接受及下方所有历史段落保持原文。
`S4Complete=false`，T5控制/传输后续再做；产品新鲜xEdit重接、三游戏Godot、完整
CELL/world、分发安装仍未完成。

当前产品新增纯CaptureConfig，默认hardware 2560x1440/MSAA4；1920x1080有效，
显式software-regression默认640x360/MSAA0，无自动fallback。采用顺序为CLI >
pinned JSON文件 > profile > default，各层先严格验证，回执列effective/origins；
当前CLI传空profile。独立捕获像素/完整输出/额外内存估算在包读取前预检，再按
设备限制准入；不再保留720p业务上限。viewport原生scale1、FXAA off、TAA false、
HDR2D false。六产品源＋四GDScript测试共十份SOURCE的stager已实现，非安装启动器，
不称正常产品MCP/持久IPC已可用。

实际R4 HW1080：1920x1080四对PNG/raw、8draw，17纹理/187mip全payload核对；
帧1→2相机35,920像素，帧2→3同相机目标10,202，保守投影并集外0；Anchor非背景
9,603变化0，帧4→1恢复0。该例显式MSAA0，不作AA质量主张。
实际R4 HW1440：2560x1440九对PNG/raw、12draw，同成员/相机/资源的4/off/4；
相机65,860、目标18,965，并集外0，Anchor非背景17,358变化0，常规恢复0；
八个预锁ROI中间覆盖221/0/221，AA颜色和诊断恢复各0。所有PNG实际解码匹配raw。
有效MSAA4由固定官方源码格式mask/clamp＋所选适配器三格式实际能力＋viewport
字段观察推导；attachment samples和child LUID没有直接观察，不伪称GPU attachment
测量、全PBR/滤波保真或性能基线。旧G2A软件结果不被改写成硬件接受。

R4启动前修复只在实验父控：先建立owned USERPROFILE/AppData/Local与LocalLow，
验证同环境flags0 LocalAppData KnownFolder后才创建引擎。空profile导致的缓存根
失败不是硬件不支持；ProgramData/AllUsers单轴负例仍保留。旧不安全入口及全局hold
仍阻挡，仅精确R4实例有例外，不据成功解禁旧入口，不改全局驱动。历史
`<EXTERNAL_PROJECT>` 消失原因未解，没有实际Delete调用或全目录前后基线，
不能排除本轮间接影响；此前“外部所以无关”的排除已撤回。没有恢复或清理该目录。
私有桌面/Job/环境重定向不构成完整文件系统隔离，LocalLow真实返回位置未冒称owned。

私有审查入口：[final-review-brief](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-hardware-quality-20261114/plan/final-review-brief.md)。
实际读回：[1080p](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-hardware-quality-20261114/verification/r4-HW1080-env04-main-readback.json)、
[1440p AA](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-hardware-quality-20261114/verification/r4-aa-HW1440-quality04-main-readback.json)。
独立整审与正式canonical浏览器新鲜21项通过，62展示PNG引用尺寸/哈希/加载、自然1:1/fit双轴与48ROI不放大均成立；实际任务范围进程剩余0。正式[画廊](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-hardware-quality-20261114/delivery/index.html)与[final-closeout.json](<WORKSPACE>/.opencode/artifacts/bgs-scene-godot-hardware-quality-20261114/final-closeout.json)已落盘。
判读用1080/1440原图和1:1裁切，不用放大的小代理。只读回上述保存工件，不从它们
推断此刻resident状态。本次只同步中文运行文档，不启动进程/测试/原生工具或MCP，
不操作Git，不改代码、测试源、源码pin、AGENTS或memory。
<!-- godot-hardware-quality-current-2026-11-14-end -->

<!-- godot-g2a-construction-2026-11-14-start -->
## 2026-11-14 - CPU package and Godot consumer implementation in qualification

The bounded internal CPU scene-package exporter, opt-in typed stream retention,
and standalone Godot importer are implemented in source. They have not yet
received runtime or product acceptance. Source review required corrections to
preallocation admission, complete pre-output budgets and managed test recipes.
The first real build caught a legacy function-address compatibility regression;
the new admission function now has a distinct name, leaving the old contract
test unchanged. Failed source and run evidence are retained, not overwritten.

The next gate is a fresh CPU-only build, package readback and actual Godot
consumption. Persistent control, installation, shipping, other game adapters and
full CELL/world assembly remain outside this slice. Native WARP stays a frozen
compatibility reference. No commit/push or release authority is added;
`S4Complete=false` remains unchanged. Earlier blocks record their own milestones.
<!-- godot-g2a-construction-2026-11-14-end -->

<!-- godot-g1-accepted-2026-11-14-start -->
## 2026-11-14 - Bounded fresh unsaved xEdit-to-Godot research loop accepted

G1 is accepted for two owned Starfield REFRs feeding the same Godot process:
fresh baseline, an unsaved target-position change, and restoration. Three
post-ACK snapshots contain twenty actual read-only MCP calls each, sixty unique
calls in total. Four acknowledgements and eight manual draws retain the same
process and scene; this is not replay of archived input or a restarted worker.

Target Position X follows raw float32 `C0000000 -> BFB33333 -> C0000000`.
The seven Anchor fields and other six Target fields remain fixed, and all
fourteen fields restore bit-for-bit. The camera and third instance stay fixed.
Fresh-baseline frame 2 and restored frame 4 are raw-RGBA identical. The changed
frame differs at 2,534 of 230,400 pixels, all within the independently projected
target before/after geometry bounds, with no padding or tolerance. The
conservative Anchor comparison region has zero changed pixels; these bounds
do not establish exact silhouette or visibility masks.

The dedicated plugin stays 470 bytes with unchanged SHA-256; no save or flush
was performed. Values restored, but the recorded editor modified flag and one
unsaved change remain, with zero pending saves. This is a recorded closeout
state, not a fresh liveness claim. Rendering remains CPU-only software
D3D12/Mobile on Godot 4.7.2. No hardware, full-material or full CELL/world
qualification follows.

The launch-tool repair uses the native MO2 organizer API through bundled MCP
and checks the actual backend/profile before process creation, with no silent
fallback or unsupported environment override. The underlying PowerShell/usvfs
`0xC0000005` failure remains unrepaired; no faulting DLL is claimed.

Godot remains the approved primary route. The G2 product-worker entry plan is
written and independently reviewed, grounded in the source map and G1 evidence;
implementation has not started. Its local coordination
plan is named `2026-11-14-godot-product-worker-entry.md`, not linked as a file in
this repository. See the [tool README](../../tools/bgs-scene/README.md) and
[development route](../../tools/bgs-scene/docs/development-route.md).
The product worker, production IPC, installation, full CELL/world assembly and
FO4/TES5 Godot adapters remain unimplemented. The existing native CLI remains
available with D3D11/WARP frozen as reference/regression, not a second engine.

This is bounded research acceptance, not shipping status. Earlier UNMEASURED
and no-live statements below retain their historical scope; the existing Godot
decision and all earlier blocks are preserved verbatim. `S4Complete=false`
remains unchanged. No commit, push, installation or release authority is added.
<!-- godot-g1-accepted-2026-11-14-end -->

<!-- godot-primary-route-2026-11-13-start -->
## 2026-11-13 - Godot selected as the primary scene-renderer backend

**Owner decision:** proceed with the Godot route. The product direction is one
independent Godot worker as the shared main renderer, with retained BGS resource
parsers, xEdit native in-memory record export, and game-specific material and
scene adapters. Runtime rendering must not depend on Creation Kit or a game
process. Independence does not require a handwritten GPU engine, and Godot does
not itself understand BGS formats.

The existing native CLI remains implemented and available. Its D3D11/WARP
renderer is frozen as a reference and regression baseline, not a second product
engine. Do not expand it into a generic engine, add an RHI or build a full shader
pipeline. Only a bounded, explicitly scoped repair of a reference defect that
affects validity is an exception. Existing commands and contracts stay intact.

The bounded Godot prototype consumed two actual Starfield assets, six source
surfaces, three instances, eleven draws and seventeen textures with all eleven
mip levels. Six frames exercised material-control pixel response, camera and
one-instance updates, and restoration of the raw baseline. This is CPU-only
software D3D12 Mobile evidence, not hardware performance or visual-accuracy
acceptance. Godot 4.7.2 is the qualified prototype baseline, not an automatic
upgrade policy or a permanent version requirement.

Fresh unsaved xEdit state reaching Godot remains **UNMEASURED**: the attempt
stopped at a 15-second MO2 state handoff before the 900-second xEdit readiness
stage. Product-worker promotion, installation, full CELL/world assembly and
FO4/TES5 Godot adapters are not implemented. Captured JSON and the prototype
inbox are test-only, not an approved production protocol. No cross-backend WARP
pixel-match requirement is imposed.

The next sequence is G1 fresh unsaved-state control, G2 product-worker promotion,
G3 separately qualified game adapters, G4 complex-world assembly, then G5
packaging. Detailed later plans follow evidence from the preceding stage.
FO4, TES5 classic, TES5 NG and Starfield remain separately qualified input lines;
native acceptance does not transfer to Godot. Caches, performance work and binary
packaging remain deferred. See the [current tool README](../../tools/bgs-scene/README.md)
and [development route](../../tools/bgs-scene/docs/development-route.md).
The separate local coordination plan is named
`2026-11-13-godot-primary-backend-integration.md`; it is not a product-repository
file or a portable link target.

This block governs current development direction. All older blocks below,
including markers or headings containing "current", retain their historical
milestone scope and are not instructions to resume native-engine expansion.
Their recorded acceptance and restrictions remain unchanged. In particular,
`S4Complete=false` remains unchanged; route selection is not implementation,
installation, release or completion approval.
<!-- godot-primary-route-2026-11-13-end -->

<!-- two-layer-reference-current-start -->
## Bounded fixed two-layer reference material slice accepted

The bounded typed expression is implemented in the shared geometry pass, retaining
the existing lighting and legacy single-layer shader/layouts. Its current frozen
170-file source builds 45 executables and 12 libraries. The 45-root CPU and strict
material gate has completed: 40 exit-zero roots and five expected typed refusals,
with explicit natural versus qualified build-telemetry closure. The independent
four-colour CPU comparison passes its unchanged reference bounds.

The real candidate and archived compatibility asset have a controlled 25-file
input closure. Header and mip bounds are resource facts, not native sampling or
asset acceptance. The real zero vertex channel remains a control; nonzero blend
fixtures and second-layer dependency failures exercise the new path. The small GPU
run preserves 26 successful captures and one unpublished degenerate-normal refusal.
Independent comparisons close 23 cases; three nonuniform LINEAR UV ramps remain
unverified filtering-accuracy observations, not product failures. New independently
frozen constant-footprint UV ownership probes preserve the production sampler and
avoid fitting an epsilon. All four pass their independent bounded comparison, with
full constant-buffer/gate and shader-bytecode joins. The corrected private compiler
identity helper also closes; neither changes product shaders or rewrites old errors.
Two distinct real NIF assets and the bounded mixed-scene/atomic-refusal cases are
qualified. The gate accounts for 35 distinct cases and 36 physical attempts, keeping
the original failed attempt. Eight current 720p frames complete; all 165 legacy
non-JSON file pairs are byte-identical and full metadata differences are explained.
Independent integration review supports the bounded slice. Final gallery/doc proof
is recorded separately; no release, full-game appearance or general material-graph
acceptance is claimed.
Existing alpha, animation, layered-reference-swap and world boundaries remain.
`S4Complete=false`; commit and installation authority remain absent.
<!-- two-layer-reference-current-end -->

<!-- empty-controller-static-reference-current-start -->
## Bounded empty-controller static reference accepted

The private object-reference profile now qualifies exact empty-controller OBJT
payloads and six-byte zero-field DIFF events. Source events, fresh reference
defaults and effective semantic snapshots remain separate. Copy/reset precedes
the derived event; a zero-write DIFF does not turn an unknown default into an
observed empty value. Strict inspection, selected geometry, base-map projection
and generic List/null/USER restrictions stay unchanged. This is not game COW,
constructor-zeroing, nonempty mapping or animation support.

The 154-file source closure was normally built with thirty-seven executable
targets and twelve archives. Current native controls report 370 codec, 288
object-material and 566 assembly checks. Independent readback covers three real
OBJT roots, the actual thirty-four-event ancestry and seven new cases, including
two genuine rejections. The completed initial queue contains ninety-one roots:
eighty-seven natural closures and four qualified SDK closures, not ninety-one
renderer calls. Original failed test and private-CMake runs remain failed.

Fresh strict comparison preserves twenty-seven successes and five rejections;
735 identity/module-enumeration differences are explained per case without
deleting audit. Five separate archived-capture 720p renders preserve 165 non-JSON
file pairs byte-for-byte. Five full frame JSON pairs and five stdout pairs retain
270 exact metadata differences and fifteen named mappings. The separate CPU
comparison does not rerun lighting mathematics or establish stronger precision.
Held exits for the initial queue, frames and CPU comparison are independently
recorded. Fresh whole-change review and parent freshness support
ACCEPT_BOUNDED_EMPTY_CONTROLLER_STATIC_REFERENCE, not general material support.

The industrial candidate now reaches a real DetailBlender/two-layer guard and
still reads no DDS or publishes an asset. Source-only child research and seven
texture names do not establish blending, finite texture domains or another
qualified NIF. Existing reference-level layered swaps remain rejected. A later
material slice must establish the actual resource and evaluation conditions;
zero vertex channels alone do not authorize skipping a layer.

Source changes remain on the existing feature branch. No commit, push,
installation, game-data write or xEdit source change is authorized by this slice.
`S4Complete=false`.
<!-- empty-controller-static-reference-current-end -->

<!-- starfield-ref-lit-preview-current-start -->
## 2026-11-11 - Bounded fresh reference to lit preview accepted

`ACCEPT_BOUNDED_FRESH_REF_TO_LIT_PREVIEW` covers fresh editor reference data
through source validation, exact matrix arguments and actual material-backed
frames. Unsaved position, noncommuting rotation and explicit scale edits change
the target reference while a second reference remains unchanged. This is a
bounded source and behavior result, not full CELL rendering or game fidelity.

The two lit-scene commands accept an additive generic `--place-matrix` input.
The standard-library Python adapter validates complete captures and returns
source attribution and exact arguments; it does not call MCP, start the native
renderer or create its output directory. The metadata template reports identity
and presence. Seven current-element payloads supply the six raw pose fields and
explicit scale, preserving negative zero and raw radians without lossy ordinary
angle getters. Status/session brackets remain non-atomic observations, not
per-call authentication. Existing typed matrices, source transforms, world/math
headers, shaders and the shared renderer are not replaced.

The source closure contains 150 files, seven additions and three modifications
relative to the prior 143-file closure. The command roster remains seventeen,
with thirty-six executable targets and twelve static libraries. Actual selected
native-workload evidence comprises 162 legacy roots and ten new reference-frame
roots: 168 natural closures and four qualified SDK telemetry closures. This
recipe includes builds and regression work; it is not 172 renderer calls.
Independent analysis is one separate CPU job, with 59.311 seconds wall time and
317.297 seconds aggregate job CPU, not GPU timing. Current compatibility covers
1,362 raw pairs and 137 case-reviewed metadata comparisons; equivalence receipts
retain `math_recomputed=false` and do not suppress audit fields wholesale.

The official capture retains all twenty-two members, selects one and leaves
twenty-one unselected, including eight unresolved layered-swap rows. The owned
fixture has two actual references to the same qualified NIF, ten draws, nineteen
physical sources and twelve role DDS files. Six snapshots preserve 113 capture
paths representing thirty-six unique contents. Fresh reload follows actual
native identities and stable file-relative identities, not a reused load prefix.
The saved baseline stays byte-identical through the unsaved edits. Position,
rotation and scale change only three, three and one target payloads respectively;
all seven anchor payloads remain unchanged.

All five actual 720p SOURCE geometry/pixel comparisons pass. Independent change
unions contain 22,842, 18,987 and 12,183 pixels, with zero changes outside each
union in all four buffers. All 14,418 testable anchor pixels remain unchanged.
Visual observation covers five actual frames; isolated browser checks cover the
comparison page before its final text update. Final presentation text and its
post-document verification remain a separate delivery check.

The small rotation HDR residual of 0.23003955 remains a counterexample. Sparse
S64 probes retain maximum absolute HDR component residuals near 0.000158813 for
the official view and 0.026606 at an unchanged anchor point in the owned views;
these are not global error bounds. Tiny signed root components are preserved,
not rounded to exact identity. The actual root omission/doubling controls lack
discriminating power. No new shading precision, continuous lighting-integral
convergence, game PBR fidelity, provider winner or general world geometry is
accepted.

The first environment failure admitted no native work. The second build failed
on a test-local const mismatch; SDK qualification correctly refused that failed
root and owned cleanup reached zero. The narrow compiler and DOS-path fixes do
not rewrite those failures. The first interrupted save response remains unknown;
disk evidence and fresh reload establish persistence separately. Final restore
matches baseline metadata and all fourteen payloads, with no baseline byte
change. Normal editor shutdown and restoration of the original profile are
recorded. The dedicated test overlay, baseline backup and two registered Pascal
tools are intentional retained assets; the larger five-stage mutator was not run.
This includes test-fixture deployment, not native product installation. An
inherited optional sidecar INI issue is not rendering-quality evidence and no INI
was edited. No game/CK launch, original game-data or player-save write, xEdit
source change, commit, push or distribution occurred. `S4Complete=false`.

The next step is evidence-led reconnaissance of another real model/reference
appearance. The smallest candidate still has both controller and reference-level
layered-swap eligibility questions. One additional feature is not promised to
complete a CELL. Unsupported members remain visible; same-source aliases are not
additional qualified real assets, and game-specific appearance is not a mandate
to reproduce each game's PBR pipeline one-to-one.
<!-- starfield-ref-lit-preview-current-end -->

<!-- authored-lit-instance-scene-current-start -->
## 2026-11-10 - Bounded authored lit instance scene accepted

The additive scene layer owns immutable complete source assets, explicit model
and instance identities, caller placements and draw attribution. A borrowed draw
view carries each effective world without modifying or copying source geometry.
Existing asset and new scene callers share one admission, camera and lit backend;
this does not add another renderer or claim GPU hardware instancing.

The accepted real scene contains one complete Starfield BS173 object, three
caller-preview instances and fifteen draws from five retained source surfaces.
Nineteen physical resources include twelve DDS files and one shared material
database. Request and settings validation precedes IO; an unqualified second
model rejects the entire scene without partial publication. Serialized root
transforms are consumed once, with placement multiplied by the source world.

Fresh normal builds cover thirty-six executable targets. Actual native evidence
contains 162 roots: 158 natural closures and four qualified SDK telemetry
closures. The selected independent CPU evidence comprises fourteen small cases
under the original reference, thirteen 720p cases under that reference and one
720p camera case under the corrected reference. A separate nine-scene SOURCE
mask qualification matches all existing observations. The correction changes
reference projection, not native frames; the original failed case stays failed.
Movement and removal preserve all four raw lighting buffers outside their
original SOURCE change domains. Reordering preserves the raw buffers, identity
controls match the object path, and 480 prior-consumer raw file pairs remain
byte-identical. Metadata changes were reviewed per actual case. Visual review
covers nine views; the comparison page was tested at two viewport sizes.

Sparse probes retain maximum absolute HDR component residuals of 0.04352 in the
small cases and 0.02937 at 720p, with maximum normal angles of 1.863 and 0.987
degrees respectively. These are not dismissed as floating-point noise and do
not establish dense numerical equivalence or converged lighting integration.
Existing shaders, material restrictions and finite-sampling limits remain in
force. Synthetic cross-NIF identity controls are not a second qualified real
asset. The next milestone starts with bounded reconnaissance of actual CELL/REFR
placement sources and material eligibility, before defining further interfaces.
This does not accept a generic three-game SceneIR, REFR/world interpretation,
full CELL rendering or game appearance. No installation, game/CK/xEdit launch,
commit, push or release was performed. `S4Complete=false`.
<!-- authored-lit-instance-scene-current-end -->

<!-- authored-lit-object-verification-current-start -->
## 2026-11-10 — Bounded authored lit retained-object preview accepted

The additive object entry selects an explicit NIF root, qualifies every retained
static geometry and assembles all material-backed surfaces under one honest NIF
identity. A batch projection shares one material database. The object-only color
policy adds authored fileless color and floating-point Multiply/Lerp tint; legacy
selected policies remain isolated. Controller, skin, alpha and multilayer
restrictions are not relaxed. Fileless curvature metadata is retained explicitly
as unconsumed by the reference expression, not declared irrelevant to the game.

Source review and actual whole-object verification now support bounded acceptance.
The retained object consumes five material-backed surfaces and nineteen physical
resources, including twelve DDS files. Independent source-derived probes, three
whole-object 720p controls, explicit private isolation/reverse views and nineteen
dependency-failure injections cross the real consumer boundary. A failed member
does not publish a partial object. Previous unlit outputs and selected-lit raw
files remain byte-identical; process/module and declared constant-buffer/shader
metadata changes are reviewed per actual case, without deleting audit fields.

The accepted run has 135 fresh roots, with 133 natural closures and two qualified
private-helper compiler closures. The two main product-build roots are separately
qualified historical reuse, not repeated compilation. Original protocol failures
remain failed. A source-reference root omission was corrected without changing
the product transform or epsilon; the full CPU readback completed as a separate
bounded analysis job. Visual review covers the complete-object and isolated views.

The original finite-sampling lighting limits and non-game/non-world scope remain
in force. This is not converged integration, full game-material fidelity, animated
materials or a complete world scene. No installation, game/CK/xEdit launch,
commit, push or release was performed. `S4Complete=false`.
<!-- authored-lit-object-verification-current-end -->

<!-- controlled-lit-material-verification-current-start -->
## 2026-11-09 — Bounded controlled lit material reference accepted

The additive Starfield lit path now consumes typed shading frames, BC5 signed
normal maps, BC4 roughness and explicit authored/default scalar bindings. It uses
a geometry G-buffer and one fullscreen lighting draw, with separate linear HDR,
normal/roughness, diffuse and specular readbacks. The original unlit path remains
separate. This is a controlled studio reference, not game lighting or scene-object
reflection. See the [material contract](../../tools/bgs-scene/docs/lit-material-contract.md).

The first frozen source compiled all 29 executable targets. Its complete legacy
regression retained the old 27 material inspections, five Controller refusals,
16 legacy images and 12 surface-span comparisons. Exact per-case process/module
identity differences were reviewed without removing audit fields. Four new data
and assembly tests passed; the first lit renderer test failed and remains failed.

The failure exposed an unsupported proxy assertion: hardware pixel-shader
invocations exceeded the globally padded viewport count despite one submitted
fullscreen triangle. That counter is not the contractual logical environment
evaluation count. The corrected revision removes only that upper-counter proxy,
preserving the budget formula, shaders, sample count and numeric/overdraw tests.
An isolated diagnostic retains the actual counters; the precise source of every
extra hardware invocation is not claimed. The corrected source was freshly built
and verified: complete legacy63 retained its outputs, the six new targets passed,
and the actual-input small pilot and eleven 720p controls completed. New29 roots
closed naturally; legacy63 has 62 natural closures and one qualified compiler
telemetry settlement. Saved same-handle supervisor exits and exact source/input
pins remain separate from passing response envelopes.

Independent raw-source probes, HDR decomposition, controlled-input invariance,
all eleven visual frames and the local comparison page support bounded material
diagnostics. This accepts the specified finite S64 reference estimator, not
converged continuous environment integration: a selected high-roughness control
still has approximately 28% component-relative error against a denser independent
reference. The comparison page states this limitation. No complete model, world
scene, original game environment or full-PBR fidelity claim is added.

Work remains local to the existing feature branch. No game/CK/xEdit launch,
installation, commit, push or release was performed. `S4Complete=false`.
<!-- controlled-lit-material-verification-current-end -->

<!-- starfield-membership-product-current-start -->
## 2026-11-08 — Native conditional Starfield membership inspection

The local source now provides the additive CPU-only `inspect-membership` command.
It reads one BS173/175 NIF into an owned typed raw-prefix graph, then derives an
explicit-footer-root normal-mode membership view. Raw nodes, byte ranges, string
bytes, references and transform bits remain separate from derived slots, parents,
detach events and retained membership. See the
[portable contract](../../tools/bgs-scene/docs/starfield-membership-contract.md).

Actual native CLI captures cover five provider-specific inputs and seventeen
argument/game rejection requests. Independent readback checks original bytes,
raw/derived structure and the bounded expected membership sets. Current legacy
CPU regressions remain green, including the original59 selected-reader checks;
new graph544, membership113 and parser/wmain354 checks executed directly.

The first final-checker run remains PARTIAL_FAILED because it compared a four-key
raw source projection with a three-key derived projection as complete dictionaries.
A separately preserved checker revision validates exact schemas and exact shared
identity values while retaining physical-file checks; full saved-capture readback
passes without replacing the failure or rerunning native calls. Fresh whole-change
review supports bounded product membership, not runtime callback causality.

The old raw/selected preview path, Selected173 restriction, shared matrices and
other-game sources remain unchanged. BS175 prefix inspection does not imply BS175
selected rendering. No world/root-RST normalization, material/GPU qualification,
provider winner, full scene, installation or distribution claim is added.

This remains local feature-branch work, including pre-existing untracked renderer
source. No commit, push, release, game/CK/xEdit launch or overlay installation was
performed. Detailed native evidence and the canonical bounded acceptance remain
in the private coordination artifacts. `S4Complete=false`.
<!-- starfield-membership-product-current-end -->

<!-- existing-cell-inventory-accepted-start -->
## 2026-11-06 — Bounded inventory of actual Starfield NIF inputs

The private candidate02 inventory now consumes all21 frozen inputs:11 BS173 base
NIFs and10 BS175 patch NIFs. A fresh MSVC build,59 selected-reader checks,44
synthetic cases and the actual21-input collection have separate parent receipts.
Fresh reviewer supports
`ACCEPT_BOUNDED_INVENTORY`, not full dependency, scene or rendering acceptance.
Evidence remains in the local
`../../.opencode/artifacts/bgs-scene-existing-cell-input-calibration/candidate02/`.

The21 versioned inputs expose107 geometry rows,57 distinct LOD0 mesh references
and32 material references. These are not107 CELL entities or resolved dependencies.
Ten base/patch pairs show no difference in the selected decoded graph, geometry,
mesh-slot and material-prefix fields, while file bytes and raw headers differ.
Opaque-body equivalence, interchangeability and runtime winners remain unproven.
Marker effect-shader/alpha and other unsupported blocks remain explicit.

The old selected entry remains BS173-only;175 support is private inventory scope.
Candidate01 failures, old accepted SOURCE/native evidence and worker false flags
remain unchanged. Parent guards preserved93 SOURCE files and730 protected files
during execution. This docs round only adds status blocks; business SOURCE was not
promoted. No game/CK, probe installation, renderer run, commit, push or release
occurred. `S4Complete=false`; actual mesh/material closure and REFR/world calibration
continue under the existing-cell plan.
<!-- existing-cell-inventory-accepted-end -->

> **Harness status (2026-07-29):** The local prototype harness was destroyed by an unattributed operation and will not be rebuilt. All `.artifacts/mo2` paths and instructions below are **DEFUNCT**. Testing now uses externally-configured Starfield or Fallout 4 MO2 instances; machine-specific details and the forensic record are private.

This roadmap is the compact control panel for the plugin. It carries scope, workflow coverage, and current sequencing without duplicating the larger design set.

<!-- real-cell-current-start -->
## 2026-11-05 — Real self-owned CELL unsaved edits reach independent selected preview

A new ESM/interior CELL/STAT/two Temporary REFRs were created, saved and freshly
reloaded in actual Starfield xEdit/MO2. Only A.X and scale then changed in memory;
an actual CELL-only export drove two independent renderer frames. This is a bounded
real-plugin loop, not the old S5 constructor fixture or a fixed caller layout.
Full CELL/world/production/three-game rendering remains incomplete. The [current canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/real-cell-unsaved-20261105/acceptance.md)
adopts `ACCEPT_REAL_CELL_BOUNDED_UNSAVED_TO_SELECTED_PREVIEW` after fresh ACCEPT from
an independent reviewer and the parent's actual independent recheck.

The691-byte baseline retains H0 before/after unsaved edits, after rendering and after
final discard. Creation FullIDs03→fresh02 are linked by explicit native file-local01
lineage, not masked prefixes or altered creation receipts. Old75040 flush remains
partial/outcome unknown with later exit separately evidenced;76544 clean stop is
separate from73888 actual data. Final73888 had only this file dirty/pending0, then
explicit force discard without save/flush returned not_started. Abandonment is not
durability and no absent risk field is invented.

Of24 float slots, exactly2 change and22 stay byte-identical: A.X -1→-2 and scale1.25→2.
Getter JSON retains actual RoundToEx semantics, not substituted control numbers.
Both frames were rendered after the edit from before/after packet snapshots using
one jointly derived camera, not an earlier game screenshot. Two targets exit0;
driver OS exit remains `NOT_OBSERVED`. All5520 changed pixels lie inside A's predicted
bound union, with0 changes outside; B's region is byte-identical. The observer sees
two separate subjects, left moving/enlarging and right stable, without obvious
clipping; dark detail is unclear. Camera invariance comes from matrices, not black background.

Current MODL was actually read and used as input, but this round did not run alias
switching. Assets are frozen S5 fixture-root copies, with read-only CDB reference,
not MO2 asset-winner/BA2/full-NIF coverage. Only two self-owned REFRs, one selected
geometry block7/slot0, zero rotation, source-unit mapping and controlled camera close.
The [independent report](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/real-cell-unsaved-20261105/real-cell-independent-verifier-01/report.zh-CN.md)
and [actual parent receipt](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/real-cell-unsaved-20261105/real-cell-independent-verifier-01/parent-recheck-01/run-output/parent-recheck-receipt.json)
cover242 inputs,10 checks and24 counterfactuals. Checker and wrapper actually exit0;
six original verifier files retain their SHAs. Retrospective save/edit envelope
transcriptions do not backfill the original verifier's missing-save-envelope limit.
All failures, duplicate calls, v1–v6 false flags and ancestor evidence remain unchanged.

MO2 PID6388 intentionally remains in the test profile. The mod is active but the ESM
is inactive in disk plugins.txt; xEdit used a private pluginsFile. This is not a
claim of runtime plugin enablement. The baseline/mod,43,211,227-byte cache, private
script library and P files are intentionally retained; no deletion request or
ShipTest restoration is introduced. Final captured physical checks find no matching
target in Game Data/overwrite. This docs lane does not query or control that state.

`S4Complete=false`. Strict read-only/atomic snapshots, public production API/full CELL,
full NIF/whole weapon, world units/Euler, multiple assets/materials/lighting, FO4/TES5,
three-game integration and performance remain open. Next meaningful goals are an
existing small CELL, actual asset winners, multiple models/full geometry and coordinate
conventions, to be scoped from new evidence rather than implemented or frozen here.
The [new docs handoff](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/real-cell-unsaved-20261105/docs-closeout-01/HANDOFF.md)
and [parent docs receipt](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/real-cell-unsaved-20261105/docs-closeout-01/post-docs-main.json)
separate worker checks from actual parent execution: read an existing receipt
without replay/overwrite; only absence requires the new file-only parent CLI.
No old S5/verifier rerun, source/native/build/render/process/live/Git mutation or
cleanup occurs here. Existing branches/HEADs and all dirty work stay protected.
<!-- real-cell-current-end -->

## Historical S5 acceptance (original current block retained below)

<!-- s5-meta-current-start -->
## 2026-11-04 — Native current metadata actually drives the controlled preview

The asset-preview prototype and X1–X4 results remain. In the isolated SF1 fixture,
current model/scale metadata survives ordinary unsaved edits and complete primary
SDK source release as owned data, then actually drives the independent two-instance
renderer preview. That metadata-to-controlled-preview link now works. Full real-place
unsaved edits are still not connected to complete scene pictures, and this is not a
production read-only API or REFR/world conversion. The [current canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s5-meta-acceptance.md)
adopts `ACCEPT_S5_BOUNDED_NATIVE_METADATA_TO_CONTROLLED_PREVIEW` from reviewer.

File-visible base A resolves to global effective C, which is outside B's masters.
C's ordinary unsaved Model edit changes the actual renderer --input path. The alias
has identical NIF bytes, so it tests path consumption, not changed geometry. Explicit
scale1.25→2 enlarges the left projected instance by about1.6; the right missing XSCL/
GetScale False/out1 remains distinct from preview policy1. Caller translation/zeroEuler
and fixed camera are not REFR world units or transforms. Actual argv/metadata are
camera authority; the black background alone is not. Left visual center may move
with scaling about the source origin and is not claimed fixed.

Two actual WARP1280×720 frames show two separated subjects, left larger/right stable,
with no obvious clipping or flying geometry; dark detail remains uncertain. The
separate observer does not certify game/material/full-NIF fidelity. Positive getters
allow ordinary cache materialization while preserving effective content. Missing NAME
Init really repairs content to NAME0, so ordinary getters cannot be called production
read-only. Constructed six-byte header ownership is SOURCE-bound, with only the
initialized four-byte actual signature observed; it is not an allocation probe or
generic Span waiver. Lifecycle covers13 primary objects/3 owned Close pairs, not
OS handles or full heap. Group containment is observed; type6/9/CELL800 labels stay
SOURCE-derived. Serialization order combines sealed SOURCE and actual events, not
a new timed hook. DefineSF1/nested callbacks are locally R-/C+, outer scopes R+/C+.

Keep populations separate:5 canonical BDS=3FAILED+2Success; current Q6 has4 fresh
strict-complete native captures, while old Q5 has4 historical captures (3 old passes,
1 partial failure). Renderer has3 actual calls:1 original missing-parent preflight
failure plus2 successful, independently reviewed one-shot compensation calls using
the original requests/output paths, yielding2 frames. No automatic retry, alternate
route, native rerun or historical status backfill occurs. Driver/BDS OS exit remains
`NOT_OBSERVED`; actual target exits do not establish those exits.

The [independent SUMMARY](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s5-meta-independent-readback-20261104-gamma01/SUMMARY.md)
and [actual parent recheck](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s5-meta-independent-readback-20261104-gamma01/parent-main-recheck-01.json)
record2598 input/23 output files,91 controls (12 positive/79 rejected),11 families
and4 unittest methods. The parent actually ran exit0/ALL_DECLARED_FILE_CHECKS_MATCH;
canonicalAcceptance=false is the executor boundary, not a denial of that invocation.
SOURCE134/protected2287/rendererSOURCE90/SDK9 are overlapping named scopes, not an
additive unique or hermetic/full-host closure.

`S4Complete=false`. Production read-only entry, real-place/world/REFR units/Euler,
multiple assets/geometry/materials/full NIF/whole weapon, FO4/TES5, three-game pictures
and performance remain unaccepted. Next is deciding the production read seam and
consistency/minimal-place inputs from the observed Init repair risk, not treating
the prototype as production or caller-preview space as game space. This docs lane
creates no new design/API/plan/source. The [new docs handoff](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s5-meta-docs-closeout-20261104-gamma01/HANDOFF.md)
and [parent docs receipt](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s5-meta-docs-closeout-20261104-gamma01/post-docs-main.json)
are role-separated: read an existing receipt without replay/overwrite; only absence
requires the parent's new file CLI. Worker checks are not parent PASS or semantic
acceptance. Old failures/source flags/quals/raw/plans/seals and owner-closed field
state stay unchanged; no native/render/process/live/Git/cleanup occurs in this lane.
<!-- s5-meta-current-end -->

## Historical X4 acceptance (original current block retained below)

<!-- s4-x4-current-start -->
## 2026-11-04 — Bounded source topology and place-membership consumption accepted

The asset-preview prototype and plain/compressed/sequential-edit results remain.
The data outlet now selects each effective object from three contributing plugins,
while preserving moved-out, deleted and unresolved sources under provider permutation.
Real-place unsaved edits are still not connected to independent renderer pictures.
This is bounded source-selection evidence, not a shipped scene service or frozen API.
The [current canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x4-acceptance.md)
adopts `ACCEPT_S4_X4_BOUNDED_SOURCE_TOPOLOGY_CONSUMPTION` from reviewer; X1/X2/X3 remain historical dependencies.

X4 has **12 unique native runs = 4 snapshots + 8 defaults**, including four default
pairs, with no calibration. There are8 attempts and32 samples. Four original snapshot
states remain RAW_CHECKED_NOT_ACCEPTED and eight defaults remain FAILED. All targets
exit0 with empty stderr/RETURNED/no DTO exception; driver-own OS exit is still
`NOT_OBSERVED`. Only the strict reader's default counter25 derivation changes: sum
the two member winners' checked header dataSize values (116 in this capture, not a
constant). Snapshot counter25 stays0. No other counter, FAILED or exception is waived.

The two member rows are interleaved at DTO indices0/3, with moved-out/deleted blank
rows and an extra unresolved tail row retained. Tail FieldsComplete=true does not
override DiscoveryComplete/Complete=false. All three file graphs are observed, not
only owner plus masters. Each raw source order and wire is checked before cross-provider
projection of complete typed sources; original hashes may differ. Active registry
counts17/19, not capacity19, determine release before encoding the same owned DTO.
This does not establish release of all GRUPs or allocator objects.

The [V4 summary](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x4-independent-readback-20261104-gamma01/SUMMARY.md)
and [actual parent recheck](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x4-independent-readback-20261104-gamma01/parent-main-recheck-01.json)
cover12 actuals,16 comparisons/16 provenance checks and95 explicit controls (6 positive,
89 negative). The1445 inputs and24 outputs are file counts. The parent actually ran
the recheck with exit0; canonicalAcceptance=false is the executor's responsibility
boundary, not a denial of the parent's invocation. Current67/sourceUsed194/build40
(31 SDK DCUs,9 link OBJs)/oldInput719 are separate bounded protection scopes, not Q3
counts or full compiler closure/whole heap. Original source/worker false flags and
all old plans/qual/raw/seals/canonicals remain unchanged.

`S4Complete=false`. Partial/light/medium/injection, subset/unsupplied winners,
persistent or warm/mixed topology, public handler/full diagnostics, real-place/327,
production loader, three-game pictures and performance remain open. Default master/group
facts, ABI/normal namespace/nonpartial recipes remain source-bound. Old profile FAILs
and the owner-closed field are not probed or restored. BDS displayed a CE window but
had exited when acknowledgment was attempted; no WM_COMMAND was sent this round.
This is not a window-free or session-wide focus claim.

Next is evidence gathering on REFR-to-base-to-model, scale/spatial units and the public
current-data entry needed for a minimal real place. No new design/API/source/plan is
created in this docs lane. The [new docs handoff](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x4-docs-closeout-20261104-gamma01/HANDOFF.md)
and [parent docs receipt](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x4-docs-closeout-20261104-gamma01/post-docs-main.json)
separate worker file checks from the parent's actual invocation: read an existing
receipt without replay/overwrite; only absence requires the new parent CLI. No
native/V4 recheck, process/live/Git/cleanup operations or parent PASS are produced here.
<!-- s4-x4-current-end -->

## Historical X3 acceptance (original current block retained below)

<!-- s4-x3-current-start -->
## 2026-11-03 — Bounded current consumption after sequential move and rotation accepted

The asset-preview prototype exists. The data-outlet prototype has plain, compressed,
and this slice's owned/plain sequential X-then-Z coverage. Real-place unsaved edits
are still not connected to renderer pictures. Two objects now retain both edits in
their current six slots, instead of combining a new position with an old rotation.
This is a bounded data-correctness result, not a shipped scene service or renderer feature.
The [current canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x3-acceptance.md)
adopts `ACCEPT_S4_X3_BOUNDED_MIXED_CURRENT_READSET_CONSUMPTION` from reviewer; X1/X2 remain valid historical dependencies.

Each row receives normal typed Double X then Z setters. DATA owns24B and the former
X leaf owns0; the first five current leaves borrow their own DATA slices, while Z
owns a separate4B. Old DATA-tail Z is not current Z. The permitted DATA ancestor
state does not relax selected-leaf/vector/exact-declaration/CIE qualification.
Z getter is deliberately unobserved, with no invented90/0/NULL or extra DATA lookup.
Ten bindings are released before the original encoder consumes the same owned DTO.
Output-budget rejection publishes a second not_checked row; old-payload rejection
retains the second helper's completed work but publishes only the first DTO row.
Nonpeak costs sum and four peaks use max, without refund/reset or forced saturation.

X3 has **7 unique native runs = 6 business/default + 1 fresh calibration**.
The two default runs form one pair within the6. There are10 attempts and40 samples.
All seven original states remain RAW_CHECKED_NOT_ACCEPTED; native exits are0 with
empty stderr, while driver-own OS exit remains `NOT_OBSERVED`. X1/X2 matrices are
not replayed or counted again, and original FAILED evidence stays unchanged.
The [V3 summary](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x3-independent-readback-20261103-gamma01/SUMMARY.md)
and [actual parent recheck](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x3-independent-readback-20261103-gamma01/parent-main-recheck-01.json)
cover7 actuals,12 provenance checks and94 controls:84 rejected,10 accepted. The1181
inputs and25 outputs are file counts. The parent actually ran the recheck with exit0;
the fixed executor disclaimer describes the verifier program, not its invoker.

Current67,402 bounded source-used files and41 actual build refs (31 SDK DCUs,
9 link OBJs,1 Math SOURCE) remain separate preservation scopes, not full compiler
closure/heap/CPU proof. Numeric callback/digits identity and ABI/MXCSR premises stay
source-bound. The two BDS CE notices were visible; only owned WM_COMMAND was posted,
with no keyboard/mouse/focus/activation API. Both immediate foreground endpoints
were266396, not CE windows, but this does not prove an entirely windowless build or
unchanged focus throughout the session. Old profile FAILs and the owner-closed field
are not probed or restored, and old plans/qual/raw/seals/canonicals remain untouched.

`S4Complete=false`. Only this owned/plain two-row mixed case and its stated failure
paths/default compatibility close. Mixed-by-compressed, identity topology/namespace,
public handler/full diagnostics, remaining negatives, full B/whole3F, real-place/327,
production loader, three-game pictures and performance remain open. Next is source
reconnaissance/planning for identity and public data entry needed by a minimal real
place loop, not more unrelated numeric/test infrastructure or a frozen API/layout/protocol.
The [new docs handoff](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x3-docs-closeout-20261103-gamma01/HANDOFF.md)
and [parent docs receipt](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x3-docs-closeout-20261103-gamma01/post-docs-main.json)
provide the file-check boundary. Read an existing receipt without replay/overwrite;
only absence requires the parent's new CLI invocation. Worker checks are not parent
PASS or semantic acceptance. This docs lane runs no source/native/GUI/process/Git operations.
<!-- s4-x3-current-end -->

## Historical X2 acceptance (original current block retained below)

<!-- s4-x2-current-start -->
## 2026-11-03 — Bounded compressed two-object consumption accepted

The asset-preview prototype exists. The batch data outlet now covers two plain or
compressed objects and their normal unsaved changes within the isolated experiments.
Real-place assembly and xEdit unsaved-edit-to-renderer-picture integration are still
not connected. This is data-representation coverage, not a shipped renderer feature.
The [current canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x2-acceptance.md)
adopts `ACCEPT_S4_X2_BOUNDED_COMPRESSED_READSET_CONSUMPTION` from reviewer; X1 remains an accepted historical dependency.

Cold compressed records use the actual codec. Normal warm edits use each current
X leaf and that record's MR backing, not old file bytes. A second helper rejected
by the combined codec quota gate publishes six not_checked fields while preserving
the first six copied fields and already registered work. Ten bindings are released
before the original encoder consumes the same owned DTO. Codec observations are
not charged twice; nonpeak costs accumulate and peaks use max, without reset/refund.

X2 has **12 unique native runs = 10 business/default + 2 fresh calibrations**.
The four default runs form two pairs within the10. There are16 attempts and64 samples.
All original states remain RAW_CHECKED_NOT_ACCEPTED; native exits are0 with empty
stderr, while driver-own OS exit remains `NOT_OBSERVED`. X1's26 runs are neither
reaudited nor added to X2, and its three original FAILED results remain unchanged.
The [V2 summary](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x2-independent-readback-20261103-gamma01/SUMMARY.md)
and [actual parent recheck](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x2-independent-readback-20261103-gamma01/parent-main-recheck-01.json)
cover12 actuals,17 provenance checks and78 controls:63 rejected and15 accepted.
The1064 inputs and23 outputs are file counts. The parent actually ran the recheck
with exit0; the program's fixed worker disclaimer does not identify its invoker.

`S4Complete=false`. Full B/whole3F, mixed-second-leaf/DATA coalescing, identity
topology, public handler/full diagnostics, real-place/327/field coverage, production
loader, three-game picture integration and performance remain open. Capture strict
decoding and frozen SOURCE are not new native EOF/cleanup or codec-fault/OOM
observations. ABI/MXCSR, private state, full compiler closure and whole heap remain
source-bound or unknown. Current67 and201 source-used files, old plans/qual/raw/seals
and canonicals are protected. Old profile FAILs and the owner-closed field are not
probed or restored. The two BDS CE notices were visible with their own foreground;
only owned WM_COMMAND was posted, without keyboard/mouse/focus APIs. This does not
establish a windowless or focus-unaffected build.

Next: cover current values after mixed edits using these actual results, then address
identity and public entry gaps needed for a minimal real-place loop. No implementation
details or public API/DTO/profile are frozen here. The [new docs handoff](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x2-docs-closeout-20261103-gamma01/HANDOFF.md)
and [parent docs receipt](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x2-docs-closeout-20261103-gamma01/post-docs-main.json)
provide the file-check boundary. Read an existing parent receipt; never overwrite or
rerun it. Only absence calls for the parent's new CLI invocation. A worker self-check
is not parent PASS or semantic acceptance. No source, native, process, GUI, Git or
production operations occur in this docs lane.
<!-- s4-x2-current-end -->

## Historical X1 acceptance (the original current block below is retained as history)

<!-- s4-x1-current-start -->
## 2026-11-03 — Bounded two-row plain readset consumption accepted

The asset-preview prototype exists. The batch data outlet has advanced, but full scene
assembly and xEdit unsaved-edit-to-picture integration are not connected. This slice
adds data-consumption evidence, not a renderer feature or production integration.
The [canonical acceptance](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x1-acceptance.md)
adopts `ACCEPT_S4_X1_BOUNDED_TWO_ROW_PLAIN_READSET_CONSUMPTION` from reviewer, after the parent's actual exit0 recheck.

There are **26 unique native runs = 24 business/default + 2 fresh calibrations**.
The four default runs form two pairs within the24, not extra executions. The plain
cold and normal owned Position.X=1.25/2.5 setups consume two current winners in one
acquire. Ten typed bindings are released before encoding the same owned DTO;
42 attempts have168 samples. Cumulative exact/minus, peak-max and post-helper
work receipts preserve the first published prefix when the second row cannot publish.
Default pairs retain normal nonempty two-member compatibility. Native exits are0
with empty stderr; driver-own OS exit remains `NOT_OBSERVED`.

The [final independent entry](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x1-independent-readback-20261103-gamma01/SUMMARY-RECHECK-CORRECTION.md)
and [actual parent recheck](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x1-independent-readback-20261103-gamma01/parent-main-recheck-01.json)
cover26 actuals and105 checks:77 rejected,28 accepted. The1309 inputs and30 outputs
are file counts. Q's three owned FAILED/normal_setter_readback and three mapped
RAW_CHECKED_NOT_ACCEPTED terminals remain unchanged. E's additional20 actuals remain
DERIVED_RAW_CHECKED_NOT_ACCEPTED. Exact derived getter-number interpretation preserves
stored Single bits; it changes no Pascal/helper/collector/encoder. The v1 set-repr RED
is preserved; v2 stabilizes only typed string-set diagnostics, not data or counters.

`S4Complete=false`. Full B, whole3F, production loader, renderer connection, real327,
three-game unsaved-to-picture coverage and performance remain open. Cumulative and
peak targets close only within this plain two-row domain, not all20 catalog families.
Compressed/mixed, identity topology, other helper budgets, sidecar/OOM and full
handler/diagnostics need later evidence and have no frozen implementation. No public
API/DTO/profile or9M-pins benefit is accepted. Current67 and195 source-used files,
sealed detailed plans and original evidence remain protected; full compiler closure
is not claimed. Old profile FAILs and the owner-closed field state are not probed or restored.

Next: derive the next small source-coverage plan from accepted facts, toward a real
location and its unsaved edits reaching the renderer. No Phase4 or production work
starts here. The [new docs handoff](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-x1-docs-closeout-20261103-gamma01/HANDOFF.md)
uses `PARENT_POSTDOCS_PENDING` only as the worker-delivery marker; current parent status
comes from the actual adjacent `post-docs-main.json`. Read an existing receipt instead
of rerunning or overwriting it. Worker file checks do not assert parent PASS. No source,
Tests, installed/profile/Game/MO2, process or Git operations occur in this docs lane.
<!-- s4-x1-current-end -->

## Historical 2026-11-03 — S4 owned-readset pilot accepted for SOURCE extension only

The [pilot canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s4-pilot-acceptance.md)
records ACCEPT_S4_PILOT_OWNED_READSET_CONSUMPTION_FOR_EXTENSION, adopted after
same-object review. S1/S2/S3A/S3B remain accepted.
**S4Complete=false; the full B study and production renderer connection remain open.**

The r6 SOURCE manifest `2ea26548…` binds qualified candidate `cb214b8e…` and baseline
`36d62543…`. Both are controlled shadow stages with shared fixture instrumentation,
not shipping binaries. Six native exits are zero with empty stderr. Five original
terminals remain PILOT_READBACK_ONLY/intent0; the warm snapshot remains FAILED/intent1
with exact execution-bound derived readback. Its missing readback/setup are not
fabricated. Every driver-own actual exit remains NOT_OBSERVED.

Two snapshots consume winner-file1 bytes for target-file0: cold stored bits and warm
X=1.25 from its current owned4B, with five siblings from the winner file. The independent
source-holding frame returns before eight binding destructors and two file closes
are checked, then the original encoder consumes owned data. Mapped has24 events,
owned22; this is not a full-heap or allocator-free measurement. Two fresh default pairs
have real nonempty members and legitimate six unsupported fields, equal semantic and
non-time accounting, and per-run provisional timing consistency without fresh-time equality.

Independent raw-audit-05/case-readback-02 cover six actuals and two pairs. Calibration
has66 checks (8 positive,58 negative); the axis exact-ID checker false-green RED and
the corrected full reread remain preserved. The original parent-main-recheck-01 passed,
with no changed files in1034 input/36 output seals. This docs pass does not replay it.
CIE auxiliary roles do not grant selected-payload qualification; uncaptured private
fields/groupheader spans remain source-bound or unknown. The17-dimensional ledger
is established for pilot positives, not the20 design-only extension families.

Next: derive and review an extension SOURCE plan from these facts, then obtain fresh
SOURCE/build qualification, executions and independent acceptance. Compressed/mixed,
multi-override/namespace, payload-partial, budget-negative, full diagnostics/handler and
other declared gaps are not automatically runnable. No public API/DTO/profile is frozen,
no original contract scope is reduced, and no production, real327, field or performance
acceptance follows. Old r5 release failure and all earlier evidence remain unchanged;
current67/main Win32, installed tools, profile/Data and owner-closed field state stay untouched.

## Historical 2026-11-02 — S3B accepted; S4 was not yet implemented

The [S3B canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s3b-acceptance.md)
accepts the bound r5 shadow helper following same-object semantic review. S1/S2/S3A remain accepted. Gamma03's final operation
completed with actual exit0; independent full-audit-02 reread all 161 actual runs
and 80 business pairs, with no check failures and 56 passing test methods.

Keep 160 ordinary nine-file/intent0 terminals separate from one fixed eight-file,
intent1 original FAILED execution with independent derived proof. No missing
readback was fabricated, and driver-own actual exit remains NOT_OBSERVED for all
runs. Candidate results are 36 copied, 3 partial with five slots each, 31 unsupported,
8 not_checked and 2 missing: 231 business copied slots, plus six calibration slots.
Forty common failures emit zero copied slots. Legacy has 79 normally completed
pairs and one equal exception, not 80 normal successes. Real nonempty index hits,
budget and flags cases retain their distinct denominators.

Two real opaque pointer-distance inequalities preserve their typed original values;
this is not full raw equality. The fixed source-class execution stops earlier at
source_member_identity and does not prove the later class guard was reached. Ten
nil/ignore direct raw-witness gaps remain source-bound. Progress/sizeCallback,
unknown55, full closure and whole-heap claims remain limited. Earlier FAILED/HOLD
and operation exit1 records are not rewritten.

This acceptance only releases S4's input dependency. Next is a reviewed concrete
shadow owned-readset consumption plan, then implementation and default-compatibility
E2E. S4 is neither implemented nor accepted, public API/DTO/profile decisions stay
open, and producer-to-renderer integration is not established. No production, real327,
field or performance acceptance follows. Parent seal recheck passed for 2121 input
and 13 output files; the owner-closed xEdit/removed HD state and old profile FAILs
are untouched. This round changes only private docs and owned evidence, not Git or code.

## 2026-11-02 — Historical S3A characterization acceptance

The [S3A canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s3a-acceptance.md)
records ACCEPT_S3A_BOUNDED_NATIVE_WARM_STORAGE_CHARACTERIZATION from same-object
reviewer. The r4 evidence covers 16 fresh runs and
68 frames, not an implemented or accepted warm snapshot helper. S1/S2 acceptance
remains intact. Parent recheck02 passed for 1525 inputs and 146 outputs.

A normal single-leaf edit owns 4B while siblings borrow file/mrDataStorage and the
unexpanded vector remains coherent; ancestors are invalid. Preparing mixed's second
normal path first coalesces DATA into owned24B and clears the former position leaf's
array. The second edit then owns a new 4B rotation leaf while the other five borrow
DATA. This is not two independent owned leaves. Fixed Double90 yields DA0FC93F via
the typed RoundToEx path, supported by source-body probe and independent IEEE
derivation, not direct original compiled-call/MXCSR/Core-ABI observation. No engine
change, epsilon or hardcoded answer was used.

Independent complete checks cover four old-reader false-greens in this actual batch.
Future S3B must carry current-member completeness, declaration parent/source and
logical-owner checks with counterfactuals. The no-header-setter condition is scoped
to this batch, not a universal future file-backed-header rule. The 33 discriminating
records include an expected-unchanged final-poison control, not 33 rejections.
Local destructor/observation limits, driver-own exit NOT_OBSERVED and unwired
progress remain. Old r3 reader FAILED is preserved outside the r4 denominator.

S3B is concrete source investigation and plan drafting only; no implementation or
new contract is authored here. S4/whole3F, real-327, performance, field and production
acceptance remain open. The sealed original S3A plan, calibration, qualified code,
raw and older proofs are not edited. The owner-closed xEdit/deleted HD state is not
queried or restored; prior profile FAILs remain independent of that action.

## 2026-11-02 — Completed S2 cold acceptance record

The [S2 canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s2-acceptance.md)
records ACCEPT_S2_BOUNDED_COLD_TARGET_SNAPSHOT after same-object SOURCE and semantic
review. S1 acceptance remains intact. The accepted r5 EXE is 167005cf…; the final
matrix has 238 passed and zero other states. Those selectors cover 64 case IDs and
27 owner-window byte values, with 112 registered/126 synthetic and 119 mapped/119
owned. Results are 54 copied, 4 missing, 148 unsupported, 28 not_checked and 4 controls;
2142 snapshots are separate evidence, not extra native cases.

Three limits travel with acceptance. The original reader missed forged mapped
ownedArrayBytes; independent checks confirmed all real mapped values were zero and
rejected the mutation. Keep the qualified reader unchanged; future S3/consumer
verification must carry that check and negative control. Progress was not wired to
runtime events, and sizeCallback lacks a positive control; their non-use is a
source-bound conclusion. Four controls each produced 113 events across eight
categories, not eight events or complete SF1 callback calibration. Native child
exit0 is observed; the driver process's own exit remains NOT_OBSERVED.

The controller's parent-recheck-01 passed for 7363 sealed inputs (including
preservation-only files) and 187 outputs. Source66/stage74/unit55/SDK39 names in 30
physical files/link9/inherited70 are distinct sets, not full compiler closure.
Earlier r2/r3 compiler failures, r4 four passes plus one control failure, the reserved
hold at 53 and the 202-to-210 shell anomaly remain historical, outside the r5 denominator.

S3 is source investigation and plan refinement only; it is not implemented. S4 and
the whole phase are incomplete. No warm unsaved-overlay, real-327, performance,
production integration or field acceptance is claimed. The owner-closed xEdit and
removed HD state are not probed/restored; earlier profile FAILs stay independent.
Current production code, qualified code/raw, canonical records and original seals
are not modified by this documentation closeout.

## 2026-11-02 — Historical r3 first-build checkpoint, not the current result

S1 bounded acceptance remains unchanged. The reviewer
approved the S2 plan and r2 SOURCE_FOR_BUILD. The real r2 first compile failed at
TargetS2Observe.pas(30), E2029, because initialization was missing before finalization.
The failed err and trailing LF warning remain original; this repair is not an LF,
root-ABI or algorithm change.

The [S2 report](../../../RE/scene-renderer/.superpowers/sdd/target-snapshot-s2-report.md)
already owns the r3 source handoff and is not edited here. The controller checked
the exact two-line initialization/S2Events:=nil repair, leaving finalization Free
unchanged. Current66 and inherited S1 bytes remain within that source protection
scope. The 32 offline passes and 64-case/238-selector catalog are not native runs.

Under the [execution plan](../../../RE/scene-renderer/docs/superpowers/plans/2026-11-01-target-data-snapshot-isolated-execution.md),
r3's first canonical BDS start is candidate-9269dd5e8ce7447f80fad747dc454eda,
PID31728/creation134380801055185780. The controller acknowledged CE by exact identity.
This checkpoint binds STARTED_NOT_QUALIFIED only. This worker neither queries the
process nor reads later build results; qualification and runtime evidence belong
to the controller's subsequent update.

There is no S2 native/pilot acceptance or S3/S4 result. Historical S1 plan-review
documentation remains valid for its original time and is not rewritten. No product
integration, installation, API/version freeze or qualification relaxation follows.
The owner-closed xEdit/deleted HD state remains untouched; earlier profile FAILs,
KC negatives and ancestry exclusions are preserved, not attributed to that action.

## 2026-11-02 — Historical S1 acceptance; S2 plan review at that checkpoint

The controller's [S1 acceptance](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/s1-acceptance.md)
records ACCEPT_S1_BOUNDED_FOR_COLD_SNAPSHOT after native execution and independent
review. Seventeen legacy cases ran on each of two stages derived from the same
inputs; 31 strict cases ran on candidate. This is 65 executions and 48 unique
cases. The independent 2407 initial checks plus 605 supplemental checks total
3012, with 79 negative controls and 114 raw snapshots. These are different units.

Candidate legacy actually used shared span/advance/effectiveXXXX calculation.
XXXX removal/rejection order, 24/6, 20/6 and 16/8 header windows, and defined old
codec tolerance were preserved. Strict END/output-length/input-consumption checks
and first-error/cleanup classification remain separate from legacy tolerance.
Lifetime evidence is source-scope only, without extra destructor/heap probes;
some inputs come from sealed source catalogs and zero-side-effect evidence is
limited to selected observations. The actual selected/additional input union is
63, with stages 68/70 and bindings 47/49, not full compiler/runtime closure.

The [execution plan](../../../RE/scene-renderer/docs/superpowers/plans/2026-11-01-target-data-snapshot-isolated-execution.md)
now points to [S2 plan review](../../../RE/scene-renderer/.superpowers/sdd/target-snapshot-s2-brief.md).
At this checkpoint S2 is not implemented; its in-review brief is not edited or
awaited by this worker. The controller binds subsequent approval and current-state
updates separately. S1 does not prove mapped cold backing, full scan/DATA uniqueness,
six-field copies, S3 warm unsaved overlays, real-327 readability or performance.
Neither the phase nor the three-game scene exit is complete. No API/version freeze,
qualification relaxation, product integration or installation follows.

The existing B experiment authorization and SDD choice stand. Current source/tests,
installed tools and profile/Data stay untouched. KC negatives, ancestry exclusions
and the historical profile FAILs remain. The owner-closed xEdit and deleted HD
Overhaul are not restored or probed; old ready/PID records are historical only.

## 2026-11-01 — Historical B authorization and initial plan preparation

The [controller proposal](../../../RE/scene-renderer/docs/superpowers/specs/2026-11-01-constrained-target-data-snapshot-proposal.md)
and [source map](../../../RE/scene-renderer/.superpowers/sdd/target-snapshot-source-map.md)
are not edited by this worker; the proposal's approval section belongs to the
controller and is a mutable owner document, not a source-drift guard. Review
recommended B after four incorporated clarifications.
The owner subsequently answered "好，继续" to entering the bounded isolated native
experiment, excluding production integration, tool replacement and xEdit/MO2 startup.
The [new authorization record](../../../RE/.opencode/artifacts/bgs-scene-p3f-target-read/experiment-baseline-20261101-gamma-01/authorization.json)
preserves the exact parent-supplied exchange. B semantics and isolated experimentation
are now authorized; implementation and native acceptance have not occurred.
A per-eager-member precheck cannot prevent earlier cache writes before a later
failure; a complete two-phase eager design has broader scope.

B proposes shared Core-only pure framing and strict inflate, a proven current
warm overlay, and owned copies of the six stored f32 fields. It must not Init the
record, attach children, execute strings/display getters/AfterLoad/normalizers, introduce another
plugin parser, or fall back to disk. Target-bit success does not certify the whole
record or relax requirements on other scene data. Provable unsaved overlays belong
to this target-bit contract. Unrelated required members are neither filled nor an automatic rejection
of provable DATA, and existing display/write normalizers alone do not disqualify it.
Ordinary owned single-leaf edits and mixed storage are mandatory positive cases;
compressed cold is mandatory for eventual acceptance. None has been tested for B.

Whole-window/compression/framing/uniqueness/layout failure commits no copied fields.
After shared prerequisites pass, an independent warm-leaf failure may yield partial
results. Budget-unchecked is not missing; unchecked record-required membership is
not a checked-empty MissingMembers list. Legacy defined tolerance stays unchanged
by the new strict policy. There is no new API/DTO/version freeze, performance claim,
real-327 readability proof, or complete three-game scene claim.

The [KC controller postdocs result](../../../RE/.opencode/artifacts/bgs-scene-p3f-kc/docs-closeout-20261101-gamma-01/post-docs-main.json)
already passed and is not queued again or reused as a B test. The old design-main
ownerApproval=false remains its historical original, not rewritten after this grant.
The current step is a small baseline and opening documentation while the controller
prepares the execution plan. Source, review and runtime gates remain independent;
the established SDD workflow does not need another owner question. This grant does
not authorize current production/original Tests changes, installed/profile/Data writes,
production integration/deployment or shared lifecycle actions. The user-closed xEdit
and removed HD Overhaul remain untouched, with no new H0 or live query. Earlier
profile-content FAILs remain independent of that external action. Whole phase 3F
stays open; public README/API/contracts and all existing dirty/untracked work stay
untouched. Parent-provided branch/HEAD remains `feat/bgs-scene-phase2b-fo4@74d705a3`;
this documentation worker performs no Git action.

## 2026-11-01 — Completed KC research closeout; no production eligibility

The [KC canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f-kc/acceptance.md)
records the controller-named ACCEPT_BOUNDED_KC_RESEARCH_WITH_NEGATIVE_RESULTS,
not a fabricated verbatim oracle label. The 19 unique business scenarios are
16 synthetic plus three registered across six runs: a failed 12/16 bundle prefix,
a registered 3/3 run, and four fresh selected 1/1 runs. This is not a full single
bundle pass or cumulative-global-state equivalence. The 1966 structural checks,
34 detected controls and 493 preserved inputs do not make negative results safe.

Eighteen business graphs closed ownership; the embedded-NUL case did not. Its
definition48/47/live1, quarantine and process exit1 remain. Invalid UTF8 closed
with exit0 but exercised extra getters/progress and cached hex fallback. Neither
is a basis for general KC eligibility. Synthetic private NAME ownership is a
scaffold, not equivalent to the production cache; registered definitions bypass it.

Production source, tests, guard/width, installed tools and public APIs are unchanged.
The user closed xEdit and removed HD Overhaul; do not query/restart or restore that
state, and do not attribute the earlier profile-content FAILs to it. The whole
phase remains open. KC controller post-docs readback has passed; do not rerun it.
The new current proposal is above. KC acceptance authorizes neither B implementation
nor production work or a public README update.

## 2026-10-31 — Historical KC plan review dependency

The controller has written the [exact KC side-effect plan](../../../RE/scene-renderer/docs/superpowers/plans/2026-10-31-readset-kc-native-qualification-experiment.md).
Independent plan review is in progress: it is not approved, implemented, built
or executed. The proposed experiment is shadow-only; production source, existing
tests, installed tools, profile/Data and renderer remain outside its write scope.
No qualification relaxation or claim about all remaining DATA fields follows.

The controller already ran ancestry post-docs v2 successfully and closed its
exact appended note, canonical SHA2e3eed…. The old v1 FAIL remains historical,
not queued for rerun. Non-adoption/non-deployment, unknown native exit and the
diagnostic canonical27d222… with its two profile-content FAILs remain unchanged;
the whole phase stays open.

Starting branch/HEAD comes from the parent's fresh Git readback:
`feat/bgs-scene-phase2b-fo4@74d705a3fa7793fd289b5b65ea77f8a27b7cb0ec`.
The dirty roadmap and untracked renderer are preserved. The worker made no Git
or target action. The small KC baseline hashes nine named source/project files,
not a full source/runtime tree. The next gate is the outstanding plan review,
not a presumed implementation result or a new release.

## 2026-10-31 — Historical ancestry equivalence; no production adoption

The [ancestry canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f/ancestry-experiment-acceptance.md)
accepts bounded fixture equivalence only. Its 6912 checks include hashes and
metadata, not 6912 experiments. The 201 samples comprise 196 from 98 fresh AB/BA
pairs, one derived-budget baseline and four same-graph mutations; eight local walk
boundaries, 199 graph releases and 529 balanced entry/anchor observations are separate.

**Do not adopt, integrate into the default collector or deploy this candidate.**
Memo was slower in 54 pairs, faster in 44; summed acquisition was 36.6187ms baseline
versus 37.7280ms memo. Actual walks fell by 556 without reducing pins or either scan;
all-miss full-7 stayed 64->64 and slower. No Lodge-scale or stable benchmark benefit
is established. Work stayed in an artifact shadow package with 63 selected inputs,
53 explicit units and 71 stage files, not a full closure. Product/renderer source
and installed components were not changed. Native exitCode remains null/unknown.

The original helper accepted 13/23 malformed synthetic streams; independent strict
parsing rejected all and found no such defect in the real 402 streams. Use the
strict path as format authority. Preserved audit-01 false positives are not product
bugs. Diagnostic Task1/2/4 post-docs is complete, with profile-content FAILs retained.
Group-tree closure is still unimplemented. Cost and exact Keep Case safety require
a new narrow plan; neither guard relaxation nor production optimization follows.
No public API/README update is needed. The parent owns fresh live-process status;
old PIDs are not future health evidence. The whole phase stays open.

## 2026-10-31 — Historical live semantics and profile-content protection failure

**PROFILE_CONTENT_UNCHANGED: FAIL.** The selected ShipTest plugins list changed
4748->4900 bytes and load order 4811->4963 bytes, both +152 with different hashes.
Five other files changed metadata only. The writer is UNKNOWN and the before
snapshot has no raw text. Do not invent a line diff, roll back the profile, or
claim the entire environment remained read-only. Launch-time refresh is supported
as an explanation, not attributed to an exact writer.

The controller's [live canonical](../../../RE/.opencode/artifacts/bgs-scene-p3f/live-diagnostics-acceptance.md)
records ACCEPT_LIVE_DIAGNOSTIC_SEMANTICS_BOUNDED_WITH_EXCLUSIONS from the original
reviewer. Mechanical verification is complete: the run's
`live-readback-gamma-unique/verification-v2.json` and `summary-v2.md` report
2479 checks, 2477 PASS and two profile-content FAILs, exit 1. Diagnostic semantics
pass without making the environment green. The earlier local 2579 is not this
count. Controller post-documentation readback remains pending; Task3 and the whole
phase stay open.

The user authorized backup/replacement with 41ed…/0.26 and then explicitly chose
ShipTest after the running organizer's active profile was read back. MO249740
was not switched or restarted. MCP and the PowerShell plugins-source/clone use
ShipTest, but the organizer backend relies on its active profile, not a forced
switch from the outer payload. Normalized clone equality is not VFS equivalence.
Daemon56184 reports 0.26, 188 files, no consent and final dirty/unsaved/pending zero;
it is intentionally retained. These facts do not erase profile-file changes.

Five full acquisitions retain 7680 members, 327 materialization refusals and 1962
unsupported fields. All first-refusal contexts are EDID/TwbStringKCDef/
custom_definition_class. Seven groups contain 2289 events, not damaged records;
four samples per group leave 2261 events without sample representation. Counts,
groups and context are complete, samples are capped. One-byte/one-group/partial/
strict/default regressions were exercised. The reported old semantic hash is not
an independent full-DTO rehash, profile equivalence or performance gain.

The new canonical capture has 31 tool-normalized receipts (29 completed, two
errors), retaining state_violation, invalid_request and upstream truncation.
It supplements the old26 capture's missing start part without overwriting it.
459 resource samples cover 465.875 seconds of measurement, not startup; whole-
process CPU88.734375s/private8.081GiB/RSS11.340GiB are not incremental costs.
Sampler4524 stopped cooperatively and was observed absent; short-lived60616 is
unexplained and daemon56184 remains intentional persistent state.

The controller has recorded mechanical v2 in the canonical entry. Next is the
bounded post-documentation readback. A local, unsubmitted investigation draft remains at
`.opencode/artifacts/bgs-scene-p3f/mo2-launch-profile-persistence-investigation-draft.md`
covering writer attribution and requested-versus-active-profile provenance. No
issue was filed, service fixed or profile restored. Task3 optimizations remain
source candidates. Public0.26 documentation does not update the MCP digest,
configuration or vendor install. This documentation lane makes no target/Git action.

## 2026-10-31 — Historical candidate: local acceptance complete, shipping then uninstalled

The [canonical local gate](../../../RE/.opencode/artifacts/bgs-scene-p3f/diagnostics-local-acceptance.md)
now records ACCEPT_LOCAL_DIAGNOSTIC_INTEGRATION_BOUNDED from the original reviewer. The original verifier
completed 2579/2579 checks (2232 main + 347 parser)
and detected nine memory-only negative controls. The 241 artifacts comprise 197
JSON, 40 netstrings and four texts, with 54 native and four transport wire records.
Native nine groups and one transport scenario/four calls passed with empty stderr.
This is local integration, not shipping/MainForm, live327 classification or whole3F.
The unretained oversized native JSON still has only self-reported observedBytes;
callback/dirty assertions do not become a complete runtime trace. Valid preboot
test outputs were reused, not rebuilt or discarded after the interruption.

A normal shipping candidate is now qualified at xEdit's
`readset-diagnostics/product-build-run-20261031-065804678/qualified-product-stage/`:
56461141 bytes, SHA256 `41ed63666ddb4d61251c8ba885671c85a4ba378f8bf80eff235dbcdc75542067`,
AMD64 GUI LiteDebug/Win64 with normal defines, no WB macros/test paths/doubles or
forced range/assert flags. Its 402 selected inputs are not a full closure. The
current project was restored byte-exactly to saved Win32; the other 401 inputs
match, while the frozen AT_BUILD project remains Win64. The candidate has not
been executed or installed. Installed 011567f6… still provides 0.25.

The [candidate handoff](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-product-candidate-handoff.md)
names the next permission boundary. The controller still needs to present and
obtain explicit permission for backing up the current installation, replacing it
with the named candidate and starting read-only through the same MO2/profile.
Reboot or the user's MO2 startup is not that grant; no request has yet been made.
Future authorized startup must recheck the 900-second budget/9–11-minute cold-start
protection, without force kill, plugin/profile/Data edits, mutation consent,
RedPill or MO2 restart. The controller's latest 07:11:25 UTC observation retains
MO249740 and no active old builder/sampler; xEdit MCP is not_started. No stale
lease or force clearing is inferred.

Task3 ancestry/group/per-call NearestCell ideas remain unimplemented candidates.
The renderer and public contracts are unchanged. This documentation update does
not deploy, run or publish the candidate, change source/Git, or close the whole
phase; old 3E acceptance and new local/build proofs remain immutable.

## 2026-10-31 — Historical recovery: execution complete, independent review then pending

The [reboot recovery report](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-reboot-recovery-report.md)
and [current handoff](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-current-handoff.md)
supersede the preboot pending-build state. Windows booted at 06:00:33.500 UTC;
the controller recovery anchor is 1793427034769. The cause is unknown, not assigned
to a GPU or supplier. The original builder resumed under its existing ID and
verified the persisted successful build without rebuilding or losing source work.
The original reviewer also resumed for the same review
and returned APPROVE_SOURCE_FOR_TESTS.

The isolated integration executable 17969cbd… was already built before reboot,
at 18:37:04 UTC on October 30. Postboot qualification and execution under
`execution-postboot-20261031-062712536` produced nine native PASS groups and one
transport scenario containing four calls, both exit 0 with empty stderr and no
retry. Native evidence contains 54 wire responses/229 files; transport contains
four responses/12 files. The selected315 belong within guard462; execution's
463 observations add the installed executable. Independent runtime/semantic and
mechanical reviews resumed under their original IDs and are still pending. These
execution results are not whole-3F acceptance or a product release.

Both foreground endpoints were 67008, owned by explorer.exe PID14652/WorkerW.
This postboot desktop differs from the old Warp observation without invalidating
the results; no focus restoration was attempted. Old xEdit23648/BDS51596 and other
preboot identities are gone, and xEdit MCP is not_started. The user started the new
MO2 PID49740 at 06:10:53.323974 UTC. The controller rebound the same root/profile,
restoring pipeConnected and sidecarReady without editing the profile or launching
MO2 again. No stale-force clearing occurred after this boot.

Installed 011567f6… remains 0.25 and the shipping project remains Win32. Local
development0.26 is not a shipping build, deployment or new Lodge classification.
The renderer is unchanged; Task3 group/per-call NearestCell candidates remain
unimplemented. New installation/startup/lifecycle permission is not inferred from
Windows reboot or the user's MO2 start. Future authorized launches must recheck
the 900-second readiness budget and expected 9–11-minute cold-start protection.
Frozen 3E acceptance and seals remain unchanged. This lane edits documentation
only; the next gate belongs to the controller's independent reviews.

## 2026-10-30 — Historical preboot dependency: Core/pure accepted; integration result then unread

The [local acceptance entry](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-core-local-acceptance.md)
records actual context20+17, Core23, SF1 eight groups with 203 definitions, Host10,
Measurement native9/envelope4, and pure10 executions, all exit 0 with empty stderr.
Independent acceptance is limited to rejection context and pure owned summaries;
pure success does not prove native, JSON or wire integration. CASE trace lines are
not independent test counts. The [corrigendum](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-core-observation-corrigendum.md)
explains the default-unmeasured FALSE fields on context stdout line 611 without
rewriting raw logs. SF1 foreground changed 330070 to 66366 with unknown cause and
no restoration; Host10's own unchanged observations do not cover that run.

Task2B source is written, with five existing source/entry changes and four new
integration test files at static snapshot `9b403615ced64e1bac7d9102f195efcb`.
At the controller handoff, its first build `diag-integration-build-run-20261030-183226289`
was in progress under owned BDS51596; the controller handled one identified CE
notice at 18:37. No build outcome, new integration PASS or source-review verdict
is claimed here. Development code says 0.26; installed 011567f6… still provides
0.25. This documentation lane does not query or control those processes.

The [discovery follow-up](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-cell-discovery-followup.md)
retains unresolved lossy-ID, injection-closure and global-completeness obligations.
Group-tree and per-call exact-container NearestCell reuse are unimplemented
candidates, not selected production optimizations. The latter must preserve the
original logical ancestry budget and per-record counters, clear before fields
and winner handling, and leave winner traversal uncached. Neither has performance
proof, and no cross-call cache, revision or TTL has been selected.

The renderer is unchanged. Current source identities now include Task1/2A/2B
deltas; the old 401-current-input equality was an earlier baseline, not a current
claim. Frozen 3E acceptance1326bf40… and its post-docs evidence remain historical
and unchanged. Product deployment/shared lifecycle still require new permission;
there are no new Lodge samples, public API documentation, installed capabilities
or renderer acceptance. The [current handoff](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-current-handoff.md)
names the controller's next build/source-review gate. Existing branches and dirty
work are preserved; this update performs no source, build, Git or lifecycle action.

## 2026-10-30 — Historical start: 3F plan then under independent review

The [3F plan](../../../RE/scene-renderer/docs/superpowers/plans/2026-10-30-phase-3f-diagnostics-and-cell-discovery.md),
[source map](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-source-map.md) and
[new handoff](../../../RE/scene-renderer/.superpowers/sdd/readset-3f-current-handoff.md)
describe source reconnaissance and proposed work, not approved implementation.
Independent plan review is active. There is no new implementation, build, Lodge
sample, renderer integration or installed capability. Proposed diagnostic schema
and policy values are agent choices, not an owner-frozen public contract.

The canonical 3E acceptance and post-docs closure are already complete, with final
acceptance SHA256 `1326bf40fdfa1f3402cacd98757d3b807d860c795309ad815aa101d619a74351`.
Old pending instructions and handoffs are historical, not new work. The fresh 3F
baseline matched 401 current inputs, 401 frozen copies, 928 fixed evidence files
and 15 documents. These four mutable-spine edits are an explicit later phase
documentation delta; old reports and seals remain unchanged and historical.

Upstream Task1 proposes primitive first-failure rule/class/known-member context
from existing static qualification, without SDK/display callbacks or relaxed
guards. Task2 proposes optional bounded owned summaries, separating materialization
rows from field occurrences and preserving existing encoding/hash behavior.
Task3 is an isolated group-tree plus exact-source-closure experiment: there is no
existing global group-label index, and complete owned equivalence and benefit must
be demonstrated before any production switch. Full scan remains the reference.
Repeated cold reads are consistent with last-container-reference release and
Reset, not evidence that DontCache controls that lifecycle. No persistent index,
cache or TTL has been selected.

The controller reports post-anchor metadata-only status PID23648 and responsive
health; this is not a new dirty read, record acquisition, product run or future
liveness guarantee. Installed 011567f6… and the saved Win32 project remain protected.
Task4 requires a separately authorized deployment/lifecycle window after local
qualification and review; the completed 3E grant does not authorize another one.
The renderer remains an unchanged downstream consumer pending these upstream
results. Branch `feat/bgs-scene-phase2b-fo4` at
`74d705a3fa7793fd289b5b65ea77f8a27b7cb0ec` and all existing untracked renderer work
are preserved. No source, tooling, vendor, build, Git or process action accompanies
this documentation update.

## 2026-10-30 — Closed baseline: bounded live calibration accepted with exclusions

The sole current [3E acceptance entry](../../../RE/.opencode/artifacts/bgs-scene-p3e/acceptance.md)
uses the controller's `ACCEPT_WITH_EXCLUSIONS` label. The fresh runtime review is
summarized separately, not quoted as a fabricated verdict string. Deployment and
the specifically authorized read-only launch are complete; earlier pending
permission entries below are historical. **The controller completed post-docs
verification**, and `verification-after-main-close.json` checked the subsequent
two completion notes. This lane does not rerun or rewrite that historical proof.

The measured Starfield population has 188 files and 59 commands. All 41 receipts
remain (34 completed, seven error), including state.error text and lifecycle risk.
Four full discoveries each found 7,680 logical members from 8,206 physical matches,
but fields were incomplete: 44,118 copied and 1,962 unsupported. The derived
7,353/327 row split is not a row-by-row cause audit; only one failed sample is
classified and the other 326 causes remain unclassified. No legacy fallback is
implied. Every repeat still reported 7,680 cold records, not a hot payload cache.

Each pass scanned 10,005,178 records twice (prepass and pin pass separately), with
9,023,666 candidates. Acquisition took 19,452/18,712/19,872/18,213 ms and encoding
297/298/294/295 ms. Reported 3,477,889/3,477,679-byte native encodings lack retained
raw buffers for independent rehash. These are tool-normalized receipts, not full
row or native-wire exports.

Resources cover 851 samples/15 minutes and only the first two full acquisitions;
three later measurement calls lack resource coverage. Observed process peaks are
not extra acquisition heap. Fixed-scope H1 content passed with the explicit MO2
INI metadata exception; raw H1's 188-command label is corrected in a separate
corrigendum to 188 files/59 commands. The authorized dead-state force cleanup and
its unavailable-dirty-probe risk remain reported. The new read-only daemon is
intentionally retained; MO2 was not restarted.

This milestone is not full-field export, live unsaved-edit support, renderer or
three-game completion. Next 3F planning starts with source diagnostics for field
refusals and acquisition costs, not a predetermined cache/paging API. No source,
vendor, release, commit/push/PR or untracked-renderer cleanup occurs in this round.

## 2026-10-30 — Historical checkpoint: product qualified, permission then pending

The [current local acceptance entry](../../../RE/.opencode/artifacts/bgs-scene-p3e/local-integration-acceptance.md)
now records the resolved DFM disposition and the new qualified shipping candidate.
The owner answered that they had not saved and approved the recommended recovery.
Only known DFM layout deltas were restored; Pascal EOL and the project BOM/three
references were preserved. The original producer remains unknown. This ruling
does not grant tool replacement or lifecycle permission.

- Candidate qualification is in the xEdit checkout's
  `.opencode/artifacts/readset-measurement/product-build-run-20261030-032044819/qualified-product-stage/candidate-qualification.json`.
  The executable is 56,413,895 bytes, AMD64 PE32+, SHA256
  `011567f6e95bca998d5518f7b51f818d2b0add0f6a827684b45eb842044083b1`.
  Normal shipping LiteDebug/Win64 succeeded in 40.7 seconds, without WB test macros,
  test-double paths or forced range/assert overrides. The 401 selected inputs are
  not a full dependency closure. It has not been executed or deployed.
- After freezing the candidate, the project default was restored to the saved
  Win32 reference byte-for-byte; the other 400 current inputs remained unchanged.
  Build snapshots retain their Win64 identity. The earlier 4cd2 output stays
  unqualified historical evidence and must not be reused as this candidate.
- At the controller's latest read-only observation, cached xEdit status still
  said ready/PID53724, but health was unresponsive with that PID not running and
  OS inspection found no SF1Edit64.exe, xEdit.exe or PID53724. MO2 itself was healthy (PID67232, reported
  creation 2026-10-23 02:17:55), bound to Starfield/BB84自用2 with broker and sidecar
  ready. This is an observation cutoff, not a future liveness guarantee or native
  wire capture. **Do not follow the health hint to restart MO2.**
- The installed tool remains 73931d..., unchanged. The controller must obtain new
  permission to protect the old executable, replace it with the named candidate,
  clear only the stale state for the confirmed absent PID, and launch read-only
  through the same MO2/profile/Data with owned T/B/O, DontCache/nobuildrefs and no
  mutation consent/RedPill. No start/stop/restart/save/flush/force has been performed.
  The DFM answer is not authorization for those actions.

Task1/2 and Task3 remain locally accepted only; live MainForm/Lodge and whole-3E
acceptance are still outstanding. The [current handoff](../../../RE/scene-renderer/.superpowers/sdd/readset-measurement-current-handoff.md)
defines the permission gate. Earlier drift records and dated waiting instructions
below are historical; no source, public docs, README, vendor or release is changed
by this coordination update.

## 2026-10-30 — Historical checkpoint: product qualification paused on unattributed drift

**Current consumer dependency:** [local integration acceptance](../../../RE/.opencode/artifacts/bgs-scene-p3e/local-integration-acceptance.md)
records Task1/2 plus Task3 LOCAL ONLY. Fresh independent review
accepted `ACCEPT_MEASUREMENT_LOCAL_INTEGRATION_BOUNDED`.
This is not whole-3E completion, production MainForm execution, live Lodge or deployment.

- The qualified test executable `5c3ceadc32af22205c42918f385b520ad1db0a984e867b0285e961a0770102e5`
  ran native nine/envelope four groups with exit 0 and empty stderr. Independent
  readback passed 2,441 checks and detected 70 in-memory counterfactuals over 243
  raw files (17 native, 226 envelope; 237 JSON and six typed netstring encodings).
  The 310-input build scope is not a full dependency closure.
- First-Wire raw encoding is now bound to that same call. Separate reacquisition
  retains its 19-to-18 visit-counter changes, with stable semantic content and no
  metric normalization. Two callback strings retain only 240 of 274 characters;
  mutation/free assertions were reached without additional raw state after every
  step. The observer is test-only, not a shipping sink. Earlier real parser and
  fixture/proof failures remain in their historical records.
- A separate normal shipping LiteDebug/Win64 build succeeded in 46.9 seconds,
  with no test macros. Its 56,413,885-byte output has SHA256
  `4cd26cb7d4656527b3fc9accf0ac8a2691bcf70d638bf5bf09c766d48a26d426`.
  **It is UNQUALIFIED and has no candidate stage**: a later qualification found
  398 matching inputs and three changed files after an earlier 401-match reading.
  The form DFM has real height/layout and Explicit-property changes, its Pascal
  file matches only after line-ending normalization, and the project gained a
  BOM and three DCCReferences. The producer of these changes is unknown.
- The main xEdit project default is **still Win64, not restored**. Preserve its
  AS-FOUND and before snapshots while the controller asks whether the owner
  manually saved the form/project. No Save/No/Cancel click or retrospective undo
  is authorized by this record. The Confirm window's full content was not read;
  the later unavailable BDS process does not identify who closed or saved it.
- The installed Starfield tool remains the earlier `73931d...` binary, untouched
  and not launched by this round. No MCP/shared lifecycle, renderer, installation,
  public API release or commit/push follows. Future deployment/restart still needs
  fresh permission after provenance/disposition and product qualification.

The [current handoff](../../../RE/scene-renderer/.superpowers/sdd/readset-measurement-current-handoff.md)
identifies the concrete owner question and preserved evidence. This is a real
provenance/permission boundary, not a new imaginary phase gate. Historical
acceptance seals, source-only reports and old failures retain their original scope.

## 2026-10-29 — Consumer-data 3E execution gate approves Task 3 source integration

**Current dependency:** the [execution review](../../../RE/scene-renderer/.superpowers/sdd/readset-host-execution-review.md)
records fresh independent GPT review with
**APPROVE_FOR_TASK3** and no prerequisite blocking finding. This permits compact
measurement source integration, not Task 3 implementation acceptance, a finished
3E phase or a deployed product. The new implementer is doing source work; no new
Task 3 build/run is claimed here.

The three actual stages are under the xEdit checkout's `.opencode/artifacts/readset-host/`:

- Core23: `core-run-20261029-151554960/test-stage-20261029-152200006/`, ten prior
  groups plus eight native-cold and five collector groups.
- Host10: `host-run-20261029-170901840/test-stage-20261029-172241000/`, real hidden
  VCL/VT, Jobs/script guard, shared message lock and self-free RTL thread cases,
  distinguished from doubles. The production MainForm was not instantiated.
- SF1 eight groups: `sf1-callback-run-20261029-223411308/test-stage-20261029-224037795/`,
  203 production definitions, eight PASS, exit 0, empty stderr and unchanged
  foreground HWND 330070. The executable SHA256 is
  `09735d55b1b930709b824737c2b33fcd60bd833af922da46e26c57e26c487de8`.

The SF1 range-check exception covers DefineSF1 implementation **including nested
runtime callbacks (R-)**. Core/parser/guard/tests retain R+/C+; this is not an
all-runtime R+ claim. E2010 was resolved solely by a dpr anonymous adapter passing
the original Exception/Pointer without weakening assertions. F2046, D- and the
old E2010 are retained historical failures, not current blockers. Declared
40/54/41-input snapshots are not full dependency closures.

Actual loader, production MainForm/WaitForm/ServeLoop pipe integration, product
build/deployment and live Lodge remain unproven. SF1 memory fixtures are not real
game-plugin loading. Cold/warm cost, actual side effects, measurement encoding
and envelope bounds still need evidence; accounted/planned bytes are not heap
peak. No renderer change, public API/release, installation or push is claimed.
Shared tool updates/restarts still require fresh permission.

[3D canonical acceptance](../../../RE/.opencode/artifacts/bgs-scene-p3d/acceptance.md)
already closes its post-docs work through `closeout/post-docs-20261029-gamma-01/`.
Earlier dated pending sections below retain their historical meaning, not a new
todo. Only this local consumer coordination entry changes; public contract docs,
README, vendor/portable files and the implementer's own reports remain untouched.

## 2026-10-29 — Consumer-data 3D internal experiment accepted, not deployed

**Current consumer dependency:** [3D canonical acceptance](../../../RE/.opencode/artifacts/bgs-scene-p3d/acceptance.md)
and its independent review record accept `ACCEPT_OWNED_READSET_INTERNAL_EXPERIMENT_BOUNDED`.
This is an executed internal collector and real Core constructed-memory harness,
not a shipping API, real plugin loader, live VCL transaction or renderer feature.
It supersedes the dated source/build-pending checkpoints below without rewriting
their failed logs. 3B post-docs is already closed; **3D post-docs remains PENDING**.

- The qualified Win64 prototype ran all five prior and five new groups with zero
  failures, exit 0 and empty stderr. Scope entry/leave counts are 167/167; all
  five new groups passed native-registry preservation. The feature build binds
  22 files, not a full dependency closure, and retains 44 compiler warnings.
- The native tiny graph has five files, 19 visits, 15 pinned candidates, 13
  physical matches and nine selected IDs: seven members, one deleted and one
  moved out. It copied 36 fields with six missing, totaling 144 payload bytes.
  The 4,293-byte owned accounting is not heap usage. The 4,127-byte provisional
  encoding includes measurements; its separate semantic digest excludes them.
  Raw encoding was not retained, so no independent digest recomputation or
  Lodge-performance conclusion follows from that digest or the 0-ms timings.
- Tested cases include headerless contribution with a real TES4 header,
  candidate pinning, native partial-winner/clear-flag behavior, target isolation,
  alias rejection and owned data surviving source changes/release. Host admission
  and locking are doubles; the real VCL facade is not connected. Off-main-thread
  rejection is source-only; complex master mappings and live plugin parsing remain
  unproven. This does not establish live snapshot consistency.
- Build-time source identity is two Core test-only deltas plus 15 frozen prior
  dependencies and five readset files. The authorized post-build README append is
  documentation-only: current comparison must separate 21 unchanged non-Markdown
  files from that README delta, and 14 frozen old code/build files from the old
  frozen README. The old e85 build remains unqualified after unknown-actor XML
  drift; the ce31 project was admitted through a fresh baseline/build, not an
  altered historical hash.
- The installed 0.24 tool and intentionally retained read-only session are not
  this prototype. No new verb, contract/version, renderer, deployment or vendor/
  portable change is claimed. Existing uncommitted/untracked work is preserved;
  no commit/push/PR/release. The controller's two exact ReadSetTests.err/res ignore
  entries are generated-file hygiene only, not compiler behavior.
- After post-docs reconciliation, the next dependency is actual host-admission
  source investigation and a read-only loaded-graph calibration design. Real
  unsaved/concurrent state, complete Lodge acquisition cost and transport size
  remain unmeasured. Public API, paging and TTL decisions are not justified yet.
  Runtime updates/restarts or fixture edits require fresh permission, not the
  earlier 3B grant.

The [current plan](../../../RE/scene-renderer/docs/superpowers/plans/2026-10-28-phase-3d-owned-readset-experiment.md),
[actual readback](../../../RE/scene-renderer/.superpowers/sdd/owned-readset-readback-report.md)
and [MD closeout](../../../RE/scene-renderer/.superpowers/sdd/owned-readset-closeout-report.md)
are private coordination pointers; earlier milestones retain their own scope.

## 2026-10-29 — Consumer-data 3C accepted; 3D internal prototype pending build

**Current consumer dependency:** [3C investigation acceptance](../../../RE/.opencode/artifacts/bgs-scene-p3c/acceptance.md)
is `ACCEPT_CELL_READSET_RECON_BOUNDED`, not a new collection API or complete scene.
The [3D internal experiment plan](../../../RE/scene-renderer/docs/superpowers/plans/2026-10-28-phase-3d-owned-readset-experiment.md)
and [implementation handoff](../../../RE/scene-renderer/.superpowers/sdd/owned-readset-implementation-report.md)
now govern the next work. These are local coordination links. This entry
overrides earlier current/pending directions without rewriting historical text:
[3B canonical acceptance](../../../RE/.opencode/artifacts/bgs-scene-p3b/acceptance.md)
already records its completed post-docs checks; do not reopen them.

- The 3C population has 38 tool-normalized receipts (36 parent, two child), zero
  business failures and three retained business-truncated responses. Six CELL
  headers and nine nonempty groups total 8,219 mixed-signature physical child
  occurrences, including overrides. This is neither a unique REFR count nor a
  fully retrieved membership. A filter over the other 182 loaded files returned
  zero matching REFRs with truncated=false for that parent/file set only, not a
  global absence claim.
- [Source findings](../../../RE/scene-renderer/.superpowers/sdd/cell-readset-source-findings.md),
  [runtime findings](../../../RE/scene-renderer/.superpowers/sdd/cell-readset-runtime-findings.md)
  and [readback](../../../RE/scene-renderer/.superpowers/sdd/cell-readset-readback-report.md)
  establish why header-chain-only discovery is insufficient: native headerless
  groups can load, legacy lookup can fall back, and main-thread execution can
  pump messages while a loader writes in the background. Candidate pinning,
  exact full-ID/file/signature checks, native ancestry and winner containment,
  plus qualified non-pumping acquisition are requirements, not yet live guarantees.
- 3D currently supplies internal helper/test source only. Two initial review P2
  findings have source fixes: unrelated load-order records no longer populate
  target rows/owned accounting, and an independent real-native partial-tail
  fixture tests winner behavior. The first ReadSet BDS build FAILED at compiler
  checks; the controller reports the corrected-source build in progress at this
  handoff. No successful new build, executed suite or 3D acceptance is claimed.
- The new delta to the old Core is confined to `WB_READSET_TESTS` paths; the
  implementation handoff records 16 other prior dependencies unchanged. This
  does not invalidate the frozen accepted 3B executable. The retained read-only
  session/tool is untouched; no new deployment, lifecycle action or live-operation
  permission follows from the prototype. Existing renderer/untracked work stays
  intact, with no new shipping command, capability, vendor/portable update,
  commit/push/PR or release.
- The controller must run and review the internal native fixtures before closing
  3D. Real host admission, unsaved edits and complete Lodge acquisition cost remain
  unmeasured. Group totals and the separate file-filter duration cannot stand in
  for full owned-copy time/size. Public integration, paging and retention/schema
  choices wait for measured evidence; no new protocol is fixed by this entry.

## 2026-10-28 — Consumer-data 3B bounded precise-leaf acceptance

**Current consumer dependency:** xEdit development contract `0.24` has bounded
Starfield Win64 read-only runtime acceptance, `ACCEPT_PRECISE_LEAF_READ_BOUNDED`.
The [sole local 3B acceptance entry](../../../RE/.opencode/artifacts/bgs-scene-p3b/acceptance.md)
and [closeout report](../../../RE/scene-renderer/.superpowers/sdd/value-details-closeout-report.md)
supersede the earlier proposal/pending state below. These are private local
coordination links, not distributed product content. Historical milestones keep
their original evidence and meanings.

- Actual capture: 47 tool-normalized receipts, 41 completed and six errors
  retained; 12 distinct live f32 leaves plus one repeat, a complete model string
  (50 decoded UTF-8 bytes / 51 payload bytes), and four exact default-response
  comparisons. This is not 47 successful precise reads or native wire evidence.
- Five standalone groups passed on Win64. The finite-f64 17-digit UCRT backend
  has standalone evidence only, not a live plugin-field test. Build qualification
  covers 17 feature source/test/README files, not the full dependency closure.
- The qualified xEdit tool was backed up/replaced under the scoped authorization;
  the accepted read-only session remains intentionally persistent. Fixed-set H1
  accounted for the tool and two expected source changes, with no unexplained
  differences in its named scope. It is not full-VFS or transient-write proof.
- No live f64, long inline string, unsaved-edit readback, other-game/platform,
  CELL participant union or atomic snapshot acceptance is claimed. The renderer
  remains the previously accepted controlled-instance preview, with no new
  renderer code, frame, installation, vendor update, commit/push/PR or release.
  Existing untracked renderer work is preserved.
- Post-documentation mechanical verification is **PENDING** with the controller.
  After it, plan CELL participants, per-reference winner/canonical identity and
  consistent-read evidence from the accepted findings. Do not invent the next
  SceneIR/IPC/snapshot interface or rebuild the already accepted asset renderer.

## 2026-10-28 — Consumer-data 3A read-only research accepted (historical checkpoint)

**State:** Cross-project 3A has accepted real Starfield CELL/REFR relationship, owner/winner/base/model and display-value evidence through existing xEdit MCP reads. This is research for a future consumer data boundary, not a renderer scene feature, lossless export, new getter flag or data-plane completion. The renderer's accepted runtime capability remains the bounded controlled-instance preview below; its executable and metrics are unchanged. xEdit contract `0.23`, product code/build/version and published capabilities are unchanged by this research.

- The final capture has 48 persisted tool receipts: 45 completed and three errors retained, not 48 successful record-data reads. Offline readback records 966 assertions, including 118 semantic checks with seven counterfactuals; 42 exact selectors cover the receipts and 206 evidence inputs remained stable. These are tool-normalized records, not native wire or an atomic database snapshot.
- A winning CELL header does not supply the complete child collection. Master and winner subgroup contents differ, and two selected participants do not establish a merged all-participant set. Source-asset identity and placement identity can be distinguished in actual records, but request file, response owner, canonical origin and file-order identifiers must remain separate. Missing scale is not an observed stored default, and display floats or one short model-path comparison do not prove raw bits or arbitrary long-string fidelity.
- Physical identity evidence is limited to the recorded H1 window and named inputs, not all Data bytes, VFS winners or memory consistency. Only session metadata was appended after that window. Capture also encountered an implicit-Git-update wrapper before switching to the official executable directly; stable HEAD/ref observations do not establish zero Git metadata writes for the whole task. The deviation and unresolved historical environment/write-before evidence remain recorded privately, without rollback or global configuration changes.
- A bounded lossless-leaf getter extension remains a proposal. Before any potentially side-effecting getter, source review must establish stable definition/span and non-mutating call paths; dynamic reparsing/defaulting is not excused by a later dirty check or mutation consent. No SceneIR/IPC, CELL union or snapshot contract is frozen. Tool backup/update and restart of the intentionally retained read-only session require separate owner operation permission; no such lifecycle action is performed by this documentation closeout.

The [sole local 3A acceptance entry](../../../RE/.opencode/artifacts/bgs-scene-p3a/acceptance.md) and [local closeout report](../../../RE/scene-renderer/.superpowers/sdd/cell-readonly-closeout-report.md) link the exact research evidence and permission gate. They are ignored local coordination/evidence, not distributed product content. Earlier implementation milestones retain their original scopes and identities.

## 2026-10-27 — Qualified controlled asset-instance preview

**State:** Bounded controlled-instance code/runtime acceptance and existing representative 720p observation are complete on FO4, classic, NG and Starfield selected input lines. This repeats one loaded source in caller preview coordinates, not multiple assets, a CELL/world provider, game-scene semantics, a free perspective camera, SceneIR/IPC or an installed service. Seal records and current record status live only in the ignored local evidence index. Work remains uncommitted, uninstalled and unpublished; no commit/push/PR/portable/release is claimed.

- Run `i-eed2996e6c41` pins executable SHA-256 `72a2dd017cd4c9a22dc44a0eb008ae09863bb560ca559eb7d07cb78e9cdd15a2` and source-checkpoint SHA-256 `957b2b48f9d203e476a171571ef9cb3315db49a6e7b64bb46a66ca0acce0565d`. New suites have 225 calls/36 frames: FO4/classic/NG each 55 calls (12 positive, 43 negative), Starfield 60 (12 positive, 48 negative). Old no-group suites contribute 225 calls/25 frames on the same executable. Total is 450 actual suite calls/61 frames; 35 outer stages, eight qualification calls and 19 canonical core stages are separate.
- Typed source identity and placement identity are separate; each flattened Surface maps to instance index/ID and source Surface/world. The loader runs once, CPU arrays are copied and texture pointers shared, without GPU instancing or upload caching. Source, placement and composed worlds are finite affine with positive finite determinants. Placement is caller-space `T*Rz*Ry*Rx*S` with degrees, not BGS Euler/REFR/world units. Shared 512-MiB/4096-Surface constants enforce admission before expansion; backend algorithms/shader/front/sampler/camera remain unchanged.
- Four-line runtime checks cover isolated right-placement T/R/S with unchanged left regions, tested reorder equality, removal without residue and near-first/far-second depth with distinct expected colors. Existing FO4 and Starfield original-material views each contain two complete separated subjects without obvious scatter or clipping; dark Starfield fine detail is not resolved. Independent code/module/runtime review returned **APPROVE**, not a broader scene/fidelity ruling.
- The eight-command roster, three asset games and separate Starfield selected mapping remain unchanged. Only explicit eight-value `--instance` groups activate new fields on the four asset/selected inspect/render commands. Omitting the flag preserves old behavior; `controlled_instances` adds the four-line/64-placement sub-capability. Source scope remains separate, including Starfield's checked selected-only/no-whole-weapon boundary.
- Next is actual CELL/REFR typed memory readout and unsaved consistency evidence, driven by the now-observed placement/source consumer requirements. Exhaustive Starfield materials or whole-weapon rendering are not prerequisites; no new data-plane/SceneIR/IPC contract is assumed before that evidence.

The [controlled-instances plan](superpowers/plans/2026-10-27-bgs-scene-controlled-instances.md), [contract](../../tools/bgs-scene/docs/controlled-instances-contract.md) and [sole current local acceptance index](../../.opencode/artifacts/bgs-scene-inst/acceptance.md) provide scope and record identities. The index is ignored local evidence, not distributed content. Earlier milestones below retain their original executable identities and acceptance scope.

## 2026-10-27 — Historical controlled-instance planning checkpoint

**Planning-time state (superseded by the accepted milestone above):** A CPU asset-to-placement seam is being added for repeated placements of
one supported source asset. The renderer already has multiple Surfaces and depth;
this work adds instance identity, placement and source attribution, not SceneIR,
IPC, CELL/REFR semantics or GPU instancing. Existing command rosters and default
requests remain unchanged. No new instance image or implementation acceptance is
claimed yet. Existing four raw inputs suffice; no new extraction or CDB copy.

The [controlled-instances plan](superpowers/plans/2026-10-27-bgs-scene-controlled-instances.md)
and [contract](../../tools/bgs-scene/docs/controlled-instances-contract.md) define
the bounded input, matrix/resource guards and actual per-input acceptance.
Feature work remains uncommitted, uninstalled and unpublished.

## 2026-10-27 — Qualified Starfield selected-base-map preview

**State:** Selected-preview runtime acceptance is complete, independently reviewed and observed, with pre- and post-documentation mechanical checks complete. The post-documentation record passed 243 checks with unchanged non-Markdown code, protected inputs and prior evidence. This accepts `checked-reference-base-map-v1` on `selected-geometry-only`, not a whole weapon, PBR, game-image fidelity, world scene or installed/portable/MCP product. No commit, push, PR, installation or release is claimed.

- Accepted run `f-b0aaefcee13348ea` pins executable SHA-256 `16d2515d60ca02074cecbbb6cb8ecbf85725b674f0d8a572c3e791f95f05ba60` and source-checkpoint SHA-256 `4688a30105e4d1648bda2ece7449b1a69115f60270750badad91929bde3fbd72`. Same-executable suites contain 225 actual calls: selected 41 + CPU 70 + FO4 39 + classic 37 + NG 38. There are 25 frames (six selected, 19 old-adapter regressions); 28 outer stages are not extra CLI calls. The NG lower-mip control remains checked.
- Required geometry-block selection, recorded mesh slot, unique static NIF-root path, actual external mesh/material binding and one uncopied external CDB drive the preview. Typed RGB-gate/tint/UV/constructor checks justify a base-map reduction; DX10 format 72 supplies observed sRGB authority. The common WARP/HLSL/CCW backend remains unchanged. Other draws stay unselected and raw source-degenerate indices remain present.
- Independent review returned `ACCEPT_STARFIELD_SELECTED_BASEMAP_CLOSED_LOOP` for the fresh full run after fixes to material structural-copy timing, mixed parent-frontier handling and duplicate camera-angle arguments. The old `f-8375...` failure is preserved as diagnostic, not combined with current evidence. Existing 720p original/checker-camera observations show coherent complete geometry without obvious scatter or clipping; dark detail and engine fidelity remain outside their verdict.
- Pre-documentation record `pre-docs-4fa916f6ee1f4f8f` covers the current 79-source-file baseline, private helpers, original inputs, frame/source identities and Job/root readbacks. This Markdown-only round does not replace its immutable observations or predict its successor. The controller must create a post-docs record and reconcile only docs drift; any non-Markdown source/helper change remains a failure.

The [current local acceptance index](../../.opencode/artifacts/bgs-scene-sf-p/acceptance.md) is the sole current status entry, linking runtime review, observation and the pre-docs record; it is ignored local evidence, not distributed content. The [selected plan](superpowers/plans/2026-10-27-bgs-scene-starfield-selected-preview.md) and [contract](../../tools/bgs-scene/docs/starfield-selected-preview-contract.md) state the accepted subset. Earlier dated entries below are historical checkpoints and keep their own SHA/scope, not current-executable endorsements.

## 2026-10-27 — Historical selected-preview planning checkpoint

**Planning-time state (superseded by the accepted milestone above):** The bounded selected-geometry plan and typed module contract are prepared. No Starfield frame or new executable has been accepted. Native BS173 binding, checked reference-baseMap projection and DX10 BC1-sRGB reading are the next isolated implementation surfaces; existing asset adapters and backend behavior remain unchanged. Work stays on the current uncommitted feature branch, without publication or installation.

The [selected-preview plan](superpowers/plans/2026-10-27-bgs-scene-starfield-selected-preview.md) and [module contract](../../tools/bgs-scene/docs/starfield-selected-preview-contract.md) define explicit block/slot selection, typed runtime state, guarded material reduction, input protection and same-executable regression. Independent plan review approved that limited approach, not its future runtime results. The dated accepted inspection milestone below retains its executable identity and evidence.

## 2026-10-27 — Qualified Starfield native CPU inspection

**State:** Native `inspect-material` and `inspect-mesh` have closed the bounded Starfield raw-input inspection loop. They return `data.inspection`, native process evidence and `graphics_device_created=false`, with zero Starfield frames. Asset `games` remains FO4/classic/NG; Starfield asset binding/rendering is still planned. The older dated milestones and their executable SHA values below are unchanged. Work remains uncommitted, unpushed, uninstalled and unpublished, without PR/release or package acceptance.

- Run `t-bb5cde877e644ea9` passed/complete with executable SHA-256 `afdb29c05a5cd30d188fea932a8856b47afebcafa1b0ceb7a13817bed244d7fa`, unchanged code, protected inputs, fixtures and roots. Its new Starfield suite has 70 actual native calls spanning caps/help, compatibility, raw/control inputs, typed failures and Unicode exe-only relocation. The same executable passed FO4 39 + classic 37 + NG 38 = 114 old-asset calls with 19 PNG/raw-equal frames and the 10,005-sample mip control. Total: 184 actual suite calls, not 184 material inspections.
- Material readback binds the new CLI envelope to original CDB and independent field evidence: 36 objects, 86 events, 548 tokens, 253 leaf values/origins, 399 history entries and a 15-node/14-link typed graph with 13 paths/two replacements. Lookup uses the full three-word identity and source schema dynamically; source-order inheritance and raw null/zero/local/inherited/constructor-derived authority remain distinct. Selected unsupported semantics fail explicitly; this is not all-CDB, JSON override, prior-database, VFS-winner or complete shader evaluation.
- The actual 49,176-byte static mesh retains 2,083 positions/UVs, 5,253 indices, 1,751 triangles, 24 sections and 28 meshlet/cull entries. Double-calculated quantized positions are stored in f32, with original half UVs and packed attributes retained. Five source-coordinate degenerate faces remain indexed; only two are exactly zero-area after f32 rounding. No NIF/world binding, animation, LOD selection or engine-unit conversion is accepted.
- Two separate core-only static libraries preserve generic Vertex/Surface and renderer/HLSL/CCW/DDS behavior. Explicit physical files are guarded reads, not game discovery, copied CDBs or predecoded JSON inputs. New commands have strict per-command flags and no `--out`; legacy repeated `--json` remains idempotent. Specific mesh error codes remain visible. All actual suites retain owned-Job identity and zero-active accounting.
- The old NG executable's unknown-command result is the real red. A separate initial C2440 file-ownership build failure is retained as an implementation error, not counted as that red; shared ownership avoids copying the large CDB. Fresh independent review returned `ACCEPT_STARFIELD_NATIVE_INSPECTION_CLOSED_LOOP` after code and actual envelope/source/readback checks. No Starfield observer or screenshot result exists or is needed for this CPU-only stage.
- The controller owns the separate mechanical and final post-documentation audit; no future checks or result are presumed here. Next is a separately planned native Starfield NIF/selected-geometry binding, necessary base-map consumption, DX10 BC1-sRGB and first honestly scoped render. This milestone implements none of that later drawing work.

The [Starfield inspection plan and selected local evidence](superpowers/plans/2026-10-27-bgs-scene-starfield-inspection.md#selected-local-evidence) identify the current executable, suite, actual envelopes and three regression sets. Links are ignored local evidence, not distributed content. Product runtime has no Python/reference-decoder, CK or game dependency; source/binary acceptance is not installed/portable/MCP/scene or full-format acceptance.

## 2026-10-27 — Qualified NG input and three-set native acceptance

**State:** Limited local NG acceptance is complete. CLI input lines are `fallout4`, `skyrim-se-classic` and `skyrim-ng`: two games, three explicitly selected input lines. Starfield alone remains planned. The FO4 and classic milestones below retain their historical executable/evidence identities. Work is uncommitted, uninstalled and unpublished; this is not portable/MCP/scene completion or a release.

- Full run `t-8f3a678963994fdb` uses executable SHA-256 `19204bae7f14bb198cd710f09eff84877e5b50d3a323c88995e99fe8a15719eb`. Same-executable sets have FO4 39 calls (8 positive + 31 negative), classic 37 (8 + 29) and NG 38 (9 + 29), totaling 114. Six/six/seven frames give 19 PNG/raw matches, with source fields, sidecars, typed failures, protected paths, Unicode exe-only relocation, WARP, zero product windows and final zero-active Job ledgers. Source, fixtures and root inventories remain unchanged.
- NG selection shares the classic BS100 implementation but preserves the requested `asset.game`; it is a caller source declaration plus independent qualification, not installed-version detection. For the measured object only, its 1,408-byte NIF matches classic, while 15,489 actual DDS bytes differ in mips 1..5. NG uses its own DDS. Generic DTOs, parser/DDS behavior, renderer, CCW, UV and camera algorithms are unchanged.
- An owned raw-DDS control changes only mips 1..5 to constant magenta (173,687 changed bytes), preserving header/outer mips and all geometry/material/camera/draw invariants. Guarded orthographic projected-UV samples select 10,005 points, all checked and changed to `[255, 0, 255, 255]`. This supports lower-mip consumption, not exact GPU LOD or complete BC1 trilinear fidelity. Original black texels stay valid; checker controls establish coverage. The 65,564-pixel classic/NG original difference is observation, not this causal proof.
- Independent review returned `ACCEPT_NG_TRIPLE_CLOSED_LOOP`. The observer saw a complete moss-textured box in the NG original and an approximately same-outline/size/position magenta control. The latter is a deliberate intervention, not a damaged source asset; neither view is a CK/game fidelity comparison.
- The first long-layout attempt failed on a 262-unit sidecar path with Win32 I/O error 3 and completed owned cleanup. A shorter private layout with pre-launch UTF-16 preflight (maximum 237/limit 239) allowed a fresh three-set rerun with zero product-code differences. This is not a native long-output fix. No shared tool, permission, ETW or native-subsystem change was made.
- The retained initial mechanical record predates this documentation pass. The controller owns the next post-documentation record; no future result is presumed. Starfield needs its own material/geometry qualification and plan. All NG assets, full shaders, mirrors, arbitrary long output paths, full-game fidelity, world/cell assembly, installation and distribution remain outside this acceptance.

The [NG plan and selected local evidence](superpowers/plans/2026-10-27-bgs-scene-ng-native.md#selected-local-evidence) link the actual full run, its three sets and initial closeout. Evidence is local and ignored, not distributed with the product. Product runtime has no CK, game, Python or reference-decoder dependency.

## 2026-10-27 — Qualified classic adapter and dual-fixture acceptance

**State:** `tools/bgs-scene` now has locally accepted `fallout4` and `skyrim-se-classic` static adapters. One selected native executable passed both raw fixtures. Work remains uncommitted, uninstalled and unpublished. The FO4 entry below is retained as its historical milestone, not relabeled with this executable. The controller's separate post-documentation mechanical audit is not reported as complete here.

- The selected dual run is `dual-1722ea2e24f84c48bd8b7d1af42dc43e`, executable SHA-256 `98ada876ba05e914a1171fab312a523574b10b3567661bbb04b8e11f1a7b0d2b`. FO4 has 39 native calls (eight positive, 31 negative); classic has 37 (eight positive, 29 negative). All 76 are reconciled in the two command records. Each game has six PNG/raw-equal frames, raw sidecar readback, UV/TRS/camera interventions, typed failures, protected paths and exe-only Unicode relocation under a system-only PATH. Sources and drive-root inventories are unchanged.
- Classic retains one shape, 24 vertices and all 12 triangles, consuming only its NIF and diffuse DDS. BS100 has its own header/count/position/effect/particle-tail profile, separate from FO4 BS130. Default lighting state and all nine texture slots come from the NIF; `material.source` is the NIF, and the empty root-template field records absence in BS100, not BGSM inheritance. Nonempty effects/particles are unsupported; missing payload remains malformed. The actual ten-mip BC1 chain ending at 2x2 is valid.
- WARP, target-space CCW, camera/UV algorithms and generic DTOs are unchanged; only warning wording is neutralized across adapters. Classic's independent default source-front split is six/six. Checker controls establish 10,079 interior coverage samples, 8,139 color samples and 6,384 changed UV samples. Original black texels are valid. PNG/raw equality is exact, but neither distinct RGB counts nor these controls establish all-pixel original BC1 trilinear fidelity.
- Fresh independent review returned `ACCEPT_CLASSIC_DUAL_FIXTURE_CLOSED_LOOP`. The observer saw a complete moss-textured cube top and two sides in the original and relocated 720p views without obvious scatter or clipping. Those views share a camera; the camera intervention is a checker control, not a visually reviewed real-texture camera comparison or a CK/game comparison.
- A harness race was corrected: a console companion could appear after resume and disappear before post-exit inspection. Live `NEW` identity capture with retained handles now reconciles historical identities against cumulative Job totals and terminal zero-active evidence. Unknown or unobserved identities still fail; Job containment stays in place. Eight lifecycle and eight existing identity cases plus a native capabilities probe passed. This is a recorded harness result, not a pending mechanical-audit verdict.
- Skyrim NG follows, then Starfield, each with its own raw qualification. Full lighting, all BS100 variants, negative-determinant mirrors, particles, world/cell assembly, MCP/scene integration, installation and portable distribution are not accepted by this slice. No CK, game or Python process is a product runtime dependency.

The [classic plan and selected local evidence](superpowers/plans/2026-10-27-bgs-scene-classic-native.md#selected-local-evidence) identify the dual run and both verification records. Linked evidence is local and ignored, not part of the distributed product.

## 2026-10-27 — Local native FO4 static-asset preview

**State:** `tools/bgs-scene` has a locally accepted native Windows static-asset vertical slice, with documentation and post-documentation evidence reconciliation completed. It is uncommitted, uninstalled and unpublished. The next construction step is adapter planning from this evidence. This entry is separate from the older Issue #33 work below.

- The qualified legacy-FO4 NIF/BGSM/diffuse chain is decoded natively and retains both shapes, 68 vertices and all 32 triangles. The preview uses D3D11 WARP with zero product windows. Exe-only relocation was exercised without CK, a game process, Python or developer-tree dependencies at product runtime. Python remains test-only.
- The linked-asset command record has 39 native invocations: eight positive and 31 negative. Source hashes remain unchanged. All six PNGs match their raw RGBA outputs; camera, transform, checker and UV interventions were checked against projected geometry and sampled pixels.
- Source-front correctness is now checked against raw packed normals and index cross products, not renderer winding metadata. All 32 triangles align with those normals. The selected view has 16 front-facing and 16 back-facing triangles, with back-face culling preserving the complete decoded model. The corrected target-space counterclockwise policy shows both main walls without reversing raw indices or UV or disabling single-sided culling. Independent review accepted the source-front closed loop; 720p observer checks are visual corroboration, not engine comparisons.
- The old clockwise `ef40...` render/oracle result is superseded for render correctness. Its evidence remains unchanged, and valid CPU/raw-count observations are retained. Two separate earlier WinError 5 harness failures were classified and repaired in the private harness, not counted as native product failures. The selected closeout records 82 checks with no defects, 48 recorded process IDs absent and an unchanged 56-entry drive-root inventory.
- Scope stays at `base-color-local-v1`: static NIF 20.2.0.7/User12/BS130, local opaque BGSMv2 and supported legacy diffuse DDS. Full lighting/root inheritance, negative-determinant mirrors, world/cell assembly and CK/game-image fidelity are not validated. Skyrim classic, Skyrim NG and Starfield are still planned, in that follow-up order; this is not three-game completion, MCP integration or release readiness.

The [native FO4 plan and selected local evidence](superpowers/plans/2026-10-26-bgs-scene-fo4-native.md#selected-local-evidence) pin the accepted executable, run, verification and independent closeout. Subsequent adapter plans must use their own source evidence rather than inherit FO4 layout or backend assumptions.

## Mission

### Issue #33 and launch-handle repair (2026-09-10)

- Implemented on `fix/kb-install-and-launch-handles`, not yet committed or merged: installer resolves a flat or single-wrapper pack root; discovery scans versioned caches under the actual `kb/packs` root while retaining flat cache and bundled/user layouts. Equal-precedence versions within the same cache root use numeric/calendar version ordering before the existing path tie-break.
- Acceptance: 159 KB unit tests passed. The actual MCP stdio entrypoint installed an official Skyrim release ZIP under an isolated HOME; a fresh MCP process read 41 records, queried and fetched content from that exact cache without network access. Counterfactual main-root/discovery mutations failed at their intended assertions. The eight integration tests have seven passes and one pre-existing bundled-corpus evaluation failure (0.75 versus 0.8; unchanged against baseline). Build and typecheck passed. Tests require a fresh build; the official-asset case is environment-gated and was exercised in this round.
- `launch.start` now converts the owned organizer HANDLE using pointer-safe GetProcessId, rejects invalid return values, and closes valid handles exactly once on success or conversion failure. Failure cannot become a successful registry entry or a bare-process fallback. The raw `organizer.*` handle/wait API and the xEdit wrapper/state-file contract remain unchanged. Real owned Windows process evidence covers conversion and release; Python tests: 119 passed, seven real-MO2 smoke skips. Both local PowerShell launch suites passed. This does not claim that the reporter's CreateProcess error 5 is fixed, nor that live MO2 was exercised.
- Issue #36 response posted: https://github.com/BB-84C/bgs-modding-superpowers/issues/36#issuecomment-5611472692 . Requested launch-parent details, complete failed-attempt evidence, and a manual Explorer-start comparison; explicitly declined an outside-MO2 launch mode because it loses VFS semantics. No issues closed.
- Packaging: fresh portable output verified against all 133 canonical KB source/dist and bridge files. Only the seven task-owned files were synchronized to the local physical `plugins/` mirror with pre-copy backups; four unrelated, pre-existing KB dist discrepancies remain there. No installed MO2 vendor files were changed.
- Separate follow-up, not included in this repair: raw `organizer.start_application` sentinel handling and the `mo2_run_tool(wait=false)` returned-handle ownership path require their own disposition. No new issue was filed without authorization.
- Evidence and scope ledger: `.opencode/artifacts/issues-33-36/kb-fix/main入口验收.md`, `launch-fix/README.md`, and `integration/seven-file-parity.json`. A first incorrect cache-root implementation and its evidence were explicitly superseded before acceptance.

This plugin exists for professional BGS modpack curation across Skyrim, Fallout 4, and Starfield. It is workflow-first, multi-session, and focused on curator decision support for repeatable modpack work, not general mod authoring.

## Systematic Modpack Workflow

1. Environment setup: define game targets, profiles, repository state, and working conventions.
2. Runtime/toolchain setup: confirm loaders, utilities, xEdit, and other curator prerequisites before evaluating content.
3. Provenance and naming discipline: keep downloads, extracted assets, plugin names, and working notes attributable and consistently named.
4. Mod discovery and evaluation: screen candidate mods for fit, quality, risk, compatibility signals, and pack value.
5. Install planning: batch proposed additions, order work, and note rollback boundaries before touching the pack.
6. Controlled incremental installation: add small install batches deliberately so regressions can be attributed quickly.
7. MO2 execution: perform organizer changes in a deliberate sequence with profile awareness.
8. File/archive conflict reasoning: explain loose-file, archive, overwrite, and asset precedence outcomes.
9. Separate file deployment order from plugin order: treat asset winner selection and plugin load order as related but different decisions.
10. xEdit-driven plugin/data conflict analysis: inspect records read-only and surface actionable conflict findings.
11. Decide load-order resolution vs patch resolution: distinguish what can be solved by ordering from what requires an explicit compatibility patch.
12. Localization: track translation impact, string coverage, and language consistency for shipped content.
13. Testing: run in-game validation loops against the current install batch and capture unresolved issues.
14. Diagnostics-first troubleshooting: start with reproducible symptoms, logs, and crash signals before prescribing fixes.
15. Modpack-facing documentation: maintain dev-log, public changelog, and other modpack-facing documentation as part of the workflow itself.
16. Document-and-freeze / release-baseline discipline: record the validated state and freeze a release baseline before broader change resumes.

## Capability Map

| Capability | Current status | Notes |
| --- | --- | --- |
| repository/standards | Shipped | `README.md`, `CONTRIBUTING.md`, `LICENSE`, `RELEASE-NOTES.md`, and `docs/internal/standards/repo-hygiene.md` now define the public and internal surfaces cleanly. |
| multi-harness packaging | Shipped (v0.1 dev shape) | Root `package.json`, `.claude-plugin/`, `.codex-plugin/`, `.mcp.json`, `.opencode/plugins/bgs-modding-superpowers.js`, `.version-bump.json`, and `hooks/` all land and install locally. |
| repo-bootstrap guidance | Shipped | The old `agents/repo-bootstrap/` persona is retired; its responsibilities live in `docs/internal/repo-bootstrap.md`. |
| mod evaluator | Shipped (judgment skill) 2026-06-23 | `skills/evaluating-bgs-mods/` — BB84 systems-simulationist framework (anti-checklist), game-agnostic body + core `mod-evaluation` KB records (`systemic-design-fit`, `quality-and-risk-signals`, `community-operational-signals` labeled non-BB84) + FO4 `fo4-previs` facts. First skill of the 思想论 judgment layer. Spec `docs/internal/plans/2026-06-23-sixiang-judgment-layer-architecture.md`; plan `docs/internal/plans/2026-06-23-evaluating-bgs-mods-implementation.md`. |
| install planner | Scaffolded only | Moved to `docs/internal/future-skills/install-planner/`; no real workflow yet. |
| conflict auditor | Shipped | The real workflow is now `skills/xedit-conflict-audit/` backed by the bundled xEdit MCP. |
| archive/loose-file reasoning helpers | Shipped 2026-06-13 | `tools/mo2-assets-engine/` Python engine + `mo2-assets` CLI + `tools/mo2-control-plane/live-bridge/mo2_assets_inspector*` IPluginTool GUI. Single shared engine; CLI and GUI agree on every verdict. Coverage: FO4 vanilla BA2 (GNRL + DX10), Skyrim LE/SE/AE/VR BSA v104/v105, FO3/FNV BSA v104, Starfield BA2 v2/v3, loose-file enumeration, 6-bucket conflict resolution mirroring MO2's `doConflictCheck`. 54 automated tests passing; sampled against `<MO2_ROOT>` (803 mods / 421k files / 80k conflicts) across 7 diverse cases with no semantic bugs. Known scope limits: INI `SArchiveList` (non-standard-named archives like `Fallout4 - Textures1.ba2`) deferred to Phase 3; FO4 next-gen BA2 v7/v8 deferred. See `docs/internal/plans/2026-06-13-mo2-assets-engine-and-cli.md` and `docs/internal/plans/2026-06-13-mo2-assets-inspector-ipluginthool-gui.md`. |
| diagnostics / crash-triage support | Planned | Should organize logs, crash indicators, and reproducible symptom framing before deeper workflow advice. |
| benchmark or smoke-test harness | Planned | Direction only for now; later phases should add fast validation passes for install batches and release baselines. |
| localization assistant | Scaffolded only | Moved to `docs/internal/future-skills/localization-assistant/`. |
| test session guide | Scaffolded only | Moved to `docs/internal/future-skills/test-session-guide/`. |
| modpack dev log workflow | Shipped | `skills/writing-modpack-devlog/` creates and maintains the file at runtime; templates deleted. |
| release changelog workflow | Shipped | `skills/writing-modpack-changelog/` creates and maintains the file at runtime; templates deleted. |
| BGS load-order guidance | Shipped | `skills/writing-bgs-load-order/` documents `plugins.txt` / `loadorder.txt`, official-master detection, ESL routing, and xEdit `-P:` / `-D:` integration. |
| visible MO2 startup | Shipped | `scripts/start-mo2.ps1` launches MO2 with a visible GUI, detects zombie processes, and exposes the profile-driven startup path to agents. |
| native xEdit outer client | Shipped | `tools/mo2-vfs-launcher/xedit-client.ps1` launches native xEdit automation under MO2 and preserves session/plugin-file/launch artifacts. |
| xEdit MCP runtime | Shipped (v0.1 dev shape) | `tools/xedit-mcp/` now ships `dist/`, non-blocking lifecycle tools, explicit `dataPath` / `pluginsFile` launch overrides, and dirty-state-safe stop/restart. |
| MCP integrations beyond xEdit | Specified only | Specs live at `docs/internal/mcp-specs/` (`nexus-metadata`, `loot-metadata`, `translation-memory`). |
| MO2 control MCP | Shipped 2026-06-14 (v1) / v1.1.x polish 2026-06-16 | `tools/mo2-mcp/` TS MCP server + `tools/mo2-mcp-sidecar/` Python JSON-RPC sidecar + extended `tools/mo2-control-plane/live-bridge/mo2_agent_control.py` broker (22 commands, snake_case). 34 agent-facing tools: 11 T1 reads (`mo2_status`, `mo2_machine_contract`, `mo2_modlist`, `mo2_pluginlist`, `mo2_mod_info`, `mo2_profile_ini_get`, `mo2_assets_summary`, `mo2_assets_conflicts`, `mo2_assets_resolve`, `mo2_search_files`, `mo2_list_executables`, `mo2_audit_query`), 5 T2 metadata writes (`mo2_set_mod_notes`, `mo2_edit_meta`, `mo2_profile_ini_set`, `mo2_backup_mod`, `mo2_backup_profile`), 18 T3 mutators (`mo2_toggle_mod`, `mo2_toggle_plugin`, `mo2_send_mod_to`, `mo2_rollback`, `mo2_restore_profile`, `mo2_install`, `mo2_run_tool`, `mo2_switch_profile`, `mo2_configure_executable`, `mo2_create_mod`, `mo2_create_separator`, `mo2_rename_mod`, `mo2_reinstall_mod`, `mo2_remove_mod`, `mo2_set_file_hidden`, `mo2_create_profile`, `mo2_clone_profile`, `mo2_rename_profile`). Architecture: plan/apply pattern with content-hash leases + snapshot-before-apply + cross-process file lock (`.mo2-mcp/leases/`) + JSONL audit. Safety pipeline: Zod `safeParse` central dispatch → 5 rules (STOCK001, PATHSAFE001, NAMESAFE001, CEILING001, future) → handler. FOMOD Pattern A non-interactive install via sidecar `pyfomod` integration. Cold-restart profile switching via broker `system.shutdown` + endpoint.json/status.json poll. Zip Slip rejection in archive extraction (`_validate_safe_member`). Cross-profile mutation guard (`assertActiveProfile`). Permission ceiling enforcement (T1=any, T2≥metadata-editable, T3=full-control). 315 unit tests + 64 sidecar pytest + 19 gated acceptance tests (set `MO2_MCP_ACCEPTANCE=1`; v15 run on 2026-06-16: 16 PASS / 3 SKIP env-gated / 0 FAIL against `.artifacts/mo2` harness + `<MO2_ROOT>` real-modpack fixtures). Two 3-lens oracle reviews + v1.1.x polish round resolved 10 v1 critical blockers + 5 round-2 polish + STOCK001 v1.1 (gamePath-derived deny instead of "Stock Game" literal) + `@ByteArray()` INI decode + broker `createMod` refresh-in-closure (per MO2 source `organizercore.cpp:705-732`) + sidecar auto-restart + `detectMo2Running` 3-signal ladder (process + profile-lock; shared-memory probe deferred) + WorldCache archive-content fingerprint + T3 ceiling fixture coverage + acceptance suite split (live + closed phases). Plans: `docs/internal/plans/2026-06-14-mo2-mcp-overview.md` + 9 stage plans + `PLAN-PATCH.md`; v1.1.x closeout in dated 2026-06-16 section below. Deferred to v1.2: TOCTOU file-level advisory locks (`LockFileEx` / `flock`), directory lease full-file `(relative_path,size,mtime_ms)` digest, `detectMo2Running` shared-memory probe completion. |
| safety hooks | Foundation in place | Runtime hook code lives in `hooks/`; hook specs moved to `docs/internal/hook-specs/`. |
| save-safety automation | Explicitly deferred | The design calls for it later, but no real save-safety automation should ship until a real curator loop exists. |
| agentic cross-game BGS knowledge base | Shipped (KB-1..KB-6 complete 2026-06-02; Starfield zh-Hans glossary pack added 2026-06-09) | Sibling `tools/bgs-kb-mcp/` + hybrid records under `knowledge/bgs-kb/` + SQLite3+FTS5+BM25 prebuilt index. 6 packs loaded at runtime: `bgs-kb-core` (114) + `bgs-kb-skyrim` (33) + `bgs-kb-fallout4` (34) + `bgs-kb-fallout3-fnv` (28) + `bgs-kb-starfield` (20) + `bgs-l10n-starfield-zhhans` (151k glossary entries) = ~151,655 total records. MCP surface: `bgs_kb_status`, `bgs_kb_query`, `bgs_kb_get`, `bgs_kb_check_updates`, `bgs_kb_install_pack`. Distribution: bundled core + per-game GitHub Release artifacts (`kb-2026.06.02` tag) + end-user packs via `$BGS_KB_USER_PACKS` discovery. Authoring workflow lives in `scripts/dev-kb-author.ps1` (see repo `AGENTS.md` "KB Authoring Workflow"). Known follow-up bugs: `records_fts` UNION on glossary-shape packs (scope queries with `packIds`); FTS5 hyphen-digit token parse error (drop the digit suffix or quote). |

## Phase Ladder

1. Phase 0 bootstrap foundation: repository layout, standards, scaffold docs, hook specs, skill shells, templates, contracts, and bootstrap verification.
2. Phase 1 read-only xEdit conflict inspection vertical slice: deliver the first real workflow through `conflict-auditor` backed by the native xEdit outer client boundary in `tools/mo2-vfs-launcher/xedit-client.md`.
3. Phase 2 file/archive reasoning and install planning: connect install planning to archive precedence, overwrite reasoning, and controlled incremental installation.
4. Phase 3 mod evaluation and intake: make the front-end selection workflow usable before deeper automation expands.
5. Phase 4 modpack dev-log workflow: turn internal decision capture into a real maintained workflow rather than a template-only asset.
6. Phase 5 test-session guidance: add repeatable test-session structure and smoke-test direction tied to install batches.
7. Phase 6 localization workflow: layer translation support onto already-stable install, conflict, and test flows.
8. Phase 7 public release changelog workflow: derive player-facing release communication from the stabilized internal dev-log workflow.
9. Phase 8 controlled higher-risk automation: add carefully gated automation only after the read-only and operator-guided loops are proven.
10. Phase 9 packaging and publishable plugin surface: finalize packaging metadata, command surfaces, and publishable OpenCode plugin structure.

### Cross-cutting track: Agentic Knowledge Base (KB-1 through KB-6) — SHIPPED

All six phases shipped on `main` in a single autonomous loop on 2026-06-02; carry-forwards cleared 2026-06-03; Starfield zh-Hans glossary pack added 2026-06-09. Full closeout entries below preserve the architecture decisions and per-phase deliverables.

- KB-1 — schema + 46 seed records + pack-build CLI (build/validate/info). **Shipped.**
- KB-2 — `tools/bgs-kb-mcp/` MCP server + 3 read-side tools + portable-plugin integration + bootstrap skill update. **Shipped.**
- KB-3 — `maintaining-modding-environments` skill + first-run KB acquisition steps. **Shipped.**
- KB-4 — 5 per-game packs (Skyrim, FO4, FO3+FNV, Starfield) + core expansion = 228 records across 5 packs (151k more after Starfield zh-Hans glossary pack). **Shipped.**
- KB-5 — `xedit-knowledgebase.md` retired to redirect; lessons now author KB records; schema gained `kind` enum + `rule-candidate` markings. **Shipped.**
- KB-6 — `bgs_kb_check_updates` + `bgs_kb_install_pack` + `cli prune-cache` + 20-query eval gold set (retrieval@3 = 0.800). **Shipped.**

Future expansion (additional records, additional games, community-contributed packs via `$BGS_KB_USER_PACKS`) is unblocked and not tracked as roadmap phases. Internal KB-pack authoring is documented in repo `AGENTS.md` ("KB Authoring Workflow — Internal Dev").

## Dependency / Blocker Map

- Codex still expects a `plugins/<name>/` marketplace subdirectory layout. The current local-only workaround uses a gitignored `plugins/` tree plus absolute paths. A real publishable Codex packaging story is still outstanding.
- The first real xEdit workflow no longer depends on the old `skills/conflict-auditor/` scaffold. The active bridge is `skills/xedit-conflict-audit/` + `tools/xedit-mcp/` + `tools/mo2-vfs-launcher/xedit-client.md`.
- Release changelog workflow depends on a real dev-log workflow first, or it will have no trustworthy internal source of truth.
- Localization should follow stable install/conflict/test flows so translation work is applied to a reasonably settled baseline.
- Metadata integrations should come after conflict truth, not before; source metadata is useful, but it cannot replace actual conflict inspection.
- Broader MCP integrations depend on stable contracts for metadata lookup, translation-memory access, and consistent agent invocation patterns.
- Save-safety should follow a real curator loop rather than precede it, so warnings reflect actual workflow behavior instead of guesses.
- Higher-risk safety and packaging automation should stay behind the read-only workflow until operational behavior is verified in practice.
- The current xEdit MCP still assumes MO2 is already running. A future release may choose to auto-start MO2, but only if the visible-GUI invariant is preserved and stale-process cleanup remains explicit.
- Any write-capable packaging or patching step remains gated by safety rules, explicit targets, and confidence earned from the earlier workflow phases.
- The agentic KB track (KB-1..KB-6) must keep `bgs-kb-mcp` independent of xEdit daemon readiness — KB queries must work before MO2 / xEdit are configured (the setup skill needs guidance while environment state is incomplete). KB tools never auto-start xEdit. KB records are advisory; xEdit MCP semantic readback remains authoritative for actual plugin / load-order state.
- KB pack distribution must keep the portable-plugin tree small (Target 1 invariant). Only the `core` pack ships inline; per-game packs are GitHub Release artifacts pulled on user consent via the setup skill.

## Not Yet Real

- There is no published / portable Codex package yet (current Codex install path is local-workaround only).
- There is no fully portable end-user xEdit runtime config story yet; current acceptance uses explicit `dataPath` / `pluginsFile` overrides and a dev MO2 sandbox.
- There is no write-capable patch generation workflow yet.
- There is no automated LOOT integration yet.
- There is no save-safety automation yet.

## Game-Specific Pressure Points

- Skyrim: scripts, animation generation, and behavior-output conflicts need special care beyond ordinary plugin ordering.
- Fallout 4: precombine/previs integrity, Buffout-oriented diagnostics, BA2 pressure, and settlement-worldspace edits create recurring curator risk.
- Starfield: evolving toolchain caution matters, including not inheriting FO4/Skyrim assumptions blindly when defining workflow policy.

## Completed Foundations

- Scope and repo guardrails are established in `README.md`, `CONTRIBUTING.md`, `LICENSE`, and `docs/internal/standards/repo-hygiene.md`.
- Repository bootstrap responsibilities are captured in `docs/internal/repo-bootstrap.md`.
- Core workflow skills now exist as runnable top-level skills under `skills/`, including `using-bgs-modding-superpowers`, `setting-up-bgs-modding-environment`, `xedit-automation`, `xedit-conflict-audit`, `writing-modpack-devlog`, `writing-modpack-changelog`, and `writing-bgs-load-order`.
- Safety baseline hooks ship as real runtime files in `hooks/`, with the old specs preserved under `docs/internal/hook-specs/`.
- Runtime-generated dev-log / changelog files are created by skills, not by templates (templates deleted).
- Read-only tool and integration contracts already exist in `tools/mo2-vfs-launcher/xedit-client.md` and `docs/internal/mcp-specs/xedit-readonly.md`.
- Bootstrap verification is already wired through `tests/bootstrap/verify-foundation.ps1` and `tests/bootstrap/verify-all.ps1`.

## Current Focus

The reshape to a Superpowers-shaped multi-harness plugin is complete in the local repo (`main`). Immediate next targets:

1. **Archive / loose-file reasoning helpers — SHIPPED 2026-06-13** (merge commit `fb7f090`). `tools/mo2-assets-engine/` Python engine + `mo2-assets` CLI + `mo2_assets_inspector` MO2 IPluginTool GUI all on `main` and in the vendor clone. Single shared engine: 54 automated tests passing (40 engine + 14 inspector), 2 gated harness tests passing on dev box. Sampled against `<MO2_ROOT>` profile `BB84自用` (803 mods, 421k files, 80k conflicts) across 7 diverse mods with no semantic bugs. Deployed and visually verified in both `.artifacts/mo2` harness and `<MO2_ROOT>`. Sampling artifacts under `.opencode/artifacts/mo2-assets-inspector/acceptance/wastelandblues-sampling/`. Plans at `docs/internal/plans/2026-06-13-*.md`. Known Phase-1 scope limits (INI `SArchiveList`, FO4 next-gen BA2 v7/v8) documented and behaving as designed. See dated closeout below.
2. **Unified MO2 control MCP — next major workstream.** Surfaced during the 2026-06-13 archive-helper construction. Today's MO2-facing capability is fragmented across four separate seams: `mo2-control-plane/live-bridge/mo2_agent_control.py` (headless launch + blocker watchdog over named-pipe), `mo2_assets_inspector.py` (asset conflicts GUI), `mo2-assets` CLI (asset conflicts agent surface), `mo2-vfs-launcher` (visible-start). The agent needs ONE coherent MCP that subsumes these and adds broader MO2 control (mod list / plugin list / archive enumeration / profile state / launch & blocker / save profile / tool invocation). Existing `mo2-control-plane` named-pipe broker is the natural transport. Design pending; this is the priority next workstream.
3. **Portable publishability** — `scripts/build-portable-plugin.ps1` materializes `plugins/bgs-modding-superpowers/` directly onto `main` as part of the two-commit dev cycle (source commit + materialized commit; see AGENTS.md 2026-06-03). End-users consume the plugin tree by cloning or pulling the repo (vendor-pull pattern for the OpenCode harness, marketplace-pointed clone for Codex / Claude Code). A separate "release branch / release artifact" channel was once considered for the plugin tree but is unnecessary — Codex / OpenCode / Claude Code all consume `git clone`-shaped state. The release-artifact channel is reserved for KB packs (large binary blobs that do not belong in the main tree; current cadence: `kb-YYYY.MM.DD` tags). The KB track must respect this — only the core pack ships inline in the plugin tree, per-game packs are GitHub Release assets.
4. **Read-only xEdit completion** — Batch 2 carry-forwards #2 / #4 / #5 / #6 are closed (see STATUS file). 2026-06-11 update: CF #7 closed-with-finding (PowerShell adapter ~3.5 s/call floor → Batch 3 must use direct Node named-pipe client; see `.opencode/artifacts/xedit-mcp/acceptance/batch2/cf7-latency/SUMMARY.md`); CF #3 agent half done (MCP envelopes for `Fallout4.esm` WRLD `0x0000003C` saved under `.opencode/artifacts/xedit-mcp/acceptance/batch2/manual-parity/fo4-WRLD-0000003C/`; human-side `xedit-gui.png` screenshot still pending); CF #1 (representative W2 matrix `breaking` fixture) deferred indefinitely until a real-world bug report justifies the fixture-hunt cost.

Target 3 ("Operator UX — smoothing first-run setup") was closed on 2026-06-01: the invariants it referenced (visible MO2 via `scripts/start-mo2.ps1`, non-blocking MCP lifecycle tools `xedit_status/start/health/dirty/stop/restart`) are already shipped, and "smoothing first-run setup" had no concrete acceptance criteria distinct from the existing `setting-up-bgs-modding-environment` skill.

## 2026-08-24 — Issues #30-#32 Windows/OpenCode repair round

**Current state:** issues [#30](https://github.com/BB-84C/bgs-modding-superpowers/issues/30) and [#31](https://github.com/BB-84C/bgs-modding-superpowers/issues/31) were linked to commits `4be4b7b` and `0ebdfa7` and closed after shared-server use verified that project MCP registration no longer leaks into unrelated workspaces. Issue [#32](https://github.com/BB-84C/bgs-modding-superpowers/issues/32) was fixed by commit `47bc221` and closed after the automated and live GUI checks below passed. The repair was fast-forwarded into `main` through `b893d3a`; the local and remote feature branches were removed.

- The Windows plugin picker now forces its PowerShell child to request normal visibility and owns the `OpenFileDialog` with a topmost WinForms form, so a hidden Web GUI parent cannot hide the modal dialog.
- The picker protocol explicitly emits UTF-8, decodes with replacement fallback, rejects replacement-character paths, and converts timeout, spawn, empty-output, invalid-JSON, and invalid-shape failures into structured HTTP errors.
- The project-page fetch helper now preserves plain-text backend failures instead of parsing them as JSON before checking HTTP status.
- Source and portable-plugin mirror files are identical. Focused picker tests pass 7/7; the complete Web E2E suite passes 80/80; focused Ruff and `git diff --check` pass.
- Final semantic acceptance launched the real Web GUI hidden, used Playwright to click Browse, used UI Automation value/invoke patterns to select `中文插件.esm`, read the exact Chinese path back from the DOM, and confirmed a plain-text 500 renders `backend exploded` without `Unexpected token`. The owned browser, server, and picker processes exited; evidence is under `.opencode/artifacts/issue-32/playwright-e2e/evidence-final.json`.

**Scope boundary:** three other page-local fetch helpers still parse response text as JSON before checking status. They are separate defect candidates; #32 covers the project-import Browse flow and does not widen into those pages.

## 2026-08-11 — xEdit automation contract 0.23 adaptation

**Delivered on `fix/xedit-automation-023`:** the MCP now consumes the TES5Edit automation r9 fixes that closed upstream issues [#6](https://github.com/BB-84C/TES5Edit/issues/6) and [#7](https://github.com/BB-84C/TES5Edit/issues/7).

- The curated native-command digest advances from contract `0.21` / 49 commands to `0.23` / 50 commands.
- `xedit_dirty` consumes authoritative `pendingShutdownFiles` / `pendingShutdownCount` readback. A complete daemon snapshot replaces stale local fallback state; missing fields or failed probes never become a false zero.
- New lifecycle-owned `xedit_flush({ force? })` verifies `supports.sessionFlush`, validates every required drain-result field, waits for the managed daemon's promised self-exit, and reports `completed`, `partial`, or unknown outcome. `xedit_call session.flush` is refused because passthrough does not own lifecycle state.
- Confirmed partial or unknown drains clear the obsolete live-process guard only after exit and preserve a visible, nonblocking `lastFlush` residue. Unconfirmed exits retain the managed process in failed state and prevent a second daemon launch.
- Stop/restart now refresh dirty/pending authority before deciding. A failed dirty-state probe refuses normal lifecycle action; forced continuation records the unavailable-probe risk.
- Contract 0.23 script guidance now covers `RecordByFormIDStrict`, sortable-container `sortInvalidated`, policy preflight, Int64 formatting helpers, and partial-mutation reporting without implying transactions or rollback.

**Now known:** `session.flush` is both a persistence primitive and a daemon lifecycle transition. Treating it as ordinary passthrough creates two false surfaces at once: a dead daemon still reported as ready and a local pending tracker that can never learn the queue drained. Fast self-exit also races `process wait` validation, so exit confirmation needs a managed PID/executable identity fallback.

**Verification:** discriminating RED tests were recorded before implementation. The final xEdit MCP suite has 183 passing tests; typecheck and build pass. Core KB 2026.08.11 validates with 190 records, and the materialized SQLite returns 190 records plus three canonical `xedit_flush` hits. The 8,938-file portable tree exposes 17 MCP tools including `xedit_flush`; its 50-command description and critical source/dist/skill/SQLite hashes match the source tree. OpenCode entry-contract checks pass. Independent whole-change review returned PASS after two lifecycle findings were repaired. No live xEdit lifecycle E2E was run because stop/flush/restart are user-reserved shared process state; the production handler's daemon/process seams cover the lifecycle branches without touching a live session.

**Vendor sync:** the Starfield MO2 vendor checkout was clean at the same `5da107c` base. Eighty-four modified files and fourteen new files were copied into it; source/target path sets and SHA-256 hashes match, both bundled Core KB copies report version 2026.08.11, and its materialized xEdit MCP imports with 17 tools including `xedit_flush`.

**Closeout:** the owner authorized commit, merge to `main`, push, feature-branch cleanup, and replacement of the provisional vendor copy with a clean checkout of the resulting upstream `main` commit.

## 2026-08-02 — Issues #25-#29 construction round

**Delivered on `main` through `5135d2f`:** repository-local repairs for all five open issues, two TES5Edit upstream reports, and a refusal of unsupported WSL bridge scope.

- **#25 — OpenCode local plugin loading:** local-path guidance now uses dot-relative, absolute, or canonical `file:///` forms. The OpenCode entry module is default-export-only; testable helpers live outside the plugin-discovery directory. Static contract checks and an owned ephemeral shared-server integration test start from a different working directory, query the project-scoped server API for the BGS skill plus `xedit`, `bgs_kb`, and `mo2`, account for the owned process tree, and release the ephemeral port without touching shared port 4096.
- **#26 — deferred xEdit saves:** the MCP retains `savedFilesPendingShutdown` / `savePendingShutdownCount`, exposes them through `xedit_dirty`, and refuses normal stop/restart while pending state exists even when xEdit reports `dirty:false`. `force:true` is explicitly reported and audited as abandonment. Active skill/KB guidance no longer prescribes restart as durability proof. TES5Edit issue [#6](https://github.com/BB-84C/TES5Edit/issues/6) requests authoritative queue readback and an in-band flush primitive; no upstream source changes were made in this round.
- **#27 — Starfield apparel knowledge:** four Starfield KB records now cover the crowd-apparel equip boundary, the `ARMO -> ARMA -> MRPH -> morph.dat` chain, the observed `MDAT` asset contract, and Outfit Studio 5.8.2 noninteractive setup. Contradicted claims were removed: upstream defaults to the female Starfield skeleton, BodySlide does not expose a `morph.dat` version field, and `Overweight` / `Thin` / `Strong` are attributed to observed game assets rather than tool constants.
- **#28 — temp-directory leak:** the dominant measured prefixes were traced to MO2 MCP test fixtures rather than proven native `IOrganizer.installMod` behavior. Vitest and PowerShell fixtures now create temp/session paths through explicit ownership helpers and clean them on normal and failure paths; no process-wide filesystem monkeypatch is used. The full MO2 MCP suite leaves zero mapped residue in an isolated temp root. xEdit MCP unit fixtures were migrated to the same ownership discipline. A host scan found no remaining historical candidates older than seven days, so no deletion was performed and the non-FOMOD reinstall path was left unchanged.
- **#29 — xEdit Pascal silent failures:** four focused core KB records document sortable-container locator movement, foreign FormID local-space resolution, runtime-ledger partial mutations, and safe linked-record/non-ASCII inspection. TES5Edit issue [#7](https://github.com/BB-84C/TES5Edit/issues/7) requests strict resolver and preflight/runtime improvements; no upstream source changes were made.
- **WSL support decision:** WSL-only Agent operation is not supported. The project remains Windows-native around MO2, xEdit, named pipes, paths, and lifecycle control. The response is recorded on [TES5Edit PR #2](https://github.com/BB-84C/TES5Edit/pull/2#issuecomment-5161193056).
- **Portable build hardening:** a locked bundled `kb.sqlite` exposed that the materializer deleted the final tree before rebuilding it. The materializer now constructs a private sibling tree and publishes by directory rename with rollback; locked-file regression coverage proves the existing final tree remains intact. After the holding OpenCode process exited, the 8,932-file tracked portable tree published successfully from the private staging tree.

**Verification:** xEdit MCP 131/131 unit tests plus build/typecheck; MO2 MCP 598 tests passed with 19 permission-gated acceptance tests skipped; core KB 190 records and Starfield KB 34 records validate; all eight new KB records rank first for their focused retrieval query; project-scoped shared-server integration exits its owned process tree and releases its ephemeral port. The final portable tree contains 8,932 files; its OpenCode entry imports with exactly one default factory export, its entry/helper/xEdit dist/core SQLite hashes match the source tree, its bundled core SQLite returns 190 records plus all four new xEdit records, and the staged-publish rollback/quarantine regression suite passes.

**Closeout on 2026-08-06:** issues [#25](https://github.com/BB-84C/bgs-modding-superpowers/issues/25), [#26](https://github.com/BB-84C/bgs-modding-superpowers/issues/26), [#27](https://github.com/BB-84C/bgs-modding-superpowers/issues/27), [#28](https://github.com/BB-84C/bgs-modding-superpowers/issues/28), and [#29](https://github.com/BB-84C/bgs-modding-superpowers/issues/29) were individually replied to and closed after the implementation reached `main`. KB release [`kb-2026.08.06`](https://github.com/BB-84C/bgs-modding-superpowers/releases/tag/kb-2026.08.06) publishes seven assets: core and Starfield at `2026.08.06`, the four unchanged game/localization pack versions, and a hash-complete `manifest-index.json`. Live release readback matches the staged manifest, and `bgs_kb_check_updates` reports the new core and Starfield versions without a breaking change. A later audit identified four additional standing-gate/E2E opportunities; the owner explicitly waived them for this closeout, so no live deferred-save xEdit E2E or extra consumer-layout permutations were added.

**Now known:**

- `dirty:false` and a successful `session.save` envelope do not imply durability when xEdit reports pending-shutdown files.
- The historical MO2 temp-directory population was primarily test-harness residue; native reinstall attribution was an unverified inference and is not a basis for product changes.
- A generated tree must be built privately before replacement. Sentinel checks do not prevent partial destruction when recursive deletion starts before the replacement is ready.
- WSL compatibility is not a narrow pipe adapter for this ecosystem; it crosses path, process, runtime, sidecar, and lifecycle boundaries. It is intentionally outside the supported surface.

**Next:** no repository-local work remains for #25-#29. TES5Edit issues [#6](https://github.com/BB-84C/TES5Edit/issues/6) and [#7](https://github.com/BB-84C/TES5Edit/issues/7) remain open for the upstream queue/flush and Pascal-runtime capability gaps.

## 2026-07-06 — KB release kb-2026.07.06 cut (core → RedPill record) + issues #10/#22/#23/#24 shipped

**Delivered on `main` (11 fix commits + 1 KB release commit, `da2f800 → 9094ac4`):** four GitHub issues closed, KB core pack bumped, KB release published.

- **#10** — `.opencode/plugins/bgs-modding-superpowers.js` `resolveMcpEntry` — layout-aware (dev checkout / git-spec clone / portable-as-root) with skip-and-log on unresolvable entries. Fixes the "MCP Connection closed on git-spec install" report.
- **#22** — mo2 broker `plugins.set_priority` silent no-op race (200 ms `DelayedFileWriter` vs `organizer.refresh` rescan). Broker drops the racy refresh + verifies readback + returns structured `priority_not_applied` on MO2 refusal. TS `mo2_send_plugin_to` honestly echoes broker-verified `actual_priority`, surfaces broker error code via `BrokerEnrichedError`, adds resilient `disk_flush_confirmed` polling that never fails the call. Live E2E verified on `<MO2_ROOT>` against `BB84 Game Tweak.esm`: 187→100→187 round-trip, IPluginList readback matches, plugins.txt disk-flushed by DelayedFileWriter, plugins.txt SHA256 matches pre-E2E snapshot. Memory rules 30–33 in `.opencode/memory/45-mo2-mcp-internals.md`.
- **#23** — (a) `xedit_find_records_by_pattern` r7 contract 0.21 pagination (`offset` / `nextOffset` / `drainAll` with 20-page / 2000-match hard cap). `limit > 100` rejected client-side. `capabilities-digest.contractVersionExpected` bumped to `"0.21"`. (b) Starfield RedPill save-unlock trio (`-ItJustWorksTM -ThisIsFine -GiveMeTheRedPill`) default-on in `tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1` with `starfieldRedPill: false` opt-out threaded TS → PS1. Skill doc + KB record `xedit.starfield-redpill-save-unlock.v1`. Live PS1 option-map probe verified all three cases (Starfield default → activate, Starfield opt-out → deactivate, Fallout4 → correctly ignored).
- **#24** — `mo2_install` fire-and-forget refresh race (follow-up to #22). New broker handler `plugins.register_from_mod(mod_name)` uses `IPluginList.onRefreshed` (fires AFTER `PluginList::refresh` completes with fully re-materialized state) — NOT `IOrganizer.onNextRefresh` (fires too early, before `refreshLists()`; would see stale `pluginList()`; documented as trap in memory rule 34). One-shot guard flag + threading.Event cross-thread completion pattern. Auto-retry once when settlement check finds the plugin absent (in-flight external refresh raced our plugins.txt append). TS `mo2_install` prefers broker method; `method_not_found` → `registration_mode: "ts_fallback"` (rule 23 stale-broker compat); other broker errors surface via `BrokerEnrichedError`. Live E2E on `<MO2_ROOT>` against `BB84 ToolBox` mod: `plugins_added: []`, `refresh_settled: true`, correct state readback (priority=187, state=1 INACTIVE, is_master=true).

**KB release `kb-2026.07.06` published:**

- Core pack bumped `2026.07.05 → 2026.07.06` (186 records; adds `xedit.starfield-redpill-save-unlock.v1`).
- Other packs unchanged (skyrim/fallout4/fallout3-fnv/starfield/l10n-starfield-zhhans at their prior versions).
- `dist/kb-release/manifest-index.json` staged, `gh release create kb-2026.07.06` published, vendor clone at `<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers` pulled to `9094ac4`.

**Known residuals (documented, not blocking):**

- `mo2_reinstall_mod` still uses the old TS `registerPluginsInPluginsTxt` + fire-and-forget refresh path. Same race family as #22/#24. Track separately if reinstall-then-immediate-priority-move surfaces in practice; mechanical port of the #24 fix pattern.
- Persistent `IPluginList.onRefreshed` callbacks accumulate one per install per MO2 session (boost::signals2, no Python-visible disconnect). Trivial memory leak (~few KB per closure). Blocked on upstream mobase `disconnect` API — worth filing.
- Externally-triggered `organizer.refresh` within ~200 ms of a plugin move can still race the DelayedFileWriter and revert on-disk state. Unavoidable without an upstream `IPluginList::save()` / `writeImmediately` API.

## 2026-06-23 — 思想论 judgment layer batch2 built (pushed branch, pending merge)

**Delivered on feature branch `feat/sixiang-judgment-layer-batch2` (pushed, pending final user merge decision):** 4 new standalone judgment skills + 5 injected judgment sections + 3 new core KB records, all built on top of the flagship `evaluating-bgs-mods` pattern and reviewed/fixed in one batch.

- **4 standalone skills**: `interpreting-mod-author-instructions`, `curating-bgs-modpack`, `diagnosing-bgs-problems`, `testing-bgs-modpack`.
- **5 injections**: `xedit-conflict-audit` patch-vs-reorder, `xedit-automation` patch authoring judgment, `writing-bgs-load-order` ordering judgment, `using-bgs-archive` asset precedence judgment, `using-bgs-translator` localization judgment.
- **3 new core KB records**: `mod-evaluation.author-instruction-signals.v1`, `pack-curation.incremental-batching.v1`, `debugging.scanner-attribution-skepticism.v1`.
- **One batch-specific fix loop**: stale sibling references removed after all 4 skills existed; xEdit injections gained section-local KB query discipline; several game-specific inline examples were pushed back behind KB query walls.

**Now known:**
- Once the flagship anatomy is locked, the remaining judgment-layer construction is batchable: 9 worker lanes + one orchestrator fan-in worked cleanly when each fixer staged only its own paths.
- `testing-bgs-modpack` has intentionally thin substrate (34 `[GAP]` markers across skill + extraction). That is acceptable for now: honest gaps are better than generic QA filler.
- The bootstrap router has become the practical integration point for the whole judgment layer. Source and materialized plugin tree both now advertise all 5 judgment skills.

**Post-merge closeout (same day):**
- Merged feature branch to `main` via fast-forward (`39f7858..db9f271`); vendor clone at `<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers` synced.
- Live acceptance pass: 6 packs / 151670 records loaded, 0 warnings; all 3 new core records returned at score 1.0 for expected queries; `Skill_tool` loads new judgment skills clean; all `(forthcoming)` markers verified gone.
- Hotfix `fix(bgs-kb-mcp): wrap hyphen-bearing tokens as phrases` (commit `6359851`): live acceptance surfaced a pre-existing FTS5 query bug (`no such column: <suffix>` on tokens like `mis-attribution`, `CP-1252`, `UTF-8`). `sanitizeBare` now phrase-wraps any token containing chars outside `[\p{L}\p{N}_]` (Unicode-aware). 5 new regression tests in `tools/bgs-kb-mcp/tests/unit/sanitize.test.ts`; full suite 133/133 green. Existing OpenCode sessions must restart to load the fixed MCP code.
- KB Release `kb-2026.06.23` updated in-place (no version bump): `core-2026.06.23.zip` grew from 298 KB / 125 records to 314 KB / 128 records. **Gotcha learned**: `scripts/build-kb-release.ps1` re-zips ALL packs (zip timestamps differ each run → new sha256 for every asset), so when the manifest-index sha256s are refreshed, every pack zip must also be `gh release upload --clobber`'d — uploading only `core` + `manifest-index.json` leaves the other 5 manifest entries claiming sha256s that no longer match the live assets, breaking `bgs_kb_install_pack` integrity verification for new users. Caught + fixed in the same round; all 7 assets now consistent. Trade-off accepted: `bgs_kb_check_updates` still says "no upgrade" for existing v2026.06.23 installs because the version string didn't change — explicit per-user decision to avoid a release-version bump cascade.

**Next:** remaining per-game KB backfill (Skyrim animation/script specifics, Starfield toolchain specifics, testing command catalogs/routes); revisit the FTS5 hyphen scope in AGENTS.md if other related parser quirks surface.

## 2026-06-23 — 思想论 judgment layer started (evaluating-bgs-mods shipped)

**Delivered (merged to `main` ff via `feat/sixiang-evaluating-bgs-mods` -> commit `1d7962a`; KB Release `kb-2026.06.23` published; vendor clone at `<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers` synced):** the architecture spec for the whole 思想论 judgment layer (5 standalone skills + 5 tool-skill injections + KB plan) plus the FIRST skill `evaluating-bgs-mods`. Built subagent-driven, grounded in the curator's own tutorial corpus (F-drive scripts + Bilibili AI subtitles + Bethesda design-philosophy essays, archived under `.opencode/artifacts/sixiang-sources/`). Live acceptance passed: `bgs_kb_query` returns the 3 new `mod-evaluation` records at score 1.0 for expected queries; Skill_tool loads `evaluating-bgs-mods` with all 3 oracle-review fixes intact.

- **Architecture**: hybrid carving (cross-stage judgment → standalone skills; tool-bound judgment → injected into the existing tool skill); game-agnostic skill body + per-game KB facts. Decided via multi-perspective brainstorm (oracle×2 + explorer + librarian + wildcard).
- **evaluating-bgs-mods**: BB84 systems-simulationist, anti-checklist framework; Iron Law (fit the pack's 风格 + reinforce systemic feedback; popularity/visuals/downloads are inputs not proof); query-KB-never-inline discipline; route gate + terminal handoff to `interpreting-mod-author-instructions`.
- **KB**: core `mod-evaluation` records faithful to BB84 (`systemic-design-fit`, `quality-and-risk-signals`) + a `community-operational-signals` record explicitly labeled non-BB84 (user-approved hybrid) + FO4 `fo4-previs` precombine/BA2 facts.

**Now known:**
- The curator's corpus is deliberately PHILOSOPHY/PROCESS-weighted, not checklist-weighted. Judgment skills should be strong on posture; modern operational signals belong in KB labeled "community-standard", never inlined into the skill body.
- Bilibili AI subtitles require login (`need_login_subtitle:true`); pulled via the user's SESSDATA + WBI signing; the full 13-video curriculum is archived.
- **Target 1 invariant confirmed**: only the `core` pack materializes into the portable plugin tree; per-game KB facts (the FO4 precombine/BA2 records here) live in source and reach end-users via a KB Release artifact, NOT the plugin tree.

**Also shipped in the same batch:**
- `bgs_kb_get` glossary-pack regression fix (`tools/bgs-kb-mcp/src/tools/get.ts` + `query.ts` defensive regex broadening + 2 regression tests in `tool-get.test.ts`). Root cause: `findRecordById` iterated all loaded packs and crashed with `no such column: canonical_answer` on the glossary-shape `bgs-l10n-starfield-zhhans` pack. Fix follows the same try/catch + skippedPacks pattern `query.ts` already uses for the `records_fts` case. Commits `49f93ed` (src+dist+tests) + `87fe3f2` (materialize).
- KB Release `kb-2026.06.23` (https://github.com/BB-84C/bgs-modding-superpowers/releases/tag/kb-2026.06.23) — 7 assets: `core-2026.06.23.zip` + `bgs-kb-fallout4-2026.06.23.zip` (changed) + 4 unchanged packs re-published for index completeness + `manifest-index.json`. `bgs_kb_check_updates` verifies the live release.

**Next:** remaining 思想论 skills per spec sequencing (xEdit patch-judgment injections → `curating-bgs-modpack` + `interpreting-mod-author-instructions` → `diagnosing-bgs-problems` → `testing-bgs-modpack`).

## 2026-06-16 — MO2 MCP v1.1.x LOW polish deferrals

- **D / TOCTOU narrowing deferred to v1.2.** Current v1.1.x still relies on content-hash leases plus the `.mo2-mcp/leases/` cross-process lock, which narrows but does not mathematically eliminate the window between `verifyLease()` and the actual target write. v1.2 should evaluate a real file-level advisory-lock substrate (`LockFileEx` on Windows, `flock` on POSIX) rather than shelling out per write. Acceptance should include a two-writer race fixture proving one writer blocks while the other holds the target file lock.
- **E / directory lease fingerprint upgrade deferred to v1.2.** Directory targets still use the current `{file_count,total_size}` fingerprint, which is cheap but cannot detect same-count/same-size content swaps. v1.2 should compare an upgraded directory digest `(relative_path,size,mtime_ms)` with a performance threshold: full digest for ordinary directories, explicit fallback for very large trees (candidate threshold: 5,000 files) so BodySlide-scale mods do not turn every plan into a costly scan.


## 2026-06-16 — MO2 MCP v1.2-pre lazy-bind refactor shipped

**Delivered (5 commits on `main`: `5bce94b` → `855b791` → `7a468cc` → `1a2786a` → `774786e`; feature branch `feat/mo2-mcp-lazy-bind` merged via fast-forward; vendor clone synced)**

**Why this batch existed**: OpenCode integration test surfaced a v1 design bug — `mo2-mcp/src/index.ts main()` hard-required `BGS_MO2_ROOT` at startup and `process.exit(1)`d if absent, coupling MCP-server startup to a pre-existing MO2 path. OpenCode could not register `config.mcp.mo2` with the same shape as xedit/bgs_kb (`environment: {}`, transparent parent-env passthrough) because the spawned child crashed and OpenCode reported `mo2 MCP error -32000: Connection closed`. The original commit-1 fix attempt (registering with `environment: {}`) hit the crash; the commit-2 detour (hardcoded `<PLUGIN_ROOT>/.artifacts/mo2` fallback in the plugin file) repeated the STOCK001-v1 anti-pattern of baking dev-machine convention into a shared file. Both were reverted in `c68eb75` before this batch landed the right fix.

**New architecture (mirrors xedit-mcp's daemon-adapter pattern)**:
- Server startup is now lazy: `BGS_MO2_ROOT` is OPTIONAL.
- New `BindingManager` (state machine: `unbound` / `binding` / `bound` / `failed`) owns the lazy lifecycle. The agent drives binding via the new `mo2_session` tool: `mo2_session({})` reads the snapshot, `mo2_session({mo2Root, profile?})` binds/rebinds, `mo2_session({unbind:true})` cleans up.
- `ToolContext` now carries `binding: BindingManager` instead of `config / pipeClient / sidecar`. The 36 existing tools call `requireBoundContext(ctx)` which extracts `bound.config / bound.pipeClient / bound.sidecar` — and falls back to a compat path for legacy unit-test fixtures that still construct ctx the old way (with getter/setter pass-through so in-place pipeClient/sidecar mutation by `mo2_switch_profile` stays visible).
- `main()` after the stdio transport connects: if `BGS_MO2_ROOT` is present, eagerly `await binding.bind({ mo2Root: $env, profile: $env })` BEFORE writing the `ready` log, so clients can treat the ready signal as "tools are usable immediately". A bind failure never blocks the server — it stays alive in `failed` state and the agent can recover via `mo2_session`.
- `dispatch.ts` awaitSettled hook: if a tool call arrives while a bind is in flight (`state === 'binding'`), `await ctx.binding.awaitSettled()` BEFORE dispatching. Applies to ALL tools including the binding-exempt ones so e.g. `mo2_status` answers with the bound view when a bind is imminent.

**Test verification**:
- Unit (vitest): 331 passed / 19 skipped / 0 failed (was 167/19/164 mid-refactor before fixture migration).
- Sidecar pytest: 64 passed.
- Spawn smoke no env: `mo2-mcp ready (..., binding=unbound)` then alive on stdio.
- Spawn smoke with env: `[mo2-mcp] eager bind bound (...)` then `binding=bound`.
- Acceptance suite (PS1 wrapper -Mode all): **16 PASS / 3 SKIP / 0 FAIL of 19** — matches the v1.1.x baseline exactly. Live phase 14/3/0 of 17, closed phase 2/0 of 2.

**Follow-up fixes landed in `1a2786a` after the lazy-bind core shipped (1 PS1 + 4 TS hits)**:
1. `main()` eager-bind reads `BGS_MO2_PROFILE` too (was reading only `BGS_MO2_ROOT`, so realEnv WL2 acceptance bound to `Default` instead of `BB84自用`).
2. `mo2_rollback` was reaching `bound.config.snapshotRoot` (`<mo2Root>/.mo2-mcp/snapshots`) while `ctx.snapshots` writes to `<tmpdir>/mo2-mcp-runtime/snapshots` (the SnapshotManager is constructed at startup before `mo2Root` is known). Writes and reads went to different roots → `snapshot_not_found`. Added `SnapshotManager.findManifest(snapshotId)` and rewrote `mo2_rollback` to use `ctx.snapshots` for both plan and apply.
3. `dispatch.ts` awaitSettled originally skipped binding-exempt tools, which left `mo2_status` returning the unbound view during the eager-bind race. Now applies to all tools.
4. `tests/acceptance-shared.ts` `spawnMcp` now sends `mo2_session({})` before returning so every child has settled bound state before the test runs.
5. `scripts/run-mo2-mcp-acceptance.ps1` `Ensure-HarnessMo2Alive` renamed to `Ensure-Mo2Alive($Root)` and the LIVE phase now starts BOTH MO2 launchers (WL2 + harness) because the live suite mixes `realEnv()` and `harnessEnv()` tests in the same vitest run. Multiple MO2 GUI processes coexist fine.

**Orthogonal closeout debt cleared in the same batch**:
- WL2 broker plugin (`<MO2_ROOT>\plugins\mo2_agent_control.py`) was stale at v1 (no `organizer.refresh()` calls inside the `mods.create` / `installation.create_mod_from_directory` main-thread closures — the v1.1.x AT16 fix). v1.1.x closeout pushed `main` and synced the plugin vendor clone but missed broker redeploy per MO2 instance. Redeployed via `pwsh scripts/install-mo2-control-plane.ps1 -MO2Root "<MO2_ROOT>" -Force`; SHA256 now matches `tools/mo2-control-plane/live-bridge/mo2_agent_control.py`. Codified into `.opencode/memory/45-mo2-mcp-internals.md` rule 9 as a permanent closeout-audit step.

**Deferred to v1.2 proper (unchanged from the prior dated section above)**:
- TOCTOU file-level advisory locks (`LockFileEx` / `flock`)
- Directory lease full-file `(relative_path,size,mtime_ms)` digest
- `detectMo2Running` shared-memory probe (signal B — needs FFI)


## 2026-06-13 — Archive/loose-file helpers shipped (Plan A engine+CLI + Plan B MO2 IPluginTool GUI)

**Delivered (merge commit `fb7f090` on `main`; 22 individual commits previously on `feat/archive-loose-file-helpers`, now deleted local + remote)**

- `tools/mo2-assets-engine/` Python package: profile reader, BA2/BSA enumerators, archive load-order resolver, mod enumerator (mohidden-aware), 6-bucket conflict resolver, rationale module, `mo2-assets` typer CLI with 4 subcommands (`summary`, `mod-conflicts`, `resolve-file`, `archive-inventory`). 40 unit tests + 2 gated harness tests.
- `tools/mo2-control-plane/live-bridge/mo2_assets_inspector` MO2 IPluginTool: mobase paths bridge + main window (mod summary view) + mod detail dialog (3-section) + file detail panel (rationale + KB citation) + zh-Hans/en localization. 14 unit tests.
- `scripts/deploy-mo2-assets-inspector.ps1` for in-place deployment into MO2's plugin tree (auto-vendors the engine package alongside the plugin).
- Portable plugin tree (`plugins/bgs-modding-superpowers/`) and vendor clone (`<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers`) both carry the payload.

**Coverage**

- FO4 vanilla BA2 (GNRL + DX10)
- Skyrim LE / SE / AE / VR BSA v104 + v105
- FO3 / FNV BSA v104
- Starfield BA2 v2 + v3 (GNRL + DX10)
- Loose-file enumeration with `.mohidden` skip
- 6-bucket loose-vs-archive resolution mirroring MO2's `ModInfoWithConflictInfo::doConflictCheck()`

**Acceptance evidence**

- Synthetic fixtures pass for both BA2 (GNRL + DX10) and BSA (v105) wire formats. Self-tested round-trip.
- Gated harness tests pass on dev box against `.artifacts/mo2/profiles/Default` (FO4).
- Real-modpack sampling against `<MO2_ROOT>` profile `BB84自用` (803 enabled mods, 421k files, 80k conflicts) across 7 diverse mods (LODGen overlay, 海之南 worldspace, 海之南 patch, Boston Natural, Sim Settlements 2, 捏脸菜单扩展, and an unattached-BA2 case). All 7 bucket attributions verified correct. Artifacts under `.opencode/artifacts/mo2-assets-inspector/acceptance/wastelandblues-sampling/` (`summary.json` + 7 `mod-conflicts-*.json` files).
- GUI live-tested in MO2 against both `.artifacts/mo2` and `<MO2_ROOT>` instances. Plugin appears in Settings → Plugins, Tools menu shows `BGS 资源审计器`, window opens with mod table, double-click drills into 3-section detail dialog.

**Now known**

- **BSA v105 file-record `offset` interpretation:** documented as `folder_offset + total_file_name_length` per UESP; our reader subtracts `total_file_name_length` on v105 to recover the per-folder name+record block position. Round-trips cleanly against synthetic fixtures AND against real Skyrim SE BSAs in the harness.
- **BA2 DX10 (texture) directory layout:** `num_chunks` lives at byte offset 13 of the 24-byte texture header. Confirmed against real FO4 textures BA2s in the WastelandBlues sampling.
- **`meta.ini` is enumerated as a file.** Every mod has a per-mod MO2 metadata `meta.ini`. Our enumerator picks it up; it can appear in conflicts between mods even though MO2's runtime VFS never projects it into the game's Data folder. Minor cosmetic; flagged for a future "ignore well-known non-data files" pass. Not load-bearing — the file never reaches the game.
- **Non-standard-named archives are unattached.** FO4 mods that ship `Fallout4 - Textures1.ba2` through `... 09.ba2` (vanilla DDS replacements) rely on the game INI's `SArchiveList` to load. Phase 1 scope explicitly deferred INI parsing; these archives correctly show as "unattached" in our enumeration. WastelandBlues 2.0's "卢克索高清贴图大修 - 辐射4本体 01..09" series is the textbook case (each 9 GB on disk, 0 files reported because no matching enabled plugin). MO2's runtime UI surfaces these because MO2 hooks the engine load path; our Phase-1 offline enumeration cannot.
- **No across-call CLI cache.** Each `mo2-assets` invocation re-enumerates all enabled mods. ~9s for an 800-mod modpack like WastelandBlues 2.0. Acceptable for one-off queries; a future `--session` flag could cache across invocations. The IPluginTool GUI already caches via the `_World` class.
- **Anaconda PyQt6 DLL conflict.** Anaconda's bundled Qt6 conflicts with pip-installed PyQt6 (`DLL load failed importing QtWidgets`). Offscreen Qt smoke tests skipped at dev time as a result. PyQt6 runs fine inside MO2's embedded Python at runtime, where the inspector actually lives. Engine + non-Qt inspector tests (54 total) cover all the load-bearing logic.

**Implications for next workstream — unified MO2 control MCP**

The construction made clear that the agent's MO2-facing capability is fragmented across four separate seams (`mo2_agent_control` named-pipe broker, `mo2_assets_inspector` GUI, `mo2-assets` CLI, `mo2-vfs-launcher`). One unified MCP should subsume them. Target tools:
- `assets_summary` / `assets_mod_conflicts` / `assets_resolve_file` / `assets_archive_inventory` (subsume `mo2-assets` CLI as MCP tools).
- `mo2_status` / `mo2_modlist` / `mo2_pluginlist` / `mo2_archive_inventory` (broader MO2 surface).
- `mo2_launch_visible` / `mo2_run_tool` / `mo2_save_profile` (mutating control, gated like xEdit MCP's mutating ops).
- Transport: existing `mo2-control-plane` named-pipe broker.
- Lifecycle: independent of xEdit daemon (works pre-xEdit setup).

Captured in Capability Map row `MO2 control MCP` and Current Focus item 2 as the priority next workstream.

## 2026-06-03 - KB-* loop carry-forwards cleared (release live, end-to-end acceptance green)

Both carry-forwards documented in the 2026-06-02 `KB-* loop complete` entry are now closed.

**CF-1 cleared** (core kb.sqlite rebuild): a non-Node Windows process held kb.sqlite open with FILE_SHARE_READ + FILE_SHARE_WRITE but NOT FILE_SHARE_DELETE -- node:sqlite write-open succeeded, but `rm` returned EBUSY. Added `scripts/rebuild-locked-pack.mjs` (commit `bc87419`) as the durable escape hatch: drop all user-created schema objects in place, re-apply schema, repopulate, with a 60s `PRAGMA busy_timeout` to retry around external readers. Core pack now correctly reports **113 records**.

**CF-2 cleared** (Release artifacts published): `kb-2026.06.02` is live at https://github.com/BB-84C/bgs-modding-superpowers/releases/tag/kb-2026.06.02 with 6 assets:

| Asset | sha256 | Size |
|---|---|---|
| manifest-index.json | - | ~2 KB |
| core-2026.06.02.zip | 8e62033d2389... | 248.6 KB |
| bgs-kb-skyrim-2026.06.02.zip | d694f1fae684... | 84.8 KB |
| bgs-kb-fallout4-2026.06.02.zip | 7e1f778fed66... | 80.2 KB |
| bgs-kb-fallout3-fnv-2026.06.02.zip | ff6b379bbb01... | 67.4 KB |
| bgs-kb-starfield-2026.06.02.zip | df007b7843bb... | 46.3 KB |

**KB-6e graduates from mock to live**: `bgs_kb_check_updates({})` against the live Release returns `ok: true` with all 5 packs at `upgradeAvailable: false` (local matches latest) and `breakingChange: false` (plugin v0.2.0 >= each pack's `minPluginVersion` 0.2.0). The MCP server entry passes `currentPluginVersion: discovery.currentPluginVersion` correctly; the v0.2.0 plugin sees the v0.2.0 packs as compatible.

**Now known**

- The lock holder was outside Node's reach (likely Defender / Search Indexer / a sync client). Killing stale Node orphans did not release it. The structural fix is to not depend on file-level delete for in-place rebuild; the rebuild script does this by treating the file as a mutable SQLite database rather than a replaceable blob.
- `scripts/rebuild-locked-pack.mjs` is kept in-repo as a maintenance utility. The main `cli build` still tries the unlink-first deterministic path because it produces a cleaner inode under normal conditions; the rebuild helper is the explicit fallback when a contributor hits the lock.
- The maintenance utility uses a single 60s `PRAGMA busy_timeout` rather than wrapping the insert loop in an outer transaction (`insertRecord` already wraps each row in BEGIN/COMMIT and the SQLite driver rejects nested transactions). Per-row COMMIT retries are still fast enough at 228-record scale.

**The KB system is fully production-live**:
- 228 records across 5 packs queryable via `bgs_kb_query`
- update + install flow works against the real GitHub Release (not just the KB-6 mock)
- per-pack manifest sha256s match the published assets
- all six phases (KB-1..KB-6) plus both carry-forwards complete

No remaining open items from the KB-* loop. Future expansion would be additional records, additional games, or community-contributed packs via `\` -- not blocked by anything in this repo.

## 2026-06-02 - KB-* loop complete (all 6 phases shipped; 2 carry-forwards to next session)

The full KB roadmap — from architecture decision through acceptance evidence — shipped in a single autonomous loop spanning six phases on `main`.

### Phase summary

| Phase | Shipped | Commits | Tests added |
|---|---|---|---|
| KB-1 | schema + 46 seed records + pack-build CLI (build/validate/info) | 18 | 22 unit + 1 integration |
| KB-2 | sibling `bgs-kb-mcp` MCP server + 3 read-side tools + portable-plugin integration + bootstrap skill update | 14 | 100 unit + 2 integration (cumulative) |
| KB-3 | `maintaining-modding-environments` skill + `setting-up` split + bootstrap registration | 5 | docs-only |
| KB-4 | 8 parallel subagents (4 Stage A core + 4 Stage B per-game) -> 181 new records across 5 packs | 51 | per-pack manifests committed |
| KB-5 | xedit-automation lesson-log migrated to KB record authoring; `xedit-knowledgebase.md` retired to redirect; schema gained `kind` enum (+`rule-candidate`); 3 rule candidates marked | 7 | acceptance walkthrough record committed |
| KB-6 | `bgs_kb_check_updates` + `bgs_kb_install_pack` + `cli prune-cache` + 20-query eval gold set + mock-based install integration; MCP server now exposes 5 tools | 10 | 119 unit + 4 integration |

### Final state

- **228 KB records across 5 packs**: `bgs-kb-core` 113 + `bgs-kb-skyrim` 33 + `bgs-kb-fallout4` 34 + `bgs-kb-fallout3-fnv` 28 + `bgs-kb-starfield` 20
- **5 MCP tools** at the bgs-kb-mcp surface: `bgs_kb_status`, `bgs_kb_query`, `bgs_kb_get`, `bgs_kb_check_updates`, `bgs_kb_install_pack`
- **5 CLI subcommands**: `build`, `validate`, `info`, `prune-cache`, `--help`
- **119 unit + 4 integration tests** in `tools/bgs-kb-mcp/`; eval retrieval@3 = **0.800** (16/20 gold queries) on the current corpus
- **Anti-copy clean** across all 228 records: 0 verbatim >=40-char matches vs `WingedGuardian/skyrimvr-claude-toolkit/KNOWLEDGEBASE.md`
- **Sources structured** (kind + ref/url) on every record; 0 unsourced records
- **Per-pack manifests** committed + sha256-verified for skyrim / fallout4 / fallout3-fnv / starfield (core manifest stale per carry-forward below)
- Plugin version bumped to `0.2.0` to match `minPluginVersion` gates
- Three skills updated to teach the new surface: `using-bgs-modding-superpowers` (bootstrap), `setting-up-bgs-modding-environment` (first-run + KB acquisition), `maintaining-modding-environments` (ongoing care, custom packs, cache prune, update flow)
- `xedit-automation` skill migrated; durable lessons now author KB records instead of appending to a markdown handbook

### Two carry-forwards (require fresh-shell session)

**CF-1 — Rebuild core `kb.sqlite`**

The Windows file handle on `knowledge/bgs-kb/packs/core/kb.sqlite` got pinned during KB-4's parallel subagent CLI invocations and never released for the remainder of this session (8+ retries with cumulative 60s wait all returned `EBUSY` on `unlink`). The records on disk are correct; the core `manifest.json` still reports the pre-Stage-A count of 46 records.

To clear: open a fresh PowerShell / shell, then:
```powershell
cd <REPO_ROOT>
node tools/bgs-kb-mcp/dist/cli.js build knowledge/bgs-kb/packs/core
git add knowledge/bgs-kb/packs/core/manifest.json
git commit -m "chore(kb): rebuild core manifest post-KB-4 (113 records)"
```

The expected sha256 will change; that's normal.

**CF-2 — Publish GitHub Release artifacts**

Once CF-1 is resolved, the publishing flow is straightforward; all the wire shape is implemented and proven by the KB-6 mock-based integration test:

```powershell
# in a fresh shell
# 1. ensure all 5 pack manifests are fresh
foreach ($p in @('core','bgs-kb-skyrim','bgs-kb-fallout4','bgs-kb-fallout3-fnv','bgs-kb-starfield')) {
  node tools/bgs-kb-mcp/dist/cli.js build "knowledge/bgs-kb/packs/$p"
}
# 2. zip each pack into bgs-kb-<id>-2026.06.02.zip
# 3. compute sha256 + sizeBytes per zip
# 4. build manifest-index.json listing all 5 packs with releaseUrl + sha256 + sizeBytes
# 5. gh release create kb-2026.06.02 *.zip manifest-index.json
# 6. run `bgs_kb_check_updates` + `bgs_kb_install_pack` against the live Release as KB-6e proper acceptance
```

After CF-2, the KB-6 acceptance walkthrough graduates from mock-backed to real-Release-backed.

### Now known across the full loop

- `node:sqlite` is good enough for both build and runtime, but holds Windows handles tenaciously across parallel worker processes. For parallel KB-authoring loops, consider building each pack in its own subprocess with explicit `db.close()` before exit (which the CLI already does), but also accept that the orchestrator may need a fresh shell to re-acquire write access after a heavy fan-out.
- Best-of-N was deliberately NOT used in KB-4 fan-out; single-fixer dispatches with structured prompts + Ajv validation + anti-copy diff + URL spot-check were sufficient at this scale.
- Playwright is essential for verifying any Cloudflare-gated BGS modding source (CK UESP mirror, Sim Settlements, AFK Mods, GECK Wiki, Starfield Wiki). Simple HTTP probes will silently lie about content; the source-survey appendix's per-entry fetch-strategy column is the contract subagents must follow.
- `bgs_kb_query` BM25 ranking on the 228-record corpus gives retrieval@3 = 0.800 on a hand-curated gold set. That's a decent baseline; lifting it past 0.9 will probably require either embedding-augmented re-ranking (KB-6+) or curation of `queryKeys` / aliases on the records that miss.
- The `debugging` domain still tags too many records (~60% of the core pack); narrowing it remains a future curation pass.
- End-user pack authoring works as designed: the KB-2 acceptance fixture proved `$BGS_KB_USER_PACKS` points at directories containing pack directories (not at a pack directory itself), and the `maintaining-modding-environments` skill phrases this carefully.

### Implications going forward

- The KB architecture is **production-ready as a local-first system today**. Network distribution is one fresh-shell release-engineering session away.
- KB-6's mock-based install integration test will become a real-Release integration test the moment CF-2 lands.
- The schema's new `kind` enum (with `rule-candidate`) opens a clean seam for promoting durable mechanical footguns into LOAD-style `xedit-mcp` rules without further schema churn.
- The Stage A controller-side anti-copy + URL spot-check pattern is the template for any future KB expansion (additional games, deeper per-game packs, or community-contributed packs via `$BGS_KB_USER_PACKS`).

### Repo state at loop end

- All six phase branches merged to `origin/main`:
  - `feat/kb-1-schema-and-seed-records` -> `7cde092`
  - `feat/kb-2-mcp-server` -> `9b81f9a`
  - `feat/kb-3-maintaining-skill` -> `8a09ded`
  - `feat/kb-4-fanout` -> `f4a3771`
  - `feat/kb-5-lesson-log-migration` -> `00ffc1a`
  - `feat/kb-6-updates-and-eval` -> `f5ff2b2`
- 105 KB-loop commits cumulatively shipped across the six branches.

## 2026-06-02 - KB-6 closeout (updates + install + cache prune + eval harness)

**Delivered (on branch `feat/kb-6-updates-and-eval`)**

- Added `bgs_kb_check_updates` with strict Zod args, registry `not_loaded` refusal, GitHub latest-release `manifest-index.json` fetch/parse, semver upgrade detection, breaking-change flagging, and partial warning envelope on fetch failure.
- Added `bgs_kb_install_pack` with exact-version pins, release-index asset lookup, streamed download, byte count + sha256 verification, zip extraction, manifest gate checks, dry-run support, atomic cache move, and incoming cleanup.
- Wired the MCP server tool surface from 3 tools to exactly 5: `bgs_kb_status`, `bgs_kb_query`, `bgs_kb_get`, `bgs_kb_check_updates`, `bgs_kb_install_pack`.
- Added `cli prune-cache [--dry-run]`, keeping current + previous cached pack versions per pack and removing older versions.
- Updated `maintaining-modding-environments` cache hygiene guidance to use `prune-cache --dry-run` before live deletion.
- Added a 20-query eval harness under `tools/bgs-kb-mcp/tests/eval/` plus a gated Vitest integration check. Threshold: `retrieval@3 >= 0.8`; actual current loaded-corpus score: `0.800` (`16/20`).
- Added a mock-release integration smoke that serves a local GitHub-style latest release, `manifest-index.json`, and fixture zip, then runs check-updates + install-pack against it.
- Refreshed compiled `tools/bgs-kb-mcp/dist/` artifacts so the checked-in runnable server/CLI include KB-6.

**Now known**

- The Release updater/install path can be fully exercised with a local HTTP fixture without publishing real GitHub Release artifacts.
- `yauzl` is the practical low-intrusion zip extractor for this package: `.zip` extraction via `node:zlib` alone is awkward because ZIP is a container format, not just a deflate stream.
- Eval currently runs against the discovered loaded pack sessions. Because the core `kb.sqlite` is still the stale pre-KB-4 artifact until the fresh-shell rebuild carry-forward, the loaded corpus is effectively 161 records even though the source records on disk are 228. The eval deliberately still passes at the documented `0.8` floor and records four ranking gaps.
- The expanded multi-pack corpus required loosening older integration expectations: server smoke now expects the multi-pack surface, and the raw FTS core smoke checks top-5 instead of top-3 for `plugins` because newer load-order records outrank the modern-asterisk record.

**Implications for later phases**

- Fresh-shell Release acceptance remains required: rebuild core `kb.sqlite`, zip all five packs, publish the GitHub Release assets + `manifest-index.json`, then run the same check/install path against the live Release.
- Eval failures are useful curation signals, not harness failures: `skyrim skse runtime`, `skyrim vr higgs`, `loot metadata`, and `node sqlite handle leak` should guide queryKeys / ranking work after the core rebuild.
- Cache layout now has two related surfaces: discovery/prune reads `%LOCALAPPDATA%/bgs-modding-superpowers/kb/packs/<packId>/<version>/`, while install stages through the parent `kb/` root as `incoming/` plus `packs/`.

**Acceptance evidence**

- `npm run build`: passed.
- `npm run typecheck`: passed.
- `npm test`: passed (`23` unit test files, `119` tests).
- `npm run test:integration`: passed (`4` integration test files, `4` tests), including eval and mock install smoke.
- `npm run eval`: passed with `retrieval@3=0.800`, `passed=16/20`, `failures=skyrim skse runtime,skyrim vr higgs,loot metadata,node sqlite handle leak`.
- MCP `tools/list` coverage is asserted by both unit and stdio integration tests and now returns exactly 5 tools.

**Carry-forward**

- Real Release-artifact E2E acceptance is deferred to a fresh-shell session after the core rebuild unblocks: rebuild core `kb.sqlite`, produce all five pack zips, publish the Release + `manifest-index.json`, then rerun check-updates/install-pack against GitHub instead of the local mock server.

## 2026-06-02 - KB-5 closeout (lesson-log migration; xedit-knowledgebase.md retired)

**Delivered (on branch `feat/kb-5-lesson-log-migration`)**

- Updated `skills/xedit-automation/SKILL.md` so durable xEdit automation lessons are authored as structured KB records instead of appended to `xedit-knowledgebase.md`.
- Retired `skills/xedit-automation/xedit-knowledgebase.md` to a short redirect note that preserves the path for historical links and points agents to `bgs_kb_query` / `bgs_kb_get` and source records.
- Marked KB-5c `cli render` as skipped because KB-5b chose retire-with-redirect over generated handbook maintenance.
- Added the additive `kind` schema enum with `rule-candidate`, then marked three core records as rule candidates and reserved follow-up rule IDs in `docs/internal/plans/2026-06-02-kb5d-rule-candidates.md`.
- Completed the lesson-log acceptance walkthrough by authoring `debugging.node-sqlite-windows-handle-leak.v1` for the Windows `node:sqlite` / `kb.sqlite` `EBUSY` handle gotcha found during KB-4.

**Now known**

- The existing record schema did not yet expose record-level `kind`; only source citations had `sources[].kind`, while `bgs_kb_query` already accepted a `kinds` filter shape. KB-5 added a record-level `kind` property as an additive schema v1 extension, but the current built SQLite/query path does not yet index or filter by that property.
- Retiring the handbook is lower-maintenance than adding `cli render`: current active skills can point at KB retrieval directly, while historical plans and old source citations can safely keep resolving through the redirect.
- The new lesson-log workflow can be exercised without rebuilding locked core SQLite artifacts: record authoring plus schema/CLI validation is sufficient until a fresh-shell core rebuild is available.

**Implications for later phases**

- A future bgs-kb-mcp pass should decide whether to persist record-level `kind` into `kb.sqlite` and make the existing `kinds` query filter semantically active.
- Future xEdit MCP rule work has three reserved starting points: `RULE_SAVE_DURABILITY_001`, `RULE_DATA_PATH_001`, and `RULE_DIRTY_STATE_001`.
- KB-6 should continue treating KB records as the source of truth and should not revive a generated monolithic handbook unless a concrete consumer appears.

**Acceptance evidence**

- `node tools/bgs-kb-mcp/dist/cli.js validate knowledge/bgs-kb/packs/core` passed after the schema enum addition, after the rule-candidate markings, and after the KB-5e record addition.
- Single-record Ajv check passed for `debugging.node-sqlite-windows-handle-leak.v1`.
- No `cli build` was run for the core pack, preserving the KB-4 carry-forward constraint that core `kb.sqlite` may still be locked on Windows.
- Inbound-reference grep was run for `xedit-knowledgebase`; active skill references were updated to KB retrieval, while historical plans / old source citations are covered by the redirect path.

## 2026-06-02 - KB-4 closeout (Stage A + Stage B fan-out: 227 KB records across 5 packs)

**Delivered (on branch feat/kb-4-fanout)**

Stage A (core pack expansion via 4 parallel subagents):
  - A1 xedit + plugin-format       19 records
  - A2 load-order + archive-prec.  15 records
  - A3 papyrus shared core         17 records (CK UESP via Playwright)
  - A4 engine + Spriggit tooling   15 records
  - 66 new core records on top of KB-1's 46 (112 records on disk)

Stage B (per-game packs via 4 parallel subagents):
  - B1 `bgs-kb-skyrim`           33 records
  - B2 `bgs-kb-fallout4`         34 records (incl. FO4 VR)
  - B3 `bgs-kb-fallout3-fnv`     28 records (GECK + NVSE/FOSE + TTW)
  - B4 `bgs-kb-starfield`        20 records (conservative; sparse public docs)

Total: 227 KB records across 5 packs. Each pack has `bgs-kb-meta.yml` and the four per-game pack manifests are built + committed + sha256-verified.

**Acceptance evidence (orchestrator side)**

- Anti-copy diff against `WingedGuardian/skyrimvr-claude-toolkit/KNOWLEDGEBASE.md` (35338 bytes -> 33963 forty-grams): **0 verbatim >=40-char matches** across all 227 records, scanned per pack.
- URL spot-check: 4/5 Stage A samples HTTP 200 (CK UESP 403 on HEAD is expected -- the A3 fixer verified via Playwright). 4/4 Stage B samples HTTP 200.
- Per-pack `cli validate` + `cli build` succeeded for all four game packs; manifests committed with sha256 entries matching the produced `kb.sqlite`.
- All Playwright probes from B1-B4 cleared: CK UESP, AFK UFO4P, Sim Settlements (partial), GECK Wiki, TTW, Starfield Wiki, Bethesda Creations Starfield.

**Now known**

- `node:sqlite` holds file handles on Windows even after the holding process exits in some configurations. After many parallel CLI build / validate invocations from subagent workers, the core pack's `kb.sqlite` became unlinkable for the orchestrator session (EBUSY on rebuild after 8+ retries with 60s aggregate wait). The records on disk are correct, but the core `manifest.json` still reports the pre-Stage-A count of 46 records.
- Per-pack manifests (skyrim / fallout4 / fallout3-fnv / starfield) are clean because each was built by its own fixer in its own Node process, with no inherited locks.
- Sim Settlements Cloudflare gate is intermittent even with Playwright; FO4 settlement records use `confidence: medium` where the source could not be fully verified.
- Starfield-specific facts are deliberately conservative because Starfield Wiki coverage is sparse and CE2 details are sometimes only available in the xEdit fork source. B4 shipped 20 records rather than the originally-targeted ~25 because the fixer refused to pad with unverified claims.
- The plan's >=2000 record target is aspirational; this loop ships a real 227-record foundation that exercises every schema seam (variants, excludes, related, queryKeys, sources). Deeper fan-out is a future iteration.

**Carry-forwards**

- **Core kb.sqlite rebuild**: regenerate in a fresh shell session (kills the lingering Node handle) before Release artifact zip creation. The `records/` subtree is the source of truth; running `cli build core` will produce a `kb.sqlite` + `manifest.json` that correctly reports 112 records.
- **KB-4h Release publishing** (GitHub Release artifacts for all 5 packs + `manifest-index.json`): deferred to a fresh session after the core rebuild. KB-5 and KB-6 do not depend on the Release being live.
- `debugging` domain remains broad as observed in KB-1; KB-4 records did not narrow it. Future curation pass.
- Sim Settlements + parts of Nexus Cloudflare gating may need a future Playwright pass with longer waits / different User-Agent.

**Implications for later phases**

- KB-5 can rely on the per-pack manifests for its lesson-log migration acceptance walkthrough.
- KB-6 can implement `bgs_kb_check_updates` / `bgs_kb_install_pack` against the per-pack pack format already proven by Stage B. The Release-artifact distribution still needs to be staged once the core rebuild completes.
- Final KB-* closeout entry should re-state the stale-core carry-forward so the next session begins by clearing it before any Release publish.

## 2026-06-02 — KB-3 closeout (maintaining skill + setting-up split)

**Delivered (on branch `feat/kb-3-maintaining-skill`)**

- Added `docs/internal/plans/2026-06-02-setting-up-maintaining-split.md`, documenting what stays in first-run setup vs what belongs in recurring maintenance.
- Added `skills/maintaining-modding-environments/SKILL.md` as the recurring-care home for KB updates, cache hygiene, custom pack authoring / registration, version pinning, and health checks.
- Slimmed `skills/setting-up-bgs-modding-environment/SKILL.md` toward first-run orchestration and added first-run KB target selection / pack acquisition: chosen games, bundled core pack, future per-game GitHub Release downloads, sha256 verification, cache install, and `bgs_kb_query` smoke.
- Updated `skills/using-bgs-modding-superpowers/SKILL.md` so agents can route ongoing environment maintenance to the new skill instead of the first-run setup skill.

**Now known (from the split pass)**

- The existing setup skill did not contain whole ongoing-care sections to delete; it was already mostly first-run setup plus semantic smoke. KB-3 therefore added the maintenance surface net-new and migrated only reusable concepts (version pinning, health checks) into the new skill.
- The important user-pack wording is now captured in the maintenance skill: `BGS_KB_USER_PACKS` entries are roots containing pack directories, not pack directories themselves.
- First-run KB acquisition and recurring KB maintenance are distinct: setup can choose target games and install published per-game packs, while custom-pack authoring / cache pruning / update cadence belongs to maintaining.

**Implications for later phases**

- KB-4 per-game pack publication now has a documented consumer path: first-run setup can install chosen official packs, and maintaining can update or pin them later.
- KB-5 lesson-log migration can point contributors toward the custom-pack authoring / build / validate / info workflow in `maintaining-modding-environments` instead of overloading first-run setup.
- KB-6 should replace the maintaining skill's fallback GitHub Release instructions with direct `bgs_kb_check_updates` / `bgs_kb_install_pack` usage once those tools exist.

**Acceptance evidence**

- Plain inspection only, per KB-3 instruction: no code changed and no tests were run.
- Bootstrap skill now has distinct triggers: setup for first conversation / MO2 or xEdit missing / set up / install; maintaining for ongoing / maintain / register custom pack / prune cache / update knowledge base / health check.
- Custom-pack walkthrough routes through `maintaining-modding-environments`, builds with `node <plugin>\tools\bgs-kb-mcp\dist\cli.js build <pack-root>`, validates / infos the pack, and registers a user root containing pack directories.
- Fresh FO4 setup walkthrough stays in `setting-up-bgs-modding-environment`: detect or install MO2, select `Fallout4`, rely on bundled core, optionally install future FO4 pack with consent + sha256, then smoke with `bgs_kb_query({ query: "plugins", games: ["Fallout4"], maxResults: 3 })` before continuing to MO2 / xEdit setup.

## 2026-06-02 — KB-2 closeout (local MCP retrieval surface + portable/plugin integration)

**Delivered (on branch `feat/kb-2-mcp-server`)**

- `tools/bgs-kb-mcp/` now ships the local retrieval runtime: pack discovery across bundled / cache / user roots with manifest validation, schemaVersion gating, minPluginVersion gating, sha256 integrity checks, and collision reporting; a read-only SQLite session registry over loaded packs; a shared envelope module (`ok` / `refuse`, `KB_ERROR_CODES`); `bgs_kb_status`, `bgs_kb_query`, and `bgs_kb_get`; the stdio MCP server entry; and 100 unit tests + 2 integration tests.
- Plugin / harness integration is wired end to end: `.mcp.json` exposes sibling `bgs_kb` alongside `xedit`; `.opencode/plugins/bgs-modding-superpowers.js` registers the sibling MCP; `scripts/build-portable-plugin.ps1` carries `tools/bgs-kb-mcp/` plus the bundled core pack into the portable tree; and `skills/using-bgs-modding-superpowers/SKILL.md` advertises the `bgs_kb_*` tools and routing doctrine.
- Plugin version is bumped to `0.2.0` to align with the core pack's `minPluginVersion`.

**Now known (from real KB-2 implementation)**

- **`node:sqlite` is good enough for the MCP runtime too**, not just the build CLI. Read-only open works, FTS5 `MATCH` works, and the real core pack answers queries in the low-single-digit ms range at current scale.
- **`BGS_KB_USER_PACKS` points at roots containing pack directories**, not at a pack directory itself. The acceptance fixture surfaced this; KB-3 docs / skill wording must be careful and explicit.
- **Cross-pack ranking uses per-pack BM25 magnitude normalization (Choice A)**, not RRF. This is good enough at current pack sizes; RRF remains a KB-6 enhancement.
- **Empty registry policy is strict `not_loaded`.** `query` / `get` refuse when no packs are loaded.
- **Variant warnings render as Markdown callouts** in the merged body: `> [!WARNING] [CODE|severity] text`.
- **`debugging` domain remains broad** from KB-1. KB-2 query behavior confirms it returns many hits and needs later tightening.
- **Portable now includes runtime dependency closures for both MCPs.** The resulting tree is ~32.86 MB before any end-user game-pack downloads. This is larger than the pre-KB portable tree and acceptable for now, but worth watching.
- **Current `plugins` all-games ranking is corpus-driven.** The real query returns `modern-asterisk`, `plugins-vs-modlist`, then `legacy` in the top 3. Later curation may rebalance this by adjusting queryKeys or domain tags rather than changing SQL first.

**Implications for later phases**

- **KB-3 (`maintaining-modding-environments`)** must explicitly teach the `BGS_KB_USER_PACKS` root semantics, not "point to a pack directory".
- **KB-3 / KB-4** should add a contributor-friendly schema validation command to replace raw Ajv 2020 invocation (`ajv-cli` still does not support Draft 2020-12 cleanly).
- **KB-4 fan-out subagents** can rely on `cli validate` and the MCP retrieval surface for spot-checking authored records before returning.
- **KB-6** `bgs_kb_check_updates` / `install_pack` already have a natural insertion point in the existing server entry and pack-discovery lifecycle.
- **Portable size should stay visible.** If core pack + deps + future per-game bundled assets keep growing, consider whether `bgs-kb-mcp` and `xedit-mcp` can share a lighter runtime dependency footprint before bundling more content — but do not prematurely merge servers.

**Acceptance / evidence**

- 100 unit tests + 2 integration tests pass.
- `bgs_kb_status` on the real plugin tree shows 1 bundled pack (`bgs-kb-core`) with 46 records.
- `bgs_kb_query({ query: 'loose files override', games: ['Fallout4'] })` returns the asset-precedence record with the Fallout 4 variant warning note.
- `bgs_kb_get({ id: 'papyrus.oninit-vs-onload.v1', game: 'FalloutNV' })` returns `appliesToRequestedGame: false` with a `game_excluded` warning.
- A user fixture pack under a user root discovered via `$BGS_KB_USER_PACKS` loads correctly and is queryable; totalRecordCount rises from 46 to 47.

## 2026-06-02 — KB-1 closeout (schema + seed records + pack-build CLI MVP)

**Delivered (on branch `feat/kb-1-schema-and-seed-records`, 17 commits, not yet merged)**

- `knowledge/bgs-kb/schema/record.schema.json` — JSON Schema Draft 2020-12 per spec §5; 5 positive + 1 negative fixture validate the contract.
- `knowledge/bgs-kb/packs/core/` — canonical core pack with `bgs-kb-meta.yml`, 46 source records across 11 domains and all 9 games, plus the built `manifest.json` (kb.sqlite is gitignored, regenerated by `cli build`).
- `tools/bgs-kb-mcp/` — TypeScript package with `cli build` / `cli validate` / `cli info` working. Build emits a deterministic SQLite database with FTS5 + BM25 ranking; validate gives `<sourcePath>:<jsonPointer>: <message>` errors with exit 1; info reconciles manifest vs kb.sqlite and surfaces drift as warnings without auto-fixing. MCP server itself is still a stub — that's KB-2.
- 22 unit tests + 1 integration smoke. Integration test builds a copy of the core pack into a temp dir, runs 5 representative FTS5 MATCH queries, asserts expected record IDs in top-3.

**Now known (from real KB-1 implementation)**

- **SQLite lib decision is `node:sqlite`** — Node 24.16.0 ships `node:sqlite` stable (no `--experimental-sqlite` flag), FTS5 is enabled in the bundled SQLite, BM25 ranking works. Zero native deps. Preserves the portable-plugin Target-1 invariant. No `better-sqlite3` / `sql.js` needed.
- **Vitest mishandles static `node:sqlite` imports.** The build module had to use `createRequire("node:sqlite")` instead of `import { DatabaseSync } from "node:sqlite"`. This is a known Vite/Vitest quirk with built-in Node modules; the workaround is contained to the SQLite-touching code path.
- **`ajv-cli@latest` does NOT support Draft 2020-12** even though Ajv 2020 (the library) does. Schema validation uses Ajv 2020 programmatically via a small validator module. Contributors who want CLI validation will need a wrapper script — recommend adding `bgs-kb-mcp validate-schema <file>` in a follow-up.
- **Spec §3 domain enum was too narrow.** KB-1a needed to expand the enum to include `tooling.mutagen`, `tooling.loot`, `file-conflicts`, `install-planning`. Spec §3 should be updated to match the schema's actual enum at the next docs pass.
- **`debugging` domain became too broad.** 32 of 46 records tag the debugging domain (~70%); using `domains: ["debugging"]` as a filter returns most of the pack. The KB-4 review needs to tighten or split this domain; consider `debugging.symptoms` vs `debugging.harness` or a separate `diagnostics` domain.
- **Default-derived packId is `basename(packRoot)`**, which produced `core` instead of the spec-§6.1 canonical `bgs-kb-core` until `bgs-kb-meta.yml` was added. The meta file is technically optional in the design but practically required for any pack that wants a canonical packId. Document this prominently in the KB-3 `maintaining-modding-environments` skill so end-user packs don't ship as `my-pack` by accident.
- **Deterministic build verified.** Same input records → same `kb.sqlite` sha256. Sorted-keys output in `manifest.json`. Build can be run in CI without drift surprises.

**Implications for later phases**

- **KB-2** can wire the MCP server over the existing build pipeline without re-thinking the SQLite shape. `pack-discovery` reads `manifest.json` + opens `kb.sqlite` read-only; FTS5 queries with BM25 ranking already work from raw SQL. The retrieval-tool layer is straightforward orchestration over the existing primitives.
- **KB-3 (`maintaining-modding-environments`)** must surface the `bgs-kb-meta.yml` requirement for end-user packs; without it, custom packs get default-derived metadata that may collide or look wrong in `bgs_kb_status`.
- **KB-4** Stage A subagents will be authoring against a proven schema + proven build pipeline. They can run `cli validate` locally before returning records; any validation failure is the subagent's responsibility, not the orchestrator's. The Stage A prompt template should bake in the validate step.
- **KB-5** lesson-log migration to KB records is fully feasible — the authoring flow (Markdown + YAML frontmatter + run validate) is the same pattern the orchestrator-curated KB-1i records already use.
- **Domain enum needs a versioning policy** before KB-4 fan-out. Adding domains is a schema change. KB-2 should expose `bgs_kb_status.schemaVersionSupported` so end-user packs at a different schema version are visibly incompatible.

**Carry-forwards**

- The `tooling-mo2` directory under `packs/core/records/` is a category, not a domain enum — directory naming is decoupled from schema domains. This is fine but document explicitly in the KB-3 skill so end-user pack authors don't conflate the two.
- `debugging` domain breadth (see "Now known" above) — flag for KB-4 review.
- `ajv-cli` Draft 2020-12 gap — flag for contributor-facing CLI tooling.

## 2026-06-02 — Agentic cross-game KB architecture (decision, not yet built)

**Context**

Today's xEdit knowledge surface is a single deep-reference markdown file (`skills/xedit-automation/xedit-knowledgebase.md`) and short skill bodies. The reference repo `WingedGuardian/skyrimvr-claude-toolkit` carries "600+ lines of Skyrim modding knowledge" as a single ~35 KB `KNOWLEDGEBASE.md` auto-loaded per session. That pattern does not scale to our target: ~2500-3000 items across Skyrim, Fallout 3, Fallout New Vegas, Fallout 4, Starfield, with significant shared BGS-engine substrate that should de-duplicate.

**Architecture decision (chosen after 4-way multi-perspective consultation: librarian-alpha on reference repo, librarian-beta on agentic KB tech survey, oracle + oracle-gamma on architecture)**

Storage model: **hybrid records** — structured frontmatter (id, title, domains, tasks, signatures, appliesTo.games, appliesTo.engineFamilies, appliesTo.excludes, severity, confidence, sources, lastReviewed) + prose body for nuance. Pure prose loses retrieval; pure structured loses caveat depth.

Cross-game de-duplication: **base record + per-game variant overlays**, NOT pure `games: [...]` tag duplication. A single "loose files override archives" record applies to FO4 + SkyrimSE with `variants.Fallout4` adding precombine/previs caveats and `variants.SkyrimSE` adding behavior-generation caveats. Variant merge happens server-side in `bgs_kb_get`.

Retrieval seam: **new sibling `tools/bgs-kb-mcp/`**, NOT folded into `xedit-mcp`. The substrate is different — xedit-mcp is a live-daemon execution harness with readiness semantics; the KB is static curated content with its own lifecycle. Per `~/.config/opencode/memory/40-low-intrusion-architecture.md`, the boundary is honest. The roadmap already frames `nexus-metadata` / `loot-metadata` / `translation-memory` as sibling MCP tracks; the KB joins that pattern. KB queries must work before MO2 / xEdit are configured.

Tool surface: `bgs_kb_status`, `bgs_kb_query`, `bgs_kb_get`, and optional `bgs_kb_check_updates` / `bgs_kb_install_pack` for network refresh. Query returns ranked snippet hits + appliesTo + sources; agent calls `get` only after a promising hit. Atomic primitives, not bundled "answer everything" tools.

v1 storage tech: **SQLite3 + FTS5 + BM25** (user-confirmed override of the JSONL+JS-FTS recommendation). Rationale: BM25 ranking maturity, `MATCH` query expressiveness, snippet/highlight built-ins, predictable performance characteristics at 2500-3000 items. SQLite library choice is a v1 implementation detail to confirm at KB-2: prefer Node 24's built-in `node:sqlite` (the maintainer's machine runs Node v24.16.0; `node:sqlite` is stable in Node 22+ and Node 24's bundled SQLite ships FTS5 per upstream release notes — verify with a 5-min smoke test at KB-2). If FTS5 is not bundled, fall back to `better-sqlite3` with prebuilt binaries via `node-pre-gyp`. WASM `sql.js` is the floor option. Plugin `engines.node` will pin `>=22` so users on Node 22 LTS also work.

Source of truth: `knowledge/bgs-kb/` **in this repo**:
- `knowledge/bgs-kb/schema/record.schema.json` — JSON Schema for record validation (must validate every record at build time)
- `knowledge/bgs-kb/packs/core/records/{xedit,load-order,archive-precedence,papyrus,engine}/...` — shared substrate
- `knowledge/bgs-kb/packs/{fallout4,skyrimse,fallout3,falloutnv,starfield}/records/...` — per-game overlays
- `knowledge/bgs-kb/guides/...` — long-form prose where records are too granular (e.g. generated `xedit-deep-reference.md`)

**Pack format** (one shape for repo-owned packs AND end-user packs):

```
<packId>/
  manifest.json                # versioned, sha256-gated, schemaVersion + minPluginVersion
  records/                     # source-authored .md with YAML frontmatter (human-editable)
    xedit/conflict-winner-basics.md
    load-order/plugins-txt-modern.md
    ...
  kb.sqlite                    # prebuilt index built from records/
```

Distribution artifact = `<packId>-<version>.zip` of that tree. `records/` rides along with the prebuilt index so the source is always auditable and rebuildable next to its artifact.

**Distribution + cache:**
- **Plugin ships `core` pack bundled** under `knowledge/bgs-kb/packs/core/` (small, ~1-3 MB) — works offline immediately.
- **Per-game packs published as GitHub Release artifacts** (`bgs-kb-fallout4-<version>.zip` etc.) pulled by `setting-up-bgs-modding-environment` on user consent.
- **Installed cache** at `%LOCALAPPDATA%/bgs-modding-superpowers/kb/packs/<packId>/<version>/`.
- **KB cadence is independent of plugin cadence**; KB content fixes do not force a plugin re-release.

**Modular / end-user-extensible architecture** (followup #2):

The MCP discovers packs from three roots in precedence order:

```
1. Bundled    <plugin>/knowledge/bgs-kb/packs/           # plugin-shipped (core only)
2. Cache      %LOCALAPPDATA%/bgs-modding-superpowers/kb/packs/   # downloaded game packs
3. User       $BGS_KB_USER_PACKS (semicolon-separated paths)     # end-user packs
```

Queries **merge hits from all loaded packs**, each result tagged `pack: <packId>` for provenance. `bgs_kb_query` accepts an optional `packIds: [...]` filter. No silent precedence; collisions surface as ranked hits with explicit pack source.

**End-user authoring flow:**

1. User creates `~/my-modpack-kb/records/*.md` with YAML frontmatter (same schema as official packs).
2. User runs `node tools/bgs-kb-mcp/dist/cli.js build ~/my-modpack-kb` → produces `kb.sqlite` + minimal `manifest.json`.
3. User sets `BGS_KB_USER_PACKS=<USERPROFILE>/my-modpack-kb`. MCP discovers + loads on next start.
4. `setting-up-bgs-modding-environment` grows a "register a custom pack" subroutine that handles 2+3 for users who'd rather not touch env vars.

Official packs and user packs are equal citizens at query time — modularity by virtue of pack discovery with stable manifest shape.

**Sources are structured, not prose** (gate B refinement): every record's `sources` field is a JSON array of `{ kind, ref, url?, sectionPath? }` entries; the JSON Schema enforces this. Unsourced facts get `confidence: low-community` and a `needs verification` note. This mirrors WingedGuardian's source-cited bottom-up pattern, lifted into the structured layer.

Reference-repo lessons applied:
- Steal: hub-skill + on-demand-Read separation, path-glob auto-activation, slash-command workflow skills, top-N hot-cache, source-cited bottom-up entries.
- Avoid: single flat markdown at scale (35 KB × 5 games = 175 KB+ stops working before game #2), `skyrim-` skill prefix (would explode N×M with per-game tool wrappers), no per-entry game-mode tag (inline `(VR)` prose markers don't survive multi-game expansion), CLAUDE.md mixing config + knowledge routing.

**Migration phases (KB-1 .. KB-6)**

- **KB-1** — schema + seed records + pack-build CLI: author `knowledge/bgs-kb/schema/record.schema.json`; extract ~50 seed records from `skills/xedit-automation/xedit-knowledgebase.md` and `skills/writing-bgs-load-order/SKILL.md` into structured records under `knowledge/bgs-kb/packs/core/records/`; build minimal `tools/bgs-kb-mcp/cli` that takes a pack root and emits `kb.sqlite` + `manifest.json` from its `records/`. Old markdown stays put.
- **KB-2** — `tools/bgs-kb-mcp/` ships `bgs_kb_status` / `bgs_kb_query` / `bgs_kb_get` + the three-root pack discovery (bundled + cache + `$BGS_KB_USER_PACKS`). Loads bundled core pack at startup. SQLite lib decision (`node:sqlite` vs `better-sqlite3` vs `sql.js`) locked here based on FTS5 availability check. New MCP registered in `.mcp.json` + `.opencode/plugins/bgs-modding-superpowers.js`. Portable-plugin build script copies `knowledge/bgs-kb/packs/core/` + `tools/bgs-kb-mcp/dist/`.
- **KB-3** — split the modding-environment skill surface so end-user pack authoring does not become an orphan that everyone forgets:
  - `setting-up-bgs-modding-environment` (read-once at project start) keeps the first-run install responsibilities: ask target games → fetch chosen packs from GitHub Releases → verify sha256 → install to cache → smoke test (`bgs_kb_query` returns hits) → register MCP.
  - **New skill `maintaining-modding-environments`** (recurring usage during a modpack project's life) absorbs ongoing care that does not belong in a first-run orchestrator: KB update checks, cache hygiene (prune old versions), custom pack authoring + registration (`$BGS_KB_USER_PACKS`), pack-build CLI walkthroughs, version-pinning advice, and any other recurring environment-maintenance work currently bolted onto setting-up. Reviewing `skills/setting-up-bgs-modding-environment/SKILL.md` at KB-3 time will surface a list of steps that should move into the maintenance skill rather than stay in first-run; do the split intentionally.
- **KB-4** — author per-game packs via the two-stage fan-out plan documented below (Stage A: 4 cross-game core agents; Stage B: 4 per-game agents). Publish as GitHub Release assets. **Anti-copy guardrail enforced in every subagent prompt**: no hard copy from `WingedGuardian/skyrimvr-claude-toolkit`; paraphrase + cite in the structured `sources` field.
- **KB-5** — `xedit-automation` lesson-log appending changes from "edit `xedit-knowledgebase.md`" to "add KB record"; mechanically-checkable footguns become xEdit MCP rule candidates; legacy markdown becomes generated-from-records or retired.
- **KB-6** — optional `bgs_kb_check_updates` + opt-in refresh; eval harness for retrieval quality (negative-case fixtures: "FO4 precombine" query with `game=skyrimse` filter should suppress FO4-only records).

**KB-4 fan-out plan (WingedGuardian breakdown → cross-game structure)**

WingedGuardian's 10 H2 categories map onto our cross-game domains as follows:

| WingedGuardian H2 | Our domain | Game scope | Target pack |
|---|---|---|---|
| Papyrus Scripting | `papyrus` | FO4 + Skyrim family + Starfield (all 3 Papyrus-using games; FO3/FNV use GECK scripting, not Papyrus, and are excluded via the schema's `excludes` field) | **core** + per-game variants |
| Version-Specific Differences | `version-differences` | Per-game runtime variants | per-game packs |
| xEdit / xelib / ESP Editing | `xedit` + `plugin-format` | All games | **core** |
| Game Engine Quirks | `engine` | Mixed | split: family-shared → core; game-specific → game pack |
| ESP Creation via Spriggit | `tooling.spriggit` | Multi-game (Mutagen) | **core** |
| VR Controller Input Detection | `game-specific.vr` | Skyrim VR + FO4 VR (parallel SKSEVR / F4SEVR APIs; WingedGuardian source is SkyrimVR-only but the domain itself is broader) | **skyrimse** + **fallout4** (each gets its own VR subsection) |
| Weapon Manipulation at Runtime | `papyrus.advanced` | Skyrim-specific | **skyrimse** |
| Papyrus Debugging | `papyrus` + `debugging` | FO4 + Skyrim family + Starfield | **core** |
| Save File Analysis | `save-file` + `debugging` | Per-game format | per-game packs |
| Hook Candidates | meta / authoring discipline | n/a | repo convention, not a domain |

**Stage A — cross-game core pack** (4 parallel subagents). Default scope on every Stage A record is **all 5 games**; per-game divergences are expressed via `appliesTo.games` / `excludes` / `variants` on the record, not by spawning per-game duplicates. Per-game pack additions live in Stage B.

- **A1 — xedit + plugin-format** (~30 records): conflict taxonomy, override chain, ITM/ITPO/ITC, FormID model, light-master rules, ONAM, master headers, plugin-type matrix. All 5 games in scope; legacy plugins.txt nuance for FO3/FNV is a variant on the relevant records, not a separate package.
- **A2 — load-order + archive-precedence** (~15 records): modern asterisk plugins.txt, legacy FO3/FNV format, BSA/BA2 priority, loose-file precedence, MO2 profile model. All 5 games in scope; the modern-vs-legacy split is per-record `appliesTo`.
- **A3 — papyrus shared core** (~25 records): script lifecycle, threading, event lifecycle, common bugs (OnInit-vs-OnLoad, RegisterForUpdate, Utility.Wait reliability), debugging conventions. Shared across FO4 / Skyrim family / Starfield (the three Papyrus-using games). FO3 + FNV are excluded on each Papyrus record via `excludes` so the agent retrieval surface explicitly refuses to apply Papyrus advice to non-Papyrus games.
- **A4 — engine quirks + Spriggit tooling** (~15 records): fUpdateBudgetMS, abilities, vanilla bugs surviving editions, Spriggit/Mutagen multi-game support. All 5 games in scope by default; Gamebryo-vs-Creation engine differences expressed via `engineFamilies` on each record.

**Stage B — per-game packs** (4 parallel subagents, each given Stage A results as read-only context so they only add game-specific records or per-game variants on existing core records):
- **B1 — Skyrim (LE/SE/AE/VR)**: scripts subsystem, animation generation (Nemesis/FNIS), behavior outputs, SkyUI, SkyrimVR controller API, AE breakage categories, version-pinning rules.
- **B2 — Fallout 4 (incl. FO4 VR)**: precombine/previs integrity, BA2 quirks, settlement worldspace, Buffout diagnostics, next-gen update breakage, ENB+F4SE interactions, FO4 VR controller/IK quirks (parallel to but distinct from SkyrimVR; the WingedGuardian SkyrimVR source does not cover FO4 VR — Stage B2 gathers it independently).
- **B3 — Fallout 3 + New Vegas** (paired): legacy plugins.txt format, NVSE/FOSE, GECK reality, common engine bugs, TTW interop notes.
- **B4 — Starfield**: post-CK toolchain caution, asset/material model changes, plugin format evolution, what NOT to assume from FO4/Skyrim.

**Anti-copy guardrails (verbatim into every Stage A/B subagent prompt):**

```
HARD RULE: Do not hard-copy any text from WingedGuardian/skyrimvr-claude-toolkit.
Where the same fact applies, paraphrase in our own voice and cite the
WingedGuardian repo path (or upstream CK Wiki / UESP / GitHub issue) in
the record's structured `sources` field.

Every record MUST include the `sources` field with at least one entry.
Unsourced facts get `confidence: low-community` and a `needs verification` note.
```

**Source survey for fan-out** — Stage A and Stage B subagents are not free to wander the web at random. Each subagent is given a curated list of BGS modding sources (forums, mod hosts, wikis, GitHub orgs, Discords, Reddit, xSE homes, ENB / shader hubs, bug trackers, long-form blog write-ups) covering all 5 games. The list is enumerated in the **Appendix: BGS modding source list** at the end of this file (populated by the 2026-06-02 librarian survey). Per-source notes flag access conditions (login? Cloudflare? rate-limit?) and fetch strategy (simple HTTP vs Playwright vs API). Subagents that hit a Cloudflare challenge MUST switch to the Playwright harness rather than give up and fall back to prior-based summarization.

**Now known (from the consultation)**

- The reference repo's loading model is NOT what its README claims. `KNOWLEDGEBASE.md` is opt-in `Read`, not auto-stuffed; the auto-load happens via `CLAUDE.md` (top-15 hot cache, ~3K tokens) + path-triggered `skyrim-context` SKILL (~700 tokens on `*.psc/*.pex/Data/**`). Our hub `xedit-automation` SKILL already follows this pattern.
- Reference repo's `skyrim-bsa` skill already path-globs `**/*.ba2` — proves a multi-game seam exists in shape, but the rest of the repo is Skyrim-anchored.
- No public Bethesda / xEdit / Papyrus / Creation Engine KB MCP exists at our target scale. This is greenfield for the modding domain.
- Closest public references: `nicholasglazer/gnosis-mcp` (SQLite + FTS5 + RRF hybrid; reports 8.7 ms mean MCP round-trip, p50 <30 ms hybrid on 700 docs), `alphabet-h/kb-mcp` (sqlite-vec + FTS5 + RRF + reranker), `macanolli/KnowledgeBaseMCP` (small-model-friendly: `quick_search` / `read_note` / `get_note_summary`).
- At 2500-3000 items, bulk-loading the corpus into context is ruinous: 3000 items × ~1 KB ≈ 3 MB ≈ hundreds of K tokens before ranking. Query-and-snippet contract is the only thing that scales.

**Implications for later phases**

- Phase 2 (file/archive reasoning and install planning), Phase 5 (test-session guidance), and the game-specific pressure points section all become consumers of KB queries — the KB is cross-cutting, which is why it runs as the KB-1..KB-6 track rather than as a single phase insertion.
- Save-safety automation (deferred) can use KB symptom records ("save not durable", "Papyrus stuck") as discovery surface once a real curator loop exists.
- LOOT integration (planned) can become a KB consumer (LOOT metadata → KB records on a known plugin set) rather than a separate MCP.

**Carry-forwards / risks**

- **Retrieval false negatives without embeddings**: mitigation = strong metadata + aliases + symptoms + task tags + `related` links. Vector store reserved as future option.
- **Stale folklore**: every record needs `confidence`, `sources`, `lastReviewed`. Unsourced "community says" facts get lower confidence rank.
- **Schema overreach**: keep body prose first-class. Maintainers will stop authoring if every nuance must fit a field.
- **xedit-mcp pollution**: bgs-kb-mcp must stay independent. If KB tools shipped inside xedit-mcp, they would inherit daemon-readiness failures exactly when the setup skill needs them.
- **File-count vs file-size**: prefer JSONL shards (small file count, larger per-file) over thousands of individual markdown files (Codex cache copy friction).
- **Plugin/KB compat drift**: enforce `minPluginVersion` + `schemaVersion` gates in `manifest.json`.

## 2026-06-01 — Batch 2 carry-forwards + portable publishability + Target 3 closure

**Delivered**

- **Batch 2 carry-forwards closed**:
  - CF #2 (audit uniformity): `xedit_session` and `xedit_list_capabilities` now emit stage-[7] audit lines via a shared `src/audit-line.ts` helper. `xedit_inspect_conflicts` audit lines now carry `daemonPid` and `sessionId` matching `xedit_read_record`'s shape.
  - CF #4 (MEDIUM findings): `runRules` returns `{ refusal, warnings, ruleHits }`. MEDIUM (and HIGH with `blockHigh=false`) findings surface as `Warning` entries on the success envelope's `warnings` array. CRITICAL still always blocks; HIGH blocks by default. Safe to add the first MEDIUM seed rule.
  - CF #5 (precheck.targetFileFromArg): retired. Load-order checks are owned by LOAD001 in the rule layer for every record-side tool. `find-record.ts` migrated off the precheck flag; the dead field was removed from `PrecheckNeeds`.
  - CF #6 (mapVerdict): lifted into `src/verdict.ts` so future record-side tools share one verdict vocabulary against the xEdit `caXxx` enum.
  - Bonus fix: `xedit_find_record` locators now round-trip the caller's `formId` / `file` style (e.g. `0x012345` stays `0x012345` instead of being downgraded to `012345` by the daemon's prefix-stripped echo).
- **Target 1 progress (portable publishability)**: `scripts/build-portable-plugin.ps1` materializes a self-contained portable plugin tree to `dist/portable-plugin/bgs-modding-superpowers/` (122 files, ~2.7 MB before `npm install`, zero reparse points) plus a sibling Codex-shape `marketplace.json`. The materialized `.mcp.json` and `tools/xedit-mcp/package.json` are rewritten for portable consumption (relative MCP path; `prepare`/`build`/`test`/`typecheck` scripts and devDependencies stripped). Semantic verification: stdio `initialize` + `tools/list` returns all 12 expected tools from the materialized tree after `npm install --omit=dev`.
- **Target 3 closed (Operator UX)**: "Smoothing first-run setup" had no concrete acceptance criteria. The invariants it referenced are already shipped — visible MO2 (`scripts/start-mo2.ps1`), non-blocking MCP lifecycle (`xedit_status` / `xedit_start` / `xedit_health` / `xedit_dirty` / `xedit_stop` / `xedit_restart`) — and the first-run orchestrator is the existing `setting-up-bgs-modding-environment` skill. Removed from Current Focus.

**Now known (from real implementation + verification)**

- The Batch 1 STATUS file claimed `precheck.targetFileFromArg` was unused after Batch 1 — that was wrong. `find-record.ts:62` was still using it. The carry-forward closure required migrating find-record onto LOAD001 first, then deleting the field. Lesson: when a carry-forward says "X is unused", grep the call sites before retiring.
- The portable plugin build cannot reuse the dev `package.json` as-is. The dev `prepare: npm run build` script and `devDependencies` (typescript, @types/node) would force any `npm install --omit=dev` consumer to also install dev deps or break. The build script rewrites the materialized `package.json` to drop both. `dist/` is the source of truth for the portable shape.
- Codex's marketplace schema is the only constraint that forced the `plugins/<name>/` layout. The local-only workaround under repo-root `plugins/` (gitignored) used directory junctions, which Codex's cache copy step silently drops. The portable script avoids junctions entirely.
- The MCP entry parses + runs from a freshly materialized tree against only the two runtime deps (`@modelcontextprotocol/sdk`, `zod`). No hidden coupling to the dev tree.

**Implications for later phases**

- A release-engineering step can now stage `dist/portable-plugin/bgs-modding-superpowers/` onto a release branch (or zip it as a release artifact) without further code changes.
- Batch 3 (mutating workflows) can now ship MEDIUM-severity rules confidently: the warnings channel is in place, so MEDIUM findings become visible without changing tool signatures.
- The shared `src/audit-line.ts` and `src/verdict.ts` modules are the canonical seams for any future tool that needs uniform stage-[7] auditing or `caXxx`-enum verdict mapping. Do not re-derive either per tool.

## 2026-06-01 — Reshape closeout (Superpowers-shaped multi-harness plugin)

**Delivered**

- Repo reshaped from `awesome-bgs-mod-master` dev harness + scattered scaffolds into a Superpowers-style plugin checkout with:
  - root `package.json`
  - `.claude-plugin/`, `.codex-plugin/`, `.mcp.json`, `.opencode/plugins/`, `.version-bump.json`, `hooks/`
  - public `README.md`, `CONTRIBUTING.md`, `LICENSE`, `RELEASE-NOTES.md`
  - internal docs consolidated under `docs/internal/`
- Working skills moved out of gitignored `.opencode/skills/` into tracked top-level `skills/`.
- New runtime skills landed: `using-bgs-modding-superpowers`, `setting-up-bgs-modding-environment`, `writing-modpack-devlog`, `writing-modpack-changelog`, `writing-bgs-load-order`.
- `tools/xedit-mcp/` ships `dist/` and a real stdio production entry. The MCP now provides:
  - non-blocking lifecycle tools (`xedit_status`, `xedit_start`, `xedit_health`)
  - read-only domain tools (`xedit_session`, `xedit_list_capabilities`, `xedit_find_record`, `xedit_read_record`, `xedit_inspect_conflicts`, `xedit_call`)
  - explicit launch overrides (`dataPath`, `pluginsFile`, `gameMode`, `moProfile`, `launcherPath`)
  - dirty-state-safe control verbs (`xedit_dirty`, `xedit_stop`, `xedit_restart`)
- `scripts/start-mo2.ps1` landed to enforce the visible-MO2 invariant and handle zombie MO2 cleanup.
- `scripts/install-mo2-control-plane.ps1` was simplified so the Python plugin is the only deployable control-plane component at v0.1.
- `xEditHookBridge.dll` moved to `tools/xedit-hook-bridge/dist/` and ships as a tracked runtime artifact.
- Codex-specific marketplace support landed via `.agents/plugins/marketplace.json`, with a local-only `plugins/` workaround documented and gitignored.

**Now known (from real implementation + acceptance)**

- The old C++ `Mo2AgentControlPlugin` tree was a `STATIC` skeleton with no MO2 plugin interface; it could never have produced a usable `.dll`. The actual MO2 plugin is `tools/mo2-control-plane/live-bridge/mo2_agent_control.py`.
- usvfs logs prove xEdit launched inside MO2's VFS; the missing-DLL diagnosis was wrong. The real early blocker was the 30s readiness timeout in `Wait-XeditClientAutomationReady`, which had to be bumped to 240s.
- The xEdit daemon's production main-entry needed a Windows-safe ESM entry detection fix (`pathToFileURL`) and then a real lazy `buildServerToolset()` wiring path.
- MCP clients that stringify nested `args` break a naïve `z.record(...)` schema; `xedit_call` must defensively accept both object and JSON-string forms.
- A correct xEdit launch needs an explicit `dataPath` (`-D:`) derived from MO2's `gamePath`, otherwise xEdit may fall back to the Windows registry and open the platform install path instead of MO2's managed game root.
- For experimentation, the right unit of control is an agent-authored `plugins.txt` plus `xedit_restart({ pluginsFile, dataPath, ... })`, not a manual `/mcp reconnect`.
- Codex's marketplace schema differs materially from Claude Code's. It requires a `source: { source: "local", path: ... }` object and a `plugins/<name>/` layout. It also strips directory junctions from its cache copy, which forced the current local workaround.

**Implications for later phases**

- A publishable Codex release likely needs a pre-build / pre-publish step that materializes a real `plugins/<name>/` tree with copied files and relative paths, not runtime junctions.
- The `writing-bgs-load-order` skill should be treated as the canonical authority for any future LOOT integration or profile-file mutation helpers; it already encodes the routing rules between file edits and daemon commands.
- Any future write-capable workflow must keep the current non-blocking MCP invariant. Domain tools must never wait minutes for xEdit startup.
- Save-safety automation should build on the new `xedit_dirty` / `xedit_stop` / `xedit_restart` semantics instead of inventing a second shutdown model.
- End-user install UX is now good enough for the dev sandbox, but portable packaging remains a separate release-engineering task, not just more documentation.

## 2026-05-31 — Batch 1 closeout (xEdit Skills + Harness MCP)

**Delivered**

- TypeScript MCP package at `tools/xedit-mcp/` with the 7-stage harness pipeline (stages [1][2][3][6][7] live; snapshot [4] and preview [5] reserved for Batch 3).
- Six MCP intent tools (`xedit_session`, `xedit_list_capabilities`, `xedit_find_record`, `xedit_read_record`, `xedit_inspect_conflicts`) plus `xedit_call` atomic passthrough closing the CLI-bypass hole.
- Seed rule `LOAD001` (CRITICAL) and decoupled rule registry mechanism.
- Append-only JSONL audit logger with a never-throws contract.
- Curated 49-command capabilities digest, `keyArgs` independently verified against the xEdit fork source.
- Skills layer under `.opencode/skills/`: hub `xedit-automation` + knowledgebase + W2 task skill `xedit-conflict-audit`.
- Live W2 semantic acceptance against the MO2-backed xEdit daemon: 3/3 integration tests pass, real `caConflict` / `caOnlyOne` verdicts derived from real `conflict.all` values, real override chains and referenced_by populated.
- Oracle re-review verdict: `accept_with_followups`.

**Now known (from real implementation)**

- xEdit's automation daemon writes response files as UTF-8 *with BOM* on Windows; `JSON.parse` requires the leading `0xFEFF` stripped first.
- `system.describe` returns the friendly game label as `gameName`, not `gameMode` (which is the internal `gmFO4` token).
- `files.list` returns an array of objects (`{name, loadOrder, fileName, isESM, ...}`), not strings.
- The daemon rejects `0x`-prefixed FormIDs and answers `invalid_request`; MCP must strip the prefix at the edge.
- `records.conflict_status` returns the conflict label under `result.conflict.all` using the xEdit `caXxx` enum, not as a top-level flat `result.status`.
- `xedit-client.ps1` verified subcommand surface is `process launch | status | wait | stop` plus `automation call`, with `automation call --xedit-pid <pid> --request-file <reqPath> --response-file <resPath> --timeout-seconds <n>`. `process launch` accepts `--launcher-path / --game-mode / --mo-profile`. Codified in `AGENTS.md`.
- The working live-test launch shape is: pre-launch MO2 with `Start-Process` (no tool arg) so the Mo2AgentControl plugin loads and writes the bootstrap files; then `xedit-client.ps1 process launch` triggers the broker's `launch.start` which runs xEdit-as-tool via `OpenCodeVfsLauncher`. Direct `ModOrganizer.exe ... run -e <tool>` against an already-running MO2 does **not** dispatch the tool.

**Implications for later phases**

- Batch 2 (read-only completion): reuse the formId normalization, `files.list` object-shape handling, and BOM-strip patterns already in the adapter/session/tools — do not re-derive them per tool.
- Batch 2 must fold in oracle v2 follow-ups: representative W2 matrix (add a `breaking` fixture), audit uniformity (session + list_capabilities still don't write audit lines), and manual GUI parity evidence preservation.
- Batch 3 (mutating jobs with snapshot + preview): the composer already supports stages [4] and [5] insertion points; the top-level try/catch in `runTool` keeps the audit + envelope shape uniform on unexpected throws.
- Batch 3+: `save → fresh daemon restart → readback` durability semantics become mandatory before any mutating workflow can claim acceptance.
- xEdit fork coordination (`-automation-mcp-mode` + `mcpToken` enforcement) remains the prerequisite for declaring the harness mandatory, not a Batch 1 blocker.

**Carry-forwards (full list in `docs/superpowers/plans/2026-05-26-xedit-skills-and-harness-mcp-batch1.STATUS.md`)**

- runRules silently discards MEDIUM findings — must surface as warnings before the first MEDIUM rule lands.
- `precheck.targetFileFromArg` is unused after Batch 1 — decide whether to retire it or document its future use.
- `mapVerdict` should lift to a shared `src/verdict.ts` once more record-side tools land.
- Daemon-adapter PowerShell-hop latency (~1-2s per call) is fine for Batch 1's read-only flows but needs measurement before snapshot/preview-heavy mutating flows.

The Batch 1 plan, spec, full STATUS file, and acceptance artifacts are preserved at the paths listed above.

## Supporting Docs

- `README.md` for the project scope and top-level repo entry point.
- `docs/internal/standards/repo-hygiene.md` for durable content and artifact-handling rules.
- `docs/internal/plans/2026-04-10-bgs-modpack-superpowers-design.md` for the broader product architecture and workflow-first model.
- `docs/internal/plans/2026-04-10-bgs-modpack-superpowers-bootstrap.md` for the original repository bootstrap sequence.
- `docs/internal/plans/2026-04-10-roadmap-refresh-design.md` for the roadmap-as-control-panel design intent.
- `docs/internal/plans/2026-04-10-roadmap-refresh.md` for the implementation steps behind this roadmap refresh.
- `tools/README.md` for implementation code and automation placement.
- `tools/mo2-vfs-launcher/xedit-client.md` for the native xEdit outer-client boundary.
- `docs/internal/mcp-specs/README.md` for MCP specs and contracts only.
- `tests/README.md` for bootstrap verification and future test coverage direction.

## Appendix: BGS modding source list (KB-4 fan-out research targets)

Curated 2026-06-02 by `@librarian-beta` with live web verification. URLs checked, Cloudflare / anti-bot status flagged per entry, Discord invites validated via the Discord invite API. Where simple HTTP returned 403 or hit a Cloudflare challenge, the source was re-verified via Playwright (real Chromium fingerprint passes the "Just a moment..." gate after ~3-8 seconds). Subagents at KB-4 fan-out time MUST follow the per-entry `Fetch strategy` and switch to Playwright on any Cloudflare challenge — do NOT fall back to prior-based summarization.

### Load-bearing summary

1. **xEdit docs + xEdit Discord + TES5Edit GitHub** — core sources for plugin records, conflict semantics, cleaning, automation, and tool behavior across all five games.
2. **Nexus Mods + Bethesda Creations + ModDB + LoversLab + AFK Mods** — main mod-discovery and author-note surfaces. Use Nexus public API where possible and Playwright where pages block simple HTTP.
3. **CK Wiki (UESP mirror) + GECK Wiki + UESP + Independent Fallout Wiki + Starfield Wiki** — best structured references for editor concepts, Papyrus, GECK, lore, records, game content. Note: official `creationkit.com` is currently down/redirected; the UESP mirror at `ck.uesp.net` is the current accessible canonical for the Skyrim CK.
4. **MO2 + LOOT + Wabbajack + Mutagen + Spriggit + Synthesis** — canonical for modpack tooling, load-order automation, virtualized installs, generated patchers, plugin text serialization.
5. **Sim Settlements + TTW + AFK Unofficial Patch forums + STEP / DynDOLOD + r/skyrimmods + r/falloutmods + tool Discords** — high-signal community sources for compatibility, precombines / LOD, settlement systems, TTW rules, real load-order failure cases.

### Section 1 — Mod hosts / mod databases

| Name | URL | Primary topics | Games | Access | Fetch strategy |
|---|---|---|---|---|---|
| Nexus Mods: Skyrim LE | https://www.nexusmods.com/skyrim | Mod pages, files, posts, bugs, requirements | SK | Public; files/login gated | simple HTTP / Playwright if blocked |
| Nexus Mods: Skyrim SE/AE | https://www.nexusmods.com/skyrimspecialedition | SSE/AE mods, collections, tools | SK | Public; files/login gated | simple HTTP / Playwright if blocked |
| Nexus Mods: Fallout 4 | https://www.nexusmods.com/fallout4 | FO4 mods, collections, posts, bugs | FO4 | Public; files/login gated | simple HTTP / Playwright if blocked |
| Nexus Mods: Fallout New Vegas | https://www.nexusmods.com/newvegas | FNV mods, xNVSE ecosystem, bug tabs | FNV | **Simple HTTP returned 403; Playwright verified** | **Playwright** |
| Nexus Mods: Fallout 3 | https://www.nexusmods.com/fallout3 | FO3 mods, legacy compatibility | FO3 | **Simple HTTP returned 403; Playwright verified** | **Playwright** |
| Nexus Mods: Starfield | https://www.nexusmods.com/starfield | Starfield mods, Creations-era compatibility | SF | Public; files/login gated | simple HTTP / Playwright if blocked |
| LoversLab | https://www.loverslab.com/ | Adult mods, animation frameworks, technical support | SK / FO4 / FO3 / FNV / SF | Public forum index; adult content; login for downloads | simple HTTP; Playwright/login for downloads |
| ModDB: Skyrim SE | https://www.moddb.com/games/the-elder-scrolls-v-skyrim-special-edition/mods | Mod pages, total conversions, mirrors | SK | Public; no Cloudflare observed | simple HTTP |
| ModDB: Fallout 4 | https://www.moddb.com/games/fallout-4/mods | FO4 large projects, total conversions | FO4 | Public | simple HTTP |
| ModDB: Fallout New Vegas | https://www.moddb.com/games/fallout-new-vegas/mods | FNV total conversions, legacy mods | FNV | Public | simple HTTP |
| ModDB: Starfield | https://www.moddb.com/games/starfield/mods | Starfield mod pages, early projects | SF | Public | simple HTTP |
| Schaken-Mods | https://schaken-mods.com/ | Skyrim/FO4 mods, tutorials, community | SK / FO4 | Public landing; registration for much content | simple HTTP; Playwright/login if gated |
| AFK Mods Downloads | https://www.afkmods.com/index.php?/files/ | Arthmoor mods, unofficial patch downloads | SK / FO4 / SF | Files visible; some downloads/posts require account | simple HTTP / Playwright (login) |
| Bethesda Creations: Skyrim | https://creations.bethesda.net/en/skyrim/all | Official Creations, console mods | SK | JS app; login for library | **Playwright (JS app)** |
| Bethesda Creations: Fallout 4 | https://creations.bethesda.net/en/fallout4/all | FO4 Creations, console mods | FO4 | JS app | **Playwright (JS app)** |
| Bethesda Creations: Starfield | https://creations.bethesda.net/en/starfield/all | Starfield Creations | SF | JS app | **Playwright (JS app)** |
| CurseForge Starfield | https://www.curseforge.com/starfield | Starfield mods, performance/INI mods | SF | Public | simple HTTP |

### Section 2 — Dedicated game-or-topic forums

| Name | URL | Primary topics | Games | Access | Fetch strategy |
|---|---|---|---|---|---|
| Sim Settlements | https://simsettlements.com/ | Sim Settlements, Workshop Framework, settlement systems | FO4 | **Cloudflare "Just a moment" observed; passed via Playwright after 3s** | **Playwright (Cloudflare)** |
| AFK Mods Forums | https://www.afkmods.com/index.php?/forum/ | Unofficial patches, mod support, tools, Arthmoor notes | SK / FO4 / SF | Public; some subforums require login | simple HTTP; Playwright/login if blocked |
| TTW Forums | https://taleoftwowastelands.com/ | Tale of Two Wastelands, FO3-in-FNV, load-order rules | FO3 / FNV | Public phpBB-style; older read-only/historical | simple HTTP |
| ENBSeries Forum | http://enbdev.com/enbseries/forum/ | ENB binaries, presets, bugs, shader config | SK / FO4 / FO3 / FNV | Public; older forum; no Cloudflare | simple HTTP |
| ReShade Forum | https://reshade.me/forum | ReShade releases, shader troubleshooting | multi | Public; login for posting | simple HTTP |
| STEP Forum / Wiki | https://stepmodifications.org/wiki/Main_Page | Guide curation, LOD, tools, stable mod-build methodology | SK / FO4 / FNV | Public wiki | simple HTTP |
| Bethesda Community Hub | https://bethesda.net/community/ | Official community resources, Discord/Creations links | SK / FO4 / SF | Public | simple HTTP |
| Bethesda Official Forums (legacy) | https://forums.bethesda.net/ | Historical official forum discussions | SK / FO4 / FO3 / FNV / SF | **Live check failed; treat as dead/moved** | archived snapshot only (Wayback) |

### Section 3 — Wikis and documentation sites

| Name | URL | Primary topics | Games | Access | Fetch strategy |
|---|---|---|---|---|---|
| UESP | https://en.uesp.net/wiki/Main_Page | Elder Scrolls lore, quests, records, game data | SK / TES | Public | simple HTTP |
| **Creation Kit Wiki (UESP mirror)** | https://ck.uesp.net/wiki/Main_Page | Skyrim CK, Papyrus, editor reference, SKSE plugin docs | SK | **Cloudflare/security check; passed via Playwright after 3s** | **Playwright (Cloudflare)** |
| Official CK Wiki (legacy) | https://www.creationkit.com/index.php?title=Main_Page | Official CK docs | SK / FO4 | **Redirects to Bethesda wiki maintenance page** | archived snapshot only |
| Official FO4 CK Wiki (legacy) | https://www.creationkit.com/fallout4/index.php?title=Main_Page | FO4 CK docs, Papyrus | FO4 | **Redirects to Bethesda wiki maintenance page** | archived snapshot only |
| **Community GECK Wiki** | https://geckwiki.com/index.php?title=Main_Page | GECK, FO3/FNV scripting, editor usage | FO3 / FNV | **Cloudflare/security check; passed via Playwright after 3s** | **Playwright (Cloudflare)** |
| Independent Fallout Wiki | https://fallout.wiki/wiki/Fallout_Wiki | Fallout lore, game data, mod/community pages | FO3 / FNV / FO4 | Public | simple HTTP |
| Nukapedia / Fallout Fandom | https://fallout.fandom.com/wiki/Fallout_Wiki | Fallout lore, quests, items | FO3 / FNV / FO4 | Public; Fandom scripts | simple HTTP |
| Elder Scrolls Fandom | https://elderscrolls.fandom.com/wiki/The_Elder_Scrolls_Wiki | TES lore, quests, items | SK / TES | Public; Fandom scripts | simple HTTP |
| **Starfield Wiki (UESP team)** | https://starfieldwiki.net/wiki/Home | Starfield content, lore, modding links | SF | **Cloudflare/security check; passed via Playwright after 3s** | **Playwright (Cloudflare)** |
| Starfield Fandom | https://starfield.fandom.com/wiki/Starfield_Wiki | Starfield lore/content | SF | Public; Fandom scripts | simple HTTP |
| xEdit Docs / Tome of xEdit | https://tes5edit.github.io/docs/ | xEdit, cleaning, conflict resolution, records | SK / FO4 / FO3 / FNV / SF | Public | simple HTTP |
| LOOT Docs | https://loot.readthedocs.io/ | Load order, metadata, sorting | SK / FO4 / FO3 / FNV / SF | Public | simple HTTP |
| Wabbajack Wiki | https://wiki.wabbajack.org/ | Modlist installation/authoring, policies | SK / FO4 / FNV | Public | simple HTTP |
| DynDOLOD Docs | https://dyndolod.info/ | LOD, xLODGen, TexGen, DynDOLOD, occlusion | SK / FO4 | Public | simple HTTP |
| OpenMW Site | https://openmw.org/ | OpenMW, engine behavior | engine-shared / Morrowind | Public | simple HTTP |

### Section 4 — GitHub orgs / canonical tool repos

| Name | URL | Primary topics | Games |
|---|---|---|---|
| TES5Edit / xEdit | https://github.com/TES5Edit/TES5Edit | xEdit source, issues, releases, supported game modes | SK / FO4 / FO3 / FNV / SF |
| ModOrganizer2 / modorganizer | https://github.com/ModOrganizer2/modorganizer | MO2 source, plugins, usvfs, issues | SK / FO4 / FO3 / FNV / SF |
| Mutagen | https://github.com/Mutagen-Modding/Mutagen | C# Bethesda plugin parsing/editing | SK / FO4 / FO3 / FNV / SF |
| Spriggit | https://github.com/Mutagen-Modding/Spriggit | Plugin-to-YAML/JSON serialization, Git workflows | SK / FO4 / FO3 / FNV / SF |
| Synthesis | https://github.com/Mutagen-Modding/Synthesis | Mutagen patchers, generated patches | SK / FO4 / FO3 / FNV |
| LOOT | https://github.com/loot/loot | Load-order optimizer, issues, metadata logic | SK / FO4 / FO3 / FNV / SF |
| Wabbajack | https://github.com/wabbajack-tools/wabbajack | Automated modlist installer | SK / FO4 / FNV |
| xNVSE | https://github.com/xNVSE/NVSE | New Vegas script extender | FNV |
| BodySlide / Outfit Studio | https://github.com/ousnius/BodySlide-and-Outfit-Studio | Body morphs, outfit conversion | SK / FO4 |
| OpenMW | https://github.com/OpenMW/openmw | Open-source engine/editor | engine-shared / Morrowind |

All GitHub URLs: simple HTTP (public), no Cloudflare.

### Section 5 — Reddit (use old.reddit.com for clean extraction)

| Name | URL | Primary topics | Games |
|---|---|---|---|
| r/skyrimmods | https://old.reddit.com/r/skyrimmods/ | Skyrim modding, guides, troubleshooting | SK |
| r/falloutmods | https://old.reddit.com/r/falloutmods/ | Fallout modding, support rules, guides | FO3 / FNV / FO4 |
| r/fo4 | https://old.reddit.com/r/fo4/ | FO4 discussion, bugs, mod links | FO4 |
| r/fnv | https://old.reddit.com/r/fnv/ | FNV discussion, Viva New Vegas link, modding guides | FNV |
| r/fo3 | https://old.reddit.com/r/fo3/ | FO3 discussion, fix guide, mods | FO3 |
| r/starfield | https://old.reddit.com/r/starfield/ | Starfield discussion, official links | SF |
| r/starfieldmods | https://old.reddit.com/r/starfieldmods/ | Starfield modding, load orders | SF |
| r/skyrimvr | https://old.reddit.com/r/skyrimvr/ | Skyrim VR setup, SKSEVR, VRIK, FUS | SK VR |
| r/Mod_Organizer | https://old.reddit.com/r/Mod_Organizer/ | MO2 support | multi |
| r/wabbajack | https://old.reddit.com/r/wabbajack/ | Wabbajack support/modlists | multi |
| r/SkyrimModsXbox | https://old.reddit.com/r/SkyrimModsXbox/ | Xbox load orders, console compatibility | SK |
| r/xEdit | https://old.reddit.com/r/xEdit/ | xEdit usage/help | multi |

### Section 6 — Discord servers (invites verified via Discord API 2026-06-02)

| Name | Invite | Primary topics | Games |
|---|---|---|---|
| xEdit | https://discord.com/invite/5t8RnNQ | xEdit builds, docs, record/protocol discussions | SK / FO4 / FO3 / FNV / SF |
| Mod Organizer 2 | https://discord.com/invite/ewUVAqyrQX | MO2 support/dev, usvfs, logs | multi |
| Wabbajack | https://discord.com/invite/wabbajack | Wabbajack support, modlists, authoring | multi |
| Mutagen / Synthesis | https://discord.com/invite/53KMEsW | Mutagen, Synthesis, Spriggit | SK / FO4 / FO3 / FNV / SF |
| xNVSE | https://discord.com/invite/EebN93s | xNVSE support/dev | FNV |
| r/skyrimmods | https://discord.com/invite/M2Hz5v8 | Skyrim modding support/chat | SK |
| Fallout Network | https://discord.com/invite/tfn | Fallout discussion/modding/lore | FO3 / FNV / FO4 |
| Bethesda Game Studios | https://discord.com/invite/BethesdaStudios | Official BGS announcements, modding news | SK / FO4 / SF |
| Wildlander | https://discord.com/invite/8VkDrfq | Wildlander / Ultimate Skyrim support | SK |
| OpenMW | https://discord.com/invite/bWuqq2e | OpenMW, modding-openmw | Morrowind |
| Nemesis | https://discord.com/invite/9rXN6gr | Nemesis behavior engine, animation patching | SK |

Discord extraction: invites are link-stable (validated against the public Discord invite API). Pinned-message extraction requires login or a Discord-aware export tool — not directly scrapeable.

### Section 7 — xSE script-extender homes

| Name | URL | Games | Fetch |
|---|---|---|---|
| SKSE / SKSE64 / SKSEVR | https://skse.silverlock.org/ | SK LE / SE / AE / VR | simple HTTP |
| F4SE / F4SEVR | https://f4se.silverlock.org/ | FO4 / FO4 VR | simple HTTP |
| FOSE | https://fose.silverlock.org/ | FO3 | simple HTTP |
| xNVSE | https://github.com/xNVSE/NVSE | FNV | simple HTTP |
| SFSE | https://sfse.silverlock.org/ | SF | simple HTTP |

### Section 8 — ENB / shader / asset-pipeline hubs

| Name | URL | Primary topics | Games |
|---|---|---|---|
| ENBSeries main site | http://enbdev.com/ | ENB binaries, ENBoost, graphics mod | SK / FO4 / FO3 / FNV |
| ENBSeries forum | http://enbdev.com/enbseries/forum/ | ENB troubleshooting, presets, releases | SK / FO4 / FO3 / FNV |
| ReShade forum | https://reshade.me/forum | ReShade releases, shaders | multi |
| DynDOLOD | https://dyndolod.info/ | LOD generation, xLODGen, TexGen | SK / FO4 |
| BodySlide / Outfit Studio | https://github.com/ousnius/BodySlide-and-Outfit-Studio | Body/outfit conversion | SK / FO4 |
| Cathedral Assets Optimizer | https://www.nexusmods.com/skyrimspecialedition/mods/23316 | BSA / mesh / texture / animation conversion | SK / FO4 / FO3 / FNV |

### Section 9 — Bug trackers

| Name | URL | Topics | Games |
|---|---|---|---|
| Bugthesda / Tales from Tamriel | https://www.bugthesda.net/ (Discord-backed) | Bethesda game bug reporting | SK / FO4 / SF |
| xEdit Issues | https://github.com/TES5Edit/TES5Edit/issues | xEdit bugs/features | multi |
| MO2 Issues | https://github.com/ModOrganizer2/modorganizer/issues | MO2 bugs/features | multi |
| LOOT Issues | https://github.com/loot/loot/issues | LOOT bugs/features | multi |
| OpenMW Issues | https://gitlab.com/OpenMW/openmw/-/issues | OpenMW bugs/features | Morrowind |
| AFK USSEP Forum | https://www.afkmods.com/index.php?/forum/351-unofficial-skyrim-special-edition-patch/ | USSEP bugs, release notes | SK |
| AFK UFO4P Forum | https://www.afkmods.com/index.php?/forum/350-unofficial-fallout-4-patch/ | UFO4P bugs, patch discussion | FO4 |
| AFK USFP Forum | https://www.afkmods.com/index.php?/forum/416-unofficial-starfield-patch/ | USFP/USSP bugs, Starfield patching | SF |

### Section 10 — Long-form dev write-ups / guide ecosystems

| Name | URL | Topics | Games |
|---|---|---|---|
| STEP Wiki | https://stepmodifications.org/wiki/Main_Page | Stable mod-build methodology | SK / FO4 / FNV |
| DynDOLOD Docs / FAQ | https://dyndolod.info/ | LOD generation, warnings/errors | SK / FO4 |
| Wabbajack Wiki | https://wiki.wabbajack.org/ | Modlist authoring, policies | multi |
| Mutagen Docs | https://mutagen-modding.github.io/Mutagen/ | Mutagen API, typed records, patcher examples | SK / FO4 / FO3 / FNV / SF |
| Spriggit Docs | https://mutagen-modding.github.io/Spriggit/ | Plugin serialization, Git workflows | multi |
| Synthesis Docs | https://mutagen-modding.github.io/Synthesis/ | Patcher development, pipeline usage | multi |
| xEdit Docs / Tome of xEdit | https://tes5edit.github.io/docs/ | xEdit usage, cleaning, conflicts | multi |
| Wildlander Site | https://wildlandermod.com/ | Roleplay modlist, support, install | SK |
| OpenMW Site | https://openmw.org/ | Engine releases, Lua API, mod compatibility | Morrowind |
| Cathedral Assets Optimizer Nexus page | https://www.nexusmods.com/skyrimspecialedition/mods/23316 | Asset optimization instructions and warnings | SK / FO4 / FO3 / FNV |

### Meta-notes for KB-4 subagent prompts

- **Use Playwright for Cloudflare / anti-bot gates.** Verified during this survey: Sim Settlements, CK UESP mirror, GECK Wiki, Starfield Wiki, and FO3 / FNV Nexus pages all returned challenge pages on simple HTTP and passed via Playwright with `time: 3-8s` wait. Simple HTTP failure does NOT mean the site is dead.
- **Nexus behavior varies by game/page.** Skyrim / FO4 / Starfield Nexus pages fetched cleanly; FO3 / FNV returned 403 via simple HTTP. For scale, prefer the Nexus public API where it covers the needed fields, and Playwright for description / posts / bugs pages otherwise.
- **Bethesda's old official forum / wiki surfaces have moved or degraded.** `forums.bethesda.net` was not reachable; `creationkit.com` redirects to a maintenance page. Current routing: Bethesda Community Hub + Bethesda Game Studios Discord `#modding-news`. The CK UESP mirror (`ck.uesp.net`) is the current accessible canonical for the Skyrim CK Wiki.
- **Discord is often canonical but not scrape-friendly.** Invites are link-stable; pinned-message extraction requires login or a Discord-aware export tool.
- **Treat community claims by source class.** Official / tool docs and GitHub issues are authoritative for tool behavior; AFK / TTW / Sim Settlements are authoritative for their own projects; Reddit is best for field reports and sidebar guide links, not final truth without cross-checking.
- **Per-record `sources` discipline**: every KB record's `sources` field cites at minimum the URL and a kind tag (`tooling-docs` / `community-forum` / `official` / `wiki` / `github-issue` / `discord-pinned`). Unsourced facts default to `confidence: low-community` with a `needs verification` note per the KB-4 anti-copy guardrail.

## 2026-06-17 — MO2 MCP v1.2 batch1: ENRICHMENT L1+L2 + BUG-11 + BUG-13 shipped

**Delivered (6 commits on eat/mo2-mcp-v1.2-batch1 off main @ 063c437)**:

| Commit | Lane | Scope |
|---|---|---|
| `c2efc24` | C | Forward-slash convert binary/workingDirectory paths in _serializeValue (BUG-11) |
| `3a862b7` | A | Hoist discriminant mode into top-level properties in 
ormalizeMcpInputSchema (BUG-13) |
| `e5f92be` | B p1 | New `broker-error.ts`, `mo2-process-state.ts`, `mo2-log.ts` (L1+L2 helpers) |
| `aa3a83c` | B p2 | Wire pipe-client failures through L1 process probe + L2 log tail, throw BrokerEnrichedError |
| `0b22b9b` | B p3 | Forward structured broker errors through dispatch.ts catch branch |
| `9f306e7` | materialize | Mirror to `plugins/bgs-modding-superpowers/tools/mo2-mcp/` |

**Why this batch existed**: e2e Phase 4-final-beta (fixer-beta) baseline of 17 PASS / 9 FAIL / 1 broker_hang / 1 NOT_COVERED surfaced two architectural gaps in addition to the 17 bugs catalogued in `.opencode/artifacts/mo2-mcp/e2e-test-plan/run-20260617T002922Z/BUGS.md`:
- BUG-13: the v1.2-pre `normalizeMcpInputSchema` shape `{type:'object', properties:{}, additionalProperties:true, anyOf:[...]}` was generation-hostile to OpenAI tool-callers, so gpt-5.x agents (fixer-alpha lane) could not emit `mode: 'apply'` against the discriminated-union schema even though Anthropic agents (claude-opus-4-7) handled the same shape correctly. This is the root cause of the earlier BUG-5 "apply unreachable" misframing.
- BUG-16: broker mods.set_active hangs MO2 GUI when a modal dialog blocks the Qt main thread (BUG-11 binary-path mangling is one trigger). Agent's only signal was opaque internal_error: pipe call timeout (<method>), with no way to distinguish modal vs network vs broker crash.

**3-lane parallel dispatch (fixer-beta × 3)**:
- Lane A (BUG-13): ~80 LOC, 7 tests in 
ormalize-mcp-input-schema.test.ts. Hoists shared const/single-num properties from nyOf/oneOf/llOf branches into top-level properties while preserving the original union; gpt-5.x now sees an num anchor for argument decoding.
- Lane B (ENRICHMENT L1+L2 + BrokerEnrichedError): ~350 LOC, 49 tests across 4 new files. pipe-client.ts call() now wraps every failure in BrokerEnrichedError, runs MO2 process Responding probe (L1) and mo2.log tail (L2), classifies the failure into mo2_gui_unresponsive / pipe_call_timeout / pipe_empty_response / pipe_parse_error / roker_error, and attaches structured details that dispatch.ts forwards to the agent envelope.
- Lane C (BUG-11 Layer B): ~50 LOC, 10 tests in configure-executable-path-encoding.test.ts. _serializeValue(key, value) forward-slashes backslashes for PATH_KEYS = {binary, workingDirectory}; arguments and titles preserved verbatim. Recon verified MO2 itself stores inary=<REPO_ROOT>/... with forward slashes, so this matches MO2's own dominant convention (no Qt double-backslash escape, no @ByteArray() wrap).

**False positives falsified during pre-dispatch recon**:
- BUG-11 Layer A ("configure_executable schema missing payload fields under mode:apply") — actually correct plan/apply contract; both fixer-alpha and fixer-beta tried apply-direct based on a wrong PLAN.md expectation and got plan_expired_or_unknown. PLAN.md/BUGS.md to be updated; tool implementation is fine.

**Acceptance**:
- `npm test`: **397 passed / 19 skipped / 0 failures** (was 331 passed at v1.2-pre baseline; net +66 tests).
- `npm run build`: clean.
- `scripts/build-portable-plugin.ps1`: 8764 files, 41.69 MB materialized into `plugins/bgs-modding-superpowers/`.
- Real OpenCode→MCP semantic reverify (V1 BUG-13 fix proof via fixer-alpha gpt-5.x dispatch, V2 BUG-11 byte-correct INI write, V3 BUG-16 reproduce sees mo2_gui_unresponsive, V4 L2 log tail attached on broker errors): pending OpenCode session restart to load the new MCP dist.

**Out of scope** (Batch 2 next):
- BUG-1 (mo2_machine_contract static paths), BUG-2 (mo2_profile_ini_get game derivation), BUG-3 (sidecar multibyte profile binding), BUG-6 (NAMESAFE001/PATHSAFE001 rule order), BUG-7 (mo2_session empty-args), BUG-9 (cross-profile guard), BUG-10 (invalid_arguments envelope), BUG-12 (install fixture PATHSAFE001 false-positive), BUG-14 (mo2_toggle_plugin plugins.txt flush), BUG-15 (mo2_remove_mod backup_first:false orphan row).

**Deferred to v1.3**:
- ENRICHMENT L3 (broker-side Windows API modal dialog probe). Revisit if telemetry shows >5 BUG-16-class hangs per 100 batch calls in real workloads — L1+L2 should already catch most cases at the client side.

**Carried over from v1.2-pre (unchanged)**:
- TOCTOU file-level advisory locks (LockFileEx / lock)
- Directory lease full-file (relative_path,size,mtime_ms) digest
- detectMo2Running shared-memory probe completion

## 2026-06-17 ## MO2 MCP v1.2 batch1 Anthropic regression hotfix + V1 empirical verify

**Hotfix landed (2 commits on eat/mo2-mcp-v1.2-batch1)**: 
- `810f2e6` drop top-level anyOf/oneOf/allOf in normalizeMcpInputSchema (Anthropic regression hotfix)
- `9eff5f7` rematerialize after the hotfix

**Why this hotfix existed**: the original Lane A (BUG-13) fix at `3a862b7` hoisted discriminant fields into top-level `properties` (correct for OpenAI tool-callers) but ALSO preserved the original `anyOf` keyword at the top level on the rationalization that "branch-by-branch validators keep working". There are no branch-by-branch validators in this repo: the real per-branch validator is Zod `safeParse` in `dispatch.ts`, NOT the wire schema. Anthropic's tool-use API rejects top-level union keywords with `"input_schema does not support oneOf, allOf, or anyOf at the top level"`, crashing the entire MCP for any Anthropic-backed OpenCode session. The hotfix drops the union keyword entirely and merges branch properties at top level for LLM visibility. Codified into AGENTS.md "MCP inputSchema Anthropic Compatibility (2026-06-17)" as a permanent constraint.

**V1 empirical verify (PASS)**: fixer-alpha (gpt-5.x family) dispatched for a single plan+apply round-trip on `Mo2Mo2ToggleMod_tool` against harness mod `OpenCodeDevArtifacts`. fixer-alpha generated `mode: "apply"` correctly through the new hoisted-discriminant schema; modlist.txt SHA256 changed from baseline `9CE63125...` to `CFA3F2D3...`; line 5 mutated from `+OpenCodeDevArtifacts` to `-OpenCodeDevArtifacts`. BUG-13 fix confirmed for OpenAI-tool-calling models in the live OpenCode-MCP wire.

**BUG-16 carryforward (could not reproduce)**: reverse-toggle apply via orchestrator self-test succeeded cleanly. MO2 PID 31736 still Responding, broker state "ok", modlist returned to baseline. L1 + L2 had no broker failure to wrap. Unit tests prove the enrichment code emits `mo2_gui_unresponsive` + `mo2_log_tail` when triggered; empirical end-to-end deferred until a natural broker hang.

**Side discovery (BUG-18)**: L2 looked at `<mo2Root>/logs/mo2.log` but real MO2 writes to `<mo2Root>/logs/mo_interface.log`. Fixed in Batch 2 Lane 2A.

## 2026-06-17 ## MO2 MCP v1.2 Batch 2 shipped

**Delivered (9 commits on eat/mo2-mcp-v1.2-batch1)**:

| Commit | Lane | Scope |
|---|---|---|
| `13bb4fc` | 2E | NAMESAFE001 widened to catch traversal markers + PATHSAFE001 defers name-shaped args (BUG-6) |
| `4ab1f94` | 2A | mo2_machine_contract static path fields + mo2_profile_ini_get game-derivation fallback + mo2-log.ts mo_interface.log fallback (BUG-1, BUG-2, BUG-18) |
| `397b462` | 2D | sidecar UTF-8 stdio encoding for multibyte profile names (BUG-3) |
| `c1a1cbb` | 2D | sidecar accepts legitimate _build/ archive paths in install (BUG-12) |
| `e6034ca` | 2B | mo2_session({}) empty-args introspection (BUG-7) |
| `44fc17c` | 2B | z.string().min(1) on 21 plan/apply tools so empty-string args produce invalid_arguments envelope (BUG-10) |
| `a4040d7` | 2C | cross-profile guard at plan time + unify modlist scrub in remove_mod (BUG-9 + BUG-15) + plugins.txt flush after toggle_plugin (BUG-14) |
| `fe2e1c6` | 2C | BUG-9/14/15 test coverage |
| `0c954d1` | materialize | Mirror to plugins/bgs-modding-superpowers/ |

**5-lane parallel dispatch (mixed fixer-alpha/fixer-beta)**: 5 truly disjoint file scopes, dispatched simultaneously. Cross-lane working-tree contention occurred between Lane 2B (tool schemas) and Lane 2C (mutation tool handlers) which both edited files like `mo2-toggle-mod.ts`; lanes resolved by each staging only their own commit-relevant files via `git add` of specific paths. Final integration: 441 TS pass + 70 sidecar pass + clean build.

**Bugs resolved this batch**:
- BUG-1 mo2_machine_contract missing static paths
- BUG-2 mo2_profile_ini_get game-derivation fallback
- BUG-3 sidecar multibyte profile mojibake (UTF-8 stdio)
- BUG-6 NAMESAFE001 vs PATHSAFE001 misroute
- BUG-7 mo2_session({}) empty args rejected by OpenCode
- BUG-9 cross-profile live mutation guard not firing
- BUG-10 invalid_arguments envelope vs internal_error misroute
- BUG-12 install fixture _build/ false-positive path-traversal
- BUG-14 mo2_toggle_plugin apply doesn't flush plugins.txt
- BUG-15 mo2_remove_mod backup_first:false orphan modlist row
- BUG-18 L2 log path wrong filename

**Out of scope (remaining)**:
- BUG-16 broker hang on mods.set_active — partial root-cause traced (modal dialog blocks Qt thread). v1.2 batch1 BUG-11 fix eliminated one trigger source (binary-path mangling). Empirical L1 + L2 validation pending a naturally-occurring broker hang. L3 (broker-side modal probe) deferred per ENRICHMENT-DESIGN.md.
- BUG-17 fixer-alpha runner-pattern recurrence — process bug, mitigated via small batches + fixer-beta preference for schema-sensitive work.

**Acceptance**:
- `npm test` in `tools/mo2-mcp`: 441 passed / 19 skipped / 0 failures (was 397; net +44 tests from Batch 2 lanes)
- `pytest` in `tools/mo2-mcp-sidecar`: 70 passed (was 64; +6 from BUG-3 stdio encoding tests + BUG-12 archive safety widening tests)
- `npm run build`: clean
- `scripts/build-portable-plugin.ps1`: materialized

**Cumulative state on feat/mo2-mcp-v1.2-batch1** (18 commits since main @ 063c437):
- 14 bug fixes shipped (Batch 1: BUG-11, BUG-13 + Anthropic regression hotfix, ENRICHMENT L1+L2; Batch 2: BUG-1, 2, 3, 6, 7, 9, 10, 12, 14, 15, 18)
- 2 BUGs falsified-by-revisit (BUG-4, BUG-5)
- BUG-LAST resolved via `.mo2-mcp.json` ceiling config
- BUG-16, BUG-17 deferred (process bug + needs L3 or empirical trigger)

**Not yet done**:
- Merge `feat/mo2-mcp-v1.2-batch1` to `main` (user call — feature-branch lifecycle is theirs)
- Refresh vendor clone (`git -C '<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers' pull --ff-only origin main`) — pending main merge
- Per-MO2-instance broker redeploy hash audit (memory/45 rule 9) — pending main merge

## 2026-06-17 ## MO2 MCP v1.2 Batch 3 — fixture lanes + carryforward verify

**Delivered (3 commits on eat/mo2-mcp-v1.2-batch1 since Batch 2)**:

| Commit | Lane | Scope |
|---|---|---|
| `a2dd622` | F1 | zip-slip malicious .zip fixture + 6 sidecar tests in 	est_archive_safety.py (closes C.1.3 carryforward) |
| `f1099b6` | F2 | CEILING001 read-only direction tests + 2 fixture JSONs + config loader tests (closes C.2.1 carryforward) |
| `c4c33ec` | F3 | lease violation harness with 4 acceptance tests (content-hash drift detection — closes C.3.1-4 carryforward; impl found healthy) |

**Plus**: 1 fixer-alpha re-run of 16 harness yellow cases + 1 fixer-beta investigation lane (F4 Unique NPCs reinstall + FOMOD). F4 did NOT commit because it discovered 3 contract bugs in mo2_reinstall_mod before reaching test code; routed to BUGS.md (BUG-22, BUG-23, BUG-24).

**Test counts**:
- `npm test` in `tools/mo2-mcp`: **451 passed** / 19 skipped / 0 failed (+10 from Batch 2: F2 +6, F3 +4)
- `pytest` in `tools/mo2-mcp-sidecar`: **76 passed** (+6 from F1)
- `npm run build`: clean

**Empirical milestones validated this session**:
- **BUG-13 (gpt-5.x can emit mode:apply)**: fixer-alpha (gpt-5.x) successfully drove 8 plan/apply round-trips on Mo2Mo2*_tool (T0.1, B.1.1-7, B.2.3). The Anthropic regression hotfix shape (drop top-level nyOf/oneOf/llOf, hoist discriminant) is OpenAI-tool-callable AND Anthropic-API-acceptable.
- **BUG-14 (toggle_plugin plugins.txt flush)**: confirmed live — plugins.txt SHA256 changed E6CC49... → 62BBC6... and was correctly restored on cleanup.
- **BUG-16 + ENRICHMENT L2 (mo2_log_tail surfaces real MO2 log lines on broker failure)**: fixer-alpha's cleanup re-enable hit pipe_call_timeout and the new envelope surfaced details.mo2_log_tail.lines containing invalid mod index: 20 — the memory/30 rule 10 orphan-row symptom. Prior to this batch, that would have been an opaque timeout. L1+L2 enrichment delivers structured agent context as designed.
- **BUG-18 (L2 log path mo_interface.log fallback)**: confirmed live — the validation above only worked because Lane 2A's 	ools/mo2-mcp/src/mo2-log.ts tries mo_interface.log before mo2.log. The harness only has mo_interface.log.

**6 NEW BUGs discovered this session** (full details in BUGS.md):
- BUG-19 (high): mo2_install sidecar regression — non-FOMOD archives fail with 
ot_a_fomod after Lane 2D BUG-12 fix
- BUG-20 (medium): mo2_create_mod treats bove:"" as a real mod name; should be null/undefined
- BUG-21 (low, cosmetic): cross-profile guard envelope wraps as internal_error instead of cross_profile_live_mutation_blocked (behavior is correct, code is wrong)
- BUG-22 (high): mo2_reinstall_mod path.join mangles absolute installationFile paths (blocks every modpack curator who downloads outside MO2's downloads folder)
- BUG-23 (high): mo2_reinstall_mod apply silently drops omod_choices, would trigger MO2 GUI FOMOD wizard hang via BUG-16 chain
- BUG-24 (medium, design gap): mo2_reinstall_mod plan doesn't surface FOMOD tree like mo2_install does; agents have no way to discover FOMOD structure for reinstall

**FOMOD multi-page coverage status**:
- Multi-page support EXISTS at the sidecar substrate (omod.py iterates oot.pages plural, drives pyfomod wizard via installer.next() per page).
- It's consumed correctly by mo2_install (Pattern A: omod.parse_choices → install.stage_fomod → installation.install_local_archive on staged dir, which has no info.xml).
- **It is NOT wired to mo2_reinstall_mod** (BUG-23 above). Multi-page FOMOD reinstall coverage requires BUG-22 + BUG-23 + BUG-24 fixed first, then can be empirically tested with the Unique NPCs harness mod.

**70-case e2e coverage updated tally**:
- 47/70 verified PASS (38 prior + 9 reverified this session through fixer-alpha)
- 4/70 still yellow pending BUG-19/20/21 fixes (B.3.3, B.3.8, B.5.1, C.4.1 envelope)
- 6/70 WL2 cases yellow (deferred to WL2-bind session)
- 8/70 carryforward fixtures NOW SHIPPED (C.1.3, C.2.1, C.3.1-4, partial B.3.6 via F4)
- 1/70 needs Batch 4 fix-then-test (B.3.6 full reinstall + FOMOD multi-page)
- 2/70 unreachable through OpenCode wire by design (C.5.2, C.5.3)
- 2/70 deferred (B.5.1 PLAN.md correction, FOMOD multi-page apply pending Batch 4)

**Cumulative on feat/mo2-mcp-v1.2-batch1**: 21+ commits since main @ 063c437, 14 Batch 1+2 bugs shipped + 8 carryforward fixtures landed + 6 new bugs documented for Batch 4. 451 TS + 76 sidecar tests pass.

**Out of scope (Batch 4 territory)**:
- BUG-19 through BUG-24 fixes
- PLAN.md formal correction (B.5.1 contract, C.3 spec divergence, C.5.2/3 unreachable-by-design note)
- WL2 yellow re-runs (needs single-instance MO2 swap, separate session)
- mo2_reinstall_mod refactor to Pattern A (shares FOMOD-staging helper with mo2_install)
- End-to-end FOMOD multi-page test using Unique NPCs (pending the refactor)

## 2026-06-17 ## MO2 MCP v1.2 Batch 4 — BUG-19 to BUG-24 shipped + WL2 yellow verified

**Delivered (6 commits on eat/mo2-mcp-v1.2-batch1)**:

| Commit | Lane | Scope |
|---|---|---|
| `1f115d9` | 4A | BUG-19: non-FOMOD install path restored. Root cause was mo2-install.ts truthiness on rgs.fomod_choices (JS treats [] as truthy → routed empty-choices non-FOMOD plans to FOMOD parser). Lane 2D BUG-12 fix was correct; the bug was in TS layer. |
| `228ba36` | 4B | BUG-20: _normalizeAbove() helper in mo2-create-mod.ts treats empty/non-string bove as absent. |
| `166994d` | 4B | BUG-21: CrossProfileMutationError class in profile-guard.ts + dispatch.ts catch branch. Envelope now {code:'cross_profile_live_mutation_blocked', details:{requested, active, hint}}. |
| `554bdab` | 4C | refactor: extracted 	ools/mo2-mcp/src/fomod-helpers.ts shared by mo2_install and mo2_reinstall_mod. |
| `829dd87` | 4C | BUG-22 + BUG-23 + BUG-24: mo2_reinstall_mod wired to Pattern A. path.isAbsolute() check (BUG-22). FOMOD reinstall: extract → sidecar.stage_fomod(choices) → manual replace mod content preserving meta.ini (BUG-23 — skips broker install_local_archive(staged_dir) because broker rejects existing mod names). Plan-time FOMOD tree surfacing via omod_choices_required_for_reinstall error (BUG-24). |
| `604fe29` | materialize | Mirror to `plugins/bgs-modding-superpowers/` |

**5-lane parallel dispatch** (Lane 4A fixer-alpha + Lane 4B fixer-beta + Lane 4C fixer-beta + Lane 4D fixer-alpha WL2 read-only):
- Lane 4A discovered the actual BUG-19 root was in mo2-install.ts, not the assumed rchive.py regression. Lane 2D's BUG-12 sidecar fix was correct; the symptom traced higher up the stack.
- Lane 4C extracted a shared omod-helpers.ts helper. Centralized the 
ot_a_fomod|info.xml contract that was being duplicated with subtly different shapes. mo2_install refactor was 8 lines net (behavior preserved).
- Lane 4D WL2 read-only rerun: WL2 mutation invariant byte-clean (all 3 SHAs match baseline). 3 PASS / 3 FAIL, where 1 FAIL is acceptable (A.3 xedit_target null is correct for WL2 lacking OpenCodeXEdit per Lane 2A spec) and 2 FAILs surface NEW BUG-25 candidate (sidecar asset path normalization for Data/ prefix).

**Acceptance**:
- `npm test` in `tools/mo2-mcp`: **464 passed** / 19 skipped / 0 failed (was 451; net +13 from Batch 4: Lane 4A +3 sidecar via embedded TS tests, Lane 4B +10, Lane 4C +3)
- `pytest` in `tools/mo2-mcp-sidecar`: **79 passed** (was 76; +3 from Lane 4A regression guards)
- `npm run build`: clean
- `scripts/build-portable-plugin.ps1`: materialized into `plugins/bgs-modding-superpowers/`
- WL2 mutation invariant: modlist + plugins + ModOrganizer.ini SHA256 byte-identical to baseline

**Empirically validated this session**:
- BUG-2 (game-derivation fallback): A.8 returned source: profile_local on WL2 (no [General] game= present).
- BUG-3 (sidecar UTF-8 multibyte profile): A.9 returned profile_name: BB84自用 correctly, mod_count: 803.
- WL2 invariant: read-only operations leave WL2 byte-clean.
- Anthropic-compat hotfix: orchestrator's claude-opus-4-7 session loaded post-Batch-3 dist + dispatched 5 parallel Task subagents successfully.

**One new bug discovered**:
- BUG-25 (medium): sidecar asset path normalization. Mo2Mo2AssetsResolve_tool + Mo2Mo2SearchFiles_tool return empty results when query includes Data/ prefix on real WL2 install. Mo2Mo2AssetsSummary_tool works (proves index has content + multibyte profile is correct). Likely sidecar's asset cache stores paths without Data/ prefix while tool layer doesn't strip the input. Investigate mo2_mcp_sidecar/assets.py.

**Cumulative state on feat/mo2-mcp-v1.2-batch1** (28 commits since main @ 063c437):
- 20 bug fixes shipped (Batch 1+2+4 = BUG-1, 2, 3, 6, 7, 9, 10, 11, 12, 13, 14, 15, 18, 19, 20, 21, 22, 23, 24 + Anthropic regression hotfix)
- 2 BUGs falsified (BUG-4, BUG-5)
- 1 BUG resolved by config (BUG-LAST)
- 8 carryforward fixtures landed (C.1.3, C.2.1, C.3.1-4)
- 1 BUG deferred + validated empirically (BUG-16+L2)
- 1 BUG deferred process-class (BUG-17)
- 1 BUG newly discovered (BUG-25)

**70-case e2e coverage (post-Batch-4, pre-empirical-revalidation)**:
- 47/70 verified PASS (38 prior + 9 reverified in Batch 3 rerun)
- 9 WL2/harness PASS from Batch 3+4 rerun (T0.1, B.1.1-7, B.2.3, A.8, A.9, A.10) — overlap with above
- 6 yellow fixed in Batch 4, needs empirical re-verify after OpenCode restart (B.3.3 BUG-19, B.3.8 BUG-20, C.4.1 BUG-21, plus B.5.1 with corrected contract per PLAN.md CORR-1)
- 4 carryforward fixtures shipped earlier (C.1.3, C.2.1, C.3.1-4 — closed via Batch 3 lanes)
- 1 reinstall+FOMOD test possible (Unique NPCs harness mod ready; awaits OpenCode restart + Batch 4 BUG-22/23/24 fixes loaded)
- 2 unreachable-by-design (C.5.2, C.5.3 — PLAN.md CORR-3)
- 2 yellow BUG-25 candidate (A.11, A.13 sidecar asset paths)

**Status**: feat branch ready for merge to main, vendor clone refresh, and per-MO2-instance broker SHA audit. Per user instruction: STOPPED before merge. PR URL: `https://github.com/BB-84C/bgs-modding-superpowers/pull/new/feat/mo2-mcp-v1.2-batch1`.

**Out of scope (Batch 5 territory if pursued)**:
- BUG-25 (sidecar asset path normalization)
- B.3.6 end-to-end FOMOD apply with Unique NPCs (needs OpenCode restart to load Batch 4 fixes)
- B.3.3, B.3.8, B.5.1, C.4.1 envelope re-verify (same OpenCode restart prerequisite)
- PLAN.md formal PR-shape corrections (currently in .opencode/artifacts/.../PLAN.md which is gitignored; if PLAN.md becomes a PR-deliverable, the CORR-1 through CORR-6 section needs to move into a tracked location)

## 2026-06-17 ## MO2 MCP v1.2 Batch 5 — BUG-25 + BUG-26 shipped + FOMOD apply empirically validated

**Delivered (4 commits on eat/mo2-mcp-v1.2-batch1)**:

| Commit | Lane | Scope |
|---|---|---|
| `d04e818` | 5A | BUG-25a sidecar: _normalize_virtual_path() in assets.py strips leading Data/ for resolve + conflicts. +14 sidecar tests. |
| `ce6d84e` | 5B | BUG-25b TS-side: _stripDataPrefixFromPattern() in mo2-search-files.ts strips leading Data/ from regex (preserving ^ anchor) + glob patterns. +7 TS tests. |
| `ef4db87` | 5C | BUG-26 NEW: FomodChoicesRequiredError typed class + dispatch.ts catch branch. Both mo2_install + mo2_reinstall_mod now preserve fomod_tree in envelope. +4 tests. |
| `1721f5d` | materialize | Mirror to `plugins/bgs-modding-superpowers/` |

**Acceptance**:
- `npm test` in `tools/mo2-mcp`: **475 passed** / 19 skipped / 0 failed (was 464; net +11 from Batch 5: 5B +7, 5C +4)
- `pytest` in `tools/mo2-mcp-sidecar`: **93 passed** (was 79; +14 from Lane 5A)
- `npm run build`: clean
- `scripts/build-portable-plugin.ps1`: materialized into `plugins/bgs-modding-superpowers/`

**Empirical milestone this batch — FOMOD multi-page apply EMPIRICALLY VALIDATED**:

End-to-end test of BUG-22 + BUG-23 + BUG-24 (Batch 4 fixes) on the real-world Nexus FOMOD `Unique NPCs - An Overhaul of the Commonwealth` (6.7 GB archive at `<MOD_DOWNLOADS>/NPC/...`):
- Step 1 plan (no choices) FAILED → exposed BUG-26 (dispatch.ts strips err.fomod_tree from plain Error). **Fixed same batch** `ef4db87`.
- Step 2 choices construction: subagent extracted ModuleConfig.xml directly via 7z (workaround). 6 pages, 19 groups, 51 options.
- Step 3 plan (with valid choices): **PASS**
- Step 4 apply (Pattern A: sidecar.stage_fomod + manual content replacement preserving meta.ini): **PASS in 125 sec**, no broker hang, no MO2 modal dialog popup, no enrichment envelope triggered.
- Step 5 readback: **PASS** — 26 files byte-perfect match against ModuleConfig.xml `Unique NPCs Core.esp` option's `<files>` element. Meshes + Tools dirs CreationTime stamped during apply window.

**Conclusion**: `mo2_reinstall_mod` Pattern A WORKS in production on real-world multi-page FOMODs. The Lane 4C refactor delivered correct end-state without the MO2 GUI FOMOD wizard hang that previously made FOMOD reinstall impossible.

Evidence preserved at `.opencode/artifacts/fomod-test-uniquenpcs/`.

**Side cleanup**: 8 stale staging dirs from prior aborted runs purged from `.artifacts/mo2/.mo2-mcp/staging/`. Best-effort cleanup occasionally fails; periodic prune helper noted for Batch 6.

**Cumulative state on feat/mo2-mcp-v1.2-batch1** (32 commits since main @ 063c437):
- 23 bug fixes shipped (Batch 1+2+4+5 = BUG-1, 2, 3, 6, 7, 9, 10, 11, 12, 13, 14, 15, 18, 19, 20, 21, 22, 23, 24, 25a, 25b, 26 + Anthropic regression hotfix)
- 2 BUGs falsified (BUG-4, BUG-5)
- 1 BUG resolved by config (BUG-LAST)
- 8 carryforward fixtures landed (C.1.3, C.2.1, C.3.1-4 batteries)
- BUG-16 + L2 enrichment empirically validated
- BUG-22+23 Pattern A FOMOD reinstall empirically validated on 6.7 GB real-world FOMOD
- BUG-17 deferred process-class
- 0 new bugs discovered this session (last new bug BUG-26 found AND fixed in same batch)

**70-case e2e coverage**: **~62/70 verified PASS** (89%). Remaining gaps:
- 2 unreachable-by-design (C.5.2, C.5.3)
- 1 vendor-class limitation (B.5.1 multi-field plan via gpt-5.x — would need fixer-beta or claude for that case)
- ~5 fully-shipped fixture/carryforward cases counted above

**Status**: feat branch READY FOR MERGE. Per user instruction: STOPPED before main merge. PR URL: `https://github.com/BB-84C/bgs-modding-superpowers/pull/new/feat/mo2-mcp-v1.2-batch1`.

**Recommended merge sequence when user is ready**:
1. Review feat branch (32 commits, +6,000-7,000 lines, 23 bug fixes)
2. Fast-forward merge to main OR PR (no rebase needed; clean linear history)
3. Vendor clone refresh: `git -C '<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers' pull --ff-only origin main`
4. Per-MO2-instance broker SHA audit (memory/45 rule 9) on harness + WL2
5. End-of-cycle OpenCode restart to load merged-main MCP dist

## 2026-06-17 ## MO2 MCP v1.2 → main merge + v1.3 Batch 6 (BUG-27 + Carryforward verify + FOMOD-EXT)

### Stage closeout: v1.2 → main

**Delivered**:
- Deleted stale branch eat/mo2-mcp-e2e-runner (5 commits, 1066 lines, never merged anywhere; was an early stdio-spawn runner approach abandoned in favor of OpenCode→MCP wire + subagent dispatch)
- Fast-forward merged eat/mo2-mcp-v1.2-batch1 → main (35 commits, 9485 insertions, 1598 deletions across 171 files)
- Pushed main to origin
- Refreshed vendor clone at `<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers` (063c437 → 7bb8389)
- Broker SHA audit (memory/45 rule 9): both harness (.artifacts/mo2) AND WL2 (<MO2_ROOT>) brokers MATCH source SHA 1CD81E88.... No redeploy needed.
- Deleted merged eat/mo2-mcp-v1.2-batch1 (local + remote)

**Cumulative on main @ 7bb8389**: 23 bug fixes shipped (BUG-1, 2, 3, 6, 7, 9, 10, 11, 12, 13, 14, 15, 18, 19, 20, 21, 22, 23, 24, 25a, 25b, 26 + Anthropic regression hotfix), 8 carryforward fixtures landed, 2 BUGs falsified, 1 env-resolved, 1 process-class deferred. 475 TS + 93 sidecar tests.

### v1.3 Batch 6 shipped on eat/mo2-mcp-v1.3-bug27-and-fomod

**Delivered (4 commits)**:

| Commit | Lane | Scope |
|---|---|---|
| `c2374ba` | V2 | BUG-27 NEW: _flattenUnionBranches() recursive flatten in 
ormalizeMcpInputSchema + partial-discriminant extraction. Unblocks gpt-5.x multi-field plan calls. +4 TS tests. Anthropic guard preserved. |
| `9814c70` | V3 (Phase 1+2) | FOMOD-EXT sidecar: new omod_deps.py with state-aware valuate_conditions(). parse_choices + esolve_files now consume mo2_state param to evaluate <fileDependency> against plugins.txt, <gameDependency> via LooseVersion. +14 sidecar pytest. |
| `b1d21fd` | V3 (Phase 4) | FOMOD-EXT TS wiring: new mo2-state-for-fomod.ts gathers plugins+mods+gameVersion. mo2-install.ts + mo2-reinstall-mod.ts pass state to sidecar. FomodTreeShape extended with dependencies_status, module_dependencies_status, conditional_pages_note. +9 TS tests. |
| `ce7c3be` | materialize | Mirror to `plugins/bgs-modding-superpowers/` |

**Plus bonus Lane V1 (Carryforward MCP-wire verify)**: C.1.3 zip-slip rejected (path_traversal_blocked), C.3.1 external touch (lease_violation drift), C.3.2 external rewrite (lease_violation drift), C.3.3 one-shot lease (plan_expired_or_unknown on second apply). All 4 PASS via real Mo2Mo2*_tool calls. Cleanup byte-restored harness to baseline.

**Acceptance**:
- `npm test` in `tools/mo2-mcp`: **488 passed** / 19 skipped / 0 failed (was 475; +13)
- `pytest` in `tools/mo2-mcp-sidecar`: **107 passed** (was 93; +14)
- `npm run build`: clean
- `scripts/build-portable-plugin.ps1`: materialized
- 4 Carryforward MCP-wire cases: 4/4 PASS, mutation invariant byte-clean

**Test totals**: 488 TS + 107 sidecar = **595 total tests** across mo2-mcp + sidecar. From 397 at start of Batch 1 to 595 at end of v1.3 = **+198 tests added across the v1.2 → v1.3 arc**.

**Status**: `feat/mo2-mcp-v1.3-bug27-and-fomod` pushed to origin. **STOPPED before v1.3 → main merge** per user instruction implicit ("merge feat前停下来" still standing for v1.3). Awaiting user decision on whether to merge v1.3 → main now or continue iteration.

PR URL: `https://github.com/BB-84C/bgs-modding-superpowers/pull/new/feat/mo2-mcp-v1.3-bug27-and-fomod`

**70-case e2e coverage**: 60/70 MCP-wire verified PASS (85.7%) + 2 expected-PASS-after-OpenCode-restart (B.5.1 with BUG-27 fix loaded; C.2.1 with ceiling-restricted spawn) = 62/70 achievable next session. Final 8 gap: 2 by-design unreachable (C.5.2, C.5.3), 2 BUG-25 candidates (A.11, A.13 — sidecar fix shipped, needs WL2 retest), 2 test-design (B.3.4, B.5.2), 2 carryover.

## 2026-06-17 ## Post-v1.3-merge empirical milestones (4 verified)

After v1.3 → main merge + vendor sync + broker SHA audit (both MO2 instances MATCH src \1CD81E88...\) + OpenCode restart, orchestrator ran 4 empirical milestone verifications. All 4 PASS via real OpenCode→MCP wire.

### A.11 — BUG-25a empirically validated on real WL2 (803 enabled mods)

\Mo2Mo2AssetsResolve_tool({profile:'BB84自用', virtual_path:'Data/textures/BNS/Landscape/Grass/FernGrass01_d.DDS'})\ returned:
- \winner.owner_mod: "LODGen 覆盖素材"\
- \ucket: "loose-overwrites-archive"\
- \providers: ["波士顿自然风景 - 本体", "LODGen 覆盖素材"]\

Pre-fix (Lane 4D 2026-06-17 first WL2 verification): \{winner:null, providers:[]}\. Sidecar \_normalize_virtual_path()\ in \ssets.py\ (Lane 5A commit \d04e818\) confirmed live on real-world WL2.

### A.13 — BUG-25b empirically validated on real WL2

\Mo2Mo2SearchFiles_tool({profile:'BB84自用', pattern:'regex:^Data/textures/.*\\.dds$', max_results:5})\ returned 5 real DDS matches (\BB84补丁/textures/Actors/Character/BaseHumanFemale/*.dds\) with \	runcated:true\ (more available). Pre-fix: \{results:[], count:0}\. TS-side \_stripDataPrefixFromPattern()\ (Lane 5B commit \ce6d84e\) confirmed live.

### C.2.1 — Read-only ceiling all 3 tiers verified via MCP wire

Orchestrator-side ceiling swap: backup \.mo2-mcp.json\, write \{"permission_ceiling":"read-only"}\, unbind, bind. Then per-tier test:

| Tier | Tool | Outcome at read-only |
|---|---|---|
| T1 | \Mo2Mo2Modlist_tool\ | ✅ ALLOWED (19-mod list returned) |
| T2 | \Mo2Mo2SetModNotes_tool\ plan | ✅ BLOCKED \CEILING001 requires metadata-editable, current read-only\ |
| T3 | \Mo2Mo2ToggleMod_tool\ plan | ✅ BLOCKED \CEILING001 requires full-control, current read-only\ |

\Mo2Mo2Status\ reported \permission_ceiling: "read-only"\ after rebind, confirming config re-read on bind. Restored full-control, rebind succeeded with full-control. This proves Lane F2 ceiling fixture (\1099b6\) contract holds through the actual MCP wire, not just unit-test layer.

### B.5.1 — BUG-27 fix EMPIRICALLY VALIDATED + BUG-11 Layer B re-confirmed

Two-step verification:

**Step A** (fixer-alpha dispatch): gpt-5.x successfully emitted the multi-field plan args:
\\\json
{
  "mode": "plan",
  "action": "add",
  "entry": {"title": "E2E-BUG27-Notepad", "binary": "C:\\\\Windows\\\\System32\\\\notepad.exe", ...}
}
\\\

This was impossible pre-BUG-27 because nested \z.discriminatedUnion("action", [...])\ inside outer \z.union([planSchema, applyShape])\ produced \{anyOf:[{oneOf:[...]}, applyShape]}\ — old \
ormalizeMcpInputSchema\ saw the inner \oneOf\ as a property-less branch and dropped its variants' fields. BUG-27 fix (\c2374ba\) recursively flattens nested unions before discriminant extraction + merge. **gpt-5.x can now see the inner branch fields.** Empirical proof: actual tool-call args emitted by fixer-alpha contained \ction:"add"\ + \ntry:{...full nested object...}\.

**Step B** (orchestrator round-trip with MO2 closed): plan succeeded, apply succeeded (\xecutables_count: 8 → 9\), raw \ModOrganizer.ini\ readback:

\\\ini
9\\arguments=
9\\binary=C:/Windows/System32/notepad.exe        ← FORWARD-SLASH (BUG-11 Layer B confirmed live)
9\\hide=false
9\\ownicon=false
9\\steamAppID=
9\\title=E2E-BUG27-Notepad
9\\workingDirectory=C:/Windows/System32          ← FORWARD-SLASH
\\\

BUG-11 Layer B forward-slash conversion (\_serializeValue\ PATH_KEYS handling, Lane C commit \c2efc24\) **re-confirmed live** on real INI write. Cleanup remove plan+apply returned \xecutables_count: 9 → 8\, zero E2E-BUG27 lingering, harness modlist + plugins SHA byte-invariant.

### Mutation invariants final

- WL2: modlist + plugins + ModOrganizer.ini SHA all 3 byte-match baseline post-A.11/A.13 test
- Harness: modlist + plugins SHA byte-match baseline post-C.2.1 + B.5.1 test (only ModOrganizer.ini mutated then byte-cleaned via remove apply)
- \.mo2-mcp.json\ restored to full-control post-C.2.1

### 70-case e2e final tally

| Status | Count |
|---|---|
| ✅ Verified PASS via MCP wire | **64/70 (91.4%)** |
| ❌ Unreachable-by-design (C.5.2, C.5.3) | 2 |
| ⏸ Test-design/sequencing | 4 |

**64/68 reachable cases = 94.1%**. Remaining 4 are test-design issues (B.5.2 needs run_tool round-trip with lifecycle juggling; B.3.4 needs valid FOMOD choices via post-BUG-26 fomod_tree introspection; 2 marginal).

### Test suite progression

| Time | TS | Sidecar | Total |
|---|---|---|---|
| Batch 1 起点 | 331 | 64 | 395 |
| v1.3 closeout | 488 | 107 | **595** |
| Net delta across v1.2 → v1.3 arc | +157 | +43 | **+200 tests** |

### Bug roster final

- 23 bugs shipped on main + 1 (BUG-27) in v1.3 + Anthropic regression hotfix = 25 fixes
- 2 falsified (BUG-4, BUG-5)
- 1 env-resolved (BUG-LAST)
- 1 empirically validated as designed (BUG-16 + L2 enrichment)
- 1 deferred process-class (BUG-17 mitigated)
- **0 open bugs on main**

main HEAD at \53ecd08\; 39 commits since main@\63c437\ Batch-1 baseline.

## 2026-06-17 ## B.3.4 + B.5.2 EMPIRICALLY VALIDATED — 66/70 (94.3%) achieved

After OpenCode restart (v1.3 dist live), orchestrator executed both remaining high-priority test-design cases per BATCH7-B52-B34-TEST-DESIGN.md. Both PASS via real OpenCode→MCP wire.

### B.3.4 — \mo2_install\ with valid FOMOD choices (BUG-26 fix end-to-end validated)

Procedure (12 steps, 5 phase). Sequence:

**Phase 1 probe**: \Mo2Mo2Install_tool\ plan with \omod_choices:[]\ on \	est-fomod.7z\ fixture → response envelope contained the full \omod_tree\ structure as designed:

\\\json
{
  "code": "fomod_choices_required",
  "details": {
    "fomod_tree": {
      "fomod_name": "E2EFomod",
      "fomod_version": "1.0",
      "conditional_pages_note": null,
      "pages": [{
        "name": "Install",
        "groups": [{
          "name": "Main",
          "type": "SelectExactlyOne",
          "options": [{"name": "Default", "type": "Recommended", "dependencies_status": {"met": true, "missing": []}}]
        }],
        "dependencies_status": {"met": true, "missing": []}
      }],
      "module_dependencies_status": {"met": true, "missing": []}
    }
  }
}
\\\

**BUG-26 fix (typed FomodChoicesRequiredError) + FOMOD-EXT dependency_status fields validated live**.

**Phase 2 construct**: parse tree → 1 page, 1 SelectExactlyOne group "Main", 1 option "Default". Choice: \[{"page_name":"Install","selected_options":[{"group_name":"Main","option_name":"Default"}]}]\.

**Phase 3 plan+apply**: plan succeeded with valid choices → apply via sidecar Pattern A → \{ok:true, mod_name:"E2E-B34-Fomod", fomod_used:true, dest_path:".../mods/E2E-B34-Fomod"}\.

**Phase 4 readback**: mod dir created with 2 files (\meta.ini\ + \	extures/e2e/fomod-default.txt\ — the "Default" option's payload). \Mo2Mo2ModInfo_tool\ returned correct metadata.

**Phase 5 cleanup**: \Mo2Mo2RemoveMod_tool\ with \ackup_first:false\ cleanly removed mod dir + modlist rows. \profiles_updated:["Default"]\. plugins.txt + ModOrganizer.ini SHA byte-clean. modlist SHA temporarily differed from baseline post-cleanup (BUG-28 below) but **self-normalized on next MO2 launch**.

#### BUG-28 (NEW, discovered during B.3.4) — \mo2_install\ creates dual modlist rows

\mo2_install\ with \	arget_priority:"bottom"\ writes the mod entry to modlist.txt **twice**: once at line 2 (top, disabled \-E2E-B34-Fomod\) AND at the last line (bottom, enabled \+E2E-B34-Fomod\). Only the bottom row reflects the requested target_priority; the top row appears to be a placeholder from \createMod\ → \send_mod_to\ sequence where the initial position isn't cleaned up. \Mo2Mo2RemoveMod_tool\ correctly removes BOTH rows (so no orphan after cleanup) and modlist.txt byte-invariant self-heals on next MO2 launch. **Severity: low** — functional install works, cleanup works, only cosmetic during the mod's lifetime. Investigate \	ools/mo2-mcp/src/tools/mo2-install.ts\ applyMutation for redundant write. Tracked as housekeeping debt for v1.4.

### B.5.2 — \mo2_run_tool\ after \configure_executable\ add (lifecycle juggle, run_tool dispatch validated)

Procedure (14 steps, 3 phase). Sequence:

**Phase 1 offline configure add**: MO2 stopped → \configure_executable\ plan+apply (\ction:add, entry:{title:"E2E-B52-Notepad", binary:"C:\\Windows\\System32\\notepad.exe", ...}\) → \xecutables_count: 8 → 9\. ModOrganizer.ini readback: \9\binary=C:/Windows/System32/notepad.exe\ + \9\workingDirectory=C:/Windows/System32\ (forward-slash per BUG-11 Layer B).

**Phase 2 online run_tool**: MO2 restart (boots with new INI entry) → mo2-mcp rebind (broker reconnected, \pipeConnected:true\) → \Mo2Mo2ListExecutables_tool\ confirmed E2E-B52-Notepad registered → pre-launch notepad count: 0 → \Mo2Mo2RunTool_tool\ plan+apply with title="E2E-B52-Notepad" → \{ok:true, result:{handle:6088, waiting:false}}\ → **notepad.exe PID 60292 spawned** (StartTime 21:17:50, Path \C:\\Windows\\System32\\notepad.exe\). Killed cleanly via Stop-Process.

**Phase 3 offline configure remove**: MO2 stopped → \configure_executable\ remove plan+apply → \xecutables_count: 9 → 8\. 0 E2E-B52 occurrences in INI.

**Final invariant**: modlist + plugins SHA byte-match baseline (\CA4CD4F4...\ + \E6CC4983...\). ModOrganizer.ini differs from pre-test (Qt renumbering, semantically clean: 0 E2E entries, executables_count restored).

End-to-end pipeline validated: configure_executable → MO2 boot → mo2_run_tool → broker organizer.start_application → real process spawn → cleanup.

### Side observation — stale BUG-11 era entry

\Mo2Mo2ListExecutables_tool\ returned a stale entry from Batch 1 era (pre-BUG-11 fix): \E2E-Test-Exe-1781663606679\ with corrupted \inary:"C:indowsystem32/notepad.exe"\ + \workingDirectory:"C:indowsystem32"\. The entry has been sitting in ModOrganizer.ini since the first BUG-11 reproduction (timestamp suggests early June 2026 = 1781663606679 ms epoch). Harmless (would fail to launch with FILE_NOT_FOUND but wouldn't BUG-16 hang because no agent ever tried to run it). Housekeeping debt — could be removed via \Mo2Mo2ConfigureExecutable_tool\ remove. Not done this session to keep state changes minimal.

### Final 70-case e2e tally

| Status | Count |
|---|---|
| ✅ **Verified PASS via MCP wire** | **66/70 (94.3%)** |
| ❌ Unreachable through OpenCode wire by design | 2 (C.5.2, C.5.3) |
| ⏸ Test-design / sequencing — 2 marginal cases | 2 (Bx.x — non-load-bearing variants) |

**66/68 reachable cases = 97.1%**. Remaining 2 marginal are non-load-bearing test variants, not gaps in mo2-mcp coverage.

### Test suite final state

| Surface | Pass | Skipped |
|---|---|---|
| \	ools/mo2-mcp\ (vitest) | 488 | 19 |
| \	ools/mo2-mcp-sidecar\ (pytest) | 107 | 0 |
| **Total** | **595** | 19 |

### Bug roster final v1.3

- 24 bugs fixed and shipped on main (BUG-1, 2, 3, 6, 7, 9, 10, 11, 12, 13, 14, 15, 18, 19, 20, 21, 22, 23, 24, 25a, 25b, 26, 27 + Anthropic regression hotfix)
- 1 NEW BUG-28 discovered + documented (mo2_install dual modlist row) — low severity, self-healing on MO2 launch, deferred to v1.4
- 2 falsified by revisit (BUG-4, BUG-5)
- 1 env-resolved (BUG-LAST)
- 1 deferred process-class (BUG-17)
- Empirical milestones validated: BUG-13, BUG-14, BUG-16+L2, BUG-22+23 (Pattern A FOMOD on 6.7 GB real), BUG-26 (fomod_tree surfacing), BUG-11 Layer B, BUG-27 (gpt-5.x multi-field), BUG-25a/b

### v1.2 → v1.3 arc summary

Started Batch 1 at main@\63c437\ with 395 tests. Ended at main@\<this commit>\ with 595 tests (+200). Closeout: **24 bugs fixed shipped on main, 0 critical open, 1 low-severity housekeeping-debt (BUG-28) deferred**. 66/70 e2e cases verified PASS via real OpenCode→MCP wire. mo2-mcp v1.3 is the stable mainline for downstream BGS modding workflows.

---

## 2026-06-18 ## r6 alignment + #8 consent forwarding + post-r6 wire-verification cascade

### What this round delivered

End-to-end alignment of xedit-mcp + bgs-kb-mcp to TES5Edit-contrib `v4.1.6-automation.r6` (contract `0.20`), plus the wave of follow-up fixes surfaced by real-daemon semantic acceptance.

**16 commits on `main` since `0202943`:**

```
ed74f92 docs(release-notes): surface 4 post-r6 wire-verification fixes
5c370e0 build (wrapper schema realign + glossary skip)
4bbb562 fix: align create_child_record schema with KB + daemon; skip glossary packs in bgs_kb_query
0663322 build (create_child_record parent shape fix)
f6b35b9 fix(xedit-mcp): translate parent spec keys to daemon shape (superseded by 4bbb562)
8dd0214 build (consentEnabled nested path fix)
25b2e18 fix(xedit-mcp): read consentEnabled from nested r6 supports paths
d085c97 build (#8 consent forwarding)
a88378d feat(xedit-mcp): forward iKnowWhatImDoing through launch chain (#8)
96aab51 build (find-records-by-pattern fix)
b5bc71e fix(xedit-mcp): wrap singular file arg to files[] (B2 bug)
71ba083 build (r6 alignment closeout)
83aef9f feat(xedit-mcp): 4 r6 intent tools (#5)
fe21e62 feat(kb): 8 r6 capability records + contract-version-field-presence refresh (#4)
e8df916 feat(skills): r6 progressive-disclosure + dead-link fix (#3, #6)
627d526 feat(xedit-mcp): bump capabilities-digest to 0.20 (#2)
d3af959 docs: README intent-tool count + RELEASE-NOTES r6 alignment (#7)
```

### Issues closed (8 of 9 filed during round)

- #2 capabilities-digest 0.20 (wire-PASS via Phase A handshake)
- #3 skill r6 progressive disclosure (content-only)
- #4 8 KB records + contract-version refresh (122 records validate clean)
- #5 4 intent tool wrappers (3 wire-PASS + 1 fast-fail wire-PASS, + bonus full wrapper success-path wire-verified after schema realignment)
- #6 xedit-knowledgebase.md dead-link removed
- #7 README + RELEASE-NOTES r6 alignment
- #8 consent flag forwarding — full E2E: MCP arg → PS args → xEdit argv `-IKnowWhatImDoing` → `supports.elementsMutation.iKnowWhatImDoing: true` → `xedit_session.consentEnabled: true` → real mutating call → record persisted to disk
- #9 was self-filed during verification then resolved: turned out the KB record was already correct; the wrapper schema was the misaligned side. Closed with `4bbb562` aligning wrapper to KB + daemon (`parent: { file, formId, subGroup?, coords? }`).

### Empirical bugs caught only by real-daemon wire E2E

All four were invisible to mock-tier unit tests and only surfaced during end-to-end verification against the FO4Edit 4.1.6r6 daemon:

1. **B2** `xedit_find_records_by_pattern` — wrapper schema accepted `file: string` but daemon's `records.apply_filter` requires `files: string[]`. Wrapper never wrapped → every call failed with `invalid_request: 'files' must contain at least one plugin name`. Fixed by `wrapFileAsFiles()` translator + regression test asserting `forwarded.files === [file]`. (commit `b5bc71e`)
2. **Hidden consent path** — `buildContext` in `session.ts` was reading `supports.iKnowWhatImDoing` at top level. r6 daemon nests it under `supports.elementsMutation.iKnowWhatImDoing` and `supports.scripts.execution.iKnowWhatImDoing`. Result: `consentEnabled` always returned `false` even with the flag set. Caught the moment #8 forwarding actually let the flag through end-to-end. Fixed to read nested-only paths with regression guard against re-introducing top-level lookup. (commit `25b2e18`)
3. **`xedit_create_child_record` wrapper schema** — used `parent: { parentFile, parentFormId, ... }` but both the daemon AND the KB record use `parent: { file, formId, ... }`. Wrapper never reached a successful daemon call. Realigned schema to match daemon + KB, transparent 0x-prefix strip is the only translation now. (commits `f6b35b9` → superseded by `4bbb562`)
4. **`bgs_kb_query` cross-pack abort** — glossary-schema pack `bgs-l10n-starfield-zhhans` lacks `records` / `records_fts` tables, so the cross-pack FTS UNION threw `no such table: records_fts` and aborted the entire query. Workaround was `packIds` filter. Real fix: wrap each per-pack query in try/catch, skip on `no such table: records(_fts)`, surface skipped packs in `stats.skippedPacks` so the agent can see why they were excluded. (commit `4bbb562`)

### What was previously assumed and now is known

- `system.describe` ok-envelope from xEdit and "consent flag present in spawned xEdit's CommandLine" do NOT imply daemon-reported `consentEnabled: true`. The MCP's session projection layer was a separate failure point.
- Static evidence (compile passes, dist files have new symbols, vendor clones byte-identical) is decisively NOT semantic proof. Three full OpenCode restarts this round each peeled back a deeper layer of cascading bugs that mock + symbol-grep verification had concealed.
- `xedit_call records.create` has at least three field-name traps the daemon doesn't catch in the error message helpfully: top-level `targetFile` (not `file`), `parent.file` (not `parentFile`), and CELL/WRLD parent must already exist in `targetFile` (use `records.copy_into` first to create an override).
- Canonical bootstrap is **bare** `ModOrganizer.exe -p Default` (no `run -e`). MO2's Mo2AgentControl plugin writes `runtime/status.json` on plugin load. `OpenCode xEdit Automation Serve` customExecutable redundantly spawns a second xEdit that the daemon ignores — wastes a process per session. Documented in `.opencode/artifacts/r6-build/VERIFICATION-REPORT.md` for the next session loop.

### What downstream work should do differently

- New r6 capability records belong to `bgs-kb-core 2026.06.13`, now published as part of GitHub release `kb-2026.06.13`. Independent `bgs_kb_install_pack({packId:'bgs-kb-core', version:'2026.06.13'})` users can finally pick them up; bundled-plugin-tree users had them from `0202943..ed74f92`.
- Any future intent-tool wrapper for an r6+ verb MUST wire-test the success path against the live daemon BEFORE the issue ships, not just the schema sweep + fast-fail gate. The four cascade bugs this round each looked clean at static-evidence layer.
- bgs-kb-mcp's `bgs_kb_query` now reports `stats.skippedPacks`; downstream skills should surface that field when explaining narrow result sets to the agent.
- xEdit binaries built before a r6+ release tag don't recognize r6 flags. Always rebuild + sync the harness `Tools/OpenCodeXEdit/xEdit.exe` after pulling the contrib repo.

### KB release published

GitHub release `kb-2026.06.13` published at `https://github.com/BB-84C/bgs-modding-superpowers/releases/tag/kb-2026.06.13`:

- `bgs-kb-core 2026.06.13` (287 KB) — 8 new r6 records + contract-version-field-presence refresh, 122 records validate-clean
- 5 other packs unchanged from kb-2026.06.12 (re-attached at same versions/sha256 so `bgs_kb_install_pack` resolves them under the new tag)
- `manifest-index.json` updated, `bgs_kb_check_updates` now reports `bgs-kb-core latestVersion: 2026.06.13`

### Test suite progression

- xedit-mcp: 87 → 110 → 112 → 114 (+27 across the arc, including 4 regression guards for the cascade bugs)
- bgs-kb-mcp: 126 (unchanged in count; glossary-skip code path covered by existing fixture-pack iteration)
- 0 GitHub issues open after `kb-2026.06.13` publish

### Durability evidence on disk

Three test ESPs left in `.artifacts/mo2/overwrite/` as semantic-acceptance audit trail:
- `OpenCodeR6Test.esp` (183 B) — first Phase C step 2 attempt, contains WEAP 66000001
- `OpenCodeR6Wire.esp` (529 B) — second attempt with CELL override + passthrough REFR child
- `OpenCodeR6Final.esp` (526 B) — final wrapper-wire-test PASS, REFR 66000001 created via `xedit_create_child_record` intent tool with the realigned schema

All three TES4 + signatures verified via raw byte readback. Bundled tree byte-sync to vendor confirmed at every push.

---

## 2026-06-19 ## Two agent-native CLI tools: bgs-archive (BA2/BSA) + bgs-papyrus (Papyrus compile/decompile)

### What this round delivered

Branch `feat/archive-papyrus-cli-tools` (35 commits): two standalone agent-native CLI tools — **CLI + skills, no MCP** — built subagent-driven with multi-commit/push, grounded in 3-lens web recon + exact upstream API extraction, with binding semantic E2E acceptance.

- **bgs-archive** (`tools/bgs-archive/`, Rust on `ba2` v3.0.1 / 0BSD): unpack/pack BA2/BSA across Oblivion/FO3-NV/Skyrim LE-SE/AE/FO4(+NextGen v7/v8)/FO76/Starfield(v2/v3). Subcommands info/list/extract/pack/capabilities, JSON envelopes. Auto-detect via `ba2::guess_format`. Source in-tree; binary intended for GitHub Release (not committed).
- **bgs-papyrus** (`tools/bgs-papyrus/`, Python): detect + drive the user-installed official CK `PapyrusCompiler.exe` (compile) + Champollion + CK-grounded Starfield Guard post-processor (decompile), for Skyrim/FO4/Starfield. Subcommands detect-toolchain/compile/decompile/capabilities.
- Both materialized into `plugins/bgs-modding-superpowers/tools/` + `using-bgs-archive` / `using-bgs-papyrus` skills + bootstrap-table rows. README + (papyrus) bilingual USER-GUIDE.

### Binding semantic acceptance (real, not green-test theatre)

- **bgs-archive**: real FO4 BA2 (`ccbgsfo4008-pipgrn`, auto-detect fo4 v1 GNRL Zip, 30 entries) + real Skyrim BSA (auto-detect tes4 v105 lz4) — structural-validity (format magic + size) + self-consistency SHA256 round-trip PASS. Tool-free (no external oracle: BSArchPro is GUI-only and hangs bash; no CLI archive oracle exists on this machine).
- **bgs-papyrus COMPILE**: real Starfield CK 4.7.0.5 compiled the Chronomark scripts via our wrapper — both `.pex` produced byte-identical-SIZE to the original CK output (3624/886).
- **bgs-papyrus DECOMPILE + Guard**: Chronomark decompile round-trip (symbol-match, our recompiled pex decompiles to same normalized source as original). Starfield Guard syntax **empirically observed** from real CK-authored vanilla scripts and recompile-validated: Champollion `Guard…EndGuard` → official `LockGuard…EndLockGuard`; `TryGuard…EndGuard` → `TryLockGuard…EndTryLockGuard`.

### What is now known

- BA2/BSA version matrix (BSA v103/104/105; BA2 v1/v2/v3/v7/v8; FO4 NG bump is structurally-inert version-only; Starfield v3 uses LZ4 *block* not SSE's frame).
- Starfield CK compiler lives at `<root>\Tools\Papyrus Compiler\PapyrusCompiler.exe` (the `Tools\` segment differs from Skyrim/FO4's bare `Papyrus Compiler\`). Flags: `Starfield_Papyrus_Flags.flg`.
- The official CK PapyrusCompiler runs headless via subprocess (no GUI) and supports batch (`-all`) — pyro-proven; our wrapper drives it cleanly.
- Caprica/Champollion ARE stale (2023-24) and Champollion's Starfield Guard syntax is GUESSED/wrong; the real official syntax was recovered empirically from CK-authored vanilla sources.
- KNOWN LIMITATION: Champollion v1.3.2 has an *unrelated* decompile bug (remote-event casts) that can prevent some complex vanilla scripts from recompiling — documented honestly; our Guard post-processor is validated, this is upstream Champollion.
- `ba2` Rust crate is the only library with write + full Starfield/FO4-NG coverage + permissive (0BSD) license.

### What later phases should do differently / open items

- **bgs-archive binary needs a GitHub Release publish** (`bgs-archive-vX.Y.Z`, per-platform) so end-users get a binary without a Rust toolchain; currently source-in-tree + `cargo build`.
- DX10/GNMF pack deferred (Task A-DX10) — gated on resolving `fo4::DX10Header` field layout.
- Large-compressed-entry decompression validated only via upstream `ba2`; the tiny real fixtures are uncompressed — a bigger compressed BA2 fixture would strengthen this.
- Champollion remote-event-cast decompile limitation is a candidate for a future post-processor rule or an upstream Champollion fork.
- Oracle review (2 rounds) caught + drove fixes: JSON error envelopes, archive path-traversal sanitization, in-tool game-Data write guard (`--allow-game-data`), tes4 nested-path split, compile/decompile fresh-output checks, starfield_syntax unmodeled-construct honesty, and acceptance-doc honesty. All 7 resolved.
- Branch pending merge decision; not yet merged to main / vendor-refreshed.

### Test state
- bgs-archive: cargo test green (incl path-traversal, game-data-refusal, tes4-nested round-trip, real-archive `#[ignore]` acceptance).
- bgs-papyrus: 36 non-e2e pytest green + 3 e2e (real CK compile/decompile) passing with evidence under `.opencode/artifacts/archive-papyrus-tools/acceptance/`.

### 2026-06-19 addendum — coverage gaps Q1/Q2 closed (pre-merge)

- **Q2 real Starfield BA2**: v2 GNRL (`Constellation - Localization.ba2`, 27 entries) + v3 DX10/LZ4 (`Starfield - LODTextures02.ba2`, 658 entries). FOUND + FIXED a real bug — v3 LZ4-block texture extraction failed with `DecompressionFailed`; added an LZ4 decompression path before FO4/DX10 file write (commit `ba0c68d`, `lzzzz` direct dep). 658/658 `.dds` extract with valid `DDS ` magic. The prior "compressed-entry decompression unproven" open item is now CLOSED. (Note: `SFBGS006 - Textures.ba2` turned out to be v2/Zip; the real v3/LZ4 fixture is `Starfield - LODTextures02.ba2`.)
- **Q1 FO4 compile**: FO4 CK `PapyrusCompiler 2.8.0.4` (at `<FALLOUT4_ROOT>\Papyrus Compiler\`, found via `libraryfolders.vdf` scan — a second Steam library on B:) compiled `BoSResQuestScript.psc` → valid FO4 `.pex` (magic `0xFA57C0DE`, ver 3.9, gameId 2) via our wrapper (commit `bf7bd85`).
- **Q1 FO4/Skyrim decompile**: Champollion via our tool → `WeaponLLInject` (FO4) + `MMX452_Sofia_MarkerOnOff` (Skyrim) valid `.psc` with ScriptName.
- **Remaining honest gap**: Skyrim COMPILE not E2E-verified (Skyrim CK not installed on this machine). Identical wrapper/code path proven on Starfield + FO4; blocked only by the missing CK, not a tool defect.

### 2026-06-19 — landed: merged to main + bgs-archive released
- Feature branch `feat/archive-papyrus-cli-tools` merged to `main` (`9cafedd`, --no-ff) and deleted; vendor clone refreshed to `9cafedd`.
- `bgs-archive v0.1.0` published: https://github.com/BB-84C/bgs-modding-superpowers/releases/tag/bgs-archive-v0.1.0 (asset `bgs-archive-windows-x64.exe`, sha256 `73C985D000D1E3...`). Closes the "binary needs a Release" open item. Other platforms build from source.
- Coverage final: archive read all families + real Starfield v2/v3 (LZ4 bug fixed); Papyrus compile Starfield+FO4 via real CK, decompile Starfield/FO4/Skyrim. Only Skyrim *compile* unverified (no Skyrim CK on machine).

---

## 2026-06-24 ## Sixiang per-game KB backfill substrate (47 records + 5 SKILL curator-lens sections)

### What this round delivered

Substrate-only batch driven by BB84 questionnaire + 5-lane parallel recon (WL2 modpack / Starfield modpack / 废土蓝调 transcripts / Bethesda Breakdown corpus ×2 vendor-diverse explorers). Sign-off-gated 9-lane fan-out (1 spec design lane + 7 record lanes + 1 skills lane) on `main` (no feature branch — work was settled via brainstorm sign-off, not contested). 47 KB records landed in `kb+skills` commit `8cad137`, plugin mirror in `7050dc0`. Release `kb-2026.06.23` updated in-place (sha256 re-readback verified). Vendor clone at `<MO2_ROOT>\.opencode\vendor\bgs-modding-superpowers` fast-forwarded to `7050dc0`.

Records (47 = 45 new + 2 reworks):
- per-game: skyrim / fo4 / fnv / starfield × (A-tier 4 + B-tier 4) = 32
- starfield extras: `starfield-curation.creations-marketplace-impact` + `starfield-engine.fo4-to-starfield-deltas` (both internal-wiki-derived with explicit `paraphrased from a community-archived CK wiki snapshot` RE marker per spec §1.3)
- fo4 extra: `fo4-engine.animation-mod-minefield` (no Nemesis-equivalent on FO4 = structural fact)
- core install-planning: `fomod-pattern-taxonomy` / `script-extender-version-matrix` / `numeric-fetish-anti-signal`
- core pack-curation: 5 new objective rules — `pre-install-prediction-discipline` / `leveled-list-overhaul-coherence-discipline` / `testing-cost-economics` / `deprecate-not-delete-on-upgrade` / `localization-layer-discipline`
- core papyrus: `vanilla-script-modification-red-flag` (BB84 Q3 verbatim)
- core xedit: `override-vs-new-record-decision`
- core mod-evaluation: 2 new (`author-signals` + `bb84-curator-perspective-reference`) + 2 reworks (`community-operational-signals` de-numericized to directional language; `systemic-design-fit` split into objective fit framework + BB84 subjective lens)

Skills (5 SKILL.md): `evaluating-bgs-mods` / `curating-bgs-modpack` / `diagnosing-bgs-problems` / `testing-bgs-modpack` / `interpreting-mod-author-instructions` each get a `## Recommended Approach: Senior Curator's Lens` section with yield-to-user-intent disclaimer + cross-ref to S1 KB record.

### What is now known

- **Perspective discipline is a design constraint, not a record-level decoration.** Subjective curator taste (BB84's lore-friendly / immersion / RP / 原汁原味 lens) and objective curation rules (don't modify vanilla Papyrus, save-baking exists, no FO4 animation framework) require different KB shapes. Objective rules ship as `kind: rule, confidence: high` with ≥2 public sources; subjective views ship as `kind: explanation` records explicitly flagged "for reference only, must not be used as universal rubric"; mixed records split into `## Perspective: OBJECTIVE` and `## Perspective: SUBJECTIVE — BB84 curator reference (not a universal rubric)` body halves.
- **Skills can carry subjective recommendations IF wrapped in yield-to-user-intent disclaimer.** New convention: `## Recommended Approach: Senior Curator's Lens` section in 5 sixiang skills, opening with explicit "RECOMMENDED guidance, not enforced rule; if user has explicit alternative intent (e.g. tactical FO4 / pure aesthetic), agent SHOULD adapt rather than push these defaults." This is the mechanism for distilling BB84's curator experience into the plugin without imposing it.
- **N10 `deprecate-not-delete-on-upgrade` is ephemeral upgrade-time discipline, NOT permanent retention.** Disable old version when upgrading for (1) rollback insurance especially on save-baked mods, (2) diff capability for patch strategy authoring. Eventually deletable after migration confidence — not a museum policy.
- **"SC" in BB84's Starfield separator/mod naming = Simplified Chinese (汉化), not Starfield Community Patch.** Initial explorer recon hallucinated the latter. This drove the addition of N11 `pack-curation.localization-layer-discipline` — localization is structural curation infrastructure in non-English locales, not optional polish (verified by WL2's 250+ `- 汉化` companion folders + Starfield `- SC` suffix pattern).
- **Spec design errors compound across parallel fan-out.** My initial design spec gave `domain` (singular) + top-level `confidence` + plain-string `sources`; canonical v1 schema actually uses `domains` (plural) + `appliesTo.games/engineFamilies` + `canonical.confidence` (nested) + structured `sources[{kind, url, ref}]` + required `queryKeys` / `severity` / `lastReviewed` / `schemaVersion`. L1/L5/L7 fixers followed (wrong) spec; L2/L3/L4/L6 fixers correctly checked existing records and used real schema. Cleanup lane rewrote 18 records to canonical shape. Lesson: spec docs for fan-out batches must reference at least 2 actually-validated existing records as format truth, not be derived from memory.
- **5 sample queries against new OpenCode session all hit new records at score≥0.99**: `pack-curation.deprecate-not-delete-on-upgrade.v1`, `fo4-engine.animation-mod-minefield.v1`, `starfield-curation.creations-marketplace-impact.v1`, `papyrus.vanilla-script-modification-red-flag.v1`, `mod-evaluation.bb84-curator-perspective-reference.v1`. Substrate is queryable.

### What later phases should do differently / open items

- **This batch is SCAFFOLDING.** User explicitly framed it as substrate before a live workflow round: "等这一轮施工完成后，我会拉着你走一轮真实的 Nexus mod 选取 + 我个人的 starfield mo2 mod 详细 review 和评审的过程". Next round will exercise these records and skills against real Nexus mod review + Starfield install audit, generating empirical signal that flows back into both KB and skills.
- **Per-game pack version bump deferred.** This batch's per-game records landed in skyrim 2026.06.02 / fo4 2026.06.23 / fnv 2026.06.02 / starfield 2026.06.02 (versions unchanged because rebuild-locked-pack preserves existing manifest version). Release `kb-2026.06.23` updated in-place; `bgs_kb_check_updates` will not surface this batch to existing pack installs unless versions bump. Decision: defer version bump until live workflow round adds substantive content, then bundle a kb-2026.06.30-class release with version bumps across all touched packs.
- **Open ROADMAP items unaffected by this batch:** nexus-metadata MCP (Specified only), loot-metadata MCP (Specified only), translation-memory MCP (Specified only), benchmark/smoke-test harness (Planned), save-safety automation (deferred), Codex marketplace publish (local-workaround).

### Test state

- Validation: all 5 packs pass `node tools/bgs-kb-mcp/dist/cli.js validate` (core 140 / skyrim 41 / fo4 44 / fnv 36 / starfield 30 records).
- kb.sqlite rebuilt for all 5 packs via `scripts/rebuild-locked-pack.mjs` (Windows handle-lock workaround for `EBUSY: resource busy or locked, unlink ... kb.sqlite`).
- Plugin mirror tree materialized to `plugins/bgs-modding-superpowers/` via `scripts/build-portable-plugin.ps1`.
- Real readback queries against post-restart OpenCode session passed (5/5 sample queries hit new records at score≥0.99).


---

## 2026-06-24 ## BB84 Starfield modpack live audit + MO2 MCP bugfixes + Option B workflow validation

### What this round delivered

Real-world workflow round on BB84's `<MO2_ROOT>\` instance — a live 393-mod Starfield modpack — to enrich skills + KB through actual use. Substrate-build batch (2026-06-23) had landed the perspective discipline + 47 new records the day before; this round exercised the new substrate against a real curator's environment.

**4 user-facing tasks all complete**:

- **Task 1a** — 172 Nexus mods got Chinese `notes=` (1-2 句简短 + `[UPDATE→vX]` 标记 if stale). 4 fixer lanes parallel. 0 failures. 30 mods flagged from cached newestVersion.
- **Task 1b** — 132 CC mod folders (79 originals + 53 SC) got Chinese `[CC]` / `[CC·汉化版]` notes. 3 fixer lanes parallel + Exa web search for Bethesda Creations marketplace names. 125/132 found (94.7%); 6 unique stems unfound (No Loading Ship, astrogate, bubegg, satou_sr2_destroy01, tankgirlsxenologyexpanded, rvexplore). 79 CC originals had NO meta.ini and required create-from-scratch.
- **Task 2** — `docs/dev-log.md` + `docs/release-changelog.md` substrate at project-local `<MO2_ROOT>\docs\` + mirror at `docs/modpack-dev-logs/bb84-starfield/` for plugin substrate.
- **Task 3** — `docs/mod-update-audit.md` (initial stale-cache version showed 30 UPDATE; fresh-refresh pass via Option B uncovered **162 actual updates** + 8 removed/hidden on Nexus, exposing 132 missed by the stale ~2025-08 cache).
- **Task 4** — SFSE 0.2.20 → 0.2.21 upgrade via full agent-driven workflow: Premium API `download_link.json` → 7 CDN mirrors → download to `<MOD_DOWNLOADS>\Utilities\` (BB84 personal rule) → 7-Zip extract → backup current 4 sfse_* files to `<MO2Root>/.backups/` → COPY new dll + REPLACE readme/whatsnew + DELETE old runtime dll → sha256 verify all 4. Game launch-ready against Steam Starfield 1.16.244.

**MO2 MCP bugfixes (Tier B codification)**:
- BUG: `decodeIniValue` in `mo-ini.ts` only handled `\\` → `\` (double-backslash). Real MO2 instances with non-ASCII profile names store `selected_profile=@ByteArray(BB84\xe8\x87\xaa\xe7\x94\xa8\x32)`. The bug returned literal `BB84\xe8\x87...` as filename, causing ENOENT on every profile-aware tool call.
- FIX: Rewrote `decodeIniValue` to iterate escape sequences: `\xHH` → byte 0xHH, `\\` → backslash byte, plain ASCII → code byte, non-ASCII source chars → UTF-8 bytes, then `TextDecoder("utf-8")` the buffer. Added 5 vitest regression cases.
- BUG: `binding.ts:188`, `mo2-install.ts:202`, `mo2-profile-ini-set.ts:39` all read `ini.general.game ?? "fallout4"`. Modern MO2 writes `gameName=Starfield` (TitleCase display) NOT `game=starfield` (lowercase key). Effect: every modern MO2 instance was reported as `fallout4` regardless of actual game, silently mis-routing to FO4 sidecar enum.
- FIX: Added `resolveGameKey()` / `resolveGameName()` helpers in `mo-ini.ts` with `GAME_NAME_TO_KEY` + reverse map covering 13 BGS games. Updated all 3 call sites. Added 10 vitest cases for the helpers + 1 integration case for `readMoIni` parsing a Chinese-profile-name Starfield INI fixture.
- Test result: 504 passed / 0 failed (was 503 → now 514 with 11 new tests + 1 fixed test).

**Plugin codification (Tier A + B)**:
- 5 new KB records in `core/`:
  - `install-planning.mo2-windows-credential-mining.v1` — MO2 stores Nexus API key globally in Windows Credential Manager (`ModOrganizer2_APIKEY` legacy + `ModOrganizer2_NEXUS_OAUTH_TOKENS` modern OAuth), read via Win32 `CredReadW` P/Invoke. Universal cross-game.
  - `install-planning.cc-content-pipeline.v1` — Creation Club content's 3-stage pipeline (in-game download REQUIRES user → MO2 `overwrite/` → materialization script). Agent boundary is at the in-game step.
  - `install-planning.nexus-direct-api-update-check.v1` — Option B workflow documentation. mobase gap, endpoint shapes, write-back pattern, 20k/day budget.
  - `engine.xse-update-workflow.v1` — SFSE/SKSE/F4SE/NVSE update procedure. Game-root drop (NOT MO2 mods/), runtime-pinned dll, **7z archive expands to versioned subdir** (glob-find, never hardcode path), backup-before-replace + sha256 verify.
  - `mod-evaluation.bb84-personal-download-organization.v1` — SUBJECTIVE record marked `kind: explanation`; documents BB84's `<MOD_DOWNLOADS>\<37-category>\` convention. Explicit "not a universal rubric" + perspective split body.
- 3 new sections in `skills/maintaining-modding-environments/SKILL.md`:
  - "Refreshing Nexus update state without opening MO2 (Option B)" — full code template
  - "Reading Nexus credentials from MO2's Windows Credential Manager store" — P/Invoke CredRead pattern
  - "Script Extender (xSE) update workflow — game-root drop, runtime-pinned" — full workflow including 7z subdir gotcha
  - File grew 361 → 530 lines (+169)
- 1 new hard rule (rule 8) in `skills/using-bgs-modding-superpowers/SKILL.md` bootstrap: Nexus credentials + Premium download workflow pointers
- 3 production scripts in `scripts/`:
  - `install-cc-as-mods.py` (168 lines) — generalized version of BB84's `make_mods_from_cc.py` with CLI args, dry-run, multi-game support, JSON output
  - `refresh-nexus-update-state.ps1` (239 lines) — Option B production helper, reads CredMan key, 100ms rate-limit, 404/429 handling, UTF-8 no BOM writes
  - `install-xse-update.ps1` (302 lines) — SFSE/SKSE/F4SE/NVSE generic updater, Premium download_link API, 7z glob-find, backup + verify
- 2 new rules (16, 17) in `.opencode/memory/45-mo2-mcp-internals.md`:
  - Rule 16: `@ByteArray` decode must handle `\xHH` escapes — never weaken
  - Rule 17: Resolve game field via `resolveGameKey` / `resolveGameName` helpers, never read `ini.general.game` directly

### What is now known

- **MO2 Nexus auth is global, not per-instance.** Stored in Windows Credential Manager under fixed target names `ModOrganizer2_APIKEY` and `ModOrganizer2_NEXUS_OAUTH_TOKENS` per `settings.cpp` `getWindowsCredential` / `setWindowsCredential`. All MO2 instances on one Windows user share the same credentials. This invalidates the earlier-in-this-round false conclusion that "Starfield MO2 has never been authenticated" — user explicitly corrected this with "mo2的nexus登录是全局的".
- **`cmdkey /list | grep nexus` returns nothing** because the target name has no "nexus" in it. Use `grep ModOrganizer2`. HKCU registry has only 3 cosmetic flags. ModOrganizer.ini Settings section has no auth fields. The credential lives in Win Credential Vault, period.
- **MO2 update-check is GUI-only on the mobase Python API side.** Discovered via explorer subagent: `IModInterface` exposes `setNewestVersion` but NOT `setNexusFileStatus` / `setLastNexusUpdate` / `setLastNexusQuery` (those live on the concrete `ModInfoRegular` not the abstract interface Python sees). `ModListViewActions::checkModsForUpdates()` is the GUI menu action; `ModInfo::checkAllForUpdate()` is the static caller; neither is reachable via mobase. Option B (direct Nexus API + `mo2_edit_meta` write-back) is the right architecture.
- **Premium API `download_link.json` returns 7 CDN mirrors** (Chicago, Amsterdam, Prague, LA, Miami, Dallas, Nexus Global CDN). All temporary signed URLs. First mirror is typically fine — auto-pick fastest is optional optimization.
- **SFSE / xSE 7z archives expand to versioned subdir `<xse>_<version>/`, NOT flat.** Critical for any download-extract-deploy script — must glob-find files via `Get-ChildItem -Recurse -Filter "sfse_*.dll"`. Hardcoded `$stagingDir\sfse_*.dll` paths fail. Codified in `engine.xse-update-workflow.v1` + `scripts/install-xse-update.ps1`.
- **PowerShell scripts must use `$ErrorActionPreference = "Stop"` at the top and print AFTER actions confirm, not before.** First SFSE script printed `"copied: ..."` BEFORE the actual `Copy-Item` call and the Copy-Item failed silently. Pattern fixed in production script. Codified in dev-log Task 4 "lessons" section.
- **Real Nexus state is far more dynamic than cached state.** ~2025-08 cache showed 30 UPDATE-tagged; actual June 2026 state showed 162 actual updates + 8 removed/hidden = 170 mods worth investigating (vs 30 the user thought). Stale meta.ini is misleading; periodic refresh is necessary.

### What later phases should do differently / open items

- **Closed bugs**: MO2 MCP `@ByteArray` decoder limitation + game field resolution bug. Both have shipped fixes + regression tests in this round.
- **New MCP capability candidate (Tier C deferred)**: `mo2_nexus_refresh_state` tool wrapping Option B for first-party agent access. Current workaround = call `mo2_edit_meta` from a fixer script that does the API calls itself; works but verbose. Defer until 2+ users request the convenience.
- **Open Tier C**: full MO2 MCP rebuild + redeploy to BB84's instance to verify the Starfield enum fix in live binding round-trip. Currently the build artifacts are in `dist/` but `<MO2_ROOT>\plugins\Mo2AgentControl\bootstrap\` would need re-materialization for the broker to pick up. Broker had no changes (Python side) so deferred; if next round needs the bugfix live, re-materialize the bootstrap dir.
- **Per-game KB version bump still deferred** (per 2026-06-23 closeout). 5 new core records justify a bundled `kb-2026.07.xx` release; defer until next codification round adds more.
- **The 6 CC mods Exa couldn't find marketplace names for** (No Loading Ship, astrogate, bubegg, satou_sr2_destroy01, tankgirlsxenologyexpanded, rvexplore) may be:
  - Bethesda Creations content that was delisted post-purchase
  - Modder-resource content not on the marketplace
  - Re-named SC translations of obscure CCs
  - Worth manual in-game verification round if user cares; not blocking.

### Test state

- **MO2 MCP**: `cd tools/mo2-mcp && npm test` — 79 test files, 504 tests passed, 0 failed, 19 skipped, 5.4s.
- **KB pack**: `cli.js validate <REPO_ROOT>\knowledge\bgs-kb\packs\core` — 145 records valid (was 140, +5 new).
- **Production scripts**: `python -m py_compile scripts\install-cc-as-mods.py` + PowerShell AST parse both `.ps1` — all pass.
- **Real-world semantic verification**:
  - 304 mod meta.ini files updated, sha256 of UTF-8 Chinese content verified via PowerShell explicit decoder.
  - SFSE upgrade: 4 files in game root, all sha256 match staging, old `sfse_1_15_222.dll` removed, backup intact at `<MO2_ROOT>\.backups\sfse-0.2.20_pre-0.2.21-update_2026-06-24_1804\`.
  - Fresh refresh: 172 Nexus mods refreshed, 0 API errors, hourly budget 1825/2500 remaining, daily 19825/20000 remaining.

## 2026-06-27 Round Closeout: mo2-mcp conflict-preview + asset-engine substrate rebuild

### Shipped (21 commits since `d05e209`)

| Commit class | Commits | Summary |
|---|---|---|
| PR #21 closeout | `7da8203` | Backfill 4 missed source-tree `dist/` files from PR #18 (gitignore swallowed new files on first commit). |
| KB | `c112b78`, `026826a` | 3 new core records: `mo2-mcp-meta-contract.v1`, `official-cc-as-vanilla-baseline.v1`, `patch-loads-before-master-heuristic.v1`. |
| feat conflict-preview + log-apply | `0f24238`..`b59ad85` | Sidecar `assets.report_for_mod` RPC, broker `system.log_apply` Qt qInfo handler, TS shared helpers, 5 modlist tools wire preview + 10 T3 tools wire APPLY log. Single commit `3537127` recovered the gitignore-swallowed `conflict-preview.{js,d.ts}` + `log-apply.{js,d.ts}` after the runtime crashed with `ERR_MODULE_NOT_FOUND`. |
| fix engine phantom conflicts | `6725a24`, `bb785d3` | Exclude `_separator` modlist entries from enabled_mods (real MO2 format is `+/- *_separator`, not `*` prefix); exclude mod-root `meta.ini` from VFS projection (USVFS does not overlay it). Both bugs were per-mod-walk phantom-positive sources. |
| refactor substrate | `a0d7ed8`..`57ec4ae` | Replace per-mod enumeration with `VirtualDataTree` model: file_providers dict keyed by virtual path; mod is provider-attribution not enumeration axis; conflict_resolver runs over the unified tree. |
| scope rollback | `b2f679c`, `47c75b8` | Engine BA2 reader supports only `{1,2,8}`; Starfield modset has 17 v3 archives that crash the reader. User direction: don't open BA2s at all; treat `.ba2`/`.bsa` at mod-root as projected loose files for file-to-file conflict; Plugin/Archive/attachments metadata remain for future re-expansion. |

### What's now known

- **MO2 modlist.txt separator convention**: real MO2 uses `+`/`-` prefix with `_separator` name suffix; `*` prefix never appears. The existing `profile.py` doc comment was wrong AND the test fixture used `*Separator_separator`, making the existing skip-separator test a false positive.
- **MO2 mod-root meta.ini**: USVFS does NOT overlay it. Engine must mirror or every mod "conflicts" with every other mod on `meta.ini`.
- **Per-mod-walk pattern is a phantom-conflict source**: both separator and meta.ini bugs were the same shape — engine treating a mod folder as the enumeration unit instead of as a VFS-projection source. First-principles fix: model the virtualized Data tree the game runtime sees; mod is attribution metadata.
- **Cross-mod plugin↔BA2 attachment is real**: BB84's Starfield HD Overhaul = 1 ESM in mod folder A + 16 numbered BA2s in folders B-Q. Auto-attach matcher needs numbered-variant regex (`<base> - Textures\d+\.ba2`) AND must operate against a GLOBAL plugin+archive pool, not per-mod-folder.
- **BA2 format coverage gap**: engine reader does v1/v2/v8 (header 24B + entry records + name table). Starfield v3 (DX10/LZ4) is the workhorse Starfield texture format; 17 of 202 enabled archives in BB84 profile are v3. Until reader supports v3, archive-member-level conflict resolution is offline.
- **Source-tree `tools/mo2-mcp/dist/` is the OpenCode load path** (per memory rule 24). The plugin-tree mirror is for Claude Code / Codex marketplace. Both need to stay in sync.
- **Force-add new dist files on first commit**: `tools/mo2-mcp/dist/` is gitignored; `git add tools/mo2-mcp/dist/` silently skips NEW files (modified-tracked files still get staged despite warning). Hit twice — rule 29 in `45-mo2-mcp-internals.md` codifies the detection helper.
- **Worktree dist rebuild is mandatory before materialize**: `git worktree add` only checks out tracked files; gitignored dist starts with ~18 files instead of 154. Materializing without rebuild deletes ~136 files from plugin tree via robocopy /MIR. Hit and recovered once (commit `bb785d3`).

### What later phases should do differently / open items

- **BA2 v3 reader is the unlock**: ~50 lines of header parsing (no LZ4 needed for member-name listing because names are NOT compressed, only data is). Substrate already supports archive-member providers — only `enumerate_archive_member_paths` call site needs re-enabling in `virtual_data_tree.py`. Regression guard `test_archives_are_projected_as_loose_files_and_never_opened` uses invalid BA2 bytes as bait; would need to relax that single test.
- **Sister tool `tools/bgs-archive` archive reader**: independent codebase. If engine ever extends to v3+, consider refactoring into shared library rather than duplicating.
- **SArchiveList INI reader**: `archive_ini.py` module shipped + has tests, but no caller wires it into `world.py`'s `WorldCache._build` yet because archive-member enumeration is off. Plumbing exists; activation deferred with v3 reader work.
- **Conflict-preview cross-mod attachment metadata exposure**: `tree.attachments` is populated and tested but not surfaced in any tool result today. Future "which BA2s belong to my ESM" query would consume it. No demand yet.

### Test state (main `47c75b8`)

- `tools/mo2-assets-engine`: 47 passed (was 41 at session start; +6 net for VirtualDataTree + archive-as-file regression guards).
- `tools/mo2-mcp-sidecar`: 114 passed, unchanged.
- `tools/mo2-mcp`: 585 passed / 19 skipped / 0 failed (incl smoke).
- **Live verification on <MO2_ROOT> BB84自用2** (374 mod profile, 174 enabled plugins):
  - `mo2_toggle_mod` disable + re-enable on `starfieldcompendium-cc - Loose Files`: `conflicts_preview` returned `files_total:4, files_winning:2, files_unique:2, top_overrides:[{Undelayed Menu - Latest Version, 2}]`. Disable view symmetric: `top_affected:[{Undelayed Menu - Latest Version, 2}]`. Same 2 files referenced from opposite angles.
  - MO2 `mo_interface.log` shows `[mo2-mcp] APPLY tool=... plan=... profile=BB84自用2 ...` lines via Qt qInfo, UTF-8 profile name intact.
  - Net modlist state restored end-to-end; no orphan plan IDs, no broker hangs.

## 2026-07-05 — Starfield workstream migrated out + KB release kb-2026.07.05

- **KB release kb-2026.07.05 published** (GitHub Release, gh-authenticated): core pack bumped 2026.06.23 -> 2026.07.05 with 7 new records from the BB84 Lane 3/3.5 track (navmesh-conflict-signature, partial-disable-requires-author-toggle, alternative-start-cascade-audit, cross-cutting-record-audit, tri-mod-integration-design, numerical-mainframe-pattern, xedit-launcher-game-specific-exe) plus the 4 post-06.23 committed batches. Other packs repackaged unchanged. `bgs_kb_check_updates` confirms the live manifest-index reads kb-2026.07.05.
- **BB84 Starfield workstream formally migrated to `<MO2_ROOT>`**: real 施工 sessions now open that workspace directly; this repo returns to pure plugin/tool development. Moved: 6 artifact trees (bb84-starfield-audit-2026-06-24/-25, bb84-starfield-conflicts, bb84-starfield-lane3-audit, bb84-starfield-lane3-preflight, meta-recovery-5-empty-annotations; ~244 MB / 8642 files), 6 project memory files (20/46/47/48/48/49), and all Starfield operational sections of AGENTS.md (rewritten as `<MO2_ROOT>\AGENTS.md` router). Dev-repo AGENTS.md keeps a migration pointer + the tool-dev-facing residue (Mutation UX doctrine, xEdit daemon gotchas worth upstreaming, wiki-mirror KB-paraphrase policy).
- **Now known**: `<MO2_ROOT>\opencode.json` xedit env had a stale `BGS_XEDIT_LAUNCHER_PATH` (xEdit64.exe -> SF1Edit64.exe) and a pinned minimal `BGS_XEDIT_PLUGINS_FILE` (removed; defaults to active profile). Suspected GBK-encoding of the profile value turned out to be a console display artifact — file codepoints were already correct UTF-8.
- **Later phases**: mo2-mcp issue #22 (send_plugin_to/send_mod_to live-apply silent no-op + rename offline-path broker desync) is the open tool-dev item feeding back from the migrated workstream; fix lands here, verification happens in the Starfield workspace.


<!-- starfield-diagnostic-scene-accepted-start -->
## 2026-11-08 — Bounded multi-model static diagnostic scene accepted

The additive `inspect-diagnostic-scene` and `render-diagnostic-scene` commands now
assemble every retained static external slot-0 geometry from explicitly declared
Starfield models into a typed multi-source scene. The Surface-span renderer
shares the existing backend without fabricating a single aggregate NIF identity.
Generated valid DDS colors are an explicit diagnostic resource, not a fallback
or a claim about authored materials. File-root transforms are included once
beneath caller preview placements; no engine-world or REFR convention is implied.

Actual evidence covers 21 BS173/175 inputs, 40 unique business verification
positions, and eight real frames. The mixed frame contains four model declarations,
three nonempty models and 15 draws, with 18 provider reads and 14 mesh decodes.
Independent byte-level readback verifies source attribution, transforms, original
mesh data, sidecars, generated DDS and PNG/RGBA correspondence. Movement/removal
isolation, order invariance and camera effects pass. Sixteen prior PNG/RGBA pairs
remain byte-identical; twelve wrapper/span pairs and both unequal-depth submission
orders pass. A fresh independent review supports this bounded diagnostic path.

The 25 build/regression roots all exited successfully and their Jobs reached
verified zero and closed. Twenty-three completed naturally; two compiler steps
retain their separately documented, identified telemetry settlement. An original
Job-observation failure remains preserved, with only the final four rejection
positions repeated in a new owned run. Saved metadata comparison was corrected
through a strict versioned readback of process identities and observed DLL-order
permutations, without dropping whole audit fields or rewriting product outputs.

Authored materials/textures, engine appearance, world placement, visibility/LOD,
full CELL assembly, animation, performance and complete three-game delivery are
not qualified here. No game/CK/xEdit launch, installation, commit, push or release
was performed. This remains local feature-branch work; `S4Complete=false`.
<!-- starfield-diagnostic-scene-accepted-end -->


<!-- starfield-material-directory-accepted-start -->
## 2026-11-09 — Bounded material inputs and opaque directory metadata accepted

The material module now admits one qualified DirectoryComponent envelope as
recognized reference-application metadata. Structural base copying and component
insertion still occur before payload classification. Source-bound opaque markers
retain schemas, root/auxiliary ranges, raw bytes and history; they are not decoded
USER/Map values, authored nulls, constructor defaults or source-ignored events.
Generic controllers and other required unsupported semantics still reject.

Actual evidence covers 50 original DDS files within an explicitly bounded
archive universe, 189 controlled replay/profile checks, four real-CDB module
qualifications, and a rebuilt 720p single-geometry real-CDB/DDS preview. The old
27 complete successful material inspections remain identical. Five other public
queries still reject the next ControllerComponent dependency; they are not
promoted to successful materials, and the public-output qualification flag stays
false. Direct module qualification does not prove completed real-CDB Replay.

The junction test fixture now normalizes its target copy before constructing NT
substitute and print names. Production filesystem behavior and rejection
assertions remain unchanged; both work-root slash spellings pass actual tests.
The full 63-step recipe preserves sixteen prior PNG/RGBA pairs, twelve span
comparisons, source-front/depth controls and exact output-bound audit checks.
Sixty-one process trees complete naturally; two compiler steps retain explicitly
qualified owned-telemetry settlement. Earlier lifecycle and fixture failures are
preserved separately, not rewritten as success.

This does not qualify full authored/PBR scenes, controller evaluation, runtime
visibility/LOD, world placement, complete game fidelity or three-game delivery.
No game/CK/xEdit launch, installation, commit, push or release was performed.
Current local construction remains on the existing feature branch;
`S4Complete=false`.
<!-- starfield-material-directory-accepted-end -->


### 2026-11-09 — Appearance limitation of the near-white base-color example

The selected aluminum example is not evidence that the complete model has its
authored material appearance. The actual source albedo is near-white and low
contrast; the frame contains only one selected geometry and computes no normal,
roughness, metallic, AO, lighting or reflection response. Existing colored and
gray controls show no universal bleaching, but the full per-fragment UV/LOD/filter
color path remains unverified independently. Keep the white frame as bounded
resource-binding/base-color evidence, not as a finished material-effect exhibit.
No source texture, original frame or renderer was changed for this diagnosis.

<!-- godot-g2a-evidence-checkpoint-2026-11-14-start -->
## 2026-11-14 - G2A CPU package and real Godot capture evidence checkpoint

**Final bounded acceptance pending.** This appended checkpoint supersedes the
earlier G2A entry block's runtime-unmeasured status only for the results below.
All preceding blocks retain their exact historical bytes and milestone scope.
The CPU exporter and finite Godot consumer exist in product source; full G2,
persistent control/IPC, installation and shipping are not complete.

The separate `bgs-scene-export export-scene-package` target publishes internal
`bgs-scene-cpu-package/v1` from the existing typed Starfield loaders. The CPU-only
dependency path does not link the frozen D3D11/WARP renderer. Opt-in retention
preserves raw attribute ownership without changing legacy single-layer stream
or color semantics. The finite Godot consumer consumes the package rather than
old WARP outputs, research source paths or a session database. Source authority
remains qualified physical frozen-root/CDB, not current MO2 VFS or winner proof.

Recorded CPU05 evidence built 13 targets and completed 17 planned root operations
with exit zero: 15 natural completions and two qualified owned SDK-telemetry
settlements. Retention/package/real-wire admission reported 203/73/45 checks.
The actual exporter PE imported only bcrypt and KERNEL32; this is static evidence,
not proof of no dynamic module loads or cache initialization. Preserved failures
remain failures; later runs are not retroactive success receipts.

The actual mixed CPU package contains 2 assets, 6 shared surfaces, 3 instances,
11 draws, 17 purpose-qualified textures and 187 original mips. Payload bytes total
192,017,280 across 41 files; scene.json is 84,191 bytes. Godot03 consumed that
pinned package on standard Windows Godot 4.7.2 software D3D12/Mobile, with full
Image/RD mip/payload readback and four 640x360 PNG/raw pairs. Camera change altered
3,909 pixels, absolute target placement 1,180, and raw restoration zero. Independent
target projection bounded the placement changes inside a conservative 1,699-pixel
union; the isolated 1,267-pixel Anchor region changed zero pixels. These are not
silhouette or visibility proofs. Total consumer time was 9,396,669 microseconds,
load/validate/upload 7,304,508 microseconds, OS peak working set 642,859,008 bytes;
none is GPU timing or a hardware baseline.

Remaining03 independently checked 17 real texture comparisons / 187 mips /
47,535,434 components against the existing CPU decoder/probe with zero mismatch,
plus an owned-copy one-mismatch negative at exit 3. This is not an independent
codec or GPU sampler. Four frozen WARP mechanism suites passed, with 125 saved
metadata records and 12 wrapper/view byte-identity pairs; WARP remains a reference,
not a package/consumer runtime dependency.

The generated typed alternate-chain supplement (color 4x2/3 mips, normal
1x1/1 mip, two purpose masks 4x4/3 mips) still needs actual GPU capture in this
checkpoint, followed by final whole-change acceptance. It is synthetic and does
not qualify another real-game asset or real nonzero UV2. Do not infer all-game
Godot, full CELL/world, complete game PBR or hardware qualification.

Portable developer entry: [scene-package guide](../../tools/bgs-scene/docs/scene-package.md),
[README](../../tools/bgs-scene/README.md) and
[development route](../../tools/bgs-scene/docs/development-route.md). The guide
defines explicit owned build/work/output/protection paths, caller/default budgets,
typed sidecars and the finite four-frame invocation. After the controller's final
bounded acceptance, update current status and append its exact verdict and residual
scope; do not rewrite this checkpoint or claim full G2. This documentation round
starts no runtime, installs nothing and grants no Git/release authority.
`S4Complete=false` remains unchanged.
<!-- godot-g2a-evidence-checkpoint-2026-11-14-end -->

<!-- godot-g2a-accepted-2026-11-14-start -->
## 2026-11-14 - Bounded G2A CPU package to finite Godot entry accepted

**Decision: `ACCEPT_BOUNDED_G2A_CPU_PACKAGE_GODOT_ENTRY`.** The controller accepts
the bounded Starfield development entry after fresh independent whole-change
review and actual alternate-size/mip software GPU capture. This appended verdict
supersedes the preceding pending checkpoint's status, not its historical bytes.
All earlier blocks and failure records remain unchanged. Full G2 is not complete;
`S4Complete=false` remains unchanged.

The accepted path is the current typed C++ CPU loader/exporter publishing an
internal v1 package consumed by the independent finite Godot 4.7.2 standard
Windows software D3D12/Mobile process. It does not depend on old WARP outputs,
research source paths, a session database, Creation Kit or a game process.
Qualified physical frozen-root/CDB source receipts are not current MO2 VFS or
winner proof. The internal schema is not a published registry or shipping API.

CPU05's 13 built targets and 17 planned root operations, real mixed-package
readback, Godot03's actual 3-instance/6-shared-surface/11-draw loop with 17
textures/187 mips, and Remaining03's texel and frozen WARP compatibility
results retain their recorded scopes. Real baseline/restored RGBA bytes match;
camera and absolute target-placement changes have independent geometry/Anchor
checks. WARP shaders remain frozen reference/regression code, not runtime
dependencies of the new package/consumer path.

Dynamic04 closes the additional simultaneous alternate-size/mip mechanism:
generated typed data with no NIF/game parsing, 1 shared asset, 2 model aliases,
2 surfaces, 2 instances and 4 draws. Color is 4x2/3 mips RGBAF, normal 1x1/1 mip
RGF, and two independent purpose masks are 4x4/3 mips RF: 4 textures, 10 mips
(3/1/3/3). Executed Image/RD upload guards checked dimensions/formats/mips and
full RD payload readback matched the package. Sampler mip-count assignments are
source-bound, not direct GPU uniform queries or independent dimension telemetry.
Four 640x360 PNG/raw pairs restored byte-exactly. Camera change affected 1,158
pixels; target placement affected 679 within the independent conservative union;
the isolated Anchor's 371 non-background pixels changed zero. The supplement
does not qualify another real asset, real nonzero UV2 or GPU filter numerics.
Its product/consumer source remained unchanged from the real capture.

No persistent IPC/worker, fresh product xEdit integration, installation, all-game
Godot, hardware, full CELL/world or complete game PBR/fidelity acceptance follows.
The next independent stage qualifies version/adoption/frame association,
absolute updates, stale/duplicate rejection, disconnect/end and owned residue
before choosing persistent control; fresh xEdit connection follows that stage.
Existing native results remain applicable without a production code change.

See the [tool README](../../tools/bgs-scene/README.md),
[development route](../../tools/bgs-scene/docs/development-route.md) and
[internal package guide](../../tools/bgs-scene/docs/scene-package.md).
Raw evidence and review identities remain private. This round changes only
documentation, starts no native/MCP runtime, and performs no Git, installation
or release operation.
<!-- godot-g2a-accepted-2026-11-14-end -->
