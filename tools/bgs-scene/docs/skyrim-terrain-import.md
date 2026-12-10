# Skyrim BTR 地面：Godot 开发态网格导入

此模块直接消费 `bgs-scene-terrain inspect-land` 的完整 UTF-8 JSON stdout。它不读 BTR、ESM、DDS、旧研究几何 JSON，也不启动原生工具或渲染。C++ 输出中的 `source`、`texture_keys`、`texture_slots` 是来源和绑定信息；导入器不会按这些路径打开文件。

```gdscript
const TerrainImport = preload("res://skyrim_terrain_import.gd")
# stdout_bytes 是本次 C++ 调用成功后保留的真实 stdout。
var r = TerrainImport.import_land(stdout_bytes, "skyrim-se-classic", offset, center, scale)
mesh_instance.mesh = r.mesh # 失败时 mesh 为 null，不保留此调用之前的网格。
if not r.ok:
    push_error(r.error.message)
```

`expected_game` 必须明确为 `skyrim-se-classic` 或 `skyrim-ng`，且与 envelope 内发行线匹配。成功返回一个只有地面三角 surface 的新 `ArrayMesh`、计数、源证据、texture slots/keys 和 `ignored_water`。调用方另外选择材质、绑定或预览相机；ignored WATER 从不进入数组。失败返回 `{ok:false, mesh:null, error:{code,field,message}}`，不改变任何已建网格。调用方如上更新节点才能清除先前显示的网格。

## 坐标合同

`M` 是 C++ 返回的 row-major、乘列向量的源父×子矩阵。对每个原始对象空间 `p`，先求 `q = M*[p,1] + offset - center`，其中 offset（瓦片外加平移）和 center（显示中心）均为调用方显式给出的原生坐标，不按文件名、游戏版本或插件记录猜测。再映到 Godot `(q.x, q.z, -q.y) * scale`，最后写入 packed f32。`scale` 是正的 **Godot 单位 / 资料原生单位**，不是已验证的物理米制换算。此轴变换行列式为 +1；不改源 winding/三角顺序，不删裙边，不翻 V 或应用 shader UV 参数。对镜像、奇异矩阵拒绝。本接口不是绝对 CELL/world 放置合同，也不保证接缝或表面渲染保真。

严格 JSON 字节上限 16 MiB，复用 [现有 UTF-8/JSON 校验](../godot/scene_json_admission.gd)。形状的计数必须吻合，索引必须在界内，矩阵为有限、正方向的仿射矩阵，顶点/UV 及最终位置不能超出有限 packed 精度。允许的来源、地面和略过水面身份，以及纹理槽形状同样核对，失败不构造 surface。

## 显式 Classic 地面漫反射（CPU）

```gdscript
const DiffuseImport = preload("res://skyrim_classic_land_diffuse_import.gd")
var pins = {"game":"skyrim-se-classic", "btr_key":original_land_key,
    "btr_sha256":original_land_sha256, "dds_key":original_diffuse_key,
    "dds_sha256":original_dds_sha256}
var r = DiffuseImport.import_diffuse(stdout_bytes, dds_bytes, pins, offset, center, scale)
var mip3 = DiffuseImport.import_diffuse(stdout_bytes, dds_bytes, pins, offset, center, scale, 3)
```

这是独立入口，不由普通地形导入器或默认 worker 调用。调用方固定冻结的原 BTR 逻辑键／SHA 与原 DDS 逻辑键／SHA，提供完整 `inspect-land` 原报文和 DDS 字节。该入口核报文来源、实际槽 0 规范键与绑定原字符串、无偏移的单位 UV 缩放，并重算完整 DDS 的 SHA；不按键打开文件、不重读 BTR，也不把报文中声明的 BTR SHA 当作独立重算。几何仍走普通地形导入合同。任一门拒绝时，`mesh`、`image`、`binding` 均为 `null`。

仅支持已验证的 legacy 256×256 X8R8G8B8、8 个紧密存储源 mip（最后为 2×2）、完整字节长度、32 位 B/G/R/X 和无扩展 caps；输入上限为 DDS 1 MiB、报文 2 MiB。不扩充一般 DDS 支持。最后一个可选参数 `selected_mip` 必须是整数 `0..7`，省略时仍为 `0`。先严格校验整个源链，再直接把所选级的原字节解成一张独立、无内建 mipmap 的 RGBA8 `Image`（A 为 255），不缩放其它级或生成缺席的 1×1；成功同时返回不变的原网格，未创建 `ImageTexture` 或上传 GPU。`binding` 的 `selected_mip`、`selected_mip_offset`（自 DDS 文件开头起的零基字节偏移）、`selected_mip_bytes`、`selected_mip_width`、`selected_mip_height` 记录实际源级，原有来源字段不变。诊断约定仍为 sRGB、V=0 对应原第一行、nearest、clamp-to-edge。旧 DDS 头本身没有 sRGB 声明；此接口不模拟游戏过滤，也不替调用方自动选择或混合 mip。

## 显式 NG 地面漫反射（CPU）

同一模块的 `DiffuseImport.import_ng_diffuse(stdout_bytes, dds_bytes, pins, offset, center, scale, selected_mip)` 必须使用 `pins.game="skyrim-ng"` 及相同版本的冻结源。原 `import_diffuse` 仍只接受 Classic，不能同时当 NG 入口；默认 worker、普通 `import_land` 均不改变。

NG 支持上述 256×256 X8R8G8B8，以及经实物验过的另一种明确布局：4×4 `A8B8G8R8`、pitch 16、两个紧密原 mip（4×4/2×2）、总长 208 B，pixel-format flags `0x41` 和 RGBA 掩码 `0xff/0xff00/0xff0000/0xff000000`。检查同样严格的 header、caps、FourCC=0、完整 mip 链；小图只接受 `selected_mip` 整数 0 或 1。源字节为 R/G/B/A，原 alpha 保留（绑定 `alpha:"source"`），不要求常色；不推断透明混合、游戏着色或自动选级。未新增任何其它格式。256×256 路径仍明确使用不透明 alpha。两种返回均为单 mip RGBA8 `Image`，不创建或上传 GPU 纹理。

此处只消费调用方提交的 **slot0** DDS；slot1 仅校验原 land 报文的纹理槽元数据形状，不读取、验证字节或返回法线贴图。采用内容共享时，先逐键检查原 BTR/slot0 绑定及完整 DDS SHA，再按 `(DDS SHA-256, selected_mip)` 缓存 `Image`；同内容的不同键仍保留各自绑定。Native 36 键／两个 mip 的独立无设备验收见 [`test_skyrim_ng_land_diffuse_import.gd`](../tests/godot/test_skyrim_ng_land_diffuse_import.gd)：在任务私有 `--path` 下运行，stdin 为小端 u32 JSON 长度、manifest，再按顺序送入每个原 land 报文和 DDS 原字节，不把源档案展开到工程。

## 显式相机选级（诊断策略）

```gdscript
const CameraMip = preload("res://skyrim_classic_camera_mip.gd")
var choice = CameraMip.select_mip(camera, west_world, east_world, Vector2i(256, 256), 8)
if choice.ok:
    var r = DiffuseImport.import_diffuse(stdout_bytes, dds_bytes, pins, offset, center, scale, choice.level)
```

`select_mip` 只作决定，不导入纹理或网格、不创建资源、不改相机、也不接入默认 worker。传入已入树的 `Camera3D`、同一纹理完整 **U** 方向参考段的两个世界端点、原始纹理尺寸与确实存在的级数；参考段的定义由调用方负责，同一瓦片换机位时应保持不变。支持透视与正交，用实际 `unproject_position` 的两端点求二维欧氏像素长度，**不做视口边缘夹取**。它不判断遮挡、不以可见区域代替原段、不是裁剪/可见性或硬件 LOD API。

`texels_per_pixel = texture_size.x / span_pixels`，级别为 `clamp(floor(log2(texels_per_pixel)), 0, available_mips−1)`；到达精确 2 的幂即进入对应级（计算依据是相机实际投影值）。坏相机/投影、未入树、无效或非有限端点、退化投影、端点在近面上/之后及跨近面、坏尺寸或级数均无级别返回；屏幕外的有限完整线段仍按原长量测。结果记录级别、像素跨度、足迹、端点像素和正深度、投影与视口。视点、阈值、屏幕滚转和失败边界有[独立无设备测试](../tests/godot/test_skyrim_classic_camera_mip.gd)。此单段策略不模型化逐像素导数、UV 各向异性、引擎过滤或游戏自动切级。

## 无 GPU 的回归

按[项目 Godot 源测试惯例](../tests/godot/README.md#stage-tests-into-a-new-owned-work-directory)，把项目文件、两个模块和 [测试脚本](../tests/godot/test_skyrim_terrain_import.gd)等字节暂存到调用方独占工作目录，绝不以源码 checkout 为 `--path`。使用同版 Godot `--headless --disable-render-loop --audio-driver Dummy --xr-mode off --accessibility disabled`，入口 `--script res://tests/godot/test_skyrim_terrain_import.gd -- <OWNED_FRESH_STDOUT_MANIFEST>`，由外层将用户目录和临时目录重定向到该工作区。测试在引擎断言无 device，并从实际 `ArrayMesh` 读回数组；TCP、实机及画面捕获不属于这个测试。可用 `--synthetic-only` 代替 manifest 检查单例变换和负控；十瓦片 manifest 将本次 C++ stdout 作为按哈希钉住的测试输入，期待值不参与生产导入。
