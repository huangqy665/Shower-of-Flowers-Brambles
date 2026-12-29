# Dillen 原生 GUI 覆盖审计

**2026-12-30 重跑：** 120 份 GUI/GFX 与 1 份布局声明摘要均匹配。所选 2,980 个节点中结构可追 2,526 个，未追到 454 个。十种建筑纹理有对应文件；六个省份天气控件现为条件显示，不能再按原报告判为一律隐藏。当前明细及判定口径见[原生 GUI 接线核查](../../Project-Dillen原生GUI接线核查.md)。

下文保留 2026-12-17 静态清单作对照，不是正式会话启动、实际像素或可玩性验收。游戏路径相对 `Dillen-Game/`，参考路径相对 `OpenHOI3-main/`。

## 复跑与全量清单

仓库根 PowerShell，Python 3.8+ 标准库，实测 3.8.6。不启动游戏，不写文件。默认只印摘要；按需打印制表符分隔证据，`--match` 为不区分大小写的整行正则。建议先看小清单，再按窗口名或路径定位，不要把全表提交进仓库。

```powershell
$a = 'Project-Dillen/debug/native_gui_coverage.py'
python -B $a
python -B $a --list issues
python -B $a --list files --match '^outside'
python -B $a --list windows --match '^untraced'
python -B $a --list widgets --match 'province_view/|building_member/|prov_claims_entry/'
python -B $a --list widgets --match '\t(off|ancestor-off|disabled)\t'
python -B $a --list edges --match 'building_member|EventWindow|combat_side|tech_entry'
python -B $a --list groups --match 'province'
python -B $a --list buildings
python -B $a --list weather
python -B $a --list sprites --match 'provinceview_|prov_building_plupp|daynight|weatherstrip|ground_icon|wind_icon|\tsupply_progress\t'
python -B $a --list actions --match '^check|province.construct|map.set_mode.weather'
python -B $a --list data --match '^check'
python -B $a --list providers --match 'building_rows|buildings_left|buildings_right|province.view.buildings|province.cores'
rg --no-ignore -n 'MakeBuildingRows|WeatherFrame|GroundFrame|DayNightFrame|WindPercent|Temperature|FlagPressed|prov_claims_entry' OpenHOI3-main/src/Screens/CProvinceView.cs
rg --no-ignore -n 'ShowForProvince|half =|GFX_provinceview_|SetFrame' OpenHOI3-main/lib/OpenHOI3.Interface/Screens/CProvinceBuildingRows.cs OpenHOI3-main/src/Screens/CBuildingMemberEntry.cs
```

去掉 `--match` 即该视图全量。`files` 给出选源状态、路径、加载顺序、资产和会话位置、载荷摘要及物理节点计数；`windows` 含嵌套窗口和独立模板；`widgets` 给出角色、显隐、路径、变体、类型、布局与覆盖绑定位置、有效声明和静态图标状态。`edges` 是入口、列表及模板边；`groups` 是桌面查询组中 asset/interaction 的声明位置和条件；`providers` 是数据候选来源，不是执行日志。`issues` 是定向复核清单，不含所有显式隐藏及未匹配数据键。候选不是失败码。

## 2026-12-17 基线与口径（历史对照）

| 分母 | 本次读数 |
|---|---|
| 全游戏 152 个文件 | `.gui` 78/96、`.gfx` 30/52 被选源；另有 `.sgui`、`.sgfx` 各 2，均未选。499 个 `.dasset` 中 497 命中会话源，108 个 GUI/GFX 载荷 SHA-256 均匹配。 |
| `presentation/interface` 直下 | 普通 GUI 35/50、GFX 29/50 被选。其余命中来自 `assembly` 的 42 个 GUI、`presentation/events` 的 1 GUI + 1 GFX。不是把全部 `presentation` 当原版布局。 |
| 物理控件声明（含窗口） | 共 3,817：入口或模板可追 2,223、选源但未追达 531、未选源 1,063。仅 `interface/*.gui` 为 1,684 / 505 / 852；`assembly` 为 539 / 26 / 0。按物理声明去重，不按控件同名去重。 |
| 桌面与模板 | 47 个入口名，计入事件变体和派生窗口后 53 个入口上下文；164 条组资产引用。78 条列表边、22 条 repeat、6 条 mount、4 条 layoutFrom（含变体）。 |
| 2,252 个已追达布局上下文 | 1,412 有外部绑定记录、964 带数据字段、541 带事件、100 带动态 sprite；可交叉。直接常量关 121，另 124 有常量关祖先；自身带非关显隐条件 424，默认 1,583。后两项不保证屏幕可见。 |
| 667 个按钮/复选框上下文 | 优先按隐藏 70、再按自身常量禁用 77、再按直接事件 497、其余 23 分类。全类型共 581 个事件字段，577 有同名动作/交互选择声明、4 待查。 |
| 1,204 个数据字段引用 | 671 有同名候选、467 为行/插值/交互动态键、66 次（61 键）未直接对上：文本 23、提示 18、帧 18、拖动 6、图标 1。未对上不等于空值，例如 `SWM_TOOLTIP_*` 还需辨别原始词条与宿主解析。 |
| GFX 与内嵌资源 | 选源 1,697、未选 339 个资源声明，非唯一名。追达的 1,148 次静态引用中，1,118 有纹理文件，16 是图表、10 是无纹理进度条，4 只在未选源找到（均隐藏）。不把图表或颜色条报成丢图。 |

`presentation/interface` 未选的 15 个普通 GUI（省略后缀）：`battleplansinterface`、`brigadeview`、`cgm`、`chat`、`convoys`、`credits`、`election`、`event_province_window`、`hoi3ledgericons`、`lendlease`、`metaserver`、`nudge`、`orders`、`settings`、`unitpanel`。另 3 个是 `presentation/decisions/assets/decision_binding.gui`、`presentation/gfx/interface/country_technology.gui`、`presentation/runtime_gui/assets/runtime_gui.gui`。这是**文件**差集，不是缺失玩法数。例如 `orders.gui` 未选，但 `assembly/statistics/military_panel.gui:45`、`:158` 及 `air_orders_panel.gui:24` 另声明了订单窗口；`unitpanel.gui` 未选不妨碍 `unitpanel.gfx` 被加载。不能据此整批注册。

## 2026-12-17 优先复查项（历史对照）

### 1. 省份天气：当时六个控件隐藏，当前已改为条件显示

- `presentation/interface/province_interface.gui:519` 起为 `day_night`、`weather_icon`、`temperature_txt`、`wind_icon`、`wind_status`、`ground_status_icon`。`assembly/province/province_display.gui:32` 起六条有效 `visibleWhen = no`，未见对应有效帧、文本或进度数据源。原 GUI 温度字面值不是模拟数据。`assembly/bindings/province/assets/view.dasset:74` 起也列 hidden，但它是 `native_province_panel` 元数据，单列为 `panel-hidden`，不据此推断桌面再次执行隐藏。
- `presentation/interface/province_interface.gfx:39`、`:54`、`:62`、`:78` 中昼夜 2 帧、天气 7 帧、地面 3 帧和风图标文件可读到路径；风条用非 `GFX_` 名 `supply_progress`，来自 `unitpanel.gfx:739` 的两份纹理，经 `desktop_unit_sprites.dasset:4` 选入。不要补造资源。
- 参考 `src/Screens/CProvinceView.cs:360` 每帧更新天气、地面、昼夜、风进度、温度五项；风图标本身为静态装饰。`lib/OpenHOI3.Interface/Screens/CProvinceViewText.cs:120` 起给出帧、冻结/泥泞优先级、昼夜、风百分比和温度，提示见 `lib/OpenHOI3.Interface/Tooltips/CProvinceViewTooltips.cs:59`，逐时数据见 `lib/OpenHOI3.Sim/Weather/CProvinceWeather.cs:29`。验收要切省、跨昼夜、改变天气并核实读数与提示；仅去掉隐藏不足。
- 天气地图是另一条链：`assembly/map/map_menubar.gui:49` → `map_menubar_actions.dasset:5` → `desktop_map.dasset:15` → `map_modes.dasset:121`。能追到模式选择、视野、地形及 `:216` 的 `dillen.supply.province.inputs.frozen` 布尔分支；`country/native/initialization/supply_network.dsource:96` 和 `common/static/definitions/supply.dstatic:29` 是泥泞/冻结初始化，不足以证明动态气象。`presentation/interface/mapitems.gfx:274` 起 14 条 weatherBillboardType（含测试和简化型）共 21 次纹理路径存在，不等于桌面已绘制。对照 `src/Map/CWeatherLayer.cs:114`、`lib/OpenHOI3.Interface/Map/CWeatherMapColours.cs:10` 分验天气图层与底色，不能由菜单可点击推断模拟或绘制完备。

### 2. 省份建筑：不要把占位图当作十个缺图

1. `common/static_content/source_layout.dsource:20` 从 `common/buildings.txt` 取定义。参考 `lib/OpenHOI3.Content/Definitions/CBuildingReader.cs:96` 与 `lib/OpenHOI3.Interface/Screens/CProvinceBuildingRows.cs:34`：先按 11 项原顺序二分再过滤；`common/buildings.txt:107` 排除 underground。左列 air_base、naval_base、coastal_fort、land_fort、anti_air；右列 radar_station、nuclear_reactor、rocket_test、industry、infra。`assembly/province/province_buildings.dasset:13` 的 10 个键、列、排序和 `GFX_provinceview_<key>` 均匹配。参考 `src/Screens/CBuildingMemberEntry.cs:25`、`CProvinceView.cs:312`。
2. `assembly/session/desktop_view.dasset:54` 是入口，`:151` 附近为查询组。`province_buildings.dasset:54` 输出 reference、sprite、column、order、enabled 及等级点字段，`:176` 投影；`assembly/session/desktop_province_columns.dasset:5` 分列，`desktop_lists.dasset:6` 的两个视图合并 `assembly/province/province_lists.dasset:4` 的 `province.view.buildings`。`assembly/session/desktop_controls.gui:51` 两列都指向 `building_member`。分列投影仅显式列 order，**集成时核实合并后的实际行**是否仍有 sprite、enabled、tooltip、等级和排队帧。
3. `presentation/interface/province_interface.gui:573` 行模板 64×22，`:582` 的 `GFX_provinceview_supply` 是静态声明。加载顺序 271 的 `assembly/bindings/province/assets/province_bindings.gui:4` 和 650 的 `assembly/province/province_display.gui:41` 都绑定 `item.sprite`、`spriteSizing = selected`，后者另给点击/提示/可用条件。`presentation/interface/province_interface.gfx:219` 起十份对应 DDS 文件头均为 36×24；`:31` 为 3 帧等级图。`Project-Dillen/tests/native_gui_binding_probe.cpp:1324` 有单模板测试，使用注入的 sprite，未在此运行，不能代替正式列表验收。
4. `assembly/province/province_actions.dasset:27`、`:44` 分左右列表处理 `province.construct`；十条分派目标与 `:61` 起程序名、`assembly/production/production_site_commands.txt:1` 起十个 id 对应，命名空间见 `production_site_layout.dsource:6`。静态对应不证明命令成功。建议分别验收有港/无港、不同控制权、零级/满级/排队时的五加五图标、点位帧、禁用提示、命中框及下单刷新；排查行裁剪而非改原生几何。

### 3. 其余有具体证据的候选

- **核心列表与旗帜**：唯一有数据却无显式模板的列表是 `province_view/claims`（`presentation/interface/province_interface.gui:429`、`assembly/province/province_display.gui:10`）。`province_queries.dasset:51` 有 cores、`province_resources.dasset:17` 有 texture，`prov_claims_entry/flag` 仅见显隐与提示，未追到列表挂接或 `item.texture` 图像绑定。旧 `view.dasset:19` 的 core_template 不等同通用 GUI 的 itemTemplate。参考 `src/Screens/CProvinceView.cs:292`。所有者/控制者旗帜有图和提示，无直接事件（`province_display.gui:7`、`desktop_controls.gui:48`）；对照参考 `CProvinceView.cs:94`、`src/CSession.cs:1551` 核验外交跳转与控制者首都定位。
- **师设计排序**：`presentation/interface/divisiondesigner_bindings.gui:81` 起 sort_off、sort_ic、sort_mp、sort_time 仍指向 `division.sort`。`assembly/production/production_builder_bindings.gui:161` 起覆盖其他列为逐列动作，`production_actions.dasset:469` 起有对应逐列定义，未匹配这四处的同名通用动作。参考 `src/Screens/CDivisionDesignerView.cs:154` 与 `lib/OpenHOI3.Interface/Screens/CBuilderLists.cs:49`；验列可用条件和双向排序，不要误用其它 builder 窗口的同名按钮。
- **设置**：`presentation/interface/settings.gui:1102` 的 menu_settings_ingame 及 settings.gfx 未选；`assembly/bindings/hud/assets/bindings.gui:63`、`:78` 明确禁用前台/游戏内设置入口，`:76` 隐藏消息设置。对照 `src/Screens/CGameOptionsWindow.cs:12`。省份另有地下组织、隐蔽行动、合作等 15 个非天气直接关闭节点（`province_display.gui:17` 起）；与参考 `CProvinceView.cs:104`、`:383`、`:404` 分项核对，非 15 个独立功能。
- **低优先资源候选**：4 次仅在未选 GFX 找到的静态引用，分别为 `assembly/map/map_menubar.gui:39` 起关掉的计划按钮和 `assembly/statistics/battle_panel.gui:21` 起由 mount 替换的左右锚点。另有 6 个已选声明的文件路径未命中：`menubar.gfx:250`、`core.gfx:425`、`domesticpanel.gfx:193`、`eu3dialog.gfx:158`、`:166`、`:175`；均非本次已追达静态引用。23 个无直接事件候选含背景按钮、旗帜等，不应批量补点击。

## 边界与集成交接

- 按 `assembly/game.dsession` 的 source/path/include/exclude 选 `.dasset`，按 `gui_source` 的 load_order、规范名及相对路径取载荷，检查原始字节 SHA-256。`entry_window` 不是桌面入口。依据 `Project-Dillen/lib/presentation/gui_asset_catalog.cpp:108`、`gui/gui_interpreter.cpp:5262`、`:5371`、`:5662`、`:6108`、`:7249`。未重算包摘要、根依赖或编译规则，若摘要不匹配仍按声明审计并列出问题。
- 轻量块解析器保留同名块、忽略注释、区分路径与大小写敏感的标识符。按绑定顺序追踪窗口、嵌套控件、slotName、变体、layoutFrom、repeat、mount 和列表模板。物理节点只数一次；上下文保留复制实例，列表模板复用不乘行数。未模拟完整解释器的局部模板优先级、独立嵌套窗口副本、运行时条件、数据合并、滚动裁剪、键鼠分发和渲染；未追达不等于废弃。显隐只识别常量与词法祖先，不跨列表传播。数据统计针对直接 source/binding 字段，不求值表达式；同名不保证作用域、时机、类型正确。纹理按资产根及 TGA→DDS 回退查路径，不解码、不检查像素。
- 验证：独立内存夹具覆盖注释/引号、括号异常、目录通配符、同名路径、slot 改名、mount、repeat 和 layoutFrom 副本隔离；物理节点、上下文、事件、数据分项与明细行数一致。未构建、未跑游戏。已有 `Project-Dillen/tests/gui_corpus_coverage_probe.cpp:1` 侧重解释器语法/标签，本脚本补充正式选源与绑定审计，不改该探针。
- 本审计自身无需 CMake、会话、包或根注册。现有省份 GUI/GFX、unitpanel.gfx、mapitems.gfx、assembly/province 与 assembly/session 已有选源；若改载荷，集成方同步对应 `gui_source.asset_digest` 与所属包摘要。新增查询注意 desktop_view 查询组；新增源层或设置窗口需再核对 include、包/根及入口，不按文件差集自动注册。
