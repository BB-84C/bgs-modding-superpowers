# FO4 物件远景：Godot 显式部分导入

严格 [BTO 导入](<fo4-object-lod-import.md>)不接受部分输出。研究预览须明确选择[原生 `inspect-objects-partial`](<fo4-object-lod-partial.md>)和 `import_partial_objects`；不得复标为严格 `inspect-objects` 成功，也不得用前次网格填补一个拒绝。

```gdscript
const ObjectsImport = preload("res://fo4_object_lod_import.gd")
var r = ObjectsImport.import_partial_objects(fresh_stdout, "fallout4", offset, center, scale, shared_textures, diagnostic_shader)
if not r.ok:
    # r.parts 为空：这次无可附加对象，不保留旧结果冒充成功。
    return
for p in r.parts:
    attach(p.mesh, p.material) # 调用方的节点注册；仅遍历可绘部件。
show_partial_status(r.complete, r.denominator, r.omitted_parts)
```

入口验证 `bgs-scene-fo4-object-lod-partial/v1`、FO4/BS130 有界来源、目录和总数闭合。可绘和遗漏形状 ID 不重复、不交叉，分母包含遗漏部件，`complete` 必须与遗漏数吻合。遗漏记录只能含元数据，形状和 `NiIntegerExtraData` 的物理偏移须与目录吻合；八字节原始属性的后四字节对应 `ToggleRefID` u32，状态只能是 `unresolved`。成功保留该原始证据并新增 `runtime_visibility:"unknown"`；没有遗漏者的 mesh、node、索引或渲染资源。隔离**不证明该部件在 FO4 中隐藏**。

可绘路径复用严格的几何、资源、仿射方向和 alpha 准入；仅为经核验的 `parts` 建资源。调用方保持共享原生偏移／中心／比例，按相同 slot0 键共享一个预加载 `Texture2D`。不查询记录状态、不做 ground snap、不决定运行时可见性、不启用 alpha blend。JSON 仍限 16 MiB，原 64 部件及绘制聚合预算不变；合计形状数包含遗漏者。

无设备回归：按[暂存规范](<../tests/godot/README.md>)将 BTO 模块、JSON admission、共享建网和[partial 测试脚本](<../tests/godot/test_fo4_object_lod_partial.gd>)放入独占项目。测试合法 partial、严格路径拒绝同一 envelope、分母错误、形状重叠、遗漏中夹带几何、错误引用和虚构可见性；可传本次真实 native stdout 清单及严格拒绝负控。只操作独占目录，不启动设备。
