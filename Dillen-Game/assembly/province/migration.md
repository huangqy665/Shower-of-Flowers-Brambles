# 省份面板：内容规则与验收

对照 `apps/game/province_panel.hpp` 的 `Refresh`、`AdjacentSelection`、`BuildAdjacent`、`BuildBuildings` 和 `AddFlag`。原布局、模板、图片目录、旗帜蒙版、cover 策略和连接类型来源仍是 `presentation/player_province/assets/view.dasset`；原始组件／关系查询仍是同目录的 `values.dasset`。下列为主线可复验的契约，不是窗口绘制或正式测试通过记录。

| 入口 | 输入与预期 |
| --- | --- |
| `map.pick` / `province.view.source_id` | 地图事件给的是源 ID。`session.selected_province` 须唯一返回 region 引用，其 geography.source_id 必须等于所选整数且大于 0。先关面板、写来源、刷新，再按验证结果打开；0、未命中、多义均不开。标题用 `PROV<source_id>`，无面板译名时保留身份键，不把实体哈希、名字或行序当源 ID。 |
| `province.select` | 只接受已打开且发布仍有效的省份、`adj_text` 的 click、列表 `province.view.adjacent` 的现存稳定实体行 ID；写回该行的 `source_id`，不是把行 ID 当源 ID 或转成有符号整数。图标、旧行、其他列表不能选省。关闭只关面板，不移动镜头、不清除地图本身的选中标记。 |
| `province.view.picture` | 验证源身份后，先试 `gfx/interface/prov_pictures/provimg_<source_id>.dds`；缺专图才用同一实体非空的 geography.terrain 查 `GFX_terrainimg_<terrain>`。解析器须确认该 sprite 及其实际纹理。两者皆缺时 `.available=false`，隐藏原槽，不显示其 plains 占位，也不根据海陆、像素或文件名猜类别。缺地形不否决已存在的专图。 |
| 所有者、控制者、核心 | 关系分开读。国家控制者数＋叛军控制者数须为 1；两个同时存在或均无时不选、不借所有者。控制旗还须有真实旗图，且不是同一已确认所有者实体；比较引用而非译名。核心逐国读取，不以无结果推断所有权。 |
| 六项 `province.<资源>.display` | 能源、金属、稀有原料、原油、人力、领导力各自读原 Query。已知 0 显示 `0`；无值／错误显示原缺值符 `—`，原 Query 的 status 不变，不覆盖其他读数。原 GUI 的 21 个无数据分支（含天气、情报、合作）保持隐藏。 |
| `province.view.buildings` | 原静态定义引用作行 ID，原左右各五项，按 order 排。各槽单独读 Integer；缺组件、缺键或错型不是数值 0，且坏槽不应吞掉其他等级。未知行没有 level、display 为 `—`；已知 0 有 level 且无标记。仅当 available 且 `level > i` 才显示第 i 个原标记（i=0…9，frame=1）。-1／11 如实显示，分别 0／10 个标记，`level_status=outside_ten_markers`；不是建设命令。 |
| `assembly.province.neighbor_identity_errors` / `edge_views` | 合并两条权威邻接关系，以实体去重，按 (source_id, 行 ID) 排；非正源 ID 或跨关系同实体异源阻止整张选择列表。原缓存只解释已有方向的边：0 须目标 is_sea 为 0／1，1 海峡、2 河流、3 不可通行；未知海陆不补成陆地。缺记录、未知／矛盾类型不画图标，保留可选的真实邻居，绝不推出部队可通行。 |

**来源样例。** 当前 `map/world/entities/world.dentitytable` 有 14,187 个唯一正源 ID，1,148 个有对应专图。源 23 有 `provimg_23.dds`，源 2 无专图，地形为 mountain，原 GFX 指向实际存在的 `prov_terrain_mountains.dds`。均按 working tree 文件核对，不是窗口截图。计数邻接缓存摘要与声明一致；当前文件有 0/1/2 三类且无方向内类型冲突，类型 3 是原声明规则，不冒称在该缓存观察到。

**玩家文字。** `interface.csv` 的 `PV_OWNER`、`PV_OCC`、`PV_HAS_CLAIM` 使用原 `$NAME$`；资源用 `PW_ENERGY/PW_METAL/PW_RM/PW_CRUDE_OIL/PV_MANPOWER/PV_LEADERSHIP`。核心行先在同一资产发布名字，再展开模板。已知边用原 `PV_PASSABLE/PV_OCEAN/PV_STRAIT/PV_RIVER` 及对应 `_DESC`（`PV_OCEAN_DESC` 在 `gold.csv`）；类型 3 没有类型文案，只保留已译省名。未知边无 edge_code，tooltip 为 missing；不妨碍点击名称。建筑只展示原键译名与读数。旧面板确实曾把 `adjacent_type_gap`、`building_command_gap` 拼进提示，但原装载顺序中的 65 份 CSV 均无这两句。它们和查询状态不进入玩家 tooltip；没有挪用建设资格、受损或通行判定的词条。

**宿主边界。** 顶层 `text_title`、`close_button` 各自与 `underground` 子项同名；assembly 绑定使用相对窗口的精确 path，不改原 GUI 或解释器。图片解码、旗帜遮罩、原模板实例化、按 column 放入原容器、裁剪／滚动、命中和地图选中标记仍是宿主职责。正式 Release 装配、包摘要与测试由主线统一执行。
