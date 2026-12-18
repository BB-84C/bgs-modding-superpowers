# Godot CPU-package consumer source tests

## 当前操作范围与硬件资格记录（2026-11-14）

当前已实现可配置有限捕获与开发态持久文件控制，不是安装后的普通启动器或 MCP。产品配置
默认 hardware、2560x1440、MSAA4；1920x1080也是有效原生尺寸。显式
software-regression 默认640x360、MSAA0，不自动从硬件回落。旧G2A软件接受保留；
本轮硬件原生捕获质量已于2026-11-15获有界接受；独立整审、正式画廊核验与任务范围
现场收尾已完成。有限入口见[当前产品操作说明](../../docs/scene-package.md#当前硬件捕获操作2026-11-14)，
worker 的启动/调用/预算与证据范围见[会话指南](../../docs/godot-session.md)。主控已作出
`ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL`，只接受当前同进程开发态控制及集成核验；
本地正式记录由[所属路线图](../../../../docs/internal/roadmap.md)关联，不等于全 G2 或发布接受。

下文按所选依赖闭包说明当前名单，不将 Python caller/stager 测试混算为引擎源。
有限产品闭包当前七份、worker 九份；全 suite 选择实际观察到十产品＋七 GDScript
共十七份，不是固定数量合同。配置/JSON/headless、路径、真实硬件捕获属于不同证明面，
不得用一类通过代替另一类；本次文档更新没有执行这些测试。

These are parent-run synthetic memory/strict JSON tests, not an exporter,
graphics test, installation, or acceptance receipt. No native test was run by
the implementation worker. The fixture builds its own bytes/hashes in memory;
it does not turn a documentation example into a native package.

## Qualified managed-local Windows path checks

Godot **4.7.2-stable**, commit
`ed1daf0bf001b61586d9930840f2f1394092c079`, implements Windows `is_link()` as
`GetFileAttributesW(...) & FILE_ATTRIBUTE_REPARSE_POINT`, with no tag filter:

- [Windows implementation, lines 470–479](https://github.com/godotengine/godot/blob/ed1daf0bf001b61586d9930840f2f1394092c079/drivers/windows/dir_access_windows.cpp#L470-L479)
- [4.7.2 DirAccess documentation](https://github.com/godotengine/godot/blob/4.7.2-stable/doc/classes/DirAccess.xml#L275-L282)

The former blanket qualification rejection is removed, not replaced by a
bypass switch. Checks start at the filesystem anchor, then inspect each raw
component before descending: `is_link`, distinguishable existing file/directory
state, directory-open result, and expected leaf type. Missing/inaccessible or
type-uncertain components fail. The input entry/sidecars are then opened once,
length checked before allocation, read once, and hashed as the bytes consumed.
Output parents and newly claimed output directories/files are checked as well.

`INVALID_FILE_ATTRIBUTES` also makes `is_link()` return false, so **not-is_link
alone is never sufficient**. These are local managed, caller-owned immutable
directory checks. They are not atomic no-follow/handle-relative opens and do
not eliminate query/open races or authenticate OS ownership. UNC package/work
root IO remains unsupported, although ordinary UNC source identities can be
retained as metadata. The in-memory fixture seam is not a production CLI bypass.

## Stage tests into a new owned work directory

Do not run the engine with this source checkout as `--path`: engine caches must
remain in a parent-owned test directory. With an existing owned root outside
the product source and outside system temp, the parent may run:

```text
python -B tests/godot/prepare_tests.py --owned-root <ABS_OWNED_ROOT> --case-name <NEW_CASE>
```

helper 根据 suite 根读取实际依赖闭包，记录源码/副本 hashes、字面和显式资源依赖，
写出 `test-plan.json`。默认 suites 是 `legacy/admission/capture_config/filesystem`，
不包含 worker/control 的全部测试。要准备当前完整选择，在新 owned case 中使用：

```text
python -B tests/godot/prepare_tests.py --owned-root <ABS_OWNED_ROOT> --case-name <NEW_CASE>
  --filesystem-fixtures --suite legacy --suite worker_source --suite admission
  --suite capture_config --suite filesystem --suite control --suite session_admission
  --suite runtime_contract
```

这是参数模板，续行合为同一次 argv；filesystem fixture 的 reparse 前提见下节。
当前完整选择的十七份源如下，数量不是以后拒绝合法闭包的硬编码规则：

```text
godot/project.godot
godot/scene_import.gd
godot/scene_package_validation.gd
godot/scene_json_admission.gd
godot/bgs_preview.gdshader
godot/scene_capture_config.gd
godot/scene_runtime.gd
godot/scene_control.gd
godot/scene_worker.gd
godot/scene_session_io.gd
tests/godot/package_fixture.gd
tests/godot/test_admission.gd
tests/godot/test_filesystem.gd
tests/godot/test_capture_config.gd
tests/godot/test_control.gd
tests/godot/test_session_admission.gd
tests/godot/test_runtime_contract.gd
```

Python `test_prepare_tests.py` 和 `test_session_client.py` 不在引擎源名单中。
stager 的 allowlist 不是必须整表复制的 roster：`selected_suites` 决定根，字面资源引用、
`declared_dependencies` 和明确批准的动态表达式决定闭包。未声明的计算式 load 不猜测。
逐文件查 `source_pins` 的 source/副本 path/bytes/sha256、依赖边 pins 与 `consumer_source_pins`；其中 `legacy`
当前七产品文件，`worker_source` 当前九产品文件，不包括不需要的另一个 SceneTree 入口。
缺文件、未入 allowlist 的引用或 pin 漂移在创建 case 前拒绝。默认闭包可随源依赖变化，
不把旧六/四/十数量当成验证条件。

The helper never launches
Godot, copies an executable/assets, or deletes another directory. Existing
cases and source/reparse overlaps are refused. The parent supplies the selected
official executable, native process ownership, deadlines, file-redirected logs
and the child environment from that plan.

For **these memory tests only**, the emitted engine argv uses `--headless`:

```text
<GODOT> --headless --path <CASE/godot> --script res://tests/godot/test_admission.gd
<GODOT> --headless --path <CASE/godot> --script res://tests/godot/test_capture_config.gd
```

Dummy rendering is appropriate here because no ImageTexture, RenderingDevice,
3D drawing or native export is accepted by these tests. An exit-zero test result
must not be described as a working renderer. The parent records stdout/stderr,
exit identity and case pins. The scripts themselves do not create game/package
files or temporary directories.

## Finite owned-filesystem tests (parent execution only)

The memory suite now expects ordinary existing DOS directories/files to pass
and missing/type-mismatched components to fail; it no longer expects a blanket
Windows rejection. For actual path/reparse/readback cases, prepare a fresh
owned case with:

```text
python -B tests/godot/prepare_tests.py --owned-root <ABS_OWNED_ROOT>
 --case-name <NEW_CASE> --filesystem-fixtures
 [--reparse-directory <EXISTING_OWNED_REPARSE_DIRECTORY>]
```

With no existing fixture supplied, the parent-only helper uses Python's built-in
`os.symlink(..., target_is_directory=True)` inside the new case. A permission or
creation failure is a setup failure, not a skipped negative PASS. Alternatively
the parent can supply its existing junction/reparse directory below the declared
owned root; the helper uses `lstat`, does not resolve/follow or modify that leaf,
and records the actual reparse tag. No DLL, PowerShell, subprocess, or service
helper is introduced. The implementation worker does not execute this setup.

The returned `test-plan.json.filesystem_test.argv_after_selected_executable` is:

```text
<GODOT> --headless --path <CASE/godot>
 --script res://tests/godot/test_filesystem.gd
 -- --fixture <ABS_FIXTURE_JSON> --fixture-bytes <ACTUAL_BYTES>
 --fixture-sha256 <ACTUAL_SHA256>
```

This finite headless entry creates nothing. It checks its pinned fixture,
ordinary existing file/directory, missing leaf, wrong expected type, intermediate
file, existing reparse leaf and reparse ancestor, raw dot rejection, and the
production once-read payload/hash helper. The reparse negative must return
`path_reparse`: a missing fixture cannot count as a reparse PASS. A test covers
the actual parent-reported tag, not an unexecuted all-tag runtime matrix.
It does not accept a native exporter, render a scene, or establish no-follow
race immunity. Parent process isolation, deadlines, logs and case ownership
remain required.

## Finite capture CLI for a real native package

With a real exporter receipt, stage the current seven-file finite product closure into another parent-owned
project directory. The native parent, not this script, selects a fresh valid
profile-qualified DXGI ordinal, creates a private non-input desktop/Job and hides the
initial window. It must not switch the input desktop or seize focus.

```text
<GODOT_GUI> --path <STAGED_GODOT_PROJECT>
 --rendering-driver d3d12 --rendering-method mobile --gpu-index <FRESH_QUALIFIED_ORDINAL>
 --xr-mode off --disable-render-loop --script res://scene_import.gd
 --log-file <OWNED_LOG>
 -- --scene <ABS_FINAL_PACKAGE/scene.json> --scene-bytes <ACTUAL_BYTES>
 --scene-sha256 <ACTUAL_SHA256> --work-root <ABS_OWNED_CAPTURE_ROOT>
 --out <ABS_NEW_CHILD_DIRECTORY> --expected-device-name <EXACT_ACTUAL_NAME>
 --target-instance <PACKAGE_INSTANCE_ID>
 --placement <16_COMMA_SEPARATED_ABSOLUTE_SOURCE_F32_VALUES>
 --eye <X,Y,Z> --look-at <X,Y,Z> --up <X,Y,Z> --span <F32>
 --changed-eye <X,Y,Z> --device-kind hardware --width 2560 --height 1440
 --msaa-samples 4 --aa-compare true
 [--capture-config <PINNED_JSON> --capture-config-bytes <N> --capture-config-sha256 <H>]
 [--local-limit <BUDGET_NAME=JSON_INTEGER> ...]
```

Custom arguments are strict unique flag/value pairs (except distinct repeated
`--local-limit`). 此处仅指有限 `scene_import.gd` 入口，没有 stdin 或文件命令循环。
新增文件控制使用独立 `scene_worker.gd`，不要将其参数混入本有限 argv。
The four phases are baseline, camera-only change, one-instance absolute
placement with the changed camera, then original camera/placements restored.
Changed placements are recomputed from immutable surface source matrices with
the specified f32 multiply; updates do not accumulate deltas. IDs are dictionary
keys; generated ordinal names, not caller IDs, become scene nodes.

若父控还要隔离 `USERPROFILE`，必须在引擎进程创建前准备
`<OWNED_USERPROFILE>/AppData/Local` 与 `AppData/LocalLow`，并在待用环境中检查
flags=0 的 LocalAppData KnownFolder 成功、非空且路径符合预期。只建空profile
或设置环境变量不够。NVIDIA缓存初始化可能在查询失败后落到空缓存根并遍历
当前盘，不能把这种启动失败当成硬件不支持。旧不安全启动入口继续阻挡；本轮
受管实例的成功不授权全局驱动修改或其它实例解禁。LocalLow实际返回位置另记，
不能因环境重定向声称完整文件系统隔离。

The parent redirects APPDATA/LOCALAPPDATA/TEMP/TMP into owned case directories
before engine startup. `bgs-scene-godot` is the custom user-directory basename.
This does not isolate driver/OS caches. Source and package roots are read-only;
the consumer does not read original source NIF/CDB/DDS physical paths. A package
entry pin is not an authenticity signature or a current VFS-winner claim.

Actual profile-selected D3D12/mobile/type/name and disabled render loop are checked before
manual draw. Engine/device/boot initialization may precede script execution.
Raw argv/XR/adapter identity/desktop/Job proof remains native-parent authority,
not Godot's filtered command-line array. There is no hardware/format/f32 fallback.

Every declared payload, mip, inactive owner and texel is validated before
manual draw. Each sampler has its own mip range. Only mip0 or complete original
chains are supported; partial tails fail as `unsupported_mip_chain`. A failed
format/upload/shader/normal diagnostic does not produce a success receipt.
Image data is compared with the once-read payload, and RD layer-zero/all-mip
readback is required to match those bytes. Unsupported readback is a named
failure, not a reason to silently skip data verification or change formats.

Output PNG and raw RGBA8 are viewport captures, **not linear HDR**. Final
`capture.json` binds entry/dataset/revision, source/consumer/shader identities,
resource/draw IDs, camera/matrices, actual device, budgets and file hashes.
Raw restoration must equal baseline; camera/placement stages must visibly
change raw bytes. Partial images may remain on failure, but no success capture
manifest is published; `failed.json`/native logs describe failure. Do not reuse
or overwrite an output directory. Static allocator/estimates are not RSS;
process-private bytes is null until the native parent records it independently.

## Capture configuration and explicit software regression

The capture settings schema is `bgs-scene-capture-settings/v1`. The config pin
flags are all present or all absent. CLI fields override pinned file fields,
then profile/default fields; explicitly invalid lower-priority values are still
errors, not ignored defaults. Capture pixel/output/estimated-memory budgets are
separate from the immutable package budgets. The consumer reports effective
values and each field's origin.

当前硬件默认是2560x1440/MSAA4，AA比较默认false。1920x1080有效；本轮1080p
案例显式采用MSAA0，不代表默认值变为0。CLI > pinned JSON 文件 > profile/default
逐字段生效，各层非法值先拒绝，不能由覆盖掩盖；当前CLI的profile输入为空。
原生viewport scale=1、FXAA关闭、TAA=false、HDR2D=false。旧720p业务尺寸限制
已移除，捕获像素/输出/估算预算独立于场景包预算，先配置预检、再设备准入，
均早于资源上传和输出认领；设备初始化可以早于脚本执行。

`--aa-compare true` 仅在MSAA4下使用。常规四阶段比较固定为帧1→2相机、帧2→3
同相机目标placement、帧4→1恢复。额外4/off/4共用基线相机、节点和资源成员，
复用基线颜色，合计九对独立PNG/raw、十二次手动draw。不开比较为四对、八次draw，
不是无限制benchmark。软件回归必须显式传
`--device-kind software-regression --width 640 --height 360 --msaa-samples 0 --aa-compare false`，
并选择其资格化软件适配器，不允许隐式fallback。

Parent capability evidence uses the selected adapter and three source-qualified
typed formats only. Probe adapter LUID and quality levels are observed parent
facts. Child LUID and adopted attachment sample count are not directly read by
this standard consumer; the parent labels source/capability adoption as derived.
Viewport getters or resolved single-sample textures alone do not establish
native multisample attachment count.

现有读回覆盖真实Mixed包17纹理/187mip。1080p实际四对图/八draw，PNG解码/raw
一致，目标变化10,202像素且保守投影并集外0，Anchor非背景9,603像素变化0，恢复0。
1440p实际九对图/十二draw，目标变化18,965像素且并集外0，Anchor非背景17,358
像素变化0；八个预锁ROI中间覆盖221/0/221，颜色和诊断的4→off→4恢复均0。
有效MSAA4由固定SOURCE与所选适配器三格式实测能力、viewport字段观察联合推导，
不是attachment测量。内部反例测试与CPU ticket模型拒绝不充作真实硬件故障注入。

高分辨率判读使用1080p/1440p原图及1:1裁切，不放大小图冒充原生细节。正式画廊的原尺寸、
fit双轴、48个1:1裁切及62张展示引用均已在隔离浏览器通过尺寸/哈希/加载检查。历史目录
事项已由owner关闭，不再调查、恢复、清理或列为待裁；旧封存记录不改写。私有桌面、Job
和目录重定向不证明无窗口或完整文件系统隔离。
本轮没有全游戏/PBR/性能、其它游戏、完整CELL/world或安装接受，`S4Complete=false`。

To **execute** one or more staged headless tests (not a rendering test), pass
an existing owned root and a fresh case name. The runner checks both output
streams for script, shader and parse errors even when Godot prints `PASS` and
exits zero. It also requires the individual suite's success receipt. The
separate `prepare_tests.py` command remains staging-only.

```text
python -B tests/godot/run_headless.py --godot <ABS_GODOT_EXECUTABLE> --owned-root <ABS_OWNED_SCRATCH> --case-name smoke01 --suite emissive --suite alpha_reference
```

For the Python staging tests, provide an existing owned scratch directory
outside shared/system temporary roots:

```text
python -B tests/godot/test_prepare_tests.py --scratch-root <ABS_OWNED_SCRATCH>
```

These tests create and remove their own `TemporaryDirectory` children and use
synthetic source text. They never run an engine, build a native tool, or create
a real reparse fixture. The parent must separately execute the staged GDScript
tests and qualified native paths before claiming rendering or hardware support.

## 持久会话的测试与证据读法

完整选择提供八条受管 CPU 路由：有限入口与 worker 的两条 parse-only，以及
`test_admission.gd`、`test_capture_config.gd`、`test_filesystem.gd`、`test_control.gd`、
`test_session_admission.gd`、`test_runtime_contract.gd`。parse 不是执行渲染。
session-admission 的启动 `{}` 场景 fixture 是有意构造的 IO 输入，不是可渲染 BGS 包；
runtime-contract API 测试也不创建实际 GPU 场景。`test-plan.json` 中的测试 argv 和
fixture pins 由父控逐项使用，不能把未执行的 plan 算成通过。

最终拒绝修补后的八路实际结果均通过：两次 parse、68/703/15/1492/223 项检查及
runtime-contract API 检查；该次失败列表为空，不将其它历史尝试改签通过。
Python caller 测试另覆盖真实 owned 文件的原 bytes 绑定、
同序列重试/冲突、null-pin IO 拒绝、小响应上限与单次 CLI，不混成 GPU 验收。
本次文档编辑没有运行这些命令或新增测试结果。真实小响应预算反例已修：50,361字节
ASCII 请求得到505字节拒绝，60,371字节escaping/Unicode请求得到515字节拒绝，
后续get分别778/779字节且修订不变。模型的 path/message 各在 JSON 编码后超过256字节
才摘要，保留原请求hash、可恢复ID、sequence/revision和状态，不截断响应JSON。

渲染由此前另一层真实硬件会话证明：十八请求、四对 1440p/MSAA4 PNG/raw，包含六个可恢复
拒绝和同状态 apply，另有有限入口四阶段回归及原父控正常退出读回。拒绝 result 为
`{}`，没有每个拒绝时的 RID 观察；只有成功序列 10/17 的资源成员夹定。diagnostic
计数/hash 是 worker 回报，不是已发布 raw 的独立像素复核。child LUID/attachment
samples 未观察，跨 persistent/finite 的基线像素相等未资格化。完整操作与各项证据
边界集中于[会话指南](../../docs/godot-session.md)，同进程开发态控制已获主控有界接受。
硬件案例后仅控制模型拒绝路径及对应测试改变，十份产品引擎源中九份未变，成功采用/
数学/renderer/AA不变；最终CPU资格化新拒绝，不声称补丁后另跑GPU或穷尽硬件失败矩阵。
有限入口仍保留原有限基线及恢复。四PNG/十八请求的人读页面已在1280×720与390×720
两个空隔离上下文实际核验通过，本次没有重复浏览器验证。新鲜产品xEdit接入、其它游戏、
完整世界和已安装launcher/MCP仍属后续工作。
