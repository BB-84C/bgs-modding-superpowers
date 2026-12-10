# FO4 BTO 显式部分检查：隔离未解析的 ToggleRefID

`inspect-objects` 仍是严格默认入口；它不自动回落。只有下面的显式命令允许在同一次严格校验后发布无条件源流，并隔离已识别但状态未知的部件：

```text
bgs-scene-terrain inspect-objects-partial --game fallout4 --root ABS_FROZEN_DATA --input LOGICAL_BTO
```

使用 [CPU 构建目标及冻结根约定](fo4-object-lod-inspect.md)。`data.schema` 为 `bgs-scene-fo4-object-lod-partial/v1`。`parts` 的已保留几何和绑定字段同 strict；`omitted_parts` 只带实际源块号、`[root,parent]`、名字、类型、源绝对偏移、已验证的 vertex/triangle counts、`reason:"unresolved_toggle_ref"`，以及 `toggle_ref` 的块号、名字、原始 `value_u32`、源绝对偏移、8 字节 `raw_hex`、`state:"unresolved"`。遗漏行不会携带几何或用于绘制的数组。绝对偏移可与完整 `blocks` 目录交叉核对；`source.sha256` 钉住整个 BTO。

只承认实际 mesh AVObject 中**恰好一个**关联的 `NiIntegerExtraData`，其准确名字为 `ToggleRefID`，载荷为 name index 和 little-endian uint32。其他额外数据、主动 controller/碰撞依赖、未知属性、坏引用、越界或缺损几何与分段仍退出 2、`data:null`。即使部件将被隔离，也先按现行几何和真实 shader/atlas/alpha 绑定完整校验，不能借遗漏吞掉坏输入。`complete` 仅表示这次检查没有未解析的遗漏；可发布 mesh 数可为零，此时是元信息回执而非可显示场景。`denominator.all_shapes = supported_mesh_streams + skipped_mesh_streams`，两个计数分别等于 `parts` 和 `omitted_parts` 数组长度；完整块分母同样保留。

`unresolved` 不等于游戏中的显示或隐藏。此命令不读 ESM、存档或游戏状态，不执行 alpha/material 或加载贴图，不解码单个 REFR，不猜绝对瓦片放置。用同一份源的 `inspect-objects` 仍会在未支持的额外绑定处拒绝，已有地面命令不受影响。
