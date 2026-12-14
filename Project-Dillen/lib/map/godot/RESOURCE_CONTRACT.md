# 主地图资源契约与移植来源

本模块把 OpenHOI3 的主地图几何生成、缓存、FX 翻译和材质绑定接入 Dillen。Dillen 会话提供地图身份和世界状态，外部素材目录提供与该地图匹配的原 FX 和图像。代码包不包含商业游戏的 FX、纹理或其他原版美术，也不包含联调使用的合成素材。

## 1. 数据与身份边界

`Dillen/Host/MapResources.cs` 从 native bridge 读取 Dillen 的 province raster、source ID 表和资源元数据，通过 `CMap.FromDillen` 构造地图；不会重新读取另一套 `provinces.bmp` 或 `definition.csv`。

| 数据 | 约定 |
|---|---|
| 省份 raster | 16 位 dense index，按北→南、每行西→东排列；0 表示无省份 |
| source ID 表 | `sourceIds[dense]` 是原内容中的省份编号；与 dense index 不要求相等 |
| EntityId | 由 Dillen 的身份绑定解析；不存入 FX 顶点、颜色或地形索引 |
| 政治色、条纹色、边界分组 | 来自 Dillen 世界状态，按 dense index 查表 |
| 拾取结果 | GPU 身份通道返回 dense index，再由 native 解析 source ID / EntityId；不从政治颜色推测身份 |
| 相机与形变 | Dillen 提供相机和形变参数；原 FX 完成顶点解码后，由适配器进行最终空间放置 |

内部 OpenHOI3 地图坐标为 x 向东、y/z 向北。宿主负责将北向起算的数据一次转换到 south-first；省份、地形、水域和河流必须保持同一行序。曲面、接缝和拾取的详细边界见 [Dillen/Rendering/PORTING.md](Dillen/Rendering/PORTING.md)。

## 2. 会话素材与外部素材目录

省略 `--graphics-root` 时，使用原生桥提供的 `content_root`，将逻辑 `map/` 映射到 `map/source/`，将 `gfx/FX/` 映射到该目录下的 `fx/`，或其中唯一包含 `terrain_2_0.fx` 的子目录。当前内容为 `fx/hoi3`。这里的 BMP 默认从北向南，外部旧布局默认采用原图方向；可用 `desktop_map.graphics_raster_orientation` 显式选择 `north_up` 或 `hoi3`。

`--graphics-root` 也可以指向含 `gfx/FX/` 和 `map/` 的外部素材根目录。以下均为逻辑路径：

| 路径 | 用途与要求 |
|---|---|
| `map/default.map` | 海省列表、地形/河流/树定义文件名，以及原材质的高度阈值；若海省由 Dillen profile 明确声明，可以省略并使用默认文件名 |
| `map/terrain.txt` | raw palette index → terrain category / atlas priority / tree 的原定义；可用 `default.map` 的 `terrain_definition` 改名 |
| `map/terrain.bmp` | 仅在 Dillen 未提供 `map_terrain_raw` 时使用；由 `default.map` 的 `terrain` 改名 |
| `map/rivers.bmp` | 原河源、支流、宽度编码；由 `default.map` 的 `rivers` 改名。Dillen 的 river-width raster 无法替代完整拓扑 |
| `map/trees.txt` | 原树类型和贴图定义；由 `default.map` 的 `tree_definition` 改名。地形引用树时必须提供 |
| `map/terrain/…` | 原主地图材质；部分路径可以由 Dillen 已导出的资源覆盖 |

Terrain 和 river BMP 必须为未压缩、正高度的 8 位索引 BMP，尺寸与 Dillen province raster 完全一致。优先使用 `map_terrain_raw` 的原 palette index；`map_terrain_raster` 的大类编号不可以直接当作 atlas index。

### FX 入口

| FX 文件 | 主地图使用的 technique |
|---|---|
| `gfx/FX/terrain_2_0.fx` | `TerrainShader_Graphical`、`TerrainShader_General`、`TerrainShader_General_Low`；对应的三个 `BeachShader_*`；`TerrainShader_Border`；有树时还需 `TreeShader` |
| `gfx/FX/water.fx` | 当前宿主使用 `WaterNear`、`WaterFar` 及各自的 `Color` 版本；模块另保留 `WaterSimple` / `WaterSimpleColor` |
| `gfx/FX/beach.fx` | `BeachShader`、`BeachShaderColor`，绘制岸浪 |
| `gfx/FX/borders_2_0.fx` | 有水域边界时使用 `WaterBorderShader` |
| `gfx/FX/river.fx` | 有河流 bitmap 时使用 `RiverShader`，覆盖河身和河口 |

FX 的相对 include 也必须齐全。树木使用 `terrain_2_0.fx` 的 `TreeShader`，不是独立的 `tree.fx`。当前主地图所需 technique 缺失、无 pass，或 FX 解析/翻译出现 diagnostics，宿主会报告资源名并停止加载。

主要材质位于 `map/terrain/`：`base.dds`、`colormap.dds`、`colormap_political.dds`、`colormap_water.dds`、`texturesheet.tga`、`texturesheet2.tga`、`map_overlay_tile.dds`、`noise_test2.dds`、`sea_normal.dds`、`stripes.dds`，以及 `shore.tga`、`shore_alpha.tga`、`shore_alpha_outline.tga`。边界使用 `borders.tga`，并按 `border_heights` 数量需要后续的 `borders2.tga`、`borders3.tga` 等；水域边界另用 `water_borders.dds` / `water_diag_borders.dds`；河流另用 `river_body.tga` / `river_movement.tga` / `river_exit.dds`。树贴图按树定义中的 `texture`，相对于 `map/` 查找。

## 3. 方向与海省声明

在现有 `desktop_map` asset 的 `properties` 中声明；以下编号仅为示例，应使用自己地图的 source IDs：

```text
properties = {
    # 保留现有 raster、source_ids、mode_set 等属性
    graphics_raster_orientation = north_up
    sea_source_ids = "91,105,800"
}
```

`graphics_raster_orientation` 接受两个值：

- `hoi3`：默认值。原 HOI3 的 BMP 图像下方为地理北方，文件首个存储行是北方。
- `north_up`：用于已经把外部 BMP 转为图像上方是北方的内容目录；原 Dillen 地图导入 probe 使用这种内容。

此设置只解释外部 terrain/rivers BMP；native raw terrain 始终为北→南。不能靠图像扩展名或省份颜色猜测地理方向。

`sea_source_ids` 是 source province IDs，不是 dense index 或 EntityId；允许逗号、空白、分号分隔。省略时读取 `map/default.map` 的 `sea_starts`。显式列出的编号必须存在于当前 Dillen source ID 表；原 `default.map` 中属于当前地图子集之外的海省编号会提示并忽略。0 是保留位，不能声明为海省。

极区颜色来自 `map_mode_set.properties.polar_colour`，由 native metadata 的根级 `polar_colour` 导出为 `0x00RRGGBB` 数值；它不是 desktop profile 属性。极区身份保持 0。

## 4. Dillen 纹理绑定

Native 已解码的 RGBA8 资源按 emitter 的原素材语义绑定，不重新解释纹理的颜色空间或地理方向。

| Dillen asset kind | FX 逻辑路径（相对于素材根） |
|---|---|
| `map_detail_texture` | `map/terrain/texturesheet.tga` |
| `map_detail_alpha` | `map/terrain/terrainalpha.tga` |
| `map_colormap` | `map/terrain/colormap_no_shadow.dds` |
| `map_colormap_close`、`map_colormap_near` | `map/terrain/colormap.dds`；同时存在时选 near |
| `map_colormap_water` | `map/terrain/colormap_water.dds` |
| `map_political_relief` | `map/terrain/colormap_political.dds` |
| `map_base_texture` | `map/terrain/base.dds` |
| `map_sea_normal` | `map/terrain/sea_normal.dds` |
| `map_overlay_tile` | `map/terrain/map_overlay_tile.dds` |
| `map_shimmer_noise` | `map/terrain/noise-2d.dds` |
| `map_grain_noise` | `map/terrain/test_noise.dds` |
| `map_water_blur` | `map/terrain/water_blur_20_pixels_tilable.dds` |
| `map_ocean_texture` | `map/terrain/water.dds` |
| `map_border_atlas` | `map/terrain/borders.tga` |
| `map_river_body_texture` | `map/terrain/river_body.tga` |
| `map_river_movement_texture` | `map/terrain/river_movement.tga` |
| `map_pattern_mask` | `map/terrain/stripes.dds`；载荷为原图像文件 |

`map_colormap_close` 和 `map_colormap_near` 是同一份 `colormap.dds` 的不同分辨率；near tiles 会按 `grid_columns` / `grid_rows` / `native_width` / `native_height` 还原成完整纹理，边缘 padding 不进入图像。`map_colormap` 的 no-shadow 路径保持独立。原主地图读取 `colormap.dds`，因此只提供 no-shadow asset 时，仍须提供对应外部文件或明确指定绑定。`test_noise.dds` 与 `noise_test2.dds` 也不是同一个逻辑路径。

若素材包有明确的替代关系，可在那个 asset 的 `properties` 加入：

```text
effect_texture_path = "map/terrain/colormap.dds"
```

显式绑定优先于默认绑定；这是替换默认路径，不是自动新增别名。同优先级的两个 asset 不能占用同一路径。路径必须非空、相对、无 `..`；资源必须是 RGBA8 texture 或合法 `map_pattern_mask` 图像载荷。未被 Dillen 覆盖的路径仍由外部素材目录提供，原 `CTextureManager` 保留格式识别和扩展名查找行为。

## 5. 缓存与常见诊断

几何通过原 `CMapCacheSource` / `CMapCacheBuilder` 生成，继续使用原 quad、边界、岸线和河流算法。缓存放在 Dillen 私有目录，以地图内容 SHA-256 分目录；指纹包含省份、source IDs、地形、海省、河流，以及实际解析的 map/terrain/tree 定义。模式颜色、选择和相机更新不重建静态几何。已通过 Dillen 指纹与完整性校验的缓存直接使用自己的 `map.bin` 河源列表，不追索未参与导入的原 `positions.txt` / `provinces.bmp` / `definition.csv`；二进制结构和 stamp 检查仍保留。

| 诊断类别 | 核对项 |
|---|---|
| 缺少 FX / technique / pass，或无法解析/翻译 | 检查外部素材版本、include、入口名；不要用空 effect 或删除检查掩盖 |
| 缺少地图材质资源 | 查看报错的逻辑路径，检查对应外部文件或 Dillen texture 绑定 |
| Raw terrain / BMP dimensions 不匹配 | 图材和 Dillen 地图必须来自同一尺寸；检查 raw palette index 与大类编号是否混用 |
| River widths 不包含 sources/junctions | 提供匹配的原 `rivers.bmp`；宽度栅格不足以还原原河流拓扑 |
| 海省 source ID 不存在 | 检查是否误填 dense index，以及会话是否加载了相应省份 |
| Ambiguous texture binding | 只保留一个同优先级绑定；显式关系应写在预期的那个 asset 上 |
| Terrain references trees / tree definition missing | 提供 `tree_definition` 实际指向的文件及树贴图 |
| 缓存不完整、指纹不符、边界缓存无法加载 | 根据报告重建该 Dillen 内容的缓存，不移入另一地图的原游戏缓存 |

## 6. 来源与已验证范围

`OpenHOI3/Content/UPSTREAM_SOURCES.csv` 覆盖 Content / Interface / Gfx 的 **158 个 C# 文件**：其中 **156 个**记录了所提供 OpenHOI3 源码快照中的原路径及原文件 SHA-256；**2 个**以 `Dillen integration (new)` 标记新增适配文件。逐项核对无漏项、无多余路径，156 个上游哈希全部匹配。哈希记录的是修改前上游版本，不表示当前适配文件逐字未改。保留完整许可于 `OpenHOI3/Content/LICENSE-OpenHOI3`，具体提取调整见 [EXTRACTION.md](OpenHOI3/Content/EXTRACTION.md)。Surface 与曲面适配由其独立移植说明记录。

本次针对资源契约执行了实际 native session → `MapResources.Load` 的 **16 项检查**：包括 200×100 地图全部 20,000 个像素的身份/地形/水域对齐、河源方向、source ID 海省映射、边界缓存、纹理优先级、tile 边缘和配置文件指纹。另用临时合成素材通过了 **5 个 FX 的 17 个 technique passes** 解析/翻译，以及 **21 张 DDS/TGA** 解码。

合成素材用于验证接口、数据和代码路径，不代表原版画面。上述检查没有证明真实素材的 GPU 外观、拾取像素、驱动兼容性或性能；这些应在可用图形环境中结合实际素材验收。合成素材和验证输出不属于运行所需资源，也不随 `lib.zip` 交付。
