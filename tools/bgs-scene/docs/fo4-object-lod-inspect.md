# Fallout 4 对象远景 BTO：CPU 检查入口

只构建 `bgs-scene-terrain`（可选 `bgs_scene_fo4_object_lod_tests`）；不链接 legacy renderer。输入是明确冻结根下的已提取 BTO。命令不读归档或 ESM，也不加载贴图：

```text
bgs-scene-terrain inspect-objects --game fallout4 --root ABS_FROZEN_DATA --input meshes/terrain/.../TILE.bto
```

成功 envelope 为 `ok:true, command:"inspect-objects", error:null`，`data.schema` 为 `bgs-scene-fo4-object-lod/v1`，`game:"fallout4"`、`bs_version:130`。错误 exit 2 且 `data:null`，不会悄悄发布部分网格。保留 `inspect-land` 的现有 Fallout 4、Skyrim Classic 和 NG schema。

- 由实际 footer root → `NiNode` → `BSMultiBoundNode` → `BSSubIndexTriShape` 遍历，保持子块顺序。不假定文件名、网格名或固定 block ID；`blocks` 列出完整已分类目录和 `denominator`。未知/越界/循环绑定、额外未分类块或未支持 layout 拒绝。
- 每个 `part` 给出原始对象坐标、UV、索引及父×子 row-major 矩阵。仅接受已验证的 BS130 20 字节描述符；不解释 packed normal/tangent/bitangent 数据，不重排三角、翻 UV 或猜世界坐标。源 `ancestors` 不含 part 自身。BTO 是已合并远景对象流，不提供单个 REFR 身份。
- `segment_table` 报告原始计数字段及扁平 `entries`。仅接受已验证表型：没有子段，非空段连续覆盖实际 u16 索引流。表首 `raw_first_counter` 按原样报告，不当作索引数或 draw range。
- `texture_slots` 和 `texture_keys` 分别是形状绑定经 shader 指向的实际十槽和规范化路径，空槽为 null key。只报告 authored 元数据，不打开 atlas，不推断渲染行为。
- `alpha_ref` 为 `-1` 时 `alpha:null`；否则报告真正绑定的 `NiAlphaProperty` 原始 flags、8-bit threshold、blend/test enable、比较枚举与 blend factor 数码。对于原版测试 BTO，只有 part 13 绑定 4844/128，test 严格 `GREATER`、blend 关；该命令不实际裁切或计算有效 shader alpha。

资格证据限 Fallout 4 1.10.163 同瓦片原版西片 BTO，实际 18 块、3 个完整源网格。尚非通用 BTO、现场单个对象恢复、绝对 world placement 或游戏画面。
