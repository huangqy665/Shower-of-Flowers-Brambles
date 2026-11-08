# Project Dillen 工程开发备忘录

> **最后核对：2026-10-16。** 本文只记录当前有效的总体架构、能力边界、开发顺序与验收门禁；新增源码接入不等同于已运行验收。
> 开发过程、故障注入、性能回归、错误方案和历史测试数字统一见 `project dillen debug备忘录.md`。

## 0. 文档治理

### 0.1 权威范围

本文负责确定：

- Project Dillen 的产品定位、架构不变量和模块依赖方向；
- Kernel、Gameplay Package、Ruleset、原生文档解析与 Presentation 的职责边界；
- 已进入仓库并有测试守卫的通用能力；
- 下一阶段的开发顺序与可验证验收条件。

局部契约由以下文档展开：

- `Project-Dillen/DILLEN_AUTHORING.md`：作者可见语法、Semantic Program、原生文档与 Query Binding；
- `Project-Dillen/FROZEN_CONTRACTS.md`：存档、稳定身份、Capability ABI、线程和 DSL 冻结面；
- `project dillen debug备忘录.md`：历史审查、故障复现、回归记录、地图与 GUI 调试档案。

源码、测试和版本化契约是实现事实。本文与实现事实冲突时，先把冲突视为缺陷并核对；不得用修改文档掩盖代码回归，也不得用临时实现静默改写架构原则。

### 0.2 维护规则

1. 本文不记录逐轮 Debug 过程、临时探针输出、失败尝试或已经失效的测试总数。
2. “当前能力”只描述已经进入仓库并通过相应测试的内容；设计目标必须明确标记为“待实现”。
3. 改变 Kernel 边界、权威状态所有权、依赖方向、Ruleset 语义或原生源码架构时，必须同步更新本文。
4. 改变冻结格式或 ABI 时，必须同时更新版本、迁移、黄金守卫和 `FROZEN_CONTRACTS.md`。
5. 已迁入的游戏内容、逆向结论和 Presentation 需求不得反向成为 Kernel 的硬编码业务；原引擎行为不是 Dillen 机制设计或内容有效性的裁判。

---

## 1. 项目定位与架构不变量

### 1.1 产品定位

Project Dillen 是面向大战略游戏的、机制可定义、加载时编译、确定性运行的通用 Gameplay Runtime 与独立游戏引擎工程。

核心产品不是某一套固定游戏规则，而是：

- 可由 Package 和 Ruleset 组合的机制定义系统；
- 可追溯、可冻结、可迁移的 Authoring 与运行时编译管线；
- 不依赖特定游戏领域的 Semantic IR、Query、Trigger、Effect 与事务运行时；
- 与权威模拟机械隔离、可替换的 Presentation；
- 由同一语法前端读取 Dillen 自有文本与既有 HOI3 显式内容的原生源码架构。

**已迁入的 HOI3 显式文本是 Dillen 游戏的原生显式内容，不是外部兼容包。** 它与后续编写的 Dillen 内容共用语法前端、内容声明、类型检查、编译与运行时；不设平行解析栈、语义映射层或“必须复现原引擎行为”的验收目标。Dillen 自行定义语法、Scope、状态、Trigger、Effect、初始化及缺失值语义；这些既有文本所需的表达能力是 Dillen 通用能力的真子集，不能反向规定 Kernel 类型、指令或对象模型。用户修改版 HOI3 的逆向成果是其被观测实现事实的权威参考源，但不是 Dillen 同名机制的行为规范，也不参与 Dillen 内容有效性裁决。逆向工作与 Dillen 开发会话分离，非必要不互相干扰。旧兼容层已删除；原生 Event 已有结构化展示及已声明语义的执行通路，但不能把文本已收录或可预览当作全部玩法已实现。

迁入文本中的语法错误、歧义和未声明操作符按 **Dillen 原生内容问题** 处理：保留来源与诊断，由版本化内容修订、明确排除或新增经通用性证明的声明/能力解决；不得凭原引擎的容错行为静默猜测语义，也不得从部分语法树构造权威状态。验收依据是 Dillen 的声明式契约、确定性执行和回归测试，而非与 HOI3 进程逐项对拍。

### 1.2 不可破坏原则

1. **模板自定义**：Gameplay 机制由 Schema、Definition、Spawn、Algorithm、Ruleset 和 Package 表达。
2. **不硬编码核心业务**：国家、战争、经济、政治等领域概念不得以专用 opcode 或 Kernel 类型进入通用层。
3. **加载时解析，运行时执行**：可编辑字符串、路径与外部结构在冻结前解析为稳定 ID、Slot、Bytecode 和 Catalog；运行期不重新解释作者文本。
4. **确定性优先**：稳定迭代顺序、定点数、显式预算、事务提交、版本化存档和回放校验共同守住权威输出。
5. **Presentation 可删除**：任何权威模块都不得依赖 Presentation；关闭 Presentation 不改变模拟闭包。
6. **单一原生语法入口**：作者文本、既有显式文本与 GUI 共用语法前端；业务绑定由内容声明驱动，不恢复平行兼容解析栈或语义映射层。
7. **Dillen 自有语义权威**：迁入内容与新内容接受同一套 Dillen 规则；语义缺口由原生机制声明与通用原语补齐。逆向证据可权威说明参考版本的实现事实，但不能替代 Dillen 机制契约，更不能把同名机制实现成原行为复现。
8. **来源可追溯**：原生节点、Authoring 诊断、Frozen Catalog 和运行时 Fault 使用统一 Source Map 链；尚未贯通的原生语义不得冒充已编译内容。
9. **冻结面显式演进**：破坏性变更必须升版本并提供迁移，不能通过重置黄金值掩盖。

---

## 2. 当前模块边界

### 2.1 Standalone 依赖方向

当前 `Project-Dillen/src/CMakeLists.txt` 的模块顺序与职责如下：

1. `hash_register`：统一哈希原语、ID 与字符串驻留；
2. `source`：文档身份、Span、摘要、诊断和 Source Map；
3. `syntax`：Dillen、原生显式文本和 GUI 共用的 Lexer 与结构化语法树；
4. `kernel`：通用契约、稳定身份、Semantic IR 和冻结描述；
5. `world`：权威世界、组件、关系、机制实例与事务目标；
6. `runtime`：查询、算法 VM、调度、事务下降、Fault 与确定性执行；
7. `persistence`：存档、迁移、回放和校验；
8. `parser` / `authoring`：原生源码发现、布局声明、解析、组合与运行时编译；
9. `adapter/map`：原生地图栅格与地形工具；可选 `adapter/interaction`：原生互动文档到 GUI 数据与冻结提交入口的连接，不进入权威依赖闭包；
10. `presentation/gui`、`presentation`、`presentation/gl`：可选 GUI 解释器、绑定和图形后端；
11. `host`：装配、启动与宿主生命周期。

`dillen::standalone` 不链接 Presentation。旧 HOI3 Parser、Content、World Builder、External Importer 和 Mapping Profile 已从目标图及源码移除；独立 Oracle 与原生地图工具保留。

### 2.2 包与规则职责

- **Contract Package** 声明跨机制 Capability 契约，不承载提供者实现。
- **Mechanism Package** 提供 Schema、Definition、Spawn、Algorithm 和 Capability 实现。
- **Root Ruleset** 选择唯一根规则集和初始依赖闭包。
- **Extension Ruleset** 以显式、确定顺序组合附加内容。
- **Content Package** 只提供数据与脚本，不拥有 Kernel 语义。
- **Presentation Package** 消费 Query/Binding，不进入权威 Fingerprint 或模拟闭包。

跨机制交互通过 Capability Contract 完成；消费者不得引用提供者的 Mechanism Type 或 Instance ID。

---

## 3. 当前能力与边界

### 3.1 Package、冻结目录与身份

当前已形成以下闭环：

- Root / Extension Ruleset 的显式选择、确定性组合与依赖闭包冻结；
- Package Lock、Source Lock、逐 Source Artifact 和规范 Source Map 摘要；
- Ruleset Fingerprint v5，把选中内容及其来源身份纳入权威目录；
- Runtime Save v7，把 Source Map 摘要纳入持久化身份；
- 未被规则集选择的 Registry 内容不会进入 Frozen Catalog 或初始权威世界；
- Presentation 不进入权威模拟闭包。

### 3.2 Definition、Semantic IR 与执行

已支持：

- Capability、Component、Entity、Relation、Mechanism、Algorithm、Definition、Spawn 和 Ruleset 的注册、解析、冻结与实例化；
- 静态 Definition 的组合、批量表格与确定性替换语义；
- 统一 Semantic Program 下的嵌套 Scope、Trigger 树、Effect Block、类型化表达式和通用事务下降；
- `AND` / `OR` / `NOT`、集合量词与计数、缺失值策略、动态目标和集合 Effect；
- Boolean、Integer、Decimal、String、Reference、Enum、Object、List 等 `MechanismValue` 在通用读取、比较和结构化值路径中的表达；
- Declarative Algorithm 与受控 Script 共用事务语义，后者额外提供确定性跳转、yield 和可持久化 Continuation；
- Destroy、指令预算、单实例 Fault 隔离、失败策略与显式恢复；
- Capability 的版本协商、稳定广播和 `target_role` 定向投递。

Component 默认值与 Entity 字段已接入结构化作者初值；历史初始化支持显式映射的标量、Object、List。2026-10-15 继续补显式 Entity／Static Definition Reference 绑定与具名 Object 成员引用，不推断字符串身份。随后接入声明式选中文件的嵌套 Entity 装配，详见 §4.6；Mechanism Definition / Spawn 的结构化初值和任意嵌套值内引用仍须分别闭合，不能以某一路径已支持结构化值代替完整链路验收。

### 3.3 Scope、Query 与 Presentation Binding

共享 Query 系统当前支持：

- Entity、Relation、Mechanism Instance、Static Definition 与不伪造实体 ID 的 World 根；
- 词法嵌套 Scope、命名上下文、Current、Relation 多跳、Relation source/target 端点投影、Filter 与 Predicate；
- 稳定排序、去重和稳定 iterator；
- `exactly_one`、`zero_or_one`、`many` 静态基数；
- Entity、Mechanism、Static Definition 字段终端，以及直接返回类型化值/引用的 `scope_value`；
- `missing = skip | empty | fault` 的统一语义；
- Query 结果项保留产生它的 Scope Subject，供 Presentation 作为稳定集合键；
- Mechanism Panel 与 Map Mode 共用同一 Query 编译和求值入口；
- `query_list` 消费 `many`，稳定呈现新增/删除项、空集合与 Fault；普通单值控件继续在编译期拒绝 `many`，不得静默截取第一项。

### 3.4 原生文档与 Source Map

作者文本、原生显式文本和 GUI 共用 `src/syntax` 的 Lexer / CST。`*.dsource` 声明文件匹配、互动项路径、身份字段、字段角色及逻辑操作符；`parser` 保留重复字段、原始顺序、字节内容与逐节点 Span。Standalone 加载后保留原生文档及 Authoring Source Map。

`events` 与 `decisions` 的 169 个文本已由声明式布局分类；九个结构异常文档仅保留 token、原文与诊断，**不进入互动绑定**。通用操作符声明将叶节点与字段 Effect 下降到 Semantic IR；Trigger、显式来源角色和字段 Effect 已按冻结 Catalog 类型解析。选项身份及提交条件由布局显式声明，主体与所选选项可组装为通用事务，提交入口以当前权威世界重验资格。暂存执行已统一使用隔离世界及既有事务执行器，后续读取可见字段、拓扑、Mechanism、收件箱和 RNG 变更。声明命名空间的交互已可通过 Authoring 登记为通用 Context Program，由 Ruleset 显式选择，冻结入口 ID、类型化事务及来源，再按 ID 调用；同命名空间重名严格拒绝。独立条件已随程序冻结，按 ContextPredicateId 经共享 Query 求值器只读查询，不需要源文档对象或临时拼接 IR。非字段操作的原生声明与结构化参数、控制器调度和语义级持久化仍待补齐。真实 Event 验收仍限于三个样本，不得把通用注册/查询夹具通过当作全部玩法已实现。旧 External / Normalized / Generated / Mapping 链已删除。

原生历史文本支持声明式文件名前缀或显式根字段身份；日期采用正整数年月日三元组。指定初始化日期后，先按源顺序应用基线，再按日期及同日源顺序应用历史。结构根类型由 Component Schema 决定，嵌套使用显式 object/list；从 Entity 初值开始递归合并对象、追加列表，异型覆盖。同一主体字段的跨文件写入严格报冲突；全部文件绑定成功后才作一笔原子事务。游戏历史布局已接入国家／省份身份、归属／控制／核心／首都、建筑、显式基础数值、十类任职关系、国家／省份旗标与显式类型化引用。选中文件的嵌套实例与缺口记录见 §4.6；任意嵌套值内引用、军事人物和其余未绑定机制仍未完成，不能宣称全部历史语义已执行。

原生互动投影已独立保留有序选项、显式身份、选项数据及 Effect 原始节点；未声明的条件和 Effect 不阻断结构化预览，也不会被静默执行。可选 `adapter/interaction` 使用现有 GUI 数据、图片、文本、本地化和列表控件显示 Event，并把点击接到冻结程序与选项 ID 的既有事务入口；缺失身份、语义登记或来源不匹配时禁止执行。展示字段与操作名称由 GUI 文档和调用方绑定指定，Kernel 不认识 title、picture、flag 或 Event。

### 3.5 哈希、符号与诊断

- 哈希原语、稳定 ID 构造和字符串驻留集中在 `hash_register`；
- 模块通过统一注册系统取得 ID 与可诊断名称，不各自维护不兼容的哈希表；
- Frozen Catalog 只保留选中闭包需要的符号；
- Source、Authoring、Runtime Fault 使用类型化诊断与可回溯名称。

新增身份域必须声明归一化规则、哈希域和冻结影响，不能复制私有哈希实现。

### 3.6 Persistence 与线程契约

- Save、Migration、Replay、Fact Stream 和校验和已进入版本化闭环；
- 算法派发与权威提交分离，结果槽位由枚举位置决定；
- 提交、稳定标识分配、事件/快照发布和 RNG 推进保持单线程权威顺序；
- 逆序填槽与正序填槽的权威字节一致性已有守卫。

真正的 worker pool 尚未落地。实现并行执行时，必须同批提供 1 线程与 N 线程存档、回放和 Fact Stream 逐字节一致的对拍守卫。

### 3.7 GUI、地图与原生内容

- Script GUI 核心解释器已迁入 `src/presentation/gui`，由 Dillen Presentation 单向依赖；
- GUI 控件树、Query Binding、DDS/TGA/字体资源和 OpenGL 后端已形成可运行基础；
- 地图具备 CPU 河流与边界几何、纹理资源迁移、近景细节和既有 HOI3 复原成果；
- 地图当前作为维护中的 Presentation 能力暂时封存，不阻塞 Kernel 与解释器建设；
- 政治历史状态、天气、战争迷雾、文字层和对象层等待对应通用数据或解释器能力，不在当前地图阶段硬编码；
- 原 HOI3 Parser、Content 和 World Builder 已移除；地图通用工具与独立逆向 Oracle 不属于该闭包，继续保留。

### 3.8 当前验证基线

2026-09-27 完成 `build-dillen-core` Debug 全量验证，**78/78 CTest 通过**。不同 CMake 功能组合拥有不同测试清单，该数字只标识此次绿色 checkpoint，不代表所有构建目录都应固定为 78；新增能力后测试总数可以增长，但不得在已知红色工作树上开始大规模重构。

基线至少覆盖：

- architecture guard 与 Presentation 可删除性；
- Authoring Parse / Resolve / Compile / Diagnostic 黄金面；
- Semantic Scope / Trigger / Effect / Script 执行；
- Query / Presentation Binding 与 Source Provenance；
- Package Lock、Source Lock、Fingerprint 和 Runtime Catalog；
- Save / Migration / Replay / Thread Contract；
- 原生源码布局、GUI / 地图相关探针；已删除的兼容层探针不再计入。

---

## 4. 开发顺序与能力验收计划

### 4.1 基线纪律

每个阶段开始前必须满足：

1. 工作树中的相关变更已被理解，不能把未知改动当作基线；
2. 最小相关测试先通过，再运行完整 CTest；
3. 破坏冻结面时已准备版本、迁移和黄金守卫；
4. 新能力有真实作者夹具，不只存在 C++ 构造测试；
5. Debug 过程写入 `project dillen debug备忘录.md`，主备忘录只在结论稳定后更新。

### 4.2 冻结契约门禁

以下工作必须遵守 `Project-Dillen/FROZEN_CONTRACTS.md`：

- Save v7、命令与事件 variant tag、规范字节和校验和；
- Stable ID、Ruleset Fingerprint v5、Source Map 摘要；
- Capability ABI v1；
- Authoring Parse / Resolve / Compile / Diagnostic 可观察结果；
- 权威线程顺序与快照边界。

黄金测试失败时，先判断是回归还是有意演进；不得直接更新数字使测试变绿。

### 4.3 已完成：Query / Presentation 通用闭环

以下两项已完成：

1. **Relation Endpoint Scope**：Relation 已是一等 Query Subject，`endpoint = source | target` 使用统一 Scope Resolver 和 Evaluator；
2. **List 控件**：`query_list` 直接消费共享 Query 的 `many` 结果，结果项携带 Scope Subject 稳定键，并呈现空集合与 Fault。

验收条件：

- 作者语法、Semantic IR、编译期类型与基数检查、运行期求值使用同一条链；
- Source Span 能落到具体 Scope Step、Binding 或控件声明；
- 不出现 `many -> first`、无序容器迭代或 Presentation 私有路径解析；
- Panel 与 Map Mode 的既有单值绑定保持兼容；
- 相关探针和完整构建通过；完整测试基线按 §3.8 的纪律继续维护。

### 4.4 第二优先：结构化初值

仅在实际 Gameplay Package 需要时，补齐 Definition / Spawn 的 List、Object、Reference 初值：

- 复用 `MechanismValue`、类型检查和现有结构化表达式，不新增平行值系统；
- 从作者文本、Resolver、Frozen Catalog 到实例化完整贯通；
- Reference 必须在加载期解析到稳定身份，不能把可编辑字符串留到运行期；
- 存档或目录形状变化时按冻结契约演进。

### 4.5 第三优先：用通用机制承载四领域

政治、经济、军事、外交四领域都需要按 Dillen 规则设计机制；已迁入的显式文本是首批原生内容与需求语料，不是原引擎机制规格。建设顺序为：

1. 用真实 Package 编写目标机制最小纵向切片；
2. 证明缺失的是跨领域、跨 Ruleset 可复用能力；
3. 优先用 Static Definition、Semantic Program、Query、Capability 和 Effect Block 表达；
4. 只有无法由现有通用原语组合时，才提出新的 Kernel Primitive；
5. Primitive 必须由至少两个独立领域夹具证明通用性。

禁止以“支持某个旧文本关键字”为理由追加领域 opcode。

### 4.6 权威初始世界收尾与交互接线边界

**2026-10-16 恢复接线进度（尚未构建验收）：**用户确认 Decision 的 potential 控制可见、allow 控制可用，提交前同时重验；显式空根块为 true，缺字段仍拒绝，Event 规则不变。Decision 已通过声明式 operators_from 复用 Event 操作符；原生世界入口只挂载已有旗标 Event／三条 Decision 验收样本，显式世界角色使用原生空旗标实体，不借夹具补初值。增加冻结程序的查询／调用控制台入口与现有回归用例，未运行测试，未改 GUI 布局或扩展军事机制。详细范围见 `NATIVE_EVENT_DECISION_AUDIT.md` 与 debug §4.48；此前收尾核对记录描述的是接线前状态。

**当前首要目标：完成权威主世界框架、国家资料、历史初始化和基本数据接线，使 Event/Decision 等交互读取同一个真实世界。** 在此之前不恢复逐事件业务扩展，不以地图／测试窗口能显示或某批探针通过冒充主线完成。每轮须分别汇报已接入、已验证、尚缺与待用户决定的内容。

**2026-10-16 收尾范围：指定日期、尚未推进模拟的权威初始世界。** 最小范围限定为国家／省份身份、独立所有权与控制权及核心／首都、建筑等级、显式基本数值、已有资料的人物与任职，以及初始化来源查询／存档重载。OOB 与军事人物保留已完成切片并冻结；单位类型 Definition、装备、战斗、补给、生产公式及政党／意识形态运行机制不再作为本阶段前置任务。不追求所有历史字段的 unbound 清零，也不以逆向参考中出现同名机制为扩大范围的理由。

本轮仅核对源码与既有结果，未构建、运行测试或启动窗口。上述最小框架已有实现和上一批真实启动／存档结果支撑，可按允许显式内容缺口的边界收尾，**不代表全部历史机制或当前工作树全量验收完成**。国家标识、所有／控制／核心、旗标、建筑和已初始化任职等数据足以支持恢复一批有边界的 Event/Decision 接线，不需要先扩展军事系统。

**交互尚未与真实世界闭合：**原生世界入口未挂载 events/decisions，Root 仅选择国家初始化程序；现有 Event Session 使用独立夹具及显式测试初值，不能当作真实历史世界交互验收。通用 Event 布局尚缺完整可执行登记声明，Decision 布局尚无叶条件／Effect 操作符；具名及集合 Scope 等已有用户定义，缺的是实现，不重复索要定义。下一步应按真实原文选择已有状态可支撑的完整交互，接入同一 Root、登记条件／选项身份并复用既有 Semantic IR，而不是继续堆叠世界领域。资源缺失不补零，dissent 等夹具初值不带入正式世界；全局角色、日期读取、变量容器及状态更新规则只按所选交互需求补齐。本轮未实施这些接线。分层核对见 `Project-Dillen/NATIVE_EVENT_DECISION_AUDIT.md`，证据与未验证项见 debug §4.47。

2026-10-15 用户进一步确认 OOB 初始化契约：截止启动日期只装配最后一次选中的 OOB，不累加旧编制；实例身份由国家＋OOB 文件身份＋层级／同级序号确定性派生，不批量补写原文 ID。同一内容重复启动和存档恢复须保持身份；编辑或重排编制后的跨内容版本身份不承诺不变。本阶段只装配显式数据／父子关系／位置与人员引用，不从参考程序推导战斗、补给或生产机制。**现已接入选中编制的层级实例、归属、显式位置／基地及军事人物引用；单位类型 Definition 引用和其余未知语义仍未闭合。**

上一批补齐国家／人物 Entity 到其静态资料的类型化引用，保留共享文件下的独立身份；历史国家／省份旗标按日期进入既有旗标 Component，未定义变量和基本数据不因空旗标容器获得初值。通用历史绑定补显式 Entity／Static Definition 引用；全局旗标路由和任意嵌套值引用仍待补齐。该批结果见 debug 备忘录 §4.44。

OOB 走统一解析器的声明式 assembly，所有候选先登记为不自动实例化的通用 Entity Definition，日期选择仅影响本次创建事务，不改变 Catalog。用户确认：缺失或损坏的选中编制允许带显式缺口启动，写入国家初始化来源并随存档保存；不生成伪实体、不回退旧编制、不将未装配视为零部队。真实缺口清单见 `Project-Dillen/NATIVE_WORLD_CONTENT_GAPS.md`，该批集中验收与调试记录见 debug §4.45。

2026-10-16 军事人物已接入同一静态 Definition／Entity／历史初始化通路：与部长分离身份空间，所属国家取记录 `country`；`rank` 仅按日期保存明确数值，缺失不补零，零不推导死亡、退役或禁止任职。用户确认 `history/leaders/load_order.txt` 显式后文件覆盖，静态资料与日期历史必须取同一获胜记录；结构不完整文件整份列缺口，不修原文、不装配部分人物，OOB 缺失 `leader` 记为未解析引用。实现与该批验收见 debug §4.46。该切片按本节收尾范围冻结，不再优先扩展单位类型引用；资源声明、运行机制和政党／意识形态业务另列后续，不阻塞基于已有真实状态的交互接线。

2026-10-13 用户调整推进顺序：暂时封存 Event/Decision 的新增业务接线，先建立可供脚本查询和修改的权威世界数据。本阶段先读已有原生静态定义，再完成指定日期的国家／省份及其他历史初始化；已有 Event GUI、Trigger/Effect、地图成果保留，不回退、不继续逐事件堆叠底座。静态国家定义不等同于该日期活跃国家；人物定义不等同于当前任职关系；资源声明等待用户补齐。

本轮原生静态接入沿同一语法解析器与 Static Definition 管线完成，建筑、意识形态、政府、职位、国家注册及部长资料由内容 Schema／`.dsource` 描述，Kernel 不认识业务词条。用户确认国家文件可以共享但国家标识必须单一；人物重复字段及跨文件重复记录覆盖，文件顺序显式采用 common/countries.txt 的注册顺序，共享文件只加载一次。独立政党定义尚未找到。2026-10-14 用户确认 decay 是数据加成／减成声明，不适用覆盖规则；不同内层科技键的多个块必须全部保留。静态绑定通过字段级 repeat = collect 原序保存每个块和正负值，不擅自求和或施加到世界，不改变人物重复覆盖规则。同科技键跨块也保留原文数据，其运行组合规则尚未推导。2026-10-15 用户授权后完成本切片定向构建与验收；此前源码记录见 debug 备忘录 §4.38—§4.40，最新验证见 §4.43。

2026-10-14 国家注册继续引用共享原文件读取颜色、图形文化、命名池与编制模板，保留单一 tag 身份与列表重复数据；任职、选举等机制不从静态元数据推断。静态 Definition 通过声明式 Entity table 装配国家身份及颜色，不再复制固定日期国家表。历史布局接入数字省份身份以及所有权／控制权／核心／首都关系，按指定日期下降到既有原子 World Transaction；显式 empty 基线重建声明范围，不继承旧地图场景的固定日期关系。政治地图入口及地图模式诊断已切换到 dillen.native_world_root；2026-10-15 已构建实际政治地图窗口入口，不等于其他历史机制已完成。政党和意识形态行为留最后处理。

用户确认 government_in_exile 是流亡政府标识；登记但当前无领土、也未标记流亡政府的国家仍建身份实体，但标为非活跃，其国家条件判假。原生内容中的初始化程序按所有权／流亡标识计算 active，Event/Decision 的实际条件树采用通用声明式门禁；无 Trigger 的显式调用特例保留。当前仅闭合启动分类，未来所有权／流亡状态变更须维护该派生状态，不能宣称完整国家存续机制已完成。历史未给出的 dissent、energy 等基本数据暂不补默认值，资源定义等待内容补齐。ALG/MAD/MOR/TUN/LBY 已补最小登记；FLL/RCM 只登记叛军身份，机制后续处理。1936.1.1 实际启动发现 34 项任职引用未解析，涉及 14 个缺失人物身份，替代此前仅列三个身份的静态盘点；清单见 debug 备忘录 §4.43，不编造人物。

已移除无运行入口引用的 country/hoi3_1936 固定国家／关系快照及空目录；政治 Presentation 资源和地图几何保留。demo/dillen_demo_1_0、demo/event_test 及现存语义／会话夹具仍承载回归或可交互测试，不属于废弃内容，不能为清目录删掉仍有效的回归。清理时的源码记录见 debug 备忘录 §4.41，后续构建及实际原生世界验收见 §4.43；未提交工作树。

2026-10-15 主线进一步明确为指定日期的同一个权威世界：国家、省份、所有权／控制权、建筑、明确给出的基本数据与已有资料的人物任职共同初始化、查询及保存重载。用户确认省份 energy／metal／rare_materials／crude_oil／manpower／leadership 为省份基础值，国家历史中的资源数值为国家初始存量；只加载显式数值，缺失不填零，不附带产出、征募、转移或汇总公式。建筑未声明等级为 0，已给出等级原样加载，不按静态建造上限裁剪。资源定义和运行公式仍待内容声明，政党／意识形态及叛军机制不提前推导。

本轮源码已接入 Object 成员式历史赋值、Root 显式源包／实体类型的 Component 附着、十类任职关系及初始化来源记录。所有业务名和默认等级均在原生内容声明，Kernel／World／Runtime／Persistence 不增加业务分支。缺失任职身份通过显式声明记录 unresolved 并清除该次 set 的旧任职，不造人物或保留过期关系；缺 Schema、歧义身份和其他未获准缺失的关系仍严格拒绝。初始化来源与缺失／未绑定清单作为普通 Object Component 跟随既有存档，不等同于后续玩法修改的来源追踪。

新增无图形入口 dillen_native_world，使用与地图入口相同的原生 Root，可按 tag／省份 ID／人物 ID 查看状态与关系，查询缺失清单并使用既有 save／load。2026-10-15 用户授权后完成 Release 构建及 9/9 定向测试，包含真实原生内容 1936.1.1 启动、身份查询及保存／重载／再保存字节一致性；既有夹具覆盖日期、所有／控制分离、建筑默认与缺失基础值、任职缺失和来源保存。未跑全量 CTest，不能宣称全仓绿色或全部历史业务已完成。地图与独立控制台使用同一 Root／日期，但不是实时共享同一个会话；为满足既有地图调试面板绑定显式冻结生产契约，未选择任何生产 Spawn，实际机制实例为 0。该批之后的推进边界以本节 2026-10-16 收尾结论为准，不因内容缺口自动扩大领域范围。过程及窗口验证记录见 debug 备忘录 §4.42—§4.43。

基于统一 CST 与声明式互动布局完成 Event 基础通路，后续复用到 Decision 等原生显式文本：

用户进一步明确：Event 首先是 **id、Trigger 块、Effect 块、option 控件、picture 控件与 text box** 的完整通路。flag、var 是条件/表达式的操作数，不应被拆成不断扩张的独立“事件能力底座”。优先复用已有解析、Semantic IR、GUI 和事务执行器完成这条闭环，不以新增样本数量或逐关键词机制声明替代完整事件结构及展示。

2026-10-09 用户确认收尾标准为 **完成通用 Event 闭环，未定义业务严格报错**，不要求先发明战争、部队等领域机制。该边界现已完成：完整有序结构保留、声明式 Trigger/Effect 绑定与冻结、当前资格重验及原子事务、option/picture/text box 接入已有 GUI；真实字体、描述折行、多行裁剪与选项文字/点击区域同步滚动均接通。事务失败保留诊断，重复/过期/其他面板点击不能改变权威状态。未声明操作符保持 Source Map 诊断，允许查看但严格禁止执行；不以空操作冒充支持。

**通用闭环不等于全量原生条件/业务已接受**：CST 结构读取、字段角色、原生语义绑定、Schema 解析、可执行登记与权威世界求值必须分阶段验收。GUI 预览、测试默认主体提取或无 Trigger 的显式调用样例，都不能证明其他原生条件可执行。Native 参数当前的 String/Boolean/Integer/Decimal 接口也不等于 Kernel 完整类型系统已经接入；Reference/Enum/复合参数和带参数的关系查询应补充通用声明式绑定，不增加逐业务 Kernel opcode。flag/var 仍是条件/表达式操作数，不另造事件能力底座。未知业务先提供字段、形态、频次、Scope/参数上下文及来源清单，再由明确的 Dillen 契约定义；既有专用声明不能暗中应用到其他文档，不凭原引擎行为、相似拼写或默认状态补规则。当前实测审查见 `Project-Dillen/NATIVE_EVENT_DECISION_AUDIT.md`，过程证据集中于 debug 备忘录 §4.32，不把全量业务未声明描述为通用事件结构丢失，也不反向宣称已完成全量执行。

用户指定根目录 `条件类词条.txt` 为 Trigger 条件的语义参考；未收录或含糊、与现有权威 Schema 冲突的条目先询问，不以原引擎逆向或名字相似推定。词条中的阈值语义由声明式 `assignment_compare` 表达，显式比较符号继续保留；领土/控制/核心条件读取已有关系并比较端点身份，不另造重复状态。已给出定义不等于已有世界状态，统计派生量仍须复用真实权威关系或机制。实测覆盖与待确认项见审查报告及 debug 备忘录 §4.33，不在开发路线内堆叠逐条件 debug 条目。

2026-10-12 用户补充确认：owns 表示领土所有权，is_core 表示核心；controls/faction/government/ai 分别判断控制省份、阵营归属、政府类型和 AI 控制。**原生 Event 不存在 ROOT 字段**，事件主体是内部调用上下文，不要求原文补 ROOT。FROM／THIS 分别是显式行为来源／受体，征服只是其中一种行为；THIS 不随嵌套 Scope 改变，也不默认等于事件主体。controller 从当前省份的权威控制关系进入实际控制国，不以所有国代替，也不改变行为角色。角色类型、基数、缺失及关系查询均由模板声明；必要状态 Schema 不猜正式初值或机制更新规则，标量 Reference／未定义业务不因块式 Scope 接通而自动获准。细节见 debug 备忘录 §4.34。

**验证节奏由用户决定**：不再每完成一个业务分支就自行运行探针。开发阶段继续实现和静态代码审查，集中探针／运行验证在用户明确要求的时机执行；已执行的历史结果注明适用版本，不用来宣称未回归的最新工作树绿色。

2026-10-13 用户补齐 `Trigger字段待定义清单.md` 并提交 `效果类词条.txt`，二者作为 Dillen 原生内容的规则依据，含糊、暂缓或自相矛盾处仍先询问。dissent 读取当前 Scope 国家；变量归属当前 Scope、允许一位小数、未定义条件为假，change_variable 缺失键以 0 初始化后增减。旗标、结构化变量及政府赋值沿通用声明式参数、Object 表达式、类型化 Scope 与暂存事务接线，**不增加 Event 专用子系统或领域内核 opcode**。国家／省份旗标严格归属主体，全局旗标必须提供显式 world；党派块依用户要求暂缓，不以执政政府或旧引擎规则代替。权威状态装配、历史初始化与具名地区 Scope 仍独立补齐，不用本轮新增声明冒充全量事件可执行。具体变更、待确认细节和未运行验证记录见 debug 备忘录 §4.35 及待定义清单 §7。

同日进一步确认：land_fort 读取当前省份的要塞等级；random_list 按总权重归一化。加权选择的随机流须由内容显式声明并持久化，与分支 Effect 同笔事务，失败不消耗，流缺失严格报错。实现使用通用固定 Object 成员比较与加权 Effect Block，不在 Kernel 识别游戏关键词，不暗设种子／单例流，不复制第二套随机事实。建筑状态和流仍由权威初始化装配；建筑增级边界、AI 权重和事件语义重放不因此自动完成。新增源码及用例未构建／运行；详细静态收尾见 debug 备忘录 §4.36。

**已定义与未实现不得混淆**：国家／省份／地区、owned/neighbor 集合、Modifier 有效性与人物任职均已在用户清单定义。它们的未接线属于实现责任，不重新索要契约，也不能用尚未初始化的世界状态当作无限延期的理由。清单里的原始问题和旧计数仅是历史记录，以用户答复／后续确认为准。人物任职查询已复用已有关系与身份比较接线，不增 Kernel 业务分支；其他已明确 Scope 与 Modifier 查询继续作为实现任务。具体状态见 debug 备忘录 §4.37。

图片键按显式 GUI 资源声明解析；已有唯一对应纹理已登记，缺失资源继续报告，不凭运行时文件名猜路径或伪造图片。损坏文档仍隔离，待逐文件确认后修订。上述内容缺口、未声明领域规则及派发/调度/语义级持久化不与通用 Event 闭环混为一谈。既有状态规则见交互契约与 debug 备忘录 §4.18，收尾证据见 §4.21；下一步复用这条通路推进其他明确的显式内容，不再逐样本扩张事件底座。

原生 Event 的引擎内可交互测试入口为 `dillen_event_test`，使用实际 SDL/OpenGL、原生文档加载、冻结程序、GUI 路由和原子提交，不改地图。直接登记并加载 `presentation/interface/eventwindow.gui`、`core.gfx`、`eu3dialog.gfx`，通过单独 `event_binding.gui` 接入数据和动作，禁止绑定覆盖几何与资源样式。选项复用原生模板、位置资源及真实 DDS 尺寸；正文使用原文区域、字体与字形编码，动态图片保留控件几何。按钮执行已核对的 `buttonstate.fx` 正常/悬停/按下/禁用效果；未知 shader 严格报告，尚无任意 HLSL 编译能力。可移动窗口以运行时根位置接入同一布局，背景/标题可拖动，选项与列表优先，失焦取消输入，不改原文几何。目标是**已有原生游戏内容的完整实现，不是原引擎复刻**。窗口可验证原生 400/401、Trigger/ROOT、滚动选项、显式 world、事务回滚及未定义业务拒绝；操作说明见 `Project-Dillen/demo/event_test/README.md`，纠错与验证过程见 debug 备忘录 §4.23—§4.24。系统字体提供器当前为 Windows 实现；测试世界初值与右侧操作栏不是正式游戏规则。

原生本地化已接入 Event 测试运行窗口：当前中文文本使用 CSV **第二列**，`Dillen-Game/localisation/load_order.tsv` 显式声明文件顺序与 UTF-8/GBK 编码，保留源文件原编码，不批量转写。重复键不作为严格错误：同一 CSV **后行覆盖前行**，跨 CSV 按**显式加载顺序后文件覆盖前文件**，不删除或重命名原始重复项；空末行不回退。`excluded_entries.tsv` 仅屏蔽 `SemperFi.csv` 中的 `civil_war_desc`，不屏蔽其他文件同键。Presentation 的通用 CSV Catalog 保留来源文件、行号与字节位置，错误末行保持错误，不用前行掩盖；配置加载失败不部分替换既有 Catalog。标题、正文、选项均从真实 CSV 查询，400/401 的测试替代文案已移除。引号/内嵌分号/多行字段及展示阶段的字面 `\n` 换行已实现；动态占位符缺少显式上下文时保留原样，不发明舰名或国家值。GBK 转换与现有系统字体提供器当前为 Windows 实现。异文审阅表与调试证据见 debug 备忘录 §4.25—§4.27。

**本地化动态字段暂缓，值必须由权威世界提供**：`$NAME$`、`$NUM$`、`$TYPE$`、`$COUNTRY$` 等成对 `$` 包围的字段不是静态 CSV 替换规则。字段含义、当前 Scope/来源及随世界状态变化的值，后续由权威事件上下文与统一 Query/Presentation Binding 提供，不从键名、事件 ID、文件名或 UI 常量推断。`$NUM$ $TYPE$出口到$COUNTRY$` 中包围变量的特殊字符属于另一个待定义的文本表现层；目前保留原文，不猜测其富文本/颜色含义，也不删除或转写源数据。权威事件尚未建构时暂不接入动态插值，不得用测试替代值宣称已完成。

**Event 模板由玩家身份及原生内容声明选择**：`eventwindow.gui` 支持 `bg_event_temp = { visible = 模板名 guiTypes = { ... } }`。同名 EventWindow 的条件变体各自拥有按钮模板与位置资源；渲染、文本、点击、裁剪和拖动都使用同一被选布局。`common/event_temp.txt` 的模板名列表由共享结构化语法解析，选择使用**玩家所游玩国家的权威 tag，不是事件 tag，也不是 ROOT 主体 tag**；玩家与事件主体必须分开传入。GUI 不硬编码国家、模板归属或首个模板回退。没有匹配或多个匹配时不盲选，尚未定义的其他国家不被隐式归到现有模板。背景资源引用统一指向 `presentation/gfx/interface/event_bg_temp`；新版 JAP 保持左页正文，右页采用更宽图片框及更窄竖排标题框；CHC 左页上半部左框放图片、右框放竖排标题，下半部放正文与选项，右页保留纹理印刷内容。CHI 布局不变。`writingMode = vertical_rl` 以正立字形从上往下、列从右往左布局并裁剪，不把横排文字整体旋转。测试窗按用户确认规则**默认玩家 tag 等于事件接收主体 tag**：只取明确 ROOT 必须成立的 AND 分支中的正向 tag；无固定 tag 时由调用主体提供，不从 NOT、OR、其他 Scope、文案或文件名猜测。`event <id> [subject_tag] [player_tag]` 可分别指定二者，均查询已声明测试实体；测试世界显式提供 CHI/CHC/JAP，正式游戏的玩家身份由会话提供，不套用测试默认值。测试默认主体选择不等于 Trigger 资格通过，不放宽未定义业务或事务规则。实现与验收证据见 debug 备忘录 §4.29—§4.31。

**统一调试入口：`~` 是所有后续系统和游戏内调试保留的热键**，由 Presentation 的可复用 `DebugConsole` 模型承载，命令由调用模块注册，不混入 Kernel 或隐式修改权威状态。Event 测试窗已接入键盘/UTF-8 文本输入、回车、退格与历史；`event <id>` 复用统一前端展示结构有效的原生 Event。已冻结入口按原事务规则执行；未绑定业务允许测试调用端显式开启预览按钮的悬停/按下/点击反馈，但执行资格始终为 false，点击严格拒绝未登记效果，不修改权威状态。预览输入状态与执行资格分离，不放开已登记入口的失败 Trigger。未知/重复 ID 报来源，不盲选或执行空操作。控制台打开时优先捕获输入，Esc 先关闭控制台，再次按才退出窗口；不改变原生 Event GUI 布局。未显式声明对齐的按钮文字默认居中，显式声明仍优先；修正证据见 debug 备忘录 §4.28。

- 结构异常文档继续隔离，按 Dillen 原生内容规则明确版本化修订或排除策略，不从部分 CST 静默编译；
- 叶节点和 Effect 经内容声明的通用机制契约解析，进入同一 Semantic IR；
- 无法绑定的节点产生带 Source Span 的明确诊断，不静默丢弃；
- 不向 Kernel 注入国家、事件、决议等专用对象或恢复兼容映射层；
- 原生内容通过普通 Authoring、Freeze、Fingerprint 和 Persistence 路径验证后，才声明玩法语义覆盖。

交互运行契约已确认：显式事件主体与独立的行为来源／受体角色（原文不要求 ROOT 字段）、不默认每日轮询、选项由玩家或独立 AI Policy 明确选择、主体 Effect 先于所选选项 Effect 且同笔事务、后续步骤读取事务内新值、提交前重验资格。调用型无 trigger 例外须由布局明确声明，不能默认放行。具体规则见 `Project-Dillen/NATIVE_INTERACTION_CONTRACT_PROPOSAL.md`；按实际事件需求补剩余语义，不再并行推测未使用的机制。跨事件/其他机制派发、确定性延迟调度与语义级持久化仍是后续能力，不是展示文本的前置条件。

选项通过 `choice_identity` 显式声明身份字段，缺失或重复只允许预览，不以显示键或源序号兜底执行。`commit_predicate` 显式指定提交条件，其余条件只作为独立查询。`.dsource namespace`、Ruleset `required_context_programs`、Catalog 冻结及 ID 调用已接入；Kernel 只持有通用上下文程序和入口。GUI 显示资格不授予执行权限；提交校验展示源与冻结程序一致性，重验当前资格，成功后关闭本次面板，拒绝重复/过期点击。独立 GUI 包与适配器可删除，不改变模拟语义。

### 4.7 后续：确定性并行

并行化晚于语义闭环，且必须一次完成：

- 有界 worker pool 和明确的 `parallel_safe` 契约；
- 只并行算法计算，不并行权威提交；
- ThreadSanitizer 或等价内存安全验证；
- 1 线程与 N 线程在多轮、多事件、多 Fault 场景下逐字节对拍；
- 性能收益有可复现基准，调度差异不进入权威状态。

---

## 5. 当前禁止事项

- 不在 Kernel、World 或 Runtime 中加入 HOI3 / Dillen 某玩法专用类型、字段或 opcode；
- 不恢复独立 HOI3 Parser、External Importer 或 Mapping Profile；
- 不把 HOI3 进程行为、旧脚本容错或关键词覆盖率设为 Dillen 机制与内容的权威验收标准；
- 不绕过 Authoring Pipeline 直接构造 Frozen Catalog 或 Runtime 对象；
- 不让 Presentation 进入 Ruleset Fingerprint、Save Identity 或权威依赖闭包；
- 不在运行期解释作者字符串、字段名、Relation 名或外部 AST；
- 不把集合结果隐式压成单值，不用哈希容器自然顺序充当稳定顺序；
- 不在没有版本与迁移的情况下改变冻结格式；
- 不为尚未落地的数据源提前硬编码天气、历史状态、战争迷雾、文字层或对象层；
- 不在红色基线上叠加大规模解释器或四领域重构。

---

## 6. 当前 Checkpoint 与下一步

当前已有统一 Source Map、可编写嵌套 Query / Scope、统一 ID / 字符串驻留、原生语法与互动结构提取、Semantic IR、Effect Block、类型化表达式和可选 GUI / 地图 Presentation。回归范围与测试数字统一记录于 Debug 备忘录；通过既有测试不代表尚未实现的原生 Event / Decision 控制器已验收。

Query / Presentation 的既定两个通用缺口已经闭合；历史结构化初始化、Trigger 查询、上下文角色、显式选项身份、提交条件选择、隔离世界暂存及提交前资格重验已补齐通用入口。交互定义、选项及独立条件已可纳入 Catalog 的显式选择/身份闭包，并由冻结 ID 调用或只读查询。权威初始世界按 §4.6 最小边界收尾；下一步优先将已有状态可支撑的原生交互接入同一世界，不以补完军事与全部历史业务为前提，已有展示及交互成果保留。政党／意识形态行为留最后处理，未给出的基础数据及资源声明不猜初值。已有世界状态存档恢复不等于事件选择/挂起上下文重放，后续仍按实际需求补齐调用调度及语义级 Save/Replay。Definition / Spawn 的结构化初值按 §4.4 在实际 Package 需要时补齐。纯 Presentation 能力由真实界面需求决定，不反向扩大 Kernel。

后续选择依据仍是首个真实 Dillen Gameplay Package 的表达需求，而不是 HOI3 关键字数量或界面外观。
