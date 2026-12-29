# Project Dillen 游戏原生内容接入进度记录表

本文沿用十五轮编号，第 12、13 轮合并。架构边界见[核心设计方案](Project-Dillen核心设计方案.md) §1、§2；历史故障见 [Debug 归档](Project-Dillen%20debug备忘录.md)。下文的旧目录、环境、窗口和测试结果按日期保留，不作为现行启动说明。 **2026-12-30 导航**：[最新整包验收及回归](Project-Dillen游戏原生内容接入进度记录表.md#L276)；[界面静态核查](Project-Dillen原生GUI接线核查.md)。

## 2026-12-27 续接与无窗验收

**12 月 27 日历史基线：** 后续见[12 月 28 日记录](Project-Dillen游戏原生内容接入进度记录表.md#L207)和[12 月 29 日原文修正](Project-Dillen游戏原生内容接入进度记录表.md#L276)。本节 以 12 月 27 日工作树和正式 [game.dsession](Dillen-Game/assembly/game.dsession) 的 61 个源层为准。六个书签均能完成初始化，不等于都能通过首日结算。下面区分正式内容、受控输入、短预热排错和仍失败的路径，不能按“注册成功”关闭第 14 轮。保留后文各日期的原始数字，不采用旧版 Godot 结果作为验收。本次没有调预算、线程数或性能策略，未启动 Laya／JeV。

### 历史、编制和内阁

- 国家注册表不按主要国家筛选。读到的显式值（含 0）保留。缺历史沿用已声明默认值，政体缺省为空标识，不冒填其他国家政体、关系、岗位或不存在的文件。按 OpenHOI3 的 `CGameStateLoader` 和 `COrderOfBattleReader` 区分没有初始编制、未满足装载资格、损坏来源和运行期追加；只对拥有省份的国家及 REB 选择初始 OOB。`load_oob` 不充当开局选择器。
- 无开局编制且具备条件时，按 Dillen 约定只建空战区及其总部旅；不借用其他日期的部队。没有可部署控制地块的国家不伪造驻地。非活动国保留身份和历史，不能先刷整编部队后再由建国命令重复创建。已知缺编制与解析失败分别处理，后者不获得“空编制已核实”凭据。
- 按 `CMinisterPosts` 从到期的本国名册补空位；同党优先，次选同组，仍无合适人选时依参考顺序取候选，名册无候选则留空。按国家区分重复部长编号，避免覆盖名称、党派、履历和职能。任免走统一权威命令；GUI 无候选或职位不可变时不允许换人。没有生成虚构部长，也没有修改本地化。
- [原生编制](Dillen-Game/history/units/source_layout.dsource) 与 [省份历史](Dillen-Game/history/provinces/source_layout.dsource) 使用通用声明约束装载资格、根节点订单和关系先后次序。所有权变更先同步控制权，后写的明确控制者可再次覆盖。前端的 `series_ordinal` 提供跨文件源顺序，`duplicate_fields = first` 仅按声明启用；初始化缓存版本随布局结构更新。

无窗 CLI 四项口径：各日均核对 146 个注册国；“有编制”按已装配的原文选择计，缺历史、缺编制两列互斥；职位只统计活动国十岗；后三列不是部队或国家总数。日志前缀为 `build/frontend-test/interfaces-book120_`，按下表顺序编号 0～5。

| 日期 | 活动国 | 有编制 | 缺国家历史 | 有历史但无开局编制 | 在任／空岗 | 有空岗的国家 | 无可部署地的例外 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| 1933.1.1 | 94 | 27 | 31 | 36 | 581／359 | 50 | 无 |
| 1936.1.1 | 92 | 24 | 31 | 37 | 879／41 | 16 | 无 |
| 1941.12.7 | 80 | 18 | 29 | 33 | 773／27 | 10 | DEN |
| 1944.6.22 | 82 | 24 | 29 | 29 | 793／27 | 10 | DEN、INO、YUG |
| 1946.5.1 | 80 | 25 | 29 | 26 | 783／17 | 8 | 无 |
| 1949.10.1 | 82 | 21 | 30 | 31 | 812／8 | 4 | 无 |

1936 的 37 国为缺文件 34、无选择器 3（CSH、INO、MEC）。另 54 个非活动国合计有 439 个在任关系；不因存在部长就授予领土、部署或选国资格。缺源数不是解析报错数。参考实现仅作为行为依据，历史输入仍取本仓库。

### 第 14 轮对应接口

下表记录本轮新增或补证的部分，不删减下文 R14 原有关闭条件。入口均复用现有 `native_interaction_panel_probe`，不是另建游戏程序。

| 编号 | 本轮接线与验证 | 边界 |
| --- | --- | --- |
| R14-01 | 开局科技按源序和预算买入；1936 的 146 国产生 2,258 次购买。2,314 个编制叶节点中保留 831 个显式经验，1,483 个按入伍规则计算。1941 远征军直接借调 293 件、仅祖先有标记 174 件，未混用两者 | 不存在的兵种定义不替换；42 个无适用科技的实例不算未付费部件 |
| R14-02 | 1936 的 14 条历史订单全部报价并读档；生产、授权、改装共用付费模型，记录实际投入和不足整分的余量。旧编制回接、拆分、撤销、解散和师模板有命令与读档用例 | 受控临近完工样本不等于全工期自然推进；带 AI 的长测仍有下列失败 |
| R14-03 | 补给按来源、需求、运输、拓扑、流转、船队、消费和结算执行；六书签均为 258 次预热、完成、未决省份及单位均为 0。1936 实测 9,709 个有距离、931 个无仓，不把无仓当作故障。另验本土／海外收入、返程、船只分配和换汇时序 | 运输收入含控制账本用例，实航与注入凭据分别判定 |
| R14-04～05 | 海空出勤、空运、载员换场与返航、编队接敌和跟踪、天气、破交及七日账本。1941 德日空投补给、1944 英军载员及重载返航有正式用例 | 编队、天气切换和失效目标部分为受控设置；不等于全部组合 |
| R14-06～07 | 人物成长、无赞助起义、独立接替、地下网络、战争倒戈、雷达／共享／保留情报，省面板与地图按观察等级查询 | 人工设置战况、政策采样和自然检定分开；未证明所有随机分支均在自然局出现 |
| R14-08～12 | 附庸及阵营、条约和参战、吞并／流亡、自动与手动船运、双边结清、租借与取消。征服范围复核 46 入口、76 事件、77 选项、49 调用，含吞并与流亡的角色、待选和回放 | 西班牙内战触发验证使用政策采样，不是连续玩到爆发；租借余数另有夹具 |
| R14-13～15 | 经济和科研 AI 真实命令、自动资源航线、外交策略和阵营目标、AI 贸易渠道；历史关系 0 不丢失，答复 96／97 小时和在途 168／169 小时分别验证 | 不生成无凭据渠道；自主选择和跨日结果分别核验 |
| R14-16 | 战区划区、陆军与领土估值、航空差额、跨前线需求和入队、战区重分配、滞留召回、调舰与海运、手动战区委托／接管及撤销；玩家仅授权的层级可自动下令。地图可查找、管理计划和放置省份图标 | 计划编辑器的自由绘制、外部计划文件导入导出与多人同步未按已完成计 |
| R14-17 | 玩家手选与 AI 选项区分；验证 0 权重、后续选项、批量与回滚。历史决议中的已知国家修正、国际事件的错误目标和原有编号冲突按源位置校正 | 缺目标、缺静态定义不能等价为成功效果；见下列未决项 |

### 复现及仍需审查的范围

- 在原 `build/frontend-test` 目录整体构建 Release。正式日志 `interfaces-<标识>.out/.err`：`realCountries117` 选国和国家审计、`realSettle117` 结算、`realAir118` 载员返航、`realCargo118` 空运补给、`realExile118` 流亡库存、`realExp126` 1941 编制通过。各批次是当时工作树的独立结果。带控制输入的专项并非全自动完整战局。缩为 3 次预热的临时排错结果不计入正式通过。
- `book120_0`、`book120_1` 不启用玩家 AI 时分别结算 1、2 日；`book120_2`～`book120_5` 均在第 24 小时日结回滚，`last_network_day` 未前移。CLI 返回 0、全局时钟递增或开局网络就绪，均不能替代检查失败算法及事务提交。
- `realIf126` 的经济 AI 开局下单、选研、授权和重载已执行，但第 24 小时日结失败（退出 70）；`realOps126` 军事长测第 120 小时失败（退出 57）；`realVict127` 关闭 AI 时 15 项目标选择、持有日期和重载通过，开启 AI 后第 24 小时失败（退出 60）。三处均触及现行 216,000,000 日结指令上限，最后记录在 `rebel_lifecycle.dsource:248`，不据此认定该行是主要耗时来源。
- 当次原文核查：5 处可选事件目标（390096、1554、390091、517、530），7 个区域键关联 20 个成员效果，`FRA_ENG_modifier`、`fascistic_ITA` 分支和两条缺日日期未补造。后两项已在 12 月 29 日按确认直接改正原文。21 处运行时追加引用对应 20 个缺文件，34 个无定义的编制叶节点保留诊断。它们不属于国家缺历史的默认值规则。
- 详见 [Lua 调用表](Project-Dillen原生lua桥接备忘录.md) 和 [GUI 核查](Project-Dillen原生GUI接线核查.md)。未冒充国家专用脚本，不用自造文案填空；没有执行图形窗口实机验收。

### 补充验证：国家、事件与军事操作

- [选举锚点](Dillen-Game/assembly/government/cabinet_layout.dsource) 改在政治初始化中为全部注册国建立。按当前书签实际加载的编制根 `last_election`、国家历史、任期与开局日期依次处理，不从未来 OOB 取值。与 `COrderOfBattleReader`、`CPolitics`、`CElections` 对照。1936 正式检查 146 国，USA 为 1932.11.8；另外 3 次预热的日期对照中，1941.12.7、1944.6.22、1946.5.1 分别为 1940.11.8、1940.11.5、1944.11.8。最后一项是任期推算，不是载入了不存在的编制。
- `realIf144` 核对 10 处同号部长冲突、3 次任命、外籍履历、离任与补缺顺序；`realServices129` 验证追加 OOB 中的通行权授予与撤回。国家历史和关系列表区分显式值、缺项与未知，任职记录不覆盖另一国同号人物。
- [决议](Dillen-Game/assembly/interactions/decision_layouts.dsource) 和 [事件](Dillen-Game/assembly/interactions/event_layouts.dsource) 在本次历史验收中按文件及出现位置消解 6 个歧义调用：三国开局介绍、日军编制、二二六和西安会谈后续。12 月 29 日已迁为原文数字 ID。`realCountries144` 通过 146 国、10 组命令、国别重号及受控 1946 场景中 CHC／CHI 开局介绍、应答和拒绝重复触发。
- [军事 AI](Dillen-Game/country/mechanisms/algorithms/ai.dalgorithm) 接入远征军借调／收回、空军跨区调配、舰队改隶、指挥官指派／晋升、战区姿态和空降计划。正式 `realIf144` 中 JAP 31 支合资格舰队改隶 23 支，另 71 支受限或外军未改隶，存读重放一致；同时通过 CGX／JAP 将领与三处交战姿态检查。空降为受控测试，当前缺少实际伞兵兵种定义，不能说真实开局会自动空降。舰队划拨不等同于完整海运登陆计划。
- `realFund144` 在德国分支实际解散 2 支部队回收人力，民兵三旅生产投入、读档、临近完工、改装和回编在手动分支 4 个日结通过。只在已证实实际投入后把累计工期置于接近完成；该用例不能证明自然完成全工期。开启 AI 的另一分支以及 `realIf144` 均在第 24 小时日结回滚，最近诊断为 `initialization/strategy_ratings.dsource:122`。不以其他分支成功代替失败用例。
- `war140`（正式 1941.12.7 选 CHI，无窗口）通过预载和进入游戏；武汉轰炸期间记录到兵力变化、战斗结束和再次接敌，第 9 小时移动检查触及 24,000,000 指令限制。不能据此签收自然跨日战局。

### 战区、召回和海运的后续核验

- [召回规划](Dillen-Game/units/native/ai_recall.dsource) 按 `CStrandedRecall` 先判驻留、海峡和陆路，再将命令写入 `dillen.country.ai.recall_outbox`。[同小时消费](Dillen-Game/country/mechanisms/algorithms/recall.dalgorithm) 在原生动作前核对当事人、时刻、位置、运输、战斗和归途。解散保留独立资格检查。新增[海峡端点表](Dillen-Game/map/relations/definitions/strait_endpoints.drelationtable) 依据地图原有海峡记录关联水域和两岸，用于通行判定，不因同海域就把所有岸线相连。
- [战区手动分配](Dillen-Game/units/native/theatre_sort.dsource) 依 `CTheatreSort`，由 OOB 和生产界面共同调用 `dillen.force.theatre::assign`，按上级、驻地、路径、基地与载运状态选择改隶对象。自动分配由 [AI 周期](Dillen-Game/country/mechanisms/algorithms/ai.dalgorithm) 在评估后、目标决策前调用 [balance](Dillen-Game/units/native/ai_theatre_balance.dsource)，不是开局重复调用。沿用 `reparent` 复核，成功才写回调出、调入双方的师数和战力。补给区常规需求、海运需求和原始单位战力分开取值。陆路连通只使用已投影区域、当前通行与友方证据，不声称覆盖未知的跨区路线。
- [海运需求与港口](Dillen-Game/units/native/ai_sealift.dsource)、[运力集结](Dillen-Game/units/native/ai_sealift_gather.dsource)、[登船与启航](Dillen-Game/units/native/ai_sealift_board.dsource) 分别接入 `CSealift`、`CSealiftSailing` 对应行为。集结仅改隶；有目标不等于已装船，已装船不等于已抵达。封锁、相关守备、同区、无运力、预留和已有任务均单测；没有把全部登陆选址、护航或跨海战役签成完成。
- 正式预热的既有样本 `realPlanes155`：函馆（4746）与陆奥（4798）双向通行，JAP 在 MAN 控制时留驻、在 CSD 控制时才规划召回，发出与消费分开，重载后路线一致。`realAir155` 复验空中任务返航。缩短预热的排错样本 `planes167` 另验 2 个日军战区、42 个区域、8 个候选目标、重载一致、受控调舰与 5621→5405 装运；`power169`（1936 CSD 23 小时）与 `ger169`（1944 GER 5 小时）未报告算法失败。短预热的结果不能用作跨日通过证据。
- `calendar164` 用正式 1936 书签启用 CSD 玩家、观察 JAP，第 24 小时虽有时钟发布，日结 `0x7B32F08D00213151` 在 `strategy_ratings.dsource:122` 报 215,999,977 条后耗尽预算。短预热 `fund163` 的人工分支完成了 OOB 点击、改隶、复核驻地及存档，另一个带 AI 分支在 `rebel_lifecycle.dsource:248` 报同类错误。未调高或绕过指令限制。

### 正式预热复验与失败定位

使用同一份 Release 的 `native_interaction_panel_probe`，指向 `Dillen-Game/assembly/game.dsession`，保留正式 258 次预热。以下记录对应抵港即时登船接入前的批次，日志前缀是 `build/frontend-test/interfaces-`。不以程序成功装载、界面可见、时钟增加或其他分支通过替代未完成的断言。

| 日志及模式 | 实际结果 |
|---|---|
| `realCountries169` · `--assembly-countries` | 返回 0。1936 年 146 国、92 活跃、10 个命令样本，无 AI 的两次日结；存档 175,221,902 字节，1933 重新开局共用同一 Catalog。 |
| `realPlanes169` · `--assembly-plan-powers` | 返回 0。海峡、召回、远征、战区重分配、海空兵力、调舰、调师、装船和启航均通过，5621→5405 运量 10。 |
| `realIf169` · `--assembly-interfaces` | 返回 70。跨国资源实际交付、隔离分支、自动航线退款及保留手动航线通过；经济 AI 第 24 小时在 `initialization/strategy_ratings.dsource:122` 耗尽指令预算（215,999,998）。 |
| `realFund169` · `--assembly-funded-operations` | 返回 57。人工分支完成 4 日结算和部队交付；启用 AI 的另一分支在同一源码位置第 24 小时失败（215,999,950）。不可将其记为完整自动部署通过。 |

没有修改日结指令上限、引擎调度、线程策略或性能开关。研究预算另有上一日领导力的通知，不据此推断指令耗尽的根因。事件引用外交授权的测试依赖已纳入 `Project-Dillen/tests/native_event_dependencies.hpp`，两项原生语义与事件回归单独复验通过。

### 战区待整理与抵港动作

- [战区登记](Dillen-Game/scripts/theatre_partition.entry.lua) 将获辖区的总部引用集合及待整理状态写入 [战区状态](Dillen-Game/units/contracts/components/country_theatre.dcomponent)。参照 `CAgents.MarkChanged`、`CUnitAiPass.Run`，当集合改变而辖区还缺总部时等待，补齐后由非玩家的 AI 在既有单位处理阶段消费一次 `dillen.force.theatre::reorganise`。没有换总部的重划不产生新请求。手动入口按 `CTheatreForcesCommand` 允许有效国家提交；只有占位总部时不发生改隶，不将占位总部当作有辖区的战区。
- [移动收尾](Dillen-Game/country/mechanisms/algorithms/movement.dalgorithm) 在通行和战术状态结清后，通知 [战区装运](Dillen-Game/units/native/ai_sealift_board.dsource) 的 `::arrival`。按 `CSealiftArrival.OnEntered` 经真实上级找到本战区，只允许装载当前抵港者并复核其承运舰。若提前执行，登船清除行军许可后会被行军收尾误记为受阻。两港已证实同补给区则不再执行旧计划；没有把抵港当作卸载完毕或完成登陆战役。
- 3 次预热的诊断分支：`countries173` 通过 ARG、JAP 生产界面的提示、点击和面板保持检查，ARG 未写入假部队。`cover175` 只看开局、第 1／3 小时和重建后：CHI、JAP 从待执行变为已消费；玩家 CSD 未消费；GER、MAN、ENG、FRA、USA 仍缺总部；ARG、AFG、SOV 无待办。该批次 11 国均未误触发重复整理。`power175` 与 `ger175` 分别到第 23、5 小时，自动整理调用 12、7 次，无算法失败；不代表首日 AI 日结通过。
- 旧版用例 `planes174` 在 5621→5405 人工指定配对上通过即时抵港，加入同补给区复核后旧用例 `planes175` 被拦。后续用例必须先选有不同补给区凭据的实际港口，同时验证合区时旧计划失效，不拿旧配对当跨海证明。

### 本轮集成复核与资料缺口

最终无窗复验（未缩短正式预热）：在仓库根目录，`DILLEN_INITIALIZATION_MODE=memory`。命令行程序在 `build/frontend-test/bin/Release`，既有验收程序在 `build/frontend-test/tests/Release`。日志位于 `build/frontend-test/interfaces-<标识>.out` 和同名 `.err`。下列测试并行执行，不作为计时或性能基线。

| 标识 | 重跑参数 | 最后结果 |
|---|---|---|
| `book175_0` 至 `book175_5` | `project-dillen.exe --session Dillen-Game/assembly/game.dsession --date <上表日期> --no-prompt`，设置 `DILLEN_CONTENT_AUDIT=1` | 6 次返回 0，均在第 0 小时验开局。每次 258 次预热，`completed`，未决省份、单位均为 0。结果与上表一致；不用于证明跨日成功。 |
| `realCountries176` | `native_interaction_panel_probe.exe --assembly-countries` | 返回 0。146 国、10 个命令样本；ARG、CGX、CHI、ENG、FRA、GER、JAP、SOV、USA 真实换任。生产页战区操作与师模板检查通过。存档 175,226,960 字节，重开共用 Catalog。 |
| `realPlanes176` | `native_interaction_panel_probe.exe --assembly-plan-powers` | 返回 0。玩家未被接管，缺总部时等待，待整理状态只消费一次，重载一致。31 个合资格日军舰队中调动 23 个，另 71 个受保护。6005→9961 的即时和逐小时抵港、启航与同区拒绝均通过。 |
| `realSettle176` | `native_interaction_panel_probe.exe --assembly-settlement` | 返回 0。征服路径 46 个入口、76 个事件、77 个选项、49 个调用；CHC 的吞并／流亡、MAN 的吞并、JAP 的确认分别验证角色、原子性和待答复重载。 |
| `realIf176` | `native_interaction_panel_probe.exe --assembly-interfaces` | 返回 70。玩家手选、AI 选项、事件回滚、自动航线、跨国实际交付及退款通过。经济 AI 在第 24 小时日结时再次耗尽预算，`initialization/strategy_ratings.dsource:122`，215,999,979 条。OMN、BRA、TIB 另各有一条上一日领导力通知，两者因果未证。 |

六书签独立复核：用 `list components` 取得注册国实体和组件类型，再逐个 `show component <实体> <类型>`，结合 `list relations` 检查岗位、控制地块及部队节点。六次的标签、实体 ID 及登记顺序逐项一致，合计 876 个“国家 × 日期”样本，非 876 个不同国家。510 个活动样本中，139 个有开局编制、179 个缺国家历史、192 个有历史但缺开局编制。后两组合计 371 个，均有空编制凭据、原编制部件数及所需军官为零；其中 367 个只有两节点空总部，4 个无受控地块、未生成节点。5,100 个活动岗位中 4,621 个在任、479 个空缺，没有一岗多任。日志中相同类别的缺源诊断未按六个书签重复累计。

- `official176` 在既有 `build/frontend-test` 整体构建 Release。短预热的 `countries176` 和 `planes176` 均返回 0；实际跨区港口为 6005→9961，装载量 30，覆盖即时抵港、逐小时行军抵港、同区拒绝、重载及仅分配一次。此处“装载”指验证登船并启航，不代表卸载、登陆战役或自主选址。生产界面 ARG、JAP 的提示、点击、留在本页及 1933 重开也在此前正式预热的 `realCountries174` 通过。
- `interfaces-ctfull176.log`：94 项中 92 项通过，含原生事件与语义绑定两项。旧断言还有两个不匹配：`authoring_diagnostic_contract_probe` 的清单没有覆盖 6 个已有诊断码，`font_package_probe` 预期 3 个字体请求而正式包声明了 4 个（含 `dillen.presentation.font.event_province_title`）。未通过删字体、删诊断或放宽测试消除差异。
- 以 `interfaces-book175_2.err` 为例，`native_assembly.optional_file_missing` 的 21 个追加位置指向 20 个文件，在游戏内容树中逐一忽略大小写查找也没有同名文件。另有 34 个 `leaf_unavailable`，是 3 种未定义单位的引用次数：`sp_artillery_brigade` 18、`mechanized_brigade` 13、`paratrooper_brigade` 3。没有把这些追加或局部缺项解释为整个国家应再建一个总部。
- 区域缺口在 [印巴决议](Dillen-Game/decisions/SF_india_pak_div.txt)（`ENG_9172/5998/9496/9435/9826/9259`）和 [意大利事件](Dillen-Game/events/SF_Itaily_event.txt)（`ROM_3515`）。缺成员会阻止 7 次割让、7 次移除核心和 6 次更改控制者。另见 [战争历史](Dillen-Game/history/wars/Chinesecivilwar.txt) 第 70、95 行日期、[意大利决议](Dillen-Game/decisions/SF_ITA.txt) 第 24 行分支、[同盟事件](Dillen-Game/events/SF_Allice_anti_Asix_1937.txt) 第 48 行修正；均保留诊断，未猜测替代原文。

### 日志定位集成后的游戏时间复验

- `official177` 为原构建目录 Release 整体编译。后续只把日志行启用条件改为正值检查并同步 GUI 和内容摘要。手工投影的行不存在单独的 `target.available`：原条件能查到目标却无法点击。中途 `realLogTarget177` 在修改 GUI 期间检测到摘要变化并按设计停止，不能当作稳定内容的结果。
- `realOpening180` 使用仓库根目录下 `build/frontend-test/debug/Release/gui_renderer_smoke.exe --desktop-session Dillen-Game/assembly/game.dsession --opening-country`，`DILLEN_INITIALIZATION_MODE=memory`。1933 年 CHI 正式预热并进入世界；介绍决议及事件 1001118、外交开关、空海生产详情和师移动通过。第 13 小时 `0x77D3F57D2E8D1559`（AI）在本次来源编号 `972:1895` 耗尽指令预算，未到保存断言。这是相对 `cpu101` 能到第 24 小时的回归，不使用旧结果签收当前版本。没有将耗尽点当作性能根因，也未调整上限。
- `realLogTarget180` 同上命令，另设 `DILLEN_SMOKE_NETWORK=1`、`DILLEN_SMOKE_MANUAL_RISE=1`、`DILLEN_DESKTOP_TRACE_INPUT=1`。正式 1941.12.7 CHI 在本国及流亡起义受控场景生成两条报告。按下／释放命中 `menubar/messagelogbutton`（`.err` 第 21、22 行），焦点设为仙居 5640 且世界版本不变（`.out` 第 187 行）。随后第 9 小时移动算法 `0xBA581348E95A8609` 在 `1302:444` 耗尽预算（`.err` 第 38 行）。定位通过，整条走时回归未通过。
- `interfaces-ctfull180.log` 仍为 92/94，通过项与上述两个未通过的旧断言分开记录。静态审查见 [GUI 记录](Project-Dillen原生GUI接线核查.md#L3)：5 条事件选项列表可唯一解析，119 个 GUI 载荷摘要一致。未用静态结果代替桌面会话。
- 审查时仍需分开处理：没有原文的事件、区域与追加编制等输入；未覆盖完整目标排序与护航的登陆规划；作战计划自由绘制、外部导入导出和多人同步；巡逻日志的实局定位及右键消息设置。上述分别属于资料、游戏接口或验证缺口，不等同于第 9／13／24 小时的指令限制。
- 登陆边界复核：OpenHOI3 的 `CUnitAiPass.cs` 第 230–232 行对已有登陆执行 `CInvasionTick.Run`、`CInvasionPlanner.Prune`，第 260–261 行在轮到该国并完成单位轮次后执行 `Rank` 和 `Plan`。[现有 AI 入口](Dillen-Game/country/mechanisms/algorithms/ai.dalgorithm#L255) 中 `dillen.ai.sealift` 的计划与集结按跨补给区装运验收，不将其计为上述登陆规划接口，亦不以生产登陆舰的脚本存在作为接入证明。

### 空岗与国家范围核对

- 六书签的 192 个“有历史但无开局编制”样本中，174 个已选择文件而文件不存在（忽略大小写去重为 93 个文件），18 个无当日有效 `oob`。按时间顺序，两列分别为 34/2、34/3、31/2、27/2、24/2、24/7。另 139 个有开局编制的样本涉及 77 个不同文件。以截止日、原文先后、国家有无省份及文件实存情况，独立核对 510 条活动样本，与正式装配的三种状态一致。**开局所缺 93 个文件**和运行中 21 个追加位置所缺的 20 个文件是两种用途，不能合并算缺口。
- 无开局选择器的国家：1933 年 CSH、INO；1936 年 CSH、INO、MEC；1941 及 1944 年 INO、MEB；1946 年 INO、UNN；1949 年 INO、ISR、JOR、KOR、PAL、PRK、UNN。没有将 `load_oob` 作为 `oob`，也未用其他剧本的现成编制顶替。
- [国家源表](Dillen-Game/common/countries.txt) 的 149 个键中，按[已有类别声明](Dillen-Game/common/static_content/source_layout.dsource#L135)将共用 `Rebels.txt` 的 REB、FLL、RCM 归为 `rebel`，余下 146 个 `country` 与六次 CLI 输出的标签集合逐项相等。这里的 146 不是按历史是否存在或是否属于主要国家筛选。
- 将各书签活动国的十个岗位与其本国名册独立交叉核对。静态读取同时识别 `ministers` 和 `Ministers`，剔除注释和带引号的内容后提取日期与职务键；在普通国家名册中共识别 6,553 条带开始日期的记录。按 OpenHOI3 `CMinisterPosts` 的新局日期门槛及第一职位不要求专职的条件，仅对**空岗**检查有无候选，未把这次静态对照当成所有任命顺位的证明。
- 479 个空岗中，339 个在 1933 年开局时本国名册尚无到期人选；余下 140 个有到期名册、但无人具备该职务，六书签依次为 20、41、27、27、17、8。未发现空岗已有可用候选。1933 年有 32 个活动国十岗皆空，后五个书签没有。1936 年空岗最多的是 CJD（9）、CXM（5）；CGX、CQM、CXK、CYN 在六个书签均有空岗。不能拿 1936 年上任的人补到 1933 年。

<details>
<summary>本轮缺源清单（按开局国家、书签和运行期调用位置展开）</summary>

以下是六个书签中实际活动过的国家，不是发布包全部文件的完整性承诺。只记录原文和缺口，不表示应当创建同名空文件。

**国家历史缺失（37 个不同标签）**：`BEL`、`CRO`、`CUB`、`CZE`、`DEN`、`DFR`、`DOM`、`ECU`、`EST`、`GUA`、`HAI`、`HOL`、`HON`、`ICL`、`IRE`、`LAT`、`LIB`、`LIT`、`LUX`、`MEX`、`MON`、`NIC`、`NOR`、`NZL`、`PER`、`POR`、`RSI`、`SAF`、`SAL`、`SAU`、`SCH`、`SLO`、`SWE`、`TAN`、`URU`、`VEN`、`VIC`。

**已选但没有对应文件的开局编制**。按国家分组，括号是选用该文件的书签年份，不是推定的部队年代。文件名相对于 `Dillen-Game/history/units/`，保留选择器原文；链接指向写下该文件名的国家历史行，而非缺文件。

| 国家 | 缺失文件（书签） |
|---|---|
| AFG | [`AFG_1936.txt`](Dillen-Game/history/countries/AFG%20-%20Afghanistan.txt#L91)（1933、1936）；[`AFG_DayOfInfamy.txt`](Dillen-Game/history/countries/AFG%20-%20Afghanistan.txt#L187)（1941）；[`AFG_1944.txt`](Dillen-Game/history/countries/AFG%20-%20Afghanistan.txt#L200)（1944、1946、1949） |
| ALB | [`ALB_1936.txt`](Dillen-Game/history/countries/ALB%20-%20Albania.txt#L85)（1933、1936） |
| ARG | [`ARG_1936.txt`](Dillen-Game/history/countries/ARG%20-%20Argentina.txt#L18)（1933、1936）；[`ARG_DayOfInfamy.txt`](Dillen-Game/history/countries/ARG%20-%20Argentina.txt#L208)（1941）；[`ARG_1944.txt`](Dillen-Game/history/countries/ARG%20-%20Argentina.txt#L226)（1944、1946、1949） |
| AST | [`AST_1936.txt`](Dillen-Game/history/countries/AST%20-%20Australia.txt#L91)（1933、1936）；[`AST_DayOfInfamy.txt`](Dillen-Game/history/countries/AST%20-%20Australia.txt#L241)（1941）；[`AST_1944.txt`](Dillen-Game/history/countries/AST%20-%20Australia.txt#L260)（1944、1946、1949） |
| AUS | [`AUS_1936.txt`](Dillen-Game/history/countries/AUS%20-%20Austria.txt#L96)（1933、1936、1946、1949） |
| BHU | [`BHU_1936.txt`](Dillen-Game/history/countries/BHU%20-%20Bhutan.txt#L92)（1933、1936）；[`BHU_DayOfInfamy.txt`](Dillen-Game/history/countries/BHU%20-%20Bhutan.txt#L188)（1941）；[`BHU_1944.txt`](Dillen-Game/history/countries/BHU%20-%20Bhutan.txt#L201)（1944、1946、1949） |
| BOL | [`BOL_1936.txt`](Dillen-Game/history/countries/BOL%20-%20Bolivia.txt#L91)（1933、1936）；[`BOL_DayOfInfamy.txt`](Dillen-Game/history/countries/BOL%20-%20Bolivia.txt#L172)（1941）；[`BOL_1944.txt`](Dillen-Game/history/countries/BOL%20-%20Bolivia.txt#L194)（1944、1946、1949） |
| BRA | [`BRA_1936.txt`](Dillen-Game/history/countries/BRA%20-%20Brazil.txt#L18)（1933、1936）；[`BRA_DayOfInfamy.txt`](Dillen-Game/history/countries/BRA%20-%20Brazil.txt#L191)（1941）；[`BRA_1944.txt`](Dillen-Game/history/countries/BRA%20-%20Brazil.txt#L213)（1944、1946、1949） |
| BUL | [`BUL_1936.txt`](Dillen-Game/history/countries/BUL%20-%20Bulgaria.txt#L18)（1933、1936）；[`BUL_DayOfInfamy.txt`](Dillen-Game/history/countries/BUL%20-%20Bulgaria.txt#L192)（1941）；[`BUL_1944.txt`](Dillen-Game/history/countries/BUL%20-%20Bulgaria.txt#L210)（1944） |
| CAN | [`CAN_1936.txt`](Dillen-Game/history/countries/CAN%20-%20Canada.txt#L95)（1933、1936）；[`CAN_DayOfInfamy.txt`](Dillen-Game/history/countries/CAN%20-%20Canada.txt#L210)（1941）；[`CAN_1944.txt`](Dillen-Game/history/countries/CAN%20-%20Canada.txt#L223)（1944、1946、1949） |
| CHL | [`CHL_1936.txt`](Dillen-Game/history/countries/CHL%20-%20Chile.txt#L18)（1933、1936）；[`CHL_DayOfInfamy.txt`](Dillen-Game/history/countries/CHL%20-%20Chile.txt#L182)（1941）；[`CHL_1944.txt`](Dillen-Game/history/countries/CHL%20-%20Chile.txt#L200)（1944、1946、1949） |
| COL | [`COL_1936.txt`](Dillen-Game/history/countries/COL%20-%20Colombia.txt#L18)（1933、1936）；[`COL_DayOfInfamy.txt`](Dillen-Game/history/countries/COL%20-%20Colombia.txt#L189)（1941）；[`COL_1944.txt`](Dillen-Game/history/countries/COL%20-%20Colombia.txt#L211)（1944、1946、1949） |
| COS | [`COS_1936.txt`](Dillen-Game/history/countries/COS%20-%20Costa%20Rica.txt#L18)（1933、1936）；[`COS_DayOfInfamy.txt`](Dillen-Game/history/countries/COS%20-%20Costa%20Rica.txt#L188)（1941）；[`COS_1944.txt`](Dillen-Game/history/countries/COS%20-%20Costa%20Rica.txt#L210)（1944、1946、1949） |
| ENG | [`ENG_1941.txt`](Dillen-Game/history/countries/ENG%20-%20United%20Kingdom.txt#L576)（1941） |
| ETH | [`ETH_1936.txt`](Dillen-Game/history/countries/ETH%20-%20Ethiopia.txt#L18)（1933、1936）；[`ETH_1941.txt`](Dillen-Game/history/countries/ETH%20-%20Ethiopia.txt#L134)（1941）；[`ETH_TheTideHasTurned.txt`](Dillen-Game/history/countries/ETH%20-%20Ethiopia.txt#L140)（1944、1946、1949） |
| FIN | [`FIN_1936.txt`](Dillen-Game/history/countries/FIN%20-%20Finland.txt#L18)（1933、1936）；[`FIN_DayOfInfamy.txt`](Dillen-Game/history/countries/FIN%20-%20Finland.txt#L207)（1941） |
| FRA | [`FRA_DayOfInfamy.txt`](Dillen-Game/history/countries/FRA%20-%20France.txt#L415)（1941） |
| GRE | [`GRE_1936.txt`](Dillen-Game/history/countries/GRE%20-%20Greece.txt#L18)（1933、1936） |
| HUN | [`HUN_1936.txt`](Dillen-Game/history/countries/HUN%20-%20Hungary.txt#L18)（1933、1936）；[`HUN_DayOfInfamy.txt`](Dillen-Game/history/countries/HUN%20-%20Hungary.txt#L196)（1941）；[`HUN_1944.txt`](Dillen-Game/history/countries/HUN%20-%20Hungary.txt#L214)（1944） |
| IRQ | [`IRQ_1936.txt`](Dillen-Game/history/countries/IRQ%20-%20Iraq.txt#L75)（1933、1936） |
| ITA | [`ITA_1936.txt`](Dillen-Game/history/countries/ITA%20-%20Italy.txt#L18)（1933、1936） |
| LEB | [`LEB_1944.txt`](Dillen-Game/history/countries/LEB%20-%20Lebanon.txt#L60)（1944、1946、1949） |
| MAN | [`MAN_DayOfInfamy.txt`](Dillen-Game/history/countries/MAN%20-%20Manchukuo.txt#L183)（1941） |
| NEP | [`NEP_1936.txt`](Dillen-Game/history/countries/NEP%20-%20Nepal.txt#L92)（1933、1936）；[`NEP_DayOfInfamy.txt`](Dillen-Game/history/countries/NEP%20-%20Nepal.txt#L190)（1941）；[`NEP_1944.txt`](Dillen-Game/history/countries/NEP%20-%20Nepal.txt#L203)（1944、1946、1949） |
| OMN | [`OMN_1936.txt`](Dillen-Game/history/countries/OMN%20-%20Oman.txt#L68)（1933、1936）；[`OMN_DayOfInfamy.txt`](Dillen-Game/history/countries/OMN%20-%20Oman.txt#L158)（1941）；[`OMN_1944.txt`](Dillen-Game/history/countries/OMN%20-%20Oman.txt#L171)（1944、1946、1949） |
| PAN | [`PAN_1936.txt`](Dillen-Game/history/countries/PAN%20-%20Panama.txt#L18)（1933、1936）；[`PAN_DayOfInfamy.txt`](Dillen-Game/history/countries/PAN%20-%20Panama.txt#L191)（1941）；[`PAN_1944.txt`](Dillen-Game/history/countries/PAN%20-%20Panama.txt#L210)（1944、1946、1949） |
| PAR | [`PAR_1936.txt`](Dillen-Game/history/countries/PAR%20-%20Paraguay.txt#L18)（1933、1936）；[`PAR_DayOfInfamy.txt`](Dillen-Game/history/countries/PAR%20-%20Paraguay.txt#L187)（1941）；[`PAR_1944.txt`](Dillen-Game/history/countries/PAR%20-%20Paraguay.txt#L205)（1944、1946、1949） |
| PHI | [`PHI_1936.txt`](Dillen-Game/history/countries/PHI%20-%20Philippines.txt#L18)（1933、1936）；[`PHI_DayOfInfamy.txt`](Dillen-Game/history/countries/PHI%20-%20Philippines.txt#L178)（1941） |
| POL | [`POL_1936.txt`](Dillen-Game/history/countries/POL%20-%20Poland.txt#L18)（1933、1936） |
| PRU | [`PRU_1936.txt`](Dillen-Game/history/countries/PRU%20-%20Peru.txt#L18)（1933、1936）；[`PRU_DayOfInfamy.txt`](Dillen-Game/history/countries/PRU%20-%20Peru.txt#L197)（1941）；[`PRU_1944.txt`](Dillen-Game/history/countries/PRU%20-%20Peru.txt#L219)（1944、1946、1949） |
| ROM | [`ROM_1936.txt`](Dillen-Game/history/countries/ROM%20-%20Romania.txt#L18)（1933、1936）；[`ROM_DayOfInfamy.txt`](Dillen-Game/history/countries/ROM%20-%20Romania.txt#L214)（1941）；[`ROM_1944.txt`](Dillen-Game/history/countries/ROM%20-%20Romania.txt#L232)（1944） |
| SIA | [`SIA_DayOfInfamy.txt`](Dillen-Game/history/countries/SIA%20-%20Siam.txt#L188)（1941）；[`SIA_1944.txt`](Dillen-Game/history/countries/SIA%20-%20Siam.txt#L205)（1944） |
| SIK | [`SIK_1936.txt`](Dillen-Game/history/countries/SIK%20-%20Sinkiang.txt#L18)（1933、1936）；[`SIK_DayOfInfamy.txt`](Dillen-Game/history/countries/SIK%20-%20Sinkiang.txt#L198)（1941）；[`SIK_1944.txt`](Dillen-Game/history/countries/SIK%20-%20Sinkiang.txt#L202)（1944） |
| SOV | [`SOV_1936.txt`](Dillen-Game/history/countries/SOV%20-%20Soviet%20Union.txt#L19)（1933、1936） |
| SPA | [`SPA_DayOfInfamy.txt`](Dillen-Game/history/countries/SPA%20-%20Nationalist%20Spain.txt#L258)（1941）；[`SPA_1944.txt`](Dillen-Game/history/countries/SPA%20-%20Nationalist%20Spain.txt#L276)（1944、1946、1949） |
| SPR | [`SPR_1936.txt`](Dillen-Game/history/countries/SPR%20-%20Republican%20Spain.txt#L118)（1933、1936） |
| SYR | [`SYR_1944.txt`](Dillen-Game/history/countries/SYR%20-%20Syria.txt#L42)（1946、1949） |
| TIB | [`TIB_1936.txt`](Dillen-Game/history/countries/TIB%20-%20Tibet.txt#L91)（1933、1936）；[`TIB_DayOfInfamy.txt`](Dillen-Game/history/countries/TIB%20-%20Tibet.txt#L183)（1941）；[`TIB_1944.txt`](Dillen-Game/history/countries/TIB%20-%20Tibet.txt#L196)（1944、1946、1949） |
| TUR | [`TUR_1936.txt`](Dillen-Game/history/countries/TUR%20-%20Turkey.txt#L18)（1933、1936）；[`TUR_DayOfInfamy.txt`](Dillen-Game/history/countries/TUR%20-%20Turkey.txt#L197)（1941）；[`TUR_1944.txt`](Dillen-Game/history/countries/TUR%20-%20Turkey.txt#L215)（1944、1946、1949） |
| USA | [`USA_1941.txt`](Dillen-Game/history/countries/USA%20-%20USA.txt#L514)（1941） |
| YEM | [`YEM_1936.txt`](Dillen-Game/history/countries/YEM%20-%20Yemen.txt#L68)（1933、1936）；[`YEM_DayOfInfamy.txt`](Dillen-Game/history/countries/YEM%20-%20Yemen.txt#L158)（1941）；[`YEM_1944.txt`](Dillen-Game/history/countries/YEM%20-%20Yemen.txt#L171)（1944、1946、1949） |
| YUG | [`YUG_1936.txt`](Dillen-Game/history/countries/YUG%20-%20Yugoslavia.txt#L18)（1933、1936）；[`YUG_1944`](Dillen-Game/history/countries/YUG%20-%20Yugoslavia.txt#L177)（1944、1946、1949） |

**运行时追加引用**。下列源位置和文件名使用 `native_assembly.optional_file_missing` 的小写规范路径，行号对应当前装配源。此表是可选引用的静态结果，不能据此推断该事件已发生。

| 缺失文件 | 原文引用位置 |
|---|---|
| `anschlussoob.txt` | [`events/anschlussofaustria.txt:66`](Dillen-Game/events/AnschlussOfAustria.txt#L66) |
| `chi_mechine_army.txt` | [`decisions/sf_china_liberate_war.txt:213`](Dillen-Game/decisions/SF_China_liberate_war.txt#L213) |
| `csy_1949(2).txt` | [`events/sf_kmt_uprise.txt:191`](Dillen-Game/events/SF_KMT_uprise.txt#L191) |
| `ddr_amry1.txt` | [`decisions/sf_dfr_ddr.txt:30`](Dillen-Game/decisions/SF_DFR_DDR.txt#L30) |
| `destroyers_for_bases.txt` | [`events/theundeclaredwar.txt:18`](Dillen-Game/events/TheUndeclaredWar.txt#L18) |
| `dfr_amry.txt` | [`decisions/sf_dfr_ddr.txt:63`](Dillen-Game/decisions/SF_DFR_DDR.txt#L63) |
| `eng_nor.txt` | [`decisions/sf_ger_nothern_eroup.txt:49`](Dillen-Game/decisions/SF_GER_nothern_eroup.txt#L49) |
| `eng_spr.txt` | [`events/sf_spansh.txt:270`](Dillen-Game/events/SF_Spansh.txt#L270) |
| `ger_ita_army.txt` | [`events/sf_itaily_event.txt:43`](Dillen-Game/events/SF_Itaily_event.txt#L43) |
| `kor_amry.txt` | [`decisions/sf_korean.txt:98`](Dillen-Game/decisions/SF_Korean.txt#L98) |
| `kor_amry1.txt` | [`decisions/sf_korea_war.txt:44`](Dillen-Game/decisions/SF_Korea_war.txt#L44) |
| `kor_amry2.txt` | [`decisions/sf_korea_war.txt:66`](Dillen-Game/decisions/SF_Korea_war.txt#L66) |
| `ouslok_army.txt` | [`events/sf_itaily_event.txt:74`](Dillen-Game/events/SF_Itaily_event.txt#L74) |
| `pol_nave.txt` | [`decisions/sf_poland.txt:140`](Dillen-Game/decisions/SF_Poland.txt#L140) |
| `pol_save.txt` | [`decisions/sf_poland.txt:33`](Dillen-Game/decisions/SF_Poland.txt#L33) |
| `pol_was.txt` | [`decisions/sf_poland.txt:111`](Dillen-Game/decisions/SF_Poland.txt#L111) |
| `pol_west.txt` | [`decisions/sf_poland.txt:71`](Dillen-Game/decisions/SF_Poland.txt#L71) |
| `prk_amry.txt` | [`decisions/sf_korea_war.txt:20`](Dillen-Game/decisions/SF_Korea_war.txt#L20)、[`decisions/sf_korean.txt:67`](Dillen-Game/decisions/SF_Korean.txt#L67) |
| `sov_first_join_army.txt` | [`decisions/sf_sov_invassion_poland.txt:132`](Dillen-Game/decisions/SF_Sov_invassion_Poland.txt#L132) |
| `taiwan_1950.txt` | [`decisions/sf_china_liberate_war.txt:347`](Dillen-Game/decisions/SF_China_liberate_war.txt#L347) |

</details>

## 2026-12-28 玩家开局、军事接线和连续结算

本节覆盖 12 月 27 日记录中的失败样本，不抹去旧版本的失败证据。以 `build/frontend-test` 下的 Release 为准；日志名统一带 `interfaces-` 前缀。正式样本使用 258 轮补给预热；缩短至 3 轮的排错结果只用来解释因果。本次调整的部署、补给、事件和 AI 规则由内容声明或已注册脚本提供，没有把国家、兵种或日期条件写入通用引擎。未接 Laya／JeV，没有修改本地化或更改调度策略。

| 范围 | 接线和结果 | 限制 |
|---|---|---|
| 选剧本和选玩家 | [会话](Dillen-Game/assembly/game.dsession)声明书签来源。[初始化层](Project-Dillen/src/Initialization_Layer/session_builder.cpp#L686)按唯一日期准备完整世界；正式桌面在缓存缺失时直接报错，不在选剧本时重建。选玩家时只绑定控制权、预抽取的首次复核时刻、收件池和外交窗口，不重跑国家或省份初始化。 | 选玩家后允许首次展示查询和玩家相关投影。真正的建军、建单、改隶仍应在发生时提交。见[准备、重复记账及指令上限](Project-Dillen性能重构备忘录.md#L50)。 |
| R14-01～03：现役、生产和补给 | [名册](Dillen-Game/units/native/officers.dsource)随合编、拆并、伤亡、空降及事件移除而更新；组织度国别输入不再按部件重复生产。`realOps219` 通过拆分、调隶、付费改装、撤销、手动与按令部署，返回原开局。`realFund185` 的已付费制造分支也能交付。 | 制造用例在验证投入后推进到临近完工，不是自然跑过整个长工期。名册有 952 个不同的引用并不表示父级都正确，旧样本中有 42 条父级过时。 |
| R14-03：补给边界 | [追加编制](Dillen-Game/events/source_layout.dsource)只对新装载的叶节点刷新科技、勤务与运输属性。[需求](Dillen-Game/country/native/initialization/supply_demands.dsource)分开远征军的属性来源与实领国家；[分配](Dillen-Game/country/native/initialization/supply_network.dsource)区分流亡国库存、实际首都省池、归还别名和无本土分配。叛军不凭空取得国家补给或友军关系。 | `occupied_no_local_distribution` 是全境有已核实外方控制、无可用本土分配时的省份凭据，不将未知国家库存标记为零。已结算不等于已足额送到。 |
| R14-04～07：战斗、运输和角色 | `realIf221` 验证空战、海战、旁观方不可见、航空返航、破交与账本、战区重建；`realService221` 通过海空移动条件与外交行为回归。[海运](Dillen-Game/units/native/ai_sealift_board.dsource)区分到港登船与同一补给区内候船；编队等待时仍检查敌对情况。 | 空投计划使用受控兵种，未发现可供自然开局直接调用的 `paratrooper_brigade` 定义。不会把存在同名兵牌当成兵种已定义。 |
| R14-08～15：外交与经济 | `realService221` 通过历史关系、通行、互不侵犯、同盟、阵营、贸易、参战、宣战、来信、解除和恢复。`realIf221` 验证带 AI 的日结、补给航线恢复、科研入队、重复授权被拒、读档、实际跨国收入和手动航线保留。`realVict185` 验证 15 项目标选择、持有日期和重载，AI 开关两分支均通过。 | 1936 SOV 玩家样本 `scope36CHC221` 核对 CHC 的实际资金及余数，五次日结不再出现负库存。按参考日末顺序处理有省池映射的实存资金，不将缺失历史当零，不免除借款本金。 |
| R14-16：登陆规划 | [算法调度](Dillen-Game/country/mechanisms/algorithms/ai.dalgorithm)接入[基地、滩头与排名](Dillen-Game/units/native/ai_invasion.dsource)、[选兵和护航](Dillen-Game/units/native/ai_invasion_units.dsource)、[进行中的命令与释放](Dillen-Game/units/native/ai_invasion_orders.dsource)。战略规划和普通调兵共同尊重占用标识。海运请求按出发地组织，不把同一海图按船复制。 | 策略夹具与实局分别记录；一次派单不能证明所有计划都能登陆获胜。地图作战计划自由绘制、外部文件交换及多人同步是独立界面范围。 |
| R14-17：事件 | 选玩家前分别预备两种接收对象表；资格在执行时重验。`realIf221` 仍验证玩家手选、批量与回滚。 | [资料清单](Project-Dillen游戏原生内容接入进度记录表.md#L90)中的缺目标、区域、追加编制等没有原文，不按成功记账。 |
| 图形与操作 | 指挥线按地表弯曲分段、处理接缝和不足像素的投影；OOB 状态文字统一锚点和裁剪，所有文字走无插值采样；空军任务日期、姿态、优先权、轨道与按钮按原控件关系排版。见[GUI 核验](Project-Dillen原生GUI接线核查.md#L37)。 | 战斗单位和窗口名称均复用原内容。原文件缺独立的 `MessageSettingWindow`；主菜单的消息分类页不能当作单条消息的右键设置窗。 |

### 2026-12-28：正式连续走时与消耗下限

[六书签账目](Project-Dillen性能重构备忘录.md#L118)和 [Lua 调用](Project-Dillen原生lua桥接备忘录.md#L926)使用正式游戏内容。每局从未推进的预制书签独立激活一名玩家，所有国家照常执行；不把不同玩家的时数连成一盘。下表文件名省略 `build/frontend-test/interfaces-` 和 `.out/.err`。

| 开局／玩家 | 日志名 | 连续小时／日界 | 核验结果 |
|---|---|---:|---|
| 1933.1.1 CHI | `march33_235` | 768／32 | 第 13 小时 AI 35,252,618 条，跨月后仍可继续。 |
| 1936.1.1 SOV | `march36_235` | 144／6 | 第 24 小时日结 223,371,120 条，超过原 216,000,000，已提交。 |
| 1941.12.7 CHI | `march41_235` | 624／26 | 第 9 小时移动 25,688,076 条；跨过第 341 小时舰队经验、第 454 小时登陆发令和年界。 |
| 1944.6.22 FRA | `march44_235` | 240／10 | 第 120 小时日结 586,962,173 条；第 126、129 小时海运凭据已结算。 |
| 1946.5.1 ENG、1949.10.1 USA | `march46_235`、`march49_235` | 各 168／7 | 逐日核对首都省池、资源、流亡身份、政治池和军官来源。 |
| 1933 CHC／JAP／TIB，1936 CSD／ARG／GER | `march33〈tag〉_235`、`march36〈tag〉_235` | 各 24／1 | 六个额外玩家逐个重开；核对 8、9、12、13、23、24 小时及开局。 |

- 合计 6 个开局、11 个不同玩家国、12 局、2,256 小时、94 次日界。18,048 条小时算法记录，每局每小时 8 个不同标识，无缺项或重复，无预算回滚。172 个快照点共 25,112 条国家记录；未见供给预热重启、重复首都池、重复登陆占用或已登记供给缺口。不是所有部队都满补给，也不是性能达标报告。
- 已知部件的最小补给消耗由[内容声明](Dillen-Game/common/static/definitions/supply.dstatic#L15)控制，当前 0.05。六个开局按日期顺序分别检查了 3,345、3,443、8,962、13,432、5,765、5,740 个供给组件，含编队汇总。用 [clock_audit.py](Project-Dillen/debug/clock_audit.py#L117) 逐点重新枚举，不把缺字段、未结算、无油耗或实际空仓改成 0.05。1944 第 24 小时新增 417 个只有基数的部件，第 48 小时全部获得需求；同期新增的 16 个第 72 小时全部结算。
- 实际业务在通用命令执行器之外的[登陆派单](Dillen-Game/units/native/ai_invasion_orders.dsource#L522)、[部件属性](Dillen-Game/technology/native/algorithms/unit_attributes.dsource#L966)、[发放交卸](Dillen-Game/country/native/initialization/supply_network.dsource#L4338)等声明中。现有历史资料缺口、未命中脚本、自由计划编辑与多人同步不据本表关闭。

#### 2026-12-28：补给和命令的实际交互复验

以下为同一 Release 中的 `gui_renderer_smoke.exe --desktop-session Dillen-Game/assembly/game.dsession --opening-country`，真实书签要求 `DILLEN_INITIALIZATION_MODE=required`。表中缩写指 `DILLEN_SMOKE_〈名称〉=1`，日志同前。属于验收用例，受控布置不当作自然战役。启动时 [CheckUnknownWindow](Project-Dillen/tests/desktop_session_scenario.hpp#L788) 先用独立的窗口拼写错误夹具检查错误处理；这段无原生文档、无语义程序构建、无历史命令的测试记录不属于正式选剧本。由实际输入指纹开始计数。游戏执行文件没有该测试前置。

| 标识 | 条件 | 复核 |
|---|---|---|
| `realOpening235` | `BOOKMARK_SWEEP ORDERS AIR_COMMIT OFFICER_SOURCES` | 先封存 6 个开局，按顺序切到其余五个再回 1933；全部显示 `without deferred work`。核对军官来源、事件、待命、同步抵达、空军时间和区域。[多分辨率与逐像素检查](Project-Dillen原生GUI接线核查.md#L45)单列。 |
| `naval237`、`discharge236` | `NAVAL WEATHER_FLEET`；`CARRIER EMBARK` | 德国潜艇直接向 10518；波罗的海任务中心 10514，首轮目标 10513。日本舰队直航 11773，巡逻时保留该中心，首轮先驶向 11728。东京编组手动装卸后下属关系保持。对照 `CPatrol.Move` 的近区选择，[断言](Project-Dillen/tests/desktop_session_scenario.hpp#L5214)分别验证任务中心、实际目的地、邻接、路线、发布者、姿态及优先权，未把巡逻算法改成直航。基尔悬停至 10515 显示 341 km，舰队航程 2200 km。 |
| `reserve236`、`patrol235`、`deck236` | `CARRIER RESERVE`；`NAVAL_BATTLE PATROL_LOG`；`NAVAL_BATTLE DECK_BATTLE` | 6 艘预备舰和 8 艘巡逻舰实际交换两对；第 5 小时同一区域防御姿态放弃、进攻姿态可接敌；另一场真实战斗有 26 艘舰，2 个舰载飞行单位在海上保护值勤。 |
| `airborne235`、`opposed236` | `AIRBORNE`，后一局另设 `OPPOSED_DROP` | 两个受控投放目的地分别为 9441、9525，第 25 小时完成 `settled_paradrop`。后者额外命中空降惩罚 -500、效率 500。这是战斗修正，不是负补给消耗。两次都推进至第 48 小时并保存。未补造缺失兵种定义。 |
| `landing236` | `CARRIER LANDING SUPPLY_RECEIPTS` | 1936.1.1 东京装载两支编队，占用 40；正常逐小时推进，[第 324 小时在名古屋完成登陆](Project-Dillen/tests/desktop_session_scenario.hpp#L5441)，占用降为 0。至第 336 小时保存 184,415,557 字节。不是只验证开局可发单。 |
| `resist237` | `NETWORK NETWORK_AI MANUAL_RISE SUPPLY_RECEIPTS OFFICER_SOURCES` | 1941 中国，两次调用 `resistance_orders` 完成受控资格与命令检查。日界后逐单位查验 2,260 条携行记录，含 107 条借用和 22 条占领，军官来源由 6,617 变为 6,616。 |
| `deploy238` | `1936 DEPLOY REPEAT_BRIGADE SUPPLY_RECEIPTS OFFICER_SOURCES` | 1936 中国，添加重复旅后移除一旅，两旅师订单 6 经实际 `max_prio` 置顶。GUI 设计时显示 150 日，测试还会更改法律；第 24 小时真实拨款使进度达到 1，权威工期此时为 153 日。旧 `deploy237` 按原报价跳进度，少了 3 日，误报未完工。[现测试](Project-Dillen/tests/desktop_session_scenario.hpp#L2465)只在确认真实投入后跳过中间工期，第二次日结后按来源项目与新完工 ID 核实，89 个可选地点，手动部署后名册 132→133、待部署项清零。未改玩法工期。 |

- `script239`：在 `realOpening235` 的条件上增加 `SCRIPT SUPPLY_RECEIPTS`，书签往返、事件选择、空军时间和区域操作通过，24 小时存档 182,174,875 字节。接口自检段 348 次成功，另一次未注册模型版本被按预期拒绝。[逐入口计数](Project-Dillen原生lua桥接备忘录.md#L926)分别列出连续推进、专项、接口自检，不把测试调用当作实局触发。
- `paidStages237`：同一构建的 `native_interaction_panel_probe.exe --assembly-funded-operations`，从[装配测试专用断点](Project-Dillen/tests/assembly_acceptance.hpp#L231)核对网络阶段再继续。该用例使用 `DILLEN_INITIALIZATION_MODE=auto`；`required` 不提供测试用中间开局，正式游戏不走此断点。GER 解编两师后人力 16.98，需求 12.67，完成征募、调拨、付费改编和取消。两条分支分别推进到第 96 小时，手动和按原上级自动部署均通过，返回原开局。另 `realFull235` 的 `--assembly` 覆盖 146 个国家、其中 92 个活跃，抽验 10 条命令，存档 180,236,461 字节。
- `official239` 原目录 Release 整体构建成功。`ctest --test-dir build/frontend-test -C Release --output-on-failure`（`interfaces-ctfull239.log`）66.71 秒，93/94。唯一失败 #54 `authoring_diagnostic_contract_probe`：基线已有的 `dillen.authoring.` 诊断 `context_condition_input_duplicate`、`context_namespace`、`invocation_input_invalid`、`invocation_mode_invalid`、`lua_duplicate`、`script_result` 尚未列入冻结清单。未改动该清单或放宽验收。

## 2026-12-29 决议、生产与军事显示

- **决议只走一套声明**。[正式布局](Dillen-Game/assembly/interactions/decision_layouts.dsource#L50)把 `potential` 作为目录可见性、`allow` 作为执行条件，提交时重验两者。省略 `allow` 视为通过。外交页不再保留只能变灰的旧目录；同一开窗期间状态改变后允许条目出现、消失、锁定和解锁。名称与问号仍可用于查看灰色条目，勾选必须满足执行资格。见[绑定](Dillen-Game/assembly/interactions/decisions.dasset#L9)和[状态转换测试](Project-Dillen/tests/assembly_event_options_cases.hpp#L354)。
- **来源核查**。删除了仅由旧探针装配的 `decisions/source_layout.dsource`、`decisions/history_effects.dsource`；[来源探针](Project-Dillen/tests/native_source_layout_probe.cpp#L905)也改用正式事件和决议布局。[历史已采纳记录](Dillen-Game/history/countries/source_layout.dsource#L22)仍按书签日期重放同一份 `effect`，不是再让玩家执行一次。该次使用的定点修复表已撤销，原文复验与编号对照见下一节。正式解析得到 284 项外交决议，36 项省略 `allow`。
- **生产**。[需求查询](Dillen-Game/assembly/production/production_ic_queries.dasset#L70)读同日账本，区分缺来源、已知零、需求、分配与实支。开局报价不预扣，落后且允许升级的非装备学说免费进一级，装备不免费升级。增援不再因静态表中定义了没有生效读取方的 `disrupt_production` 而一律判为缺修理修正。工业援助的“分发”调整有效协议权重和锁定状态，不是额外的国内 IC 需求。[调用表](Project-Dillen原生lua桥接备忘录.md#L1009)。
- **行军、换港**。指挥线和兵牌共享[实际显示尺度](Project-Dillen/lib/map/native/dillen_map_bridge.cpp#L1668)，相机预览不复用错误尺度的旧线。[路线](Dillen-Game/assembly/statistics/military_counters.dasset#L180)按敌对控制、进攻段与命令选择原有纹理，撤退优先。海军对港口图标的右键命令使用图标所属省份，而非图标下方海面；[普通右键](Dillen-Game/assembly/statistics/military_actions.dasset#L358)按空载换港、载兵运输、海区移动分派，Ctrl＋右键仍打开[战术面板](Dillen-Game/assembly/statistics/military_panel.gui#L205)。下单、首小时更换母港、航程结束入港是不同状态。
- **图形**。[原生进度图标](Project-Dillen/lib/presentation/gui/gui_interpreter.cpp#L6365)没有显式旋转中心或动态角度时用原生弧度和左下像素中心；兵力与组织度的布局、绘制和命中共用变换。[Arial16chi 字形](Dillen-Game/presentation/fonts/assets/arial16chi.dasset#L10)仅调整指定字页的墨迹阈值与两个采样起点，保留原始字号、颜色、字库和最近邻采样，不改语言表。

### 核对口径

- **决议。** 62 份原文共 284 项，248 项显式写出 `allow`，36 项省略。以 1933、1936、1941、1944、1946、1949 六个开局的活跃国家（分别 94、92、80、82、80、82）逐项查询 `potential`、`allow` 和提交预检，144,840 组均有结果，预检与两个条件的合取一致。该统计不是 144,840 次实际执行。另在同一目录做隐藏→锁定→可执行→锁定→隐藏，4 次不可提交状态下的真实提交都被拒绝。1933 年 CHI 的 [NanChang_war_JiangXi_Commist](Dillen-Game/decisions/SF_Anti_koumingtang.txt#L5) 与 [China_CivilWar3](Dillen-Game/decisions/SF_China_liberate_war.txt#L61) 都是可见而不可执行，后者的 `China_CivilWar` 全局旗帜在 `allow` 内，不能据此隐藏。
- **地图和战斗。** 正式 OpenGL 隐窗在相机连续远离和拉近时检查兵牌与指挥线：106→0→106；普通右键连云港图标直接从宁波发出换港命令，Ctrl＋右键同一图标打开海军面板。另验普通移动与咸宁进攻分别选中原绿色和红色路线。陆、海左右和空军四套参战行均用原生 `combat.gui`、`combat.gfx` 检查两条独立竖条及命中位置。
- **军港数据边界。** 原始历史中有军港的 476 处省份里，南通 5474 的港口点落在陆地 14183，宝山 14185 缺港口点。依照 OpenHOI3 的 `CMapPorts` 和 `CGameStateLoader`，在[历史投影](Dillen-Game/country/native/initialization/history_projection.dsource#L13)中不激活没有出海关系的军港，未改原文或坐标、未就近猜测海域。六个开局分别有 470、470、472、473、474、474 个生效军港，均有唯一出海关系。

- **决议来源边界。** 目录与提交资格通过不等于每项后果的外部素材齐全。正式绑定仍报告 15 处可选编制引用（14 个不同文件）未挂载；[两处日本决议](Dillen-Game/decisions/SF_jap_EasternAsianWar.txt#L96)引用的后续事件 `390091`、`390096` 缺失；印度分治中有 6 个 `ENG_*` 区域键无定义。[意大利决议](Dillen-Game/decisions/SF_ITA.txt#L24)的组织度条件在该次验收中未解析，后续已改正，见下一节。以上未补造原文、编制或事件。
- **独立核账。** 逐书签从首日部队需求、补给出口和进口、国家与科技修正重算 Q15 补给 IC，94、92、78、80、80、84 份同日记录与账本的定点值和千分位读数逐项一致，合计 508 份，其中 94 份涉及进出口。1949 首日结算后才启用的三个国家没有同日扣款，未用开局值凑数。跨日样本与援助实测见[原生 Lua 桥接记录](Project-Dillen原生lua桥接备忘录.md#L1028)。

- **最终复验。** Release 的 `native_interaction_panel_probe --assembly` 完成（146 国、92 个活跃国家、3,633.34 秒）。`ASSEMBLY_IC_SPENDING` 开局和日结各 92 份，`ASSEMBLY_SERVICE_NAVAL_REBASE` 检查 470 处军港、5425→5478 航行 3 小时，`ASSEMBLY_DECISION_LIVE` 拒绝 4 次无资格提交，最终 `ASSEMBLY_PASSED`。独立 CTest 93/94；唯一失败为 `authoring_diagnostic_contract_probe`，本轮之前已有 6 个解析诊断码未登记，没有更改该契约或跳过测试。

## 2026-12-29 原文修正、滑块、部队详情和占领显示

- **显示与执行分开。** [华北决议](Dillen-Game/decisions/SF_China_liberate_war.txt#L61)仅把 `China_CivilWar` 前移到 `potential`。国家、交战、北平控制等原条件继续生效；未采纳和早于 1947 年仍在 `allow`。阶段未到时目录无行；阶段已到、其余显示条件都满足但已采纳或年份不符时保留灰行。执行再核验两项。 [预览](Dillen-Game/assembly/interactions/decisions.dasset#L11)按同一目录条目 ID 复核；当该条目不再可见时关闭并清除选择，不能以同标题、同位置的其他条目替代。只失去执行资格时仍可查看说明。
- **不再覆写解析输入。** 73 条行号修补涉及 49 份原文、202 处改写，已撤掉修补表及前端替换、自动补块路径。直接按层级修复 66 份正式编制文件及 52 份独立剧本文本，其他决议、事件、国家、将领和战争史也直接修订。德国分支仅删无值的 `controls =`；[意大利](Dillen-Game/decisions/SF_ITA.txt#L25)保留对法、英交战两个备选项，第三项须法西斯党执政且组织度至少 75。[内战史](Dillen-Game/history/wars/Chinesecivilwar.txt#L70)两条退出日期按确认分别为 1949.9.1 和 1950.5.1。
- **核验范围。** 排除注释与字符串中的括号，14,965 份结构化文本未见括号失配或引号未闭合。[正式语法前端验收](Project-Dillen/tests/native_source_layout_probe.cpp#L578)另对历史目录 12,873 份文本逐份解析，含 265 份主编制与 1,825 份独立剧本文本；后者没有因此自动装入正式书签。62 份决议共 284 项，248 项显式写出 `allow`，36 项省略；105 份事件共 1,321 个唯一数字 ID。
- **编号迁移。** 原来 12 组重号各保留第一条的数字，另 13 条独立编号，8 处调用直接改原文。华沙、加来等省份调用仍指向原数字。旧保存文件若持有旧临时身份或旧内容摘要，不承诺兼容。

| 旧临时身份 | 现行原文数字 |
| --- | ---: |
| `6501.occurrence.2` | `65012` |
| `6502.occurrence.2` | `65022` |
| `19319.occurrence.2` | `193192` |
| `190031.occurrence.2` | `1900312` |
| `203121.occurrence.2` | `2031212` |
| `203121.occurrence.3` | `2031213` |
| `300111.occurrence.2` | `3001112` |
| `390030.occurrence.2` | `3900302` |
| `1000004.occurrence.2` | `10000042` |
| `1000005.occurrence.2` | `10000052` |
| `1000006.occurrence.2` | `10000062` |
| `1000039.occurrence.2` | `10000392` |
| `2020216.occurrence.2` | `20202162` |

- **生产。** [原滑块和轨道](Dillen-Game/assembly/production/production_slider_bindings.gui#L21)允许锁定行响应右键。解锁命令校验原掩码与单一位变更，不重分配已有份额；过期拖动不筛掉其余行。全锁时需释放至少两行才能在保持总额的前提下互调。 [分配预览](Dillen-Game/assembly/production/production_ic_queries.dasset#L532)只在有效拖动或调整时重算。仅切换锁位时直接显示当前 Q15 分配，避免余数换行使屏幕金额变化 0.01。
- **部队。** [分队条目](Dillen-Game/assembly/statistics/military_panel.gui#L918)沿用 `counter_size`、`subunit_level` 和原生 [brigade_view](Dillen-Game/presentation/interface/brigadeview.gui#L4)。层级帧与历史型号的罗马数字分开；装备、兵力、组织度、经验和详情读所点单位，不从其他行借用。 [根窗口和子控件](Project-Dillen/lib/presentation/gui/gui_interpreter.cpp#L5985)都在各自锚点上应用一遍动态偏移，详情与部队列表共用 20 像素左侧缩进；表内文字接收滚轮，新选分队从首行开始。
- **地图。** [海军路线](Dillen-Game/assembly/statistics/military_counters.dasset#L209)共用军港图标锚点，海区不改。局内按[实际控制](Dillen-Game/assembly/map/desktop_map.dasset#L293)分组，无国家控制再查叛军；占领方铺底，法理所有方沿用原生斜纹。选国仍以所有者为底色。边界与交汇点随控制权更新，不改写所有权。地图中间产物改为 `DILGL005`，需用同版整包构建。
- **原文之外的缺项。** 正式内容审计仍报告 21 处引用的 20 份编制缺失，34 个团引用的 3 种兵种无定义，7 个区域键、`FRA_ENG_modifier` 及下游事件 390096、390091、1554、517、530 无定义。未代入其他型号、地块或事件。这些诊断与原文能够解析是两个问题。

### 复验依据（原目录 Release）

- `build/frontend-test/interfaces-assemble308.out`：规则装配 146 国、92 个活动国家、10 个命令样本，开局和日结 IC 各核对 92 国。第 35、1060、1062 行分别复验事件分流、华北决议 5 个阶段和意大利执政党及 74／75 边界。后续只调整展示、输入与验收，不将此结果说成每国逐条执行过全部决议。
- 末版 `interfaces-official316.log`：整包构建，6 个开局已备妥。独立 `--assembly-bind` 探针在补给初始化中途暂停，用 `auto` 准备专用检查点（`interfaces-bindfinal316.out`：562 项展示资产、65 份本地化、3 组交互）。正常会话使用 `DILLEN_INITIALIZATION_MODE=required`，不缺包回退。
- `interfaces-desktop316.out`、`interfaces-orders316.out`、`interfaces-navy316.out`：1933、1936 的决议预览和触发、IC 需求锁定与右键恢复、陆军/航空队/舰船切行、装备提示和详情滚动关闭。无窗 GL 截图 `interfaces-brigade316.png`、`interfaces-equipment316.png`、`interfaces-layers316.png`；`interfaces-ports316.err` 中 5621 与 5405 的路径端点和图标中心相差 0 像素。
- `ctest --test-dir build/frontend-test -C Release --output-on-failure`（`interfaces-full316.log`）：93/94。源文、交互、动态偏移、地图模式均通过。唯一失败为已存在的 `authoring_diagnostic_contract_probe`，6 个旧诊断未入冻结清单，未改动清单。
- 2026-12-30 用同一 Release 目录复跑全部 94 项（增加 `--no-tests=error`）：93 通过，1 失败，132.54 秒。仍为上述契约检查，`dillen.authoring.` 下缺 `context_condition_input_duplicate`、`context_namespace`、`invocation_input_invalid`、`invocation_mode_invalid`、`lua_duplicate`、`script_result`。这是现有诊断清单与源码的差异，不计作通过；未修改冻结清单。

## 2026-12-25 维护核查

**状态：第 12–13 合并轮已有正式桌面与内容装配，尚未全量验收。** 以 `18beb62db` 所在工作树核对；本次检查源码、会话和静态清单，没有重建、开窗、推进模拟或重测性能。下方 12 月 21 日的实测反例未获得新的通过证据，不予关闭。

| 范围 | 本次可复核的事实 | 验收边界 |
| --- | --- | --- |
| 启动与展示 | [声明会话](Dillen-Game/assembly/game.dsession) 有 59 个源层声明。正式桌面为 `project-dillen` + SDL3/OpenGL + `map.dgl`，见[启动方法](Dillen-Game/assembly/README.md) | 旧 `apps/game`、`dillen_game.exe`、Godot 记录只属于历史批次；`--initialize-only` 不代表操作或日结通过 |
| 策略与事件 | [Lua 调用位置](Project-Dillen原生lua桥接备忘录.md)复核 42 份声明、275 处直接调用、143 个入口。事件、决议各按 `**/*.txt` 选源，静态扫描分别涉及 105、62 份文件 | 文件选入、生成可执行程序、满足条件、效果提交需分别验证。可选调用、未支持的语句、国家专用策略及来源缺口仍见下方清单 |
| GUI | [复扫结果](Project-Dillen原生GUI接线核查.md)：116 个摘要匹配；2,804 个所选节点中 2,338 个有结构路径，466 个未追到 | “未追到”不是确认缺失；模板、条件显示、点击命令与读档后的状态需要分别查证 |
| 历史与运行 | 1936.1.1 各国编制与内阁来源仍需区分缺文件和缺任职。上次 1941.12.31 SOV 样本出现 AI 实例预算故障，1936.1.1 ENG 样本的补给网络未启用 | 两例不是同一书签，不能推断同一根因。保留各自复现条件，见[性能记录](Project-Dillen性能重构备忘录.md)及下文 |
| 后续轮次 | 第 14 轮沿用 R14-01～17 的原编号与各自关闭条件；第 15 轮未开始 | 已前移或已有样例的子项不等于整项完成。本次不调整工程顺序或性能方案 |

## 原轮次执行约束（按各批次日期理解）

- 2026-11-20用户确定合并轮后续顺序：①顶栏权威读数与通知及直接机制依赖；②列表交互细节；③统一玩家可见性；④正式操作闭环；⑤内部原生GUI与完整游戏流程。本批仅推进①，吞并、贸易、运输等非顶栏直接依赖不在本批扩展；可并行实现、统一集中验收。资源开局缺口继续核实保留逆向的完整初始化路径，不把临时构造零值当作最终初值。

- 一轮会话完成一轮工程及其测试报告；不跨轮扩大范围，不主动拆成多次会话。
- 2026-11-15本次用户明确要求先收拢第七轮再启动第八轮，按这次授权执行；第八轮首项通过不等于整轮完成。
- 未闭合项、规则冲突和风险缺口在对应工作轮询问，不猜测或提前启动无关系统。
- 每轮集中验收并提供实际窗口；记录实际结果，不将旧测试或启动进程等同于新窗口已验证。
- 2026-11-11 起，用户授权直接关闭／重开 Dillen 测试窗口，不再逐次询问；操作前仍核对进程路径，不能关闭其他程序。
- 四处参考依次为 `hoi3_code/CURRENT_INVESTIGATION.txt`、第十五轮 `world_construction_final_summary.txt`、`open_items_final.tsv` 及 `hoi3_code/_ghidra/`。第一轮证据在 `hoi3_code/world_construction_2026-10-15/run_01/`。
- 2026-11-19最新授权：第九轮剩余阻塞统一移交第十四轮，开始第十轮。此安排替代旧批次“不得移交／不得开始第十轮”，不改变既定机制规则、严格拒绝或验收事实；第十四轮承担明确实现债务，不再只是审计。
- 2026-11-19第十轮收尾授权：封存已验收部分，未完成机制具名移交第十四轮R14-08～12；替代此前“第十轮余项不得移交”的进度限制，不把移交写成机制完成。用户随后已启动第十一轮，不把第十轮结果沿用为新轮验收。
- 2026-11-19第十一轮收尾授权：封存已验收的策略基线，经济／科研选择、外交提议、完整军事规划和AI事件选项具名移交第十四轮R14-13～17。旧报告中的“不得封存／移交”仅描述当批状态；移交不是完整AI已经实现，不自动启动第十二轮。
- 2026-11-19最新规划：第12／13轮合并为完整玩家端；用户批准前移必需的权威状态／执行命令，AI自主规划留第十四轮。部队采用2D军牌，其他地图图层仍完成；天气允许使用现有资源；新增显式通用Event模板且完整专属模板优先；未定义的新机制草案另列。已进入实施与集中集成验收；整轮未完成，不封存、不静默移交余项。

## 工程进度

| 轮次 | 工程 | 状态 |
| --- | --- | --- |
| 1 | 世界装载与统一会话 | 已完成本轮实现与自动窗口验收，窗口保留供复核 |
| 2 | 国家、省份与生命周期 | 本轮显式关系与生命周期已完成；最终 7/7，交互窗口已打开，内容缺口列明 |
| 3 | 可运行编制与战争状态 | 已完成确认范围；集中 13/13，编制／战争真实窗口通过，内容缺口列明 |
| 4 | 世界时间与周期更新 | 已按调整范围封存：84 项合并通过（首轮 83/84＋获准修正后的 1/1 复验）；conquer 后续归属以第五轮最新移交表为准 |
| 5 | 事务与运行时装配基线（调整后） | 已按调整范围封存；本批 84/84，真实窗口验收通过；完整玩法未实现，按下表移交 |
| 6 | 本土行军与编制基础（调整后） | 已按确认范围封存；本批集中 83/83＋新版交互 1/1、真实窗口验收通过；完整军事／外交未实现，移交见下表 |
| 7 | 陆战、修正与通行基础（调整后） | 按最新授权封存已验收部分；较大余项逐项转第八至十一轮，不声称完整战斗完成 |
| 8 | 建设／科研队列与静态内容基线（调整后） | 已按授权范围封存：最终84/84、双日期真实窗口与重载通过；余项分类移交，不冒称完整补给／运输／军品完成 |
| 9 | 人物、部队操作、任务、占领与情报 | 按2026-11-19授权收拢已验证增量，剩余阻塞移交第十四轮；85/85回归不等于完整玩法通过，窗口失败记录保留 |
| 10 | 外交历史／通行／直属附庸离战与交互基线（调整后） | 已按授权范围封存；本批85/85与最终真实窗口通过，完整外交／conquer余项登记R14-08～12，不冒充完整外交已实现 |
| 11 | 控制归属、同步政策调用与每日Decision基线（调整后） | 已按授权范围封存；本批85/85及最终真实窗口通过，经济／科研／外交提议／完整军事规划／AI事件选项移交R14-13～17，不冒充完整自主AI |
| 12–13 | 完整玩家操作界面与游戏渲染（合并轮） | 六书签已走开局补给预热；玩家操作、命令、读档和展示有分项证据，资源、事件分支、实际战局及窗口复验仍未封存。见[本轮复核](#2026-12-27-续接与无窗验收) |
| 14 | 自主 AI、剩余机制与覆盖审计 | 已接战区评估、军力划拨、指挥与远征等接口。旧日志中的首日回滚已分项复查，见[跨日验收](Project-Dillen游戏原生内容接入进度记录表.md#L207)；不以时钟递增代替事务成功；保留 R14-01～17 的原验收条件 |
| 15 | 完整游戏验收与稳定版本 | 未开始 |

## 第12–13轮：完整玩家端（2026-11-19起，实施与集中验收中）

### 第12-13轮新架构建立之后的工程方案

1. 只盘点专语尚不能承担的职责
对照原装配层，逐项分为：
- 现有专语已经能表达：直接改写，不新增引擎能力。
- 已有能力但缺少声明或绑定：补游戏内容。
- 确实无法表达：定位最小通用缺口，再补引擎能力。
盘点对象是旧装配层留下的实际职责，不是重新审查、重建整套解释器。输出应明确“原职责在哪里、对应专语怎么写、还缺什么”，避免空泛架构规划。
2. 用专语接替原装配职责
- 参照原装配层已经完成的接线和 OpenHOI3 的实现，将规则计算、数据初始化、主体选择、更新顺序、查询与命令绑定等迁入显式内容。

这里守住两个边界：
- 不是给旧业务 C++ 函数套一个专语调用名称；具体业务必须真正由专语表达和执行。
- 通用窗口、绘制、输入、事务、运算等继续使用现有 C++ 能力，不必把这些基础设施也改写成脚本。
已有 GUI、GFX、本地化和内容声明继续复用，不重设计前端。参考实现与已确认的 Dillen 规则冲突时，以 Dillen 规则为准；未定含义再询问。
3. 装配完成后恢复实机链路
- 使用正式游戏内容打通：

- 开始界面 → 书签／国家选择 → 世界载入 → 界面查询与操作 → 时间推进 → 保存重载。

### 2026-12-21 合并轮剩余缺口复核

**结论：当前有两项会改变实际战局的运行问题。** 一是特定开局中 AI 停止而时钟继续，二是正常开局的补给网络仍处于停用状态。两者在不同样本中得到验证，未发现足以把二者归为同一原因的证据。下文区分本次复现、实树缺项与尚未验收的分支；以前按日期记录的缺口保留作历史对照。

#### 本次无窗复现

以下游戏内容路径相对 `Dillen-Game/`，算法位于 `country/mechanisms/algorithms/`，初始化声明位于 `country/native/initialization/`。

| 场景 | 实际结果 | 判定依据与复验条件 |
| --- | --- | --- |
| 1941.12.31，玩家 SOV，非书签日期 | `dillen.ai.tick`（`0x77D3F57D2E8D1559`）仅在 tick 1～9 出现。第 9 小时报 `Algorithm instruction budget was exceeded`，当次记录 31,999,999 条；10～25 无该算法记录。世界到 tick 25，进程仍退出 0。 | `country/mechanisms/algorithms/ai.dalgorithm:4` 上限 32,000,000，策略为 `fail_instance`；`Project-Dillen/src/runtime/kernel_runtime.cpp:895` 将实例转为 Failed。不是只跳过一小时。须从故障前重跑，逐时确认 25 次执行、无回滚且实例仍可调度。 |
| 1936.1.1，玩家 ENG，正常书签 | AI 在 tick 1～25 均有记录，无算法报错。但 tick 0、24、25 的 `dillen.supply.world` 均为 `mode=deferred`、`status=deferred_round8_checkpoint`、`network_stage=idle`、`warmup_completed=false`、`flow_ready=false`、`last_network_day=-1`。 | `country/native/entities/world.dentity:18` 指定初态；`initialization/supply.dsource:25` 的初始化并不切换模式；`daily.dalgorithm:4253` 仅在 network 且非预热时推进。来源刷新、库存登记和区域识别已执行，不等于货物流转。须另验预热、运输、消费、守恒及重载续跑（R14-03）。 |

复现使用现有 `build/frontend-test/bin/Release/project-dillen.exe --session Dillen-Game/assembly/game.dsession --date <日期> --no-prompt`，`DILLEN_INITIALIZATION_MODE=memory`、`DILLEN_WORKER_THREADS=8`，开启 `DILLEN_CONTENT_AUDIT`、`DILLEN_CLOCK_PROFILE`、`DILLEN_LUA_TRACE`。本次规则集指纹 `6908ca6defcd3fce23624d354d8a77d8`。

- 执行 `context invoke dillen.ai.session::initialize 0x4CBEA8D0339217DE - player=<实体> --budget=16000000`，SOV 用 `0xF0F8BFB84EA739E0`，ENG 用 `0xC191893A94E74936`。确认提交后逐次输入 `tick 1` 共 25 次，对照标准错误流的算法 ID 与 tick，不单看退出码。
- 在上述三个时点执行 `show component 0x4CBEA8D0339217DE 0x4B19254C019AEAA8` 读取补给世界。本次未手动执行启用网络或预热命令，未改预算、线程策略或业务代码。

#### 历史、编制和内阁（仅 1936.1.1）

- **分母**：内阁修正前的完整装配记录 `build/frontend-test/native-graphics-resistance-auditE.out` 为 146 国登记、92 活动、54 不活动；10 国命令样本、两次日界和存读通过。本次在修正后的正式会话用 `list relations` 复查，拥有省份、控制省份的国家集合分别与这 92 国完全一致。没有重跑整套装配，不能据此推及其他书签。
- **来源缺失**：按该记录的军官来源与当前 `history/countries`、`history/units` 实际文件交叉核对，27 国为 `ready`，31 国缺国家历史文件（与政府类型缺项名单一致），34 国历史引用的 `<TAG>_1936.txt` 不存在。空战区 HQ 不代表已导入历史编制。两份完整名单见《Project-Dillen原生lua桥接备忘录》§23.7。
- **任职与政府类型分开统计**：逐国核对十职出边，920 个职位中 879 个有任职者，无一职多人；76 国十职齐，16 国共 41 个空职。INO 十职已齐，旧报告的元首缺项已修正。空职本身不能证明任命失败，还要核对当日候选人及资格，不能直接补人。

| 空职情况 | 国家 |
| --- | --- |
| 各缺海、空军参谋长 | CDB、CGX、CHN、CJC、CNM、CQM、CSC、CSD、CSX、CSY、CXK、CYN、MEC |
| 缺海军参谋长 | CGD |
| 缺安全、情报及陆海空三军主管 | CXM |
| 十职中九职为空 | CJD |

#### 脚本、事件与决议

- **Lua 已接入，国家专用策略不齐。** 实树 42 份声明中有 275 处直接 `script_call`、143 个入口名。剔除契约测试区后，历次日志并集命中 143/143，含显式调用及构造初值，不代表同一版本的 275 处都由 AI 自然触发。按 `scripts/autoexec.lua` 的 60 个有效直接依赖核对，缺 `ai_country` 和 25 份国家专用模块；名单及调用位置见上述备忘录 §4、§23.4。通用策略仍可用。Laya／JeV 按要求暂不启用，不计故障。
- **文件已登记，部分执行路径仍不完整。** `native-graphics-districtcheck.out` 记录事件 105/105 文件、1,321 个声明，决议 62/62 文件、284 个声明。不能用静态候选数量代替注册数，也不能用注册成功证明 trigger、选项资格及 effect 全部生效。本次两日期的内容审计均报告下列问题；按引用或诊断计数，不按整份事件判失败。

| 缺项 | 影响 |
| --- | --- |
| 8 处可选事件调用不可用 | 390096、1554、390091、80018、517、530 不在冻结规则集；203121 的两个定义分别调用 6501、6502 时主体类型不符。缺目标与传错主体须分开处理。 |
| 7 个区域键、20 处成员效果 | ENG_5998、ENG_9172、ENG_9259、ENG_9435、ENG_9496、ENG_9826、ROM_3515 缺区域定义，影响割让、变更控制、移除核心；有国家上下文不代表有区域成员。 |
| 修正、分支及日期 | 缺静态事件修正 `FRA_ENG_modifier`、`Event290000_modifier`，`fascistic_ITA` 分支未识别。`history/wars/ChineseCivilWar.txt` 第 70、95 行仅写 `1949.9`、`1950.5`，对应日期块未应用。 |
| 追加编制与兵种 | 21 处可选文件引用涉及 20 个缺失路径；34 处编制叶节点因缺 `mechanized_brigade`、`paratrooper_brigade`、`sp_artillery_brigade` 定义被略过。与上面的 34 个开局缺编制国家不是同一统计。 |

#### 操作界面与机制验收边界

- **仍关闭的入口**：`assembly/map/map_menubar.gui:39` 隐藏计划切换、计划管理及目标按钮；`assembly/statistics/military_panel.gui:694`、同文件第 705 行隐藏升级窗和拆分按钮；`presentation/interface/divisiondesigner_bindings.gui:17` 隐藏保存模板。这里指具体入口，不是说其他路径也不能拆编或下令。
- **本次重跑** `python -B -X utf8 Project-Dillen/debug/native_gui_coverage.py`：116 个载荷摘要吻合；所选 2,804 个节点中 2,338 个有结构路径、466 个未追到，选源外另有 1,056 个。61 个恒禁用、59 个隐藏、26 个无直接事件的按钮或复选框不能相加当作坏按钮数。四个事件选项有模板间接绑定，六条纹理路径告警也未证实为在用缺图。军事命令 82 项匹配、建筑 10 行匹配、天气图标声明 14 项入选，不等于所有状态可操作。详见《Project-Dillen原生GUI接线核查》12 月 21 日增量。

| 对应原清单 | 已有证据 | 尚缺的实现或验收 |
| --- | --- | --- |
| R14-01～05 装备、生产、补给、海空 | 历史部件、入队与部署、巡逻接战、舰载机、轰炸修复、登陆和受阻空降已有专项 | 现役付费改装从付款到取消／回编、默认网络跨日、多编队及昼夜天气组合、破交护航损失与七日统计对账，仍需整链验收。 |
| R14-06～07 人物、抵抗、情报 | 赞助国地下网络扩散、手动与日界起义建军、战斗和读档有记录 | 非赞助 REB、叛军控制与独立政权接替未闭合；侦破成功、并发起义、人物成长、共享情报及倒戈后续未全验。AI 下达起义任务不等于已实际建军。 |
| R14-08～12 国家、外交、战后 | 陆海贸易及四类特殊投降有受控场景 | 附庸／阵营变化、吞并流亡后的编制和队列清理、跨国偿付与取消、征服事件链及存读仍需联合验证。西班牙内战自动爆发与人为设置战况后的结算是两项测试。 |
| R14-13～17 自主策略与玩家操作 | 有经济、选研、评分、编组、战区目标和事件选择调用；单前线需求已实际入队 | 尚未证明多前线独立需求的分配与消费、全战区重建、全部雷达／自定义目标评分、跨国长期自主运行。多选项事件末行点击、作用域切换、待选重载、资格及效果提示仍需逐场景核对。 |

以上是当前证据边界，不改变后文 R14 原编号及关闭条件。指令重复与性能优化留待另案；本次只做无窗核查、静态扫描和记录，未重建、未开窗，不以旧 Godot 截图替代原生桌面验收。

### 2026-12-14：合并轮阶段核查与选国界面收尾

**当前进展**

- 正式入口使用 `Dillen-Game/assembly/game.dsession`。既有链路已从主菜单、书签预览和选国进入权威世界，支持原生面板、地图交互、指令、时间推进与存读。游戏查询和操作在内容侧声明，宿主处理输入、布局与绘制。下列数字按实测范围记录，不代表每个国家的全部玩法都已验收。
- 前批 `ui22-u24f-scope.log`：登记 146 国，活跃 92、非活跃 54；10 组命令样本，两次日界无故障，保存重载通过。前批已覆盖生产与部署、科研、政治和情报、外交与事件、军队编制和命令的部分交互。五面板实机记录见 `ui22-u24x-gpu36.log`，海空命令见 `ui22-u24w-gpu36.log`。受控交战、特殊投降测试不能视为完整战局自然演进。
- 本次只修选国界面两处。选国与游戏内共用 `map.areas` 查询、国名字体、控制区排布和距离条件，切换书签重新取数。剧本介绍改用 `lobby.gui` 的 `chatlog` 和 `temp_frontend.gui` 的 `lobby_chat_text/messagelogtext`；标题、正文、连接和玩家加入行取现有本地化，未修改 CSV。列表按实际宽度换行，支持滚轮、上下按钮和拖动原生滑块。
- 本次原目录覆盖构建 Release，`ui22-u25b-ctest.log` 为 94/94 通过。Godot 1280×800 实测从主菜单进入选国、滚动和切换 1933 → 1936，`ui22-u25b-gpu36.log` 输出 `DILLEN_LOBBY_READY`。国名排布分别为 57/63 和 58/61（成功排布数／候选区域数，非同屏数）。本次未重跑完整战局与存读专项。

**尚存缺口**

- 选国实测覆盖上述两份书签；国名仍受地理锚点、字形及排布空间约束。预加载仍报告 `GFX_unit_types_strip`、`GFX_bp_open_manager`、`GFX_bp_toggle_visible` 未登记，未用替代资源掩盖。
- 海军巡逻／出击、对地攻击、非点选任务区、姿态／优先级／时段及战略任务完整结算仍有缺口。多编队增援、天气昼夜修正未全面验证。
- 外交评分未逐项覆盖雷达及自定义目标。事件 517／530 缺少本地定义；西班牙内战自动起始与既测的投降分支不同。任意国家、任意书签和整局 AI 自主运行尚无全覆盖证据。
- 启动、查询发布、面板打开、静态帧和日界分开计时，详见 `Project-Dillen debug备忘录.md` 同日“选国界面与性能核查”。本次没有调整性能参数、模拟调度或后续工程顺序。

### 2026-12-14：海空交战与命令、国名和原生界面对齐

- **海空操作**：驻港舰队和驻场飞机不上地图兵牌，仍可从总览选中；其他国家的接触兵牌也排除基地内编队。舰队普通右键直接下令，Ctrl＋右键进入海军命令；空军右键进入空军命令。按原生 `orders.gui` 分离三个窗口，任务行由权威资格控制，OOB 当前命令以现有本地化显示。实机 1936 选第 1 舰队发往 11229、选第 2 航空军对 5671 下达制空命令，检查未确认时不提交、确认后世界发布号变化。
- **战斗验收**：在 1936 正式世界的隔离存档中安排相遇，空中巡逻与截击第 3 小时交战，两方各 6 次射击、命中 4／2。海上遭遇以明确的满侦察测试条件排除随机未发现，第二轮射击 100、命中 52、兵力损失 0.63。各场景结束恢复开局。这是结算验证，不是开局自然发生战斗或侦察概率验证。
- **显示**：国名以原生四套阵营字体、现有 CSV 和首都所在连通控制区排字，地图高度大于 500 显示，地形／天气模式不显示。缺锚点、字形或有效排布时不写 tag 代替。1936 实测构造 61 个候选、58 个可排布，非同屏可见数。修正默认分辨率下黄字二次缩放；编制面板按实际层数偏移，去掉下辖行省名小字；右侧总览恢复原生图标与列对齐，支持率图例按 20 像素行高对齐 10 格。未改本地化文件。
- **集中验收**：覆盖构建原 Release 游戏，CTest 94/94；`ui22-u24f-scope.log` 登记 146 国、活跃 92 国、10 组命令样本，24／48 tick 无故障，存档 134131692 字节。界面后续修正由真实 Godot 1280×800 操作验收，海空链路见 `ui22-u24w-gpu36.log`。日志与截图在 `Project-Dillen/build/frontend-test`，未向游戏内容放入测试产物。
- **界限**：本轮不是全部任务库；海军巡逻／出击、对地攻击、非点选区域、任务姿态／优先级／时段等仍未完整执行。战略任务沿用原有请求通路，不把请求算作伤害结算；多编队增援、天气昼夜修正等未作全覆盖验收。

### 2026-12-14：战场评分、海空移动、外交评分和特殊投降

- **战场**：沿用 `combat.gui`、`combat.gfx` 和 `mapitems.gfx`，以 `left_pos`、`right_pos` 挂载原有两侧模板。按 OpenHOI3 `CCombatShares`、`CCombatViewText`、`CBattleMarkers` 以攻守方当前有效战力计算进攻方千分比；整数百分比不随视角翻转，330／660 为严格大于的颜色分界，防守方看相反颜色。只给玩家参战且双方有编制的陆战在第 4 小时起画气泡。点击气泡或右侧总览中的陆战行打开同一战场，显示进度、双方指挥官、战术和参战／预备编队。不是给海空战添加陆战标记。
- **海空移动**：历史编制接上舰船、机翼型号及实际属性初始化，补齐港内及机场驻军选择、普通右键确认、基地与航程重验、移动、抵达和转场状态。1936 实测舰队从 604 到海区 10543、空军从 4229 转场到 4230，各推进一小时抵达。没有增造机场；回归结束恢复开局。没有将全部空军任务、自动改港或完整海程预计算算作本轮验证。
- **外交**：读取原有 `common/faction_aims.txt` 85 项，三阵营各 15 个默认主目标，正向条件提取 126 个省份引用、2 个地区、1 个国家。评分使用实时控制、接壤、资源、宗主关系及雷达／监听等可用输入，缺数据不伪造。已执行 GER 对 ITA 的策略评分并检查临时状态释放和有向历史保留，未逐项对拍所有雷达覆盖或自定义目标。外交列表的灰显和点击同读 `dip.enabled`，有条件的参数操作仍需在确认时复核。
- **结算**：日界通过战争目标生成 504、507、518 的待选，保留玩家选择。以正式世界加受控战况验证维希分割、法国重归、巴巴罗萨两种选择，以及西班牙内战双方向吞并和流亡。例中有意使维希的胜方和目标提出国不同；事件来源按目标提出国。测试设置了参战、失守和战争目标，并非从开局自然跑到四次投降。517／530 本地无定义，不编造后续结果；西班牙内战爆发事件 2001／2002 的全自动触发不在这次结算验证内。
- **集中验收**：复用 `Project-Dillen/build/frontend-test` 原位 Release 构建。`ui22-c23m-scope.log`：146 登记、92 活跃、54 非活跃、10 个命令样本，tick 24／48 均无故障，保存重载通过。实战查询按同一场交战设置时长 1、4 验证显隐，得分 99、防守方帧 2，面板 1 个标题／2 项战术／2 支编队；另有真实行军 18 tick 转入战斗。海空发令和战斗窗口为命令／查询及 GUI 树验证，未把它们计为 Godot 鼠标端到端验收。
- **前端复验**：`ui22-c23m-36.log` 正式桌面存读通过，`ui22-c23m-gpu36.log` 完成五面板与通行权确认取消；`panels-diplomatic-actions.png` 可见不可用项灰色，通行权等可用项保留原色。追加总览战斗入口后 `ui22-c23n-bind.log` 487 资产／65 份本地化，`ui22-c23s-ctest.log` 94/94。CSV 和地图原始纹理未改。

### 2026-12-14：外交状态、政治执行、贸易结算与陆战命令

- **外交状态**：沿用 `country_diplomacy.gui` 的 `diplostatus_list` 和 `diplo_status_entry/text`。按本地化后的实际字宽换行，增高本行并下推后续行，滚动范围和命中框使用相同的行高。保留原始负偏移与完整 tooltip，不改变其他固定行高列表。
- **政治**：动员／复员、解放国家、建立傀儡国共用各自执行资格。无合法操作时贴图转灰且阻止提交；有候选时才允许打开选择，确认时重验主体及对象。1936 实测 CHI 三项不可用，AFG 动员并复员，CJC 在准备了流亡前提的独立分支中解放，ENG 等国在独立分支中释放并建立附庸。不是把所有国家都放行。参照 OpenHOI3 的 CToggleMobilisationCommand、CLiberation、CRelease、CPuppets。
- **贸易与来信**：沿用正式提议、答复和每日调度。按开局工业确定缺省运输船；海运取实际港口、海路及可用运输船，按有效运力交割；有向授权及战争状态决定赊账，撤约归还占用运力，不抹除债务。符合阵营规则的赠与和以货易货不走普通货币报价。贸易框的 `IS_BOUGHT_WITH_DEBT` 取原 CSV，按 CTradeRequestDialog 的发起国借款权和参战状态显示。实测中德贸易在准备库存及授权后走过 77 个路径节点，10 艘可用船占用 1 艘，新增 75/1000 货币债务；苏波分支测赠与、交换及取消。自动评分读取政体、双边事实、威胁、友好度和敌意排名，白和估计按可见兵力处理；不把缺少评分依据当作已接受。
- **战后**：日界执行投降判定，按有效战争目标分派；区分无效目标、无目标时的征服回退和合法但尚不能执行的特殊脚本。实测德波征服触发 1000141，重载后选吞并并核对世界。目标声明包含领土、核心、附庸、两种改制及部分专属目标；不等于穷尽每个目标和事件分支。
- **陆战**：选中陆军后 Ctrl＋右键目标省调用原生陆军命令窗（原 `orders.gui` 声明确认 Enter、取消 Escape；组合鼠标输入由内容绑定）。移动、协同、支援进攻、战略转移与计划执行时间使用命令入口；玩家下达命令与战斗双方自动选战术分开。敌方控制省只能作为普通进攻的最后一段，战略转移不能借此穿越敌方。沿用原生战术表、将领技能与特质、科技权重、战术反制及战斗宽度。实测 CJD 与 CHC 隔离接战：首小时 tactic_shock / tactic_basic_defend，9 次射击、4 次命中；第二小时失去有效对阵后清除战术修正。独立相邻省样例用已有部队和临时控制关系，1965→2081 行军 18 tick 后接战，恢复开局；不是直接一次调用战斗代替行军。
- **集中验收**：在既有 `Project-Dillen/build/frontend-test` 原目录覆盖 Release 构建。真实装配 `ui22-aa-scope.log`：146 登记／92 活跃／54 非活跃，10 个命令样本，两次日界、存读通过，320.883 秒为整套测试耗时。追加贸易提示后 `ui22-ac-bind.log` 冻结通过；`ui22-ae-ctest.log` 94/94 通过，包含可变行高、禁用材质、原生事件与回滚。65 份 CSV 以及 world_detail 逐文件哈希与本轮开始前一致。
- **未闭合**：不把收件评分称为完整外交 AI。阵营胜利条件选取、部分征服意向和雷达覆盖尚无完整输入。维希、巴巴罗萨、恢复法国与西班牙内战的特殊结算未通过完整执行验证；`events/surrender2.txt` 的 504／507／518 缺稳定选项身份，且涉及未绑定的特殊后果。仍保持执行门禁。战术独立进攻性来源、可选奇袭特质修正、流亡归返时游击队转制以及完整海空战不计入本次实测。

- **窗口复验**：`ui22-ae-36.log` 正式桌面完成贸易起草和调量、收到并拒绝通行请求、部署和 tick 24 存读。`ui22-ae-gpu36.log` 记录 Ctrl＋右键开窗、取消无命令、确认后下令、14 支编队框选、将领任免与 DILLEN_PANELS_READY。截图 `panels-politics.png`、`panels-diplomatic-actions.png`、`panels-tactics.png` 在上述构建目录。长行折行由自动化布局测试验证；该窗口选到的外交对象仅有短行。没有把自动化世界分支当成鼠标逐项操作。

### 2026-12-14：将领任命资格与外交关系执行

- **任命**：陆海空候选按当前岗位的权威任命资格显示。不可任命的候选有黑框，点选不提交；可用的升降职按钮独立工作，军衔变化后重查资格。正式 Godot 窗口验证升职、拦截不匹配的任命、降职、任命与解职，兵牌随之更新。
- **历史与显示**：按书签读取战争双方、同盟、附庸、保障独立、互不侵犯、关系及所选编制里的有向通行权。保留显式零，不镜像单向记录。1936 年验证 CHI 与 CHC 交战、CHI 与 CDB 结盟、CHI 至 CJC／CHN 通行、SOV 与 MON 结盟、ENG 保障 BEL、MAN 隶属 JAP 等。外交信息栏用原有本地化展示实际关系；可用动作以当前目标和权威条件为准。
- **真实桌面**：1936 年 CHI 对 CSH 编辑贸易数量并撤稿，未扣外交点；发出通行请求后外交点 4 → 3。另测收到请求、拒绝及通知 0 → 1 → 0，跨日至 tick 24 存读。最终窗口复验打开／取消通行请求，截图 `panels-diplomacy.png`、`panels-leaders.png`。
- **隔离命令回归**：从同一正式世界存档分支，设置测试需要的数值条件，测试通行及撤权、互不侵犯及过早解约拦截、结盟及解盟、加入阵营、宣战、召集盟友、来信处理、陆路现金贸易的签约／交割／撤约。验证待答复与成交后重载、重复提交拒绝，测试结束恢复开局。不是在未调整的书签上任意两国都能签约或宣战。
- **验收边界**：原 Release 目录整体构建，CTest 94/94；正式世界 146 国登记、92 国活跃，跨 tick 24 和 48。国家覆盖不代表穷举所有国家对。海运、赊账与赠与贸易、完整 AI 友好／敌意策略评分和战后处置未作为本次通过项。日志索引见同日 debug 备忘录。

### 2026-12-14：右侧总览、单部队面板、将领任免与兵牌读数

- **界面**：总览标题、分类行和列表末端连在一起，空列表和满页分别处理，收起钮属于顶栏，显示和命中均在标题前。按 `unitpanel.gui`、`single_unitpanel.gui` 恢复面板图标、状态条和下属行；单部队按钮行没有独立「移动」按钮，移除额外入口，仍由地图右键下令、现有命令栏撤令。挂接与脱离按原声明共用一个位置。
- **任免**：点单部队将领栏或头像打开 `unitpanel.gui:407` 对应的选择窗。按当前玩家、国家归属、军种、岗位、军衔与在任关系查询，显示原名、头像、能力与特质。任命、解除及升降职走权威命令并重验。没有候选时不从其他国家补人。当前测试覆盖任免与排序，不将升降职、海空岗位的全部交互计作实机验证。
- **兵牌**：`mapitems.gfx` 的 `offset2` 为左下攻防，`offset3` 为近景右侧竖排将领名，只有堆叠顶牌显示。按 OpenHOI3 `CUnitFigures`、`CUnits.CountsTowardsItsUnit`，仅计合资格直属分队，不把下属师滚入总部。陆军攻＝Σ(软攻＋硬攻)/6，防＝Σ(防御＋2×坚韧)/16；海军海攻、海防各除 25，空军空攻、空防各除 10。截到千分位，再取最近整数，正好一半取偶数，限 0～9。仅显示，不写回战斗。外军情报不足 5 隐去姓名、不足 7 隐去攻防，在查询端先过滤再显示。
- **范围**：1936.1.1 正式世界 `ui20-scope.log`：146 国登记、92 国活跃，按各国实际编制类型各抽一个岗位，共 169 个样本。16 国返回候选，其中 15 国在抽到的岗位上有可任命人选。核查归属和任职唯一性，非 92 国都有可用人物。实际来源只有 28 份人物表，`history/leaders/JAP.txt:4608` 的裸分隔行仍按约定整份排除；未写入替代人物、未修改原文。世界跨过 tick 24、48，无日结故障。
- **桌面回归**：`ui20-d-33.log` / `ui20-d-36.log` 核对 177 / 132 枚己方兵牌的攻防范围、73 / 80 个外军接触的情报门槛，选中师的 4 / 2 个下属读数、行军、停止与 tick 24 存读均通过。
- **正式窗口**：原目录 Release 整体覆盖构建，`ui20-f-ctest.log` 94/94；`ui20-g-gpu36.log` 为最后一次 Godot Vulkan 1936 书签操作，右栏收放、展开战区、选择（87 条连线）、脱离、重挂、14 支框选、13 支行军均通过。将领选择窗按军衔排序、任命后面板标题和兵牌同时变化、解除后同步清除，截图见 `Project-Dillen/build/frontend-test/panels-leader-assigned.png`。本次是选中单位面板和将领选择窗，不包含独立双栏编制浏览器。未修改 CSV、走时、调度、日结预算。

### 2026-12-14：军事面板、指挥关系、框选与行军路线

- **界面和本地化**：按 `single_unitpanel.gui`、`unitpanel.gui` 和 OpenHOI3 的 `unitpanel.md` 分段叠合。状态底图从标题起点下 82 逻辑像素开始，父链按实际行数向上排布。层级行显示编制原名，不再拼接自拟层级、箭头或前缀；按钮、提示和无指挥官状态使用已有本地化。65 份 CSV 及地图原始纹理核验未变。
- **选中与挂接**：总览、地图、上下级行、多选列表统一按实体 ID 投影。按真实陆军父边向上、向下显示关系；同一驻地不画零长度线。已有上级时绿钮禁用；无上级、单位可挂接且存在合法候选时才允许选择上级。红钮按唯一现任上级和脱离资格启用。新挂接使用 `dillen.force.commands::attach`，不得覆盖原上级。
- **操作**：左键在地图拖框，Shift 增选或点选切换，Ctrl 点击连同下属选择；列表可移除或只选一支。右键目的省按当前选择集合下令，游戏声明对每个单位复用相应命令资格，不借用第一支部队的资格。移动中的可见军牌带下一站方向小箭头，选中时额外绘制完整路线，撤令后清除。
- **显示距离**：本项替代下文旧的 `0.7` 规则。对照 OpenHOI3 `CCounterText`、`CUnitCounters`、`CCounterLayout`，面板用 `counters`，地图等效高度 <100 用 `mapcounters`，100 至不足 500 用 `smallcounters` 并按层级缩放；达到 500 或显示不足 6 像素隐藏。近景和远景共用显示、命中、堆叠参数，非三个地图档位。
- **正式实机**：原 Release 覆盖构建，Godot Vulkan 1936 书签。点总览显示 87 条指挥连线；点军牌脱离后 1→0，重新挂接后 2，点击上级、直属行均保留正确关系且不修改世界。拖框选中 14 支，移除 1 支后右键下令得到 13 条路线及 13 个方向标。实拍核验切换远近、近景重选单支、大箭头与小方向标、解除选择和撤令。详见构建目录 `ui19-final-gpu36.log` 和 `panels-route-near.png`。
- **范围与回归**：`ui19-verified.log` 核对 146 个登记国家中的全部 92 个活跃国家，1031 个编制、829 条父边、1103 个总览行，10 国命令样本，连过两日日界、存读通过。来源标记中 34 国缺开局编制、31 国缺国家历史，各只有一个总部，不能从界面推断有额外下属。`ui19-z-36.log`、`ui19-z-33.log` 均通过日界和重载，`ui19-z-ctest.log` 94/94 通过。
- **边界**：驻港舰队、驻场航空队不作为独立野外军牌；框选沿用现有省份锚点，未引入基地坐标。未逐场景验证海空、跨缝、攻击、撤退及战略调动的路线图像。未改性能、调度、走时和日结预算。

### 2026-12-14：指挥链、右键命令、省份施工、小地图与跨日复验

- **正式构建**：覆盖 `Project-Dillen/build/frontend-test` 原 Release，未另建测试客户端。串行 CTest 94/94（52.09 秒）；正式装配 462 项资产、65 份本地化 CSV。复核 CSV 和 `world_detail.dtexture` 测试前后哈希相同。下列日志和截图均在该构建目录。
- **编制**：按确认位置各补一个闭括号，不改其他字节：CHC_1933、CXM_1936 文件末，CSC_1936 原 28 行新集团军前，GER_1936 原 412 行海军前，USA_1936 原 317 行海军部前，FRA_1936 原 593 行建造队列前。载入时分开清单容器、运输关系和实际指挥上级；总览按编制身份展开，同一部队可以出现在不同分类，不把多行算成多支军队。历史中的独立编制不擅自挂到新上级。
- **全体核对**：`ui18-verified.log`，1936 年登记 146 国，92 活跃、54 非活跃。逐个活跃国家比对世界编制、唯一上级与总览行，1031 个编制、829 条上级关系、1103 个展示行，未发现漏行或错误上级。CHI 132/131/136，FRA 85/84/102，USA 88/87/126。10 国另测真实订单与精确重载。**不等于历史齐全**：按 `officer_source` 分类，27 国 ready，34 国缺被引用 OOB（含 ITA、SOV），31 国缺国家历史；逐国见 ASSEMBLY_ROSTER。测试比对的是当前世界与展示，并非给缺档国家补造编制。
- **军牌和命令**：对照 OpenHOI3 的 `CCounterKind`、`CHierarchyLayer`，使用现有国家颜色、遮罩、级别纹理与地图投影。距离 < 0.7 后显示。展开总览或点军牌，选总部可见指挥连线，地图右键下令，部队面板可撤令；总部移动不把下属单位一并瞬移。Godot 实测选中总部 87 条可绘制连线，暂停和走时中下令、撤令、切换、定位通过；桌面回归另核实上级、直属旅、路径和清除。见 `ui18-h-gpu36.log`、`panels-expanded.png`、`panels-hq-march.png`、`panels-running-order.png`。不据此宣称所有海空任务、重挂组合都经实机覆盖。
- **省份施工**：对照 OpenHOI3 `Construction/CBuildingLines.cs`，省份图标调用指定工地订单，检查科技、控制、建筑条件及已建和在建数量。1936 CHI 在马鞍山（5539）未解锁的工业未入队，连续点击两次陆上要塞图标，省份与生产队列均更新（`panels-site-series.png`、`panels-site-production.png`）。独立的 SOV 工业回归用正式订单后将测试进度置于距完工 0.001，首日完工，错误目的地 2613 拒绝，3715 部署到 1 级，重复部署拒绝，次日保持 1 级；不是跑完整工期。1936 桌面另测完工师部署 132→133。
- **小地图**：复用原生菜单资源，实机点击确认地形、简化地形、政治、外交、地区、补给、基础设施、胜利点、资源 9 种模式及小地图定位。地区沿用参考的灰白表现。右下日志可筛选、折叠和重开；读取当次会话的命令、事件、决议和通知，最多 200 条，并非存档命令重放。天气、情报、叛乱、战区、兵力、空军、海军 7 种图层和完整战斗日志仍缺数据或投影，不用政治层冒充。
- **日结**：原 1.44 亿指令限制下日结失败但日历前进。仅将 `daily.dalgorithm` 的预算改为 2.16 亿并同步内容摘要，保留失败隔离、提交校验和原子性。1933、1936 桌面第一日分别完成 165343930、174554746 条指令，保存至 tick 24（`ui18-h-33.log`、`ui18-h-36.log`）。施工回归 tick 24、48 两日消耗 173141386、172362187，均无日结故障，核实日计数 1→2。此次不调整调度、多线程或 AI。
- **性能仍待处理**：Godot 1936 一倍速第 23→24 次世界发布间隔 30.413 秒，期间仍绘制 7193 帧，未复现三分钟。两书签第 1 小时均记录 AI 决议缺角色 `world`，这项单独故障没有随日结预算修复。性能对照和边界见 debug 备忘录本日记录。

### 2026-12-13：政治地貌校正、军事指挥与部署、政治情报、建国、战区和总览

- **构建**：覆盖现有 `Project-Dillen/build/frontend-test` Release 产物，不新增测试客户端。458 项资产、65 份本地化 CSV 绑定通过。串行 CTest 94/94（54.76 秒）。原 65 份 CSV 及地图 `world_detail.dtexture` 哈希与本批开始时相同。规则、清单、命令与读数归游戏专语，前端只处理纹理方向、图层、定位、鼠标及数据传输。
- **政治地貌与实机**：政治远景单独按北起行上传，生成声明同步，未更改国界、省份身份、拾取或云纹理。镜头距离严格小于 0.7 时显示军牌，迷雾独立取观察国视野。Godot 实机见 `ui17-gpu36.log` 和 `panels-world.png`、`panels-markers.png`、`panels-ordered.png`、`panels-located.png`：总览定位南京、同省军牌切换、右键选中马鞍山 5539 并提交行军、小地图跳转。中键仍拖动视角。
- **全体与建国**：`ui17-founding.log` 核对 146 个国家，92 活跃、54 非活跃；ARG、BEL、CGX、CHI、ENG、FRA、GER、JAP、SOV、USA 逐国提交订单并精确重载，非全部国家各做一次所有操作。11 个释放候选分别从同一开局存档执行并复原，CRH/EGY/JOR/PAK/ISR/IDC/LEB 新建 1/5/1/5/1/4/1 个师，共 18 师、54 旅，逐师核对三旅所有者和位置；GUY/PAL/SYR/KOR 无工业省，不强生部队。11 个接收国均读到一名元首。另测 AFG 动员与复员、CJC 在隔离流亡条件下的解放。CRH 处置及远征军现役计数见 debug「建国链路查出的三处开局依赖」。
- **军事与来信**：`ui17-33.log` / `ui17-36.log` 的 CHI 书签分别有 173/128 个己方军牌记录、51/72 个只读外军接触，核对所属国家活跃、无私有编制且不在可操作名单。测选师、上级和直属旅、行军路线、撤令、跨日保存至 tick 24。1936 另测 NEP→CHI 通行申请，通知 0→1→0，点击查看并拒绝。真实师订单 4 在隔离测试中前移并预置到完工前一日，不是自然等待全部工期；正常日结、部署按钮和 89 个合法地点中选址后，编制 132→133、待部署条目消失。
- **政治情报、战区**：复验 5 项法律和一次合法改法、国内外优先级及任务调整与恢复；接入跨日派遣与任务效果、政变、组阁和选举、外交变化后的和平期法律复核及队列重估。实局战区两书签读到 489/378 个编制节点，各有 1 份需求、缺额分别 2/1。另经正式命令在隔离世界设计划，敌方 1000、本方 500/501/750/751，图标为 3/2/2/1 且提示非空，随后复原；无计划不伪造对比值。
- **仍有边界**：运行到下一日不代表逐个命中所有间谍任务、政变成功和失败、真实选举、外交复核及各类订单改价分支。未覆盖全部海空部署、重挂指挥链及来信类型；框选、独立海空任务、雷达与逐小时视野衰减、自动战区计划等不作完成声明。历史缺口仍有 31 个活跃国家缺政体、32 个缺元首，CSC/CXM/FRA/GER/USA 的军官与补给来源仍不完整；AFG 两次动员相关威胁传播输入不完整。详细诊断模式仍会记录非活动查询组的访问，不能把通过的操作测试等同于零诊断。

### 2026-12-13：生产队列、政治、情报、战区交互与地图明暗定位

- 使用已有 `Project-Dillen/build/frontend-test` 覆盖构建 Release，未新建独立游戏。串行 CTest 94/94 通过（66.92 秒）。测试结束复核原 65 个本地化 CSV 与 `world_detail.dtexture` 摘要，均与本次开始时一致。未改地图渲染。
- `ui16-assembly.log`：420 项展示资产绑定，146 个登记国家、92 个活跃国家、54 个非活跃国家。ARG、BEL、CGX、CHI、ENG、FRA、GER、JAP、SOV、USA 逐国执行运输船下单、交互和重载比较；并非对每个国家逐一点击所有按钮。政治命令另测：AFG 动员再复员，CJC 从实局列表创建 CRH 并核对所属关系与领地；随后用测试事务设置流亡及控制条件，执行解放并验证控制恢复、流亡解除和候选消失，回滚到原书签。1936 的 CHI、JAP 处于战争门禁下，不能以其动员按钮灰色判断命令未接。
- `ui16-33.log`、`ui16-36.log`：两次桌面测试均通过，分别选中 1001118 / 1000002 并完成事件选择，推进至 tick 24 保存。1936 核验五项法律的当前与可选状态，提交合法替换；情报在国内、目标详情、国家列表和内外任务行五个入口分别用左键调整、右键恢复，核对世界读数和选中国家。规则对照 OpenHOI3 的 `CChangeLawCommand`、`CChangeSpyPriorityCommand`、`CChangeSpyMissionCommand`、`CToggleMobilisationCommand`、`CCountryLists`、`CCreateVassalCommand` 和 `CLiberateCountryCommand`。
- `ui16-gpu36.log`：Godot 1280×800 实机运行，政治窗口仅可改法案为绿勾，当前和不可选项为灰勾。战区旗帜未被裁半，部队军牌分行；已修复后缀 DDS、文件头 PNG 的图标装载。暂停后选择两个旅实际下达师订单，队列新增一行，显示底板、军牌、名称、进度及原生按钮。首次日结前无依据的费用和日期不补假值。证据在同一构建目录的 `panels-laws.png`、`panels-espionage.png`、`panels-theatre.png`、`panels-production-queued.png`。
- **尚未闭合**：动员状态切换已生效，但 AFG 两次全图威胁传播输入不完整，分别留有未结算记录。政体、元首资料分别有 31、32 个活跃国家缺项；CSC、CXM、FRA、GER、USA 的军官与补给读数仍有来源缺口。后续补齐换法后的队列重估与单位上限、海外派遣和任务日结、政变、建国初始部队与内阁重选、外交变化后的法律复核及消息、战区计划强弱标记。地图明暗的南北行采样证据及复测边界见同日 debug 记录。
- **后续操作链路**：依次接地图单位选择和下令、完工部队部署与编入、外交来信顶栏入口、右侧总览定位。参考 OpenHOI3 的 `CSession`、`CDeployMenu`、`CDiploOffers` 和 `CTheatreScreenText`，复用既有命令与读数，不能把本轮窗口显示通过等同于这些玩法完成。

### 2026-12-13：决议触发的事件背景与原生界面复验

- 更正前一节的交互路径。绿色弹框是决议被送到 `DefaultDiplomacyDialog`，当时还没有提交决议。现已恢复勾选直接提交；标题、问号和不满足条件的勾选只读，不会触发事件或发放资源。两者复用 `presentation/interface/eventwindow.gui` 同一组原生布局，正式事件的图文、选项只取实际待选事件。
- Release 整包覆盖构建，`native_gui_binding_probe`、`native_interaction_panel_probe` 通过。检查 CHI、CHC、JAP 三个专属分组和 USA、GER、SOV、ENG、FRA、未分组国家的通用回退，分别解析到 `presentation/gfx/interface/event_bg_temp` 下的对应 DDS。未改贴图、GUI 几何、CSV 或事件规则。
- 两个 CHI 桌面会话均检查了决议前后状态、待选事件与选择，推进至 tick 24 并保存。实机 Godot 1280×800：1933.1.1 勾选 `introduction_chif` 进入 1001118（1933begin_CHI）；1936.1.1 勾选 `introduction_chi` 进入 1000002（1936begin_CHI）。实见中央日报背景、各自配图、标题、副标题、正文和原生选项；选择后返回外交页。
- 首次装配复测发现 ENG 打开 1001 时外交目录被整页禁用。移除该限制后，`--assembly` 覆盖登记 146 国（活跃 92 国）、10 个命令样本和保存重载，复验通过（119.37 秒）；未放宽决议资格。实机截图只覆盖 CHI 两个书签，其他背景为真实资源绑定检查。
- 证据在 `Project-Dillen/build/frontend-test`：`bg33.log`、`bg36.log`、`event-bg-ctest.log`、`bg-assembly.log`、`bg-gpu33.log`、`bg-gpu36.log`、`panels-event-1001118.png`、`panels-event-1000002.png` 及各自的 `-closed.png`。

### 2026-12-13：全目录装载、决议交互与通用事件模板验收

- 正式入口在 1933、1936 书签分别核对磁盘与会话：105 份事件和 62 份决议文件各加载一次。5 份事件文件、4 份决议文件有结构错误。能解析出结构的记录中，事件 85／1256、决议 44／257 已生成可执行程序；其余按条目拒绝执行，不以跳过条件或效果代替支持。825 条事件首报缺少独立 option_id；错误位置和冲突 ID 见 `Project-Dillen debug备忘录.md` 同日「全目录交互装载」节。原文中的 `country_enent` 不是合法事件声明，不计为事件。
- 1933.1.1 CHI「结束第四次围剿」的标题、问号和选择按钮均可打开详情；日期条件 1933.4.16 未满足时不可确认。1936.1.1 CHI 实测 `introduction_chi` 确认后人力 0 → 1500，待选事件 1000002 入队并可选择。两次桌面测试均推进至次日并保存。Godot 实机核对三个入口的打开与关闭，未绕过提交前重验。
- `temp_normal` 使用新 464×368 贴图；CHI／CHC／JAP 保留专属布局。绑定回归覆盖 USA、GER、SOV、ENG、FRA 已登记但未提供专属布局和未登记国家的回退。原 `presentation/player*` 五组在用绑定迁至 `assembly/bindings`，清理 8 个空冒烟目录，测试改用系统临时目录。复核 65 份 CSV 及地图源纹理哈希未变。
- 既有 Release 整包首轮回归 92／94；测试样本移出正式语料和新增 DDS 后，同步两处旧计数，串行复验 94／94（173.41 秒）。另跑 `--assembly` 通过（289.775 秒）：登记 146 国，活跃 92 国、非活跃 54 国，10 个命令样本，保存重载一致，切换书签复用 Catalog。不代表各国缺失历史资料已补齐。
- 验收产物在 `Project-Dillen/build/frontend-test`：`gui33.log`、`gui36.log` 含逐条诊断，`gui14.log`、`panels-decision.png` 为实机记录，`event-decision-ctest.log`、`evt-assembly.log` 为集中回归及装配记录。

### 2026-12-13：修复 Tooltip 独立重绘闪退

- **根因和改动**：既有两份崩溃转储与旧版实机复现均为原生绘制访问冲突，不是爆栈。提示层原来依赖最后一个重绘窗口的输入指针，复用所有窗口缓存后指针为空，局部重绘后还可能失效。改为窗口内传递输入，Tooltip 使用无输入绘制上下文。未更改游戏内容、GUI 定义和本地化。
- **实机对照**：复用正式 Release 整体构建。1933 书签在顶栏能源提示已显示时连续移动 48 次，修复前首次移动即退出，修复后提示持续显示、移开清除、生产／外交开关及省份点选通过。见构建目录 `gui-hover-before.log`、`gui-hover-after.log`、`map-tooltip-moved.png`。故障地址和复现路径见 debug 备忘录本日记录。
- **1936 实机**：使用与用户崩溃进程相同的 .NET 8.0.19。每次打开前连续移动 16 次，外交、科研、政治、情报、生产均能打开并关闭，推进后可重新暂停。单次打开耗时分别为 199.9、118.7、96.5、148.4、34.0 毫秒，仍有首开延迟，不能据此声称所有性能问题已解决。见 `gui-hover-panels.log`。
- **回归**：原生桌面能源及资金提示各追加 32 次控件内移动，文本与发布数据完全匹配；省份通行提示、建筑下单、推进至 tick 24 和存档通过，存档 SHA-256 与上批一致。见 `gui-hover-native.log`。串行运行 GUI、展示和字体相关 CTest 16/16 通过，65 份 CSV 及地图 `world_detail.dtexture` 摘要未变。

### 2026-12-13：全体国家读数、元首头像、省份通行与建筑

- **规则范围**：国家登记和开局初始化不取主要国家名单。原 7 国是旧验收样本，不等于对象集合；本次发现的实际问题是部分来源缺失会使计算整段跳过，而先前的样本不足以发现。游戏规则和展示只改 Dillen 内容声明，C++ 变更限于既有验收入口；不改本地化，也不在界面填数。
- **1936.1.1 全量核对**：正式 `--assembly` 逐一核对 146 个国家身份、领土／流亡与活跃状态，54 个非活跃不冒充玩家，92 个活跃均检查选国与游戏中玩家查询。每国 18 个读数，另列政府与元首。不以新局同一份历史冒充六个书签全通过。
  - 基础 IC 缺失 65→0，外交点 51→0，领导力／间谍各 49→0，资金 54→0，燃料 5→0，凝聚力 31→0。可用 IC、能源、金属、稀有金属、原油、人力、不满度也全部有读数。补给品缺失 57→5；军官需求、池、比例各 76→5。即 14 项覆盖 92/92，另 4 项覆盖 87/92。
  - 例：ARG 基础／可用 IC 28/13、领导力 3.57、外交点 5、间谍 0.26；BEL 为 32/32、6.85、6、0.52；CGX 的军官池／需求 4320/3600，比例 1.2。CHI、JAP、USA、ENG、FRA、GER、SOV、ARG、BEL、CGX 另做真实命令下单和精确重载，不把这 10 国作为内容白名单。
- **依据**：对照 OpenHOI3 的 `CCountry`、`CCountryHistory`、`COrderOfBattleReader`、`CUnits`、`CProvinceModifiers`、`CCountryModifiers`、`CIndustrialCapacity`、`CThreat`、`CNeutrality`、`CProduction`。开局中立度 50、凝聚力 1 是无历史赋值时的显式初值，历史优先。按实际法律、任职与省份情况计修正，缺来源保留记录。和平期常备军对消费品需求使用服役陆军、IC、有效中立度；战时不加该项。无原始编制可装配时走已约定的战区 HQ 规则，区分无历史、文件不存在和文法损坏，不把损坏编制当空军队。仅补入缺少的 `bergsjaeger_brigade`、`alpins_brigade`、`armor_brigade` 静态定义。
- **选国**：按预览日任职取得元首姓名和同一人物的 `picture`，使用原生 `photo_head_of_state`；空缺或找不到贴图不保留前一国头像。1936 实测 FRA（M2001）→ BEL（空）→ ARG（M35001）→ GER（M1），CHI（M52002）另经 Godot 抓帧核对。
- **省份**：按原 `adj_icon` 及通行类型选择 GFX 和本地化提示。原邻接缓存优先，只对 118 省缺失的 258 条有向边补入地图数据；静态核对 83,702 条方向记录。正式查询每个有领土的活跃国家取一省，本书签共 92 省、521 条邻省显示行；不是逐个地块实机点选。
- **建造**：对照 OpenHOI3 的 `CBuildingLines`、`CBuildingDeployment`、`CUndergrounds` 和原生确认、部署界面。省份面板 10 类建筑按科技、港口、等级及队列余量判断；普通定省项目依已确认 Dillen 规则，必须自有且自控，失属／失控暂停保留进度。生产页可报价、取消、串并行下单，未指定省份的成品进入待部署。地下抵抗按敌占地、战争、友方和规模限制独立判断，部署调用原地下抵抗初始化，不用普通建筑绕过敌占条件。
- **生命周期验证**：在既有 `--assembly` 的存档往返核验之后，SOV 正式下单工业，验收夹具只将该订单推进到距完工 0.001 日；真实运行 24 个 tick，核对出现一件成品。非法落点 2613 拒绝且版本不变，3715 部署成功只升一级，重放同一订单拒绝且版本不变。并非完整自然等待 365 日。失属暂停／复建、敌占区地下抵抗实际部署未作专门情景实测。
- **仍有资料缺口**：`BEL CUB CZE DEN DOM ECU EST GUA HAI HOL HON IRE LAT LIB LIT LUX MEX MON NIC NOR NZL PER POR SAF SAL SAU SCH SWE TAN URU VEN` 共 31 国没有国家历史，缺政府和任命；另 INO 有政府、无历史元首任命。CSC、CXM、FRA、GER、USA 的 1936 编制各有未闭合块，缺军官和补给品。未覆盖现有历史、未擅自替这些国家选任人物。

- **集中验收**：复用 `Project-Dillen/build/frontend-test` 的 Release 整体构建，CTest 串行 94/94 通过（52.53 秒）。`map-assembly.log` 实测 146 国装配核对、10 国命令及精确重载、工业完工与部署检查通过（116.657 秒，含验收操作，不是纯启动耗时）。60 个有元首任命的国家均找到对应 TGA。1933 Godot 拾取 4704 后实见两种相邻通行图标（`map-province.png`）；1936 南京 5494 核对 3 条相邻图标及提示，省份下单 0→1，推进至 tick 24 存档成功（`panels36.log`）。德国工业取消未改队列，2 并行 × 2 串行确认，tick 24 存档，推进至 48 再读取恢复至 24，队列共 3 条（`map-ger.log`）。验收前后核对 65 个本地化 CSV 与 `world_detail.dtexture` 一致。

### 2026-12-13：外交决议、建造、情报与 Godot 渲染复验

- **集中验收**：同一构建目录整体 Release 编译，CTest 串行 94/94（54.52 秒）。装配 409 项资产，CHI、ENG、FRA、GER、JAP、SOV、USA 共用 Catalog，七国运输船下单、重载一致（68.63 秒）。七国测试不代替逐项实机成交验证。Godot 实机地图拾取、输入及五面板验收通过。65 个 CSV 和 world_detail.dtexture 的 SHA-256 与本轮前一致。详情见 `map-tests.log`、`map-assembly.log`、`gpu-session.log` 和 debug 备忘录的同日记录。
- **接线原则**：对照仓库内 OpenHOI3 的 `CDecisionEntry`、`CDiplomacyView`、`CUnitAvailability`、`CBuildQueue`、`CTechnologyEffectsText`、`CPossibleLawEntry`、`CSpyStart`、`CEspionageEstimates`、`CStrategicWarfareImpacts`。业务在 Dillen 内容中声明，未恢复旧 apps 装配层。游戏内部文案使用现有本地化，不加指令前缀。
- **外交与决议**：按原生行身份与动作来源分派。显示、查看、执行分开，确认时按稳定行 ID 重取主体和资格。1933 CHI 开局可查看“结束第四次围剿”，尚不满足日期条件，不能提前执行。1936 CHI 先取消预览，再确认 `introduction_chi`，收到并处理事件 1000002，人力为 1500。对 CSH 打开许可草稿，串行和并行从 1 调为 2，取消未扣外交点；再发送通行权请求，外交点 4→3。发单不等于对方已接受。
- **参数窗口**：贸易、购买许可、技术共享、远征军、战争目标／召盟接到原有候选、预演与命令；普通收件和白和分别走其答复入口。条件不足可查看而不能确认，无可售型号不对空列表调用首项报价。尚未逐类完成双边成交、失效、撤销及各场景录制验证；贸易增减按钮不等于任意拖动报价。
- **生产与科研**：修正缺省 active 判定和已定义未研究科技的零等级，报价与确认共用可建条件。1936 CHI 运输船、单旅、两旅组成的师依次入队，订单 ID 1、2、3；师报价 3.07 IC、5.58 人力、117 日。1933 人力不足时保留设计、不入队。两个 CHI 书签均无已解锁空军候选，验证的是打开、返回，不是空军成交。科研详情与 tooltip 使用实际效果名、数值及换行；实测 `militia_at` 加入、移除，IC 与领导力步进、拖动。法律逐条使用原 GUI 图框，当前项高亮，效果分行。
- **情报与战略战**：CHI 境外人数 1933 年为 21、1936 年为 16；1936 CSH 驻在间谍 1，估值能源 48.900、人力 18.300，窗口按本地化精度显示。按观察者和月份确定抽样序列，未部署和基础输入不全不直接透出目标真值。战略战登记护航、盟军、轰炸三类影响，按工业规模折算、限幅和七日窗口清理；已有运输船损失接入，未验证实际交战产生全部三类非零影响。尚缺的战斗来源、情报项目与国家资料不补假记录。
- **正式会话**：复用 `Project-Dillen/build/frontend-test`，1933／1936 CHI 从初始菜单选国，经过八个面板、推进和保存；GER 场景从法国切换德国，创建运输船订单，第 24 小时存档，推进到 48 后恢复至 24，重开生产核对订单。证据见 `map-gui.log`、`panels36.log`、`map-ger.log`。本次没有另建测试工程。
- **实机性能**：Godot 4.7.2 .NET、Vulkan Forward+、RTX 4070 Laptop、1280×800。1936 CHI 回地图 240.8 FPS、2,885 次绘制／帧；科研 227.4 FPS、3,311 次／帧；推进中 238.8 FPS，发布版本 1341→1344。每段约 1.5 秒，不代表全局帧率或模拟速度。首次打开外交仍耗 193.7 ms，单独记录，不从稳定帧率推断开窗无等待。日志 `p36gpu.log`，截图 `panels-decision.png`、`panels-treaty.png`、`panels-technology-tooltip.png`、`panels-laws.png`、`panels-intel-selected.png`、`panels-division.png`。

### 2026-12-12：五个原生面板修复与实机复核

- **外交、政治**：列表按原 GUI 的框、内距、行模板和子控件偏移分别布局和裁剪。决议与法律首行不再截顶，部长更换按钮、原生任期文案、政党图例、支持率饼图和组织度柱图恢复。实测外交筛选与还原，内阁、法律列表打开与返回；这不是任免或立法结算验收。
- **生产**：修复进入设计器时重复查询所有军种而耗尽共享预算的问题，未提高预算。1933、1936 CHI 均从主生产页打开空军、舰船、附加旅和师设计器并返回。两书签的候选数依次为 0、1、8、8。舰船首项报价 7.50 IC，旅首项分别 1.45、1.38 IC；空军在这两个开局没有已解锁候选，未据此推断其他国家也为空。验证了报价与选择，未验证这几种军品最终完工部署。
- **科研**：修复同一国家的科技条目被合并的问题。两书签均取到 30 张步兵科技卡、48 条知识项；验证切页、打开 `militia_at` 详情、加入及取消研究、调整领导力与 IC 分配。截图中底部知识项使用已有图标和读数，不为缺值补造文本。
- **情报**：按 OpenHOI3 的 `CSpyStart` 和情报屏规则接入可证实的开局派驻、任务权重、抓获数、游击效率、目标国公开党派与内阁。实测三阵营、六大洲、间谍等级／秘密行动点／优先级／名称排序和目标切换；1936 CHI 选 CSH 显示 1 名在外间谍及对应等级条。历史明确的关系 0 不当成缺失。
- **仍有缺口**：部分方向的关系、停战和威胁依据不全，不能给出完整海外总人数与有效中立性。敌国月度情报估值、可见科研和生产报告尚无完整产出，未使用敌国真实库存代替估值。战略战三项缺少覆盖完整的事件流，未以零冒充。没有把预览按钮当作已完成的政治／情报命令。原有 65 个本地化 CSV 校验一致。
- **集中验收**：复用 `Project-Dillen/build/frontend-test` 整体 Release 构建，CTest **94/94**（52.13 秒）。CHI、ENG、FRA、GER、JAP、SOV、USA 共用 Catalog 的装配与运输船命令重载一致（70.44 秒）。1933、1936 CHI 桌面交互与第 24 tick 保存通过；另测 FRA→GER、继续至 48 再重载至 24。七国装配不等于七国逐面板点击验证。
- **Godot 窗口**：正式桥的地图输入／提示复验和 1936 CHI 真实窗口五面板开关、空军设计器返回通过。证据在同一构建目录的 `map-tests.log`、`map-assembly.log`、`map-gui.log`、`map-ger.log`、`panels36.log`、`gpu-check.log`、`p36gpu.log` 和 `panels-*.png`。地图阴影、高亮、帧耗和文字采样仅作诊断；数据及待验证原因见 `Project-Dillen debug备忘录.md` 的“合并轮：五面板与 Godot 球面诊断”。

### 2026-12-12：桌面交互收尾与 Godot 主地图实机验收

- **接线与故障定位**：外交无目标时仍可打开国家列表；选国、关系页、阵营／大洲筛选、成员旗帜和三角图均按列表稳定身份路由。各行旗帜及提示读取行内字段，不再错取全局目标；负偏移圆旗保留横向空间，过长邻省名在框内截短并保留原名提示。隐藏的高成本外交查询按可见组运行，战区使用现有编制查询。修正透明重复列表截获关闭键、横向滑块的轨道尺寸和拖动起点，科研滑块按声明的定点范围传值。没有改动本地化 CSV。
- **加载与绘制**：桌面查询、静态素材、面板预热和启动期程序分别记录。地图宿主读取本会话的内容根、默认日期、相机、地图模式和省名声明。东西回绕不再为每个地块申请实例着色器参数；视图与状态过期的拾取结果丢弃，连续滚轮保留有效锚点。只有中键拖动地图，界面输入优先。Windows 下仅复用已经销毁的同尺寸协程帧，每线程至多 32 个、512 KiB，不保留会话对象或求值结果。
- **正式构建与集中测试**：继续使用 `Project-Dillen/build/frontend-test`，Windows x64、VS 2022、.NET SDK 8.0.428、Godot 4.7.2 .NET。Release 完整构建成功，现有 CTest **94/94 通过，53.84 秒**。这不是旧 SDL 目标的 97 项计数。`native_interaction_panel_probe --assembly` 通过：CHI、ENG、FRA、GER、JAP、SOV、USA 共用 Catalog，七国均提交运输船订单并精确重载，耗时 75.69 秒。65 份 CSV 及地图细节纹理的前后 SHA-256 一致。
- **原生桌面会话**：`gui_renderer_smoke` 共用正式桌面桥，不作 GPU 取证。1933 南京选 CHI，实测能源／资金提示出现与清除、外交 94→1→94、国家列表选 CSH、成员旗帜选 BHU、三角图选 COL。生产、科研均经过按钮增减和滑块拖动并核对提交后的值。外交、生产、科研、政治、情报、战区、统计、战争统计共八页均能打开并返回；控制台错误可退出，推进至第 24 小时保存。1936 另测巴黎选 FRA 后改选 GER，运输船订单从 0 增至 1，保存于第 24 小时，推进至第 48 小时后还原至第 24 小时，订单仍在。
- **真实图形设备**：`map_host_smoke` 在 RTX 4070 Laptop、Vulkan、1280×800 上通过。正式地图 5616×2160、14,187 个省份、1,774 个瓦片。本次菜单地图就绪 20.956 秒，非进入世界总时长或多轮基准。海区 13029 不触发选国，陆省 4542 可选，进入世界后 4704 可打开省份栏。核对滚轮近景省名及缩远淡出、文字采样、能源提示框、生产与外交打开／关闭；日志无脚本或着色器报错。证据在同一构建目录的 `map-tests.log`、`map-assembly.log`、`map-gui.log`、`map-ger.log`、`gpu-session.log`、`map-*.png`。
- **边界**：七国装配仍分别报告 29、39、48、38、34、36、49 项显式缺失，未补造数值。面板能打开不表示每个二级操作、双边提议与结算都已验收。地图战线、层级线、范围圈、投影标记和战斗计划还缺相应业务数据绑定；本轮没有用自绘占位图代替，也未验证其他显卡或平台。

### 2026-12-07：面板交互、原生 Tooltip 与首开准备（本批复核）

- **纠正验收范围**：此前 97 项回归、七国数据和开始／存读通过，不等于每个面板内的控件都已操作验证。用户截图中的错误已在正式日志定位：外交无选中目标时被旧目标门禁拒绝，生产 `locked` 的布尔／整数声明冲突使发布失败；失败后仍停在同一个坏查询组，表现为整页无法点击。
- **内容与通用能力分工**：目标选择和生产字段类型在专语中修正；原生滑块模板按 GUI 的命名起点与步长实例化，行内读数、点击、按压／释放和拖动由显式绑定连接。通用解释器支持窗口原型的重复实例，不在 C++ 中识别外交、生产或国家身份。
- **Tooltip**：桌面消费器恢复原 GUI 声明的文本、动态来源、延迟、字体、背景和列表局部字段；静止悬停也更新，弹窗遮挡及移出时清除。不修改任何 CSV，不以日志或自造文案填充玩家界面。
- **加载归因与处理**：解析／冻结发生在菜单准备阶段，权威世界余下初始化发生在开始游戏阶段，并非打开面板时才初始化世界。首开卡顿另有首次纹理上传、目录计算和未变快照上的重复 Query；静态 GUI 资源前置准备，内容声明 `preload_when` 在进入世界前预热主要面板，缓存只复用同一权威快照、主体、角色和类型化输入。临时预热发布不能污染正式界面的失效／清理基线；世界写入和读档仍重新计算。
- **失败边界**：保留最后完整画面，但不从旧帧下达世界命令；原生确认键通过声明返回安全导航并重新发布，不重放已提交操作。未登记的静态资源在日志列出，不绘制替代图案。后续实窗、集中回归及资源散列结果见 2026-12-12 记录。

### 2026-12-07：选国大厅的开始操作、布局与原生文案

- 选国说明、国家元首标签和错误标题直接读原本地化；国家卡读所选书签的政体和元首任职。缺资料或译文就留空，不回显键名、领土计数或装配诊断。没有修改 CSV。
- 开局按钮沿原生大厅的命中区域提交；有未完成的界面操作时不重复提交，耗时操作显示系统等待光标。预览续建的阶段和错误写日志，不拿日志充当玩家文案。
- **偏移验收**：书签按列表内容框、原生边距和模板坐标定位，滚动条偏移不移动行；透明外框不再吞掉第二排标签的点击。在 1600×900、1280×800、1365×720、1200×750 核对文字、卡片、开始键及边缘命中。1600×900 首卡位于 (5,55)，尺寸 240×44；1280×800 首卡位于 (4,44)，不遮标签。
- **数据验收**（`lobby-seven.log`）：在 1936.1.1 对 CHI、ENG、FRA、GER、JAP、SOV、USA 逐国比对选国卡的政体、元首与实际组件和任职关系；七国及保存重载通过。正式资源绑定验收读取 65 份原有本地化 CSV。
- **原故障对照**（`lobby-input.log`、`lobby-serial-control.log`）：同一正式书签 1933.1.1、同一省份 5540 选中 CHI，开始键按下、释放均命中。默认 32 线程的资源初始化用时 149.207 秒、补给刷新 690.856 秒，15 分钟仍未进世界；单线程分别为 4.248 秒和 32.954 秒。两种配置各自的指令数和命令数相同。这是定位对照，并非整机性能基准。
- **分开测准备和执行**：复用现有验收程序的 `--opening-initializer <准备线程> <世界线程> <末项>`。在相同的自适应执行器下，准备 32／世界 1 的科技刷新仍需 44.838 秒，准备 1／世界 32 则为 6.980 秒；不能把整段差额归因于事务冲突。保留硬件线程数和并行解析，在 Windows 会话宿主嵌入 Segment Heap 清单后，准备 32／世界 32 的同项为 1.095 秒。实际游戏、实窗验收及无窗口验收三个二进制均核过内嵌清单。对独立任务保留并行，便宜或反复失效的推测不再强行开工；改变的是执行成本，不是初始化内容。
- **最终实窗**（`lobby-native.log`）：不指定线程数，实际 32 线程。开始菜单 → 1933.1.1 长城守望 → 地图点选省份 5540 → CHI → 开始 → 世界顶栏 → 走时、暂停 → 游戏菜单保存。预览准备 13.903 秒；点击开始到进入世界 45.488 秒，其中资源初始值 2.615 秒、补给刷新 12.246 秒，分别仍为 3,796 和 378,910 条命令。整条窗口验收（含载入、点击和保存）68.60 秒。tick 1 存档 124,114,129 字节，和同书签单线程对照 `lobby-save-control.log` 的 SHA-256 相同：`07c5d06ea7ff2047af7132c394e0515ae36e55131520be4cd9f9233e5c8abd63`。
- **交付复验**：原有 `frontend-test` 目录整体覆盖构建 Release，串行 CTest 97/97 通过（73.97 秒；`lobby-native-tests.log`），地图原纹理散列不变。最终版默认配置另跑 1936 七国国家卡、下单与存读回归，7/7 通过（`lobby-native-seven.log`）。正式 `project-dillen.exe` 独立启动至原生初始菜单并经屏幕核对，未代玩家选国（`lobby-ready.log`）。

### 2026-12-06：第 3 步，恢复正式桌面会话

- **玩家入口**：从仓库运行 `Dillen-Game/play.cmd`，或运行同一个 `project-dillen.exe --window --session Dillen-Game/assembly/game.dsession`。启动只显示原生开始菜单，不替玩家选国或进入世界。命令行模式仍可单独使用。
- **世界与画面**：菜单前准备正式内容与初始预览。同书签复用预览；换日期复用冻结 Catalog，成功后才替换日期世界；点击开始才继续余下初始化。界面只读已发布的快照，地图拾取的省份源 ID 经声明查询所有者；绘制和命中共用同一布局。中键旋转、滚轮缩放不改为右键操作。
- **装配边界**：`desktop_view.dasset` 声明各原生窗口、显示条件、查询组和按键；宿主提供绘制、输入、串行调度与存储，不认识国家 tag、生产项目或面板业务。使用原 GUI、GFX 和 CSV，未恢复旧的游戏 C++ 装配层。
- **窗口发现并修正的问题**：大厅的几页含同名书签列表。按名称逆向找会命中隐藏页；现在行模板、滚动和命中都沿可见控件的实际路径。生产 IC 的部分投影把含义不同的字段都发成键 `3`，改回各自的声明名，不放宽冲突检查。生产首页现在只发布订单、库存、IC 和直接操作所需的查询，不在打开首页时计算所有军品报价。报价所需字段按原键读取，不修改定价公式。
- **失败行为**：查询或投影发布出错时不以半更新的数据替换完整画面，不从旧帧下令或继续走时。可在原生提示框重试读取；不会重放先前已提交的命令。真实测到的军品报价超额不是人力计算错误，预算诊断按实际执行顺序定位，而非按名称报后续读数。
- **未验边界**：本轮读档入口是本局的原生控制台；不宣称大厅已能浏览存档。接回一个面板不等于面板内所有命令和所有军品详情已逐项实测；军牌、指挥链、地图标注与天气等图层也不能以基础政治地图通过代替验收。
- **最终构建与回归**：复用 `Project-Dillen/build/frontend-test`，Release 全量构建成功，现有 CTest 串行 **97/97 通过（77.15 秒）**。地图耐久性测试完成后，核对原有 `world_detail.dtexture` 的 SHA-256 与测试前一致。构建和回归日志分别为同目录 `desktop-build.log`、`desktop-tests.log`；不把这些测试计作玩家实窗操作。
- **实窗验收**（`desktop-flow.log`）：用原生控件从开始菜单进入选国，列表显示 6 个书签；点击将 `1933.1.1` 切到 `1936.1.1`，再点巴黎（省份 2613）和莱比锡（2207），分别选中 FRA、GER，预览期间 tick 保持 0。以 GER 开局，在生产页点击商船，权威队列由 0 变 1，订单 ID 为 1。通过顶栏走时并暂停，游戏菜单在 tick 1 保存；推进到 tick 2，再从控制台读回 `1936.1.1 1:00`，重开生产页仍是同一订单。测试存档为 124843161 字节，使用独立临时目录；最终配置的单查询与整次发布预算均为 5000000。
- **七国验收**（`desktop-seven.log`）：正式装载 379 份展示资产、65 份原有本地化表；CHI、ENG、FRA、GER、JAP、SOV、USA 逐国查询、实际下达商船订单并读档，**7/7 精确还原**。切换书签复用同一冻结 Catalog，开局存档 124843977 字节。该回归耗时 400.42 秒，包含七国操作、存读与切换书签，不是单次开局耗时。
- **给玩家的窗口**：另启动正式 `project-dillen.exe`，实窗确认显示含「单人游戏」的原生开始菜单，未选国、未开始游戏。`desktop-window.log` 本次从启动到 1933 预览就绪为 184.95 秒，部分时间与七国回归重叠，不作为新的性能基线。

### 2026-12-06：第 2 步，旧装配职责的专语接线

- **本轮入口**：`Dillen-Game/assembly/game.dsession`。源层、书签与玩家主体、历史初始化顺序、时钟、顶栏、省份与地图、交互、生产科研、外交、政治谍报、战区统计均有内容声明入口。旧职责到声明的映射见 `Dillen-Game/assembly/README.md` 和 `Project-Dillen/docs/DSL_ASSEMBLY_GAP_AUDIT.md` §9。引擎不按 tag、程序名或面板名分支。
- **正式语料发现的接线错误**：实体 Query 必须用实际世界实体类型校验，不能把稳定 ID 当类型；科研和外交本地初值须登记为 GUI 来源，随已校验目录创建每会话独立的数据；商船／护航资格复用原程序默认前置条件，不读取未声明的具名 trigger，也不因其他库存缺失而隐藏整个面板。
- **隔离投影**：在本轮正式资产上读取禁运传播、许可强度、地图距离带与淡入淡出，校验异常输入不能留下部分结果。宣战的三项原始输入显式传入；小图按原邻边顺序预演得到基础 33000、首个观察方变化 32740、另一方 0；逐一缺输入拒绝，正式世界不变。这不是实际宣战或达成和约。
- **外交目录**：用正式声明和有稳定行 ID 的输入验证了三棵远征树的 `2 < 02 < 10` 排序、普通／参数收件混排和分享菜单灰行。验收还暴露了没有所选国家时普通收件也会消失的问题；已修为保留玩家收发件，只有需要目标的行才要求对方主体。
- **决议与事件**：外交原 ListBox 通过显式绑定使用原生独立行窗口；不重画按钮，也不从列表序号推导交互身份。目录和独立面板均从会话声明加载的 CSV 取标题与说明。正式 CHI 决议 `introduction_chi` 使人力 0→1500、补给 552.78→15552.78，同 tick 登记 1000002 并从可见目录消失；GER 发起的 ENG 事件 1001 点选后中立度 100→97，恢复开局存档后可再次查询。
- **师设计器**：按「编制上限 → 解锁 → 已用配额 → 可选行」发布；不为每个兵种重复扫描整支部队。正式语料还发现嵌套条件把 `current` 当具名外层使用，误读了最内层哨兵；现显式引用 `catalog_freshness`，未提高指令预算或跳过兵种资格。
- **最终集中验收**：复用 `Project-Dillen/build/frontend-test`，Release 全量构建成功，现有 **97/97 CTest 通过（108.21 秒）**。同一构建的 `native_interaction_panel_probe --assembly` 另行通过（307.522 秒，包含七国交互、反复存读及切换书签，不是启动耗时）。正式装载 368 个展示资产、65 份原有 CSV；1936.1.1 对 CHI、ENG、FRA、GER、JAP、SOV、USA 逐国发布，均读到 146 国、6 个书签、10 种省份建筑。各国师设计器返回 8～19 行，核对了不限额民兵与中／日／英专属资格；七国均实际下达一次商船订单，权威队列增一，重载逐字节还原。正式开局存档 **124843977 字节**；切换 1933.1.1 复用同一冻结 Catalog。无源值仍标为缺失或空，不计作读数正确。
- **复查入口**：构建、回归、正式七国日志分别是同一构建目录下的 `assembly-current-build.log`、`assembly-current-tests.log`、`assembly-current-world.log`；复跑命令见 `Dillen-Game/assembly/README.md` 的「集中验收入口」。
- **交付边界**：本轮验收是内容、GUI 解释／输入路由及权威世界执行，不是正式游戏窗口验收，不将原来无生产者的外国情报、战损时间序列等填零。未改原 GUI／GFX／本地化或只读参考工程，未提交 Git。

### 2026-12-03：专语通用缺口补齐与集中回归

- **本批实现**：内容声明装配源层／root／时钟并复用准备结果；冻结 Context 的类型化值参数；Object/List 查询投影与稳定行 ID；本地、宿主及权威动作的声明路由；通用 CSV token／数字显示；原生饼图与折线图 GFX 消费。主体、角色可由 Query 引用提供，不按国家、资源或面板业务名分支。
- **架构边界**：继续使用统一 Frontend → Connector → IR → Runtime。未恢复旧 apps；没有新增游戏公式／业务 opcode，也没有移动旧业务 C++ 进库。游戏原文、GUI、GFX、本地化与两份参考工程不动。声明用法及明确限制见 `Project-Dillen/docs/DECLARATIVE_ASSEMBLY.md`，盘点状态见 `Project-Dillen/docs/DSL_ASSEMBLY_GAP_AUDIT.md` §8。
- **集中测试**：复用原 `Project-Dillen/build/frontend-test`，Release 全量构建成功，最终现有 **97/97 CTest 通过（84.83秒）**。新增断言放入现有测试目标，没有新建一批 probe 程序。覆盖同模板不同输入、错误输入零提交、待选参数存读、跨日期共享 Catalog、声明时钟／暂停、稳定列表行、同 revision 重载失效、草案预算、文本缺值和原生图表；原1024层嵌套及架构边界回归仍通过。并行复核修复后另覆盖64实体1／4线程的结果／预算／存档一致、List输入验证预算、通过data键读取过期Query的拒绝，以及宿主缺失／错型来源无副作用。
- **宿主执行**：同一 `bin/Release/project-dillen.exe --session …` 用两份不同规则集声明启动，status／quit 均返回0。日志在同一构建目录：`dsl-gap-build.log`、`dsl-gap-regression.log`、`dsl-gap-session.log`。首次集中回归漏登记新增诊断码，补齐契约及失败用例后重跑全部97项通过，不合并旧通过数字冒充当前结果。
- **仍未完成**：旧业务计算与各面板目录尚未逐项迁入专语，原 status_readouts 等也未自动改写；内部跨 Context 的值参数不隐式继承。当前没有恢复正式游戏窗口，GPU smoke／通用宿主不是正式菜单到游戏的窗口验收。继续按“职责迁移 → 正式链路”推进，不把接口通过写成第12／13合并轮收尾。未提交Git，用户已有清理与暂存不动。

### 2026-12-03：新架构第一步——专语职责静态盘点

- 盘点报告：[取消装配层后的专语职责盘点](Project-Dillen/docs/DSL_ASSEMBLY_GAP_AUDIT.md)。对照根目录保留的旧 `apps/`、当前前端／连接器与 OpenHOI3 源码，列出 14 组职责；不恢复旧游戏装配层。
- 现有 Scope／Trigger／Effect、类型化表达式、共享模板、历史初始化、Query、事务及准备结果复用继续使用。主要剩余项是启动声明消费、外部类型化值参数、结构化查询发布、GUI 动作路由及展示声明／原生图表适配，不重建语言底座。
- 已发现旧 C++ 仍计算人力 tooltip 公式、工业／领导力分配与生产报价，并按 GUI 输入特化交易；这些需要真正迁入专语，不能将旧函数搬入引擎后仅包一层声明名称。政治候选窗等原先只有查看能力的部分，另记玩法缺口。
- 本轮仅文档盘点，未改实现、未构建或运行测试；第 2 步职责迁移及第 3 步正式实机链路尚未完成。下方旧报告和测试数字保留为历史证据，不代表重构后已验收。

### 2026-11-28：玩家面板第二次接线（原生文字、图像和实际操作）

- **文字边界**：删除外交按钮在 CSV 翻译外附加的「命令／发出」前缀；区分收发方向靠实际收件与动作，不改名字。不新增、改写或转码本地化：工作前后 67 个文件的路径与字节聚合 SHA-256 均为 `AEE77EE99EDB0AAD6EFECFB8F0F07A8802D80F1FCBDC180D12CCC467F81E6088`。
- **外交范围**：用本地 OpenHOI3 的 `CDiplomacyActions.cs` 逐类核对：宣战／有限战争、召盟、远征军、科技共享、议和、追加战争目标、同盟、互不侵犯、保证、申请／给予通行、阵营、靠拢、影响、禁运、贸易、生产许可、债务、请求／提供租借。列表选择、提交资格、收件方答复和实际结算是四项不同证据；存在按钮或冻结命令不证明已经成交。白和不得退化为结束整场战争。
- **科研**：四条领导力分配读取各自的实际点数，保留两位小数。原版 DDS 的两端是底图插槽；在 GUI 指定位置叠加原生减／加按钮、中间滑块及真实需求读数，不另画圆点。1936.1.1 CHI 实屏总量 2.36，科研、情报、外交、军官各 0.59。队列和详情使用原窗列表原型、按钮、图标、图片及 CSV 的名字和描述；无真实资料不写自制说明。
- **政治、情报与生产**：按 GUI 路径绑定现有精灵、旗帜和肖像，`shieldtype` 由通用布局解释器读取而不是丢弃。政治／情报原生 GFX 80/80 存在；7 面国旗、145 个具名肖像与对应路径见 `Project-Dillen/tests/data/government_missing_native_art.txt`，不画替代品。原窗实测 CHI 步兵旅和运输舰、GER 截击机的资料与型号照片；1936 年 CHI 没有已解锁的空军选项，没有借用 GER 的选项。陆军师另走原生师设计器，不把「陆军师」接为「附加旅」；实点添加、移除、关闭并返回生产主页通过，取消不改变世界。这不等于所有预备役、并行生产和保存设计模板选项均已验收。
- **正式外交验收**：同一 Release 的 1936.1.1 和 1941.12.7，逐一核对 CHI、GER、USA、SOV、ENG、FRA、JAP、ITA 的实际行动行、原文标题和胜利点。两局科技共享原窗均可选择／取消理论；1936 年 CHI／COL 的军事通行提议经过实际发送、存读、接受／拒绝以及旧收件拒绝二次结算。该玩家两局核查的 15 个贸易对象均无可成交的已核验陆路现金条件，8 个对象均未证实能负担验收用的 2 串 × 2 并生产许可；白和没有合格凭据，不报成交。日志：`Project-Dillen/build-render/player-1936-diplomacy-interface.log`、`Project-Dillen/build-render/player-1941-interface-repair.log`、`Project-Dillen/build-render/player-world-interface-final.log`。

- **换玩家复核**：1944.6.22 以 GER 而非 CHI 为玩家，复核同一组八国。己方无双边操作行，选 CHI 有 15 行，选 JAP 有 10 行；占领胜利点和可见行动从当时世界查询，不套固定的动作数。原版界面科技共享选择通过；未产生真实海运或生产许可成交。日志：`Project-Dillen/build-render/player-1944-interface-repair.log`。
- **生产／科研正式操作**：`dillen_game --check-panels --check-economy-day` 在 1936.1.1 CHI 完整通过。指针拖动只预览，松开才修改世界；科研四行以 0.01 点增减并在极值禁用相应原生按钮。两项科研实际入队，原窗显示两条记录，可上移、下移、置顶、置底、取消；详情显示对应原图和已有译文。原生师设计器两旅草案可增删并取消，所测组合未取得可提交报价，不计为已投产。工业六项分配跨日及重载一致；八国复核中五国有过账数据、两国余额变化。日志：`Project-Dillen/build-render/player-native-interface-acceptance.log`；实屏：`Project-Dillen/build-render/player-ui-evidence/queued-research.png`、`Project-Dillen/build-render/player-ui-evidence/production-division-designer.png`。

### 2026-11-28：战争统计、外交胜利点、工业分配和科研卡片

- **生产和科研的实际操作**：生产页按原 GUI 的父框、位置和文本框排版，滑条沿用原生轨道与滑块。六项 IC 份额可左键拖动、右键锁定；拖动中只预览，松手才提交。科研的四项领导力是另一组命令，不随工业份额一起改。正式窗口实测两种分配、锁定和存读，并在真实队列分别加入及取消一个运输船项目、一项科研。截图在 `Project-Dillen/build-render/player-ui-evidence/panel-prod.png`、`Project-Dillen/build-render/player-ui-evidence/techtree_theory_folder.png`；战争统计的海军页见同目录 `war-statistics-checked-naval.png`。
- **1936.1.1 → 1.2 的跨日复验**：修正每日科研仍按旧目录 315 项校验的问题（现为 329 项）；工业增减读玩家已提交的六项原始定点份额，不再由开局三位小数反推。实测 tick 24：八国核对，五国有可过账记录、两国余额实际改变，缺数未补零；CHI 的六项份额、余数、锁定位、生产与补给两项读取在日界及重载后都一致。正式程序合并日志：`Project-Dillen/build-render/player-native-panels-acceptance.log`。
- **胜利点口径**：国家栏以本国法定所有的点数作分母，同一国家仍控制的部分为绿，已被其他国家或叛军控制的部分为红。没有所有点或有控制权无法核实，不画一个假的 0%。阵营栏是该阵营成员实际控制的点数／全球点数，包含占领所得。两栏使用原生 `country_diplomacy.gfx` 的红绿贴图；界面只读，不更改所有权或控制权。
- **1941.12.7 实局对照**：在正式外交页逐行选择 CHI、GER、USA、SOV、ENG、FRA、JAP、ITA，独立从省份权属核对国家条分别为 **9/25、148/148、56/56、128/181、124/124、7/99、121/121、63/66**。轴心、同盟、共产国际分别控制 **624、229、128** 点，全球 **1252**。没有把未归入三大阵营的点数从分母扣除。日志 `Project-Dillen/build-render/player-1941-victory-check.log`。
- **外交行动**：不再用固定五行充当全部外交。行动行、确认和提交使用同一冻结命令和所选对象；普通收件按提议 ID 答复，发件不能冒充收件。1936.1.1 CHI/COL 对照：实际发送、预览取消、提交前重验、存读后分别拒绝／接受、旧句柄不可重复提交均通过；同一书签白和有 1 个交战对手，但没有可发送的当时刻凭据，**不是已成交**。正式 `--world-check` 同批八国与存读通过，日志 `Project-Dillen/build-render/player-native-diplomatic-actions.log`。不从全国威胁推导双边威胁，不把整场停战当双边白和。
- **科研资源核对**：48 组知识类素材、研究加成与完成图标原已存在，是没有接到原 GUI；另一部分是正式目录缺少本版本继承的理论科技。补回 14 条后，共 329 条定义，322 个有当前 GUI 卡位。7 项旧海军科技无本版坐标；`militia_conversion` 只有位置没有定义，`gun_base` 确无详情照片，1 项研究输入不是已登记知识类型。都不套不相符的图标、坐标或数值。逐项清单见 `Project-Dillen/docs/round12-13/RESEARCH_PANEL_HANDOFF.txt`。
- **战争统计不是统计总览**：点顶栏最右紫色按钮 `swm_open` 打开原 `swm_window`。实窗核验海／空／陆三页、三个时段、敌国选择、14 个原生图框和原生提示；不会修改权威世界。现有海运损失和陆战结案读取实际回执，部队强度损失不换算成未经证实的人力或 IC。14 图所需的**逐敌国完整时序账本**尚无生产者；没有数据就明确标示，不画零线、不把单场损失当整月总计。
- **外交补验**：1944.6.22 再核八国、三个阵营；SOV→CHI 关系在 1941 为 100，历史终止后 1944 实际显示 **0**，无此方向证据的国家仍不显示数值。1936 年 COL 向 CHI 提议给予通行，在 CHI 点击接受前没有通行边，接受后只增加 **CHI→COL**，恢复接受前存档后无该边。见 `Project-Dillen/build-render/player-1944-victory-check.log` 和 `Project-Dillen/build-render/player-current-diplomatic-actions.log`。普通申请和主动提议给予不是同一操作；保证独立、解盟等只有满足实际派遣和领域条件才可执行，本批未用虚构通道证明它们成交。

### 2026-11-28：书签复用、事件拖动及六个原生面板

- 验收入口仍是同一份 Release `dillen_game.exe`。正常启动在主菜单出现前解析历史，保留冻结目录、日期索引和未写入日期历史的静态世界。进入选国不再建第二个世界；换书签只在共享基线上装配该日期，地图窗口、镜头和静态纹理不变。按 Play 才在同一个预览世界继续剩余初始化，不为每个书签常驻一份完整世界。
- **两个晚期书签**：1944 的原始阻塞在芬兰编制的整数型号，不在地图着色；按确认只把 `history/units/FIN_1944.txt:201` 的 `9RR` 改成 `9`，二进制差异仅为删除两个 `R`。1941 旧程序就能建世界，故单独检验正式 GUI 选书签而不将二者混为一个原因。1941.12.7、1944.6.22 均从正式菜单选入、点地图或国旗再点 Play，在原预览会话进入游戏。逐省比较所有权和国家／叛军控制权，分别有 **1,384、1,601** 个所有者和控制者颜色不同的省份。政治底色取所有者，覆盖沿用原生 `stripes.dds` 及控制者颜色；选国点击仍读所有者。
- **返回同一书签**：本机依次点击 1944→1941→1944，到预览可交互分别为 **3.11 / 2.60 / 3.08 秒**（不含 Play 后的剩余业务初始化）。准备阶段物化 **13,370** 条不随日期变化的字段写入，三个书签各实际跳过 **13,370** 条；仍按书签处理关系、编制、日期溯源及冲突。省 10297 的基建始终为 2、来源仍是第 5 行；省 2402 在两个书签都属 SOV，控制者由 GER 变为 SOV，1941 无燃料历史值而 1944 为 100。两次 1944 预览的完整存档 SHA-256 均为 `8d6e9cf2c7559a1a49f7af9d033dedbd50a3634106226dc60004fd50ab04d4a1`，最终 Play 沿用该预览。日志：`Project-Dillen/build-render/player-bookmark-revisit.log`。
- **事件**：正式 CHI 开局事件 `1000002`，使用原 `EventWindow` 布局。左键拖背景/标题，按钮和列表优先；控件、文本、裁剪和命中矩形跟随窗口。SDL 实窗覆盖二次拖动、出界释放、失焦、控制台遮挡、移位后点击选项及 `moveable=0` 反例，没有提交事件效果，也不改变地图中键。
- **界面**：从原顶栏按钮依次实点生产、科研、政治、情报、战区和统计，分别绘制原生布局并关闭；另实点科技分类、法律选项预览、情报对象与部长页、统计分类。部长肖像实际有调色板 TGA，不能把「文件存在」或只支持真彩色 TGA 当作已显示。界面浏览不改写世界；战区列表是编制隶属，不是作战计划；政治候选预览不是颁法或任命，情报无报告不是已知零。真实窗口截图在 `Project-Dillen/build-render/player-ui-evidence/`；过程日志与构建输出留在同一构建目录，不建立额外测试程序。

- **实际操作**：生产页点击运输船下单，再点该行的取消；科研页选择一张真实科技卡、开始研究、再取消。两次均先核对新增的权威项目 ID，再核对取消后队列 ID 集合恢复原值，非界面自行删行。科技分别保留原布局的两排分类标签，带 `allow` 的科技使用冻结条件查询。情报页本国优先级点选 **1→2**，存档重载仍是 2；战区“前往”实点后镜头居中在本国所选 HQ 的权威所在地 **5494**，不改倍率、归属或世界时间。统计页可分类、分页及排序；没有来源的统计项不补零。科研、生产以显式选择的八个命令模板工作，不为取消一个项目而恢复全部算子表。
- **1936.1.1 顶栏复验**：在同一正式程序内用八个不同主体分别发布 Query、渲染原 GUI 并重载核对。人力按 OpenHOI3 年产／月度、增援需求和实支区分；不满度用消费品投入与需求差额，IC 区分基础、可用及未花费。使用原 CSV 的变量，不增加本地化文本。下表是这次实际显示（— 为权威输入不足；**0 是真实读数，不是 —**）。全部八国的 Query 与存读一致；不等于八国所有经济来源都齐备。

| 国家 | 人力：增援需 / 已用 / 每月 / 基础 | 不满度日变 | IC：浪费 / 基础 / 可用 |
| --- | --- | --- | --- |
| CHI | — / 0.00 / 12.4 / 513.793 | +0.10 | 6 / 21 / 13 |
| GER | — / 0.00 / 4.3 / 272.632 | — | — / 147 / 161 |
| USA | — / 0.00 / — / — | — | — / — / 135 |
| SOV | — / 0.00 / 12.6 / 1163.162 | — | — / 161 / 157 |
| ENG | 0.00 / 0.00 / — / — | — | — / — / 93 |
| FRA | — / 0.00 / — / — | — | — / — / 73 |
| JAP | 0.00 / 0.00 / — / — | 0.00 | — / — / 81 |
| ITA | — / 0.00 / 5.1 / 236.769 | — | — / 69 / 60 |

- 对读依据是仓库内 OpenHOI3 的 `lib/OpenHOI3.Sim/Economy/CManpower.cs:120`（年产换月产、月度上限、按当月天数每日入池）、`CProduction.cs:413`（实际不满度入账及消费品差额）和 `CIndustrialCapacity.cs:66`（按省汇总与按国结算）。界面发布数值、当日权威收支及历史初值分别验证，不能用昨日结果或界面估值假充今日入账。
- **首日真实结算**：从 1936.1.1 的权威世界推进 24 tick。修复日界先清空旧读数，却未生产当日战略资源／基础 IC 凭据的问题；通行检查走当事方战争关系，不再逐邻省重复扫描所有战争。正式日结消耗 **131,381,871 / 144,000,000** 条指令，本次算法耗时 **9.54 秒**，不修改 Kernel 全局预算。CHI 人力 **0→0.40**、不满度 **0→0.10**（原始入账为 400、99 个千分单位）；GER、SOV、ITA 人力分别入账 139、406、165 个千分单位。JAP 不满度当日有实证、变动为 0。八国逐项对读、五国有至少一项可结算，存档重载后读数和收支一致。
- 这不是八国所有变量都可计算：USA／ENG／FRA／JAP 的人力省级输入分别仍有 73／73／53／25 处缺口；这些国家的完整基础 IC 也不能由可用 IC 反推。CHI 当日增援需求仍缺 `disrupt_production` 对单位修复的完整输入；无当日实际支出凭据，不把开局的 USED=0 或 WASTED=6 沿用到次日。可复查 `Project-Dillen/build-render/player-merged-acceptance.log` 的 `DAY` 与 `PLAYER_DAILY_SOURCES`；同次正式程序通过 38 条开局历史样本、事件拖动和六个面板。两条用例已登记为 `native_player_bookmark_revisit`、`native_player_panels_and_economy_day`，都调用正式游戏，不生成测试专用程序。
- **交付窗口**：覆盖原 Release 后以无参数启动。实际 SDL 窗口可见且响应，日志 `Project-Dillen/build-render/player-opening-menu.log` 出现 `PLAYER_MENU_READY prepared=1 bookmark=1933.1.1`；交给玩家时停留在主菜单，没有代选国家或推进游戏时间。

- **仍未开放的操作**：政治页能看现任、画像、岗位、法律与候选资料，不把“查看”冒充任命或立法。任命还需要可按日期更新／移除的候选池、政府和岗位资格；改法还需要同组资格及费用、确认后扣款、重计生产造价和旅上限等连带效果。情报页本国优先级已可提交，不等于能在任一外国执行间谍任务。战区列表和总部定位已接，不等于战区 AI 作战计划；统计以实际可见数据为限。上述按钮不使用界面本地改值代替权威命令。

### 2026-11-28：外交页的开局决议与顶栏实测

- 原先正式游戏只挂了少数决议文件；“已登记几个程序”既不能证明 CHI 满足条件，也不能证明玩家看得到。现在按 `SF_Beginning.txt`、`SF_Introduction.txt` 及国民政府改革、围剿原文接入，并从顶栏“外交”实点原生决议行。复用 `country_diplomacy.gui` 的列表、按钮、事件窗、原图和 CSV 文本，没有另画面板。
- **1933.1.1 CHI**：“漫天花雨·秩序威权之花”可点击，打开事件 `1001118`；“结束第四次围剿”可见但不可点击。**1936.1.1 CHI**：同名开局决议打开 `1000002`，不是 1933 事件。两个书签均核验提交后开局决议不再可见；1936 可见窗口实点前后，人力 0→1500，补给 553→15553。
- **日期边界**：直接按对应书签建局，1933.1.2 可点击“启动陆军改革”，1936.1.2 可点击“整理地方部队”，均有真实事务提交；“结束第四次围剿”1933.4.15 仍锁定，4.16 可提交。不是从 1 月空跑到 4 月，也不等于外交目录中的全部决议均已接线。
- **两书签八国**：测试读取原生 `leadership_number / diplomacy_number / espionage_number` 三个数字框，与权威 Query 逐一比较并重载存档；读数完整性与是否有数据分开统计。军官是实际军官池／需求，外交是可用点数，间谍是分派后的剩余可用人数（截去小数），不是境内已部署人数。“—”表示确有来源未闭合，不是 0。

| 国家 | 1933.1.1 军官／外交／间谍 | 1936.1.1 军官／外交／间谍 |
| --- | --- | --- |
| CHI | 60%／4／0 | 60%／4／0 |
| GER | 140%／29／0 | —／29／0 |
| USA | —／—／1 | —／—／1 |
| SOV | —／32／0 | —／32／0 |
| ENG | 100%／—／0 | 100%／—／0 |
| FRA | —／—／0 | —／—／0 |
| JAP | 100%／18／0 | 100%／18／0 |
| ITA | —／13／0 | —／13／0 |

- 八国的间谍栏在两书签均有分派回执，不是把缺失补成 0。GER 的 Euskirchen、FRA 的 Maubeuge 虽无洲定义，但与本国首都已有陆路连通；这足以排除海外修正。旧判断误把两国的全国领导力和间谍一并标为未知，已修正并复验。
- 1933 CHI 编制：删除旧第 998 行提前关闭战区的 `}`，保留旧第 1032 行；严格装配又定位到 260、634 两处 `location = 5435·`，仅删尾随间隔号（省份 5435 贾汪已登记）。其余字节、编码、换行及部队数据不变。正式世界装配 300 个团、11 艘舰、2 个航空联队，两支舰队与两个航空军仍隶属原战区，造舰条目仍在根层；军官池 14,592，需求 24,320。1936 CHI 是另一套编制，池 9,474、需求 15,790，比率恰好也为 60%。1936 GER／USA／FRA 的选定编制结构损坏，SOV／ITA 缺所选文件；未改这五国历史，新建 HQ 不替代全国需求。见[军官来源](Project-Dillen/docs/round12-13/OFFICER_START_SOURCES.md)。
- 日本的完整基础 IC 尚未知，但完整当日证据给出的上下界除以 5 后取整均为 18，两个书签的外交池均据此发布 18，不回填基础 IC。USA／ENG／FRA 的确切外交点仍缺：部分有工业的省份缺当日驻军镇压值，不能把部分 IC 当完整分母。
- 测试使用同一份 `Project-Dillen/build-render/apps/game/Release/dillen_game.exe`。用例为 `Project-Dillen/tests/data/player_opening_decisions.tsv`；日志为 `Project-Dillen/build-render/player-opening-1933.log`、`player-opening-1936.log` 和同目录 `player-decision-<日期>.log`。可见窗口截图：外交页（历史构建截图，当前工作树未保留：`Project-Dillen/build-render/player-opening-chi-diplomacy.png`）、点击后事件窗（历史构建截图，当前工作树未保留：`Project-Dillen/build-render/player-opening-chi-event.png`）。本项不标记合并轮或整个外交 GUI 完成。
- 最终实树结果：上述六个日期的验收表分别通过 21、25、2、2、1、2 项，共 53 项（混合源数据与界面断言，不是 53 条决议）；1933、1936 八国分别通过读数和重载核对，另一次 1936 正式整窗 `--world-check` 通过。可见窗口实点决议后，继续点事件选项也实际提交；用户窗口另从无参数初始菜单打开，未代选国家。

### 2026-11-27：OpenHOI3 规则与权威世界接线

- 开局外交按书签、观察国和目标国查询。显式 0 单独保留，和同方向 absent 并存则整笔失败，不采用正证优先。上次战争独立取证；开局时刻允许重发，此后只读原快照。正式语料未追加，未启用 R／T 缺省。验收见[本批接线与测试报告](Project-Dillen/docs/round12-13/OPENHOI3_WORLD_WIRING.md)。

- 普通通行提议重发实测：正式游戏 `--world-check --check-offer-resend`，1936.1.1，CHI 玩家。保留 CHI→NEP 发件箱，在 NEP→CHI 发件前存档；拒绝和接受两分支均从该档开始，读档前后资格一致，两次提交均成功。拒绝退款并撤回单方通行后，用权威时钟实际推进：T+168 时余额 1、费用 1、`eligible=Match`，但 `trigger=NoMatch`，无提交；T+169 获新收据，旧接受／拒绝句柄均不能修改新单。日志：`Project-Dillen/build-render/offer-resend-world-check.log`。不将此结果计为白和或 96 小时答复门禁实测。
- 交付、书签和未通过／未覆盖项集中记录在 [本批接线与测试报告](Project-Dillen/docs/round12-13/OPENHOI3_WORLD_WIRING.md)。该报告替代下条提案中已确定的期限与已装载历史项，不替代尚未完成的玩法。
- 使用原有 Release 正式游戏，不新建验收程序。1936 年八国窗口回归与独立历史样本分开计数；其他书签的历史断言不冒充整场游戏或每条运输、和平交易成功。

### 2026-11-27：外交阵营正式徽记与 OpenHOI3 接线提案

- **修正对象。** 成员栏的 `GFX_icon_factions` 原来实际读到占位文件 `gfx/test/factions.tga`。大、小徽记现在分别明确引用 `gfx/interface/factions.dds`（120×40，三帧）和 `gfx/interface/factions_small.dds`（96×32，三帧）。已核对两个原生控件、各自的 frameSource、帧内容及包摘要；帧仍取自意识形态组。没有绘制图案，没有改 GUI 排版、筛选按钮或全局素材优先级。
- **本批验收。** 在原 build-render 目录覆盖构建正式 Release `dillen_game`，1936.1.1 整机检查退出码 0：92 个活动国、9 个成员旗控件、三个页签；CHI→NEP 通行提议经过取消草稿、发件、存读、重验、拒绝、旧单拦截及接受正确新单。CHI、GER、USA、SOV、ENG、FRA、JAP、ITA 八国顶栏查询／存读通过，仍有缺项；并非八国逐一目测徽记。白和此局有 1 个对手、0 个派遣 channel、0 个可发送提议，**未验成交**。正式日志 `Project-Dillen/build-render/player-faction-icons-world.log`；另已无参数打开主菜单供手动全流程测试。
- **后续不是已完成。** 参考树的 GUI 资源查找、派遣、关系与威胁、AI 答复、和平、贸易代码及对应测试用例，见 [OpenHOI3 接线提案](Project-Dillen/docs/round12-13/OPENHOI3_WIRING_PLAN.md)。第一项建议是共享的有向派遣时钟；不改 Kernel、不在 UI 发放预算或制造派遣凭据。本次没有运行参考引擎的测试。

### 2026-11-27：暂停与速度、外交详情和双边提议

- **客户端与布局。** 时间栏使用原生暂停背景和六帧指示图，暂停与 1～5 档可逆切换。外交标题保留 GUI 定义的右对齐、边距及字体，状态列表按字体度量自动换行、按实际行高滚动。正式窗口仍从主菜单进入；后台整机验收与用户的手动选国流程分开，不保留自动选国的窗口。
- **只读外交。** 国家与外交对象读取同一发布的世界状态；大国来自国家静态定义，大洲按已声明首都所在洲筛选；阵营徽记帧取自意识形态组定义的 `faction.icon`，国旗按 `faction_start/faction_offset` 和 `alignment_origo` 定位。已知历史倾向才绘制国旗，不把没有坐标的国家堆在原点。信息、关系、战争目标可以切换；协定不是双边好感度，历史没有目标记录时不造战果。
- **执行边界。** 单方授予／撤销通行不等于请求通行。缔盟、请求通行和不侵犯使用带稳定身份的提议；接受或拒绝绑定收件人和原单，接受时重验。外交点缺失不补足，不为通过测试把未评分的 AI 当成同意。宣战、带条款和约、贸易路线、阵营影响、远征军等不得按“按钮可画”计为已完成。
- **整机实测（1936.1.1）。** 同一 Release 程序读到 92 个活跃国家、6 个大洲筛选按钮、61 个有历史坐标的国旗、9 个阵营成员控件；三区页签点击保持国家主体。字体度量测试中正文共 448 像素、视口 104 像素，滚轮能到达最后一行。原生暂停／1～5 速图集裁切和八国顶栏存读一致性均通过；后者不代表八国所有机制状态都有数据。详细记录：`Project-Dillen/build-render/player-diplomacy-controls.log`。
- **同一程序的正反例。** 92 个活跃国家有 27 个可读到至少 1 点外交点，其余 65 个缺有效读数，不视作余额 0。美国发通行请求时资格成立但余额缺失，提交被拒且世界修订号未变。改用德国（29 点）和中共（1 点），实际经过原生对话框取消草稿、确认发件、待答复存读、提交前重验、拒绝、拒用旧单和接受正确新单，定向通行结果正确。见 `Project-Dillen/build-render/player-diplomacy-funded.log` 的 `PLAYER_DIPLOMACY_OFFERS`。这两个开局玩家均没有敌国，未验证和约结算。
- **评分待确认。** `Project-Dillen/docs/round12-13/DIPLOMACY_SCORE_PROPOSAL.md` 分别列明双边关系、定向威胁、战略友好与敌意的来源，以及请求通行、互不侵犯和缔盟的不同评分规则。已接通提议操作不等于普通 AI 已能为每种提议评分。
- **白和只读查询（实树）。** 正式 root 登记两项 v1 组件及 `terms/propose/respond`，不在开局创建派遣凭据。GUI 绑定原单六字段，收件行使用完整 offer ID，答复框分别重验接受／拒绝。1936.1.1 以 CHI 运行正式 `--world-check`：1 个交战对手，查询了 1 场战争的条款，世界修订号不变；权威通道 0、可发送提议 0、待答复白和 0。八国整机检查通过，未验证真实白和的接受或结算。详见 `Project-Dillen/build-render/player-white-peace-gui.log` 的 `PLAYER_WHITE_PEACE_GATE` 与 `PLAYER_WINDOW_CHECK`。

### 2026-11-27：极近景条纹、全球省名和原生外交列表

- 同一份 Release `dillen_game` 覆盖编译，使用 1936.1.1 美国玩家、CHI/GER/USA/SOV/ENG/FRA/JAP/ITA 八国整机检查；未另建测试程序。结果见 `Project-Dillen/build-render/player-map-diplomacy-world.log`，实际外交窗口截图为同目录 `player-diplomacy-window.png`。
- 原因与验收：相机经线换侧时，同一边界带两个端点原先可能投影到不同的世界副本，横跨地图写入异地省份覆盖。改为按段展开经度，不改边界平滑、线宽或中键操作。在真实边界 (804,48) 放大到最近，用 GPU 附件读取验证：近侧 9/9 命中该省对、对侧内陆 0/9 混入边界覆盖，底图和拾取均为省份索引 413。
- 省名继续读取世界查询，不按所有者／控制者过滤；包含命名海省，原字库缺字才使用声明的备用字体。共查询 14,187 个省份，仅 PROV12438 缺 CSV 名称，不造名字。实测美国玩家绘出了外国省名；离开最大倍率一格即进入 150 ms 淡出，淡入仍为 1,500 ms。视野外和相互碰撞的名称不同时绘制。
- 外交入口和决议通知复用原 `country_diplomacy`。原列表模板的横向负偏移此前被列表自身裁剪；现保留国家行左伸的图标，仍按列表上下边界裁剪、滚动。决议行负偏移也不再被内边距裁掉。三枚阵营筛选按钮用原 `diplomacy_sort_faction_start/offset` 放置。实际窗口中点击圆旗伸出列表的 12 像素区域成功选择 CSH，决议主体仍为 USA。日期开局有 92 个活跃国家；页面可选国、按名称排序、筛选本国／邻国／无阵营及指定阵营，查询中立度、同盟与交战状态。
- 在正式 GUI 通过两次按钮点击对 CHI 授予并撤销军事通行权，权威关系和可用操作随事务更新；恢复基线存档及八国回归通过。不等同于完整外交机制或全部面板已完成：洲别／主要国家、威胁与关系数值、战争目标页、阵营漂移、贸易等未接入口不报告为成功，也未在界面估算。

### 2026-11-27：正式游戏恢复建局，顶栏与通知八国验收

- **构建与基线**：沿用 `Project-Dillen/build-render`，增量编译 Release `dillen_game` 和全部游戏依赖，覆盖 `apps/game/Release/dillen_game.exe`，不新建测试程序或构建目录。保留工作区原有并行改动及 `perf-audit-20261123-summary.log`（当时无窗口审计的进程总时长 98.00 秒、峰值 Private 2,275,115,008 字节）；没有重跑专项性能基准，不拿本次窗口计时与其比较。专项提速待第14轮后恢复。
- **正式入口**：此前建局仍挂载已删除的 1936 演示目录，直接失败，而无表现层的启动测试不会发现。正式地图包现自带所需的地图模式和地区边界声明；沿用删除前的已核对数据，不复活演示场景，不改地图几何、相机或渲染算法。
- **权威读数**：原生军官 tooltip 的人数、需求、辖下陆军旅／舰／航空编队数读现有军官池、需求和单位回执，独立于顶栏比例。未完成编制初始化不显示伪零，训练日增量无权威来源时仍保留 CSV 占位和诊断。决议图标只统计当前国家已登记、可见、可执行的条目，切换上下文或读取失败不沿用旧标题；无可用决议不占图标位置。未新增本地化或用诊断充当通知。
- **开局补给**：和平消费品需求按开局动员资料和预备役筛选陆军单位，保留缺编制、缺威胁的不同原因。修复部分库存已成功、另一项仍缺时重试整笔失败：已完成的补给不再重复初始化，资金、燃料已成功的来源回执不被重写为“原有库存”。
- **窗口验收**：正式程序 `--world-check --date 1936.1.1 --player USA --check-tags CHI,GER,USA,SOV,ENG,FRA,JAP,ITA --keep-window`。本次预览 21,801 ms、27,052 实体；USA 有一项真实决议，跨帧按下／松开通知打开当前玩家的决议面板，不推进时间。八国逐项查询与权威字段一致、存读档一致；库存及成功回执重试不变。全世界计算出 35 个国家的补给初值（其中 3 个非零），92 国的间谍初值显式缺失。正式窗口检查通过、stderr 为空。证据：同一构建目录 `player-integration-build.log`、`player-integration-world.log`；程序 SHA256 `0E76B36E9FEC9EFD44BCFDCCDAB51CB15F8E5119846F6C76E71CDBAEA15B979C`。
- **仍未封存第一步**：八国查询正确不等于八国来源齐全。和平英国仍缺同期有效中立度／威胁；德、美、法的选定编制不完整，苏、意缺选定的 1936 编制。间谍部署终态、完整 IC 来源、部分日期变化量与其他原生告警仍不能用零值或界面估算替代。继续按顶栏直接依赖 → 列表交互 → 玩家可见性 → 正式操作闭环推进。本批未验收其他内部面板。

### 2026-11-21 追加：补给查询复用与前置加载优化（当前结果）

- 本批仅验证加载时间／内存，不跑全局测试、不开窗口、不推进后续玩法。先按源码位置计时，确认补给第504行146次重复查询产生2071302次省份字段读取；改为受写入代次保护的通用纯字段Scope缓存，保留逻辑预算、顺序及上下文恢复，优化后146次均复用第469行同形查询结果。无过滤Collection Count直接读取当前集合大小，不物化临时成员。
- SourceMap注册改为ID二分＋路径／版本索引、递增追加；单次Start共享有上限的文件／目录快照，实测复用4185次文件读取和25次目录清单；成功结构解析的11283份原生文档在Resolve前释放115.51MiB冗余平铺Token，保留AST、原文、来源和诊断。
- 本轮重新取得基线，不套用旧17.46秒补给或69秒全程：全程36.020→31.428／32.741秒；补给Lower9.170→7.152／7.749秒；Private峰值2.7977→2.6922／2.6913GiB，真正session_ready为2.0979／2.1215GiB。生产1.230→1.258／1.438秒，未声称各段都提速。
- 三次真实启动exit0；18个initializer及598个正式Commit非时间计数逐项一致。只证明同工作量性能对照，不等于全功能、逐值或存档验收。详细诊断另跑，不能混入正式耗时。
- 新增补给前／后及session_ready的owner快照；补给后世界capacity增加79.21MiB，主要为省份补给、地图损伤和政治值。Lower仍净增约946MiB，单份溯源Object仍约225MiB；Private其余增量归属未完全闭合，不宣称500MB目标或全部性能问题完成。
- 报告`Project-Dillen/docs/round12-13/EVALUATION_LOADING_MEMORY_20261121.md`；最新日志`Project-Dillen/build-render/eval-load-after-2.log`及同名`.tsv`，前后热点日志`eval-load-hotspots-complete.log`／`eval-load-optimized-hotspots.log`；独立9文件源码差异`eval-load-changes.patch`，最终构建10.957秒；debug§4.108。未提交Git，游戏内容／GUI／地图／逆向目录不动。

### 2026-11-21 追加：事务结构值共享与加载时间复测（上一批结果）

- 按用户最新要求仅优化内存和加载时间，不跑全局验证、不打开窗口、不推进其他工程。源码确认字段vector的COW、Object成员读取、表达式缓存以及命令／世界／变化记录仍重复复制结构树；本轮改为通用拥有型只读载荷句柄，写入时按值分离，完整变化及事实消费契约不变，不向Kernel加入补给／生产业务。
- 新增`session_ready`采样点，在Start返回后记录真正加载完成值。最终两遍为2.2053／2.3166GiB；不能再把初始化前约1.73GiB当完成内存。采样峰值从本轮新基线5.0680GiB降至2.7990／2.7954GiB，未达到500MB。
- 补给正式提交净增由约1.67GiB降到约49.85MiB，耗时6.523→0.423／0.412秒；Lower仍净增约0.923GiB，是明确余项。生产整段12.746→2.328／1.697秒，18个初始化累计90.683→34.377／33.214秒。旧34.58秒生产尖峰未稳定复现，不将其武断归因于COW。
- 三次启动均完成，18个初始化的主体／指令／命令数和598个正式Commit的命令／载荷／变化计数逐项一致。总墙钟237.772→103.811／69.425秒含解析前111.920→24.428／10.884秒波动，不能把全部差值算作本次收益。没有进行逐值、存档或GUI验证；旧14/14、88/94、八国重载不作为本轮结果。
- 历史来源构建消除累计assignments及initializer_list复制；单份495747个Object及原文追溯结构保留，紧凑来源协议尚未实施。Release目标构建213.622秒及登记头文件后的21.369秒增量构建通过；两次性能测量exit0、stderr为空。报告`Project-Dillen/docs/round12-13/TRANSACTION_PAYLOAD_MEMORY_20261121.md`，独立源码diff为`Project-Dillen/build-render/transaction-value-changes.patch`，原始复测日志前缀`transaction-value-after-1/2`；debug§4.107。未提交Git。

### 2026-11-21 追加：Catalog、世界与历史留存优化（上一批结果）

- 本批按用户指定的Compiler／InitialWorldBuilder／StandaloneSession三条路径排查，未推进后续游戏或GUI工程。实际只有一次初建世界；主因是重复历史布局／token、实体组件默认数组，以及编译期数据与历史写入的生命周期重叠，不将3.3GiB都归因于IR或重复建世界。
- 历史布局按Binding共享、成功解析的布局文件释放冗余平铺token；Authoring数据在建世界前释放；初始化历史保持原子提交，但不再制造之后立即丢弃的变化记录。Compiler依赖按新增项工作队列扫描；组件默认值按类型／Schema共享，世界拥有共享载荷并在写入时COW，不借用已释放Catalog、不删SourceMap或正式事件。
- 本轮新基线到最终：首个初始化前3.301→1.901GiB（下降42.40%）；全程采样私有峰值6.195→5.028GiB（下降18.85%）。Catalog已覆盖capacity 698218024→414720040字节，历史后世界392129240→310982480字节；两报告间可能共持同一载荷，不能相加当进程总量。真实实体／组件／关系／机制数不变。
- 最终Release构建通过；核心14/14，全94个probe为88/94（365.02秒），仍是六项旧夹具／生成物／DDS数量失败。八国CHI／GER／USA／SOV／ENG／FRA／JAP／ITA完整查询重载前后一致，119520849字节存档与优化前同SHA256，没有用旧测试数冒充本批结果。
- 不宣称加载提速：纯启动138.5474→162.6711秒，其中生产阶段出现12.768→34.577秒波动；最终二进制的八国重载运行该阶段回到12.612秒，134.80秒采样进入命令阶段。保留各次日志，不择优替换。剩余大头是世界来源记录、必要源码／IR和正式事务完整载荷，仍未达到500MB。
- 报告与精确日志入口：`Project-Dillen/docs/round12-13/RETAINED_STARTUP_MEMORY_20261121.md`；最终纯启动`build-render/retained-memory-shared.log/.tsv`，八国`retained-memory-reload.log`，构建时间`retained-memory-shared-*-time.log`。这是性能／CLI验收，不是新GUI窗口验收；未改游戏规则、地图、GUI、原生文本或逆向资料，未提交Git。排错见debug§4.106。

### 2026-11-21 追加：执行与初始化内存第一轮（上一批结果）

- 本轮按最新优先级处理补给求值／暂存／提交和初始化前留存；Compiler依赖扫描与按需绑定留第二轮，未开始后续GUI或游戏机制工程。
- Catalog／静态定义／表现资产独立持有，保持Catalog地址稳定；解析Workspace与Authoring构建数据分阶段释放，初始化前不再长期并存。NativeSources／Source Map／交互绑定保留。表达式临时值移动、仅缓存真正复用的DAG节点；事务共用单份有序命令序列，暂存不再制造完整变更记录，正式事件与回放记录不删除。
- 新采集的同配置细粒度profile：全程224.6505→141.4596秒；私有峰值8.636→6.207GiB，下降28.13%。首个初始化前5.042→3.297GiB；补给Flush 6.479→1.367秒，暂存记录275662→0，正式记录仍275662。补给363231命令／38164245指令不变。仍远未达到500MB，热点已转到正式完整历史记录；不把两次耗时差当稳定性能保证。
- 核心10/10，八国CHI／GER／USA／SOV／ENG／FRA／JAP／ITA查询与保存重载通过；119520849字节存档与优化前SHA256完全一致。完整项目107项首跑91/107，不是全绿；94项是过滤后的`*_probe`集合。本批诊断码遗漏登记已修复并增加误用生命周期检查，最终94项复验88/94（132.58秒），剩余6项与上一批相同；额外13项中的9个窗口配置／来源／旧断言失败仍保留，没有把分批结果写成一次全项目通过。
- 详细数据、阶段耗时与日志入口：`Project-Dillen/docs/round12-13/EXECUTION_MEMORY_PHASE1_20261121.md`；构建总耗时另在`build-render/execution-memory-*-build-time.log`。未修改业务初值、预算、GUI、地图或逆向成果，未恢复旧demo，未提交Git。

### 2026-11-21 追加：生产算术与四条性能路径（上一批结果）

- 先修生产阻塞：定点乘／除原来把“64位中间乘积超限、缩放后结果可表示”误判为溢出；现用通用双字整数中间值，保留尺度、舍入、真实溢出与除零拒绝，不改生产公式或资源初值。真实1936.1.1世界完整初始化现已通过，不再被旧startup_production错误阻断。
- Event公共Effect和提交前置条件共享；Scope每跳去重、边访问及追加前收费，32实体四跳在5000预算内返回32个稳定唯一结果；DispatchOnly且无订阅者时不再复制无人使用的事实载荷，保留完整事实契约；两处原生初始化合并无相互依赖的同字段更新，保持逐项定点量化。地图边界及静态覆盖分批生成上传，归属分组不再重建静态拓扑／覆盖；不改平滑、宽度、相机或GUI。
- Release构建通过，核心专项12/12、最终地图专项5/5，全体94项为88/94（本次120.37秒）。额外GL边界检查通过；1024²密集边界CPU压力测试处理12570624顶点／512批，私有峰值274.18MiB、1.6472秒，不含GPU显存。剩余6项与上一批相同：用户已删场景的4个旧引用、地图生成物不一致、DDS数量旧断言。未恢复删除目录或修改无关断言制造绿色。
- 算术修复后基线：118.9568秒、8.816GiB；四路径优化后真实启动90.8835秒、8.636GiB。峰值仅下降约2.04%，最大热点仍是补给来源单笔大事务，不能宣称全部性能问题清零或把合成图收益外推全世界。另一次启动＋八国检查＋重载共102.0717秒，峰值8.630GiB；不把含存档时间当纯加载时间。
- CHI／GER／USA／SOV／ENG／FRA／JAP／ITA八国完整组件、静态资料及关系查询重载前后逐项一致，两份119520849字节存档哈希一致；原生来源缺口仍明确报告。这是权威世界CLI验收，不是全部顶栏来源／GUI玩法已完成。Retained永久不消费、单事务重复改写巨型Object/List仍有成本，未静默改成差量协议或丢弃事实。
- 详细证据与复现：`Project-Dillen/docs/round12-13/PERFORMANCE_SCOPES_EVENTS_GEOMETRY_20261121.md`，排错见debug§4.104。不启动后续业务、不提交Git；下面各节是历史批次结果。

### 2026-11-21 历史批次：共享模板与事务存储细化

- 按用户六项性能审计实施：编译按算法／版本／类型／Schema复用；每Binding共享只读operators；公共算子只验证／解析一次，`apply_effect`保存模板和参数，不反复克隆整个程序；IR大型冷字段共享；Entity／Component／Relation／Mechanism表及索引改为有序持久树，仅复制写路径与修改记录。事实消费沿用前批显式契约，不静默丢事件。没有改游戏规则、预算、GUI／地图或逆向资料。
- Release构建通过；集中专项12/12，全体94项probe为88/94（64.59秒）。六项失败为3个仍引用已删除demo_0_5的旧测试、map_mode引用已删除hoi3_1936、地图生成物不一致及DDS数量旧断言；未恢复用户删除内容或改断言制造绿色。本批引入的模板静态身份解析和旧展开结构断言问题已修正并复验。
- 同一真实1936世界的无Presentation启动采样两次：269.96／201.37秒，私有峰值8.820／8.819GiB；政治阶段146国39.533／38.869秒、峰值5.888／5.880GiB。前批GUI入口为563.74秒／9.927GiB；入口不同且耗时仍波动，不宣称受控A/B提速倍数。
- 两次17个完成阶段的主体／指令／命令数完全一致；与前批比主体／命令数一致，模板调用帧改变内部指令计数但未提高预算。真实入口8个算法键没有重复Definition，因此不能把全部收益归因于算法缓存；27个Definition共享编译的独立回归验证Build=3、Resolve=9、复用18。
- **完整世界仍未启动成功**：原Entity5530043004629424094的startup_production算术拒绝仍在；现诊断保留initialize_startup_production→initialize_supplies→calculate_supplies调用链，704181指令／0命令。没有新可玩窗口，八国Query／真实存档重载未执行，不推进后续界面与玩法。性能热点和剩余复制边界继续明确保留，不把本批写成全部性能问题清零。
- 报告及复现命令：`Project-Dillen/docs/round12-13/SHARED_TEMPLATE_PERFORMANCE_20261121.md`；排错见debug§4.103。测试／采样进程及并行代理均结束，未提交Git。下节为前批历史结果。

### 2026-11-21 追加：性能优先修复与复测

- 本批只处理通用组件复制、表达式／命令载荷副本和未消费事实积压，暂停后续业务；没有改游戏规则、资源初值、预算、GUI／地图或逆向资料。组件值按记录写时复制，旧快照不变；默认事实保留契约仍在，正式客户端显式释放外部留存副本，算法待分发与原生Event收件箱不丢弃。
- 最终Release构建通过，选定91项回归全部通过（193.18秒）。此前全体94个probe有3项失败：地图生成物不一致、DDS数量断言3006与实际4139不符、map_mode加载到既有启动生产算术拒绝；三项未被删除或算作通过，不能称全仓绿色。
- 同一1936.1.1世界、显式玩家USA、预设八国验收入口：最终到相同算术拒绝点563.74秒，旧基线586.81秒；私有内存采样峰值13.972→9.927GiB（约减少29%），政治阶段12.498→6.961GiB（约减少44%）。146国政治初始化完成，17项已完成程序的主体数／最大指令／最大命令计数与旧基线一致。
- **性能尚未全部收尾**：第一版曾测得136.69秒，但最终未稳定复现；资源／补给／IC及未改的解析阶段均有明显耗时波动，不能择取最快值宣称四倍提速。额外“省略事件载荷构造”候选因未证实收益撤回，最终仍正常构造／消费事实；剩余耗时需继续分段归因。
- **完整启动仍未通过**：`country.startup_production::initialize`仍在762169指令报算术拒绝，0命令；八国逐项Query、政治重试及真实世界保存重载尚未执行。本批没有新可玩窗口；测试进程已结束，不推进列表／可见性／内部面板等后续阶段，也未提交Git或清理历史资料。
- 最终证据：`Project-Dillen/build-render/performance-20261121-restored-build.log`、`performance-20261121-restored-regressions.log`、`performance-20261121-world-restored.log/.err/.tsv`。详细实现、全部测量和剩余热点见 `Project-Dillen/docs/round12-13/PERFORMANCE_INITIALIZATION_20261121.md`，debug§4.102；下面保留旧批结果，不用旧21/21替代本批。

### 2026-11-20 追加：政治初始化内存异常收敛

- 根因修正：逐省追加并重写整份leadership收据，导致事务保留Θ(N²)中间载荷；现改为收集、投影、整数求和三个固定步骤。保留来源、稳定顺序、截断公式和缺失检查，不改Kernel／Runtime、原生GUI或地图。
- 窗口化真实世界验收`political-memory-world3`：1936.1.1，显式玩家USA、预设CHI／GER／USA／SOV／ENG／FRA／JAP／ITA八国检查。**146国政治初始化全部成功**，102.521秒，单国最大1,699,785指令、157条命令；政治阶段私有内存采样11.4～12.5GiB，对照旧world8政治阶段约44.2GiB异常。全流程采样峰值约14.0GiB出现在上游补给阶段，不能把它算作政治阶段峰值。
- 预算与内存分开：保留1m复验仍在原生Suez条件拒绝；没有删条件。内容入口改为有界8m，随后实测所有国家最大不足1.7m。内存修复是消除累计整值写，不是扩大预算；外部24GiB安全防护未触发。
- Release构建、集中21/21（7.13秒）通过；**完整启动仍未通过**：后续`country.startup_production::initialize`在762,169指令报算术拒绝，commands=0，整次世界装载拒绝。八国逐项Query、政治重试和保存重载新增检查因此未执行，不标通过；不把146国初始化成功当作顶栏全部数值已正确。
- 验收586.81秒退出1，测试窗已退出，无新可玩窗口；旧菜单窗PID30432本轮构建前已关闭。当前下一阻塞为启动资源生产算术错误，不再是政治阶段内存增长。合并轮和顶栏第一步均不封存、不推进后续阶段。
- 测试证据：`Project-Dillen/build-render/political-memory-world3.log/.err/.tsv`、`political-memory-final-tests.log`；详细报告`Project-Dillen/docs/round12-13/POLITICAL_INITIALIZATION_MEMORY.md`，debug§4.101。未提交Git，未重试先前被策略阻止的目录清理。

### 2026-11-20 追加：选国标题只显示原生名称

- 用户指出“美国 (USA)”不符合原GUI。定位为`apps/game/player_start.hpp`自行拼接括号tag，并非原生CSV名称；已改为仅发布本地化名称，tag仍仅供身份、国旗和选择使用。
- 保留`lobby.gui`的`selected_nation_label`、Arial16、居中和原位置／尺寸，不改GUI/GFX/CSV，不增加标题文本。菜单窗口检查逐一验证ENG、GER、FRA、USA、JAP、SOV、ITA、CHI、CHC九国；这是标题／显示检查，不是九国权威世界验收。
- `native-country-title-build.log`构建通过；`native-country-title-tests.log`5/5、19.14秒。`native-country-title-window.log`九国名称及菜单断言通过、stderr为空；实际点击单人游戏后已查看`native-country-title-selected.png`，右上标题仅“美国”。保留PID30432的菜单专用测试窗，不初始化世界、不替代下述未通过的八国世界测试。程序SHA256为`8E17830B16309BB2905288EEE3F5DCC0F5462C4C6883664299AC426138575471`。

### 2026-11-20 本批：八国验收、原生 tooltip 与 Kernel 边界

- 验收改为同一个权威世界内检查 CHI、GER、USA、SOV、ENG、FRA、JAP、ITA，逐国对照库存、IC、不满、凝聚力、军官及旗帜，不以 CHI 样本代表全部国家。区分 Query 完整性通过与业务来源完整；保存重载也逐国比对。
- 读数 tooltip 改为现有 CSV 原文和显式参数绑定，不再夹带手写 Query 说明。移除把来源缺口／待选择／泛完工数冒充原生玩法告警的六类图标；真实可用 Decision 经 potential/allow 和冻结资格查询后使用原帧13、CSV说明及原决议入口。缺口仍进诊断，不造玩法通知。
- IC／开局补给新增实际来源收集和有证据的六槽 Q15 分配／产量计算；政治新增控制省份领导力贡献、四槽投入和毛增长计算。完整来源不足时只发布部分来源回执，不把部分测算写成完整库存。用户已答复间谍初池与开局四槽分配以逆向为准，继续核对完整初始化路径，不采纳构造临时零值或统一分配比例。
- Kernel 盘点98文件，对依赖、符号／常量定位及重点实现进行审查，没有发现应迁出的已证实游戏规则；两处 Runtime friend 反向耦合另列，不谎称架构绝对无问题或逐行穷尽验证。修复架构守卫的路径／递归／尖括号漏检；未改 Kernel 实现。
- 清理盘点确认十个旧构建目录约41.22 GiB，清理命令被环境策略阻止，尚未删除；原生历史、逆向资料、用户存档及当前 build-render 保留。名单见 `Project-Dillen/docs/round12-13/BUILD_ARTIFACT_CLEANUP.md`。
- 此批当时的回归`topbar-eight-country-release-tests.log`为21/21、6.78秒，world8政治阶段内存增长至约44.2GiB后主动停止，日志保留于debug§4.99。该内存阻塞现已按本节前方的追加报告修正并完成146国阶段复验；完整世界仍被后续资源生产算术拒绝阻断，八国Query尚未通过。标题九国和旧回归均不替代真实世界结果，第一步仍未补齐。

### 2026-11-20 上一批顶栏记录（tooltip／通知方案已由本批纠正）

- **范围**：按用户顺序只做顶栏／通知及直接依赖；随后按用户截图追加修复选国书签错位，不提前推进完整列表交互、统一可见性、内部面板或战争／贸易／运输。没有改地图、相机、中键规则、原生GUI几何、Kernel或逆向目录；没有提交Git。
- **显示接线**：14项读数统一取类型化Query；库存明确为0与缺失分开，缺失显示“—”。原`leadership_number`按已核实语义显示军官比例，不显示科研领导力。国家名使用现有CSV。动态tooltip包含Query身份、当前值和缺口，不再显示内部`[empty]`或`[未接线]`。
- **通知接线**：复用`alerts.gui/.gfx`及原位置／图集，接资源、IC、军官、政治池缺口和真实待选／完工队列六类通知；点击打开现有控制台诊断，不新增业务窗口，不伪造“已经具备全部原版通知”。修正原alertbanner缺失TGA引用为已存在DDS。没有暂停事件时间的新增规则。
- **直接机制**：新局先刷新既有地方工业来源，再初始化当前IC、外交池及money／fuel；每日IC复用同一声明算子。外交缺省初值为`floor(基础IC/5)`，历史已有值优先。money按调用点汇编使用基础IC及修正，保留可用IC外层门禁，不误用消费品份额。
- **燃料采用用户新规则**：历史fuel（含显式零）优先；缺失时取无fuel库存门禁的首次炼油能力×30，仍受原油、可用IC、科技和修正约束。只计算初值、不扣原油、不执行日结算，不用旧部队赠予；后续日炼油门禁不变。初始化结果、输入和缺口入权威组件并随存档保存，读档不重算。
- **准确性边界**：已知的可用IC是当前Dillen执行模型的实际结果，不是完整参考经济；`capacity_known`与`capacity_complete`分开，完整性缺口始终提示。基础IC仅在真实受控省份工业来源齐备时发布，不能用默认零解锁。缺失间谍池不以构造函数临时零值代替。
- **已执行测试**：Release全构建及最终增量构建通过，集中`topbar-authority-final-regression-4.log` **19/19、7.07秒**，含通知按下后跨帧重建再释放、前项消失时身份稳定。此前广回归`topbar-authority-full-regression.log`为**94/98**，其中本批初始化预算失败已修复，随后`map_mode_probe`独立重跑通过（469.11秒）。另外三项为旧Event宿主的Decision源层摘要不匹配、地图生成表与当前语料不一致、DDS固定数量断言3006与当前4139不符；未改这些本批范围外文件，也不声称全仓绿色。
- **窗口中间证据**：`topbar-authority-world-7.log`以417754ms建立27052实体、预览revision398，1936.1.1 CHI顶栏为能源2250／金属1020／稀有180／原油0／补给缺失／fuel0／money63.0／人力0／不满0／凝聚力50／IC21/21／外交4／间谍缺失／军官60%。27国外交初始化、92国间谍明确缺失、重复初始化不重置库存及保存重载字节一致通过。随后实际悬停发现宿主漏读`tooltipSource`，已补修并加实窗断言；该中间截图不冒充最终tooltip成功。
- **最终世界验收**：money／fuel使用整数毫量先乘30再最终量化，避免提前丢精度；测试按引擎定点契约比较，不使用宿主double裸乘。`topbar-authority-world-11.log`全项通过，stderr为空：27国外交、92国间谍明确缺失、37国money初值（5国非零）、141国fuel初值（14国非零）、不扣原油、重复初始化幂等及保存重载一致。原生动态tooltip和通知跨帧点击均通过；又以系统鼠标点击实窗，已查看`topbar-authority-final-notice-console.png`，确认打开诊断控制台而非误开外交面板。随后关闭此窗口构建书签修复版，旧PID24060不是继续保留窗口。

**截图追加修复：原生选国书签错位**。确实装载了`lobby.gui`／`temp_frontend.gui`，但宿主未实现原列表的统一边距和首项spacing，并用列表235宽裁掉行模板的右边缘。只修复装配，不改GUI、GFX、字体或资源。已有静态导出`00a8c0e0`取borderSize.x作为统一边距，`00a8e390`普通列表从(border,border)开始并在首项前计spacing；本例首项背景恢复到(5,55)，文字沿用原模板偏移。另保留动态行控件的稳定身份，避免跨帧点击悬空。`bookmark-layout-build.log`构建通过，`bookmark-layout-tests.log`集中**7/7、5.75秒**；实窗`bookmark-layout-window.log`全部菜单断言通过，stderr空。已查看`bookmark-layout-final.png`和`bookmark-layout-selection.png`：六行背景、标题与日期完整，首行不压页签，系统鼠标点第二行右侧正确选中1936书签。保留PID30632为新版菜单专用验收窗口（不构建世界）；世界直接机制的实测仍以上述world-11为准，不混淆两个版本的验证范围。

**本批仍未闭合、继续留在第一步的直接缺口**：
1. supplies：开局消费品需求、对应工业分配快照、有效补给修正与效率的生产者；分配公式已核实，不是需要再猜份额。
2. spies及完整政治日增长：权威领导力／槽份额／效率、间谍派遣和初始剩余池生产者。日更新入口与严格输入门禁已接，但尚不能据此宣称真实日增长完成。
3. 完整IC全国来源、资源预留／租借到账，以及正产量所需来源不完整的国家。已接来源真实计算，其余继续具名诊断；不以首个国家的顶栏成功覆盖全世界。

证据与契约：`Project-Dillen/docs/round12-13/STARTUP_PRODUCTION_EVIDENCE.md`、`TOPBAR_CAPACITY_CONTRACT.md`、`TOPBAR_POLITICAL_POOLS_CONTRACT.md`、`RESOURCE_GAPS.md`。逆向只读且为静态证据；未进行新的参考进程运行验证。完整合并轮及上述直接依赖均未标记全部完成。

### 2026-11-20 地形回退、边界／高光共源与近景zoom纠偏

- **地形图已接通**：复用原生省份栅格、terrain与positions规则派生14187省的地形基值，显式历史地形按既有日期初始化覆盖。`province.terrain`权威Query决定原`GFX_terrainimg_*`，有专图仍优先专图；11类地形纹理核对通过，不补平原默认。256×152原槽位、原图、GUI/GFX及源文本编码不变。导入工具self-test／emit／check通过，细节见`Project-Dillen/docs/round12-13/NATIVE_TERRAIN_AUTHORITY.md`。
- **笔刷与几何分别修正**：按原`TerrainShader_Border`的8位lookup和格内有效区采样原`borders.tga`，撤掉透明区残留底色，三级恢复单笔画；不加粗国界。用户随后指出过度平滑，查明土地简化后又做25%长边Chaikin，已移除；仅保留0.75源像素有界简化，三级和填色仍共用BoundaryTopology，岸线／河流不改。
- **高光不是另找一张黄色图片**：旧shader确实硬写黄色混色且比较raw省份ID。原生FX以lookup等RGB增亮，现已改为淡白增亮。覆盖缓冲保存双侧ID＋覆盖率，填色／高光／陆地拾取消费同一结果；AA按屏幕像素处理，消除旧大块台阶与长边切角。参考进程PID14632的SHA重新核验；正常点击南雄前后实测增亮约10／11字节，静态和当前画面证据分开记录，不冒称已注入跟踪所有分支。
- **只收紧近景zoom**：宿主nearDistance从0.02调整为0.07，使相同尺寸最近景线性放大变为原来的2/7；它是Dillen呈现参数，不冒称原版常数。保留字号24、原字库／淡入淡出、45°FOV、滚轮步长、中键拖动旋转和右键负例。
- **本批集中验收**：Release全构建通过；`round12-13-highlight-tests.log` **25/25、15.93秒**。新增于既有`map_renderer_smoke`的`--boundary-check`最终通过：三种局部栅格（长直角、三方节点、阶梯）、两个缩放下，GPU填色／拾取／高光一致、等RGB增亮及窄AA成立；CPU回归确认有界误差和三级共享几何。首版GPU阶梯夹具跨整幅地图，触发周期回绕，失败日志保留；改为局部阶梯后原断言不变、最终通过，不据此宣称跨半幅地图长段已验证。
- **最终真实窗口**：`round12-13-highlight-geometry-world.log/.err` 全部专项PASS且stderr为空；398061ms装载27052实体、预览revision394，专图→地形→专图、邻接tooltip、原旗、原建筑尺寸、中键／右键／滚轮、字体淡入淡出、只读及保存重载一致均通过。新版PID18612可见且响应，SHA256=`A3E222D3F9FE81817EF1484D446CB93B6A820F5EF198BD3E6F369DD7E17D69A5`。已通过系统中键和滚轮到梅州／大埔同区域，查看`round12-13-highlight-near-before.png`、`-near-selected.png`及`-blue-selected.png`，最后保留安远选中供复核。
- **加载仅调查、未优化代码**：没有证据支持同日期预览／选国／Play重复建世界。前一次外部阶段计时381945ms中，科技历史、科技刷新和生命周期约占83%；全量快照复制、增长对象逐项复制、重复定义扫描是源码确认的候选成本。方案见`Project-Dillen/docs/round12-13/STARTUP_COST_REVIEW.md`，不把两次时长差写成优化收益。
- 完整玩家端仍在实施；本批不等于原版所有局部形状码、远景高光、全部地图图层或合并轮全功能完成。未改Kernel、加载性能实现、原图片或逆向目录，未提交Git。排错见debug§4.96。

### 2026-11-20 新省份专图与省名字号

> 此节是前一批结果；最新地形回退、边界／高光和zoom验收见上方最新节。旧PID及“地形回退未接”不再代表当前状态。

- 用户替换`prov_pictures`并授权接线，覆盖早前“暂不接图片”的阶段安排。1160张DDS全部通过实际解码；1148个文件名ID在当前地图定义中，另12个图像ID暂未登记，见资源缺口报告。PDN编辑源不装载，原DDS不改写。
- 图片选择复用`province.source_id`权威Query及内容声明目录，不用实体内部ID猜图。保留原`terrain`位置、256×152槽位及覆盖层次，以显式`picture_fit=cover`对256×180照片上下各裁14像素，保持照片比例。换到无专图省份时清除旧图并隐藏，尚不猜实际地形回退。
- 省名字号从16提高到24逻辑像素（+50%）；继续使用原`tahoma_60/Arial45chi`细灰字体、完全展开后1500ms淡入／退出淡出和统一UI缩放。相机、中键／右键操作、边界几何及原GUI坐标未改。
- Release集中构建通过；`round12-13-province-pictures-tests.log` **19/19、39.49秒**，包含1160张实际解码、原图槽位／比例／层级／隐藏、24像素声明及既有GUI和相机回归。
- `round12-13-province-pictures-world.log/.err`真实1936 CHI世界全部PASS、stderr为空：954832ms装载27052实体，预览revision394；新专图5623（宁波）按Query绑定、无图省份清空／隐藏、返回有图省份恢复、原槽位／建筑尺寸、邻接tooltip、玩家旗、相机操作、字体淡入淡出、只读及保存重载一致均通过。本次建局约15.9分钟，慢于上一批，未据此推定原因或扩大到初始化性能重构；早先等待脚本超时未停止应用、不计作应用失败或通过，最终以完整PASS为准。
- 已查看实窗`round12-13-province-pictures-ready.png`及`round12-13-province-pictures-labels.png`：宁波照片位于原栏内、旗帜／邻接覆盖层正常；普通鼠标滚轮展开后显示放大的细灰省名“津德尔”。新版PID13064可见且响应，保留供复核，SHA256=`6F5B00FCEA6F1D0EB7471F44420903A74020621D4C0165DCF6C8133D886E778C`。原`map_land_coverage_raster`缺层仍保留，未将此批界面成功写成合并轮全部完成，未提交Git。

### 2026-11-20 原生界面纠偏（当前工作）

- 用户明确要求直接使用已迁入的 `.gui/.gfx`，不重新设计前端。本批撤掉自绘启动／状态／检查／确认／控制台及Decision外壳，保留正式宿主与已有世界会话，改挂 `temp_frontend.gui`、`menubar.gui`、`core.gui`、`eu3dialog.gui` 和 `country_diplomacy.gui` 的原生窗口；只补绑定，不改原布局几何。
- 纠偏前集中结果：`round12-13-regression-final.log` **87/87通过，460.40秒**；随后按钮文字宿主修正已重新构建并通过菜单测试。`round12-13-world-final.log` 以610292ms建立27052实体、revision395，Decision读取4项、诊断0，省份读取保留8项真实缺口；只读呈现不改权威状态及保存重载逐字节一致通过。这是纠偏前版本的结果，不代表本次原生菜单已验收，也不代表完整合并轮通过。
- 不把原生窗口出现等同于全部交互完成。完整开局选国／书签、业务面板、地图动态图层和前移执行依赖仍留在本轮；未重做布局不等于这些缺口自动消失，整轮不封存。
- 原生菜单纠偏批最终集中回归为 **17/17、5.90秒**（`round12-13-native-final2-tests.log`）。首个世界窗口因缺挂 `GFX_checkbox_square` 失败；补入原 `country_espionage.gfx` 后，`round12-13-native-final2-world.log` 以828406ms建立27052实体、revision395，原生菜单／Decision／省份只读展示与保存重载检查通过。该检查当时未验证实际拖动幅度及建筑换图后的尺寸，不能据此否定随后用户报告的视觉／输入故障。原始菜单／外交GUI与GFX未重排；主菜单与控制台截图已经查看。

### 2026-11-20 地球仪输入与省份建筑图标修复

- 地球仪拖动的宿主将像素差再次除以1600／900，而既有相机控制器按像素计量，导致转动幅度近乎不可见。改为传实际逻辑像素差，保留现有球体／平面相机规则、边界和地形渲染。
- 省份面板确实挂载 `province_interface.gui/.gfx`，但宿主先按 `supply_depot.dds` 的64×64占位图解析模板，之后才替换建筑图，错误放大了原生36×24建筑图。现逐行先绑定Sprite，再按原 `building_member` 解析尺寸。等级条仍遵循原GFX的三帧、16×16帧尺寸与原GUI的8像素间距，不重画原布局。
- 通用 `spriteSizing=selected` 由省份建筑绑定显式启用；默认保持原声明槽位，已正常的CHI／JAP／CHC Event布局及断言不修改。使用独立 `province_bindings.dasset`，避免虚拟路径覆盖正式前端的 `bindings.dasset`。
- 用户确认**暂不接入省份图片区**。已撤回刚新增的专图登记和绑定，原资源不动。目录30张实际DDS与1154个Mac元数据文件的核对结果见 `Project-Dillen/docs/round12-13/RESOURCE_GAPS.md` §7；不以默认平原图冒充实际地形。
- Release完整构建通过；本批集中回归 **18/18、12.16秒**（`round12-13-map-province-final-tests.log`），含实际DDS尺寸、裁帧、默认槽位保护、相机、GUI输入和渲染。首轮16/18失败记录保留，修复过程见debug §4.92。真实世界 `--world-check --keep-window` 验收通过：372008ms建局、27052实体、revision395；Event输入路由、1280×720坐标换算、十种建筑尺寸、Decision／省份只读查询与保存重载均通过，错误日志为空。结果见 `round12-13-map-province-final-world.log/.err`；既有 `map_land_coverage_raster` 未声明诊断仍保留，不等同全部地图图层完成。
- 新窗口 **PID60864** 可见且响应正常，无新辅助终端。向该窗口发送实际鼠标右键按住／移动／释放后，球体从非洲转至东亚；已查看 `round12-13-map-province-fixed-before.png` 与 `round12-13-map-province-fixed-after-drag.png`。这些截图证明转动及建筑尺寸修复，不代表省份图片区或完整界面已实现。测试程序SHA256：`3287AA47330C7EE7166456974AE273086A8E8D470DE4113323AFA170DC8ACA59`。

### 2026-11-20 邻接提示、原生省名、顶部国旗与等比例UI

- 本批针对四项界面反馈，不扩大机制、不动中键／右键规则、岸线或国界。邻接类型图标读取原GFX与校验过的缓存分类、Query海陆值；提示读取CSV并使用原ToolTip模板。顶部国旗经权威玩家tag绑定原旗框／蒙版，不随选中省份改变。
- 省名逆向确认使用`tahoma_60 → Arial45chi`普通宋体、深灰色，撤掉临时Arial16黑字及16／12两档跳字号。读取现有Flat状态后淡入／退出淡出，1500ms为显式可编辑Dillen参数，不冒称已测得原版秒数。字体采用单独线性采样，其余GUI帧纹理不变。
- 拉伸窗口使用单一比例，不再横纵分别缩放；原GUI锚点使用扩展逻辑视口，鼠标命中、输入法、tooltip、地图文字同步。已加入1280×900与1600×720真实窗口检查，地图自身输入保留。
- 最终集中Release构建及`round12-13-labels-flags-ui-final4-tests.log` **19/19、10.30秒**通过。`round12-13-labels-flags-ui-final4-world.log/.err`真实1936 CHI窗口全部PASS，364132ms装载27052实体，预览revision394；玩家确认、顶部国旗、展开省名淡入／退出淡出、邻接图标／悬停提示、原中键／右键约定及只读保存重载一致通过，stderr为空。
- 已查看实际`round12-13-labels-flags-ui-tall.png`（1280×900）、`wide.png`（1600×720）、`tooltip.png`与`flat.png`：宽高拉伸保持同一控件比例，顶部CHI旗正常，邻接提示显示本省行名及CSV描述，近景显示细灰省名。最终窗口PID64460保留为1600×900、可见且响应，SHA256=`FE8F1B55FA75885DD6F3D25C4980A95D83451FE4704CC92B9C452C1382F3544C`；只使用目标／焦点校验后的鼠标操作。中间加载窗口已关闭，不把未跑完的批次算通过。
- 资源缺口：`ALG/MAD/MOR/TUN/LBY/FLL/RCM`仍缺旗图，未造替代旗。顶部GUI/GFX有效路径已经核对，未为修黑块而改动正确路径。省份照片仍暂不接入；证据和边界见`Project-Dillen/docs/round12-13/NATIVE_LABELS_ADJACENCY_TOPBAR.md`。合并轮仍未整体完成，未提交Git。

### 2026-11-20 原生省份栏、选国与中键纠正

- 上节右键拖动是旧版本错误接线的历史证据，**不是当前操作约定**。按用户要求恢复中键旋转／拖动；保留像素差、缩放和既有球面相机算法，不修改地图渲染／边界。右键拖动不旋转新增明确验收。
- 已观察正在运行的HOI3 PID17912：程序SHA与保留逆向一致，读取命令行和MOD声明、线程状态并正常点击地图查看杭州省份栏；没有退出用户游戏或注入／暂停线程。REA当前原生运行工具不支持Windows，不能将Win32截图及静态导出说成已跟踪实时函数调用。证据见 `Project-Dillen/docs/round12-13/NATIVE_PROVINCE_AND_START_REFERENCE.md`。
- 省份栏恢复原 `adj` 邻接名称与点击／滚轮、`claims` 核心国旗、所有者及不同控制者旗帜，使用原蒙版、框和FX状态；不再将这些槽位替换成关系文字。建筑等级按实际参考分支：已建绘绿色，未建隐藏标记露出原底板黑槽；左右列序按实际DDS和实窗核对，保留原36×24图标。邻接来自两条声明式权威关系Query去重合并，故障不显示残缺集合；没有新增第二套地图几何或Kernel业务。
- 单人入口接原 `lobby.gui`、`temp_frontend.gfx` 与原生书签；推荐旗帜、日期／背景帧、CSV标题／说明及地图所有者选择进入同一个预览世界，确认才登记玩家。预览不推进时间、选择不改世界，Play不重建会话。CGM、多人、独立场景、存档浏览、胜利条件、难度／领域自动管理设置、元首完整展示和超长说明滚动仍未完成，不冒称全部前端玩法接通。
- 图片调查纠正：30张 `prov_pictures/provimg_<ID>.dds` 仅是专图；没有专图时使用 `province_interface.gfx` 的 `GFX_terrainimg_*`，实际是 `presentation/gfx/interface/prov_terrain_*.dds`。杭州5639使用丘陵图且与运行版哈希相同；西峰9202无专图，具体地形尚未核实。权威地形查询未接，故本次仍不接图片区，也不把1154个AppleDouble文件当成1154张缺图。
- 相关省份GFX47处、选国GFX80处纹理引用均能解析。旧 `core.gfx` 的 `event_bg.tga` 缺失但不在本次路径；没有改原GUI/GFX几何、DDS、原文编码或逆向目录。
- **本批最终验收：** Release完整构建通过，集中 **18/18、11.57秒**，日志 `round12-13-native-panels-final3-build.log`、`round12-13-native-panels-final3-tests.log`。最终 `round12-13-native-panels-final3-world.log/.err` 在385103ms完成1936.1.1预览（27052实体、revision394），确认CHI玩家后沿用同一世界；地图所有者选国、旗帜选择、零时间／零状态变化、唯一玩家、80×20像素中键／右键负例、1280×720输入、十种建筑尺寸、邻省选择、只读与逐字节保存重载全部通过，stderr为空。Decision4项／诊断0，省份9项真实数据／接线缺口仍保留；旧 `map_land_coverage_raster` 缺层诊断未改变。
- **实窗：** 最终PID14160可见且响应，保留供用户操作；程序SHA256为 `3363A3F70D495B7375357D3C0AFD415BF8E511FA11EB6FAC32B116A0ABD3B3E3`。已查看 `round12-13-native-lobby-final3.png` 和 `round12-13-native-province-final3.png`：居中标题、书签背景与说明、蒙版旗帜、邻接名、原建筑列序和黑色空槽正常。选国截图处于加载状态，不拿黑背景／灰禁用旗帜代表就绪画面；地图与选国真实路由另由世界专项验证。OS鼠标脚本因无法取得前台焦点而在发送前停止，未把失败尝试计为手动拖动成功；中键精确位移证据来自真实宿主Event路由专项。中间测试窗均已关闭，未关闭HOI3、未提交Git。整轮仍未完成，详细排错见debug§4.93。

- 正式方案、内部顺序、前移依赖、剩余阻塞和验收矩阵见`Project-Dillen/docs/round12-13/README.md`；主备忘录§4.5.15记录最新权威边界。
- 用户确认前移必要的权威状态与执行命令，不把业务写进GUI／Kernel；经济／科研／外交／军事自主策略和AI事件选项仍留第十四轮。原R14编号用于追溯，不能再把玩家必要机制统称“以后第十四轮处理”并用禁用按钮验收。
- 部队使用可选择、下令和反馈的2D军牌，不要求3D部队骨骼动画；成熟地图材质、岸线／边界、场景对象、文字、命令反馈、迷雾和天气仍属本轮。
- 新天气源尚未加入，获准使用现有原生天气资源，不恢复旧错误渲染通路。Event新增内容声明的通用模板，完整专属模板优先；USA等已有分组但资源未齐，不凭tag硬编码回退。
- 教育／大学／议会等未定义草案及空字体类型另列内容待定义，不借完整界面发明新机制。已定玩法中的正式窗口必须有真实执行，不以静态显示或占位数据冒充接线。
- 工程顺序：功能／依赖矩阵→正式会话入口→通用GUI／文本绑定→面板与地图动态层并行→统一集成和集中验收。这是同一轮内部工作包，不是将整轮拆成多次基线封存。
- B01规则已确认：energy／metal／rare_materials／crude_oil按开局该tag控制省份的对应产出求和×30，补历史未给出的国家库存；所有权不代替控制权。supplies／fuel／money按已定义国家开局产量×30，无法计算仍保留具体缺口，不擅自补零或用库存／运输回执冒充产量。只在开局计算一次，读档不重算；manpower／dissent既定默认0不变。B01现转为实现和输入就绪检查，不再是等待初值规则。B02～06仍为执行依赖、绑定／输入、动态文本语义、天气／迷雾／图层和性能；规则确认不等于初始化已经实现。
- **已实现增量：** 新正式入口`apps/game/dillen_game`复用原生顶栏、Event、Decision条目、省份布局、CSV与成熟球面材质／边界；先显示窗口，再异步构建世界／推进事务。暂停、变速、存读档、覆盖确认与`~`控制台接入同一权威会话。通用焦点／编辑／IME与Typed Query→GUI桥复用现有解析和查询，不加入Kernel业务。
- **规则落实：** 玩家待选事件不自动暂停，选项提交不改变播放状态；专属Event模板优先、通用模板显式声明。四种可求和资源一次性初始化并留来源，后续控制权变化／读档不重复发放；supplies／fuel／money缺完整开局产量仍列缺口，详见`Project-Dillen/docs/round12-13/RESOURCE_GAPS.md`。
- **地图增量：** 共享`NativeMapView`从成熟资产链装配，不重写三级边界几何；省份文字复用同一投影、CSV与可编辑距离／字体／避让声明。国家／地区文字、原生文字位置／旋转、2D军牌、场景对象、迷雾／天气及任务反馈尚未完成，不能把只读投影API当作这些图层已完成。
- **内容修正：** 核实384×64六帧DDS后更正`counterarmysize`引用；按用户选择，`mountain_gun_brigade`三层显式复用`alpine_artillery_brigade`，保留原Sprite身份，不在代码猜替代纹理。地图文字参数获准可编辑，尚未接消费者的国家／地区／文化／民族定义不填假引用。
- **集中验收过程：** 首轮78/86；修正包摘要、依赖声明及过时GUI／字体精确计数后第二轮85/86，`map_mode_probe`因初始化内存异常主动终止，不计通过。资源追溯由逐省增长列表写入改为既有`collect/sum`聚合、固定次数写入；保留完整历史来源和缺口，未提高预算或更改Kernel。修复后真实建局372979ms、27052实体／revision395；随后缺顶栏精灵导致绘制失败，已定位为未挂载`outliner.gfx`，该次窗口仍不计通过。最终集中结果待下方追加；不借旧第十一轮85/85冒充本轮成功。
- **仍需完成：** 正式生产／科研／政治／外交／情报／军事任务／统计操作与所需权威生产者、完整图层及全交互流程，逐项见`Project-Dillen/docs/round12-13/OPERATIONS.md`。省份建设按钮尚未接参数命令、Decision仅对已冻结条目执行，均不算对应完整玩法已交付。本轮没有提交Git或修改逆向目录。

## 第十一轮：控制归属与策略基线（2026-11-19，按授权范围封存）

- 用户已批准三项规则：新局显式玩家、其余登记国家AI且非活跃不运行；用Dillen原生声明承载策略而非Lua ABI；补通用同步调用已冻结Context Program。实施清单与参考索引见`Project-Dillen/docs/round11/README.md`。
- **权威归属：** `dillen.ai.session.player`及逐国`control.ai`保存到同一世界，重复初始化拒绝，加载从权威引用恢复窗口玩家；没有按tag硬编码玩家或从Event模板反推。
- **通用调用：** `invoke_context`支持动态身份、显式主体／角色／入口，完整资格重验、读本事务新值、共享预算／RNG与整笔回滚，深度上限32；`call_context`仍仅生成待选，不混用。Kernel没有国家／AI／军事分支。
- **真实Decision策略：** 原生调度按小时驱动、逐国0～23错峰、自动每日一次；候选显式登记现已完整绑定的new_deal，采用原生外交脚本基本评分1～100、低于25拒绝，不把外交提议的30阈值套进Decision。命令调用使用既有提交入口，不直接代写旗标或Modifier结果；只登记这一候选不等于全部Decision已可执行。
- **航空维护入口：** 每小时检查活跃AI的闲置航空编制，读取真实当前兵力／组织度和有效上限；不足普通姿态0.85／0.7阈值且已有返航命令资格成立时调用air_return。缺属性、基地或路径保留诊断，不造输入；本批尚未证明实际成功返航，不能写成完整军事AI。
- **按用户要求补查P07-01：** 已从保留汇编确认008B7F80返回筛选编制计数，不是遗漏的浮点评分；008B9710的分支、常数、截断位置已提取，PE SHA重新匹配。字段语义与作战区域／威胁生产者尚需对应，详见`Project-Dillen/docs/round11/military-demand-evidence.md`；没有修改逆向目录或声称运行观测。
- **已授权移交：** 经济／科研选择、外交提议与答复、陆海战略规划及AI事件选项策略对应R14-13～17。unavailable列表明确显示四类规划未接；AI事件选项另外具名列项，不把每日Decision策略视为选项选择器。依赖第十四轮的资源／运输／外交执行仍严格拒绝。

### 首批验收状态（历史记录，非本次收尾结果）

- Release构建通过，实际FileCatalog冻结通过（112个Triggered条件程序、154个型号）；已更新三份变化包摘要，其余层不变。通用Scope回归覆盖同步读写、角色卫生、错误入口／角色、资格、递归和预算拒绝。
- **本批基础回归85/85、357.37秒**，日志`Project-Dillen/build-render/round11-regression-final.log`。首次中间批次81/85因包摘要尚未更新而失败，保留日志，不拿旧第十轮结果替代。
- 第一版窗口已通过归属、错峰、正式Decision、资格变化与逐字节保存续跑；之后加入航空维护和加载玩家恢复修正，因此第一版不作为最终窗口证据。**最终版PASS**：20:00:27启动PID57228，20:16:38完成专项及两张GL截图，`round11-window-2.out.log`含ROUND11 PASS／POLICY WINDOW PASS，stderr为0字节。核对显式玩家、非活跃门禁、USA按offset一次评估、条件改变后不重复提交、RNG／调度保存续跑字节一致；复验正式Event1001／Decision原生GUI及未定义外交严格拒绝。
- 最终副本`dillen_round11_policy_2.exe`与构建目标SHA一致：`77F2D75C5643892BB1A62D2213BACCEAC39BEE1B3E08917C9AFD1518B588E6F8`。CTest已登记`native_ai_policy_window_check`，实际保留窗口版与自动关闭测试不重复计数。航空维护随实际小时调度运行，但这没有证明一次成功返航，也不是全部军事规划验收。
- 已查看`round11-policy.bmp`、`round11-final-visible.png`和`round11-final-console.png`：原生CHI模板／CSV文本、球形地图及`~`控制台正常；PID57228的Visible／Responding均true并保留。控制台实际输入`ai USA`成功，显示offset=6、controlled=yes；updates=0是专项结束恢复初始世界的结果，不是未执行过策略。世界恢复tick0/revision394/27052实体，没有残留测试字段。
- 手动复核：`~`后输入`ai USA`、`ai CHI`、`tick 6`、`ai USA`；或`tick 24`观察每日更新。Decision分数可能不足，不强行重抽保证成功。`unavailable=list[4]`是现有Inspector的简写，四类名称见原生ai_state声明与本节未完清单；没有新增复杂策略界面。
- 本次启动至集中专项结束约16分11秒，启动与同步保存测试会占用主线程；不是正常游戏性能已经达标。未改地图／GUI几何、GBK或参考目录，没有提交Git。当批第十一轮尚未收尾；后续授权和新结果见下节，排错见debug§4.89。

### 第十一轮收尾与具名移交（最新授权）

- 封存范围：显式玩家／AI归属及存档恢复、通用同步命令调用、每日错峰正式Decision策略、小时航空维护入口与严格缺输入诊断。成功航空返航仍待R14-16实际验证，不能把入口存在算作完整军事AI完成。
- 收尾修正：嵌套`invoke_context`资格失败保留被调用条件的Source Map；既有Scope回归新增嵌套随机命令只执行一次、后继失败整笔丢弃及来源定位检查。控制台`ai TAG`展开真实unavailable成员，区分ai_controlled与active，不再仅显示list[4]。
- 本批Release构建通过，日志`round11-closeout-build.log`；基础回归**85/85、376.41秒**，日志`round11-closeout-regression.log`，不是首批数字复用。实际FileCatalog冻结通过，112个Triggered程序／154个型号，24层包摘要与首批逐项相同，日志`round11-closeout-freeze.log`。最终`round11-closeout-build-4.log`仅修窗口输出排版及其行数断言，底座／内容未再变化。
- window3于20:46:05通过专项，但实际控制台截图暴露九行输出被末8行显示限制截掉归属首行；已压缩为四行，旧图保留为排错证据。PID58876已关闭，最终PID4996于20:48:29启动、**20:58:28完成全部专项及两张GL截图**；副本`dillen_round11_closeout_4.exe`与构建目标SHA256一致：`F3D1EE7292AB1D3671810B08CA4CE2B51FB0C58B5F9419DD074C6C4BE4878EA0`。`round11-closeout-window-4.out.log`含ROUND11 PASS／POLICY WINDOW PASS，stderr为0字节，不把旧图或启动进程当新版通过。
- 新版验证显式玩家／AI归属和重复初始化拒绝、玩家／非活跃门禁、USA按offset一次评估、真实new_deal命令、资格改变拒绝、RNG／调度保存后逐字节一致。复验正式Event1001／Decision原生GUI按钮、提交重验及原子字段；未定义外交和未冻结conquer调用仍拒绝，不等于实现这些机制。长窗口实际跑保留版，不重复计算为另一个CTest通过。
- 已查看最终`round11-policy.bmp`与`round11-closeout-final-console.png`：原生CHI模板／CSV文本、球形地图和控制台正常。实际输入`ai USA`可同时看到`ai_controlled=yes`、`active=yes`、offset=6和四类缺口名称；updates=0对应专项结束后恢复的初始世界。PID4996保留，Visible／Responding均true，世界恢复tick0／revision394／27052实体，无测试改动残留。
- 手动复核：按`~`输入`ai CHI`／`ai USA`，再用`tick 6`、`ai USA`观察错峰评估；按`Esc`返回地图。正式Decision有抽样门槛，不强制每次成功；本批并未验证成功航空返航。启动至集中专项结束约9分59秒，不能视作正常游戏性能验收；普通交互可用`--session`而非专项参数，避免重复执行长保存测试。
- R14-13～17保留原生策略、已证参考入口和验收义务；第十四轮先具备相应真实执行／状态生产者，再验收AI选择→真实命令→世界变化→保存续跑，不以“缺依赖所以不执行”关闭条目。具体清单见下表及`docs/round11/README.md`。
- 本次不改地图渲染、GUI几何、GBK原文、逆向目录或游戏包摘要，不启动第十二轮，不创建Git提交／标签。**调整后的第十一轮基线已封存**，不是完整自主AI可玩；排错见debug§4.90。

## 第十轮：外交与原生交互基线（2026-11-19，按授权范围封存）

- 复用现有唯一权威世界、外交区间导入、战争／通行关系、原生Event/Decision及GUI。历史同盟／附庸初始化已在此前通行轮接入，第十轮核对而不另造导入器。
- 先核对外交执行规则及原文闭包依赖，再补可由现有状态完整维护的机制声明与脚本调用，最后集中构建、回归和实际窗口验收；不改Kernel业务边界，不启动AI或界面重做。
- 第九轮移交不会自动使conquer全链可执行：军事装配、真实资源／物流、人物等前置未就绪时，相关调用必须明确拒绝，不删条件、补假库存或改为空操作。本轮进度须与这些交叉依赖分开记录。
- 已接原生通行Trigger／授予／撤销到现有权威关系；补`end_war`直属参战附庸退出，不递归波及孙附庸，不清空无关战争，也不改省份所有权／核心。实现与证据索引见`Project-Dillen/docs/round10/README.md`。
- 首批Release构建通过；20项相关回归20/20（6.11秒）；内容冻结通过，112个Triggered条件程序与154个型号保持一致。第九轮85/85与PID18008不作为本轮结果；最新收尾结果见下节。

### 首批窗口化测试报告（历史记录）

- 入口：`dillen_event_test --world 1936.1.1 --subject CHI --round10-diplomacy-smoke --keep-smoke-window`；自动关闭版本已登记CTest `native_diplomacy_window_check`，本批实际运行的是保留窗口版，不重复计数为CTest通过。
- 真实1936.1.1世界通过历史MAN／CJD直属附庸及来源追溯核对。原生通行Trigger／Effect与已有通行命令使用同一关系，正反方向、Effect大小写规范化、幂等、未知／自目标拒绝、提交重验、原子回滚与重载均通过。
- 两场战争／占领的显式隔离夹具通过：目标及直属参战附庸退出，孙附庸不递归退出；参战双方分支均验证；其他战争仍有效时保留占领，最后对立战争结束才归还控制；所有权／核心不变，附庸关系不变，失败整笔回滚，重载后相同命令逐字节一致。不把夹具关系冒充真实历史或完整征服结算。
- 17:44:33结束后逐字节恢复原始世界：tick=0、revision=393、27052实体。球形地图输入与原生Event1001通过，生成`round10-diplomacy.bmp`／`round10-diplomacy-map.bmp`；随后实际鼠标点击既有按钮打开Event1001，已查看`round10-final-visible.png`及`round10-final-event.png`，原生CHI模板／CSV文本正常，未执行选项。
- 保留窗口PID18676，标题`Dillen Round 10 - Access / Separate Peace Checkpoint`，Visible/Responding均true。副本`dillen_round10_diplomacy_2.exe`，SHA256=`A115E18BDBC5C6C67A707A81CAC11D5F6AFD0AA123ECBE70838E63725D1CAA4B`；`round10-window-2.out.log`各组PASS，stderr为空。进程仍运行，不宣称已退出0。
- 手动复核：按`~`输入`effect USA military_access = CHI`，再用`country CHI`查看`access into`；`effect USA end_military_access = CHI`撤销。既有地图／GUI／查询共用权威世界，不新增测试专用权限状态。
- 边界：第十轮整体尚未完成；附庸建立／解除、吞并／流亡、阵营变更完整后果、贸易租借及conquer全链仍属本轮，未因第九轮移交自动注销。军事／补给前置引用R14清单并继续严格拒绝。未改Kernel、地图渲染、GUI几何、原始GBK文本或逆向目录，未提交Git。排错见debug §4.87。

### 第十轮收尾与具名移交（最新授权）

- 上述“整轮未完成／未移交”是首批历史状态。用户现确认封存已验收部分，完整机制没有完成，也没有被删除：附庸、吞并／流亡、阵营／外交后果、贸易租借与完整conquer依次交R14-08～12。
- 封存范围为已有外交历史／来源追溯、脚本通行判定与效果、直属参战附庸离战、正式Event/Decision现有通路及严格未定义边界。游戏声明、Kernel、地图、原生GUI和GBK原文不在本次收尾中改写。
- 本批重新Release构建与冻结通过，24层包指纹与首批一致，112个Triggered程序／154个型号；85项集中回归**85/85、382.57秒**，日志`round10-closeout-regression.log`，不是旧85/85复用。最终`round10-closeout-build-4.log`只修新增窗口断言，底座／游戏声明不变；`round10-closeout-window-4.out.log`全部集中检查通过，stderr为空。
- 最终真实窗口验证历史来源、通行、双方离战及直属附庸、多战争占领门禁、所有权／核心不变、整笔回滚与重载；正式Event1001将CHI中立度100→97，正式Decision new_deal原生按钮同时登记nd旗标和us_new_deal实例，恢复相同起点后同样选择得到逐字节相同存档。
- 资格负例使用**当前面板的真实按钮ID**，先改变旗标再提交，明确得到PreconditionRejected／NoMatch，不把旧窗口ID提前拒绝冒充条件重验。六项未定义外交Effect及未冻结1000140调用均严格拒绝，前置通行／dissent和待选队列不泄漏；不是这些机制已经实现。
- 18:38:47生成最终GL证据`round10-diplomacy.bmp`／`round10-diplomacy-map.bmp`。已查看原生CHI模板／CSV和球形地图；真实可见截图`round10-closeout-final-visible.png`已复核。测试后逐字节恢复原世界tick0／revision393／27052实体，不保留战争夹具或测试旗标。
- 新窗口PID**57172**保留，Visible/Responding均true；副本`dillen_round10_closeout_4.exe`，SHA256=`D03480BAA1D62E6AC86D77FE2E4D96DEE7246429CE0E43B5E698B2C5BA15C335`。窗口入口仍为`--round10-diplomacy-smoke --keep-smoke-window`，支持地图交互、`~`控制台及上述手动命令；进程未退出，不宣称退出0。旧PID18676／45224已正常关闭。
- 结论：**调整后的第十轮基线已封存**，不是完整外交／conquer完成。未提交Git；定点diff检查无空白错误，仅既有换行符提示。详细排错在debug §4.88，测试入口说明见`Project-Dillen/demo/event_test/README.md`第十轮节。
- 第十一轮AI只能消费已经可执行的命令；依赖R14的动作继续拒绝，不能为了让AI“运行”而制作空操作。第十四轮先完成前置，再完成完整外交／conquer，最后进入第十五轮可玩验收。

## R14具名缺口清单（原接收清单，最新执行归属已调整）

当前状态见[2026-12-21 合并轮剩余缺口复核](#2026-12-21-合并轮剩余缺口复核)。下表中的旧预算、入口数量及当时缺少的实现是移交时的记录，不是本次实测值。

**最新授权：完整玩家端所必需的权威状态与执行命令前移第12–13合并轮，AI自主规划仍留第十四轮。** 下表保留问题身份和关闭门禁，不再表示每一项都必须等第十四轮才实施；精确前移边界见`Project-Dillen/docs/round12-13/README.md`§4。移动归属不代表实现或验收完成。

| 编号 | 移交阻塞／未完成机制 | 关闭门禁 |
| --- | --- | --- |
| R14-01 | 历史型号→真实已安装部件、指定日期经验初始化、缺少的有效修正输入 | 原文／Definition可追溯；不得用当前法律冒充历史、不填零部件；修复实际HQ及地下抵抗的型号缺口 |
| R14-02 | 军品付款与改装完整周期、现役付费升级 | 真正投入→完成／取消→原编制接回／部署→重载；已有完工夹具通过不替代付款链 |
| R14-03 | 完整补给开局预热、网络流转、国家／省池及资源运输 | 分阶段稳定游标解决131072预算阻塞；完成来源、需求、拓扑、流转、消费及保存续跑后才启用network；用户补充的资源初值必须实际接线 |
| R14-04 | 海空真实修正输入、任务／战斗／空运循环及共享战斗记录 | 有真实承运者、库存、目标和敌对交战输入；伤损／记录／后继任务一致，不能只验收帧消费者 |
| R14-05 | 战略伤害、破交／护航生产者与七日统计发布 | 实际损失生成、统计完整性、重复回执、库存守恒及重载；账本夹具不替代生产者 |
| R14-06 | 战斗驱动人物成长、完整叛军／地下抵抗、非零镇压 | 接通真实型号／任职／经验后验收战斗成长、生成／增长／扩散／侦破；保留已确认扩散回退规则 |
| R14-07 | 完整海区／雷达／共享情报、军队倒戈真实全流程 | 不伪造观察、补给或战况；自然检定未观察分支与隔离转移证据分开，原子转移及续跑一致 |
| R14-08 | 第十轮附庸建立／解除及关系、核心领土、联盟／阵营联动（原R10-01） | 不是单独增删overlord边；核实release_vassal旧词条与参考行为差异，原子维护关系／领土并重载一致 |
| R14-09 | 第十轮吞并／流亡及国家生命周期、战争、队列、在役／远征编制清理（原R10-02） | 消费R14-01/02/04/06真实实例；不是仅置exile或移交地块；完整清理和所有／控制／活跃状态一致 |
| R14-10 | 第十轮阵营加入／退出／漂移及外交执行后果（原R10-03） | 先声明领袖／位置及所需关系状态，再维护联盟／参战／日期更新；执行与第十一轮AI选择分离，不是单独修改in_faction边 |
| R14-11 | 第十轮贸易、租借、跨国偿付及取消（原R10-04） | 依赖R14-03真实库存／运输；多国库存与失败回滚、重载一致；不复制“还款不减本金”等参考异常为未确认Dillen规则 |
| R14-12 | 第十轮conquer正式原文闭包冻结及完整交互（原R10-05） | 重算原46入口／76事件／77选项盘点，依赖R14-08～11和实际军事机制；完整吞并／流亡选项、角色传递、原子提交和待选重载，禁止删条件或空操作 |
| R14-13 | 第十一轮经济分配、建设／军品选择及自动运输策略 | 依赖R14-02/03/05真实投入与运输；依据已证原生策略声明选候选，调用同一生产／运输命令，库存守恒、资格重验和保存续跑通过；不能以直接写队列替代完整执行 |
| R14-14 | 第十一轮科研候选、偏好／忽略、权重及自主选研 | 复用实际科技资格、年份、分配和队列；原生偏好／忽略与国家策略显式声明，确定性抽样后提交真实命令；不能按扫描顺序取第一项冒充策略 |
| R14-15 | 第十一轮外交提议生产、接受／拒绝及国家策略 | 依赖R14-08～12相应执行机制；评分与提议阈值不混用Decision规则，合法提议实际落地，拒绝不泄漏状态，多国关系和重载一致 |
| R14-16 | 第十一轮完整陆海空规划、区域需求／威胁生产者、航空成功返航及自动编制 | 依赖R14-01/03/04/07真实输入；继续对应P07-01补查字段与区域，战略目标和调兵／任务进入真实命令；实际成功返航、失败诊断及续跑均验证，不拿小时入口代替规划 |
| R14-17 | 第十一轮AI Event选项选择与原生国家策略覆盖 | 显式选项身份、评分／资格与待选来源齐备；所选Effect调用同一完整事务，未定义Effect拒绝；玩家选项不被AI代选，待选／RNG／重载一致，不以每日Decision替代事件策略 |

移交及前移保留全部已有源码、严格门禁和第九轮失败日志，不删除未通过测试，也不把变更归属写成实现完成。合并轮按原编号补齐玩家端必要执行，不能另起一套界面业务补丁；第十四轮完成剩余机制、自主策略及覆盖审计后才进入第十五轮完整游戏验收。旧关闭门槛和证据见`Project-Dillen/docs/round10/README.md`、`Project-Dillen/docs/round11/README.md`，新实施归属以合并轮计划为准。

## 第九轮：人物、部队操作、任务、占领与情报（历史报告，余项已移交第十四轮）

**以下“不移交／未封存”均为当批历史状态；当前归属以本文件顶部2026-11-19授权和R14清单为准。测试结果不改写。**

- 按主备忘录§4.5.9先补第八轮移交依赖，再接人物与部队任务，不扩展到第十轮完整外交／conquer、第十一轮AI或第十二／十三轮表现重做。
- 用户已授权仅补入历史引用而Dillen缺失的科技定义：优先仓库参考版本tfh，次选本体；不覆盖已有定义、不创造找不到的科技。原有内容和历史小数规则保留。
- 沿用获准并行实施、父代理统一集成与集中验收；科技导入、军品、补给、人物声明分开编辑，不逐字段运行探针。
- 第八轮已验证部分保持基线；补给network在真实验收之前仍明确停用，原型入口不作为已完成机制。本批运行结果见下方，旧84/84和旧窗口不冒充本轮验收。

### 首批集成进度

- **静态补全：66/66已找到并补入，249→315项，无覆盖。** 来源均为已分析TFH内容；20个新增科技条件、22条嵌套路径已同时接入准入／每日投入／续研三处消费者，未知叶与缺失等级仍严格拒绝。
- **国家科技源：** 37项数值贡献、两项布尔能力和激活集合由历史完成等级＋冻结Definition派生，保留来源引用；缺定义撤回派生值，负等级事务回滚，科研小数仍只计未完成进度。汇总用事务内整数尺度，最后按既有Decimal两位存储契约量化一次，不逐项累积舍入，也不声称与参考版本所有数值逐位等价。
- **将领声明：** 已挂载真实任免、晋升／降级、唯一任职／国家归属／类型／层级门禁；沿用原权威关系与rank，不造替代人物。原生控制台增加只读`commander <实体ID>`，操作走现有`invoke`冻结程序；不改GUI几何。
- **生产与补给依赖：** 科技报价刷新、部件校验及工期钳位已集成；只刷新已有兵种输入，不为每国预造全部项目。补给两处全图候选扫描改为有界图查询，撤掉覆盖单位有效属性的静态写入，港口容量和船数读取真实输入。完整修正／库存路由及非零部件部署未完成，门禁保留，network没有开启。
- **本批最终基础验收已通过：** 完整Release构建及最终应用增量构建`round9-window-build-final-2.log`通过；最新回归`round9-regression-verified.log`为**84/84、26.36秒**；实际FileCatalog重新冻结通过、154个型号及获胜来源保持一致，已挂载包摘要与当前源字节一致。先前34.95／25.13／26.29秒是中间批次，不作为最新结果；基础回归不是完整第九轮玩法验收。

### 首批窗口化测试报告

- **1936集成窗PASS：** `round9-window-verified.log`通过315定义、146国、37项科技独立对照，以及未知Definition撤回／恢复、负等级整笔回滚、保存重载。未知键和负值是明确隔离夹具，原历史未修改；37项按现有定点存储契约比较，不将0.025一类来源直接宣称为无限精度存储。
- **真实CHC将领PASS：** 使用既有世界的国家／师／将领，完成任命、免职、缺角色拒绝、重复任命不再扣组织度、一次任命的组织度保留0.5、陆军晋级同笔撤职、降级、逐字节重载与同样命令续跑。样本actor=`1279456930524182814`，force=`833975463224391`，commander=`186057098000306147`；不造人物，不补历史rank。成功空命令仍占用通用提交序号，幂等检查业务变更为空及world revision不变，而不错误要求不同命令次数的完整存档相同。
- **1933科研窗PASS：** `round9-research-verified.log`中JAP的submarine_torpedoes由历史50%经领导力显式分配1、24 tick真实投入到**50.24%**；取消／重选和相同明确操作的重载续跑保持一致，不注入科技、库存或科研进度。两个日期都通过原有smallwarship_radar及新增smallwarship_asw的重复OR／AND／NOT、缺失条件拒绝及队列重载检查；条件组合测试的levels／practice是明确隔离夹具。
- **画面与交互：** 最终四张GL截图为`round9-integration.bmp`、`round9-integration-country.bmp`、`round9-research.bmp`、`round9-research-country.bmp`，14:13:02／14:13:03生成；现有原生Event模板、球形地图和国家查询共用同一权威世界。专项结束分别恢复1936／1933初始世界，科研截图中的50%是恢复结果，不是未发生投入。地图操作和`~`控制台保留。
- 最终1936窗口PID46020、1933窗口PID20532均已核实本仓库路径、Visible=true、Responding=true并保留；两份verified stderr均为0字节。可用`economy CHI`／`economy JAP`、`commander 186057098000306147`与现有`invoke`复核，完整命令见`Project-Dillen/demo/event_test/README.md`第九轮节。启动至最终截图约7分14秒，集中专项中的同步检查会占用界面线程；不据此声称普遍性能达标。
- **结论：本批依赖与显式人物操作验收完成，但第九轮整轮未完成。** 网络仍为deferred；没有给军品／港口缺失输入补零放行，没有向Kernel加入游戏分支，没有改变地图／原生GUI几何、原始历史或逆向目录，没有Git提交。排错记录集中于debug§4.79，不以旧失败日志或旧窗口代替本批结果。

### 最新补充：空军与法律／任职读取验收（2026-11-16 15:07）

- **授权与实现：** 仅补真实OOB引用而缺失的9种空军定义，均取TFH，原有58份兵种不覆盖；新增`is_rocket`静态字段而不冒称火箭行为完成。七组30项法律进入冻结Definition，国家历史按既有日期规则选中类型化引用，保留来源；allow只保留结构，不开启换法／政治／AI。获准仅删除`laws.txt`数值后一个反引号，原编码及其他数据不变。
- **只读修正：** 按实际职位关系读取人物的对应职位类型，支持同人兼任而不错误去重；加上选中法律和有效Event Modifier，发布五项可追溯小计。缺选中法律或任职类型明确列缺口，`complete=no`；战略资源、难度、triggered等仍有真实遗漏，不能将此小计视为完整军品／港口输入。没有给缺失值补零放行，network仍deferred。
- **最新基础验收PASS：** `round9-read-build.log`完整Release通过；`round9-read-catalog-final.log`实际冻结退出0，154型号获胜来源保持不变，24份挂载包摘要全部一致；`round9-read-regression-final.log`为**84/84、26.05秒**。此数字替代首批26.36秒作为当前结果，不等于第九轮全部玩法通过。
- **1936真实世界PASS：** `round9-read-window-final.log`核实9种新定义、31个实际历史wing引用、30法律、680条选中法律、681个实际职位贡献。146国五项独立数值对照、缺法律撤回／恢复及逐字节重载通过；原315科技／37项汇总、真实CHC将领命令和科研嵌套条件复验通过。
- **1933真实世界PASS：** `round9-read-research-final.log`核实20个实际历史wing引用、680条法律选择、679个职位贡献；相同来源／缺口／重载检查通过。JAP真实科研日投入仍为50→50.24%，相同操作重载续跑一致。缺选中法律与条件组合用例是隔离夹具，不修改历史原文；31／20不是全部OOB均已装配的宣称。
- **窗口证据：** 四张现有GL截图已更新并查看，1936为15:06:29、1933为15:06:07；原生Event模板与球形地图保留，两个专项均恢复各自开局世界。PID **31680**（1936 CHI）和 **41628**（1933 JAP）路径已核实，Visible／Responding均true，两份final stderr均0字节。按`~`输入`economy CHI`／`economy JAP`查询；详细来源字段和刷新命令见测试README。侧栏现有可视区域会截断较长的国家详情，本批未重做GUI布局。
- **性能与边界：** 首次新增逐国初始化导致额外世界快照开销，已据真实调用栈改成一笔world初始化事务；未改Kernel，也未增加既有日预算。最终启动至截图约7分48秒／7分26秒，集中同步专项仍非即时响应，不代表游戏启动性能已经达标。首次慢进程不作为成功证据，排错见debug§4.80。
- **本批授权的静态补全与最小读取验收完成；第九轮整体仍实施中。** 未改地图／GUI几何或参考目录，未提交Git；不把完整修正、生产部署、运输或海空战斗算作本次完成。

### 本批缺口补齐与窗口报告（2026-11-16 20:34）

- **已接入：** 新局显式normal难度、17项战略资源Definition、两日期均46处历史矿藏及类型化引用／原文行号。非中性难度缺玩家／AI身份时发布缺口、撤回旧值；不推定身份，不增加难度界面。国家资源有效倍率不是矿藏数量；完整基础设施／共享与失效重建尚缺，因此不伪造港口总修正。
- **运输到达PASS：** 在真实1936世界编制／地图上验证实际终点、错误／空路线阻塞、卸载清除承运关系、待消费到达记录、重复卸载拒绝、海上halt／续行、缺速度拒绝及保存重载续跑。样本carrier=`99317125173167982`、cargo=`169477682801205981`；容量／重量／速度／航程及港口控制是显式隔离夹具，结束恢复初始世界，不声称真实燃油／补给或空运链完成。
- **库存池路由PASS：** 抽取同一daily声明的原IR，在独立运行时验收国家池出口／回运、地方池记账、同池零转移、库存守恒、缺键拒绝且无部分货物提交、超额扣款拒绝、海外盈余按汇总运力回运、保存重载及预算失败回滚。没有复制公式建立第二套逻辑；完整航线合法性、owner-area全图重建性能和全日补给网络不在这项隔离通过范围内。`supply.mode=deferred`保留。
- **集中验收：** Release构建、`round9-closure-window-build-final-2.log`与最终FileCatalog冻结通过；154型号及JAP型号430行获胜来源未变，24份包摘要无差异。`round9-closure-regression-final.log`为**84/84、27.31秒**，不复用上一批26.05秒。
- **1936正式窗口PASS：** `round9-closure-window-final.log`同时通过上述运输／库存专项、146国既有修正读取、315科技／37汇总、真实CHC将领及科研条件／重载回归。**1933科研窗口PASS：** `round9-closure-research-final.log`通过新难度／矿藏来源及既有读源检查，JAP真实科研仍50→50.24%，重载续跑一致；两窗专项结束分别恢复原始日期世界。
- **画面与操作：** 四张GL截图已重新查看，1936为20:32:32、1933为20:30:40／41；球面地图、原生Event模板与同一权威世界查询保留。1936窗口PID **28612**、1933窗口PID **23860**均已核实本仓库路径，Visible／Responding=true，stderr均0字节。窗口使用忽略目录内最终EXE的同字节副本（避免锁构建目标），三个EXE的SHA256均为`F2343BD4E5EBA87B375540033BAD2622EB75C8FC1A22509744C7AF1CF1168D68`。
- 按`~`输入`economy CHI`／`economy JAP`查难度及其来源，`province 7482`／`province 1341`查矿藏来源。长详情受现有侧栏可视范围限制，本批未改GUI几何。实际启动至截图约10分16秒／8分25秒，集中同步检查期间界面线程被占用；这不是最终游戏性能验收。
- **仍未完成：** 非零科技部件部署保留严格拒绝；已识别动态Definition字段读取和事务内Effect复用缺口并询问用户，未擅自补新通用能力或生成每兵种代码副本。还需有效属性消费者和组织度完整输入，不能只解除门禁。完整港口生产者、运输到达补给消费、全日网络及其他既定第九轮玩法仍在本轮，没有自行移交。
- 本批未改Kernel、地图渲染、原生GUI几何、参考目录或原文编码，未提交Git。技术索引：`docs/round9/difficulty-resources.txt`、`transport-arrival.txt`、`pool-routing.txt`、`nonzero-deployment.txt`；排错见debug§4.81。

### 最新补充：通用能力与付费部件接线（2026-11-16 22:41，本批验收完成）

- 经用户批准新增两项最小通用能力：冻结Definition的动态只读字段投影、绑定期同步Effect展开；没有新增军事业务专用Kernel分支。投影支持动态单键选择，按选中子树计费；没有选键时保留全对象投影，引用、嵌套重复块及缺失语义不丢失。
- 同步调用在入口捕获参数一次，隔离被调用者的局部Scope／图遍历／实例绑定；与父事务共享预算、失败回滚及保存续跑，不排队、不延迟一日重算。部署调用复用原生声明，不复制每种兵种公式。
- 付费属性读取单位实际`technology_components`，不跟随国家当前科技免费升级，不恢复当前兵力／组织度或改历史Source Map。战斗读取先校验部件快照和必需属性；缺派生结果不回退静态兵种。`force`查询明确显示部件小计，不称其为最终组织度。
- **非零部署门禁仍保留**：已确认的最终组织度还涉及编制／国家来源；本批不为解除门禁扩展政治等机制，也不把部件小计当最终上限。真实窗口验证包含明确隔离的已付款项目，不将该夹具写成完整生产付款链。
- **本批基础验收通过：** 完整Release增量收拢`round9-generic-build-final-5.log`退出0；实际FileCatalog重新冻结`round9-generic-catalog-final-3.log`退出0，24份包摘要一致；最终集中`round9-generic-regression-final-3.log`为**84/84、27.00秒**。同步捕获／回滚／重载及动态字段读取均在既有回归内覆盖，没有新增逐字段探针。
- **1936付费属性／部署PASS：** `round9-generic-window-final.log`在真实民兵实体`65302096034321034`上使用明确隔离部件表，验证软攻击**0.97**、基础组织度小计**25**，不恢复现有0.25兵力／3组织度、不改原文来源；国家科研改变不免费升级实际部件。缺键、多键、负数、错误类型与小预算失败逐字节回滚。完整全零部件的已付款项目同笔创建一个编制和一个子单位，立即完成属性重算；重复部署拒绝、保存重载后相同身份与结果。非零项目因最终组织度缺口拒绝且不遗留实例或计数变化。该项目为隔离夹具，不代表完整生产付款链或付费属性陆战交火已验收。
- **既有通路复验PASS：** 同批1936继续通过315科技、146国、37数值对照、真实CHC将领、运输到达／库存池隔离检查；1933的`round9-generic-research-final-2.log`通过真实JAP历史科研50→50.24%日投入与同样命令重载续跑。两个日期均通过难度／矿藏和法律／任职读取。完整补给network仍为deferred，不把隔离输入当历史状态或完整物流结果。
- **窗口与画面：** 四张GL截图已查看；1936两张`round9-integration*.bmp`为22:40:43，1933两张`round9-research*.bmp`为22:36:42。原生Event模板、球形地图与查询共享权威世界；专项结束恢复各自初始世界，截图中的1933科研50%是恢复值。最终PID**27992／35936**均核实本仓库路径、Visible=true、Responding=true，stderr均空，窗口保留；`~`可调用原控制台，`economy CHI`／`economy JAP`查询开局状态，`force <实体ID>`显示属性小计与缺口。启动至最终截图约11分58秒／7分57秒，同步专项仍占用界面线程，不声称性能验收完成。
- 本批两项获准能力及有限消费接线收尾，**第九轮整轮仍未完成**。未改地图渲染、原生GUI几何、原文编码或逆向目录；没有Git提交。实现／限制见`docs/definition_fields.md`、`docs/native-apply-effect.md`和`docs/round9/nonzero-deployment.txt`；排错集中于debug§4.82。

### 2026-11-18 收尾实施状态（集中回归与科研窗口通过，整轮未完成）

- **范围不变：** 继续第九轮，没有将未完成玩法移交后续轮次。军队倒戈本轮询问项已全部确认：每日整圈检定、75%上限的四因素归一化公式、陆路不通而非供给量不足、海岛全部邻海区驻敌舰并按舰船数比较、并列按兵力分割／不可拆余数按tag字母序、国家军官按需求占比划转。**最新土地规则是整个圈内全部省份只转控制权，所有权不变**，覆盖此前双权草案。正式契约及后续集中验收要求见`Project-Dillen/docs/round9/army-defection.md`；仍未实现／验收，不再等待这五组定义。下方11月16日结果是历史记录，不代表当前工作树验收。
- **本批已接：** 通用冻结条件引用、显式命名空间批量冻结，以及Triggered Modifier布局的缺字段／显式空potential、trigger为true。空块不绕过主体门禁，非空未知条件仍报错，其他Event／Decision布局不受影响。原生GBK修正已保存，重复数值仍由显式后项覆盖规则处理。
- **真实目录冻结通过：** `round9-final-catalog-27.log`退出0；本次实际导入的112项Triggered定义逐项具有对应冻结条件程序，154型号及其后项获胜来源检查通过。数量是实测结果，不是代码白名单。
- **启动问题已修复：** 无OOB国家先检查来源是否存在，缺资料保持未初始化、不生成军官池；人物经验初始化改为一次类型遍历，原200万预算不变。国家／叛军控制接管的唯一性、整笔回滚与重载已纳入已有回归，未制造影子国家。
- **最新集中验收：** `round9-final-build-15.log`完整Release退出0；`round9-final-regression-13.log`为**84/84、26.06秒**。包括空块政策隔离、主体门禁、未知条件拒绝、命名空间冻结、诊断来源和控制关系不变量；不等同于完整游戏玩法通过。
- **1933 JAP真实窗口通过：** `round9-final-research-3.log`获得**RESEARCH WINDOW PASS**，stderr为空。历史科研50%→50.24%、取消／恢复及字节一致续跑通过；布局、球形地图与资料查询共用权威世界。`round9-research.bmp`和`round9-research-country.bmp`为本批16:31:12的新GL截图，均已查看；PID45004留窗、可交互，不宣称进程已退出0。
- **1936 CHI专项尚未通过：** `round9-final-window-6.log`通过真实基础读取、315项科技及任职／升降级操作，并越过军官初值核对；随后在真实分兵中因指令预算不足退出，详见同名`.err`。军官核算已改为只读取`officers`，不再复制整份兵种定义，但仍不足以闭合分兵预算。没有提高预算或删减守恒检查；本次未到达后续成长／正式部署等完整验收，不能写整体验收通过。
- **仍有实质缺口：** 完整补给生产者和网络、完整海空任务／战斗与其经验／战略统计生产者、叛军及占领／情报消费者等继续归本轮。`supply.mode=deferred`及叛军装配门禁仍保留，未接输入不能当零或false；手工组织度夹具不替代实际来源的正式部署。
- 本批未改地图渲染、原生GUI几何或逆向目录，没有Git提交。过程故障、修复和各批日志统一见debug §4.83。

### 2026-11-18 军队倒戈实施与收尾核查（本批，整轮未完成）

- 倒戈规则全部位于原生内容。连通圈、陆路断补、外围敌军／舰船去重、最大投入接收方、归一化概率、每日去重、RNG和单接收方转移均已接线；土地仅改控制权，所有权、国家人力及国库不变。补给／战斗输入缺失不补零，不用旧到达回执冒充携行库存。
- Kernel／解释器仅补通用`aggregate reduce=collect`及`.dalgorithm`复用既有`apply_effect`；军官来源由反复追加改成一次集合物化，保留全部唯一归属／守恒／预算检查。未提高131072命令预算。
- 本批Release build-5退出0，catalog-5冻结通过；集中`round9-defection-regression-3.log`为**84/84、25.74秒**。此前81/84摘要错误、83/84内联Effect测试缺Subject外层均已修复，未降低断言。该绿色基线不等于并列倒戈／完整补给或整轮玩法验收。
- 1936 CHI实际窗口`round9-defection-window-1.log`通过原有读取／科技／任职，以及新增**DEFECTION SCORE PASS、DEFECTION TRANSFER PASS**。前者覆盖0／22.5／30／75%、战损归一化、无效输入回滚和重载；后者使用实际师及人物、显式隔离转移计划，验证控制权而非所有权、军官比例与守恒、身份和当前兵力组织度不变、预算回滚及字节一致重载。**不是自动围困或并列分割通过。**
- 同一窗口随后在真实CHI→CHC分兵中仍因命令预算耗尽退出，未获得整合WINDOW PASS，后续非零部署等没有因此通过。继续定位具体重复开销，不提高预算、不删断言；失败窗口没有留作可交互成果。
- 新发现的生命周期遗漏已接线并通过目录冻结：动态OOB／新部署的新生空历史初始化、倒戈退战后的战斗清理／既有完成发布复用；不虚构胜者和伤亡。每日入口是否在真实世界正确运行，须由实际窗口而非静态冻结证明。
- 用户补充确认：并列时分配完整最小单位，不拆团／旅内部；携行生产继续查已有逆向中的随行补给路径。正在接线，不再把这两项写成等待用户回答。其他本轮剩余物流、海空任务／战斗、占领／情报消费者仍保留原归属，未移交后续轮次。
- 详细规则与边界见`Project-Dillen/docs/round9/army-defection.md`，技术过程见debug §4.84；本批未改逆向目录、地图渲染及原生GUI几何，没有Git提交。

### 2026-11-18～19 共享省池与并列倒戈（整轮未封存）

- **最新确认规则：** 共享省库存每池只计一次，首都别名按实际国库去重；分母为实际最小单位额定日需之和×原生15天。旧`carried`仅为到达回执，删除未投用的私有库存字段，不创造开局库存。最小团／旅保持完整，按兵力尽量均衡分配，省份和人物余数按tag字母序。
- **已接线：** 多接收方分配／编制装配／控制权和军官结算共用同笔事务；只创建必要的空上级编制，不复制叶单位、伤损或人物。共享库存就绪与日需日期来自实际生产者，`deferred`仍是缺口而非断补。每日判定复用陆路通行和完成战斗记录，不以隔离转移计划冒充自动围困。
- **目录冻结：** `round9-defection-catalog-10.log`退出0，112项Triggered程序及154型号检查通过。此前catalog6—9暴露的静默解析失败、缺trigger声明及生成裸词已修复，详见debug §4.84。
- **窗口实际通过项：** `round9-defection-window-5.log`通过概率／共享输入、单接收方和并列倒戈；验证省池／国库别名去重、需求(2+3)×15、总部排除、未初始化与过期拒绝、陆路可达但零库存不能倒戈。转移保留完整最小单位、人物身份、伤损、土地所有权和国库；控制权／军官同笔变更，预算失败与重载一致。全部为真实身份上的明确隔离夹具，**不冒充自动包围检测、完整海岛封锁或实际补给网络通过**。
- **分兵阻塞已解除：** 同批真实CHI→CHC共131个编制／377节点转移通过，保留原131072预算。军官来源23国初始化、123国明确缺口；经验阈值／上限是隔离输入，不声称战斗经验生产链完成。旧137289条诊断运行只用于定位成本，未用它冒充正常预算验收。
- **日更新阻塞已解除：** `round9-defection-recheck-1.log`通过占领／情报与日边界组，仍使用64m预算。两图一次collect、无实时部队国家不展开无消费目标的图；这些国家的领土仍正常参与通行。严格来源、可能通路、到期物理清理、回滚和重载检查均保留。此为既有失败组复验，不等于完整海区／雷达／叛军或全量整合重跑。
- **仍阻塞非零部署：** 正常131072命令预算下尚未通过。有限量化在135862条处进一步遇到required Trigger拒绝，诊断世界已恢复，不能单靠提高预算宣称修复。已撤销两处未经证实有效的字段复用／计数优化，其中复用贡献值会增加大对象复制；来源存在性修复保留。未减断言、未把非零项目当零级项目放行，也未把这项移出第九轮。
- **最终基础验收：** build14退出0；`round9-defection-catalog-final.log`退出0（112条件程序／154型号），原生单位内容摘要与catalog13一致；`round9-defection-regression-final.log`为**84/84、26.23秒**。这是底座与相关回归，不是完整第九轮玩法全绿。`round9-defection-window-5`及后续选择性重验的失败仍如实保留，**整轮尚未完成、未封存**。
- **交互检查窗已打开：** 11月19日00:46核实PID43088，Visible=True、Responding=True，stderr为空；标题`Dillen Round 9 - Shared Pools / Defection Inspection - Incomplete`。1936 CHI普通会话不注入测试夹具；实际截图`Project-Dillen/build-render/round9-defection-interactive-final.png`已查看，原生Event及球形地图同屏。按`~`输入`defection`查看日检定与回执，`force <实体ID>`查看需求日期和来源。此窗口不等于未完成机制已验收；界面仍沿用旧侧栏，不重做GUI。

### 2026-11-19 第九轮续做（本批验收修复完成，整轮仍未完成）

- **范围不变：** 继续第九轮，未将未完成项移交，也未用旧84/84封存。未改地图渲染、原生GUI布局或逆向目录，没有Git提交。
- **资料与部署：** 经授权补入缺失部长52004的独立原生Definition，保留原GBK资料。零级／非零科技部件统一读取实际最终组织度；合并重复目录检查及事务内字段投影，不提高131072命令预算、不删除来源门禁、不新增持久缓存或Kernel业务分支。
- **正常预算部署通过：** `round9-completion-window-11.log`中零级122260条、非零123086条，实际组织度12.75；缺真实来源拒绝、原子回滚、不恢复旧单位伤损、重复消费拒绝及同样操作的重载一致性通过。完成项目／购买等级仍是明确隔离夹具，不能称作完整付款—完工链。
- **五组集中窗口全部通过：** 共享省池与外围条件、付费部署、运输到达／失败返航、库存路由、占领情报日边界；stderr为空。运输检查真实基地、留载和不重复卸载，库存检查守恒／同池／超取／回滚。拓扑、容量和库存有明确隔离输入；并非全日物流、空战或新地下增长机制已经验收，也不是完整`--round9-smoke`全套重跑。
- **整圈倒戈独立证据：** 较早本批`window-7`的7种自动用例通过，实际日执行约441万条、同日重复55条，原64m预算未改。完整陆圈／海岛的两次22.5%自然抽样均未命中，不改种子、不抽到成功；单／并列接收方转移另用显式计划验证，不冒充自然命中后的全流程。真实分兵131编制／377节点在原预算内完成，军官守恒及重载通过。
- **最新构建与回归：** `round9-completion-build-11.log`退出0；`round9-completion-freeze-main-5.log`冻结112条件程序／154型号，24份包摘要与磁盘一致。`round9-completion-regression-final.log`为**85/85、375.32秒**（地图模式375.31秒）。没有声称全仓101项全绿；无关DDS数量旧断言仍未修改。
- **实际窗口保留：** PID **39320**，标题`Dillen Round 9 - Remaining Checks`，已核实Visible／Responding均为True。测试结束恢复初始世界；只读点击球形地图选中省份5355后返回CHI资料，world revision仍393。14:30:03的两张GL读回及最新实际窗口`round9-completion-final-visible.png`已查看，原生CHI事件与同世界球形地图正常。
- **新增内容与未验边界：** 补给网络／预热、海空返航、现役付费升级、地下增长／海区情报、战斗经验增量已挂接并冻结，但不据此宣称完整玩法。地下扩散回退已按用户规则改为数值省份ID升序；旧日边界测试未命中非零镇压／增长／自动扩散，这些仍需集中验收。详尽过程与失败记录只记debug§4.85。

### 2026-11-19 本次集中收尾（本批验收完成，整轮未封存）

- **接续范围：** 不启动第十轮，不把未完成功能移出第九轮；地图渲染、原生GUI布局、原始文本编码、逆向目录未改，没有Git提交。上一批PID39320已正常关闭，不再把旧窗口和旧85/85当作当前结果。
- **部队真实来源：** 无历史型号的OOB叶通过已冻结的适用科技目录初始化实际零级部件，保留历史来源；显式型号缺资料仍拒绝。未给预备役标识的已登记历史叶按已证读取规则初始化false并单独标注来源，显式值不覆盖。最终组织度接入真实军／军团／师父链、任职和通信距离，不恢复现役伤损。
- **改装与日更新：** 原编制按稳定实体身份接回，复用现有报价、每日投入与实际完成项目；旧／新设计的顺序计算合并为一处语法展开，未改变运行顺序。无领土完工清理和真实可用IC的炼油输入已接入每日入口，不虚构原油收入账或国家库存。
- **其余切片：** 新增战略七日账本／船队实损消费、地下增长与扩散、空运暂停恢复、空战帧及共享状态的严格接线；对应上游资料、真实战斗修正和完整任务循环未由“源码存在”推定完成。隔离公式／库存／拓扑夹具会单独标明，不冒充真实生产者。
- **冻结与底座：** `round9-closeout-build-6.log`构建成功；`round9-closeout-freeze-6.log`冻结112条件程序／154型号。修复同一Effect源重复词元扫描及两处Graph类型／后筛选错误，维持原展开、命令和调度预算；新增重复展开名称隔离回归，不向Kernel加入业务分支。
- **本次回归：** `round9-closeout-regression-2.log`为**85/85、375.11秒**，地图模式375.10秒；不是沿用旧结果。首轮因内容指纹尚未同步失败的记录保留在`regression-1.log`，没有删除失败日志。
- **完整窗口结果：** `round9-closeout-window-6.log/.err`完成19组，**11通过／8失败**；资料、难度／资源分布、科技和人物任职前置检查通过。失败包含5组测试选样／接线问题及其真实输入缺项、补给预热预算耗尽、空运／空战无完整真实输入。完整记录保留，不把后续选组复验称为19组重跑。
- **修正后集中复验：** build8通过，`round9-closeout-window-8.log/.err`五组为**1通过／4失败**。付费部件及零级／非零部署分别122378／123204条，未提高131072预算；不治疗、非法输入回滚、重载一致。完工项目仍是隔离夹具，不是付款链通过。实际历史没有适用的无型号叶，新无型号正例明确UNCOVERED。测试入口现能直接选择已声明的纯操作符库，生命周期通过真实首tick初始化，未知库／缺资料仍拒绝。
- **失败已定位到真实来源：** 改装没有满足已启用改装边、历史经验／预备役和父编制要求的CHI候选；升级实际刷新234个CHI记录后没有低于当前科技的有效已安装部件。战斗成长已找到真实CHC／CHI样本，但总部单位10073967798430802722缺型号映射；地下抵抗同样在单位921888537268075861得到`historical_model_mapping_missing`。两组不再卡在虚假的“库未挂载／机制未启动”，但尚未验收到成长／扩散成功，不能把消费者代码存在当闭环。
- **可交互检查窗：** PID18008，`dillen_round9_closeout_8.exe --world 1936.1.1 --subject CHI --round9-closeout-smoke --keep-smoke-window`。16:36后已核实Visible／Responding均true，实际点击球形地图选中省份9778（实体1862282285243723574），revision仍393；再打开原生1001事件，CHI模板和CSV正文正常，未点击效果选项。截图`round9-closeout-final-visible.png`、`round9-closeout-final-map.png`、`round9-closeout-final-event.png`已查看；标题保留`Integration FAILED - Inspection Only`，不伪装全部通过。`~`可用现有控制台，原始测试世界已恢复。
- **已确认的资料边界：** 用户本批确认将自行补充原生资源初值声明；在此之前，缺失的supplies／fuel／crude_oil等继续显式报告，不用构造函数临时零值、测试库存或默认满补给代替。此边界不等于其它尚未完成的生产者／任务循环已完成。

**本轮后续最小顺序，不移交其他轮次：** 先补历史型号→真实已安装部件及指定日期经验初始化，再复验改装／升级、战斗成长和地下抵抗；补给预热按既有阶段与稳定游标分批，不能把全世界准备塞入一次131072预算命令，也不能仅提高预算；资源声明到位后再验证真实预热／日流转。海空真实输入、共享战斗记录、战略事件生产与完整任务循环仍有代码工程，不能全部归为等待用户资源。详细排错见debug §4.86。

### 第九轮后续仍需补齐

**2026-11-18源码复核：** 通用字段投影／Effect复用、自动撤退、多编制正面和预备队增援、复合／预备役下单、最终组织度重算及非零部署已有执行通路，不能继续写成完全未实现；完整付款—部署和战斗生命周期仍需新批次验收。普通占领政策、限时情报和地下初始化也已有生产代码，但不等于所有消费者完成。

真实未闭合项仍包括：完整补给开局预热及网络、海空战斗和任务循环、空运、战略伤害与破交／护航及七日统计、叛军生成／扩散与非零驻军镇压、完整海区／雷达情报、改装和现役付费升级、战斗驱动的人物成长。源码门禁与来源缺口保留；**没有自行移交后续轮次或将第九轮标为完成**。不扩展到第十轮外交、第十一轮AI或界面重做；交接与证据索引在`Project-Dillen/docs/round9/`。

## 第八轮：建设／科研队列与静态内容基线（2026-11-16，调整范围收尾完成）

### 最新收尾：授权范围与验收记录

- 用户明确选择“封存已验证部分，余项分类移交”，替代下文旧批次“不得移交”的限制；不把移交写成实现完成，不自动启动第九轮，不提交Git或创建标签。
- 修复通用查询的上下文开销：嵌套Aggregate／Graph只保存并恢复实际写入的槽，不再为每次聚合复制和计费整个上下文数组；保留预算耗尽、缺失、嵌套作用域和失败回滚语义。现有回归覆盖65536个无关槽、复用外层槽及稳定结果／计费，没有新增逐字段探针。
- 单位属性刷新原来为已知单位反复扫描全世界组件所有者；改为读取当前单位的必需字段检验组件存在，缺失仍不匹配。游戏公式与6400万日预算不变，不用提高上限掩盖开销。
- 未完成补给网络仍有全区域扫描、有效输入覆盖及吞吐门禁等真实问题。本次明确停用，而非声称修完：新开局内容为`supply.mode=deferred`、`status=deferred_round8_checkpoint`，初始化不再强改network；每日flow／convoy／consume不执行，不扣库存或虚构满足率。窗口状态条展示该状态，专项检查停用状态在日更新后保留。
- **集中基础验收：Release完整构建及最终窗口增量构建通过，最终84/84、25.62秒。** 日志`round8-closeout-build-3.log`、`round8-closeout-build-4.log`、`round8-closeout-regression-final-3.log`；最后一次应用改动仅将旧暂停断言`blocked`同步到已有内容声明`blocked_site`，仍检查进度不变。基础集合与真实世界窗口分别计，不复用旧轮数字。
- **1933科研真实窗口PASS：** 最终`round8-closeout-research-verified-4.log`记录JAP submarine_torpedoes由历史50%经显式领导力分配1、24 tick增长至**50.24%**，保存重载后逐字节续跑一致；没有注入科技、进度或库存。选研／取消保持单一权威进度，负值回滚和型号获胜来源、嵌套条件专项均通过；后两项条件组合使用明确隔离夹具，不冒称历史自身已满足。
- 新`round8-research.bmp`／`round8-research-country.bmp`在11月16日00:11:25生成：原生JAP模板与球形地图存在，查询显示恢复后的1933原始50%，状态条明确`supply=deferred/deferred_round8_checkpoint`。专项结束恢复初始世界，所以截图50%不代表日投入失败；50→50.24及重载证据在同批日志中。最终窗口PID26996保留，Win32 Visible／Responding均为true。
- **1936建设联合窗口PASS：** 最终`round8-closeout-construction-verified-4.log`通过2405条港口几何、日期覆盖、科研绑定、外交／海峡、陆战／撤离及建设专项；建设覆盖批量合并、排队容量、错误事务回滚、实际日投入、失控暂停／恢复、分次完工和逐字节重载续跑。CHI的5708省`land_fort: 0→2`，合并订单逐次落地两层、完成账本两项installed，生产队列清空，重复日更新不重复安装。
- 建设库存10000、实践9及临近完工进度是**明确测试注入**，不是历史初值或自然等待162天。保留世界为1936.1.3／tick48；原外交／战斗夹具已先恢复。`round8-construction.bmp`／`round8-construction-country.bmp`于00:16:48生成并已查看，省份和国家读取同一权威建筑／队列；窗口PID34880保留，Visible／Responding均为true。两个最终stderr日志均为空。
- **交付结论：第八轮按调整范围收尾完成。** 两个窗口均可按`~`使用控制台：科研窗输入`economy JAP`，建设窗输入`economy CHI`或`province 5708`；地图保留拖动／缩放／选省。完整测试从启动到画面约4分36秒／9分59秒，不代表通用规模性能达标。此前§4.77的失败与旧截图仅为排错历史；下一轮尚未开始，工作树checkpoint未提交Git。

| 未完成功能 | 移交轮次及依赖 | 明确保留的缺口 |
| --- | --- | --- |
| 有效科技与军品生产／部署 | 第九轮入口，先于部队操作 | 国家科技汇总、激活／月衰减、66个历史科技定义缺失、型号回退；实际成本／实践／法律输入、预备役、改装、复合项目及升级 |
| 补给网络与船队货运 | 第九轮运输／战斗的先决任务 | 图与区域扫描成本、分省生产／首都区域库存、指挥与载运消费、海外根、有效港口吞吐；先修复补给段覆写科技有效输入的问题 |
| 空运、战略战、护航／破交 | 第九轮任务，与既定海空结算整合 | 实际容量、燃油／国家修正、到达消费者、任务生命周期与损失；原型入口不等同于完成 |
| 跨国偿付／贸易／租借、外交后果及conquer | 第十轮 | 消费已验收物流／军事实例，不凭关系操作宣称机制闭合 |
| 自动配船、科研／生产及军事政策 | 第十一轮 | 只调用已验收的命令，不让AI绕过业务缺口 |
| 完整操作界面、动态地图与天气输入 | 第十二／十三轮 | 读取同一权威状态；第十四／十五轮不承接尚未实现的核心玩法 |

技术排错集中写入debug §4.78；规划权威条目为主备忘录§4.5.9，细项保留在`Project-Dillen/docs/round8/`。没有改原始国家历史、GUI／GFX布局、地图渲染或逆向目录。

### 历史批次：整轮补齐（原范围已由最新收尾授权调整）

- 本次要求为完成第八轮整体范围，未授权再次缩减或移交；下述“首条定点建设”结果仅为上一批基线。
- 已批准并行实现、统一集成验收；已批准通用图路径距离读取和稳定距离排序。科技／生产／运输／补给分工实现，游戏规则仍在原生声明中，地图与原生 GUI 几何不重做。
- 未闭合的预备役项目系数、破交机会值与护航修正继续查现有逆向导出，不能用自拟规则或构造默认值冒充完整机制。
- 旧测试窗口PID34796已关闭；本批结果与阻塞见下节。没有 Git 提交。

### 上一批：历史科技小数进度（2026-11-15，非整轮完成）

以下日更新失败、旧窗口PID和不得移交要求均为当批记录；当前范围及最终测试以本轮最上方收尾记录为准。

- 用户要求小数影响实际科研，不采用截断。315项科技历史映射显式按Decimal读入暂存Object；内容初始化声明将非负数拆为整数等级和下一等级百分比进度，再清空暂存输入。Kernel、通用整数解析和原始国家文本均不改。`3.5`为3级＋50%，`1.5`为1级＋50%。
- 未选研究的进度放在`research_progress`；显式选研时转入已有队列的`progress`并移除原键，取消时保存队列当前进度，重选不清零。历史小数不自动加入研究队列；缺失静态科技定义仍拒绝选研，例如GER的`industral_efficiency`仅保留历史状态，不造Definition。
- 必须按日期解释：上述两项是基础历史值，**1933.1.1**快照才是3＋50%／1＋50%；GER在1935.12.1改为4、JAP在1935.1.1改为3，因此**1936.1.1**应为4／3且不保留已被覆盖的小数进度。首次新增窗口断言误把早期值套在1936年，已修正测试日期，不回改正确的历史覆盖规则。
- 已只读复核参考版本：历史路径`005ECA90→00A69540→_atol→CTechnologyChange→00533190`只证实整数等级写入；独立`CTechnologyStatus`读写另存等级和进度，不能证明历史小数自动拆分。保留小数是本次用户指定的Dillen规则，不伪称已从逆向证明相同历史行为；未新建逆向会话、未改逆向目录。
- **构建与基础回归：** Release构建通过；最终窗口目标构建`round8-fractional-research-build-5.log`，最新集中回归**84/84、25.67秒**（`round8-fractional-research-regression-final.log`）。1936真实世界CLI启动通过，27043实体／154594组件／107848关系，原有内容缺口仍列示（`round8-fractional-research-startup.log`）。
- **已通过的接线验收：** `round8-fractional-research-1933-final.log`验证真实3＋50%／1＋50%、选研和取消保留进度、禁止重复选研、负值事务回滚及重载；型号来源、嵌套OR/AND/NOT检查亦通过，SDL/OpenGL窗口及`round8-research*.bmp`截图时间为22:54。`round8-fractional-research-1936-final.log`验证后续历史覆盖为4／3，以及既有通行、海峡、陆战／撤离与RNG重载。小数阶段未注入科技等级／进度；另有条件组合测试明确使用隔离夹具。
- **未通过的日更新验收：** 1936综合检查在建设首个日更新耗尽预算，没有本批`CONSTRUCTION WINDOW PASS`。随后将1933科研检查扩展为真实领导力分配＋24 tick＋保存续跑，亦明确失败：`round8-fractional-research-daily.stderr.log`记录`daily.dalgorithm:2277`、已消费63999434指令、声明上限64000000。失败落在单位科技属性刷新段；这只是失败位置，不是已完成性能根因分析。没有提高预算、删减条件、跳过更新或把日更新故障当成功；不能声称小数已经通过实际日投入／完工验收。
- **可交互复核入口：** 新版使用`--world 1933.1.1 --subject JAP --session`，普通窗口PID27792已保留，确认窗口可见标志及响应正常、启动stderr为空；通过`~`→`economy JAP`查看未选50%，再显式选研／取消。严格`--round8-research-smoke`保留新增日投入检查，当前会报告上述阻塞；先前接线截图不能冒充它已通过。报告细节及证据见debug §4.77。军品、补给、运输及战略战原有缺口仍属第八轮，不缩减或移交。没有Git提交。

### 上一批：型号覆盖与整合校正（2026-11-15，非整轮完成）

以下“取整待确认”及启动失败是当时记录，已由本批保留小数规则和日期检查取代。

- 已按用户确认保留四份原生型号文本，新增显式 `units/models/load_order.txt`；型号 Definition 声明后项覆盖，同一条记录内部的重复组件仍严格拒绝。实际冻结 **154 个唯一型号**，`seaplane_carrier.1` 的来源为 `models/jap - ships.txt:430`，不是第250行；原文件两项均保留。
- 修正新增静态规则的挂载路径，使研究规则、生产／船队／战略规则与五个海峡 Definition 真正进入已有静态目录；没有扩展 Kernel。日更新的图入口补明确实体类型，生成的空合取改为显式真值并保留外层资格条件；科技绑定限定到 `technology/*.txt`，不再误解析字体许可证。详情归 debug §4.76。
- **本批 Release 构建通过**（`round8-model-order-build.log`）；最终集中回归 **84/84、24.54秒**（`round8-model-order-regression-3.log`）；同一启动配置的静态目录审计与完整规则编译通过，型号来源核验见 `round8-model-order-catalog-2.log`。静态冻结成功不等于历史世界和整轮玩法已通过。
- **窗口实测失败，exit=1**（`round8-model-order-window-2.log`）。现只阻塞于德国历史 `industral_efficiency=3.5`、日本历史 `submarine_torpedoes=1.5` 与当前整数等级声明不匹配。已向用户询问是否显式按参考读取为3／1、不把小数部分计入进度；原文未改，未自行截断、补零或删字段。
- 本批没有可交互新窗口／新截图，也没有新增研究专项、完整日更新与保存续跑PASS；已编译的窗口专项保留型号来源、真实嵌套条件及事务回滚／重载检查，待世界初始化解除后集中运行。军品、补给、运输、战略战原有余项仍属第八轮，不缩减、不移交。没有Git提交。

### 上一批：嵌套静态绑定修复（2026-11-15，非整轮完成）

以下型号覆盖“待确认”及旧测试结果为当时记录，已由上节最新授权与结果取代。

- 用户已批准两项：`ArtilleryTechnologies.txt:112` 补等号，以及通用声明式嵌套重复块收集／键名规范化。原文 hard_attack=0.5、层级和UTF-8编码不变；补丁工具另外补上原先缺失的文件末尾LF，不隐瞒为逐字节仅两字符变化。
- 绑定器新增字段级显式 `key_case=lower_ascii`、`nested_repeat=collect`；只折叠嵌套Object键，不改字符串值或外层source_field。Schema为List的成员逐次按element读取、按同键源码顺序保留每个块，duplicate_fields=last也不覆盖这些元素；未声明时旧行为不变。非List重复、未知键、错误类型、必需字段、深度和Source Map诊断仍严格校验。没有给Kernel增加科技分支。
- 科技allow及两处日更新／入队判定已迁移到独立List块：同层多个OR彼此仍AND，每个OR内部求OR；重复AND／NOT／省份集合块不覆盖也不合并。先验证已声明叶与值，避免缺失值经过NOT或未选OR分支被放行。原文等号修复后暴露的glider_anti_tank_brigade.hard_attack也已声明。
- **集中验收：Release构建通过（round8-nested-binding-build-2.log）；相关6/6；最新全基础集合84/84、24.42秒（round8-nested-binding-full-regression-2.log）。** 6项是84项的子集，不能相加；之前29.14秒是去除重复生成selector前的结果。现有静态绑定测试新增多层重复保留、空块／默认值、大小写边界、非法声明／值与失败无部分输出覆盖，没有新增逐业务probe目标。
- **真实世界仍启动失败，exit=1（round8-nested-binding-startup-2.log），但已通过先前科技OR导入阻塞。** 当前错误是`models/JAP - Ships.txt`第250、430行两份同名seaplane_carrier.1；五项组件数值及顺序一致。已修正生成models.dsource重复selector的自身错误，保留原文两条记录；是否显式后项覆盖已询问用户，尚未擅自修改覆盖规则。
- 现有建设窗口专项已加入真实smallwarship_radar多OR／AND／NOT、拒绝回滚、入队及重载测试，明确注入等级／实践夹具并恢复世界。**该新增窗口测试尚未运行通过**，受型号重复阻塞；本批没有新窗口或完整保存续跑PASS。其余军品、补给、运输及战略战欠项仍留本轮，不移交、不称整轮完成。排错见debug §4.75。

### 上一批整轮集成检查（2026-11-15，未通过整轮验收）

以下为上批历史状态；其中“待确认”等号／嵌套绑定与OR阻塞已由上节取代，旧构建、失败和截图仅作历史证据。

- 新增通用图结果距离读取、按距离升／降序及稳定ID并列排序；沿用现有预算、事务和Query，不加入补给或军事业务分支。原生港口连接由现有栅格导入器与positions产生，共2405条；36个不合格位置不猜邻近海域，来源行保存在CSV中。
- 内容增量包括批量建设／实践、运输船生产与部署声明、全科技选择及历史映射、实际单位科技组件、载运关系与五种海空移动入口、补给流转／消耗、船队路线及核打击请求／损失声明。**这些是尚待实际冻结和运行验证的工作树增量，不等于各功能完成。**
- 日事务顺序收拢为：战略请求处理在每tick入口；日边界内经济／生产／科研和属性刷新之后，依次补给flow、convoy、consume。后三区段已内联同一read_own_writes事务，删除独立调度外壳；不依靠同tick独立算法的顺序猜测可见性。异步call_context不再被当成同步实践函数。
- 新接同源栅格包围盒：14187省份实体增加原始 width_pixels／height_pixels，未更改现有中心、回绕或球面几何。00490D90／004917A0／00689BE0的静态证据确认补给距离基础按宽高和的30／60／90像素分档为1至4；分档规则留在内容声明，空省不伪造距离。现有地图重生成测试验证生成文件一致。
- 科技有证缺省值、最高等级和目标年份规则已同步入队／日更新；实践折扣修正为实践值先取非负、超过6时使用平方根分支。单位速度／航程由完整目录＋实际安装组件发布，逐字段标记缺失；国家修正组合和燃油移动修正仍未完成，不能称作完整有效移动。移除运输消费者的静态兜底，以及船队生产修正的无依据自动补零。
- **最新Release构建成功：`round8-integrated-build-7.log`。集中基础回归84/84，26.11秒：`round8-integrated-regression-4.log`。** 先前71/84、81/84、84/84（26.26秒）为排错历史，不复用为当前结果。这84项包含原有GUI夹具、图距离和栅格元数据回归，但不包含本批整轮真实世界窗口。
- **最新真实世界启动失败：exit=1，7.72秒，尚无本批可验收窗口及保存续跑证据。** `round8-integrated-startup-2.log` 仍在 `technology/aircraft technology.txt:55` 的嵌套 `OR` 静态字段停止；现有绑定也无法保留同层重复OR。`ArtilleryTechnologies.txt:112` 缺等号与通用嵌套绑定扩展两项仍待用户确认。没有删条件、覆盖重复条件或把失败来源当成空科技；旧PID34796未重开冒充本批窗口。
- 当前仍缺：军品有效输入／实际法律修正／预备役／改编与组合项目；科技重复嵌套静态绑定、66个历史键对应的缺失定义及国家效果；补给产出分省、指挥修正、载运消费和简化模式；船队有效吞吐、选池与维护；空运和完整战略战生命周期。分别属于本轮原有工程，**没有移交、注销或宣布完成**。详见 `Project-Dillen/docs/round8/` 的记录；接口已声明不替代真实运行验收。
- 逆向补证已经查明预备役因子、改编旧兵力占比与两次截断抵扣、破交机会／护航参数、首都邻省无限吞吐标记以及补给／燃油分省产出来源。它们不再标为“规则未知”，但部分尚未接线。船队还存在首都区域选池、建港后所需船数刷新、有效港口吞吐和故障隔离等真实实现问题；当前吞吐门禁仍拒绝，不以护航分配数字冒称破交完成。调试细节见debug §4.74。

### 历史入口：第七轮收尾授权与第八轮初始归属

用户本次要求“未完成项目评估后，若能收尾则收尾，不能收尾的分类提交后续轮次，然后开始第八轮”。这替代此前“全部余项仍归第七轮、不移交”的限制；只封存已实现并验收的范围，不把移交当作完成。

| 功能 | 评估与去向 | 完成门禁 |
| --- | --- | --- |
| 同省双师陆战、暂存伤害、显式撤离、有效 Modifier 汇总、外交权限、显式邻接与海峡封锁 | 第七轮调整范围封存；复用已有世界及通用能力 | 集中回归、真实世界联合窗口与重载；此前 84/84 仅作历史证据 |
| 港口海域连接、舰队运力与载运关系、登离船、海空移动／运输、补给燃料 | 第八轮运输与补给；不是小修，必须建真实生命周期 | 路线、容量、载荷、通行失效与保存续跑；不得猜测港口海域或补缺失库存 |
| 自动退路评分／无路结算、敌境行动、多编制正面／预备队、海空战斗 | 第九轮部队任务与操作，先消费第八轮运输／补给接口，再集成已有陆战 | 原参考退路规则、战斗入口到撤退／消灭和控制权后果；不以现有手动撤离代替 |
| 特殊单位／叛军准入、split_troops、人物作用与占领 | 第九轮；普通通行与外交历史不重做 | 资格有显式依据；人员、编制、领土引用随变更同笔维护 |
| 流亡、附庸、离战、完整外交与 conquer 原链 | 第十轮 | 完整原链严格绑定，不以现有关系操作冒充机制闭合 |
| 军事 AI、完整操作界面、天气／动态地图 | 分别第十一、十二、十三轮 | 消费已接真实机制；第十四／十五轮不兜底尚缺核心玩法 |

第八轮仍保留原定补给、建设、科技、运输及战略战范围。首个实现入口是复用第四轮生产队列，补齐省份目标、完工落地与保存续跑；不另建生产世界、GUI 或 Kernel 建筑分支。其余项目保持第八轮进行中，未缩减或宣称完成。

### 本批实现与集中验收

- 新增原生声明 `queue_building_at = { province = <省份ID> building = <建筑键> }`，复用既有有序生产 List、稳定项目 ID 与每日 IC 投入；每次一层，项目保存类型化省份引用，不另建建筑等级缓存。当前声明支持 air_base、land_fort、anti_air、radar_station、industry、infra；港口与特殊建筑前置未闭合，拒绝而不按名称猜测。
- 入队核对本国所有权与控制权、陆省、有效成本／工期，以及“当前等级＋已排队层数”上限。每日投入前重新核对资格；按本次用户确认，失去所有权或控制权时保留项目、进度并暂停，恢复后继续。容量耗尽也保留阻塞项目；原有流亡状态清队列规则不在本批改写。
- 完工在同一事务内更新 `dillen.map.buildings.levels` 并记录 `installed`，省份查询、地图会话与存档仍读这一份权威状态；重复日更新不能再次安装。历史超限等级不裁剪。旧无目标 `queue_building` 仍只是原队列／完成记录，不冒称已部署。
- 参考 `phase_08/construction_deployment.txt` 的00544EF0（已建＋排队容量）、00485BD0（完工加一级与移除），并核对 `phase_15/open_items_final.tsv` 的P08-10／12已闭合及P08-11／13未闭合状态。未将未知特殊建筑槽、单位项目系数或港口海域推断成实现；当前基础成本／工期沿用第四轮，实践折扣／完成经验、科技权限、批量层数合并、军事部署／运输船生产仍是第八轮欠项。
- **本批 Release 构建通过（9.85秒），集中回归84/84（25.11秒）。** 证据 `Project-Dillen/build-render/round8-construction-build.log`、`round8-construction-regression.log`；不沿用旧轮数字。开发中出现的对象表达式文法错误已修正，失败批次不计为通过。
- **真实世界联合窗口 PASS，约271秒（启动至最终 framebuffer 时间）。** `--round8-construction-smoke --keep-smoke-window` 先通过第七轮外交、真实海峡封锁与陆战／显式撤离专项，再验证建设资格／排队容量、失败整笔回滚、投入中重载、失控暂停／恢复、完工只执行一次及字节一致续跑。最终证据 `round8-construction-window.log`／`round8-construction-error.log`（后者为空）。这是本批二进制和内容的新结果，不是复用第七轮旧日志。
- 实际样本为 **CHI 的5708省，land_fort由0升至2**；两个有独立身份的项目退出生产队列，完成记录均为 installed，建筑只写权威省份字段。库存10000及临近完工179.5天进度是明确测试注入；没有冒称自然等待180天。保留窗口的世界为1936.1.2／tick24，含这些明示测试状态；第七轮外交／战斗 fixture 已先恢复。
- 两张不同实际 GL 画面（省份查询 `round8-construction.bmp`、国家队列 `round8-construction-country.bmp`）及 HWND 截图 `round8-construction-visible.png` 均已查看。窗口 **PID34796，Dillen Round 8 - Province Construction Checkpoint，Visible=True／Responding=True**，保留可交互；不是仍运行进程的 exit=0。按 `~` 后可输入 `province 5708` 或 `economy CHI` 核对；新开局会放弃测试状态。
- **结论：第七轮调整范围收尾，第八轮完成首条定点建设通路、仍在进行中。** 没有修改 Kernel、渲染／GUI几何、原始GBK内容或逆向目录，没有 Git 提交。当前生产仍使用基础成本／工期，不将此验收冒称完整建造、科技、补给或可玩整轮；内容指纹变更，不承诺旧批次存档直接兼容。技术排错见 debug §4.73。

### 第八轮仍待完成（不移交或注销）

本小节是上一批定点建设 checkpoint 的历史缺口列表；本批已推进的选择器、实践与港口数据及仍存缺口，以上方“整轮集成检查”为准，不把历史2个科技选择器／5个知识键当作当前数量。

- 建设：实践折扣／完成经验、科技建造权限、批次／层数合并、特殊建筑、军事项目载荷与完成部署；当前是基础定点建设通路。
- 科技：现有真实 Definition 选择器仅 militia_smallarms／cavalry_smallarms，知识历史映射只有5个键；需按原生资料扩展并泛化读取、完成效果与单位部件更新，不能把已有科研队列算作全部科技接线。
- 补给／运输：港口海域权威连接、舰队容量与载荷、登离船、海空任务、补给／燃料网络及运输船队生产。继续复用现有图、距离、世界库存和编制，不另造地图几何或国家资源副本。
- 战略战：保留第八轮原定范围及逆向中真实未闭合参数；涉及新的风险契约时再问，不用默认常数掩盖缺口。海空战斗结算归第九轮任务集成，但第八轮运输和状态接口不能省略。

## 第七轮：陆战、修正与通行基础（2026-11-15，调整范围封存）

本节旧条目按时间保留。最新范围及移交以上述 2026-11-15 授权表为准；下文历史“不移交／不封存”不再代表当前安排。


### 本轮顺序与边界

1. 核对第五至七轮逆向更正、现有字段与通用表达式能力；只补实际执行必需的通用缺口。
2. 接陆战资格／参战状态、逐小时射击与待结算损失、撤退／消灭及领土后果；所有权与控制权不能混用。
3. 接海空战斗结算，再将已具备的 Modifier 贡献与经济／战斗读取贯通；不重建 Modifier 实例和到期系统。
4. 集中验证事务失败回滚、RNG 与存档续跑、查询／窗口一致性；用真实统一世界窗口验收并记录本轮实测结果。

海空移动／任务运输仍归第八轮，分兵／人物作用归第九轮，完整外交及 conquer 接线归第十轮，军事 AI 归第十一轮；本次不提前实现这些生产机制。缺失输入必须有显式契约，不能暗设“满补给／无天气／无将领影响”。

### 启动核对

- 已有编制、位置、战争关系、动态身份、整数遍历／抽样及两位小数运行字段；尚无权威战斗状态机。不能将现有行军命令或原始 OOB 值当作战斗实现。
- 参考更正：失败阈值比较的是一方总兵力而非兵力比；陆军伤害与舰船／机翼伤害的落地比例不同；开火先累积待结算量，不能逐发直接写回而改变双方时序。定位 `phase_07/land_units.txt` 第二节、`phase_06/naval_air_combat.txt` 共用框架及 `phase_05/combat.txt`。
- 同一类国家修正先求和；不同战斗修正按声明顺序相乘，不能统一改成加法。舰船交战射程字段是 distance，不是战略 range；原始 defines 中装甲优势组织度骰面为 4.5，不能凭经验改成整数。
- 用户已批准两个通用扩展：显式 floor 向下取整（检查溢出），以及 Scope 表达式聚合并由 Query 复用；不另建 Modifier 缓存或变更其保存格式。另批准内容声明基础战斗配置：未接入时补给满足率为 1，其余未接修正为 0，查询标明配置来源，已有历史值与 Modifier 仍参与。
- 本批构建前核对并正常关闭第六轮窗口 74332；窗口管理不再逐次询问。以下均为本批源码／二进制实测，不借用第六轮数字。

### 本批实现与测试报告

- 通用 `floor` 返回 Integer，正负小数均向下取整，整数保持原值，非有限值及溢出拒绝；不能先做定点舍入再 floor（例如 2.99999→2、-0.00001→-1）。没有改变世界字段的两位小数存储契约。
- `aggregate = { scope = { ... } reduce = sum/count/min/max/require_one value = ... missing = fault/skip }` 复用 Scope、过滤、命名上下文、预算和事务内读取。count 不写 value；空 sum/count 为 0，空 min/max/require_one 为 Empty；require_one 保留类型且拒绝多个值。skip 只跳过 Missing/Empty，不掩盖类型错误或 Fault。
- Query 新增显式 `result = expression`，使用同一解析／解析后 IR／执行器，不另写聚合器；表达式自身组织 Scope，拒绝同时混用外层 scope 或字段终点。嵌套参数替换独立复制聚合节点，静态依赖进入冻结闭包，查询仍携带声明位置并影响 Presentation 指纹。
- 原有永久／计时 Modifier 直接读取有效实例和原生 `common/event_modifiers.txt` 定义；查询按 expires_units >= 当前时间判断有效，与既有到期规则一致。日更新已使用 global_ic（结果下限 1）及省份基础资源的 global_resources（倍率下限 0），国家基础 IC 配套资源不乘省份修正；没有添加第二份修正缓存或重做到期存储。
- 显式基础配置位于 `common/static/definitions/combat_base.dstatic`。`modifiers <tag>` 和 `combat_profile <叶节点ID>` 使用 `.dasset` 表达式查询；后者读取既有兵力／组织度及兵种资料、国家 soft_attack／hard_attack 修正，缺失项目显示 UNAVAILABLE。它们是读取通路，不是完整攻防公式或战斗入口。
- **Release 构建通过**：`Project-Dillen/build-render/round7-final-build.log`。本批同一集中集合 **84/84，30.87 秒**：`round7-final-regression.log`；新增取整／嵌套聚合／预算／缺失语义／事务内读取与回滚／Query 文法及指纹检查进入现有回归，没有新增逐字段探针。单独开发期 4/4 是这 84 项的子集，不重复计数。
- **真实世界读取窗口验收退出 0，100.82 秒**：`--world 1936.1.1 --subject CHI --round7-readings-smoke`，日志 `round7-final-window.log`、`round7-final-timing.log`。真实 CHI 基础 IC=21；原生 Modifier +0.08／+0.05 后第一天 IC=23.73；有效期边界仍有 +0.13，第25小时剩 +0.08，移除后为0。资源增产、实际叶节点攻击资料、只读世界不变、保存重载后相同续跑字节全部通过，结束前恢复测试初态。
- 两张实际 SDL/OpenGL 截图 `round7-readings.bmp`／`round7-readings-map.bmp` 已查看；本次两张均为球面地图／权威查询视图，不冒称战斗或新 Event 几何验收。原生 GUI 交互仍由本批 `event_interactive_check` 覆盖。内容指纹变化，不承诺旧内容版本存档迁移；未修改原始 GBK、地图渲染或逆向文件，未提交 Git。
- 新正常交互窗口 **PID 69264** 已核对路径，标题 **Dillen Round 7 - Modifier Readings (Combat Pending)**，Visible=True／Responding=True；目标 HWND 截图 `round7-visible.png` 已查看，球形地图与原生 Event 同窗。按 `~` 输入 `modifiers CHI` 或 `combat_profile 27336832554240718`；完整测试步骤见 `Project-Dillen/demo/event_test/README.md` 第七轮段落。新窗是独立初始会话，不是旧窗口状态迁移。

以上是 11 月 11 日的读取增量记录，不是本次战斗验收，也不是整轮完成。

### 2026-11-15 陆战增量与收尾核对（整轮仍未完成）

- 战斗实体、参与关系、每小时状态与独立 RNG 流由原生内容声明创建；首版入口严格限定为同省、正在交战的两国各一个受支持的陆军师，不把测试共址布置当作敌境行军。源头为 `units/native/combat.dsource`、`country/mechanisms/algorithms/combat.dalgorithm`、`common/static/definitions/combat_base.dstatic`，本次没有增加 Kernel 战斗分支。
- 按逆向第五至七轮更正接随机取整射击数、防御点、装甲和兵力比例、双方开火及暂存伤害；双方射击后统一扣减，四小时后检查总兵力／平均组织度。已定义的国家 soft_attack／hard_attack Modifier、历史经验、不满度和显式基础配置参与计算。规则是 Dillen 内容声明，不声称与参考程序逐位等价。
- 交战单位不能再参战、停止行军或改隶，向参战编制插入成员也被拒绝；资格失效、单位消失或停战在下一次战斗更新时解除锁定。撤离命令只接受败方的显式本国相邻陆省目的地，沿已有权威距离／速度移动，不瞬移；败方撤离或零兵力清理后结束。控制权仅在条件满足时改变，绝不将占领写成所有权转移。
- `combat_demo` **显式修改测试编制位置和两个出口省的控制权**，沿用真实兵种、数值、战争和地图邻接；不是自然开局的历史战斗。正式 `engage`／`retreat` 命令不做这些测试注入。验收结束恢复初始世界；正常新窗口不自动执行 fixture。
- **本批 Release 构建通过，集中回归 84/84，27.94 秒**：`build-render/round7-combat-build.log`／`round7-combat-regression.log`。这是本次二进制的结果，不引用 11 月 11 日读取基线；没有新增逐字段探针。
- **真实世界窗口专项退出 0，236.47 秒**：`--world 1936.1.1 --subject CHI --round7-combat-smoke`，证据 `round7-combat-final-window.log`／`round7-combat-final-timing.log`。真实编制样本攻方 `105315751858545903`、守方 `833975463224391`，战斗 `1518299093920627469`；自然结果为第 4 小时守军被歼灭、7 次命中、双方合计兵力损失 25.96。错误 actor／重复参战／停止／改隶拒绝、停战取消、参战实体消失清理、RNG 与自然战果字节一致重载均通过。
- 自然歼灭不是撤离：专项另恢复开战存档，**显式注入败方待撤离状态**，独立验证显式撤离命令、错误 actor 整笔拒绝、不瞬移、27 小时到达、参战关系释放、所有权不变与保存续跑一致。该段不计为另一场自然战斗；原始编制数值未被补满，原文未修改。最终全部测试恢复初始世界。
- 实际 SDL/OpenGL 读回 `round7-combat.bmp`／`round7-combat-map.bmp` 已查看；这是同一权威世界的球形地图／查询窗口，不是新增战斗图标或全军事界面。常规人工窗口 **PID17784** 已另开，标题 **Dillen Round 7 - Land Encounter Checkpoint**，Visible=True／Responding=True，目标 HWND 截图 `round7-combat-visible.png` 已查看；不自动注入战斗。操作见 `Project-Dillen/demo/event_test/README.md` 的陆战测试段。

**未闭合项仍归第七轮，不移交：** 用户已否决“仅本国邻省、最近距离”的自动撤退简化，要求先补齐参考规则所需的通行依赖；敌境进攻／占领推进、完整多编制正面与预备队、海空战斗结算尚未实现。不以同省双师测试冒充完整军事玩法，不封存第七轮。

### 2026-11-15 通行依赖接线（接续陆战，非自动撤退完成）

- 接入 `history/diplomacy/Alliances.txt` 与 `PuppetStates.txt` 的静态区间、指定日期同盟／附庸关系和原文 Definition 引用。国家仍由已有登记创建，不通过历史关系造国家；重复同盟幂等，附庸的多父／环严格拒绝。历史结束日期只参与开局选择，不成为游玩期间的自动解约命令。
- 日期边界再次核对现存导出：`005F1F40` 在起、止日期分别建立正向／反向条目，`005F47C0` 向前应用 `(from,to]`，`005F3110` 对反向条目翻转应用标志；因此起日有效、止日已撤销。这是该参考版本的静态证据，不声称本轮做了进程实测，也不依赖猜测或新的逆向报告。
- 解析器只增加可声明的复合静态身份、`ymd_dots` 正整数三元组字段读取；开局时钟在通用初始化程序前就绪。外交关系、日期筛选、初始化来源及通行组合全部在 Dillen-Game 声明，Kernel 未添加国家／部队分支。
- 本批接通单向军事通行权、同盟、同一阵营、直接宗主／附庸／同宗主及同一战争同侧关系；已有非敌境陆路命令、显式撤离与每小时目的地重验读取这些状态。`access <授予国> <获准国> yes|no` 是测试命令，不代表外交谈判、花费或 AI 已实现。
- 按用户授权，仅补入实际 OOB 引用而缺失的 10 份海军定义；均选中 `hoi3/tfh/units`，无需回退基础目录，未覆盖任何现存 Dillen 定义。补齐 transport、两栖字段及 can_be_pride 的静态 Schema；不是接通登陆、运输或海战公式。新副本与参考源逐字符核对（仅忽略换行形式），原参考文件不动。
- **最终 Release 构建通过；集中回归 84/84，30.35 秒**，证据 `Project-Dillen/build-render/round7-passage-build.log`、`round7-passage-regression.log`。新增断言合入已有测试，不新增逐字段探针。
- **最终真实世界联合专项通过并留窗**：`--world 1936.1.1 --subject CHI --round7-combat-smoke --keep-smoke-window`，启动至 PASS 检出约 189 秒（含监测间隔）。证据 `round7-passage-final-window.log`，`round7-passage-final-error.log` 为空；留窗模式不声称进程已经退出 0。核对同盟／附庸历史、来源、单向授权与反向拒绝、重复授权不改世界、阵营／附庸家族／共同参战、撤权中止、两支各 0.6 敌军的合计兵力拦截，以及字节一致续跑和初态恢复。
- 后续既有陆战专项也通过：自然战果 4 小时、7 命中、总兵力损失 25.96；独立显式败退 fixture 27 小时到达，错误主体／重复参战／改隶拒绝、停战和实体消失清理、RNG／存档一致继续通过。自动退路仍未实现，不能用这次显式撤离验收替代。
- 两张实际 GL 读回和人工 HWND 截图已查看：`round7-combat.bmp`、`round7-combat-map.bmp`、`round7-passage-visible.png`。同一测试窗口 **PID20812** 保留，Visible=True／Responding=True；已恢复 1936.1.1、tick=0 的开局世界，未保留外交或战斗 fixture。查询卡可见当前同盟／通行与 `diplomacy/alliances.txt:119` 来源。旧 `round7-passage-world.log`／`round7-passage-timing.log` 是中间调试记录，不作为最终验收。

**仍需完成的通行依赖：** 参考规则中的所有者／控制者组合及特殊通行资格、海峡／运河封锁、港口海域连接、舰队可用运力与已载部队、登船／离船及运输状态变化。自动退路邻接评分、无合法退路结算必须在这些依赖闭合后接入，不能偷换为最近邻或把缺失海军资料当作零运力。本批没有宣称“全部通行依赖”或第七轮完成；没有改地图几何、GUI/GFX 布局或逆向目录。

### 2026-11-15 邻接与封锁收尾增量（整轮仍未完成）

- 查明原有行军只遍历栅格接壤关系，漏掉 `adjacencies.csv` 中的海峡等显式连接。寻路、显式撤离和逐小时目的地重验现直接使用既有 Scope 的 `types = { dillen.map.borders dillen.map.connection }`，由通用执行器去重、稳定排序。没有复制一张可变导航图，也没有修改栅格、中心坐标或渲染几何；边距离仍取既有权威度量。
- 核对参考 `0048E520`：river→2、sea→1、impassable→3，未识别类型仍为0；其中 `015BE2E8` 的字节确认是 `sea`。与 `005A2600` 联合确认封锁针对 type=1 且有 through 的连接，而不是凡是邻接都封锁。through 为海域时检查敌方非撤退、非空舰队；through 为陆省时检查敌方控制国。没有把所有权误作封锁控制权，也没有把原文 canal 标签自动当 sea。
- 已将上述封锁条件接入下令寻路、显式撤离及逐小时到达前重验。新增内容字段 `force.movement.withdrawing` 区别撤退与普通行军，显式撤离置位、到达／停止／普通新命令清除；不会仅因舰队“正在移动”就取消封锁。**海军航行和自动退海仍未实现**，陆省 through 分支的原生海军整段运行验收也仍待这些入口；本次实际海峡专项验证的是陆军跨海峡遇敌舰封锁。
- 补入 `004EFA50` 中“控制国不授予通行，但所有国友好且所有国与控制国不交战”的分支，供出发门禁、路径、逐小时重验及显式撤离共用。普通行军的敌对控制国门禁保留；这不是完整的敌境进攻、无主地／叛军／特殊单位通行实现。
- CSV 河流连接的 through 原本为空，不能直接把所有单元格强制转成数值或补0。现以可选 Integer 和显式 `empty = omit` 读取：只省略真正空的标量，非空非法数值、空格、空块和严格重复仍拒绝；原 CSV 不改。通用解析回归并入已有测试，Kernel 没有添加国家、海峡或部队分支。
- **本批最终 Release 构建通过；集中回归 84/84，32.83 秒。** 证据 `Project-Dillen/build-render/round7-crossings-build.log`、`round7-crossings-regression.log`。这是修改后的二进制与声明，不沿用上批结果；开发中的失败／中止不计通过。
- **最终真实世界联合专项 PASS 并保留同窗，约 269 秒（含监测间隔）**：`--world 1936.1.1 --subject CHI --round7-combat-smoke --keep-smoke-window`。证据 `round7-crossings-final-window.log`／`round7-crossings-final-error.log`，后者为空。依次核对历史外交和权限、所有者／控制者分离、真实 1434↔1435 经10518的非栅格连接、敌舰拒绝、友舰／撤退舰／空舰队豁免、途中新增封锁阻断、失败回滚、字节一致重载，再运行既有陆战／显式撤离专项。
- 海峡 fixture 临时改变编制位置、控制权、舰队归属／撤退标志，并隔离起点的其他路线，以免测试通过绕路掩盖封锁；它不是1936年的自然军事行动。测试末尾恢复初始世界。实际 GL 读回 `round7-combat.bmp`／`round7-combat-map.bmp` 以及 HWND 截图 `round7-crossings-visible.png` 已查看（两份 GL 文件为同一查询画面，不算两个不同军事场景）；窗口 **PID42248** 可见且响应，保留给用户交互。它仍是同一权威世界的球形地图与原生 GUI，不是新海战界面。

**收尾结论：本批路径／通行增量已验收，第七轮未完成，不封存整轮。** 港口海域连接、舰队运力与已载部队、登离船／运输生命周期、其余省份准入例外仍未闭合；自动退路评分与无路结算不能越过这些依赖。敌境推进、多编制正面／预备队和海空战斗结算仍归第七轮，未移交。未改原始文本编码、地图渲染、GUI/GFX 布局或逆向目录；内容指纹已有变化，不承诺旧批次存档兼容；未提交 Git。

## 第六轮：本土行军与编制基础（2026-11-11，按调整范围已封存）

### 收尾范围与后续归属（本次最新授权）

用户明确选择“封存已实现部分，余项按功能安排后续轮次”。这替代此前“所有军事／外交事项均留第六轮、不得移交”的进度限制；**不是将缺失玩法算作已完成，也不是启动第七轮**。当前可封存的是有真实测试的初始化、图查询、同源距离、本土行军、停止／改道与保存续跑。

| 功能 | 当前事实／规模 | 后续归属与完成门禁 |
| --- | --- | --- |
| 军事基础、权威距离、本土行军 | 已实现；本次只修收尾边界并集中验收 | **第六轮封存范围**：错误主体／未知兵种严格拒绝，途中失权或无效速度 blocked，整树到达与保存续跑一致 |
| 陆战、敌境行动、损失／撤退／消灭、战后领土；海空战斗结算 | 尚无连续战斗状态与结算，属大型领域工作，不是几个关键词 | **第七轮**先建战斗状态／结算，再接修正汇总；复用第六轮本土移动，海空任务入口由第八轮集成。战后控制／所有权／active 与编制引用随结算同笔维护；缺前置不得放行 |
| 海空移动、任务／运输与补给 | 当前 move 明确仅本国控制陆地，没有其他通行许可 | **第八轮**与运输／补给／部署一起实现，接第七轮战斗接口；验收到达、任务交战、补给消费和保存续跑，不重写陆上图查询 |
| split_troops 与相关人员／编制变更 | 只有图、抽样和人力状态，尚无筛选／分配／移交规则 | **第九轮**与部队／人物操作接线；抽样、双方人力、归属、父子与任职引用同笔一致，失败恢复 RNG；不把即时引用清理留到其他轮次 |
| 外交区间历史、流亡／附庸／附庸离战联动；通行、阵营漂移、贸易／租借执行 | 基础战争／同盟命令及政府／阵营初值已存在，不等于完整外交；原第六轮参考领域不能漏项 | **第十轮前置**先装载历史并完成领域机制，再接 conquer；不能仅置 exile 或加附庸关系冒充完整结算。资源结算／运输消费第七／八轮接口，外交 AI 决策归第十一轮；缺失初值仍待实际工作轮处理 |
| 原生军事 AI、自动选择及调度策略 | 尚未实现，不能将确定性 tick 当 AI | **第十一轮**与政策／自主 AI 统一完成，消费第七至十轮真实命令；海空轮换和目标评分不得空操作 |

参考仍按总索引定位：移动／陆战 `phase_05`，海空／外交／军事 AI `phase_06`，细节更正 `phase_07`，运输 `phase_08`，部队命令／人物 `phase_09`，脚本入口 `phase_10`，政策调用 `phase_11`；以第十五轮总结及 `open_items_final.tsv` 核对已闭合和未闭合项。逆向证据不等于 Dillen 已实现，参考实现中的异常不自动照搬。第十二／十三轮只接界面／动态表现，第十四／十五轮不充当欠缺核心玩法的兜底桶。

### 本次收尾修改与验收

- 内容声明拒绝量化后非正行军速度；运行中的零／负速度订单转 blocked、保留路线而不移动，防止永久 moving。没有擅加最低速度或军事 Kernel 分支。
- 原 `--round6-smoke` 集中覆盖以上边界、原有真实行军／重载，并重验延期分兵／流亡／附庸／未冻结 conquer 调用整笔拒绝；不是新增逐业务探针。
- 控制台 `help` 补全 subtree／move／halt／tick，并明确本土行军限制；测试窗口标题改为 Domestic Movement Checkpoint。原生 GUI 几何、球面渲染与逆向目录不动。
- **Release 测试窗增量构建通过，0 警告／0 错误，12.05 秒**：`Project-Dillen/build-render/round6-checkpoint-build.log`。旧窗口仍含用户交互状态，未强行关闭或重置；仅应用目标用独立 OutDir 输出到 `build-render/round6-checkpoint-bin/dillen_event_test.exe`，复用上一批已构建、此次未改动的库，不冒称本次全仓重新编译。
- **同一集中集合 84 项全部通过**：CTest **83/83，25.76 秒**（`round6-checkpoint-regression.log`）＋新版二进制 `--check` **1/1，9.79 秒**（`round6-checkpoint-interaction.log`／`round6-checkpoint-interaction-timing.log`）。原 CTest 的 event_interactive_check 指向被旧窗口占用的旧可执行文件，故本次明确排除后以新版同参数独立执行；不是把旧二进制通过算作新版通过，也不是两次计算同一个测试。
- 真实世界 `--world 1936.1.1 --subject CHI --round6-smoke` **退出码 0，344.26 秒**（`round6-checkpoint-window.log`／`round6-checkpoint-timing.log`）。1340 个单位初始化、动态装配不回血、途中重载、26 小时真实师级移动、同 tick 两边余量、停止／改道、错误 actor／缺兵种及零／负速度阻断全部通过；高速／无效值均是明确测试注入，结束前恢复。
- 延期分兵、流亡、附庸分别返回 effect_undefined；未冻结 `country_event = 1000140` 返回目标不在冻结规则集的诊断。每个测试前置合法 dissent 修改，失败后仍与原始存档字节一致，未出现部分提交或空操作放行。
- 本次 GPU 截图 `round6-checkpoint-event.bmp`／`round6-checkpoint-map.bmp` 已查看；独立正常交互窗口 **PID 74332**，标题 **Dillen Round 6 - Domestic Movement Checkpoint**，实际核对 **Visible=True、Responding=True**，HWND 截图 `round6-checkpoint-visible.png` 已查看。旧 PID 75156 保留原状态；新窗是全新开局，不是旧会话的无损迁移，不承诺跨内容指纹存档兼容。
- 新窗按 `~` 查看 `help`；原始开局样本可依次输入 `force 13302508363455051946`、`move 13302508363455051946 5400 CHI`、`tick 1`、`halt 13302508363455051946 CHI`。完整保存／重载步骤见 `Project-Dillen/demo/event_test/README.md` 的第六轮段落。
- 工作树 checkpoint：`Project-Dillen/NATIVE_INTEGRATION_CHECKPOINT.md` 最新一节；选定源码／声明、二进制、日志与截图 SHA-256 清单为 `build-render/round6-checkpoint-artifacts.json`，不是全工作树快照或 Git 提交。本次没有启动第七轮；下一轮从战斗结算与修正通路开始，不再误以为它们已在第六轮完成。

### 收尾前记录（保留当时进度）

下述“本轮”“下一项”“未移出第六轮”对应本次调整前的批次；最新范围与归属以上方移交表为准。

### 本批范围与实际交付

本轮继续遵守第五轮移交顺序：陆上移动／交战／损失／撤退／领土与分兵 → 外交历史及流亡／附庸／离战联动 → 海空与军事 AI。本批没有将这些未实现项移出第六轮，也不把基础查询验收写成战斗已经完成。

- 用户已批准必要的通用图查询：同一 Semantic IR 支持带节点上限、执行预算、去环和稳定顺序的可达集合／非负权最短路径；邻居 Scope、过滤与边代价由声明给出，支持双向读取只存一条的邻接边。路径保留行进顺序，不按 Entity ID 再排序；不可达为 Empty，非法代价／超预算严格拒绝，不返回半条路径。事务内读取新拓扑，失败不提交部分写入；Kernel 没有省份、部队或战争分支。
- 用户批准的基础初值已写入原生声明：缺 strength 取兵种 max_strength，缺 organisation 取 default_organisation，原文显式数值原样保留；未解析兵种和缺静态值仍保持未初始化。`dillen.force.military` 是运行时状态，原 `force.node.values` 保留 OOB 源数据。初始化标记防止重复装配／重载把受损单位恢复满值；科技／预备役／实际修正尚未接入。
- 开局初始化与 `load_oob` 使用同一原生初始化操作符；通用 `after_assembly` 在原装配事务内下降后续 Effect，而非装配成功后再另开初始化事务。新增的 Object 类型化 Reference 读取检查引用种类与类型，避免为读取兵种而复制类型目录或进行全表匹配。
- 接入国家历史 government、join_faction／leave_faction；阵营实体通过可编辑原生实体表声明，政府缺项不捏造。完整同盟／附庸区间历史和外交结算尚未完成。
- 真实存档核对暴露“可选字段缺失可创建、却不可保存”的不一致，现统一为：非 required 字段允许缺失值；类型化读取返回 Missing，required 字段仍拒绝缺失。没有以空字符串或零冒充未知初值。

### 移动距离方案（不另造几何）

先前询问中“没有中心”的前提不准确：已有 `presentation/geometry/province_centroids.cpp` 从同一索引栅格计算省份中心，东西方向使用圆周均值，已有接缝回归。本轮决定复用这项几何依据，而不是再引入一份省界、手填坐标表或单位球面的相机距离。

1. 权威移动度量使用地图逻辑单位，东西差取回绕后的最短差，南北差取原栅格差；几何中心只作边长度依据，是否连通仍由既有 borders／显式连接和内容通行条件决定。
2. 球形／平面切换、弯曲程度、缩放和窗口尺寸只改变显示，不改变路径长度与行军时间。没有依据时不乘地球半径或引入另一套公里比例尺。
3. 参考证据为第五轮 `units_movement_supply.txt` 的 `005C9340` 邻接距离、`005A12B0` 回绕坐标及 `005C9140` 速度缩放；现有 `common/defines.lua` 显式给出陆／海／空 0.08／0.5／0.3。0.08 已写入陆上行军声明，海空尚未接入；这些系数不是 Kernel 常数。参考版本的加权 A* 不保证最短路径，Dillen 通用查询采用可重松弛的确定性 Dijkstra。
4. **第二批已接权威中心坐标、受控制权约束的路径、逐小时进度及跨省到达。** 同源中心计算抽到中立地图导入模块，显示仍调用同一算法；导入产物冻结为两位小数的地图坐标，运行时使用既有定点运算，不调用渲染器或依赖相机。无像素／无有效圆周中心由 has_position 明确表示不可用；本次真实 14,187 个省份均有有效中心。离线生成仍使用现有三角函数，不声称各平台重新生成的浮点结果逐位相同；权威启动／重载消费已经冻结、纳入摘要的文本值。

### 第二批：权威度量与本土行军（本次）

- 行军命令、速度、通行限制、逐小时消耗及编制到达全部位于原生内容声明。命令使用真实 force 身份、目标省份和显式 actor；要求当前控制权而非所有权，当前只开放本国控制的相邻陆地，未知外交通行、海域／特殊跨海连接、敌境攻击均不放行。
- 已知陆上子单位取 maximum_speed 最小值，乘显式 0.08，沿既有小时 tick 前进。缺兵种／速度／有效兵力不编造可动状态。科技、燃料、地形与战斗速度修正没有冒充接入；按既定后续机制完成，而非在 Kernel 写分支。
- 下令不瞬移；途中保存路线、边内进度与状态。每小时可携带剩余进度经过多个路径节点，到达时整棵共址编制的 location 在同笔事务更新，不改国家归属、所有权、控制权或将领。分散部署的编制不能整树瞬移；现行命令不能重挂正在行军的单位／其后代到其他父节点。
- 每次进入省份重验实际控制权，失去通行权则 blocked，保留剩余路线，不强行进入。重新对当前单位下令可重设路线和进度；父编制行军期间，不允许子编制另发独立行军命令。未实现战斗不以移动命令代替。
- 通用 Scope 的 where 复用既有 AND／OR／NOT／量词，供图邻居权限查询，不添加军事 opcode；可达闭包可过滤，目标路径禁止后置过滤以免截断路径。错误、缺失、预算与事务回滚仍沿用统一语义。
- 测试窗口提供 `move <force_id> <province_id> <country_tag>`、`halt <force_id> <country_tag>`，沿用 `~` 控制台、`tick <小时数>`、`force <id>`、`save/load <path>`。省份面板显示冻结度量，部队面板显示行军状态／速度／边内进度／已跨边数及下一省份／边长；节点数值明确标为非编制汇总，不把师级容器没有兵种字段误作全师零兵力。球形地图及原生 GUI 布局不重做，单位图标与完整操作界面仍属既定后续轮次。
- 2026-11-11 补齐显式停止：只接受有效所属国 actor，清空路线、余量与边内进度，不移动单位、不修改兵力／组织度／归属；blocked 状态同样可停止。行军中重新下令会重置路径进度；父单位行军期间，子单位不能另发独立命令。均由原生声明执行，不增加 Kernel 军事分支。
- 缺兵种的 regiment／ship／wing 不能被当作无类型容器跳过；编制中的每个成员都必须有一致所属国。未知来源拒绝下令，拒绝时保持整笔状态不变。

### 上一批集中验收与交互窗口（2026-11-11，收尾前记录）

- Release 全量构建成功：`Project-Dillen/build-render/round6-orders-build.log`。同一集中集合重新执行 **84/84，32.55 秒**：`round6-orders-regression.log`，不是引用第一批结果。
- 真实世界 `--world 1936.1.1 --subject CHI --round6-smoke` **退出码 0，267.25 秒**：`round6-orders-window.log`／`round6-orders-timing.log`。本批还复验 1,340 个单位基础初始化、动态 OOB 装配、重复初始化不回血与字节一致重载。
- 正式编制样本：CHI 第166师，force ID **13302508363455051946**，从 **7447** 到 **5400**；声明速度 **0.24 地图单位／小时**，**26 小时**到达。验证途中存档重载后同样续跑、整树位置更新、错误 actor／行军中改隶拒绝、控制权改变停止，以及显式 halt／改道／停止后重载。
- 同 tick 跨 **2** 条真实邻接边使用明确标注的高速度测试注入，验证余量传递；缺兵种拒绝、控制权变化也用显式测试注入。它们不是原始开局数值，自动验收结束均恢复原始世界，不混进正常交互窗口。
- 最新 GPU 读回 `round6-movement.bmp`、`round6-movement-map.bmp` 与实际窗口 `round6-orders-interactive-visible.png` 已核对；正常交互窗口 **PID 75156，Visible=True、Responding=True**。没有重置该窗口中的用户交互状态。窗口仍保留旧调试页标题“ROUND 2 / COUNTRY AND PROVINCE”，不代表当前工程轮次。
- 中断前残留验收进程恢复后成功退出，但 `round6-movement-timing.log` 的 146,244 秒包含中断等待，不作为性能结果；以上 267.25 秒来自本次完整独立验收。同版本存档续跑通过，不声明跨内容指纹版本兼容。
- 手动测试：按 `~`，依次输入 `force 13302508363455051946`、`move 13302508363455051946 5400 CHI`、`tick 1`；可用 `halt 13302508363455051946 CHI` 停止。若你已移动或修改世界，先检查当前位置与控制权，不把该固定样本当所有状态均可用的作弊指令。

**下一项仍按第六轮原顺序推进陆战：** 交战资格与战斗状态 → 逐小时开火／损失 → 撤退／消灭与领土后果，随后分兵和外交执行。当前仅本土行军通路收拢，不声称陆战、外交或第六轮完成，不启动其他轮次。

### 第一批集中测试（保留当时记录）

- Release 全量构建通过：`Project-Dillen/build-render/round6-build-final.log`。
- 重新运行上一批相同 84 项集合：**84/84，28.01 秒**，`Project-Dillen/build-render/round6-regression-final.log`。新增检查放在既有 `semantic_query_scope_probe`、`semantic_object_probe`、`native_assembly_session_probe` 中，没有逐业务增加探针；覆盖加权路径、环／双向邻接、事务新拓扑、预算失败、类型化引用、可选缺失保存重载和装配后初始化。
- `--world 1936.1.1 --subject CHI --round6-foundations-smoke` **通过，退出码 0，219.04 秒**，日志 `Project-Dillen/build-render/round6-window-final.log`。使用真实历史、原生 Event 和同窗球形地图，核对政府／阵营、重复初始化不治疗、19A 运行时装配后同事务初始化、编制子树只读和保存重载字节一致；测试结束恢复初始世界。
- 实测 **1,340** 个有完整定义的单位：**262** 个保留显式 strength、**1,078** 个使用兵种 max_strength。本次开局选中记录没有显式 organisation（计数 **0**），不能把它写成已有真实原文覆盖样本；组织度使用已声明的 default_organisation。缺兵种／缺来源记录仍为显式缺口，不作零兵力。
- 本次实际 GPU 读回 `round6-foundations.bmp`、`round6-foundations-map.bmp` 已查看：原生 Event、球形地图与军事数值／来源同窗可见。面板原有“ROUND 2 / COUNTRY AND PROVINCE”是旧调试页标题，不代表当前轮次；原生 GUI 布局未改。正常交互窗另行重开，不保留验收注入的 0.25 兵力或新增编制。
- 控制台增加只读 `subtree <force_id>`；`forces CHI` 查身份，`force <id>` 查看兵力／组织度与来源。该入口是检查工具，不冒充移动或战斗命令。
- 新版正常交互窗 **PID 65472** 已打开，标题 `Dillen Round 6 - Military Integration In Progress`，实际核对 **Visible=True、Responding=True**，窗口截图 `Project-Dillen/build-render/round6-interactive-visible.png` 已查看。本次首次窗口显示前装载耗时仍较长，不把进程启动等同于窗口已经可见；未在本批扩做启动性能工程。

**仍未完成：** 敌境行军与陆战／损失／撤退／领土后果、split_troops、外交区间历史、流亡／附庸及离战联动、海空战斗与军事 AI。第六轮未完成、未建立完成 checkpoint；上述事项没有移出第六轮。本批只收拢已接通的度量和本土行军，不把这条通路称为完整军事玩法；没有提交 Git。

## 第五轮：事务与运行时装配基线（2026-11-09，按调整范围已封存）

### 收尾评估与移交（本次最新安排）

用户要求“评估剩余工程面，能收尾的收尾，不能收尾的按功能分类进相应轮次”。此确认替代此前“第五轮必须全部完成、不准移交”的进度限制。**收尾对象是已实现基线，不是原计划的完整玩法**；下方旧批次记录保留当时事实，不再代表当前归属。

结论：当前可以收尾的是装配和事务通路；剩余部分需要新的领域状态、命令、周期行为或跨系统集成，不是几处文法补丁。不能用“已有 RNG、Scope 或编制实体”推导“分兵／陆战已完成”，也不再在第五轮继续扩底座。

| 功能／规模判断 | 当前代码事实与收尾判断 | 归属与完成门禁 |
| --- | --- | --- |
| 运行时装配、基础事务、随机状态／收尾量小 | `instantiate_graph`、`instantiate_assembly`、整数遍历／抽样、显式 world 序号及 RNG 已实现；普通 OOB、动态战争、具名离战、双向同盟、命名移除旅、工业／不满度有真实世界测试 | **第五轮收尾**：集中复验成功／失败回滚、重复调用、保存重载与严格拒绝；不是军事生产或完整外交 |
| 陆上移动—战斗—撤退／大 | `units/native` 目前是类型资料和改隶命令，没有逐小时移动、交战与损失的连续机制；属于领域实现，不是补一个随机原语即可完成 | **第六轮前置**：移动资格与路径、交战／逐小时损失、撤退／消灭、领土后果、保存续跑；采用第五／七轮报告更正，后续数值修正归第七轮 |
| `split_troops`／中到大 | `events/source_layout.dsource` 尚无该 Effect；仅已具备抽样、人力初值和编制图，不具备筛选／转移／人员处理的业务声明 | **第六轮部队操作**：明确根主体与当前 Scope，按声明抽样转移，部队归属／层级／人员引用和人力在同笔事务保持一致；失败恢复 RNG 与全部关系 |
| 流亡、附庸、附庸离战与外交资料／大 | `form_government_in_exile`／`create_vassal` 未绑定；`end_war` 仅完成具名对象离战，未接附庸联动；主世界尚未装载同盟／附庸历史 | **第六轮外交执行**：装载真实关系与原链所需阵营／政府状态，完成即时结算和不变量；单纯翻转 exile 或加一条附庸边不算完成，日经济和人物数值作用分别归第七／八／九轮 |
| Modifier 与战斗／经济实际修正／大 | 已有实例、有效期和清理，不代表已影响伤害、产出或流亡／附庸相关计算 | **第七轮**：复用实例与到期，绑定实际公式，核对查询／UI／计算一致；不改第五轮 RNG 语义 |
| `load_oob` 中军事生产载荷／大 | 普通 19A 可反复装配；`CHC_Soviet_Support.txt` 的 12 个 `military_construction` 仍严格拒绝，不能当成现成部队或空树 | **第八轮**：按显式载荷入队、投入、完成、部署；重复装载、独立身份、失败回滚与重载；既有普通 OOB 装配不重做 |
| 人物作用、长期占领和任务／后续领域工程 | 现有任职／将领引用不等于能力、经验、任务和占领收益已经运行；这些不作为第五轮底座补丁 | **第九轮原范围**；跨国变更的引用合法性、所有权／控制权／active 必须在第六轮即时维护，不能推给第九轮兜底 |
| conquer 46 入口／76 事件／77 选项／跨系统集成量大 | 主世界未挂载八份闭包文件为正式执行集合；源文修正、option_id 和基础 war 命令不等于征服结算完成 | **第十轮**：复用第六／七／八轮及实际被调用的人物机制；补缺 Trigger（含阵营集合条件）和 Effect 声明后冻结原文闭包，验收吞并／流亡选项、角色传递、重验、原子修改与待选重载；不造替代事件链 |

第十一轮仍承担 AI 选择、调度策略等；第十二轮完成玩家操作入口，第十三轮接地图动态表现；这些是原计划，不因本次收尾额外扩大。第十四轮做覆盖审计，第十五轮做可玩验收，不接收上述核心实现作为无限期遗留项。

**推进依赖：** 第六轮先补陆战／部队，再外交即时结算，随后原定海空与军事 AI；第七轮处理实际修正，第八轮处理生产载荷，第九轮处理人物与长期占领，第十轮集成原文闭包。每项只设一个主责轮次，相关轮次只消费已提供的机制；本次不启动第六轮。

核对依据：只读 `CURRENT_INVESTIGATION.txt` 第五至十轮索引、`phase_15/world_construction_final_summary.txt` 第三节领域 3/4/5/7/9、`open_items_final.tsv` 的 P03-01/P03-02/P05-02/P05-25 及 `_ghidra/README.txt`。这些逆向条目已闭合，说明有参考可用，不代表 Dillen 实现闭合；不把早期报告的未闭合状态当作最新结论，也不启动新的逆向。

### 本次收尾验收

仅增加已有 `--round5-smoke` 内的延期业务拒绝检查，更新测试窗标题／完成提示，整理上述规划和 checkpoint；不改 Kernel、Gameplay 机制声明、GUI 几何、地图渲染、历史原文或逆向目录。

- 本批 Release 全量构建通过；原集中回归集合重新运行 **84/84、28.89 秒**。日志为 `Project-Dillen/build-render/round5-checkpoint-build-final.log`、`round5-checkpoint-regression.log`，不是沿用前批数字。
- 真实世界 `--world 1936.1.1 --subject CHI --round5-smoke` **通过，退出码 0、344.95 秒**，日志 `Project-Dillen/build-render/round5-checkpoint-window.log`。同一启动世界内集中复核默认初值、随机进度、动态战争／离战／同盟、重复 OOB 装配、具名移除旅、工业、原子回滚及保存重载；没有逐字段新建探针。
- 新增检查确认 `split_troops`、`form_government_in_exile`、`create_vassal` 和未冻结的 `country_event = 1000140` 明确拒绝；它们前面的合法 `dissent = 1` 也不提交，保存结果与基线相同。延期不等于允许空操作或部分执行。
- 本次 GPU 帧缓冲 `round5-assembly.bmp`、`round5-assembly-map.bmp` 已查看，原生 Event、球形地图和同一个权威世界可见；提示明确为事务／装配 checkpoint，不宣称陆战或 conquer 完成。旧窗口 PID 62540 已正常关闭；正常交互窗口另开，不执行验收注入。
- 新版正常窗口 **PID 61292** 已打开并核对 **Visible=True、Responding=True**；实际 HWND 截图 `Project-Dillen/build-render/round5-checkpoint-visible.png` 已查看。标题为 `Dillen Round 5 - Transaction / Assembly Checkpoint`；点击右侧 `Close event / show authoritative map` 可返回地图，`~` 呼出控制台，可用 `country CHI`、`save round5.save`、`load round5.save` 复核同一会话。
- 选定源码／声明、可执行文件、日志及截图 SHA-256 记录在 `Project-Dillen/build-render/round5-checkpoint-artifacts.json`；这是工作树产物记录，不是全仓库摘要或 Git checkpoint。
- 第五轮仅按调整后范围封存，尚未开始第六轮，也未创建 Git 提交或标签。后续每项主责及完成门槛见本节上方移交表。

### 原第五轮工作顺序与边界（历史范围，现按上表拆分）

1. 承接第四轮的 conquer 原文闭包：46 个入口、76 个事件、77 个选项，保留动态 FROM／THIS、完整条件和效果顺序，不以替代结算冒充完成。
2. 补齐原链实际需要的战争、领土结算、流亡、附庸／同盟、分兵与 OOB 依赖；然后接陆上移动、交战、损失、撤退与领土后果。
3. 将逆向第五轮 A–J 逐项标出本轮接入／既有能力／后续轮次；不提前展开海空、军事 AI、完整修正与补给、天气纹理或界面重做。
4. 复用统一会话及球形地图窗口集中验收，核对失败回滚、保存重载和续跑；实际结果在本节记录，不沿用第四轮结果。

依据为 `CURRENT_INVESTIGATION.txt` 第五轮入口、最终总结及遗留表，采用第七／十轮相关更正；逆向目录只读。机制由原生内容声明承担，Kernel 不识别国家、事件 ID 或战争词条。

用户允许从自用 hoi3 目录仅补入缺失兵种定义，不覆盖已有 Dillen 文件。本轮直接依赖包括 cavalry_brigade、militia_brigade；使用 TFH 有效覆盖文件，记录来源，不创建新的运行时兼容层。

### 调整前验收状态（历史）

此前完整第五轮尚未完成，因此当时不能进入第六轮。现在按本次授权只收尾已实现基线；完整玩法的欠项和新归属见上表，不更改旧测试结论。

### 2026-11-09 通用抽样与明确初值（前批记录）

- 已获用户授权并补齐 `sample_integer`：表达式决定 Integer 上限，结果绑定为局部值；使用现有持久化 RNG、无偏拒绝采样和执行预算，后续失败整笔回滚。普通 Algorithm、显式事务内读取 Algorithm、交互事务共用实现；没有 Kernel 战斗分支或新的存档格式。
- 新世界按内容初始化声明创建 `dillen.events.effects`，seed 显式为 0；重载保留原 draw count，不重新播种。原生 `random_list` 使用该流，不再因主世界未登记 RNG 而拒绝。
- 用户另确认：人力和不满度采用显式默认 **0**，历史有值则覆盖。默认位于 `country/contracts/components/stockpiles.dcomponent`、`sentiment.dcomponent`；国家挂接 sentiment，`history/countries/source_layout.dsource` 补 dissent 映射。仅这两项改变此前缺项策略，money／energy 等其他资源不补值。国家检查面板显示当前 dissent。
- 参考只读 `009BB3A0`／`005D5C90` 分兵实现及 `004C8A40` 构造；构造清零不等同于完整开局初始化，新默认是用户明确批准的 Dillen 规则。分兵、射击和伤害规则并未因此自动完成。
- Release 集中构建通过；相同 84 项集合重新执行 **84/84，23.48 秒**，日志 `round5-rng-build-final.log`、`round5-rng-regression-final.log`。在既有测试中验证动态大上限、拒绝采样、缺流／非法上限、词法可见性、预算／后续失败回滚、算法隔离、存档续跑和计数耗尽；没有新增逐业务探针。
- 实际 `--world 1936.1.1 --subject CHI --round5-smoke` **通过，退出码 0，222.52 秒**；日志 `round5-rng-window-final.log`。同一世界内验证人力／不满度默认、dissent 原样增减、其他缺项不补、原生随机分支／失败不耗 RNG、保存重载续跑，以及此前战争／同盟／编制／工业事务；测试结束恢复初始世界。
- 本次生成的 `round5-assembly.bmp`、`round5-assembly-map.bmp` 已查看：球形地图、原生 Event 和国家状态同窗可见。旧 PID 66392 已关闭，不作为当前窗口。
- 新版正常交互窗口 **PID 62540** 已打开，核对 **Visible=True／Responding=True**，实际截图 `round5-rng-visible.png` 已查看。按 `~` 可输入 `country CHI`、`effect CHI dissent = -5`、`effect CHI random_list = { 1 = { neutrality = 1 } 3 = { neutrality = 2 } }`、`save round5.save`／`load round5.save`；`close` 关闭事件后可操作地图。正常窗口未执行验收注入，也未伪造钱或能源。
- **当批第五轮未收尾。** 当时 conquer 全闭包、流亡／附庸联动、分兵、军事生产载荷和陆战仍全部列在第五轮；本次已按用户最新授权调整归属，见上表，不改写当批未完成的事实。排错见 debug §4.64。

### 2026-11-09 前批收尾进度（历史记录，不是第五轮完成）

当时用户要求完成第五轮全部既定工作，尚未批准移交；本次的新授权已替代这一进度限制。以下保留当批实际增量与验收，不将其作为原计划完整玩法完成的证据。

- 新增内容声明 `war = { target = TAG attacker_goal = { casus_belli = conquer } }`：使用通用动态实体实例和显式 world 序号创建战争、登记双方；自战和已处于敌对双方的重复战争拒绝，失败时实体与序号同时回滚。这里只接原链实际使用的结构，其他战争目标仍严格拒绝。
- `end_war = TAG` 移除具名对象而非调用国家，复用既有离战与占领恢复逻辑；`create_alliance`／`leave_alliance` 维护幂等双向关系。附庸联动及外交历史装载尚未完成，不把直接双方事务称作完整外交系统。
- `remove_brigade` 按名称匹配、以稳定遍历顺序只移除第一项，并清理无剩余子节点的父编制；不把名称误当兵种类型。`industry` 对当前省份已有等级做整数增减，不隐含建造上限。业务均在原生 `.dsource`，没有加入 Kernel 游戏分支。
- 跨国家事件调用显式传递已声明的 world 角色；原舰队事件布局补可选 world，回归同时检查 FROM／THIS／world 的实际转交，缺失角色不造单例。保持角色名／类型的严格检查，不为通过测试丢弃未知角色。
- 修复旧地图生成验收失败：生成器增加显式附加合同输入，合并手写 buildings／base_values 后再计算摘要；保留原字节，路径冲突／目录逃逸／Windows ADS 路径在清理目标前拒绝。真实地图内容、渲染几何、纹理和 GUI 布局未重生成。

本批证据：Release 全量构建通过（`round5-close-build-final.log`）；相同集中回归集合 **84/84，24.47 秒**（`round5-close-regression-final.log`）。这是重新执行的结果，不是把前批 83/84 与单项复验拼为全绿；完整历史窗口组不包含在这个数字里。

### 本批最终窗口测试

- `--world 1936.1.1 --subject CHI --round5-smoke` **通过，退出码 0，178.14 秒**；日志 `Project-Dillen/build-render/round5-close-window-final.log`。实际历史世界中验证动态战争／重复与自战拒绝／具名对象离战／同盟双向幂等、真实 19A 装配及重复身份、按名称只移除首个重复旅、9143 省工业等级增减，以及相应失败回滚、保存重载与续跑一致。
- 测试恢复原始世界，未把测试战争、部队或工业等级留给正常玩家；未知源、目录逃逸及尚未支持的 military_construction 仍拒绝。后者的拒绝是缺口保护，不是军事生产已实现。
- 已查看本次实际 GPU 读回 `round5-assembly.bmp`／`round5-assembly-map.bmp`，确认原生 Event、球形地图与同世界检查面板可见。该专项只证明已列明事务，不是完整 conquer／陆战验收。
- 新版正常交互窗口 **PID 66392** 已打开，标题 `Dillen Round 5 - Integration in progress`；核对 **Visible=True／Responding=True**，实际窗口截图 `round5-close-visible.png` 已查看。旧 PID 65856 已关闭，不能再当作当前窗口。按 `~` 后可用 `wars`、`effect CHI war = { target = JAP attacker_goal = { casus_belli = conquer } }`、`effect CHI end_war = JAP`、`effect CHI load_oob = 19A.txt`、`save`／`load`；`close` 关闭 Event 后可操作地图。
- 当批第五轮未完成、未封存，没有 Git 提交；通用整数抽样当时待确认，现已获授权并完成，见本节最新增量。没有通过修改轮次范围或测试标签冒充收尾完成。

### 首批装配增量（保留记录）

- 按授权只补 `cavalry_brigade`、`militia_brigade` 两份缺失兵种；来源为自用 `hoi3/tfh/units`，不覆盖已有定义。源文件 SHA-256 分别为 `c4119c36d717a6a8d63fc02924c9c359fbd02faf59f3d9206ff026c8ef054c09`、`e69e3b2af60f1e30f09064b4636c7ea27288769347ccebd0c3ed1582d44d7a7f`；加载数量由 46 增至 48。
- 原生参数可显式绑定 FROM／THIS 角色，保留省份当前 Scope，带引号的字符串不当角色；缺失遵循既有 Missing 规则，Effect 缺角色拒绝整笔事务。新增声明式 `war_with`，直接读同一世界攻守关系，不新增战争判断的 Kernel 分支。
- 参数声明支持嵌套路径；未知、缺失和重复参数仍严格拒绝。通用 `integer_range` 在分配前扣预算；通用 `instantiate_graph` 先创建节点，再初始化关系和类型化引用，失败整笔回滚。
- `load_oob` 通过通用 `instantiate_assembly` 使用既有装配布局和原文，写入同一权威世界。动态序号由显式 world 角色的普通持久化组件提供，不是隐含全局 ID 分配器；不借用历史节点的固定身份。原型位于 `units/entities/runtime_node.dentity`，按已有模板路径加载。
- 运行时装配只接受已声明的字段／引用操作；缺文件、路径逃逸、损坏来源、未知字段、缺失引用和预算耗尽严格拒绝。`CHC_Soviet_Support.txt` 的 12 个 `military_construction` 不是现成编制，仍列为生产装配缺口，不能当空 OOB 成功。
- 复用球形地图和原生 GUI，新增 `--round5-smoke` 专门验收本批编制事务；正常窗口的 `effect CHI load_oob = 19A.txt`、`forces CHI`、`force <ID>`、`save`／`load` 沿用既有控制台。没有地图几何、GUI/GFX、纹理或逆向目录改动，没有 Git 提交。

### 与逆向第五轮 A–J 的对应状态

| 参考部分 | Dillen 当前状态／归属 |
| --- | --- |
| A 目录与词条 | 复用统一语法和声明绑定；不把参考词条数等同于可执行覆盖率 |
| B 单位 | 第五轮收尾历史编制、改隶与运行时图装配；陆上移动／分兵归第六轮，补给／运输与军事生产归第八轮 |
| C 战斗 | 陆战开战、逐小时结算、损失、撤退与领土后果归第六轮，实际跨系统数值修正归第七轮；尚未实现 |
| D 政治 | 沿用第四轮周期／队列与已有国家状态；不声称选举及全部政治机制完成 |
| E 外交 | 第五轮收尾基础动态战争、具名对象离战和双向同盟；附庸／流亡／离战联动及外交历史归第六轮，长期情报归第九轮 |
| F AI | 不在本批启动；按第六／十一轮推进 |
| G Event/Decision | 通用交互已有；conquer 76 事件／77 选项冻结全闭包归第十轮，待其领域依赖完成，继续拒绝未知业务 |
| H 天气／胜利 | 不在本批启动；天气纹理仍由用户另给 |
| I 运行时 | 复用既有事务、时钟和 v8 存档，补动态图实例的回滚／续跑验证；不是完整命令 Replay 或网络同步 |
| J 内容装载 | 继续使用 Dillen 原生声明和统一解析，不引入 HOI3 兼容层 |

### 首批测试记录（非当前结果）

- 最新 Release 集中构建成功，日志 `Project-Dillen/build-render/round5-final-build.log`。语义绑定、原生 Event 会话、集合／动态图、原生装配的针对性回归 **4/4，0.62 秒**；随后均纳入下述最终集中回归，不累加为额外覆盖数。
- 最终集中回归 **83/84，26.53 秒**，日志 `round5-core-regression-final.log`。本批两条图装配诊断的登记／排序问题已修复；唯一未处理失败为 `world_map_content_probe`：现存地图合同包摘要与旧地图生成器的产物不一致。没有重写地图包、放宽断言或把此结果称为全绿；历史完整窗口组不包含在这 84 项中。
- 实际 `--round5-smoke` 窗口验收 **通过，退出码 0**，日志 `round5-window-final.log`：按实际历史查询 `war_with`，每次 `load_oob = 19A.txt` 新建 12 个节点，重复调用不复用实体；保存／重载及继续装配字节一致，父事务后续失败同时回滚节点和分配序号；缺源、目录逃逸和军事生产载荷均严格拒绝。
- 已查看实际 GPU 截图 `round5-assembly.bmp`、`round5-assembly-map.bmp`，确认原生 Event 与球形地图可见。本测试恢复初始世界后退出，不在正常会话残留测试部队；这是编制事务增量验收，不是 conquer 或陆战验收。
- 初验发现的 world 角色缺声明、原型挂载路径及重复扫描同一省份导致预算耗尽均已修复。相同类型化外部身份只解析一次，仍读取事务候选状态；不提高预算、不新增隐含索引。过程见 debug §4.62。
- 新版正常交互窗口 **PID 65856** 已打开，标题 `Dillen Round 5 - Integration in progress`，核对 **Visible=True／Responding=True**，并查看 `round5-visible.png`。按 `~` 输入 `close` 可操作地图，输入 `effect CHI load_oob = 19A.txt`、`forces CHI` 可检查本批装配；正常窗口未自动注入部队或缺失库存。侧栏仍复用第二轮国家／省份检查面板，不代表第五轮全链已完成。

### 未实现交付的当前去向

- 第六轮：陆战连续玩法、分兵、流亡／附庸／离战联动、外交历史及必要阵营／政府状态；已接基础战争／同盟／装配继续复用。
- 第七／八／九轮：分别承担实际数值修正、军事生产载荷与部署、人物作用和长期占领；不得延期维护即时世界不变量。
- 第十轮：conquer 全闭包最终冻结与完整交互。上述能力没有被删除或标为完成，验收门禁见“收尾评估与移交”表。
- 通用整数抽样及人力／不满度初值已实现；本次不扩底座、不重做已有业务，也不进入第六轮。

## 第四轮：世界时间与周期更新（2026-11-09，按调整范围已封存）

本节保留第四轮当时的范围与证据；其中“conquer 转第五轮”已经由第五轮最新评估细分为第六至九轮领域实现、第十轮闭包集成，不再作为第五轮未尽完成的门禁。

### 本轮确认范围

- 初期要求完整可变长生产／科研队列，而不是一个固定当前项目；允许补通用集合遍历。现有列表队列保留，不回退为单项目。
- **本次最新范围确认：用户选择“先封存已实现部分，原链转下一轮”。** 因而本次仅验收已实现周期／队列、通用动态实例及保存重载；原生 `cb_types.txt:conquer.on_completion` 的 76 个事件闭包、吞并／流亡及必要领域依赖由第五轮承接。此确认替代先前要求第四轮必须接通原链的交付边界，不等于这些机制已完成，也不允许用替代结算或空操作放行。
- 按第四轮报告及第五／七轮更正读取时间、资源／IC、科研与投降规则。国家库存仍留在既有国家状态，未给初值不补零；不照抄代理首都库存的二进制存储布局。
- 已授权修正 `_Infantry Technologies.txt` 两处缺少的右括号，原数值与嵌套保留。`SF_surrender.txt` 六处拼写已实际写回并复核，不建立全局拼写别名。

### 当前实际进度

- 通用 IR 新增 Object/List 快照遍历、List 追加、数值平方根与必须满足的 Effect 条件。List 保留顺序与重复值，Object 按键稳定枚举；集合嵌套查询不能把不同父集合的相同下标误当同一实体去重。
- 日更新采用显式 `semantic_program.read_own_writes = yes`。此前 Algorithm 路径仍读取旧快照，导致连续累加和队列工作字段读错；现改为本次算法私有事务候选状态，不让不同算法相互读取未提交数据，未声明的既有算法仍保留原快照语义。
- 已有内容声明承担基础产出／IC、声明首都失属迁移、投降进度、生产和科研队列推进。完整经济、实际代理首都、原生 conquer 链及吞并／流亡不在本次封存成果内，不把封存通过等同于这些机制已完成。
- 科研目前只接入 `militia_smallarms`、`cavalry_smallarms` 两份静态定义及相应显式历史值；并非全部科技，也不将历史缺项自动解释为零级。建筑完成先形成待部署项目，尚不是建设／部队部署全链验收。
- 通用动态 Entity 已完成创建、后续词法绑定、重复身份拒绝及失败回滚；存档 v8 保存实例序号，原 v7 黄金编码仍保留，旧存档须显式迁移。这不是动态战争或 OOB 领域装配已经完成。
- conquer 46 个根调用的闭包已核对为 8 份文件、76 个事件、77 个选项。按用户确认，独立 `option_id` 直接写入原事件文本；1000141 使用 exile／annex，1000140 使用 acknowledge，其余单选项为显式 confirm，不以显示键或运行期序号充当身份。
- 同批仅修正六处 cir_global_flag、两处裸 comintern、一处 xingan_region 逗号，删除 1000174 中一份完全相同的 utang_region 段。先在逐字节映射的临时副本用补丁修改，再校验授权区间和原文件 SHA 后写回；GBK／UTF-8 原始字节及原有行尾保留，未触及其他内容。中间证据与原始备份在 `build-render/round4-content-patch/`，不是新导入层或运行时别名。
- 用户已确认 1000174 移交整个地区，不受原空 any_owned 中的 controlled_by=PRC 限制。已移除两处无效果的空筛选块：utang_region 全部成员移交 CTB，xikang_region 全部成员移交 PRC，原有目标和执行顺序保留；所有权／控制权沿用既定移交规则，不扩成通用操作符别名或隐式筛选。

### 转交后续的未实现项

- **第五轮优先入口：** 原链的动态 FROM／THIS Effect 目标、战争创建／结束、分兵、load_oob、流亡、附庸／同盟等必要依赖。未冻结事件仍不可执行；不能以 1000141 的人工替代命令或一个 annex 样例冒充 76 个事件闭包完成。
- 1000174 的范围歧义已闭合，不再等待确认；原文已明确整个地区移交，但整个 conquer 链的冻结、执行和结算仍未完成。
- 生产军事项目、建成部署、完整科技先决条件／静态目录、实际代理首都及相关经济细节尚未完成。研究百分数进度、日／月／年边界与队列完成测试不等于完整周期游戏机制已验收。
- 这些缺口中，conquer 的 `load_oob` 所需军事生产载荷随原链优先补齐；其余按既有第五／八轮计划与依赖推进。本次不新造默认库存、战争目标、外交规则或科技初值。

### 本次封存报告

- 沿用现有窗口用例，补检生产按队列顺序耗尽有限投入、多操作准入失败时队列及 ID 计数回滚、负科研分配拒绝、真实月／年计数，以及未冻结 conquer 调用的整笔拒绝；不新增逐字段探针。
- 开局尚未日更新时，查询界面明确显示“尚未计算”，不再把默认 IC=0 和空缺口表呈现为已完成的日结结果。该改动只在应用查询展示层，不改 Kernel、地图或原生 GUI 几何。
- Release 构建成功。集中初验 **83/84，1004.78 秒**；唯一失败为既有 GUI 断言使用旧 JAP／CHC 图片框尺寸。用户明确允许仅同步断言后，失败项复验 **1/1，0.71 秒**，当前 84 项均有通过结果，没有未处理失败；这不是一次全新 84/84 运行。GUI 原文、GFX、纹理均未改。日志 `round4-checkpoint-build.log`、`round4-checkpoint-ctest.log`、`round4-checkpoint-gui-build.log`、`round4-checkpoint-rerun.log`。

| 实际窗口／主世界检查 | 本批结果 |
| --- | --- |
| 统一会话／球形地图 | 通过，402.05 秒 |
| 既有编制与战争 | 通过，123.47 秒 |
| 国家／省份生命周期 | 通过，109.53 秒 |
| 日更新／队列／严格拒绝 | 通过，211.32 秒；含本次新增边界断言 |
| 正式历史交互 | 通过，158.36 秒 |
| 原生世界启动与重载 | 通过，104.46 秒 |

- 本批 1936.1.1 世界为 **27040 Entity、99202 Component、105403 Relation、2 Mechanism、14 Context Program**，指纹 `4fef20461515f578e12745b74524db24`；unresolved=785 仍显式保留，不把缺内容当作初始化完成。
- 两份保存／重载／再保存产物均为 **72174278 字节**，SHA-256 同为 `79e34af9de6c66548e1ceb331562e101109227dd59add4ab1890237b883dc85d`。v8 与相同内容指纹下恢复及续跑通过；不承诺旧指纹或 v7 无迁移加载。
- 实际 GPU 截图 `round4-checkpoint-simulation.bmp`／`round4-checkpoint-simulation-map.bmp` 已查看，包含球形地图、明确测试库存、建筑队列、科研进度和 conquer 延后拒绝说明。没有把测试注入库存当作正式历史数据。
- 新版正常交互窗口 **PID 57464** 已核对 Visible=True／Responding=True；`round4-checkpoint-visible.png` 已查看，原生 Event、球形地图和日结前“尚未计算”提示均实际可见。窗口保留给用户；按 `~` 输入 `close`、`economy CHI`、`tick 24` 可操作，科研准入及保存／载入命令见 `demo/event_test/README.md`。正常窗口未注入资金，不篡改缺失初值。
- 封存证据入口：`Project-Dillen/NATIVE_INTEGRATION_CHECKPOINT.md` 的“第四轮调整范围封存”节；二进制、内容与证据哈希在 `build-render/round4-checkpoint-artifacts.json`。这是工作树 checkpoint，未创建 Git 提交／标签。**第四轮当时在此停止；后续第五轮状态见本文件第五轮报告。**

### 先前批次记录（非本次结果）

- `round4-staged-ctest.log`：通用语义相关 3 项通过，窗口测试在测试夹具重复初始化日期锚点处失败。夹具已修正，不放松运行时禁止重复初始化的门禁。
- `round4-window-ctest.log`：日更新／队列窗口专项 **1/1，通过，104.87 秒**。验证显式库存、队列准入／取消／重复科研拒绝、日更新、跨月／跨年、保存重载与同输入续跑字节一致；球形地图实际绘制，截图 `round4-simulation.bmp`、`round4-simulation-map.bmp` 已查看。
- 该次 CHI 测试使用明确注入的库存夹具，日更新后 `IC=21/21、leadership=6.75`；不是修改历史缺失初值。窗口与报告不能冒充投降链已完成。
- 加入动态 Entity、科研百分数进度及完成／续研夹具后，Release 全量构建成功；相关集中回归 **60/60，通过，759.00 秒**。证据 `round4-final-build.log`、`round4-concentrated-ctest.log`、`round4-concentrated-details.log`。这是当前已实现增量的结果，不代表未接的 conquer 完成。
- 实际窗口：统一会话 256.05 秒、军事 126.15 秒、生命周期 115.08 秒、日更新／队列 124.71 秒；正式历史交互 136.98 秒、世界 CLI 80.28 秒。包含通用集合、动态实例、事务回滚、Source Map、旧黄金编码、v8 存档及原有回放／线程顺序守卫。
- 本批日更新截图 `round4-simulation.bmp`、`round4-simulation-map.bmp` 已查看：球形地图、IC=21/21、科研进度 0.83%、两个建筑项目及明确的测试库存标记均实际显示。完成／续研、流亡时生产清理和跨月／跨年也在同一窗口用例内验证；流亡标志由测试夹具设置，不声称已通过投降结算。
- 原事件文本补丁写回之后，重新运行原生交互检查 **1/1，通过，6.71 秒**（`round4-content-ui-ctest.log`）。原链仍未登记可执行，不将该检查称为 conquer 语义验收。
- 供人工复核的实际窗口已打开：PID 512，标题 `Dillen Round 4 - Daily / Queue Integration`，Visible=True、Responding=True，截图 `round4-interactive-visible.png` 已查看。保留球形地图和既有原生 Event；侧栏旧 ROUND 2 字样未重做。按 `~` 输入 `close` 关闭事件，再用 `economy CHI`、`tick 24` 查询本轮状态；正常窗口没有测试库存注入，缺失资源仍会显示缺口。
- 1000174 范围确认后的补丁只移除两处空筛选块；按授权区间、原文件 SHA、非 ASCII 字节与行尾核验，未单独运行新探针或重启窗口。上述 60/60 与 1/1 保留为前一批结果，不标成本次新执行验收。

## 第三轮：可运行编制与战争状态（2026-11-09）

### 范围与规则

- 用户确认：本轮只处理已有战争历史实体、参战／退出、无领土让步的和平及清理／保存重载。任意新战争的实例分配、正式宣战外交留后续，不改 Kernel。
- 依总索引进入第三轮 `oob_materialization.txt`、`war_runtime_integration.txt`，并采用第四轮 `surrender_and_war_end.txt` 第八节及第十五轮最终遗留表的更正：战争有效性取双方非空；结束后保留稳定战争实体，不臆造运行期 active→previous 迁移。
- 陆上编制改隶采用已证同国、严格层级顺序；兵团与直接战斗子单元区分。只提供 theatre 下 armygroup／army／corps／division 的合法改隶，不把海军、航空、运输、直接 regiment 一律套进同一指挥规则。
- 兵种属性以原生静态 Definition 保存；OOB 明确给出的 strength、organisation、experience 等保持原值，类型转为可解析的静态引用。缺类型／损坏编制／未给出的最终运行数值明确保留缺口，不用构造器数值补齐最终战斗力。
- 战争按选定日期装配参战与退出，有限战争标记原样保存。用户确认 `1949.9`／`1950.5` 等无效日期只列初始化缺口，其他合法记录照常应用；不猜日数。
- 和平只返还交战双方之间的占领控制，不动所有权、核心或国家 active；另一场仍有效战争维持双方敌对时不返还。和平、投降、吞并及战争目标结算不混为一谈。

### 实现位置与测试入口

- `Dillen-Game/units/contracts`／`units/static/definitions`：兵种和可改隶层级的内容 Schema、Definition；`units/native`：导入及命令声明。
- `Dillen-Game/diplomacy/contracts`／`diplomacy/native`：既有战争身份、攻守关系与命令；`history/wars/source_layout.dsource`：显式文件身份和日期初始化。
- 复用 `NativeWorldSessionConfig`、原生上下文程序、事务与保存服务；命令规则均在内容声明，不在 C++／Kernel 按国家、战争或兵种分支。
- 既有球形地图测试窗中按 `~`：`wars`、`war SinoJapaneseWar`、`forces CHI`、`force <实体ID>`、`reparent <下级ID> <上级ID> CHI`；战争命令为 `join_attacker <战争key> <tag>`、`join_defender <战争key> <tag>`、`leave <战争key> <tag>`、`peace <战争key>`，保存／载入沿用 `save`／`load`。这是调试命令，不冒充正式玩家外交权限界面。
- 在原有窗口程序新增 `--military-smoke` 集中验证，不新建逐兵种／战争探针；既有国家生命周期与统一会话回归仍须复验。

### 本轮验收状态

**最终集中相关回归 13/13，通过，总耗时 642.82 秒。** 这是本轮实际结果，不是第二轮 7/7，也不是全仓测试。已修正新内容挂载目录／单文件 Definition 组织、跨层文件匹配、规范化符号与静态引用一致性；`camicie_nere_brigade.txt` 同值重复 `type = land` 的最小去重已获用户确认，不启用全局 last-wins。

| 验收 | 本批结果 |
| --- | --- |
| 第三轮实际军事窗口 | 通过，124.33 秒；战争／编制查询、命令、回滚与重载 |
| 第一轮统一会话窗口 | 通过，267.32 秒；重新开局、输入隔离、同一权威世界 |
| 第二轮国家生命周期窗口 | 通过，120.69 秒；所有／控制／核心／首都与活跃状态 |
| 正式历史 Event／Decision 交互 | 通过，130.47 秒 |
| 真实世界 CLI 启动和保存重载 | 通过，71.84 秒 |
| 交互检查、交互面板、布局、历史日期、历史引用、历史会话、嵌套编制、语义绑定 | 8 项通过 |

构建记录 `Project-Dillen/build-render/round3-final-build.log`；集中汇总 `round3-final-ctest.log`；详细记录 `round3-tests-final-details.log`。当前开局统计为 entities=27040、components=98910、relations=105403、mechanisms=1、revision=93；初始化覆盖 `applied=63541 / assembled=28 / catalog_baseline=125946 / empty_baseline=17164 / invalid_date=2 / missing=72803 / no_history=3592 / unbound=14837 / unresolved=785`。覆盖计数是字段来源状态，不是运行错误数或当前值变更日志。

复验：
```powershell
ctest --test-dir Project-Dillen/build-render -C Release -R '^(event_interactive_check|event_historical_world_check|native_world_session_window_check|native_country_lifecycle_window_check|native_military_window_check|native_world_startup|native_source_layout_probe|native_state_timeline_probe|native_state_binding_probe|native_state_session_probe|native_assembly_session_probe|native_semantic_binding_probe|native_interaction_panel_probe)$' --output-on-failure -j 2
& Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --session
```

第三轮军事窗口专项已经通过，124.33 秒；实际装载 **46 个兵种 Definition、2390 个编制节点、6 个战争实体**。939 个单位类型引用有效，706 个引用对应缺失静态类型。真实改隶样本为 CHI 的 `105315751858545903 → 18428561747799044287`；战争样本 `SinoJapaneseWar` 在 1936.1.1 为 JAP／CJD／MAN 对 CHC／CHA，保留 limited 标记及原文来源。

保留的交互窗口：PID **52752**，标题 `Dillen Round 3 - Forces / War World`，已核对 **Visible=True、Responding=True**；可见截图 `Project-Dillen/build-render/round3-interactive-visible.png` 已查看。窗口沿用既有侧栏文字（仍标 ROUND 2），进程标题与军事测试结果标 ROUND 3；未为改标题重做 GUI。普通窗口是独立的交互测试会话，可继续操作，不强制回滚当前窗口状态。按 `~` 输入 `war SinoJapaneseWar` 可收起 Event 并显示战争；输入 `forces CHI` 列出编制，再用 `force <ID>` 查看类型、上下级、位置及来源。

已通过：同国顺级改隶、重复设置、跨国／自指／倒置层级／直接 regiment 拒绝、同侧重复参战幂等、异侧冲突与非活跃国家拒绝、退出、两场战争的占领保护、最后一场和平返还控制且不改所有／核心、结束后拒绝复开既有实体、原子失败字节不变、保存重载一致、最后恢复开局基线。实际 GPU 截图 `Project-Dillen/build-render/round3-military-war.bmp`／`round3-military-map.bmp` 已查看，分别显示战争与编制查询；沿用球形地图和旧测试侧栏，不是部队地图图标／正式外交界面验收。

### 真实缺口与后续边界

- 1936.1.1 编制引用缺失的 20 种静态兵种（括号内为节点数）：`armored_car_brigade`（2）、`battlecruiser`（7）、`battleship`（18）、`bergsjaeger_brigade`（14）、`cavalry_brigade`（131）、`destroyer`（55）、`engineer_brigade`（19）、`gurkha_brigade`（2）、`heavy_cruiser`（31）、`interceptor`（14）、`light_armor_brigade`（4）、`light_cruiser`（56）、`marine_brigade`（1）、`militia_brigade`（270）、`motorized_brigade`（4）、`naval_bomber`（2）、`strategic_bomber`（3）、`submarine`（28）、`tactical_bomber`（12）、`transport_ship`（33）。原始 type 名和行号保留在初始化来源，节点不删除、不伪造 Definition，也不称为零部队。
- `alpine_artillery_brigadeB`／`artillery_brigadeB` 已正确解析，不计入缺口；static 符号使用既有规范化规则，原始身份仍保留。
- 既有缺失／损坏 OOB 与人物文件仍按之前确认的显式缺口启动。战争的无效日期两项保留；`war_goal` 明确未绑定，有限战争标记不暗含联盟自动参战。
- 不创建任意新战争，不实现作战、移动、补给、损失、撤退、投降／吞并、停战冷却、战争目标执行或经济公式。结束战争保留同一实体，活动性由双方非空查询；不增加历史战争归档链。
- 本轮新增 Package／冻结程序会改变内容指纹，验收使用本版本新存档，不承诺读取改动前指纹不同的存档。没有修改 Kernel、地图几何／渲染、原生 GUI 布局或逆向成果，没有提交 Git。

**本轮收尾完成，停在第三轮。** 下一轮入口为第四轮世界时间与周期更新，不在此会话继续扩大工程范围。

## 第一轮：世界装载与统一会话

### 范围与依据

- 参考 `hoi3_code/world_construction_2026-10-15/world_construction_report.txt` 第一、二节的世界根、历史日期应用和装载交接；同级 `run_01` 原始证据只读使用。后续关于对象布局/旧存档的结论不要求 Dillen 复制原实现。
- 复用 `StandaloneSession`、`NativeWorldSessionConfig`、现有地图查询/渲染和原生 Event 窗口，不新增第二个权威世界，不修改 Kernel、地图几何或原生 GUI 布局。
- 本轮只处理显式开局参数、玩家身份、就绪/失败边界、地图与交互共享会话、重新开局及来源诊断。经济、单位运行、战争和其他后续机制不在本轮范围。

### 验收计划

1. 真实日期/玩家启动；地图与交互使用同一 Session 和查询版本。
2. 已登记原生事件可查询和提交；地图投影仍来自该世界，而非另一进程或演示世界。
3. 事件改变状态并登记待选后重新开局；历史初值、tick 和收件箱恢复，不继承旧局；旧面板失效。
4. 无效日期/玩家及装载失败不发布半初始化世界；现有显式缺口仍可追溯。
5. 集中回归与实际窗口测试，保存日志/截图，并在本节补充结果和操作说明。

### 实际结果

已接入的代码集中在 `Project-Dillen/apps/event_test` 及其测试 UI 声明：

- `--world <日期> --subject <国家> --session` 复用现有 `NativeWorldSessionConfig`，装载完成后打开统一窗口；地图和原生 Event/Decision 都使用同一个 `StandaloneSession`，不挂载独立事件样例世界。
- 地图使用现有 `MapRenderer`、实体索引和政治模式声明，随权威 Query publication 刷新；读档或重新开局强制重新绑定投影，避免低版本新局被旧缓存覆盖。测试入口采用球形相机默认值，不修改地图曲率算法或边界几何。
- 玩家固定为本局显式开局国家，打开其他国家的事件不改玩家；原生模板仍由玩家选择。无效日期、未知国家或没有已声明模板的玩家在替换会话之前拒绝。
- `newgame` 在独立候选 Session 后台重新应用历史，Ready 后由 UI 线程切换，清空旧待选和运行状态；装载失败保留活动世界。装载期间地图继续绘制/操作，世界命令暂停，重复开局拒绝；旧面板动作不能提交到新局。来源缺口通过 `gaps` 显示状态计数和原始文件/行号，不补造缺失内容。
- 地图输入接入已有 `MapCameraController`、省份质心和 GPU 拾取：右键/中键拖动、滚轮缩放、左键选择；GUI/控制台阻止穿透。未改变地图渲染、几何或 Kernel。

中间两批虽均为 4/4，但第一批错误地强制平面相机，第二批未覆盖地图输入与重开局响应性；用户实际操作发现地图不能拖动和同步重开局阻塞 UI。上述问题已补接；这两批只作中间记录，不作为最终交互验收依据。

### 最终测试报告（2026-11-08）

配置：Windows、VS 2022、Release，沿用 `build-render`，没有修改 Kernel 或启动新的逆向工作。

| 测试 | 本次结果 | 验证范围 |
| --- | --- | --- |
| `native_world_session_window_check` | 通过，230.33 秒 | 实际 SDL/OpenGL 球形窗口、GUI/地图共享世界、拖动/缩放/拾取及输入隔离、后台重开局持续绘帧、旧世界保护和旧面板拒绝 |
| `event_interactive_check` | 通过，7.21 秒 | 原有独立 Event、模板、原生按钮和事务回归 |
| `event_historical_world_check` | 通过，159.63 秒 | 正式 Event/Decision、历史世界、提交重验、Modifier 生命周期及存档重载回归 |
| `native_interaction_panel_probe` | 通过，0.88 秒 | 既有交互面板适配器回归 |

- **最终 4/4，通过；集中批次总耗时 389.98 秒。** 不是全仓测试，也不是旧 58/58 的复述。
- 真实开局 27034 个 Entity，地图解析 14187 个索引实体；新局权威 revision 与地图 revision 同为 93。正式 1001 改变 neutrality 后，地图持有的同源 Query 能读取更新值。
- 在已改值、推进 25 tick 并登记待选之后，通过重新开局按钮后台装载；装载时不提前替换 Session，禁止重复开局及选项提交，绘帧继续。新局 tick=0、待选为空、neutrality 恢复 100，保存字节与首次开局一致，旧面板动作拒绝。
- 非法日期、未知国家、缺模板玩家均在替换前拒绝；缺失来源启动不进入 Ready。打开 JAP 主体事件不改变 CHI 玩家身份。地图输入不修改权威 revision，GUI 和控制台阻断穿透。
- 初始化诊断仍为 `applied=64228 / assembled=28 / catalog_baseline=125946 / empty_baseline=17149 / missing=72801 / no_history=3592 / unbound=14834 / unresolved=79`。这是初始化字段状态计数，不是 79 个运行时错误，也不是当前值的完整变更因果日志；缺口未被补零或忽略。

复验命令（在仓库根目录；`ctest` 使用本机 VS 自带版本）：

```powershell
cmake --build Project-Dillen/build-render --config Release --target dillen_event_test --parallel 8
ctest --test-dir Project-Dillen/build-render -C Release -R '^(event_interactive_check|event_historical_world_check|native_world_session_window_check|native_interaction_panel_probe)$' --output-on-failure -j 2
```

证据：

- 构建：`Project-Dillen/build-render/round1-input-build.log`。
- 汇总及详细记录：`Project-Dillen/build-render/round1-input-ctest.log`、`round1-input-tests-details.log`。
- 实际 GPU 读回：`Project-Dillen/build-render/round1-session-event.bmp`、`round1-session-map.bmp`，已查看确认原生 Event 与球形地图，不以进程存在代替显示验证。
- 保留的新版交互窗口 PID **54752**，标题 `Dillen Round 1 - Unified Native World Session`；本次检查为 `Responding=True`。窗口截图 `Project-Dillen/build-render/round1-interactive-visible.png`。向后台窗口发送鼠标消息未能稳定模拟真实桌面输入，前台变化时已中止桌面输入尝试；不把该尝试写成“用户手工操作全部通过”。最终输入结论依据共享输入入口自动用例与实际 GPU 拾取，窗口保留给用户复核。

### 窗口操作与本轮边界

```powershell
& Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --session
```

1. 点击右侧 `Close event / show authoritative map` 收起事件。
2. 在地图上按住右键或中键拖动；滚轮缩放；左键选省，右侧显示 source_id 与权威 Entity。
3. `Open native Event 1001` 打开原生窗口；选项仍提交到同一历史世界。按 `~` 可用 `world`、`gaps`、`save`、`load` 等既有入口。
4. `New game` 或 `newgame 1936.1.1 CHI` 后台重开局；装载期间地图可操作，面板/控制台提交暂停，Ready 后替换。首次启动仍需等待真实世界装载后才出现窗口。

- 本窗口使用现有地图后端的球形政治概览，不是完整地图美术验收；原 `political_viewer` 的纹理、岸线、边界和小地图实现未修改，不重做已完成渲染。
- 同一进程重新开局沿用已有展示资产、字体和语法预览缓存；展示包指纹变化时拒绝切换并要求重启，不声称支持展示热重载。权威文本及已登记交互来源仍取新装载 Session。
- 没有新增经济、战争、部队或 AI 机制，没有扩大引擎底座，没有更改逆向目录或提交 Git。
- **第一轮交付时的状态**：第二轮当时尚未开始；当前进度见下方第二轮报告，不将历史状态当作现状。

## 第二轮：国家、省份与生命周期

### 本轮范围与依据

- 复用第一轮统一 Session；身份通过已有 source_tag/source_id 解析，不按文件名构造第二套身份。读取国家、省份、所有权、控制权、核心、声明首都、active、流亡标识及显式基本值，并定位初始化来源。
- 原有 secede_province 和核心操作已有声明；本轮补齐 change_controller、capital 的声明与查询，集中验证单值关系、领土变化后的 active、失去最后领土及重新获得领土、原子失败和保存重载。业务留在内容声明，不修改 Kernel。
- 只读参考第二轮 world_construction_phase2_report.txt／history_callbacks.txt，结合第十轮 effects.tsv 和保留的 Ghidra 0099F000／004DD730／009A7DC0；无新逆向。逆向执行路径与既有 Dillen 规则冲突时，以已确认 Dillen 规则为准。
- 第四轮 daily_update_schedule.txt 区分声明首都 +E20、实际首都 +E24 和每日迁都；用户于 2026-11-09 确认：第二轮只做声明首都读取、显式变更和失属诊断，自动迁都／实际首都选择留到第四轮周期更新，不并入本轮省份转移事务。经济、补给、战争、人物任职机制和部队运行不在本轮范围。

### 验收状态

**2026-11-08 最终验收：Release 构建成功，集中相关回归 7/7、474.42 秒。** 不是全仓回归，不沿用第一轮 4/4 或中间批次结果。

| 测试 | 本次结果 | 验证范围 |
| --- | --- | --- |
| `native_country_lifecycle_window_check` | 通过，105.34 秒 | 实际球形地图／原生 Event、控制台原生 Effect 提交、身份和来源、独立控制、首都单值／条件、核心幂等、失土／复活、原子回滚、保存重载和地图刷新 |
| `native_world_session_window_check` | 通过，240.91 秒 | 第一轮统一 Session、地图输入隔离、后台重新开局、旧动作拒绝及字节一致性回归 |
| `event_historical_world_check` | 通过，128.16 秒 | 正式 Event／Decision、双条件重验、既有 Modifier 与历史世界重载 |
| `event_interactive_check` | 通过，7.05 秒 | 原生模板、按钮与既有交互测试 |
| `native_event_session_probe` | 通过，0.32 秒 | 已有 Scope／旗标／领土事务、流亡国家失土保持活跃等回归 |
| `native_state_session_probe` | 通过，0.11 秒 | 既有历史初始化与状态规则 |
| `native_interaction_panel_probe` | 通过，0.87 秒 | 原交互适配器回归 |

- 1936.1.1 共有 **146 国家、14187 省份，92 活跃／54 非活跃，不变量错误 0，显式首都缺口 31**。27034 个总 Entity 以及地图、GUI 同源关系不因本轮测试增删。
- 使用真实省份 **5708（建宁）** 验证控制权转给 JAP 时所有者仍为 CHI、核心不变，重复控制／核心操作不产生重复关系；首都替换为一个目标，条件读取随 Query 更新。未知首都或国家导致整笔事务拒绝，前置核心写入也回滚。
- 从实际世界选出只有一省的 **LUX／2429**：移交给 CHI 后所有／控制均改变，LUX 原 Entity 保留但 active=false，主体和国家 Scope 条件拒绝；移回后同一 Entity 恢复 active=true。保存失土状态、再变更并重载后，关系与查询文本恢复，存档字节完全一致；测试最后恢复初始世界。保证同一当前内容指纹内重载，不承诺旧批次存档跨指纹兼容。
- 两张实际 GPU 读回图和保留窗口截图均已查看；球形地图、原生 Event 和查询侧栏正常绘制。测试经共享输入入口验证，不冒称已完成所有真实桌面手工操作。

复验命令（仓库根目录；使用本机 VS 自带 CMake／CTest）：

```powershell
cmake --build Project-Dillen/build-render --config Release --target dillen_event_test native_event_session_probe native_state_session_probe native_interaction_panel_probe --parallel 8
ctest --test-dir Project-Dillen/build-render -C Release -R '^(native_country_lifecycle_window_check|native_world_session_window_check|event_interactive_check|event_historical_world_check|native_event_session_probe|native_state_session_probe|native_interaction_panel_probe)$' --output-on-failure -j 2
```

证据：`Project-Dillen/build-render/round2-build-final.log`、`round2-ctest-final.log`、`round2-tests-final-details.log`；实际帧缓冲 `round2-lifecycle-event.bmp`／`round2-lifecycle-map.bmp`。当前保留的正常交互窗口 PID **28108**，标题 **Dillen Round 2 - Country / Province World**，已核对 `visible=True`、`Responding=True`，截图 `round2-interactive-visible.png`；不是只启动后台进程。关闭 Event 即可操作地图和侧栏。

**本轮收尾，第三轮尚未开始。** 当前工作树原有增量保留，没有提交 Git；排错过程见 debug §4.58。

### 已接入的内容边界

| 操作／查询 | 本轮契约 |
| --- | --- |
| 国家／省份身份 | 从当前 Query 的 source_tag／source_id 查找，大小写规范化国家标识；查不到或多义不猜文件名 |
| 所有权／控制权 | 独立单值关系；change_controller 仅改控制方，要求已有唯一所有者；secede_province 按已确认规则一起移交所有权和控制权 |
| 国家生命周期 | active＝拥有至少一省或 government_in_exile；失土后实体不销毁，重新获土复活原 Entity；无领土非流亡国家不能通过国家主体门禁 |
| 核心 | 多国可同时拥有核心；添加／删除幂等，不与所有权、控制权互相替代 |
| 声明首都 | capital 显式替换唯一关系并支持条件读取；不存在的目标拒绝，不暗中造省份或改成 0；显式设置不擅加所有权限制，失属单列诊断 |
| 基本数据与来源 | 读取已存在国家存量、政治数值、省份基础值、建筑及静态资料引用；未给资源不补零，建筑缺省沿用已确认内容声明；来源行号表示初始化而非后续变更因果 |
| 修改／重载 | 经原生声明和 Semantic IR 原子提交，地图与面板刷新同一 Query；失败不留部分核心、控制权或首都写入；保存重载保持实体与关系 |

实现位置：`Dillen-Game/events/source_layout.dsource` 的原生声明、`Project-Dillen/apps/native_world_inspector.hpp` 的应用侧只读审计、既有 `event_test` 窗口和测试 UI。不为国家、地区、建筑增加 Kernel 分支，不新增独立世界或渲染后端。

窗口操作：关闭 Event 后左键点省；右侧 `Inspect player country` 回到玩家国家；`Audit` 显示不变量与来源缺口。按 `~` 后用 `country CHI`、`province 630`、`effect CHI 630 = { change_controller = JAP }`、`effect CHI capital = 630`、`save round2.save`、`load round2.save`。Effect 正文不用整体引号；这是测试入口，不等于正式外交命令或完整外部命令 Replay。无须手工编辑历史文件才能测试运行期变化。

### 真实内容缺口与后续轮次

- 本次 1936.1.1 全图审计发现 **31 个活跃国家没有声明首都**；核对原生国家历史目录，这 31 个标识均没有对应历史文件，不是解析器把已给首都漏掉：`SAF LUX SWE IRE LAT NIC NZL BEL CZE NOR URU EST TAN GUA SAL HAI CUB HOL DEN VEN POR SCH MEX LIB DOM PER SAU HON LIT ECU MON`。实体和已有领土仍保留，查询标为 missing，不从地图／逆向／国家名推定其首都。
- 用户已于 2026-11-09 确认自动迁都／实际首都选择留到第四轮周期更新；第二轮不提前引入日更新和补给机制。显式首都设置与合法所有权变更可导致“声明首都不在本国领土”，当前如实诊断，不冒称已实现完整每日首都维护。
- 显式资源缺失、尚未绑定的历史字段、损坏 OOB／人物来源仍沿用既有初始化缺口；本轮不补经济公式、人物任职机制或周期更新。CHI 当前 stockpiles 为空对象不代表各项存量为 0。
- 已有原生 GUI 几何、地图渲染算法和逆向目录未修改。测试控制台只给定国家主体，不替调用方猜 FROM／THIS／world；需要额外上下文的操作仍受原契约约束。
