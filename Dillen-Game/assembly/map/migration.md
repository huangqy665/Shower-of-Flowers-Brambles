# 地图固定显示参数迁移

> 2026-12-30：下文为迁移时的清单。局内按实际控制分组，选国按归属着色；海军路线的港口端点使用军港锚点，图形包为 `DILGL005`。见[整包复验](../../../Project-Dillen游戏原生内容接入进度记录表.md#L276)。

## 范围与状态

本次只新增 `Dillen-Game/assembly/map/map_settings.dasset` 和本文件。不改旧 apps、renderer、C++、原资源、root、package、README 或构建配置；不运行构建、探针或窗口。

`map_settings.dasset` 是单根 `presentation_asset`，名称 `dillen.assembly.map.settings`，使用现有 `kind=gui_query_binding`。六个 Query 都是 `subject=world`、`result=expression`、`cardinality=exactly_one`、`missing=fault`，无需 alias、输入、Context program 或新增专语。Object 有真实字段投影；List 使用 `rows=list row_key=id` 发布稳定行，原始类型化结果同时保留。不新增未消费的专用 kind。

这是旧实际固定参数和资源角色映射的数据迁出，不是 renderer 接线完成报告。现有通用 Query 发布器可消费这些声明；后续窗口消费者读取发布结果并调用既有 renderer API。本次没有实现、也不声称已经执行纹理上传或改变镜头／画面。没有把本次参数迁出余项列为“旧未完成玩法”。

## 旧职责到实际声明

| 旧文件／函数 | 新 Query／字段 | 本次迁出的数据 |
| --- | --- | --- |
| `apps/native_map_view.hpp::Bind`，原第 116 行 | `map.camera.near_distance`／`unit_scale` | 应用覆盖的近限 `0.07`，保存为 `70000/1000000`，不是通用控制器默认的 `0.2`。 |
| `NativeMapView::ResetCamera`，原第 336 行 | `map.camera` | look-at `(0.5,0.5)`、distance 为当前 far limit `2`、bend `1`；Reset 后 orientation unlocked、orientation V 为 `0.5`。未误用 MapCamera 结构体未覆盖前的 distance `3`。 |
| `Project-Dillen/lib/presentation/interaction/map_camera_controller.hpp::MapCameraLimits` | `map.camera` 的 limits／gesture 字段 | 记录旧应用实际继承的 far `2`、赤道带 `15°`、flat `0.02`、globe `0.98`、rotate `0.0035 rad/pixel`、pan `0.00037/pixel`、zoom step `0.9`。不复制拖动、缩放、锁定方向或投影算法。 |
| `NativeMapView::UploadMaterials`，原第 618～620 行 | `map.line_styles`，行 `province_boundary/region_boundary/country_boundary` | 三层 RGB、alpha、widthPixels，逐值保持旧设置。 |
| 同函数原第 621 行 | `map.line_outline_styles[country_boundary]` | RGB `(0.10,0.01,0.01)`、alpha `0`、width `0`；保留原本关闭的国家外描边，不新增其他层描边覆盖。 |
| 同函数原第 625～626 行 | `map.line_texture_sampling` | 列／行步长、UV inset／span、colour alpha exponent，均以整数分子／分母保存。 |
| 同函数原第 627～629 行 | `map.line_texture_styles` | province `(column=1,row=0,repeat=0,strength=1)`、region `(17,0,0,1)`、country `(1,1,1,1)`。只在 border atlas 成功上传后应用，缺图集时保留纯色样式。 |
| `PrepareMaterials/UploadMaterials/WithRaster/WithTexture/UploadTexture` | `map.material_resources` | 23 个稳定角色行，对应原 5 类 byte raster、17 类 texture 和 region groups；`order` 保留这些资源上传的相对顺序，`upload` 对应实际已有 API。22 行引用现有原生资产；land coverage 当前缺声明，单列为 optional、declared=no、空 asset。 |

六个 Query 输出分别是 `map.camera`、`map.line_styles`、`map.line_outline_styles`、`map.line_texture_sampling`、`map.line_texture_styles`、`map.material_resources`。`required_context_programs = []`；不增加 source_layout、command、namespace 程序或 extension 需求。

## 精度与消费者契约

- `map.camera.unit_scale=1000000`：除 `unit_scale`、String `projection_asset` 和 Boolean `orientation_locked` 外，所有数值字段均为整数分子，实际值是字段值除以 unit_scale。`projection_asset=dillen.map.world_raster`；投影宽高继续读取该资产，不复制地图尺寸。距离单位沿用既有单位球面法线距离，角度／每像素单位见字段名及上表。
- 线条／外描边的 `unit_scale=1000`，仅缩放 red、green、blue、alpha、width_pixels；`id` 不参与缩放。省界 `(12,15,18,1000,750)`、区域界 `(4,5,7,1000,860)`、国界 `(750,40,30,1000,1000)`。width_pixels 沿用 renderer 的源栅格像素语义。
- 纹理样式的 `unit_scale=1000` 仅缩放 repeat_pixels、strength；cell_column／cell_row 是未缩放的整数 atlas 坐标。图集列数／行数由既有资产提供，不在此重复 `32×4`。
- 采样分数严格为：column step `8/255`、row step `1/4`、inset U `16/32000`、inset V `2/100`、span U `768/32000`、span V `21/100`、alpha exponent `2/1`。保留 `0.016f/32` 和 `0.768f/32` 的来源比例，尤其不把 inset U 的 `0.0005` 经 Decimal 两位输出变成零。
- Query 内不做 Decimal 除法、不写近似小数，不把分子先交给文本小数格式化。消费者读取 Integer 后，在最后一个 API 边界按原参数精度转换：camera 使用 double；renderer 样式／采样使用 float。样式仍调用现有 `SetMapLineStyle/SetMapLineOutlineStyle/SetMapLineTextureSampling/SetMapLineTextureStyle`。
- 资源行的 `id` 是原 asset kind；`asset` 是现有 PresentationAsset 的 canonical name，不是新文件路径或伪造 Reference。`loader` 分别对应已有 `LoadMapBoundaryGroups`、`LoadMapTexture`、`LoadMapByteRaster`。所有这些 UploadMaterials 资源在旧代码中均为可选，故 optional=yes；declared 表示本地源中是否存在声明，不表示 payload 已加载、可解码或 GPU 已上传。
- 资源参数不另存第二份：rgba／values、width／height、categories、atlas cells、near-colormap grid／native dimensions 继续来自原资产及现有加载器。SetTerrainRaster 的 colours 取原 categories.colour，SetTerrainWaterCategory 仍取第一个 isWater 类别；此适配随后续 renderer 消费器接线，不伪装成已经执行的 Query 计算。原尺寸、类别和图集范围检查继续适用。
- 后续消费者顺序保持旧调用语义：可用的 region groups；三层纯色样式及国界外描边；border atlas（若有）及其 sampling／texture styles；其余资源按 order。`map_land_coverage_raster` 不造假资源、不把缺图映射为全陆地。UI 地图模式、极区色、pattern palette／周期仍消费已有 map_mode_set／map_pattern_mask，而非在此重抄。

## 资源角色核对

以下全部是现有资产名，文件均在 `Dillen-Game/presentation/map_world/assets/`，不新建资源副本：

| 角色 | 现有资产 canonical name | 既有上传 API |
| --- | --- | --- |
| map_boundary_groups | dillen.map.world.region_boundary_groups | SetRegionBoundaryGroups |
| map_border_atlas | dillen.map.world_border_atlas | SetMapLineTextureAtlas |
| map_river_body_texture | dillen.map.world_river_body | SetRiverTexture |
| map_river_movement_texture | dillen.map.world_river_movement | SetRiverMovementTexture |
| map_terrain_raster | dillen.map.world_terrain | SetTerrainRaster |
| map_terrain_raw | dillen.map.world_terrain_raw | SetTerrainRaw |
| map_detail_texture | dillen.map.world_terrain_detail | SetTerrainDetail |
| map_detail_alpha | dillen.map.world_terrain_alpha | SetTerrainAlpha |
| map_colormap | dillen.map.world_colormap | SetTerrainColormap |
| map_colormap_close | dillen.map.world_colormap_close | SetTerrainColormapClose |
| map_colormap_near | dillen.map.world_colormap_near | SetTerrainColormapNear |
| map_political_relief | dillen.map.world_political_relief | SetPoliticalRelief |
| map_colormap_water | dillen.map.world_colormap_water | SetTerrainColormapWater |
| map_ocean_texture | dillen.map.world_ocean | SetOceanTexture |
| map_water_blur | dillen.map.world_water_blur | SetWaterBlurTexture |
| map_base_texture | dillen.map.world_base | SetBaseTexture |
| map_grain_noise | dillen.map.world_grain_noise | SetGrainNoiseTexture |
| map_sea_normal | dillen.map.world_sea_normal | SetSeaNormalTexture |
| map_shimmer_noise | dillen.map.world_shimmer_noise | SetShimmerNoiseTexture |
| map_overlay_tile | dillen.map.world_overlay_tile | SetOverlayTileTexture |
| map_water_raster | dillen.map.world_water | SetWaterRaster |
| map_river_width_raster | dillen.map.world_river_width | SetRiverWidthRaster |

`map_land_coverage_raster` 是旧代码已经有的 optional 角色，但当前 Dillen-Game 没有对应 `.dasset`。配置保留角色和 `SetLandCoverageRaster` 映射，不声称旧数据已具备，也不增加空白纹理。

## 不重复的既有地图声明与 README 路径

- 正确地图展示资产目录是 `Dillen-Game/presentation/map_world/assets/`；地图 package 为 `Dillen-Game/presentation/map_world/packages/presentation.dpackage`。`Dillen-Game/map/presentation` 和 `Dillen-Game/presentation/map` 均不是当前目录。`Dillen-Game/assembly/README.md` 的旧 `map/presentation` 描述由主线程修改，本次只在这里记录。
- 标签原生声明在 `Dillen-Game/presentation/map_labels/assets/province_style.dasset`、`province_values.dasset`：已有字体／fallback、过滤、占位图坐标、distance band `0..0.07`、24px／padding 4／max 512、1500ms／150ms fade、centroid、stable_id collision、priority／z-order、预算及 `map_labels.province_ids` Query。本次全部复用、不复制；镜头 near distance 与标签 band 的上限数值相同，但不是同一项配置。
- 本地化继续使用既有 `Dillen-Game/assembly/map/map_text.dasset`，不重建 PROV key／CSV 逻辑。
- 地图索引、province ID table、map modes、boundary groups 与纹理声明均留在 map_world；地图原始材料在 `Dillen-Game/map/source/`，其中 `occupation_stripes.dasset` 已声明 `dillen.map.world.stripe_mask` 与原周期。这里仅引用，不改 payload path、digest、调色板或类别数据。

## 验证边界

已按旧调用值、renderer 签名和现有资产声明静态核对。六个 World Query 的表达式仅由 Object／List／Integer／Boolean／String 构成；所有 List 行 ID 唯一，分母为正，无 Decimal 节点；22 个非空资源资产名及各自 kind 与原声明对应。没有新增共享公式展开或根据运行参数重生成 IR。

本域不运行 Prepare、Bind、只读发布、构建、probe、性能或 renderer 测试。新增文件的正式解析／编译／发布和包摘要由主线程统一验收；窗口接 renderer API 的实际显示验收按用户指定后续阶段处理，尚未运行的数据不标记通过。

## 省名复核：可验收表达式

原 `presentation/map_labels/assets/province_values.dasset` 已从全部 geography owners 取得「实体引用、整型源 ID」；不按玩家、国家或陆地过滤。`map.labels.invalid_sources` 在世界刷新时核对原查询行，任一非正 ID 拒绝整层，错型／Query 故障也不能当作成功的空集。行身份始终是实体，`label_key=PROV<value>` 只用于查原 CSV。空译文、查不到、回显键的行 `has_label` 不为真，不画裸键。与省份面板标题的回退有意不同。

- 每层／每帧只需原 `province_style.dasset` 的距离带及淡变参数、当前距离与时钟、上次采样状态。不要在每帧重新遍历省份。将原 band 的 min/max 及相机实际 distance 作为数值提供给 `map.labels.in_band`；闭区间比较，不经 Decimal 文本格式化或取整。现有唯一一段 [0, 0.07]：0、0.07 为 yes，负值、0.070001 为 no。原宿主对多段排序并反向查找，共用端点时取较大下界；near limit 不是另一份省名阈值。
- `map.labels.fade` 的输入见 `map_label_fade.dasset`：原层的 I/O 时长（毫秒，各 1…60000），先前的 initialized、previous_in_band、previous_units、previous_ms 和本次 now_ms。首次输出 0；其余以 `scale=I*O`，`dt=max(0,now_ms-previous_ms)`，`units'=clamp(previous_units + dt*(previous_in_band ? O : -I), 0, scale)`。计算前截 dt 至 60000 不改变饱和结果，避免乘法溢出。整数分子保留 1ms 步长，不逐帧量化到百分位。宿主保存本次时间、布尔带状态和返回的分子；倒拨这一帧不推进，但下次从新时间算。绑定原层不接受 0ms，不把辅助类未被此层采用的零时长分支当成内容规则。
- 原 I=1500、O=150，scale=225000。首次在带内 t=100 → 0；t=850 → 112500（½）；同一 t=850 出带仍是 112500；t=925 → 0。若从完全不透明（1）离带，75ms → ½、150ms → 0。反向切换不跳变，累计 1500 个 1ms 的带内间隔也到 1。
- `map.labels.row_policy`：身份错为 reject（上游不可用则不出可用策略）；不透明度为 0 清行，带内为 candidates，带外且仍有余量为 retained。retained 只复用上次实际画出的行和最后命中的 band，不招入新标签。位置投影、按稳定实体 ID 碰撞避让、视口／GUI 遮挡、原 24px/4px/512 上限、主字体占位 (1738,1534) 触发整行 Arial12 回退、最终 glyph alpha 的取整与绘制仍由通用宿主消费原资产。没有新增文字图层、字体、几何或镜头操作，也没有把声明核对算作实窗验证。
