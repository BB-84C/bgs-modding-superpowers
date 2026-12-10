# Skyrim NG：原版 BS100 BTR 的 `Land` 拼写

`inspect-land --game skyrim-ng` 接受直接挂在 `BSMultiBoundNode("chunk")` 下唯一地面 `BSTriShape` 的准确名称 `land` 或 `Land`。这是对正式 NG Tamriel LOD32 两个原生资产的有界兼容，不做大小写折叠，不接纳 `LAND`、其它名称或层级，也不扩大通用 NIF 导入。Classic 仍只接受 `land`，FO4 仍只接受 `Land`。

准入仍须通过原有的类型、顶点和索引、活跃依赖、subtype-18 `BSLightingShaderProperty`、`BSShaderTextureSet` 及非空 diffuse/normal 槽等检查；独立的 `WATER` 子树不绘制。不改数据流和输出 schema，也不把 slot 路径当成 DDS 解码验收。

[调用方坐标合同](skyrim-terrain-import.md#坐标合同)不变：先施源父×子矩阵，再给调用方显式平移。瓦片有实际裁边或越边时保留原始顶点，不能据文件名、UV 或此兼容分支宣称已验证绝对 WRLD/CELL 放置、近景 LAND 或接缝。
