# 取消装配层后的专语职责盘点

> **历史差距清单，非当前待办。** §8、§9 记录后续批次；原 `apps/` 路径用于追溯职责，不再是构建入口。现行实现见[声明式装配](DECLARATIVE_ASSEMBLY.md)和[游戏会话](../../Dillen-Game/assembly/README.md)，验收状态见[接入进度记录表](../../Project-Dillen游戏原生内容接入进度记录表.md)。

日期：2026-12-03。代码基点：`aa0e62339` 加当前工作树。性质：第一步静态审查，不是实现完成报告或运行验收报告。

更新：第 1～7 节保留盘点时状态；本日后续通用接口补齐及实际验收见第 8 节，不再将已完成接口列为待建。

## 1. 结论与边界

当前主要问题不是游戏计算无法用专语表达，而是**声明、权威执行、GUI 输入输出之间仍依赖旧装配代码连接**。其中还有一部分游戏计算停留在旧 C++ 中，不能把这些函数原样移入 `src` 或 `lib` 后就称为完成迁移。

本次按四类登记：

- **A：可直接迁移**——现有 Scope、表达式、Trigger、Effect、Query 能表达，补写内容即可。
- **B：已有声明或设施，尚无完整通用消费链**——接回通用宿主／展示适配器，不重建解释器。
- **C：已定位的通用接口缺口**——只补调用、发布或控件接口；不得加国家、资源、战争等业务分支。
- **D：原实现也未闭合或资料缺失**——是玩法／语料缺口，不能算“恢复原装配功能”，也不能据此扩建 Kernel。

旧实现参考的是仓库根目录仍保留的 `apps/`，不是恢复已取消的 `Project-Dillen/apps`。当前 `Project-Dillen/CMakeLists.txt:46` 接入 `lib`、`src` 和测试，没有恢复这些旧游戏程序。本报告不把旧窗口、旧日志或旧测试数字当作新架构已经通过的结果。

OpenHOI3 的 `Content`、`Sim`、`Interface` 分别用于核对输入解释、规则计算、交互展示。借鉴其规则和职责划分，不引入其 C#／Godot 装配结构。与已确认 Dillen 规则冲突时仍以 Dillen 规则为准。

## 2. 已有能力：不再列为待建底座

| 能力 | 当前证据 | 本轮判断 |
| --- | --- | --- |
| 单一语法入口及前端／连接器边界 | `Project-Dillen/src/parser/frontend/language_document.hpp:16`；`Project-Dillen/src/parser/connector/language_connector.hpp:11` | 继续使用共享 SourceBuffer 和现有绑定流程，不新增游戏解析器。 |
| 类型化计算、集合、聚合、图查询、动态读取定义 | `Project-Dillen/src/kernel/algorithm_semantic_ir.hpp:56`；`Project-Dillen/src/kernel/query_binding.hpp:48` | 已有 Object/List、动态键、整数取整、聚合、图距离、DefinitionFields 等；不能把生产公式、胜利点计算再次称为缺算术底座。 |
| 共享模板、参数表达式、通用效果和调用 | `Project-Dillen/src/kernel/algorithm_semantic_ir.hpp:408`；`Project-Dillen/src/kernel/algorithm_semantic_ir.hpp:521` | 内部模板与调用已存在。后文 C2 是对外输入接口不完整，不是要求重做模板系统。 |
| 准备结果复用、日期世界初始化、延迟完成初始化 | `Project-Dillen/src/host/standalone_session.hpp:119` | `Prepare`、`StartPrepared`、`FinishInitialization` 已存在；书签切换不应重新发明一套解析缓存或会话。 |
| 初始程序及其顺序 | `Dillen-Game/country/native/rulesets/native_world.druleset:321` | 历史、生命周期、科技、资源、补给、政治等初始程序已经声明；不是缺一个全新的初始化图系统。 |
| 本地 GUI 状态、列表草案及拖动值 | `Project-Dillen/lib/presentation/gui/gui_declarative_data.cpp:680` | 已有选择、设值、拖动、切换、复制／更新／删除列表项。不能把整个 UI 状态机和列表交互都报成未实现。 |
| 原生交互资格与提交适配 | `Project-Dillen/lib/interaction/native_interaction_panel.hpp:16` | 已有 Open、Refresh、Submit、选项发布；缺的是内容驱动的发现、角色绑定和窗口路由，不是重建 Event／Decision 执行器。 |
| 可配置的非图形宿主 | `Project-Dillen/src/host/standalone_main.cpp:126` | CLI 已可指定 source、root、extension；不能说引擎只能加载一个写死规则集。缺口在完整图形会话装配的声明消费。 |

## 3. 已定位的跨模块缺口

### C1／B1：从内容声明到完整会话生命周期

**旧职责**：`apps/native_world_session.hpp:69` 列源目录、优先级、筛选与根规则集；`:11` 组装时钟字段；`:24` 选择玩家初始化程序。`apps/game/player_start.hpp:24` 解释书签及国家目录；`apps/game/main.cpp:3205` 处理开始、返回、暂停、步进、保存等动作。

**现有基础**：`StandaloneSessionConfig` 已接受这些配置，`start_catalog.dasset` 已声明书签路径、国家路径及预览截止程序：`Dillen-Game/presentation/player_start/assets/start_catalog.dasset:1`。

**尚缺职责**：尚未找到取代上述 C++ 装配的完整声明消费链，覆盖源层选择、时钟绑定、玩家／选中主体绑定、界面阶段转换和宿主操作。一个可读取任意 properties 的资产不等于这些 properties 已被执行。

**最小处理**：将既有配置的内容身份写入显式声明，由通用宿主读取；复用现有 Prepare／StartPrepared。开始、保存、载入、暂停等是通用宿主操作，具体何时调用、传哪个程序／角色由内容决定。不要另建游戏应用层，不重写历史初始化，不把书签切换当作修改同一个试玩世界后的增量补丁。

**完成判据**：同一宿主二进制更换声明即可更换根规则集、源层和入口；主菜单前完成可共享准备，切换日期重建该日期所需状态而复用不可变准备结果；没有国家类型／时钟字段名分支。

### C2：冻结程序的外部类型化值参数

**旧职责**：`apps/game/economy_panels.hpp:1748` 按操作和输入值缓存、特化交易；`:1756` 执行，并为 `deploy_unit` 专门补世界角色。`apps/game/economy_production.hpp:1010` 还把锁定操作和分配操作拼成新 IR 后 Resolve／Apply。

**直接证据**：`Project-Dillen/src/kernel/context_program.hpp:19` 的对外声明与 `Project-Dillen/src/runtime/semantic_algorithm_executor.hpp:75` 的调用参数没有独立的类型化值参数表；后者是 subject 加引用角色集合。已有底层 Value subject 和模板参数表达式，不等于 GUI 已有受声明约束的数值／结构参数入口。

**尚缺职责**：玩家填写的数量、滑块值、型号组合、报价条款，不能通过当前完整的声明链直接作为参数调用一次冻结的模板。旧路径靠界面特化程序补上这件事。

**最小处理**：优先复用现有参数帧／类型系统，把外部值输入接到已经冻结的程序；声明参数类型、来源、主体和引用角色。统一预检与正式提交的参数契约。角色绑定不得再按 `deploy_unit` 等业务名称分支；不得每次拖动或输入都重新解析业务文本／生成另一份 IR。

**完成判据**：同一已编译程序接受不同合法值；错误类型、失效行 ID、越界值不提交；权威资格和不变量仍由内容 Trigger／Effect 重验，事务预算与回滚不变。

### C3：结构化 Query 结果到 GUI 数据的完整发布

**直接证据**：`Project-Dillen/lib/interaction/gui_query_publisher.cpp:22` 只直接发布基本标量，Reference 被转为字符串，其他值返回空值；`:119` 拒绝 Value 类型的集合成员；`:145` 单项 Object/List 仍走标量转换。当前多项发布只支持有唯一主体身份的行及一层标量字段。

**影响**：生产／科研队列、收件条款、统计序列等常存于 Object/List，不都是实体。旧面板自行遍历这些结构并组装列表，现有统一 Publisher 不能完整接替。还不能通过一项 GUI 查询声明完整传入玩家、选中国家及未提交草案；`:55`、`:109` 当前只选择一个 subject。

**最小处理**：支持声明式结构投影、显式行键、值集合行、必要的引用身份保留及上下文输入绑定。已有带角色 Context Predicate 用于资格检查，不必把所有资格重新实现为 Query。已有 GUI 列表模型及 repeatBinding 继续复用。

**完成判据**：队列移动后行键不变；不能把数组位置自动当业务身份；空、缺失、故障仍可区分；一份权威查询供界面使用，不复制公式到列表构造器。

### B2：GUI 行为声明到宿主／权威命令的通用路由

**直接证据**：`Project-Dillen/lib/presentation/gui/gui_action_bridge.cpp:73` 已解析动作、阶段、参数和列表身份，但最终仍交给调用方；旧 `apps/game/main.cpp:3110` 及各面板 Handle 根据业务动作名分支。

**最小处理**：补齐声明消费者，让既有行为描述能选择通用本地操作、宿主操作或权威 Context Program，并绑定角色、值参数及提交阶段。窗口开关、选中行、滚动等不应写入权威世界；持久玩法变化必须经过权威命令。

**草案与预览**：本地草案存储已存在，不新增“生产草案引擎”。价格／资格通过现有 IR 的只读查询与谓词计算，计算公式放在内容；拖动时只预览，松开或确认才提交；取消不改世界。

**完成判据**：删去旧 main 的业务动作 if 链后，相同声明可完成打开、选择、预览、确认、结果刷新；界面禁用不是唯一安全门，正式提交仍重验。

### B3／C4：展示声明的消费及少数原生控件

**已有而未独立接回的消费器**：顶栏 readings／tooltip tokens、国旗路径与遮罩、地图标签和省份图片等已有声明，但消费者仍在旧 `apps/game/topbar_readings.hpp:31`、`apps/game/topbar_flag.hpp:25`、`apps/game/map_labels.hpp:40`、`apps/game/province_panel.hpp:169`。

**不能照搬的反例**：`Dillen-Game/presentation/player/assets/status_readouts.dasset:53` 使用 `manpower_base_format`；实际除数、0.5 倍率和换算在 `apps/game/topbar_readings.hpp:319`。这仍是 C++ 人力计算，不是专语已经承担。应把计算迁为 Query 表达式，格式化端只保留数值格式、条件样式和 CSV token 替换。省份国家／叛军控制者二选一也应迁为内容查询，而非把三个固定查询键搬进库。

**确切控件缺口**：`Project-Dillen/lib/presentation/gui/gui_interpreter.hpp:213` 的控件集合及其解析分派未提供独立的原生饼图入口。旧 `apps/game/government_graphics.hpp:30` 自行遍历 `PieChartType`，`:100` 按政治控件绘制。需要通用图表数据／几何入口，而非政治 C++ 绘制器。统计曲线也需检查并接回现有绘制基础，不据此重做整套渲染器。

**最小处理**：抽取真正通用的声明消费部分；补原生控件适配时只识别布局、数据序列与样式。政治分区、战争指标、文字可见性、图片选择规则留在内容。继续使用原 GUI／GFX／CSV，不生成替代图标或补写本地化。

## 4. 逐项职责映射

以下“专语落点”是迁移目标，不宣称新关键字已经存在。A 项直接使用已有语法；B／C 项先补第 3 节的通用消费接口。所有路径相对仓库根目录。

### M01：启动、书签与玩家选择（B1、B2）

- **原职责**：`apps/native_world_session.hpp:69`、`apps/game/player_start.hpp:24`、`apps/game/presentation_sources.hpp:19` 的内容源选择、目录行、默认选项、预览及资源挂载。
- **专语落点**：源层／root 配置、既有 `player_start_catalog`、书签和玩家查询、GUI 行为绑定。国家名、日期、推荐国家、旗帜都由原文及资源声明取得，不按 tag 分支。
- **OpenHOI3**：`OpenHOI3-main/src/FrontEnd/CPreparedGame.cs:16` 的准备结果；`OpenHOI3-main/src/FrontEnd/CLobby.cs:171` 的大厅入口；`OpenHOI3-main/lib/OpenHOI3.Content/History/CHistory.cs:36` 的历史分遍折叠。参考的是共享静态准备与日期状态分离，不搬前端类。

### M02：国家／省份历史与世界更新顺序（A，已有主干）

- **原职责**：选择日期、实例化该日期的权威状态、设定时钟及运行初始化程序；不是把省份颜色当世界状态。
- **专语落点**：已有 `Dillen-Game/history/provinces/source_layout.dsource:1`、`Dillen-Game/country/native/initialization/history_projection.dsource:1` 与 `Dillen-Game/country/native/rulesets/native_world.druleset:321`。缺少的具体历史字段逐项补 Schema／投影，不回到应用里另读历史。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Content/History/CCountryHistory.cs:36`、`OpenHOI3-main/lib/OpenHOI3.Sim/Provinces/CProvinceHistory.cs:13`。所有权、控制权和按日期覆盖不能混同。本轮没有证明全部历史字段均已接齐，也没有发现需要重新设计历史语言的证据。

### M03：顶栏读数、通知、本地化变量（A、B3）

- **原职责**：`apps/game/topbar_readings.hpp:162` 发布读数／通知，`:349` 替换 tooltip tokens，`:319` 含人力计算。
- **专语落点**：继续使用 `Dillen-Game/presentation/player/assets/player_values.dasset:1` 与 `Dillen-Game/presentation/player/assets/status_readouts.dasset:1`；人力等计算迁为 Query；通知条件、动作、资源和 CSV key 留在声明。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Economy/CManpower.cs:151`、`OpenHOI3-main/lib/OpenHOI3.Sim/Economy/CProduction.cs:421`、`OpenHOI3-main/lib/OpenHOI3.Sim/Economy/CIndustrialCapacity.cs:66`。应复用现有 `Dillen-Game/country/native/initialization/economy_details.dsource:1` 等权威生产者，不在展示层重算第二份库存／IC。

### M04：省份面板、占领显示与图片（A、B3）

- **原职责**：`apps/game/province_panel.hpp:169` 决定所有者／国家控制者／叛军控制者；`:191` 选择地形与图片。
- **专语落点**：现有省份 Query、关系和资产条件；声明专图优先及地形 GFX 后备路径，声明控制主体互斥规则。通用图片加载只负责读资源。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Provinces/CProvinceHistory.cs:13` 的 owner/controller 分离。省份面板、地图着色和点击结果必须读同一权威关系，不引入 UI 私有归属。

### M05：Event／Decision 发现、列表、待选与窗口路由（B2、C3）

- **原职责**：`apps/game/decision_panel.hpp:118` 扫描原生文档并拼行，`:142` 装角色；旧 main 路由待选与选择动作。
- **专语落点**：按已声明命名空间／内容类型发布交互元数据，绑定 potential、allow、提交入口、当前玩家及来源角色；复用 `NativeInteractionPanel`，不新建 Event 解释器。`StandaloneSession::BoundNativeInteractions` 已提供绑定登记，缺的是通用 GUI 发布／路由消费。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Events/CDecisions.cs:19` 的可见与可用区分、`:94` 的执行资格；`:68` 历史决议入口不能冒充玩家普通执行入口。继续保留 Dillen 的提交前重验和原子事务。

### M06：外交行动、对话框、提议及收件（A、B2、C2、C3）

- **原职责**：`apps/game/diplomacy_offers.hpp:1`、`apps/game/parameter_receipts.hpp:31`、`apps/game/licence_orders.hpp:135` 的动作枚举、参数收集、发收方向和结算调用；胜利点在 `apps/game/diplomacy_victory.hpp:1` 计算。
- **专语落点**：行动目录、可见／可发／可接受谓词、对话框数据、主体／recipient／offer／war 角色、条件化参数和确认命令；胜利点用关系 Scope＋聚合。现有 `Dillen-Game/diplomacy/native` 程序复用，不把“提议”接成单方改世界，不以整场和平替代双边白和。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Interface/Screens/CDiplomacyActions.cs:28`、`OpenHOI3-main/lib/OpenHOI3.Sim/Agreements/COfferRules.cs:28`。参考区分按钮可按与命令有效性；Dillen 仍需提交时权威校验。历史关系显式 0、96h 超时不结算等已定规则不回退。

### M07：工业与领导力分配（A、C2、B2）

- **原职责**：`apps/game/production_ic_budget.hpp:45` 的锁定分配、剩余量分摊和编码；`apps/game/research_leadership.hpp:1` 的领导力分配；`apps/game/economy_production.hpp:1010` 的操作拼装。
- **专语落点**：数量、锁定、上下限、余量分摊、精度换算均用现有结构值／算术／集合表达式；一次提交整组值并校验总量。已有 `Dillen-Game/country/native/production_ic.dsource:40` 的 `set_distribution` 校验和效果应复用，不再保留客户端生产算法。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Interface/CSliderGroup.cs:25`、`OpenHOI3-main/lib/OpenHOI3.Sim/Commands/CSetProductionSharesCommand.cs:9`、`OpenHOI3-main/lib/OpenHOI3.Sim/Commands/CSetLeadershipSharesCommand.cs:9`。领导力显示实际点数、两位小数；内部 shares 与显示量不是一回事。定点单位、取整顺序应显式保存，不能用界面浮点近似替代业务公式。

### M08：生产报价、师设计草案、队列及部署（A、C2、C3）

- **原职责**：`apps/game/economy_production.hpp:289` 的设计效率、`:350` 的价格计算、`:526` 的预览；`apps/game/division_designer.hpp:462` 的交易拼装。
- **专语落点**：草案用已有 GUI 本地列表；报价／可建条件用 Query／Predicate；确认通过参数化 Context 调既有 `Dillen-Game/units/native/production.dsource:1`。部署角色与目标由声明给出，不能由界面识别 `deploy_unit` 后补参数。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Construction/CBuildQueue.cs:110` 重算、`:190` 报价、`:339` 日推进；`OpenHOI3-main/lib/OpenHOI3.Sim/Construction/CBuildingLines.cs:66` 的省份可建条件。串并行、预备役、资源扣取和完工落地不能仅因有设计窗口就算完成，原先未闭合部分归 D。

### M09：科技树、详情与科研队列（A、B3、C2、C3）

- **原职责**：`apps/game/economy_panels.hpp:349` 重排、`:357` 取消、`:360` 开研；`apps/game/research_readings.hpp:1`、`apps/game/research_effects.hpp:1` 生成详情。
- **专语落点**：静态科技定义、原 GUI 节点、已研究等级、下一等级资格、当前项目与详情按声明绑定；进度、时长和修正来自权威查询；复用 `Dillen-Game/technology/native/algorithms/programs.dsource:1` 等现有内容。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Research/CResearch.cs:162` 的 MayResearch、`:182` 的下一等级资格和后续按队列分配。不能因为较低层入队命令检查较少，就删除 Dillen 正式提交的科技资格检查。

### M10：政治／人物任职／法律／情报（A、B2、C3，部分 D）

- **原职责**：`apps/game/government_panels.hpp:124` 的政治操作目前主要打开、查看、返回；`:153` 的本国谍报优先级才实际调用权威程序。`Dillen-Game/country/native/government_espionage.txt:1` 也仅声明该循环操作。不能把“能打开候选窗”计为已能更换法律或任命人物。
- **专语落点**：候选集合、资格、成本、任命／改法／任务调整、相关修正重算均应是内容 Query／Context／Effect；无需新增“法律”或“部长”Kernel opcode。需要承认尚缺完整玩家命令，而不只迁移按钮。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Politics/CLaws.cs:19`、`:32`、`:43` 分开成本、资格、变更；变更后还有修正、生产报价与组织度上限更新。`OpenHOI3-main/lib/OpenHOI3.Sim/Commands/CChangeMinisterCommand.cs:12`、`OpenHOI3-main/lib/OpenHOI3.Sim/Commands/CChangeSpyPriorityCommand.cs:9`、`OpenHOI3-main/lib/OpenHOI3.Sim/Espionage/CSpyMissions.cs:27` 可作为内容规则参考。不得只改一个字段遗漏后果。

### M11：补给、运输、贸易与参数预检（A、C2、C3，未验收链路归 D）

- **原职责**：`apps/game/economic_action_parameters.hpp:1` 处理经济交互所需参数；各面板读库存、路线和报价。权威补给程序已在 `Dillen-Game/country/native/rulesets/native_world.druleset:343` 初始化，不是空白系统。
- **专语落点**：复用已有图查询、距离、聚合及 `fifo_partition_fold`；节点资格、路径、吞吐、报价输入在内容中计算。打开面板不能触发另一套私有网络重建并据此改世界。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Supply/CSupplyNetworks.cs:37` 区分查询预览与权威网络刷新；`OpenHOI3-main/lib/OpenHOI3.Sim/Convoys/CConvoyRules.cs:37`、`:148`、`:200` 区分港口、效率和路线资格。这里不新增“补给寻路”专用底座，也不把尚未真实成交的运输／贸易链写成迁移已完成。

### M12：战区、指挥树、统计表与战争图表（A、C3、C4，部分 D）

- **原职责**：`apps/game/theatre_ledger_panels.hpp:691` 的展开、选择和导航；`apps/game/war_statistics_panel.hpp:272` 读序列、`:710` 映射指标。树和表的构造仍由面板代码决定。
- **专语落点**：关系 Scope、树节点身份、列／排序声明、序列投影与原 GUI 原型。图表几何归通用展示端；采样、汇总、按日持久化及指标含义归内容。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Sim/Statistics/CStatistics.cs:36` 的日采样和 `:129` 的历史序列读取。显示了战争页不证明所有曲线生产者已齐；原战区导航不等于完整战区指令／自主规划。

### M13：地图图层、军牌、文字与统一玩家可见性（A、B3，缺数据归 D）

- **原职责**：`apps/native_map_view.hpp:46` 挂载地图，`:166` 刷新状态；`apps/game/map_labels.hpp:155` 查询标签。底层球面投影、纹理、边界、字体和输入不应随本次迁移重写。
- **专语落点**：图层来源与开关、主体选择、样式、缩放可见性、军牌资源和点击目标用展示声明；玩家知识／情报等级用权威查询。地图地名不是军情，不应套用“只显示玩家国家”的过滤。
- **OpenHOI3**：`OpenHOI3-main/lib/OpenHOI3.Interface/Map/CUnitIntel.cs:37`、`:49` 的玩家与友方情报口径；堆叠、类别、名称、数字有不同披露级别。应在内容中明确各层可见性，不能各面板自行猜测。缺军牌资源与缺权威情报生产者分别记录，不能用占位图或全可见掩盖。

### M14：时钟、保存重载与正式操作闭环（A、B1、B2）

- **原职责**：旧 main 选择世界／玩家、推进时间、保存、重载后刷新各面板；各面板自行清理旧句柄。
- **专语落点**：世界时钟与周期规则沿用既有内容；客户端速度和暂停是宿主操作；待选、提议、队列、随机状态仍使用现有权威持久化。重载后按身份重绑定查询、列表和角色，不保留指向旧世界的对象地址。
- **剩余边界**：完整外部命令 Replay 与保存重载不是一回事；本轮不因为迁移 GUI 而扩建命令日志系统。既有未知业务继续严格拒绝。

## 5. 对应专语如何落地

### 5.1 已能表达的查询，不新增业务读取器

现有 `Dillen-Game/presentation/player/assets/player_values.dasset:9` 已通过统一表达式读取 Object 中的外交点数，而不是调用一个 C++ 外交函数：

```text
query = {
    name = player.diplomacy
    subject = entity
    result = expression
    cardinality = exactly_one
    missing = empty
    expression = {
        object_get = {
            object = { field = {
                source = component
                component = dillen.country.stockpiles
                name = amounts
                context = subject
            } }
            key = diplo_influence
            value_kind = decimal
        }
    }
}
```

同类资源、比例、所属方和图表数值用现有 field／object_get／aggregate／Scope 表达；数值计算结果再交给既有 CSV token、precision、样式声明。这个例子是现行语法的展开排版，不是新提案语法。

### 5.2 权威操作复用已有校验与效果

`Dillen-Game/country/native/production_ic.dsource:40` 已有参数化 `set_distribution` operator，内部包括生命周期、IC 有效性、锁定及分配校验。应该补 C2 的外部参数通路，再由内容组合“解锁／设置分配”等动作，而不是把 `StoreProductionIc` 包成一个引擎函数。

待新增的绑定需要表达下列信息，但本报告不把未实现字段冒充已支持语法：

| 声明需要描述什么 | 使用何种现有基础 | 仍需补什么 |
| --- | --- | --- |
| 一次动作调用哪个程序、哪个入口 | Context Program、Entry、GuiBehavior | B2 的通用权威命令路由 |
| 玩家、选中目标、世界、收件等分别是谁 | 现有 subject／角色引用与 Query | 显式来源绑定，不能按操作名猜 |
| 数量、比例、型号组合等输入 | 类型化 MechanismValue、共享模板参数 | C2 的公共参数契约及运行时注入 |
| 拖动预览与确认提交的区别 | GUI 阶段、已有本地草案、Query／Predicate、事务 | 用同一份内容计算报价；正式提交重验 |
| 列表一行如何对应真实对象／队列项 | GuiListModel、repeatBinding、Query | C3 的值行投影与显式稳定身份 |
| 返回窗口、切换页、开始／载入游戏 | 既有窗口和宿主会话设施 | B1／B2 的声明消费，非游戏 C++ 状态机 |

## 6. 后续实施顺序与验收约束

1. **先接启动声明消费**：在现有宿主能力上接回入口、Prepare 复用和世界／玩家角色；不恢复旧 apps，不改游戏公式。
2. **补共同接口**：C2 参数化调用、C3 结构化发布、B2 动作路由。用已有真实生产／科研与外交条款验证，不逐业务再造桥。
3. **迁移现成职责**：先顶栏／通知和省份，再列表与交互窗口、工业／科研、外交；展示消费者剥离业务表达式后复用。政治／图表所需 C4 与其迁移一起补。
4. **单列原先未完成部分**：法律任命提交、完整生产模式、运输成交、统计生产者及其他 D 类机制，依实际依赖和原轮次处理，不靠“接口恢复”注销缺口。
5. **恢复同一正式链路**：开始界面 → 书签／国家选择 → 载入 → 查询／操作 → 推进 → 保存重载。窗口验收时从初始界面开始，沿用同一正式编译产物；跨国／跨日期验证，不以 CHI 一国代替整体。

每项迁移的判据是：删掉对应旧 C++ 业务分支后，内容声明仍能决定输入、计算、目标、资格、效果及呈现；换内容无需重编游戏业务。窗口、GPU、文件、数学和事务等通用设施继续由 C++ 提供。

性能边界沿用现有优化：共享不可变准备结果和已编译模板；不以每次 GUI 输入特化 IR；不为界面保留另一份全世界；查询缓存必须在相关写入后失效。没有测量前不承诺具体性能增益。

## 7. 首轮盘点状态

- 完成旧装配职责与当前前端／连接器／宿主／展示接口的静态对照，列出 14 组职责及对应 OpenHOI3 入口。
- 区分了可以直接写内容、已有声明未消费、实际通用接口缺口及旧实现本身未完成的机制。
- 本次只新增本报告并在游戏开发概览登记入口；未修改 C++、游戏声明、GUI、GFX、本地化或参考工程。
- 未构建、未跑游戏／窗口／性能测试；因此不声称新架构实机链路已恢复，也不复用历史通过数字作为本轮结果。
- 本次未提出需要用户重新定义的游戏规则；具体迁移如发现参考规则与既定规则冲突，再按具体字段提问，不提前阻塞盘点。

## 8. 2026-12-03：通用缺口实现与验收

本批只补跨模块通路，不恢复游戏装配层，也不把旧业务函数换名字迁入引擎。实际用法见 `DECLARATIVE_ASSEMBLY.md`。

| 编号 | 本批实现 | 尚不能据此宣称完成的内容 |
| --- | --- | --- |
| C1／B1 | `.dsession` 经统一前端与 Connector 装配源层、根规则集、时钟；`DeclaredSession` 复用 Prepare／StartPrepared，提供预览、开始、暂停、推进、返回和存读；同一 CLI 二进制可更换声明。 | 正式游戏主菜单、书签与玩家选择的内容接线仍需迁移；没有恢复完整图形游戏入口。 |
| C2 | `context_input`＋`input` 表达式贯通冻结程序、参数契约、预检、Effect、公共待选调用及存档。不同参数调用同一编译程序，不按输入值生成新 IR。 | 内部跨 Context 调用不自动继承输入；需明确的值参数映射，不可用暗传绕过。原工业／生产特化 C++ 尚未逐项改写。 |
| C3 | Query 可声明角色／输入，接本地草案；发布 Object 嵌套投影、带显式稳定 ID 的 List 行、原始类型化引用、来源与失败状态。 | 正式生产、科研、外交与统计的字段投影及计算声明仍须迁移；不是恢复旧私有列表构造器。 |
| B2 | `gui_action_binding` 路由本地操作、宿主操作与冻结 Context；主体／角色可读 Query 引用，输入可读草案／Query 行；提交前重验，拒绝失效行及过期快照。 | 尚未把旧 main 和各面板的所有业务动作目录改写为声明。 |
| B3 | 通用数值显示和已有 CSV token 替换已独立；未知值不补零，不接受人力等业务格式算法。 | 旧 status_readouts、国旗／图片／标签策略和通知布局还需按原资产改写／挂接；此处不宣称整批旧资产已可消费。 |
| C4 | 原生 PieChartType／LineChartType GFX 资源接入通用 icon 布局和绘制列表，读取声明数据序列，保留裁剪、透明度和预算边界。 | 真实政治分区、战争时间序列等数据生产者仍按原进度处理，不画假数据。 |

集中验收：复用 `Project-Dillen/build/frontend-test`，Release 全量构建通过，最终现有 **97/97 CTest 通过（84.83 秒）**，包含架构边界、1024 层嵌套、存读、GUI 及地图 GPU smoke。没有新增测试可执行目标；在现有测试内覆盖三份会话声明、跨日期共享 Catalog、声明时钟、类型错误／越界／额外参数拒绝、待选参数字节存读、稳定行重排、重复行拒绝、同 revision 读档后 Query 失效、草案预算及图表／CSV 通路。

并行复核后集中修正并复验：64 实体的 1／4 线程调用显式输入，结果、逻辑预算及存档字节一致；类型化 List 校验先计预算再遍历，预算不足不提交；Query 结果经 `data`／`list` 读取也不能绕过过期门禁；宿主来源值缺失、错型或不可用时不替换世界、不执行存读、不设置成功阶段。以上均纳入最终 97 项现有目标，不把首轮通过数字充作修复后验收。

同一 `bin/Release/project-dillen.exe` 另外用两个不同 `.dsession` 启动并执行 status／quit，均返回 0；这只是通用宿主验证，不是正式游戏实机验收。构建日志 `build/frontend-test/dsl-gap-build.log`，回归日志 `build/frontend-test/dsl-gap-regression.log`，CLI 日志 `build/frontend-test/dsl-gap-session.log`。

本批未修改游戏原文、GUI、GFX、本地化、OpenHOI3、逆向目录及保留的旧 apps；未提交 Git。用户已有删除／暂存内容保持不动。下一步是第 2 步职责迁移，不再重新搭建已验证的 Scope／事务／模板底座；A 与 D 项仍保留为实际工作，不因接口通过而注销。

## 9. 第 2 步：旧职责的专语入口与验收边界（2026-12-06）

入口是 `Dillen-Game/assembly/game.dsession`。按上文 M 编号查下表；旧文件、对应声明和未完成的原能力逐项列在 `Dillen-Game/assembly/README.md` 及各域 `migration.md`。这里区分「已迁入内容」「真实语料执行过」与「在正式窗口操作过」。

| 原职责 | 实际声明目录（相对 `Dillen-Game/assembly`） | 接线边界 |
| --- | --- | --- |
| M01／M02／M14 启动、历史、书签、时钟、存读 | `game.dsession`、`session/` | 准备结果跨日期复用；世界初值及更新顺序走已有权威程序。菜单动作不另算业务日期。 |
| M03／M04／M13 顶栏、省份、地图 | `topbar/`、`province/`、`map/` | 声明发布资源、控制主体、建筑及邻接行；地形后备与省份专图分开。镜头、标签、图层参数已从旧代码迁出，参数发布不是窗口绘制。 |
| M05／M06 原生交互、外交 | `interactions/`、`diplomacy/` | 真实 Decision 与 Event 走已有 Context；外交展示、报价／预演与权威提交分开。缺原始输入的快照不自动生成、不当作可成交。 |
| M07／M08／M09 工业、师设计、科研与领导力 | `production/`、`research/` | 本地草案与权威队列分开；控件资格查询复用冻结程序，显式缺库存不应使整张生产面板消失。 |
| M10／M11／M12 政治谍报、运输与统计 | `government/`、`production/`、`diplomacy/`、`statistics/` | 复用已有生产者与命令。原来仅预览的法律／任职、未生产的损失时间序列等不扩成新玩法。 |

通用层只处理类型化主体校验、按已登记 GUI 来源加载本地初值、查询／动作及事务。国家、程序身份、默认草案及资源名写在游戏内容中；不会因缺值选择某个国家、图片或数值代替。GUI 初值从同一已校验资源目录创建，每个会话获得独立数据；重新绑定失败不污染既有目录。

复验用同一 Release 构建的 `native_interaction_panel_probe --assembly`（非仅 `--assembly-bind`）及已注册 CTest；输出与实测证据见根目录《Project-Dillen游戏原生内容接入进度记录表》当日记录。正式宿主开窗和输入／绘制闭环在此批次仍是第 3 步，不以资源解析或无窗口成功代替。
