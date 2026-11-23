# 合并轮 A：玩家操作与地图接线审计

2026-11-20 更新。**本文件是 A 工作包的实际功能矩阵，不是整轮完成报告；合并轮仍未完成。** 纠偏前主控集中回归87/87通过，world-final建立世界与只读面板／重载通过，详细日志见根游戏开发概览。用户随后要求撤掉自绘前端，直接使用已迁入的原生 `.gui/.gfx`；菜单、保存、控制台和Decision原生外壳正在替换，之前的通过不算新外壳验收。源码入口存在不证明真实输入齐全或运行成功。

路径简写：`P/`＝`Project-Dillen/`，`G/`＝`Dillen-Game/`。`C`＝原生 Context Program 声明，`E`＝已声明 Effect 运算符；二者都不自动等于正式玩家按钮。

## 1. 共同入口与当前界面边界

### 同日省份与选国接线增量

- 原生单人入口现接 `lobby.gui`、`temp_frontend.gfx`、`common/bookmarks.txt`，书签决定日期和推荐国家；地图选国读取省份所有者，不用控制者代替。预览不初始化玩家、不推进时间；Play在同一会话提交玩家归属，不重新造世界。CLI仍允许显式日期／国家。
- 书签背景和选中帧、国旗／蒙版／框及原FX状态、CSV标题和说明按原声明使用；未接CGM、多人、独立场景、存档浏览、胜利条件和元首展示，不把这些控件当作已执行。超长书签说明的完整滚动仍待接。
- 省份 `adj` 为可点击／滚轮的真实邻接省份，`claims` 为核心国旗，所有者与不同控制者分别绘制。建筑已建绿色标记、未建隐藏标记露出底板黑槽，按参考分支修正；保留36×24原图与原行距，列序由原生显示声明指定。通行类别没有值时不伪造绿色通行图。
- 输入约定以最新用户要求为准：**中键旋转／拖动，右键不旋转**；不改成熟相机算法和地图几何。新省份专图已按权威源ID绑定原`terrain`槽位；无专图时读取`province.terrain`并由原GFX选图。来源与资源缺口见 `NATIVE_PROVINCE_AND_START_REFERENCE.md`、`NATIVE_TERRAIN_AUTHORITY.md`。本节源码增量的验收结果以游戏开发概览新增报告为准，不复用前版18/18。
- 同日后续：邻接图标按原生GFX类型和已校验来源接线，tooltip复用原ToolTip模板及CSV；顶部国旗读取玩家tag而非被查看省份。省名使用原`tahoma_60/Arial45chi`，字号按反馈提高到24逻辑像素，展开后按时间淡入淡出。窗口缩放统一比例，富余区域由原GUI锚点布局；地图输入约定不变。详见`NATIVE_LABELS_ADJACENCY_TOPBAR.md`，本批测试结果另记开发概览。

- 权威读取：`KernelRuntime::Query()` → `GuiQueryPublisher::Bind/Publish` → `GuiDataRegistry`，代码在 `P/src/adapter/interaction/gui_query_publisher.hpp:16`；`P/apps/native_world_inspector.hpp:39` 的 `DeclaredReading` 复用 `CompileQueryBinding/EvaluateQueryBinding`，`Field/Describe` 是快照检查读取，不是各业务窗口的列表绑定。
- 权威提交：`P/src/runtime/kernel_runtime.hpp:70` 的 `ApplyContextProgram(program, entry, arguments, tick, policy)`，对应 `CheckContextProgram/QueryContextPredicate`；待选使用 `ApplyContextCall(sequence, entry, policy)`。主体、角色、选项身份必须显式传入并重验，不能直接把调试文本执行器当玩家权限入口。
- Event/Decision桥：`P/src/adapter/interaction/native_interaction_panel.hpp:34` 的 `Open/Refresh/Submit`。旧宿主 `P/apps/event_test/main.cpp` 的 `ApplyMilitaryCommand` 调用冻结命令；`ApplyCountryEffect` 则先编译任意文本再调用 `ApplySemanticTransaction`，**后者不是已经完成的正式生产／科研操作API**。
- 当前正式宿主 `P/apps/game/frontend.hpp` 绑定原生 `topbar`、`country_selection_panel`、`menu`、`DefaultConfirm`、`console_wnd`，不再加载 `DillenStart/Status/Selection/Overwrite/Console`。Decision直接使用 `country_diplomacy/decisions_listbox/diplomatic_decision_entry`，自绘壳已删除；省份／Decision输出、Event缓存及地图文字仍进入同一渲染器。`presentation_sources.hpp`精确挂载原始GUI/GFX与独立绑定声明。外交顶栏进入既有Decision，其他 `panel.*` 业务仍待接线，不把完整原生面板的背景画出来当成业务完成。
- 声明 metadata 已由主控修正；本次不改资产、包或摘要。该修正不等于所有资源及加载链已通过最终验收，结果仍以本批集中报告为准。
- 线程与播放状态：`main.cpp::Poll` 在 `operation_.get()` 后发布状态并推迟 `nextTick_`，先处理待选和重建面板／Event／布局，再启动下一 tick；Busy 期间不读取可变面板，绘制使用缓存。Event／Decision 正常提交拒绝返回原因消息，不再抛异常触发暂停；真正异常仍保留错误处理，不与正常资格拒绝混用。这些是当前源码修正，不是本批时序回归已通过。

## 2. 主面板功能矩阵

| 面板／布局（`G/presentation/interface/`，另注除外） | 已有权威读取／具体执行来源 | 当前正式GUI接线事实 | 本轮仍需／前移依赖 |
| --- | --- | --- | --- |
| 菜单、日期／玩家、暂停速度、存读档；`presentation/player/assets/shell.gui` | `P/apps/game/main.cpp::Start/Step/Save/Handle`；复用 `AdvanceWorldClock`、`RuntimePersistenceService` | 异步建局／操作及菜单已接；存读档要求先有同版本会话。既有存档先显示覆盖确认，可取消；确认路径必须匹配，写入临时文件后原子替换，失败不以新文件覆盖旧档。存读档的显式暂停与 Event 待选不自动暂停是不同规则 | 窗口响应、确认／取消／失败保护、正式保存流程、持续计时及恢复一致性仍待最终集中验收；不把已有 `VerifyReady` 函数当已运行结果 |
| 顶栏／通知；`topbar.gui`、`alerts.gui`、`alerts.gfx` | `player_values.dasset` 读取库存、不满度、凝聚力、IC、外交／间谍池、军官比例及完工队列；到期待选来自 Runtime | 14项读数使用类型化Query与可用性；原告警图集、位置、悬停说明和点击诊断已接。`leadership_number` 是军官比例；无缺失补零。IC区分当前已接机制实算与完整来源；首次货币／燃料初始化、外交初值和政治池有条件日更新已挂载 | 完整IC来源、supplies开局分配、间谍初值／派出及领导力有效输入仍有缺口；通知点击目前定位控制台诊断，内部面板的正式跳转留后续。当前窗口与集中测试结果见游戏开发概览，不把声明入口当全部经济机制完成 |
| 国家／省份；`province_interface.gui` | `P/apps/game/province_panel.hpp` 的 `PlayerProvincePanel` 经声明式 TypedQuery／`GuiQueryPublisher` 读取所选省份，独立读取所有权、控制权、核心、建筑与基础值；国家检查仍复用 `NativeWorldInspector::Describe` | 地图拾取已接正式原生省份只读面板，经 `ResolveWidgets/BuildTextCommands` 进入前端；不再仅有 `DillenSelection` 文本。所有权／控制权缺失分别诊断，不互相推断；国家检查文本不等于完整国家操作面板 | 只读不等于建设、控制权修改或其他省份命令已接。未覆盖的正式字段／列表、建设参数与资格／提交反馈、完整国家操作仍保留；不得混淆所有权／控制权。R14-02/03 |
| 生产／建设／部署；`country_production.gui`、`brigaderbuilder.gui`、`airbuilder.gui`、`shipbuilder.gui` | Query源 `dillen.country.projects.production/completed`；E：`G/events/source_layout.dsource:311` 起的 `production_share/queue_building/queue_building_at/cancel_project`；`G/units/native/production.dsource` 的 `queue_unit/queue_reserve/queue_military_request/cancel_production/deploy_building/deploy_unit`；C：`dillen.production::convoy_batch/escort_batch`（`production.txt:1`，选项 `apply`） | `panel.prod` 未展开；不存在已核实的正式队列选择、参数输入与部署控件链 | 队列身份、类型／省份参数、资格、付款、取消／完工／部署实际闭环；改装见 `refit.dsource` 的 `dillen.military.refit::submit` 及 E `cancel_refit/deploy_refit`。R14-01/02/03 |
| 科研；`country_technology.gui` | Query源 `projects.research/levels/research_progress/knowledge`；E：`G/events/source_layout.dsource:324` 的 `research_allocation`、`:440` 的 `queue_research`、`:474` 的 `cancel_project` | `panel.tech` 未展开；上述E曾由调试宿主编译调用，不等于正式选研按钮 | 科技列表、allow资格／年份／进度读数、明确参数与命令提交；不前移R14-14自主选研 |
| 政治／任职／法律；`country_politics.gui` | `NativeWorldInspector::Describe` 可读 `dillen.country.government`、`laws.selected` 和既有任职关系；原生静态资料／历史已是读取来源 | `panel.politics` 未展开；本审计未核实到完整部长／法律变更的玩家命令链 | 不把初始化或直接改关系当政治操作；只补既定玩法的资格、成本、任职／修正联动，规则不足时具名确认 |
| 部队／编制／战斗；`unitpanel.gui`、`single_unitpanel.gui`、`oobbrowser.gui`、`orders.gui`、`combat.gui` | C：`dillen.force.movement::move/halt`（`G/units/native/movement.dsource:5,53`）；`dillen.force.commands::reparent`（`commands.dsource:7`）；`dillen.commander.assignment::assign`、`dismissal::dismiss`、`rank::promote/demote`（`commanders.dsource:12`）；`dillen.combat::land`（`combat.dsource:3`） | 无正式单位列表／军牌→选择→命令→战斗反馈链；不是没有命令源码 | 主体为部队；行军需 `actor/destination`，改编需 `actor/parent`，任职需 `actor/commander`，陆战需 `actor/enemy/world`；状态及2D军牌必须同一快照。R14-01/04/06 |
| 海空任务／运输／船队；`orders.gui`、`convoys.gui` | C：`dillen.force.missions::{naval,air}_{move,rebase,return}`、`naval_transport/air_transport`（`G/units/native/missions.txt:1`）；`dillen.force.transport::embark/disembark`（`transport.dsource:4`，部队＋`actor/carrier`）；`dillen.country.convoys::create/allocate/cancel/configure`（`convoys.txt:1`，角色见 `convoys.dsource:133`） | 未挂正式任务目标、运力／库存、路线与分配控件 | 真实修正、承运者、补给、付款／流转、抵达和后继任务，不能以手填回执替代。R14-02～05 |
| 外交／贸易／租借；`country_diplomacy.gui`、`lendlease.gui` | C：`dillen.diplomacy.passage::grant/revoke`（`G/diplomacy/native/passage_commands.dsource:2`，主体授权国＋`recipient`）；`dillen.war.commands::join_attacker/join_defender/leave/peace`（`commands.dsource:6`，主体战争＋`participant`，和平为既有无领土让步入口） | `panel.diplo` 未展开；不能把这些有限命令当完整宣战／和平／贸易机制 | 提议与被动答复、附庸、吞并／流亡、阵营、跨国偿付／运输、conquer闭包仍需实际执行；自主提议留R14-15。R14-08～12及03 |
| 情报／占领；`country_espionage.gui` | C：`dillen.underground::initialize_revolt/initialize_spread/set_revolt/set_spread`（`G/country/native/occupation_intelligence_underground.dsource:7`，省份＋`sponsor`）；只读条件 `dillen.intelligence.sea::known_presence/full_observation`（`occupation_intelligence_sea.dsource:5`） | `panel.intelligence` 未展开；地下抵抗入口不是完整间谍任务系统，海区条件不是完整观察生产者 | 既定情报操作Query／命令、雷达／共享情报输入和统一可见性；R14-06/07 |
| 战区／统计；`country_theatres.gui`、`stratwarfaremanager.gui`、`hoi3ledgericons.gui` | 战斗／战略记录来源在 `G/units/native/battle_history.*`、`battle_statistics.*`、`strategic.*`；`strategic.txt:2` 的 `record/refresh` 属统计入口，不等于损失生产者 | `panel.theatre/statistics` 未展开；图标资源不是统计表 | 正式编制／记录列表、真实战损／七日汇总和选择反馈；R14-04/05，AI战略规划仍留R14-16 |
| Event；`eventwindow.gui` | `NativeInteractionPanel`；`dillen.events::<id>`；正式 host 的 `PresentPending/OpenEvent` 和 `event.choose` | 当前玩家的到期待选已接原生 Event 展示，不再仅依赖控制台；待选、打开／选择及正常拒绝不自动改变时间播放状态，提交前仍重验。模板按玩家 tag 选择，完整专属优先，显式 `temp_generic/GFX_bg_event_generic` 复用 `bg_event_5.dds`；显式资源损坏仍失败，不暗退 CHI | 当前宿主 Event 入口仍要求国家主体；完整通知、其他主体场景、来源／后继调用及选择—更新—重载闭环仍需覆盖和最终验收。未知 Effect 严格拒绝，不能将接入待选等同 conquer 闭包或任意事件已完成。R14-12 |
| Decision；`country_diplomacy.gui` 的 `country_diplomacy/decisions_listbox/diplomatic_decision_entry` | `PlayerDecisionPanel` 复用 `NativeInteractionPanel`、CSV 与冻结 `dillen.decisions::<id>`，布局声明双条件提交重验 | 外交顶栏进入原生外交窗口，决议仅使用原有列表和行按钮；保留原坐标／边距／行距，按当前玩家查询potential／allow，提交仍重验。支持列表滚轮；信息按钮的完整诊断暂送控制台，不另造详情窗。未绑定、查询故障和缺文本保留诊断，不伪造可执行 | 原生滚动条拖动、完整tooltip和外交其余操作尚未接通；不把新外壳等同完整外交或任意Decision成功。未知业务继续严格拒绝。R14-12 |

## 3. 地图图层：区分缺文件、缺来源、缺接线

| 图层 | 已有实证 | 真正缺口／依赖 |
| --- | --- | --- |
| 材质、河流、三级边界、地图模式 | `P/apps/native_map_view.hpp` 已抽取成熟资产装配并随快照刷新owner分组；声明模式在 `G/presentation/hoi3_1936/assets/map_modes.dasset:12`，目前为 `political/terrain` | 当前未找到 `map_land_coverage_raster` 的 `.dasset` 声明；不能宣称完整岸线覆盖已装配。尚缺独立控制／占领等模式声明和对应投影；未运行视觉／性能验收 |
| Fog／玩家可见性 | `P/src/presentation/gl/map_renderer.hpp:180` 有 `SetProvinceEnvironment/SetMapVisibilityRaster`；已有 `dillen.force.intelligence.observations`、`dillen.map.intelligence.radar` 和陆海观察条件 | 不是缺一张fog纹理：缺完整海区／雷达／共享观察生产及玩家视角投影，当前共享地图未调用上述上传接口；军牌、拾取、提示、列表还须共同过滤。R14-07，不能全可见冒充完成 |
| Weather | `G/presentation/interface/mapitems.gfx:274` 起的weather声明；引用的15个不同天气纹理路径均存在于 `gfx/mapitems/weather`；`gfx/FX/weather_billboard.fx` 存在，用户已授权复用旧素材 | 缺接入本会话的权威天气状态／更新源、状态到资源绑定及正确混合／遮挡／缩放绘制链；不能将静态材质阴影或战斗基础修正当真实天气，也不能恢复旧矩形方案 |
| Labels | `G/map/source/positions.txt:57` 有 `text_position/text_rotation`；CSV和 `presentation/fonts` 字体资产存在。`G/presentation/map_labels` 已挂载；`P/apps/game/map_labels.hpp` 的 `NativeMapLabels` 经 `Bind/Refresh` 缓存权威查询，`main.cpp::Draw` 已消费 `BuildText`，将省份 labels 接入地图绘制 | 省份名称／位置／字体声明及投影消费者已接，不再列为完全缺接线；最终视觉、缩放／遮挡／避让与快照一致性仍待验收。国家／地区等完整文字层仍未完成，`G/common/txet_type.txt:5` 起五项空类型仍为待定义，不能用省份消费者冒充全部文字层 |
| 2D counters | `G/presentation/interface/counters.gfx` 有256个不同纹理引用路径；权威来源已有 `dillen.force.location`、`force_parent`、国家／叛军归属及 `force.node/movement/military` | 缺单位类型→军牌资源绑定、世界投影、叠放／多选、命令目标及可见性过滤；原4处缺失引用已按下表授权修正。既有 `unit_counter.dds` 不等于地图军牌链已接通。R14-01/04/07 |
| 场景对象、路径／战斗反馈 | `positions.txt` 有建筑位置；`mapitems.gfx` 有对象资源；权威行军有 `movement.route/remaining/progress`，战斗有记录来源 | 当前 `NativeMapView` 尚无这些对象／命令图层消费者；需绑定真实状态和地图坐标，不把静态摆件当权威建筑。R14-01/04/05，不新增3D部队要求 |

军牌先前缺文件的处理（相对 `G/presentation/`；不等于军牌图层已实现）：

| 引用位置 `interface/counters.gfx` | 当前处理 |
| --- | --- |
| 476 | 已检查384×64六帧DDS并按授权改为`counterarmysize.dds` |
| 1360 | 原Sprite身份保留，按用户选择显式引用`counters/alpine_artillery_brigade.dds` |
| 1368 | 同上，引用`mapcounters/alpine_artillery_brigade.dds` |
| 1375 | 同上，引用`smallcounters/alpine_artillery_brigade.dds` |

## 4. 本审计留下的接线门禁

- **资源初值：** 规则已确定为可追溯开局产出×30、显式历史优先、无法计算保留缺口。本次工作树已出现 `G/country/native/initialization/resource_stockpiles.txt/.dsource`，不能仍写成“没有任何实现”；但仅凭新增声明不能确认启动调用、国家产量生产者、输入覆盖和重载一次性语义已通过。supplies／fuel／money仍须有真实国家开局产量，不取库存或运输回执代替。
- **执行前移：** 按 `README.md` §4沿用R14-01～12身份补本表必要执行依赖；R14-13～17自主AI仍留第十四轮。既有源码入口若缺真实输入，记录具体源／字段，不把永久禁用按钮当交付。
- **绑定收口：** 每个待接面板须补明确的Query、主体／角色／选项或项目ID、资格、提交结果和来源诊断；`panel.*`提示、Inspector文本与任意Effect控制台均不能替代。`main.cpp::Localize`目前仅查CSV和展开换行，动态 `$...$` 上下文替换仍不能视为完成。
- **集中验收状态：** 纠偏前87/87与world-final通过；原生菜单纠偏批最终17/17、5.90秒及`native-final2-world`只读窗口通过。用户反馈后另修宿主拖动像素单位、建筑动态Sprite尺寸，集中18/18、12.16秒通过；真实世界窗口检查及系统鼠标拖动验证通过，证据单列`round12-13-map-province-final-world.log/.err`及根游戏开发概览。以上均为历史批次；新专图／字号调整的19/19和真实窗口证据单列最新报告。旧通过数不冒充新版本完整验收，矩阵中的未实现操作、资源／状态来源、渲染层与前移依赖全部保留。
- **不扩大范围：** 教育／大学／议会等草案仍按既定规则另列待定义；此处不新增机制、不推定缺失规则、不安排额外探针。后续集中验收才能将本表“源码已有／待接”升级为通过。
