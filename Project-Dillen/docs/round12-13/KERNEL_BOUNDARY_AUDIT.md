# Kernel 边界审计（round12–13）

日期：2026-11-20。状态：**代码冻结；主线集中回归已执行，21/21 通过（含 architecture_guard_probe），本次仅同步报告。**

## 结论与范围

- 在下表列出的重点源码路径及近期增量静态审读中，**未发现已证实的、应从 Kernel 移出的 country/province/HOI3 国家标签、资源种类、历史日期或游戏机制数值硬编码**。这是有范围限制的静态审查结论，不是全目录逐行证明或运行期行为穷尽验证；不把类型名、注释或语言操作符中的关键词直接判为业务污染。
- 修复的是现有架构守卫的实际漏检：相对路径越层被当成本地引用放行、子目录漏扫、内部头使用尖括号绕过检查，以及 Kernel 未解析的引号引用只警告不失败。
- 发现两处近期新增的 Kernel 对 Runtime 具体类的反向 friend 耦合；它们不是游戏常量，但也不能据 include 守卫就宣称依赖边界完全干净。涉及范围外调用方，保持原样并在下文报告。
- Kernel 边界审计子任务只修改 `Project-Dillen/tests/architecture_guard_probe.cpp` 和本报告，未修改 Kernel 实现、原生内容、main.cpp、包摘要或范围外调用方。后续另行授权的字体颜色解析修复不计入 Kernel 修改。本次冻结确认**仅修改本报告，不提交**。
- 工作树原本已有大量未提交修改。审查以工作树为准，而非把 HEAD 当作现状。2026-11-20 冻结时只读执行 `Get-ChildItem -LiteralPath Project-Dillen/src/kernel -Recurse -File -Force`，再次核对包含隐藏文件的实际递归枚举为 **98 个文件：44 个 .cpp、52 个 .hpp、1 个 CMakeLists.txt、1 个 .natvis**。统计范围仅为该目录，以实际枚举为准，不使用压缩摘要中的文件数。
- 文件盘点不等于逐行审查覆盖：优先审读工作树差异、当时未跟踪的 `context_call.cpp/.hpp`、`fixed_calendar.hpp`，以及 source_lock、Semantic Resolver、Query Binding、Context 编译/协议；其余 Kernel 文件仅做依赖、符号与常量定位。具体结论以逐项证据表为准，未发现问题不能外推为所有文件、输入及执行路径绝无业务硬编码。
- 历史辅助定位涉及 Kernel 最近三个提交 `e959009e1`、`7a3cc1434`、`b86b880e6`；结论来自当前实现与必要的只读调用链，不来自提交标题或旧文档的通过记录。

以下路径相对工作区根；行号对应本轮审查快照，并行修改后可能移动。

## 逐项证据与分类

| 关注项 | 当前源码证据 | 判断与处理 |
| --- | --- | --- |
| Source Lock | `Project-Dillen/src/kernel/source_lock.hpp:14`；`Project-Dillen/src/kernel/source_lock.cpp:52` | 输入是 Package ID/version、来源层、虚拟路径、指纹和大小。Build 校验空值/零身份、以 `(sourceLayer, virtualPath)` 排重、稳定排序，再可选计算 SourceMap 摘要；没有国家/省份目录、文件后缀或具体 Package 白名单。保留。 |
| 来源锁的调用边界 | `Project-Dillen/src/parser/parsers/dillen/authoring_pipeline.cpp:2080`；`Project-Dillen/src/parser/parsers/dillen/authoring_pipeline.cpp:2112`；`Project-Dillen/src/source/source_provenance.cpp:924` | 实际来源清单与 origin closure 由 Authoring 提供；Source 层做通用来源图摘要。Kernel 不负责解释某份历史文件是什么业务。没有为本任务改锁策略或包摘要。 |
| Mechanism / Tag | `Project-Dillen/src/kernel/mechanism_ids.hpp:17`；`Project-Dillen/src/kernel/mechanism_ids.hpp:51`；`Project-Dillen/src/kernel/mechanism_ids.cpp:129` | `StrongId<Tag,...>` 的 Tag 是 C++ 类型隔离；`mechanism_type:` 等是引擎身份哈希域。Mechanism 的 schema、实例、字段、角色、生命周期是通用建模基础，不是内置战争/经济规则。保留身份与编码兼容性。 |
| Resource | `Project-Dillen/src/kernel/mechanism_value.hpp:11`；`Project-Dillen/src/kernel/mechanism_value.hpp:22` | `Resource` 是引用种类之一，引用本身只携带 kind/type/value。没有 energy/metal/manpower 等种类表、资源数量或产量公式。只读交叉检查 `Project-Dillen/src/world/world_transaction_executor.cpp:82`、`Project-Dillen/src/persistence/runtime_persistence.cpp:95`，也按不透明引用类别处理；不据名称删枚举或改存档 tag。 |
| Calendar | `Project-Dillen/src/kernel/fixed_calendar.hpp:14`；`Project-Dillen/src/kernel/fixed_calendar.hpp:56`；`Project-Dillen/src/kernel/fixed_calendar.hpp:74` | 日单位、tick 单位及月份长度序列都由调用方传入，默认零/空并要求有效声明。没有 24 小时、12 个月、365 天、1936 开局或历史日期表。年/月/日从 1 起及重复固定月份周期是该通用固定日历的明确语义，不是假装支持任意闰年规则。保留。 |
| Calendar 的 Semantic 接口 | `Project-Dillen/src/kernel/algorithm_semantic_resolver.cpp:583`；`Project-Dillen/src/runtime/semantic_algorithm_executor.cpp:1328`；`Project-Dillen/src/host/world_clock.cpp:54` | Resolver 校验操作数形状、类型及 year/month/day/unit/units/days_in_month 操作符。Runtime 从操作数构造 FixedCalendar，Host 从显式绑定的组件/静态定义字段读取配置。没有把 HOI3 日历配置搬进 Kernel。Runtime 的日期文本协议不等于具体历史日期常量。 |
| Semantic 新增表达式与 Scope | `Project-Dillen/src/kernel/algorithm_semantic_resolver.cpp:643`；`Project-Dillen/src/kernel/algorithm_semantic_resolver.cpp:681`；`Project-Dillen/src/kernel/algorithm_semantic_resolver.cpp:937`；`Project-Dillen/src/kernel/algorithm_semantic_resolver.cpp:1153` | ContextCondition、DefinitionFields、Aggregate、Graph 等根据 Catalog 的类型、字段、端点和作者声明解析。图的邻居、代价、起点、目标、node limit 来自输入，不预设省份邻接或军队路径。typed Entity 限制是操作符当前支持范围，不是 country 类型 ID。 |
| Query Binding | `Project-Dillen/src/kernel/query_binding.cpp:49`；`Project-Dillen/src/kernel/query_binding.cpp:130`；`Project-Dillen/src/kernel/query_binding.cpp:301` | 要求冻结 Catalog；表达式与 Scope 复用 Semantic Resolver，字段槽来自显式 schema，GraphDistance 要求图结果上下文。没有顶栏资源项、国家字段名或 GUI fallback。保留。 |
| Context 定义与选择 | `Project-Dillen/src/kernel/context_program.cpp:8`；`Project-Dillen/src/kernel/runtime_compiler.cpp:87`；`Project-Dillen/src/kernel/runtime_compiler.cpp:4354` | 注册校验稳定 ID、entry/predicate 唯一性；namespace 来自 Ruleset，先安装被选中程序签名再解析程序体。没有默认选择某个国家/事件/决议 namespace。`::` 是命名协议，不是游戏数据。 |
| Context 执行契约 | `Project-Dillen/src/kernel/algorithm_semantic_resolver.cpp:2041`；`Project-Dillen/src/kernel/algorithm_semantic_resolver.cpp:2064`；`Project-Dillen/src/kernel/context_call.cpp:7`；`Project-Dillen/src/kernel/context_call.cpp:29` | Call/Invoke 的 namespace、目标与角色由声明提供。`@subject`、`@target`、`@subject_if_type_matches` 依据引用类型匹配，不是国家标签转换。`program/subject/roles`、`dillen.context_program` 是通用调用载荷协议，校验依据 Catalog；不包含具体决议或事件 ID。 |
| Inbox 中的特殊事件 | `Project-Dillen/src/kernel/algorithm_inbox.cpp:39`；`Project-Dillen/src/kernel/algorithm_inbox.cpp:130`；`Project-Dillen/src/kernel/mechanism_ids.cpp:208` | ContextCall 可在 tick 0 排入、不会被普通 TakeReady 自动消费，这是待显式应用调用的引擎调度语义。消费路径为 `Project-Dillen/src/runtime/context_call_runtime.cpp:111`，不是 Kernel 根据游戏事件名派发业务。保留，不把所有特殊分支一概判错。 |
| 算术、预算与注释 | `Project-Dillen/src/kernel/fixed_point.hpp:44`；`Project-Dillen/src/kernel/fixed_point.cpp:212`；`Project-Dillen/src/kernel/algorithm_execution_policy.hpp:36`；`Project-Dillen/src/kernel/algorithm_program.hpp:124` | 定点 scale、平方根搜索上界 3037000500、执行预算属于数值表示/溢出边界/通用资源约束，不是游戏生产倍率。`fourteen thousand provinces` 仅是 SubjectEntity 的用途示例注释，未据此分配数组、限制实体或计算业务，不为关键词扫描改写它。 |

Kernel 的 CMake 公开依赖仍是 `hash_register`、`source`，见 `Project-Dillen/src/kernel/CMakeLists.txt:100`。本轮没有新增依赖、改变公用类型或重新计算内容摘要。

## 实际修复：架构守卫漏检

文件：`Project-Dillen/tests/architecture_guard_probe.cpp`。

1. **相对路径放行漏洞**：旧逻辑只要 `fs::exists(dir / target)` 就认为同模块；Kernel 的 `#include "../runtime/kernel_runtime.hpp"` 实际存在，因此会跳过依赖边检查。现在先解析文件真实路径，再以所属模块检查依赖，不再以存在性替代所有权。证据：`:190`（路径解析）、`:419`（调用与归属判断）。
2. **递归目录漏扫**：旧逻辑仅扫描模块直接子文件，Kernel 内新增子目录即可绕过。现在递归扫描，并取最长模块路径作为 owner，避免把 `parser/parsers/dillen` 当作 parser、把 `presentation/gui` 当作 presentation。证据：`:154`、`:360`、`:379`。
3. **内部头尖括号绕过**：原先只处理引号。现在同时识别 `<...>`；能解析到内部模块的尖括号引用也必须遵守依赖边。证据：`:106`、`:419`。合法标准库/外部尖括号仍按下文限制处理。
4. **未解析 Kernel 引号引用只告警**：过去未知头只有 note，容易让未归类的业务头混入。现在 Kernel 的未归属引用记为 violation；带目录的路径不再退化成 basename 匹配，避免错误认领同名 Kernel 头。证据：`:438`。
5. **扩展源文件覆盖**：新增识别 `.h/.hh/.hxx/.inl/.ipp/.tpp/.inc` 和 `.c/.cc/.cxx/.ixx`，不再仅靠 `.cpp/.hpp` 扩展名守边界。证据：`:140`。
6. **新增守卫自检查，已随主线集中回归执行通过**：`:227` 的 `CheckGuardRules` 覆盖引号/尖括号、正反斜杠跨层引用、合法 Source 依赖、本模块引用、嵌套模块归属、未解析头及扩展名；后续补充合法相对路径、Presentation 包含目录、同名候选分类及真实私有依赖边。在正常扫描前调用，没有向工作树注入临时违规源文件；通过结果来源见集中验收节。

保留原有模块允许边，尤其本轮开始前已有的 interaction adapter 依赖修改；复核后仅为 Presentation 补录 CMake 既有的 map_adapter 私有边，没有放宽 Kernel 的依赖集合。未添加 country/province/resource/calendar/mechanism 全文黑名单，因为这些词不能可靠区分基础抽象和业务规则。

### 复核：合法路径、同名头与集中日志反馈

- 静态盘点当前 `src` 的相关头文件，没有发现重复 basename；字面 include 中带目录者为 SDL 外部头。因此未把潜在误报描述成当前已经发生的同名头失败。原守卫的全局 basename 唯一约束在扩大递归扫描后仍明显过严：不同私有目录的同名头、已被局部路径明确定位的头都不应仅因重名失败。现已移除该全局失败条件，按实际文件统计头文件数。
- `ResolveIncludePaths` 优先解析引号引用相对当前文件的真实路径，包括 `./`、`../` 和正反斜杠；不存在的路径不回退为 basename。之后搜索所属模块及允许依赖的声明包含根，没有可见候选时才搜索其他模块以识别禁止边。去重依据规范化完整路径，不依据文件名，也不取模块列表中的第一个碰巧命中者。
- 同名候选都属于允许依赖时只给 note，不制造层次违规；候选混入禁止模块或无归属文件时失败并列出完整候选。不会为了消歧放宽 Kernel 依赖边，也不声称静态守卫完整重现编译器的 include 顺序。证据：`Project-Dillen/tests/architecture_guard_probe.cpp:176`、`Project-Dillen/tests/architecture_guard_probe.cpp:419`。
- Presentation 的 `asset`、`geometry`、`interaction` 本来就是公开包含目录，见 `Project-Dillen/src/presentation/CMakeLists.txt:81`；守卫现按该实际声明纳入搜索根，修复集中日志中 `map_index_raster.hpp`、`map_view.hpp` 等已存在合法头被记为未归属的问题。
- **集中日志报出的 presentation → map_adapter 是既有合法边，不是实际越界。** `Project-Dillen/src/presentation/CMakeLists.txt:74` 的 PRIVATE_LINKS 明确列出 `dillen::map_adapter`；`Project-Dillen/src/adapter/map/CMakeLists.txt:4` 将 `raster_province_centroids.cpp/.hpp` 纳入 map_adapter，`:14` 发布其包含目录。
- 实际调用 `Project-Dillen/src/presentation/geometry/province_centroids.cpp:12` 只传入栅格宽高、区域数及索引，并转换质心结果；共享实现 `Project-Dillen/src/adapter/map/raster_province_centroids.cpp:9` 做索引校验、像素计数、纬度平均及经度圆周平均，没有国家规则、固定地图 ID 或游戏资源公式。最小修复是在 guard 的 presentation 模块定义补录这条 PRIVATE 边，不修改 CMake、几何代码或 Kernel。自检查同时要求 map_adapter → presentation、kernel → map_adapter、presentation_gui → map_adapter 仍不允许。
- 已只读核对 `Project-Dillen/build-render/topbar-eight-country-regression.log:20` 的上述失败，以及 `Project-Dillen/build-render/topbar-eight-country-regression.log:53` 的 calendar_contracts / country_contracts 摘要不匹配。该日志仅保留为修补前问题证据（16/18 通过），当前验收状态以集中验收节的 **21/21 已执行通过**为准。

### 守卫仍不证明什么

- 它不是完整 C++ 预处理器/AST 分析器：宏形式 include、跨行/注释拼接、include_next、条件编译与间接依赖闭包仍需另行分析。
- 未解析到内部模块的尖括号头仍视为标准库/外部头，不意味着任意外部头都经过业务边界批准。
- 不检查 forward declaration / friend / 内联字面量业务语义，也不对外部头作传递语义分析。本轮人工审查正用于补充这些边界，不把“守卫通过”偷换成“绝无硬编码”。

## 需主代理裁决的范围外调用方

近期增量在 `Project-Dillen/src/kernel/mechanism_query_snapshot.hpp:50`、`Project-Dillen/src/kernel/deterministic_rng.hpp:108` 增加 `friend class runtime::WorldQuerySnapshot`，并在头部 forward declare 具体 Runtime 类。

实际依赖方是 **`Project-Dillen/src/runtime/world_query_snapshot.cpp:255` 的 `WorldQuerySnapshot::ForkWorld`**，`:261` 直接取 `mechanisms_.instances_`，`:262` 直接取 `rng.registry_`；接口声明在 `Project-Dillen/src/runtime/world_query_snapshot.hpp:157`。

- 分类：反向封装/类型耦合，不是 country/province 业务硬编码，也不是新增 CMake/include 链接边。
- 不直接删除 friend：会破坏当前 ForkWorld 调用方；也不擅自增加宽泛可变访问器以掩盖耦合。
- 若要完全消除 Kernel 对 Runtime 具体类的知识，需由主代理批准中性的快照复制/恢复接口，并同步修改上述 Runtime `.cpp` 调用；如改变 ForkWorld 接口，还涉及上述 `.hpp`。这些调用方超出本轮修改许可，**只报告，未改动**。
- `Project-Dillen/src/kernel/deterministic_rng.hpp:61` 还存在更早的 persistence friend，是存量同类约束，不应误报成本轮新增游戏业务。

本轮没有发现另一个需要把具体游戏规则从 Kernel 搬到范围外调用方的已证实案例。

## 集中验收与冻结

- 已只读核对主代理提供的 `Project-Dillen/build-render/topbar-eight-country-regression-colors.log:46`：**21/21 通过，0 失败**；`:48` 记录总耗时 **7.28 秒**。该批结果取代旧的 16/18 记录作为此次冻结的集中回归结果。
- 直接证据：`Project-Dillen/build-render/topbar-eight-country-regression-colors.log:6` 为 architecture_guard_probe 通过，`:16` 为 context_program_probe 通过，`:36` 为 native_interaction_panel_probe 通过，`:42` 为 gui_interpreter_probe 通过，`:44` 为 gui_text_layout_probe 通过。原 panel 摘要失败在该批日志中已不再出现；本代理未修改包摘要。
- **主线 21 项回归已由主代理集中执行并全部通过，包含架构守卫及其内置自检查。** 通过结论限于该日志列出的 21 项，不外推为全部测试、真实 GUI 视觉验收或 Kernel 无业务硬编码的形式化证明；日志未记录逐文件源码哈希，不提供独立的逐文件版本绑定证据。`git diff --check` 仅作补丁空白检查，不作为上述回归结果的证据。
- 按用户要求保持当前代码冻结；本次仅同步本报告中的验收状态、文件统计和证据限制，不新增工程任务、不扩大重构、不提交。

## 本轮修改清单

1. `Project-Dillen/tests/architecture_guard_probe.cpp`：此前修补 include 归属、目录覆盖和 Kernel 未解析引用处理，加入自检查；现已由主代理集中回归通过，本次不再修改。
2. `Project-Dillen/docs/round12-13/KERNEL_BOUNDARY_AUDIT.md`：本报告。

工作树原有 Kernel 修改全部保留，本轮没有回退、暂存、提交或覆盖它们。
