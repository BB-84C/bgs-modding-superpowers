# Fallout 4 BS130 地表：Godot 开发态网格导入

将 `bgs-scene-terrain inspect-land --game fallout4 --root <absolute frozen root> --input <logical BTR>` 本次成功返回的原始 UTF-8 stdout 交给 Godot。该模块不读取 BTR、ESM、DDS 或旧研究几何文件，不按 `source` 或贴图键打开文件，不尝试启动 xEdit、原生工具或绘制画面。

```gdscript
const TerrainImport = preload("res://fo4_terrain_import.gd")
var r = TerrainImport.import_land(stdout_bytes, "fallout4", offset, center, scale)
mesh_instance.mesh = r.mesh  # 包括失败时的 null；不要保留该节点的旧地表。
if not r.ok:
    push_error(r.error.message)
```

成功结果含一张新 `ArrayMesh`、`source`、`texture_slots`、`texture_keys`、`ignored_water` 和计数。失败为 `{ok:false, mesh:null, error:{code,field,message}}`，不修改既有网格。接收端只接受 `bgs-scene-fo4-terrain-land/v1` / `fallout4` / `bs_version:130`，要求十个槽（空槽对应 null，必需的两个绑定按原始槽校验规范化键）、匹配的 `6+2` 不解释字段、地表及 WATER/effect 块身份和值域。不会把 Skyrim 九槽或 BS100 `12+4` 当兼容输入。水、shader UV 参数、光照、G-buffer 和纹理解析不是此模块的输出。

坐标数学与 [Skyrim CPU 建网](<skyrim-terrain-import.md#坐标合同>)共用：原始对象空间 XYZ 经源父×子仿射矩阵，再加显式原生偏移、减共享中心，映射到 `(X,Z,-Y)`，正比例缩放，最后写 packed f32。不重排 u16 源索引、不翻 V、不钳制 FO4 存储的近零负 UV、不删裙边。不由此证明 ESM/CELL 世界坐标、米制换算或接缝。Skyrim 公共入口、门槛和暂存依赖不变；FO4 复用其校验通过后的无状态建网阶段。

## 无设备回归

按[项目暂存要求](<../tests/godot/README.md>)，在新独占工作目录放项目设置、[FO4 模块](<../godot/fo4_terrain_import.gd>)、[Skyrim 模块](<../godot/skyrim_terrain_import.gd>)、[JSON admission](<../godot/scene_json_admission.gd>)和[测试](<../tests/godot/test_fo4_terrain_import.gd>)。重定向 user/cache 和 TEMP 至该目录，运行 `--headless --disable-render-loop --audio-driver Dummy --xr-mode off --accessibility disabled --script res://test_fo4_terrain_import.gd -- --synthetic-only`。可把 `--synthetic-only` 换成自有两份新 C++ stdout 的 manifest（`cases` 每项 `id,file,stdout_sha256,offset,center,scale,expected`；`expected` 从实际源数组独立计算，字段 `vertex_sha256,index_sha256,uv_sha256,vertices,indices,source_sha256,texture_keys`）。测试从实际 ArrayMesh 读回成功的数组，并检验坏合同返回 `mesh:null` 而不是重用前一个对象。
