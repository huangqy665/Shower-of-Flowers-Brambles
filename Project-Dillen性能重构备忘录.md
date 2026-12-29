# Project-Dillen 性能重构备忘录

## 2026-12-27 选国不再补建世界，定位分开局、算法与脚本

**复现场景。** 旧桌面记录 `DESKTOP_WORLD select initialize_program`、`initialization_complete`、`bookmark_stored`，说明第一次切入未命中日期时，确实在选国阶段装配历史、执行初始化程序并写日期产品。它不是 FX 或 Lua 源码重新编译的证据，但也不符合“选国只切换”的约束。`DESKTOP_QUERY_PRELOADED` 是读模型查询预热，不能与创建国家或执行天气预热混为一谈。

| 位置（引擎相对 Project-Dillen） | 代码与原因 | 预期及失败边界 |
| --- | --- | --- |
| `src/parser/connector/session_declaration.{hpp,cpp}`、[游戏入口](Dillen-Game/assembly/game.dsession) | `openings` 声明静态定义类型与日期字段，按编译后的书签枚举；不用国家白名单或硬编码年份。 | 同日多个别名只准备一次；空集、非法日期、预览暂停与保留策略不兼容时显式拒绝。 |
| `src/Initialization_Layer/standalone_session.hpp`、`prepared_content.hpp`、`session_builder.cpp`、`product_store.cpp` | `PrepareContent` 只准备一次目录。离线 `ExportOpenings` 逐日期验证已有产品，缺失时共用一次基础装配再按日期保存；桌面 `Frozen` 进入主菜单前读完日期世界、校验时钟与完成状态、释放暂存历史。 | `StartPrepared` 按日期、时钟及保留策略的键取封存世界；失配拒绝，不走旧的冷构建分支。以启动读入与内存换取切换时不跑历史、预热与初始化，未声称冷构建更快。 |
| `src/runtime/kernel_runtime.{hpp,cpp}` | `CaptureOpening`、`FromOpening` 在既有世界的写时复制边界上保存起始状态、队列及序号，限于适配的事件保留模式和同一冻结目录；不是给桌面建立第二套运行时。 | 选中后修改或推进，只影响活动世界，切回原日期仍从第 0 小时开始；不共享活动事件订阅。 |
| `src/host/declared_session.{hpp,cpp}`、`standalone_main.cpp`、`lib/map/native/{CMakeLists.txt,dillen_map_bridge.cpp}`、`lib/map/contracts/dillen_map_bridge.h`、`lib/map/desktop/map_host_launcher.cpp`、[启动脚本](Dillen-Game/play.cmd) | 将地图导出、离线全书签准备和正式桌面入口分开。图形构建依赖 `project_dillen_openings`，执行 `--session … --initialize-only`；`dillen_map_prepare_at` 强制只读，`dillen_map_prepare` 兼容初始日期，`dillen_map_export_session` 仅用于离线导出。 | [构建与启动](Project-Dillen/MAP_PORT_README.md) 说明缓存目录与参数。正式桌面不回退到源码编译；CLI 的显式单日工具和有暂停点的测试程序仍可独立准备。 |
| `tests/native_state_session_probe.cpp`、`tests/native_assembly_session_probe.cpp`、`debug/map_host_smoke.hpp`、`tests/desktop_session_scenario.hpp` | 分别核对同日别名、未知日期、反复切换后的世界与进度回调；区分 Lua 调用限额与上级拒绝；在正式 GL 路径选总部、缩放、打开空军命令，并可对六书签执行往返。 | 不能用画面看似没停顿、进程退出码或全局时钟代替具体断言。 |

### 重复计数核查与有限上限

- 核对单例机制实例、每小时算法标识和上下文调用层级。开局温度、补给循环的轮数是声明的迭代，不是重复创建同一组实体。AI 在确定玩家后的 `dillen.ai.session::initialize` 与开局国家历史是两个步骤。并行预测的工作在验证通过后汇入上级；计时树父项含子项，不能逐行相加。标量缓存命中按逻辑成本收费，不等同于再次执行脚本。
- 游戏内容下 `units/native/defection.dsource` 用每个包围区内临时的成员、陆界、海界键去重，仍以原列表遍历和提交；原 1941 缩短预热排错在第 24 小时成员检查 20,778 次、遍历 14,740,594 项。`country/native/occupation_intelligence_province.dsource` 复用本次观测的变更键。`diplomacy/native/settlement_trade.dsource` 将同一报价的参考港提到候选循环外；1949 年同一排错样本信箱上下文 202,798,321 → 8,825,409 条，两次均 66 个命令。仅对照 `diag49_183` 和 `diag49_184`，不是全局性能指标。
- `units/native/ai_recall.dsource` 和 `scripts/dillen_plan_powers.lua` 补通行分区可达性，避免 1941 第 21 小时向不可达地点提交召回。保留移动执行端前置条件。`OpenHOI3.Sim/Wars/CWarSides.cs` 的参战处理要求逐对更新双方策略；未将战区重建次数高直接当作重复计费并删去。
- `src/runtime/prepared_lua.cpp` 将单调用工作上限从 100 万调至 200 万，分开诊断内存、脚本指令和外层拒绝。仅此仍不能解决第 29 小时空军问题；`units/native/plan_aircraft.dsource`、`scripts/dillen_plan_aircraft.lua`、`scripts/dillen_marine.lua` 按不同舰队起点算海路，再供同批舰队估值。参见 [Lua 记录](Project-Dillen原生lua桥接备忘录.md) §23.11。
- `Dillen-Game/country/mechanisms/algorithms` 的 AI、移动、召回、日结分别从 32 / 24 / 24 / 216 百万调整为 256 / 64 / 64 / 704 百万。保留有限上限、原子提交、回滚及原调度；未改变线程数，未把耗时留待后续优化的部分称为已经提速。

### 开局准备与名册复核

- 旧过程在玩家点剧本后才进入 `StartPrepared` 的缓存未命中分支。现在没有声明日期的单日检查器与有完整日期集合的游戏入口分开。离线导出时每个唯一日期均检查起始时钟、初始化完成标志和队列可封存性；已有任一日期缺失时，复用同一静态目录和基础世界来制作各日期产品。已齐全的二次导出不需要再建基础世界。正式桌面启动先取齐并封存，切换时不访问历史和初始化程序。缓存缺失、失配或起始状态有误时应拒绝开窗，而不是切到后台重编。
- 游戏侧 [AI 开局](Dillen-Game/country/native/initialization/ai.dsource#L62)、`ai.txt`、`ai_session.dcomponent` 和 `native_world.druleset` 把不依赖玩家的随机流、时段偏移、省份引用和决议候选移到 `dillen.ai.session::prepare`。开局产品未准备、或控制已绑定时，不允许再次执行 `::initialize`。Play 只把选定国家与已准备的开局数据绑定，再按该选择重算外交评分与月度资格；不是第二次开局。区分玩家输入产生的业务状态和加载期的实体创建。
- `lib/interaction/gui_console_binding.{hpp,cpp}`、[入口命令](Dillen-Game/assembly/session/session_console.dasset) 统一按声明解析日期，并检查 `disabled_by`。不得在已开始的世界上通过 `start` 改写开局。桌面启动阶段的 `PrepareGui` 和 `BindMap` 仍会绑定表现资源、查询及只读目录槽位；这不是在选择剧本或进入世界时重新生成游戏语义 IR、Lua 字节码或图形程序。
- 军官名册：1941 的排错发现 952 个引用互不重复，但有 42 条来源记录指向旧父节点。修正 `units/native/officers.dsource`、`sea_air_lifecycle.dsource`、`sea_air_combat.dsource`、`retreat_automatic.dsource`、`country/mechanisms/algorithms/combat.dalgorithm`、`country/native/initialization/{ai_fleets,ai_maintenance,event_cleanup}.dsource` 及重编、事件和临时生产实体的清理路径。删除前或改隶前记下受影响所有者，按当前名册刷新，批内不为每个部件单独重算，损失与主动解散不混为一笔。缩短预热的 `roster189` 中同批 952 条旧父节点为 0。仅核对总数查不出这个错误。
- 其他重复工作：[生产属性](Dillen-Game/units/native/production_inputs.dsource) 把同一国不随部件变化的组织度输入与每部件读取拆开；[舰队调查](Dillen-Game/country/native/initialization/ai_fleets.dsource#L89) 改为分组共享相同出发点的海程。新增的登陆候选不为每个内陆地块复制一份邻接表，详见 [Lua 调用表](Project-Dillen原生lua桥接备忘录.md) §23.12。没有调整线程数、执行顺序策略或改用不限额脚本。

### 复验方法

在仓库根执行 [地图构建命令](Project-Dillen/MAP_PORT_README.md) 或在原构建树整体构建 Release。设置 `DILLEN_INITIALIZATION_TRACE=1`、`DILLEN_INITIALIZATION_MODE=required`、`DILLEN_CLOCK_PROFILE=1`。以 `--session Dillen-Game/assembly/game.dsession --date 1933.1.1 --no-prompt` 进入同一 CLI，`list components` 查国家及世界实体，`context invoke dillen.ai.session::initialize <世界> - player=<国家> --budget=16000000` 后 `tick 48`。比较 `show component` 的时钟与补给 `last_network_day`，同时检查 stderr 中是否有 `algorithm=` 失败；不能只看终端的 tick。使用 `--window --headless --smoke` 则检验冻结桌面，按 `prepare_opening`、`bookmark_hit`、`openings_sealed`、`opening_activated` 分阶段核对，不应有选择时的 `initialize_program`。

### 2026-12-28：按小时对账，不把并行执行次数当作已提交次数

在同一份 1933.1.1 正式开局上选 TIB，加载方式为 `required`。打开时钟和 Lua 跟踪，执行玩家设定、`tick 24`、时钟和世界供给查询，最后 `save`。下表前两行还开 `DILLEN_CONTEXT_PROFILE=1`；串行只对该测试进程设置 `DILLEN_WORKER_THREADS=1`。对照文件位于构建目录，标识前加 `interfaces-`。不修改默认线程或性能设置。

| 标识 | Lua 调用记录（含预测） | 其中 `air_route_step` | 父预算拒绝或取消记录 | 第 24 小时日结指令 |
|---|---:|---:|---:|---:|
| `verifyTIBs199` 串行 | 25,822 | 10,834 | 0 | 215,783,282 |
| `verifyTIBp199` 默认 | 27,430 | 12,133 | 0 | 215,783,282 |
| `verifyTIBrepeat199` 默认复跑 | 27,425 | 12,133 | 2 | 215,783,282 |

- 三次均为 `bookmark_hit`，0 次重新编译、0 条开局程序。按完整 `(tick,id)` 配对，24×8 条 `DILLEN_ALGORITHM` 各出现一次，三次的指令数逐条相同，`last_network_day=705181`。串行产物与两份默认线程产物分别逐字节比对，均相同（每份 178,362,860 字节）。证据支持“有重复工作”，不支持“同一命令被重复结算”。
- [并行迭代](Project-Dillen/src/runtime/semantic_algorithm_executor.cpp#L6489) 发现过期输入时放弃预测；只有重放成功后才向父级计入该块的工作量。`replays` 是成功并入暂存的块数，不是失败次数；`conflicts` 是冲突数。默认线程采样中，已输出的第一层阶段合计 1,382 个成功块、18 次冲突，串行均为 0。[阶段日志](Project-Dillen/src/host/cli_inspector.cpp#L619) 有耗时门槛，父子层相加或直接按 Lua 行数统计指令都不可靠。
- [消费检查](Project-Dillen/src/runtime/semantic_algorithm_executor.cpp#L1853) 共用一个失败返回值：额度不足、协作取消、检测到过期均可使 Lua 输出 `parent work budget or execution cancelled`。不把这类记录静默过滤，也不能据这一行就判为整笔失败；需核对同小时的 `algorithm=`、日结凭据和持久化结果。复跑未增加调用上限，未改冲突重试策略。
- 旧跨年反例的单日复核见 [Lua 记录 §23.11](Project-Dillen原生lua桥接备忘录.md#L886)。1941.12.31 SOV 第 9 小时 AI 和第 24 小时日结均通过，但仅第 24 小时日结就约 43.2 秒（并行测试期间的墙钟样本）。这解决的是预算造成的回滚，不是日结速度问题。

### 2026-12-28：玩家绑定与预计算的边界

| 路径 | 原问题与改动 | 核验要求 |
|---|---|---|
| [交互绑定](Project-Dillen/lib/interaction/native_interaction_panel.cpp#L1022)、同名头文件、[桌面模型](Project-Dillen/lib/desktop/desktop_model.cpp#L326) | 上下文面板打开时还会对查询调用 `Bind`。改在准备展示目录时用当前 Catalog 绑定；`PublishContext` 从只读计划派生各自的发布状态。缺计划直接报错，不允许临时编译。 | 交互面板和决议查询探针应读到预制计划；不能跨面板复用可变查询结果。`DESKTOP_QUERY_PRELOADED` 是按玩家投影数据，不是编译内容。 |
| [日期同步](Project-Dillen/lib/map/native/dillen_gui_bridge.cpp#L366)、`dillen_gui_session.hpp`、[原生地图接口](Project-Dillen/lib/map/native/dillen_map_bridge.cpp#L3011) | 直接更换已开 GUI 的书签时，日期目标不能仍显示上一个世界。成功选取后先同步声明的日期，再按同一快照刷新地图、界面；失败不写入日期。 | `DILLEN_SMOKE_BOOKMARK_SWEEP=1` 通过入口逐一切换并回到原日期，对账不重建、零时刻、同一 Catalog、没有累积待处理任务。 |
| [开局准备](Dillen-Game/country/native/initialization/ai.dsource#L62)、[事件接收表](Dillen-Game/country/native/initialization/event_policy.dsource#L11)、`country/contracts/components/ai_{session,state}.dcomponent` | 在封存前依[内容注册顺序](Dillen-Game/country/native/initialization/ai.dsource#L87)抽取 N−1 组首次复核时间，分别准备 AI 和玩家的候选表。旧逻辑在选择玩家后跳过玩家再抽取；新逻辑令玩家之前的国家取下一条、之后的国家取本条，首个国家不存抽签结果，玩家不占名额。 | 搬迁不增加随机抽取。注册顺序修正与先前按实体 ID 排序不是同一项改动，不能假定各国的首次时间仍相同。玩家绑定后清除临时签、游标和未用的人类候选表；每月允许性仍用当前世界重验。 |
| [外交预留和激活](Dillen-Game/country/native/initialization/ai.dsource#L144)、[验收](Project-Dillen/tests/assembly_trade_channel_cases.hpp#L122)、`assembly_diplomacy_acceptance.hpp` | 历史只准备方向及反向空记录，不能提前签发核验时间；每个活跃国家另备正反两个空槽，不建立全连接关系。槽无双方字段，未核验、无在途权。[绑定](Dillen-Game/country/native/initialization/ai.dsource#L211) 按实际双方查重，不按是否已核验查重。每个方向只允许一条记录，沿用 `channels::open.trigger`，保留原始在途截止时间，清除未用槽。 | 保证普通玩家绑定不增长实体序号，选定玩家与每个其他活跃国家之间双向唯一，冷门 AI 之间不自动生效。后续因真实提议等玩法造成的建单另计。 |

隔离对照（改为按注册顺序发签以前，补给预热缩为 3 轮，只验证搬迁等价）：1949.10.1 依次取 USA、SAF、FRA、ENG、JAP、CHI、SOV、TIB 为玩家，分别在移动抽签和事件表前后读取 146 个国家 AI 组件及会话状态。排除新增且已经清空的临时字段，8×147 组内容一致。取 USA 时开局准备阶段处理事件和决议各两次，选择玩家不再调用 `interaction_recipients`；未选玩家时的模拟诊断另跑 24 小时。不要把此对照当成六个书签的正式吞吐量。

选国前已发单的反例（1936.1.1，隔离配置）：先由 NEP 向 CHI 发送通行权申请，再绑定任一方。`preSend221` 原先因同一方向有两条记录而触发 `monthly_relations:137 ambiguous diplomatic direction`。`bindPeers221` 与 `bindSender221` 保留同一实体、未答复的提议和 `enroute_until=16950768`，只在绑定时把 `verified_units` 从 −1 更新为 16950600。重发被拒，反向仍独立。历史 GER→ITA 在选国前同样为 −1，选国后才通过核验。这是直接调用专语的回归，不表示开始菜单提供发单入口。

### 2026-12-28：重复工作和重复入账分开核对

| 路径 | 发现和改动 | 复核口径 |
|---|---|---|
| [舰队调查](Dillen-Game/scripts/dillen_sea_agents.lua#L66)、[海图](Dillen-Game/scripts/dillen_marine.lua#L50) | 多艘船到少数目标不应为每艘船展开一样的海路。先检查所有反向边及长度，仅在完全对称时从数量更少的一端求距离。恢复原方向后再检查各任务各自的半径。 | 同一缩短预热的 1941 第 56 小时，`agents_sea_links` 从 1,844 次／147,531,118 工作量降至 43 次／2,996,652，包含预测。原 256,000,000 AI 上限保留。扩大上限的隔离诊断不进入正式内容。 |
| [军官需求](Dillen-Game/units/native/officers.dsource#L257)、[部署](Dillen-Game/units/native/production.dsource)、[自动生产](Dillen-Game/country/native/initialization/lua_production.dsource)、[日结](Dillen-Game/country/mechanisms/algorithms/daily.dalgorithm#L2234) | 除现役名册外，计入已完工待部署的各部件需求。手动部署时排除正在转现役的同一项目；自动部署在完工表换新后刷新。批量完工仍有待部署项时在本批结束时刷新。 | [验收](Project-Dillen/tests/assembly_military_operations_cases.hpp#L303)从静态单位定义独立累计，逐项检查引用唯一性及现役与待部署之和。`offdeploy225` 两个分支待部署需求均为 30→0，手动和按令改装均返回原上级，恢复原存档。 |
| [共同接收](Dillen-Game/diplomacy/native/annexation.dsource#L533)、[战后整理](Dillen-Game/diplomacy/native/settlement_commands.dsource) | 先归还借调部队，登记剩余可移交部件，再处理接收、解散，最后只刷新真正得到部件的接收者。 | [验收](Project-Dillen/tests/assembly_annex_cleanup_cases.hpp#L151)逐项核对原 65 个下属部件及两个接收国名册。`axsettle226` 在两个受控分支分别移交 16/35、0/35 个编队；没有把整支军队的需求重复加到多个接收国。 |
| [追加编制](Project-Dillen/src/parser/connector/native_assembly_binding.cpp#L541)、[夹具](Project-Dillen/tests/native_assembly_session_probe.cpp) | 可选引用原来也被强制匹配一次。1941 年推进时，追加编制缺失的将领足以使整次事务回滚。按声明拆分必选与可报告引用；必选仍须唯一命中，可选缺失留有未解析来源，不丢失已创建部件。 | 保留缺人、命中、必选失败、重复装载和重载用例；不按事件、国家或将领编号设例外。 |

缩短预热的海路对照只定位原因；`offdeploy225` 与 `axsettle226` 也使用 3 轮诊断预热。正式构建仍以 258 轮为准。这里不改线程默认值、世界时钟、调度顺序或并行冲突策略。

**正式入口的反例**：以 `--window --headless --smoke` 且环境策略为 `auto` 启动，`coldDenied226` 指向不存在的缓存目录，`absentOpening226` 在内容包已有而开局尚未生成时读取。两者分别报 `Prepared content is required but missing`、`1933.1.1: Prepared bookmark is required but missing`，都没有编译、建世界、跑初始化程序或写入开局。不要把 `native_interaction_panel_probe --assembly` 主动指定的 `pauseAfterInitialProgram` 中间检查点当成正式桌面选剧本。

**串并行对照**：这一组用构建 `official226` 的六份正式开局（内容键 `45d1251e…`），每份，分别使用默认线程和只对测试进程指定 `DILLEN_WORKER_THREADS=1`。打开时钟和 Lua 跟踪，绑定同一玩家；按表列小时分段推进。每个断点按同一顺序读取 146 国的 `lifecycle, stockpiles, daily, startup_production, political_pools, political_leadership, resource_initialization, startup_supplies, projects, officers, ai` 和世界时钟、补给两个组件。对每个组件字段的原始输出计算摘要，按断点、实体与组件类型比较；逐小时对比算法标识和指令数；只在表中所列时刻检查军官名册部件及首都仓别名是否重复。

| 样本（默认／单线程） | 检查时刻 | Lua 调用数 | 算法记录 | 组件记录 |
|---|---|---:|---|---|
| 1933 CHI，`sh33_226`／`solo33_226` | 0、8、9、12、13、23、24 | 24,865／23,378 | 192 条逐项相同 | 11,256 对摘要完全相同 |
| 1933 CHC，`z33_227`／`soloCHC227` | 0、9、13、24、48 | 55,555／53,672 | 384 条逐项相同 | 8,040 对摘要完全相同 |
| 1936 SOV，`z36_227`／`solo36_227` | 0、9、13、24、48、72、96、120 | 100,884／100,361 | 960 条逐项相同 | 12,864 对摘要完全相同 |
| 1941 CHI，`z41_227`／`solo41_227` | 0、8、9、12、13、23、24、48 | 378,156／352,605 | 384 条逐项相同 | 12,864 对摘要完全相同 |
| 1941 GER，`auditAxis228` | 0、8、9、12、13、23、24 | 76,914／76,277 | 192 条逐项相同 | 11,256 对摘要完全相同 |
| 1944 FRA，`z44_227`／`solo44_228` | 0、8、9、12、13、23、24、48 | 225,277／223,905 | 384 条逐项相同 | 12,864 对摘要完全相同 |
| 1946 ENG，`z46_227`／`solo46_228` | 0、8、9、12、13、23、24、48 | 159,662／157,945 | 384 条逐项相同 | 12,864 对摘要完全相同 |
| 1949 USA，`z49_227`／`solo49_228` | 0、8、9、12、13、23、24、48 | 162,393／162,103 | 384 条逐项相同 | 12,864 对摘要完全相同 |

共 408 个游戏小时，3,264 对算法记录和 94,872 对组件摘要。各样本的检查点均无同一部件重复计入、无多个国家同时占用同一首都仓。默认线程确有额外工作，例如 1933 CHI 多 1,291 次 `air_route_step`；CHC 默认线程另有 3 条 `parent work budget or execution cancelled`，SOV 另有 1 条，1941 CHI 另有 4 条、GER 有 1 条，1946 ENG 有 10 条，1949 USA 有 1 条；单线程都为 0。两种线程配置都提交到了各自最后的检查时刻。这不能证明没有冗余，也不能把取消记录算作三次扣账或三次日结回滚。组件对照只覆盖所列公开字段，并非完整存档比对。两种配置可以重复同一缺陷，见下文的更长时间复验。

复现：先在原构建目录完成 Release 的正式开局产品。再运行 [clock_audit.py](Project-Dillen/debug/clock_audit.py)，例如：

```powershell
python -B -X utf8 Project-Dillen/debug/clock_audit.py --date 1941.12.7 --player CHI --hours 8 9 12 13 23 24 48 --compare-serial
```

脚本只驱动已构建的正式 CLI，不另编程序、不写游戏目录。它要求内容和日期均命中缓存，由当次 CLI 的组件列表取得所有国家及世界实体，用开局的机制数校验每小时调用集合。小时参数是从开局算起的递增时刻，另固定检查第 0 小时。出现算法失败、时刻空洞、重复部件、重复首都仓、流亡后仍占省池、同一天多次更新、跨日未结外交点或间谍、登陆部队和舰队重复占用、补给未结清或两份结果不一致即返回非零。默认不重跑串行；加 `--compare-serial` 时按顺序启动两次，每次使用同一日期、同一玩家。并行调度会改变试算次数；例如 `auditDay228` 重跑 1933 CHI 时 Lua 变为 24,879／23,378，算法和 11,256 对组件摘要仍相同。

**1941 年区分重复求值与重复落账**：`z41_227` 与 `solo41_227` 的 25,551 次差异中有 23,661 次是 [agents_weather_keys](Dillen-Game/scripts/dillen_agents.lua#L826)。这是按省号求页号、格键的只读函数，不是新建天气实体。该样本额外次数中，第 19 小时占 17,397 次，第 25 小时占 5,604 次；两边均未报告缺口。[执行器](Project-Dillen/src/runtime/semantic_algorithm_executor.cpp#L6490)先查试算是否过期、是否可回放，然后将可用分块按序写回；接收时只消费一次该分块的工作量。试算不适用时原地执行，后续分块还可能退回顺序处理。诊断的 `replays` 表示**接收的写日志**，不是额外执行的国家数；`conflicts` 也不包含所有未采纳试算。外层和内层阶段记录互相包含，不求和。

另做一组独立实验 `ctx41_228`／`ctxone41_228`：保留时钟跟踪，只开 `DILLEN_CONTEXT_PROFILE=1`，关闭逐次 Lua 输出，避免标准错误上的并发混行。1941 CHI 的 0、9、19、25 小时共 6,432 对组件摘要及 200 条算法记录相同。只看 `depth=1`，默认线程记录的冲突分块共 22 个：[移动](Dillen-Game/country/mechanisms/algorithms/movement.dalgorithm#L60) 13、[海空推进](Dillen-Game/country/mechanisms/algorithms/movement.dalgorithm#L1094) 3、[日结](Dillen-Game/country/mechanisms/algorithms/daily.dalgorithm#L8) 6，单线程为 0。该探针只打印冲突阶段或耗时至少 50 毫秒的普通阶段；不能将这些分块与另一轮的额外 Lua 调用逐一等同。

两个进程的第 19 小时都记录到 180 次 `settle_joined_pair`、324 次 `dillen.force.theatre::build`，第 25 小时均记录到 72 次 `build`。这是 [CLI](Project-Dillen/src/host/cli_inspector.cpp#L612) 耗时达到 100 微秒的调用记录，不代表 324 个不同战区。说明重算不只来自并行；参战关系逐对生效也会触发多次战区更新。不能据此将所有更新只做一次，更不能把它们解释为重载整套开局。保留现有战争、战区和调度顺序。

### 2026-12-28：按单位核对消耗、调拨与日末余额

| 观察到的情况 | 修改位置、原因与约束 |
|---|---|
| 英军第 21 集团军群的总部旅基础消耗 -0.14，编制需求 -0.22。将负消耗直接当作调拨数会得到 -3.30 的 15 天随行物资；把它改成 0 则会成为免费补给。 | 按本轮确认，增加 [minimum_unit_supplies](Dillen-Game/common/static/definitions/supply.dstatic#L15) 和[必填十进制契约](Dillen-Game/common/static_contracts/static/schemas/supply.ddefschema#L15)，默认 0.05，必须大于 0。[基础属性](Dillen-Game/technology/native/algorithms/unit_attributes.dsource#L966)把初始化、重算和日结三处相同的供给基数计算抽成同一算子；先计入技术再取下限。付费部件在属性已知时也执行同一规则。保留总部旅原始零值、两种学说的合法减免及缺失标志。 |
| 仅在写入后截断负数会让回国时应转民兵的总部旅失去原判据；把等于下限的旅一律转编，又会误伤原本只有 0.02 的兵种。 | 参考 `OpenHOI3.Sim/Wars/CExile.cs` 的部队自身消耗判据。[付费小计](Dillen-Game/technology/native/algorithms/unit_attributes.dsource#L154)只算一次，写属性前取下限。另存[非正标记](Dillen-Game/country/contracts/components/force_military.dcomponent#L31)，每次刷新先清除；[回国](Dillen-Game/events/exile.dsource#L317)只读已就绪的判据，不从 0.05 倒推。`realFull233` 暴露旧版误判；`exilePositive234` 经 [SIA 受控算例](Project-Dillen/tests/assembly_exile_cases.hpp#L120)确认：修正前为负的总部旅转编且清除旧标记；原值 0.02 的旅保持原类型，付费属性与补给输入均为 0.05；普通步兵和他国部队不误转。 |
| 只改初始值还会在损耗、转运或部署时产生过小的消耗。 | [需求](Dillen-Game/country/native/initialization/supply_demands.dsource#L285)在普通消耗和战略转移各自完成倍率、实力与舍入后，按实际有数据的单个部件再取下限，合计编制不二次增收。规则在单位遍历外取得。[部署](Dillen-Game/units/native/production.dsource#L1267)按千分原值计算；[生产预览](Dillen-Game/assembly/production/production_figures.dasset#L80)按万分原值显示，仅对已知栏应用；登陆和将领 AI 读同源数据。无燃料需求仍耗油 0。 |
| 1944.6.22 第 144 小时：所有 10,156 个有类型部件实际都已结算，却有三个未清标志。 | 3 个是运输状态，不是重复编制。原路径把手动卸载与自动抵港混在一起，且延到日界再次要求乘员仍在本国所有且控制的终点。参照 `CTransport.Follow/GetOff`、`CMovement` 和 `CSupplyCarry`：[手动卸载](Dillen-Game/units/native/transport.dsource)及[计划撤销](Dillen-Game/units/native/ai_invasion_orders.dsource)不登记额外调拨。[舰队行进](Dillen-Game/country/mechanisms/algorithms/movement.dalgorithm)与[登陆及空降](Dillen-Game/units/native/sea_air_lifecycle.dsource)调用[共用领取算子](Dillen-Game/country/native/initialization/supply_network.dsource#L4338)。自动抵港在抵达时结海上释放和到港两笔，第一笔凭据留在 `carried.discharged`，重试不重复领取。每次最多转出来源池的可用余额；同池、无本地仓与未知输入分开处理。 |
| 日末仍有 SLO、GRE、FRA、BUL 等首都省库存为 -0.01，次日贸易会误判缺值。 | [日界库存](Dillen-Game/country/mechanisms/algorithms/daily.dalgorithm#L4051)在叛军处理后按 `CTick` 和 `CStockpile.HoldWithinBounds` 对真实首都省池已存在的 6 种物资及原有资金限制在 0～99,999；只清越界方向已存在的毫位余数，不生成库存、不抵销债务、不处理流亡私仓。**可用库存不是消耗率**：允许实际耗尽，绝不因消耗下限赠送 0.05。 |
| 1941.12.7 第 341 小时已任命但还未到首次授级日期的日本舰队指挥官导致回滚；1949 年后建国家缺有向关系行。 | [Lua 记录 §23.15](Project-Dillen原生lua桥接备忘录.md#L919)列出容量判据、经验入账和关系矩阵的区别。均在内容侧修复，未为此再次扩大工作量上限。 |

可选的全军检查：`python -B -X utf8 Project-Dillen/debug/clock_audit.py --date 1944.6.22 --player FRA --hours 120 126 129 144 168 --unit-supply-floor 0.05`。仅该选项会在每个检查点重取实际组件清单（编制会增减），逐个检查基数、已知需求、付费与有效属性、转编标记、燃料及携带／卸下的补给。无基数的编制汇总不强加下限。`paid_rates=0` 表示当次没有已生成的付费消耗值，不能代替改装或转编验证。检查完整性用，不用于计时。单次少量余粮、零油耗和事件 OOB 分别见[海运测试](Project-Dillen/tests/assembly_ai_sealift_board_cases.hpp#L372)、[抵达断言](Project-Dillen/tests/desktop_session_scenario.hpp#L1215)及[事件增援](Project-Dillen/tests/assembly_diplomacy_acceptance.hpp#L233)。

### 2026-12-28：六个正式书签、逐时账目与跨系统验收

**复现范围。** 使用同一份 Release 的 `project-dillen.exe`、`Dillen-Game/assembly/game.dsession` 和正式 258 次供给预热。构建目录 `build/frontend-test`，下述本机日志前缀为 `interfaces-`，不提交缓存和存档。内容标识 `aa8350f86e71edc655bca943315400ac3c6b64f77ce82141c99173dfb9231644`。打开 `DILLEN_INITIALIZATION_TRACE=1`。构建阶段用 `--initialize-only`，实局复用 `required`；`--window --headless --smoke` 是隐藏窗口的真实原生渲染，不是纯 CPU 模拟。

| 阶段 | 观察值 | 结论 |
|---|---|---|
| 冷生成 `first235.log` | 编译 1 次，共用世界基底 1 次，复用历史不变量 6 次，按日期绑定 6 次，保存并核验 6 份开局；六个日期各运行 67 个不同的初始化入口，同一日期无重复入口。 | [准备](Project-Dillen/src/Initialization_Layer/session_builder.cpp#L686)结束于 `openings_sealed: 6`。并行验收期间共 5,194,132 ms，包含全部日期的真实计算；不是单次玩家入局耗时，不据此宣称性能改善。 |
| 预热次数 | 按 1933、1936、1941、1944、1946、1949 的顺序，逐程序累计 subjects 为 23,395、23,599、34,653、43,601、28,253、28,193；executions 各多 352。 | 区别来自天气预热 1→96、供给初始两次 1→2、[迭代至收尾](Dillen-Game/country/native/initialization/supply_warmup.dsource#L61) 1→257（256 次推进及 1 次收尾）。subjects 是分阶段合计，不是不同实体的基数；不能把 96 或 257 当作整批对象被重建相同次数。 |
| 热复验 `official235.log` | 图形输入导出和准备命令分别命中内容，6 次开局命中；后者 30,454 ms 完成。0 次编译、构造世界或运行开局程序。 | 恢复、校验、上传仍有实际成本。缺全部内容的 `noPack235` 和仅缺开局的 `pending235` 均在开窗前失败，即使环境给 `auto` 也不回退编译。 |
| 正式选国路径 `realOpening235.out` | [切换测试](Project-Dillen/tests/desktop_session_scenario.hpp#L7257)依次选择 1936、1941、1944、1946、1949 和 1933；6 次 `DESKTOP_WORLD select opening_activated`，0 次初始化或保存开局。继续点选部队、设置空军任务、跨过 24 小时并保存。 | [选取](Project-Dillen/src/Initialization_Layer/session_builder.cpp#L797)只接受已准备的书签。区分 `DESKTOP_QUERY_PRELOADED` 的玩家读数，以及测试程序起始时单独执行的错误窗口名、配置验证；后两种不是切剧本编译。 |

**正式局还暴露了冻结清单缺口。** 1941.12.7 第 454 小时，旧 `march41_233.err` 在[登陆发令](Dillen-Game/units/native/ai_invasion_orders.dsource#L522)报告 `invoke_context program is not frozen`，并非预算耗尽。将[已有的三个命令](Dillen-Game/units/native/missions.txt#L16) `ai_invasion_clearance`、`ai_invasion_approach`、`ai_invasion_order` 纳入[根规则集](Dillen-Game/country/native/rulesets/native_world.druleset#L443)，同步包摘要，不在运行中查找或补编。核对静态 `invoke_context`／`context_condition` 2,040 处、430 个不同的字面目标，无漏选；另 81 处动态位置不能仅凭静态核对判定可达。

- [海运回归](Project-Dillen/tests/assembly_ai_sealift_board_cases.hpp#L285)要求实际登船、有计划和当前派单、目标匹配及 AI 控制，拒绝无效派单；再验证[仅 0.01 的余粮](Project-Dillen/tests/assembly_ai_sealift_board_cases.hpp#L372)不会凭消耗下限变成 0.05 的库存。`realFull235.out` 正式装配通过，146 个国家、92 个活动国家、10 个命令样本，包含事件编制、流亡回国和登陆回归。测试用[静态定义](Project-Dillen/tests/fixtures/native_event_session/static/definitions/territory.dstatic#L15)及包摘要补上同一个正值约束；[事件依赖清单](Project-Dillen/tests/native_event_dependencies.hpp)引入真实流亡、服役和释放首都池的算子，不删断言。
- `march41_235.ship`：JAP 舰队 `0xD1B80F4629DBFD2` 的运输占用在第 453～456 小时保持 194。第 453 小时是到港，第 454 小时已进入 `moving / invasion / approaching`，第 455 小时进度 9，第 456 小时走完一段、下一段进度 4.67。命令已转成有效任务，不要求一次性派单列表继续持有该命令。这个证据不等于登陆成功。
- `march44_235.ship`：1944.6.22 第 126 小时，ENG 编制 `0x6EDFEA0E7EF96164` 实际交卸和随行物资各 1.20、燃料 0；第 129 小时另两支美军完成交卸，三支均为 `settled_port_delivery` 且无待处理标志。补给基数 0.05，经倍率与舍入后的日消耗 0.08，15 天携行量 1.20，不能把三者当成同一个值。
- `batches41_235.log`：`clock_audit.py --date 1941.12.7 --player CHI --hours 8 9 23 24 48 --unit-supply-floor 0.05 --compare-serial`。第 9 小时新增 1 个只有基数的部件，到第 23 小时累计 42 个，第 24 小时这 42 个均已结算；第 24 小时新建的 22 个在第 48 小时全部结算。没有以前已知的需求退回未知。含逐部件读数的 118,550 组组件快照及 384 组算法工作量，串行与默认完全相同。
- 追加三次独立审计（`--hours 24 48 72 --unit-supply-floor 0.05`）：`batches44_235`（FRA）、`batches46_236`（ENG）、`batches49_236`（USA）在第 24／48 小时新出现且只有基数的部件分别为 417／16、16／72、72／16。按实体 ID 追到下一检查点，609 个样本均已获得实际消耗，未删除、未跨两次日界仍待结算、未从已知退回未知。第 72 小时另有 0／14／32 个部件带付费基数；逐项核对基数、有效值和转编标记。三次各记录 576 项算法，最大单次 Lua 工作量分别为 1,032,896、1,092,943、1,038,067；父级拒绝或取消分别 3／4／0 条。复核局与下文串行对照、正式走时统计分开，不重复累计。

**默认线程对照。** 同一书签与玩家，默认进程对照仅设置 `DILLEN_WORKER_THREADS=1` 的进程。六组各取 0/8/9/12/13/23/24/48 小时，另六组取至 24 小时；每个点核对 146×11 个国家组件及世界时钟、供给状态。432 小时的 3,456 个 `(局、tick、算法)` 工作量、144,720 份对应组件输出摘要均相同。默认线程跟踪 1,161,951 条 Lua 调用，串行 1,128,359 条，相差 33,592 条；其中默认有 13 条父预算拒绝或取消，串行为 0。1941 组前 48 小时默认多 22,068 条，其中 `agents_weather_keys` 多 20,228 条。以父算法最终提交、账本和快照为准：有额外求值，不是同数额重复入账；抽样不是全世界逐字节或长期无误证明。没有调整线程、冲突重试及调度策略。

## 2026-12-25 复现入口与版本核对

本次核对代码及构建配置，**未重新计时或测内存**。下方各节是独立的历史对照，不把更换宿主前的版本、启动耗时、日结耗时和静态画面帧时混为一个基线。

| 要测的阶段 | 现行入口 | 对照必须固定的条件 |
| --- | --- | --- |
| 解析、冻结目录和历史准备 | [会话加载](Project-Dillen/src/Initialization_Layer/session_declaration_loader.cpp#L53) → [准备逻辑](Project-Dillen/src/Initialization_Layer/session_builder.cpp) → [产物存储](Project-Dillen/src/Initialization_Layer/product_store.cpp#L45) | 同一构建、会话和输入；记录 `DILLEN_INITIALIZATION_CACHE` 与 `DILLEN_INITIALIZATION_MODE`。可持久化时 `refresh` 强制重建、`required` 缺产物则失败、`auto` 允许回退、`memory` 不使用持久化缓存。模式不等于实测命中 |
| 日期世界 | `content.pack`、`history.pack` 与 `world-<摘要>` 为不同产物；[日期世界键](Project-Dillen/src/Initialization_Layer/product_store.cpp#L79) 包括日期、时钟及事件保留策略 | 正式声明未指定 `preview_until`，且 `require_native_binding`、`retain_all_sources`、`retain_events` 都为 `no`。有暂停点或保留策略不同的工具会话不能按正式会话推断缓存行为 |
| 无窗初始化与运行 | 同一 [正式会话](Dillen-Game/assembly/game.dsession) 和日期，`--initialize-only` 要求无延迟任务，`--no-prompt` 结合命令输入才可验证后续推进 | 分开记录准备、日期装配、开始、小时与日界；除完成 tick 数，还需检查机制 Fault 和业务状态。12 月 21 日的 AI 反例见下文，不能靠时钟仍走判断正常 |
| 图形准备与桌面 | [构建与启动](Project-Dillen/MAP_PORT_README.md)；当前离线写入和原生读入均为 `DILGL005`，包含图标锚点、边界交汇点和占领纹理参数；控制分组变化时可更新边界，不重建地表拓扑。下文 `DILGL003` 是当时版本 | 离线打包、首帧前 GL 编译与上传、交互帧耗时分开统计。历史 `build/frontend-test` 为本地构建路径，不是仓库随附的可执行文件或日志 |

运行时存档格式为 v8；存档、初始化产物和地图包不可互相替代。性能指标与内容缺口分开维护，见[接入进度记录表](Project-Dillen游戏原生内容接入进度记录表.md)。

## 2026-12-16 独立初始化层

本轮以 `0a9eb8df2` 为旧结构对照。目标是把编译结果、图形资源准备、开局历史和世界物化从正式运行路径分离；保持游戏专语为业务来源，不重建 apps，不更换图形宿主。以正式 Release 游戏无窗入口验证，不能把菜单就绪、首次开局、读档、日结或 GPU 帧时相互替代。

### 改动前基线

在原来的 `build/frontend-test` 原位重配 VS 2022 x64，启用地图、托管前端及测试，构建 `project_dillen_cli`（含正式图形依赖），不启动图形窗口。使用 `DILLEN_WORKER_THREADS=8`，1936.1.1，标准输入依次 save、quit；采样周期约 40 ms，私有内存是采样峰值，RSS 为进程报告的峰值工作集。计时从创建进程前开始，至退出为止，含写档、析构，不含构建和退出后的文件哈希。ready 取首次读到 stdout 就绪行的时间，第一轮未采该指标。

| 旧结构 | ready 秒 | 总秒 | CPU 秒 | 私有 MiB | RSS MiB |
|---|---:|---:|---:|---:|---:|
| before | — | 105.585 | 120.266 | 2663.77 | 2649.90 |
| before2 | 100.441 | 104.638 | 116.453 | 2663.51 | 2649.38 |

两份存档均为 134131692 字节，SHA-256 `512B6DC031E812B25198445E9B44AD19632A909CB652C0201B6A826AD9B5FC99`，Ruleset 指纹 `cdce41598c406bbe5dc68c0fb772fc4a`，tick 0、revision 1376、28612 实体、235568 组件、122316 关系、7 机制。对照日志在本机构建目录 `init-before.log` 和 `init-before2.log`，不是版本控制输入。

### 新边界与复现顺序

1. 声明入口读取 `.dsession`，校验源层和选择项。初始化层产出不可变内容、可选历史包和按参数寻址的完整世界；缺少产物时只能在这个阶段构建。新局选择先建立候选世界，成功才替换当前会话。CLI 和图形桥共用这个入口，不在游戏循环、按钮响应、Tick 中解析或编译规则。
2. 图形入口在同一准备阶段消费 Presentation 资产和候选世界，绑定 GUI、地图及查询，生成 FX 与几何。图形准备分为原生部分、托管 CPU 部分和依赖设备的上传；不是在 Kernel 中引入渲染器。纯 CLI 没有图形设备且不请求地图，不能把它的时间冒充图形就绪时间。
3. 正式游戏的 `Begin` 接管已完成的世界。保留工具原有的分段预览 API，但正式声明不再暂停在生命周期中途。`--initialize-only` 对仍有未完成初始化的预览报错。已有存档可直接装入冻结内容，不先开一次新局。
4. 正式 `Runtime` 仍负责执行已编译语义、查询变化中的世界、更新投影和运行时事务。初始化层也使用同一个执行器在隔离世界中执行初始程序，不复制游戏规则。这里的“不在运行时编译”指正式模拟、投影和绘制不将游戏源文件、语义 IR、FX 当作待编译请求，不指移除 JIT、显卡驱动或离线构建所需的编译器。

### 改动文件、关键代码、原因与预期

下文路径相对 `Project-Dillen/`；`.{hpp,cpp}` 表示同名两个文件。整个目录记为 I = `src/Initialization_Layer/`，不改规则计算参数、预算、历史数值或本地化。

| 文件 | 代码变更 | 原因与预期 |
|---|---|---|
| `src/CMakeLists.txt`、`I/CMakeLists.txt`、`src/host/CMakeLists.txt`、`tests/architecture_guard_probe.cpp` | 注册 `project_dillen_initialization`、`dillen::initialization`；Host 单向依赖它，初始化层依赖 Connector、World、Runtime、Persistence。新目标私有 C++20。守卫禁止 Runtime 反向引用初始化层、初始化层反向引用 Host。 | 将生命周期与 CLI 分开；不把解析器依赖放入执行层。接口文件包含名保持不变，CMake 传递包含目录。 |
| `src/host/standalone_session.{hpp,cpp}` → `I/standalone_session.{hpp,cpp}`、`I/session_builder.cpp`；同目录迁移 `standalone_memory_profile.{hpp,cpp}`、`world_clock.{hpp,cpp}` | 拆出 Prepare、BuildBaseline、StartPrepared、RestorePrepared、RunInitialPrograms；保留会话拥有内容且先销毁 Runtime 再销毁 Catalog 的顺序。源层实际目录在持久化前绝对化。 | 解决命令行相对路径打包后图形宿主从另一工作目录拼出双重内容根的问题；世界构造、时钟、历史与编译不再属于 CLI。 |
| `src/host/declared_session.cpp`、`src/host/standalone_main.cpp`、仓库根 `Dillen-Game/assembly/game.dsession` | 普通声明启用产物，加入 prepare-only 的 CLI 入口 `--initialize-only` 和直接 `--load`；移除正式 `preview_until`。 | 避免按开始键后再跑余下开局程序，读档不再先跑开局。首次无包的书签选择需要计入准备耗时。 |
| `I/input_manifest.{hpp,cpp}`、`I/product_store.{hpp,cpp}` | InputFingerprint 按源层挂载和覆盖规则选择文件，按实际文件去重、并行分块摘要、确定性组合。键还包括根规则、扩展和 CMake 生成的 ABI 标识。ProductStore 在本地缓存目录写临时文件，关闭后同目录改名；读取验证长度及绑定身份、产品名、载荷的 SHA-256。 | 避免按时间戳误用旧包，构建发布前复核输入。不是跨机器 ABI 或签名机制，只使用本机可信产物。输入校验仍有文件枚举和读字节成本，不是常数时间。 |
| `I/archive.hpp`、`I/catalog_archive.{hpp,cpp}`、`I/native_archive.{hpp,cpp}` | 按字段归档，按类型和共享对象身份编号，作用域、谓词、效果子树延迟遍历；Native 文档的 SourceBuffer、Token、时间线、编制选择等用索引恢复，MechanismValue 集合显式栈遍历。恢复后重建派生索引，不写地址、句柄或内存布局快照。 | 避免沿共享模板的每条调用路径递归复制，避免深树直接消耗线程栈。检查越界、重复键及尾部数据。 |
| `I/prepared_content.{hpp,cpp}`、`src/kernel/package_lock.hpp`、`source_lock.hpp`、`static_definition_registry.hpp`（后三者均在 `src/kernel/`） | 只允许 InitializationAccess 归档私有冻结状态。Content 与 History 分包，书签命中不用反序列化历史，首次缺失书签从 History 恢复不变切片，复用该会话的基线。 | 运行对象不持有编译工作区，固定定义不随日期重新解析。按日期、时钟及事件策略分隔世界，使用正式持久化服务验证和恢复。 |
| `src/kernel/frozen_runtime_catalog.{hpp,cpp}`、`runtime_compiler.cpp`；`src/runtime/semantic_algorithm_executor.cpp` | 冻结和恢复后建立静态定义等值过滤索引，只对 IR 实际用到的一列/两列建立有序候选，能用时跳过不匹配区间，不支持时保留原求值。 | 一次建立有序索引换多次查询，保持候选顺序和预算约束；不缓存可变世界查询结果。 |
| `src/world/world_transaction_executor.{hpp,cpp}`、`src/runtime/kernel_runtime.{hpp,cpp}`、`src/kernel/world_event.hpp`、`I/session_builder.cpp` | 复用 EvaluateTransaction，TryApplyContextBatch 用 WorkingWorld 逐主体重验前置条件、独立预算、按顺序对工作副本写入，字段变化只计数，整批成功才提交和发布快照。保存逻辑 revision、命令、事件序号。 | 消除每个主体重复复制并发布整个世界。限 tick 0、DispatchOnly、无命令和事件算法监听的初始化程序；其余仍走完整事务。一个主体失败即丢弃整批，不用于并行重排、普通用户操作或日结。 |

复杂度按挂载数 F、实际输入字节 B、共享图节点与边 V/E、索引列长度 N、命中数 K 计。文件摘要读入量与 B 线性相关，排序通常为 O(F log F)，另计路径模式/挂载层匹配。共享图遍历按唯一对象、边和字段量计，不按展开的路径数计；有序表仍需比较。单列建索引 O(N log N)，命中区间检索 O(log N + K)，不包含谓词剩余工作。批处理按原主体序执行，省去中间发布，不消除专语程序本身的循环；不将所有游戏算法宣称为线性。

`src/parser/connector/authoring_pipeline.cpp` 在收集 Presentation 时以本轮名称集合判重，保留原声明顺序和重名诊断，将逐条扫描此前全部资产的 O(P²) 改为 O(P log P)。`I/catalog_archive.cpp` 对有共享根的持久 List/Object 也按存储身份分配引用号，使用完成标记在子节点恢复后才允许反向复用，遇到未完成引用或类型错配就拒绝。这样同一子集合被多次嵌套引用时不按树复制；不对普通标量建立引用表。

### 图形初始化清单

以下路径以 `Project-Dillen/lib/` 为基准，G = `map/godot/`，O = `map/godot/OpenHOI3/`。原生层继续负责声明和世界查询，托管层消费 CPU 图形产物，未替换已有图形宿主。

| 文件 | 代码变更 | 原因与预期 |
|---|---|---|
| `presentation/gui_asset_catalog.{hpp,cpp}`、`presentation/gui/gui_interpreter.{hpp,cpp}`、`presentation/gui/gui_data.{hpp,cpp}` | GuiAssetCatalog 校验并共享已解释目录，准备窗口布局、模板、默认数据、窗口和列表条件。GuiConditions 索引条件及其叶子，正式已绑定注册表不临时解析复合条件。 | 同一声明不因每次打开窗口重新解释；运行中按数据与窗口大小求值，而不是缓存一次命中结果。未绑定的独立工具仍有原来的纯文本求值入口。 |
| `desktop/desktop_model.cpp`、`interaction/gui_command_router.{hpp,cpp}`、`gui_query_publisher.{hpp,cpp}`、`gui_text_publisher.{hpp,cpp}`（后三组在 interaction） | DesktopModel::ReadOnly::Prepare 绑定本地化、条件、查询、命令、交互和文本。按冻结目录、界面身份、根目录、解释器匹配复用；查询字段路径及条件提前分解。 | 共享不变执行计划，发布值、命令资格、当前主体和选择状态仍随世界实例独立更新，不能跨书签串数据。 |
| `desktop/desktop_gui.cpp`、`desktop_gui_fonts.hpp`、`desktop_gui_layout.hpp`、`desktop_gui_textures.hpp` | 预绑定窗口、位图字体、静态纹理及按钮/蒙版效果，按来源复用。 | 防止首次交互才开始编译静态效果；字体的动态字形、视口布局及动态资源名仍按实际数据求值。 |
| `map/native/dillen_map_bridge.cpp`、`dillen_gui_bridge.cpp`、`dillen_gui_session.hpp` | Prepare/Select 创建候选，LoadStatic、BindMap、PrepareGui 先于 Activate，GUI 关闭不丢失可复用的静态准备，移除同一会话中重复投影。 | 激活和刷新不沿用旧世界引用，静态资源和查询在选世界阶段就绪。 |
| `map/native/desktop_map_projection.{hpp,cpp}`、`map/asset/map_mode.{hpp,cpp}`、`map/interaction/map_entity_index.{hpp,cpp}` | DesktopMapProjector 拆分 Prepare、BindCatalog、Project；提前绑定模式、静态 ID 与边界查询；保留按发布版本失效的世界投影。 | 取消因一次刷新就重新建立地图模式和编译查询的路径。 |
| `map/native/map_area_layout.{hpp,cpp}`、`map_text_layer.{hpp,cpp}` | 分离静态格点和地名绑定、区域连接、测量与当前排版。 | 对静态几何和文本来源复用索引，而非把动态国界直接当成常量。 |
| `G/Dillen/Host/MapHost.cs`、`MapResources.cs`、`GuiCanvas.cs` | LoadMap 编排 Prepare、Select、OpenGui、MapResources.Load、PrepareImages；分离保留的 Session、设备上传与一次性 CPU 对象。新增 `--prepare-only` 在 CPU_READY 后退出。 | 可不开窗测完整 CPU 准备；不把 CPU 阶段当成 GPU 首帧。 |
| `O/Content/CPreparedFile.cs`、`O/Content/Map/CMap.Dillen.cs`、`CMapCache.cs`、`CBorderCache.cs` | 按程序集 MVID、地图输入摘要分目录，校验缓存、地理、邻接、边界及水体，临时文件替换，保持原有地图缓存完整性检查。 | 避免重复扫描栅格和构造边界。原始地图缓存保留自己的文件清单与互斥机制。 |
| `O/Content/Map/CArrowTypes.cs`、`CBillboardTypes.cs`、`CProjectionTypes.cs`、`O/Content/BattlePlans/CPlanObjectTypes.cs`、`G/Dillen/Rendering/DillenPathGraphics.cs` | 共用一次读取的 GFX 声明和签名生成路径、箭头、投影及计划对象数据。 | 避免各类型重复遍历和解析同一套接口源。 |
| `O/Gfx/CPreparedEffects.cs`、`CEffectShaders.cs`、`CTextureManager.cs`、`O/Map/CMapSurfaceEffects.cs` | 枚举实际使用的 FX 请求，以技术、设备状态、通道等区分变体，验证主文件和被包含文件摘要；冻结翻译、身份着色代码和 uniform/纹理绑定表；按代码复用设备着色器。 | 材质查找只读取准备好的变体；严格模式缺包或过期报错，不在绘制循环翻译 FX。 |
| `O/Map/CMapSurfacePreparation.cs`、`CMapSurface.cs`、`CMapSurfaceDillen.cs`、`CSurfaceTile.cs`、`CMapSurfaceBattlePlans.cs`、`O/Interface/Map/CTreeField.cs` | PrepareSurface 生成或恢复地块、海洋、河流、海浪、树木与采样数据；结构与着色器输入关联。 | 把静态网格准备从场景建立中提取，保留原地图算法和数据解释，设备对象仍在主线程上传。 |
| `G/Dillen/Rendering/CMapSurfacePaths.cs`、`DillenMapPicking.cs`、`DillenPolarCaps.cs`、`DillenVisibility.cs` | 使用已准备的路径、身份色编码、极区几何和可见性输入。 | 不在交互时重新解释静态来源；实时镜头裁剪、路径变化和拾取本身仍为动态执行。 |

### 产物边界与失败策略

- 默认 `auto`：在准备阶段命中则读取，否则生成。`refresh`：重建内容、所选书签及本层托管图形产物。`required`：只接受已准备产物，未提供适用声明、缺少所选书签或已过期的 FX 均拒绝；非正式工具不要继承此变量。`memory`：跳过本层持久化，用于测无产物路径。原有地图的底图文件缓存独立于本层，仍由地图组件管理。
- 原生根由 `DILLEN_INITIALIZATION_CACHE` 指定，未配置则使用用户本地缓存，不放入内容根。`<identity>/content.pack` 存冻结 Catalog、静态定义、交互源、来源索引、Presentation 声明和初始化入口；`history.pack` 保存日期输入、装配来源与已解析的历史效果；`world-<参数摘要>` 为正式存档载荷加缓存信封。输入身份含物理根目录，移动内容目录应重建。不要手动改包或把它当作公共存档格式。
- 托管根由 `--cache-root` 指定。图形缓存是独立阶段，严格模式需要先在同一地图根完成一次完整图形准备。GUI 目录、条件表、字体和查询计划属于进程内只读产物；并非把所有图形对象强行写入同一个 .pack。跨进程仍需装载/校验资源、解析入口声明并进行 GUI 和设备相关准备。
- 失败不回退到运行中编译。更换构建或输入后请先以 auto 在初始化阶段准备，必要时 refresh。单文件替换不是多文件全局事务，部分产物存在时不视为对应书签已就绪。发布序号是进程内查询快照代数，不等同于存档中的权威 revision。

### 交接和诊断

- `I/session_declaration_loader.{hpp,cpp}` 从 `src/host/declared_session.{hpp,cpp}` 提取 LoadSessionDeclaration，沿用同一语法前端；Host 只调用该接口。正式 Begin 成功或从未开始状态直接装档成功后调用 `StandaloneSession::ReleaseStaging`，锁内移走可再生的历史基线，锁外释放，已有读取者的共享引用不失效。以后返回选国仍可从包恢复。无磁盘的工具路径不能丢掉唯一副本。
- 冷构造核心路径：`Prepare → Resolve/Freeze → BuildBaseline → StoreContent → StartPrepared → RunInitialPrograms → Save`。已准备路径：`Prepare → RestoreContent → StartPrepared → RestorePrepared → Begin`。已准备的存档装载路径：`Prepare → RestoreContent → Load → RestorePrepared`，无需书签。
- 冷路径保留脚本预处理失败、不可用交互和源位置的诊断，不把“建立产物”误报成“每个事件都已具备可执行后果”。例如旧源中未闭合块及未冻结事件目标仍会报原诊断。
- 原生目录预载报告三项未登记：`GFX_unit_types_strip`（原图形声明在 `presentation/interface/provincepanel.gfx`），`GFX_bp_open_manager`、`GFX_bp_toggle_visible`（在 `presentation/interface/battleplansinterface.gfx`）。这与磁盘文件缺失不同；本轮没有绕过内容白名单或改写业务资源。托管 GFX 读取另外提示 `eu3dialog.gfx:198` 孤立分号。未改动本地化、历史或图片，不将这些提示当作冷/热计时错误。
- 若要回退代码，要把正式声明、CMake、Host/初始化层、运行库索引及批处理、桌面与地图宿主作为一组恢复到基线，不能只移除初始化目录。旧缓存不是源文件，程序版本变化后键失效；旧版存档用原生持久化格式独立保留。所有旧结构数字先在本轮修改前于同一构建目录实测，不以已有游戏日志替换本次基准。

### 复现步骤（PowerShell，仓库根）

本机 i9-13900HX，24 核 / 32 逻辑处理器。VS 2022 x64，C++ Release、项目自带地图构建目标的托管 Debug，.NET SDK 8.0.428、Godot 4.7.2 stable mono。本机工具在下列路径，其他机器按安装位置替换。构建仅覆盖既有项目，不生成独立测试程序。

```powershell
$build = (Resolve-Path build/frontend-test).Path
$tool = "$build/toolchain"
$cmake = "C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
$godot = "$tool/Godot_v4.7.2-stable_mono_win64/Godot_v4.7.2-stable_mono_win64.exe"
$env:DOTNET_ROOT = "$tool/dotnet"
$env:PATH = "$tool/dotnet;$env:PATH"
$env:DOTNET_CLI_HOME = $tool
$env:NUGET_PACKAGES = "$HOME/.nuget/packages"
$env:DILLEN_WORKER_THREADS = '8'
$env:CL = '/MP3'
& $cmake -S Project-Dillen -B $build -G 'Visual Studio 17 2022' -A x64 -DDILLEN_BUILD_MAP_RENDERER=ON "-DDILLEN_DOTNET_EXECUTABLE=$tool/dotnet/dotnet.exe" "-DDILLEN_GODOT_EXECUTABLE=$godot" -DBUILD_TESTING=ON
& $cmake --build $build --config Release --target project_dillen_cli --parallel 10 -- /v:minimal "/p:CL_MPCount=3"
$exe = "$build/bin/Release/project-dillen.exe"
$session = 'Dillen-Game/assembly/game.dsession'
$env:DILLEN_INITIALIZATION_CACHE = "$build/initialization"
$env:DILLEN_INITIALIZATION_TRACE = '1'
```

同一工作负载：每次启动一个全新进程，按顺序执行，不与构建或其他测例并跑。旧版在改动前不设缓存变量，保持相同日期、线程数和标准输入。下面是最短复现；精确采样用 Diagnostics.Process，UseShellExecute=false、CreateNoWindow=true、重定向标准流，异步读 stderr 和 stdout 首行，启动时用 Stopwatch 计时，写入 save、quit 后关闭 stdin。每次 WaitForExit(40) 未退出即 Refresh()，记录 PrivateMemorySize64、PeakWorkingSet64 的最大值及最后一次 TotalProcessorTime。stdout 首行异步任务完成时记录 ready；进程退出停表，之后做文件摘要。因缓冲与采样，ready 不当作精确函数耗时。

```powershell
foreach ($policy in 'refresh','required') {
    $env:DILLEN_INITIALIZATION_MODE = $policy
    $save = "build/frontend-test/init-$policy.sav"
    Measure-Command { @("save $save",'quit') | & $exe --session $session --date 1936.1.1 --no-prompt }
    Get-FileHash $save -Algorithm SHA256
}
$env:DILLEN_INITIALIZATION_MODE = 'auto'
& $exe --session $session --date 1933.1.1 --initialize-only --no-prompt
$env:DILLEN_INITIALIZATION_MODE = 'required'
'quit' | & $exe --session $session --date 1933.1.1 --no-prompt
'quit' | & $exe --session $session --load build/frontend-test/init-refresh.sav --no-prompt
```

严格缺包检查：在一个新缓存身份下，仅有 1936 包、尚未生成 1933 包时，把 1933 的 `--initialize-only` 改在 required 下先执行一次；预期退出 3、`bookmark_miss`，不得出现 `resolve_and_freeze` 或 `initialize_program`。再按上文 auto、required 顺序执行。

```powershell
$mapArgs = @('--headless','--path',"$pwd/Project-Dillen/lib/map/godot",'--','--prepare-only',
    '--native',"$build/map-host/native/Release/dillen_map_bridge.dll",
    '--session',"$pwd/Dillen-Game/assembly/game.dsession",'--date','1936.1.1',
    '--cache-root',"$build/init-surface-final")
foreach ($policy in 'auto','required') {
    $env:DILLEN_INITIALIZATION_MODE = $policy
    & $godot @mapArgs
}
```

全程无窗口。图形阶段只到 DILLEN_MAP_CPU_READY；地理、FX 和地表均有独立命中指标，图形阶段应在同一原生内容与书签已就绪的前提下比较。使用不同的 `--cache-root` 可观察从零创建底图文件的成本，已有底图与新建底图不要合并统计。

### 无窗性能实测与旧结构对照

2026-12-16，沿用上文采样方法。下表每行对应 `build/frontend-test/init-<case>.log`，构建记录 `build/frontend-test/initialization-handoff.log`。以秒为单位，内存以 MiB 为单位。日志、包和旧版实测基准档 `build/frontend-test/init-before.sav` 是本机产物，不作为项目输入提交。只测正式入口，不含单独测试程序。

| case（1936.1.1） | 策略 | ready | 进程总耗时 | CPU | 峰值 Private | 峰值 RSS |
|---|---|---:|---:|---:|---:|---:|
| before | 旧结构 | — | 105.585 | 120.266 | 2663.77 | 2649.90 |
| before2 | 旧结构 | 100.441 | 104.638 | 116.453 | 2663.51 | 2649.38 |
| cold-final | refresh | 50.841 | 52.730 | 64.609 | 2677.36 | 2664.32 |
| cold-repeat | refresh | 49.452 | 51.289 | 65.047 | 2686.07 | 2672.40 |
| hot-final | required | 4.705 | 6.426 | 7.750 | 2293.14 | 2348.98 |
| hot-repeat | required | 4.532 | 6.220 | 7.266 | 2417.48 | 2348.65 |
| load-final | required，读旧版档再保存 | 4.346 | 6.071 | 7.328 | 2418.01 | 2349.38 |

- 同口径新局各两次，进程总耗时均值 105.112 → 52.010 → 6.323 秒。相对旧结构，强制重建减少 50.52%，严格复用减少 93.98%（约 16.62 倍）。CPU 均值为 118.36 → 64.83 → 7.51 秒。ready 旧结构仅有一次 100.441 秒；新版重建与复用均值分别为 50.147、4.619 秒。没有清空操作系统文件缓存，refresh 指强制重建中间产物，不代表机器冷启动。不同进程的系统负载、采样偏差仍存在。
- 峰值 Private 的两次均值 2663.64 → 2681.72 → 2355.31 MiB。**重建峰值上升 0.68%**，复用下降 11.58%；不能把复用时的节省算作首次构造内存的改善。
- 七次 1936 保存长度及 SHA-256 均与改动前基线相同；含旧档直读重存。初始 tick、权威 revision、指纹、实体与关系计数一致。旧结构、重建、复用的进程内 publication 分别为 1780、40、2，反映批量发布与读入快照的次数差别，未改变序列化结果。此结论限于这些开局存档，不替代全量玩法回归。

#### 冷路径、缓存隔离与换剧本

- cold-final：输入身份 0.781 秒，编译完成累计 10.006 秒；8 次语义构造，1082 次上下文依赖扫描。内容落盘区间 11.211 至 13.893 秒，日期历史绑定 102489 次写入；37 条初始化完成记录为 `batch=yes`。初始化完成 48.908 秒，书签落盘 50.665 秒。耗时仍集中在 `political_producers::initialize`、`finish_spy_opening`、`supply.sources::refresh`、`startup_production::initialize`（约 6.37、6.24、5.92、3.01 秒）。
- hot-final：输入身份 0.794 秒，`content_hit` 2.657 秒，`bookmark_hit` 4.666 秒，未重新冻结、绑定历史或执行初始化程序。此版原生内容键为 `0eb27470733a79a8dd7b88cb06c93b45bd6d8005116a455f85a0c99195a8ebce`。两个包与 1936、1933 两个世界分别为 283452741、99024618、134131756、132397636 字节，合计约 619 MiB，未含图形缓存。
- no-world：仅有 1936 产物时严格请求 1933，3.008 秒后 `content_hit → bookmark_miss`，退出 3，未回退到编译。date-final：auto 准备 1933.1.1，命中公共内容与历史包，只为新日期构造世界，进程 41.133 秒，峰值 Private 2312.53 MiB。hot33-final：严格复用该日期，ready 4.626 秒，总计 6.296 秒，峰值 Private 2281.42 MiB。1933 档 SHA-256 `988159FBA0DA5A9A52E4FA9229BF5E26C310A5A98003BAADDD828A7F810F7154`，仅供新版复现，不是与旧版 1933 的比较。

#### 图形准备和跨日分开计时

图形均从已准备的 1936 原生世界开始。gfx-refresh 是空图形缓存目录下的 auto，gfx-repeat 是相同目录的 required，各一次。下表为各阶段累计时间；总时间含退出。两次均为 1774 图块、1831 纹理，退出 0。

| case | 原生准备 | 选择完成 | GUI 预载 | CPU 地图就绪 | 进程总耗时 | CPU | 峰值 Private | 峰值 RSS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| gfx-refresh | 4.372 | 10.055 | 10.095 | 19.784 | 21.058 | 27.000 | 4621.20 | 4675.85 |
| gfx-repeat | 4.451 | 11.588 | 11.642 | 13.808 | 15.009 | 16.703 | 4351.74 | 4398.61 |

地理和地表的 reused 均由 0 变为 1，FX 变体复用由 0/126 变为 126/126。GUI 预载后至地图 CPU 就绪由 9.689 秒降为 2.166 秒，选择及 GUI 准备本身仍占时间。旧结构没有同口径的 CPU-only 图形入口，故仅给出新版两种模式；未测驱动编译、上传、帧率或画面正确性。

`init-ticks-final.log`：严格复用 1936，进程就绪后逐条发命令，从写入到收到每条回复计时。复现命令流：

```powershell
$env:DILLEN_INITIALIZATION_MODE = 'required'
@('tick 23','tick 1','status','quit') | & $exe --session $session --date 1936.1.1 --no-prompt
```

前 23 tick 合计 2.589 秒，第 24 tick（日界）24.970 秒，合计 27.559 秒，不含启动。退出 0，tick 24、revision 1384、publication 28、queued 0、events 0，峰值 Private 2461.48 MiB，RSS 2465.53 MiB。该次未重跑开局准备。没有同条件旧版跨日对照，不能从开局性能改善推导日结加速；日界仍是显著耗时项。

## 2026-12-16 第二阶段：单一原生图形执行

本节接在上述初始化层工作树之后，取代上一节中关于“保留图形宿主”、托管启动、CPU-only 图形测试命令的部分，不改写上一阶段的历史测量。改造前基线不是单独检出 `0a9eb8df2`：还包括第一阶段尚未提交的初始化层和地图准备改动。迁移前已把原宿主目录及旧探针归档到本机 `%TEMP%\Dillen-map-source-before-native-20261216130622.zip`，按条目核验 193 份源文件。此档仅供本机对照，不是交付依赖，不依赖它构建。旧生成物与工具链不是发行目录的一部分。

### 执行边界与文件变更

以下相对 `Project-Dillen/`，M = `lib/map/`，P = `lib/map/prepare/`，O = `lib/map/prepare/OpenHOI3/`。游戏规则、FX 源、GUI 布局、本地化与世界更新频率不由后端重定义。

| 文件及关键代码 | 做了什么，为什么做 | 预期与约束 |
| --- | --- | --- |
| `CMakeLists.txt`、`CMakePresets.json`、`lib/CMakeLists.txt`、`M/CMakeLists.txt`、`M/native/CMakeLists.txt`、`lib/presentation/gl/CMakeLists.txt`、`Launcher/main.cpp` | 去掉旧宿主、托管桥动态库和双后端开关。地图配置构建 `project_dillen_desktop`，静态连接 native、GUI、SDL3 和 OpenGL；`--window` 直接进入原生入口，普通 CLI 保留。指定 `DILLEN_GRAPHICS_SESSION` 才启用构建期的 `project_dillen_graphics`。 | 不启动子进程，不部署引擎、场景工程、C# 运行库或额外窗口程序。已持有匹配包时可将该会话变量置空，只构建 C++，以 `--graphics-package` 指定包。 |
| 删除 `M/godot/` 中的旧场景、脚本、工程、运行宿主。保留移植代码于 P，见 `MAP_PORT_README.md`、`M/native/README.md`、`P/RESOURCE_CONTRACT.md`、O 下来源清单及许可证 | 不把原先整套 OpenHOI3 生成逻辑丢掉重写；只把地理、网格、FX、纹理解码等 CPU 代码变为离线生产者，删除其场景节点和设备 API 依赖。 | `P/Graphics.csproj` 使用普通 `Microsoft.NET.Sdk`、`net8.0`，仅构建机生成图形包时需要。历史报告中出现旧后端名称、架构检查中禁止旧目录，均不是可执行依赖。 |
| `M/native/dillen_map_bridge.cpp` 的 `dillen_map_prepare`、`dillen_map_export_inputs`、`dillen_map_digest`，`M/contracts/dillen_{map,gui}_bridge.h`、`M/contracts/map_snapshot.hpp`、迁至 `lib/desktop/desktop_map_projection.{hpp,cpp}` | 复用 `DeclaredSession::Prepare` 与已有的资源身份、索引、摘要；离线导出 `metadata.json`、省份栅格 `1.bin`、来源表 `2.bin`、`resource-*.bin`，不必选国或启动 GL。投影与桥契约分层，不让 GL 持有权威世界。 | 构建和游玩共用同一套省份身份。仍有进程内原生接口，已没有逐帧 C++ / C# 编组、P/Invoke 或托管对象驻留。 |
| `P/Program.cs`、`P/Dillen/Host/MapResources.cs::Write`、`P/Dillen/Rendering/{DillenPathGraphics,DillenMapShaderAdapter}.cs`、O 下 Content、Gfx、Interface、Map | 以地理输入摘要准备地形、省份、河流、边界及图形资源。保留贴图优先级、北起行翻转、极区色、原 FX 技术及材质状态。按小端 `DILGL003` 写尺寸、来源表、极区色、地图摘要、纹理和 mip、程序、地表与路径；先写同目录唯一临时文件，关闭后替换。 | 避免发布半包。缺省极区色用 `0xffffffff`，不与合法黑色混淆。地图南北方向依照每张资源声明，不翻转拾取和全局 UV。 |
| `O/Content/Shaders/CPreparedShaderWriter.cs`、`O/Gfx/CPreparedEffects.cs::Write`、`O/Map/CMapSurfaceEffects.cs` | 离线枚举 technique、pass 和状态变体，将同源顶点/片元代码去重，写出 GLSL 及独立的采样、混合、深度等绑定。保留原 FX 的坐标解码、光照、色彩函数和层次，适配最终投影、纹理数组、身份输出。 | 同程序不同材质状态不能误合并；正式会话不读 FX 源做翻译。驱动相关的编译链接仍须在 GL 上下文中做，在首帧前一次完成，不是跨显卡通用二进制。 |
| `O/Map/CMapSurface.cs`、`CMapSurfacePreparation.cs`、`CMapSurfaceWriter.cs` 的 `PrepareSurface`、`BufferBank`、`MeshData` | 原地表、海面、水界、海岸、树、河流、极区等算法在构建期运行。按顶点通道掩码交织，校验三角索引，按 16×1024×1024 个 32 位字（64 MiB 数据）限制分组，写入切片、包围范围、海雾等采样数据。 | 不为每块地图建节点、材质、独立 VBO；正式启动不重新寻迹、三角化或逐顶点拼装静态地图。包更新时仍需做离线排布；移动路线、文字等随状态变化的内容不冻结成静态地图。 |
| `M/gl/surface_device.{hpp,cpp}` 的 `Prepare/Programs/ReadBanks/Seal` 和 `M/gl/surface_renderer.{hpp,cpp}` 的 `State` 构造 | 包签名、尺寸、地图资源清单摘要、完整来源 ID 与会话比对，检查块边界及切片。启动时一次创建静态 GPU 缓冲、纹理数组、共享程序、采样器；解析切片后封存，缺包或未注册技术报错。 | 不存在运行时缺包自动启动离线工具的路径。身份校验不是对整个文件做密码学认证；需验证发行文件完整性时另核 SHA-256。 |
| `M/gl/surface_state.{hpp,cpp}`、`surface_renderer.{hpp,cpp}`、`surface_overlays.{hpp,cpp}`、`surface_device.cpp::Stage/UploadVisibility/Batch` | 同一相机快照驱动球面、平面及连续形变、接缝副本与保守可见性。按材质、纹理数组与缓冲分组，用 `glMultiDrawElementsIndirect`；不同帧复用未失效的可见指令。按修订更新颜色、边界、视野及路径，单次选省只修补旧/新查色表位置。 | 减少提交、材质重复和静态图层常量重复上传；指挥链、路径条带和指向符按原视图绘制，不再维护一台额外场景相机。 |
| 删除 `M/gl/gpu_picking_gl.{hpp,cpp}`，更新 `M/interaction/gpu_picking.hpp`；`surface_device.cpp::QueueHover/PollHover`、`surface_renderer.cpp::Pick` | 同一地表通道写颜色和 `R16UI` 密集身份，非地表层不改身份；悬停按像素和视图版本使用三槽 PBO、fence，点击从当前身份附件精确读取一个像素。 | 不再有独立拾取视口、二次地表绘制或整屏读回。点击是同步 1×1，悬停异步；调试 PNG 和验收区域采样不计入拾取。 |
| `M/desktop/map_host_launcher.cpp::Desktop`、`map_session.{hpp,cpp}`、`gui_canvas.{hpp,cpp}`、`lib/presentation/gl/gui_renderer.{hpp,cpp}` | 原生窗口接管鼠标、键盘、输入法、高 DPI、尺寸变化和退出。移交后单个工作线程拥有会话，发布 `RenderSnapshot`；主线程持不可变快照与 GL 上下文，按修订共享数组、保留未确认纹理页。GUI 在 `GuiCanvas` 构造时 `Open` 一次，重用纹理句柄和顶点区间，用 `UpdateVertices` 补变化段。 | 不跨线程保存可变容器借用指针，不在打开面板时创建着色器。仍会按需更新动态文字、输入、视口及 UI 顶点，不把它们计成静态场景。 |
| `debug/CMakeLists.txt`、`debug/map_host_smoke.hpp`、`tests/architecture_guard_probe.cpp`；移除旧 `debug/map_host_smoke.gd` 和 `.cmake` | 由测试构建的正式程序接受 `--headless --smoke` 并走 SDL、GPU 和原生会话。检查新模块边界以及禁止旧宿主回流。 | 不构建第二套游戏入口。旧脚本的扩展玩法场景未逐条复测；本轮覆盖下列图形、输入与面板路径，不作全业务回归声明。 |

### 复现步骤（仓库根，PowerShell）

本机使用已存在的 `build/frontend-test`，只覆盖此构建。下面假定 VS 2022 x64、CMake、.NET 8 SDK 可从 PATH 找到；本机实际 CMake 为 VS 自带版本，SDK 为 `build/frontend-test/toolchain/dotnet/dotnet.exe`。首次在旧缓存目录配置时可用 CMake 的 `-U '*GODOT*' -U DILLEN_BUILD_MANAGED_MAP -U DILLEN_BUILD_LEGACY_GL_HELPERS` 清除废弃配置项，不需要旧宿主工具。

```powershell
$build = [IO.Path]::GetFullPath('build/frontend-test')
$session = (Resolve-Path Dillen-Game/assembly/game.dsession).Path
$exe = "$build/bin/Release/project-dillen.exe"
$env:DILLEN_WORKER_THREADS = '8'
$env:DILLEN_INITIALIZATION_CACHE = "$build/initialization"
$env:DILLEN_INITIALIZATION_MODE = 'auto'
cmake -S Project-Dillen -B $build -G 'Visual Studio 17 2022' -A x64 -DDILLEN_BUILD_MAP_RENDERER=ON "-DDILLEN_GRAPHICS_SESSION=$session" -DBUILD_TESTING=ON
cmake --build $build --config Release --target project_dillen_graphics --parallel 10
if ($LASTEXITCODE) { throw 'Graphics build failed' }
Get-FileHash "$build/bin/Release/map.dgl" -Algorithm SHA256
& $exe --session $session --date 1933.1.1 --initialize-only --no-prompt
if ($LASTEXITCODE) { throw 'World preparation failed' }
$env:DILLEN_INITIALIZATION_MODE = 'required'
$env:DILLEN_INITIALIZATION_TRACE = '1'
$env:DILLEN_SMOKE_LAYERS = '1'
$env:DILLEN_SMOKE_PANELS = '1'
$env:DILLEN_SMOKE_LOBBY_CAPTURE = "$build/native-graphics-lobby.png"
$env:DILLEN_SMOKE_NEAR_CAPTURE = "$build/native-graphics-lobby-close.png"
& $exe --window --session $session --headless --smoke --capture "$build/native-graphics-verified.png"
if ($LASTEXITCODE) { throw 'Native smoke failed' }
cmake --build $build --config Release --target architecture_guard_probe --parallel 10
& "$build/tests/Release/architecture_guard_probe.exe"
```

正式交互使用 `& $exe --window --session $session`，不传测试开关。严格模式下其它日期也须先有对应的初始化产物；通常开窗不锁定仅验收所用的书签。更换内容时重建图形目标和对应世界；只改编译器或 FX、怀疑外部资源时间戳未纳入增量依赖时，可显式指定新的输出路径重做离线编译，不能在游玩时回退到源码。

构建期实质命令是 `project-dillen --session <会话> --export-map-input <构建目录>/graphics/Release/source`，再由 `dotnet <构建目录>/graphics/Release/offline/Graphics.dll --input <同一source> --cache-root <构建目录>/graphics/Release/cache --output <构建目录>/bin/Release/map.dgl` 输出。图形缓存不放在游戏根。构建日志 `DILLEN_GEOGRAPHY_PREPARED reused=1`、`DILLEN_FX_PREPARED variants=127`、`DILLEN_SURFACE_PREPARED reused=0` 指显式重建离线包时重用了地理并重新排布静态地表，不是进游戏后重建。原位再执行无改动构建，EXE 和包的最后写入时间均未变。包不是唯一运行输入：仍需会话、游戏数据及初始化层产物。

### 2026-12-16 原生设备实测

Release x64，NVIDIA GeForce RTX 4070 Laptop GPU，OpenGL 4.3.0 NVIDIA 560.94，1280×800，默认 1933，8 个工作线程配置。隐藏窗口仍创建真实 GL 设备。最终核验额外将子进程 PATH 限制为 Windows 的 System32 和系统目录，去掉 `DOTNET_ROOT`、`DOTNET_CLI_HOME`、`MONO_PATH`，确认找不到 dotnet，再按 required 模式运行。按约 50 ms 采样进程 `PrivateMemorySize64`，不是显存或工作集。

- 发行配置目录只有 `project-dillen.exe`（8,289,792 字节）和 `map.dgl`（939,282,541 字节）；`dumpbin /dependents` 是 Win32、OpenGL、MSVC/UCRT，未引用旧宿主、Mono、CLR 或托管桥。构建脚本及活动源码无旧宿主依赖。旧目录不存在。架构探针通过（399 源、217 头、22 原生模块），两条未归类头文件提示不计为越层。
- 图形包 SHA-256 `A3E48966C37C3298B24E773EBD3F9CE2DBFB29A394F23BC3FFDAE1E4712F6C89`，地图清单摘要 `ae127bc59b1aa74c68c954e012fe6d86b09bffad03771df2aeb643f1919c775f`，地理摘要 `DAC25B674D8D9393C45DD4C87A8F024AE5EEE95B0C7EDB874693F9582474D87C`。这是本轮数据的复现记录，不是源码内置常量。5616×2160，来源表 14,188 项（含保留值），1,831 张逻辑贴图；设备准备期登记 79 个纹理对象、1,774 个图块、15 组静态缓冲、127 个地图 FX 变体共享 29 个链接程序。GUI 程序另计，79 不含后建的帧附件、动态资源和 GUI。
- `native-graphics-verified.err`：输入识别 804 ms，content_hit 2,749 ms，首帧就绪 9,631 ms（均为启动起累计，含真实 GPU 上传和链接），完整隐藏交互、截图及退出 16,028 ms，峰值 Private 5,195.7 MiB，退出 0。前一次 `native-graphics-final.err` 9,699 / 16,123 ms，峰值 5,208.0 MiB。两个时间点不要相加。首帧地图提交 40；镜头到 0.07 后记录 16，保持视角的 60 帧可见性上传 0 次，实测该段 464 ms，含调试截图，不报成游戏 FPS。前一阶段 1936 的 13.808 秒是 CPU-only、不同书签，不作为同口径加速比；未据此推断日结或仿真速度。
- 主菜单进入单人选国，书签拦截拖动、右键不拖图、中键平移、滚轮缩放均通过；13029 拾取拒绝，4542 选中，异步悬停也是 4542；进入游戏后为暂停态。地形、简化地形、外交、区域、补给、基础设施、胜利点、资源、政治九次切换的模式 ID 与预期一致。外交、生产、科研、政治、情报、战区均从关闭状态点开再关闭，中心采样 6,144 像素，打开改变 6,137–6,144，关闭后相对基准仅 271–376。代码中设备编译入口仅在启动准备，切层/开面板没有应用侧编译分支；未测驱动内部二次优化。
- 失败路径：给 `--headless --graphics-package` 指定不存在的路径，明确 `Missing native graphics package`，退出 1，没有生成替代包或启动编译器。日志及图像在 `build/frontend-test/native-graphics-{build,guard,unchanged,invalid}.log`、`native-graphics-verified.{out,err,png}`、`native-graphics-lobby.png`、`native-graphics-lobby-close.png`。
- 视觉比对用 12 月 14 日的 `map-lobby.png` 和本次 `native-graphics-lobby.png`，均为相同分辨率的初始选国视角。以左上为原点按 (x,y,宽,高)，误差是同一像素三个 RGB 通道绝对差的最大值。剧本区 (3,6,240,290) 全部 69,600 像素相同；海面 (374,304,70,100) 全部 7,000 个误差 ≤1；陆地 (540,320,120,100) 有 11,977/12,000 个 ≤1，最大 51；欧洲及国名区 (541,111,276,160) 有 43,750/44,160 个 ≤1，最大 74。并非所有像素一致。12 月 13 日旧 `map-near.png` 较暗，但其同组 `map-pick.png` 在陆地上还有早期地貌方向异常，且 GUI 比例不同，不能按这张图反调亮度。本次保留 `world_political_relief.dasset` 的 `north_up` 翻行和 FX 原公式。未做全地图、全距离逐像素证明。
- 现存警告：`GFX_unit_types_strip`、`GFX_bp_open_manager`、`GFX_bp_toggle_visible` 未登记；`presentation/interface/eu3dialog.gfx` 第 198 行孤立分号的解析提示；复用旧构建目录时 MSBuild 提示 MSB8028。没有为消警改写素材、玩法或本地化。

### 正式开窗复核

同一 Release EXE，`DILLEN_INITIALIZATION_MODE=auto`、同一缓存，PATH 仅 Windows 与 System32，未设 DOTNET_ROOT。以 `--window --session Dillen-Game/assembly/game.dsession --capture build/frontend-test/native-graphics-menu.png` 启动，未传 smoke、日期、国家或自动开始参数。可见窗口标题 Dillen，1280×800，主菜单保持响应，`native-graphics-visible.err` 记录 9,466 ms 就绪（含一次首帧 PNG）。启动后枚举进程模块，匹配项仅 `OPENGL32.dll`、`nvoglv64.dll`，未见 Godot、Mono、coreclr、hostfxr。此项验证实机入口与运行依赖，不作为无截图帧时基准。

## 2026-12-16 原生运行阶段收尾：走时、日结与镜头

范围：同一原生 Release 工程，保留已有地图生成、投影公式、FX、游戏时间单位、结算顺序、预算、原子提交及存档语义。此处“拆分日结”指在既有事务内按真实 effect_block 划分执行和计时区间，**没有**把一天拆成多笔提交，也没有按标签裁掉模拟对象。没有修改游戏规则、初始化输入、线程数默认值或本地化。以下路径相对 `Project-Dillen/`。

### 变更与原因

1. **相机。** `lib/map/interaction/map_camera.hpp`、`lib/map/contracts/{dillen_map_bridge.h,dillen_gui_bridge.h,map_snapshot.hpp}`、`lib/map/desktop/{map_session.cpp,gui_canvas.hpp,gui_canvas.cpp}`、`lib/map/native/{dillen_gui_session.hpp,dillen_gui_bridge.cpp,dillen_map_bridge.cpp,map_text_layer.hpp,map_text_layer.cpp}`、`lib/desktop/desktop_gui.{hpp,cpp}`。原本时钟推进和相机输入排在同一队列，长事务不返回就不能改视图。现主线程根据最后发布的相机、静态中心点和 GUI 遮挡矩形即时计算镜头，并保留输入顺序和确认号。时钟工作线程首次推进时启动，独占这次 Advance；会话线程在等待期间只处理最新镜头的再投影，使用上次发布的世界、只读 Catalog 和现有 GUI 数据，禁止刷新或操作正在结算的世界。纹理和顶点仍以拥有所有权的快照交接，GL 留在主线程。新镜头的屏幕图层未到时不把旧坐标的兵牌、文字画在新地表上；拾取等到确认，不用过期视线下令。相机响应不代表世界命令也能越过事务。
2. **GUI。** `src/kernel/{world_read_log.hpp,mechanism_query_snapshot.cpp}`、`src/runtime/world_query_snapshot.{hpp,cpp}`、`lib/interaction/gui_query_publisher.{hpp,cpp}`。实际记录实体、组件字段、关系方向与索引、机制角色/字段、时钟等读依赖，包括空结果。复用时先核对快照来源、输入、主体、角色和预算，然后跳过共享存储的整组读集，只有变更的存储需要逐键核对。读集先去重，超过 262,144 项、不能界定、回档或换世界时保守重算。缓存命中仍扣原查询的指令费用，不能绕过预算。
3. **日结。** `src/runtime/{semantic_algorithm_executor.cpp,execution_profile.hpp}`、`tests/desktop_session_scenario.hpp`。按源码位置记录 `DESKTOP_PHASE`、`DESKTOP_SCAN`，区分成功合并的推测命令和真正的冲突；子段包含在父段内，不能累加。原先每个触发条件反复检查约 14,187 个省份。现在简单整数/字符串等值筛选在一次暂存世界内按列建索引，复用只读列，按字段写入代际和拓扑变化失效；混合实体类型按类型、ID 保持顺序。每个索引集最多 32 列、131,072 候选行，不符合语义或预算时回原路径。无过滤的计数直接用有序索引大小。减少表达式热路径额外分配。发生真实读写冲突时不再重复试同批剩余块，停止推测并按原顺序执行未采纳后缀；未跳过冲突检查。
4. **地图。** `lib/map/interaction/map_entity_index.{hpp,cpp}`、`lib/desktop/desktop_map_projection.{hpp,cpp}`、上述桥接与快照文件、`lib/map/gl/{surface_state.hpp,surface_state.cpp,surface_renderer.cpp}`。实体映射、底色和条纹、边界分组、区域连通、模式数据行按各自依赖失效。无关变化直接返回原投影，模式、选择、标记列表和视野各自更新。将视野版本与颜色版本分离；只有视野更新才重建雾纹理，视野单独变化不上传海面色表，保留地形显示对可见性的依赖。原 C 接口仍给出包含视野的综合版本。
5. **定向探针。** `tests/{gui_query_publisher_probe.cpp,context_program_probe.cpp}` 覆盖字段级命中、空关系增删、时钟、上下文、读己写、串并行顺序及预算。 `debug/{CMakeLists.txt,map_mode_probe.cpp,map_host_smoke.hpp}` 复用已有目标，验证投影对象复用、相关字段和关系变化、切图层、GUI 拦截、日结投影及确认。

### 可复现对照

- Windows、VS 2022 x64 Release，同一工作区、同一正式构建目录。基线为这轮收尾前已换成原生 SDL/OpenGL 的工作树，不是原 Godot 版或 Git HEAD。计时串行运行，原有游戏窗口未关闭；以下为一次 48 小时配对观测，不是长期帧率保证。
- 1936.1.1，GER，`gui_renderer_smoke --desktop-session`，8 工作线程。两次各 24 小时，只汇总 48 个 `DESKTOP_HOUR`，不含加载、建档和重载。普通小时的 GUI 刷新取每次推进对应的 `DESKTOP_REFRESH stage=queries`，不是纯下层求值。

| 观测 | 本轮前 | 收尾后 |
| --- | ---: | ---: |
| 普通小时均值，46 次 | 466.42 ms | 95.38 ms |
| 其中 GUI 查询刷新均值 | 357.62 ms | 8.91 ms |
| 普通小时查询命中 / 重算 | 0 / 116–117 | 100–101 / 16 |
| 两次日界整帧 | 25.983 / 28.616 s | 15.207 / 14.429 s |
| 其中日结算法 | 24.792 / 27.209 s | 14.050 / 13.271 s |
| 两天 48 个步骤之和 | 76.055 s | 34.024 s |

- 两个日结均成功，指令数仍分别是 179,592,905 和 179,653,062。桌面会话保存第 24 小时，推进到 48 小时后回读第 24 小时通过。原有 `parallel_chunks_replayed` 是采纳并按序合并的块，不是冲突数。增加打点后、优化索引前的中间版本，按日结最外段 `origin=7:8:27` 统计的冲突是 4、28；最终是 2、0。推测调度受机器负载影响，此计数不能作为确定性断言。
- `Dillen-Game/country/mechanisms/algorithms/daily.dalgorithm` 的段位按本次源码行号对照：1663 产能输入 2.398 / 2.234 s；1668 国家产能、政治及后续判断 3.946 / 3.972 s；2099 经济日结及项目处理 1.863 / 1.844 s；4556 陆路补给 1.255 / 1.275 s；4643 倒戈检查 2.313 / 1.667 s。4647 在 4643 内，不能重复计入。仍有真实日结等待，不能据此声称一天可在毫秒内结算。
- 1933.1.1 独立 CLI，从同一日期起步，逐次输入 48 次 `tick 1`，无桌面操作；不能与上面的 1936 桌面时长混算。8 工作线程普通小时均值由 93.8 / 96.6 ms 变为 62.10 / 59.74 ms，日界从 24.722 / 27.540 s 变为 13.344 / 13.152 s；1 工作线程日界为 17.417 / 17.888 s。第 48 小时 revision=1391。基线、最终 1 线程、最终 8 线程三份 134,158,082 字节存档经 `fc.exe /b` 和 SHA-256 对照一致：`5E6C9E88DBE8BD4BC521D16A1BB80D06275C0ECC6DDA039E2FC4FC3E7A6B5EC5`。
- 正式程序隐藏窗口 OpenGL 冒烟分两遍。九种模式、六个面板开闭、静止 60 帧可见表上传 0 次。跨日探针在已发布 tick 23 且等待约 300 ms 后注入中键拖动及滚轮，记录 `DILLEN_CAMERA_BUSY drag_zoom_us=10`（仅提交事件至取得预览状态的 CPU 耗时，非端到端帧延迟）；至最终镜头确认窗口约 14.317 s，等待期间采样 3,258 帧，3,258 帧已取得新镜头的图层投影，确认后 tick=25，距离一致且可重新暂停。时钟探针期间 `stage=projection` 1 次、`stage=projection_reused` 26 次；复用仍需验证依赖，尤其日界检查不是零成本。
- 架构守卫、上下文程序、语义作用域效果、查询作用域、静态定义作用域和 GUI 发布共 6 个 CTest 及原地图模式探针通过。未做全量玩法验收或竞态检测器测试。

### 复验命令与日志

沿用上一节 PowerShell 的 `$build`、`$exe`、`$session` 和缓存设置，使用干净终端。修改 src 后如果缓存指纹变化，先以 auto 在离线/探针路径重建缓存，再用 required 验证正式入口。以下各行串行执行，尤其不要并跑改写同一测试资源的探针。

```powershell
$env:DILLEN_WORKER_THREADS = '8'
$env:DILLEN_INITIALIZATION_MODE = 'auto'
cmake --build $build --config Release --target gui_renderer_smoke gui_query_publisher_probe project_dillen_cli semantic_scope_effect_probe semantic_query_scope_probe semantic_static_definition_scope_probe context_program_probe architecture_guard_probe project_dillen_graphics map_mode_probe --parallel 10
ctest --test-dir $build -C Release -j1 --output-on-failure -R '^(architecture_guard|gui_query_publisher|context_program|semantic_scope_effect|semantic_query_scope|semantic_static_definition_scope)_probe$'
& "$build/debug/Release/map_mode_probe.exe"
$env:DILLEN_CLOCK_PROFILE = '1'
$env:DILLEN_DESKTOP_PROFILE = '1'
& "$build/debug/Release/gui_renderer_smoke.exe" --desktop-session $session
$env:DILLEN_INITIALIZATION_MODE = 'required'
$env:DILLEN_SMOKE_LAYERS = '1'
$env:DILLEN_SMOKE_PANELS = '1'
& $exe --window --session $session --headless --smoke
$env:DILLEN_SMOKE_LAYERS = $env:DILLEN_SMOKE_PANELS = $null
$env:DILLEN_SMOKE_CLOCK = '1'
& $exe --window --session $session --headless --smoke
$env:DILLEN_SMOKE_CLOCK = $env:DILLEN_DESKTOP_PROFILE = $env:DILLEN_CLOCK_PROFILE = $null
foreach ($workers in '1','8') {
    $env:DILLEN_WORKER_THREADS = $workers
    $save = Join-Path $env:TEMP "dillen-perf-$([guid]::NewGuid()).dsave"
    $commands = @('tick 1') * 48 + @('status', ('save ' + $save.Replace('\','/')), 'quit')
    $commands | & $exe --session $session --date 1933.1.1 --no-prompt
    Get-FileHash -LiteralPath $save -Algorithm SHA256
}
```

正式程序两次日志在 `build/frontend-test/native-graphics-closeout-{panels,clock}.{out,err}`，构建在 `build/frontend-test/native-graphics-closeout.log`。桌面步骤及查询实测在本机 `%TEMP%/dillen-clock-check-1797401476956-{ger,rev1,closeout}.{out,err}`；ger 是原始基线，rev1 用于冲突计数对照，closeout 是最终版本。临时文件不属于游戏内容。

### 本轮仍能复现的独立问题

- 1936 桌面时钟第一小时，AI 决议在 `Dillen-Game/country/native/initialization/ai.dsource:119` 报 `context_condition required role is missing: world`。收尾前后均有，日结算法本身 fault=0；不能把桌面会话成功解读为 AI 全程正确执行。
- 在上一条 `gui_renderer_smoke` 命令后加 `--opening-country`，1933 CHI 的生产详页在 tick 0 打开陆军附加旅时，`production.refresh` 中 `builder.components` 触及 5,000,000 共享指令预算，原版与收尾版均退出 1。参看同目录临时日志 `chi.err`、`closeout-chi.err`（文件名前缀同上）。查询结果复用减少实际耗时，不减少原有语义指令计费。这里没有放宽预算、跳过校验或修改规则。

## 2026-12-21 事件回归：批量删除编制时的关系索引和历史根

- 复现：原生 CLI、Release、8 工作线程、内存初始化，`DILLEN_CLOCK_PROFILE=1`、`DILLEN_CONTEXT_PROFILE=1`；`--session Dillen-Game/assembly/game.dsession --date 1949.10.1 --no-prompt`。输入 `context invoke dillen.ai.session::initialize 0x4CBEA8D0339217DE - player=0x11C18B4CA94E391E --budget=16000000`，逐次 `tick 1`，第 18 小时保存，继续一步。此时 `events/SF_UnifyChina.txt` 的 1000168 经 `dillen.diplomacy.settlement::scripted_inheritance` 批量移除被继承方编制。
- 原因：`Project-Dillen/src/world/relation_index.cpp` 的 `RemoveConnected` 在暂存与正式提交中都逐实体扫描整棵关系树。本例第 18 小时约 14 万条关系。现在按已有的关系类型枚举，只对当前实体查询双向索引，归并、按 ID 排序、去重后仍通过原 `Remove` 维护全部索引。筛选成本由每次遍历 E 条关系降为 T 类索引查询及 d 条候选的排序，无新常驻索引。自环不重复产生删除事件，关系删除顺序、写时复制和空操作不变。`tests/entity_world_slice_probe.cpp` 检查自环、原快照和删除顺序，实测通过。
- `build/frontend-test/native-graphics-<标签>.err` 的单样本：`transfer49old` 第 19 小时 11,952,081 μs，继承上下文 6,041,990 μs；`transfer49idx` 只换索引实现，从同一份第 18 小时存档重放，分别为 941,206 / 424,026 μs。两次 AI 指令 1,913,803，实体 35,412、组件 328,435、关系 137,796，revision 9315；发布序号因读档不同。这里是具体事件，不是日结整体加速比。
- 旧内容第 19 小时无法保存：历史字段 `dillen.source.initialization.history.fields.oob.root` 指向已删的编制清单。`Dillen-Game/diplomacy/native/settlement_commands.dsource` 的 `remove_annexed_forces` 现在保留 `root_kind = manifest` 来源节点；不保留任何仅因来源保留而应已离场的现役部队。未放宽持久化引用校验。`transfer49valid` 从开局重跑，第 19 小时 992,312 μs（继承 439,926 μs），CHC 非活动，历史根可读，182,064,516 字节存档写入及读取成功，读回到 tick 19、revision 9315，继续到 26 跨日无算法失败。外交验收在实际吞并后追加一次存档回读再校验领土。

## 2026-12-21 Lua 与全量内容：同一入口的热启动复核

- 现有 `build/frontend-test/bin/Release/project-dillen.exe`，`DILLEN_INITIALIZATION_MODE=auto`、`DILLEN_INITIALIZATION_CACHE=build/frontend-test/initialization`、`DILLEN_INITIALIZATION_TRACE=1`、`DILLEN_WORKER_THREADS=8`，参数 `--session Dillen-Game/assembly/game.dsession --date 1933.1.1 --no-prompt`。输入逐条 `tick 1` 共 48 次，查询状态后退出。两份日志都命中了内容和书签缓存；没有额外调用玩家 AI 初始化，不是开窗、全 AI 或单个日界的耗时。
- `build/frontend-test/native-graphics-<标签>.out/.err`：下表前三项是初始化日志的**累计**毫秒，不可相加。墙钟为启动子进程到退出的单次测量，非多轮中位数。

|版本标签|身份核对|内容命中|书签命中|墙钟 ms|实体 / 组件 / 关系|revision / publication|
|---|---:|---:|---:|---:|---|---|
|lua-before|1303|3844|6131|53554|28287 / 231367 / 121549|1391 / 53|
|lua-warm21|823|4004|6213|27496|29231 / 250086 / 122745|4031 / 102|

- 两次均到 tick 48，终态队列与事件计数均为 0。身份摘要前缀由 `605ba10f` 变到 `9c229e80`，内容和提交量不同。新版本在这次热启动样本中进入书签多用 82 ms，整体少用 26058 ms；不能由这两次测量断言所有剧本的帧率、日结或冷启动都改善，也不能把差值归给 Lua 单独一项。正式跨书签有 AI 的运行另行记录，不能与本表混比。
- CMake 原输出目录重建 `project_dillen_cli`、`project_dillen_graphics`、`gui_renderer_smoke`（`native-graphics-finish21.log`）。`Project-Dillen/lib/presentation/gui_asset_catalog.{hpp,cpp}` 抽出 `PrepareBindingConditions`，桌面与 `tests/assembly_acceptance.hpp` 共用同一组控件和命令表达式；修复只编译部分条件后，探针读取未准备命令条件而终止的问题。不在正式交互时新增表达式编译。

### 1941.12.31 第九小时反例（2026-12-21，待审）

- 复现步骤及事务错误见 `Project-Dillen原生lua桥接备忘录.md` §14.3。对照 `build/frontend-test/native-graphics-yearend21.err` 与开启上下文统计的 `native-graphics-yearprof21.err`，都在相同小时用尽 32000000 条指令。正式书签 1941.12.7 通过，不代表这个额外日期也通过。
- `yearprof21.err` 中第 8 小时结束至第 9 小时结束的最后一次 `agents_air`（work=18435，status=ok）之后，记录到 5580 次 `air_route_step`，没有新的 `agents_air_orders` 回调。不要将整个事务失败归因于 Lua VM 异常。
- `Dillen-Game/units/native/missions.dsource` 的 `can_air_order`（行 538）、`air_order` 二次门禁（行 781）、实际写航路（行 937），三处图查询的起终点、邻接、边过滤和费用声明逐行去除首尾空白后相同（536–541、779–784、935–940）。最末阶段三处 `air_leg` 分别统计为 11718、10871、7562 次，约 722、704、462 毫秒，另有较早的行 538 调用 229 次。这里是含子调用耗时，不能与敌友判断再相加。相同定义不证明每次实参相同，调用次数也不是航路数。
- 进一步审查应核对单位、actor、origin、destination 和通行／可见性快照是否相同。特别注意第 925、928 行存在基地关系移除和添加，不能简单移除二次门禁或跨写入复用旧路线。此项仅记录测量，没有更改门禁、预算或调度。

- 执行器核对：`Project-Dillen/src/runtime/semantic_algorithm_executor.cpp:3854` 先完整求邻接作用域（4727 起执行过滤和谓词），3864 才对 `prioritized && distances.contains(neighbor.id)` 跳过已经发现的节点。因此已访问点会重复承担通行判定，但不一定执行边费用；这与三处 30151 次通行检查、5580 次 Lua 边费用调用的差异一致。该差值也包含被拒绝的边，不能直接当作可省下的次数。三处 `air_leg` 的 `previous` 绑定固定的 `origin`，边费用才使用路径前驱。若后续做通用优化，需验证是否只依赖候选和固定外部帧，并保留对路径前驱敏感、可能返回错误、依赖暂存写入的查询语义；非首次发现策略仍须允许松弛。

- 风险边界：按 `DILLEN_ALGORITHM` 的同一 ID 统计，`yearend21` 的 tick 1–9 各出现一次，**tick 10–25 均没有这个算法的执行记录**，但其余算法及日界继续执行。不能将失败理解为只损失一小时。修复验收要同时断言 25 小时每小时都运行且无故障，不只比较 tick 和 revision。
- 对照的逐小时 AI 指令峰值（非日结总指令）：`replay8` 14841883、`latebook-36z` 14493113、`nearest41` 8184196、`nearest44` 20742343、`latebook-46z` 24478063、`latebook-49z` 11164266；这六份各 25 条、无 `algorithm=` 失败记录。不能用书签峰值推断任意日期都在预算内。

- 生命周期原因已核对：`Dillen-Game/country/mechanisms/algorithms/ai.dalgorithm:4` 对 `dillen.ai.tick` 指定 `failure_policy = fail_instance`；`Project-Dillen/src/runtime/kernel_runtime.cpp:895` 的 `ApplyAlgorithmFault` 将未终止实例转到 `Failed`。故障不是单小时跳过，之后世界时钟可以继续而该实例不会自动恢复。重测要从故障前或新世界开始，不应在已失败实例上续跑代替验收。

#### 复查 25 小时的时钟记录

另设 `DILLEN_CLOCK_PROFILE=1`、`DILLEN_LUA_TRACE=1`，保存错误流。以下 PowerShell 仅检查从新世界连续推进 25 小时的单次日志，不适用于包含加载、时间重置或多段试验的日志。`StableAlgorithmId`（`Project-Dillen/src/kernel/mechanism_ids.cpp:156`）计算 `mechanism_algorithm:dillen.ai.tick` 得到下列 ID。已分别用失败样本 `yearend21`（9 条、1 错、缺 10–25）和对照 `nearest41`（25 条、0 错、无缺失）实测。

```powershell
$file = 'build/frontend-test/native-graphics-yearend21.err'
$trace = Get-Content -LiteralPath $file
$seen = @($trace | ForEach-Object { if ($_ -match '^DILLEN_ALGORITHM tick=(\d+) id=0x77D3F57D2E8D1559 ') { [int]$Matches[1] } })
$faults = @($trace | Where-Object { $_ -match '^algorithm=' })
$missing = @(1..25 | Where-Object { $_ -notin $seen })
"calls=$($seen.Count) faults=$($faults.Count) missing=$($missing -join ',')"
if ($faults.Count -or ($seen -join ',') -ne ((1..25) -join ',')) { throw 'AI tick regression' }
```

#### 战争关系检索的可核查位置（未改）

`units/native/movement.dsource` 的 `sea_air_relation` 在 16、39 和 68 行都从所有战争开始。敌对与友好分别重新查是否同一战争的对立方，友好还会查同侧。现有 `diplomacy/native/economic_actions.dsource:88`、`units/native/agent_orders.dsource:426` 已有从一方反查参战战争再取另一方的专语写法。可先验证同战交叉方向与同战同侧两条关系路径；要保留“存在任一对立战争优先于友好”、宗主、阵营、同盟和有向通行判定。按参战关系缩小候选比全局缓存外交事实更局部；收益尚未实测，不能据此认定已解决。
