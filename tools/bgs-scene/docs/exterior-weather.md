# 外景天空与天气（CLMT / WTHR 预览）

`scene_view` / `scene_world_capture` 的原生 TES5、FO4 外景会读 WRLD 的 `CNAM - Climate`，
从 CLMT 的 `WLST` 里挑一个确定性天气，再把 WTHR 的天空、太阳、雾与云层投到 Godot 的
`Environment` / `Sky` 上。产物是 job 里的 `weather` 包（`bgs-scene-exterior-weather/v1`），
渲染端 `exterior_weather.gd` 按它建 sky shader 与距离雾。

## 选择口径

- 只看 `Chance > 0` 且没有 `Global` 条件的候选，取权重最高者；同权重取 `WLST` 里先出现的。
  有 Global 条件的候选**不参与**（那要运行时的全局变量，静态读不出来）。
- 结果是"白天预览"，`selection` 字段写明这条口径，不声称是游戏此刻的天气。
- 选中的 WTHR 用 `records.winning_override` 按加载序取胜出版（例如 Skyrim 的
  `SkyrimCloudy` 实际在 `Update.esm`）。
- 挑不出来或字段不全时 `availability: "unavailable"` 并给 `reason`，渲染端不动现有环境。

## 记录的哪些字段

WTHR 的 `NAM0`、`JNAM`、`PNAM` 都是「Sunrise / Day / Sunset / Night」四份，
**取 Day（第 2 份）**；daemon 把元素值放在 `summary`（struct）或 `value`（普通元素），两种都读。

- 天空：`NAM0` 的 `Sky-Upper`、`Sky-Lower`、`Horizon`（缺任一项按不可用处理）。
- 天光：新 TES5 天气包带 `game`。对有 `Ambient` 的日间预览，在线性空间求 `Sky-Upper`、`Sky-Lower`、`Horizon` 的平均辐亮度，再按可见云层的合成不透明度混合 `Cloud LOD Ambient`。以外景原 `ambient_light_sky_contribution` 混入环境光，不读取正在滚动的云纹理；保留投影和曝光。无天光贡献、原始环境色为黑、缺失色带、旧天气包和其他游戏仍走原始环境色。回执的 `ambient_rgb`、`ambient_sky_fill` 记录实际输入和是否补天光。这是静态预览近似，未运行 ENB。
- 太阳：`Sun`（光晕色）与 `Sunlight`（方向光颜色）；CLMT 的 `FNAM` 是太阳贴图
  （`Sky\Sun_d.dds` 一类）。`CLMT.WLST/TNAM` 只有日出日落时刻，没有绝对太阳向量，
  所以太阳方向仍由渲染端既有的确定性 rig 给，`sun_direction_source` 里写明这一点。
- 雾：`FNAM` 的 `Day - Near/Far/Power/Max` 直接映射到 `fog_depth_begin/end/curve/density`；
  颜色用 `NAM0` 的 `Fog Far`（缺则 `Fog Near`）。Skyrim 的 `Day - Near` 是 0（雾从相机起），
  直接照搬会把近景糊住，所以预览用 4096 BU 作为起点下限，`fog_begin_bu` 记实际值；
  `fog_sky_affect = 0` 让天空保持记录色而不是被雾色盖掉。
- 云：`Cloud Textures`（只取前 4 个未禁用层，`NAM1 - Disabled Cloud Layers` 跳过，
  `JNAM` 的 Day alpha 为 0 的跳过），纹理走 `textures/.../*.dds`，颜色 `PNAM`（全黑视为不着色），
  滚动速度来自 `Cloud Speeds` 的 `QNAM`/`RNAM`，乘以天气包的 `cloud_time_seconds`（默认 0 秒）
  作为确定的采样偏移。静帧、流式截图和批量机位不读取 Godot 运行时钟；仅独立实时预览
  可以显式调用 `Weather.apply(..., true)` 让四层云滚动。回执报告相位与 `animated_clouds`。
  Starfield 选用物理天空时不启用这一动画。

## 边界

- 不模拟天气过渡、不读区域气候覆盖（`worldspace` 的 region）、不读全局变量分支。
- 不做云影、体积光（`HNAM`）、极光、星空（`Sky Statics`）与月亮相位。
- 太阳是一个方向光加一层天空光晕，不是记录里的太阳网格。
- 纹理只在 `textures/` 虚拟路径内解析；贴图缺失记进 `skipped_clouds`，不阻断出图。
- 单位：雾距离原样按 BU 用；Skyrim 的 `Day - Near = 0` 是记录值，预览下限见上。

流式会话在世界空间初始化时生成一次天气包；跨格复用同一片天空。

## Starfield（PNDT / WTHR）

星空的链条跟 FO4 同形，入口就在世界空间自己身上：`WRLD.CNAM` 是 CLMT，缺少时退回 `WRLD.BNAM` -> `BIOM.ENAM`。
CLMT 的 `WLST` 条目是同样的 `Weather / Chance / Global` 三元组，选口径也相同（只看 `Chance > 0`、没有 Global 的，
取权重最高）。New Atlantis 是 `Starfield.esm:0001251B` -> `ClimateUniqueNewAtlantis` -> `NewAtlantisWeather50`
（`0027CF9B`，Chance 100）。

### 白昼天空走物理天空，不套 NAM0

`NAM0` 的天空颜色**不是可见天空**：New Atlantis 的 "pleasant" 天气把 `Sky-Upper`/`Sky-Lower` 写成 `RGB(17,18,20)`、
`Horizon` 写成 `RGB(0,0,0)`，因为星空的白昼天空由行星大气模型和 image space 画出来。所以本预览不再拿 NAM0 拼渐变，
而是把行星大气映射到 Godot 自带的 `PhysicalSkyMaterial`：

- 链条：`WRLD.XLCN` -> `LCTN` 沿 `PNAM` 往上，找到带 `XNAM - Star ID` + `YNAM - Planet ID` 的位置；它的 Editor ID
  是 `S<System>_P<Planet>_Surface`，据此按作者命名约定找 `<Planet>PlanetData`（PNDT），再用 PNDT 自己的
  `ANAM - Name` 核对，核对不上就退回中性值，不凭名字编一个行星。
- 映射（`ATMOSPHERE_REFERENCE` 声明在模块里）：`rayleigh_coefficient = 2.0 * rayleigh / 0.0025`、
  `mie_coefficient = 0.005 * mie / 0.001`、`turbidity = clamp(2 + 32 * density, 1, 20)`；
  `mie_color` 与 `ground_color` 取作者写的 `Fog Far`（地平线以下不出现黑带）。
- `energy_multiplier` 取预览值 2.4：`IMGS` 曝光未解码，回执 `degraded.sky_colors` 写明。

### 雾按预览系数衰减

作者 `FNAM` 的 `Day - Near/Far/Power/Max` 是体积雾的参数，我们的 `Day - Max`（0.9）套到 Godot 距离雾上会明显偏重。
所以包里写 `fog.preview_factor = 0.5`，渲染端把密度乘上去，回执 `degraded.fog` 写明"雾按预览口径衰减"。
距离单位是**米**（10 / 3000），包 `fog.begin_floor = 0`，不套经典游戏的 4096 BU 起点下限。

### 已知降级

- 太阳方向：记录只有轨道元素与静态起始角，没有固定时钟下的绝对向量 → 渲染端确定性 rig。
- 曝光/亮度：当前只做白昼预览，不模拟 `IMGS` 中的曝光曲线。
- 云：记录 `LNAM = 0`、`NAM1` 32 层全禁用、`CLDC` null ⇒ 回执写"声明没有云层"。
- `WSLT` 的另外 6 个天气变体（Clear/Hazy/Cloudy/Fog）的 WTHR 引用在 reflection 二进制里，未解码；预览用 `WLST`
  那条声明 100% 权重的天气。
- 流式会话在世界空间创建时生成一次天气包；移动跨格不会重新初始化天空。
