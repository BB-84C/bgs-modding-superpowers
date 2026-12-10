# Skyrim 地形预览：驻留父子层选择

[选择器](../godot/skyrim_terrain_lod_selector.gd)只对**一个已就绪父瓦片和它已就绪的直接子瓦片**返回应该显示的一层。它不打开文件，不改节点，不创建 mesh，不请求资源，也不判断游戏的实际距离、流送、可见性或地形记录。调用方必须先以自己的导入和资源读回为准确定哪些子瓦片 ready。

```gdscript
const LodSelector = preload("res://skyrim_terrain_lod_selector.gd")
var r = LodSelector.select_tiles(
    [-32, 32, 32],
    [[-32, 32, 16], [-32, 48, 16], [-16, 32, 16], [-16, 48, 16]],
    [0, 131072], 32768, 65536, "coarse")
# r.selected == [[-32,32,16], [-32,48,16], [-16,32,16], [-16,48,16]]
# r.distance == 0.0; r.state == "fine"; r.reason == "within_enter"
```

## 坐标与阈值

- `parent`、`ready_children` 各坐标为 `[X,Y,LOD]`，单位是档案文件格。坐标允许整数或有限的 JSON 整数值；不隐式四舍五入。`LOD` 是正的 2 的幂，父范围 `2…1024`；相邻子 LOD 恰为父的一半，子原点只有 `(X,Y)`、`(X,Y+half)`、`(X+half,Y)`、`(X+half,Y+half)`。父自身声明该格西南原点，不取模到全局零点；负坐标不特殊处理。允许文件格范围 `[-1048576,1048576]`，父矩形终点也在预算内。
- `camera_xy` 为 `[X,Y]`，单位是**归档原生 XY**，在调用方的显示中心、缩放及 Godot `(X,Z,-Y)` 转换之前；每分量的绝对值有限且不超过 `1e12`。到名义矩形 `[X×4096,(X+LOD)×4096] × [Y×4096,(Y+LOD)×4096]` 取最近点的欧氏距离；边及角上距离为 0。它用名义区域，不用裁边网格的 AABB、Z 或相机到中心点的距离。
- `enter_distance` 与 `exit_distance` 由调用方显式传入，均为原生单位，且 `0 <= enter < exit <= 1e12`。`d <= enter` 选细；`d >= exit` 选粗；两个阈值之间保留 `previous_state`（`"coarse"` 或 `"fine"`，首帧用 `"coarse"`）。示例的 32768/65536 是可复现的预览策略，不是原版阈值。无暗中默认值。

## 输出与失败

`selected` 是粗层单条 `[X,Y,LOD]`，或细层四条完整子瓦片，按数字 X 再 Y 稳定排序；从不混两层。正常决策返回 `ok:true`、下一 `state`、`distance` 和 `reason`（`within_enter`、`beyond_exit`、`hysteresis`）。在同样相机和驻留输入下，把返回状态送入下一次调用不会改变该次选择。调用方应同一批应用选中层的可见性，与资源释放/置换分开。

- 合法子集不足四个：无论“近”或此前为细，都返回 `ok:true` 的粗层，`reason:incomplete_children`，`missing_children` 为明确的有序坐标。零个 ready 不等于无地表。
- 格外子块、错 LOD、重复、坏坐标、坏阈值或上一状态：`ok:false`、`reason:invalid_input`、`distance:null` 及 `error.code/message/detail`。若父定位仍有效，`selected` 明确只含该父，且 `state:coarse`；调用方既应保留安全粗层，也应显示错误，不沿用旧细层。若父定位自身不合法，`selected:[]`，不返回无法信任的瓦片；不要把它解释为有效空地。

源测试在[专属脚本](../tests/godot/test_skyrim_terrain_lod_selector.gd)。按[既有独占目录测试惯例](../tests/godot/README.md#stage-tests-into-a-new-owned-work-directory)暂存工程、选择器及测试入口；以 Godot 4.7.2 `--headless --disable-render-loop --audio-driver Dummy --xr-mode off --accessibility disabled` 跑测试，`--` 后传实际针脚固定的 LOD32 与 LOD16 manifest。此程序验证无渲染 device、带负格的值运算、边缘等号、两向路径和不完整驻留；不产生画面，不替代有设备的预览验证。
