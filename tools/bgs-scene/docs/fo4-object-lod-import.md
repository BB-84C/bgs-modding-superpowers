# Fallout 4 BS130 物件远景：Godot 导入

[`fo4_object_lod_import.gd`](<../godot/fo4_object_lod_import.gd>) 消费一次成功的原始 `bgs-scene-terrain inspect-objects --game fallout4 --root <frozen root> --input <logical BTO>` stdout（`bgs-scene-fo4-object-lod/v1`）。不读取 BTO 或 ESM、不打开 envelope 中的路径、不合成贴图、不解析个别 REFR。JSON 限 16 MiB，另限 64 部件、1,000,000 总顶点、500,000 总三角；输入要求无跳过的已声明部件及一致的块目录和引用。BTR 用[独立正式地表导入器](<fo4-terrain-import.md>)，两者可以在同一调用方提供的坐标基准下使用。

```gdscript
const ObjectsImport = preload("res://fo4_object_lod_import.gd")
# textures 是已加载的 {规范化 slot0 键: Texture2D}。同一图集只创建一次。
var r = ObjectsImport.import_objects(stdout_bytes, "fallout4", tile_offset, center, units_per_native_unit, textures, diagnostic_shader)
if not r.ok:
    push_error(r.error.message) # r.parts 为空，不要用前一次网格伪装成功。
    return
for part in r.parts:
    var instance := MeshInstance3D.new()
    instance.mesh = part.mesh
    instance.material_override = part.material
    add_child(instance)
    # 诊断 A/B 可将已证裁切暂时禁用；没有实际 flag 的部件不能被强制启用。
    ObjectsImport.set_alpha_test(part, true)
```

消费者按各部件引用并保留源索引、UV、正方向仿射源矩阵。同一外加偏移／中心／比例由调用方显式给出；应用源父×子矩阵后加偏移、减中心，再 `(X,Z,-Y)`、正比例缩放写入 packed f32。它不按单独几何包围盒重拟合，不把模型贴到地表，不证明绝对世界坐标。段表属于生产者标记的对象 LOD 描述；不使用它重排或筛除三角。

每部件独立 `ShaderMaterial`，但同一 slot0 指向相同提供的 `Texture2D` 对象。验证十个原始/规范化槽（同一 texture-set ref 必须一致）；仅支持 identity shader UV，不翻转或应用其他 UV 操作。读取 `NiAlphaProperty` 引用及 b0/b9、比较码、阈值，声明冲突或启用了 alpha blend 的输入被拒绝。材质 ABI 要求 `color_image` (sampler2D), `use_color_image`, `alpha_capable`, `clip_enabled` (bool), `alpha_compare` (int, NiAlphaProperty 比较枚举 0–7), `alpha_threshold` (float, u8 / 255)。调用方的诊断 shader 负责实际取样、颜色和按比较码/阈值 discard，不应写混合 alpha；该组件不承诺 Skyrim/FO4 游戏的 PBR、运行时采样或 mip 选择。

无设备验证：按[项目暂存要求](<../tests/godot/README.md>)将本组件、[共享建网模块](<../godot/skyrim_terrain_import.gd>)、[JSON admission](<../godot/scene_json_admission.gd>)、[测试](<../tests/godot/test_fo4_object_lod_import.gd>)暂存到独占目录，重定向 TEMP 和用户数据目录。运行 Godot `--headless --disable-render-loop --audio-driver Dummy --xr-mode off --accessibility disabled --script res://test_fo4_object_lod_import.gd -- --synthetic-only`，或用本次原始 stdout 与 atlas manifest 路径代替末参数。测试检查实际 ArrayMesh 与材质参数、纹理实例共享和原子拒绝；脚本只读所供 atlas，不启用图形设备。
