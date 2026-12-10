# Fallout 4 BS130 远景地面：CPU 开发入口

构建 `bgs-scene-terrain`（可选 `bgs_scene_fo4_terrain_tests`），不构建或链接 legacy renderer。输入是调用方已经从归档提取并冻结的资源目录；本命令不打开归档、不读 ESM、不提取或加载贴图。

```text
bgs-scene-terrain inspect-land --game fallout4 --root ABS_FROZEN_DATA --input meshes/terrain/.../TILE.btr
```

stdout 是一份 JSON 对象。成功为 `ok:true`、`command:"inspect-land"`、`error:null`；失败 exit 2 且 `data:null`。Fallout 4 的 `data.schema` 是 `bgs-scene-fo4-terrain-land/v1`，`game` 是 `fallout4`，`bs_version` 为 `130`。`source` 标明逻辑/实体路径、完整输入字节数和哈希。旧 Skyrim 两种 game token 仍输出原来的 BS100 schema，不能跨 game 使用。

- `positions` 是对象空间 half XYZ 扩位，`uvs` 是存储 half UV 扩位，没有翻转或应用 shader 参数；`indices` 是按存储顺序展开的 u16 三角索引。`unknown_vertex_word` 只标出每记录 `byte_offset:6, byte_width:2`，未知字段没有解释或导出。
- `source_world_matrix_row_major` 是源父×子矩阵（乘列向量），没有按瓦片名推导位置或另加平移。它既不是绝对 CELL 世界坐标，也不代表水、对象或近景地面。
- `texture_slots` 和 `texture_keys` 分别给出十个实际 BSShaderTextureSet 字符串和规范化键；空槽记 null key。返回的 subtype、flags、UV 参数是 authored 元信息，不解释 `_msn` 或其它槽的着色行为，也不采用 BGSM 或白纹理回退。
- `ignored_water` 为 null 或 `{root_block,shape_blocks,effect_blocks,status:"unsupported_not_decoded"}`。只承认有界的 authored `WATER`→`BSSubIndexTriShape`→`BSEffectShaderProperty` 关系，水表和效果不解码。其它地面/水型、未知描述符、越界索引或引用、额外未知块不默默跳过。

目前实物资格仅覆盖两片 Fallout 4 1.10.163 Commonwealth LOD4 地面；这是严格的 CPU 地面数据出口，不是通用 FO4 BTR/NIF 或原版画面支持声明。
