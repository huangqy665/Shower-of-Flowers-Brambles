# Project Dillen 工程开发备忘录

> **最后核对：2026-09-22。** 本文只记录当前有效的总体架构、能力边界、开发顺序与验收门禁。
> 开发过程、故障注入、性能回归、错误方案和历史测试数字统一见 `project dillen debug备忘录.md`。

## 0. 文档治理

### 0.1 权威范围

本文负责确定：

- Project Dillen 的产品定位、架构不变量和模块依赖方向；
- Kernel、Gameplay Package、Ruleset、Importer、Mapping Profile、Presentation 的职责边界；
- 已进入仓库并有测试守卫的通用能力；
- 下一阶段的开发顺序与可验证验收条件。

局部契约由以下文档展开：

- `Project-Dillen/DILLEN_AUTHORING.md`：作者可见语法、Semantic Program、外部导入与 Query Binding；
- `Project-Dillen/FROZEN_CONTRACTS.md`：存档、稳定身份、Capability ABI、线程和 DSL 冻结面；
- `project dillen debug备忘录.md`：历史审查、故障复现、回归记录、地图与 GUI 调试档案。

源码、测试和版本化契约是实现事实。本文与实现事实冲突时，先把冲突视为缺陷并核对；不得用修改文档掩盖代码回归，也不得用临时实现静默改写架构原则。

### 0.2 维护规则

1. 本文不记录逐轮 Debug 过程、临时探针输出、失败尝试或已经失效的测试总数。
2. “当前能力”只描述已经进入仓库并通过相应测试的内容；设计目标必须明确标记为“待实现”。
3. 改变 Kernel 边界、权威状态所有权、依赖方向、Ruleset 语义或外部导入架构时，必须同步更新本文。
4. 改变冻结格式或 ABI 时，必须同时更新版本、迁移、黄金守卫和 `FROZEN_CONTRACTS.md`。
5. HOI3 兼容层、逆向结论和 Presentation 需求不得反向成为 Kernel 的硬编码业务。

---

## 1. 项目定位与架构不变量

### 1.1 产品定位

Project Dillen 是面向大战略游戏的、机制可定义、加载时编译、确定性运行的通用 Gameplay Runtime 与独立游戏引擎工程。

核心产品不是某一套固定游戏规则，而是：

- 可由 Package 和 Ruleset 组合的机制定义系统；
- 可追溯、可冻结、可迁移的 Authoring 与运行时编译管线；
- 不依赖特定游戏领域的 Semantic IR、Query、Trigger、Effect 与事务运行时；
- 与权威模拟机械隔离、可替换的 Presentation；
- 把外部显式文本映射为普通 Dillen Source 的通用导入架构。

HOI3 的显式内容和行为只作为兼容输入与参考 Oracle。它在表达能力上必须是 Dillen 通用能力的真子集，不能定义 Kernel 的类型、指令或对象模型。

### 1.2 不可破坏原则

1. **模板自定义**：Gameplay 机制由 Schema、Definition、Spawn、Algorithm、Ruleset 和 Package 表达。
2. **不硬编码核心业务**：国家、战争、经济、政治等领域概念不得以专用 opcode 或 Kernel 类型进入通用层。
3. **加载时解析，运行时执行**：可编辑字符串、路径与外部结构在冻结前解析为稳定 ID、Slot、Bytecode 和 Catalog；运行期不重新解释作者文本。
4. **确定性优先**：稳定迭代顺序、定点数、显式预算、事务提交、版本化存档和回放校验共同守住权威输出。
5. **Presentation 可删除**：任何权威模块都不得依赖 Presentation；关闭 Presentation 不改变模拟闭包。
6. **外部格式隔离**：Importer 只规范化外部文档，Mapping Profile 只生成普通 Dillen Source，二者都不能绕过 Authoring Pipeline。
7. **来源可追溯**：外部节点、生成源码、Authoring 诊断、Frozen Catalog 和运行时 Fault 使用统一 Source Map 链。
8. **冻结面显式演进**：破坏性变更必须升版本并提供迁移，不能通过重置黄金值掩盖。

---

## 2. 当前模块边界

### 2.1 Standalone 依赖方向

当前 `Project-Dillen/src/CMakeLists.txt` 的模块顺序与职责如下：

1. `hash_register`：统一哈希原语、ID 与字符串驻留；
2. `source`：文档身份、Span、摘要、诊断和 Source Map；
3. `external`：规范化外部文档与版本化 Mapping 输入；
4. `kernel`：通用契约、稳定身份、Semantic IR 和冻结描述；
5. `world`：权威世界、组件、关系、机制实例与事务目标；
6. `runtime`：查询、算法 VM、调度、事务下降、Fault 与确定性执行；
7. `persistence`：存档、迁移、回放和校验；
8. `parser` / `authoring`：Dillen 源码发现、解析、解析期组合与运行时编译；
9. `adapter`：宿主与通用运行时之间的窄适配；
10. `import_pipeline`：Normalized External Document 到普通 Authoring Workspace 的桥接；
11. `presentation/gui`、`presentation`、`presentation/gl`：可选 GUI 解释器、绑定和图形后端；
12. `host`：装配、启动与宿主生命周期。

`dillen::standalone` 不链接 Presentation。HOI3 内容、解析器和 World Builder 位于可选的 `compatibility/hoi3` 闭包，并依赖 Standalone，而不是被 Standalone 依赖。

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

当前外部 Definition / Spawn 初值仍只接受标量。List、Object、Reference 等结构化初值尚未接入作者语法到冻结目录的完整链路。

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

### 3.4 外部文档导入与 Source Map

唯一允许的外部导入路径是：

```text
External Document
    -> versioned External Importer
    -> Normalized External Document
    -> versioned Mapping Profile
    -> Generated Dillen Source
    -> ordinary Authoring Pipeline
```

当前管线具备：

- 未知字段、重复字段、原始顺序和结构化值保真；
- 逐节点 Span 与 Source Map；
- 稳定文档身份和 SHA-256 摘要；
- 合并时临时 `SourceId` 冲突重映射与 Span 原子重写；
- External、Normalized、Generated、Authoring、Frozen、Runtime Fault 的来源链贯通；
- Mapping Transform 身份进入规范摘要、Fingerprint 与 Save 身份。

Importer 不读取 Gameplay Contract；Mapping Profile 不重新读取原始文件；任何外部格式都不得直接创建 Runtime 对象。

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

### 3.7 GUI、地图与兼容层

- Script GUI 核心解释器已迁入 `src/presentation/gui`，由 Dillen Presentation 单向依赖；
- GUI 控件树、Query Binding、DDS/TGA/字体资源和 OpenGL 后端已形成可运行基础；
- 地图具备 CPU 河流与边界几何、纹理资源迁移、近景细节和既有 HOI3 复原成果；
- 地图当前作为维护中的 Presentation 能力暂时封存，不阻塞 Kernel 与解释器建设；
- 政治历史状态、天气、战争迷雾、文字层和对象层等待对应通用数据或解释器能力，不在当前地图阶段硬编码；
- HOI3 Parser、Content 和 World Builder 只存在于可选 Compatibility 闭包。

### 3.8 当前验证基线

2026-09-22 最近一次已完成的全量验证是 `build-render` 配置下 **83/83 CTest 通过**。不同 CMake 功能组合拥有不同测试清单，该数字只标识此次绿色 checkpoint，不代表所有构建目录都应固定为 83；新增能力后测试总数可以增长，但不得在已知红色工作树上开始大规模重构。

基线至少覆盖：

- architecture guard 与 Presentation 可删除性；
- Authoring Parse / Resolve / Compile / Diagnostic 黄金面；
- Semantic Scope / Trigger / Effect / Script 执行；
- Query / Presentation Binding 与 Source Provenance；
- Package Lock、Source Lock、Fingerprint 和 Runtime Catalog；
- Save / Migration / Replay / Thread Contract；
- 外部导入、HOI3 可选兼容和 GUI / 地图相关探针。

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

政治、经济、军事、外交四领域都需要重新设计机制，HOI3 显式语义只作为可导入参考内容。建设顺序为：

1. 用真实 Package 编写目标机制最小纵向切片；
2. 证明缺失的是跨领域、跨 Ruleset 可复用能力；
3. 优先用 Static Definition、Semantic Program、Query、Capability 和 Effect Block 表达；
4. 只有无法由现有通用原语组合时，才提出新的 Kernel Primitive；
5. Primitive 必须由至少两个独立领域夹具证明通用性。

禁止以“兼容 HOI3 某关键字”为理由追加领域 opcode。

### 4.6 第四优先：HOI3 Event / Decision 映射

目标通用语义稳定后，再扩展 HOI3 的 Event、Decision 等显式文本映射：

- Importer 只保真规范化 Clausewitz 文档；
- Mapping Profile 把已支持语义生成为普通 Dillen Source；
- 无法映射的节点产生带 Source Span 的明确诊断，不静默降级；
- 兼容层不得向 Kernel 注入国家、事件、决议等专用对象；
- 同一生成源码必须走普通 Authoring、Freeze、Fingerprint 和 Persistence 路径。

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
- 不让 Importer 读取目标 Gameplay Contract，不让 Mapping Profile 重读原始文档；
- 不绕过 Authoring Pipeline 直接构造 Frozen Catalog 或 Runtime 对象；
- 不让 Presentation 进入 Ruleset Fingerprint、Save Identity 或权威依赖闭包；
- 不在运行期解释作者字符串、字段名、Relation 名或外部 AST；
- 不把集合结果隐式压成单值，不用哈希容器自然顺序充当稳定顺序；
- 不在没有版本与迁移的情况下改变冻结格式；
- 不为尚未落地的数据源提前硬编码天气、历史状态、战争迷雾、文字层或对象层；
- 不在红色基线上叠加大规模解释器或四领域重构。

---

## 6. 当前 Checkpoint 与下一步

当前可继续开发的前提已经具备：统一 Source Map、可编写嵌套 Query / Scope、统一 ID / 字符串驻留、外部导入架构、Semantic IR、Effect Block、类型化表达式、可选 GUI / 地图 Presentation，以及 83/83 绿色测试基线。

Query / Presentation 的既定两个通用缺口已经闭合。下一步优先按 §4.4 补齐 Definition / Spawn 的结构化 List、Object、Reference 初值；是否继续扩展模板化 Repeater、滚动/虚拟化等纯 Presentation 能力，由真实界面需求决定，不反向扩大 Kernel。

后续选择依据仍是首个真实 Dillen Gameplay Package 的表达需求，而不是 HOI3 关键字数量或界面外观。
