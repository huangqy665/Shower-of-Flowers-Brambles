# 从 OpenHOI3 到 Dillen：合并轮剩余接线提案

2026-11-27。**本次只修外交阵营徽记。下文是接线提案，不是已实现清单。** 对照的是仓库内 `OpenHOI3-main/` 的源码和测试用例，未构建或运行该引擎。TFH 交叉证据来自 `hoi3_code/world_construction_2026-10-15/` 的 phase_05～07，不是此次进程实测。下文 `Sim/` 指 OpenHOI3 的 `lib/OpenHOI3.Sim/`，`Tests/` 指 `tests/OpenHOI3.Tests/`。

## 一、为什么画出了错图

- 原生 `country_diplomacy.gui` 的阵营成员栏用 `faction_symbol_button → GFX_icon_factions`；选中国家的信息栏用 `faction_symbol_icon → GFX_icon_factions_small`。顶部三个筛选按钮、成员国旗和本地化名称都不是这张图。参考的 `src/Screens/CFactionBox.cs:38` 也只是给按钮指定意识形态组的图集帧，没有自行绘制徽记。
- 原 GFX 指向确实存在的 `gfx/test/factions.tga`，正是截图里的占位图。参考的 `lib/OpenHOI3.Content/CDirectorySettings.cs:305` 对小写 `.tga` 先找同名 DDS；`Tests/Content/DirectoryLayeringTests.cs:116` 专门测试两者并存而图案不同。Dillen 的 `Project-Dillen/src/presentation/gui/gui_interpreter.cpp:6758` 则在原文件存在时直接返回。这里 `gfx/test/factions.dds` 与 `gfx/interface/factions.dds` 的 SHA-256 完全一致。本次让两个 GFX 直接引用正式大小 DDS，没有改 GUI 位置、字体、帧序、全局资源优先级。
- 内容目录的 `presentation/interface/*.gfx` 还引用两组同名双格式资源：`divdesigner_listbutton2`、`select_ship_button`。接入对应窗口时比图；若需要复用参考查找策略，建议由采用它的原生 GUI 包显式声明，不改变所有 Dillen 自定义包、字体或地图的优先级。
- 阵营栏另有**数据**缺口：Dillen 的 `presentation/player_decisions/assets/decision_panel.gui` 关闭了 `victory_progress`，当前成员按 tag 排。参考 `Sim/Wars/CFactionProgress.cs:17` 按**省份控制国**所属阵营汇总胜利点、以全图胜利点为分母；`Sim/Countries/CCountryLists.cs:201` 按已有阵营席位稳定排序。建议用已知席位、阵营和胜利点生产 Query 再显示；别以成员数冒充胜利进度，或以字母序推断领袖。

## 二、外交先接什么

| 顺序 | Dillen 的生产者和消费者 | 参考规则和验收门槛 |
| --- | --- | --- |
| ① 共用派遣时钟 | 复用 `dillen.diplomacy.dispatch_pair/dispatch_window`；同一个权威写入者覆盖已开放的发单入口，A→B 与 B→A 分开。白和和其他动作读同一时钟。 | `Sim/Commands/COfferCommand.cs:25` 区分发单与答复；`Sim/Agreements/COfferRules.cs:379` 用有方向的截止时刻。普通发单于 H 写 H+168，**H+168 仍在途，H+169 才可发**。区分“发起时检查在途”与“本动作产生在途”：例如召盟会检查却不延长。验重复发、反向发、截止时刻存读。 |
| ② 补外交点与双边读数 | 顶栏、排序、提议资格读同一套库存及 Query。复用 `Dillen-Game/country/native/initialization/political_pools.dsource`；关系 R、威胁 T 都标明观察者、对象和来源。 | `Sim/Economy/CLeadership.cs:128` 取已算出的基础 IC 整除 5，不是修正后总 IC；先查 `CIndustrialCapacity.cs:66` 的受控省贡献与基础项。Dillen 本次 USA 明报 `missing_base_ic`。关系历史只写一向；普通对称变更以一侧旧值加差、截到 [−200,200] 后把**相同结果**写两侧，不是两边各加一次（`Sim/Diplomacy/CRelations.cs:32`；phase_06/diplomacy_alignment_trade.txt 第一节）。T 来自已提交的全局或按地理传播的行为（`Sim/Diplomacy/CThreat.cs:44,81`）。外交距离取两国**实际首都**所在省的包围盒中心，东西回绕，取整见 `Sim/Ai/CStrategyFigures.cs:149`、`Sim/Provinces/CMapDistance.cs:14`；不能拿行军路线或阵营三角坐标代替。 |
| ③ 三种普通提议的收件答复 | 先请求通行，再 NAP、缔盟；继续复用 `dillen.diplomacy.offer::respond` 和当前已证国别特例。只处理收到玩家提议后的答复，不前移 AI 自主发起外交。 | 原生 `Dillen-Game/scripts/ai_diplomacy.lua:545` 的请求通行不依赖战略友好 F、敌意 A；另两种需独立 F/A 列表，不能以 R 的正负替代。`Sim/Ai/CStrategyFriends.cs:13`、`CStrategyAntagonism.cs:14`、`CStrategyList.cs:83` 表明最高超过 400 时等比缩整表。数据完整才按各自脚本评分：≤30 拒绝，否则收件方随机流抽 [0,99]，严格小于得分才接受（`Sim/Agreements/CPactPasses.cs:133`；phase_07/military_ai_scoring.txt）。缺输入不抽签、不重复扣费、不替玩家作答；验 30/31 临界值、存读及拒绝通行只退原费一次。 |
| ④ 先限定白和，再一般和约与宣战 | 保留 `diplomacy/white_peace_interface.md` 的 `terms/propose/respond`，行键是 offer ID。投影日期内的战争目标：6 个原文有 `war_goal`，`Dillen-Game/history/wars/source_layout.dsource` 尚未导入，不能当作空目标。 | `Sim/Wars/CPeace.cs:37,77,140` 将谈判权限、双方让步表、接受后的结算分开。一攻一守且已核实无让步时，验“拒绝仍交战；再提议并接受，归还互占控制，第三方和其他战争不变”。一般和约另验代表权及所有权让步；不复用整场 `war::peace`。宣战是直接命令，不等对手接受；现有 `settlement::declare_conquer` 是受限子集，按 `Sim/Wars/CDeclarations.cs:27,113` 补 CB、NAP、资格与参战后果。投降执行 conquer 事件链又是另一入口。 |
| ⑤ 带条款贸易 | 提议固定双方及双向七项货物；接受事务为该笔原单创建唯一执行路线，不按国家对猜路线。核实当日陆路、库存及信用后，才由发起侧调用已有内部 `settlement::settle_land_cash_day`；日结不接 GUI。 | `Sim/Trade/CTradeTerms.cs:33`、`CTradeRoutes.cs:23,90,143`、`Tests/Sim/TradeTests.cs:138,167,261` 区分成交、逐日交割和失效。先验陆路：拒绝不建路线、接受不预扣一天、同日只结一次、最后一项缺货整笔不动、读档不重扣。海运、赊欠及租借另验载运能力和债务账；不按陆路现货成交。 |

**① 的启动规则。** 建议以权威导入完成时的派遣记录作为基线，纳入所有已开放派遣入口的后续变更。只有这样才能证明某方向“从未发过”或“已过期”。由权威侧按需创建唯一 channel，核实到当前时刻；发单与更新截止时间在同一事务。不在每帧物化全部国家对，不用“本窗口没看到 pending”、默认 0 或空角色充当凭据。旧档或来源不全仍禁发。这个改动不必等所有 AI 分数都具备。

**已确认的规则与剩余接线：**

1. **已确认：明确写出的历史关系 0 必须保留。** 按日期和方向选定的历史记录存在，就用其值并保留来源；只有该方向确无记录，才可使用已声明的开局公式。例如 A→B 明写 0、B→A 未写：前者不能被兜底覆盖，后者也不能从前者复制出一个 0。合法的后续外交变更仍可改变关系。参考 `CRelations.SetAtStart` 按“值等于 0”补写的做法不采用；缺省公式仍是同目录 `DIPLOMACY_SCORE_PROPOSAL.md` 的提案。
2. **已确认：提议一旦超时，不进入结算。** 入队后恰好 96 游戏小时仍可答复；超过 96 小时立即禁止接受、拒绝、退款和答复掷值，每日清理登记超时。发件时扣费不回滚，过期不是对方拒绝。这与同一方向的 168 小时派遣间隔是两个独立门禁。参考 `CPactPasses.cs:206`。
3. 阵营邀请／影响、保证独立／禁运、召盟、远征、许可／科技共享应分成单方动作、双边答复、带资产或目标的动作。按 `lib/OpenHOI3.Interface/Screens/CDiplomacyActions.cs:28,178` 核对“是否出现/可点”，按 `Sim/Agreements/CPacts.cs:17` 核对“何时改世界”。例如保证独立发出即生效，不能套用缔盟答复；许可还需要资金及实际生产订单。没有对应命令、条款或生产者时，不由 GUI 代做。

## 三、放回既定工程顺序

| 阶段 | 实施边界 | 算完成的条件 |
| --- | --- | --- |
| 顶栏与通知 → 列表交互 | 同一发布快照供顶栏、胜利点、外交排序、收件及回执使用。原生滚动条、tooltip、CSV 不重画。参考 `src/Screens/CFactionBox.cs:71`、`Tests/Interface/DiplomacyScreenTests.cs:114`。 | 数值可追到生产者；已知零、未知、不可见分开；重排后仍选原实体，一笔回执只通知一次。 |
| 统一玩家可见性 | 情报按观察者查，参照 `Sim/Intelligence/CProvinceIntel.cs:35`。地图 2D 军牌、指挥链、名册和统计复用同一观察结果；参考 `src/Map/CUnitCounters.cs:363`、`lib/OpenHOI3.Interface/Screens/COutlinerContents.cs:22`。 | 两个玩家对同一实体可见数据可以不同；不能从隐藏行的点击区或提示漏出情报。公开地名不受敌我筛选。 |
| 正式操作 → 内部 GUI | 玩家按钮只提交已冻结身份、角色和条款，复用原生命令。之后按 `OPERATIONS.md` 的面板矩阵接生产、科研、政治、情报、战区和统计；参考 `Sim/Construction/CBuildQueue.cs:339`、`Sim/Research/CResearch.cs:19` 及 `src/Screens/` 下对应的 View，不移植 Godot 排版、Lua ABI 或第二套世界。 | 主菜单手动选国 → 原生控件 → 预览/取消或确认 → 提交重验 → 权威变化 → 读档一致。战区与统计从真实记录读；窗口出现、空表和无资格门禁都不能代替成功结算。 |

**各内部窗口的第一条可操作路径**（不是本批改动）：

- **生产和科研：** `country_production.gui`、`country_technology.gui` 的列表读已有的 `projects.production/completed`、`research/levels/research_progress`；把“入队 → 取消或投入一天 → 完工／升一级”接到已有 `queue_building_at`、`queue_research` 等声明。参考 `Sim/Construction/CBuildQueue.cs:339`、`Sim/Research/CResearch.cs:241`。部署另外需要真实地点和单位，不因队列为空而伪造示例项目。
- **政治和情报：** `country_politics.gui` 的现任、候选和法律来自实际任职边、静态人物与当前法律；变更须有正式换任／换法命令，不能直接写展示表。情报窗口先接“观察国 → 目标国 → 可见情报／可用间谍”；缺少间谍池不是可派 0 人的充分证明。对照 `src/Screens/CPoliticsView.cs:230`、`CEspionageView.cs` 和 `Sim/Intelligence/CProvinceIntel.cs:35`。
- **战区、编制和统计：** 军牌、OOB 行及战区列表以同一受观察的单位 ID 选中，命令复用既有行军／编制入口。统计栏订阅已提交的战斗与战略记录，区分“已观察为零”“未采集”；不从画面上的军牌数反推战损。参考 `src/Screens/CTheatreView.cs`、`CLedgerView.cs` 及 `Sim/Statistics/CStatisticSeries.cs`。相同存档下换玩家观察，操作主体和可见字段应分别正确。

只前移玩家操作直接依赖的状态和命令。自主经济／外交／军事 AI、尚缺的吞并／流亡、完整海运与 conquer 等继续按已登记的第十四轮分项验收。下一批用同一正式游戏、至少八国核对，分别报告“无资格被挡”“成功发出”“对方接受并结算”，不把三者混成一项通过。
