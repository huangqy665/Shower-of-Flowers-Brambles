# Project Dillen Debug 与历史开发备忘录

> 这里收录从 2026 年 8 月起的开发记录和后续追加的排错材料，不止于最初归档的 9 月。各条的复现路径、数字、进程和版本仅限记录当时。
> 2026-12-25 维护：仅修订导航。现行架构见[核心设计方案](Project-Dillen核心设计方案.md)，集成结果见[接入进度记录表](Project-Dillen游戏原生内容接入进度记录表.md)，性能复验见[性能重构备忘录](Project-Dillen性能重构备忘录.md)。
> 历史段落中的“当前”“下一步”和测试数量均按记录发生时理解，不应据此安排新工作。

> **归档状态：只读参考。** 下文由原工程备忘录整体迁入，保留当时的章节编号、判断过程、失败方案与测试数字，因而会出现已经失效的“当前”“权威”“下一步”等表述。它们只说明历史上下文，不再具有架构裁决权。

### Debug 档案使用规则

- 运行与正式桌面入口见[游戏会话说明](Dillen-Game/assembly/README.md)。不要依照旧日志恢复已取消的 `apps` 或场景宿主。
- Authoring 语法与当前可编写边界见[游戏专语接线规则](Project-Dillen游戏专语接线规则.md)。
- 存档、稳定身份、ABI、线程与 DSL 冻结面见核心设计方案 §4.2 和对应版本的源码及守卫。
- 本文件用于检索故障注入、性能回归、历史门禁、错误方案、地图与 GUI 调试过程；不得从历史测试数量推断当前基线。
- 新的 Debug 结论追加到本文件；只有经源码与测试确认的稳定结论才回写主备忘录。

### 历史内容索引

- §0—§3：原总体架构、模块状态和阶段完成度快照；其中“当前”均为历史时点。
- §4.2—§4.3：Kernel Freeze、Authoring 纵向切片、黄金守卫与故障注入记录。
- §4.4：地图、Presentation、字体、GUI 解释器及 GL 迁移的完整调试历史。
- §4.5—§4.8：Static Definition、Scope / Trigger / Effect、参考领域与 HOI3 移植讨论。
- §4.9：外部导入、Source Map、Query / Scope 和 Presentation Binding 的贯通记录。
- §4.10：Hash Register、字符串驻留、指纹取帧与诊断名称迁移记录。
- §4.11：2026-09-22 Source Map、符号边界与 Query 主体分离的复核收口。

---

## 0. 文档治理

### 0.1 权威范围

本文负责确定：

- Project Dillen 的产品定位、核心术语和不可破坏的依赖方向；
- Dillen Kernel、Gameplay Package、Ruleset、Content Package、Importer、Mapping Profile 与 Oracle 的职责边界；
- Authoritative World、Parser、Resolver、Runtime Compiler、Algorithm Runtime、Transaction、Persistence 等系统的实现边界；
- 当前阶段的建设顺序、能力范围和验收门禁。

以下资料只具有局部参考价值：

- `Project-Dillen工程开发概览.md`：历史工程概览；
- `developMemo.md`：Shower of Flowers Mod 内容开发记录；
- HOI3 逆向与原生接口备忘录：Oracle 研究资料；
- `Project-Alice-main`：外部架构和实现参考；
- IDE 日志、聊天记录、临时 Probe 输出：开发过程证据。

### 0.2 变更规则

1. 改变 Kernel 边界、权威状态所有权、依赖方向、Ruleset 语义或外部兼容架构时，必须在同一变更中更新本文。
2. “当前实现”只能描述已经进入仓库并通过相应测试的能力；设计目标必须明确标注为“目标”或“尚未实现”。
3. 新系统不得仅凭未来可能需要而进入 Kernel；必须先证明缺失的是跨 Gameplay Domain、跨 Ruleset 可复用的 Runtime Primitive 或 Capability。
4. 开发阶段必须通过前置能力门禁后才能进入下一阶段，不以 Demo 编号、内容数量或界面完成度代替可验证的架构闭环。
5. HOI3 Importer、Mapping Profile 和 Oracle 的进度不得反向改变 Dillen Kernel 的优先级。

---

## 1. 项目定位与设计原则

### 1.1 项目定位

Project Dillen 是一个**面向大战略游戏的机制可定义、加载时编译、确定性运行的通用 Gameplay Runtime 与独立游戏引擎工程**。

Dillen 的核心产品不是某一套固定大战略规则，而是：

1. 一个不知道具体 Gameplay Meaning 的通用 Kernel；
2. 一套能够由外部 Package 声明 Gameplay Concept、Mechanism 和 Algorithm 的 Gameplay Framework；
3. 一个通过 Ruleset 选择、组合、约束和冻结 Gameplay Package 的装配系统；
4. 一个保存唯一权威世界、执行确定性模拟并支持持久化的 Runtime；
5. 一组可选的平台、表现、工具和外部内容接入能力。

政治、外交、经济、科研、生产、军事和战争等概念不属于 Kernel 的内建业务类型。它们由可版本化的 Dillen Mechanism Package 表达，并由某个 Root Ruleset 选择进入一局游戏。

HOI3 / TFH 及其 Mod 对 Dillen 而言是**可选的外部 Content Corpus 与 Resource Format**，不是 Dillen 必须复刻的 Ruleset，也不是 Dillen Gameplay Model 的定义来源。Dillen 可以复用其文本、地图、图片、本地化、历史、单位和科技等资源，但这些资源进入 Dillen 后的最终 Gameplay Meaning 由目标 Dillen Ruleset 和 Mechanism Package 决定。

### 1.2 产品层与职责边界

#### 1.2.1 Dillen Kernel

Dillen Kernel 是与具体 Gameplay Semantic 无关的最小可信运行时核心，负责：

- Runtime Type、Stable ID、Schema 和版本契约；
- Entity、Component、Relation、Mechanism Instance 与 Authoritative World；
- Lifecycle、Algorithm Runtime、Deterministic Scheduler 与 RNG Stream；
- Query、Command、Transaction、Event、Capability；
- Runtime Freeze、引用完整性、Persistence、Migration；
- Diagnostics、Budget、Fault Isolation 和平台服务边界。

Kernel 只理解“对象和机制如何存在、运行、交互、提交和保存”，不理解“战争、国家、外交或科技等具体机制、实例在玩法上是什么”。

#### 1.2.2 Package 是承载单位，不是业务层

**Package 本身只是版本化承载和依赖边界**：它拥有一个 Manifest、一个内容摘要、一组 Source Layer，并声明自己依赖谁。它不是与 Contract、Content 平级的业务概念。谈论"这是 Contract 还是 Package"是范畴错误——正确的问法是"这个 Package 承担哪种角色"。

角色由 Package **暴露什么、依赖什么**决定，共四种：

| 角色 | 拥有 | 明确不拥有 |
| --- | --- | --- |
| **Contract Package** | 公共 ABI：Capability Contract、Query / Command Contract、GUI 可消费的数据与动作契约、跨包共享的 Component / Relation Schema | 任何业务实现。没有 Algorithm，没有 Definition，没有 Spawn |
| **Mechanism Package** | 业务实现：Mechanism Template / Schema、Algorithm、以及对公共 Query / Command / Capability Contract 的实现或消费 | 不定义供他人依赖的公共 ABI（那属于 Contract Package）；不拥有具体世界数据，也不拥有窗口布局和贴图 |
| **Content Package** | 具体世界：Entity / Mechanism Definition、Spawn、历史、初始状态、场景；对表现资源的**引用** | 不定义 Schema、Algorithm 或通用 GUI 行为 |
| **Presentation Package** | 表现实现：窗口与控件布局、数据绑定表达式、动作到公共 Command / Capability 的绑定、地图表现配置、贴图、字体、音频和本地化文本 | 不含 Gameplay Algorithm，不直接写 Authoritative World，不参与确定性 Gameplay 状态 |

关键约束：**两个 Mechanism Package 不得互相依赖。**需要交互时，双方各自依赖同一个 Contract Package——这是 Demo 交付的 `dillen.demo1.contracts_package` 已经验证的形态（见 §3.8）。

GUI 的职责按同一条线切开，避免三处重复拥有：

- **Contract Package** 声明 GUI 可依赖的稳定 **Query / Command / Capability 契约**；
- **Mechanism Package** 只实现或消费这些契约，不声明具体窗口、控件或贴图；
- **Presentation Package** 拥有全部**表现实现**（布局、绑定表达式、动作映射、贴图、字体、音频、本地化）；
- **Content Package** 只**引用**表现资源，不拥有通用 GUI 行为。

表现身份与权威模拟身份必须分离：影响模拟的地图拓扑、Entity / Component / Relation 初始数据进入普通 Package / Source Lock 与 Ruleset Fingerprint；窗口布局、贴图、字体、音频和纯表现地图几何进入独立 Presentation Lock / Presentation Fingerprint。更换纯表现资源不得使既有存档失效；若某个所谓“表现文件”改变了可提交 Command 的业务语义，它就不再是纯 Presentation，必须把对应语义上移到 Contract / Mechanism / Content 层接受普通 Ruleset 身份约束。

**角色不是身份的一部分（重要推论）**：`PackageRole` 只在 `PackageManifest` 上，**不进 `PackageLockEntry`，也不进 Ruleset Fingerprint**。因此：

- 角色约束是**加载期检查**，由严格 Authoring 模式（`requireExplicitPackageRoles`）执行，默认关闭；
- **存档里不含角色信息**，读档时无法回溯验证当初的包角色是否合规——存档校验的是 Package / Source Lock 与 Fingerprint，与角色无关；
- 因此不得把"存档能加载"理解为"角色边界当初被遵守过"。要让角色成为可追溯身份，必须把它纳入 Lock 与 Fingerprint，那是破坏性变更（升 Save 版本 + 迁移）。

**当前实现状态**：`PackageManifest` 已具有 `contract / mechanism / content / presentation` 显式角色，严格 Authoring 模式会拒绝未声明角色、角色越界内容，以及 Mechanism Package 对非 Contract Package 的依赖。已封存的 Demo 0.5 由一个 Contract Package、三个互不依赖的 Mechanism Package 与一个 Content Package 实际承担并通过 Package Lock、Source Lock 和非法包门禁。地图 / Presentation 纵向切片（原 Demo 0.8）已建立 Presentation Schema / Registry / Compiler、Frozen Presentation Catalog、独立 Presentation Fingerprint、窗口后端、Map Widget、稳定 Entity 映射和 Contract 驱动动作绑定；表现运行期不再解释可编辑控件字符串，也不得通过在 Mechanism 或 Host C++ 中硬编码业务动作来绕过公共契约。

Project Dillen 可以提供一套 **Reference Gameplay Library** 作为官方示例和默认发行内容，但该 Library 不是 Kernel，也不是所有 Ruleset 的强制基础。删除 Reference Gameplay Library 后，Kernel 仍必须能够装载其他完全不同的 Gameplay Package。

#### 1.2.3 Root Ruleset 与 Extension Ruleset

每次启动必须明确选择一个 **Root Ruleset**。Root Ruleset 声明本次 Simulation 的最低 Gameplay Contract、必需 Package、允许的扩展点、覆盖策略和入口场景。

Root Ruleset 不是 Kernel 内部不可替换的“唯一 Core Ruleset”。发行版可以提供受保护的官方 Root Ruleset；Mod 可以在该 Root Ruleset 允许的范围内加载 Extension Ruleset。需要彻底改变玩法时，作者可以提供新的 Root Ruleset，而不是被迫修改 Kernel 或绕过一个全局不可修改的规则集。

Ruleset 决定装配哪些 Package 以及它们的角色组合（见 §1.2.2）；**Package 自身不拥有运行时调度权**。Ruleset 也不是 Package——它是装配声明，选择 Package 并固定其版本范围。

#### 1.2.4 External Corpus Importer / Adapter

External Corpus Importer 是独立于 Kernel、Gameplay Package 和 Ruleset 的**来源规范化工具**。HOI3 Importer 是其中一个实现。

HOI3 Importer 只负责：

- 识别 HOI3、TFH 与 Mod 的目录、资料片、`replace_path` 和覆盖规则；
- 解码文件编码和资源格式；
- 解析 Clausewitz 文本、CSV、Lua 数据、地图、图片、本地化、GUI 和其他源格式；
- 保留重复字段、源顺序、动态键、日期块、引用文本和 Source Span；
- 将输入规范化为稳定、版本化、来源可追踪的 **Normalized HOI3 Source IR**；
- 对源格式错误、损坏资源和无法规范化的结构产生诊断。

HOI3 Importer **不得**：

- 引用某个 Dillen Ruleset 的 Entity、Mechanism、Capability 或 Algorithm ID；
- 决定 HOI3 字段应映射到哪种 Dillen Gameplay Concept；
- 生成目标 Ruleset 专属的 Entity Definition、Mechanism Definition 或 Spawn Definition；
- 定义或执行战争、外交、科技等 Gameplay Algorithm；
- 以 `hoi3_tfh.exe` 的隐藏执行方式作为 Dillen Runtime 契约。

Importer 的验收标准是来源规范化的确定性、完整性、可追踪性和尽可能无损，而不是 Gameplay 等价性。

#### 1.2.5 Mapping Profile

Mapping Profile 是 **Normalized External Source IR 与目标 Dillen Semantic Space 之间的独立声明式投影契约**。

HOI3 Mapping Profile 只负责：

- 声明某类 Normalized HOI3 IR 节点应投影到哪些目标 Entity、Component、Relation、Mechanism Definition、Spawn、资源或历史 Patch；
- 引用目标 Root Ruleset 已装配 Package 暴露的稳定 Gameplay Contract；
- 声明字段转换、枚举对应、单位换算、默认值、过滤、合并和缺失语义策略；
- 生成带来源映射的 **Dillen Projection Artifact**；
- 对未映射、歧义、目标 Contract 缺失或版本不兼容产生明确诊断。

Mapping Profile **不得**：

- 重新读取或私自解析 HOI3 原始文件；
- 把源格式容错和 VFS 覆盖规则复制进映射配置；
- 定义目标 Gameplay Mechanism 的 Schema 或业务 Algorithm；
- 在目标 Package 未公开 Contract 时访问其私有状态；
- 绕过 Resolver、Ruleset Integrity Validation 或 Runtime Compiler 直接创建运行时对象。

同一份 Normalized HOI3 Source IR 可以使用不同 Mapping Profile 投影到不同 Ruleset；同一 Mapping Profile 也必须明确声明兼容的目标 Contract 与版本范围。

#### 1.2.6 HOI3 Oracle

`hoi3oracle` 是冻结式、按需启用的研究和注入平台。它可以为 HOI3 源格式、内容作者实际依赖的可观察语义和模糊字段提供最小 Probe，但不是 Importer、Mapping Profile 或 Dillen Runtime 的运行依赖。

### 1.3 Dillen Kernel 的职责

Kernel 至少提供以下通用能力：

- **Stable Identity**：所有权威引用使用命名空间限定、版本化、可持久化的稳定 ID；
- **Runtime Schema**：进入 Authoritative World 的结构必须符合冻结 Schema 和引用约束；
- **Authoritative World**：所有影响 Simulation 的可变事实只有一个权威来源；
- **Entity / Component / Relation**：提供通用对象、属性和关系的创建、修改、索引和持久化；
- **Mechanism Instance**：保存机制实例身份、字段、角色、生命周期和算法状态；
- **Lifecycle**：统一管理 Created、Active、Paused、Completed、Failed、Destroy 等状态和转换；
- **Algorithm Runtime**：受控执行由 Runtime Compiler 冻结的统一 Gameplay Program；Scope、Trigger 与 Effect 只是 Algorithm Program 内的类型化选择、判定和事务生成语义，不建立平行执行系统；
- **Query / Command / Transaction**：只读查询、修改意图和跨 Store 原子提交；
- **Event / Scheduled Inbox**：区分已发生事实与未来权威行为；
- **Deterministic Scheduler / RNG**：固定 Tick、Phase、顺序和随机流；
- **Capability Contract**：注册、解析和绑定跨机制通用能力；
- **Persistence / Migration**：保存权威状态并执行版本迁移；
- **Diagnostics / Fault Isolation**：在启动期和运行期提供可定位、可分级的失败策略。

Kernel 不直接解释外部 Corpus，不直接消费 HOI3 IR，也不编码任何特定 Ruleset 的 Gameplay Meaning。

### 1.4 模板、算法、定义与实例分离

| 层级 | 负责内容 | 不负责内容 |
|---|---|---|
| Mechanism Template Source | 可编辑字段、角色、引用、约束、索引和持久化声明 | 不直接成为运行时布局，不保存战局状态 |
| Mechanism Schema | 经 Resolver 验证和版本冻结的类型契约 | 不包含 Gameplay Content，不执行行为 |
| Mechanism Algorithm | Create / Tick / Event / Command / Destroy 入口，以及入口内组合的 Scope、Trigger 与 Effect Program | 不直接写 World，不拥有权威状态，不绕过统一 Bytecode / Transaction 管线 |
| Mechanism Definition | 针对 Schema 的共享静态参数、绑定和配置 | 不代表当前战局进度，不自行创建实例 |
| Mechanism Spawn Definition | 场景初始实例化意图 | 不拥有运行时 Instance ID，不保存后续状态 |
| Mechanism Instance | 当前 Simulation 中的权威动态状态 | 不重新定义 Schema、Definition 或 Algorithm |

世界对象必须按身份和生命周期分类：

- **Entity**：具有稳定身份、被多个机制长期引用的对象；
- **Component**：附着于 Entity 的属性集合；
- **Relation**：没有独立算法和生命周期的结构化事实关系；
- **Mechanism Instance**：具有独立状态、算法、事件处理或生命周期的过程；
- **Definition**：共享只读内容。

### 1.5 设计原则

1. **Kernel 业务无知**：Kernel 不得内建 Country、War、Technology 等 Gameplay Type。
2. **机制外置**：新增普通机制原则上只增加 Package 内容，不修改 Kernel C++。
3. **Root Ruleset 可替换**：引擎不强制唯一 Gameplay Root；保护策略只在选定 Root Ruleset 的装配范围内生效。
4. **Importer 只规范化**：External Importer 不知道转换目标和目标 Ruleset。
5. **Mapping 只投影**：Mapping Profile 不解析原始格式，也不定义目标机制。
6. **Parser 与 Runtime 分离**：Parser 不执行算法，不创建权威实例。
7. **定义动态、运行静态**：加载期动态声明必须在 Tick 前编译为稳定 Slot、Layout 和 Plan。
8. **权威世界唯一**：缓存、索引、Snapshot 和表现状态必须可重建。
9. **稳定身份**：禁止以进程地址和临时容器位置作为存档引用。
10. **确定性优先**：Tick、事务、事件、遍历和 RNG 顺序必须显式定义。
11. **事务修改**：所有权威变化通过 Command / Transaction 原子提交。
12. **能力而非名称耦合**：跨机制依赖稳定、版本化 Capability Contract。
13. **可诊断失败**：未知字段、悬空引用、缺失映射和版本冲突不得静默忽略。
14. **数值语义明确**：权威数值必须声明精度、舍入、溢出和序列化规则。
15. **原生扩展可选**：Native Extension 只提供通用能力或性能后端，不把业务重新写回 Kernel。
16. **外部 Corpus 非规则来源**：HOI3 等 Corpus 可以提供数据和资源，但不能定义 Dillen 的最终 Gameplay Meaning。
17. **兼容声明分级**：Importer 只能声明 Source Compatibility；只有具体 Mapping Profile 才能声明对某个目标 Ruleset 的 Mapping Compatibility；Gameplay 等价性必须另行定义和验证，不能由“成功导入”自动推出。
18. **Gameplay 语言只有一条执行管线**：不得建立独立的 `ScopeManager`、`TriggerManager`、`EffectManager` 或第二套解释器；所有 Scope 选择、Trigger 判定和 Effect 变更都必须沿 `Algorithm → Runtime Compiler → Frozen Bytecode → World Transaction` 管线编译和执行。

### 1.6 Kernel 扩展判据

允许扩展 Kernel 的理由：

- 当前缺少跨 Mechanism、跨 Ruleset 可复用的 Runtime Primitive；
- 当前 Capability 无法表达一类通用、可版本化的交互；
- 当前运行时无法满足确定性、持久化、安全性或性能底线；
- 新平台后端需要统一抽象。

不允许扩展 Kernel 的理由：

- 某个 HOI3 字段难以映射；
- 某个 Mod 想绕过公开 Contract；
- 某个机制用专用 `RuntimeXXXState` 编写更快；
- 某个原版引擎存在隐藏执行路径；
- 未来也许会用到某个专用 Setter。

### 1.7 核心验收标准

Project Dillen 主体框架达到第一阶段验收必须满足：

1. 不修改或重新编译 Kernel，即可通过外部 Package 注册 Kernel 事先不知道的机制；
2. Template Source 能经过 Parser、Resolver、Registry 和 Runtime Compiler 形成 Frozen Runtime Catalog；
3. WorldBuilder 和运行期 Command 能创建稳定 Entity 与 Mechanism Instance；
4. Algorithm 能响应 Lifecycle、Tick、Event 和 Command，只通过 Query/Command/Transaction 与世界交互；
5. GUI 或测试客户端只通过 Query 与 Command 工作；
6. Entity、Component、Relation、Mechanism、RNG、Inbox、Sequence 和时间能够完整 Save/Load；
7. Schema、Definition、Algorithm 和 Ruleset 版本能够迁移或明确拒绝；
8. 同一 Package Lock、Ruleset Fingerprint、初始状态、输入和 RNG Seed 能确定性回放；
9. 删除全部 HOI3 Importer、Mapping Profile、HOI3 Compatibility Target 和 Oracle 后，Dillen 主体仍能独立构建、测试和运行；
10. 更换 Root Ruleset 后，可以装配不同 Gameplay Package，而无需修改 Kernel。

在启动 HOI3 正式移植前，还必须完成第二阶段通用能力验收：

11. 不修改 Kernel C++，能够以外部 Package 分别声明并运行科研、生产、外交、政治、情报和战区机制模板；
12. Dillen 原生内容语言在现有 Algorithm 前端中具有统一、类型化、可编译的 Scope / Trigger / Effect 语义；它们不得形成与 Algorithm Runtime 并列的 Manager 或 VM；
13. 外部静态定义文件能够经过 Parser、Resolver、Definition Registry 和 Runtime Compiler 进入冻结目录，并支持稳定引用、覆盖诊断和版本身份；
14. 上述六类参考机制只能通过通用 Entity / Component / Relation / Mechanism、Query / Command / Transaction、Event / Capability 和 Scope 语义实现，不得向 Kernel 增加领域专用类型或操作；
15. Scope 编译为类型化上下文切换与稳定查询计划；Trigger 编译为只读取同代际 Query Snapshot 的纯 Predicate Bytecode；Effect 编译为只生成受验证 Transaction / Event / Capability Invocation 的事务 Bytecode；
16. 静态定义、语义程序与运行时实例均进入 Package Lock、Source Lock、Ruleset Fingerprint、Persistence 和 Migration 的既有身份边界。

HOI3 导入不用于替代这些通用能力的建设。只有第 11—16 条由纯 Dillen 参考 Package 验证后，才开始 HOI3 正式移植；移植结果只能暴露通用能力缺口，不能直接成为 Kernel 专用接口的理由。

---

## 2. Project Dillen 系统架构

### 2.1 工程架构图

```text
                     Launch Descriptor
       Root Ruleset + Extension Rulesets + Content Packages
              + Optional External Source Bindings
                              │
                              ▼
               Manifest / Dependency Resolver
              Package Lock + External Binding Plan
                              │
             ┌────────────────┴────────────────┐
             │                                 │
             ▼                                 ▼
  Dillen Native Package Sources       External Content Corpus
  Template / Static Definition /         e.g. HOI3 / TFH / Mods
  Algorithm Program（含 Scope / Trigger /
  Effect）/ Data / Presentation
             │                                 │
             ▼                                 ▼
  Dillen VFS + FileCatalog            Independent Corpus Importer
  + Parser Workspace                  source decode + normalization
             │                                 │
             │                                 ▼
             │                      Normalized External Source IR
             │                                 │
             │                      Mapping Profile ─────────────┐
             │                    target Contract references     │
             │                                 │                 │
             │                                 ▼                 │
             │                      Dillen Projection Artifact   │
             │                    no Runtime object creation     │
             └───────────────────────┬───────────────────────────┘
                                     ▼
                         Unified Source Workspace
                                     │
                                     ▼
                       Finalize Deterministic Source Lock
                                     │
                                     ▼
                 Resolver: Declare → Resolve → Validate
                                     │
                                     ▼
              Schema / Static Definition / Algorithm Source /
              Spawn / Capability / Resource Registries
                                     │
                                     ▼
                   Ruleset Composition + Integrity Gate
                                     │
                                     ▼
                            Runtime Compiler
              Algorithm-owned Context / Predicate / Transaction Plan
              → Slot / Stable ID Bytecode / Index / Schedule Plan
                                     │
                                     ▼
                         Frozen Runtime Catalog
              + Package Lock + Source Lock + Ruleset Fingerprint
                                     │
                                     ▼
                                WorldBuilder
                                     │
                                     ▼
┌──────────────────────────────────────────────────────────────┐
│                         Dillen Kernel                        │
│                                                              │
│                    Authoritative World                       │
│                                                              │
│ Entity / Component / Relation / Mechanism Stores             │
│ World Clock / RNG Streams / Scheduled Algorithm Inbox        │
│ Lifecycle / Algorithm Bytecode Runtime / Deterministic Scheduler │
│ Query / Command / Transaction / Event / Capability           │
│ Persistence / Migration / Diagnostics / Fault Isolation      │
└──────────────────────────────┬───────────────────────────────┘
                               │
                  Query / Command / Fact Stream
                               │
              ┌────────────────┼─────────────────┐
              ▼                ▼                 ▼
          GUI Client     Simulation AI      Tools / Debugger
                               │
                               ▼
                    Runtime Platform Services
       File System / Jobs / Renderer / Audio / Input / Window
```

架构图中的关键顺序是：

1. Importer 先独立产出 Normalized Source IR；
2. Mapping Profile 再把规范化 IR 投影到目标 Dillen Contract；
3. Native Source 与 Projection Artifact 在 Resolver 前汇合；
4. Source Lock 在 Importer、Mapping 与 Native Source Workspace 确定后才能最终生成；
5. Ruleset 完整性验证先于 Runtime Compiler；
6. Algorithm Source 中的 Scope / Trigger / Effect 在加载期由同一个 Runtime Compiler 完成类型检查、引用解析和 Slot 化；Tick 期只执行 Frozen Bytecode，不解释可编辑字符串，也不调用独立 Manager；
7. WorldBuilder 只消费 Frozen Runtime Catalog，不消费 HOI3 IR；
8. Kernel 对输入来源无感知。

### 2.2 关键中间产物

| 产物 | 所有者 | 内容 | 禁止事项 |
|---|---|---|---|
| Package Lock | Package Resolver | 确定的 Package 版本、依赖和顺序 | 不保存战局状态 |
| Native Package Source Lock | Source Pipeline | **每条 Source Artifact 一行**：Package Id、Package 版本、Source Layer 名、虚拟路径、内容指纹、字节长度（`kernel::SourceLockEntry`） | 不承担 Importer / Mapping 身份；不包含运行期对象地址 |
| External Projection Artifact Identity | Adapter | Corpus 快照摘要、Importer 版本与实现摘要、Normalized IR 摘要、Mapping Profile 版本与摘要，及其联合摘要（`adapter::ProjectionArtifactIdentity`） | 不进入 Native Source Lock；不直接创建 Runtime Instance |
| Ruleset Fingerprint | Runtime Compiler | 最终装配身份。**当前实现**只覆盖 Ruleset Definition + Package Lock + Native Source Lock（`ComputeRulesetFingerprint`）；**Projection Artifact Identity 尚未接入**，是 §3.18 已登记的缺口 | 不保存战局状态 |
| Parse Artifact | Parser | 语法结构、动态键、顺序和 Source Span | 不执行 Gameplay 行为 |
| Algorithm Semantic IR | Semantic Resolver | Algorithm 入口内的类型化 Scope Context、纯 Trigger Predicate、事务化 Effect 及稳定引用 | 不持有运行时实例；不直接修改 World；不形成独立执行器 |
| Normalized External Source IR | Importer | 与目标 Ruleset 无关的规范化外部内容 | 不引用 Dillen Gameplay Target |
| Dillen Projection Artifact | Mapping Profile | 对目标 Contract 的声明式投影结果 | 不直接创建 Runtime Instance |
| Resolved Registry Set | Resolver / Registry | 已解析和验证的 Schema、静态 Definition、Algorithm Source / Semantic IR、Capability 与资源 | 不允许 Tick 期修改结构 |
| Frozen Runtime Catalog | Runtime Compiler | Algorithm Program、Slot、Layout、Binding、Context / Predicate / Transaction Bytecode、Index 与 Schedule Plan | 不保存当前战局状态；不保留 Tick 热路径需要解释的作者字符串 |
| Authoritative World | Kernel Runtime | 当前 Simulation 的唯一权威状态 | 不保存可重建表现缓存 |

### 2.3 严格依赖方向

```text
Runtime Host ──depends on──> Kernel / World / Runtime
Kernel / World / Runtime ──depends on──> Platform Abstractions

Gameplay Packages / Rulesets ──compile against──> Kernel Contracts
Native Content ──targets──> Gameplay Package Public Contracts

Mapping Profile ──depends on──> Normalized Source IR Schema
Mapping Profile ──targets──> Gameplay Package Public Contracts
External Corpus Importer ──depends on──> Generic Source / Diagnostic Foundation

HOI3 Oracle ──provides optional evidence only──> Importer Fixtures / Mapping Tests
```

约束：

- Kernel 不依赖 Gameplay Package、HOI3 Importer、Mapping Profile 或 Oracle；
- Gameplay Package 不依赖 HOI3 Importer；
- Importer 不依赖目标 Ruleset 和 Gameplay Contract；
- Mapping Profile 同时依赖 Normalized IR Schema 和目标公开 Contract，但不拥有两者；
- Runtime Host 可以组合具体 Package，但 Package 不得反向取得 Kernel 私有实现；
- Oracle 不得成为任何发布版运行依赖。

### 2.4 Ruleset 与外部来源装配

Launch Descriptor 负责选择：

- 一个 Root Ruleset；
- 零个或多个合法 Extension Ruleset；
- Content Package 集合；
- 可选 External Source Binding。

External Source Binding 只声明 Corpus、Importer 和 Mapping Profile 的版本化组合。其输出必须进入 Source Lock，并最终作为 Generated Projection Source 参与普通 Resolver、Integrity Gate 和 Runtime Compiler，不得形成旁路 WorldBuilder。

Ruleset Fingerprint 至少包含：

- Root / Extension Ruleset 身份和版本；
- Package Lock；
- Source Lock；
- Schema、Definition、Algorithm 和 Capability 版本；
- Runtime 编译策略和确定性配置。

### 2.5 Runtime 执行架构

运行时服务分为：

- **World State**：Entity、Component、Relation、Mechanism、Clock、RNG、Scheduled Inbox；
- **Execution Services**：Scheduler、Algorithm Runtime、Command Queue、Transaction Executor；
- **Read Services**：Query Snapshot、Index 和只读派生数据；
- **Output Services**：Committed Fact Stream 和 Presentation Notification；
- **Durability Services**：Persistence、Migration、Replay 和 Checksum；
- **Platform Services**：文件、线程、渲染、音频、输入和窗口。

World 只保存权威状态；Scheduler、Query Snapshot、可 Drain 事实流和表现状态不成为第二套权威世界。

---

## 3. 系统构成、当前状态与实现边界

### 3.1 Package、VFS、FileCatalog 与 Parser

**目标职责**：装配 Dillen Package，确定虚拟路径来源，读取 SourceBuffer，根据 File Dispatch Template 选择 Parser，并形成不可变 Parse Workspace。

**边界**：FileCatalog 不执行 Declare / Resolve / Validate，不创建 Runtime Instance，不解释外部 Corpus 的目标 Gameplay Meaning。

**当前实现**：`src/parser` 已具有 VFS、FileCatalog、SourceBuffer、Lexer、Parser Cursor、File Dispatch Template、Parser Registry 和基础 Parse Workspace。FileCatalog 与旧 Analyzer 的文件遍历职责已经合并；Resolver 独立承担语义 Pass。独立的 `dillen::authoring` 组件已为 Package Manifest、Capability Contract、Component Schema、Entity Definition、Relation Schema、Relation Definition、Mechanism Template、Algorithm Descriptor、Mechanism Definition、Spawn、Root Ruleset 和 Extension Ruleset 注册严格文件模板与 Parser。`AuthoringSession` 可组合多个带名称、优先级、虚拟前缀和 Replace Path 的 Package Source Layer，并将胜出的实际 Source Artifact 送入统一 Declare / Resolve / Validate 管线。

**下一缺口**：补齐结构化 List / Object / Reference 初值、Generated Source 的 Source Map、可扩展语法版本迁移和面向作者的诊断展示；这些扩展不得破坏基础 Parser 与 Kernel 的依赖方向。

### 3.2 Resolver

Resolver 固定执行：

```text
Declare stable symbols
→ Resolve cross references
→ Validate types, constraints and global consistency
→ Freeze registries
```

Resolver 不遍历文件系统、不重新读取文件、不执行算法、不创建实例。Importer 和 Mapping Profile 的结果必须作为普通 Source Artifact 进入 Resolver。

### 3.3 Manifest、Ruleset、Package Lock 与 Source Lock

**当前实现**：已建立 `PackageManifestRegistry`、`RulesetRegistry`、`PackageLockBuilder`、`SourceLock`、`RulesetFingerprint`、`RulesetIntegrityValidator` 与版本化 `RuntimeCapabilityContractRegistry/Resolver`。Package Lock 已能执行确定性版本选择、依赖闭包、拓扑排序、冲突和循环拒绝。每个 Authoring Source Layer 现在必须且只能由一个 Package Manifest 所有；Pipeline 按稳定虚拟路径对该层除 Manifest 自身以外的真实 Source 字节计算 `dillen.package.content.v1` SHA-256，并验证 `content_digest`。Source Lock 的每项同时记录 Package ID / Version、Source Layer、虚拟路径、内容 Fingerprint 和字节长度，从而把真实文件严格绑定到明确 Package 版本，而不是由任意 Package 摘要伪造。Root Source Layer 同样必须拥有被 Root 明确要求的 Package。`RootRulesetDefinition`、`ExtensionRulesetDefinition` 与 `RulesetComposer` 已取代全局不可替换 Core Ruleset 假设：启动方显式传入一个 Root，Extension 按 `priority → stable id → version` 确定性排序，仅能在 Root 允许的契约类别中执行加法组合；Root 已拥有契约、显式保留契约、Extension 重复契约、目标 Root/版本不匹配均会在组合阶段拒绝。组合结果、Package Lock 与 Source Lock 一并进入 Frozen Runtime Catalog、Ruleset Fingerprint 和持久化身份校验。

**需要修正和补齐**：

- Projection Artifact 已建立完整身份链与稳定摘要；待 External Corpus Adapter ABI 恢复后，将其生成的 Projection Lock Source 正式并入 Package / Source Lock 与 Ruleset Fingerprint；
- 在纯加法 Extension 验证稳定后，再以显式操作和逐契约授权扩展 Override Policy；未获 Root 授权的替换继续默认拒绝；
- 补齐资源要求和 Generated Source 的完整性验证。

### 3.4 Schema、Definition、Spawn 与 Algorithm Registry

**当前实现**：

- 版本化 `MechanismSchemaRegistry`、`ComponentSchemaRegistry` 和 `RelationSchemaRegistry`；
- `EntityDefinitionRegistry`、`RelationDefinitionRegistry`、`MechanismDefinitionRegistry`、`MechanismSpawnDefinitionRegistry`；
- 版本化 `AlgorithmRegistry` 和 `RuntimeCapabilityContractRegistry`；
- 递归统一值类型、字段/角色约束、默认值、引用类型和稳定排序。
- `AuthoringSession` 已按 `Package/Capability/Schema/Algorithm → Entity/Relation/Mechanism Definition → Spawn → Ruleset Composition → Integrity → Runtime Compile` 顺序执行 Declare / Resolve / Validate，并冻结全部相关 Registry；外部 Fixture 已能直接生成包含 Package Lock、Source Lock、Root/Extension 身份、Component/Relation/Mechanism Layout、Algorithm、Entity/Relation/Mechanism Definition 和 Spawn 的 Frozen Runtime Catalog。

**当前缺口**：现有 Definition 体系已经足以描述机制实例、实体、组件和关系，但还没有形成面向完整游戏内容的通用静态定义系统。后续必须补齐结构化对象与嵌套集合、枚举与符号、跨文件稳定引用、显式继承/组合语义、Definition 分类命名空间和统一 `StaticDefinitionRegistry`；科研项目、生产项目、外交动作、政治制度、情报任务与战区规则只能作为外部静态 Definition 和 Mechanism Package 内容存在，不能通过新增 Kernel 专用类型实现。

**边界**：Registry 保存加载期定义，不保存当前战局状态；Gameplay Algorithm 不得隐藏在字段校验器中。

### 3.5 Runtime Compiler 与 Frozen Runtime Catalog

**当前实现**：Runtime Compiler 已将 Mechanism / Component 字段和角色编译为 32 位 Slot，将 Mechanism / Component / Relation Schema 编译为 Type Layout，将 Entity / Relation / Mechanism / Spawn Definition 编译为紧凑向量，并冻结 Algorithm、Definition 专属 Declarative Bytecode 与 Capability Binding、Package Lock、Source Lock、Root / Extension Composition 身份和 Ruleset Fingerprint。编译入口先从组合后的 Root 要求出发，递归闭包 Definition → Schema / Algorithm、Spawn → Definition、Relation Definition → Relation / Entity、Entity → Component，以及 Declarative Program 引用的 Entity / Spawn；只有闭包内容进入 Frozen Catalog。已加载但未选择的 Registry 内容不会进入运行时布局、字节码、初始 Spawn 或 Tick 热路径。Tick 热路径不再解析 Algorithm 字段名，也不依赖顶层字段字符串 Map。

**下一缺口**：

- Index Plan 与 Schedule Plan；
- Source / Projection 诊断反射映射；
- 结构化 Object Schema 编译；
- 编译产物格式版本和可重现构建测试。

### 3.6 Entity、Component、Relation 与 Mechanism Store

**当前实现**：

- 通用 `EntityRegistry`；
- Slot 化 `ComponentStore`；
- 由 Relation Schema / Definition 约束并维护 Outgoing / Incoming 的二元 `RelationIndex`；
- `MechanismInstanceStore` 和 Definition / Type 索引；
- 稳定 Entity / Relation / Mechanism Instance ID；
- 从 Frozen Definition / Spawn 确定性创建对象。

**下一缺口**：Entity 删除、Component 动态附着/移除、角色重绑定、更多可配置引用删除策略和通用索引重建。Mechanism Destroy 已采用保守策略：存在外部 Mechanism Instance Role 引用时拒绝删除，并原子取消定向待处理事件。

### 3.7 WorldBuilder 与 Authoritative World

WorldBuilder 只消费 Frozen Runtime Catalog 和场景入口，构造临时候选 World，验证后原子发布。它不解析 HOI3 IR，不执行每日 Tick，也不保存业务专用 Graph。

**当前实现**：独立 `world::AuthoritativeWorld` 已拥有 Entity、Component、Relation、Mechanism、Algorithm Inbox、RNG Stream、Tick 和 Revision；`InitialWorldBuilder` 只依据明确 Entity Definition 与 Spawn Definition 创建初始对象。

任何 `CountryState`、`ProvinceState`、`RuntimeWarState` 等专用对象都只能属于外部适配原型或 Mapping 中间产物，不能进入通用 World。

### 3.8 Algorithm Runtime 与 Capability

**当前实现**：Algorithm Descriptor 已包含稳定 ID、版本、Backend、Create / Tick / Event / Command / Destroy 入口点、确定性声明、Execution Policy 和 Capability Requirement。Algorithm Runtime 已接通全部五个阶段；Executor 只读同代际 Snapshot、Scheduled Event 和 RNG Snapshot，只能输出 World Transaction。Declarative / Bytecode 后端支持字段设值与增量、生命周期转换、Entity / Component / Relation / Mechanism Query 数量条件、字段条件、事件类型条件、RNG 模条件，以及创建 Entity、设置 Component、增加 Relation、Spawn Mechanism、调度事件、创建和推进 RNG Stream 等通用事务指令。Runtime Compiler 在加载期解析引用并冻结为 Slot / Stable ID 字节码，内建无循环 VM 按稳定顺序执行并仅生成事务。Native 后端继续使用显式 Executor Registry。

**重要现状界定与架构裁定**：上述能力已经证明 `Algorithm → Runtime Compiler → Bytecode → World Transaction` 主干可执行，但当前作者语言仍只是“局部条件 + 局部事务指令”的 DSL，不足以表达完整 Gameplay Semantic。下一阶段不是在旁边新增 `ScopeManager`、`TriggerManager`、`EffectManager`，也不是再造三套 Registry、调度器或 VM，而是把现有 Algorithm Source 提升为统一 Dillen Gameplay Program：Scope 成为入口程序中的类型化上下文/目标选择计划，Trigger 成为同一 Bytecode 中的纯 Predicate Block，Effect 成为沿既有事务下降路径生成 `WorldTransaction` 的 Effect Block。当前局部 DSL 必须作为新语言的兼容子集迁移，不能被废弃后重写一套平行实现。

统一前端固定为 `Algorithm Source → Source AST → Algorithm Semantic IR → Resolve / Validate → Runtime Compiler → Frozen Algorithm Bytecode`；统一运行路径固定为 `Algorithm Lifecycle Entry → Scope Context/Iterator → Trigger Predicate → Effect Transaction Emission → World Transaction Validation/Commit`。Declarative Backend 与 Controlled Script Backend 可以采用不同的控制流表达，但必须共享同一类型系统、Scope 查询语义、Predicate 求值语义、Effect Opcode、预算计费、稳定遍历和事务下降实现。

Execution Policy 提供正数确定性指令预算、受控 Script 单次切片预算、Script 权威状态内存配额、非权威墙钟警告阈值和 `isolate_instance / pause_instance / fail_instance` 三种失败策略。Declarative VM 与 Controlled Script VM 在每条字节码前消费确定性预算；Native Executor 通过 Context 中的 Tracker 协作消费预算。只有指令预算超限、Script 内存配额超限、契约错误、执行拒绝、异常或事务拒绝等确定性/语义故障才会丢弃输出、记录权威 Fault 并执行 Failure Policy。墙钟耗时只保存在当次 Invocation 诊断报告中，不中止算法、不影响事务提交、不进入 Authoritative World、Save、Replay Checksum 或生命周期。Fault State 包含隔离标记、次数、错误码、阶段和 Tick，可由显式事务清除。

Destroy 阶段在实例进入 Completed / Failed 后执行；成功输出与实例删除同事务提交，同时清理定向 Algorithm Inbox。存在其他 Mechanism Instance Role 引用时保守拒绝删除。Native C++ 回调不会被不安全地强制终止；进程级卡死保护属于非权威 Host Watchdog，且不得把墙钟结果回写为权威 Gameplay 结果。

**DSL v1 读操作数与聚合（2026-08-31 起，Demo 0.5 前置）**：在此之前 DSL 写值的操作码**全部是 `*Constant`**，运行期操作数只有编译期常量和事件载荷两种来源——没有任何指令能读一个值当操作数。用经济—科研—生产的最小领域模型反推时，三个机制**一条都写不出来**：生产要 `output = ore × efficiency`、科研要 `progress >= cost`、经济要 `Σ 各省税收`，全部不可表达。

补齐的是**一个**通用概念而不是若干专用指令：**读表达式 = 路径 + 归约**。角色槽持有引用列表，关系跳转再次展开成列表，所以"跨对象读"和"聚合"是同一件事的单值端与多值端，`reduce` 只是回答"一组值是什么意思"。

- **路径根**：`constant` / `event_payload` / `self_field` / `role_target`；
- **归约**：`require_one`（结果不唯一即 Fault，不静默取首个）/ `sum` / `count` / `min` / `max`；
- **运算**：`add sub mul div min max`，比较 `eq ne lt lte gt gte`，两侧都可以是读路径。

**数据模型强制的一条顺序**：Mechanism Instance 拥有字段和角色槽，**不拥有 Component**（Component 属于 Entity）。所以读 Component 必须先经角色槽拿到 Entity 锚点，关系跳转也必须从这样的 Entity 出发。这不是设计选择。

**Decimal 全程走定点，不走浮点**（`kernel/fixed_point.hpp`）。存储标度 10⁻²（作者可见的冻结契约），表达式内部标度 10⁻⁴（不进存档、不进 Query、可随时调整）。取 10⁻⁴ 而非更细，是因为乘法中间量带标度平方：10⁻⁶ 需要 128 位中间值（GCC/Clang 的 `__int128` 与 MSVC 的 `_mul128` 两条路径），10⁻⁴ 全程 int64。收益是**整数加法满足结合律**——聚合因此顺序无关，而浮点求和必须锁死顺序。溢出、除零、非有限值一律显式拒绝，不回绕。

**聚合按 N 计费**：一条聚合指令在程序里是一条，但消耗 N 个指令预算单位（N = 结果集大小），否则 `instruction_budget` 会被一条指令绕过。遍历顺序是二级索引顺序，已由 `kernel/sorted_id_index.hpp` 钉为升序 id。

**两条当前限制，都可后续放宽**：

1. **条件求值失败判为假，不是 Fault**。角色暂时未绑定时读不到值，该指令不触发；若判为 Fault，一个暂时为空的角色会直接隔离实例。
2. ~~**经角色读 Mechanism 字段，只能读与自身同 layout 的目标**~~ —— **已解决（2026-09-01）**。角色槽的 `reference_type` 现按 `reference_kind` 决定的哈希域接受**符号名**（此前只接受裸哈希数，实际无人可用），编译期据它解析目标 layout。**未声明 `reference_type` 现在是编译拒绝**——此前静默按**调用方自身** layout 解析 `target_field`，两个类型只要有同名字段就会读到错误槽位且毫无提示。判别力已用注入验证：覆盖夹具的 `peer` 角色指向一个 `counter` 落在不同槽位的类型，回退到旧解析后**字节数不变、校验和变**，正是“静默读错槽位”的指纹。

3. ~~**`mechanism_instance` 角色槽仍没有任何写入路径**~~——**已闭合（2026-09-01，见 C2）**。当时记录的三条封死路里，真正封死的只有一条：`.dspawn` 没有 `roles` 键。`MechanismSpawnDefinition::initialRoles` 结构、注册期 `RoleBindingsValid`、编译器下降、实例创建时的 `instance.roles = spawn->initialRoles` **全都已经在了**，只差解析器读那一个键。`.ddefinition` 只支持 Entity 是正确的（Definition 写就时实例不存在），`SetRole` 操作则是**有意不加**，理由见 C2。

上述三条都**不阻塞 Demo 0.5**：经济—科研—生产模型所需的跨对象读全部走 Component 路径。

**同期补上的三处"入口缺失"**：本轮为 DSL 反推构造覆盖 Fixture 时，连续撞到三个**下层能力齐备、DSL 入口缺失**的洞，形状完全相同：

| 缺失项 | 下层状态 | 后果 |
| --- | --- | --- |
| `remove_relation` | 指令种类、操作码、编译器下降、VM、存档冻结断言**全有** | 外部 Package 无法解除关系 |
| `.ddefinition` 的 `roles` | `MechanismDefinition::roles`、编译器 `initialRoles`、注册期 `RoleBindingsValid` **全有** | 外部 Package 声明的角色槽**必然为空**，引用侧数据模型整体不可达 |
| `.drelationdef` 的 `eol=lf` | Parser 注册了 11 个授权扩展名，`.gitattributes` 只钉了 10 个 | Windows 克隆得到 CRLF，同一 commit 两平台算出不同 `content_digest` |
| `set_component_field` 的计算形式（2026-09-01 补，见 C1） | `ComponentSetFieldCommand`、World 执行侧、读路径求值**全有**，只有 DSL 与操作码没接 | 机制能读实体 Component 但只能往回写字面量；国库可以被读成收入，**永远不会被花掉** |

四处均已补齐。**这一类洞的共同形状值得单独记住**：下层能力是完整的，缺的只是作者能写出来的那句话。
它们不会让任何测试变红，因为没有内容用得上它们——只有真去写一份完整领域模型时才会撞上。这类洞**只能靠构造覆盖撞出来**，行为测试发现不了——这正是 §4.3 要求冻结 Parse / Resolve / Compile / Diagnostic **四面**而不只是 Compile 一面的直接理由。

**`cancel_event` 仍缺，且是有意保留**：它携带运行期分配的事件序列号，源码里写死字面量只会命中"碰巧拿到那个号"的事件。加一个只能用错的语法比留着可见的缺口更糟；它等运行期读操作数进入 `schedule_event` 的返回侧后再补。

**事件取消（2026-09-01）——`cancel_events`，且不会有按序列号的形式**：`cancel_events = { type = X }` 取消本实例该类型的全部待发事件，运行期展开成 N 条既有的 `CancelEvent` 命令，**不新增 World 命令、不新增 variant 备选项、Save 仍是 v5**，按 N 计费。

**按序列号取消永远不会有 DSL 语法**，这是数据流决定的而非取舍：序列号在 `AlgorithmInbox::Schedule()` 内、即**提交期**分配，而 VM 早在此之前就已发出调度命令，无从得知。要把它写回字段就得给 `ScheduledEventScheduleCommand` 增加目标槽位——存档格式变更，且把一个**运行期内部标识**变成作者可见概念。Inbox 可读之后，"取消我挂着的某类事件"这个真实需求已被覆盖；需要更精确时可按 payload 或 dueTick 匹配，而不必让作者接触序列号。

**只能取消本实例自己的事件。**能取消别的机制的排期，就绕过了 Capability 层存在的全部契约。

**受控 Script 当前实现**：`script` Backend 已启用 Dillen 自有的确定性 Controlled Script Bytecode VM，不嵌入宿主 Lua、操作系统线程状态或不可审计的第三方 VM 堆。外部 `.dalgorithm` 可声明类型稳定的持久状态、`set/add_state`、`set/add_field`、生命周期转换、绝对跳转、条件跳转、`yield` 和 `halt`。Runtime Compiler 在加载期把状态名和字段名冻结为 Slot；VM 在指令边界按 `script_slice_instruction_budget` 抢占，将 Program Counter 与状态值作为 Mechanism Instance 权威状态，通过同一 World Transaction 原子提交。Create / Tick / Destroy 在对应阶段继续执行；被抢占的 Event / Command 帧在后续 Tick 优先恢复，当前最小语言不读取未持久化的宿主事件对象。

Script 状态使用确定性的结构化字节占用模型执行 `script_memory_limit_bytes` 配额；超额会丢弃整次输出并产生 `ScriptMemoryQuotaExceeded` 权威 Fault。状态值、每阶段 Continuation、Fault 与所有相关 Sequence 已进入 Save Format v4、候选世界验证和 Replay；v3 Codec 读取继续保留，以便显式 Runtime Migration。`controlled_script_probe` 已覆盖外部语法解析、加载时编译、自动抢占、跨 Tick 恢复、Save / Load 后续执行一致性与内存配额拒绝。

**Capability 调用 ABI —— 当前是"Capability 级 fire-and-forget 闭环"，不是完整通用 RPC 式 ABI**。当前能力：单向、单 Operation（`RuntimeCapabilityContract::operations` 已定义并在注册期校验，但尚未进入调用指令、命令或投递路由）、无返回值、无关联 ID。多 Operation / 返回值 / 关联 ID 是后续设计（见本节末"下一缺口"）。以下描述的是这个 fire-and-forget 闭环。

Mechanism Definition 用 `provides_capabilities` 声明其实例响应的契约（裸名 = 接受 Ruleset 锁定的任意版本，或 `requirement = { name minimum_version maximum_version }` 声明范围）；Declarative Algorithm 用 `invoke_capability = { capability delay priority payload [target_role] [version] }` 发起一次调用，消费者只写契约名，不引用任何提供者的 Entity / Mechanism / Instance ID。

- **版本协商（9b）**：`invoke_capability` 与 `provides_capabilities` 的版本区间在加载期解析为**一个具体版本**。`ResolveCapabilityVersion` 只在 **Package Lock 声明为某锁定包所提供**的契约版本里区间内取最高（不再扫描整个 Contract Registry）——所以 Kernel 编译自封闭：只能绑定锁定包集真正拥有的版本。请求/声明区间与锁定包提供的版本都不相交 → 编译诊断 `AlgorithmProgramOperandInvalid`。字节码携带解析出的 `capabilityVersion`。（提供契约的包 manifest 用 `provides = { capability = { name version } }` 声明；一个 manifest 每个契约只能声明一个版本。）
- **定向单提供者（9a）**：`target_role` 命名调用方机制自身的一个角色 Slot；Runtime Compiler 把它解析为 `MechanismRoleSlotId`，Declarative VM 运行期从该 Slot 读出目标实例 ID 写入 `InvokeCapabilityCommand.targetInstance`（Slot 未绑定 mechanism 实例 → Fault）。省略 `target_role` = 广播。
- **投递**：VM 只发一条 `InvokeCapabilityCommand`；World Transaction Executor 按稳定 Instance ID 顺序扇出——广播时对每个 `provides_capabilities` 命中且**版本相符**的实例投递（版本不符者跳过，与零提供者一样无害）；定向时只投递给 `targetInstance`，且该实例必须存在并提供相符版本，否则事务 `Failure`（定向未命中是作者错误）。投递事件类型由契约名派生（独立哈希域）。
- **Save v5**：`InvokeCapabilityCommand`（命令 tag 10）新增 `targetInstance` 与 `capabilityVersion` 两字段，`kCurrentRuntimeSaveFormatVersion` 4 → 5；无线上 v4 存档含该命令，loader 对非当前版本按既有身份拒绝策略处理，无需 4→5 迁移器。投递复用既有 Scheduled Event 的 `type` 字段，Scheduled Event 存档格式本身不变。
- **Save v6（2026-09-15）**：为通用 Effect 的 `destroy_entity` 在 `WorldCommandPayload` 末尾追加 `EntityDestroyCommand` tag 11，并在 `WorldEventPayload` 末尾追加 `EntityDestroyedChange` / `ComponentDetachedChange` tag 18/19；旧命令 tag 0..10 的字段与顺序完全不变。Codec 可结构化读取不含新 tag 的 v5 数据，正式加载仍按既有身份规则要求调用方提供明确的 5→6 Migration，禁止静默改写存档身份。
- `capability_invoked = <契约名>` + `from_payload = yes` 供提供者在 `event` 阶段识别调用并读取消费者数值。`capability_invocation_probe` 覆盖 8 个用例：开放协商→锁定版本；显式 v2 命中投递；消费者 pin v1 而包只拥有 v2 → 编译拒绝；pin 不存在的 v3 → 拒绝；提供者版本下限高于所拥有版本 → 拒绝；零提供者无害；Controlled Script pump 的 `invoke_capability` 经 script 阶段进入编译闭包并投递；两个包提供同一契约 → 编译拒绝；**`target_role` 端到端**（两个 sink 提供同一契约，pump 的 `preferred` 角色绑定其一 → 只有被点名的实例 +payload，另一个保持 0；去掉 `target_role` 该用例即失败，已验证判别力）；**Save v5 往返**（排队的 `InvokeCapabilityCommand` 带 `targetInstance` + `capabilityVersion`，Save→Load→Save 逐字节一致且字段保留）。

**9c —— Controlled Script 与 Declarative 等价（运行期 + 加载期闭包）**：新增 `ControlledScriptInstructionKind::Transact`，内嵌一条 `AlgorithmInstructionDefinition`（附 `when` 条件）。

- **运行期共享**：抽出 `runtime/bytecode_transaction.{hpp,cpp}` —— `EvaluateBytecodeConditions` + `EmitBytecodeTransaction`（全部 13 个字节码 opcode → World 命令，含字段读改写、`from_payload`、`target_role` 角色 Slot 读取、生命周期门）。Declarative VM 与 Controlled Script VM 都调它 —— **两个后端的运行期行为不可能漂移**，只可能在"先报哪条编译诊断"上无害地不同。
- **编译期下降**：`runtime_compiler.cpp` 的 Controlled Script 分支里一个 `[&]` 捕获全部的 `lowerTransact` lambda，把 `Transact.action` 降为 `AlgorithmBytecodeInstruction`（与 Declarative 下降逻辑镜像；未做物理抽取以避开冻结前对编译器最密的 ~350 行做搬运的风险）。抽出共享 `IsValidAlgorithmInstruction`（`algorithm_program.hpp`）供两个校验器复用。
- **编译期依赖闭包（审核修复）**：`BuildCompileSelection` 原来只遍历 `algorithm->program.stages`；已抽出 `closeOverInstruction` lambda，同时遍历 `algorithm->script.stages` 的 `Transact.action`——Script 独占引用的 Capability / Entity / Spawn 现在与 Declarative 一样进入 Frozen Catalog。`capability_invocation_probe` 的 Controlled Script pump 用例守住此回归。
- **Parser**：`script` 阶段里 `set_field` / `add_field` 带 `when` 或 `from_payload` → 走 `ParseAlgorithmFieldInstruction` 包成 `Transact`；`create_entity` / `set_component_field` / `add_relation` / `remove_relation` / `spawn_mechanism` / `schedule_event` / `cancel_event` / `create_rng` / `advance_rng` / `invoke_capability` → 走 `ParseGenericAlgorithmInstruction` 包成 `Transact`。裸 `set_state` / `add_state` / `set_field` / `add_field` / `transition_lifecycle` / `jump` / `jump_if_state_equals` / `yield` / `halt` 仍走原生路径（零风险）。
- **无 Save 格式变化**：Controlled Script 持久化的是 state 值 + Continuation PC，不是字节码。
- `controlled_script_probe` 扩展：DSL 里 `add_field when=` 与 `schedule_event` 解析为 `Transact`；一条守卫 `Transact`（`field_equals counter==0` 时 `add_field +5`）经共享路径执行，Tick 1 +5、Tick 2 守卫失败不变。

**契约归属（第二轮审核修复）**：一个 Capability Contract 身份在一次组合 Ruleset 里**只能由一个 Package 提供**（`RejectAmbiguousCapabilityProviders`，编译期 `IntegrityValidationFailed`）。原因是 Kernel 里根本无法判定归属：`MechanismDefinitionSource` 只有 Source Layer 名，`AlgorithmDescriptor` 连来源字段都没有。若两个包分别提供 v1/v2，`ResolveCapabilityVersion` 的"区间内取最高"会让某个 Definition 绑定到**另一个包**声明的版本。拒绝歧义比补一条完整归属链更小且更可审；冻结前收紧、将来要放宽（真正的多提供者模型）随时可以，反向则不行。

**下一缺口（尚未闭合）**：

- **多 Operation / 返回值 / 关联 ID 的通用 Capability ABI（= Capability ABI v2）**：当前是单向 fire-and-forget。`operations` 字段已在契约里（`runtime_capability_contract.hpp`），但只被注册期校验，调用指令、World 命令与投递路由都还没用它。要成为可被多种实现自由替换的通用 ABI，需要：调用点指定 Operation、投递携带关联 ID、提供者可回一条关联响应。这是 Capability 层最大的一块未做工作。
  **与 Demo 0.2 冻结的关系**：v2 **不阻塞**冻结；Demo 0.2 冻结的是 fire-and-forget v1（见 §4.2「冻结范围界定」）。v2 必须以**纯加法**方式引入 —— 新指令或新命令 tag + Save 版本升级 —— 不得改变 v1 的语义或既有存档布局。
- **正式的 Definition / Algorithm → Package 归属链**：上面的"单一提供者"约束是用拒绝歧义换来的安全，不是真正的归属判定。若将来要支持一个契约的多版本并存，必须先给 `MechanismDefinitionSource` 与 `AlgorithmDescriptor` 补 `PackageId`，并按依赖闭包（而非全部锁定包）解析版本。

### 3.9 Scheduler、Transaction、Event、Query 与 RNG

**当前实现**：

- World Transaction 已统一暂存 Entity、Component、Relation、Mechanism、Scheduled Event 和 RNG Store；
- 任一命令失败时不留下跨 Store 半更新；
- Command Queue 按 `notBeforeTick → priority → sequence` 稳定排序；
- Algorithm Inbox 按 `dueTick → priority → sequence` 稳定排序；
- Committed Fact Stream 与权威 Scheduled Inbox 已分离；
- **Scheduled Event Inbox 已成为 Query 快照面（2026-09-01 新增，只读）**：`WorldQuerySnapshot::ScheduledEvents()` 按值持有写时复制的 `AlgorithmInbox`，发布只是引用计数递增。此前算法能调度事件却**看不见任何待发事件**——`AlgorithmInvocationContext` 只带 Query、Mechanism 视图和 RNG。`Pending()` 已按 `dueTick → priority → sequence` 有序，枚举天然确定，无需额外排序。
- **事务审计事件不再回灌算法事件队列（2026-08-31 语义变更，需显式记录）**：`ApplyImmediateCore` 现携带 `dispatchResultToAlgorithms`，只有**外部/宿主提交**的事务（`ApplyImmediate`）其结果事件会进入 `pendingAlgorithmEvents_` 并在 Event 相位派发；**算法自身产生的事务**（`ApplyAlgorithmReport` / `ApplyAlgorithmFault` / 批量提交路径）其审计事件仍进入 Fact Stream，但不再回灌给算法。
  **改这个的理由**：Fact Stream 是审计与 Replay 的输入，不是 Gameplay 事件通道。回灌会让每个算法事务在下一相位再次广播给全部合格实例，形成与玩法无关的自激放大——`thread_contract_probe` 同一夹具的 fact 数由此从 **21661 降到 105**，`scale_probe` 的 Release 耗时在 N≥4000 时下降 13–16%。
  **这是对外可观察的语义变更**，不是纯优化：此前算法能在 Event 相位看到其他算法事务的审计事件，现在看不到。现有黄金值全部未动（存档格式、Replay Checksum、Demo 内容均不依赖该回灌），但外部 Package 若曾依赖它，行为会变。**需要跨算法通知的场景应使用 Capability 调用或 `schedule_event`，那才是有契约的通道。**
- RNG Stream 使用稳定 ID、Seed、Draw Count 和 Expected Draw Count；
- `WorldQuerySnapshot` 在单次发布中深拷贝 Entity、Component、Relation 与 Mechanism 四个权威 Store，并统一绑定同一 `Publication / Tick / Revision`；
- Entity 查询支持 Stable ID、Definition 和 Type 索引；Component 查询支持 Owner / Type、字段 Slot、按类型查 Owner 和按 Entity 查 Component Type；Relation 查询支持 Stable ID、Type、Outgoing 和 Incoming 索引；Mechanism 查询支持 Stable ID、Definition、Type、字段 Slot 和角色 Slot；
- `WorldQueryService` 通过不可变 `shared_ptr<const WorldQuerySnapshot>` 发布快照；调用方可跨后续 Tick 持有旧代际，旧快照不会被原地覆写；
- `KernelRuntime::AcquireQuerySnapshot()` 是 GUI、AI、工具和未来 Standalone Host 的稳定查询入口，`KernelRuntime::Query()` 用于当前调用栈内即时读取；原 `Snapshot()` 暂保留为 Mechanism 子视图兼容入口；
- Algorithm Runtime 已接收完整一致 Query Snapshot；算法可读取四类通用世界对象，但仍只能通过 Command / Transaction 修改权威世界；
- RNG Snapshot 与 World Query Snapshot 在每次 Runtime 发布时使用相同 Tick / Revision；
- Scheduler 的物理归属已从 Kernel 契约层迁入 `src/runtime`，由 `KernelRuntime` 持有并编排 Tick；Kernel 只保留可复用的状态、事务和编译契约；
- 纯 Dillen（关闭 HOI3 Compatibility 与 Oracle）Windows x64 测试清单在 **Demo 0.5 封存时为 33 项**，Linux gcc / clang CI 也配置为运行同一清单。**那一刻的 Debug 与 Release 均为 33/33；截至 2026-09-03，启用 Presentation 与 GL 地图后端的 `dillen-map-renderer-windows-x64` 配置已在 Debug / Release 均通过 44/44，现状以 §4.4 结尾的「当前基础状态」为准**；此前 `runtime_catalog_probe` 新增必填角色拒绝用例遗漏 Ruleset `requiredDefinitions` 的接线已经在 Demo 0.5 封存提交中补齐。`demo_0_5_vertical_slice_probe`、四面 Authoring 黄金值和 Kernel 工程验证夹具均通过。`thread_contract_probe` 守住派发的顺序无关性；`dillen_demo_1_0_probe` 覆盖双外部机制包、真实 Package / Source Lock、可替换 Root、Query、Scheduled Event、RNG、Capability 跨机制调用和权威事务结果，`controlled_script_probe` 与 `projection_adapter_probe` 分别覆盖受控脚本和 Adapter 身份迁移，`mechanism_ids_probe` 冻结 Stable Identity 层的哈希输出，`capability_invocation_probe` 固化契约调用的解耦闭环，`scale_probe` 是代表性规模的正确性与耗时基线，`demo_0_5_vertical_slice_probe` 守住正式玩法闭环与 Package 门禁，`architecture_guard_probe` 把模块分层依赖与“无 HOI3/oracle include”变成源码级门禁。当前未在本机重跑 Linux 组合，Linux 状态仍以阻塞 CI 为准。启用冻结 HOI3 Compatibility 后的旧兼容夹具仍引用整理前的仓库 Corpus 路径；按照当前冻结策略，它们将在未来 Adapter 恢复时改为测试显式传入的实际 Corpus Root，不在 Standalone 主线中临时回接旧路径。

**线程契约（与 Snapshot / Transaction 契约同批冻结）**：

**Kernel 可以在 Tick 相位内使用工作线程执行算法派发。这不改变任何权威结果。**允许并行的只有算法派发——即"读不可变快照 → 产出 `WorldTransaction`"这一段纯函数计算。

**但"可并行"按后端分级，不是全体适用**（2026-08-31 修订，此前表述过于乐观）：

| 后端 | 并行资格 | 依据 |
| --- | --- | --- |
| Declarative Bytecode | **默认可并行** | 由内建无循环 VM 执行，除不可变快照与冻结 Catalog 外无任何输入 |
| Controlled Script | **默认可并行** | 同一 VM 与同一下降形态；Continuation 是每次调用的局部值，提交期才写回 |
| Native C++ Executor | **默认串行** | `AlgorithmExecutor` 是 `std::function<bool(const AlgorithmInvocationContext&, AlgorithmExecutionOutput&)>`（`runtime/algorithm_runtime.hpp`）——**任意闭包**。`const std::function` 只约束调用者不改函数对象本身，对闭包捕获的共享可变状态没有任何约束 |

原先的论证是"`AlgorithmRuntime` 只持有 `catalog_` / `executors_` 两个 const 引用，无可变状态，`Invoke` 是 const"。这对前两种后端成立，**对 Native 后端不成立**：Runtime 自身无状态，不代表它调用的闭包无状态。一个捕获了 `shared_ptr<Cache>` 或静态计数器的 Native Executor，在 Worker Pool 下就是数据竞争与非确定性。

未来放开 Native 并行必须走**显式契约**：在 `AlgorithmExecutorBinding` 上增加 `parallel_safe` 声明，由注册方承诺、并由探针验证；**未声明即串行**。不得靠"实现看起来没状态"来推定。

以下**永远单线程**，按稳定 Instance ID 顺序：

- 全部 `WorldTransaction` 的应用与提交；
- Stable ID / Sequence / 创建序号的分配；
- 事件发布、快照发布、`revision` / `tick` 更新；
- RNG Stream 的推进。

**工作线程被禁止**：触碰 `AuthoritativeWorld`（它在派发路径上不可达）、分配任何稳定标识、发布任何事件、让异常越过线程边界。

**确定性由构造保证，不由调度保证**：派发结果写入按枚举位置预先定长的槽位，顺序只取决于快照枚举顺序，与完成顺序无关。**线程数对权威输出无影响**——1 线程与 N 线程必须产生逐字节相同的存档与 Replay Checksum，这是验收项而非期望。

墙钟时间在并行下更不可信，继续只作为非权威 Invocation 诊断，不得进入权威状态、存档或 Failure Policy（沿用既有规则）。

**契约当前成立的依据（已核实，范围限于 Declarative / Controlled Script 后端）**：`AlgorithmRuntime` 只持有 `catalog_` / `executors_` 两个 const 引用，无可变状态；`Invoke` 声明为 `const`；`AlgorithmExecutionBudget` 每次调用局部构造（`algorithm_runtime.cpp`）；异常已在 `Invoke` 内部捕获并转为 Fault；派发本来就是"全部实例先对同一份快照跑完、再统一提交"，并行不引入新语义。RNG 特别说明：算法从不可变 `DeterministicRngSnapshot` 读取，`advance_rng` 携带从快照读到的 `expectedDrawCount`；同相位内两个实例推进同一 Stream 时，第二条在提交期因 `expectedDrawCount` 不符被拒——这是今天已有的行为，并行不改变它。

**结构已落地（2026-08-31）**：派发改为两相位——相位一按快照枚举序建立调用计划并决定全部槽位，相位二把 `plan[i]` 的结果写入 `invocations[i]`。此前六个 Dispatch 都在过滤循环里 `push_back`，执行顺序与槽位顺序是焊死的，**契约描述的结构当时并不存在**。

**守卫现状**：

| 断言 | 状态 |
| --- | --- |
| 填槽顺序不影响任何权威字节 | **已守卫** —— `thread_contract_probe` 用 `DispatchExecutionOrder::Reversed` 把整个世界跑两遍，存档镜像与 Fact Stream 必须逐字节相同（两条断言均以注入-回滚验证过判别力） |
| 并发执行下的内存安全 | **无守卫** —— 逆序只证明顺序无关，不证明线程安全。1-vs-N 对拍探针必须与 Worker Pool 同批落地 |
| Native Executor 的并行安全 | **无守卫，且探针不覆盖** —— `thread_contract_probe` 用的是 Declarative 后端、空 Executor Registry，完全没有触及 Native 路径 |

**实现形态与顺序**：线程池放在 `src/runtime`，**不进 Kernel**（Kernel 是业务无关契约层，不该知道线程）；Host 可配置线程数且**必须能设为 1**；低于实例数阈值仍走单线程。实测派发仅占 Tick 的 ≈21%（N=4000：派发 32 ms / 提交 79 ms），按 Amdahl 定律完美并行也只能快 **1.27×**，因此**契约随冻结定下，实现排在粗粒度 CoW 之后**（CoW 针对的是占 70%+ 的提交侧）。

**下一缺口**：

- 脏索引、结构共享和增量快照优化；当前实现优先保证不可变性与跨 Store 一致性；
- 阶段级预算、明确 Scheduler Phase Contract；
- 更细粒度事务暂存（粗粒度 CoW），替换当前每个 Tick 相位一次的全 Store Copy —— 逐**事务**的全 Store Copy 已由 `WorldTransactionBatch` 消除，见 §3.20；
- Scheduled Event 消费审计和持久化屏障。

### 3.10 Persistence、Migration 与 Replay

**必须保存**：

- 世界格式、Package Lock、Source Lock、Ruleset Fingerprint；
- Entity、Component、Relation、Mechanism Instance 和算法权威状态；
- World Clock、RNG Stream、Sequence、Command Queue、Scheduled Inbox；
- 无法由稳定 ID 重建的权威引用。

**不得保存为权威状态**：

- Query Snapshot、派生索引、缓存、表现状态和进程地址；
- 可由事务重建的 Committed Fact Stream；
- Importer 临时 Parser 对象和未锁定 SourceBuffer。

**当前实现**：`Project-Dillen/src/persistence` 已成为独立 Durability 组件，并完成以下最小闭环：

- `RuntimeSaveImage` 当前格式版本为 5（v4 加入 Controlled Script 状态/Continuation；v5 给 `InvokeCapabilityCommand` 加 `targetInstance` 与 `capabilityVersion`），保存 Active Ruleset、Extension 列表、Ruleset Fingerprint、完整 Package Lock，以及逐个记录 Package ID / Version、Source Layer、虚拟路径、内容 Fingerprint 和字节长度的真实 Source Lock；
- 保存 Entity、Component、Relation、Mechanism Instance、Mechanism Algorithm State / Fault State、World Tick / Revision、Mechanism 创建序号、Scheduled Inbox、RNG Seed / Draw Count、待执行 Command Queue，以及 Command / Inbox / Fact 的下一稳定 Sequence；
- Query Snapshot、反向索引、当前 Fact Queue、Algorithm 阶段报告和表现状态不进入 Save Image；加载成功后由 Store 和 Runtime 重新构造；
- `RuntimeSaveCodec` 使用受限递归、长度上限、确定性字段顺序、固定小端编码和整包校验值生成 Canonical Binary Save；相同权威状态产生相同存档字节；
- `RuntimePersistenceService` 先在候选 World 中验证 Stable ID、Catalog Layout、字段值、角色基数、权威引用和各类 Sequence，再一次性替换 World / Queue；任何失败都不会部分污染现有世界；
- `RuntimeMigrationRegistry` 以“Save Format + 源 Ruleset Fingerprint”为唯一迁移入口，只允许冻结后的显式单路径迁移；每一步在 Save Image 副本上执行，成功后切换至声明的完整目标 Identity，禁止静默兼容；
- `DeterministicReplayService` 从 Save Image 恢复独立 Runtime，按 `submitTick` 和日志顺序重放 Command，在每 Tick 收集 Canonical Fact Stream，并输出终态存档、Fact Stream 及两类稳定 Checksum；
- `persistence_replay_probe` 已覆盖全部四类 Store、Package / Source Lock、Clock、RNG、Inbox、Queue、创建序号与三类 Sequence 的存档往返，验证损坏存档拒绝、不兼容 Ruleset 拒绝、旧格式 Schema Migration、派生索引重建，以及双次 Replay 的 Fact Stream 和最终状态逐字节一致。
- `dillen_demo_1_0_probe` 进一步使用聚落增长与贸易周期两个真实外部 Gameplay Package 验证三 Tick 存档恢复、双次确定性 Replay、Source Lock 篡改拒绝、Package 源文件摘要篡改拒绝和跨 Root 读档拒绝。

**边界**：Durability Core 只返回内存字节，不直接承担文件路径、云存储或平台对话框；Standalone Host 已在 Platform 边界实现受限文件读取与同目录临时文件原子替换，并继续通过 `RuntimePersistenceService` 完成身份、格式与候选世界验证。Controlled Script 不持有独立宿主 VM 堆；其状态值和 Continuation 已作为普通权威状态进入统一 Codec、Migration 与 Replay 契约。

### 3.11 GUI、AI 与平台宿主

GUI、AI 和工具必须只通过 Query、Command 与 Fact Stream 使用世界。

现有 Script GUI 是 `hoi3oracle` 中已经实机验证的注入式表现系统，可以作为声明式 GUI 模型和交互协议参考；D3D9 Hook、HOI3 Lua Bridge 与进程内宿主不是 Dillen Standalone 的发布后端。

**当前实现**：`src/host` 已形成独立 `dillen::host` Platform 组件和 `project-dillen` CLI 可执行文件。`StandaloneSession` 复用 AuthoringSession、FileCatalog、Resolver、Frozen Runtime Catalog 与 InitialWorldBuilder，从一个或多个具名 Package Source Layer、显式 Root Ruleset和 Extension Ruleset 启动纯 Dillen 世界；每层可配置优先级、虚拟前缀、Include Pattern 和 Replace Path，Host 不复制 Parser、不注入机制业务语义。CLI 通过可重复的 `--source <name>@<priority>=<path>` 参数装配多层内容，同时保留单内容根兼容入口。`CliInspector` 提供 `status`、`list`、`show`、`tick`、即时 `set`、排队 `enqueue`、`save`、`load` 和 `quit`，状态读取只使用一致 Query Snapshot，修改只生成统一 World Transaction；字段输入按 Frozen Schema 类型解析，非法命令与非法值被隔离并诊断。CLI 既支持交互终端，也支持命令文件，适合作为 Demo、自动化和未来窗口宿主的最小控制平面。

纯 Dillen 主体不要求复刻完整 HOI3 GUI。确定性 AI 属于 Simulation Algorithm Client；表现 AI 或外部辅助工具只能提交受验证 Command。窗口后端必须复用 `StandaloneSession` 和 Query / Command 协议，不得绕过 Host 重新持有第二套世界状态。

**当前已经落地的 Presentation / Map 纵向管线**：

1. `Presentation Source → Parser / Resolver → Presentation Schema / Registry → Presentation Compiler → Frozen Presentation Catalog`，运行期不再解释可编辑字符串布局；
2. Asset Registry 统一管理贴图、字体、本地化和后续音频资源，并以稳定资源 ID 供控件引用；
3. 通用窗口、文本、图片、按钮、列表、进度条、Tooltip 与 Map Widget 使用同一控件树、层级、布局、输入和事件模型；
4. 数据绑定只读取同代际 `WorldQuerySnapshot`，动作绑定只产生经过 Contract 校验的 Command / Capability Invocation；
5. Map Widget 的拾取结果必须是稳定 Entity ID。地图区域本身不成为 Kernel 专用 `Province` 类型：权威地理对象由普通 Entity 表达，邻接由 Relation 表达，归属、资源、人口等由 Component 表达；
6. 权威地图拓扑和初始数据属于 Content / Ruleset 身份，几何、底图、颜色、图标、相机和高光属于 Presentation 身份；
7. Standalone Renderer、Window 与 Input 只属于 Platform / Presentation Backend，不进入 Authoritative World、Save 或 Replay Checksum；
8. 关闭或替换 GUI 后，世界继续运行；重新打开、读档或切换表现包时，GUI 必须从 Query Snapshot 重建显示，不保存第二套 Gameplay 状态。

`Dillen-Game` 可以定义“地区”“政治实体”“经济”“科研”“生产”等官方参考内容，但这些名字只能存在于 Contract / Mechanism / Content / Presentation Package，不得进入 Kernel、World、Runtime 或通用 Host 的业务分支。地图与 Presentation 的现有实现作为基础设施和回归样本保留，不再决定后续产品 Demo 编号。

### 3.12 HOI3 Importer

**当前原型位置**：`src/parser/parsers/hoi3`、`src/compatibility/hoi3/content` 和部分 `src/compatibility/hoi3/worldbuilder`。

**当前状态**：已覆盖 Country Tag、Country Definition、Province、Region、Country / Province History、UnitType、Technology、UnitModel、OOB、Diplomacy History、War History 和 Scenario / Bookmark 的首批解析切片。

**架构处置**：

- 从现在起冻结横向功能建设；
- 不再把解析结果直接转换为 Dillen Runtime Representation；
- 未来迁移为独立 `adapters/hoi3/importer` Target；
- 输出只允许是版本化 Normalized HOI3 Source IR 与诊断；
- Dillen Standalone 默认构建不得依赖该 Target。

### 3.13 Mapping Profile

**当前状态**：尚未建立正式 Mapping Profile Schema、Registry、Compiler 和 Source Lock 集成。

**未来组成**：

- Mapping Profile Manifest；
- Source IR Schema Requirement；
- Target Gameplay Contract Requirement；
- 字段、枚举、单位、引用、资源和历史 Patch 映射；
- Unsupported / Ignore / Default / Error 策略；
- Projection Artifact 与 Source Map；
- Mapping Profile 版本、摘要和兼容范围。

Kernel 工程验证夹具（目录与 Probe 仍沿用历史名称 `dillen_demo_1_0`）已经通过；该名称只是一项历史命名遗留，不再对应未来产品 Demo 计划。通用 `dillen::adapter` 基础层现已建立 Projection Artifact Identity 与 Adapter Migration：身份同时锁定 Corpus Snapshot、Importer 实现、Normalized IR Schema / Digest、Mapping Profile、目标 Root Ruleset 和生成 Source / Source Map 摘要；产物篡改会被拒绝，并可生成作为普通 Generated Source 进入 Package 的 Projection Lock Document。Migration Registry 只允许冻结后的显式身份迁移，要求 Corpus Snapshot 不变、每步输出重新封印并验证；无路径、歧义路径、转换拒绝和非法输出均独立诊断。该层不解析任何 HOI3 语义，也不绕过 Resolver 创建 Runtime 对象。

真实 External Corpus Importer / Mapping Profile 在通用 Gameplay Authoring、Algorithm 内 Scope / Trigger / Effect 语义和静态定义能力完成前保持冻结；恢复时必须把 Projection Lock Document 作为普通 Source 纳入 Package / Source Lock，禁止把 Adapter 身份藏入 Kernel 或 Tick 热路径。

### 3.14 HOI3 Oracle

`hoi3oracle` 保持独立 Target，继续保存 Module / Hook / Lifecycle、Native Query / Effect、SaveLoaded Barrier、Reverse Probe Framework、Script GUI 和启动器。

Oracle 原则上冻结横向逆向，仅在未来 Importer 的来源规范化或 Mapping Profile 的可观察语义存在明确歧义时增加最小 Probe。Probe 结果进入 Fixture、IR 规范或 Mapping 证据，不成为 Kernel 隐藏依赖。

### 3.15 Diagnostics 与 Fault Isolation

加载期至少诊断：

- Package / Source / Mapping 版本冲突；
- 未知字段、损坏编码、无法规范化的 Corpus 节点；
- 未映射 Source Semantic；
- Target Contract 缺失；
- 悬空引用、Schema 不兼容、Algorithm / Capability 缺失；
- Runtime Freeze 不可重现。

运行期至少诊断：

- 非法 Command 和生命周期转换；
- 事务冲突和回滚；
- Algorithm 超预算、异常和 Capability 调用失败；
- 存档版本和迁移失败；
- 确定性校验差异。

### 3.16 测试分层

1. Parser / Importer Source Fixture 测试；
2. Mapping Profile Projection 测试；
3. Manifest、Ruleset、Package Lock、Source Lock 和 Fingerprint 测试；
4. Resolver、Schema、Definition、Runtime Compiler 与 Freeze 测试；
5. WorldBuilder、引用完整性和 Store 测试；
6. Lifecycle、Algorithm、Transaction、Event、RNG 和 Query 测试；
7. Persistence、Migration 和 Replay 测试；
8. Standalone Host、GUI Contract 与端到端能力验收；
9. Oracle Probe 回归测试。

Importer 测试只证明规范化；Mapping 测试只证明投影；Gameplay 测试由目标 Mechanism Package 和 Ruleset 负责。三类测试不得混写成一个“HOI3 兼容成功”结论。

### 3.17 当前目录与目标边界

| 目录 | 当前职责 | 长期定位 |
|---|---|---|
| `Project-Dillen/src/kernel` | ID、Schema、Registry、Compiler、Capability、事务和运行原语 | 业务无关 Kernel 契约 |
| `Project-Dillen/src/world` | Authoritative World、Store、WorldBuilder、跨 Store 事务 | 唯一权威状态层 |
| `Project-Dillen/src/runtime` | Scheduler、Algorithm Runtime、Queue、Snapshot 和执行编排 | Kernel Runtime 服务 |
| `Project-Dillen/src/persistence` | Save Image、Canonical Codec、Migration Registry、Replay 和 Checksum | 独立 Durability 服务，不保存派生 Snapshot |
| `Project-Dillen/src/host` | 纯 Dillen Session 启动、CLI Inspector、Command 输入、状态展示与原子存档文件 I/O | Standalone Platform Host；只依赖公开 Authoring / Query / Command / Persistence 契约 |
| `Project-Dillen/src/parser` | 通用 VFS、FileCatalog、Lexer、Parser Registry、Resolver | Dillen Native Source 前端基础设施 |
| `Project-Dillen/src/adapter` | Projection Artifact 联合身份、内容封印、Source Map 验证、Projection Lock 与 Adapter Migration Registry | 加载期 External Corpus 边界；不含 Gameplay Semantic，不进入 Tick 热路径 |
| `Project-Dillen/src/parser/parsers/hoi3` | 当前 HOI3 Parser 原型 | 冻结并迁往独立 Importer Target |
| `Project-Dillen/src/compatibility/hoi3` | 当前 HOI3 IR 与转换期原型 | 冻结；拆分为 Importer IR，删除 Runtime WorldBuilder 职责 |
| `Project-Dillen/hoi3oracle` | 注入、Hook、原生访问、Probe、Script GUI | 独立研究平台，不是 Standalone 依赖 |
| `Project-Dillen/tests` | 当前 Dillen 与部分 HOI3 原型测试 | 逐步拆分 standalone / adapter / oracle 测试边界 |
| `Dillen-Game` | 正式 Dillen Authoring Source；Demo 0.5 的唯一内容真相源 | Contract / Mechanism / Content Package 与后续游戏内容树 |
| 计划中的 `adapters/hoi3/importer` | 无 | 独立 HOI3 Source Normalizer |
| 计划中的 `mappings/hoi3/*` | 无 | 独立 Mapping Profile 与 Projection 测试 |

**`Dillen-Game` 的当前状态（2026-09-02）——已经进入正式管线并完成领域优先重组。** `demo_0_5/contracts`、`economy/demo_0_5`、`technology/demo_0_5`、`production/demo_0_5` 与 `demo_0_5/content` 均拥有显式角色 Manifest 和真实 SHA-256 `content_digest`，共形成 5 个锁定 Package、29 个 Source Lock 条目。地图纵向切片分别落在 `map/contracts`、`map/world`、`production/map_world` 与 `presentation/map_world` 四个独立 Source Layer。原 `Project-Dillen/tests/fixtures/dillen_demo_0_5` 最小夹具已删除，前端黄金值和综合验收探针均直接读取 `Dillen-Game/`，因此不会再出现测试夹具与正式内容分叉。

`Dillen-Game` 采用**领域优先、角色隔离**的物理结构：一级目录表示内容领域；同一领域内的 Contract、Mechanism、Content、Presentation 仍是分别装载且一层一 Manifest 的 Source Layer。目录位置不产生隐式加载语义，只有 `.dpackage`、显式 Source 配置与 Root Ruleset 决定装配关系。不得为了目录直观而把多个角色塞进同一 Source Layer。

`Dillen-Game/common` 中的 `.txt` 与无扩展名文件仍是未来游戏内容草稿，不属于 Demo 0.5 的五个 Source Layer，也不会进入其 Package Digest、Source Lock 或 Frozen Catalog。`common` 不是隐式全局命名空间；其中内容日后正式接入时仍必须拥有明确 Package、被依赖方显式声明依赖并固定授权格式。无扩展名文件若参与摘要，还需显式钉死跨平台行尾。

顶层 CMake 默认关闭 `DILLEN_BUILD_HOI3_COMPATIBILITY` 与 `DILLEN_BUILD_HOI3_ORACLE`。`dillen-standalone-windows-x64` 是不编译 Compatibility / Oracle 的纯 Dillen Preset；兼容原型必须通过显式 `dillen-compatibility-windows-x64` Preset 启用，不得成为 Standalone 的隐式依赖。

### 3.18 当前完成度

**已完成基础版**：

1. 统一 Mechanism / Entity / Component / Relation ID 与值类型；
2. Mechanism / Component / Relation Schema、Algorithm、Entity / Relation / Mechanism Definition、Spawn 和 Capability Registry；
3. Manifest、多 Package Source Layer、一层一 Package 所有权、自动 SHA-256 `content_digest` 验证、Package Lock、绑定 Package 身份的真实 Source Lock、Ruleset Fingerprint 和完整性验证；
4. Runtime Compiler、Ruleset 传递依赖闭包裁剪、Slot 化布局和 Frozen Runtime Catalog；
5. Authoritative World、Entity / Component / Relation / Mechanism Store；
6. WorldBuilder 显式 Spawn；
7. Lifecycle、Algorithm Create / Tick / Event / Command；
8. 跨 Store World Transaction、Command Queue、Fact Stream；
9. 权威 Scheduled Inbox、RNG Stream、稳定排序和 Snapshot；
10. Root / Extension Ruleset 组合、保护策略和 Fingerprint；
11. 外部 Package / Capability / Component / Entity / Relation / Mechanism / Algorithm / Definition / Spawn / Ruleset Authoring 闭环；
12. Entity / Component / Relation / Mechanism 同代际不可变 Query Snapshot 与稳定获取接口；
13. 外部 Declarative Program、Query / 字段 / Event / RNG 条件、通用事务指令、Definition 专属 Slot Bytecode、内建无循环 VM 与事务输出闭环；
14. 受控 Script 已完成外部语法、加载时 Slot 编译、确定性字节码 VM、指令边界抢占、权威状态/Continuation 事务提交、内存配额、Save 与 Replay 契约；并已与 Declarative 后端在**运行期与加载期依赖闭包**上等价——`Transact` 指令内嵌 `AlgorithmInstructionDefinition`，经共享 `EmitBytecodeTransaction` 执行，`BuildCompileSelection` 同时遍历 script 阶段，支持全部通用事务指令与 `when` 条件；
15. Destroy、确定性指令预算、非权威墙钟诊断、单实例 Fault 隔离、三种失败策略和显式恢复；
16. 全权威状态 Canonical Save / Load、原子恢复、显式 Schema Migration、固定 Command Log Replay 与稳定 Checksum；
17. 最小 Standalone Host、外部 Authoring Session 启动、交互/脚本化 CLI Inspector、即时与排队 Command、状态查询及原子 Save / Load 文件闭环；
18. Windows x64 纯 Dillen 测试清单在 Demo 0.5 封存时为 33 项；截至 2026-09-03，启用 Presentation 与 GL 地图后端的 `dillen-map-renderer-windows-x64` 配置已在 Debug / Release 均通过 **43/43**。`thread_contract_probe`（派发顺序无关性）、`controlled_script_probe`、`projection_adapter_probe`、`mechanism_ids_probe`、`capability_invocation_probe`、`scale_probe`、`demo_0_5_vertical_slice_probe` 与 `architecture_guard_probe` 分别固化 Script 沙箱/持久化、Projection 身份/迁移、Stable Identity 冻结哈希、Capability 契约调用、代表性规模、正式玩法纵向切片，以及模块分层依赖与“无 HOI3/oracle include”的源码级门禁；
19. Kernel 工程验证夹具已以聚落增长与贸易周期两个外部机制包、均衡/加速两个可替换 Root Package / Source Layer 完成端到端验收，并固化闭包裁剪、源摘要篡改拒绝、存档恢复、确定性回放、Source Lock 篡改拒绝与跨 Root 读档拒绝；`dillen_demo_1_0` 只是历史目录名，不代表未来产品里程碑。
20. Capability 级 **fire-and-forget 闭环**收口：`provides_capabilities` + `invoke_capability` + `payload / payload_from` + `capability_invoked` + `from_payload` + 定向单提供者（`target_role`）+ 显式版本协商（限定在 Package Lock 声明的提供集内）+ Controlled Script 与 Declarative 在运行期和加载期闭包上等价；跨机制交互不引用对方 Mechanism Type / Instance ID。Demo 0.5 已用生产报告、科研拨款和科技解锁三条真实 Capability 边完成闭环。**已确认的 v1 边界**：单向链路足够。同 Tick 多发送者写入同一接收实例的丢失更新**已于 2026-09-01 闭合**——不是靠改 ABI，而是靠 `MechanismAddFieldOperation`（内层 tag 7，纯加法）：命令携带增量而非绝对值，由 Executor 对已提交值做读改写，**已冻结的 v1 命令布局一个字节未动**。详见 §4.3 第二轮审查修复第 1 条。仍属后续纯加法能力的是：多 Operation、返回值、关联 ID。

**本轮已补齐的核心缺口**：

1. 受控 Script 的内存配额、指令边界可抢占沙箱、权威 Continuation 与持久化状态；受控 Script 现已能做全部通用事务（Query / Event / Command / Capability）+ `when` 条件，与 Declarative 后端共享编译下降形态与运行期执行；
2. Capability 调用 ABI 收口：定向单提供者、显式版本协商、Controlled Script 同等访问；
3. External Corpus Adapter 恢复所需的 Projection Artifact 联合身份、内容封印、Projection Lock 与 Adapter Migration。

**当前主线缺口（按执行顺序）**：

1. **通用 Gameplay Authoring 表达力**——补齐构造科研、生产、外交、政治、情报和战区参考机制所需的通用 Schema、Definition、Relation、Query、Event、Capability 与事务组合能力；任何缺口必须先证明可跨领域、跨 Ruleset 复用。
2. **静态定义系统**——首个版本化 Frozen Catalog 闭环已完成；剩余统一读取操作数、显式组合语义和规模化 Authoring，不得退回 Tick 热路径解释。
3. **Algorithm Gameplay Program 前端与语义层**——统一 Semantic IR 的兼容纵向切片已完成；继续在同一 IR 内建立绑定后类型解析、Scope 上下文和遍历、无副作用 Trigger 谓词及只产生事务的 Effect，不得新增平行 Registry、Manager 或 VM。
4. **六领域参考 Package 验收**——以科研、生产、外交、政治、情报和战区六类独立 Package 验证通用能力，而不是把这些名词写进 Kernel；跨机制交互只经过公共 Contract。
5. **External Corpus 接入基础**——在纯 Dillen 能力验收通过后，完成 Normalized IR 容器、Importer / Mapping 执行分离、Projection Lock 与 Ruleset 身份接线，再开始 HOI3 正式移植。
6. **后续性能能力**——同相位 Worker Pool、1-vs-N 对拍、Native Executor `parallel_safe` 契约、更大 Package 图加载基线和粗粒度 CoW 优化均排在语义完整性之后；不得以性能优化替代语义门禁。

地图纵向切片的耐久性项目——14187 Entity 的 Save / Load、Migration 后续跑、长周期 Tick、多检查点 Replay、GUI 关闭/重建（含同进程 GL 资源销毁重建）和窗口 Host / 无头路径对拍——**已于 §4.4.10、§4.4.11 全部达成**，§4.4.4 的验收门禁不再有未达成项。地图自此进入**非阻塞维护清单**：它作为回归样本保留，不再排在通用 Kernel / Authoring 能力之前，也不产生新的产品 Demo。

**2026-09-14 地图 checkpoint 更正**：当前地图变更已在 2026-09-03 基础基线上形成独立 checkpoint。HOI3 quad-cache 的 land-coverage 解码已从通用 `adapter` 移入 `compatibility/hoi3/worldbuilder`，通用 emitter 只接收来源无关的逐像素 coverage；正式 `Dillen-Game` 地图夹具也已按 emitter 契约恢复。`dillen-map-renderer-windows-x64` Debug 完整构建成功，CTest 实测 **47/47**，HOI3 importer 定向编译通过。地图由此恢复为可回退的绿色基线；详情见 §4.4.12。

Capability ABI v2 的多 Operation、返回值和关联 ID 仍是可选增量；除非六领域参考机制证明 v1 无法表达必要的跨机制契约，否则不进入当前主线。

**在第 1—5 项通过前继续暂停**：

- HOI3 Importer 新语义切片；
- HOI3 Mapping Profile；
- HOI3 Runtime WorldBuilder；
- Oracle 横向逆向扩展；
- 以 HOI3 War / Diplomacy 直接代替纯 Dillen 参考 Package 验收；
- 在 Kernel 中添加 Research、Production、Diplomacy、Politics、Intelligence 或 Theater 专用类型、Query、Command、Effect 或 Setter。

### 3.19 工程化加固与代码修复

本节记录的工程化加固不改变任何 Kernel 边界、权威状态所有权、依赖方向或 Ruleset 语义；这些改动在各自落地时均通过当时的纯 Dillen 测试。当前工作区整体门禁状态必须以 §3.9 和 §4.1 顶部的最新实测为准。

**构建与工程基线**：

- MSVC 构建启用 `/W4 /permissive-`；`std::visit` + `if constexpr` visitor 尾部 `return` 的 C4702 误报以 `/wd4702` 定点关闭并注释说明。当前标准核心在此配置下 0 warning。
- `cmake/DillenTargets.cmake` 的非 MSVC（GCC / Clang）分支：`-Wall -Wextra -Wpedantic -Wno-missing-field-initializers`。最后一项是定点关闭，理由与 `/wd4702` 同类：本项目通行写法是只花括号初始化 POD 的前若干成员、其余交给值初始化（`MechanismReference{kind, type, value}`、各 `WorldCommand` 工厂等），标准保证省略项零初始化，正是这些调用点想要的；逐一写全会让"给结构体加一个成员"变成全仓改动。MSVC 不报此警告。
- **跨平台移植已完成并转为阻塞门禁（2026-08-30）**：本机 WSL Ubuntu 24.04 当时以 19 项清单实测，两个编译器均 **0 warning、19/19 probe 全绿**；当前 CMake 清单为 26 项，CI 的 GCC / Clang 分支会运行与 Windows 相同的 26 项门禁，本轮未在本机重复 Linux 实测。
  **本地预检与 CI 镜像的差异要说准**（2026-08-31 更正）：**编译器完全一致**——GCC 13.3.0 与 Clang 18.1.3，这是唯一可能改变字节的一层；**构建工具并不一致**——镜像是 CMake 3.31.6 / Ninja 1.13.2，本机是 3.28.3 / 1.11.1，两者只管编排、不进产物。此前本条写作"CMake 3.28 / Ninja 1.11 与镜像同代"，是错的。另需记住：本地预检**永远跑不到** `actions/checkout` 的 `sparse-checkout`，因此"构建是否引用了 `Project-Dillen/` 之外的文件"这类问题只有真实 CI 能发现。`.github/workflows/ci.yml` 的 Linux job 已移除 `continue-on-error`，与 Windows MSVC job 同为必过门禁。这条门禁的实质作用是防止 Package `content_digest` 再次跨平台漂移（见下条 `.gitattributes`）。
- `.github/workflows/ci.yml`：Windows MSVC 跑 `dillen-standalone-windows-x64` preset 的 configure / build / ctest；Linux 跑 gcc 与 clang 两个 matrix 分支的 Ninja Debug configure / build / ctest。两者均为阻塞门禁。
- 仓库卫生：新增 `.gitignore` / `.editorconfig`，停止跟踪约 1790 个构建产物、`.vs/` 与本地日志；新增 `Project-Dillen/README.md`、根 `CONTRIBUTING.md`。引擎子树（`Project-Dillen/`）以 MIT License 发布（`Project-Dillen/LICENSE`）。
- 新增 `architecture_guard_probe`（不链接任何引擎库，直接读源码）：遍历 8 个 Standalone 模块（kernel / world / runtime / persistence / parser / authoring / adapter / host）的每个 `.hpp` / `.cpp`，把每条带引号 `#include` 解析回所属模块，任一跨层依赖（超出该模块 CMake `PUBLIC_LINKS` 允许范围）或引用非 Standalone 子系统（`hoi3` / `oracle` / `compatibility` 路径 token）即以 `file:line` 失败。首次把"kernel 头文件不含 HOI3 类型""world 不反向 include runtime"从人工 grep 变成 CI 门禁，是 Demo 0.2（§4.2）架构诊断验收项的落地件。已用注入-回滚自测确认能捕获违规。

**正确性与健壮性修复**：

- 事务执行器调度事件时，`std::find_if` 结果先判 `end()`，找不到即拒绝事务，消除可能的迭代器越界解引用。
- Authoring 的 `Declare` / `Resolve` 与 `ValidateAndCompile` 一致，按 `CatalogDisposition::Active` 过滤 —— 落败的 Replace-Path 工件不再进入 Declare / Resolve。
- Declarative 程序中目标 Entity 无法解析的 `set_component_field`，在编译期与 `create_entity` / `spawn_mechanism` 一样硬失败，而非静默跳过。
- `schedule_event` 的 `delay == 0` 在加载期即拒绝（运行期必然被 `dueTick <= currentTick` 拒绝）。
- Save Codec 的 `String()` / `Raw()` 长度检查前置 `offset_ > limit_` 守卫，即使内部不变量被破坏也返回失败而非越界读。
- Runtime Compiler 编译 Spawn 时对 `FindLayout` 结果补 `nullptr` 检查，与 Definition / Entity-Component 路径一致。
- **（审核修复）`BuildCompileSelection` 依赖闭包只遍历 `algorithm->program.stages`**：Controlled Script `Transact` 里的 Capability / Entity / Spawn 引用不进闭包，可能不进 Frozen Catalog。已抽 `closeOverInstruction` lambda，同时遍历 `algorithm->script.stages`。
- **（审核修复）`invoke_capability` / `provides_capabilities` 的版本解析扫描整个 Contract Registry**：绕过 Package Lock，Kernel 编译不自封闭。`ResolveCapabilityVersion` 改为只在 `packageLock.Entries()[].providedCapabilities` 里选版本（镜像 `RuntimeCapabilityResolver::Resolve`）；提供契约的包 manifest 须 `provides = { capability = { name version } }` 声明。
- **（二轮审核修复）跨 Package 的契约版本串绑**：`ResolveCapabilityVersion` 在**全部**锁定包中取最高版本，而 Definition / Algorithm 没有 PackageId，无法判定归属——两个包分别提供 v1/v2 时，某个 Definition 可能绑定到另一个包声明的版本。新增 `RejectAmbiguousCapabilityProviders`：一个契约身份被一个以上锁定包提供即编译拒绝。
- **（二轮审核修复）行尾未固定导致 `content_digest` 跨平台不一致**：仓库无 `.gitattributes` 且 `core.autocrlf=true`，Git 存 LF、Windows 工作树是 CRLF。`content_digest` 是源文件**原始字节**的 SHA-256，所以同一个 commit 在 Windows 与 Linux 上会算出两个不同的摘要，其中一侧必然被判为篡改。（Linux CI job 标了 `continue-on-error`，一直掩盖着这个问题。）新增 `.gitattributes`，对全部 Dillen Authoring 扩展名与命令流 `.txt` 固定 `text eol=lf`，并把工作树里残留的 CRLF 源文件转为 LF、重算受影响的 Package 摘要。这不是风格问题，是确定性正确性问题。
- **（Demo 0.2 冻结加固）磁盘 variant tag 无保护**：`MechanismCommandOperation`（8 项）、`WorldCommandPayload`（11 项）、`WorldEventPayload`（18 项）三个 variant 的 `.index()` 被直接当作 tag 写入存档与 Fact Stream，但没有任何机制阻止重排。中间插入或重排即静默重写全部存档并移位全部 Replay Checksum。已加 `VariantAlternativeIndex` 与 36 条逐项 `static_assert` + 3 条 `variant_size_v` 断言；三个定义处加 `FROZEN ORDER` 注释。末尾追加仍合法，其余改动编译期即停。详见 §4.2。

**Stable Identity 层重构**：

- 21 个手写 ID / Slot 类型（各含 `struct` + `operator bool` + `== / != / <`）收敛为单个 `StrongId<Tag, Underlying, Empty>` 模板加 21 行 `using` 别名。类型仍是聚合体，`Id{}` / `Id{rawValue}` / `return {rawValue};` / 公开可变的 `.value` 全部不变。
- 21 条 `static_assert` 锁定每个 ID 的 `sizeof == 底层类型`、`alignof` 一致、trivially-copyable、standard-layout。
- 新增可选的 `std::hash<StrongId<…>>` 偏特化，不改动任何现有容器，仅为将来把热点有序查找替换为哈希查找解除障碍。
- 所有 `Stable*Id` 哈希函数、归一化规则与哈希域字符串一字未动；`mechanism_ids_probe` 以冻结的十六进制期望值锁定全部 17 个 `Stable*Id` 输出，`persistence_replay_probe` / `dillen_demo_1_0_probe` / `runtime_catalog_probe` 验证 Ruleset Fingerprint、存档字节与 Replay Checksum 逐字节不变。
- 新增 `mechanism_ids.natvis` 供 VS 调试器显示裸 ID 值。

新增一个 ID 类型现在是 1 行 `using` + 1 行 `static_assert`，不再需要修改多处 Kernel 样板。

**运行期共享层（9c）**：

- 新增 `runtime/bytecode_transaction.{hpp,cpp}` —— 从 Declarative VM 抽出 `EvaluateBytecodeConditions` 与 `EmitBytecodeTransaction`（全部 13 个字节码 opcode → World 命令）。Declarative VM 重写为循环调用这两个函数；Controlled Script VM 的新 `Transact` opcode 也调它们。两个后端的运行期行为从此不可能漂移。
- 从 `IsValidAlgorithmProgram` 抽出共享的 `IsValidAlgorithmInstruction`（`algorithm_program.hpp`），供 Declarative 与 Controlled Script 两个程序校验器复用。
- 编译期未做物理抽取：Controlled Script 的 `Transact` 下降用 `runtime_compiler.cpp` 内一个 `[&]` 捕获全部的 `lowerTransact` lambda，与 Declarative 下降镜像。这是刻意的——冻结前不对编译器最密的 ~350 行下降逻辑做整体搬运。运行期共享已消除行为漂移风险，编译期只可能在"先报哪条诊断"上无害地不同。
- 全部改动零 Save 格式变化、零既有测试回归；`declarative_algorithm_vm_probe` / `algorithm_runtime_probe` / `controlled_script_probe`（已扩展）与 `dillen_demo_1_0_probe` 逐字节一致。

### 3.20 Capability 调用 ABI 与性能现实检验

**Capability 级 fire-and-forget 闭环**：详见 §3.8（含"尚不是完整通用 ABI"的边界说明）。核心：跨机制交互从"按对方 Mechanism Type 名查询数量"改为"向契约的提供者（广播或定向单个）发一次版本协商过的单向调用"。落地面：

- Kernel：`AlgorithmInstructionKind::InvokeCapability` 与字节码 opcode；`InvokeCapabilityCommand`（`WorldCommandPayload` variant 与 Save Codec 索引 10，v5 加 `targetInstance` + `capabilityVersion`）；`CompiledMechanismDefinition.providedCapabilities`；`CapabilityProvisionDeclaration`（契约名 + `CapabilityVersionRange`）；`CapabilityDeliveryEventType()` 派生事件类型；`operandFromPayload`、`targetRoleName` / `targetRoleSlot`、`capabilityVersions` / `capabilityVersion` 字段；`ResolveCapabilityVersion` 区间内取最高。
- World：`WorldTransactionExecutor` 按稳定 Instance ID 顺序扇出——广播时命中 `provides_capabilities` 且版本相符者投递，定向时只投给 `targetInstance` 且未命中即 `Failure`；扇出循环在确定性 Executor 里，不在 VM 里。
- Runtime（9c，两个 VM 共享）：`runtime/bytecode_transaction.{hpp,cpp}` 的 `EmitBytecodeTransaction` + `EvaluateBytecodeConditions` 是全部 13 个字节码 opcode → World 命令的唯一实现，Declarative VM 与 Controlled Script VM（`Transact` 指令）都调它——含 `InvokeCapability`（`target_role` 角色 Slot 读取）、`from_payload` 操作数替换、字段读改写、生命周期门。共享 `IsValidAlgorithmInstruction`（`algorithm_program.hpp`）供两个校验器复用。
- Parser：`invoke_capability`（`capability delay priority payload target_role version`）、`capability_invoked` 条件（`ScheduledEventTypeEquals` 语法糖）、`provides_capabilities`（裸名或 `requirement` 范围块）、`from_payload = yes`；`script` 阶段的通用事务指令与带 `when` 的字段指令解析为 `Transact`。
- Compiler：`invoke_capability` 请求版本区间必须与组合 Ruleset 中某契约相交（否则编译诊断）、`delay` 为正、`target_role` 必须是调用方 Definition 的角色 Slot；`provides_capabilities` 解析为具体契约版本并入闭包。
- Save v5：`InvokeCapabilityCommand` 加两字段；投递仍复用既有 Scheduled Event 的 `type` 字段，Scheduled Event 存档格式本身不变；无 4→5 迁移器（无线上 v4 存档含该命令）。
- 历史 `dillen_demo_1_0` 工程夹具中的两个机制包已删除 `query_at_least { type = dillen.demo1.<对方> }`，改为 `dillen.demo1.market_pressure` 契约。契约现在住在**中立的 `dillen.demo1.contracts_package`**（`packages/contracts/`，首个走通完整 Authoring 管线的 `.dcapability`），聚落包与贸易包**各自依赖它、互不依赖** —— 提供者实现从此可被替换。

**性能现实检验（`scale_probe`）**：合成世界 N 个同类型机制实例 × M 个 Tick，每 Tick 每实例 `add_field counter 1`，验证 M Tick 后全部实例 counter 精确等于 M，并打印各阶段耗时。

**优化前基线（Debug）**：250×10 ≈ 3 s（246 ms/Tick）；400×20 ≈ 11 s（565 ms/Tick）；**2000×60 在 5 分钟内未跑完**。耗时随实例数**约二次增长**。

**优化后（2026-08-30，同机同构建）**：

| N（实例） | ms/Tick |
| --- | --- |
| 250 | 9.8 |
| 500 | 18.0 |
| 1000 | 34.9 |
| 2000 | 78 |
| 4000 | 154 |

**N 翻倍 → 耗时约翻倍，二次项已消除。** N=250 从 246 → 9.8 ms/Tick（**25×**）；**2000×60 从"5 分钟未跑完"变为 4.75 s**。

两处改动，收益比例与最初判断**不同**（原判断认为逐事务 Store 深拷贝是主因，实测不是）：

1. **分相位批量提交（`WorldTransactionBatch`）**：一个 Tick 相位只拷贝一次 6 个 Store、按稳定顺序把 N 条事务应用到同一份工作副本、相位末尾只发布一次快照。**实测贡献约 5.6× 常数因子，但不改变增长阶。**
2. **`DispatchEvent` 资格判定外提（真正的二次项）**：事件广播是 `for(event) for(instance) dispatch()`，而"该实例的算法有没有 Event 入口"的判断在**内层**。`CaptureAlgorithmEvents` 每条已提交事务产生一条事件，于是每 Tick 有 N 条事件 × N 个实例 = **N² 次 catalog 查找**——即使世界里根本没有任何 Event 阶段算法也照跑。把资格判定提到循环外、先构建一次广播目标列表后，N=1000 时该段从 **1353 ms → 0.3 ms**。快照顺序不变，故调用顺序与逐对过滤逐字节一致。

**提交语义验证**：批量路径是**乐观**的，只在"全相位干净"时生效——任一 invocation 失败、目标在相位中途被销毁/隔离、或任一事务被拒，立即**整批丢弃**（工作副本析构，权威世界从未被触碰、未消耗任何 Sequence、未发布任何事件、未修改任何 invocation 记录），退回原有逐事务路径重跑整个相位。因此失败路径行为与批量化之前**逐字节相同**。已保持不变的量：`world_.revision_`（进存档，按"每条产生变更的事务 +1"累加）、Command Sequence 取值与顺序、`world_.tick_`、事件顺序。唯一变化是相位内不再逐事务重发布 Query Snapshot（`publication` 不进存档，测试只断言其单调性）；相位内的"目标是否可用/已隔离"改为读批次工作副本，与原先逐事务重发布后的查询等价。空相位保持完全空操作（惰性建批，不拷贝、不发布）。

**验证**：Windows MSVC / Linux GCC / Linux Clang 三者 0 warning、19/19 全绿（当时的项数；当前清单为 26 项）；`persistence_replay_probe`、`dillen_demo_1_0_probe` 的存档字节与 Replay Checksum 不变。

**仍未做**：粗粒度 CoW（6 个 Store 各 `shared_ptr<const Data>` + 写时克隆）与同相位算法并行。二者现在都是**纯常数因子**优化，不再阻塞规模——每 Tick 的剩余成本已是线性的快照发布与 VM 执行。

**剩余的两项（现在都只是常数因子，不再阻塞规模）**：

1. **粗粒度 CoW**：6 个 Store 各自 `shared_ptr<const Data>` + 首次写时克隆（`use_count() > 1` 才 clone）。批次构造的那一次 O(世界大小) 拷贝变 O(1)；只写 `mechanisms` 的事务不再拷另外 5 个 Store。`RuntimePersistenceService` 的 friend 直连成员访问需改为走 `Data` 存取器。风险不低（≈150–200 处机械改写，每处读/写路径必须分清 `data_->` 与 `mut()`，错一处即破坏确定性），而收益现在只是常数因子——**建议放到契约冻结之后**，因为它不改变任何对外语义。
2. **同相位算法并行**：`DispatchTick/Create/Event/Command/Destroy` 对每个实例跑 VM（只读快照进、事务出，实例间无依赖）。用简单线程池 / `for_each(par)`，结果按 Instance ID 稳定排序后再串行应用——确定性由构造保证。设实例数阈值，低于阈值仍单线程。此项**会确立"Kernel 可使用工作线程"这条契约**，宜在冻结前定，即使实现延后。

---

## 4. 开发顺序与能力验收计划

### 4.0 路线重置（2026-09-03）

此前以 Demo 0.8 → Demo 1.0 → Demo 1.1 → External Corpus Demo 编号推进的计划自本次修订起**全部撤销**。原因是地图、窗口或内容数量无法证明 Kernel 已具备承载完整大战略语义的通用表达力；继续按产品 Demo 堆叠界面和玩法，会在 Algorithm 内 Scope / Trigger / Effect、静态定义和跨领域语义尚未成型时过早冻结错误接口。

以下历史成果继续有效，但不再产生后续版本编号：

| 历史成果 | 当前定位 | 状态 |
| --- | --- | --- |
| **Demo 0.2 — Kernel Contract Freeze** | Stable ID、冻结契约和架构门禁的历史基线 | **已封存**，标签 `demo-0.2-contract-freeze` |
| **Demo 0.5 — External Mechanism Vertical Slice** | 经济—科研—生产最小闭环的持续回归样本 | **已封存**，持续回归 |
| **地图 / Presentation 纵向切片（原 Demo 0.8）** | 地图导入、权威实体映射、窗口、输入、Presentation Compiler 与机制 UI 的基础设施验证 | **2026-09-03 基础已冻结**；2026-09-14 HOI3 表现 checkpoint 已恢复 47/47 绿色门禁 |
| **`dillen_demo_1_0` 工程夹具** | Kernel Verification Fixture，不是产品 Demo | **已完成**，保留历史目录名并持续回归 |

在通用 Gameplay 语言和六领域参考机制完成以前，不再设立新的产品 Demo 编号或目标日期。新的里程碑只按“能力是否完整、是否可由外部 Package 使用、是否通过确定性与持久化门禁”裁定。

### 4.1 当前唯一主线

当前严格按以下顺序推进：

1. **通用机制表达力审计**：分别设计科研、生产、外交、政治、情报和战区的外部机制模板草案，用它们发现 Kernel 的通用原语缺口；草案不得作为 Kernel 类型来源。
2. **静态定义前端（首个纵向闭环已完成）**：外部 Definition Schema、类型化字段、嵌套值/集合、枚举或符号、稳定引用、跨文件 Declare / Resolve / Validate、覆盖诊断、版本和冻结目录已经接通；下一步只补统一读取操作数、明确组合语义和规模化选择，不回退为游戏专用类型。
3. **现有 Algorithm DSL 归一化（首个兼容纵向切片已完成）**：现有 Read Operand、Condition、Transaction 与 Controlled Script 控制指令已经先进入带 Source Span、类型类别和基数形态的统一 Algorithm Semantic IR，再由 Runtime Compiler 下降；下一步继续完成绑定后的静态类型解析、Scope Context 和可组合 Predicate，不另起第二套语言实现。
4. **Algorithm 内 Scope 语义**：在同一 IR 中建立类型化当前上下文、命名角色、Relation / Component / Definition / Mechanism 遍历、集合选择、父子上下文和稳定排序；编译结果是 Context / Iterator Bytecode，不是独立 Scope Runtime。
5. **Algorithm 内 Trigger 语义**：在同一 IR 中建立无副作用谓词块、组合逻辑、比较、存在/全称/计数和确定性归约；所有读取来自同代际 Query Snapshot，编译结果由现有 Algorithm VM 执行。
6. **Algorithm 内 Effect 语义**：把现有局部事务指令提升为可组合的 Effect Block，只生成 Command / World Transaction / Event / Capability Invocation；禁止直接写 Store，禁止领域专用 Opcode，并与 Controlled Script 共享事务下降实现。
7. **统一编译、身份与故障收口**：固定 `Algorithm Source → AST → Semantic IR → Resolve → Validate → Slot/Stable ID Bytecode → Frozen Runtime Catalog`；补齐预算、Source Map、诊断、Package / Source Lock、Ruleset Fingerprint、Persistence、Migration 和 Replay 门禁。
8. **六领域参考 Package 验收**：科研、生产、外交、政治、情报和战区各自形成 Contract / Mechanism / Content 测试包，并通过跨机制契约、故障隔离、Save / Load、Migration、Replay 和更换 Root 验收。
9. **HOI3 移植准备**：完成独立 Importer ABI、Normalized Source IR、Mapping Profile Compiler、Projection Lock 和 Adapter Migration 的执行闭环。
10. **HOI3 正式移植**：按静态定义 → 历史与初始状态 → Scope / Trigger / Effect → Event / Decision → 机制与 Presentation 映射的顺序推进；HOI3 源语义不得反向成为 Kernel 业务类型。

第 1—8 项是 HOI3 正式移植的硬前置。某个 HOI3 文件“已经可以被词法解析”不等于 Dillen 已经具备承载其 Gameplay Meaning 的能力。地图纵向切片只作为冻结回归样本，不得阻塞或改变上述顺序。

**下列内容是已经完成的基础建设记录，不表示当前待执行队列**：

1. **Root Ruleset 收口（已完成）**：已移除全局不可替换 Core Ruleset 假设，完成显式 Root 选择、纯加法 Extension Composition、保护策略、确定性排序和 Fingerprint；后续 Override 只能在独立授权模型完成后增量加入。
2. **外部 Authoring 纵向管线（基础闭环已完成）**：Package Manifest、Capability Contract、Component Schema、Entity Definition、Relation Schema / Definition、Mechanism Template、Algorithm Descriptor、Mechanism Definition、Spawn、Root Ruleset 和 Extension Ruleset 已能从多个 Source Layer 进入 Registry；每层严格绑定唯一 Package，真实 Source 自动计算并验证 Package SHA-256 摘要，绑定 Package 身份的 Source Lock 已进入编译、Fingerprint 与持久化身份。只有组合 Root 的依赖闭包进入 Frozen Catalog。复杂值和面向作者的工具链作为后续增量能力补齐。
3. **通用 Query 完整化（已完成）**：已发布 Entity / Component / Relation / Mechanism 同代际不可变快照、稳定索引和跨发布代际安全句柄；增量快照属于后续性能优化，不再阻塞 Query 核心契约。
4. **可执行 Algorithm 后端（Declarative 与 Controlled Script 基础闭环已完成）**：外部 Declarative Program 已能编译 Query、字段、Scheduled Event 与 RNG 条件，以及 Entity / Component / Relation / Mechanism / Event / RNG 通用事务指令为 Definition 专属 Slot / Stable ID Bytecode，并由内建无循环 VM 生成 World Transaction；Controlled Script 已提供类型稳定的持久状态、跳转、条件、`yield/halt`、确定性切片抢占、内存配额和 Save / Replay 状态契约。Native 后端继续受显式 Executor Registry 与协作 Budget 约束。
5. **生命周期和 Fault 收口（已完成）**：Destroy、正数确定性指令预算、单实例权威 Fault 隔离、`isolate / pause / fail` 策略、显式恢复、引用保护和定向 Inbox 清理均已接入统一事务；墙钟阈值已从权威确定性结果中剥离，只产生 Invocation 诊断。Native C++ 回调不执行不安全的线程强杀，未来 Host Watchdog 或可抢占 Worker 也不得把墙钟结果回写为 Gameplay 状态。
6. **Persistence / Migration / Replay（已完成）**：已保存四类权威 Store、算法状态、Clock、RNG、Inbox、Queue、创建序号和稳定 Sequence；完成 Canonical Binary Codec、身份/版本拒绝、候选世界原子恢复、显式 Schema Migration、派生索引重建与固定 Command Log 的双次确定性回放。
7. **Standalone Host（已完成）**：已提供纯 Dillen `project-dillen` CLI、外部 Authoring Session 启动、Query 状态检查、即时/排队 Command、Tick 驱动、脚本化命令流和原子 Save / Load 文件闭环；窗口后端属于后续 Platform 增量，不再阻塞 Host 核心契约。
8. **Kernel 工程验证夹具（已完成；此前误称"纯 Dillen Demo 1.0"，见 §4.0）**：聚落增长与贸易周期两个外部机制包已通过 Package Lock 和真实 Source Lock 进入 Standalone；均衡/加速 Root 各自作为正式 Root Package，可在不重新编译引擎的情况下替换，并产生不同 Fingerprint、Spawn 组合和权威初始状态。独立 Probe 已固化 Query、Scheduled Event、RNG、Capability 契约调用、通用事务、Ruleset 闭包裁剪、Package 源摘要篡改拒绝、Save 恢复、双次 Replay、Source Lock 篡改拒绝与跨 Root 读档拒绝。
9. **Capability 级 fire-and-forget 闭环收口（见 §3.8 / §3.20）**：`provides_capabilities` + `invoke_capability` + `capability_invoked` + `from_payload` 让两个独立机制包仅通过契约交互。本轮补齐 **9a 定向单提供者**（`target_role` → 角色 Slot → 单实例投递）、**9b 显式版本协商**（加载期在 Package Lock 提供集内解析为具体版本；Save 4→5）、**9c Controlled Script 与 Declarative 在运行期 + 加载期闭包上等价**（`Transact` + 共享 `EmitBytecodeTransaction` + 共享 `IsValidAlgorithmInstruction`；`BuildCompileSelection` 遍历 script 阶段；无 Save 格式变化），并把 Demo 契约移入中立 `contracts_package` 使两个机制包互不依赖。**剩余**：通用多 Operation ABI（= Capability ABI v2，不阻塞 Demo 0.2，见 §3.8 / §4.2）。
10. **性能现实检验与运行时优化（主体已完成，见 §3.20）**：`scale_probe` 原测得 Tick 耗时随实例数二次增长（250×10 = 246 ms/Tick，2000×60 五分钟未跑完）。已实施**分相位批量提交**（`WorldTransactionBatch`，一个相位一次 Store 拷贝、一次快照发布，乐观路径失败即整批丢弃退回逐事务慢路径）与 **`DispatchEvent` 资格判定外提**（事件广播的 N² catalog 查找 → 一次目标列表构建，N=1000 时该段 1353 ms → 0.3 ms）。结果：**耗时随实例数线性**，250×10 = 9.8 ms/Tick（25×），2000×60 = 4.75 s。剩余粗粒度 CoW 与同相位并行只是常数因子。
11. **External Corpus 接入身份基础（已完成一部分）**：已用合成 Projection 固化 Corpus / Importer / IR / Mapping / Target / Generated Source 联合身份、篡改拒绝和唯一迁移链；在六领域参考 Package 验收后，仍须用合成 Corpus 完成 Importer / Mapping 执行分离与 Projection Lock 接线，随后才能恢复 HOI3 正式移植。

### 4.2 Demo 0.2：Kernel Contract Freeze

**目标日期：2026-09-30**

范围：

- Root Ruleset / Extension Ruleset 语义定稿；
- Kernel、World、Runtime、Parser Target 不依赖 HOI3 Adapter；
- World Transaction、Inbox、RNG、Scheduler 和 Snapshot 契约冻结；
- **线程契约冻结**（只有算法派发可并行，提交/标识分配/发布/RNG 推进永远单线程；见 §3.9）；
- **Capability 调用 ABI 冻结为 fire-and-forget v1**（见下方“冻结范围界定”）；
- 形成最小外部 Package Fixture；
- 架构诊断能够阻止非法依赖和缺失 Contract。

验收：

- `DILLEN_BUILD_HOI3_COMPATIBILITY=OFF` 时 Standalone 构建和核心测试通过；
- Kernel 公共头文件不包含 HOI3 类型；
- Root Ruleset 可以被另一份测试 Root Ruleset 替换；
- 同优先级 Command / Event 使用稳定 Sequence。

**当前状态（2026-08-31）：范围与验收全部满足，冻结动作已执行，标签 `demo-0.2-contract-freeze` 已打。**

（此前本节存在自相矛盾的表述——一处写"冻结暂缓到第 9、10 项收口后"，后文又写"交付物已完成"。那是分阶段推进过程中的中间态遗留，现统一为：**前置项已收口，冻结已生效**。）

范围七项逐条落实：Root/Extension 语义定稿见 §4.1 的已完成建设记录第 1 项；无 HOI3 依赖与架构诊断由 `architecture_guard_probe` 源码级门禁守住；最小外部 Package Fixture 见下文重新分类的工程验证夹具；World Transaction / Inbox / RNG / Scheduler / Snapshot 契约、线程契约、Capability fire-and-forget v1 三项冻结均已由下方“实际交付物”落为可执行门禁。当前 `dillen-standalone-windows-x64` Debug / Release 各 26/26，Linux gcc / clang 各 Debug / Release 配置为同一 26 项阻塞门禁；balanced/accelerated 可换 Root；稳定 Sequence 见 §4.1 的已完成建设记录第 6 项。当前工作区门禁状态以 §3.9 和 §4.1 顶部记录为准。

冻结所依赖的前置内容：

- **9a 定向单提供者 —— 已完成**：`InvokeCapabilityCommand` 加 `targetInstance`，`target_role` → 角色 Slot；`capability_invocation_probe` 有完整 e2e（两个 sink 提供同一契约，pump 角色绑定其一 → 只有被点名者收到；去掉 `target_role` 该用例即失败，判别力已验证）。
- **9b 显式版本协商 —— 已完成**：`capabilityVersion` 进命令与 Save Codec（4→5），编译期在 Package Lock 提供集内解析版本，并拒绝一个契约被多个包提供的歧义。
- **9c Controlled Script 等价 —— 已完成**：`Transact` 指令 + `runtime/bytecode_transaction.{hpp,cpp}` 共享运行期 + 共享 `IsValidAlgorithmInstruction` + `BuildCompileSelection` 遍历 script 阶段；无 Save 格式变化。
- **Demo 提供者解耦 —— 已完成**：中立 `dillen.demo1.contracts_package`（`demo/dillen_demo_1_0/packages/contracts/`）持有契约，聚落包与贸易包各自依赖它、互不依赖，提供者实现可替换。
- **§4.1 第 10 项 —— 主体已完成**：分相位批量提交 + `DispatchEvent` 资格外提，Tick 成本已从二次降为线性（§3.20）。提交语义变更已逐条验证：`revision` / Sequence / tick / 事件顺序不变，失败路径退回逐事务慢路径后逐字节相同，唯一变化是相位内不再逐事务重发布 Query Snapshot。
- **线程契约 —— 已定稿并已补齐结构（见 §3.9）**：只有算法派发可并行，提交 / 稳定标识分配 / 事件与快照发布 / RNG 推进永远单线程且按稳定 Instance ID 顺序。**契约随本次冻结生效，Worker Pool 实现延后**：实测派发仅占 Tick 的 ≈21%，完美并行上限 1.27×，因此实现顺序定为 **CoW → 并行**。
  **冻结后发现并已修正的两处问题**：（a）冻结当时契约描述的两相位槽位结构**并不存在**——六个 Dispatch 都在过滤循环里 `push_back`，执行顺序与槽位顺序焊死，根本无法并行；结构已于 2026-08-31 补齐，并由 `thread_contract_probe` 守住。（b）"所有算法派发都可并行"对 **Native Executor 不成立**——它是任意 `std::function`，`const` 不约束闭包捕获的共享可变状态；现已按后端分级：Declarative / Controlled Script 默认可并行，**Native 默认串行**，见 §3.9 的分级表。

**冻结范围界定 —— Capability 调用 ABI 冻结的是 fire-and-forget v1**：

本次冻结的 Capability 语义是**单向、单 Operation、无返回值、无关联 ID**的一次性调用，具体为：`provides_capabilities` 声明 + `invoke_capability`（`capability delay priority payload [target_role] [version]`）+ 加载期版本协商 + 广播/定向投递 + `capability_invoked` / `from_payload` 接收，以及 `InvokeCapabilityCommand` 在 Save v5 中的布局。**这一层就此定稿。**

`RuntimeCapabilityContract::operations` 字段虽已存在并受注册期校验，但未接入调用指令、World 命令或投递路由，**不属于本次冻结范围**。将来的多 Operation / 返回值 / 关联 ID 属于 **Capability ABI v2**，必须以纯加法方式引入（新指令或新命令 tag + Save 版本升级），不得改变 v1 的语义或既有存档布局。冻结 v1 不阻塞 Demo 0.2 —— 它冻的是一个已经端到端验证、已在 Kernel 工程验证夹具中承载跨包交互的完整闭环。**但要说清楚：夹具里的跨包交互是刻意最小化的。v1 是否够表达真实玩法纵深，要到 Demo 0.5 才有答案**（§4.3）。

**结论：冻结前置条件已全部满足。** World Transaction / Inbox / RNG / Scheduler / Snapshot、线程契约、Capability fire-and-forget v1 均可即刻冻结。剩余的粗粒度 CoW 与同相位并行都是**不改对外语义的内部优化**，不得作为冻结阻塞项；它们在冻结后实施时，验收标准是存档字节与 Replay Checksum 逐字节不变。

**冻结后的变更规则**：上述契约的任何语义变更一律走**纯加法**（新指令 / 新命令 tag / 新 Save 版本），不得改变已冻结语义或既有存档布局；需要破坏性变更时，先修订本节并记录理由。

**冻结动作的实际交付物**：Demo 0.2 不是"再做一个 Demo"——它门禁的**能力**内容已由 Kernel 工程验证夹具完成（§4.0）。它的交付物是**让"冻结"从备忘录里的一句话变成可执行的门禁**。

**（1）磁盘 variant tag 钉死 —— 已完成（2026-08-30）**。发现的隐患：`runtime_save_codec.cpp` 在三处将 `variant.index()` 直接当作磁盘 / 字节流 tag 写出，而这三个 variant **没有任何保护**：

| Variant | 备选项数 | 用途 |
| --- | --- | --- |
| `kernel::MechanismCommandOperation` | 8 | 存档中的 Mechanism 操作 tag |
| `kernel::WorldCommandPayload` | 12 | 存档中的 World 命令 tag；v6 在末尾追加 `EntityDestroyCommand` tag 11 |
| `kernel::WorldEventPayload` | 20 | Fact Stream tag（**即确定性 Replay Checksum 的输入**）；末尾追加 Entity / Component 销毁审计事件 |

在其中任一个 variant 的**中间插入或重排**备选项，会静默重写所有已有存档并移位所有 Replay Checksum——既不编译失败，现有测试也不一定能发现。`WorldEventPayload` 尤其隐蔽：这些字节**从不被读回**，但它们是 Replay Checksum 的输入。

已在 `runtime_save_codec.cpp` 内加入 `VariantAlternativeIndex` 辅助模板与 **40 条 `static_assert`**（每个备选项一条），再加三条 `std::variant_size_v` 断言捕获“新增了备选项却未钉位”。末尾追加仍然合法（只需补一条断言），其余改动一律在编译期停下。三个 variant 定义处各加了 `FROZEN ORDER` 注释，使约束在**编辑现场**即可见。

已做两组注入-回滚验证：交换两个备选项 → 精确点名两条失败；中间插入一个新备选项 → 点亮全部下游 6 条加 `gained an alternative`。MSVC / GCC / Clang 三平台 0 warning、19/19 全绿（当时的项数；当前清单为 26 项）。

**（2）黄金存档字节 —— 已完成（2026-08-30）**。上一项钉的是 tag 序号，这一项钉的是**字段顺序与编码**。均在 `persistence_replay_probe`：

- **规范世界黄金值**：存档 688 字节 / 校验和 `2224692708429368526`，回放 `finalStateChecksum` `1336056407878324621`、`factStreamChecksum` `14511951199989717232`。本轮校验和变化来自 Save v6 身份头；Fact Stream 未改变。该世界含 Entity / Component / Relation / Mechanism / RNG Stream / Scheduled Event / 队列命令。
- **命令编码黄金值**（`CheckFrozenCommandEncoding()`）：手工构造一个 Save Image，其命令队列含**全部 12 种 `WorldCommandPayload` 备选项 + 全部 8 种 `MechanismCommandOperation` 备选项**（1 种在第一条事务里，其余 7 种在第二条），锁定 548 字节 / 校验和 `9075901622184259983`。
  **`add_field` 的语义已固定为增量**（2026-09-01）：`AddFieldComputed` / `AddIntegerConstant` /
  `AddDecimalConstant` 三个操作码一律发 `MechanismAddFieldOperation`，命令里只带 delta，
  由 Executor 对**已提交值**做读改写。`SetField` 仍是绝对写。这条区别不是优化而是正确性——
  绝对值是对 Dispatch 期快照算的，只要同一 Phase 有两个以上调用写同一字段就会丢更新。
  存档里因此会出现内层 tag 7；旧存档不含该 tag，读侧不受影响。

  **追加备选项必须同时在这里追加一条命令**：2026-09-01 追加 `AddField`（内层 tag 7）时，整套 26 个测试在黄金值一字未动的情况下全绿——因为黄金根本没编码过这个 tag。冻结面在新功能处开洞，与 2026-08-31 那次 `-Wswitch` 暴露的是同一类错误：**没有被构造过的备选项等于没有被冻结**。
  **覆盖范围（2026-08-31 补齐，2026-09-15 扩至 20 项）**：20 个备选项的**编码**由黄金字节数与校验和覆盖，**全部 20 个 tag 也已逐项往返对位**——外层 12 个 `WorldCommandPayload` 走 `commandQueue[0]`，内层 8 个 `MechanismCommandOperation` 走 `SetField`（第一条事务外层 tag 5）加 `commandQueue[1]` 的其余七个。
  此前内层只校验数量，"读写两侧同步漂移但字节数不变"这一类错误必然放行。补齐后用注入验证：读侧对调内层 tag 4/5（`ClearAlgorithmFault` 与 `Destroy`，两者均无载荷，故编码字节数与全部外层 tag 不变），被精确捕获。
- **这一条是被验证逼出来的**：最初只做了规范世界黄金值，注入"交换 `RngStreamAdvanceCommand` 两个相邻 U64 字段写出"后**没有被捕获**——因为那个世界的持久化命令队列里只有一种命令，`WriteWorldCommand` 的绝大多数分支从未被序列化。补上命令编码黄金值后重注入，即被捕获（字节数相同、**校验和不同** —— 两个指标都必要）。
- **跨平台**：上述全部黄金值在 Windows MSVC、Linux GCC、Linux Clang 上**逐位相同**，所以失配一定是真格式变更而非平台差异。失败信息直接写明"意外就修代码，有意就升版本+写迁移"。

**（3）已冻结契约面清单 —— 已完成（2026-08-30，2026-08-31 扩充）**：`Project-Dillen/FROZEN_CONTRACTS.md` 按存档与回放格式 / 稳定身份 / Capability ABI v1 / 线程契约 / 模块分层 / Authoring DSL 六类列出冻结项，**每一项标明由什么守卫**。第 0 节写明变更规则（纯加法允许；破坏性变更需升版本 + 迁移 + 修订 §4.2 + 更新黄金值；禁止为了让构建变绿而重置黄金值）。多步 Migration 夹具已经补齐；当前仍无守卫的主要缺口是并行执行尚未实现，因此没有 1-vs-N 线程安全对拍，以及黄金值仍可能被人为重置、只能依靠评审纪律。Authoring DSL 的 Parse / Resolve / Compile / Diagnostic 四面黄金锁定已经闭合；`CONTRIBUTING.md` 已指向该文件。

### 4.3 Demo 0.5：External Mechanism Vertical Slice（**已封存 2026-09-01**，持续回归）

**目标日期：2026-11-15 ｜ 实际封存：2026-09-01**

**封存结论**：经五轮审查（其中四轮由用户提出）后冻结。封存时的可观察结果：

| 项 | 值 |
| --- | --- |
| Package / Source / 实例 / Tick | 5 / 29 / 13 / 12 |
| `balance` / `report_count` | 1165.0 / 56 |
| `progress` / `goods_output` / `reports_sent` | 75.0 / 18.0 / 8 |
| `treasury.money`（实体侧） | 等于 `balance` |
| `treasury_seen`（跨机制读） | 1154.0（滞后一 Tick，快照语义） |
| Windows x64 测试 | Debug 26/26、Release 26/26 |
| Parse / Resolve / Compile 黄金 | 3912、3137、2582 字节 |
| 诊断码 / 端到端触发 | 100 / 12 |

**门禁清单**（全部在 `demo_0_5_vertical_slice_probe` 内，除非另注）：
双运行 Fingerprint / Save / Replay Checksum 一致；经济包替换；技术包删除；
缺包拒绝；非法 Package 角色拒绝；**Mechanism Package 硬编码 Content 实体拒绝**；
Source 篡改拒绝；跨 Package 读档拒绝；存档恢复字节稳定；
**连续运行 vs 存档续跑 Tick 20 逐字节对拍**；全部实例逐一取值一致（8 生产 + 4 研究）。

**封存时仍开放、且已知的**：运行期角色重绑定（`SetRole`，有意不加，见 C2）；
Worker Pool 与 1-vs-N 对拍（当前能力主线完成后的独立性能阶段）；`-Werror`（构建问题，非架构问题，已搁置）。

上面那些**引擎能力**已由 Kernel 工程验证夹具证明（§4.0），不再是本阶段的门禁。Demo 0.5 的门禁改为：**用真实玩法纵深压这些能力，看它们在哪里先断。**

范围 —— 经济 / 科研 / 生产纵向切片，落在 `Dillen-Game/`：

- 三个领域各自成 **Mechanism Package**，交互一律经 **Contract Package**（§1.2.2），彼此不得直接依赖；
- 真实 **Content Package**：国家、省份、建筑等具体 Definition 与初始数据，而非程序化夹具；
- 领域内机制数与实例数达到能暴露组合复杂度的规模，不再是"两个刻意最小化的机制"。

验收 —— 前四条沿用（换包、删包、非法 Package 拒绝、Checksum 一致），并新增两条**真正未知的问题**：

- **Capability fire-and-forget v1 是否够用**：正式切片已经证明 v1 足以表达“生产报告 → 经济拨款 → 科研解锁 → 生产增益”的定向单提供者反馈链。同 Tick 多发送者对同一接收实例做读改写的丢失更新问题**已于 2026-09-01 闭合**（见下方“多发送者汇聚”）。v1 ABI 本身继续冻结，返回值与关联 ID 仍留待 ABI v2 纯加法引入（§4.2）。
- **加载期成本**：正式切片为 5 个 Package / 29 个 Source Artifact，探针对 Parse → Resolve → Compile → Freeze 设置 30 秒硬门禁并输出实测微秒值；这建立了最小正式基线，但更大规模 Package 图仍需独立基准。

**正式验收结果（2026-08-31）**：`Dillen-Game/` 已成为唯一内容真相源；一个 Contract Package、三个 Mechanism Package 和一个 Content Package 共生成 13 个机制实例并运行 12 Tick。`demo_0_5_vertical_slice_probe` 已覆盖双运行 Fingerprint / Save / Replay Checksum 一致、经济包替换、技术包删除、非法 Package 角色拒绝、Package / Source Lock、Source 篡改拒绝、存档恢复和跨 Package 读档拒绝。旧 `tests/fixtures/dillen_demo_0_5` 已删除，避免正式内容与测试夹具分叉。

**第二轮审查修复（2026-09-01，由用户审查提出）**：

1. **多发送者汇聚不是原子累加（最严重）**。`AddFieldComputed` 在 VM 里先用 Dispatch 期快照算出绝对值，
   再发一条普通 `SetField`。八个生产站点同 Tick 向同一个预算实例报告时，八条命令读到同一个陈旧基数、
   算出同一个 `base + x`，最后一条覆盖前七条——**八份报告只落地一份**。修复方式是向
   `MechanismCommandOperation` **末尾追加** `MechanismAddFieldOperation { field, delta }`（内层 tag 7，
   纯加法，旧存档不含该 tag），命令只携带增量，由 Executor 对**已提交值**做读改写；VM 本地 `values[]`
   仍取绝对结果，好让同一程序后续指令看到。修复前 `report_count = 6 / balance = 240`，
   修复后 `48 / 996`——与用户手算一致。
2. **探针只验证第一个实例**。`FindField()` 固定读序号 0，八个生产站点和四个研究项目各只有一个被看过。
   新增 `UniformField()`：读**该 Definition 的全部实例**，同时断言实例数与逐实例取值一致。
3. **正式内容未全部参与 Gameplay**。`treasury.money` / `treasury.science` 只在 `.dentity` 里躺着。
   现已接入：预算机制 `create` 期把 `capital → treasury.money` 读作起始国库（25.0）；
   研究机制新增 `tick` 入口，把 `sponsor → treasury.science` 当作每 Tick 基础科研点。
   顺带证明了整数 Component 字段可直接汇入 decimal 机制字段。
4. **缺少连续运行对拍**。原有检查只做“存档 → 读档 → 再存档，字节相同”，这是**编解码**的性质，
   不是**模拟**的性质。新增 `CheckSaveResumeEquivalence()`：同一份内容跑两遍 Tick 1–20，一遍直通，
   一遍在 Tick 12 存档后**载入全新 Session** 再跑 13–20，要求 Tick 20 的存档逐字节相同。
   判别力已用注入验证：让 Capture 丢弃在途 Scheduled Event，旧检查**全程放行**，新门禁精确捕获，
   且两份存档**字节数完全相同**（5894），只有校验和不同——又一次说明字节数单独作断言没有意义。
5. 文档数字对齐：诊断码正文 96 → **97**（与表格一致）。

**C1：计算式 `set_component_field`（2026-09-01）**

上一条的 treasury 接线撞出来的：**机制能读实体 Component，但只能往回写字面量**。
解析器那行是 `scalarValue("value", output.operand)`，且只有 `SetComponentFieldConstant`
一个操作码。后果是国库可以被读成收入，但**永远不会被花掉**——读写单向，任何真实经济都会立刻卡住。

补法（纯加法，不动存档格式）：

- `AlgorithmInstructionKind` 与 `AlgorithmBytecodeOpcode` 各**末尾追加** `SetComponentFieldComputed`；
- `set_component_field` 接受 `left` / `op` / `right`，与 `value` 互斥，语法与 `set_field` 完全一致；
- **两条下降路径都要改**：`lowerTransact`（受控脚本）在 1434 起，声明式后端在 2347 起，是两份独立代码——
  这正是 2026-08-31 `-Wswitch` 那次的教训，不能只改一份；
- 实体可达性分析也要认新种类，否则 Package 能写进它没声明的 Entity；
- 复用已有的 `ComponentSetFieldCommand`，**World 命令与存档格式一个字节都不动**。

一个设计选择值得记：`AlgorithmBytecodeInstruction` 新增了 `componentFieldKind`。计算式写机制字段时，
VM 能从实例自己的值里读出目标类型；但 Component 在另一个对象上，VM 去找它还得在 Component 缺失时猜。
编译期为了分配 Slot 本来就解析过 layout，所以把 kind 记在指令里，VM 按事实量化而不是按观察。

**加法性机器证明**：操作码已编入但 fixture 未使用时，Compile 黄金**保持 2462 纹丝不动**；
fixture 加上新构造后才移到 2509。这是这条黄金存在的意义。

**判别力验证（两处，都注入过）**：

1. 正式内容里预算每 Tick 把 balance 写回 `treasury.money`。把这条写回删掉后，机制侧全部数字
   **依旧正确**（1165 / 56 / 75）——因为预算只在 create 期读一次国库——只有新加的
   `result.treasuryMoney == result.balance` 断言把它抓住。没有这条断言，整个 C1
   可以静默失效而 26 个测试全绿。
2. `dsl_read_operand_probe` 覆盖**整数目的地**（Demo 那条写的是 decimal，两条量化路径分开）：
   fixture 每 Tick 把 `progress * 3` 写进 outpost 的 `stock.ore`，四 Tick 后应为 12。
   把 VM 整数分支改成 `stored + 1` 后被精确捕获。
   写的是 outpost 而不是 capital：`home` 角色绑的是 capital，写它的 `ore`
   会反馈进下一 Tick 的 `output`，把一条写路径断言变成耦合断言。

**受控脚本后端也已断言**：`controlled_script_probe` 现在要求计算式 `set_component_field`
在 Script 阶段解析成 `Transact` 并带上正确的二元算子。上一轮 `-Wswitch`
的教训就是这条路径可以整个没接而声明式一切正常——平价只有被断言才是真的。

**顺带补齐的文档缺口**：`DILLEN_AUTHORING.md` 此前**从未记载读路径语法**——
`left` / `op` / `right`、四个根、`relation` 一跳、五个归约、六个二元算子、定点算术规则，
以及“`add_field` 计算形式提交增量而 `set_component_field` 提交绝对值”的理由，
全部是内容作者写 Package 时必须知道但文档里查不到的。已补成独立一节。

**C2：`mechanism_instance` 角色槽的写入路径（2026-09-01）**

此前记录说"写入侧三条路全封死"。实际去做才发现，**真正封死的只有一条**：

| 记录的封死路 | 实情 |
| --- | --- |
| `.ddefinition` 的 `roles` 只支持 Entity | **正确，且应当如此**。Definition 写就时实例不存在，Entity 的稳定 ID 却能由 `(entity_type, definition)` 直接导出 |
| `.dspawn` 根本没有 `roles` 键 | **这才是唯一的缺口**。`MechanismSpawnDefinition::initialRoles`、注册期 `RoleBindingsValid`、编译器下降、实例创建时的 `instance.roles = spawn->initialRoles` 全都已经在了，只差解析器读那一个键 |
| `MechanismCommandOperation` 没有 SetRole | **有意不加**，理由见下 |

补法：抽出共享的 `ParseRoleBindings`，Definition 与 Spawn 共用，只差一个
`allowMechanismInstance` 开关。Spawn 侧新增 `mechanism_instance = { mechanism definition ordinal }`
目标形式——`ordinal` 可省略默认 0——解析成 `StableMechanismInstanceId(StableMechanismDefinitionId(type, definition), ordinal)`，
`reference.type` 取 Mechanism Type 域的哈希，与 `ParseReferenceType` 对 `reference_type` 的解释一致。

**一处引擎行为必须改**：Schema 里 `reference_kind = mechanism_instance` 且 `minimum_count >= 1`
的角色槽，会让 **Definition 注册直接失败**——因为 Definition 层无法满足它。
把这一类槽的最小数量检查从 Definition 注册移到 Spawn 注册。**约束没有放松**：
Spawn 注册本来就把 Definition 与 Spawn 的绑定合并后再逐个校验 Schema 角色，
删掉 `.dspawn` 里的绑定后加载期立刻拒绝（注入验证过）。区别只是检查发生在
唯一能满足它的地方，而不是必然失败的地方。

**正式内容验证**：生产站点新增指向预算实例的 `treasury` 角色槽，
`invoke_capability` 从广播改为 `target_role = treasury` 定向，
并新增 `treasury_seen` 字段读取预算的 `balance`——走的是
`AlgorithmReadTerminal::MechanismField`，**这条读终端在角色槽可写之前内容根本无法触达**。
`treasury_seen = 1154` 而最终 `balance = 1165`，差一轮：生产 Tick 读的是派发期快照，
看到的是最后一 Tick 开始时的余额。这个滞后本身就是快照语义的证据。

**判别力，两处注入**：

1. 删掉 `.dspawn` 的绑定 → **加载期**被 Spawn 注册拒绝（`spawn_rejected`）。
2. 绑定存在但 `ordinal = 1`（该实例不存在）→ **运行期第一 Tick** 就 Fault，
   报 `read path target Mechanism field is missing`，不是静默读空。

**`SetRole` 运行期操作：有意不加，理由与 `cancel_event` 完全相同。**

运行期 Spawn 的序号来自 `nextOrdinalByDefinition` 这个递增计数器，
所以算法**无法知道自己刚刚创建的实例的 ID**。读路径产出的是用于算术的数值标量，
没有任何操作数来源能产出一个 Mechanism Instance 引用。因此一条 DSL 的 `set_role`
只能写字面 `(definition, ordinal)`——那与 `.dspawn` 的静态绑定表达力完全相同，只是发生得晚一点。

代价却不对称：`MechanismCommandOperation` 是**冻结的磁盘 tag**，追加了就永远不能删。
为一个只能用错的构造钉一个永久 tag，比留着可见的缺口更糟。
等 Capability ABI v2 的返回值或某种"引用型操作数来源"落地、能表达
"我刚生成的那个实例"之后再补——那时它才有正确用法。

**第三轮审查修复（2026-09-01，由用户审查提出）——Demo 0.5 封存前的最后一批**

**1. 隐藏的跨包耦合（最严重，且是我在 C1 里亲手引入的）**

C1 那条写回把 Content 实体名直接写进了 Mechanism Package 的算法：

```
# Dillen-Game/economy/demo_0_5/algorithms/budget.dalgorithm，错误写法
set_component_field = {
    owner_entity_type = dillen.demo05.country
    owner_definition  = dillen.demo05.alvara     # ← Content 的名字
    ...
}
```

而 `economy.dpackage` 只声明依赖 Contract 包。**这是一个包没有声明、也不可能声明的依赖**——
一个隐藏耦合，直接违背"不硬编码机制、实体等游戏要素"这条核心设计目标。
更糟的是：当时 26 个测试全绿，换包门禁也过了。**可替换 Package 这个承诺当时是假的**。

两半修复：

- **按角色寻址**。`set_component_field` 新增 `role = <槽名>` 形式，与
  `owner_entity_type` / `owner_definition` 互斥。实体在运行期从角色槽取，Content 负责绑定，
  机制只认识槽名。追加两个操作码 `SetComponentFieldByRoleConstant` /
  `SetComponentFieldByRoleComputed`（末尾追加，字面量形式一字未动，Compile 黄金保持 2509）。
  编译期校验该槽的 `reference_kind` 必须是 Entity——机制实例没有 Component，
  否则每次调用都会在运行期失败。运行期一个绑定目标发一条命令：槽可以合法地绑多个实体，
  只写第一个是静默的部分写入。
- **加载期边界检查**。新增 `dillen.authoring.package_entity_reference_violation`：
  **Mechanism Package 的算法不得点名具体 Entity Definition**——覆盖 `create_entity`、
  `set_component_field` 的 owner 形式、`add_relation` 的端点，声明式与受控脚本两条路径都查。
  规则的依据很直接：Mechanism 包只能依赖 Contract 包，而 Contract 包声明 Schema 不声明实体，
  所以出现在机制算法里的实体名**必然**是一个没有声明依赖的名字。

  判别力已验证：把硬编码改回去，检查在**摘要门禁之前**就报错并指名文件与构造。

  改成按角色寻址后 Demo 数字**完全不变**（1165 / 56 / 1154），说明两种寻址等价，
  换掉的只是耦合。

**2. 整数增量被限制到定点范围**

`MechanismAddFieldOperation` 对整数字段也走 `IntegerToInternal()`。内部标度是 10⁴，
该函数必须拒绝超过 ±9.2e14 的值否则放大后溢出——于是一个完整 int64 字段的可加范围
被压到约万分之一，合法的大整数加法被当作溢出拒绝。这是 C1 一并引入的回归。
改为**带检查的 int64 直接相加**：小数需要标度，整数从来不需要。

**3. 定点边界的未定义行为**

`FixedSubtract` 先 `-right` 再交给 `FixedAdd`；`FixedMultiply` / `FixedDivide`
先取绝对值再检查 `== kMin`。取负 `kMin` 没有可表示结果，是 UB——
**而且恰好发生在那个本该阻止溢出的检查的路上**。Sanitizer 会 trap，
优化器有权假定它不会发生并删掉检查。

`DivideRounded` 里还有第三处：舍入判定用 `-denominator`，而 `FixedDivide`
可以把 kMin 直接传进来。改用无符号幅值，并把 `2*|r| >= |d|` 重排成
`|r| >= |d| - |r|`（`|r| < |d|` 保证不会下溢），比较变成全域可用，
顺带去掉原先那段 `kMax/2` 特判。

减法改为直接检查而不是取负后转发。这里有个陷阱：**"凡 kMin 一律拒绝"会把正确答案变成错误**——
`kMin - kMin` 是 0，`-1 - kMax` 恰好是 kMin，两者都可表示。
我第一版极值测试就写错了这两条期望，是代码对、测试错。

新增 `CheckExtremes()` 极值向量：三个运算在 kMin / kMax 边界上的行为，
包括那两条"可表示、不得拒绝"的。

**4. 角色约束的 API 缺口**

- `MechanismInstanceStore::CreateFromDefinition()` 在产品代码里**一个调用点都没有**，
  只有测试用；但它是公开的，且不检查必填角色。Definition 注册故意允许机制实例角色为空
  （由 Spawn 注册兜底），于是这条路径能造出必填角色为空的活实例，
  之后每一次读路径与定向调用都会 Fault。补上同样的检查，新增
  `RoleBindingMissing` / `LayoutMissing` 两个结果。
- 重复角色名被 `emplace` 静默丢弃：作者在文件里看得见自己的绑定，引擎却从不应用它。
  改为报 `dillen.authoring.role_binding_duplicate`。

**5. 权威文档过期表述**：`FROZEN_CONTRACTS.md` 仍称机制角色不可绑定、仍写 18 个 tag；
备忘录 §3.19 仍称多发送者累加未实现，与 §4.3 自相矛盾。均已更正。
诊断码 97 → **100**（本轮新增 `component_owner_ambiguous`、
`package_entity_reference_violation`、`role_binding_duplicate`）。

**这一轮最值得记住的一条**：#1 不是能力缺失，是**我做 C1 时为了让内容跑起来而走的近路**，
而且它通过了当时全部 26 个测试。架构约束如果没有加载期检查，
就只是文档里的一句话——补上检查之前，"Mechanism Package 可替换"是无法验证的承诺。

**第四轮审查修复（2026-09-01）——上一轮修复自身的缺口**

上一轮修 #1 时新加的按角色寻址写入，自己带进来三个洞。这一轮全部是"修复的修复"。

**1. 多目标写入不消耗预算**

我写了注释说"一个绑定发一条命令，只写第一个是静默的部分写入"，却没为额外目标计费。
指令预算是**一次算法调用能提交多少工作的唯一上界**，一个角色绑一百个实体就能让
一条计费指令发出一百条命令。改为与 `cancel_events`、与聚合读路径同规则：
`bound.size() - 1`。

**2. Component 版本歧义**

`selection.components` 是 `set<pair<ComponentTypeId, version>>`——同一类型**可以**选入两个版本，
而实体各自声明 `schema_version`。Slot 按 (type, version) 的字段名排序分配，
所以两个版本下 slot 3 是两个不同字段。而按角色寻址的指令**带不了版本**：
它要写的实体到运行期才知道。在两个版本共存时，这条指令不是"未校验"，是**无解**。

裁定按项目对 Capability 提供者的既有立场：**拒绝歧义，而不是用一条谁也看不见的规则去消解它**。
编译期新增 `ComponentSchemaVersionAmbiguous`——一份组合 Ruleset 中每个 Component 类型只允许一个版本。
`AlgorithmBytecodeInstruction` 里也写清了为什么这对 (type, slot) 是充分的：
不是靠运气，是靠这条加载期规则。

这条规则**故意从严**。以后要放宽成"每实体版本"可以，反过来收紧则不行——
一旦有内容依赖了宽松语义就再也收不回来了。

**3. 回归门禁不足**

角色常量写入、多目标写入、预算耗尽三条运行期路径**一个测试都没有**；
新增的三个诊断码也只进了字符串清单，从未被真正触发过。

- `declarative_algorithm_vm_probe` 新增一组:角色槽绑三个实体，断言发出三条命令、
  三条各自指向正确实体、预算恰好消耗 3 个单位；预算给 2 时必须失败而不是少写几个实体；
  槽为空时必须 Fault 而不是空操作。两处注入验证过（去掉计费 → 消耗读到 1；
  只写 `bound.front()` → "did not reach every bound Entity"）。
- `authoring_diagnostic_contract_probe` 端到端触发从 9 条增至 **12** 条，
  新增 `component_owner_ambiguous`（两种写法：一个都不给 / 两个都给）
  与 `role_binding_duplicate`。探针原先只会用算法解析器，现按根关键字分派，
  否则 Spawn 用例会先在根关键字上失败、永远到不了被测诊断。
- `package_entity_reference_violation` 做成**常驻门禁** `RejectHardCodedContentEntity()`：
  复制 economy 包，把写回从按角色改回点名实体，要求加载被拒。
  这条不能只做一次性注入——它拦的那个违规是**手写进仓库并通过了当时全部测试的**。

  写这条门禁时踩了一个坑值得记：最初用 `text.find("role = capital")` 定位，
  结果命中的是 `create` 段里那条**读**路径，改写后产生的是语法错误而不是边界违规——
  一个伪装成失败的假通过。改为先定位 `set_component_field` 再向后找。

**4. 文档矛盾**：§3.19 第 20 条仍称多发送者写入会丢失更新，与 §4.3 冲突。已更正。

**这一轮的教训**：#1 到 #3 全部是上一轮修复引入的。一个为解耦而加的新寻址方式，
带来了新的预算面、新的版本解析面和新的运行期分支，而我只测了正式内容用到的那一条路径。
**修复本身也是新代码，也要按新代码来验。**

**第五轮审查修复（2026-09-01）——冻结前的最后一批**

**1. 角色写入未进入 Compile 黄金夹具**

编码器支持两个按角色寻址的操作码，夹具却只构造了具名 Entity 写入。
**这正是我自己在上面写下的那条规则**——"没有被构造过的备选项等于没有被冻结"——
而我在同一份文档里第三次犯了它（前两次是 `AddField` 的内层 tag 7、
`SetComponentFieldComputed`）。

夹具补上两条按角色写入（常量形式与计算形式），黄金从 2509 移到 **2582** 字节。
判别力已验证：把编码器里的 `targetRoleSlot` 故意写偏一位，
**字节数不变（2582）、校验和移动**——正是只有校验和能抓的那一类。

**这条规则显然靠记性是守不住的。**它已经写进 §4.2 命令编码黄金值条目，
但对 Compile 黄金同样成立：`EncodeInstruction` 每加一个 `case`，
`coverage.dalgorithm` 必须同时加一条构造它的指令。

**2. 补两个缺失的拒绝测试**（`runtime_catalog_probe`）

- `RejectsTwoComponentVersions()`：同一 Component 类型注册 v1 与 v2，
  v2 多一个**排序在 `amount` 之前**的字段——这才是真正移动 Slot 的原因，
  slot 0 在 v1 是 `amount`、在 v2 是 `added`。要求编译失败并给出
  `ComponentSchemaVersionAmbiguous`。
- `RejectsUnfilledRequiredRole()`：一个必填的 `mechanism_instance` 角色，
  Definition **必须仍被接受**（否则这类 Schema 就无法注册了），
  而 `CreateFromDefinition()` 必须返回 `RoleBindingMissing` 且不留下任何实例。

两条都用关掉对应检查的方式验证过判别力。

放置位置本身也是个教训：我最初把它们写进 `mechanism_instance_store_probe`，
而那个探针挂在 `DILLEN_BUILD_HOI3_COMPATIBILITY` 下，**标准 26 项里根本不跑**——
一个永远不会失败的测试。改放到无条件构建的 `runtime_catalog_probe`。

**同一轮暴露出的冻结方法论问题**：追加内层 tag 7 之后，26 个测试在**黄金值一字未动**的情况下全绿。
原因是 `CheckFrozenCommandEncoding` 从没构造过这个备选项——**没有被构造过的备选项等于没有被冻结**。
补上一条 `AddField` 命令后黄金从 516 字节移到 539 字节。这与 2026-08-31 由 GCC `-Wswitch` 暴露的
“黄金编码器少三个分支”是同一类错误，已在 §4.2 命令编码黄金值条目里写成硬性规则。

前置项（见 §4.2 冻结后的守卫缺口）：

- ~~**Authoring DSL 尚无黄金锁定**~~ —— **已闭合（2026-08-31）**。四面全部锁定，见 `FROZEN_CONTRACTS.md` 第 5 节：

  | 面 | 守卫 | 黄金值 |
  | --- | --- | --- |
  | Parse | `authoring_frontend_golden_probe` | 3912 字节 / `1278464547742860928` |
  | Resolve | 同上 | 3137 字节 / `15737711886577553487` |
  | Compile | `authoring_compile_golden_probe` | 2582 字节 / `5867319647378757321` |
  | Diagnostic | `authoring_diagnostic_contract_probe` | **111** 个码 + 18 个端到端触发 |

  诊断码当前是 **111** 个：在既有语法与管线诊断上新增 `invoke_capability` 载荷互斥校验，以及 Package 角色、依赖角色和严格显式角色诊断。

  **硬性规则（三次踩坑后写下）：`EncodeInstruction` 每加一个 `case`，
  `tests/fixtures/dillen_dsl_v1/algorithms/coverage.dalgorithm` 必须同时加一条构造它的指令。**
  命令编码黄金同理（见 §4.2 命令编码黄金值条目）。
  没有被构造过的备选项等于没有被冻结——`AddField` 内层 tag 7、
  `SetComponentFieldComputed`、按角色寻址的两个操作码，三次都是加了编码分支而没加夹具构造，
  三次都是全套测试在黄金一字未动的情况下全绿。**这条规则靠记性守不住，只能靠 review 时对照。**

  执行顺序为：先锁现有构造（1617 字节）→ 加读操作数与聚合、黄金值必须不动 → 用真实经济—科研—生产替换草稿 → 扩充 fixture 至完整覆盖后重取（2377 字节）→ 追加 `invoke_capability payload_from` 与 Package 角色契约后重取（2449 字节）→ 角色读路径按 `reference_type` 解析、并追加 `cancel_events` 后重取（2462 字节）→ 追加计算式 `set_component_field` 后重取（2509 字节）→ 追加按角色寻址的两个 Component 写入操作码后重取（2582 字节）。旧常量载荷编码保持不变，只有使用动态载荷的新构造追加读路径编码，因此仍遵守纯加法冻结规则。

  **这个漏洞是 GCC 的 `-Wswitch` 报出来的，不是自查发现的**：黄金编码器的 switch 少了三个 enum 分支，冻结面正好在新功能处开洞。同一批告警还暴露出 `IsValidAlgorithmInstruction` 漏校验两个新指令种类、以及**受控脚本后端整个没接读操作数**（`lowerTransact` 与脚本侧条件下降是独立于声明式的另一份代码）。MSVC /W4 三条都不报（C4061/C4062 默认关闭）。这是 Linux 阻塞门禁在本轮的实际产出。

### 4.4 地图与 Presentation 纵向切片（原 Demo 0.8；基础已冻结，HOI3 表现工作区暂存）

**当前状态：2026-09-03 的通用基础能力已经冻结，产品 Demo 编号已撤销；2026-09-14 的 HOI3 表现复原工作区可暂停继续扩展，但完整门禁尚未恢复，不能把当前未提交状态升级为新的正式冻结点。**

**历史定位**：Demo 0.5 已证明外部机制能经过 Authoring、Compile、World、Runtime、Capability 和 Persistence 管线形成真实业务闭环。本切片验证这些核心能力能否承载一个可观察、可交互的地图与机制 UI：地图、通用 GUI、窗口与输入成为主要工作面；Persistence / Migration / Replay 继续作为地图基础正式冻结前的强制门禁。本节保留实施过程和审查记录，但不再定义后续产品路线。

#### 4.4.0 P0 表现层边界（已完成 2026-09-01）

在写任何窗口或渲染代码之前先把边界钉死，因为 §4.4.2 的状态边界目前**只是文字**：
`PackageRole::Presentation` 在枚举里，`PackageRoleAllows` 对它返回 `false`，
代码与守卫里没有任何东西约束方向。

**"表现层可被删除"现由三道互不重叠的机制保证**：

1. **模块方向**——新增 `src/presentation`，`architecture_guard_probe` 的允许边表里
   它可以到达 kernel / world / runtime，而**没有任何模块把 `presentation` 列进自己的
   `mayInclude`**。因此权威层任何一处 include 表现层头文件都会让该探针失败。
   注入验证过（`kernel/fixed_point.hpp` 加一行 include → 精确报出模块与行号）。

2. **构建分离**——`dillen::presentation` 被构建，但**刻意不链接进 `dillen::standalone`**。
   精确的性质是：**没有任何权威侧目标依赖表现层**。
   因此移除它是一次机械删除（目录 + `add_subdirectory` 那一行 + 测它的探针），
   而不是一次重构。**不是**「只删目录就仍能配置构建」——
   `add_subdirectory` 是无条件的，会先失败（2026-09-02 实测确认）。
   这个区别值得写清楚：强版本的说法会一直被相信，直到有人真去试。

3. **内容分离**——**Presentation Package 不进入确定性闭包**。
   依据是 Package Lock 的每一条目（id、版本、`content_digest`、载入序）
   都被哈希进 Ruleset Fingerprint，而存档校验的正是它。所以进了闭包的
   Presentation Package 会把**皮肤放进存档身份**——换皮肤则既有存档读不了，
   两个用不同皮肤的客户端会为同一份模拟算出不同指纹，直接违反 §4.4.2
   "纯 Presentation Package 更换不得使 Gameplay Save 失效"。

   规则：Ruleset 不得 require Presentation Package；任何包不得依赖它；
   Presentation Package 自己也不得声明依赖（在闭包外依赖永不解析，
   静默无效的声明比拒绝更糟）。它仍被解析、仍校验 manifest 与 `content_digest`，
   只是不进 Package Lock、不进 Source Lock、不进 Ruleset Fingerprint。
   新增诊断码 `dillen.authoring.presentation_package_not_authoritative`。

**`PresentationView`**：表现层持有 `WorldQuerySnapshotHandle`
（`shared_ptr<const WorldQuerySnapshot>`），到权威存储**没有任何非 const 通路**；
存储是写时复制，持有一份是引用计数而非世界拷贝。`Advance()` 拒绝空快照、
未发布快照，以及 publication 不前进的快照——表现层是唯一跨 Tick 持有快照的读者，
乱序换入会让观众看到一个"未发生"的世界。

**门禁**：`presentation_boundary_probe`（加入时 Windows x64 Debug / Release 为 **33/33**）
断言指纹对 Presentation Package 的存在与否完全无差别、Package Lock 条目数不变、
依赖它被拒、读句柄单调。指纹不变这条已注入验证：让 Presentation 源层重新走
Lock 成员资格检查，加载立刻失败。

**P0 刻意没有做的两件事，以及为什么**：

- **Presentation Package 现在什么都不能拥有**。地图几何、调色板、视图定义的格式
  都还不存在，在有真实地图数据可对照之前发明它们，会重犯本项目已裁定过两次的错误
  （按序列号的 `cancel_event`、`SetRole`）：只能用错的语法比可见的缺口更糟。
  第一个表现层构件类型与它所描述的地图内容一起落地（§4.4.3 第 1 步）。
- **独立 Presentation Lock / Presentation Fingerprint 尚未建立**。§4.4.2 要求它，
  但在 Presentation Package 还不拥有任何构件时，它锁的是空集。
  P0 先保证的是**排除**（不污染 Gameplay 身份），**独立身份**随第一个构件类型一起建立。

#### 4.4.0.1 P1a 省份栅格导入（已完成，2026-09-01）

**放置**：`src/adapter/province_raster_import.{hpp,cpp}`。它读位图与 CSV、推导邻接，
**不含任何 HOI3 语义**——同样的格式 Vic / EU4 也在用，所以它属于 §2.3 的
External Corpus Importer 层，而不是 HOI3 兼容树。后者在标准预设里不构建，
探针不会跑，这个坑刚在 Demo 0.5 封存前踩过一次。

**语料实测（`province_raster_import_probe`，Release 103 ms / Debug 9.2 s）**：

| 项 | 值 |
| --- | --- |
| 栅格 | 5616 × 2160，24bpp |
| 省份 | **14187**，id **1..14187 连续**，零重复 |
| 推导邻接 | **41693** 条，平均度 **5.88** |
| 孤立省份 | **0** |
| 表中声明但无 id 的颜色 | 57 个，栅格实际一个都没用 |
| 表中完全没有的颜色 | 26 个（白色 + 单像素噪点），占 **0.117%** 像素 |

**邻接必须推导，不能读**：`adjacencies.csv` 只有 **176 行**——那是海峡、运河一类的
**例外**，普通邻接由两省在栅格里共享边界隐含。完整邻居图只能靠扫描位图得到
（每像素与右邻、下邻比较；世界地图东西边界相接，所以还要跨日期变更线接一次）。

**一处我先前报错、必须更正的数字**：第一次分析时我说“14163 个省份、id 不连续、
24 个空洞”，**这是错的**。`definition.csv` 里有 24 行是**整行加引号**的：

```
"11576;0;15;236;pacific ocean;""x	"""
```

解析器（以及我当时那段 Python 分析，犯的是同一个错）看到首字段是 `"11576`
不是数字，整行丢弃。后果不是“少 24 个省份”这么轻——那 24 行是**海洋**，
栅格大量绘制它们，丢掉后它们变成“没人声明的颜色”，而被它们包围的太平洋环礁
（Yap、Ulithi、Wolelai、Truk、Majuro）就成了**没有任何邻居的孤立节点**，
即模拟图里不可达的点。修好之后孤立数从 9 变成 **0**，未知颜色像素占比从
0.632% 降到 0.117%——**“孤立数归零”本身就是这个修复正确的证据**。

判别力已注入验证：关掉引号行处理，三条断言同时报（省份数、未知颜色数、未知像素占比）。

**下一步（P1b）**：把这份导入结果变成批量 Dillen Content。一省一个 `.dentity`
不可行——14187 个文件会让 Source Lock 有 14187 条目、每条都进 Ruleset Fingerprint、
`content_digest` 要哈希 14187 个文件；41693 条邻接更不可能一条一个文件。
所以需要**批量内容形式**，这是 P1 真正会推翻“现有原语扛得住”的地方。

#### 4.4.0.2 P1b 批量内容与世界地图（已完成，2026-09-01）

**结论先说：现有原语扛得住。** 这是 P1 要证伪而没能证伪的假设。

| 项 | 结果 |
| --- | --- |
| 实体 / 关系 | **14187** / **41693** |
| 生成文件 | **7 个**（4 内容 + 1 Ruleset + 2 Manifest），2.1 MiB |
| **加载耗时** | **363 ms**，30 秒预算的 **1.2%** |
| 8 Tick 平均 | 0.0025 ms/tick（无机制世界的地板） |
| Package 摘要 | `d505fd0c58312abc57efff9405821960f0be9d19874f36594eae836106e456b3` |

**批量内容形式**：新增 `entity_table` / `relation_table` 两个构件类型
（`.dentitytable` / `.drelationtable`），一个文档产出多个内核对象。它们不引入任何新的
内核概念——产出的 `EntityDefinition` 与 `RelationDefinition` 和单条形式完全相同。
行写成 `row = { ... }` 而非扁平 item 流，是为了让坏行有自己的 span：
生成内容恰恰是错误最难读的内容。

**固化位置**：`Dillen-Game/map/contracts` 与 `Dillen-Game/map/world` 两个权威包；地图规模机制位于 `Dillen-Game/production/map_world`，纯表现资源位于 `Dillen-Game/presentation/map_world`。
运行期加载它时**没有导入器、没有位图、没有 CSV**——这正是生成 Dillen Content
而不是直接读语料的意义。

**过程中撞出的四个真实问题**：

1. **Content 包不能拥有 Schema**。最初把 Component / Relation Schema 和实体表放进
   同一个包，加载期直接拒绝。**分层检查是对的**：schema 是契约，一个把 schema 塞进
   自己 Content 的生成世界，任何不想要这张地图的机制包都用不了它。改为两个包，
   Content 依赖 Contract。
2. **`PackageContentSource::bytes` 是 `string_view`**。把 move 走的临时字符串存进去——
   编译通过、文件写对、然后在算摘要时读已释放内存，**段错误**。现在由 `PackageWriter`
   持有文本，并在 `reserve` 用满时直接失败：一次重分配会让之前发出的所有 view 悬垂。
3. **Ruleset 必须逐条列出实体与关系定义**——14187 + 41693 = **55880 个 requirement 块**，
   那只是把庞大文件从内容挪到 Ruleset。闭包裁剪是这条规则存在的理由，而且是对的默认值，
   所以没有取消它，而是加了**显式的整体选择**：`required_entity_definitions = { all = yes }`。
   opt-in、一行，且**受 Package Lock 约束**——“全部”指已锁定的包声明的全部，不是磁盘上的全部。
4. **生成内容的行尾无人保护**。`.dentitytable` / `.drelationtable` 已加入 `.gitattributes`
   的 `eol=lf`（现共 13 个授权扩展名全部钉住）。生成内容**没人逐行审阅**，
   CRLF 检出在 Package 摘要失败之前完全不可见。

**两个探针，职责分离**：

- `world_map_content_probe`：重新导入语料、重新生成到临时目录，与固化内容**逐字节比对**。
  固化的生成内容有一个手写内容没有的失效模式——它会和它的来源漂移，而没人会去读两兆字节的表格。
  所以检查的不是“能不能加载”，而是“今天是不是仍然等于语料所产”。
  `DILLEN_REGENERATE_WORLD_MAP=1` 是唯一受支持的修改方式。
- `world_map_scale_probe`：只加载固化内容（**不链接 adapter**），测加载与 Tick 预算。
  它会心安理得地测量一个已经漂移的世界——测量是它唯一声称做的事。

**判别力，三处注入**：实体表少发最后一行 → 引用缺失省份的边界关系被注册表精确拒绝并指名；
手改固化内容一个字节 → 比对捕获；把一个文件改成 CRLF → 靠**字节数差**（647 vs 635）显形，
正是那条 `.gitattributes` 存在的理由。

**下一步 P2**：表现读模型——省份索引 → 打包属性表，调色板。
P1a 已经证明全扫在这个规模上完全可接受（约 2–3 ms/次发布），增量是优化不是前提。

#### 4.4.0.3 P2 表现读模型（已完成，2026-09-02）

`src/presentation/province_projection.{hpp,cpp}`。把一次发布的快照变成一张
**按稠密省份索引寻址的扁平属性表**：第 i 行是索引为 i 的省份，
而 ID 栅格存的正是同一个索引，所以着色器的查表是一次 texel fetch，与省份数无关。

**实测（`province_projection_probe`，真实世界地图）**：

| 项 | 值 |
| --- | --- |
| 规模 | 14187 省 × 1 列 |
| **全扫耗时** | **2.238 ms / 次发布** |
| 缺失行 | 0 |

**这个数字兑现了 P1a 的预测**（2–3 ms），所以此前记为「读模型需要逐实体变更表」的那条
阻塞项**确认撤回**：按每秒 5 次发布算，全扫占不到一个核心的 1.5%，
增量更新是优化而不是前提，`WorldQueryStamp` 不必先改。

**三条被门禁钉住的性质**：

1. **纯函数**——同一份快照刷新两次字节相同；两个独立投影读同一份快照结果相同。
   一个会漂移的投影等于把表现状态混进了本应只是派生结果的画面。
2. **说的是世界说的话**——逐行断言第 i 行确实携带第 i 个省份的 `source_id`，
   对照内容而不是由投影自己假设：**整体偏移一行的投影仍然是一张尺寸正确的表**。
   注入验证过（`row -= columnCount` → 断言精确报出行不对位）。
3. **不写**——投影前后世界的 revision、实体数、组件数完全不变。
   `PresentationView` 只给 const 通路，所以这条除非有人强转否则不可能失败——
   正因如此才值得断言：边界是结构性的，就应当被看见成立。

**两个设计决定**：

- **第 0 行保留且恒为零**。栅格在地图之外画 0，所以渲染器可以直接用读到的值索引这张表，
  不需要分支判断这是不是一个省份。
- **全整数，小数按定点内部标度（10⁴）承载，不用 double**。
  下游要浮点时自己除；但从权威值到纹理上传之间，没有任何一步能在另一台机器上舍入出不同结果。
  字符串、引用、列表一律拒绝而不是静默投影成 0——需要它们的地图模式需要一种这张表还没有的列类型。

**命名约定作为数据传入**（`entity_type` 与 `name_prefix` 是 spec 字段，不是常量）。
表现层不假设任何特定世界；将来第一个 Presentation 构件类型落地后由它携带。

**下一步 P3**：渲染器——经纬网格 + 顶点着色器形变（球↔平面连续）+ ID 纹理 + 调色板 +
GPU 拾取 + 地图空间相机。SDL + OpenGL 3.3 core，等距圆柱投影。

#### 4.4.0.4 P3 表现层构件、视图数学与渲染器（已完成，2026-09-02）

##### P3a 第一个 Presentation 构件类型

`presentation_asset`（`assets/**/*.dasset`），**刻意不是「地图」**。Kernel 只知道
「表现层包声明具名资产，每个有 kind、载荷文件和摘要」；它不知道栅格、字体、布局是什么。
`kind` 与 `properties` 由表现层解释。这样将来加字体、布局、调色板都不必碰 Kernel。

**声明与载荷分离，是被数据逼出来的**：索引栅格 5616×2160 是 24 MB 二进制，没有合理的文本形式。
载荷**不被文件目录认领**（`Unclassified` 会被静默跳过），所以管线绝不会拿它当文本解析，
它也**不进任何包的 `content_digest`**。`asset_digest` 是唯一把声明和字节绑在一起的东西，
因此加载器**先验摘要再解码**。

**RLE**：平均游程 27.7 像素，24.3 MB → **1.71 MB**（13.8×）。按扁平数组而非逐扫描线取游程，
横跨行尾的海洋只算一个游程。

**独立 Presentation Fingerprint**（§4.4.2 要求的）：按资产规范名排序哈希，与 Ruleset
Fingerprint 完全分离。P0 时说「它锁的是空集」所以推迟，现在有内容了。
资产路径相对**声明它的源文件所在目录**解析（不是包根）——这样禁止 `..` 才有意义，
资产也必须随声明一起搬迁。

**门禁**（`map_index_raster_probe`）：P0 的边界在**真有内容之后**重新验证一遍
（加载表现层包不动 Ruleset Fingerprint、不进 Package Lock）；翻转载荷中间一个字节
（正落在游程计数里，否则会解码成功并悄悄产生一个略有不同的世界）必须在解码前被拒，
探针随后恢复文件并**验证恢复成功**；解码栅格与重新导入的语料**逐像素相同**——
RLE 往返加摘要只能证明载荷完整，证明不了它当初就是对的。

##### P3b 视图数学

三个空间彻底分开：**模拟空间**（图，无坐标）、**地图空间**（固定的 (u,v) 域）、
**视图空间**（由单个 `b` 参数化的嵌入）。球与平面是**同一个地图空间的两个嵌入**。

| 门禁 | 实测 |
| --- | --- |
| `b=1` 每点到球心距离 | 误差 **6.7e-16** |
| `b=1` 日期变更线闭合 | 间隙 < 1e-12 |
| `b=0` 等于平面且尺寸不变 | 误差 **1.1e-16** |
| 2000 步扫描，形状最大跳变 | **0.0028**（地图宽 2π，即 0.045%） |
| 2000 步扫描，相机最大跳变 | **0.000377** |

**弧长守恒自动定出纬度跨度** = ±π·H/W = **±69.2°**。这正是参考语料真实覆盖的范围，
所以 `b=1` 时球面**两极是开口的**——这是对的，那里没有数据，闭合它等于凭空发明。

**条件数**：`R = W/2πb` 发散而 `sin λ → 0`，是 0×∞ 型。全部改写成 `sinc` 与
`2sin²(x/2)` 形式，平面极限从同一个表达式里直接落出来，不需要分支。
注入朴素 `sin(x)/x` 后门禁在 `b ≤ 1e-5` 处精确报出非有限值。

**这一轮我先写了一个假测试，值得记下来**。「注视点恒在屏幕中心」这条：
把相机的 `normal` 故意改成从两个 `b` 缝合，**测试照样通过**。
原因是 `eye = target + normal·d` 而基向量又由**同一个** `normal` 构造，
所以注视点在轴上是**构造上恒真**的，与 `normal` 用哪个 `b` 算无关——它只能抓到矩阵转置。
真正的性质是**相机自身在 `b` 上连续**；改成扫描视图矩阵每个元素的逐步变化后，
同一注入立刻报出 `the camera jumps by 0.672 at b = 0.500`，是正常值的 1800 倍。
那条恒真的断言保留了，但**加了标注说明它只能抓转置**——
一个不可能失败的测试被当成能失败的，比没有测试更糟。

##### P3d SDL 与 GL 后端

依据 §1.6「新平台后端需要统一抽象」，渲染器按 Kernel 扩展判据成立，
故采用 **vendored 源码入库**：SDL `release-3.4.14` 固定 tag，落在
`Project-Dillen/third_party/`（**不在 `src/` 下**——架构守卫会解析那里每个 include）。
裁掉 `test/ examples/ Xcode/ VisualC*/ android-project/ docs/`，54 MB → **34 MB**；
这些都由 CMake 选项守卫，不留悬空引用。音频、手柄、传感器、摄像头、触觉、
SDL 自身渲染器全部关闭，只留 video + OpenGL。静态库 14 秒 / 6.4 MB。

`.gitattributes` 增加 `Project-Dillen/third_party/** -text`：顶部的 `* text=auto`
会去规范化 SDL 的行尾，那不是我们该决定的事，上游发布的校验和是按原字节算的。

**两个设计决定**：

- **顶点位置在 CPU 上算，GLSL 里不重写形变**。本项目已栽过两次「同一套语义两份实现」
  （声明式 vs 受控脚本）。着色器里再写一遍形变，被测过的数学就和实际画出来的分家了。
  131841 顶点 1.6 MB，只在 `b` 变化时重传。
- **GL 函数指针自己声明，不引第二个依赖**。生成式加载器要为约三十个入口再 vendored 一份；
  手写八十行没有构建故事，而且把真正依赖的 GL 表面集中在一处可读。

**拾取用 ID 缓冲**：颜色与省份索引由**同一次片元着色**写进两个附件，
所以拾取读到的就是观众看到的那个省份——在任意曲率下都成立，
而解析求逆在任意 `b` 下不可行。

**`map_renderer_smoke` 是唯一不进标准套件的目标**，且理由不是偷懒：它需要 GPU 与显示器，
Linux 四格两者都没有。它本可以证明的一切都已经被无头证明过
（`map_view_probe`、`map_index_raster_probe`、`province_projection_probe`）。
实测：5616×2160 索引纹理、14187 项调色板、三个曲率各一帧、三次拾取全部命中真实省份。

##### 一处必须更正的措辞

P0 时我在 `src/CMakeLists.txt` 与备忘录里写了「删掉 `src/presentation` 目录，
一切照常通过」。**实测这句话是错的**——`add_subdirectory(presentation)` 是无条件的，
配置会先失败。真正成立且被强制的性质是：**没有任何权威侧目标依赖表现层**
（`dillen::standalone` 不链接它，架构守卫禁止任何模块 include 它的头），
所以移除它是一次**机械删除**（目录 + 那行 `add_subdirectory` + 测它的探针），不是重构。
两处措辞均已改正。

#### 4.4.0.5 P4/P5 机制、命令闭环与 UI 绑定（已完成，2026-09-02）

##### P4-0 地图接上机制

地图必须**接机制**才谈得上验证承载力——只画出来不算。新增 Mechanism 包
`dillen.map.production_site`（模板 + 算法）与 Definition `dillen.map.site`，
Content 包用 `spawn_table` 一次性生成 **14187 个实例**，每个通过 `province` 角色
绑到一个地区实体上。

**角色寻址而不是名字拼接**：Definition 只声明它要一个 `province` 角色，
不知道地区实体叫什么。这是 Demo 0.5 那次跨包耦合（经济机制包里直接写死
`dillen.demo05.alvara`）改出来的规矩，`package_entity_reference_violation`
在加载期强制它。

##### P4a 从地图意图到权威命令

`MapCommandTranslator`：`MapIntent{Kind, provinceIndex, value}` → `MechanismCommand`。

- 发出的是 **`AddField`（增量）而不是绝对值**。表现层看到的是某个快照，
  权威世界在它读完之后还会继续 Tick;写绝对值等于把一次读当成一次锁。
- `Resolve()` 建立 省份 → 实例 的映射时**读角色绑定**，不做算术。
  实例 id 和省份序号看起来是平行的，但那是 Spawn 顺序的巧合，不是契约。

**门禁**（`map_command_probe`）：14187 个省份全部解析出实例;5 个意图 × 6 Tick,
与手工构造同一批命令的路径逐字节对拍，**4073946 字节存档完全相同**。
（这条断言最初是假的——手工路径也调了 `Translate()`,等于自己和自己比。
为此把 `InstanceFor()` 暴露出来,手工路径才真的独立。）

##### P4b 客户端状态不进世界

`ClientState{selected, hovered, camera, viewport}` + `Digest()`。
**门禁**（`client_state_probe`）：三个视图者各自选中不同省份、相机停在不同曲率,
`Digest()` 三者互不相同;跑完 3 意图 × 8 Tick 之后,**三条存档 4073946 字节完全一致**。
「选中」「悬停」「相机」是**观众的属性,不是世界的属性**——这条不靠约定,靠对拍。

##### P4c 机制面板

`MechanismPanel{Bind, Read}`：省份序号 → 一组带标签的值。刻意**与绘制分离**,
所以数据这一半是无头可测的,窗口只负责显示。

`Read()` 走的是 `translator.InstanceFor()`——**和命令路径同一次查找**。
这不是省事：两者一旦对不上,玩家读的是一个省的数字、下的是另一个省的命令。
整数按原值,小数按定点**内部标度**（10⁴）,与 `ProvinceProjection` 一致,
中间不做任何会因机器而异的舍入。字段名读不到时**在 Bind 期拒绝**,不显示空白。

**闭环实测**（`map_renderer_smoke`,窗口侧）：从 ID 缓冲拾取 → 读面板 →
发一个 `AdjustLevel` 意图 → 入队 → `RunTick` → 重读面板 → 刷新调色板重绘。
拾到省份 9839,`level 1 → 5`,`output 0 → 491950000`（内部标度,
即 9839 × 5 × 10⁴——`output` 是算法在随后那 Tick 从新 `level` 重算出来的,
只回显命令的面板会 `level` 对而这里错）。
**注入验证**：把 `Read()` 改成读 `provinceIndex + 1` 的实例,
无头探针报 3 处失败、窗口探针报 2 处失败,并打印出邻省的 `98400000`。

##### P5a UI 绑定作为表现层资产

新增资产 kind `ui_binding`,带 **`requires` 块**：
`PresentationAssetRequirement` 有三种类型（MechanismField / ComponentField / Capability）,
在**加载期**对着 Ruleset 解析。面板要读的字段名同时写在这里,
所以 Ruleset 不再提供某个字段时,世界**加载不起来**,而不是运行到一半显示空白。

**门禁**（`presentation_binding_probe`）：2 个资产、3 条有类型的需求,
一条解析不到的需求在加载期被拒。
（这条探针有两次因为错误的原因通过：先是改了声明没重封 `asset_digest`;
再是重算摘要时**把载荷也算进去了**——载荷是 `Unclassified`,根本不参与摘要。）

##### P5b 控件树与布局

**控件树写在 DSL 里,但 Kernel 一个 UI 词汇都没学到。**

这是本轮唯一的架构抉择。三条路：给 Kernel 加控件类型（把 UI 词汇塞进 Kernel,
正是 P3a 明确避开的）;把布局做成二进制载荷（丢掉 DSL 的诊断）;
或者让 presentation 依赖 `parser` 自己再解析一遍（多一条模块边,而且 `properties`
早就证明了不需要）。

选的是第四条：把 `properties`（**已经是**无类型平表）推广成 **`content`——无类型的树**。
Kernel 新学到的只有「嵌套」和「兄弟顺序」,没有 `panel`、`button`、`label`。
`presentation::ControlTree` 是唯一知道这些键什么意思的地方。
代价是解析器不能对 `content` 做任何白名单校验——所以**未知键必须由 ControlTree 拒绝**,
拼错的 `labell` 在一个干净加载的包里凭空消失,是这一层最该防的失败模式。

**`requires` 从装饰变成承重**：每个 `value` 控件绑定的字段名**必须**出现在同一资产的
`requires` 块里,否则 `ControlTree::Load` 拒绝。在此之前那个块是一张没人查的清单。
`MechanismPanel` 也改用 `tree.BoundFields()` 绑定,布局加一行不会绑出一个空白。

**布局全整数**。`fill` 按权重分,**余数归最后一个 fill 子控件**。
三个子控件分 100 像素得 33/33/34,精确铺满,没有一个像素属于两个控件或不属于任何控件。
浮点矩形在两处舍入不同,就是「点击落在看着不在的控件上」的来源。

**按钮只产生 `MapIntent`,不产生 Command**——`ControlTree` 根本够不着世界。

**门禁**（`control_tree_probe`,全程无头）：包里 8 个控件;
四个视口尺寸（含奇数宽,偶数宽会让余数规则测不出来）下容纳性与不重叠;
间隙里的像素不归任何按钮;按钮意图经同一个 translator → RunTick → 面板读数真的动了;
小数固定四位。**四处注入全部命中**：去掉余数规则（`201x300`/`201x301` 两处报错）、
拾取不下钻、不查 `requires`、静默忽略未知键。

**新增诊断码** `dillen.authoring.presentation_asset_content_invalid`,
冻结清单 114 → **115**,端到端触发 21 → **22**。

##### P5c 字体、文字与选择高光

**第二个 vendored 依赖:FreeType `VER-2-13-3`**,裁掉 `docs/ devel/ tests/`、
非本项目平台的 `builds/*`、以及不在 `BASE_SRCS` 里的 `src/tools|gxvalid|otvalid`,
13 MB → **8.0 MB**,静态库 1.9 MB。zlib / bzip2 / PNG / Brotli / HarfBuzz 全关。

**FreeType 不在 `DILLEN_BUILD_MAP_RENDERER` 之后,SDL 在**——这个分界是本轮的关键决定。
SDL 是**平台后端**,要窗口和显示服务器;FreeType 只把字节变成覆盖率位图,**不碰显示**。
所以文字层可以进标准套件,而一条只在有 GPU 的机器上跑的门禁,Linux 四格永远跑不到。

**字体是 Presentation 资产(带载荷 + 摘要),图集不是。**
图集只在一个像素尺寸下光栅化,烘焙它等于把界面钉死在一个尺寸和一块屏幕上——
而「尺寸是运行期决定」正是选 FreeType 而不是位图字模的全部理由。
所以包里发的是 TTF(Roboto Mono,OFL 1.1,183 KB,**等宽**,正好配定点固定四位小数),
`presentation::TextAtlas` 从它光栅化。**摘要在 FreeType 看到第一个字节之前验**——
把改动过的字体喂给字体解析器,正是没人想让它见到的输入。

**能无头测的全部无头测**:`TextAtlas`(度量、笔位、按整字裁剪)与
`BuildPanelOverlay`(哪些矩形、什么顺序、什么颜色)都是 CPU 上的算术。
窗口只被问一个问题:overlay 有没有落在布局说的像素上。

**门禁**(`text_atlas_probe`,无头):95 个字形 / 14px / 740×18 图集;
范围内只有空格无墨;`W` 的度量框里确实有墨(只写度量不 blit 会全过);
所有字形共享等宽 advance;`Measure` = advance 之和;
逐字符验证 `quad.x == rect.x + i*advance + bearingX`
(**比较相邻 quad 的差是不行的**——那等于 advance 加两个 bearing 之差,很多错误布局都满足);
超宽字符串按整字裁剪;面板每一行的真实字符串都放得下它的控件。
overlay:三块实心面(只有根 panel 画底,嵌套 panel 不画,否则 alpha 会越嵌越暗);
实心在文字之前(后端可以按顺序画,不排序不用深度);
悬停**只改一个 quad 的颜色**;没有字体时**面还在,只是没有字**。

**注入命中**:不 blit、摘要不先验、不裁剪、丢掉 bearing;
overlay 的每个 panel 都画底、忽略悬停、没字体就清空。

**选择高光由写 `oIndex` 的同一次片元着色决定**,所以亮起来的省份和拾取返回的省份
构造上不可能不一致。窗口侧读回像素验证:选中后中心像素颜色变了,
**而另一个省份的像素没变**(只断言选中像素会被「整张图重绘」蒙混过去),
且高光没有改变拾取结果。注入「从不高光」和「所有省份都高光」均被抓到。

**两处自己踩的坑,都值得记**:

1. `Present()`(SwapWindow)之后后缓冲内容**未定义**,我却在那之后才采样,
   探针报「39 个 quad 落位 0 个」。读回必须在 present 之前。
   `ColourAt` 还必须显式 `ReadBuffer(GL_BACK)`——`PickAt` 会把读缓冲留在 id 附件上,
   那个名字在默认帧缓冲上根本不合法。
2. 第三处注入(去掉 `GL_UNPACK_ALIGNMENT = 1`)**没有被抓到**。
   738 宽的图集在 4 字节对齐下会逐行错位,但采样字形中心仍会碰到墨。
   与其留一个测不出来的守卫,不如**把失败模式消掉**:图集宽度补齐到 4 的倍数
   (740),这条是无头可断言的。`PixelStorei` 保留,但它不再是唯一挡在那里的东西。

##### P6 可交互的地图查看器,以及它暴露出来的一个真 bug

**`dillen_map_viewer`:一个真正能操作的窗口。**
放在 `Project-Dillen/apps/`,**不在 `src/` 下**——架构守卫只走 `src/` 并把每个引号
include 解析到所属模块,而一个把四个库拼起来的可执行文件不该是其中一个模块;
没有任何东西链接它。它也**不 include SDL**:输入走 `MapRenderer::PollInput`,
平台后端仍然是一个可以整目录删掉的东西。

###### 地图是上下颠倒的——本轮最重要的一条

用语料自己的地标实测:导入后 Tromsø / Murmansk / Reykjavík 落在 y≈2030–2076
(共 2160 行,即**底部**),Ushuaia / Punta Arenas / Cape Town 落在 y≈68–243(**顶部**)。

BMP 头是正高度(按规范自下而上),**解码本身没错**;是这份语料的图像相对地理是上下镜像的。
所以新增的 `northAtImageBottom` 是关于**图像**的陈述,与 BMP **行序**这个存储细节
分开写——合成一个标志会让另一种约定的语料无法表达。

修在 **importer 而不是 renderer**:逻辑地理空间必须是对的,渲染器只被允许弯曲它。
重新生成后栅格摘要 `774c3c38…` → `71fb3d7b…`,而**世界内容摘要 `f62e4e4c…` 一个字没变**。

**这条为什么此前一个门禁都没抓到,值得单独记下来**:
数量、邻接、度分布、孤岛数、所有摘要,在垂直镜像下**全部不变**。
一个上下颠倒的世界能干净地导入、正确地 Tick、存档重载逐字节一致——**就是错的**。
它是被人**看着窗口**看出来的。这是本项目第一条「只有渲染出来才可能被发现」的缺陷,
也说明为什么 §4.4 要求做窗口而不只是做无头管线。

补的门禁在 `province_raster_import_probe`:六个地标(北三南三,用语料自己的 id),
断言北方三个在栅格北三分之一、南方三个在南三分之一、且南在北之下。
注入「不做镜像」后报 **7 处失败**。

###### zoom 与曲率

`zoom` 只有一处状态:`MapCamera::distance`,**沿局部外法线**度量
(`BuildMapViewMatrix` 里 `eye = target + normal · distance`),
所以它是**离表面**的高度而不是离球心。它属于 `ClientState`,不进存档。
取值范围 `[0.2, 2.0]` 与滚轮的乘性步进是**应用**的策略;
FOV 45° 与近远平面是**后端**的投影矩阵。三者分层,互不知道对方。

**滚轮同时驱动缩放和曲率**:拉远成球、拉近摊平。映射按**距离的对数**线性——
滚轮本身是乘性的(每格 ×0.9),线性映射会把几乎全部曲率变化挤进最后几格。

```
bend = clamp( ln(d / 0.2) / ln(2.0 / 0.2), 0, 1 )
```

端点精确落在两个极限。手动控制(`1..9 / 0` 与 `[` `]`)保留:
这套几何的两个极限值得能停在那里看,而耦合模式不会正好停在端点;
滚一下滚轮自动收回耦合。

**这不只是操作手感。** §4.4.1 要求「球体与平面是同一套地图几何的两个极限状态」——
把它们绑在同一个滚轮上,是让人**摸得到**这句话,而不是被告知。

###### 其余交互

中键(或右键)拖动转动地图,步长随相机距离缩放,拉近后地面不会从指针底下撕走;
相对位移从事件累加而不是每帧差分光标——差分会漏掉快速拖动的绝大部分。
左键保持「选中」。左下角有一行**应用自己画的**状态读数(曲率 / 缩放 / Tick / 选中省份)——
调试读数不该变成 Package 内容的一部分。

`SDL_GL_SetSwapInterval(options.visible ? 1 : 0)`:可见窗口垂直同步,
隐藏的冒烟测试不等。

#### 4.4.1 内容范围

1. **小型原创地图**：使用有限数量的地区和政治实体，不导入 HOI3 Corpus。
   **（已裁定 2026-09-01）**：改为**直接构建世界地图，不做小型地图验证**。
   地图语料（`Dillen-Game/map/source`，HOI3 原版位图与数据）已入库，
   实测 14187 个省份 / 41693 条邻接，见 §4.4.0.1。原文关于"有限数量"的表述作废。
   **地图渲染要求**：逻辑地理空间保持不变，只在 Renderer 中连续改变渲染曲率——
   球体与平面是同一套地图几何的两个极限状态。投影按**等距圆柱**处理，
   图形栈为 **SDL + OpenGL**。
   （以下为裁定前的分析，保留作为依据）本条的"有限数量"与"验证核心承载能力"存在张力。
   `scale_probe` 的合成负载在 N=16000 时为 30.1 ms/tick（Release，成本线性，
   快照发布约占 16%），但那是**同质**负载——每实例一条 `add_field`。
   地图是异质实体 + 邻接关系 + 多组件，加载期 30 秒硬门禁与编译预算从未见过这种输入。
   若地图只有几十个地区，可玩性验证成立而承载能力验证不成立。
   建议把二者拆开：可玩切片用小型原创地图；承载能力另用一个**纯规模夹具**
   （无渲染、四位数地区）压加载期与 Tick 预算。HOI3 位图数据可用于后者。地区是普通 Entity，邻接是 Relation，归属、人口、资源和机制状态是 Component；Kernel 不新增 `Province`、`Country` 等专用类型。
2. **首个 Presentation Package**：外部定义窗口、控件树、文本、图片、按钮、列表、进度条、Tooltip、Map Widget、数据绑定、动作绑定、贴图、字体和本地化。
3. **Standalone 窗口后端**：复用 `StandaloneSession`、Query Snapshot、Command 与 Fact Stream；窗口、渲染、输入和资源上传属于 Platform / Presentation Backend，不持有第二套世界状态。
4. **机制 UI**：继续使用 Demo 0.5 已封存的经济—科研—生产机制，通过公共 Query / Command / Capability Contract 显示状态并提交玩家操作；不为经济、科研或生产编写专用 Host / Kernel C++ 分支。
   **（偏差记录 2026-09-02）**：实际接的是**新写的地图机制包**
   `dillen.map.production_site`，不是 Demo 0.5 的经济机制。理由是 Demo 0.5 的机制绑在
   `dillen.demo05` 的实体上，把它搬到 14187 个地区上等于重做一遍内容，
   而本条真正要验证的是「不为业务写专用 C++ 分支」——这一点由新机制包同样成立，
   且它是**纯 DSL 内容**，引擎侧一行没加。见 §4.4.0.5 P4-0。
5. **地图交互**：支持地图显示、区域拾取、稳定 Entity ID 返回、选择高光和基础信息面板。颜色和图标由 Presentation Binding 从 Query Snapshot 计算，Map Widget 不理解“国家”“经济”或“所有权”的业务含义。
   **（已达成 2026-09-02）**：显示、拾取、稳定 ID、信息面板（§4.4.0.5 P4c）与
   **选择高光**（§4.4.0.5 P5c）全部达成。高光由写 `oIndex` 的同一次片元着色决定，
   所以亮起来的省份与拾取返回的省份构造上一致。
6. **最小输入闭环**：玩家至少能够选择地区、查看机制数据、提交一类经济/科研/生产 Command，并在后续 Tick 观察权威状态变化。
   **（已达成 2026-09-02）**：`map_renderer_smoke` 跑通 拾取 → 读面板 → 发意图 →
   `RunTick` → 重读面板 → 重绘 的完整闭环，见 §4.4.0.5 P4c。
   数据侧（面板读数、命令翻译、客户端状态隔离）全部另有**无头**门禁，不依赖 GPU。

#### 4.4.2 身份与状态边界

- 影响模拟的地图拓扑、Entity / Component / Relation Definition、Spawn 和初始状态进入 Package / Source Lock 与 Ruleset Fingerprint；
- 布局、贴图、字体、音频、纯表现地图几何、相机和高光进入独立 Presentation Lock / Presentation Fingerprint；
- 纯 Presentation Package 更换不得使 Gameplay Save 失效；Presentation Binding 必须在加载期验证其引用的 Query / Command / Capability Contract；
- UI 选择、悬停、窗口位置和相机属于非权威 Client State，不进入 Gameplay Save 或 Replay Checksum；读档后由 GUI 从 Query Snapshot 重建；
- GUI 只能读取不可变 Query Snapshot，只能通过经过验证的 Command / Capability 修改世界，不能直接获得可写 Store、Mechanism Instance 或 Component 引用。

#### 4.4.3 开发顺序

1. 冻结 Presentation Source、Schema、Registry、Compiler、Frozen Presentation Catalog 与独立 Fingerprint 契约；
2. 建立 Asset Registry 与最小窗口、渲染、字体、图片和输入后端；
3. 建立通用控件树、布局、层级、事件、数据绑定和动作绑定；
4. 建立 Map Widget、区域索引资源、Entity ID 拾取和 Query 驱动着色；
5. 在 `Dillen-Game` 中加入小型原创地图、政治实体与 Presentation Package，并接入 Demo 0.5 机制；
6. 建立 `demo_0_8_playable_integration_probe`，覆盖无窗口的绑定/命令测试和有窗口后端的最小冒烟测试；
7. 最后执行 Save / Load、Migration、长周期运行与 Replay 产品级验收。

**完成情况（2026-09-02，经审查修正）**：**第 1 条未达成，第 3 条只达成一半**。
先前此处写作「1–6 均已达成」，是错的，改正如下。
第 1 条只做出了独立 Presentation Fingerprint，**Presentation Source → Schema →
Registry → Compiler → Frozen Presentation Catalog 这条链一节都没有建**：
运行期仍由 `ControlTree::Load()` 现场解释一棵可编辑的字符串树。
第 3 条的控件树、布局、事件、数据绑定成立，但**动作绑定不通用**——见 §4.4.5。
2、4、5、6 达成，另有两处偏差：
第 5 条的“小型地图”已作废（§4.4.1 第 1 条），接的也不是 Demo 0.5 的机制
而是新写的地图机制包（§4.4.1 第 4 条的偏差记录）；
第 6 条的 `demo_0_8_playable_integration_probe` 没有建成**一个**探针，
而是拆成五个无头探针（`map_command_probe`、`client_state_probe`、
`presentation_binding_probe`、`control_tree_probe`、`text_atlas_probe`）
加一个需要 GPU 的 `map_renderer_smoke`。拆开是因为它们能进标准套件而它不能。

#### 4.4.4 验收门禁

- 不重新编译引擎即可更换地图 Content、Presentation Package 或允许替换的 Mechanism / Root Package；
- 地图拾取在缩放、窗口重建和读档后仍稳定返回同一 Entity ID；
- GUI 数据只来自同代际 Query Snapshot，按钮只产生通用 Command / Capability Invocation；
- 关闭或替换 GUI 后世界继续运行，重新打开时显示由当前 Snapshot 重建；
- Presentation Source 缺失、资源损坏、Binding 指向不存在的 Contract 或非法动作时，加载明确拒绝或隔离，不污染 Authoritative World；
- 同一 Ruleset、初始状态、输入序列和 RNG Seed 在无界面 Probe 与窗口 Host 中产生相同最终 Save、Fact Stream 和 Replay Checksum；
- Save / Load 覆盖 Entity、Component、Relation、Mechanism、Clock、RNG、Inbox、Queue 和 Sequence；读档后派生索引与 Snapshot 可重建；
- 至少一条 Schema Migration 完成迁移后继续运行对拍，而不只验证迁移字节可读取；
- 使用实际可玩切片执行长周期 Tick、多个存档检查点和固定 Command Log Replay；
- Kernel、World、Runtime 和通用 Host 中不存在地区、政治实体、经济、科研、生产等 Demo 业务硬编码。

**验收门禁逐条状态（2026-09-02）**。这张表是刻意写细的：原 Demo 0.8 纵向切片的
「已完成」与「已被门禁挡住」不是一回事，把两者混在一起正是封存时最容易出问题的地方。

| 门禁 | 状态 | 依据 / 缺口 |
| --- | --- | --- |
| 不重编译即可更换地图 Content / Presentation Package | **已达成** | §4.4.9；`main.cpp` 里只剩 Root Ruleset 名与包路径，机制 / Definition / 字段 / 实体类型 / 组件 / 角色全部来自包（`subject_role` 进 Binding，实体类型与组件字段从 id 表资产读回） |
| 拾取在缩放后稳定返回同一 Entity ID | **已达成** | §4.4.7；`MapEntityIndex` 从随栅格发布的 id 表与世界里的 `source_id` 拼出对应，门禁是对调 id 表两项后 Entity 必须跟着换 |
| GUI 只读同代际 Query Snapshot | **已达成** | `PresentationView` 拒绝空 / 未发布 / 不前进的快照；`presentation_boundary_probe` |
| 按钮只产生通用 Command | **已达成** | §4.4.7；按钮声明 Capability 契约 + 契约自己声明的 operation，三道独立检查（包声明过 / Ruleset 发布了 / 实例公开提供），未用冻结的 8 个 Command 变体之外的东西 |
| 关 GUI 后世界继续运行 | **已达成** | §4.4.10；`presentation_lifecycle_probe` Tick 4 销毁整个表现层、Tick 9 重建，世界与从未被观察过的一份逐字节相同，重开的界面与全程未关的一致 |
| Presentation 缺失 / 资源损坏 / Binding 悬空被拒 | **已达成** | `presentation_binding_probe`、`map_index_raster_probe`、`text_atlas_probe` 各自注入验证 |
| 无界面 Probe 与窗口 Host 产生相同 Save / Replay Checksum | **已达成** | §4.4.10；`map_renderer_smoke` 同一命令日志跑两遍，一遍每 Tick 绘制拾取 present，4074093 字节完全相同 |
| Save / Load 覆盖全部子系统 | **已达成** | §4.4.10；`world_map_durability_probe` 在 14187 实体世界上，四个检查点各自存档载入续跑，与直通逐字节相同 |
| 至少一条 Migration 迁移后继续运行对拍 | **已达成** | §4.4.10；带旧指纹的镜像迁移恢复后继续跑到底，落在同一份字节上 |
| 长周期 Tick、多检查点、Command Log Replay | **已达成** | §4.4.10；一份固定 Command Log，四个检查点加一次 DeterministicReplayService 重放，全部落在同一份 4074093 字节存档上 |
| Kernel / World / Runtime / 通用 Host 无业务硬编码 | **已达成** | `architecture_guard_probe`；地图机制包是纯 DSL，引擎侧零行 |
| 通用 Presentation 层无业务硬编码 | **已达成** | §4.4.6 + §4.4.7；`adjust_level` / `AdjustLevel` / `province_panel` / `namePrefix` 均已移出，`src/presentation` 里只在注释中留有历史说明 |
| Presentation 经 Source → Compiler → Frozen Catalog | **已达成** | §4.4.6；Schema Registry + PresentationCompiler + FrozenPresentationCatalog，`control_tree_probe` 13 处加载期拒绝，六处注入全部命中 |

#### 4.4.5 审查发现（2026-09-02）：原 Demo 0.8 纵向切片不能封存

以下五条由人工审查提出，逐条对照代码后**全部成立**。它们的共同点值得先说：
**每一条都能通过全部 38 个探针**。这不是探针写得不够多，而是它们守的是
「这套代码做的事对不对」，而没有一条守「这套代码做的是不是通用的事」。
一个把业务动词写死在通用层的实现，行为完全正确、门禁全绿、并且从根上违背 §1
的可定义性主张。

**1. 业务动作硬编码进通用 Presentation 层。**
`control_tree.cpp` 里按钮的 `action` 必须字面等于 `adjust_level`；
`map_command.hpp` 的 `MapIntent::Kind` 是一个只含 `AdjustLevel` 的枚举；
`map_command.cpp` 据此产生 `MechanismCommand`。
公开的 Command / Capability Contract 被整条绕过。
我在 §4.4.4 里把「按钮只产生通用 Command」记成已达成，是**过度声称**：
`ControlTree` 够不着世界这一点成立，但它产出的东西本身就是业务专用的。

**2. Presentation 没有在加载期编译。**
运行期由 `ControlTree::Load()` 现场解释一棵可编辑字符串树。
§4.4.3 第 1 条要求的 Presentation Source → Schema → Registry → Compiler →
Frozen Presentation Catalog 一节都没建，只做出了独立 Fingerprint。
P5b 当时把「Kernel 只存无类型的树、由表现层解释」当作优点写进备忘录——
那个判断在**避免 Kernel 学到 UI 词汇**这一点上仍然对，
但它不能替代编译期冻结，我当时没有把这两件事分开。

**3. 地图拾取不返回稳定 Entity ID。**
`PickAt()` 返回稠密 `uint16_t` 栅格索引；实体是之后靠
`namePrefix + std::to_string(index)` 拼名字找回来的。
索引↔实体的对应因此依赖 Spawn 顺序与命名约定这两个**约定**，而不是数据。
§4.4.4 明写「读档后仍稳定返回同一 Entity ID」，现在无法成立。
P4a 当时特意让 `Resolve()` 读角色绑定而不做算术，理由正是
「实例 id 与省份序号平行是 Spawn 顺序的巧合」——同一条理由适用于这里，我没有推下去。

**4. Demo 宿主硬编码地图业务绑定。**
实体类型、组件名、机制名、Definition 名、字段名与 Root Ruleset 全部写在
`apps/map_viewer/main.cpp`，所以「不重编译更换 Presentation 包」只在
**结构完全相同**的包之间成立。

**5. 通用 Overlay 硬编码面板 ID。**
`overlay.cpp` 里只有 `control.id == "province_panel"` 的面板才画背景。
重命名配置不会报错，只会静默不画——正是 P5b 立下「未知键必须拒绝而不是静默忽略」
那条规矩要防的失败模式，我在同一个文件里又犯了一次。


**当前基础状态（2026-09-03 实测）**：核心 Durability 闭环已由 `persistence_replay_probe` 达成；`standalone_host_probe` 已覆盖 Platform 文件写入、同目录临时文件原子替换和恢复；`demo_0_5_vertical_slice_probe::CheckSaveResumeEquivalence()` 已实现 Tick 1—20 直通与 Tick 12 存档后续跑到 Tick 20 的逐字节对拍。启用 Presentation 与 GL 地图后端的 `dillen-map-renderer-windows-x64` 配置在 Debug / Release 均为 **44/44**（标准套件 43/43，纯 Standalone `dillen-headless-windows-x64` 28/28），`map_renderer_smoke` 在有图形设备的实机中通过而非跳过。Presentation 纵向管线、窗口渲染后端、Map Widget、独立 Presentation Fingerprint、稳定 Entity 拾取、最小输入闭环、文字渲染与选择高光均已达成。一个可操作的窗口 `dillen_map_viewer` 已可运行。Save / Load、Migration 续跑、长周期 Tick、多检查点与固定 Command Log Replay 已在 14187 Entity 地图世界上达成（§4.4.10，`world_map_durability_probe`）。**GUI 关闭/重建**（`presentation_lifecycle_probe`）与**窗口 Host 与无头路径的存档对拍**（`map_renderer_smoke`）也已达成（§4.4.10）。**§4.4.4 的全部验收门禁至此达成，地图基础可以正式冻结。**



#### 4.4.7 R1/R2：稳定 Entity ID 与公开 Capability 契约（已完成，2026-09-02）

§4.4.5 第 1、3、4 条的修复。

##### R1：拾取返回的是身份，不是图上的位置

`PickAt()` 仍然返回 16 位稠密栅格索引——那是 ID 附件装得下的东西，也是调色板的寻址方式。
问题从来不是索引，而是**把索引变回实体的方式**：

```
StableEntityId(namePrefix + std::to_string(index))
```

这不是查找，是「内容碰巧是这么拼的」这条假设。改名、换 Spawn 顺序、换语料重新生成，
世界照样加载、Tick、存档，而每一次点击都落在错误的省份上。

新的 `MapEntityIndex` 用**两半数据**拼出对应关系，各自待在该待的地方：

| 半边 | 来源 | 理由 |
| --- | --- | --- |
| index → source_id | 随栅格发布的 `map_province_ids` 资产（独立载荷 + 摘要，57 KB） | 它描述的是**栅格的编码**，属于表现层 |
| source_id → Entity | 走 `ComponentQuerySnapshot::FindOwners()` 读世界 | 世界本来就带 `source_id`，这半边合法地属于它 |

两半都不是约定。`ClientState::selected/hovered`、`MapIntent`、`MechanismPanel::Read`
全部改成按 `EntityId` 寻址；`ProvinceProjection` 的行仍是调色板的行号，但行 → Entity
的表来自 `MapEntityIndex` 而不是重新拼名字。

**这条门禁必须特别设计**，因为这份内容里命名约定**恰好成立**——把实现换回拼名字，
上面每一条断言都照样通过。唯一能分辨的办法是**让约定为假**：把 id 表里第 11 项和
第 4096 项对调，重新解析，两个索引解析到的 Entity 必须跟着换。走命名约定的实现对此
毫无反应。注入验证：换回拼名字后，探针报
「swapping two entries of the id table did not swap the Entities」。

##### R2：按钮说的是契约，不是动词

`MapIntent::Kind::AdjustLevel` 没有了。此前它是这个通用头文件里一个只含一个业务值的枚举，
在控件编译器里跟字符串 `"adjust_level"` 比较——Demo 的词汇写进了引擎，公开契约被整条绕过。

**一条硬约束先说清楚**：`MechanismCommandOperation` 的 8 个变体是**冻结**的，
不能为了 UI 加第 9 个。所以路线不是发明新的 Command，而是用已有的机器：

按钮在布局里声明 **Capability 契约 + 契约自己声明的 operation + 字段 + 增量**：

```
button = { text = "+1"
           capability = dillen.map.site_development
           capability_version = 1
           operation = adjust_level
           field = level
           amount = 1 }
```

**三道各自独立的检查**，缺一不可：

1. **包声明过要用它**——`requires` 里必须有同名同版本的 `capability` 条目，否则编译期拒绝。
2. **Ruleset 确实发布了它**——`FindCapability(id, version)`，且 `operation` 必须在
   契约自己的 `operations` 里，否则包可以随便发明动词而契约形同虚设。
3. **被命令的实例公开提供它**——`MapCommandTranslator::Translate` 比对该 Definition 的
   `providedCapabilities`。这一条是前两条都盖不住的：**一个从未声明提供该契约的机制，
   UI 就是够不着，名字对得再齐也没用。**

通用层现在知道的是 capability、operation、字段、增量——全是 Kernel 概念；
它不再知道「生产等级」是什么。`MapCommandSpec` 从七个字段缩到两个
（Definition + 角色名），而 Definition 来自编译好的视图。

##### 又一次「因为错误原因通过」，而且犯了两遍

第一版的「`requires` 对 capability 是承重的」测的是 `dillen.map.undeclared`——
这个名字 Ruleset 里也没有，所以是 Ruleset 查找先失败，对 `requires` 什么都没说。
把 `declared` 检查注入掉，断言依然全绿。

改成「删掉声明、保留使用」之后**还是不discriminating**：版本号原本取自 requires 条目，
声明一删版本变成 0，Ruleset 在版本 0 上查找失败——两道检查坍缩成了一道。

真正的修法是让两道检查**互相独立**：版本号改由**控件自己声明**，
Ruleset 那道题就在控件要的版本上回答，`requires` 那道题单独问。
这之后同一注入立刻报错。

这是本项目第三次栽在同一件事上（角色写入没进黄金夹具、`requires` 对字段、
`requires` 对 capability）。**判据已经很清楚：一条拒绝性断言，必须让被测的那道检查
成为唯一可能失败的那道。** 否则它只是在测别的东西。

##### 门禁

`control_tree_probe`：**17 处编译期拒绝**（新增：契约未声明的 operation、
包未声明使用的 capability、无人听说过的 capability），加 id 表对调、
Entity 往返、以及从另一侧验证的契约检查（伪造一个 Definition 未提供的 capability，
必须被 `CapabilityNotProvided` 拒绝）。
`map_command_probe`：14187 个省份仍全部解析，两条路径 4074093 字节存档逐字节相同。

**注入命中**：命名约定回归、契约提供未检查、operation 未检查、`requires` 未查。


#### 4.4.8 性能与边界审查（已完成，2026-09-02）

五条人工审查发现，逐条修正。

##### 1. 每帧同步拾取造成流水线停顿

悬停要连续采样，而 `PickAt()` 是同步回读：CPU 向 GPU 要一个它还没画完的像素，
然后阻塞等它画完——**为了移动一个高亮，每帧一次完整流水线停顿**。

改成**两个 Pixel Pack Buffer 轮转**：`RequestPick()` 把回读发进其中一个（此时
`glReadPixels` 的目标指针是缓冲内偏移而不是内存地址，调用变成异步的），
下一次调用去 map 另一个——至少一帧前填好的那个。一个缓冲不行：map 它就等于等
刚刚发进去的那次传输。

**两个入口而不是一个**：`RequestPick`/`LastPick` 的答案晚一两帧，对光标不可见；
点击必须精确，所以点击仍走同步的 `PickAt`。

踩的坑:PBO 只按像素大小分配了 2 字节，而 `GL_PACK_ALIGNMENT` 默认 4 会把一行补齐，
传输**静默什么都不写**，异步拾取一直返回 0。现在分配 4 字节并显式把对齐设为 1——
两处都做，让它不依赖任何一处写对。

##### 2. 窗口不可调整大小

`SDL_WINDOW_RESIZABLE` 加上，但真正的工作是 `BuildTargets()`：
颜色、ID、深度三个附件按新尺寸重建。只加标志不重建比固定尺寸**更糟**——
地图会画进旧尺寸的缓冲，拾取会读到光标已经不在的像素。
监听的是 `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`（drawable 尺寸，不是窗口尺寸：
高 DPI 屏上两者不同，而这里每一个像素量都是 drawable 坐标）。
重建时把在途的拾取请求作废——它是对旧附件发的，答案指向一个不再存在的像素。

##### 3. GL 冒烟测试进 CTest

此前它**不在清单里**且在没有 GPU 时返回 0。两件事叠起来的后果是：
一台**能**跑它的机器也从来不跑，渲染后端的回归可以一路绿到底。

现在注册进 CTest，并用 `SKIP_RETURN_CODE 77`：没有 GPU 或没有显示器时退出 77，
CTest 报「Skipped」——这是唯一诚实的答案。返回 0 让「跑不了」和「跑通了」无法区分。
渲染器配置现在是 **44/44**（当时 39/39）。

##### 4. 字体图集只支持 ASCII 32–126

三样东西：**UTF-8 解码**、**任意且可不连续的码点区间**、**分行装箱**。

区间用 `codepoints = 32-126,0x4E00-0x9FFF` 声明，因为有意义的区间**不连续**：
中文界面要拉丁标点和 U+4E00 起的一块，中间两万个码点一个不要，单个 first/last
说不出这件事。

装箱改成 shelf：一行放满就换行。图幅上限 **4096×4096**（一张即可——
常用汉字约两万个字形，UI 尺寸下约 540 万覆盖像素，对 4096 方阵的 1670 万绰绰有余；
排成一行则是 25 万像素宽，根本不是任何纹理）。装不下**明确拒绝而不是截断**——
静默丢掉区间尾部，正是「字体恰好缺了没人测过的那些字」的来源。
上限可由包声明（`atlas_max_width`），既为纹理限制更小的设备，也为了让换行本身可测。

**字体没有的码点必须拒绝**：`FT_Load_Char` 对未映射码点会成功返回 .notdef 空心框，
接受它等于允许包声明任意区间然后得到一堆方框——正是这一层在别处一直拒绝的替换。

##### 5. 没有真正的 `DILLEN_BUILD_PRESENTATION` 边界

「表现层可选」此前只是**说法**：纯 Standalone 配置照样编译 FreeType 和整个表现层。
现在是一个真实配置——`DILLEN_BUILD_PRESENTATION=OFF` 下没有表现层目标、
没有依赖它的探针、也不配置任何只为它存在的第三方源码。
实测：纯 Standalone **28/28** 且构建树里没有 `third_party`；完整配置 38/38。

这条让 §4.4.0.4 的「可删除性」从断言变成**可检验的**：它不再是「没人链接它」这句话，
而是一个每次都能构建出来的配置。

##### 门禁与注入

`map_renderer_smoke` 新增：三次 resize 后中心与角落像素仍可寻址、
异步拾取的结果必须等于同一像素的同步结果。
`text_atlas_probe` 新增：UTF-8 解码七个用例（含截断与非法续字节，
畸形输入只花一个替换字形而不是一个不终止的循环）、不连续区间、
区间之间的空隙真的是空隙、窄图幅强制分行后字形框互不重叠且都在图幅内、
字体缺失码点被拒、畸形区间列表被拒。

**注入命中**：不换行（用 256 宽图幅强制才测得出——默认 4096 下拉丁区间根本不换行，
只能用默认值的门禁无论换不换都会通过）、接受 .notdef、UTF-8 按字节解码。


#### 4.4.9 第二轮审查修正（已完成，2026-09-02）

##### 1. 宿主仍写死包里的名字

`dillen.map.region`、`dillen.map.geography/source_id`、角色 `province` 仍在
`main.cpp` 里。前两个其实**已经在 id 表资产的属性里**（R1 放进去的），
只是宿主没读回来；角色则完全没有出口。

- 角色进 **Presentation Binding**：`ui_binding` 的 `properties` 新增
  `subject_role`，编译进 `CompiledPresentationView::subjectRoleName`，
  宿主用 `tree.SubjectRole()`。此前那个字符串字面量意味着一个包只能被
  「用同一个词表达同一个意思」的包替换。
- 实体类型与组件字段从 `MapEntityIndex::Spec()` 读回——那是 id 表资产自己的声明。

**现在 `main.cpp` 里剩下的包名只有 Root Ruleset 名和包路径**，
其余机制 / Definition / 字段 / 实体类型 / 组件 / 角色全部来自包。

##### 2. 稳定 ID 转换发生在宿主而不是 Map Widget 内部

`PickAt()` 返回 uint16 稠密索引，每个画地图的宿主各自把它转成实体——
把地图上**唯一不是位置的东西**（身份）放到了产生它的控件之外，还让每个宿主重复一遍。

`MapRenderer::SetEntityIndex()` + `PickEntityAt()` / `LastPickedEntity()`：
转换回到控件自己的 API 里。`PickAt` / `LastPick` 保留给后端自己的门禁——
它们必须能断言栅格索引，因为那才是 ID 附件里装的东西。

##### 3. 调色板固定 128×128

那是一个**渲染侧的 16383 上限**，内容看不见、没人报告，
多一个省份就会静默绕回到别人的颜色上。

尺寸改为由省份数推导（每省一格 + 第 0 行「无省份」，向上取到 2 的幂），
着色器里的 `128` 换成 `uPaletteSide` uniform，调色板边长和容量由
`PaletteSide()` / `PaletteSize()` 告诉调用方。

**门禁放在无头探针里而不是 GPU 冒烟里**，因为这条性质是算术而不是 GPU 行为——
而且这份地图只有 14187 个省，128×128 = 16384 恰好够用，**冒烟测试根本分辨不出来**
（把边长改回固定 128 注入，冒烟照样全绿）。
`PaletteSideFor()` 做成自由函数，`province_projection_probe` 用
0 / 1 / 255 / 14187 / 16383 / **16384** / 16385 / 65534 各测一遍：
既够用、是 2 的幂、又不比需要的大一倍。同一注入立刻报出 9 处失败。

**剩下的真实上限被明确拒绝而不是绕回**：ID 附件是 R16UI，最多 65534 个省份，
超过时 `Open` 直接拒绝并说明——抬高它是格式变更（R32UI 加更宽的回读），不是改个常数。

##### 4. 资源路径缺 Windows 规范化检查，摘要只查长度

路径检查只认识 `/` 和 `:`，而这个解析器**在 Windows 上也跑**——
`..\secrets.bin`、`skins\..\secrets.bin`、`\\host\share\r.bin` 在真正能解析它们的
系统上全部放行。现在按**段**检查（而不是整串找 `..`，那会误伤 `world..v2.bin`
这种合法文件名）：反斜杠也是分隔符、盘符、UNC 根、空段、`.` 段、`..` 段一律拒绝。

摘要此前只查 64 个字符——所以六十四个字符的散文是合法声明，
要到后面比对字节时才失败，而那时的报错说的是「字节不匹配」而不是「声明有问题」。
现在逐字符验 `[0-9a-f]`，且**只接受小写**：大写是同一个摘要的第二种拼法，
而需要归一化的比较就是会忘记归一化的比较。

端到端触发的诊断码 22 → **30**。

##### 门禁与注入

四种配置全绿（当时的数字；现为 43 / 44 / 28，见 §4.4.10）：完整 **38/38**、渲染器 **39/39**、纯 Standalone **28/28**、Debug 38/38。
`map_renderer_smoke` 新增：控件的实体拾取（同步与异步）必须与它自己的栅格索引一致、
调色板容量必须大于省份数。
`province_projection_probe` 新增调色板边长推导。
`authoring_diagnostic_contract_probe` 新增八条路径与摘要拒绝。

**注入命中**：控件的实体拾取偏移一位、调色板边长写死 128（在无头探针里，
GPU 冒烟测不出来）、路径与摘要的每一条拒绝。


#### 4.4.10 第三轮审查修正与收尾（已完成，2026-09-03）

##### 1. 地图规模的耐久性门禁

Save / Load、Migration、Replay 全都只在 Demo 0.5 那个三实体世界上证明过——
那是对**代码**的真实证明，对**规模**则什么都没证明。只在规模下出现的失败，
恰恰是没人为它写小测试的那些：溢出的下标、某个尺寸以上会重排的容器、
把一次检查点变成一分钟的按实例成本。

新增 `world_map_durability_probe`，在 14187 实体世界上：

- **一份固定 Command Log**（8 条，跨全图、跨全程，含同省重复与延后一 Tick 的调度，
  所以存档时 Inbox 里带着状态而不是恰好为空）
- **四个检查点**（Tick 4 / 8 / 12 / 16）各自存档、载入新会话、续跑到 20，
  必须与直通跑出**逐字节相同**的存档
- **Replay**：同一份 Log 经 `DeterministicReplayService` 走另一条代码路径，
  终局存档必须相同；跑两遍必须完全一致
- **Migration**：带旧指纹的镜像经迁移恢复后**继续跑到底**，落在同一份字节上

最后一条的门禁不是「迁移后的字节能读」，而是「经过迁移的世界**继续运行**后
落点与从未迁移过的一致」——那才是玩家在乎的，也正是只查格式的检查会漏掉的。

**注入命中**：续跑时漏掉一个 Tick、迁移后少跑一个 Tick。
注意其中一条的输出：**字节数完全相同（4074093 = 4074093）而内容不同**——
只比数量的断言会全过。

##### 2. 生成器混业务

`province_content_emitter` 一次调用产出四个包：地理、生产机制、算法、
Capability 契约和一个两按钮面板。那是一个 demo 生成器，
用「地图 Adapter」的名字发布它，意味着以后每一张地图都会焊着一份 demo 玩法出厂，
而唯一发现这件事的办法是读九百行。

玩法降级为**可选的 `DemoProductionSlice`**，按名字说明它是什么。不给它，
产出就是一张地图：契约、地区、边界、栅格、id 表、能加载它们的 Ruleset，
**别的什么都没有**——不是空的机制包，是文件根本不存在。

`province_map_emitter_probe` 加载的正是这个产物。**关键是那条否定断言**：
「地图能加载」对一个偷偷仍然生成机制的实现同样成立，
「世界里有零个机制实例」不会。

拆分后重新生成 `Dillen-Game`，内容摘要 `c606a314…` **逐字节未变**。

##### 3. 没人用的 MapPoint 渲染目标

正式宿主用省份质心做缩放锚点，(u,v) 附件每帧照写。改成 `mapPointReadback`
**默认关闭**：产品路径一分不付，冒烟测试显式打开——它是唯一能精确回答
「这个像素在地图的哪里」的东西（任意曲率下形变不可解析求逆），
用来断言居中后屏幕中心显示的就是相机经度。关闭时 `DrawBuffers` 该槽传
`GL_NONE`，着色器仍写但被丢弃，一个着色器服务两种配置而不是两个会各自漂移。

##### 4. 收尾

- **质心性能**：经度只取决于 x，原实现却对 1210 万像素逐个调 `sin`/`cos`
  去算 5616 个不同的答案。改成按列查表（90 KB），全尺寸构建 **17 ms**，
  并加了预算门禁——它防的是数量级，不是百分比。
- **质心自检**：声明尺寸与解码像素数不符会越界索引，
  「加载器本该拦住」不等于拦住了；现在直接拒绝。
- **状态文字**用 `client.viewportHeight` 而不是初始高度，缩放后跟着走。
- `map_renderer_smoke` 的 C4456 遮蔽（两处 `picked`）改名消除，
  全部配置零警告。
- **正式 Preset**：`dillen-map-renderer-windows-x64` 与
  `dillen-headless-windows-x64`（`DILLEN_BUILD_PRESENTATION=OFF`），
  各带 Debug/Release 的 build 与 test preset。四种配置不再依赖手敲
  `-D` 参数。

##### 门禁

**43/43**（标准）、**44/44**（渲染器）、**28/28**（纯 Standalone）、
Debug 43/43，四种配置零警告。

##### 5. §4.4.4 的最后两条

**GUI 关闭与重建**（`presentation_lifecycle_probe`，无头）。这条听起来是一件事，
其实是两件不同的失败：世界会不会依赖表现层；以及重开的界面会不会拿着它自己留下的
旧状态。

做法是两个会话跑同一份命令，其中一个的**整个表现层被建起、销毁、再建起**——
Tick 4 关掉，Tick 9 重开。两条断言：

- 被看过、关掉、重开、又看过的世界，与**从没有人看过**的世界**逐字节相同**
- 重开的界面显示的内容，与**全程没关过**的界面**完全一致**——
  包括它缺席的那四个 Tick 和第二批命令

还有一条防空比较的断言：五个被观察省份都必须显示非零 level，
否则上面那条可能只是在比对两组空白。

**窗口 Host 与无头路径的存档对拍**（`map_renderer_smoke`）。这条只能在这里做——
套件里其他所有对拍比的都是**两条无头路径**，对「绘制会不会改变世界」什么都没说。

它可能会：后端每帧读一次快照，一个握着可变引用、或为拿快照而自己 Tick、
或捡起了自己的命令的渲染器，会产出一个取决于「有人看了多少次」的世界。
所以同一份命令跑两遍——一遍每 Tick 绘制、拾取、present，一遍没人看——
比字节：**4074093 字节完全相同**。

至此 §4.4.4 全部门禁达成，地图基础可以正式冻结。

#### 4.4.11 第四轮审查修正（已完成，2026-09-03）

封存前的最后一轮。五条里有一条是**门禁本身在说谎**，那条最值得记。

##### 1. Migration 门禁是假阳性

`world_map_durability_probe` 的迁移段先把陈旧指纹改回当前值再调 `Restore()`：

```cpp
persistence::RuntimeSaveImage carried = legacy;
carried.identity.rulesetFingerprint = current.rulesetFingerprint;   // ← 这一行
```

于是 `SameRuntimeSaveIdentity(image.identity, target)` 为真，
`Restore()` 直接跳过 `migrations->Migrate()`——**整条迁移一次都没跑**。
而下面每一条断言依然成立：一个不需要迁移的镜像本来就能恢复、能续跑、
能落在同一份字节上。门禁全绿，测的是空气。

我当时还写了一条注释替它解释（「指纹由 Restore 从目标 Catalog 填回」）。
实情相反：`RuntimeMigrationRegistry::Migrate()` 自己执行
`candidate.identity = step.target`，所以**步骤根本不需要碰指纹**，
探针更不该替它碰。

改正三处：

- 陈旧指纹**原样送进** `Restore()`；
- 断言 `restored.migration.status == Migrated` 与
  `appliedSteps == {"dillen.map.world.v0_to_v1"}`——
  一个没发生的迁移不能报告它发生了；
- 迁移步骤改为**真的走一遍镜像里的机制并报出条数**，断言它等于世界里的
  14187。原来的 lambda 只判 `mechanisms.empty()`，
  注释却说「要触及 14187 个」，那是注释在替代验证。

**注入**：把那一行原样放回。三条断言同时报错，其中
`the migration step saw 0 mechanisms, the world holds 14187`
直接指出步骤没跑。

##### 2. GL 资源的关闭与重建没被覆盖

`presentation_lifecycle_probe` 销毁并重建的是 **CPU 表现层对象**，
它无头运行，`MapRenderer` 一次都没出现。而同进程里真正难以拆干净再建起来的
恰恰是 GL 那一侧：上下文、着色器程序、索引纹理、调色板、渲染目标、
像素打包缓冲。任何一个被跨 `Close` 复用或泄漏，第二次 `Open` 要么失败，
要么画出上一张地图。

`map_renderer_smoke` 末尾补一段：记录当前相机下的拾取与颜色 →
`Close()` → 同进程 `Open()` → 重新上传调色板与 Entity 索引 → 重绘 →
要求**拾取、颜色、Entity 三者与关闭前一致**。
只比拾取会被「重开后一片黑」蒙混过去，所以颜色也比，且要求非零。

**注入两次**：

1. 先让 `Open()` 在 `impl_ != nullptr` 时直接返回 Ok。**没被捕获**——
   因为 `Close()` 会 `impl_ = nullptr` 并销毁窗口和上下文，这段注入是死代码。
   它对门禁什么都没证明，记在这里是因为**一次没打中的注入不等于门禁有效**。
2. 换成只在第二次 `Open` 才发作的形态：给索引纹理上传加一个
   `static bool uploadedOnce`。三条断言同时命中——
   `picks 0 where it picked 12970`。

##### 3. 其余三条

- **状态文字**仍用初始 `options.windowHeight`（面板已经用
  `client.viewportHeight` 重排了，文字没跟上）。§4.4.10 写成已改，
  是备忘录先于代码。现已改正，两者一致。

  这一条**没有门禁**，也正是它能漂的原因：`dillen_map_viewer` 是 `apps/`
  下的宿主，没有测试覆盖它的文字排布。为一行取值抽出可测的布局算术不值得，
  所以它只经**人工核对**（`client.viewportHeight` 在
  `input.resized` 分支里更新，初值取 `options.windowHeight`）。
  记在这里，是为了不让「已改正」被读成「已被门禁守住」。
- **备忘录自相矛盾**：一处写耐久性「待办」，一处写「全部达成」。
  前者是路线重置时写的，已随本节更新。
- **C4996**：`world_map_content_probe` 的 `std::getenv` 在 MSVC 下报
  C4996，与「零警告」不符。改用 `_dupenv_s`（MSVC）/ `std::getenv`（其余），
  而不是给整个 target 开 `_CRT_SECURE_NO_WARNINGS`——
  那会把这一行的警告关成所有文件的警告。

  **为什么之前没看见**：增量构建不会重编未改动的文件，警告只在编译时产生。
  所以「零警告」只有**全新构建**才算数。

##### 4. 「零警告」本身是错的，被这条线索牵出来

C4996 只是露出来的一角。把四个构建目录**清空重建**之后，
Dillen 自己的代码另有五条警告，全部被增量构建藏了起来：

| 位置 | 警告 |
| --- | --- |
| `text_atlas.cpp:343` | C4456 `declared` 遮蔽 |
| `text_atlas.cpp:460` | C4456 `index` 遮蔽 |
| `text_atlas_probe.cpp:374` | C4456 `quads` 遮蔽 |
| `text_atlas_probe.cpp:597` | C4456 `narrow` 遮蔽 |
| `bytecode_transaction.cpp:489` | C4267 `size_t` → `uint32_t` 可能丢失数据 |

最后一条不是噪声。`set_component_field` 按绑定 Entity 数收费，
`Consume()` 收 `uint32_t`，而 `bound.size()` 是 `size_t`：
截断转换会把一个巨大的槽**回绕**成很小的收费——
恰好是预算唯一不能出错的方向，因为按同一段代码自己的注释，
「指令预算是一次算法调用能提交多少工作的唯一上界」。
改为**饱和**而非截断：大到溢出的槽必然耗尽任何预算，那才是正确答案。

遮蔽的四条按就近改名消除（`declaredWidth` / `glyphIndex` /
`panelQuads` / `narrowAsset`）。其中 `panelQuads` 一处要连同同一块里
后续所有引用一起改——只改声明会让那些引用**静默落到外层那个同名变量上**，
编译器这次报了类型错误，但换成类型相同的两个变量就不会报。

**结论写进规矩**：此后「零警告」一律以**清空重建**为准。
第三方 vendored 代码（FreeType 的 5 条 C4819，源文件含 CP936 无法表示的字符）
不属于 Dillen 代码，不计入，也不修改上游文件。

##### 门禁

四配置**清空重建**、Dillen 侧零警告：**43/43**（标准）、**44/44**（渲染器）、
**28/28**（纯 Standalone）、Debug 43/43。

#### 4.4.12 HOI3 地图表现复原 checkpoint（2026-09-14）

本节同步的是 **2026-09-14 地图 checkpoint**，不撤销 §4.4.10—§4.4.11 对
2026-09-03 通用地图基础的冻结结论。当前地图业务以复原 HOI3 原版表现为主；
Dillen 自有地图源尚未建立，政治历史状态解释等待解释器推进。

##### 已落地的地图表现能力

| 子项 | 当前事实 |
| --- | --- |
| 基础地图与身份 | HOI3 省份栅格可生成 14187 个稳定地理 Entity 和 41693 条邻接；原始省份 ID 纹理继续只负责精确拾取，不参与过滤。 |
| 统一几何事实源 | `MapBoundaryTopology` 从省份、地形和内陆水体栅格一次性生成表现 surface 与 canonical edges；填色 surface、province / region / country 边界投影、岸线分类和边界 lookup 不再分别重建几何。`map_line_mesh_probe` 已覆盖共享端点、分级投影、海岸不产生省份边界，以及 province coverage ribbon 与 canonical line 共源。 |
| Province / Region / Country border | 三层均走 CPU 分类与 ribbon 路径，并使用 HOI3 `borders.tga` 的方向 / 覆盖 atlas；低层边界会排除被高层接管的同段，避免在节点处重复叠加独立端帽。Region 分组只接收 `region.txt` 中 `#SF-Editing` 之前的定义，当前源标记位于第 9130 行。结构性重合已经有门禁，但线宽、颜色、country 虚线相位和极端拐角是否达到原版像素级观感仍只有人工对照，不得写成“完全一致”。 |
| 岸线 | 不绘制额外可见海岸 border。Importer 从 HOI3 `quad_index.bin` / `all_quads.bin` 的 terrain + beach 三角形生成 5616×2160 land-coverage raster；当前 4×4 supersampling 产生 17 个连续覆盖等级，RLE 载荷可还原 12130560 像素。主材质用该连续覆盖柔化陆海填色，省份分类 ID 仍保持最近邻 / 整数语义。 |
| 河流 | 河网中心、法线、宽度和两套纹理坐标在 CPU 生成 ribbon；GPU 只做投影展开和 `river_body` / movement / water-colormap 合成。每条 strip 共用同一世界循环偏移，已避免特定缩放和地图横向 wrap 时各顶点选择不同周期。当前仍保留一个非 CTest 的临时 `river_ribbon_probe` 诊断程序，说明河流实现可用但尚未完成诊断工具清理。 |
| 地表材质 | 已接入 terrain raw atlas、terrain alpha、远 / 中 / 近 colormap、政治 relief、ocean、base、grain、sea normal、shimmer、overlay 与 water blur；政治地图模式可保留近景地形细节。 |
| 查看器 | 政治查看器、地形层切换、相机、拾取和右下角 minimap 均保留；minimap 按窗口尺寸重排并显示相机 locator。 |
| 天气 | 旧 HOI3 天气 DDS 解码、天气资产类型、GL texture-array / billboard pass、查看器预览与生成资产已经全部删除。新天气纹理源接入前必须先重新确定 draw order、混合、遮挡和缩放契约，不能复用已删除的矩形 billboard 方案。 |

##### 明确暂缓且不计入地图渲染封存门禁

1. 新天气纹理及其状态来源；
2. 政治地图历史状态解释与正式 Mapping，由解释器 / Mapping Profile 推进后提供；
3. 战争迷雾、文字层和对象层，它们等待解释器产出稳定数据与资源引用；
4. Dillen 自有地图源及其美术规范。

这些项目会形成新的上层输入或独立 pass，不应迫使已经统一的 province 几何、边界拓扑、
岸线 coverage 和河流 ribbon 再次改写。接入时只能扩展既有接口，不能另建第二套省份或边界几何。

##### 当前门禁与封存裁决

2026-09-14 本机实测：`build-render` Debug **完整构建成功**；CTest **47/47**；
启用 HOI3 Compatibility 的 `dillen_hoi3_1936_import` 定向编译通过。

本次恢复完成两项根因修复：

1. HOI3 `quad_index.bin` / `all_quads.bin` 的解码与 coverage 生成迁入
   `compatibility/hoi3/worldbuilder`；通用 `ProvinceContentEmitter` 只校验并写出来源无关的
   `landCoverageByPixel`，`architecture_guard_probe` 恢复通过。
2. 正式 `Dillen-Game` 由当前 emitter 重生成其拥有的地图目录，Gameplay / Presentation
   夹具与 Package、Ruleset、Asset 声明重新一致，地图装载链全部恢复。

**裁决**：当前地图实现已建立**可回退、可审查的绿色 checkpoint**，可以暂时封存并转入
只修回归的维护状态。原版 / Dillen 同地点同缩放截图仍应继续积累为人工视觉基线；
临时 `river_ribbon_probe` 仍是诊断工具，不应被误称为产品接口，但二者不再阻塞本次源码 checkpoint。

新天气纹理、历史解释、战争迷雾、文字层和对象层**不是本轮底层渲染暂存的阻塞项**；
它们是未来解除暂存后按稳定接口追加的工作。除修复上述门禁、严重视觉回归或接入这些新输入外，
不再继续调整 province / region / country 的 canonical geometry 与已稳定材质参数。

解释器后续工作不得借地图复原之名改变 Kernel 的抽象边界：语义必须由模板、Package、
Mapping Profile 与 Compatibility 自定义，Kernel 不硬编码任何游戏核心业务；HOI3 可表达内容在
数学上只能是通用 Kernel 内容模型的真子集，不能反过来成为 Kernel 的类型系统或执行语义来源。

##### 地图硬编码审计与源文件归并（2026-09-14）

当前审计结论必须分层表述，不能笼统写成“完全没有硬编码”：

1. `src/kernel`、`src/world`、`src/runtime` 与通用 `src/presentation` 中没有国家、所有权、
   1936、HOI3 规则或 Gameplay Action；GLSL、边界拓扑、ribbon、coverage 与材质混合是
   通用渲染实现，不是游戏核心业务。
2. `ProvinceContentEmitter` 中仍保留显式 opt-in 的 `DemoProductionSlice`。HOI3 地图导入已
   `slice.reset()`，所以该演示玩法不会进入 HOI3 地图世界，但这段生产站点演示生成器本身仍是
   通用 Adapter 中的业务债务；大规模解释器重构前应迁往 Demo / fixture 边界。
3. `apps/political_viewer` 是专用 1936 查看器，仍显式挂载 HOI3 Package / Ruleset，并为状态栏
   查询 country ownership / identity；边界颜色、宽度和 atlas 单元也是该查看器的表现常量。
   这些内容没有进入 Kernel，但若查看器要升级为通用产品宿主，必须改由 Presentation Package
   与 Mapping Profile 提供，不能继续扩散。
4. `apps/hoi3_1936_import` 中的 HOI3 文件名、栅格编码和 atlas 布局属于 Compatibility 的
   来源适配约定，允许存在；通用 emitter 的输入路径仍全部可注入。

地图输入现统一以 `Dillen-Game/map/source` 为唯一源根：当前消费的材质位于 `terrain/`，
地形、边界、岸线、河流和水体的 11 个原版 FX / include 已从
`presentation/corpus/hoi3/gfx/FX` 迁至 `map/source/fx/hoi3`。这些 D3D9 FX 是规则证据，
不由 Dillen 运行时直接编译；生成的 `.dtexture` / `.dasset` 仍属于 Presentation 输出，不能
倒搬回 source。`world_map_content_probe` 同时门禁新路径存在和旧路径消失，防止形成第二源根。

#### 4.4.13 位图预烘焙字体（已完成，2026-09-18）

`TextAtlas` 原先只有 TTF 一条路：Package 发字体，运行时按需求像素尺寸栅格化，**刻意不发
atlas**——烘焙会把接口钉死在单一尺寸上，而运行期选尺寸正是 vendored FreeType 的全部理由。
本轮加的是相反的一条路，理由也是相反的：`Dillen-Game/presentation/fonts` 里的语料 UI 字体
**只有烘焙结果，没有可回溯的轮廓**，位图本身就是源。两条路的产物必须落进同一个 `TextAtlas`，
下游任何地方都不该能分辨一个字体来自哪条路——这是本轮真正要守的性质，探针按它写。

- **格式分派**：`presentation_asset` 的 `properties.format`。`truetype` 走旧路，`bitmap` 走
  `LoadBitmap`，其余一律拒绝。**OTF 目前被这一条字符串相等挡着**（FreeType 本身能读），
  放开它是单独一次决策，不在本轮顺手做。
- **双载荷摘要**：位图字体是**两个文件**（`.fnt` 描述符 + `.tga`/`.dds` 页图），所以资产要
  `asset_digest` 和 `page_digest` 两个摘要，且**两个都在解析前校验完**。把变异过的字体喂给
  字体解析器正是没人想要的那类输入，这条规矩和 TTF 路一致，只是要守两份。
- **矛盾属性直接拒绝**：`bitmap` 资产若同时写 `pixel_size` / `codepoints` /
  `first_codepoint` / `last_codepoint`，一律判 `AssetInvalid`。这些字段的语义是"**请栅格化
  成这样**"，而烘焙字体没有这个自由度——静默忽略会让作者以为自己控制着尺寸和字符集。
- **基线换算**（本路唯一真正的坐标转换）：BMFont 的 `yoffset` 从**行框顶部向下**量，bearing
  从**基线向上**量，`base` 是两个原点之间的距离，所以 `bearingY = font.base - glyph.yOffset`。
  这一步错了每个字都会坐在错误高度上，而截图里几乎看不出来——故障注入（直接用原始 `yoffset`）
  被探针抓住后已回退。
- **页图采用**：页图整张成为 atlas，coverage 取自 alpha 通道。语料描述符**没有 `chnl` 字段**
  （那是后期 BMFont 修订），所以通道只能由图像读取端决定，不能从描述符读。

**三条来自真实语料、手写 fixture 必然写不出来的事实**（这也是探针驱动真文件而非 fixture 的原因）：

1. `Arial16chi.fnt` 的 `charset="GB2312"`，但 **`char id` 是 Unicode 码位，不是 GB2312 内码**。
   charset 说的是"烘焙了哪些字"，不是"id 怎么编码"。这条若判反，每一次 CJK 查表都会静默落空，
   所以探针断言落在 Unicode Han 区的字形数 > 10000。
2. 该描述符的 24,640 条 `char` 行里有 **1,016 条是代理对半区**（U+D800..DFFF）——烘焙器遍历了
   16 位码元空间。**跳过而非拒绝**：没有合法 UTF-8 能解码出代理半区，这些框永远无法被任何字符串
   寻址，丢掉不损失任何可达内容；为它们拒收整个文件则会让语料里唯一的中文字体不可加载。
   非字符（U+FDD0..FDEF）保留——它们能解码，丢弃就成了对内容的判断而非对可表示性的判断。
   最终 23,624 个字形，探针按这个数字门禁。
3. 语料 TGA 页是**底行在前**（bottom-origin），`.fnt` 的框坐标却是顶行原点。靠既有 TGA/DDS
   解码器统一归一化为 top-row-first RGBA8 解决——这正是当初让两个解码器都归一化的回报。
   探针不只断言 'A' 的框位置，还统计框内覆盖像素**既非全 0 也非全满**：全 0 意味着读错通道或
   上下翻转，全满意味着框根本不在描述符说的地方。

**刻意不做的两件事**：Kerning 对被读过即丢（`Arial12.fnt` 有 65 对）——`GlyphMetrics` 没有地方
放"一对"，`Measure` / `LayoutText` 也不施加；丢掉只损失一点拉丁字距保真度，假装携带而无人施加
损失更大。另一件是上面说的 OTF。

门禁：`bitmap_font_probe` 驱动真实语料两个字体端到端（Arial12 / TGA 页 218 字形，
Arial16chi / BC2 页 23,624 字形），并对**烘焙了的字解析得到、没烘焙的字必须取不到**做双向断言
——后者是语料事实（这个字体有 U+56FD、U+4EBA，没有 U+4E2D），不是缺陷，正好让"atlas 只回答
被烘焙过的字、不凭空造框"这条契约免费得到验证。

##### 4.4.13.1 字体 Package（已完成，2026-09-18）

上面证明的是**格式**能用；字体文件当时还落在所有 Package 根之外，仓库里没有任何声明可以出错，
也就没有任何东西能进构建。本节把 `Dillen-Game/presentation/fonts` 变成真正的 Presentation
Package：`packages/fonts.dpackage` + `assets/` 下 44 个 `.dasset`，每个 face 一份。

- **目录形状不是审美而是契约**：文件目录的 include pattern 是 `assets/**/*.dasset` 与
  `packages/**/*.dpackage`（写死在 `authoring_pipeline.cpp`），而资产路径**不得含 `..`**——
  两条合起来意味着载荷必须落在 `assets/` 之下。所以 99 个字体文件从 `fonts/` 移到了
  `fonts/assets/`（`OFL.txt` 留在包根，它是文档不是资产）。这与 map_world 的既有形状一致
  （`assets/ui_font.dasset` + `assets/fonts/ui.ttf`）。
- **两个 `.gitattributes` 漏网扩展名**（与当年 `.drelationdef` 完全同类，glob 是精确匹配）：
  - `*.dasset` **在 content_digest 集合里却没被钉 `eol=lf`**，一直靠 `* text=auto`。
  - `*.fnt` 是纯文本 CRLF，而 `asset_digest` 取的是**工作区字节**——被规范化成 LF 后，
    Linux checkout 会把语料里每个位图字体判成"已篡改"。这一类**必须 `-text`**，方向与
    authoring source 相反：它们不是我们有权规范化的文件。
    `.tga/.dds/.DDS/.ttf/.otf` 以及 `.dtexture/.dmapbytes/.dmapindex/.dprovinceids`
    一并显式化——它们今天被判为 binary 只是因为含 NUL 字节，是巧合不是保证。
- **补上 `page_asset` 的路径包含性校验**：`asset` 由 Parser 守着（不许绝对路径、盘符、
  `..` 段，且按 Windows 与 POSIX 两套规则写），但 `page_asset` 是**同一份声明里的第二个载荷
  路径**，走的是开放的 `properties` string map，Parser 无从校验——于是它此前完全没被守。
  校验改放在 `LoadBitmap` 里解析路径的那一步，探针对四种写法（两种 `..` 拼法、POSIX 绝对路径、
  Windows 盘符）逐个断言拒收。

`font_package_probe` 与 map_world Package **同时挂载**（资产表是共享的扁平表，两个
Presentation Package 同时供货此前从未被跑过），断言：44 个 face 全部加载、34 张 TGA 页 +
10 张 DDS 页（两种页格式都被真实覆盖）、共 214,932 个字形、map 包自己的 truetype 字体不受影响。

**逐 face 的配对校验是这个探针的核心**，因为手写声明最容易错的就是"描述符配错页图"：
对每个 face 统计**有面积的字形框中有墨的比例，要求 ≥95%**。故障注入把 `Arial12.fnt` 指向
`Arial12_bold.tga`（同 face、同尺寸、同 128×128 页，是最难分辨的一种错配）——
132/216 = 61%，被抓住。注意"**至少一个字形有墨**"的写法会放行这次注入，两个烘焙的字形
排布不同但总会撞上一些墨；只有比例断言有牙。

#### 4.4.14 GUI 解释器迁入（第一刀已完成，2026-09-18）

`hoi3oracle/src/gui` 是注入逆向期写的 script GUI 系统，共 **37,303 行**，将作为 Dillen 的核心 GUI
解释器。本轮把它的核心层迁进 `src/presentation/gui`。

##### 分层核查：哪一层才是"解释器"

分层由 `CMakeLists.txt` 的 link 关系确定，不靠命名猜：

```
new_core_gui_model     10,967 行   ← 只依赖标准库
new_core_gui_data       3,141 行   ← model
new_core_gui_runtime    5,847 行   ← data, model
────────────────────────────────── 迁移边界
new_core_gui_lua        5,594 行   ← + api/capabilities/engine/native/reverse
new_core_gui_d3d9      11,183 行   ← + d3d9 / gdiplus / user32
new_core_script_gui       571 行   ← 注入模块入口
```

**只有 `model/` 是解释器**。它自己就是完整链路：parse → 资源表 → 布局解析 → 数据绑定 →
文本命令 → 命中测试。另外两层是别的东西，**不迁**：

- `data/` 是**传输层**：`IGuiDataProvider`（Initialize / Shutdown / Tick / HandleAction /
  Registry）与 `IGuiDataBridgeChannel`（Open / Close / Poll / SendAction），实现为
  file / sequence / memory 加一个线上 codec。它产出的 `GuiDataRegistry` **定义在 model/ 里**——
  数据模型归解释器，这一层只管"字节从哪来"。Dillen 的字节来自 Query 快照，所以这层是要
  **替换**的，不是要迁的。
- `runtime/` 是**应用宿主层**：插件注册表 / 清单 / 工厂、窗口管理器与会话控制器、tick 调度、
  GUI 状态持久化、动作总线、本地化注册表、indexed-map 光栅化、诊断。唯一沾核心边的是
  `gui_render_queue`（把 resolved widget 排成有序绘制列表，输出零 D3D9 类型）。

##### 迁移本身与它买到的性质

14 个文件、10,967 行进 `src/presentation/gui`。`.h` → `.hpp`（Dillen 约定，也是 architecture
guard 唯一识别的扩展名）。命名空间统一为 `dillen::presentation::gui`——原状是**只有
`gui_interpreter` 在 `namespace gui` 里，另外 12 个文件全在全局命名空间**；因为 `gui` 成了
`dillen::presentation` 的成员，那 86 处 `gui::X` 引用一处都不用改。

新 target `dillen::presentation::gui`，**link 列表为空**，且**不被链进 `dillen::presentation`**
（消费者自己点名要）。这不是注释里的承诺，是两道机制在守：

1. CMake 里真的没有 `PUBLIC_LINKS` / `PRIVATE_LINKS`——第一个为了方便加进来的
   `#include "kernel/..."` 会链不上。
2. `architecture_guard_probe` 新增 `{"presentation_gui", "presentation/gui", {}}`，**空边集，
   比 Kernel 自己那条还严**。它按目录声明模块且只扫 `.hpp`，不声明就会被并入 `presentation`，
   规则就没人守。注入最诱人的那种违规（往 `gui_runtime.cpp` 加
   `#include "read_path.hpp"`，好让 widget 自己去取值）→
   `presentation_gui/gui_runtime.cpp:12 reaches module 'runtime', which is not an allowed
   dependency of 'presentation_gui'`。

迁前实测：model + data + runtime 共 26 个 cpp 在 **x64 + `/W4 /permissive-`** 下 0 error
0 warning。hoi3oracle 本体是 `architecture: Win32` 且不开 /W4，所以这是第一次按 Dillen 口径编，
原本预期一片 C4267 narrowing，实际一条都没有。

##### 机械等价证明

这一刀全是机械变换，所以把变换逆回去和原件逐字节比：**10,967 行里只有 3 行差异**，全是有意的
——`namespace gui` 改名、`::GuiListModel` 去掉全局限定、删掉 `using gui::GuiResolvedWidget;`
（它现在会和自己所在命名空间的成员冲突）。这种证明只适用于纯机械迁移，但适用时它比任何行为测试
都强。

##### 行为门禁与两条设计事实

`gui_interpreter_probe` 是**新写的**（oracle 那 19 个探针 5,393 行没搬），驱动
`tests/fixtures/presentation_gui/probe.gui` 这份 vanilla Clausewitz 文档。**它只链
`dillen::presentation::gui`**，本身即"空依赖 target 真的可用"的演示：一份 GUI 文档在没有世界、
没有目录、进程里没有窗口的情况下被解析和解析出布局。断言全部由 fixture 推导，不从实现读回。

写探针时撞出两条不写下来必然再踩的设计事实：

- **布局是第一趟，字符串是第二趟**。`ResolveWindowLayout` 只问**条件**和**拖动值**（会改几何的
  两样），一个字符串都不取；文本与本地化只在 `BuildTextCommands` 被问。这是真属性——调用方可以
  在一个字符串都没准备好时先排版。我第一版把断言放在第一趟后面，三条全红。
- **`valueSource` 在文本框上根本不会调 resolver**。数值只在**改变几何**处被消费（可拖动 thumb
  沿 track 定位），其余情况是带在 definition 上给后端读。原来在文本框上断言"value resolver 被
  调用"，等于在断言这个设计不做的事。改为驱动真实滑块路径，期望位置
  `track.x + round(v/range × (track.w − thumb.w)) = 210 + round(0.42×80) = 244` 完全由 fixture 算出。

故障注入两次：丢弃条件求值结果 → **3 条断言同时响**，其中一条是从输入侧来的
`a hidden button was picked by a hit test`；让 resolver 照常被调用、只把结果 ×0.5（刁钻版）→
`the thumb resolved to x=227, expected 244`。

##### 去重：单一源码，编译两次

`hoi3oracle/src/gui/model/` **已删除**。oracle 现在编译 Dillen 那一份源码（CMake 指向
`../../../src/presentation/gui`，带 configure 期存在性检查与解释性报错）。**x86 与 x64 本来就
不可能共享 `.lib`，所以唯一有意义的去重就是单一源码编译两次**；两份 11k 行并存的漂移，在一边
的 widget 行为变了之前是看不见的。

`model_compat/` 放 8 个旧 `.h` 名转发头加命名空间 shim，oracle 的 data / runtime / lua / d3d9
**一个文件都没改**。途中三个真问题，都记在 shim 注释里：

1. **枚举 using 声明不可靠**：漏了 `GuiDataValue`（声明形式不在 `^struct` 形式里），报错出现在
   二十行外一个 `std::unordered_map` 丢了值类型的地方，完全不提迁移。改用通配 using-directive
   ——它没有这种失败模式。
2. **`gui` 必须保持真命名空间，不能用别名**：oracle 的 `runtime/gui_custom_widget.h` 自己也开
   `namespace gui`——迁移前两者**共用同一个命名空间**（是 reopen，此前没人说出来过）。声明同名
   别名会让这个 reopen 非法（MSVC C2757），且报错落在所有经过该头的 TU 里、离原因很远。改成
   `namespace gui { using namespace dillen::presentation::gui; }`：限定查找会跟随
   using-directive，两半名字都活着。
3. **`IndexedMapColorStop` 真撞名**：解释器那个存 `GuiRgbaColor`（文档里声明的浮点），oracle
   那个存 `IndexedMapColor`（光栅化后的字节）。原本靠命名空间分开，d3d9 的 indexed-map widget
   同时 include 两边后变成歧义。改名 oracle 侧为 `IndexedMapRampStop`——**限定解决不了**：
   using-directive 让被引入的名字出现在"同时包含 directive 与被引命名空间的最近命名空间"，
   这里就是全局，所以 `::IndexedMapColorStop` 和裸写一样有歧义。今后再撞，仍按这个方向改
   oracle 侧：解释器的名字是共享的，oracle 的是本地的。

##### 语义覆盖与两个后续项

对着语料 40 个 `.gui`（856KB）统计核对，`GetWidgetType()` 覆盖 windowType(274) /
guiButtonType(765) / instantTextBoxType(646) / textBoxType(240) / iconType(481) /
listboxType(72) / scrollbarType(26) / positionType(416)，并有 5 种原版没有的扩展
（ProgressBar / ColorBox / IndexedMap / MarkerLayer / Custom）。

**缺三种，共 110 处实例**：`checkboxType`(75)、`OverlappingElementsBoxType`(18)、
`editBoxType`(17)。全库搜过，零命中，不是改名了。

**修正一条此前的判断**：§4.7 做完政治与情报后我记过"`PresentationAssetRequirement::Kind` 缺
`StaticDefinitionField` / `RelationTraversal`"。那是站在 Dillen 原有 5 种控件
（panel/label/value/button/province_panel）的前提上说的。有了这套解释器，缺口**不是改 enum，
而是实现 `GuiLayoutContext` 上那 5 个 resolver**——`conditionEvaluator` / `textResolver` /
`listResolver` / `valueResolver` / `localizationResolver`。绑定 Query 必须只是填这五个回调，
绝不能是让解释器认识模拟。

剩余迁移成本不在编译，在四件事：**15 处直接开文件**（`gui_persistence` 5、`gui_interpreter` 3、
`gui_localization` 2、`gui_diagnostics` 2、`gui_behavior` 2、`gui_indexed_map_core` 1，
19,955 行里只有 15 处）要改走 Package + digest 边界；`runtime/gui_diagnostics.cpp` 是唯一
`windows.h` 用户；`GuiRenderCommand` 等几个类型还在全局命名空间；以及那 5 个 resolver 的接线。

#### 4.4.15 GUI 渲染改接 GL，弃用 D3D9（四刀已完成，2026-09-18）

§4.4.14 迁进来的是解释器，不是渲染器。整条 D3D9 渲染管线（`d3d9/` 11,183 行）**一行都没进
Dillen**，所以当时的真实状态不是"带着 D3D9 要拆"，而是"**根本没有 GUI 渲染器**"。这个区别决定了
本轮的形状：不是移植，是补齐。

##### 先说三个定量结论，它们改变了方案

1. **D3D9 那 11k 行里真正是 D3D9 的只有 1–6%**。按设备调用密度实测：`gui_host_d3d9.cpp`
   3,939 行里只有 66 行碰设备（1%）。`gui_d3d9_hook.cpp`(1,860) 和
   `gui_d3d9_render_trace.cpp`(1,810) 是注入基础设施，**不迁**；`gui_texture_loader_d3d9.cpp`
   (248) 直接弃用，Dillen 已有 `dds_image` / `tga_image`。
2. **最大的工作量在解码器，不在 GL**。全部 51 个 `.gfx` 引用 1,646 张唯一贴图，解析到 1,056 张：
   未压缩 32bpp **65%**、BC2 19%、BC1 5%、BC3 3%、TGA 5%。而旧解码器只认 BC2 且拒收 mip 链
   ——**覆盖率约 24%**。
3. **原版 `.gui` 零逻辑**（详见 §4.7.x）。所以能画出来的前提不是导入 `.gui`，是把已有的声明式
   绑定链路接通。

##### 第一刀：解码器（`dds_image`）

BC1 / BC2 / BC3 共用一个块循环（三者只差 alpha 存储和 BC1 的端点序）；未压缩 RGB/RGBA 按位掩码
swizzle（16/24/32bpp）；mip 链**读 level 0 跳过其余**；补上此前只在注释里声称、**实际没查**的
cubemap / volume 检查（cubemap 当 2D 解会静默给出 +X 面）。拒收项各自报出格式名：调色板 DDS、
DX10 扩展头、DXT2/DXT4（预乘 alpha——块解码一样但颜色已乘过，走普通混合会把每条边缘二次压暗）。

- **覆盖率 526 → 3006**（17% → 98.6%），剩余 42 个全部有账：34 个是改名成 `.dds` 的 PNG/JPEG，
  8 个是刻意拒收的调色板。这个数字**是门禁**：探针扫全语料 4.3 秒，且**新出现的失败类别会让探针
  红**，不会被并进容差。
- **BC2 逐字节不变**：从 HEAD 取出改动前的解码器并排编译，对 `map/source` 全部 9 个 BC2 做整
  缓冲 FNV 对比，9 个全同。`colormap_no_shadow.dds` 的哈希 `134e5b520f3af41f` 已钉进探针。
- **故障注入**：把 BC2 插值改成四舍五入（`+1u`）→ **只有钉住的哈希抓到**，五条地标断言全部照常
  通过。没有它，地形底色会悄悄偏移而所有探针照绿。交换红蓝通道 → 5 条断言响，其中
  A8R8G8B8/A8B8G8R8 那一对是决定性的：同样的字节、只交换掩码，输出必须跟着换。
- **成对交叉验证是死路，已用数据确认**：语料里 5 个精灵同时有 `.dds` 和 `.tga`，本想用可信的
  TGA 解码器交叉验证掩码路径。4 对尺寸就不一致；唯一同尺寸的 `topbarflag_shadow` 逐像素一看，
  DDS 是 `183,183,182` 亮阴影、TGA 是 `0,0,0` 黑阴影——**两版不同的美术**。两边都是灰度，顺带
  排除了通道交换。掩码正确性最终靠手工构造的逐布局往返证明。这条写进探针注释，免得再走一次。
- **1-bit alpha 破坏常用的两次移位复制技巧**：A1R5G5B5 的 alpha 只 1 位，`(v<<(8-n))|(v>>(2n-8))`
  在 n<4 时失效（得 128 而非 255）。改成明确的填充循环。
- 顺带清理项：语料里 **1,154 个 `._provimg_*.dds` 是 macOS AppleDouble 资源叉**（magic
  `0x00051607`），不是图像。

##### 第二刀：中立绘制列表

迁 `gui_render_queue`（210 行，后端中立）；新增 `gui_draw_list`。

**关键决定及其代价**：`GuiDrawQuad` **不复用** `presentation/overlay.hpp` 的 `OverlayQuad`。
后者住在 `dillen::presentation`，链着 Kernel / World / FreeType；共用类型会把这些依赖带给解释器，
把 §4.4.14 立起来的空依赖属性抵消掉。**两种 quad 类型是真实成本**，买到的是"哪些矩形"这个决定
可以在没有世界、没有目录、进程里没有 GPU 的探针里读出来。

它比 `OverlayQuad` 多三样，每样都是必需：**独立源矩形**（`OverlayQuad` 用同一组尺寸兼做源和目标，
对字形对、对精灵错——每种 scaleMode 和每块九宫格补丁恰恰就是两者不同的情形）、**纹理名**（字体
只有一张 atlas，GUI 点名 1,646 张）、**裁剪矩形**。

从 D3D9 host 抽出的纯几何：`FitSlicePair`、`ContainRect`、`SliceNine`、`ResolveScaleMode`。

- **故障注入**：九宫格独立取整（接缝 bug，`second = lround(...)` 而非 `total - first`）→
  **7 条断言响**，精确命中独立取整会多出 1 的那些奇数总长。把禁用按钮的亮度也乘成不透明度 →
  `red channel is 64, expected 128`。两个因子必须分开：只靠 alpha 变暗的精灵会透出背后的东西，
  按钮压在面板边缘上时读起来像个洞。
- **范围边界**：只发射 Image / Button / WindowFrame / ColorBox。ProgressBar / ScrollBar /
  IndexedMap / Custom **不发射**并计入 `unsupportedType`，当普通精灵混进来会画出"看着合理但错"
  的东西。命名了未声明精灵的 widget 被跳过并计数，不按猜测尺寸画。

##### 第三刀：GL 后端

`gui_vertex_builder`（在空依赖 target 里）是**最后一个探针还能读的步骤**。UV **在 CPU 上归一化**
不在 shader 里——字体 overlay 只有一张 atlas 能把尺寸当 uniform 传，GUI 一帧要采多张不同尺寸的
页图；批次**只合并相邻的绝不重排**（列表已按 z 排好，重排会把本该盖住别人的精灵放到底下）；裁剪
变化也切批次，因为 scissor 是 per draw call。

`gui_renderer`（`presentation/gl`）故意又小又笨，**不建 GL 上下文**——窗口和上下文属于同时拥有
地图渲染器的宿主，这样界面才能和地图画在同一帧里。它自己声明 GL 入口点、不 include
`map_renderer_impl.hpp`，否则一个画矩形的文件要拖着 `MapRenderer::Impl`，"删掉 GUI 渲染器"也就
不再是删一个目录的事。架构守卫加了**单向边**：`presentation_gl` 可以看 `presentation_gui`，
而 `presentation_gui` 的边集**仍然是空的**。

**两道门禁用故障注入证明了彼此不冗余**：

- **V 轴翻转**（注释里写明"这是人人都会先试的那一招，而在这里它是 bug 不是修复"）→ **两边都抓到**，
  GL 侧四个象限正好上下对调。
- **scissor 原点翻转**（GL 是左下原点，其余一切左上）→ **headless 通过，只有 GL 抓到**。这就是
  那个 smoke test 存在的全部理由。

`gui_renderer_smoke` 上传四象限颜色互不共享通道模式的 2×2 页图，画完 `glReadPixels` 读回；还检查
半透明白叠黑读出约 128 灰（证明直通 alpha 而非预乘）、scissor 用完必须关掉（留着的话下一个画的
地图会被裁到屏幕一角而毫无线索）、未上传的纹理批次被跳过而非用上一张页图画。无 GPU 时 exit 77。

纹理过滤用 **NEAREST**：页图的帧之间没有 padding，线性过滤会跨帧边界采样，把邻居精灵渗进边缘。

##### 第四刀：计划错了，纠正记录

原计划是"从 `gui_host_d3d9.cpp` 抽输入状态机"。**查证后发现那些逻辑从来就不在那里**：
`GuiEventRouter` 和 `GuiRuntimeInputState` 第一刀就随 `gui_runtime` 迁过来了；host 里剩的
`IsInteractiveTarget` / `SameWidgetIdentity` 只在 4 处 Win32 消息判定里用（这条消息要不要吞掉），
是宿主自己的决定。**没有东西可抽**。

真正的缺口是：这个状态机**在 Dillen 里没有门禁**。它是迁过来的部分里**唯一带状态、带顺序**的
东西，而这两样恰恰是第一刀那个逐字节机械等价证明说不了话的地方——等价证明能说逻辑没被改动，
说不了逻辑本来对不对。

`gui_event_router_probe` 覆盖：hover 是**越界**而非位置、越界时 `leave` 必须在 `enter` 之前、
press/release 配对、**在别处松手取消点击**、无 action 的 widget 事件静默但状态照常更新、拖动
生命周期。

**故障注入找到的是测试的洞，不是代码的洞**：删掉 `!state.dragging &&` 让点击在拖动后照样触发
→ 探针**通过了**。原因是释放点落在滑块矩形之外，点击被"位置不同"挡掉，`dragging` 标志根本没参与
——那条断言一直在为错误的理由通过。把拖动全程改到矩形内后，同一注入被抓住。这个教训写进探针注释。

##### 四刀之后的状态与三个未接缺口

| 层 | 位置 | 门禁 |
|---|---|---|
| 解释器（parse / 布局 / 绑定 / 命中） | `presentation/gui`，**空依赖** | `gui_interpreter_probe` |
| 指针状态机 | 同上 | `gui_event_router_probe` |
| 渲染队列 + 绘制列表 | 同上 | `gui_draw_list_probe` |
| 顶点 + 批次 | 同上 | `gui_vertex_builder_probe` |
| GL 后端 | `presentation/gl` | `gui_renderer_smoke`（真实像素，无 GPU skip 77）|

D3D9 一行没进 Dillen；oracle 那份 host 留着——它得往 HOI3 的设备里画，那是它的全部用途。

**未接的三个缺口**：

1. **文本**。字形排布要字体 atlas，atlas 住在 `dillen::presentation`，GUI 层不能依赖它。要么让
   GL 层把两条列表一起画，要么给 GUI 层一个 atlas 接口。§4.4.13 的位图字体 + 44 face 字体包
   正是这套 GUI 要的字体供给——`GuiTextCommand.font` 是 `"Arial12"` 这样的名字，对应
   `dillen.presentation.font.arial12`，同一批语料。
2. **纹理供给**。`UploadTexture(name, w, h, rgba)` 现在要调用方自己解码；把 `.gfx` 的
   `textureFile` 接到 Package + digest 边界，属于那 15 处直接开文件的清理。
3. **没有一个 app 用它**。`political_viewer` 还只画地图和旧的 control-tree 面板。

另记：`effectFile` 携带的原版 `.fx` 是 D3D9 HLSL，**不编译**——按 §4.4.12 对那 11 个 HOI3 FX 的
处置办法当规则证据；`GuiEffectResource` 的 tint/pulse 由 `SampleGuiEffect` 在 CPU 算出颜色。

#### 4.4.6 R3：Presentation Source → Compiler → Frozen Catalog（已完成，2026-09-02）

§4.4.5 第 2 条与第 5 条的修复。先做 R3 而不是放到下一阶段，是因为它重排整个
表现层的加载路径，越晚做返工越大。

##### 唯一的架构分叉：Schema 用代码还是用 DSL

本项目其他每一种 Schema 都是数据（Component、Relation、Mechanism），显然的做法是
再加一种 `.dcontrolschema`。**这个做法是错的**，理由具体而不是口味问题：

Component Schema 声明的形状，Kernel 能据此**通用地**存储、比较、迁移——数据带来了能力。
控件不是这样：`panel` 要有人排版、`button` 要有人绘制，那个「有人」就是代码。
所以数据 Schema 只能声明布局引擎**已经实现**的子集，它声明而引擎没实现的种类还必须在
加载期拒绝。也就是说数据不带来任何代码没有的能力，它只是**同一套语义的第二份实现**，
靠手工保持同步。

本项目已经因为同一条理由拒绝过两次（声明式 vs 受控脚本；在 GLSL 里重写形变），
沉淀下来的规矩原样适用:**一套语义只有一个真相来源**。

数据能定义的是数据真正能定义的东西——**布局**：有哪些控件、怎么嵌套、绑什么、显示什么。
那正是 Presentation 包所写的，也正是 Compiler 拿 Schema 去校验的对象。

所以 Schema 是一个**有类型的注册表**而不是一串手写 `if`：校验变成查表，属性有类型和默认值，
拼错的属性会带着名字和期望类型被报出来，编译产物按**槽位**而不是字符串寻址。

##### 管线

```
Presentation Source  （.dasset 的 content 块，Kernel 视为无类型的树）
      │  PresentationCompiler，对着 Schema Registry 与 Frozen Runtime Catalog
      ▼
Frozen Presentation Catalog  ── 不可变、按 id 寻址、没有字符串
      │
      ▼
ControlTree  ── 只剩布局与命中测试的整数算术
```

`control_tree.cpp` 里现在**一处字符串比较都没有**：控件种类是索引，属性是已知槽位上的
类型化值，绑定字段是 `MechanismFieldSlotId`。

##### 两个身份，两者都必须记

编译产物只对**它编译自的那些源**、以及**它解析时所对的那个 Ruleset** 有意义——
字段槽位就是那个 Ruleset 布局里的下标。所以 Catalog 同时记 `PresentationFingerprint`
（Kernel 早就算的那个，不另发明第二个哈希）与 `RulesetFingerprint`，
`ControlTree::Bind` 逐个核对。**绑到另一个世界会读到属于别人的真实数字，比读不到更糟。**
门禁用的第二个世界是历史 `dillen_demo_1_0` 工程夹具，是真的另一套 Ruleset，不是伪造的副本。

##### `requires` 从装饰变成真正的承重

`value` 控件绑定的字段必须出现在同一资产的 `requires` 里，而**那条声明正是 Mechanism 与
Definition 的来源**——所以宿主不再需要知道机制叫什么、Definition 叫什么、字段叫什么。
`MechanismPanel::Bind` 的签名从「三个字符串字面量」变成「一个 DefinitionId 加一组已解析槽位」。
这同时解决了 §4.4.5 第 4 条的大半。

##### 第 5 条：画不画底由配置声明

`background = yes` 成为 Schema 里的属性。此前是 `control.id == "province_panel"`，
重命名根面板不会报错、只会静默不画。门禁是**把布局里每个 id 都改名后重新编译，
画底的控件数量必须不变**。

##### 门禁（`control_tree_probe`，全程无头）

Schema：四个种类、冻结语义、重复种类与重复属性被拒。
Compiler：**13 处加载期拒绝**——拼错的控件种类 / 拼错的属性 / padding 不是数 /
size 既不是像素也不是 fill / axis 不是轴 / 布尔既不是 yes 也不是 no /
value 没有 field / 绑了没人听说过的字段 / **绑了 Ruleset 有但包没声明的字段** /
label 带子控件 / 两个根 / 未冻结的 Schema / 未冻结的 Runtime Catalog。
编译产物：树是扁平的且父在子前、每个兄弟块连续、字段槽位与 Ruleset 逐一相符。

**六处注入全部命中**：未知键静默忽略、`requires` 松匹配、子控件不受限、
兄弟块不预留、不核对 Ruleset 指纹、槽位常量被挪动。

##### 三处自己踩的坑，都值得记

1. **扁平化写错了**。深度优先追加会让兄弟节点不连续——A 的孩子插在 A 和 B 之间，
   于是 `firstChild + childCount` 指到了孙子。探针立刻报「control 5 escapes its parent」。
   修法是**先把整个兄弟块占位再递归**。
2. **`assert` 在 Release 里会被编译掉**。槽位常量的守卫如果用 `assert`，
   在唯一有人跑的构建里就是没人守的。改成无条件检查，失败时把注册表清空且不冻结，
   之后每一次使用都会大声失败。
3. **「`requires` 是承重的」那条断言原本测的是错的东西**。它绑的 `throughput` 在
   Ruleset 里也不存在，所以先在 Ruleset 查找上失败，对 `requires` 检查什么都没说——
   把 `RequirementFor` 松成「任意一条 mechanism_field 都算」，那条断言依然全绿。
   改成删掉 `output` 的**声明**但保留布局对它的绑定（Ruleset 里确实有这个字段），
   同一注入立刻报错。**一个因为错误原因通过的断言，比没有断言更糟。**

### 4.5 通用 Gameplay Authoring 能力收口

本阶段不制作产品 Demo，而是用六类机制模板作为**表达力证明**。Kernel 不得出现六类机制的专有名称；所有测试 Package 删除后，Kernel 的公共类型和执行路径必须仍然自洽。

最低能力面：

- 结构化静态 Definition：标量、引用、列表、对象、类型化集合、默认值、约束和版本；
- Entity / Component / Relation / Mechanism 的稳定引用和跨文件解析；
- Definition 继承或组合必须选择一种明确语义；在语义冻结前宁可拒绝，也不提供隐式深合并；
- 对 Definition、Entity、Relation 和 Mechanism 的统一 Query 操作数；
- 可被 Trigger、Effect、Algorithm 和 Presentation Binding 共同引用的字段槽位；
- 所有静态源进入 Package Ownership、Source Lock、闭包裁剪和 Frozen Catalog。

验收：同一套 Kernel 二进制装载六组完全外部的机制模板；删去任一包、替换实现包或替换 Root 时，未被选择的定义和程序不会进入 Frozen Catalog，合法替换不要求重新编译引擎。

#### 4.5.1 静态 Definition 首个纵向闭环（已完成，2026-09-14）

- Kernel 已有独立的 `StaticDefinitionTypeId`、`StaticDefinitionId` 与冻结字段槽位；Schema 支持标量、递归列表、递归对象、类型化静态引用、默认值、数值/大小约束、字符串枚举约束和显式版本。
- Authoring 新增 `.ddefschema` 与 `.dstatic`，按 `Declare → Resolve → Validate` 顺序完成 Schema 冻结、Definition 校验、默认值物化和跨文件前向引用解析；未知字段、缺失必填字段、类型错误、悬空引用和引用类型不匹配均在加载期拒绝。
- 静态源复用现有 Package Ownership、内容摘要和 Source Lock；Ruleset 只选择根 Definition，Runtime Compiler 对嵌套引用做确定性传递闭包，未被选择且不可达的 Definition 不进入 Frozen Runtime Catalog。
- Frozen Runtime Catalog 按 `(type, schema_version)` 编译稳定布局，字段名只在加载期解析为 32 位槽位；运行期 Definition 保存紧凑值数组，并保留“可选字段缺失”和“显式 null”的区别。
- 本阶段**不提供继承或隐式深合并**：重复 Definition 直接拒绝，Schema 外属性直接拒绝。在组合语义冻结以前，宁可缺能力也不产生难以逆转的覆盖规则。
- Kernel 与 Authoring 没有科研、生产、外交、政治、情报、战区或 HOI3 业务名词；当前门禁使用 `dillen.test.document` / `dillen.test.bundle` 证明通用递归数据、默认值、枚举约束、前向引用、Ruleset 闭包和冻结读取。

静态 Definition 字段现已接入 Algorithm Semantic IR，可作为 Scope 根、类型化字段表达式、Trigger 操作数和 Effect 结构化值来源；仍未完成的是 Query / Presentation Binding 的共用读取接口、显式组合语义，以及不破坏闭包裁剪的大规模批量 Authoring 形式。这些不得通过领域专用 C++ API 绕过。

##### 4.5.1.1 组合语义与批量 Authoring（已完成，2026-09-16）

上一条留下的三个缺口关掉两个：**显式组合语义**与**不破坏闭包裁剪的批量 Authoring 形式**。
剩下的 Query / Presentation Binding 共用读取接口未动。

- **组合语义只有一条：整字段替换。** `.dstatic` 新增 `extends`（指向同 `type`、同 `schema_version` 的另一条）与 `abstract`。
  子条声明的字段整条替换基条同名字段——**列表整条换、对象整条换，不按元素也不按 key 合并**。
  选它而不是深合并：深合并让"这条 Definition 到底是什么"只能回放覆盖栈才能回答，
  且浅规则以后能长出显式合并算子，深规则无法在不破坏既有内容的前提下收紧。
  三条约束把选择逼成唯一解：Frozen Catalog 按 `(type, schema_version)` 存紧凑槽位数组，运行期走父链会破坏该布局；
  §4.5 明令"宁可拒绝也不提供隐式深合并"；§4.6.2 要求禁止依赖源文件偶然顺序。
- **展平在加载期，一次性求解。** 组合在全部源读完后统一做，`extends` 可跨文件，结果与文件顺序无关；
  循环、缺基条、`type` / `schema_version` 不一致一律加载期拒绝。
  展平后 Definition 自带合并值，**`extends` 不留运行期引用、不产生闭包边**——
  `abstract` 模板因此永远进不了任何 Registry、任何 Frozen Catalog。
- **批量形式 `.dstatictable`**，沿用既有 `.dentitytable` / `.drelationtable` / `.dspawntable` 约定：
  共享表头 + `columns` + `rows`，每行产出一条独立 `StaticDefinitionId` 的 Definition。
  行只承载标量与引用列（行内是裸 token，挂不住 `object` / `list` / `reference` 标签），
  富结构由 `base` 指向的 abstract 模板提供——两个特性是配套设计的。
  `.dstatictable` 已钉入 `.gitattributes` `eol=lf`（globs 精确匹配，`*.dstatic` 覆盖不到它，
  而生成内容的 CRLF 检出在 Package 摘要失败前完全不可见）。
- **闭包裁剪粒度未变**，这是批量形式的验收前提：表格是文件层压缩，不是分组。
  `static_definition_table_authoring_probe` 用真实 Authoring 文本证明——
  Ruleset 只点名 alpha 与 special，同表的 beta / gamma 留在 Registry 却进不了构建，
  被 alpha 引用列指到的 terrain 进得去，未被引用的 terrain 进不去，abstract 模板哪儿都进不去。
- **验证**：新增 `static_definition_composition_probe`（kernel 侧钉死合并规则、顺序无关性、链深度、
  循环/缺失/类型不符/版本不符/重复声明的拒绝）与 `static_definition_table_authoring_probe`（端到端）。
  两个探针都做了故障注入复核：把合并改成对象深合并，前者精确报"child object was key-merged"；
  把闭包改成全选，后者精确报"unselected table row entered the build"。
  `authoring_compile_golden_probe` 与 `authoring_frontend_golden_probe` 均未移动，
  证明本轮没有改变既有 Package 的 Frozen Bytecode 与 Package/Source Lock 身份。

静态 Definition 目前仍**没有** `required_static_definitions = { all = yes }` 整体选择形式。
加它等于按类型整体拉取，是对闭包裁剪粒度的真实削弱，属于单独决策，本轮刻意不做。

### 4.6 Scope / Trigger / Effect 语言与语义层

Scope、Trigger 与 Effect 属于 Dillen 原生 Gameplay Authoring 语言，不属于 HOI3 兼容层；但它们也**不是三套新的运行时系统**。本阶段的唯一允许方案是沿已经验证的 `Algorithm → Runtime Compiler → Bytecode → Transaction` 主干做纵向扩展，把现有“局部指令 DSL”迁移为完整的 Dillen Gameplay Program。

**明确禁止的架构**：

- 不建立全局或每世界一个 `ScopeManager`、`TriggerManager`、`EffectManager`；
- 不建立与 Algorithm Runtime 并列的 Trigger VM、Effect VM 或第二 Scheduler；
- 不让 Trigger / Effect 在 Tick 热路径重新解析作者字符串；
- 不让 Effect 直接持有或修改 Entity、Component、Relation、Mechanism Store；
- 不因 HOI3 存在某个动词，就向 Kernel 增加同名专用 Opcode。

#### 4.6.1 统一程序模型

一个可执行机制行为仍然只有一个宿主：**Algorithm Lifecycle Entry**。Create、Tick、Event、Command、Destroy 的每个入口都可以包含以下三类编译期结构：

1. **Scope Block**：确定当前 Subject、命名上下文和稳定目标集合；
2. **Trigger Block**：在当前 Scope 上执行无副作用判定；
3. **Effect Block**：在 Trigger 成立时生成事务化权威意图。

统一加载管线：

```text
Algorithm Source
→ Source AST
→ typed Algorithm Semantic IR
→ Declare / Resolve / Validate
→ Runtime Compiler
→ Context / Predicate / Transaction Bytecode
→ Frozen Runtime Catalog
```

统一运行管线：

```text
Lifecycle Entry
→ establish typed Scope Context
→ iterate targets in stable-id order
→ evaluate Trigger Predicate against one Query Snapshot generation
→ emit Effect commands into a candidate WorldTransaction
→ validate and atomically commit or reject the transaction
```

现有 Declarative Algorithm DSL 的 Read Operand、`when` 条件和通用事务指令不是临时代码，也不废弃；它们是新语言的第一批兼容语法与 Effect 子集。迁移期间，同一旧语法必须先解析到新的统一 AST / Semantic IR，再由 Runtime Compiler 产生与当前行为一致的 Bytecode。禁止保留“旧 DSL 直接编译”和“新语言编译”两条长期平行路径。

##### 4.6.1.1 Algorithm Semantic IR 首个切片（已完成，2026-09-14）

- 新增独立的 `AlgorithmSemanticProgram`，统一承载 Declarative 与 Controlled Script 的入口 Stage；两种前端都规范化为同一组 `Effect` / `Control` Statement，Controlled Script 的 `Transact` 不再作为另一种 Gameplay 语义存在。
- Read Operand 进入索引化 Expression Arena，当前具有 Constant、Event Payload、Read Path 与 Binary 四种节点；类型形态显式区分 Unresolved、Exact Value 与 Numeric，并预留 Exactly One、Zero Or One、Many 三种基数。绑定到具体 Mechanism Definition 后的完整类型解析仍由下一切片收口。
- 原 `field_equals` 与通用 `compare` 在 IR 中统一为 Compare Predicate；旧编码种类只作为兼容标记保留，使既有 Frozen Bytecode 不改 tag、不改槽位、不改字节。其他 Query/Event/RNG 条件也进入统一 Predicate 节点。
- Parser 已把每条条件、Effect、Controlled Script 指令的 Source Span 写入 Source Definition，Algorithm 还携带 Source Layer、Virtual Path 和声明 Span；IR 全程保留这些位置，不再只能把错误归到整个 `.dalgorithm` 文件。
- Runtime Compiler 的引用闭包、Declarative 编译入口和 Controlled Script 编译入口现在都先构造并消费 Semantic IR；IR 到既有字节码下降器只有一个显式兼容物化边界，不存在仍直接遍历旧 DSL 的旁路。
- `algorithm_semantic_ir_probe` 验证两种前端产生相同 Effect 结构、Predicate 归一化、数值表达式类型和 Source Span；`authoring_compile_golden_probe` 仍为 **2582 字节 / 5867319647378757321**，证明本轮没有改变既有 Package 的 Frozen Bytecode。

本切片当时留下的绑定类型、静态 Definition、Scope Iterator 与可组合 Predicate 缺口已由下一切片闭合；统一 Source Map 诊断与历史兼容字节码下降样板的进一步收口仍待后续完成。

##### 4.6.1.2 Scope / Trigger / Effect 第二纵向闭环（已完成，2026-09-15）

- **真正的 Scope**：Semantic IR 支持 Invocation、Current、Named、Role、Entity Type、Component Owner、Relation Type、Mechanism Type 与 Static Definition 根；Relation Step 可多跳组合，Filter 可嵌套引用词法上下文。Resolver 分配上下文 Slot、固化 Subject Kind 和 `ExactlyOne / ZeroOrOne / Many` 静态基数；运行期集合统一按 Stable ID 排序、去重后遍历，不依赖容器顺序。
- **可组合 Trigger**：Predicate Arena 已具有 Compare、AND、OR、NOT、exists、all、count 和嵌套 Scope；统一结果为 `Match / NoMatch / Missing / Empty / Fault`。`exists(empty)=false`、`all(empty)=true`、`count(empty)=0`；Missing 与 Fault 不再由各 Effect 私自解释，且全程只读同代际 Query Snapshot 与 Frozen Definition。
- **Effect Block**：Stage 由可嵌套 Effect Block 组成，可对 Scope 集合批量发出事务意图，目标可由表达式动态解析；已接通通用 Mechanism / Component 字段写入、Relation 删除、Mechanism 销毁与 Entity 销毁。Entity 销毁沿同一 `WorldTransaction` 原子移除关联 Relation 和所属 Component，并为被角色引用的 Entity 保留完整性拒绝，不增加任何领域 Opcode。
- **完整类型化表达式**：Read Path 的 `RequireOne` 保留完整 `MechanismValue`，Boolean、String、Reference、Enum、List 与 Object 可参与通用读取、等值比较和结构化值构造；数值排序与算术仍只接受 Integer / Decimal。Object 键在 Authoring 与直接构造 IR 两条入口都要求非空且唯一。
- **单一执行管线**：`.dalgorithm` 的 `semantic_program` 与旧 `program` 严格互斥；Resolver 产物随 `CompiledAlgorithmProgram` 进入 Frozen Runtime Catalog，由既有 Declarative VM 入口调用共享 Semantic Executor，再复用现有事务发射与 `WorldTransaction` 提交路径。没有新增 Manager、Scheduler、World Store 访问旁路或领域运行时。
- **预算与持久化**：Scope 展开/遍历、Predicate/Expression 节点与 Effect 发射全部消费既有确定性指令预算，超限映射到既有 Fault Policy。Entity 销毁命令以 Save v6 末尾 tag 纯加法持久化，旧 tag 不移位。
- **验证**：`algorithm_semantic_ir_probe`、`semantic_authoring_probe`、`semantic_scope_effect_probe` 与扩展后的 `declarative_algorithm_vm_probe` 分别覆盖 Resolve、语法、端到端 Scope/Trigger/Effect、全值复制和预算失败；Authoring 诊断契约现冻结 153 个代码并触发其中 30 个。2026-09-15 已完整复跑启用 Presentation 与 GL 地图后端的 Debug 基线，**53/53 全绿**；其中新增的 `semantic_interaction_probe` 以及 `world_map_durability_probe`、`map_renderer_smoke` 等既有地图门禁也全部通过。

##### 4.6.1.3 Event / Decision / Interaction 通用解释核心（已完成，2026-09-15）

- Declarative `program`、直接 `semantic_program` 与 Controlled Script `Transact` 均先解析、绑定并冻结为 resolved `AlgorithmSemanticProgram`；Declarative VM 与 Script 的事务入口统一调用 `SemanticExecutor`。旧 Bytecode 仅作为冻结兼容编码由 Compatibility Effect 适配，不再构成第二条产品运行路径，且旧指令预算语义保持不变。
- Effect 已补齐业务无关的 Mechanism 增量写入、生命周期转换、Entity 创建、动态 Scope Relation 创建、Relation 删除、Mechanism Spawn、Scheduled Event 调度/取消、RNG 创建/推进、Capability 调用和 Entity / Mechanism 销毁。全部只生成现有 `WorldCommand`，不直接写 Store，不增加 Event、Decision、Country、Province 等领域 Opcode。
- `scheduled_event` 与 `rng_modulo` 已进入可组合 Trigger 语法；事件与 Capability payload 使用完整类型化 Expression，可安全承载 Object / List / Reference，而不把外部分类 ID 做插值或数值化。
- Runtime Compiler 的闭包现在递归扫描 Semantic Effect Block、量化 Predicate Scope 与 Static Definition Scope；直接 Semantic Program 引用的 Static Definition、Entity Definition、Spawn 与 Capability 会进入同一 Frozen Catalog 选择闭包，不要求作者在 Ruleset 重复列出静态对象。
- 新增 `semantic_interaction_probe`，从真实 `.dalgorithm` 文本解析 `create / command / event` 三阶段：Command 产生结构化 Scheduled Event，Event 按类型过滤并消费同一 Object/List payload；`semantic_scope_effect_probe` 另验证动态 Scope Relation 创建与稳定集合删除。Kernel / Authoring 主线 **30/30 全绿**，启用 Presentation 与 GL 地图后端的完整 Debug 基线 **53/53 全绿**。
- 边界裁定不变：这标志着 HOI3 Event / Decision 与 Dillen 自有交互文本已有共同的目标语义和执行核心，**不表示 HOI3 Importer 已实现**。后续 HOI3 Parser 只产出 Normalized External Source IR，Mapping Profile 再投影为 Static Definition + Algorithm Semantic IR；任何 HOI3 业务词都不得进入 Kernel。

#### 4.6.2 Scope 语义

- Scope 是类型化求值上下文和查询计划，不是持久化运行服务；
- 输入、输出和当前 Subject 必须具有静态 Kind，例如 Entity、Mechanism Instance、Definition 或相应集合；
- 支持通过公开 Relation、Component、Definition、Mechanism Role 和显式参数遍历；
- 单值、可空值和集合必须在类型中区分，禁止运行时静默“取第一个”；
- 嵌套 Scope 使用编译后的上下文 Frame / Iterator，退出后恢复父上下文；
- 集合遍历和归约统一按 Stable ID 排序，禁止依赖容器地址、哈希桶或源文件偶然顺序；
- Scope Program 只从当前同代际 Query Snapshot 与 Frozen Definition 读取，不接触可变 Store。

#### 4.6.3 Trigger 语义

- Trigger 是 Algorithm Bytecode 中无副作用、可组合的 Predicate Block；
- 支持比较、逻辑组合、存在、全称、计数、集合归约和嵌套 Scope 判定；
- 只能读取当前 Invocation 的 Query Snapshot、Frozen Definition、事件载荷和显式参数；
- Trigger 不生成 Command，不排队 Event，不推进 RNG，不改变生命周期；
- 读取失败、空集合、类型不匹配和三值/二值逻辑必须在语言规范中明确，禁止各 Opcode 自行决定；
- 可缓存只是一种非权威优化，缓存不得改变结果，也不得进入 Persistence 身份。

#### 4.6.4 Effect 语义

- Effect 是 Algorithm Bytecode 中生成权威意图的类型化 Transaction Block；
- 只允许下降为现有 World Command、World Transaction、Scheduled Event、RNG Command 或 Capability Invocation；
- 所有写入继续经过 Schema、Capability、生命周期、引用完整性、预算和事务原子性校验；
- Effect 不直接访问 Store，不产生部分提交，不把 Presentation 或外部 Corpus 对象带入 World；
- 随机效果只能显式使用权威命名 RNG Stream，并按冻结规则计费和持久化；
- 不增加外交、科技、间谍、战区等领域专用 Opcode；领域含义由外部 Schema、Definition、Relation、Mechanism 和 Algorithm 组合表达。

#### 4.6.5 Declarative 与 Controlled Script 的关系

Declarative 与 Controlled Script 是两种**控制流前端/后端策略**，不是两套 Gameplay 语义：

- 两者共享 Scope 类型系统、Query Operand、Predicate、Effect Opcode 和 Transaction Emitter；
- Declarative Program 可以直接冻结为结构化 Bytecode；
- Controlled Script 额外拥有 PC、持久状态、跳转、`yield` 和确定性抢占，但其中涉及世界读取与修改的指令仍下降到同一 Context / Predicate / Transaction Bytecode；
- 两者使用相同 Capability 解析、预算计费、Fault Policy、Source Map 和诊断码；
- 新增一种通用语义时，必须先进入共享 IR 与共享执行原语，禁止分别在两个后端复制实现。

#### 4.6.6 迁移顺序与冻结门禁

1. 盘点现有 Read Operand、Condition、Transaction Opcode 和 Controlled Script `Transact`，形成当前语义清单；
2. 定义带 Source Span 的统一类型、Scope Context、Predicate 和 Effect AST / Semantic IR；
3. 让全部旧 DSL Fixture 经新 IR 编译，要求 Frozen Bytecode、Save、Replay Checksum 和权威结果保持不变；
4. 在同一 IR 中加入嵌套 Scope、稳定集合遍历和显式单值/集合规则；
5. 加入可组合 Trigger Predicate，并完成纯度、同代际 Snapshot 和确定性门禁；
6. 将局部事务指令组合为 Effect Block，并继续复用 `EmitBytecodeTransaction`；
7. 接通 Declarative 与 Controlled Script，消除任何重复的世界读取或事务下降路径；
8. 将语法版本、程序摘要、引用闭包和编译结果纳入 Package / Source Lock、Ruleset Fingerprint、Persistence、Migration 与 Replay；
9. 用至少两个不含 HOI3 名词的纯 Dillen 机制验证跨 Scope 查询、Trigger 条件和 Effect 事务；随后才进入六领域参考 Package。

验收必须证明：同一 Trigger 在不同文件遍历、容器布局和线程调度下结果一致；同一 Effect 产生相同 Canonical Transaction；非法 Scope 转换、悬空引用、写入只读 Definition、跨包私有字段访问、隐式非确定性遍历和绕过 Transaction 的写入均在加载期拒绝。删除全部 HOI3 Corpus、Importer 与 Mapping 后，这套语言仍能独立编译和运行。

### 4.7 六领域参考机制门禁

六类内容是 Reference Gameplay Library 和测试样本，不是 Kernel 内建系统：

| 领域 | 最小机制模板需要证明的通用能力 |
| --- | --- |
| 科研 | 静态技术 Definition、前置条件 Trigger、进度状态、完成 Effect、解锁 Capability |
| 生产 | 配方/单位/建筑 Definition、资源输入 Query、队列或进度、产出 Transaction |
| 外交 | 双边或多边 Relation、提案/接受事件、条件 Trigger、关系变更 Effect |
| 政治 | 法律/制度/人物 Definition、资格条件、周期变化、状态切换和跨机制通知 |
| 情报 | 主体—目标关系、可见度分层、任务生命周期、受限 Query 与结果事件 |
| 战区 | 地理 Entity 集合、邻接 Relation 遍历、动态范围、聚合 Query 与任务分派 |

每个领域至少具有一个 Contract Package、一个可替换 Mechanism Package 和一个 Content/Spawn 样本。六者至少形成两条只经 Capability/Event/Relation Contract 的跨机制链，并完成 Save / Load、Migration、Replay、故障包拒绝和更换 Root 对拍。

验收重点不是玩法是否丰富，而是：若任何模板必须要求 Kernel 识别“科技”“国家”“外交”“战区”等名字，则本阶段失败，应回到通用原语分析。

#### 4.7.1 政治参考机制（已完成，2026-09-17）

`Dillen-Game/politics` 下三个包：`contracts`（3 个 `.ddefschema`、1 个 Component、1 个 Capability 合同）、
可替换的 `mechanism`（2 个 Template + 2 个 `semantic_program` 算法）、`content`（三张 `.dstatictable`、
Entity、2 个 Mechanism Definition、2 个 Spawn、Root Ruleset）。`politics_reference_probe` 驱动真实包，
ticking 之后读世界状态断言，不是断言"加载成功"。

五项验收各自对应一个 Effect Block，全部由状态证明：

- **法律/制度/人物 Definition**：4 法律 + 3 人物按**类型**遍历进入构建，2 制度靠法律的类型化引用进入——
  Ruleset 一条静态 Definition 都没点名。
- **资格条件**：Trigger 比较本机构累计权威与**法律自己声明的成本**，两侧都是类型化字段读取。
  8 次通过（2+3+3），成本 25.0 那条永不通过。
- **周期变化**：tick 从 office 表累计 5.0/会期，`authority = 15.0`、`sessions = 3`。
- **状态切换**：`adjourned` 翻转后所有立法块被门禁；跑 6 个 tick，sessions 停在 3。
- **跨机制通知**：`invoke_capability` → `capability_invoked`，register 收到 8 次且 `last_shift`
  是法律表声明的值。register 从不提及 legislature，反之亦然。

故障注入：资格条件改恒真后 `adopted` 变 12（4×3 全通过），三处断言同时报错。

**本轮补齐的两个通用原语**（都是设计政治机制时撞出来的，不是预先设想的）：

1. `static_definition_type` Scope 根。静态 Definition 原先是四种类型化遍历里唯一的缺项——
   Entity / Relation / Mechanism 都能按类型走，它只能点名单条或顺着字段里的引用。
   于是"这一类当前适用的规则"这个**每个参考领域都需要**的形状不可表达，绕法是把每条候选做成
   Mechanism Spawn，让本该是数据的表变成实例数。闭包按算法的声明传递该类型全部 Definition：
   这是**可追溯的依赖**，不是 Ruleset 一句 `all = yes`——没人遍历的类型仍然进不了构建，
   `semantic_static_definition_scope_probe` 对此做了故障注入。
2. 语义谓词 `capability_invoked`。它原先只存在于旧 `program` DSL；Capability 投递走
   `CapabilityDeliveryEventType` 这个**独立哈希域**（刻意与作者可写的 `algorithm_event_type` 隔离），
   `scheduled_event` 到不了。结果是 `invoke_capability` 在语义形式里**只能发不能收**，
   与 §4.6.1.2"语义形式是唯一产品路径"矛盾。补的是同一个语法糖，下降到完全相同的谓词。

**Authoring 语法坑，后续领域直接照抄避坑**（本轮逐个踩过并核实）：

- Ruleset 的批量选择块叫 `required_spawns`，不是 `required_mechanism_spawns`。
- `mechanism_spawn` 必须同时给 `mechanism` 和 `definition`。
- 逻辑 Trigger（`and` / `or` / `not`）的子项键名必须是 `predicate`。
- **`maximum_version` 是排他上界**（`CapabilityVersionRange::maximumExclusive`）：
  写 `minimum_version = 1  maximum_version = 1` 是空区间，Capability Effect 编译期就找不到合同。
- Capability 必须由 **Package Manifest 的 `provides` 块**声明；`mechanism_definition` 的
  `provides_capabilities` 是另一回事（声明谁来应答）。两者都要有。
- `set_component_field` 的 `target` 必须是 Entity Scope，不能直接写角色名——
  要先 `scope = { root = role  role = <名> }` 开一层。Scope 词法嵌套，所以内层仍能读到外层上下文。
- Mechanism 字段可以是 `object`，但 `event_payload` 是整体取用、不能选字段，
  所以要断言具体值就让 payload 发标量。

#### 4.7.2 情报参考机制（已完成，2026-09-17）

`Dillen-Game/espionage` 同样三包。本领域是为政治没碰的两条轴而做的：**Scope filter** 与
**Relation 多跳遍历**。`espionage_reference_probe` 驱动真实包并读世界状态断言。

- **主体—目标关系**：`watches` Relation。mission 从 agency **遍历边**发现目标，不是角色绑定——
  双目标机构走 4 条边、单目标走 2 条，且效果落在被盯目标**自己的 Component** 上（`alerted`）。
- **可见度分层 + 受限 Query**（本轮核心）：两个 mission 跑**完全相同的算法、读完全相同的表**，
  clearance 3 看到 8 条、clearance 1 看到 4 条，权重 30.0 vs 6.0。限制由 **Scope filter** 逐行
  比较 `dossier.clearance <= mission.clearance` 施加。探针特意断言**4 条 dossier 全部进构建**——
  否则就变成"藏数据"而不是"受限查询"，两者的区别正是这一项要证明的东西。
- **任务生命周期**：`transition_lifecycle → completed`，且完成后 tick 4/5 里计数器不再变化。
- **结果事件**：`invoke_capability` 省略 `target` 广播，analyst 收到 2 份并记下 payload。

故障注入：删掉 filter 后 clearance-1 也看到 8 条，探针报
`if this equals the clearance-3 count the filter is not restricting anything`。

**§4.7 的"两条只经 Contract 的跨机制链"已凑齐**（政治内部一条、情报内部一条），两个领域都不需要
Kernel 认识任何领域词汇。

**Event 链与 Capability 链不对称**（本轮发现，已写进 `finding_filed.dcapability` 注释）：
`invoke_capability` 省略 `target` 是**广播到锁内所有 provider**，发送方只点名合同；
而 `schedule_event` 省略 `target` 表示"当前 Scope 项"，**没有广播形式**。所以事件链跨机制必须
点名接收方的 Mechanism 类型，两端因此耦合。要 provider 无关的通知就只能用 Capability。
若将来要让 Event 链也能 provider 无关，需要给 `schedule_event` 增加广播目标——属于单独决策。

§4.7.1 的语法坑清单在本轮直接见效：情报包**零 authoring 语法错误**，七个坑一个没重踩。
唯一的错在探针侧——`ComponentStore::Find` 的参数顺序是 `(entity, type)`，且记录类型是
`world::ComponentRecord` 而非 `kernel::ComponentInstance`。

#### 4.7.x 外交与战区的原版文本依据（核查，2026-09-18）

做剩余领域前先核查了一件事：**这两个机制在原版里是写在 exe 里，还是有显式的文本逻辑**。
结论差别很大，直接决定参考机制能不能对着原始语义做。

**战区：没有机制文本，只有一棵可声明的树。**

- `theater/` 下这批原生内容的名字有误导，里面根本不是战区机制：`bp_settings.txt` 是**战略规划绘图
  工具**的选项（颜色 / 箭头 / 边框 / 图标，注释指向 `interface/battlearow.gfx`），加 53 个
  `.pln` 历史计划文件，抽查内容是 `#empty`。
- 战区真正出现的地方是 OOB，作为**指挥层级节点**：
  `theatre = { name location regiment = { type = hq_brigade } armygroup = { ... corps = { ... } } }`。
  这是初始数据，不是逻辑。
- 引擎暴露给文本的**只有四个常量**：`RADIO_CORPS_LEADER_DISTANCE = 100` /
  `RADIO_ARMY_LEADER_DISTANCE = 200` / `RADIO_ARMYGROUP_LEADER_DISTANCE = 300` /
  `RADIO_THEATHRE_LEADER_DISTANCE = 1000`（原版拼错 THEATHRE）。**层级有几级、每级叫什么，
  是写死在常量名里的**——这本身就是引擎认死四级的证据。
- 旁证三条：`static_modifiers.txt` 里 HQ / command / theatre 零命中；38 个 AI lua 里唯一的战区
  引用是 `ai_production_minister.lua:940` 一行**被注释掉的** `GetTheatreSubUnitNeedCounts()`；
  本模组自己的"设战区"（`decisions/SF_set_threate.txt`）只做
  `set_country_flag` 加 `country_event`，事件再 `load_oob`——**加载一个含 `theatre = {}` 块的
  OOB**。文本唯一的杠杆就是声明一棵树。
- 对照组：`common/combat_tactics.txt` 说明军事领域**被文本化**的部分长什么样
  （`trigger` / `base` 权重 / `countered_by` / attacker-defender 修正）。战区没有任何等价物。

**外交：动词表在 exe，但"对谁做、值不值得"全在文本。**

动作集合是引擎侧封闭枚举——`ai_foreign_minister.lua` 发出的是 `CAllianceAction` / `CNapAction` /
`CGuaranteeAction` / `CEmbargoAction` / `CDebtAction` / `CFactionAction` /
`CMilitaryAccessAction` / `COfferMilitaryAccessAction` / `CRequestLendLeaseAction`。但逻辑
本身四层都在文本：

| 层 | 位置 | 内容 |
|---|---|---|
| 评估 | `ai_diplomacy.lua` 918 行 | 19 个 `DiploScore_*`（Alliance / NonAgression / Embargo / Guarantee / InfluenceNation / CallAlly / LendLease / PeaceAction / JoinFactionGoal…） |
| 流程 | `ai_foreign_minister.lua` 744 行 | `ForeignMinister_Tick` / `_MilitaryAccess` / `_CallAlly` / `_Alignment` / `_Influence` / `_HandlePeace` |
| 参数 | `defines.lua` 的 `diplomacy = {}` | 60+ 常量：各动作 influence cost、relation change、neutrality limit、NAP 到期 45 月 / 不可破 6 月、破 NAP 的边境兵力比 2.0/1.0/0.5、租借 5%–15% IC |
| 规则 | `cb_types.txt` | 每个战争目标带 `is_valid` trigger、`prerequisites`、`on_add` / `on_completion` effect、`allowed_regions`、和平选项（`po_annex` / `po_demand_regions` / `po_puppet`…），外加 `peace_order` 优先级表 |

`cb_types.txt` 文件头自己写明了分界：`is_triggered_only - Triggered from within the code or by
event effects`——**触发点在 code，定义在文本**。另有 `faction_aims.txt`（阵营目标的 trigger
定义）。事件/决议能发的外交 effect 统计：`relation` 294、`war` 192、`end_war` 64、`alliance` 59、
`create_alliance` 53、`leave_alliance` 50、`non_aggression` 30、`guarantee` 25、
`join_faction` 15、`annex` 11、`military_access` 6、`release` 5。初始状态是纯数据：
`history/diplomacy/{Alliances,Guarantees,PuppetStates}.txt`。

**对本阶段的含义**：外交有可映射的显式语义，做参考机制时有原始依据可对齐。战区拿不到任何机制
文本——可导入的只有"层级树"这个数据结构和 4 个半径常量，所以战区参考机制只能是 Dillen 自己设计
的通用"层级归属 + 距离衰减"语义，Oracle 只能补观测证据、不能补定义。

**顺带一个和 §4.4.14 有关的发现**：原版 `.gui` **零逻辑**。搜遍 40 个文件的
`trigger|effect|potential|allow|visible|condition`，20 处命中**全是元素名或注释**
（`name = "effect"`、`name = "allowed_label"`、`GFX_bp_toggle_visible`）。`.gui` = 带名字的
盒子树 + 精灵引用 + 本地化键，**不含任何绑定信息**，原版靠 exe 按名字硬查。所以导入原版
`.gui` 在 Mapping Profile（§4.1 第 9 项）到位前只能得到空盒子。而本模组自己造的那层
（`interface/gui_plugins/*.txt` 的 `guiPlugin`，带 `factory = "declarative_gui"`、
`visibleWhen = "state.visible && state.active"` 表达式、`data_provider` / `tick_interval`，
背后 1313 行 lua）**才是有绑定语义的参照物**——将来 GUI 绑定应该对齐它，不是对齐 vanilla。

### 4.8 HOI3 移植阶段

只有 §4.5—§4.7 通过后才开始。本阶段不是复刻 `hoi3_tfh.exe`，而是让独立工具链理解 HOI3 内容表达，并将其映射到已经存在的 Dillen 通用语义空间。

固定顺序：

1. 冻结通用 External Corpus Importer ABI、Normalized Source IR 容器和版本契约；
2. 实现 HOI3 VFS、编码、Clausewitz 文本、CSV、Lua 数据、地图和资源的来源规范化；
3. 优先导入 `common/` 静态规则与类型定义，验证静态 Definition 管线；
4. 导入国家、省份、外交、战争、单位和领袖等历史/初始状态；
5. 将 HOI3 Scope / Trigger / Effect 解析为 Normalized HOI3 Semantic IR，由 Mapping Profile 映射为 Dillen `Algorithm Semantic IR` 中的 Scope Context、Trigger Predicate 与 Effect Transaction Block；
6. 在共享语义基础上导入 Event 和 Decision；
7. 最后处理原版 GUI / GFX、本地化与 Presentation 映射；
8. 使用 Oracle 只补充内容作者实际依赖、但文本本身无法确定的最小可观察语义证据。

Importer 不引用目标 Gameplay Contract；Mapping Profile 不读取原始文件；Kernel 不引用 HOI3 IR。成功导入只证明 Source / Mapping Compatibility，不自动证明 Gameplay 等价。

### 4.9 统一外部导入、来源追踪与查询绑定基础（2026-09-20）

本轮按“来源身份 → 外部导入 → Mapping Profile → Query / Presentation Binding”的顺序建立了第一条通用纵向闭环：

1. `dillen::source` 统一 `SourceId / SourceLocation / SourceSpan`、文档身份、SHA-256 内容身份、共享诊断与可追溯 `SourceMap`；Source Map 支持多来源、循环拒绝、迁移后 Transform 身份替换和端到端根来源追踪。Parser 与 Algorithm Source Span 已改用同一来源类型，修复了 Algorithm 声明在 Authoring Pipeline 中丢失 `SourceId` 的问题；
2. `dillen::external` 建立冻结式 External Importer Registry、External Corpus / Document 身份和通用 Normalized External Document。Normalized 节点保留顺序、重复字段、未知字段、结构化值与逐节点来源映射；Importer 输出必须通过结构、摘要和“最终追溯到 External 文档”的完整校验；
3. `dillen::adapter` 增加正式 Mapping Profile Registry。Mapping 只能读取已规范化文档并生成普通 Dillen Source，不能修改 Corpus / Importer / Schema / Mapping 身份；Projection Artifact 的 Source Map 必须形成 `External → Normalized → Generated` 的连续链；
4. Kernel / Runtime 增加共享 Query Binding 的第一条纵向切片，统一读取 Entity、Mechanism Instance 与 Static Definition 字段，完整保留 Boolean、Integer、Decimal、String、Reference、Enum、Object 和 List 值；Mechanism Panel 与 Map Mode 已改经同一编译器和运行时求值器读取，不再各自解释字段。

#### 4.9.1 Mapping 覆盖率计数（已完成，2026-09-20）

§4.9 立下的规则里有一条当时只有词汇、没有强制：“未知字段必须保留或明确诊断，不能静默丢弃”。

**导入侧这条由构造成立**——Normalized IR 是带 span 的结构化忠实副本，Importer 不解释任何东西，也就无从丢弃。
**缺口在 Mapping 侧**：`MappingFunction` 是自由的 `std::function`，`Compile` 校验了冻结、schema、身份不可篡改、
artifact 封印，**唯独没有检查输入被消费了多少**——一个什么都不读、产出空 artifact 的 mapping 会 `Compiled` 成功。

这与 §4.4.15 第四刀查出的 GUI 失效模式是同一类：未识别的东西被静默跳过，连诊断都不报，77 个 checkbox 连同
整棵子树消失而一切“通过”。那次的解法是**把缺口变成可数的**，这次照做。

- **`NormalizedConsumption`**：按 `(node, member)` 而非按 node 标记，因为 Clausewitz 对象常重复同一个键，
  两次出现是两件不同的事实。`MarkSubtree` 是另一种声明——“整棵子树我整体取用了”，和只标记命名它的那个成员
  不是一回事。
- **`MappingFunction` 多一个参数且不可选**。理由写在签名旁：一个悄悄只处理四十个成员里三个的 profile，
  和处理了全部四十个的，在外部看来一模一样，直到有人去数。
- **策略是 profile 的字段，不是全局规则**：`Diagnose`（默认）/ `Reject` / `Allow`。默认是 Diagnose 而不是
  Reject，因为**规则要求的就是“明确诊断”，拒绝比约定更强**，该由拥有 schema 的 profile 自己选。`Allow` 要
  显式写在注册处——而且**覆盖率数字照样进 report**：退出噪音不等于退出计数。
- 诊断码 `dillen.mapping.unconsumed_member`，span 是**原始键的 span**，经 Source Map 可追回语料文件。
  “这个 profile 忽略了某样东西”是真的但没用；“忽略了 corpus/fixture.txt 第 412 行”才有用。

门禁在 `mapping_profile_probe`：默认策略下 1/3 消费、其余两条各自带 span 的警告、警告数 + 已消费数 = 总数；
`Reject` 下同一 mapping 编译失败为 `UnconsumedInput` **且失败报告里仍带覆盖率数字**（“差多少”是第一个会被问的）；
`Allow` 下零警告但数字不变。故障注入（跳过整段未消费处理）→ `0 warnings, 1 consumed, 3 total`。

**过程中修的两处探针自身问题，都值得记**：

1. 原 fixture 是**一个无成员的标量节点**，覆盖率问题在它上面无从回答——mapping 不可能“漏读”一个没有内容的
   文档。换成三成员对象后才有意义。这是“探针看起来在测某件事，实际上测不到”的典型。
2. 原 mapping lambda **硬编码捕获了 profile 身份**写进 Source Map 的 transform。这在只有一个 profile 时看不出
   问题；策略用例用同一 mapping 注册第二个 profile 时立刻炸——因为
   `ValidateProjectionArtifact` 要求**每份生成源归属于 artifact 身份所指的那个 profile**（这条规则是对的）。
   改成读 `Compile` 盖好的 `output.identity.mappingProfile`，也就是真实 mapping 本来就该做的事。

**为什么先做这一件、再贯穿 Source Map**：Source Map 接到 Generated Source 之后，生成源会大量增加，而每一份都
出自某个 mapping。此刻加计数，规则从第一份生成源起就成立；等生成了几千份再加，就要回头审所有 profile，
而那时“哪些未消费是有意的”已经没人说得清。这和 `.gitattributes` 漏掉 `.dasset`、GUI lexer 漏掉十六进制字面量
是同一类：**没人消费的规则就没人发现它坏了**。

**另外两条对 §4.9 措辞的修正，避免半年后被当成已完成**：

- “Algorithm 与 Presentation 使用同一 Query IR”**目前是单向的**。`CompileQueryBinding` 的消费方全在
  Presentation（`map_mode`、`mechanism_panel`、`presentation_compiler`）；`src/runtime` 与 `runtime_compiler.cpp`
  零命中，Algorithm 仍走自己的 `read_path.cpp`。共享的是 `AlgorithmReadPathDefinition` / `CompiledAlgorithmReadPath`
  ——**Presentation 复用了 Algorithm 的读取路径机制**，不是两者共用一个 Query IR。方向对，统一尚未发生。
- `QuerySubjectKind` 目前只有 Entity / MechanismInstance / StaticDefinition，**Relation 与命名 Scope 缺席**，
  而原定要求里两者在列。补它们的自然时机是扩展嵌套 Query/Scope 那一步。

#### 4.9.2 Source Map 贯穿到 Generated Source 与 Authoring（已完成，2026-09-20）

§4.9 的待办里第二条是“让 Generated Dillen Source 进入 Authoring Pipeline 时继续保留外部来源链”。此前链条
到 Projection Artifact 为止：管线读生成字节的方式和读手写 Package 一样，所以生成源里的一个错误只能说
“definitions/probe.ddefinition 第 3 行”。**“因为 corpus/probe.txt 第 2 行写了 `}`”这个信息系统每一步都有，
在最后一道门被丢掉。**

**机制只有一条规则：生成源沿用它的 Artifact 给的那个 `SourceId`。** 不重编号、不铸新身份、管线与 Artifact 之间
没有翻译表。带生成源 span 的诊断可以直接交给 `SourceMap::TraceToRoots`，拿回语料位置。所有替代方案——入口处
重编号、id 转换表、并行的“生成源索引”——都会多出第二个“身份可能对也可能错”的地方，这样只有一个。

`authoring::ParseGeneratedSources` 把 Artifact 的生成源按普通磁盘文件的方式分类并解析后追加进 `ParseWorkspace`
（追加而非清空，所以生成包和手写包可以一起 Resolve）。拒绝三种情况并各自报告：Artifact 未封印/校验不过（在任何
字节被解析**之前**拒绝，和字体载荷先验摘要再交给解析器是同一条规矩）、虚拟路径匹配不到模板（一个产出无人能加载的
文件的 Mapping Profile，沉默会让这件事成立一整年）、以及 `SourceId` 与工作区已有的冲突（整个机制就建立在 id
有意义上）。

**一个放置决定值得记**：这座桥放在 `authoring` 而**不是** `adapter`——尽管 Artifact 出自 adapter。因为
“Mapping Profile 不读取原始文件”是**靠模块边强制的，不是靠 `MappingFunction` 签名**：签名给 mapping 一份
规范化文档，但一个够得到 `FileCatalog` 的 mapping 可以自己去开语料。桥放进 adapter 就等于把这个能力发给了
每一个 Mapping Profile。authoring 本来就读文件，再知道 Projection Artifact 是什么并不多给它危险。守卫里
`authoring` 因此增加 `adapter` 边，而**反向边故意缺席**。

##### 门禁：不是“链路通了”，而是“它说出了第几行”

`generated_source_trace_probe` 用合成语料（无 HOI3 词汇）跑完整条链：语料第 2 行写一个 Dillen 无法表示的裸
`}`，mapping 忠实照抄（不懂的值照抄而不猜，正是真实 mapping 的做法），Dillen 解析器报错，然后把**那条真实诊断**
的 span 交给 Source Map，断言落点是**语料第 2 行**。

断言写成“落点集合恰好是 {2}”而不是“能追到语料”，这个区别是实测出来的：**第一版每条 trace 都回到第 1 行**。
原因是我把 normalized → corpus 写成了整文件一条映射，于是所有 trace 都落回文件起点。链条存在，答案无用。

> **精度不是“链条有几环”的属性，是“每一环有多窄”的属性——而决定答案的是最宽的那一环。**

改成逐成员映射后落点才是第 2 行。探针注释里记了这次错误，因为这是这类系统最容易自我欺骗的地方：所有链接都在、
所有断言都绿、而每个 span 都指向字节 0。

故障注入（生成源进入管线时 id 加 100）→ **4 条断言同时红**，第一条就是
`the generated source entered the pipeline under a different SourceId than its artifact gave it`。

另外探针还断言：未知文档的 span **追不出任何 trace**。没有这一条，“它追到了”会被一个对任何问题都给同一个答案的
映射满足。

#### 4.9.3 运行时 Query Fault 报出声明位置（已完成，2026-09-20）

§4.9 待办里“把 Source Map 带入运行时 Fault 与作者诊断”的前半。绑定失败发生在一帧里：没有打开的文档、
进程里没有解析器、手边只有一个编译好的 slot id。此前失败最多能说**哪个字段**出错，而**哪个 Package 的第几行
声明了它**是编译期就有、在通往运行时的路上被丢掉的信息——和生成源以匿名字节进入 Authoring Pipeline
是同一种丢法。

贯穿了五层，每一层此前都不带 span：

1. `PresentationAssetNode` 增加 `span`，由 authoring parser 填**键的 span**而不是整个节点的——运行时失败
   说的是 `field = level` 那一行，指向外层块属实但无用；
2. `QueryBindingDefinition` / `CompiledQueryBinding` 增加 `declaration`，`CompileQueryBinding` 在任何失败
   之前就复制它，**这样编译不过的绑定也带着自己写在哪**（这恰是最常被追问的情形）；
3. `QueryEvaluationResult` 增加 `span`，`Reject` 多一个参数，**每一个非 Ok 的出口**都带上；
4. `CompiledPresentationView` 增加 `boundFieldSpans`，与 `boundFieldNames` / `boundFieldSlots` 并列——
   面板是从视图而不是从资产解析绑定的，没有这一条，文本就丢在“编译布局”和“读取数值”之间；
5. `MechanismPanel::Bind` 增加可选的 `fieldSpans`（可选是为了现有四个调用点不动，但持有编译视图的调用方
   应当传 `&view.boundFieldSpans`）。

##### 门禁：对着真实 `.dasset` 核，不对着自己编的数字核

`query_fault_span_probe` 查两半，缺一不可：**生产侧**——编译出的视图为每个绑定字段带的 span，**读真实
`province_panel.dasset` 找出那一行**再比对；**载送侧**——从该声明编译出的绑定保住 span，求值失败时报出它。
只查后者的话，每个 span 都指向字节 0 也会全绿，而这正是此类管道最典型的自欺。

还断言了 `Missing`（不只是 `Fault`）同样带 span——否则调用方得逐个 case 判断哪些出口有位置信息。

故障注入（在解析器处丢掉 span）→ **6 条断言同时红**，第一条就是 `carries no source at all`。

**探针自身的一个错，值得记**：第一版辅助函数用“包含 `field` 且包含字段名”找行，取到了第 5 行并报告代码错了
——而代码指的第 22 行是对的。`field = level` 在这份资产里出现**两次**：`requires` 块里声明“这个视图可以读它”，
`content` 块里那个控件**真的读它**。两者是不同的陈述，fault 属于后者。改成匹配 `value = {` 与
`field = <名>` 同行。

> 这是本轮第三次出现同一种情形：**探针报红时先问“是代码错了还是我的期望错了”**。前两次分别是 mapping 探针的
> 空 fixture 和硬编码身份，这次是“同一个字符串在文件里有两种含义”。

##### 仍然缺的一半

**Frozen Catalog 尚未带 span**。Semantic IR → Frozen Bytecode 这一跳没有记映射，所以编译期错误还不能从
冻结产物回溯。运行时这一侧已通：`.dasset` 手写时回溯到文件行；该资产若来自 Mapping 生成，再经 §4.9.2 的链条
可继续回溯到语料行——两段链条在 `SourceId` 上对接，中间没有翻译表。

（这一半已在 §4.9.4 补齐。）

#### 4.9.4 Frozen Bytecode 与运行时 Algorithm Fault 报出作者行（已完成，2026-09-21）

§4.9.3 遗留的那一半。Query 绑定失败与 Algorithm 失败看起来是同一件事，实际难度差一个数量级：绑定从声明到
失败之间只隔一次编译，而 Algorithm 之间隔着 **Semantic IR 构建 → resolve → 降级为 Frozen Bytecode → VM
执行**，四步里任何一步丢掉位置都不会报错——fault 仍有 code、仍有 message，只是说不出在哪。

贯穿的落点（自下而上）：

| 层 | 此前 | 现在 |
|---|---|---|
| `AlgorithmBytecodeInstruction` | 只有 opcode / slot / 常量 | 增加 `sourceSpan` |
| `runtime_compiler` 两条降级路径 | 到字节码就止步 | `lowerTransact` 与声明式循环各自搬运 span |
| `BytecodeTransactionOutcome` | 只有 status / message / commands | 增加 `sourceSpan` |
| `SemanticExecutor` | 语义层失败无位置 | `currentSpan_` 随语句 / 块 / 效果推进，`ExecutionFailure` 统一盖章 |
| `DeclarativeAlgorithmResult` | — | 增加 `sourceSpan` |
| `AlgorithmInvocationResult` | — | 增加 `sourceSpan`，`SetFailure` / `SetBudgetFailure` 多一个默认参数 |

**两处都盖在“唯一出口”而不是“每个 return”**。`EmitBytecodeTransaction` 的函数体有十几个 return，其中几个
在 switch 分支里、而分支会随 opcode 增加；`ExecutionFailure` 的调用点约二十个，有几个在根本没理由知道 provenance
的求值器里。逐点盖章意味着**每个新增 opcode / 新增 fault 路径都必须记得**，而忘记的那一个产出一个没有位置的
fault，且没有任何迹象表明少了东西——这正是 span 当初在字节码边界被丢掉的方式。所以函数体拆成
`EmitBytecodeTransactionBody` + 一层只负责盖章的外壳；执行器则把“当前在执行哪一条作者写的构造”作为状态维护。

一个容易漏的细节：`ExecuteBlock` 在遍历 scope 的每个取值时**重新写回块自己的 span**。否则上一轮的 effect 或嵌套
块会把 `currentSpan_` 留在它自己身上，这一轮 trigger 出错就会报到“刚刚成功执行过的那条语句”上。

##### 一个刻意不做的决定：`AlgorithmFaultState` 不带 span

`kernel::AlgorithmFaultState` 挂在 Mechanism 实例上，**进存档、进确定性摘要**。span 是**作者期信息**：它指向
某个 `SourceId` 里的偏移，而那份文档在下一个 Package 修订里可能已被重排。把它放进世界状态，等于让“有人给文件
重新换行”成为两次同一世界运行产生分歧的理由。

> 玩家带着走的 fault 说的是**什么**失败了；它写在第几行，属于**看见它失败的那一次运行**。

因此 span 只活在 `AlgorithmInvocationResult` 这一层——诊断被读取的地方。

##### 门禁：诱饵指令

`algorithm_fault_span_probe` 合成一份真实 `.dalgorithm` 文本（真解析器、真 span），编译进 FrozenRuntimeCatalog，
建世界、跑一个健康 tick，然后把 `value` 推到 `int64` 上界，再跑一 tick 触发溢出——**一个编译器无法预知的失败，
因为它取决于执行那一刻的世界状态**，也正是除了 span 之外什么线索都没有的那类 fault。

查三件事：**冻结侧**（字节码本身带 span，对着文本搜出来的行号核，不对着自己编的数字核）、**运行时侧**
（`AlgorithmInvocationResult` 报出同一行）、以及**区分度**——tick 阶段有**两条**指令写在两行上，只有第二条会失败。
只有一条指令的探针，会被“盖程序的 span”“盖阶段的 span”“盖第一条的 span”全部满足。

两次故障注入：

1. 编译器丢掉 `instruction.sourceSpan` → **6 条断言同时红**，冻结侧与运行时侧一起塌；
2. VM 改成盖“第一个阶段第一条语句”的 span → **冻结侧仍全绿，只有运行时侧红**（报第 10 行、实际第 14 行）。
   第二次注入证明运行时断言不是搭着冻结侧的便车过的。

全量门禁 73/73 通过，零编译警告。

#### 4.9.5 Scope 求值脱离 Algorithm：共享一个求值器而不是两个（已完成，2026-09-21）

“扩展可编写的嵌套 Query / Scope”的第一刀。先量了差距，再动手：

| 能力 | Algorithm Semantic IR | Query Binding（Presentation）|
|---|---|---|
| 根 | 9 种 ScopeRootKind | 3 种 QuerySubjectKind |
| 关系步进 | N 步 | `traverseRelation` 是个 **bool**，即 0 或 1 步 |
| Filter | N 条 compare 表达式 | 无 |
| Predicate | 12 种，可嵌套 | 无 |
| 嵌套 Scope | 有（块内命名绑定、lexical）| 无 |
| Cardinality | 参与静态契约校验 | `QueryCardinality` **被复制但从未被读取** |

差距不是“少几个枚举值”，是**一整套机制只有 Algorithm 能用**。原因很具体：Scope / Filter / Predicate 的求值写在
`SemanticExecutor` 里，而它的每个入口都要 `AlgorithmInvocationContext`，后者以**引用**持有一个正在执行的
Mechanism 实例——Presentation 没有、也造不出这个东西。

##### 拒绝的那个方案

给 Presentation 写第二个 Scope 求值器。写完的当天两者一致，之后各自漂移，而且**没有任何东西会去比对它们**。
Query Program 的全部意义就是 Algorithm 和 Panel 用同一份代码读世界；两份实现等于这个意义当场作废。

> 所以**收窄上下文，而不是分叉求值器**。

`SemanticQueryContext` 只拿求值真正需要的东西：`query` / `snapshot` / `catalog` / `budget` 四个必备项，外加
`instance` / `rng` / `scheduledEvent` / `subject` 四个**指针**——null 是合法状态。Algorithm 留空 `subject`，
Query 留空 `instance`。够不到的根不是"读出 0"，而是**明确说够不到**：`Scope root 'invocation' names the
Mechanism running the Algorithm, and this context has none`。

改动量比预想小得多，因为耦合是可数的：全文件 48 处 `context_.`，其中 Scope 求值只碰 4 个成员
（`query` / `snapshot` / `catalog` / `instance`），Effect 才需要完整上下文。`SemanticExecutor` 因此同时持有
窄上下文（永远在）和 `invocation_` 指针（Query 下为 null，所有 Effect 路径先行拒绝）。

一个刻意的取舍：“上下文供不起这个根”没有做成 `SemanticStatus` 的第五个状态。该枚举在 34 处被**直接比较**、
无一处 switch，新增状态要手工补进每一个 `== Fault`，漏掉的那个会把“够不到的根”变成静默成功。改为 `ScopeResult`
上一个 `unavailable` 标志，公开边界再映射成 `SemanticScopeStatus::Unavailable`。

##### 门禁：一个 Scope，两个调用方

`semantic_query_scope_probe` 取**同一个 Scope**（从 FrozenRuntimeCatalog 里读回来，不是探针重建的）解析两次：
一次经 Algorithm（给选中的实体打标记），一次经 `EvaluateSemanticScope`（完全没有 Algorithm）。然后断言两个集合
相等，**并且**等于探针自己遍历世界算出的集合。第三条不可省：两个错得一样的求值器能满足前两条。

另外钉死两件"不许悄悄发生"的事：根在调用者实例上的 Scope 必须报 `Unavailable` 而不是解析成空集；预算被饿死必须
报 `BudgetExceeded` 而不是返回它来得及走完的前缀。

两次故障注入：

1. 让独立入口丢掉 filters（模拟"第二个求值器忘了过滤"）→ 两条断言红，Query 选出 4 个、Algorithm 选出 2 个；
2. `ScopeUnavailable` 不再打标志 → **只有** Unavailable 那条红，其余全绿，证明它不是搭便车。

**探针自身的一个错，值得记**：第一版只断言 `LastTickAlgorithms().FailedCount() == 0`，而**一个根本没运行的阶段
完美满足这一条**——实例还停在 `Created`，Tick 只访问 `Active`。于是"Algorithm 标记了 {}"看起来像 Scope 坏了，
实际是 Algorithm 压根没跑。补了 create 阶段，并把"tick 恰好被调用 1 次"写成断言。

> 这是本轮第四次同一种情形：**探针报红时先问"是代码错了还是我的期望错了"**。前三次是 mapping 探针的空 fixture、
> 硬编码身份和"同一字符串两种含义"，这次是**空报告不等于成功**。

##### 还差的三刀

1. `QueryBindingDefinition` 承载 Scope（而不是只有单跳 ReadPath），并补上 `QuerySubjectKind` 缺的 Relation
   与命名 Scope；
2. Presentation Authoring 能**写**嵌套 Scope / Filter；
3. `QueryCardinality` 真正参与——目前它被复制进 `CompiledQueryBinding` 之后再没人读过。

全量门禁 74/74 通过，零编译警告。

#### 4.9.6 Query Binding 承载 Scope，Cardinality 变成契约（已完成，2026-09-21）

§4.9.5 让 Scope 求值可以脱离 Algorithm；这一刀是 Binding 真的用上它。此前一条绑定只能表达一句话：
**“这个主体、至多一跳关系、一个字段”**。

##### `subject` 根：`invocation` 的镜像

新增 `AlgorithmSemanticScopeRootKind::Subject`——Query 被问到的那个东西（正在着色的省、面板正在显示的实例）。
它和 `Invocation` 严格对称：Algorithm 有调用者、没有 subject；Query 有 subject、没有调用者。

关键在于**两个方向都在 resolve 期拒绝**，而不是留到运行期：作者在面板绑定里写 `root = invocation`，应该在
Package 载入时就被告知，而不是等到面板第一次绘制。为此 `SemanticResolver` 增加 Query 模式（`hasInvocation_` 为
假、带一个声明的 subject），并新增 `ResolveQuerySemanticScope` 入口——**同一个解析器、同一套规则、同一套诊断**。
§4.9.5 那个运行期 `Unavailable` 于是退居第二道防线，兜住"未解析就到了求值"的情形。

##### 终端由 Scope 的结果决定，而不是由 `subject` 决定

这是容易写错的一处。`definition.subject` 说的是**绑定被问到什么**，而终端读的是**Scope 走到了什么**——两者
是不同的问题。一个绑定在省上（subject = Entity），Scope 可以走到治理它的 Mechanism 实例，那么终端读的是
Mechanism 字段。所以 `CompiledQueryBinding` 记 `scopeResult`，终端按它分派。

附带解决的一处：Static Definition 终端此前从**某一条 Definition 的 id** 解析字段槽，而 Scope 可以选出很多条。
改为从**类型的 layout** 解析——同类型的 Definition 共享 layout，这正是"当前适用的这一类规则"能成为一个可读
Scope 的前提。

Scope 结果落在 Relation 或 Value 上的，**编译期直接拒绝**：`RelationSchema` 只有类型和两端、没有字段，而 Value
本身就是答案，对它读字段是范畴错误。拒绝在这里而不是求值期，于是这种 Package 是**载不进来**，而不是画出一片空白。

##### Cardinality：从注释变成契约

`QueryCardinality` 自定义以来被复制进 `CompiledQueryBinding`、然后**再没人读过**——没有后果的声明等于没有声明。
它此前也无从检查：一条绑定只可能返回 0 或 1 个值。有了 Scope 才有"多少个"这个问题，于是
`ExactlyOne` / `ZeroOrOne` / `Many` 各自有了可观测行为。

无 Scope 的旧路径一行没动：它在结构上只能产出一个值，契约是结构保证的。

##### 门禁：诱饵在“两个主体”

`query_scope_binding_probe` 建一张小图（a→b、a→c、b→d，rank 各为 1..4），编译**一条**带 Scope 的绑定，然后：

- 从 a 求值得到 `{2, 3}`，从 b 得到 `{4}`，从 d 得到 `Empty`——**同一条编译产物、三个主体、三个答案**；
- 加一条 `rank > 2` 的 filter，a 的答案收窄到 `{3}`；
- 把同一个 Scope 声明成 `ExactlyOne`，a（两个值）报 Fault、b（一个值）通过、d（零个）报 Empty；
- `root = invocation` 的绑定**编译失败**，且错误信息里出现 `invocation`；
- 无 Scope 的绑定照旧读主体自己的字段。

"两个主体两个答案"那条不可省：**一个完全无视 subject、直接枚举全世界的 Scope，能满足这里其余每一条断言**。

两次故障注入：

1. 让 subject 只取第一次见到的那个（模拟"Scope 不看主体"）→ **5 条断言同时红**，第一条就是
   `b's neighbours read {2, 3}, expected {4}`；
2. `ApplyCardinality` 原样返回 → **3 条红**，其中 `a binding declaring exactly one value accepted two`，
   其余保持绿。

##### `QuerySubjectKind::Relation` 为什么还没补

原计划这一刀要补它。核实后发现**现在补上会是个用不了的枚举值**：`RelationSchema` 只有类型和两端、没有字段，
而 Scope 的步进是"实体经关系到实体"，**没有"从一条边走到它两端"这一步**。所以 Relation 主体既没有可读终端、
也无法走出去。

补它需要先有 `AlgorithmSemanticScopeStepKind::RelationEndpoint`。在那之前加这个枚举值，等于违反 §5 的
"为未来可能使用的功能提前扩大 Kernel 公共 API"。命名 Scope（`Named` 根）则已随 Scope 一并可用。

#### 4.9.7 Presentation Package 可以书写 Scope（已完成，2026-09-21）

§4.9.5 让 Scope 求值脱离 Algorithm，§4.9.6 让 Binding 承载 Scope——但两者都**只能从 C++ 够到**：那两个探针里的
Scope 是手工构造的，而这不是任何人写内容的方式。Presentation Package 那一侧仍然只能说"这个主体、至多一跳、
一个字段"。

##### 一份语法，一个解析器

`.dasset` 现在可以写：

```text
queries = {
    query = {
        name = strong_neighbours
        subject = entity
        cardinality = many
        scope = {
            root = subject
            steps = { relation = { type = ...  direction = outgoing } }
            filters = { compare = { left = { field = { ... } }  op = gt  right = { constant = 2 } } }
        }
        component = ...  component_field = rank  component_version = 1
    }
}
```

其中 `scope = { ... }` 交给**既有的 `ParseSemanticScope`**——就是读 `.dalgorithm` 的那一个，不是 Presentation
自己的副本。这是把它做成 parser 改动而不是在 `src/presentation` 新增 reader 的全部理由：

> 一套语法两个解析器，写完那天一致，之后永远漂移，而且**没有任何东西会去比对它们**。

`AlgorithmSemanticScopeRootKind::Subject` 的文本 `root = subject` 也加在这里，于是它在两种文件里是同一个词。

##### 语法与语义是两遍

`root = invocation` 写在面板绑定里**能解析通过**，在 Binding resolve 时才被拒绝，且错误信息指明上下文
（"a Query Binding has a subject instead"）。这是刻意的：一段 Scope 从 Algorithm 剪过来贴进面板，作者应该
读到"这里该写 subject"，而不是"未知的 root"。

##### 指纹：宁可存两份，也不要一个会烂掉的结构哈希

`PresentationAssetQuery` 同时保留**作者写的原始子树**（`source`，未定型的 `PresentationAssetNode`）和
**解析后的 `QueryBindingDefinition`**。后者供编译器用，前者供 Presentation 指纹哈希。

这一份冗余是故意的。指纹必须覆盖作者写下的一切——注释里早就写了理由："a skin that starts reading a different
field is a different skin"。而如果改去哈希**解析后的 Semantic IR**，就等于把一份 IR 的结构哈希写进指纹文件：
**此后 IR 每新增一个字段都会被静默漏掉**，两个读着不同东西的 skin 共享同一个身份，直到有人偶然发现。未定型的
子树则是**构造上完整的**——它就是作者写的那些字节，而 `WriteNodes` 本来就会哈希这种树。

> 同一个取舍在本轮出现第三次：**"构造上不可能漏"胜过"写得更整齐但要靠人记得维护"**。前两次是字节码 span 盖在
> 唯一出口、以及 `unavailable` 不做成第五个状态。

##### 门禁

`presentation_query_authoring_probe` 解析真实 `.dasset` 文本，在一张小图上求值：带 filter 的 Scope 从 a 读出
`{3}`；无 scope 的查询仍读主体自己的字段 `{1}`；把 filter 阈值从 2 改成 3 后**指纹改变**且答案变成 Empty；
`root = invocation` 解析通过、编译失败且信息里同时出现 `invocation` 与 `subject`。

两次故障注入：

1. 指纹不哈希 query 子树 → **只有指纹那条红**（改阈值前后指纹相同）；
2. 解析后把 filters 清空（模拟"第二个 reader 只读了 steps"）→ **2 条红**，a 读出 `{2, 3}` 而不是 `{3}`。

##### 还差的两步

1. 把命名 Query 接进控件与地图模式（`value = { query = <name> }`），现在 Binding 已可书写但布局还引用不到它；
2. `AlgorithmSemanticScopeStepKind::RelationEndpoint`，以及随之才有意义的 `QuerySubjectKind::Relation`。

#### 4.9.8 地图模式接上命名 Query（已完成，2026-09-21）

§4.9.7 让 `.dasset` 能**声明** Scope，但还没有任何东西**用**它。地图模式是第一个消费者，也是最干净的一个：
一个模式给每个省算一个颜色，主体天然是"正在着色的那个省"，基数天然是"至多一个值"。

##### 为什么必须走 `queries` 而不是让 map_mode 自己读 scope

`map_mode.cpp` 拿到的是 `PresentationAssetNode`——Kernel 不赋予含义的**未定型树**，而 `ParseSemanticScope`
接受的是 `SyntaxNode`。也就是说，想让地图模式内联写 `scope = { ... }`，就得在 `src/presentation` 里**再写一个
Scope reader**，写在未定型树上。

这正是 §4.9.7 拒绝过的事。出路是把 Scope 的声明位置统一到**资产级的 `queries` 块**（已定型、由共享解析器读），
模式只按名字引用：

```text
queries = { query = { name = owner_colour  subject = entity  scope = { ... }  component = ... } }
content = { mode = { id = political_by_query  query = owner_colour  mapping = { kind = value } } }
```

内联的 `component` / `component_field` / `relation` 形式原样保留——它是一跳，是现存每个模式写的东西；
**Scope 是"一跳不够用时"才去拿的东西**。

顺手把 mapping 的读取抽成 `ReadModeMapping`：在第二种声明方式出现之前它内联在 `Bind` 里，留着就意味着
两种写法的模式可能对 `ramp` 的含义产生分歧——而这种差异不会有人专门去找。

还拒绝了一种配错：命名的 Query 若不是关于 Entity 的（比如声明成 Mechanism 主体），在 Bind 期就报错。否则它
会在每一帧被塞进一个省 id 然后 fault。

##### 门禁：在真实 1936 世界上做等价性对照

`map_mode_probe` 里新增一段：把 shipped 的 political 模式**改写成 Scope 形式**（`root = subject` 经
`dillen.country.owns_region` 反向一跳，读 `dillen.country.identity.colour`），两种形式各刷一次调色板，
断言**逐字节相同**，且 absent 计数相同。

在真实内容上做这件事是有意的：**玩具图抓不到"一百个省方向对、到了岛屿就错"的 Scope**。这里是 14187 个省。

故障注入（把 Scope 的 `direction` 从 `incoming` 翻成 `outgoing`）→ **2 条断言红**：
`10640 of 14188 provinces are coloured differently`，且 absent 从 3547 变成 14187。

##### 控件那一半为什么没做

`value = { query = <name> }` 这一半**核实后没有做**，原因不是工作量：`MechanismPanel::Bind` 现在是从
**字段名 + 一个 Definition** 重新构造绑定的（`mechanism_panel.cpp` 里自己 `CompileQueryBinding`），而不是
消费视图里已经编译好的 `CompiledQueryBinding`。Query 绑定的控件在这个模型里**没有运行期通路**——加一个
`ControlPropertyKind::Query` 只会得到一个编译得过、运行时什么也不读的控件。

先要做的是让 `MechanismPanel` 改用视图自己的编译产物，那是下一刀。

#### 4.9.9 控件绑定命名 Query（已完成，2026-09-21）

§4.9.8 末尾点名的前置条件。`MechanismPanel::Bind` 此前接收的是**一个 Definition 加一串字段名**，然后自己
`CompileQueryBinding` 造出绑定。两个后果：

1. **同一个事实被推导了两遍**——布局编译时解析一次，读取方再从字符串解析一次。今天一致是因为它们读同一份
   Catalog，而**没有任何东西在比对它们**；
2. **给布局能绑什么设了天花板**。一个命名 Query 没有字段名可以交出去，主体若是 Entity 也没有 Mechanism 槽，
   这个签名根本表达不了——于是 Query 绑定的控件会"编译得过、运行时什么也不读"。

##### 三个平行数组 + 一个根本没存的东西

`CompiledPresentationView` 原来带 `boundFieldNames` / `boundFieldSlots` / `boundFieldSpans` 三个平行数组，
而**第四样东西——编译好的 Query Binding——根本没存**，谁用谁重造。改成一个 `CompiledViewBinding` 的数组：

```text
field / slot / declaration / query
```

平行数组在"每条绑定都是布局按名字指定的一个 Mechanism 字段"时还撑得住；绑定可以是命名 Query 的那一刻就撑不住了
——那种绑定没有字段名、主体是 Entity 时也没有槽，四列里有三列是空填充。

`ControlTree::BoundFields()` 随之删除：它唯一的用途就是把名字喂给 `panel.Bind`。

##### 读取时的主体要看绑定自己怎么声明的

字段绑定问的是"治理这个省的 Mechanism 实例"，Entity 根的 Query 问的是"这个省本身"。**两者都是 64 位整数，
把其中一个的 id 递给另一个在任何地方都不是类型错误**——它会每一帧 fault，报的还是"Definition 不对"，离
"这个 Query 问的是省"差得很远。所以 `Read` 按 `binding.query.subject` 选主体。

同理放宽了两处硬要求：Definition 只在**确实有 Mechanism 字段绑定时**才要求；实例缺失也只在**确实有绑定需要它**
时才算致命。否则一个纯 Entity Query 的面板（显示地理，不显示机制）会因为"没有 Mechanism"而被拒。

##### `query_value` 是新控件，不是 `value` 的新属性

`value` 指定的是视图那一个 Definition 的字段，永远读到一个值；`query_value` 经 Scope 读，所以能显示**根本不在
这个 Mechanism 上的东西**——拥有者的名字、邻省的补给。把两者塞进 `value` 意味着一个"有时缺席的必填属性"，
而 schema 就再也说不清哪个是必填。

声明成 `many` 的 Query 绑到控件上，**编译期拒绝**：一个控件渲染一个值，而目前没有任何列表控件。拒绝在这里，
作者会被告知；留到读取期，那个控件只会变成空白。

##### 门禁：两个控件必须读到不同的东西

`control_query_binding_probe` 编译一份同时含 `value = { field = level }` 与
`query_value = { query = neighbour_rank }` 的视图，断言：字段绑定带名字与槽、Query 绑定**不带字段名**且带
Scope、两者行号不同；然后**实际求值**——b 的邻居 c 的 rank 是 3，而 Mechanism 字段是 7。

最后这条是区分度所在：**如果编译器悄悄把 Query 控件也解析成那个 Mechanism 字段，上面每一条断言都仍然成立**。

两次故障注入：

1. 解析命名 Query 时丢掉 Scope → **2 条红**，包括 `read something other than b's neighbour's rank of 3`
   （读成了 b 自己的 2）；
2. 去掉 `many` 的编译期拒绝 → **2 条红**，`a control bound to a many query compiled`。

##### 还差的

`AlgorithmSemanticScopeStepKind::RelationEndpoint` 与随之才有意义的 `QuerySubjectKind::Relation`
（理由见 §4.9.6 末尾）。另外没有列表控件，所以 `many` 基数目前只有地图模式以外的调用方能用。

这不是 Query / Presentation Binding 的最终完成状态。已完成：Generated Dillen Source 合并进 Authoring Workspace 时保留并重映射外部来源链；Source Map 已进入 Frozen Catalog、运行时 Fault、作者诊断和启动身份；Binding 已承载可编写的嵌套 Scope / Filter / Predicate、稳定 Iterator、集合基数、独立终端类型与统一缺失策略。**剩下的是 `AlgorithmSemanticScopeStepKind::RelationEndpoint` 与随之才有意义的 `QuerySubjectKind::Relation`（理由见 §4.9.6 末尾），以及一个能渲染 `many` 基数的列表控件**。科研、生产、外交、政治、情报和战区四领域/六参考包均继续暂停，不能抢在这些通用能力之前实现。

### 4.10 统一哈希与符号驻留（Hash Register，五刀已完成，2026-09-21）

引擎里的哈希检索与哈希值散落在各处，长期看不利于存档验证与联机同步。目标是 `src/hash_register/`：一个统一的
ID / 字符串驻留系统（对标 Unreal 的 `FName`），所有模块经它拿 ID。

五刀全部落地：§4.10.0 立黄金表 → §4.10.1 建模块搬原语 → §4.10.2 驻留表与碰撞拒绝 → §4.10.3 收编另外两个闭包
→ §4.10.4 指纹取帧归位 → §4.10.5 诊断兑现。

**贯穿这五刀的一条线**：三处"注释说对了意图、实现没有兑现"。presentation 声称自己的哈希与模拟分离（实为删掉
域前缀的同一份）、presentation 指纹声称与 ruleset 指纹同一个混合器（实为两条不同的第二通道）、十二处注册表各自
声称在查碰撞（实为各看各的、且漏掉所有不经注册表的 id）。**共同点是：读起来都对，而没有任何东西在检查它们。**

#### 4.10.0 先立不可再生的身份黄金表（已完成，2026-09-21）

##### 先量：不是"到处都是哈希"，是五族各自重写

| 族 | 位置 | 算法 | 是否进存档 |
|---|---|---|---|
| 身份哈希（带域前缀） | `kernel/mechanism_ids.cpp` | FNV-1a 64 + `domain:` 前缀 | **是** |
| 身份哈希（无域前缀） | `presentation_schema.cpp`、`frozen_presentation_catalog.cpp` | FNV-1a 64，逐字节相同 | 否 |
| 身份哈希（无域、无零保护） | `compatibility/hoi3/content/` **9 处** | FNV-1a 64 | 否 |
| 指纹混合器（双通道） | `ruleset_fingerprint.cpp`、`presentation_asset.cpp` | FNV + **各自不同的**第二通道 | 指纹进存档 |
| 内容摘要 | `package_content_digest.cpp` | SHA-256 | 摘要进 Package Lock |
| 零散混合 | `file_catalog.cpp`、`client_state.cpp`、`runtime_save_codec.cpp` | 各写各的 | 校验和进存档 |

`Stable*Id(` 调用点 **765 处**。三个具体发现：

1. **声称的隔离只是注释，不是机制。** `presentation_schema.cpp` 写着 "a hash local to presentation, **not** the
   one the simulation's Stable Identity layer uses"，但它就是 kernel 的 `HashText` **去掉域前缀**后逐字节相同；
   presentation 自己的两个域之间也不分离——`StablePresentationViewId("x") == StableControlKindId("x")`，
   只有强类型在编译期挡着。
2. **hoi3 那 9 个少了零保护**（kernel 与 presentation 都有 `value == 0 ? 1 : value`），且用了**三种**域分离方案：
   Bookmark / Scenario 用种子 `'BOOK'` / `'SCEN'`，其余裸 FNV 无分离，UnitModel 另有结构化拼接。
3. **碰撞检测被复制了 12 遍且只覆盖注册表内部。** 每个 registry 一段 `id 相同而 canonicalName 不同` 的 O(n)
   线性扫描；而**在调用点直接铸造、从不经过注册表的 id**（parser 里 174 处、map_mode 里的
   `StableRelationTypeId(relation->value)`）撞了没人知道。

##### 设计判断：三件事要分开，不能合并成"一个哈希"

现在纠缠在一起的是三个职责：**身份**（名字 → 稳定 id，FName 的活）、**完整性**（字节/结构 → 指纹，存档验证与
联机同步靠它）、**驻留**（id → 名字、碰撞拒绝，目前**完全没有**）。

`presentation_asset.cpp` 里已有一条**有理由的**注释说两个指纹混合器故意不共享——"must be free to diverge in
what they cover"。这个理由成立，方案不推翻它：

> 共享的是**原语**（那段算术），不是**策略**（混什么、用哪个版本标签）。位置统一，语义不统一。

##### 为什么第 0 刀是黄金表，而且没有 capture 开关

`runtime_save_codec.cpp` 里 `writer.U64(id.value)`——**哈希值直接写进存档**。所以身份哈希是一份**已冻结的持久化
契约**：把五份重复实现并成一个模块是该做的重构，而**不先留下逐值记录就动手**，正是重构静默作废全部存档的方式。

因此 `stable_identity_golden_probe` **刻意不提供 capture 模式**。地图模式的黄金有 `DILLEN_CAPTURE_..._GOLDEN=1`，
因为重算一张调色板既便宜又可逆；重算这些两者皆非。数字只能由人手工改，而改它的理由只有一个——**决定此前的存档
不再可载入**。探针在失配时仍会打印可直接粘贴的行，但**依然判红**。

三个闭包分开记：kernel（在存档里）、presentation（在确定性闭包之外，值允许变）、hoi3 导入侧（也不进存档）。
CMake 按 `DILLEN_BUILD_PRESENTATION` / `DILLEN_BUILD_HOI3_COMPATIBILITY` 追加链接与宏，所以
**core 构建记 24 个、standalone 构建记 34 个**，两种配置都绿。

##### 不止是常量表

只钉常量的话，**一个"每个调用点返回不同常量"的假哈希也能全绿**。所以还钉了这些数字应有的性质：同一个名字经
12 个域必须两两不同且都非零；复合 id 的**每个参数**都要影响结果（含 `StableRelationId` 正反向必须不同）；
归一化后的拼写与其正规形必须铸出同一个 id。

另外把**今天的两条"不该如此但确实如此"**也写成断言：presentation 两域相等、hoi3 的 Region 与 Technology 相等。
第 3 刀修好它们时，**要改的就是这两条断言**——于是"改变"成了一次有记录的决定，而不是某天悄悄发生的事。

`CountryTag::StableId` 也记了，但标注了它**不是哈希**：`0x474552` 就是 `"GER"`，是双射而非摘要。哈希寄存器
必须原样放过它——可逆的 id 塞进符号表是白丢一个性质。

##### 门禁

两次故障注入：

1. 删掉 `HashText` 的域前缀 → **35 条红**，其中 11 条是 `domain '...' shares a value with another domain`；
2. 把 FNV 质数改一位（经典的"无害清理"）→ **22 条红**，并打出
   `These numbers are written into save files ... breaks every existing save`。

##### 还剩五刀

1. ~~建模块、搬原语，`mechanism_ids.cpp` 转调（黄金表逐位不变）~~ → §4.10.1；
2. ~~驻留表 + 碰撞硬拒绝（取代 12 处重复扫描，并覆盖从不经过注册表的调用点）~~ → §4.10.2；
3. ~~收编 presentation 的 2 个与 hoi3 的 9 个，各带域标签、补零保护~~ → §4.10.3；
4. ~~指纹与摘要的原语归位，各自保留版本标签与覆盖范围~~ → §4.10.4；
5. ~~兑现收益：诊断说得出**符号名**，而不是一串 64 位数字~~ → §4.10.5。

#### 4.10.1 模块落地，算术归位（已完成，2026-09-21）

`src/hash_register/` 成为依赖图的**最底层**：`PUBLIC_LINKS` 为空，架构守卫里 `mayInclude` 也为空，`kernel`
新增一条指向它的边。守卫覆盖从 13 个 standalone 模块变成 14 个。

##### 模块只拿算术，不拿策略

`hash_primitive.hpp` 提供 `MixByte` / `MixBytes` / `MixUnsigned` / `Finish` / `HashSymbol`，全部 `constexpr`。
留在 `mechanism_ids.cpp` 的是**策略**——每个身份挂哪个域标签、复合身份按什么顺序拼。这个分法就是重点：

> 混合器共享，因为没有理由有两份；**域标签不共享，因为它才是把同名的 Entity 类型与 Component 类型分开的东西**。

`hash_primitive.cpp` 只放三条 `static_assert`（空符号仍受零保护、域与文本不可互换、八字节定宽能分开 1 与 256）。
它存在的理由不是代码量，而是**让这个模块是一个库而不是一堆头文件**——一个 CMake 能命名、守卫能圈定、链接表能
显示的目标。纯头文件模块对任何加了 include 目录的人都是可达的，而"不可达"正是这个模块要提供的性质。

##### 搬运中发现的一处反直觉顺序

`HashDefinition` 把**类型混在名字之后**，而不是之前——`HashText` 明明已经在最前面拼了域标签，读代码的人会猜
类型也在前面。**原样保留**：这不是可以顺手"理顺"的风格问题，它决定了每一个已经写进存档的 Definition id。
注释在代码里点明了这件事，免得下一个人真的去理顺它。

`AppendUnsigned` 作为**就地适配器**保留在 kernel 本地。五个复合身份读起来是一串顺序 append，改写成嵌套调用会
把它们唯一要紧的东西——**顺序**——藏起来。

##### 门禁：证明转调是真的

黄金表**逐位不变**：core 24 个、standalone 34 个，两种配置都绿。但"值没变"也可能是因为 kernel 其实还在用自己
那份旧实现。所以注入改在**新的共享原语**上：

1. 把 `hash_primitive.hpp` 里的 FNV 质数改一位 → 黄金表 **22 条红**，并打出 `breaks every existing save`。
   红了才说明 kernel 真的走了新路径，而不是留着一份没人调用的副本；
2. 让 `hash_primitive.hpp` include `mechanism_ids.hpp`（最底层反向够上去）→ 守卫红：
   `hash_primitive.hpp:6 reaches module 'kernel', which is not an allowed dependency of 'hash_register'`。

#### 4.10.2 驻留表：编译后引擎终于说得出名字（已完成，2026-09-21）

##### 调查中最要紧的一个发现

`FrozenRuntimeCatalog` **根本不存 canonical name**。`CompiledMechanismLayout` 只有类型 id，编译出的 Definition
只有一串 id。这对热路径是对的——编译的意义就是此后没有任何东西按字符串查找——但它的代价是：

> **一个世界一旦编译完成，引擎就说不出任何东西的名字。** 运行期 fault、存档校验失败、联机 desync 报告，
> 三者都只能打印 64 位数字。

这正好是驻留表要填的洞，而且它同时解决第二个问题：碰撞检测目前是**复制了 12 遍的线性扫描，每一份只看自己那个
注册表**；在调用点铸造、从不经过任何注册表的 id（parser 里 174 处、`map_mode` 从内容文本 hash 出的关系类型）
被任何东西检查过。

##### 一张表回答两个问题

`SymbolRegistry` 以**铸出的 id 为键**。于是"同一个 id 下出现了第二个不同的符号"就是碰撞，**跨所有域一次性拒绝**，
包括那些别处没人登记的 id。`Intern` 返回 `Added` / `Existing` / `Collision` / `Frozen`——同名同域再来一次是
`Existing`，不是错误（一个 Package 可以在两处命名同一件事）；**不同文本或不同域则拒绝而不是覆盖**，因为哪一个
赢会决定世界里实际拿到的是哪个 Definition，而静默挑一个正是其中之一消失的方式。

##### 冻结，而不是全局

Unreal 的 `FName` 是一张进程级可变表加一把锁。**那个形状在这里是错的**：memo §3.9 把确定性做成构造性质而非调度
性质，一张任何线程都能在 tick 中增长的表会把锁、分配和顺序一起塞进模拟。这张表在编译期建好，随 catalog 一起
冻结，此后只读——和这个引擎里每一张注册表一样。

`RuntimeCompiler::Compile` 在编译任何东西之前只遍历 `RuntimeCompileSelection` 选中的依赖闭包，把实际会被冻结的名字登记进去；未选择包不能通过符号表影响当前 Ruleset。碰撞则以新增的
`RuntimeCompileIssueCode::SymbolCollision` **让编译失败**。

##### 一个我自己制造又自己付账的性能回归

实现上连错两次，值得完整记下来：

1. 第一版给 id 另建 `map<id, index>`，每次插入都要把插入点之后的每个索引 +1——O(n) 每符号，且离"指向错误的
   名字"只差一个 off-by-one；
2. 于是改成 `entries_` 按 id 有序 + 二分查找，把那张索引表删掉。**但 `vector::insert` 插在中间仍然是 O(n) 次
   元素搬移**——复杂度没变，只是从"修索引"挪成了"搬数组"。

> **"避免那个 bug"不等于"解决那个问题"。要问的是复杂度，不是"这样写还会不会 off-by-one"。**

代价是实打实的：1936 世界有一万四千多个 entity definition，`world_map_durability_probe` 从 186 秒变成
**跑了 20 分钟、1116 秒 CPU 仍在涨**，只能中断整轮门禁。

正确形状：**到达顺序 append（O(1) 摊还），`Freeze()` 时排一次序并重建索引**。`Entries()` 承诺的"按 id 升序"
本来就只在冻结后被读，所以契约没有损失——头文件里那句承诺同时改成了 "ONCE FROZEN"，因为原来的措辞是错的。
`byName_` 不再把 `(domain, text)` 拼成单串；它使用两层透明有序表保留字段边界，避免 `(a, bc)` 与 `(ab, c)` 别名，也让 `Find(domain, text) noexcept` 不发生临时字符串分配。`Intern` 同时拒绝“同域同名却给出另一个 ID”，不能把它误报成 `Existing`。

两条教训：

- **这个回归只有全尺寸真实世界能抓到。** 六个符号的单元探针全绿，而且会一直全绿；
- **这次修复的门禁是耗时本身**（195s vs 186s 基线），不是"我改好了"。

探针也顺带变强：现在**故意乱序 intern**（9 在 10、11 之后到），冻结后断言升序，并断言 id 索引在排序后仍指向
正确的符号。旧写法里最小的 id 恰好最后插入，append 顺序碰巧等于升序，**根本测不出排序这件事**。

##### 门禁：机制与接线分开验

**机制**直接验：`Existing` / `Collision`（文本不同、域不同各一次）/ 冻结后拒绝 / 反向查找 / 未知 id 回退十六进制。
直接验是因为**哈希碰撞没法在 fixture 里按需造出来**——造不出来正是哈希的意义。

**接线**靠真实编译验：编译一个小 Ruleset，把六个声明的名字逐个问回来，**并且单独断言数量**。后者不可省：
一个只登记了前三项就停下的编译器，前三个问题答得完美无缺。

另外断言了 `Describe(definitionId) == "mechanism_definition:dillen.test.symbol_controller.main"`，以及**派生 id
必须回退到十六进制**——实例 id 由序号派生、背后没有符号，它会和这条消息一样出现在 fault 里。

两次故障注入：

1. 编译器漏掉 spawn 那一轮登记 → **2 条红**：`cannot name ... initial` 与 `interned 5 symbols, declares 6`；
2. `Intern` 把碰撞当成 `Existing` → **2 条红**，文本不同与域不同各一条。

#### 4.10.3 收编另外两个闭包：域标签才是隔离，混合器从来不是（已完成，2026-09-21）

presentation 的 2 个与 hoi3 的 9 个身份哈希全部归位到 `hash_register`，各带自己的域标签。

##### 注释说对了意图，实现没有兑现

`presentation_schema.cpp` 的旧注释写着这个哈希 "local to presentation, **not** the one the simulation's Stable
Identity layer uses"，理由也成立——两个闭包确实分离，Presentation Package 不进 Package Lock、不参与 Ruleset
Fingerprint。但那份实现**是 kernel 的哈希删掉域前缀**，于是：

- 它和**模拟**的 id 分离是**碰巧**的（因为 kernel 的都带前缀）；
- 它和 presentation **自己另一个域**根本不分离——`StablePresentationViewId("x") == StableControlKindId("x")`，
  只有强类型在编译期挡着。

> **域标签才是把闭包分开的东西，混合器从来不是。**

hoi3 那 9 个更杂：6 个裸 FNV 无任何分离，bookmark / scenario 用 `'BOOK'` / `'SCEN'` 作种子，unit_model 是
结构化拼接。而且种子那两个的基数是 `1469598103934665603`——**FNV 偏移量少了一位数字**（20 位写成 19 位）。
没有任何东西依赖那个具体基数，所以从来没人发现。

另外 9 个全都**没有零保护**（kernel 与 presentation 都有 `value == 0 ? 1 : value`）。一个哈希到 0 的名字会铸出
`operator bool` 判为"未设置"的 id：一个存在却读作缺失的定义。现在统一由 `Finish()` 兜住。

##### 一处对方案的更正

方案里我说这一刀"会动 presentation 指纹"。**核实后是错的**：`ComputePresentationFingerprint` 哈希的是
`canonicalName` 字符串，**从不哈希 view id**。所以指纹一位没动，缓存也不需要重建。

`CountryTag::StableId` 同样一位没动——它不是哈希，`0x474552` 就是 `"GER"` 的三字节打包，哈希寄存器原样放过。

##### 黄金表里那两条断言按设计被翻转

§4.10.0 把"今天确实如此但不该如此"的两件事写成了断言：presentation 两域相等、hoi3 的 Region 与 Technology 相等。
这一刀**要改的就是这两条**——于是"改变"是一次有记录的决定，而不是某天悄悄发生的事。同时补上一条新断言：
7 个 hoi3 身份都不得铸出空 id。

11 个值按预期移动并重新记录；**22 个 kernel 值一位未变**——它们在存档里。

##### 架构守卫

`hoi3_source_ir` 此前是**空边集**（导入侧 IR 不依赖任何东西），现在**恰好加宽一条** `hash_register`。
presentation 同理。守卫覆盖 370 sources / 192 headers。

#### 4.10.4 指纹取帧归位：被复制的不是混合器，是取帧（已完成，2026-09-21）

##### 又一句说错的注释

`presentation_asset.cpp` 里写着它的 `FingerprintWriter` 是 "the same FNV-derived mixer the Ruleset
Fingerprint uses, kept local rather than shared"。**不是同一个混合器。** 两者共享种子、取帧、第一条通道和零
保护，而在**第二条通道的逐字节运算**上完全不同：

```text
Ruleset:       second ^= byte + 0x9D;  second *= 14029467366897019727
Presentation:  second += byte;         second *= 0x9E3779B97F4A7C15
```

所以**被复制的其实是取帧**——而取帧才是 bug 真正会藏身的地方。`Text` 在字节前写长度；没有它，一个名为 `"ab"`、
kind 为 `"c"` 的资产和一个名为 `"a"`、kind 为 `"bc"` 的资产喂给混合器的是**同一串字节**，指纹相同——两个不同的
skin 共用一个身份。两份拷贝里任何一份丢掉长度前缀，产出的东西**看起来仍然像个指纹**。

于是 `hash_register::FingerprintMixer<SecondLane>` 只拿取帧、第一通道和零保护；第二通道、版本标签、覆盖范围
全部留在各自的文件里。`presentation_asset.cpp` 那条"必须能各自发散"的理由**成立且被保留**——发散的位置就是
第二通道。

##### 第二张黄金表：整性，与身份分开

`content_digest_golden_probe` 是 §4.10.0 的同伴，**刻意是独立探针而不是多加几行**。身份说"这是什么"、活在
世界状态里；摘要说"这两个是否相同"、活在 Package Lock、存档头和将来的 desync 报告里。钉在一张表里会诱导
共享实现，而那正是这件事要避免的。

**三条 SHA-256 不是自捕获的**：对照 `""`、`"abc"` 与一条跨 55 字节填充边界的消息的**公开摘要**。自捕获只能证明
实现没变；这三条证明它**当初就是对的**——如果实现从第一次提交起就有细微错误，任何自捕获都永远不会说。

另外钉住三条性质：Package 摘要必须让**虚拟路径**参与（同样内容不同文件名是不同 Package）、必须让**切分**参与
（一个 `"alphabeta"` 不等于 `"alpha"` + `"beta"`）、两个指纹对同名输入必须不同。

##### 探针自己又踩了一次同样的坑

第一版用默认构造的 `PackageLock` / `SourceLock` 算 Ruleset 指纹，而 `ComputeRulesetFingerprint` 对**未解析的
lock 返回空**。于是它会把 `0, 0` 记成黄金值，**对任何实现都是绿的**。改用真正解析出来的 lock，并顺手把
"未解析必须返回空"也钉成断言。

> 这和 §4.10.0 立黄金表的动机是同一件事，而我在同一轮里又犯了一次：**自捕获的黄金值只在"被捕获的那一刻是对的"
> 时候才有意义**。

##### A/B：不是"跑绿了"，是"前后逐位一致"

这 6 个值是**重构之后**捕获的，所以"探针绿"什么也不证明。把两处 `FingerprintWriter` 临时回退成原实现、
重新构建、再跑同一张黄金表——**全绿**，即重构前后逐位一致。

故障注入（从共享取帧里删掉长度前缀）→ **3 条红**：两个指纹都移动，且
`does not length-frame its text, so two different skins share an identity`。
#### 4.10.5 兑现：失败说得出它在说什么（已完成，2026-09-21）

前四刀都是管道：哈希并进一个模块、名字在编译期被记下、catalog 学会持有它们。**在诊断真的用上之前，这些一分钱
不值。**

`FrozenRuntimeCatalog::Describe(id)` 接受任意 `StrongId`，返回符号名或其十六进制形式。接受 StrongId 而不是
`std::uint64_t` 是有意的——调用方写 `catalog.Describe(record.type)` 而不是穿过 `Symbols()` 再记得加 `.value`，
而**诊断手里的 id 恰恰就是那些 `.value` 对读者毫无意义的**。

落到四处真实失败：

| 位置 | 此前 | 现在 |
|---|---|---|
| Query 主体不匹配 | "has the wrong Definition" | `expects <A> and was handed <B>` |
| Static Definition 主体 | "has the wrong identity" | 同上，两侧都点名 |
| 缺少编译产物（两处） | "program is missing" | `... is missing for <definition>` |
| 存档校验（四处） | "incompatible with the Runtime Catalog" | 追加失败的那个 Definition / Component 类型 |

##### 十六进制回退才是常见情形

诊断手里**大多数 id 根本没有符号**——实例 id 和实体 id 由序号派生，不是从名字驻留来的。一个对这些返回空串的
命名层，会把每条消息变成 `expects  and was handed `。回退到十六进制是让无名 id 仍然可读的东西，**它被断言而
不是被假定**。

##### 门禁

`diagnostic_naming_probe` 建两个同类型 Definition，把针对第一个编译的 Query 递给第二个的实例，断言错误信息
**同时**点出两个名字，且分得清哪个是哪个（`expects` / `handed` 两个词都要在）。只点名"期望的那个"会让读者知道
本该是什么、却不知道实际是什么。

两次故障注入，第一次的输出正好就是改造前的世界：

1. 编译器停止驻留 → **3 条红**，消息变成
   `Mechanism Query expects 0x6d960821b8b7f4d0 and was handed 0xba25fae95c3f458e`；
2. `Describe` 去掉十六进制回退 → **1 条红**，无名 id 渲染成 `''`。

##### 一处没有做、也说清楚为什么

方案里写的是"存档校验失败**与 desync 报告**"。**联机 desync 报告现在并不存在**——`StableRuntimeChecksum` 产出
一个数，没有逐实体比对，没有"哪里不一样"这个概念。凭空造一个报告去"兑现"它，就是为尚未存在的功能提前扩大
API，正是 §5 禁止的事。

这一刀兑现的是**已经存在的失败面**：Query fault、缺少编译产物、存档校验。等 desync 报告真的要写的时候，
命名这一层已经在那里了。

### 4.11 架构复核后的收口修正（已完成，2026-09-22）

本轮不是继续扩功能，而是复核 Source Map、Symbol Registry 与 Query / Presentation Binding 是否真的兑现了各自声明的
契约。结论是存在四组实现漏洞，现已更正。

#### 4.11.1 Source Map 不再是只供诊断查看的旁路数据

- `ParseWorkspace` 持有唯一 Source Map；物理作者文件、External、Normalized 与 Generated 文档都登记在同一张图中。
- Generated Source 桥从 `authoring` 移到独立 `import_pipeline`。它原子合并来源图；稳定身份相同则复用，临时
  `SourceId` 冲突则重分配并重写全部 Span，不再把进程内编号误当持久身份。
- Generated 文档必须被映射完整覆盖，且每条链必须经 Normalized 最终到达 External / Authored 根；未映射字节不再被
  误当成新的来源根。
- Frozen Runtime Catalog 保存合并后的 Source Map，运行时 Fault 与作者诊断使用同一来源事实。
- 进入模拟身份的不是 Workspace 全图，而是所有权威 Source Artifact 的**反向来源闭包**；Presentation Package 文档仍可被解析和诊断，但不会借 Source Map 摘要重新混入 Ruleset Fingerprint。

此前单独生成 Projection Lock 文本，但它没有进入真正启动门禁。现在 Source Map 先按**稳定文档身份**规范序列化，再以
SHA-256 得到摘要；摘要覆盖文档、Span、来源角色和版本化 Transform 身份，但刻意不覆盖临时 `SourceId`。该摘要进入
`SourceLock`、Ruleset Fingerprint v5 与 Save v7 Identity。因此同样的生成文本若由不同 Importer / Mapping Profile 得到，
不再被误判为同一运行时；存档重载也不会丢掉这层身份。
Runtime Compiler 还会重新计算传入 Source Map 的摘要并与 Source Lock 比较；二者不一致或“锁里有摘要却没传图”都会拒绝，
避免调用方把两套来源事实拼成一个 Catalog。

门禁：`source_provenance_probe` 同时证明 ID 重编号不改变摘要、Transform 变化必然改变摘要；
`content_digest_golden_probe` 证明 Source Map 变化会移动 Ruleset Fingerprint；存档黄金值随 v7 有记录地迁移。

#### 4.11.2 Symbol Registry 保留域边界与强类型边界

旧实现把 `domain + text` 直接拼接，`(a, bc)` 与 `(ab, c)` 会成为同一键；同域同名若传入不同 ID 还会被当成
`Existing`。现改为两层透明查找表，`Find noexcept` 不分配；名称重复但 ID 不同与 ID 重用但名称不同都会硬拒绝。

`FrozenRuntimeCatalog::Describe(StrongId)` 现在按强类型选择符号域。派生的 Entity / Instance / Relation ID 即使数值碰巧
等于某个有名 Definition，也只能回退十六进制，不能借用错误名字。编译器只驻留当前 Selection 实际冻结的闭包，未选择
Registry 内容不再改变符号表、碰撞结果或诊断输出。

Mechanism Spawn 的 `canonicalName` 是 Definition 内的局部名，而其 Stable ID 也把 Definition ID 纳入哈希；符号表因此以
`<definition>/<spawn>` 作为完整名字。两个 Definition 都叫 `spawn.initial` 是合法的，不会再被“同名不同 ID”门禁误拒绝。

#### 4.11.3 Query 的主体、Scope 与终端已真正分离

- `scopes` 是词法链：后一层可从 `current` 或前层命名上下文继续遍历；每个父结果分别执行子 Scope，最后稳定排序去重。
- `world` 是无伪造主体 ID 的全局根；Entity / Mechanism / Static Definition 仍保留强类型主体。
- 输入主体只决定入口，`terminal` 独立决定最终读 Entity、Mechanism 或 Static Definition 字段；Scope 终点类型与终端布局在
  编译期核对，Relation / Value 终点因尚无合法字段终端而拒绝。
- `missing = skip|empty|fault` 在 Scope 与无 Scope 两条路径统一生效；`exactly_one` / `zero_or_one` / `many` 都在运行期
  执行基数契约，而不是只保存在结构体中。
- Read Path 将“零结果”与“多于一个结果”拆为 `Empty` 和 `NotExactlyOne`：前者进入 Empty 语义，后者是基数 Fault，
  不再由同一个状态依靠调用方猜测。

当前明确边界不变：普通值控件只消费单值，因此 `many` 绑定在 Presentation 编译期拒绝；集合没有被截成第一项。
真正支持它需要独立 List / Repeater 控件。Relation 主体则要先补 Relation Endpoint Scope Step，不能先加一个无运行语义的
枚举值。

#### 4.11.4 本轮冻结迁移

- Ruleset Fingerprint 格式从 v4 升为 v5，新增 Source Map 摘要输入；
- Runtime Save 从 v6 升为 v7，在 Identity 尾部追加 `sourceMapDigest`；v6 可读，但进入 v7 Catalog 需要显式迁移；
- 黄金值已同步到 `FROZEN_CONTRACTS.md`，不是无版本号重捕获。
---

## 5. 当前阶段明确禁止的工作

- 继续堆叠 HOI3 Country、War、Diplomacy、Technology 等专用 Runtime State；
- 继续扩展 HOI3 Importer 语义切片；
- 在 Kernel 中增加 HOI3 专用 Query、Command、Capability 或 Setter；
- 让 Mapping Profile 解析 HOI3 原始文件；
- 让 Importer 引用 Dillen Gameplay Contract；
- 用 Oracle 逐 Tick 轨迹定义 Dillen Runtime；
- 在 Algorithm 内 Scope / Trigger / Effect 与静态 Definition 语义尚未冻结时直接移植 HOI3 Event、Decision 或 Gameplay 行为；
- 把科研、生产、外交、政治、情报或战区参考机制的字段、动词、状态机或 Query 写进 Kernel C++；
- 为赶进度在 Parser 中直接创建权威实例，或让运行时解释可编辑 Scope / Trigger / Effect 字符串；
- 用新的产品 Demo 编号替代 §4.1 的能力门禁；
- 为未来可能使用的功能提前扩大 Kernel 公共 API。

当前统一 Source Map、嵌套 Query / Scope、完整来源身份门禁和统一符号驻留已经闭合。§4.12 已继续完成 Relation Endpoint / Relation 主体与承载 `many` Query 的 List Presentation 闭环。四领域后续仍必须通过模板、Static Definition、Semantic Program、Capability 与共享 Query 表达，不能回到 HOI3 专用 Kernel 业务。地图纵向切片继续只作为非阻塞维护与回归样本。

### 4.12 Relation Query 与集合 Presentation 闭环（已完成，2026-09-22）

本轮补齐了 §4.9.6、§4.9.8 与 §4.11.3 留下的两个明确缺口，没有引入领域业务概念：

1. Semantic Scope 增加 `RelationEndpoint` Step，作者语法为 `endpoint = source | target`。Resolver 从已知 Relation Type 静态推导对应 Entity Type，运行期从同一 `RelationRecord` 投影端点，因此 Relation、端点 Entity 与后续多跳遍历不产生第二套几何式/字符串式事实源。
2. Query Binding 增加 Relation 主体和 `scope_value` 终端。Relation 主体必须声明 `relation_type`；直接返回 Relation 身份或投影后的 Entity 身份时均保留强类型 Reference。World、Entity、Mechanism Instance、Static Definition 与 Relation 继续走同一编译器、Scope Evaluator、缺失策略和基数契约。
3. `QueryEvaluationResult` 从裸值数组升级为 `QueryEvaluationItem { subject, value }`。`subject` 是终端读取前由 Scope 选中的主体，是 Presentation 集合项的稳定身份；两个不同主体即使显示相同值也不会被错误合并，插入较早项也不会改写后续项的 key。
4. Presentation 增加 `query_list`。编译器强制它只能绑定 `many`，同时继续拒绝普通 `query_value <- many`；运行期按 Query 的稳定顺序生成行，以 Scope Subject 为行 key，并区分 Ok、Empty/Missing 与 Fault/BudgetExceeded。列表没有复制 Scope、Filter、排序或缺失语义。
5. `MechanismPanelReadout` 保留完整 `MechanismValue`、Query 状态和集合项，不再把 String、Reference、List、Object 或多值结果误判为无效面板；旧数值镜像仍保留给既有单值消费者。

门禁：Relation 主体的直接身份与端点投影、作者文本解析、诊断代码、单值拒绝 `many`、列表接收 `many`、稳定行 key、empty/fault 呈现均有探针覆盖；完整 Debug 构建通过，排除独立超长且本轮未触及的 `world_map_durability_probe` 后广泛回归 **80/80 全绿**。模板化子树 Repeater、滚动和虚拟化属于后续纯 Presentation 扩展，不再是 Query 通用语义缺口。

### 4.13 原生历史结构化初始化与 Trigger 查询（2026-09-28）

本轮按照用户确认的 Dillen 自有规则推进，不以原引擎行为作为语义裁决：

- 历史身份支持显式根字段或声明的文件名前缀；年月日按正整数三元组排序，不附加日历规则。
- 历史 Object 递归合并、List 按源序追加、嵌套异型覆盖，从编译后的 Entity 初值开始累积；根块按字段 Schema，嵌套用显式 object/list。合并后的完整值必须满足 Schema，重复对象成员、非法结构与超限值带源位置报错。
- 多文件写同一主体/Component/字段严格报冲突，并给出两处来源；绑定失败不返回部分命令，会话仅在全部文件绑定通过后提交一笔事务。
- 原生 Trigger 经声明绑定到 Semantic IR 后，复用现有 Resolver 与 Evaluator 完成类型解析和只读求值，不创建虚假 Mechanism。严格会话加载接入字段解析；未知字段、主体错误、预算耗尽与普通不匹配分开，失败重绑清除旧的可执行 Query。
- 原生 Effect Controller、FROM 角色、显式选择、调度、交互内容锁与 Save/Replay 尚未贯通。实际游戏历史布局尚无字段映射，Event/Decision 布局尚缺操作符声明，不把通用夹具通过写成完整游戏语义已实现。

验证：完整 `build-dillen-standalone` Debug 构建通过；最终补充带正负号数值与带引号字段名后，历史绑定、会话、原生语义绑定、共享 Query 四项回归 **4/4 通过**。全量 CTest 共 83 项，**82 项通过，`world_map_durability_probe` 在本轮设置的 180 秒限制下超时**，总耗时约 542 秒。该项未取得正确性结论，不能写成 83/83 全绿；本轮没有修改地图渲染或耐久探针代码。`git diff --check` 通过。

本轮测试夹具曾在预期启动失败后调用 `World()`，触发该接口正确的未就绪异常。已改为验证未就绪状态及失败后重新启动，不放宽宿主访问约束。夹具内容变更导致的 Package 摘要差异已同步更新；没有通过修改冻结身份黄金值绕过检查。

### 4.14 显式上下文角色与字段 Effect 暂存事务（2026-09-29）

用户确认：同一次交互中，主体 Effect、所选选项、后续表达式及嵌套条件读取本次事务已经写入的新值，不固定读取交互开始快照。本节推进 §4.13 的角色与 Effect 缺口，不改变迁入文本作为 Dillen 原生内容的权威设计。

- `.dsource` 的 `context_role` 必须声明名称、Entity 类型、基数及 missing 策略；角色解析到 Slot，调用方显式提供类型化引用。FROM 由内容操作符绑定，不作为 Kernel 特殊词，也不从当前玩家或文件名补上下文。原生布局先支持 Entity 角色，通用 IR 可承载 Relation、Mechanism Instance、Static Definition 角色。
- 缺失或悬空角色遵循 missing/empty/fault；显式空集合与未提供角色不同，错误类型/基数直接 Fault。集合复用稳定排序去重。声明位置在严格会话加载时接入统一 Source Map。
- 严格加载同时解析 Trigger 与主体/选项 Effect 字段，未知字段、错误类型及暂不支持的操作阻止启动；重绑失败清除旧可执行结果，不留下部分 Effect。会话夹具已覆盖角色和两类 Effect 的加载。
- `ResolveNativeInteractionEffectSequence` 按“全部主体字段 → 显式选项”组装一条序列；选项索引仅引用当前已加载字段，不是持久化身份。有选项但未选择、越界或选中了非选项字段均拒绝，不自动选择首项。
- `LowerSemanticContextEffects` 复用同一 Semantic Executor，持有本次调用独有的字段暂存视图。Component Set 与 Mechanism Set/Add 对后续字段读取、嵌套条件和 Scope 过滤可见；下降生成的命令只在整段成功后返回，失败、缺失目标、溢出或预算耗尽不返回先前命令。显式 Empty Scope 与 NoMatch 跳过，原权威快照不因下降而改变。
- 暂存视图不跨调用复用；主体与选项必须组装后一次下降。返回命令再作为一笔 World Transaction 提交，既有事务执行器保证提交拒绝时不发布部分变更。测试包含后置非法命令导致整笔回滚及成功后的值一致性。
- 上下文入口目前严格限制为上述三种字段操作；创建、销毁、关系变更、调度、RNG 仍待暂存世界语义，不冒充已支持。原 Algorithm invocation 行为未被本轮改写；完整交互登记、稳定选项身份、提交前资格重验、调度及交互 Save/Replay 仍未完成。未追加国家、战争等领域 opcode，也未改动地图业务。

验证：完整 Debug 构建通过；共享 Query/上下文 Effect、原生布局和严格会话定向探针通过。排除上一轮超时且本轮未触及的 `world_map_durability_probe` 后，CTest **82/82 通过**，并行度 4，耗时约 186 秒；该耐久项本轮未重跑，不能据此声明全量 83 项通过。`git diff --check` 通过。严格会话夹具新增原生互动文件后同步了对应 Package 摘要，没有修改全局冻结黄金值。

### 4.15 显式提交条件、选项身份与完整世界暂存（2026-10-08）

本节推进 §4.14 的字段暂存限制。用户已确认两条新增契约：选项身份由布局显式指定，缺失或重复拒绝；提交资格由布局显式选定条件字段，其余条件仅提供独立查询。不按旧名称推导业务，不恢复兼容或语义映射层。

- `.dsource` 新增 `choice_identity = field:<name>`。身份必须为非空标量，同一交互内唯一；没有默认显示键或位置兜底。主体 Effect 仍先于显式选定的选项；换序不改变选项身份。当前是作者期身份，不是已冻结、可持久化的 Catalog ID。
- `commit_predicate = <field>` 必须指向恰好一个声明为 Predicate 的字段；未声明的来源仍可索引或查询，但不能组装可提交事务。多个业务条件由该字段内显式逻辑树组合，不把全部 Predicate 隐式 AND。绑定只保留字段引用，不复制另一份条件树；无效引用或重绑失败清除可执行结果。
- `ResolveNativeInteractionTransaction` 将显式条件及主体/选项序列解析为通用 `AlgorithmSemanticContextTransaction`。`KernelRuntime::ApplySemanticTransaction` 校验 Catalog 指纹和 tick，再从当前权威世界重验资格、暂存 Effect、一次原子提交；重验与 Effect 共享预算，Missing、Empty、Fault、NoMatch 和预算耗尽都不能授权写入。调用者先前缓存的资格不是授权凭据。
- `LowerSemanticContextEffects` 从字段缓存改为本次调用独有的 COW 暂存世界，复用既有 `WorldTransactionExecutor` 校验并应用每个 Effect，再刷新同一查询视图。字段、实体/关系拓扑、Mechanism、收件箱和 RNG 变化可被后续读取观察；已销毁的主体不再由过期 Scope Frame 继续提供身份。一次迭代的候选集在入口固定，后续/嵌套 Scope 读取更新后的暂存状态。
- 通用 Semantic IR 上下文执行已支持既有 Entity 创建/销毁、Relation 增删、Mechanism Spawn/生命周期/销毁、事件调度/取消、RNG 变更与 Capability 投递；依赖真实 Algorithm invocation 的旧指令仍拒绝。每次失败都丢弃暂存变更并返回空命令序列；源世界不因下降而改变，既有 Algorithm invocation 契约不变。
- 这不等于原生文本声明已支持上述全部操作：当前原生标量操作符仍以字段 Set/Add 为界，非字段绑定、结构化参数及实际机制 Schema 仍待补齐。交互/选项定义尚未进入 Catalog 选择与冻结身份闭包；指纹一致不能冒充交互已登记。确定性延迟交互调用、选择/上下文的语义级 Save/Replay、AI Policy 仍未完成；已有 WorldCommand 持久化不会自动记录产生它的选项。

回归覆盖：身份缺失/重复/重排/未知选择；提交条件缺失、错误角色、失效引用与失败输出清理；独立查询失败不参与提交；查询后状态变化导致重验拒绝；角色缺失、共享预算耗尽、异 Catalog 拒绝；主体和选项成功提交。暂存世界探针覆盖删除后重建、创建后读取、关系增删后的 Scope 遍历、Mechanism 生命周期与 Spawn、刚调度事件的取消、RNG 连续推进、后置失败整笔回滚和预算中断无部分命令。

验证：完整 Debug 构建通过；排除既有超时的 `world_map_durability_probe` 后广泛 CTest **82/82 通过**，并行度 4，耗时约 154 秒。收尾将提交条件副本改为字段引用后，再次完整构建通过，并重跑原生布局、语义绑定、严格会话和共享 Query 四项定向探针，**4/4 通过**。地图耐久项未重跑，不能声明全量 83 项通过。`git diff --check` 通过。严格会话夹具增加身份/条件声明后同步了自身 Package 摘要，未改全局冻结黄金值或存档格式；未修改实际游戏内容、地图渲染，也未提交当前工作树。

### 4.16 命名空间登记、Catalog 冻结与 ID 调用（2026-10-08）

用户确认：显式命名空间＋交互身份组成稳定身份，选项身份隶属交互；文件路径仅作来源，同命名空间重名严格报错，不按扫描顺序覆盖。本轮据此推进 §4.15 留下的登记门禁，未引入 Event/Decision 专用 Kernel 类型。

- `.dsource` 的 `namespace` 开启可执行登记。通用 `ContextProgramDefinition` 保存主体契约、显式提交条件与入口 Effect；无选项定义为单个无名入口，有名入口即使只有一个也必须显式选择。身份值保持大小写，`::` 为限定名分隔符，不允许出现在局部身份中。互动身份重复赋值、空身份、跨文档重名、重复选项及缺失提交条件均拒绝。
- Ruleset 新增 `required_context_programs`，Root/Extension 的组合、禁止新增与冲突规则沿用原有流程；扩展权限名为 `context_program`。选中定义复用既有 Semantic 依赖闭包，随后解析字段、Scope、角色及整条事务；未选定义不进入 Catalog 调用表或符号表。注册表不是会话后置旁路；正常 Authoring 编译即处理显式登记，关闭可选的全量原生语义审计也不能跳过它。
- `ContextProgramId` 与隶属其下的 `ContextEntryId` 通过统一 hash register 派生，使用独立 v1 域；仅新增两项身份黄金记录，旧记录不变。选择集合加入带版本标签的指纹扩展；无选择时保持既有指纹字节。程序正文和布局继续受 Package/Source Lock 约束。路径变化不改变程序 ID，但仍会改变原有 Source Lock，因此不能宣称移动文件后无需迁移即可继续使用旧存档。
- `ApplyContextProgram` 仅按类型化 ID 查找冻结定义和入口，然后复用当前权威资格重验、完整暂存世界与原子提交；未知程序、缺失选择、外属入口 ID 及显式空 ID 均不能授权。底层 `ApplySemanticTransaction` 保留用于已编译 IR，不把它伪装为可供任意调用方绕过登记的内容入口。
- 布局操作符及角色 Span 统一取最终 Authoring Workspace 的声明；移除宿主的二次 SourceId 重映射，避免发现期 ID 被重复解释。会话探针验证冻结程序来源指向互动文本、角色来源指向 `.dsource`。原生文档/布局在显式 Package Role 下属于 Content，Presentation 不能携带它们进入权威执行。
- 新增 `context_program_probe` 覆盖编辑器对象重建和 RNG 入口，原生状态会话夹具覆盖带主体/来源的字段交互：均通过同一 Catalog/Runtime 执行。覆盖未选定义隔离、创建依赖闭包、选择重排指纹稳定、未知定义、重复选择、类型失败清理、扩展权限、显式入口、失败不改世界及注册冻结后拒绝修改。

边界：尚无延迟交互调用队列、权威选择/上下文的语义级 Save/Replay、独立 Predicate 的冻结查询身份；非字段 Effect 原生声明与结构化参数仍未补齐。实际游戏布局未自动启用登记，不猜缺失机制。复验发现前文文档所写“空 AND 可作无条件授权”不符合现有 Resolver，已更正文档而未暗改语义；通用 IR 的显式 Literal 可用，原生 literal-only 操作符声明仍是缺口。

本轮首遍广泛回归仅诊断契约探针失败：两条新语法诊断码未加入冻结清单。已以新增条目的方式登记，并增加非法列表/空名字触发测试，没有删除旧诊断码或放宽守卫。测试夹具 Package 摘要随声明变更同步；没有改变存档字节格式、实际游戏内容或地图渲染，没有提交工作树。

最终验证：完整 Debug 构建通过；九项登记/身份/架构定向测试通过，收尾四项回归再次通过。排除既有超时且未修改的 `world_map_durability_probe` 后，广泛 CTest **83/83 通过**，并行度 4，耗时约 102 秒；总测试数因新增 `context_program_probe` 为 84，不能据此声明全量 84 项通过。构建日志无编译警告/错误，`git diff --check` 通过。

### 4.17 2026-10-08：Event 优先，首个真实内容执行切片

用户调整顺序为先完成 Event，再复用通路推进其他显式内容。本轮选择原生 `PrideOfTheFleet.txt` 的 400/401，用户确认 dissent 为显式主体 Decimal 状态的增量，不隐含上下限；独立新增 `option_id`，不将显示 name 偷换成身份。用户特别说明其他 Event、Decision、on_action 或脚本调用的事件可不带 trigger，这是调用型特例。

实现与边界：
- `.dsource` 的 `unguarded_invocation_field/value` 显式声明调用型标记；只在选定条件字段缺失且标记唯一匹配时构造 Literal true。已有条件不会被覆盖，空条件、未知操作符、重复/结构化标记均拒绝，Source Map 指向实际标记。没有实现扫描器或跨机制自动派发。
- 原生 `add_component_field` 下降为同一目标上的 Field Read + Binary Add + SetComponentField，复用现有 Semantic IR、定点算术与暂存世界；Kernel/World/Runtime 没有新增游戏业务分支或 opcode。整数和 Decimal 参数、读取新值、类型拒绝及溢出回滚已有测试。
- 新增国家 sentiment Schema，dissent required 且没有 default；没有给真实国家补零。验收主体显式初值 10.0，仅为夹具数据。国家契约 Package 摘要随 Schema 新增同步。
- `dillen.events.fleet` 为显式文件选择的切片 Package，不代表整个 events 目录。实际两条事件直接经过严格 Authoring、Ruleset 选择、冻结 ID 调用与提交；覆盖漏选/跨事件选项、缺失主体、状态增减、负值不截断、已有 trigger 重验及世界 Save/Load 后继续调用。
- `native_corpus_inventory --binding-prefix game.events` 只报告 Event 及其子绑定：106 份、1257 条可索引互动、5 份结构损坏；其中舰队绑定 1 份/2 条，其余 105 份/1255 条。选项身份字段按显式声明计作数据，不当 Effect；无匹配前缀返回失败。

调试过程中发现首个溢出夹具用了 int64 最大值，已超出既有定点比较范围，因而在资格检查阶段失败而未到达 Effect。已将输入改为合法定点范围内、第一步可成功而第二步溢出的边界，验证整笔事务回滚，没有修改引擎数值规则。Source Layer 的包清单与路径均按正常 Authoring 契约接入，切片文件筛选在探针中显式列出，未放宽摘要或全局严格绑定规则。

验证：完整 Debug 构建通过；排除既有超时的 `world_map_durability_probe` 后广泛 CTest **84/84 通过**，约 95 秒。收尾补充主体缺失用例后重新构建并复跑四项定向测试，**4/4 通过**。总测试数为 85，地图耐久项本轮未重跑。世界结果的存档恢复不等于语义级选项/调用上下文重放；仍有 1255 条已索引 Event 未纳入这个执行验收切片，五份损坏文档未猜测修复。未推进 Decision，未改地图渲染，未提交工作树。

### 4.18 2026-10-09：显式 world 角色、通用 Object 操作与第三条真实 Event

用户确认全局旗标为共享世界状态主体上的区分大小写字符串集合：设置/清除幂等，查询检测成员存在。world 由调用方显式提供，恰一且类型明确，缺失 Fault；不使用内置单例 ID，不从国家推断。按此规则接通真实 `events/NewCoreNativeEffectProbe.txt` 的 20990001，新增独立 option_id，继续沿用明确声明的调用型无 trigger 例外。

实现：
- Semantic IR 增加通用 `ObjectContains`、`ObjectSet`、`ObjectErase` 表达式，Authoring 可编写，Resolver 要求单值 Object 与非空 String 键。set/erase 返回新值，保留无关成员；动态键、嵌套值、类型拒绝、工作预算和失败传播走同一求值器。没有新增旗标专用 Effect opcode。
- 原生声明的 `object_contains`、`set_component_object_member`、`erase_component_object_member` 下降到上述表达式和既有 Component 字段事务；设置值由 member_type/member_value 明示。`scope_role` 复用 Role Scope，不能与命名 target 混用；显式空角色声明拒绝，不能悄悄退回当前主体。
- 新增 `dillen.script.flags` Object Schema 和契约 Package，没有通用默认状态；仅夹具提供世界主体与初值。严格会话共冻结并调用 400/401/20990001 三条真实事件。覆盖幂等、大小写、无关键保留、角色缺失/类型错误、查询与清除、嵌套过滤读取暂存新值、预算拒绝和世界 Save/Load。独立 Object 探针使用编辑器设置和库存容器，验证通用性及首步成功后次步失败的整笔回滚。

两项来源边界修复：
1. 宿主发现期原先无视显式 includePatterns，自动扩入同目录所有 `.dsource`，导致另一个切片的布局进入当前 Package 摘要。现在显式过滤同时约束发现期与正式解析，调用方必须主动列出所需布局；默认未过滤行为不变。§4.17 的“切片文件已显式列出”只描述配置，当时宿主仍额外加载了布局，本轮才真正闭合隔离门禁。更新的是正常计算所得切片摘要，没有放宽摘要校验。
2. Event 和 Decision 都有 `NewCoreNativeEffectProbe.txt`，宽泛 `**/文件名` 错将 Decision 按 Event 布局分类。新增通用、显式 `pattern_alias`，两个 Event 切片仅声明包根与 events/ 路径；同名 Decision 恢复原绑定及三条互动。别名共享 Parser、沿用统一 ID 注册，重复/非法路径拒绝。新增路由与布局排除负例，不推进 Decision 业务语义。

清点结果：总计 169 份、1517 条互动、9 份结构损坏；Event 为 106 份、1257 条、5 份损坏，其中舰队 1 份/2 条、全局旗标 1 份/1 条、通用 Event 104 份/1254 条。余下 1254 条已索引 Event 尚未纳入执行验收，结构损坏文本未猜测修改。世界结果 Save/Load 不等于语义级选择/上下文重放；跨事件派发、延迟调用和结构化原生参数仍待继续。

验证：完整 Debug 构建通过；排除既有超时且本轮未修改的 `world_map_durability_probe` 后广泛 CTest **85/85 通过**，约 92 秒。收尾补上空 scope_role 拒绝后，再次完整构建与九项定向回归 **9/9 通过**。新增 Object 探针后总测试数为 86，不能宣称全量 86 项通过。构建无编译警告/错误，`git diff --check` 通过。工程主线、交互契约、Source Layout、Authoring 和语料审计同步更新；调试过程仅记于本节。没有修改地图或引入旧引擎兼容层，没有提交工作树。

### 4.19 2026-10-09：独立条件冻结与按 ID 只读查询

本轮推进已确认的“提交条件显式选定、其他条件独立查询”契约，不引入新的游戏规则。先前 Context Program 只冻结提交事务，独立 Predicate 仍须从宿主保留的 BoundNativeInteraction 取 IR；现在查询与执行都能仅依赖冻结 Catalog，但两者不混为授权。

- 新增通用 `ContextPredicateId`，使用父程序 ID＋布局声明的条件字段名，经统一 hash register 的 `context_predicate.v1:` 域派生；增加一条身份黄金值，旧 ID 黄金值不变。即使源字段匹配不区分大小写，身份仍采用声明拼写；移动文本或重排字段不改 ID，改声明名会改 ID。
- 所有已出现的声明条件随选中 Context Program 登记、类型解析、符号驻留和冻结；独立条件中的 Static Definition Scope 复用现有依赖闭包。重复/非法条件身份拒绝，不按扫描顺序覆盖；未用于提交的条件也不能逃过编译期检查。无 trigger 的调用型例外只提供提交前置条件，不捏造名为 trigger 的查询。
- `CheckContextProgram` 只读检查提交条件，`QueryContextPredicate` 查询指定程序下的独立条件；未知/外属 ID Fault，不回退到首个条件。它们不选择入口、不执行或预演 Effect、不产生授权 token。实际提交仍重验当前权威状态，独立显示条件失败不隐式否决提交。
- Snapshot 调用方可经 `EvaluateContextProgramPrecondition/Predicate` 使用同一 SemanticQueryContext 和共享预算，不写第二套求值器。结果保留 Match/NoMatch/Missing/Empty/Fault、Source Span 与预算信息。KernelRuntime 包装读取其已发布快照；旧快照仍可供只读查询，但不能授权较新的世界。

证据：原生状态夹具改用冻结 gate/display_gate ID 验证相互独立、条件 Source Map、查询无写入、持有快照后的状态变化与提交重验；通用编辑器夹具覆盖独立查询才能到达的静态定义、非法独立条件阻断编译、重复/外属 ID、缺失与空角色、角色基数拒绝；原生绑定探针覆盖声明大小写、来源迁移与重复条件拒绝。真实 400/401 的查询前后完整存档字节相同，缺失 trigger 的命名查询严格拒绝。没有为增加验收数量而修改真实 Event 内容或猜测新状态。

边界：实际 Event 验收仍为 3 条，其余 1254 条已索引互动和 5 份损坏 Event 未获得语义认可。本轮没有实现 Event 界面或新的 GUI Binding 语法，没有实现延迟派发、选择/上下文的语义级 Save/Replay；这些继续按真实 Event 的需求推进。游戏文本、Package 摘要、存档格式和地图代码均未改动，工作树未提交。

验证：完整 Debug 构建通过且无编译警告/错误；五项定向测试通过，随后排除既有超时的 `world_map_durability_probe`，广泛 CTest **85/85 通过**，约 103 秒。总测试数仍为 86，地图耐久项未重跑。`git diff --check` 通过；工程主线、交互契约、Authoring、Source Layout 和语料审计已同步，不把本节调试记录混入开发顺序。

### 4.20 2026-10-09：收敛 Event 基本结构、GUI 展示与选项提交

用户指出先前工作过度扩展事件底座，实际 Event 首先是 id、Trigger、Effect、option、picture 与 text box；flag/var 是判定和表达式中的操作数。本轮停止逐样本补状态，直接连接已有 CST、GUI 解释器、冻结程序和原子事务入口。此后未经确认的 nuke/national_unity 等新机制提问不作为当前工作的前置条件。

- `NativeInteraction::choices` 从原 CST 投影有序选项，保留显式身份、所有原始字段和逐节点来源。缺失/重复/块值/非赋值身份不能借用显示 name；预览仍可保留其数据与未知 Effect。通用及两个专用 Event 布局显式分类 immediate/effect，通用布局声明独立 option_id；不增加游戏 opcode 或第二套语法解析。
- 可选 `adapter/interaction` 的 `NativeInteractionPanel` 持有共享源文档和显式主体/角色。GUI 字段、前缀、窗口、列表和动作由调用方声明；标量数据使用 `.fields` 路径，块、重复项和未知结构仍保留在原投影。注册身份、Source Map 文档身份/摘要及互动 Span 必须与显示源一致，未绑定语义只允许预览，不能重新编译 GUI 字符串绕过冻结入口。
- 独立 `Dillen-Game/presentation/events` Presentation Package 提供本地化标题/描述、动态图片和选项列表。图片资源显式引用现存纹理，初始声明仅有无图片占位、Bzura 和 fleet 图片，不宣称完整美术资源已登记；缺失图片键报告 unresolved。测试使用已有本地化回调，不新增本地化解析栈或猜测文本内容。
- 测试暴露了三个现有连接缺口：根控件 spriteSource 未进入绘制、列表文字忽略声明 dataSource、点击没有携带已经存在的 listItemId。分别让已解析的动态 sprite 进入绘制队列、按声明列表数据源读取文字、由 EventRouter 携带行身份及源列表。列表按稳定身份配对按下/释放，避免重排行偷换选择；适配器剔除未实例化模板，并保证实际行位于列表容器之上且带视口裁剪。
- 点击只调用 `ApplyContextProgram`；检查动作阶段、窗口/列表、过期行和当前资格，成功后关闭本次面板。验证真实 400/401 点击修改已声明 dissent 状态，重复/旧点击、异动作、预算失败和主体失效均不提交。已声明主体 immediate/effect 与所选 Effect 按源顺序进入同一事务；预算中断无部分写入，Trigger 变化后重验拒绝。

覆盖：整个原生 Event 语料的 **1257 条结构化互动**均可投影/预览，五份损坏 Event 继续隔离；实际可执行语义仍是此前已登记的三个 Event，不能把 GUI 展示覆盖当作未声明玩法的语义认可。选项数据、嵌套 Trigger/if/else/未知 Effect 保留原树；真实 Bzura 图片经 GUI 资源解析到现存纹理并产生绘制 quad。测试没有启动产品图形窗口，不声称做过屏幕视觉验收。跨机制派发、语义级调度/Save/Replay 及实际所需未绑定 Effect 仍待推进。

验证：完整 Debug 构建通过；排除既有超时的 `world_map_durability_probe` 后，广泛 CTest **86/86 通过**，约 145 秒，总登记数 87。收尾增加异动作与来源诊断断言、统一 GUI 局部缩进后，重新构建并运行七项定向探针，**7/7 通过**。`DILLEN_BUILD_PRESENTATION=OFF` 构建宿主/原生布局/架构探针，**3/3 通过**，确认可删除边界没有倒置。地图耐久项未重跑；未更改地图或游戏 Event 正文、未新增机制 Schema、未改变存档编码或旧稳定 ID。Event 布局变化同步两个内容 Package 摘要，独立 GUI 包声明自身摘要。工作树未提交。

### 4.21 2026-10-09：按明确边界收尾通用 Event

用户本轮明确选择 **“完成通用 Event 闭环，未定义业务严格报错”**。因此验收对象是 id、Trigger、Effect 与 option/picture/text box 的解析、执行和展示通路，不是先补齐战争/部队等领域机制，也不以空操作让所有迁入 Event 看起来能执行。工程主线、Authoring、Source Layout、交互契约与语料审计同步此边界。

- 实查发现此前生成了描述文本命令，却没有真正支持多行/折行；Event 控件也未声明字体。复用 `GuiFontSource` 和同一 glyph quad 绘制系统，补齐单词折行、长词/UTF-8 按字形分行、CRLF、空行、行距与文本框/祖先裁剪交集。普通单行标题保留原有居中基线，不另建字体解析或文本渲染器。GUI 内容显式使用现有 Arial14chi；探针通过原生字体 Presentation 声明加载实际字体与图集，验证描述确实产生不同基线的字形。
- 选项列表运行时只计算 scrollOffset，没有自动把它作用到适配器的点击行；旧文字命令同样不会滚动。`ResolveWidgets` 对行位置施加实际夹紧偏移、裁剪可见性，新增适配器 `BuildTextCommands` 同步文字位置、行身份及 viewport clip，并移除未实例化模板文字。覆盖六选项、首尾部分可见、越界滚动夹紧与关闭后不绘制；命令身份与点击行一致。
- 修复跨面板行 token 从 1 重启可能误认旧点击的问题：UI 临时行 token 在进程内唯一，仍不冒充冻结内容 ID，不进入权威状态或存档。测试把 Event 400 的点击提交给同时打开的 401 面板，严格拒绝且不写入。标量展示键大小写遵循 `.dsource` 布局声明，避免把通用适配器写死为大小写不敏感。
- 修复 Effect 失败后 Refresh 可能清空诊断的问题：仍重验可重试资格，但保存本次事务错误到诊断文本框。验证资格通过后 Effect 预算耗尽返回 EffectsRejected，主体状态不变、面板不关闭、错误可见；下一次有效提交可以成功。另验证未知 Effect 严格绑定失败、输出为空且诊断携带 Source Span，不静默生成部分程序。
- 图片资源原先仅三项。现有只读语料工具增加 `--data-field` 标量值审计，直接从统一 CST 取得实际 picture 键；371 个键中，247 个与现有事件纹理精确且唯一对应。将这些对应关系写入显式 `.gfx`，加无图片占位共 248 项，全部解析并验证原生纹理文件存在；124 个未匹配键不猜别名、不生成替代图片。GUI 和资源摘要同步到 `.dasset` / `.dpackage`。
- 验证曾尝试给 Event Presentation 包声明字体 Presentation 依赖，被既有权威闭包门禁严格拒绝；已撤回，仍由调用方显式挂载两个 Presentation 根，不改变包图规则，不把可删除展示层引入模拟闭包。

结果：1257 条结构化 Event 可查看，五份结构损坏原文继续隔离；已登记玩法仍是三个 Event，**不是宣称全部原文已可执行**。未修改游戏 Event 正文、地图、机制 Schema、Kernel/Runtime 的玩法规则或存档格式。未启动图形窗口，本轮是实际字体/资源加载、绘制几何与事务通路验收，不冒称屏幕视觉验收。

验证：完整 Debug 构建通过，排除既有超时 `world_map_durability_probe` 后 **86/86 CTest 通过**，约 157 秒，总登记数仍 87。收尾强化 EffectsRejected 断言后重新构建，八项 Event/GUI/架构定向测试 **8/8 通过**。关闭 Presentation 的架构/原生布局/宿主 **3/3 通过**，且只读语料工具可独立构建。`git diff --check` 通过；地图耐久项未重跑。工作树未提交。

### 4.22 2026-10-10：引擎内可点击的 Event 图形测试

本节记录的是最初的手写测试面板与替代字体方案，不代表迁入 `.gui/.gfx` 的布局已接通；用户指出此问题后，该展示方案已由 §4.23 取代。

按用户要求提供实际可见窗口，不再仅以 headless 探针代替人工测试。新增可选应用 `Project-Dillen/apps/event_test` 和显式测试内容 `Project-Dillen/demo/event_test`；复用现有 SDL/OpenGL 构建开关，关闭该后端时不构建此应用。没有修改地图、Kernel/Runtime 玩法规则、正式 Event 正文或存档格式。

- 默认运行 `Project-Dillen/build-render/apps/event_test/Debug/dillen_event_test.exe` 打开 `Dillen Event Interactive Test`。左侧是已有 Event 面板，右侧提供场景切换、权威 dissent/world 状态、提交结果、预算失败开关、重置与资格检查；Esc 退出。测试世界由原有 fixture 和专用 Root Ruleset 显式初始化，不写正式世界默认值。
- 原生 400/401/20990001 直接读取游戏内容并提交冻结程序；测试 Trigger/ROOT 样例验证主体 Effect 先执行、所选嵌套 Scope 读取事务新值。六选项场景允许滚轮滚动，文字和鼠标区域共用同一列表偏移。失败不部分写入、不关闭面板；禁用和重复点击不能提交。
- 未定义样例不登记可执行命名空间，加载后仍送入严格绑定器，必须得到带原文件行号的 `native_binding.effect_undefined`。其他样例全部严格绑定并解析引用；五条冻结程序才允许进入执行入口。没有用空操作、宽松编译或显示文本重新编译来冒充业务支持。
- 图片与字体通过实际 Presentation 声明解析、解码、上传并渲染。测试中文文案在 `.gui` 中显式声明，不冒充游戏原本的本地化。图形烟测曾发现六选项测试错误使用未登记的图片键，已改为已有明确登记的 Bzura；补充所有场景的绘制几何检查并同步内容摘要，未猜测或新增游戏图片别名。实际画面另外暴露了旧 Arial14chi 位图的 GB2312 编号被当作 Unicode 的乱码：检查现存字体的实际 cmap 覆盖后，测试包显式声明仓库内 `jap_font1.ttf` 和 `gui_style = Arial14chi`，使用同摘要字体副本生成真正的 Unicode 图集，并明确列出测试所需字形范围；正式字体包未改，旧位图编码是后续通用字体导入需单独解决的缺口。测试文案改为实际多行字符串，不依赖尚未定义的 `\n` 转义语义；绘制检查同时拒绝 missingGlyphs。
- 窗口绘制、鼠标坐标和裁剪使用同一缩放转换；失焦取消未完成的按下状态。重置重新加载隔离测试会话，保留 GL 资源管理边界；退出先释放 renderer 再销毁 GL context。

验证：Debug 应用构建通过；字体和文案修正后新增 `event_interactive_check` CTest **1/1 通过**，通过真实 EventRouter/action bridge 模拟点击，覆盖提交、Trigger 拒绝、事务新值、滚动末项、world、回滚和严格诊断。既有架构、Event 面板、GUI 文本定向回归 **3/3 通过**。`--smoke` 在实际 GL context 下绘制真实图片和字形并读取 framebuffer 像素，**通过**。随后已打开可见测试窗口并确认窗口标题与有效窗口句柄；实际窗口截图确认中文、状态读数、场景按钮和提交后关闭提示可见，不再只以几何探针代替画面检查。人工操作说明见 `Project-Dillen/demo/event_test/README.md`。`git diff --check` 通过。既有大范围 86/86 属于 §4.21 的上轮证据，本轮不重复声称已运行；地图耐久项未重跑，工作树未提交。

### 4.23 2026-10-10：纠正忽略原生 .gui/.gfx 布局的 Event 展示路径

用户指出此前只验证了交互、没有采用实际界面定义。问题属实：正式 Presentation Package 中的 `dillen_event_panel` 是重新手写的布局，不能代替迁入的 `EventWindow`；替换字体也掩盖了原始字形编码问题。本轮不改 Event 正文、地图、Kernel/Runtime 玩法规则与存档格式，改为直接接通原生界面资源。

- 直接登记 `presentation/interface/eventwindow.gui`、`core.gfx`、`eu3dialog.gfx`，原文件 SHA256 与改动前一致。`.dasset` 的通用发现规则从固定 `assets/` 子目录改为 `**/*.dasset`，仍依赖 Source Layer 的显式选择和 Package 角色、摘要校验，不增加游戏目录特例。绑定文件位于 `presentation/events/assets/event_binding.gui`，不混入原始 interface 语料；更新相应 Package 摘要。
- GUI 核心保留顶层 widget 模板；新增通用 `guiBindings/windowBinding/widgetBinding/repeatBinding`，只接数据、显隐、动作、文字等绑定，不允许覆盖几何、字体和静态精灵。Event 选项克隆原 `EventOptionButton`，行距取 `event_option_offset`，宽高取实际 DDS；布局、渲染、裁剪和命中共用解析几何。重复原型及错误绑定严格拒绝，失败不部分改写既有窗口。
- 补齐此前遗漏的 `buttonText/buttonFont` 和 text box `maxWidth/maxHeight`。隐式尺寸取声明的默认精灵，不因动态图片切换而改变控件几何；尺寸确定后再进行锚点定位。原 `.gfx` 的同名 `.tga` 路径在原文件缺失且同名 `.dds` 确实存在时解析到实际 DDS，优先保留已有原文件，不引入图片语义别名。
- 位图描述文件声明的 GB2312 字形编号是打包 GBK 字节，不能当 Unicode，也不能把编号落在 D800–DFFF 的合法字形当作 UTF-16 surrogate 丢弃。保留编码与 unicode 标志，区分 `GlyphById` 原始编号和 `Glyph` Unicode/ASCII 入口；GUI 字体提供器按编码取真实字形。Arial16chi 的真实描述包含 **24640** 个编号，修正此前误判的 23624 断言。原生标题/按钮继续使用 `.gfx` 黑色位图样式；正文的 NSimSun、13 像素、GB2312 通过 Windows 提供器按声明解析，不接受系统字体替换。额外保留 outline 字体完整声明给后端，不再只传家族名而丢失字号/charset。系统空白字形没有 bitmap payload 时保留 advance、不访问不存在的像素，避免 Debug 下断言停滞。
- 以前的手写面板移入 `tests/fixtures/interaction_panel_gui`，仅作通用适配器 fixture；原生应用拒绝加载它。移除测试包内复制的替代 TTF，测试右侧控制栏仍是独立显式内容，不冒充 Event 原始布局。

验收不是只看“能解析”：新增 `native_gui_binding_probe` 独立核对原始窗口位置、顶层按钮模板、真实纹理尺寸、正文 310×435 区域、固定图片槽、滚动稳定身份、严格绑定无部分改写、独立名称的通用模板与 outline 字体完整声明。`event_interactive_check` 经原 GUI 路由验证实际提交，并检查正文可绘制及真实中文 glyph 非空。定向 **6/6 通过**；字体/适配器分批回归 **3/3 通过**。原生背景像素对照的 GL smoke 通过，修正后已重建并打开可见窗口供用户操作。大范围回归最初发现新绑定文件误混入 interface 独立语料枚举；已把绑定归入 Event Package，未修改或放宽原 **91** 份 interface 语料验收，覆盖探针复测通过。

最终验证：完整 Debug 构建通过，修正后的大范围回归 **86/86 通过**，约 218.50 秒；总登记 91 项，本轮排除 `world_map_durability_probe`、`map_renderer_smoke`、`gui_renderer_smoke`、`map_index_raster_probe`、`province_projection_probe` 五项，不将其记为通过。Event 的 `--smoke` 单独在实际 GL context 中复测通过。`git diff --check` 通过。

本节当时的边界：原生 `buttonstate.fx` 状态效果、窗口拖动尚未接入，后续由 §4.24 补齐；系统 outline 字体提供器为 Windows 实现。布局/资源接通不能代替已有原生内容的完整交互实现。未提交工作树。

### 4.24 2026-10-10：原生按钮状态效果与可移动窗口

用户再次明确：已有游戏内容是 Dillen 原生内容，本轮是补齐实现，不是复刻原引擎；不以原进程行为定义玩法。拖动规则经用户确认：背景和标题可拖动，选项和列表等交互优先。没有改写原始 `.gui/.gfx/.fx`、Event 正文、地图或 Kernel/Runtime 玩法规则。

- 原因不是缺少按钮贴图：`GFX_button_standard_511` 原文明确只有一帧，状态由其 `effectFile` 指定的 `buttonstate.fx` 提供。此前只保留了路径，draw list 没有读取当前输入状态，GL 后端也只有纹理乘色，无法执行加减色和亮度灰度化。
- 接通稳定控件/列表行身份与四态选择；悬停 RGB 加 0.1，按下减 0.1，禁用按源码的 0.212671/0.715160/0.072169 权重灰度化，随后乘控件颜色与透明度。移出恢复正常，在别行松开不提交。颜色处理随 quad/batch 传递；同纹理不同效果必须拆批，正常批次显式复位，文字与普通图片不继承按钮效果。
- shader 支持范围明确限定为已核对程序：加载 `.gfx` 引用的实际路径、读取源文件，以仅规范化 CRLF 的源码 SHA256 校验已实现后端程序；不依文件名选择效果，不把任意 `.fx` 当已支持。缺文件报告 `gui.effect_missing`，未知或改写后的 shader 报 `gui.effect_unsupported`。这里是 Presentation 的已实现 shader 后端与完整性校验，不是游戏业务映射或通用 HLSL 编译器。
- `GuiWindowRuntime` 保存非权威窗口位移，在根布局阶段统一应用给控件、图片、文本、重复列表、裁剪和命中；不分别平移绘制结果，不修改作者定义。移动区域避开动作控件、列表、禁用选项与覆盖窗口；有 `dragHeight` 的窗口沿用显式高度。释放/失焦终止移动；失焦取消按钮按下；输入捕获支持拖到窗口外后释放。测试应用按 zOrder 统一输入和绘制顺序，重置回到原文位置。
- 新增 `native_gui_interaction_probe`，验证真实 shader 源码、未知程序拒绝、四态与稳定行身份、批次隔离、通用窗口移动及文本/裁剪一致性。应用的 `--check` 另外验证真实 EventWindow 移动后滚动末项仍提交正确选项；`gui_renderer_smoke` 增加真实像素检查加减色、灰度、乘色顺序与后续状态复位。

验证：完整 Debug 构建通过；常规回归 **87/87 通过**，约 251.38 秒，总登记 92 项。该批次排除 `world_map_durability_probe`、`map_renderer_smoke`、`gui_renderer_smoke`、`map_index_raster_probe`、`province_projection_probe`；其中 `gui_renderer_smoke` 另行在真实 GL context 下通过新增的效果像素验证，其余四项地图重型/图形测试未重跑，不记为通过。最终应用与新增探针再次构建后，定向 **2/2 通过**；最终 Event `--smoke` 通过，窗口位移/裁剪/文字/点击与原子提交仍正确。已重新打开可见测试窗口（PID 8484，标题 `Dillen Event Interactive Test`，有效句柄 2755674）供用户操作；这只是本次启动记录，不是固定身份。原始 `eventwindow.gui`、`core.gfx`、`eu3dialog.gfx` 与 `buttonstate.fx` 摘要保持不变。`git diff --check` 通过。工作树未提交。

### 4.25 2026-10-11：原生 Event 与本地化 CSV 只读比对

用户要求比对 Event 的详细本地化文本，确认先采用 CSV 第二列中文并显式声明编码；同键异文须先展示给用户，尚未批准覆盖、重命名或文件优先级。没有修改原始 CSV、Event、GUI、地图或运行时本地化入口，也没有关闭已有测试窗口。

- 扩展已有 `native_corpus_inventory`，使用统一原生解析和实际布局提取 `title`、`desc`、`option.name`；新增选项数据字段与原始字节十六进制输出，防止 GBK 经控制台转换后丢失。使用 `game.events` 前缀包含专用布局，没有重复扫描：共 **106** 个物理文件，**5** 个结构异常文件隔离，剩余 **101** 个文件包含 **1257** 个完整交互。标题、描述各 **1257** 次引用，选项显示名 **1895** 次引用。
- `debug/event_localisation_audit.ps1` 保持源文件只读，输出生成清单。扫描 **65** 份 CSV，候选数据行 **38059**、ASCII 键 **37954**；**104** 个重复键中，**73** 个第二列解码文本不同，直接影响 Event 的是 **8** 个键、**9** 个字段角色组合。全部异文 **147** 条保存在 `debug/event_localisation_conflicts.tsv`，含完整文本、CSV 行号与代表性 Event 来源，不据扫描顺序选择一个版本。`Clique_army_arrange_desc3` 同时作为描述和选项名被引用，分别对应长篇叙述与“众志成城!”，不能静默取其一。
- 标题缺键 **11** 项、描述 **12** 项、选项名 **31** 项，合计 **54** 个字段角色/值组合；其中 **25** 项具有直接文本形态，不能全部定性为缺翻译。另有空标题/描述 `EVTNAME765`、`EVTDESC765`，以及两处空选项名。损坏文件、直接文本与测试独有键必须分别报告，不能将局部提取宣称为全量内容解析完成。
- 严格验证显示 **3** 个文件可按 UTF-8 解码、**53** 个可按 GBK 解码、**10** 个两者都不能完整解码，审查编码问题 **52** 项。这里的逐行 GBK 候选解码仅供比对，不是正式加载的自动回退契约；后续须声明编码并处理异常，不以替换字符或批量重编码掩盖。已有解析器保留源字节，GBK 内联中文转 UTF-8 展示仍需显式内容边界处理并保持原字节 Source Map。审查脚本按分号拆列，不是已完成引号/嵌入分号语义的生产 CSV 解析器。
- `SemperFi.csv:2422` 起的真实 400/401 六个文本键均存在，但标题与描述包含 `$PRIDE_SUNK$`、`$PRIDE_SINKER$`、`$FROMCOUNTRY_ADJ$` 等上下文占位符。当前应用仍使用测试 `locale.*` 文本，不应冒充真实内容。已引用文本中 **35** 个键含动态占位符、**585** 个键含字面 `\n`，尚需接入实际文本查询与明确的展示处理；不能凭测试世界发明舰名、国家形容词或隐含 ROOT/FROM 规则。没有发现这些引用文本使用颜色标记，不扩展未使用的富文本机制。

验证范围：库存工具定向 Debug 构建通过，审查脚本运行成功；标题/描述/选项引用总数、73 个异文键/147 条来源、8 个 Event 冲突键、400/401 六个真实文本键、审阅表与重新生成结果一致性均核对通过。互斥参数拒绝验证通过，精确通用布局统计为 104 个文件/1254 个交互，证明前缀扫描额外包含两个专用布局而非重复解析。`git diff --check` 通过，原始本地化目录无修改。本轮不修改游戏运行通路，不将上一节 **87/87** 回归数字算作本轮复测。生成统计与完整冲突表用于人工审阅，正式 CSV 加载和冲突决策尚未实施。工作树未提交。

### 4.26 2026-10-11：确认本地化后写覆盖及单文件屏蔽

用户说明 `SemperFi.csv` 中 `civil_war_desc` 不被迁入 Event 使用，要求屏蔽这一项以避免原生内容歧义；其他重复键允许并存，同一文件以后行选文。经再次确认，跨文件按显式加载顺序采用后文件覆盖前文件。这是 Dillen 原生内容的加载规则，不是恢复旧引擎兼容层。

- 新增 `Dillen-Game/localisation/excluded_entries.tsv`，只声明 `SemperFi.csv` 的 `civil_war_desc`；审查工具读取内容声明而非把该键硬编码到引擎。保留原 CSV 全部字节、编码、行号与重复项，其他文件同键仍可引用。当前选中 `SF_Super_event.csv:29` 的文本。
- 新增 `load_order.tsv`，将上轮审查展示的 65 文件顺序显式固化为可编辑内容清单；以后实际优先级只读该清单，不在运行时按文化排序或目录枚举决定。当前 `31title` 选中 `SF_Western.csv:9`，`4option1` 选中 `SF_Western.csv:6`，`EVTOPTA524` 选中 `SF_news_event.csv:175`。缺失文件顺序声明等配置错误仍报告，但同键异文本身不报严格错误。
- 同文件选文遵循最后一行，不跳过空文本、不用前行回退，不静默修订 Event 引用。`2224title` 选中 `SF_Event1.csv:266`；`Clique_army_arrange_desc3` 的正文与选项均选中 `SF_major_event.csv:332` 的“众志成城!”，这是确认规则的直接结果，并非擅自将其改为另一个键。未选中行仍保留供查阅。
- 审查输出增加选中来源、实际文本与排除标记；动态占位符与换行统计只检查最终选中文本，不再合并已被覆盖版本。原始异文仍为 **73** 个键/**147** 条来源；屏蔽后参与查找的重复键 **103** 个，其中异文 **72** 个。旧异文清单已更新为标注选中/屏蔽状态的来源清单，不代表解析失败。

验证：八个审阅键的最终来源核对通过，单文件排除只命中 `SemperFi.csv:2599`，65 份 CSV/38059 行及 Event 三类引用总数保持不变。反转显式文件清单后，三个跨文件重复键的选中来源随之反转，同文件最后一行和屏蔽项不受影响。原始 CSV 未改写。没有改动 Kernel、Runtime、地图或实际 Event GUI；正式 CSV 本地化尚未接入运行窗口，不把审查选文能力宣称为运行时已落地。

### 4.27 2026-10-11：真实 CSV 接入、统一调试控制台与可见测试窗口

用户要求先将 CSV 接入窗口，按 ~ 呼出控制台、输入 `event id` 展示原生事件，并明确 ~ 将成为后续每个系统和游戏内调试的统一热键。

- 新增 Presentation `LocalisationCsvCatalog`：按显式文件/编码清单读取 65 个 CSV，当前中文为第二列；同文件后行、跨文件后文件覆盖，单文件屏蔽生效。不转写源文件、不替换非法字节、不回退被覆盖的错误/空值。处理带引号字段、内嵌分号、双引号转义及多行字段；最终值保留文件、原行号与字节位置。配置错误加载保持原 Catalog，坏数据行保留诊断。Windows 提供严格 GBK/UTF-8 转换，其他平台当前仅内建 UTF-8 校验，未宣称 GBK 全平台完成。
- `load_order.tsv` 增加显式 Encoding 列：三个已核对的 UTF-8 文件声明 UTF-8，其余声明 GBK；异常记录继续报告，不通过重编码或替换字符掩盖。原有 PowerShell 审查工具同步使用编码声明，但仍是审查扫描器，不取代生产 CSV 字段解析。
- 窗口本地化回调优先查询真实 CSV，移除测试 GUI 中覆盖 400/401 的六条替代文案；测试独有键仍使用明确的测试内容。字面 `\n` 只在展示阶段换行；无法取得明确国家/舰名上下文的 `$...$` 保持原样，不编造值。额外 NSimSun 字形从实际事件展示文本收集，仍使用作者指定字体与字号，不更换原生黑色位图标题/按钮字体。
- 新增可复用 `DebugConsole`，不认识事件或任何领域业务；应用单独注册 `event <id>` 与 `help`。SDL ~ 所在物理键切换，忽略按键重复与开关字符的文本回灌；UTF-8 输入、完整字符退格、上下历史、回车、未知命令/异常诊断与输入容量均覆盖。控制台打开时捕获鼠标/键盘，不触发底下选项；Esc 先关闭控制台。界面由独立测试 GUI 声明，不改原生 EventWindow 几何。
- 原生预览复用共享 Source Layout/FileCatalog/原生前端，保留 101 个结构有效文件中的 1257 个原生交互，五个损坏文件隔离。复用会话中已注册文档，避免同文件重复导入造成假重复 ID；真正重复 ID 报具体来源，不按目录顺序盲选。未冻结或未定义业务仅预览，选择禁用；已冻结 400/401 等仍提交原权威事务，不绕过 ROOT/world、资格或预算规则。缺图使用已有明确无图资源并报告，未添猜测的美术。

验证：定向 Debug 构建通过；七项 CTest（架构守卫、原生会话、GUI 绑定/交互/面板、CSV 与控制台）全部通过。`--check` 验证真实 CSV 选文、单文件屏蔽、控制台打开 12301 原生预览/400 可执行事件、错误 ID 不破坏当前面板，并重跑既有事务/滚动/拖动/状态测试，通过。实际 `--smoke` 经 SDL 事件队列输入 ~、`event 12301`、回车、~，验证原生文本/真实字形、顶层控制台背景像素与关闭后事件仍保留，通过。没有把上一节 87/87 当作本轮全量回归；本轮未重跑地图重型测试。

已打开可见窗口 `Dillen Event Interactive Test`（本次 PID 51220、句柄 4458538），启动日志无错误。这是本次启动记录，不是固定程序身份。原 CSV 字节不变，Kernel/Runtime/地图及原始 `.gui/.gfx/.fx` 未作本轮修改；测试 GUI 资源与 Package 摘要已更新。`git diff --check` 通过。工作树未提交。

### 4.28 2026-10-11：原生 Event 选项居中与预览按钮状态修正

用户反馈控制台打开的原生事件短选项文字靠左，按钮悬停/按下无高亮。核对原始 `EventOptionButton`：声明了 `buttonText`/`buttonFont`，但没有显式 alignment；解释器此前把缺省值落为 Left，短中文选项暴露错误。缺少高亮并非纹理或 shader 未加载，而是未登记事件的执行资格为 false，绑定将整个按钮禁用。

- GUI 解释器为未声明对齐的 Button 设置 center，显式 left/right 等仍优先。继续使用真实按钮矩形和字体度量计算横向居中，沿用单行垂直居中；不改写原始 EventWindow GUI、GFX、FX 或 CSV。
- 面板增加默认关闭的预览输入开关，并独立发布 `event.interactive`；`event.ready` 仍仅表示执行资格。测试窗口只给缺少可执行身份声明的原生预览开启视觉交互，原生绑定读取 interactive。点击仍调用严格提交入口并报告拒绝及来源，绝不将未登记业务当作空 Effect；已登记事件资格不通过时仍禁用。
- 原生绑定探针用短中文“山雨欲来.....”检查真实按钮宽高、字体推进与双向居中坐标，同时验证显式左对齐不被覆盖。面板探针检查默认不开预览、显式预览不取得执行资格、点击不改世界，以及已登记入口预算失败仍禁用。应用检查真实 Event 22222 的居中、hover/down shader 参数及点击拒绝、revision 不变，随后重跑已登记事件/拖动/滚动/事务回归。绑定资源和 Package 摘要同步更新。

验证：定向 Debug 构建通过；八项 CTest（架构守卫、原生会话、GUI 绑定/交互/面板、文字布局、CSV、控制台）全部通过，`--check` 通过。真实 SDL/OpenGL `--smoke` 通过，覆盖控制台输入/显示层级与真实原生资源绘制；预览 hover/down 的参数与点击拒绝由应用检查验证。已重新打开可见窗口（本次 PID 54552、句柄 4851730），启动日志无错误。原 CSV/原始 GUI/GFX/FX 无改写，`git diff --check` 通过。没有把历史全量测试计数当作本轮复测；Kernel/Runtime/地图未改动，工作树未提交。

### 4.29 2026-10-11：内容声明的国家 Event 模板与正立竖排标题

用户要求将 `$NAME$` 等动态本地化字段的含义和值留给权威世界，当前暂缓；新增 `bg_event_temp` 外层、`visible = temp_chi/temp_jap` 与 `common/event_temp.txt` 国家列表，并提供重命名后的中式背景和新日式背景。此前 GUI 虽能读到外层语法，但未消费模板选择条件、同名窗口绑定会被判为歧义，`visible` 的已有 Widget 语义仅为静态布尔值，不能把这种“读过语法”宣称为已实现选择。

- GUI 解释器显式消费 `bg_event_temp`，要求单一非空 visible 条件并保留来源诊断；每个条件变体拥有独立的 Window、按钮模板与位置资源。同名窗口绑定逐变体应用，不按扫描顺序取其中一套。实际布局/文字/列表/裁剪使用条件上下文唯一选择；无匹配或多重匹配不绘制，调用端给出原因。拖动依据实际被选根 Widget，不再取逻辑名字对应的第一份声明。
- 新增通用 `GuiConditionGroups`，复用共享 `ParseStructuredText`，不新增 Lexer 或国家业务规则。读取 `event_temp.txt` 的具名标量列表，重复列表值只做成员去重，重复定义/非赋值/嵌套赋值拒绝，加载失败不部分替换既有数据；不改写用户列表。国家 tag 在测试应用由当前主体的权威 `dillen.country.identity.source_tag` 提供，GUI 内没有 CHI/JAP 特判或其他国家默认归类。
- `eu3dialog.gfx` 将原二号背景引用改为 `GFX_bg_event_chi` 并声明 `GFX_bg_event_jap`，均直接指向 `gfx/interface/event_bg_temp` 中对应 DDS。按实际 820×680 背景核对日式框：正文左侧 x36/y44、326×546，图片右侧左框 x388/y42、194×378 并等比例包含，标题右框 x600/y48、92×370。中式布局保留既有内容区；未改写背景 DDS 或事件/CSV 正文。
- 新增通用 `writingMode = vertical_rl`：字形正立、从上往下，满列/显式换行后向左，保留空列并与父裁剪相交；长标题不通过将整条横排文本旋转来实现。日式标题使用 `.gfx` 声明的 NSimSun 22 像素黑字，正文保持 NSimSun 13 像素。新增独立字体请求，修正测试提供器只按字体族匹配的问题，改为字体族/字号/字符集共同唯一匹配，仍拒绝替代字体。
- 测试内容新增显式 CHI/JAP 主体及 Root 要求，不修改正式历史状态或共享会话 fixture。控制台 `event <id> [subject_tag]` 只选择已存在的测试世界主体，未知/重复 tag 拒绝；省略沿用当前主体。实际 Event 22222 验证日式正文/图片/竖排标题、预览点击不修改 revision、拖动各控件同位移，再切回中式窗口继续原事务回归。执行权限、ROOT/world、Trigger、预算与严格未定义诊断不因换模板放宽。
- 工程备忘录记录动态 `$字段$` 必须由权威事件上下文及统一 Query/Presentation Binding 提供；`…` 等特殊字符的富文本含义也未擅自定义。当前保留原文，既不删除控制字符，也不从名称、文件或测试常量生成变量值。此项为明确暂缓，不列为动态本地化已完成。

验证：定向 Debug 构建无警告；重建相关 GUI 探针后 **16/16** CTest 通过（含实际应用检查、通用 GUI/路由/文字/资产通路、原生会话/面板、CSV/控制台与架构守卫）。实际 SDL/OpenGL smoke 经控制台输入 `event 22222 JAP`，验证顶层控制台、关闭后原生背景像素及真实资源绘制，通过；保存 `Project-Dillen/build-render/event_jap.smoke.bmp`，视觉检查确认正文左侧、图片右侧左框、标题右框正立竖排、选项居中。91 份 GUI/GFX 语料仍全部解析且无诊断；因用户新增一套真实模板/背景和本轮字体，固定计数同步为 298 窗口、1712 精灵、54 outline 字体，不放松验收。GUI/字体/Test Package 摘要同步更新，原 CSV 字节不变，`git diff --check` 通过。Kernel/Runtime/地图未改动，不把此轮 16 项定向测试当作全量基线；工作树未提交。

### 4.30 2026-10-11：玩家模板上下文与测试默认 Event 接收主体修正

用户反馈 `event 1000060` 仍显示中式模板，随后明确：正式模板只看玩家所游玩国家的 tag，不看事件的 tag；测试时默认玩家 tag 等于事件 tag。核对原生 `SF_Japan_Massacring.txt:39`，该事件 ROOT Trigger 明确声明 `tag = JAP`。上一轮程序省略控制台 tag 时仍沿用初始 CHI 主体，且直接用主体选择模板，两处均不符合确认规则。

- 测试应用分离 Event `subject_` 与 `player_`。ROOT/Effect 参数仍绑定事件主体；GUI 条件上下文只读取玩家实体的权威 `dillen.country.identity.source_tag`，再查询既有 `event_temp.txt`。玩家与主体不同也不改变 ROOT 或放宽执行资格；GUI/Kernel 不加入事件 ID、国家或模板特判。
- `event <id> [subject_tag] [player_tag]` 默认从已解析 Predicate 树中取 ROOT 必须成立的 AND 分支中的正向 tag 赋值作为测试主体，默认测试玩家等于该主体。NOT、OR、其他 Scope、选项 Effect、标题和文件名均不用于推断。无明确固定 tag 的显式调用事件沿用当前调用主体；冲突须显式指定。两个可选 tag 只选择已经声明的测试实体，不创建任意国家或正式玩家。正式游戏由会话提供玩家身份，不采用测试默认规则。
- 在打开面板前验证候选主体、玩家和唯一模板；无效玩家不替换当前面板或调用上下文。控制台回显及右侧测试状态分别显示主体/玩家，便于检查二者不被混用。`event 1000060` 默认主体 JAP、玩家 JAP、日式模板；`event 1000060 JAP CHI` 保持主体 JAP、改用 CHI 玩家与中式模板。
- 应用检查新增实际 1000060 默认选择、玩家/主体分离、无效玩家保持原面板、嵌套 AND 与 NOT/OR/其他 Scope 排除、冲突 tag 拒绝；继续执行既有预览点击拒绝、拖动、真实事务、Trigger、预算及未定义业务回归。1000060 尚未登记业务程序，仍仅预览，模板正确不代表其战争等语义已实现。

验证：Debug 构建通过，无警告；**16/16** 定向 CTest 全部通过。真实 SDL/OpenGL smoke 改为经控制台输入不带 tag 的 `event 1000060`；首次运行暴露一处测试关闭控制台后的旧 22222 身份断言未同步，修正后完整重跑通过，不删除断言或降低验收。帧缓冲核对日式背景，保存 `Project-Dillen/build-render/event_jap.smoke.bmp`，视觉检查确认“南京·百人斩”在右侧框正立竖排、正文左侧、真实图片右侧左框、选项文字居中。原生 GUI/GFX/DDS/CSV 本轮未修改，工程备忘录与测试 README 同步玩家权威规则；Kernel/Runtime/地图未改动。

关闭旧测试进程 26908 后重新构建；可见窗口启动曾被中断，用户要求继续后已实际重新打开并通过 Win32 验证本程序的可见标题窗口（本次 PID **6708**、句柄 **3869804**），启动 stderr 为空。只验证自己的进程/窗口，不以 .NET MainWindowHandle 为零误判未打开，也不重复启动窗口。按 ~ 输入 `event 1000060`、回车、再按 ~ 即可人工查看。工作树未提交；不将这 16 项定向回归宣称为全量基线。

### 4.31 2026-10-12：CHC 模板与新版 JAP 背景布局接入

用户新增 `bg_event_chc.dds`、`temp_chc = { CHC PRC }` 和 CHC GUI 变体，并调整 `bg_event_jap.dds` 的框线。进一步确认 CHC 内容位于左页下方，上方左框为图片、右框为竖排标题。核对实际两张 820×680 DDS 后，仅修改布局和资源引用，不改写纹理或事件语义；CHI 变体保持原布局。

- CHC 原 GUI 仍引用 CHI 背景并复制其布局，现改为独立 `GFX_bg_event_chc`，在 `eu3dialog.gfx` 显式声明对应 `event_bg_temp/bg_event_chc.dds`。图片槽位 x32/y42、242×264，等比例包含；竖排标题 x298/y44、64×244，复用既有 NSimSun 22 像素 `EventTitleVertical`；正文 x32/y334、328×258；按钮 x72/y602、既有 250×28，步进仍为 30。右页报纸原有印刷内容不覆盖控件。
- 新版 JAP 图片槽位由 194×378 扩大到 232×378，位置 x388/y42 不变；竖排标题右移到 x642/y48、48×348，副标题槽位改为 x642/y402、48×16。左页正文及按钮保留既有位置，标题与图片均留在新框线内。不添加字体样式、旋转图片或重画背景。
- 测试内容显式增加 CHC 国家主体及 Root 要求，控制台 `event 22222 CHC` 可查看该模板；只扩展独立测试世界，不修改正式历史、玩家身份来源或模板选择规则。GUI 仍以玩家权威 tag 选择模板，未定义 Event 效果仍拒绝。GUI/GFX Asset 摘要和 Native/Test Package 摘要同步更新，严格校验继续开启。
- 绑定探针核对三套模板各自图片、标题、正文、背景 DDS 和选项位置资源；应用检查 CHC 的真实本地化文字、资源绘制及点击拒绝。91 份 GUI/GFX 仍无解析诊断；因新增真实 CHC 窗口/背景，固定计数更新为 299 窗口、1713 精灵，outline 字体仍为 54，未放松计数验收。首次绑定探针错误地从动态 sprite 覆盖值检查静态背景，修正为读取原生静态定义，并继续实际 DDS 验证；没有改动 GUI 解释器行为。

验证：定向 Debug 构建通过，无警告；修正探针后完整重跑 **16/16** CTest 通过。真实 SDL/OpenGL smoke 验证新版 JAP 的 `event 1000060`，再绘制 CHC 的 `event 22222 CHC`，逐帧核对背景实际像素并保存 `event_jap.smoke.bmp`、`event_chc.smoke.bmp` 到 `Project-Dillen/build-render`。实际截图检查确认 CHC 上方左图/右侧正立竖排标题、下方正文与居中选项；新版 JAP 图片填入扩大后的框、竖排标题位于右侧窄框，无叠加到固定报纸内容。两张源 DDS 的 SHA-256 在操作前后保持一致，CSV/事件正文/Kernel/Runtime/地图本轮未改动，`git diff --check` 通过。不将定向测试宣称为全量基线。

已关闭旧测试进程 6708 并重新打开可见窗口（本次 PID **56280**、句柄 **9833116**），通过本进程 Win32 可见标题窗口确认，启动 stderr 为空。按 ~ 输入 `event 22222 CHC` 或 `event 1000060`、回车、再按 ~ 查看；主体和玩家回显可检查模板上下文。工程备忘录与测试 README 同步新布局和测试用法；工作树未提交。

### 4.32 2026-10-12：原生 Event Trigger 严格绑定与 Effect 未定义字段盘点

用户确认界面无误并自行微调 GUI，要求检查 Trigger 条件是否能全部解析，再统计未知 Effect 业务字段。本轮以统一原生前端及当前 `.dsource` 为事实源，不使用原引擎逆向推断 Dillen 规则，不修改 GUI 或源游戏文本。

- 扩展只读 `native_corpus_inventory --semantic-fields`：每个 Trigger/Effect/选项字段调用真实 `BindNativeSourceDocument`，报告 Source Map 与拒绝原因。隔离检查明确不包含身份登记、Schema 解析或世界求值；保留实际选项身份检查。另用临时 CST 副本剔除布局声明的选项显示/AI/身份元数据，独立检查 Effect 正文，避免 `option_id` 缺失的短路遮住操作错误。不给真实文档补身份，也不放宽登记或提交规则。
- Effect 原始观察增加完整父路径和位置，不把 `CHI/数字/区域名` 块全部当业务操作，不把嵌套 `name/duration/which/value` 当叶操作。非 ASCII 键的审查名以 `hex:` 保留原始字节，原文不转写；已有不带新选项的 inventory 输出逐行保持一致，空筛选仍以 exit 8 拒绝。
- 实测 106 份 Event 文档，101 份完整结构、5 份 token-only 恢复；完整结构索引 1257 条交互定义、910 个 Trigger、1895 个选项。**0/910** Trigger 通过字段语义绑定：通用布局没有运算符声明，专用声明不会跨文件隐式生效。实际 1000060 的 tag/war_with/has_global_flag/CHI/year 都报告未定义；测试提取 tag 选择默认主体不是执行 Trigger。没有 Trigger 的三条原生执行样例不抵消此缺口。
- 严格选项字段只有 **3/1895** 通过，其余缺独立 `option_id`；独立 Effect 正文 **136/1895** 可绑定，其中 133 条剔除元数据后为空、3 条为已确认操作，不能冒充 136 条业务已实现。未进入 Schema/运行时求值，不把这些结果作为可执行数量。
- 汇总得到 143 个 Trigger 词项/形态、5558 次观察；Effect 598 个词项/形态、9865 次观察，只有 3 次操作在所在文档拥有声明。根级 Effect 501 个键/形态分为纯数字块 243、与现有国家身份表字面匹配的块 77、其他具名块 129、标量字段 52。52 个标量中有 3 个已有专用契约、49 个没有确认规则；具名块还混合 Scope、区域与复合操作，不当作同数量 opcode。
- 明确通用 Native 绑定边界：参数只支持四种标量；复合 `check_variable` 参数、类型化 Reference/Enum/Object/List 参数及带标量目标的关系查询，不能仅靠为关键词增加空声明。Kernel/IR 的已有完整类型及 Scope 能力不等于 Native 参数通路完整。所有业务的比较、状态初值、缺失、单位、作用域和生命周期仍需内容契约，不按原引擎规则盲补。

完整可审阅矩阵保存 `Project-Dillen/debug/native_event_semantics_20261012.tsv`，共 **741** 行，包含所有词项、形态、频次、根级/嵌套位置、声明情况与来源；逐块诊断及父路径保存在 `Project-Dillen/build-render/native_event_semantic_inventory.tsv`。`NATIVE_EVENT_DECISION_AUDIT.md` 增加本轮结论、49 个根级未知标量清单、嵌套-only 条目及高频复合操作。`cir_global_flag` 的 9 次使用保留独立拼写，未猜为 clr；133 条空正文、Scope/参数观察也没有抬高业务覆盖。工程备忘录只同步阶段验收与设计边界，统计/debug 细节留在本节及审查报告。

验证：Debug 构建通过，无警告；五项定向 CTest（共享原生布局、原生语义绑定、通用交互、Object、Query/Scope）**5/5** 通过。新审查命令、旧输出逐行一致、空筛选拒绝及 741 行矩阵核对通过；`git diff --check` 通过。本轮没有重跑 GUI/地图/全量基线，也未改用户的新 GUI 布局、游戏文件、Kernel 或 Runtime；审查工具链接 Authoring 以复用真实绑定器，不增加运行期游戏机制。工作树未提交。

### 4.33 2026-10-12：以用户条件词条接入原生 Trigger，未定义项先询问

用户提交根目录 `条件类词条.txt`，要求按其中定义解析，未收录条件须询问。原词条和最新用户 GUI 布局保持不动；词条不是第二套词法解析栈，也不是让 Kernel 按游戏关键字分派的理由。

- 完成 Event 143 个词项/形态与词条的只读对照，30 项有词条定义；标题/示例计 77 个独立拼写。对照表 `Project-Dillen/debug/native_event_trigger_glossary_20261012.tsv` 保留条件来源行、定义原文、实际来源/频次和接线状态，区分条件、Scope 候选和复合参数成员。初审的 741 行总矩阵仍作为接线前快照，不抹掉旧证据。
- 通用绑定增加 `assignment_compare`：仅可用于 `compare = source`，使赋值号按内容声明表达阈值（如 ge），而显式 !=/< /<=/>/>= 保持自身含义；旧声明的赋值仍为相等。非法/空比较、固定比较混用、Effects/Object membership 的误用保持严格拒绝。整数阈值 3 的真实 Query 覆盖等于边界及高于边界，不只验 IR 枚举。
- 增加通用 `related_field` 原生下降：必须明确 relation 及 incoming/outgoing，从当前 Scope 遍历已存在关系，在到达端点比较声明字段，复用已有 Exists/Relation/Compare。没有新 Kernel opcode，没有重复的所有者/控制者字段。不存在匹配关系为 NoMatch；缺失主体或字段不静默变假。整体否定用 NOT，不能把“某个不同端点存在”误当成“目标端点不存在”。关系及每个比较都保留 Event Source Map。
- 游戏 `.dsource` 接入五个定义明确且已有权威结构的条件：tag→当前国家 identity.source_tag，province_id→当前地块 geography.source_id；is_core→outgoing core_on_region，controlled_by→incoming controls_region，owned_by→incoming owns_region，并比较端点身份。is_core/owned_by 当前 Event 未出现，但声明遵循用户词条，不凭目前频次发明业务。tag 不改为玩家模板 tag，也不永远读 ROOT。
- 现有原生 Event Session 夹具显式增加 JAP 身份及 required Component，同步夹具包摘要为 `290572373032d433036e542ffa9b5edec173f51cde7329655b5a1ecc1120d8a1`。使用实际通用 `.dsource`、冻结 Schema 和权威世界验证 tag 的 Match/NoMatch、AND/OR/NOT、字段名大小写、Missing、Source Map 与只读性；不把测试输入当正式历史初值。原有三条执行 Event 及存档路径仍通过。
- 关系 Query 测试在真实世界添加 front→back，分别验证 outgoing/incoming 的端点读取、完整 NOT 与无关系不匹配；移除后重新查询为 NoMatch，证明没有隐藏的第二份关系真相。临时关系在同一测试内移除，不修改后续既有夹具语义。
- 重新执行审查：仍为 106 份文档/101 份结构化/5 份恢复、1257 条定义、910 个 Trigger、1895 个选项。Trigger 字段绑定 **5/910**（nuke_events 18051–18055），不再是 0；tag 1143、province_id 630、controlled_by 37 次拥有声明。但仍只算字段绑定，不算完整事件可执行，未定义嵌套 Scope/条件使整体拒绝。选项 3/1895、Effect 正文 136/1895 不变，空正文不冒充业务支持。

已提问 owns 的核心/所有权冲突、controls/faction/government/ai 的定义及 ROOT/FROM/THIS/controller 上下文规则；另将其余 20 个未收录标量（含 is_threatend 是否为显式别名）及复合 check_variable 提交用户补充。has_global_flag 是已有确认规则的普遍接线缺口，不重复索要契约。词条里的不确定人力条目、total_offensives 示例拼写冲突不自动接受；其他已定义条件仍需权威状态/关系/参数接线，尤其不能把派生计数保存为伪权威状态或猜测世界时钟。

审查报告以新增词条接入章节作为最新结论，旧 0/910 表明确标为初审快照；工程备忘录仅同步设计规则。本轮无游戏 Event 正文、CSV、GUI、地图、Kernel 或 Runtime 改动，不关闭当前测试窗口，不更改用户词条的编码/换行。

验证：Debug 构建通过，无警告；九项定向 CTest（architecture_guard、native_source_layout、native_state_binding、native_event_session、native_semantic_binding、semantic_query_scope、semantic_interaction、semantic_object、semantic_scope_effect）**9/9** 通过，词条对照 143 行及 5/910 最新字段结果核对通过，`git diff --check` 通过。新增身份夹具首次按严格摘要校验拒绝，更新对应夹具包摘要后保持校验开启，原有 Event 执行和存档回归通过；不改校验策略。未重跑 GUI/地图或全量基线，未提交工作树。

### 4.34 2026-10-12：确认条件及行为来源／受体接线，验证节奏改由用户决定

用户确认 owns 是领土所有权、is_core 是核心，并确认 controls/faction/government/ai。核查原生 Event .txt 没有 ROOT 字段，纠正此前把内部主体称呼与文本关键字混用的表述。FROM／THIS 统一表示显式行为来源／受体，征服只是其中一种场景；THIS 不是当前 Scope，也不自动使用事件主体。用户另确认 controller 从当前省份进入实际控制国家，不取所有者，角色绑定不随之改变。

- 原生 Event 布局接入上述五个叶条件及 FROM/THIS Predicate 和 Effect Scope、controller Predicate Scope。两个行为角色显式声明为国家 Entity、zero_or_one、Missing 策略，和 subject 分开传入。进入 nested FROM/THIS/controller 后普通 tag 仍读当前 Scope，角色访问只读调用上下文；没有 ROOT 运算符或国家/事件 Kernel opcode。
- owns/controls 沿已有关系匹配 geography.source_id；faction 沿新增原生外交合同 in_faction 匹配 faction.identity.identifier，不在国家上另存阵营副本。government/control 两个必要国家 Component 只声明 String identifier/Boolean ai，均 required 且无默认值；没有伪造正式政府、AI 模式或阵营初值，没有接入完整政治/外交机制。已批准的 dissent Effect 增量也接入通用布局，Trigger 的 dissent 比较规则仍待确认。
- Typed Relation Scope 原来没有验证遍历起点是否匹配该方向要求的端点类型，错把 country 当 province 可空匹配掩盖错误。补通用 Resolver 校验，并将 Native Scope 的关系步骤 Source Span 指向实际 Event 块，不增加游戏分支。错误类型拒绝为 Source Map 诊断；控制集合为空按声明的 Exists 为 NoMatch，来源/受体缺失为 Missing，不被 NOT 翻转成授权。
- 现有 Native Event Session 夹具增添明确的来源 CHI、受体 CHC、省份 630、阵营 axis；JAP 是事件主体/控制国，CHI 是省份所有国，CHC 是核心国，三种事实故意不同。通过现有探针检查 owns/core/controls 不混同、阵营/政府/AI 读取、FROM/THIS 嵌套与返回当前帧、controller 与所有者区分、角色缺失/错类型/超基数、ROOT 与标量 FROM 不被当成支持。删除控制/阵营关系后查询立即变化，Save/Load 后恢复，不维护第二份真相。
- 暂存事务覆盖主体、来源、受体分开执行：dissent 从 10/20/30 依有序主体与选项 Effect 达到 23/26/39，嵌套 THIS 后恢复来源帧；来源缺失导致整笔拒绝、前置主体写入不泄漏。复用现有绑定与事务入口，未给真实原文补身份或放宽资格；coup_by/relation/alliance_with 等业务和标量 Reference 仍严格未定义。
- 必要原生合同与夹具包继续严格摘要校验：country_contracts 为 `5ace6726f92bd109bafa9df52930b495785a3cfd8bb7efee2df802d8a2596e17`，diplomacy_contracts 为 `d7ac00519e31c621f0605e32cfaa0262d38b704051be0a1c4118ad8417919404`，fixture 为 `2f31b43853035dcc1f670753810c974a208e24f6680cf1742857cd8c1287e6e4`。新外交合同包使用独立 diplomacy_contracts.dpackage 名，避免与零挂载前缀下的 map packages/contracts.dpackage 覆盖。夹具关系定义放入正常 relations/definitions 发现路径；不更改目录加载/摘要策略。
- 用户调整验证节奏之前已完成 Debug 构建及现存 Native Event Session 执行；字段审查结果 Trigger **184/910**、严格选项 **3/1895**、独立 Effect 正文 **148/1895**（133 空、15 非空）。未把字段接受等价为完整 Event 可执行。143 行词条对照新增后续确认列，保留 owns 原词条核心表述的原文证据，并以用户后续规则优先；剩余 20 个标量及 check_variable 契约未确认，不再重复询问已确认项。

用户现明确要求：**探针验证时机听用户安排，不要每个业务分支自行运行**。收到指示时本轮运行的探针已结束，无后台探针；此后没有继续启动探针、CTest 或集中运行验证，仅完成内容声明、Source Map 及文档静态收尾。旧 §4.33 的 9/9 属于前一版本，本轮尚无新的集中回归/全量绿色结论；不会沿用旧结果冒充当前基线。保留既有测试代码供用户指定时集中使用，不新增逐业务探针。GUI、地图、Event 正文、CSV、根目录词条均未改动，未提交工作树。

### 4.35 2026-10-13：按补齐清单与效果词条接入旗标、变量及 Scope 类型约束

用户已填写根目录 Trigger 清单并新增效果词条，后续确认 dissent 读当前 Scope 国家，变量按当前 Scope 归属、允许一位小数、未赋值条件为假；change_variable 遇未定义键以 0 初始化。S04 党派机制暂不接入。本轮不改词条原文或用户填写的定义，只在清单 §7 追加接线状态、后续确认及仍含糊的规则。

- 通用 Event 声明 has_country_flag、has_province_flag、has_global_flag、dissent、check_variable；Effect 声明国家旗标设置／移除、省份旗标设置、全局旗标设置／移除、set_variable、change_variable、government。旗标存储复用当前主体的 dillen.script.flags，新增 dillen.script.variables 仅声明 required Object 字段，无伪造具名变量或正式历史初值。global 操作需要显式 world 角色；追加在已有行为角色之后，保留原角色序号。
- Native 参数不再只接受根标量：argument_field/value_field/value_type 声明复合操作数，缺字段、重复、裸项、未知参数和类型错误严格给出 Source Map。键值不随运算符匹配规则大小写折叠。decimal_places 显式限制可表示的小数位，不四舍五入；尾随零、科学计数法及前导正号按数值处理，数值解析不依赖系统 locale。
- 类型化 ObjectGet 复用已有表达式图与求值器，缺键默认 Missing，类型错误 Fault；可声明同类型默认表达式，仅缺键时求值。check_variable 下降为有序 contains AND get 比较，缺键 NoMatch 而非零；change_variable 下降为 get（内容声明 fallback=0）＋Add＋ObjectSet＋SetComponentField。已有值不重置，后续同笔 Effect 读取暂存新值，异常不部分提交。整个 Object／主体状态缺失仍严格诊断，未隐式装配 Component。
- 新的 scope_type 通过通用 required_entity_type 进入 Semantic Scope；静态未知／不同类型拒绝解析，运行时核对真实 Entity 身份，错误类型不会变成空集合。沿当前国家／省份约束旗标归属，related_field 的叶约束作用于到达端点；不把国家或游戏关键字写入 Kernel，未改正常关系真相源。
- 通用 dissent Predicate 的 `=` 为 ge，专用舰队布局也同步该确认规则；Effect 增量和 GUI 玩家模板选择保持各自语义。government Effect 赋值当前国家的既有 identifier 字段，不发明政府枚举或政治更新机制。
- 严格包摘要保持开启。按既有 SHA-256 路径／长度／原始字节 framing 维护 script_contracts 为 `a8cf41d22dddebd89276b1117da1670438d641dbf7ab723248e6f7538533f1bd`，fleet_events 为 `5a3cede9993adbf953da90b2911f5061f85c111adc84da5cc393fdf57bbd43ad`。没有运行探针来获取摘要，没有转写原 Event 的编码或换行。
- 在既有 native_semantic_binding_probe 和 semantic_object_probe 补充声明、Source Map、参数错误、精度、缺键判假、显式默认／错型拒绝、Scope 类型及同笔增量暂存用例；没有新增逐业务探针。**未构建，未运行任何探针、CTest、窗口测试或全量统计**；不沿用 9/9 或 184/910 宣称当前绿色。所有新用例等待用户指定验证时机。

仍需继续的实际缺口：旗标／变量权威主体装配及 history 初始化、国家／省份／全量地区具名 Scope、关系与 Reference 参数、战斗派生状态、Modifier 时钟及随机／AI 调度。land_fort 主体、无战斗时忽略触发、random_list 总和、建筑超限、缺省 duration、vassal 方向及未收录移除／拼写列入清单 §7，未通过猜测或空操作接入。GUI、地图、CSV、原 Event 正文和当前窗口均未动，工作树未提交。

### 4.36 2026-10-13：确认省份要塞与归一化权重，随机分支纳入原子事务

用户确认 land_fort 为当前省份 Scope 的要塞等级，random_list 按总权重归一化，并采用显式持久化 RNG 流、选择与分支同笔事务、失败不消耗流、缺失流严格报错的契约。根目录词条原文保持不动；待定义清单保留历史填写记录，追加后续确认并将这两项标为已确认／接线，不继续重复索要定义。

- land_fort 读取新增原生 dillen.map.buildings 的 levels Object，通过通用 member_key 固定成员比较及已有省份 Scope 类型断言实现 `=` 大于等于。缺键为 NoMatch，不用国家聚合或伪造 level=0；缺少完整状态仍传播诊断。required 容器无默认初值，未偷接建筑增级／截断规则或历史导入，未更动地图渲染／几何事实源。
- Native 新增通用 effect_choice 角色，由 `.dsource` 声明 RNG 流与 integer 权重类型。任意正总和按权重归一化，重复权重保留独立顺序分支，零权重不可选；空列表、全零、负权重、非整数字面权重、错误块及总和溢出严格拒绝。每个分支仍经同一 Effect 绑定器，嵌套选择可组合，零权重也不绕过未知业务检查。当前通用 Event 显式声明流 dillen.events.effects，不依据 Event ID 或国家推断随机源，不隐式创建／设定种子。
- Kernel 仅增加通用 Effect Block 的 selectionStream／weights；Authoring 同时可显式书写 rng_stream／weights／子块。维度、总和及与直接 effects／sequence 的互斥在解析／冻结路径校验，依赖闭包照常遍历所有子块。没有 random_list／land_fort 游戏词条或国别判断进入 Kernel。
- Runtime 使用有预算限制的拒绝采样消除取模偏差，只执行一个正权重分支。必要时多次取样的计数与预算均被记录；先在暂存世界推进流，再运行选中分支，保证嵌套／连续抽样不重读旧计数。分支失败、计数溢出或预算耗尽不提交任何前序效果／RNG 变化。普通 Algorithm 的命令批也用局部未提交 RNG 变更记录，使显式创建／推进及后续选择、随机谓词看到同批新状态；这不是新的持久化事实源。
- 复用既有 RNG seed／drawCount 存档和 WorldCommand 事务，不改变存档编码，也不宣称已实现交互选择的语义级 Save/Replay。错误保留本次原生分支／选择 Source Map。
- map/contracts 内容摘要静态维护为 `aeb353108d0f6575fc31b24d37234a9b4f4f52d08b69f1c36722855287e54c47`，原摘要 framing 对照一致，严格摘要校验没有关闭。未改任何原 Event／CSV／纹理文件的编码或换行。
- 已有 native_semantic_binding_probe 增加省份固定成员、超过 100 的总权重、零权重、嵌套、Source Map 及非法输入；semantic_object_probe 增加显式流、按权重选中、零权重不选、缺流、失败回滚、预算／计数溢出；semantic_scope_effect_probe 增加普通 Algorithm 同批创建流与连续选择计数一致性。未新增逐业务探针，**没有构建、运行探针、CTest 或窗口测试**，不更新历史 184/910 等统计，不宣称当前绿色。

仍缺权威建筑状态装配／历史初始化及场景种子／流创建；具名省份 Scope、其他随机块、动态 AI 权重、建筑增级上限、战斗派生状态与交互语义重放不在此次确认中，继续严格区分“已有定义”“已接线”“数据可用”“已运行验收”。GUI、地图外观、当前窗口和用户其他工作保持不动，未提交。

### 4.37 2026-10-13：纠正已定义／待实现分类，按任职关系接入人物条件

用户指出国家标识、省份 ID、具名地区、owned/neighbor 集合、Modifier 与人物规则早已写明。重新逐项核对 T10—T12、S01—S03、S05—S07，确认这些不是新的定义请求；前述状态说明没有明确区分已定义与未接线，且清单顶部仍保留旧“请补定义／尚未普遍接线”描述，造成误导。

- 纠正清单日期、历史计数、填写提示及小节标题，保留用户原始答复与问题来源；新增“已定义项目的实现责任”说明。完整地区列表包括 #SF-Editing、去重／重叠规则、owned 包含控制、province 邻接含海及跨海、country 邻接依控制权排除海、Modifier 过期／未初始化／缺失判假、人物稳定 ID 与任职关系，都直接作为实现输入，不再次向用户索要。
- 本次先接入 head_of_state/head_of_government 两个人物条件，复用通用 related_field 和类型化 Scope，分别沿当前国家到当前任职人物的关系比较 dillen.person.identity.source_id。数字不是内部 Entity ID，关系不存在为 NoMatch；两种职位不混同，不以姓名或人物存在代替任职，不保存额外的国家任职者编号缓存。
- 必要原生合同增加两种 country→person 关系和 required Integer source_id 身份字段，无默认人物、编号或正式任职初值。country_contracts 摘要静态维护为 `1a3c3afff5751ec026fa9c81a776e0f0132ccf9a31ae2c2e5616962eedcc9830`，script_contracts 为 `061e7a3f53ace3412304a9b7c53ccebd62feecf9616d219cb9d7ba0a442288db`，旧摘要 framing 对照一致，严格摘要校验保持开启。
- 既有 native_semantic_binding_probe 增加职位关系区分、人物类型／原文 ID 比较及 Source Map 用例；没有新增探针、构建、运行验证或覆盖率统计，也没有修改 Kernel／Runtime。人物身份和任职的权威加载尚未完成，不把声明绑定当完整运行验收。

国家／省份／地区及 owned/neighbor Scope、Modifier 查询仍待实现，应直接按已给清单推进，不能标作待用户定义。真正空白／明确暂缓及新增 Effect 的未给出细节单独处理。GUI、地图、CSV、原 Event 文本、原词条及当前窗口保持不动，未提交。

### 4.38 2026-10-13：先接原生静态定义，封存新增事件接线

用户确认先建立基础定义和历史世界状态，Event/Decision 新增业务接线暂时封存，保留既有成果。本轮只推进静态资料，未改地图、GUI、CSV、Event/Decision 文本或历史文件，也未提交。

- 新增通用 native_definition_binding：`.dsource` 描述取项路径、键身份、父键引用、源序号及字段来源，使用现有递归 Static Schema 读取 Object/List 并产出相同的 Static Definition draft。沿既有合成、类型检查、引用冻结和 Runtime Catalog 管线登记；未知字段／类型不符／结构不完整继续来源诊断。没有业务关键词、国家常量或新领域 opcode 进入 Kernel。
- common/static_contracts 声明建筑、意识形态组／成员、政府、职位、国家注册与部长 Schema；common/static_content 的两份 `.dsource` 直接读取原文件，不制作第二份源内容。建筑声明11项、意识形态3组10项、政府20项、职位10项、国家注册142项为静态文本盘点，**不是本轮运行覆盖率**。国家源文件133份，共享路径不合并国家身份；未注册的 EFgovernment.txt 不自动加入。
- 用户确认人物重复覆盖，同记录字段／同文件重复记录采用后项；跨文件整条人物 Definition 按 countries.txt 的显式注册顺序由后文件替换，非字段递归合并。共享文件以首次引用确定顺序，只加载一次。实现与扫描先后无关，顺序源缺失／文件未列入／同优先级歧义拒绝，记录获胜原文 Source Map。
- 新增显式 UTF-8/GBK 语法视图，GBK 在词法分析前转换，避免尾字节 0x5c 被当转义；所有 token、AST、诊断映射回原始字节偏移和行列，含 CR/CRLF。原文件编码、换行和指纹不改写。GBK 当前使用 Windows 转码，其他平台明确拒绝，不猜编码。
- Root Ruleset 可显式 all 选择静态定义；仅在 Package Lock 确定后展开被锁定包的具体身份，再冻结最终 Ruleset。Extension 不得借 all 绕过增项策略。Kernel 数据结构和旧指纹算法未改，未选择 all 的闭包保持显式选择。
- 本轮源包新增严格内容摘要：static_contracts 为 5497ef38a53c65f9fc01c32bad52d33dbbfddf34ff3c66f8a026ed70b22ec2d0（7源），common.static_content 为 3f4699924aa23909db035c2b18a5fcacb8f9bdacfdc5b38d679078c77dc332e8（141源）；既有包摘要未改。新静态夹具摘要为 15f576e85c3e4fe5803b9d3ef7e8283a60856e76d6f35091d9c560f0b32a8937。
- 既有 static_definition_table_authoring_probe 增加多布局、国家共享路径／独立身份、字段后项、与目录顺序相反的文件覆盖、结构化类型和错误诊断；native_source_layout_probe 增加显式编码和 GBK 转义尾字节／原文定位用例。**没有新建逐业务探针，没有构建、运行探针、CTest、窗口或覆盖率审计**，不引用旧绿色结论。

仍需分开处理：完整国家静态 profile（颜色、命名池、编制模板等）、军事人物／履历、独立政党、资源声明及完整历史初始化。部长日期只保留文本，不决定可用／任职；职位特质只保留标识，不自动施加 modifier。minister_types.txt 中重复 decay 的合并／覆盖规则已向用户询问，未猜测。加载根、include 过滤与 all 选择说明见 NATIVE_SOURCE_LAYOUT.md 的 Native static Definitions。

### 4.39 2026-10-14：保留重复 decay，接入部长特质静态参数

用户明确 decay 是数据加成／减成声明，不得按重复字段覆盖，不同内层科技键的多个块必须全部保留。此规则不撤销人物重复项覆盖：人物身份、职位字段的既有覆盖策略保持原样。

- 原生静态字段增加通用 repeat = collect，仅适用于显式 field 来源与 List Schema。每个原文块按元素 Schema 读取，顺序追加到列表，字段级策略优先于该记录的 reject／last。单块也作为单元素列表；缺失可选字段不凭空生成容器。没有在 Parser 以 decay 拼写分支，也没有修改 Kernel／Runtime。
- common 内容声明 minister_types.txt 的独立静态 Definition 类型，源键、42种已出现的数值参数与 decay 列表由原生 Schema 描述。decay 元素为科技键→Decimal 的对象，目前声明25个原文科技键。88个特质块是静态文本盘点数量，不是运行验收覆盖率；新科技键或参数未声明仍来源诊断，未追加通配硬编码。
- 不合并、不覆盖、不去重、不求和：不同科技及正负值完整保存，同科技跨块也原序保留数据；同科技项最终如何组合仍不能由导入器暗定。该步只读取静态参数，尚未计算世界中的 modifier、生效时间或实际科研数值，也未改变部长职位特质的标识存储。
- 既有 static_definition_table_authoring_probe 及其夹具增加不同键／正负值／同键跨块、单块、覆盖策略隔离、reject／last 下收集仍成立、未知科技键／非法数值／非对象等用例。**未构建、未运行任何探针、CTest 或窗口**，验证时机继续听用户安排。
- 按原 framing 静态维护摘要：common.static_contracts 为 c10feb09da8a9813cfe4e1000c28034cbe89f0ea876ef4015806a5acc8224ebf（8源），common.static_content 为 c22c1b8ba798dd17b3e6cf9f1d5aa1574f189010b35cfc517ccb816f3b3707c1（142源），静态夹具为 414a3e5bf021db389d6e7adf1623721417f57f3ca47390d3cd25a1d9c745f8f2（7源）。原 minister_types.txt、人物文本的字节／编码／换行未动，严格摘要检查保持开启。

§4.38 关于 decay 等待确认的描述是2026-10-13快照，本节与工程备忘录是其最新状态。其他静态／历史缺口仍按既定顺序推进；Event/Decision 新增接线保持封存，未提交。

### 4.40 2026-10-14：国家共享资料与历史关系初始化切片

- 通用 Definition 布局增加 document_from/value 与 document_field，跟随国家注册中的共享原路径读取完整已声明元数据；拒绝绝对路径、父级越界、缺失／不完整文档及跨源包引用。国家 tag 仍决定唯一身份，不按共享路径合并。未知元数据继续原文来源诊断，原 common 文本字节未改。
- List<Object> 的 entry_key_field／entry_value_field 保留具名模板及命名池的原序、重复键与重复成员；Schema 约束颜色为三个 0—255 整数。graphical_culture、major、duration、last_election 仅为原生数据，不暗中实现政治或选举机制。
- 历史身份支持声明的文件名 unsigned_integer 与 String／Integer Component 字段，数字省份 ID 不是内部 EntityId；国家标识查找的 ASCII 大小写规则由布局显式启用。批量共享类型化索引，零匹配／多匹配严格报错。
- 通用 relation 布局声明方向、set/add/remove、远端类型与身份字段；国家首都、省份归属／控制／核心沿既有 Relation Schema 下降，无领域 opcode 进入 Kernel。所有权不等于控制权；重复加核心为集合幂等，未补外交、战争、部队等机制。
- empty／catalog 为必填的关系基线，原生历史采用 empty 重建声明范围，避免旧固定1936场景关系污染其他日期。未映射关系保留；结果对编译初始世界生成稳定移除／新增差量，并与字段写入同笔事务。跨文件关系范围重叠、类型错误、未知身份或非法值拒绝，失败不返回部分命令。该入口仅用于启动，不能当运行中重载 API。
- 用户确认 government_in_exile 是流亡政府标识；目前保留语法，尚未附着权威状态 Component，更未实现国家存续机制。dissent、energy 等未给出的基本数据不填默认值。政党／意识形态行为留最后；完整历史 Entity 装配与地图启动配置切换仍未完成，不能写成全量历史验收。
- 既有 static_definition_table_authoring_probe 和 native_state_binding_probe 补充共享文档元数据、重复命名池、数字身份、不同日期、所有／控制关系分离、核心移除、旧基线清除、原子启动事务、扫描反序稳定性及错误拒绝用例。**未构建、未运行探针／CTest／窗口**，不宣称绿色；测试时机继续听用户安排。
- 静态维护严格摘要：common.static_contracts 为 ac022cf670a5de5021178bef7f06f66fbbb23b78af39efc82b35bb0cd15d63cb（8源）；common.static_content 为 47d420ce66f4e0c74a46c390ff46497ad5c34b4a56219a66f400eefcf9b36827（142源）；静态夹具为 260e7802a1a1a88355a0c5c3f5a57c8e4fa09768713862272ba8725e6b0feb7e（7源）。未改原生历史／common 原文或当前地图／GUI，未提交。

用户询问旧 Demo 无用则删除。静态引用检查显示 demo/dillen_demo_1_0 仍由 dillen_demo_1_0_probe 和 control_tree_probe 使用；demo/event_test 仍是当前 Event 测试程序的内容／控件来源；country/hoi3_1936 仍由 political_viewer 和 map_mode_debug 加载。上述目录不是无用文件，本轮不删除；后续实际依赖替换并验收后再清理，不能删目录并顺手删回归测试来掩盖依赖。

### 4.41 2026-10-14：原生国家装配、历史启动入口与固定快照清理

- 用户确认登记但当前无领土／无流亡标识的国家保留实体、标非活跃，参与国家条件判假。补齐通用 Static-backed Entity table：明确源包／类型／版本／身份字段，沿现有 Static 合成与引用冻结后生成同一 EntityDefinition，再校验／冻结。按显式 String 类别筛选国家／叛军，RGB 列表按声明 packed_bits 转为既有颜色字段；共享文件不合并身份，缺失值不由绑定器猜造。
- 原生 country/native 与 history 包建立新的 dillen.native_world_root。身份及颜色从 common 原文生成，归属／控制／核心／首都及流亡标识按指定日期初始化；保持 Scope 的国家／省份身份类型化索引共用，避免每份文件重新扫描所有 Entity。未给出的 dissent／energy 等数据不装默认值，其他历史字段仍保留有序 CST／timeline，未冒充完整游戏业务执行。
- 初始世界程序由 Root Ruleset 显式声明，复用已冻结 ContextProgram／Effect，不在 Kernel 增加国家 opcode。历史事务之后按稳定 Entity ID 调用，无日期、类型不匹配、非默认选项、环境角色缺失或执行失败拒绝并丢弃暂存会话。原生 lifecycle 程序只计算“拥有省份或流亡标识”为活跃；当前不提供国家存续机制、运行中自动重算或所有权更新钩子，后续领域写入须维护该状态。
- 通用 subject guard 位于整个条件树之外，避免 inactive 被 NOT 翻成真；predicate guard 和 scope filter 复用同一 Semantic IR 布尔比较。现有 Event/Decision 条件布局、FROM／THIS／controller 条件 Scope 接入 active 门禁。无 Trigger 的显式调用仍按原先确认的特例接受，没有偷偷加主体条件；空量词 Scope 的成员条件为 literal true，但空 AND／OR Trigger 仍来源诊断。
- 用户允许只拆连写赋值、不改值：修复35份省份文件的38处连写行，包含 CR-only 文本，仍使用原编码；另获准移除 Kotka 文件一处孤立右括号。未批量改写其他源文本编码／换行，也未改变已有数值或日期。省份资料静态编码检查为10639份 ASCII、2份 GBK；布局显式采用 GBK。国家历史102份均 ASCII，显式采用 UTF-8。
- ALG/MAD/MOR/TUN/LBY 补最小国家登记，profile 暂空，不编造颜色、人物或政治资料；颜色缺失沿既有内容 Schema 的 completion，不由解析器生成默认数值。FLL/RCM 按用户确认只登记叛军，与既有 REB 共用静态资料但身份独立。原生 actor_class 将其与国家实体分离；两份叛军历史只结构保留，不套用国家历史初始化。国家历史当前100条国家 timeline＋2份延期叛军文本，不沿用旧102条国家 timeline 的断言。
- 静态人物盘点发现 YUE 使用87010／87011、MID 使用804006，未找到对应记录，已询问补齐／修订；不创建占位人物、不接空任职关系。军事人物、其他任职和更多历史状态仍按既定顺序推进，政党／意识形态最后。
- political_viewer、map_mode_debug、既有 map_mode_probe 统一采用原生历史加载配置，可在窗口入口指定年月日；不改 GPU／CPU 绘制、共享几何、界面布局或政治 Presentation 资源。country/hoi3_1936 的7份固定国家／关系场景文件已删除（34252行），确认无源代码运行引用后清理空目录。demo1.0、Event Demo 及其他仍使用的夹具保留；未删 CTest 门禁、未削减条件断言来掩盖问题。
- 既有静态 Definition、历史会话及 Event 会话探针补充装配／RGB／共享身份、显式日期、初始化程序、非活跃条件与 NOT、无 Trigger 调用特例的用例；原国家 timeline 用例适配明确延期的叛军文本。**未构建、未运行探针／CTest／窗口**；只有静态源审查、包摘要维护与 diff-check，不宣称当前绿色，也不能把入口迁移写成已运行验证。
- 严格摘要：common.static_contracts 62b273da1159cc2207600b7105037e81e0186d4edbbecd80aa8254dbf794cd78（8源）；common.static_content 19653eb30424691ec20d6e06e5b415a548db4cd6639be3479e2973c4f8f13592（147源）；country.contracts f564470311dd62a0ca124dbc059403d09f3a56b9e35eab0d2383e57cddb6d38c（12源）；country.native 7ad9c15d32a6cdcec65e9ab2215efdb1f624ce34fa0d95b4593b825f8a76ef38（5源）；history.native 233ddd087ce5bb9daec50f92fa02a18ed75651482ae069b92c638116bda82e27（10745源）。静态夹具／Event 夹具／Event Demo／两份特定事件包摘要同步更新，严格校验未关掉。

§4.40 的“旧快照仍被窗口引用／流亡字段仅保留语法”属于先前快照，本节与工程主备忘录替代其当前状态。现有用户修改保持，不回退、不提交；三个缺失人物记录及更完整的历史机制不能凭猜测收尾。

### 4.42 2026-10-15：指定日期权威世界的建筑、基础数值、任职与初始化溯源

- 用户确认省份资源／人力／领导力是省份基础值，国家历史资源是初始存量；只装载显式数值，缺失保持缺失。十一类建筑缺失等级为 0，显式等级原样载入，不套建造上限。未引入任何产出、汇总、征募、转移公式。逆向成果只作为修改版参考程序实现事实的权威证据，不成为 Dillen 同名业务的行为规范；本轮未启动 REA、未修改 hoi3／hoi3_code 或既有 .gitignore。
- 通用历史布局增加 member／member_kind，多个标量写同一 Object 的不同成员时共享累计值，不覆盖兄弟成员；整字段与成员混用、重复成员、类型错误及跨文档同字段写入拒绝。源日期仍为用户确认的正整数三元组，不引入日历。既有 Object 递归合并、List 追加语义不变。
- Root 可声明 initial_entity_components，按显式源包和 Entity 类型在冻结前附着 Schema 默认值；缺 Schema、重复／已有 Component、无匹配或源包不在选中闭包时拒绝。国家表附着 stockpiles 与 initialization；省份由原生 Root 附着 buildings、base_values、initialization，不改共享 map/world 几何表，也不使其他 Root 隐式获得这些状态。
- 原生布局声明八项国家存量、六项省份基础值、十一类建筑，以及十类部长任职；静态部长 Definition 通过已有 Entity table 生成稳定人物身份。所有权与控制权仍为分离关系，不用一个推导另一个。原生任职显式 missing_target = report：目标未登记时保留来源及目标标识、产生 warning、清空该次 set 的旧任职；不建空壳人物。其他身份错误仍严格失败，历史事务失败不发布部分世界。已知缺失 87010／87011／804006 仍须用户补资料或修订。
- provenance_component／provenance_field 指向普通 Object 字段，记录 as_of、虚拟路径、source_id、原文摘要、字段最终状态、映射目标和每次赋值原文 Span。区分 applied／identity／missing／unbound／unresolved／catalog_baseline／empty_baseline；跨文档共享同一来源字段也按单写者拒绝。来源记录属于初始化，不冒充运行中每次修改的审计日志。复用 Save v7 的 Object 表示，未改 Kernel／World／Runtime／Persistence 格式或 ABI；内容摘要变化仍受既有存档身份校验约束。
- 新增无图形 dillen_native_world 应用，显式指定内容路径和日期，关闭 Presentation 仍使用同一原生配置；country／province／person 查看组件和双向关系，coverage 列出缺失／未解析／未绑定／无历史清单，save／load 复用既有 CLI。加载后 coverage 从恢复的权威 Component 读取，避免显示上次启动日期的旧报告；异常来源对象按 invalid_provenance 报告，不用不受检的 variant 读取导致退出。
- 既有 native_state_binding_probe、native_state_session_probe 和静态 Definition 夹具集中补成员保留、整数拒绝小数、缺失目标策略、所有／控制分离、Root 附着、来源／缺失状态与不同启动日期保存重载后再保存字节相同用例。未为每项业务另加探针。**未构建、未运行任何探针／CTest／窗口**，验证时机继续由用户决定；仅静态审阅、摘要重算及 diff-check，不能宣称通过回归。
- 严格包摘要同步更新：map.contracts 为 65a010a2990cb3346e23578dc11f5749922d98af22a0f1855dbc2aeb8c875257（5源）；script.contracts 为 21a40e453ad91677c61a2f922e0e97dcf5ee613a7c22fa67964056d6a31ece55（4源）；country.contracts 为 688a42532740cc9815491d890849d3951ab5e0eebed7e01f36ec37cd23b4687f（21源）；country.native 为 21033dc5c93bd1640596febbae71f606cbf50aea002745454a001c58d8628b5a（6源）；history.native 为 2c2b995f76de1d8d3e3d9ea14f3e702946332f5400730152b9a2e517c72abb50（10745源）。静态／历史会话夹具摘要同步，map/world 摘要保持原值；未关闭严格校验，未提交。

后续按用户安排集中验收本切片，再根据 coverage 补缺失原生资料与独立机制声明。政党／意识形态、军事人物、战争／外交／部队等未绑定历史块、active 的运行期维护均不因本次初始化接入而被宣称完成。

### 4.43 2026-10-15：真实原生世界启动、保存重载与交互桌面验收

用户授权构建测试并要求给出窗口；另批准十份国家资料的最小文法修正。没有启动逆向工具、改动 hoi3_code、修改用户已有 .gitignore 或提交工作树。以下结果替代 §4.40—§4.42 的“尚未运行”状态，不扩展为全部历史业务或全仓测试通过。

- 构建首先发现 static_entity_binding.hpp／initial_world_program.hpp 使用 SourceSpan 却缺少直接头文件依赖，补入 source_buffer.hpp。Release 构建原生世界 CLI、政治地图及本轮八项现有探针成功；没有改 Kernel／World／Runtime／Persistence 或地图渲染实现。
- 用户批准后逐文件补齐 Jordan、Liberia、Luxemburg、Mengkukuo、Oman、People's Republic of Korea、Saudi Arabia、Vichy France、west_tujuesatan、xianjiang Clique 的缺失右括号；后两份 Ministers 按批准改为 ministers。八份在具体未闭合块末端补一个右括号，后两份补最终右括号；保留原 GBK 字节、CRLF、字段和值，不做批量编码转换。前八份各增加 4 字节，后两份各增加 5 字节，非 ASCII 字节未变。源文本受 -text 属性保护，diff-check 使用 core.whitespace=cr-at-eol，不为消除 CR 提示改写原文件。
- 实际国家资料中还有合法的 Ministers 大写块。布局显式为大小写两种块各声明同一人物绑定，并从国家资料元数据中排除这两种人物块；没有全局忽略大小写或批量重写其他源文。EFgovernment.txt 未被 countries.txt 登记，单独声明为 GBK document-only，仅保留原文，不推断国家 tag、不创建未登记身份。
- 原生启动挂载共享 map/world 时仍需解析既有生产 Definition 的 Schema／Algorithm，故显式挂载 production/map_world；现有地图调试面板亦要求相应 Definition／Capability，原生 Root 显式冻结这些声明。没有选择生产 Spawn，也没有为通过窗口验证关闭 Presentation 的严格绑定；真实世界机制实例仍为 0。这只是共享地图内容／面板的依赖，不代表生产业务完成。初始化布局补上既有 if／limit 通用操作符声明，使 lifecycle 程序可以正常绑定，没有新增领域 opcode。
- 在既有集中探针之外新增一个真实内容集成测试 native_world_startup.cmake：指定 1936.1.1，读取当前 Dillen-Game，查询 USA、4530、6001 与 unresolved，保存、重载、再保存；启动／命令失败、意外机制实例或保存字节不一致均失败。CLI 另增加加载进度及交互 world> 提示，命令文件模式不增加提示。
- 最新 Release 定向 CTest **9/9 通过，55.70 秒**：native_world_startup、architecture_guard_probe、native_source_layout_probe、native_state_timeline_probe、native_state_binding_probe、native_state_session_probe、structured_component_authoring_probe、static_definition_table_authoring_probe、persistence_replay_probe。没有运行全量 CTest；不沿用旧全仓通过数字。
- 最新真实启动为 20570 个实体、63569 个 Component、76647 条 Relation、0 个机制实例，tick=0、revision=92。保存和重载后再保存均为 54578007 字节，SHA-256 同为 `5963b42296530d7f28f0f669c0844d064cb352ffa9fe9a98db480ba82b3f965d`。日志及两个存档位于 `Project-Dillen/build-render/tests/native_world_startup/`，定向测试汇总为 `Project-Dillen/build-render/native-world-acceptance.log`。存档摘要仅对应当前内容与规则集，不作为永久业务断言。
- 当前日期 coverage 为 applied=48177、catalog_baseline=104466、empty_baseline=10809、missing=61975、no_history=3592、unbound=8526、unresolved=34；这些是初始化条目状态，不是缺失文件数量。34 项任职引用涉及 14 个缺失人物 ID：3000029、52004、513010、513009、87010、87011、87012、87013、87014、87015、87016、60001、804006、501004。替代此前只找到三个身份的静态盘点；没有造人或默补任职。SOV 历史 597:30 的未赋值条目仍保留来源 warning，未猜测修复。
- 初次普通启动创建了隔离桌面的窗口句柄，用户实际看不到；仅检查句柄不足以证明已给出窗口。关闭本轮自己启动的隔离测试进程，改在用户交互桌面显式以 Normal 模式打开，恢复并置前地图，按实际 DPI 截图确认政治地球与小地图均显示。可见窗口标题为 `Project Dillen -- the world in 1936` 和 `Dillen Native World - 1936.1.1`；截图为 `Project-Dillen/build-render/native-world-map-visible.png`。地图与控制台使用同一 Root／内容／日期，但为独立会话，不宣传为互相实时同步，也没有把独立终端说成地图内的 ~ 控制台。
- 最终严格摘要：common.static_content 为 `705353c27acf76bdc46b701acb05c3d96fe2893f4a80b166c00882eb64b9ab2e`（148 源），country.native 为 `77c8b30d072798af11b032c7ff0b50a99c39d053f286d6afce557bd65d7c5a2c`；其余本轮未再修改的包沿用 §4.42 的摘要。未关闭摘要校验。

下一步仍按 coverage 补齐原生资料与用户明确的机制契约。资源公式、政党／意识形态、军事人物、战争／外交／部队和 active 的运行期维护没有由本次启动测试自动完成；Event/Decision 新接线保持封存。

### 4.44 2026-10-15：主世界资料引用、历史旗标与类型化历史引用增量

用户再次明确：首要任务是权威主世界、国家资料、历史和基本数据接线，完成后才恢复 Event/Decision 等交互业务。主备忘录 §4.6 已置顶该目标及逐轮进度汇报规则。本节是主世界增量，不是“引用和嵌套实例装配全部完成”的验收。

- 静态生成 Entity 支持 `source_definition = yes`，将来源 Static Definition 作为类型化 Reference 写入声明的 Component；与字段复制、位打包及缺失省略互斥，检查目标类型，保持同文件中不同国家身份独立。原生国家及已有部长实体附着 `dillen.source.static_profile`，可访问已装载的名称、图形文化、命名池、编制模板、人物姓名／头像／资料等，不复制第二套可写静态数据。新增通用 CLI `show static <id>`；country/person 查询跟随直接静态引用，缺字段显示 `<missing>`。
- 历史字段增加通用 `set_member`／`erase_member`：历史标量提供 Object 键名，set 使用内容声明的类型化常量，erase 删除键，大小写保留；同日源顺序及日期排序沿用既有规则，重复操作幂等、保留兄弟成员、来源及原子性。不同源字段可以共享该动态目标，但不与同目标的整体／固定成员赋值混用；跨文件同字段仍冲突。原生国家／省份的 set/clr 旗标字段接入已有 script.flags Component，空容器由内容 Schema 显式声明，不初始化任何变量或缺失资源，不借 Event 执行历史。
- 历史 Reference 字段及具名 Object 成员可显式声明 Entity 或 Static Definition 目标。Entity 复用现有 String／Integer 身份索引及可选大小写规则；Static Definition 用声明类型／前缀解析选中目录中的身份。缺目标、歧义、错型或块值严格拒绝整批初始化，保存的是类型化 Reference 而不是待运行期猜测的字符串。引用类型及原始身份补入已有初始化来源记录。任意嵌套 Object/List 内的引用包装、Definition/Spawn 结构化初值和历史嵌套实例装配仍未完成；本批通用历史引用由夹具验收，不冒充真实 OOB 已接通。
- 用户确认 OOB 只选择截止日期最后一次声明，不累加旧文件；实例 ID 按国家＋OOB 文件身份＋层级／同级序号确定性派生，不批量修改原文。重复名称允许并保持实例独立；相同内容与存档恢复须稳定，不承诺编辑或重排 OOB 后跨内容版本 ID 不变。上述规则已写入主备忘录，**当前没有创建部队实例**，也未引入战斗／补给／生产规则。
- 用户授权本批集中构建验收。为不关闭正在使用的旧控制台，在独立 `Project-Dillen/build-world-acceptance` 进行 Release 无图形构建；旧 `build-render` 应用没有冒充已更新。扩展现有历史绑定／会话和静态 Definition 测试，覆盖日期、幂等／清除、大小写、冲突、空键／错型拒绝、Entity 引用歧义、静态引用及其保存重载；没有为每个业务字段新增探针。真实 native_world_startup 增加 CHI 历史旗标与国家／人物静态资料查询断言。
- 最终集中结果为 **12/13 通过，55.41 秒**；真实世界启动用例通过，另有 architecture_guard、native_source_layout、native_state_timeline、native_state_binding、native_state_session、native_event_session、semantic_object、structured_component_authoring、static_definition_table_authoring、persistence_replay、standalone_host 通过。唯一失败为既有 `native_semantic_binding_probe` 的 `CheckNativeIdentityPredicates`：它把 `predicate.children.front()` 当身份条件，但现有 Event 布局与绑定器已经在该位置加入 `dillen.country.lifecycle.active` 门禁。这几个文件本批均未修改，属于旧断言未跟随既有条件树形状更新；没有关闭门禁、削减断言或修改 Event 规则来制造绿色。未跑全量 CTest，不能说全仓绿色。
- 首轮还发现两处本批测试错误并已修正：单主体夹具误启用了要求三个主体的关系基线；真实 CLI 断言漏写已有 `static_definition:` 显示前缀。没有以改变业务输出迎合错误断言。最终实际 1936.1.1 为 20570 实体、84282 Component、76647 Relation、0 机制实例。CHI 的 `attack_commist_chi`、`Xian_war_ShanXi_Commist` 等已进入权威旗标容器；人物 6001 可查询姓名“富兰克林·罗斯福”、头像键 M6001 等静态资料。
- 保存／重载／再保存均为 58312103 字节，SHA-256 同为 `c41ba3ca4416b7fc606928308d5909cfd668d78d547116b430c5e6eb66c70966`。当前 coverage：applied=48179、catalog_baseline=125946、empty_baseline=10809、missing=61975、no_history=3592、unbound=8524、unresolved=34。仍有 §4.43 列出的 14 个缺失人物身份；不造占位人物。coverage 是字段初始化状态，不是已实现业务比例。
- 日志：`Project-Dillen/build-render/world-wiring-configure.log`、`world-wiring-build.log`、`world-wiring-acceptance.log`；真实世界日志和两个存档在 `Project-Dillen/build-world-acceptance/tests/native_world_startup/`。严格摘要：script.contracts 为 `0a4c9754e595e05a07861a042ae0482431da49b4629693ff3ef2a9c41f175280`（5 源），country.native 为 `278b01f003af4aba9cf232bf6294fb0769b9989f842e2a8849ca0b92ecc23187`（6 源），history.native 为 `b7b472ee6948ee0d4eb87439ed6f7cec4e7c0c66efba2fe2a7b558da67c539ce`（10745 源）；两份现有夹具摘要同步。diff-check 通过，Kernel／World／Runtime／Persistence 及地图渲染未修改；本批未再改写原生 txt、未操作逆向会话、未提交。

下一主线为按已确认规则接入选中 OOB 的嵌套装配与引用。全局旗标的显式世界主体路由、尚未绑定历史机制、缺失人物、资源定义／公式和 active 运行期维护仍需分别完成；政党／意识形态行为继续后置。上述未完成项不能因窗口能显示、静态引用可查询或保存字节一致而打勾。

### 4.45 选中 OOB 的声明式嵌套装配与持久化缺口（2026-10-15—16）

- 按用户确认继续权威主世界主线，未恢复 Event/Decision 新业务。用户再次授权本批集中构建验收；发现真实编制缺失／损坏后，明确同意“完整来源装配，其他来源记录未装配并允许启动”，不得视为零部队。
- 新增通用 `.dsource assembly`：选择绑定／字段、目录、节点名、组件、主体／父子关系及节点 state 全由内容声明。复用统一 CST、已有类型化历史字段／关系绑定和 World Transaction；没有新增 OOB／国家／部队 Kernel opcode。历史绑定增加输入视图，嵌套节点直接使用原文节点与 Source Map，不复制一套语法解析器。
- 解决“所有 Entity Definition 都被启动器立即实例化”的约束：通用 Entity Definition／Compiled Definition 增加 `instantiateInitially`（作者形式 `instantiate_initially`），默认 true，World builder 仅跳过 false。候选编制在冻结前登记为 false，按主体身份＋规范化文件身份＋层级／同级序号派生身份，只对截止日期最后选中树发出 CreateEntity。文档根单独标为 manifest，不冒充战斗单位；重复显示名不合并；同日最后赋值获选。全部候选定义不随启动日期改变，因此可从另一启动日期的会话加载原日期存档。
- 原生声明挂载 history/units 的 265 份文本，显式 GBK 解码并还原原字节位置。十类层级块生成节点；保存 name、type 字符串键、historical_model、is_reserve、strength、organisation、experience 的显式值，绑定 location／base 省份引用。归属关系连接国家与节点，parent 关系由子指向父。不隐式继承位置，不把 type 字符串冒充单位类型 Definition，不把军事 leader ID 当作部长 ID。
- `unavailable_source` 默认 error；原生布局按用户决定显式 report。选中缺失／结构损坏来源时，不回退旧文件、不造空军队，国家来源 Object 中的 oob 保存 unresolved、missing_source／invalid_source、文件身份及原引用位置；完整来源保存 assembled、节点数和类型化根引用。上述记录与实例、字段及关系同笔事务，随既有 Savev7 保存；错误类型、严格目标引用失败仍拒绝整个启动。布局本身参与编译，即使没有任何可加载目标文件，也不能静默漏掉选择检查。
- 新增 `native_assembly_session_probe` 作为本批统一装配回归，覆盖重复名称独立实例、父子／归属／显式目标关系、确定性重启、同日选择、跨日期目录一致及存档恢复、缺引用原子失败、缺失来源 report 与默认严格拒绝。真实 native_world_startup 增加 JAP 编制查询、AFG 缺失记录和 USA 损坏来源记录断言；未逐业务字段增加探针。
- 本批集中 **11/11 通过**：native_world_startup、native_assembly_session、native_state_binding、native_state_session、native_source_layout、native_state_timeline、architecture_guard、persistence_replay、standalone_host、static_definition_table_authoring、native_event_session。没有运行全量 CTest；§4.44 的既有 native_semantic_binding 旧树形断言问题仍未处理，不宣称全仓绿色。
- 实际 1936.1.1：73 个国家选择 OOB，28 国装配 2390 节点（含 28 个文档根）；36 个引用缺文件，9 个引用指向损坏来源（共 8 个独立文件，CRH／CTY 同引 cdb_1933）。挂载语料中另核对到共 66 个结构有误的文件，包含非当前日期选中者；完整位置及原因见 `Project-Dillen/NATIVE_WORLD_CONTENT_GAPS.md`，原始诊断不是授权修正文法的替代品。
- 新世界为 **22960 实体、89062 Component、82210 Relation、0 机制实例**。JAP 为 640 节点，含 1 manifest、2 theatre、5 armygroup、5 army、17 corps、80 division、283 regiment、42 navy、115 ship、45 air、45 wing。数字是装配结构，不代表兵力或战斗模拟能力。
- 保存／重载／再保存各 **63528347 字节**，SHA-256 同为 `3eb011c0eccdf756586a9a9ac2cd06ea1821bd0199a5d81b0773c8198208de19`。coverage：applied=55138、assembled=28、catalog_baseline=125946、empty_baseline=14778、missing=72557、no_history=3592、unbound=8627、unresolved=79（34 既有任职缺口＋45 OOB 选择缺口）。仍不是业务实现百分比。
- 在独立 `Project-Dillen/build-world-acceptance` 完成 Release 无图形构建；日志为 `oob-final-build.log`、`oob-final-acceptance.log`，真实内容输出及存档仍在 tests/native_world_startup。原子失败、缺失来源策略曾使首轮真实启动拒绝；未绕过检查，而是在用户确认后由内容显式选择 report。修正本批夹具关系文件误放目录造成的摘要不匹配，以及新增根 Reference 构造的编译错误；未修改业务输出或禁用断言迎合测试。
- 最新严格摘要：country.contracts `310828d67633990de3c06478dcec31eb27283a6b3152f9f98db7c92cfc001c22`（26 源），country.native `870674ca1d5a7be403d021b2e6631acfd802e38683c529c9361ac842374eead6`（6 源），history.native `3df6052ce659059f400dfd9d133c81bd45ed6ddfce3d879a7d71268d0b91a07e`（11011 源），新装配夹具 `083b8543649b18832b1ae26b88bf80a2e82b4307e7a053f7c06da3b2e7239e3e`（11 源）。未关闭摘要校验。
- 新控制台支持 `forces TAG` 查看编制层级统计及来源，仍可 `country TAG`／`coverage unresolved` 查看选择缺口。没有替换正在使用的旧 build-render 应用，没有声称图形窗口已更新。未改地图渲染、原生历史 txt、逆向目录／会话或用户 `.gitignore`，未提交。

下一步仍是权威世界而非 Event 新接线：军事人物静态资料及 leader 引用、单位类型定义引用、用户确认后的缺失／损坏原文处理，以及全局旗标的显式世界主体路由。资源定义、运行公式、其他未绑定历史机制、active 运行期维护和后置政党／意识形态仍未完成。

### 4.46 军事人物记录历史与 OOB 人员引用（2026-10-16）

- 本批仅推进权威主世界。用户确认：军事人物与部长使用独立身份空间，国家取记录 `country`；rank 只按日期初始化明确数值，缺失不补，零不解释为死亡／退役／不合格；不完整文件整份列缺口，原文不修补。重复人物按新增 `history/leaders/load_order.txt` 的显式顺序后文件覆盖，静态资料和历史一同获选。用户授权本批集中构建与验收，不逐业务分支跑探针。
- 通用 Source Layout 的 state 增加 `item_path`、`identity_from_key`、`timeline_field` 及 `record_definition_type`／`record_definition_prefix`。多个记录共用原文 CST，各自保留主体、基线、日期、同日顺序与 Span；用冻结静态 Definition 的文件／行／列选取获胜历史，不把被覆盖记录的未来数据混进新资料。Host 向既有历史绑定器提供同一静态注册表，不新建世界、解析器或人物执行器。
- `unavailable_structure = report` 仅显式开放给非交互、非 assembly 的 document_or_tokens 绑定。括号／词法损坏或记录容器／条目形状错误均整体排除，清空已提取记录；原文、tokens／CST 与诊断保留。未知静态字段、非法字段类型及严格引用继续报错。record 模式损坏文档默认严格拒绝的入口另补回归，不能因记录集合为空而悄悄通过。
- 内容新增军事人物 Schema、身份／状态 Component、实体表和归属／编制任职 Relation。skills／loyalty／rank 按声明保存，重复 traits 留在静态 Definition；没有建构加成、晋升、死亡或指挥行为。OOB `leader` 使用同一类型化关系绑定，允许未登记目标报告 unresolved；目标类型在本次 Catalog 中没有任何实体时也正确走显式缺引用策略，而不是造占位人物或混用部长。
- 真实挂载 28 份军事人物原文，27 份记录结构完整；登记 **1823 个军事人物**、**1823 条所属国家关系**和 **19 条已选 OOB 的指挥官关系**。`leaders/JAP.txt:4608:1` 的未注释星号分隔文本不符合记录块结构，整份排除；此前裸文本观察不是最终语法诊断，不能把局部括号猜测当成完整原因。该文件还存在 `maxskill`，未擅自映射为 `max_skill`。原文没有修补，其他逆向目录没有参与补数据。详细缺口见 `NATIVE_WORLD_CONTENT_GAPS.md`。
- 1936.1.1 世界为 **24783 Entity、96354 Component、84052 Relation、0 Mechanism Instance**。先前 28 国／2390 个 OOB 节点保持不变；已装配节点本日期没有新增未解析 leader。旧 79 项 unresolved 仍为 34 个部长任职项＋45 个 OOB 选择缺口；不能据此推断未装配文件或其他日期没有人物缺失。
- 原生入口新增 `commander <id>`，启动统计列出 commanders 和 force_commander_relations。验收查询 `501214` 的静态资料、记录来源与同日最后值 rank=4，以及 `76331` 的真实编制任职 Relation。现有通用测试扩展覆盖单文件多个记录、跨文件静态／日期获胜一致、未来 rank 缺失、显式零、结构损坏整份排除、空目标类型的 report／strict 分支与跨日期存档重载；没有逐人物／字段增加探针程序。
- Release 集中验收最终 **11/11 通过，71.88 秒**：native_world_startup、architecture_guard、native_source_layout、native_state_timeline、native_state_binding、native_state_session、native_assembly_session、native_event_session、static_definition_table_authoring、persistence_replay、standalone_host。首轮修复新增测试的日期整型窄化编译错误，随后真实启动发现记录形状错误需要纳入用户批准的整文件缺口策略；未屏蔽 Schema／引用检查迎合测试。没有运行全量 CTest，既有 native_semantic_binding 旧树形断言仍未修，不宣称全仓绿色。
- 保存／重载／再保存各 **69384904 字节**，SHA-256 同为 `4c24bda675bbfd3114e0a763bed54d0db1fa2e080e3dcb8ab47ab394ad6e93b7`。初始化 coverage：applied=64031、assembled=28、catalog_baseline=125946、empty_baseline=17149、missing=72798、no_history=3592、unbound=15031、unresolved=79。人物 name／picture／type／trait 已存静态资料，但未声明动态历史写入，仍计入历史 unbound；统计不是“已实现业务比例”。文件级跳过诊断也不等于生成了持久化缺口实体。
- 严格摘要：country.contracts `97e53dffb69ced6af16f60a83f7502493da49dc121241e4a0ef5620c30f9095b`（31 源），country.native `7a707fa6a449dfb1f164b89d7cb39a2154b88ab6bfed240254d037ba40b2a4f5`（6 源），history.native `ff83fafb46eb085e9cfd9c9cdede12bed1d2a94c00b6ce77f540a31f8f21adb5`（11042 源），静态定义回归夹具 `00830a72948e28b0d0a11483d947c03179d0836aeceb8973f8c6ad52bbc26e54`（15 源）。摘要校验保持启用。
- 构建仍在 `Project-Dillen/build-world-acceptance`，日志 `commander-build.log`、`commander-cli-build.log`、`commander-final-acceptance.log`；真实启动输出、完整诊断和存档位于 tests/native_world_startup。未替换旧图形窗口，本批未改 Kernel／World／Runtime／Persistence、地图、现有原文 txt 或 `.gitignore`；工作树中这些目录已有的旧批次更改保持原状，未提交。

当前军事人物资料／日期／显式任职引用切片完成，不代表主世界所有历史已闭合。后续优先是单位类型 Definition 引用与已声明的历史状态；缺失资料、损坏文本、资源定义／公式、全局旗标世界主体、active 运行期维护及政党／意识形态业务继续分别列缺口。Event／Decision 新业务仍封存，未知机制继续询问用户，不借同名参考行为推导实现。

### 4.47 权威初始世界收尾与交互接线核对（2026-10-16，仅源码与已有结果）

- 用户要求圈定最小世界范围、停止随意扩展，随后指定本次只核对源码与已有结果。本次没有构建、执行测试／探针／inventory 或打开窗口，没有改生产代码、原生内容或逆向资料。§4.45—§4.46 的“下一步优先单位类型”等计划由本节与主备忘录 §4.6 的最小范围取代，不改写当时的实现／验收记录。
- 最小范围限定为指定日期、尚未推进模拟的国家／省份身份、所有权／控制权及核心／首都、建筑、显式基本数值、已有资料的人物任职，以及初始化来源查询和存档重载。源码沿同一静态 Definition、历史绑定、初始事务和 Runtime；未发现为了本次数据接线而另造交互权威世界的必要。OOB／军事人物保留已完成切片并冻结，单位类型与军事运行机制不再是启动收尾前置条件。
- 核对 `apps/native_world_session.hpp`、原生 Root、国家实体表和国家／省份历史布局：真实入口未挂载 events/decisions，Root 仅选择 lifecycle Context Program。Event Session 则用 `sample.event.root`，通过夹具提供 dissent=10、政府、AI 和 world；测试通过不能证明真实国家已具备这些状态，也不能证明 Event 和原生世界在同一会话完成执行。
- 通用 Event 布局已经有身份、领土／控制／核心、任职、旗标和 land_fort 等操作符，但可执行 namespace／commit_predicate 等声明仍只在专用样本布局齐备。Decision 布局只有结构分类与逻辑树，没有复用叶条件／Effect 声明；冻结登记的严格校验不能绕过。原文基本数值已入世界不等于相应脚本操作已绑定，省份 ID／tag 也不能直接当内部 Entity ID。
- 语义与实现须分开：具名／集合 Scope、Modifier 查询及人物条件已有用户定义，不再重复提问；没有正式初始化的状态仍缺失。启动日期与 as_of 来源尚非交互当前日期绑定，active 启动分类也不等于运行期所有权更新后的维护。只按下一条完整交互实际需求接线，不扩大为日历、政治或军事模拟工程。
- 已有证据为 `build-world-acceptance/commander-final-acceptance.log` 的 11/11 定向通过，真实启动输出和存档位于同目录 tests/native_world_startup；本轮只读取，不重算结果。既有 `native_semantic_binding_probe` 对 children.front() 的旧树形假设与新增主体门禁不一致的问题仍未修复，且不在这 11 项内。不宣称全仓绿色、所有日期通过、全部历史解析完成或全部 Event/Decision 可执行。
- 收尾结论：最小初始世界已具备实现和既有验证支撑，允许内容缺口显式保留；足以恢复有边界的交互接线，尚未完成真实世界与交互的集成。同步主备忘录、NATIVE_WORLD_CONTENT_GAPS、NATIVE_EVENT_DECISION_AUDIT 及根目录 Trigger 清单的实现状态；未改用户业务定义。本轮未实施新的交互接线。

### 4.48 Event/Decision 声明复用与原生世界首批挂载（2026-10-16，未构建验收）

- 用户批准恢复交互接线，并确认 Decision 的 potential／allow 分别用于可见／可用，提交前同时重验；两种显式空根块为 true，字段缺失报错。内容布局显式声明这些规则，不在 Kernel 按业务字段名分支，也不放宽 Event 空 trigger 或无 trigger 的特殊调用规则。
- `.dsource` 增加 operators_from，仅导入另一已加载 binding 的操作符，保留来源 Span；缺源、环、同角色族重名（含大小写变体）拒绝。Host、盘点工具和预览入口先汇总布局，Authoring 使用最终 Source Map 对应的布局再解析导入，避免把发现阶段的临时 Source ID 冻结进去。没有建立兼容映射层或第三套解析器。
- commit_predicate 可重复声明不同条件，绑定保存索引并下降为同一 Semantic IR 的 AND；各条件继续有独立 Query。empty_predicate_true 只允许显式空根块变 Literal，仍套用主体门禁；缺字段、重复字段、未知词条与空嵌套逻辑不放行。多条件提交不允许使用单条件缺省调用例外。
- 通用 Decision 布局复用 game.events；本批原生世界只选择已有 Event 20990001 及三条旗标 Decision 验收样本，Decision 专用声明复用 game.events.global_flags。新增普通 Entity dillen.world.initial_state，flags 为空；不创建测试 enable 旗标，不给 dissent／政府／AI 补值。world 角色须由调用者显式提供，没有内核单例 ID。
- 原生世界命令 world 查看该内容实体，通用 CLI 的 context check/predicate/invoke 调用冻结程序与现有 Runtime；不增加领域执行器。Decision 无选项入口用 `-`，Event 仍须提供稳定 option_id。不同程序、无效角色和未登记内容拒绝；提交重新读当前世界，不以 UI 之前的可用性授权。GUI 仍保留原有布局与独立测试会话，未声称已改为真实世界界面。
- 扩展既有 native_source_layout、native_event_session、native_interaction_panel 及 native_world_startup 用例：共享声明、导入来源、双条件与空根块、资格变化后拒绝、显式世界角色、旗标 Effect 和保存重载；没有增加逐业务探针程序。更新使用同一结构体的既有测试源码，已知 native_semantic_binding 旧树形断言问题本批仍未修复。
- 本批没有构建、运行任何测试／探针／盘点程序或窗口，不能援引 §4.46 的 11/11 作为本批通过证据。仅用同一摘要格式计算修改内容包的 SHA-256：country.native（7 源）`5869239ae9b5ed764ec25f7a7d78fae06611f7c85e53ad6b7f60a897fab52b8d`，decisions.global_flags（2 源）`cfbed07d13dd7c6cda4a4eea54795d357ea44d94469439cb4f051bd5be5f301a`，Event Session 夹具（11 源）`7b5859162a91ea6988216633cbeed7948fce7941264064d4f4db42eb4e05972a`。不关闭摘要校验；新 Catalog 指纹与旧内容版本不同，不保证旧存档跨版本直接加载。
- 未修改原生 Event/Decision 的 txt、逆向资料、地图渲染或 Kernel／World／Runtime／Persistence 业务。未提交；保留此前工作树更改。当前交付是受限样本的源码接入与通用声明复用，后续按真实内容需求补已定义的 Scope／业务绑定，不以这批样本代表全部游戏交互完成。

### 4.49 基线恢复与动态身份 Scope 首批（2026-11-08）

- 用户明确按“基线 → 已定义 Scope/状态 → Effect/不变量 → 正式交互 → 最小动态世界”推进，允许按批集中验收，不逐字段新增探针。起点 `06fea6d07`；不动 `.claude/`、地图或逆向资料。
- 主体门禁回归的根因是旧测试直接取首子节点。改为先断言国家 `active == true` 门禁及来源，再检查内部语义；没有移除生产门禁。首次集中 54/58 另发现导入属性白名单和诊断注册遗漏。
- `ReadBinding` 已支持 operators_from，但 `ReadProperty` 提前拒绝；修复白名单。补登记已有 8 个 Authoring 诊断码，未删旧码；第二轮 56/58 暴露 Decision 虚拟前缀下的 Package Manifest 未被分类。
- 原尝试将根 Manifest 模板扩大为 `**/packages/**/*.dpackage`，虽然世界启动通过，却改变既有模板 specificity 导致前端黄金失败（57/58）。最终保留根模板，新加只匹配带前缀目录的模板 `**/*/packages/**/*.dpackage`，原黄金值全部不变；覆盖一层及多层挂载，仍拒绝不在 packages 下的扩展名。
- 阶段 1 最终 Release 构建成功，58/58（75.38 秒）。真实世界 1936.1.1：24784 实体、96355 组件、84052 关系；5 个已声明 Context Program。save/load/save 各 69385958 字节，SHA-256 均为 `6331f29d4e39d49cdd2da67d4cfd0394c7f9c7709963ef608248b34e75ce77e4`。保留现有缺口，不引用旧 11/11 作为当前结果。
- 随后接入声明式类型查询／源键过滤，公共 Event 声明提供国家三字母键和数字省份键，Decision 沿 operators_from 复用。没有国家、省份专用 C++ 分支。明确命名优先、动态匹配冲突拒绝；未知／未加载目标判假，国家过滤 active；嵌套不改变 FROM/THIS。
- 动态身份批集中构建后再次 58/58（80.78 秒）；扩展既有测试覆盖错误声明、来源、嵌套、目标失活和存档恢复，未新建探针程序。配置为 Windows x64/Release、Standalone 开启、Presentation/Map/Oracle 关闭。日志均在 `Project-Dillen/build-native-integration`，基线 `baseline-build-4.log` / `baseline-ctest-4.log`，随后 `scope-build.log` / `scope-ctest.log`。
- 当前阶段 2 未全部完成。owned/neighbor、完整 region 集合和剩余状态读取仍待接线；当前键选择是类型扫描后过滤，不能把独立窗口 512 指令预算当作全世界大集合验收。阶段 3—5 未开始，未开窗口、未提交 Git。清晰范围与证据见 `Project-Dillen/NATIVE_INTEGRATION_CHECKPOINT.md`。

### 4.50 集合 Scope、完整地区及静态引用闭包（2026-11-08）

- 按阶段 2 接 `any_owned_province`、陆邻国及全量地区。声明中的多条 path 复用公共 Scope parser；保存布局 SourceBuffer/CST 的共享所有权，避免导入或布局临时对象销毁后悬空。下降到既有 Exists/Or、All/And，不扩展 Kernel IR 或增加国家／地区分支；只读存在性路径不宣称具备 count 去重或 Effect 并集能力。
- 首次整批 56/58：真实地区文件 `source/region.txt:167` 有非数字 peace，另有 ai_prio；诊断注册表新增码位置未按字典序。修复排序，逐文件审计得到 peace 114 处、ai_prio 30 处；用户明确确认“保留标记，成员只取数字”，不把标记解释成游戏机制。新增声明式裸项投影，保留所有标记、重复成员原文及来源；未知项严格拒绝，不按数字筛选后静默丢数据。
- 第二轮 56/58：`source/region.txt:8472` 的原键本身是 `catalu�a_region`，含替换字符。没有擅自更名为猜测的西班牙语词；只在该内容声明中启用 `identity_encoding = escaped`，通过统一字节转义生成合法内部符号，源键／文件不改。静态 Definition、Entity table、Relation table 源和具名选择器使用相同编码。正常 ASCII 地区名的身份不变，转义前缀也转义，防止碰撞。
- 第三轮 56/58：地区实际装配和 save/load/save 已成功，但检查器未输出静态原文路径，导致来源断言失败；补通用静态引用的来源显示。交互回归失败在保存前：实体组件初值引用的静态资料未进入编译闭包，而主世界原本显式选全量静态资料，掩盖了该问题。修复 `runtime_compiler.cpp` 对组件初值（含嵌套值）的 StaticDefinition 引用收集，严格区分引用种类；不放宽存档悬空引用检查。既有会话新增“被实体引用者保留、无引用者仍裁剪”的断言。
- 最终集中构建与 CTest **58/58，78.21 秒**，日志 `collections-build-4.log`、`collections-ctest-4.log`，仍在 `Project-Dillen/build-native-integration`。没有逐字段执行探针、没有新建探针程序、没有改旧黄金值。主世界 1936.1.1 装配 2250 个地区、21152 条去重成员关系；世界共 27034 实体、98605 组件、105204 关系。SF_Shanghai（标记后）与含 peace/ai_prio 的地区都可查询并追溯原文。
- 保存重载两份均 70246058 字节，SHA-256 `10e3f38820f957b4a71b44ba3dcbec74cad055fb42711f22bb8a63c3f7653728`。旧缺口 unresolved=79 未消除或掩盖。新内容指纹下的稳定重载不等于旧存档跨指纹兼容。
- 尚未接 `any_neighbor_province`：现有栅格 borders 未含 adjacencies.csv 通道，不能以陆邻国用例充当完整省份邻接验收。仍在阶段 2；状态读取余项、关系 Effect/active 不变量、正式交互 GUI 和最小动态世界依原顺序推进。本批没有改地图渲染、逆向资料或游戏原文，没有开窗口或提交。

### 4.51 状态/关系 Effect 与真实历史 Event 集成（2026-11-08）

- 用户允许多阶段连续推进和集中验收，确认 secede_province 同时移交所有权、控制权；neutrality/national_unity 原样初始化并按 Decimal 增减，不隐含上下限、不补缺失值。本批延续阶段 2，完成一组阶段 3 的内容声明，并验证阶段 4 的正式 Event 部分；不把全部五阶段打勾。
- 通用单行表格前端投影到既有 CST，布局显式声明 delimiter/end_row/字段；关系表增加重复源合并、字段过滤。原始 adjacencies.csv 实际有 147 sea、19 river、8 canal，首批只允许前两类造成真实启动拒绝；据原文补齐静态类型，未推定运河业务。174 行形成 172 个唯一连接和 19 个陆连接，全部 Through/Comment 保留来源。夹具还曾漏选连接关系，修正 Ruleset 显式选择而非扩大生产默认闭包。
- 原生 operator 的 body 直接解析通用 Effect Block，类型化 `$argument` 只替换表达式常量；新基数约束保证动态 Effect 目标恰好一个。按端点删除关系下降为既有命令。省份核心幂等增删与领土双权转移由内容定义；active 随原／新所有者同笔维护。回归覆盖失去最后领土、流亡仍活跃、受让者复活、重复操作、未知目标、事务回滚、核心独立及重载。没有国家／地区／建筑专用 Kernel 分支。
- 政治数值最初采用 optional Decimal 字段时，未提供国家的 Null 初值被保存检查拒绝，错误为 `Component field value violates its frozen layout`。本批改用既有资源同型的 Object 成员表示缺失，历史明确的成员仍严格 Decimal；不是补零，也未关闭保存校验。**另行缺口：通用 optional 强类型字段的缺省 Null 与持久化验证不一致，未在本批修复，后续独立处理。**
- 正式 Events 1001/1002 只各加独立 option_id，不动已有正文或效果。新增受限包及布局复用 game.events，主世界显式选择，Context Program 从 5 变为 7。既有 source-layout 回归从 5 个布局更新为实际 6 个，并验证具体布局身份/导入，不以任意修改黄金值掩盖问题。包摘要按规范化小写路径及原字节更新；首次手工摘要路径大小写错误曾被严格冻结拒绝，已按实际 Catalog 规则修正。
- 现有 Event 测试应用增加 --world/--subject，复用 NativeWorldSessionConfig、原生 GUI/CSV 与同一个事务入口；不混入独立玩法夹具。legacy 夹具因共享声明新增依赖而补齐挂载/包依赖，并从其 Root 选择中去掉与 demo 自身 JAP 重复的 sample.event.subject；没有删除正式国家或放宽身份歧义检查。既有用户 eventwindow.gui 的摘要过期，仅同步 dasset 和内容包摘要，未动 GUI 布局。
- 正式世界 GUI 提交发现无 trigger 的 is_triggered_only 事件被降成裸 true、漏套 subject_guard。修复通用绑定器，使显式调用例外同样受声明门禁约束；原先预期失活主体仍 Match 的旧回归改为 NoMatch，追加提交前拒绝、数值/revision 不变断言。没有移除 active 门禁迎合测试。
- 门禁查询消耗预算后，legacy budget=2 会在资格阶段而非 Effect 阶段失败；适配器早期 Refresh 失败却返回默认 Unresolved。现在保留具体资格结果，已登记程序返回 PreconditionRejected/Fault，未登记预览仍 Unresolved；回归要求预算原因、无修改、面板保留，不仅放宽状态断言。面板语料回归按文件逐次注册布局，遇 operators_from 跨文件依赖失败；改为和生产一样汇集布局后统一登记，不依赖扫描先后。
- 人工窗口准备中进一步发现真实世界模式只隐藏了独立场景控件矩形，文字仍被 BuildQuads 添加；同时关闭事件后的空画面会触发“必须有文字”断言。控件文字统一使用同一模式判断，允许无文本命令的合法空帧；历史 GUI 用例增加打开有几何、提交关闭无夹具残留的检查。原生 .gui/.gfx/纹理均未改写。
- 第一份可见窗口实际点击 1001 后已提交（日志 neutrality=97），但旧 Draw 断言仍要求每帧至少一个顶点，导致合法空画面退出。修改测试应用的 Draw：空顶点缓冲和零尺寸视口允许跳过；有内容时仍严格检查丢失纹理/跳批，不改通用渲染器或地图。重新构建并完成整批相关验收，重开窗口，目标截图及控制台确认显示；不将仅有窗口句柄作为可见证据。
- 最新无界面 Release 全量 **58/58，78.96 秒**，日志 `Project-Dillen/build-native-integration/formal-world-build-5.log` / `formal-world-ctest-5.log`。Presentation 最终相关集中 **3/3，132.53 秒**，日志 `Project-Dillen/build-render/formal-event-build-9.log` / `formal-event-ctest-9.log`；分别为 event_interactive_check、event_historical_world_check、native_interaction_panel_probe。不是 Presentation 全部 97 项结果，也没有逐字段增加探针程序。可见窗口为 `Dillen Native World - 1936.1.1 - CHI`，在 WinSta0/Default；目标窗口截图 `formal-world-visible-9.png`、`formal-world-console-9.png` 位于 build-render，只有实际应用画面，不依赖其它前台窗口。
- 真实世界 1936.1.1：27034 Entity、98751 Component、105395 Relation、0 Mechanism、7 Context Program，unresolved=79 保留。save/load/save 均 70281942 字节，SHA-256 `57ce669fafcc5cb83e5bbb923fd40c61a840dfa5025b89258c1f4a929f1ce401`。CHI 显式历史 neutrality=100、national_unity=50、dissent 缺失；正式 1001/1002 经原生选项提交得到 97/94。资格变化后拒绝、保存字节一致、恢复后再次执行均通过，不等于历史莱茵兰决议或跨事件调用已实现。
- 正式 Decision 仍待完整验收：new_deal 依赖尚未建立的 Modifier 实例及 duration=-1 等 Effect 规则；莱茵兰决议另有日期、战争/联盟、单位数量、资源、外交数值与派发依赖。现有 Event 面板要求显式 choices，不能把它当作无选项 Decision 的 GUI 绑定已完成。已明确的 Modifier 查询规则不重新提问，但其状态来源和添加/到期机制不能从逆向填答案。阶段 5 未开始，未硬编码日期/tick、MTTH、AI 或冷却。地图、逆向资料和未声明业务均未扩展；未提交。

### 4.52 2026-11-08：批量 Effect、永久 Modifier 与正式 Decision

- numeric core、地区/owned Effect、十类任职读取和无选项面板在本批完成接线。只扩展既有回归，不新增逐业务探针可执行文件。用户确认永久 Modifier 单实例后才加入 us_new_deal 静态资料、组件与 add_country_modifier 声明，没有套用逆向经济公式。
- 中间回归发现任职测试夹具未选择关联 Schema；必须在已有 required_components/required_relations 中明确选择，不能使用不存在的 required_component_versions 等属性。修复夹具后复验，不修改生产查询为隐式取零。
- 包摘要必须覆盖实际 Source Layer 的规范化虚拟路径；decisions 前缀参与摘要，GUI 原文件由资产摘要验证，不作为 Authoring 包源重复计数。修正 new_deal 与 presentation 包清单；不绕过摘要校验。
- USA.txt 的高优先级布局只选 new_deal，导致交互投影数由 1517 变为 1516；回归同时检查 new_deal 的双提交条件与原始 gear_up_for_war token 仍在 CST，明确这是选择性登记而非原文删除。
- 正式 GUI 回归的临时事务曾把空字符串误传为选项身份，收到 choice_required；无选项应传 std::nullopt，不能修改绑定器将空身份偷偷当作合法选项。
- 最新 headless 集中 58/58，160.81 秒，日志 batch-effects-build-5.log / batch-effects-ctest-5.log。世界 27034/98897/105395、8 Context Program，unresolved=79；存档 70286991 字节，SHA-256 b44e68f5d76a7cc85b797589e5c1f320a8570d75ced9a1ed9c174d1628605e25，两份相同。
- 旧 GUI 窗口占用旧产物时先保留，以同一 MSBuild 项目重定向 OutDir 输出候选；用户随后明确要求结束进程，核对 PID 43028 的路径后关闭，正常路径重新构建。最终相关 Presentation CTest **3/3，94.52 秒**，decision-final-build.log / decision-final-ctest.log；正式 new_deal 的原生按钮、单实例、有限期/未知定义整笔回滚与重载后重验均通过。没有重开可见窗口，未做新版人工/GPU验收。
- 用户随后指定时间契约参考逆向文件：只读核对第四轮时钟报告、第十轮月长 read_bytes、第十四轮速度更正与第十五轮最终状态，确认小时步进/固定365天/无闰年。月长原始48字节逐项解码为31,28,31,30,31,30,31,31,30,31,30,31。未启动进程探针或修改 hoi3_code；墙钟速度换算仍属参考源未闭合项，不擅自填值。具体 Dillen 接线留给下一批，当前绿色 checkpoint 不包含动态世界实现。

### 4.53 2026-11-08：声明式日期锚点、显式 tick 与非零 tick 交互

- 通用 Host 新增固定周期日历计算与显式字段绑定，原生内容使用既有 Static Definition/Component 声明时间契约；Kernel/Save 格式不变。日期锚点及其 tick 同笔初始化并随世界存档，当前日期不是 Host 缓存或第二套可变权威状态。历史正整数三元组截取不改，动态初始化严格校验所选日历。没有添加墙钟、AI、轮询或未定义到期业务。
- 原生 CLI 增加 clock/tick，既有 GUI 控制台增加 tick 并刷新面板；所有正式 GUI 提交使用当前世界 tick，不再固定 0。扩展已有会话、真实启动与交互回归，没有逐业务新增探针程序。可配置日历夹具使用每日10单位、每步3单位、月长2/3，避免只能通过原生月长的假通用性。
- 首轮构建均成功，无界面 57/58、GUI 2/3；两处失败均为实际世界包摘要不匹配。原因是新 calendar.dstatic 起初放在 static_content 下，不符合既有前端识别路径，手算摘要却把它计入。将文件迁至 canonical static/definitions/calendar.dstatic，并在原生挂载中显式选取；按实际 Source Layer 重算包摘要，不放宽分类、摘要检查或黄金值。
- 修正后集中 Release 无界面 **58/58，79.25秒**，日志 `build-native-integration/clock-build-2.log` / `clock-ctest-2.log`；相关 Presentation **3/3，89.47秒**，日志 `build-render/clock-gui-build-2.log` / `clock-gui-ctest-2.log`。并非全部97项 Presentation 测试，没有重开可见窗口或进行新一轮人工/GPU验收。
- 原生 1936.1.1 世界仍为27034实体、105395关系、0机制，组件增为98898；8个已声明Context Program和79项unresolved不变。真实启动回归先到tick25（1936.1.2 01:00）保存，再到tick49后重载，日期与tick回到25；两份存档均70287341字节，SHA-256 `94f3b8eaf806a4309594cf502ca58dd4d4720cd20438d8e5909412fe426acdd7`。
- 现有会话回归验证不同启动日期载入旧档仍使用旧锚点、排队WorldTransaction于相同tick执行、续跑存档逐字节一致，及跨日/月/年、无闰年、重复初始化、错误绑定、锚点晚于当前tick、无效日期和溢出拒绝。负值与字段错型的拒绝路径本轮仅作源码核对，不混称为新增回归覆盖。多步推进不整批回滚，错误带已完成步数；原Runtime对单笔调度事务的拒绝规则保持不变。
- 正式GUI回归经实际控制台路由执行tick25，再提交1001/1002及USA new_deal；CHI neutrality仍100→97→94，永久单实例、重验拒绝、回滚与保存重载继续通过。日期查询不等于原生日期Trigger绑定，排队WorldTransaction也不是未来Context Program调用；跨事件派发、挂起选项保存、有限期到期与更新顺序仍未完成。只更新Dillen及内容声明/备忘录，不改地图、逆向目录、原始文本编码或提交Git。

### 4.54 2026-11-08：独立请求、同 tick 待选与调用持久化

- 用户确认重复调用不合并，按提交顺序保留；无延迟的原生调用应在父事务成功后同 tick 待选。原 AlgorithmInbox 只接受未来 tick，普通 DispatchEvent 会取走到期通知；不能偷加一小时或把等待玩家选择的调用交给普通广播消费。采用独立通用 ContextCall 类型复用原 Inbox，普通通知行为不变，调用需显式消费，没有第二份队列。
- 新 Runtime 接口准备父事务中的调用命令、查询待选身份并提交冻结入口；失败父事务不分配永久调用序号，成功选择的 Effect 和 CancelEvent 同笔提交。查询/展示不执行选项，重复点击和已消费序号严格拒绝。既有原生面板增加可选调用序号，刷新时从权威调用恢复参数并重验，而非信任 UI 旧缓存。
- 引用入队时必须有效；已登记调用的动态主体后来被删除，不应因无效等待项使整个世界无法保存。保存读取保留该主体身份，并对再次执行返回既有资格/缺失诊断；仅调用协议中的动态身份允许缺失，程序、静态 Definition、载荷类型及普通收件箱引用仍严格验证。回归覆盖删除后保存重载，未添加自动造主体、自动重试或失效吞掉逻辑。
- 核对兼容边界发现：磁盘编码虽然没增加字段，但旧二进制可能把未来 ContextCall 当普通通知消费。故仅含 Context Program 的 Ruleset 指纹增加 `dillen.runtime.context_call.v1`，在加载身份处隔离旧协议；旧无程序目录的存档/Fact 黄金值不动。新增 ContextCallEventType golden 为 `0x4DBDCBB1393151A8`，哈希仍委托统一 hash_register。
- 沿用既有 native_event_session、stable_identity、真实启动与 GUI 用例集中验收，无新增逐业务探针。最终无界面 **58/58，78.45秒**，`context-calls-build-3.log` / `context-calls-ctest-3.log`；相关 GUI **3/3，99.94秒**，`build-render/context-calls-build-3.log` / `context-calls-ctest-3.log`。第一、二轮为同批中间验证，不取代最终协议指纹后的结果。
- 正式 Event 1001 在 tick25 经真实控制台 call/pending/resume、原生按钮、保存未选状态、恢复后明确选择，最终存档与首次选择字节一致；1001/1002 与 USA new_deal 原有回归保留。当前主世界数量不变，指纹变为 `c90bb7a817a3c62c1112e001ffeec040`，普通启动两份存档均70287341字节，SHA-256 `4bc34f669d25b8c24cf33c563e22655f33e05b01a926f95c9ba8deb4d80e0b84`。
- 当前落地的是通用调用与待选生命周期，不是 country_event/province_event 原文下降，也不是完整外部选择命令日志。延迟转换、日期 Trigger、有限期到期仍不暗补；不修改地图、逆向目录、原文编码或创建 Git 提交。没有重开可见窗口，不称为本轮人工/GPU 验收。

### 4.55 2026-11-08：五阶段收尾、文本调用与有限期物理清理

- 用户要求五阶段一次收尾，并授权从既有逆向成果取调用角色与有限期规则；随后明确“同时实现到期清理，但不扩展经济”。只读核对第十轮 331/332/333/530 与第七轮 `538_modifier_refresh`（004DDD80），区分第十四轮同编号的其他计时标记路径。采纳显式角色、持续期按天、不刷新和严格小于当前时间失效；没有启动逆向进程、改逆向成果或复制经济重算。
- 通用 CallContext 复用原 Inbox/事务与待选协议。编译先冻结全部已选程序签名，再解析体，解决前向/互相调用对枚举顺序的依赖；不隐式扩大 Ruleset 选择。角色由声明映射，未知目标/错型/入队资格不确定拒绝，NoMatch 跳过。country_event 的来源为父主体、目标为当前国家 Scope；province_event 使用独立省份角色，缺少适合来源声明的场景仍严格拒绝。没有自动选择或旧 FROM 隐式继承。
- Predicate Body 接入共享原生前端及 Source Span 替换；Calendar/CalendarDate、显式 Reference 目标字段和 ObjectFilter 为通用表达式。Host/运行时共用固定周期日历运算，避免日期 Trigger 与 UI 各算一套。Modifier 实例规则全部写在内容中；国家组件只保存永久类型化引用或有限期引用/截止单位。
- 物理清理最初放入 Content Package，被已有角色门禁正确拒绝。修正为独立 `country/mechanisms` Mechanism Package；Content Package 仅持有 Definition/Spawn，显式依赖机制 Schema/算法。未放宽包类型约束，也没有在 Kernel 加“国家 Modifier 到期”分支。cleanup 使用既有 RunTick 的 Tick 阶段与 ObjectFilter，永久实例不动，清理后不触发经济公式。
- 集中回归发现多个旧测试加载新操作符声明却没有挂载日历 Schema，分别补齐现有 session/demo 的显式依赖。静态夹具从错误的 `static/calendar.dstatic` 移到已支持的 `static/definitions/calendar.dstatic`；按实际虚拟路径和原始字节重算包摘要，不绕过校验。新日历用例结束后恢复原世界基线，保留旧只读查询不改变 revision 的断言。
- 正式跨事件 GUI 用例初始目标 USA，但内容尚无 USA Event 模板。改用真实 Scope `CHI = { neutrality = -1 country_event = 1001 }`，父主体仍为 USA，不给 USA 编造模板。测试读取政治值必须走已有 `political_values.values` Object 的 `neutrality` 成员，不能臆造顶层字段；修正了这个测试定位错误及其 Value 包装访问。原生 GUI 几何/纹理无修改。
- 无界面最终 Release **58/58，75.03 秒**：`Project-Dillen/build-native-integration/five-stage-build-final.log` / `five-stage-ctest-final.log`。已包含新的前向/循环调用闭包测试；原 Parse/Resolve/Compile、存档黄金值均保留。GUI 中间修正批 3/3，244.01 秒仅为中间结果，随后增加 Modifier 缺失/有效/等号/失效/永久查询断言，最终结果另列，不沿用中间批冒充。
- GUI 最终相关 **3/3，244.57 秒**：`Project-Dillen/build-render/five-stage-build-verified.log` / `five-stage-ctest-verified.log`；包含上述补充查询断言、正式决定与跨事件子项的原生 GUI 选择、有限期物理清理及保存重载字节一致。不是全部 Presentation 测试。
- 已打开当前 Release 可见测试窗口（PID 37532、Session 1），标题 `Dillen Native World - 1936.1.1 - CHI`，不是 --check/隐藏模式。Win32 可见性和目标窗口截图 `Project-Dillen/build-render/five-stage-visible.png` 均已核对：CHI 原生背景、正式 1001 的中文正文/按钮已实际显示。窗口保留给用户操作；截图只用于本批显示检查，不声称完整模板或所有 GPU 效果验收。
- 真实世界仍为 27034 Entity、98898 Component、105395 Relation，新增 1 个显式内容清理 Mechanism，8 Context Program、79 项 unresolved 不变。当前指纹 `02048ab4371bbc46072a6b749127ea3d`，两份启动存档 70288822 字节且 SHA-256 同为 `0c0284707d4450e2004cdbb31ceacfe40d431657424e949e9575d1c336289c01`。旧指纹存档不作迁移承诺。
- 最小闭环不是所有业务完成：原生 days 块式调用、正式省份 Event 样本、其他 Modifier 定义、缺省 duration、经济公式、资源初值、复杂军事外交、AI/MTTH/冷却、完整外部选择命令日志继续明示缺口。没有新增逐字段探针可执行文件、修改地图/原始编码/逆向目录或提交 Git。主备忘录仅更新当前路线与边界，排错细节保留在本节。

### 4.56 2026-11-08：剩余边界统一处置

- 用户明确确认本轮仅补现有资料/交互和严格拒绝/重载验证，不开始经济、战争、AI 或完整外部命令日志。主 checkpoint 改为逐项处置表，区分已接入、明确不支持和授权暂不实施，不再让一段“剩余边界”同时充当待逆向任务、未定义机制和下一轮工程计划。
- 只读核对第十四轮 residual_quick.txt Q20：全部 304 个读取器的 days 仅属于 MTTH，补强第十轮调用仅读整数的结论。现有 native_event_session 回归新增 country_event/province_event 的 days 块式调用及缺 duration 必须拒绝，检查无部分绑定和无待选污染。没有搬用 MTTH 或添加每日轮询。
- event_modifiers.txt 原有 696 个具名块，原先只导入 us_new_deal。扩展内容 Schema 和取消单项筛选即可完整导入，Kernel 不增加 Modifier 表或公式。第一轮集中验收遇到原文未缩进的 money/counter_intelligence 系数及 `money = - 0.1`：补齐数据字段，用户明确许可后仅修正空格为 -0.1。数字、可疑拼写和来源保留，不解释其效果，也不把 money 当库存初始化。
- 为避免复制/拆散原事件文件，新增通用 select_identity 语义登记选择，只选 18050；原 nuke_events.txt 的六条交互与 CST 仍完整，未选项可预览但不执行。最初在语法投影处筛选导致 corpus preview 数下降，验收发现后将筛选下移至语义绑定阶段；恢复原投影 1516、Event 预览 1257 和 5 个结构损坏文件的断言，没有降低覆盖数字迎合新代码。
- 正式 18050 只补独立 option_id；既有 world 旗标查询/写入就是其正文效果，不实现核武、伤害或广播系统。源文本编码不变；apply_patch 同时补了该文件末尾换行，未批量改写文本。新内容包依赖现有地图/脚本契约和共享操作符来源，不复制操作符表。
- 省份来源参照第十轮 333 的根国家/根省份分支，以类型化角色分别传递。通用 @subject_if_type_matches 只在声明指定时允许类型不匹配保留 Missing；普通映射和未知角色仍拒绝。world 不隐式注入内核。真实世界回归分别验证国家→省份、另一省份→目标省份、缺 world 整笔拒绝及 false Trigger 不登记。
- 测试应用原来把任何主体标成 country，并把主体自动当玩家；这不适用于省份。现在使用真实实体类型和显式 province:ID，省份调用保留当前或显式玩家模板，不推导 owner；Resume 与原生选项仍走同一面板。未改 GUI/GFX/纹理或新增窗口。新增手工入口为 `event 18050 province:630 CHI` / `call 18050 province:630`。
- Headless 第二批集中 **58/58，127.73 秒**：`build-native-integration/boundaries-build-2.log` / `boundaries-ctest-2.log`。首批 57/58 与 GUI 1/3 是数据文法/投影筛选问题的中间结果，不作最终依据。省份 API 闭环的中间 GUI 批为 3/3，223.70 秒，后续原生 GUI 点击版本仍单列最终结果。
- 相关 GUI 最终 **3/3，294.70 秒**：`build-render/boundaries-build-final.log` / `boundaries-ctest-final.log`，覆盖正式省份事件两种来源的原生选项选择、同 tick 待选及保存恢复字节一致；既有国家 Event/Decision、Modifier 到期清理和全部事件预览回归保留。不是全部 Presentation 或所有 GPU 效果验证。
- 按用户许可重开当前 Release 窗口，PID 37828、标题 Dillen Native World - 1936.1.1 - CHI。桌面区域截图因窗口被遮挡不作为证据；改用核对过所属 PID 的 HWND/PrintWindow 截取并覆盖，最终 `build-render/boundaries-visible.png` 确认为原生 1001 实际画面。向后台窗口投递键盘消息未切换到 18050，故不虚称已做该事件人工显示验收；其按钮通路已由自动 GUI 回归验证。保留窗口给用户按 ~ 输入 `event 18050 province:630 CHI`，未提交可见窗口选项。
- 主世界 27034 Entity、98898 Component、105395 Relation、1 Mechanism 不变，9 个冻结 Context Program、696 个 event Modifier Definition、79 项 unresolved。两份存档 70289324 字节，SHA-256 均为 `641bea5f872d88c81239ccc69e27cb87e557dde1e9460c396b37bab5d799fa96`，目录指纹 `b529657f6771f49d67586931ec946464`；不保证旧内容指纹的存档迁移。
- 未开逆向进程、未更改 hoi3_code、地图渲染、原生界面几何或系统设置；未提交 Git。尚未定义的经济/军事/AI、缺省 duration、完整外部命令日志、任意集合性能和缺失玩家模板按本轮确认范围保持显式边界，不以空操作、虚假初值或默认背景放行。

### 4.57 2026-11-08：十五轮工程第一轮——统一会话与窗口输入收尾

- 规划写入主备忘录 §4.5.4；实际进度和每轮窗口化报告改用用户指定的 `project dillen游戏开发概览.md`。本轮只做世界装载/就绪、玩家身份、共享 Query、重新开局和来源诊断，未进入第二轮或新增领域机制。第一轮逆向总报告在 `world_construction_2026-10-15/world_construction_report.txt`，证据在同级 `run_01`，不是 `phase_01`。
- 沿用 `dillen_event_test` 增加 `--session`；新 `SessionMap` 只组合已有地图索引、政治模式、视图和 MapRenderer，和原生 Event 使用同一 StandaloneSession。GUI 继续使用原生布局/字体/CSV，辅助控件只放测试 UI 声明，不改 Kernel、原生 GUI 几何或地图渲染算法。初次编译误用 Compiled Definition 的字段访问，改回现有 StaticDefinitions 查询后编译通过。
- 中间两批 4/4 不能算最终交互验收：第一批错误设置 bend=0；恢复球形后，用户又发现地图没有输入和重开局长时间无响应。前者确为应用只绘制未接 MapCameraController；后者观察到旧进程 Responding=False、内存升至约 4.3GB，装载结束后 session=2、Responding=True，结合同步 Load 调用确认是重开局阻塞 UI，而不是球体渲染死锁。
- 修正为复用原相机控制器、质心和 GPU 拾取：右/中键拖动、滚轮缩放、左键选择，GUI 和控制台不穿透。独立候选 Session 在后台 Start，UI 保持旧权威世界、地图继续绘制；Ready 后由 UI 线程替换，失败保留旧局，重复开局及装载中的面板提交拒绝。符号表随各自冻结 Catalog 构建，不引入进程全局可变游戏状态。相同展示指纹复用已载 UI/字体；不同展示指纹拒绝切换，不暗加热重载。
- 本批最终 Release 构建 `build-render/round1-input-build.log`；集中相关 **4/4，389.98 秒**，`round1-input-ctest.log` 与独立留存 `round1-input-tests-details.log`。窗口用例 230.33 秒，独立 Event 7.21 秒，真实历史交互 159.63 秒，原面板适配器 0.88 秒。不是全仓测试，也不沿用旧 58/58。补验原生按钮、同源查询、玩家/事件主体分离、非法参数/缺模板拒绝、GPU 拾取/GUI 输入隔离、后台装载绘帧与命令阻断、待选/时钟清空、旧面板拒绝和重复开局存档字节一致。
- GPU 读回 `round1-session-event.bmp` / `round1-session-map.bmp` 已查看。旧 PID 34696 正常关闭后，新版交互窗口 PID 54752，标题 Dillen Round 1 - Unified Native World Session，已核对可见、Responding=True。保留 `round1-interactive-visible.png`，未关闭给用户的最终窗口。该窗口为球形政治概览，未声称已展示原完整 political_viewer 的所有纹理和边界效果。
- 截图辅助进程最初未感知 DPI，PrintWindow 图像被截断；只在该辅助线程切换 DPI 上下文后重新截取，不改变系统设置。后台鼠标消息与真实 SDL 输入不等价；桌面输入尝试遇到前台切换即中止，并释放可能遗留的按键状态。未将这一尝试当作真实桌面全操作通过的证据，最终报告明确区分自动输入/GPU 验收和用户手工复核。
- 未更改逆向目录，未创建 Git 提交；第二轮未启动。后续轮次按主备忘录边界处理其具体未闭合项，不为本轮补造资源、战争或其他后续业务。

### 4.58 2026-11-08：十五轮工程第二轮——国家／省份生命周期

- 只读第二轮世界／历史回调报告，结合第四轮首都日更新、第十轮 Effect 表及保留的 0099F000／004DD730／009A7DC0 导出。保留已确认 Dillen 契约：active 依据所有权或流亡，不以控制量替代；secede 同时移交所有／控制，核心独立。自动迁都与实际首都涉及周期／补给，不擅自扩入本轮。
- 2026-11-09 范围确认补记：用户采用“第二轮仅声明首都读取、显式变更和失属诊断；自动迁都／实际首都选择留第四轮周期更新”。仅同步三份备忘录的待确认状态，未修改代码或重跑测试；前述 7/7 仍为 2026-11-08 的验收结果，不作为本次新测试。
- 新操作仍在原生 `events/source_layout.dsource`：change_controller 独立替换控制关系，capital 单值替换声明首都并支持谓词。应用侧 `native_world_inspector.hpp` 仅查询和审计当前 Session；身份、基本数值、初始化行号及地图选择没有第二套存储。没有新增领域 opcode 或更改 Kernel。
- 首次编译使用了不存在的 ParseNativeSourceDocument 入口，已改用现有 ParserRegistry.parseSource。第一批集中测试 3/7，四项依赖同一内容声明而失败：空 Effect Block 不能作为基数校验占位。将目标变更嵌套在所有者 Scope 内，使 minimum/maximum 约束真正包住已有 Effect，不放宽解析器，不加空操作。失败证据 `build-render/round2-initial-ctest.log`／`round2-initial-details.log`。
- 修正后整批 7/7、488.66 秒是中间结果：窗口下真实关系、失土与复活、保存重载已通过；随后静态检查发现既有 DebugConsole 只按空白分词，测试入口不能假定整段引号参数。仅在应用命令中拼回 Effect 正文，改用 `effect CHI 630 = { change_controller = JAP }`，并把实际控制台提交加入同一个生命周期验收。未改通用控制台或 Kernel；中间记录保留 `round2-pre-console-ctest.log`／`round2-pre-console-details.log`，最终以开发概览中的最终批次为准。
- 1936.1.1 审计为 146 国家、14187 省份、92 活跃／54 非活跃、不变量错误 0；31 个活跃国家缺国家历史／声明首都，已逐 tag 核对历史目录并在开发概览列全。不从 common 资料、地图或参考可执行文件补造缺失历史。初始化来源不标成当前数值的完整变更日志。
- 最终 Release 构建 `round2-build-final.log`；最终整批 **7/7、474.42 秒**，记录 `round2-ctest-final.log`／`round2-tests-final-details.log`。生命周期实际窗口 105.34 秒、统一 Session 窗口 240.91 秒、历史交互 128.16 秒，另四项旧回归通过；不引用中间数字代替最终结果。实际控制台已经执行 `province` 查询及原生 `change_controller`，并非只调用底层测试函数。
- 真实样本 CHI 省份 5708、LUX 唯一领土 2429 验证控制独立、首都替换、核心幂等、失土非活跃、门禁、原 Entity 复活和失土存档恢复；失败事务字节不变，最后恢复基线。两个 GPU 截图 `round2-lifecycle-event.bmp`／`round2-lifecycle-map.bmp` 与最终交互截图 `round2-interactive-visible.png` 留存。正常窗口 PID 28108 已核对可见且 Responding=True；截图辅助线程临时使用 DPI 感知，随后恢复，未改系统设置或注入鼠标操作。
- 原有工作树增量保留；第二轮无 Kernel、原生 GUI 布局、地图渲染、逆向文件修改或 Git 提交。第三轮当时未启动。

### 4.59 第三轮编制与既有战争接线（2026-11-09，确认范围已验收）

- 第三轮范围由用户确认限定到既有战争实体；无动态新战争分配，不改 Kernel。采用第三轮 OOB／War 入口与第四轮战争结束更正，不将 previous_war 当运行时迁移规则。
- 内容挂载须遵守现有 `static/schemas/**/*.ddefschema`、`static/definitions/**/*.dstatic` 注册规则；最初兵种 Schema 放在 `static/` 下导致未分类。修正目录后，多条 `static_definition` 放同一文件又触发 trailing_tokens；按现有一文件一 Definition 拆分，不放宽前端。命令源使用不同虚拟路径 `native/force_commands.txt`、`war_commands.txt`，避免两个 Source Layer 的同路径声明互相竞争。
- 历史新增两项显式通用策略：`invalid_dates=report` 保留无效日期来源但不执行其赋值；Object 引用成员的 `missing_target=report` 必须有 provenance，未知引用擦除旧值并记录 unresolved，不造引用或默用之前日期值。默认严格拒绝不变；缺失成员的来源与原始身份参与保存。
- 已确认并仅修正 `alpine_artillery_brigadeB.txt` 的 `soft_attack = 2.1=50` 为 2.1。真实导入另发现 `camicie_nere_brigade.txt` 唯一同层重复字段，两处均 `type=land`；最小去重随后获用户明确确认，其他兵种同层字段扫描未发现重复。未用全局 last-wins 隐藏未知冲突。
- 通用集中批次 `round3-generic-ctest.log` 为 **8/8、12.04 秒**，覆盖布局、日期、引用、状态、编制、语义绑定、交互面板及原有交互窗口检查；不是第三轮真实世界最终结果。前三次世界批次分别受挂载、Definition 文件组织、原文重复项阻断，保留 first／second／third-ctest 日志，不将其中旧结果算成验收。
- War Entity 的 canonical name 必须使用现有小写规范，原始文件身份留在 key；未修改 Kernel 的注册规则。兵种 `*.txt` 匹配会误接其他 Source Layer 的根文本（包括 OFL），改为内容声明中的 46 个明确文件别名，不按文件名在 C++ 分支。Package 摘要只取实际分类源，country/native 的 `.ddefinition`／`.dspawn` 不能遗漏，未分类文本不能混入 history 摘要。
- 真实缺口审计抓到 `alpine_artillery_brigadeB`／`artillery_brigadeB` 被误报缺失：定义导入已规范化符号，而历史 StaticDefinition 引用未规范化。修复通用历史引用入口并增加真实样本断言，恢复 33 个有效引用，原始 identity 仍保留。测试端 Find 的 canonical name 也改为小写；没有把已给类型列入缺口蒙混通过。
- 军事窗口首次进入命令后发现第二次同侧参战重复添加关系被严格 World 拒绝。仅在内容命令内增加“尚无同侧关系”条件，维持原 World 约束；重复参战幂等，异侧冲突仍拒绝。反例日志 `round3-membership-ctest.log`；主动中断过时二进制的批次另存 `round3-interrupted-ctest.log`，不计为最终结果。
- 最终相关批次 **13/13、642.82 秒**；军事实际窗口 124.33 秒、统一会话窗口 267.32 秒、国家生命周期窗口 120.69 秒、正式历史交互 130.47 秒、真实世界 CLI 71.84 秒，其余八项通过。证据 `round3-final-build.log`／`round3-final-ctest.log`／`round3-tests-final-details.log`；战争与部队查询实际 GPU 截图已查看。939 个有效单位类型引用、706 个缺失引用（20 种真实缺定义），6 战争、2390 编制节点；具体缺口见开发概览，不扩展补造机制。
- 正常交互窗口 PID 52752 已核对标题 `Dillen Round 3 - Forces / War World`、Visible=True／Responding=True；`round3-interactive-visible.png` 已查看，当前窗口可继续交互，未重置其状态。截图只在辅助线程临时启用 DPI 感知，随后恢复；没有注入输入或修改系统 DPI。保留原侧栏 ROUND 2 文字，实际本轮结果和新进程标题均为 ROUND 3，不误称重做了原生界面。源码／文档 diff-check 通过；不提交 Git，不修改逆向目录或 Kernel，已有工作树增量保留。

### 4.60 第四轮周期／队列接线与原生投降链核对（2026-11-09，未完成）

- 用户要求完整队列及原生 conquer 事件链，不接受单项目或独立吞并演示；明确允许必要的通用遍历、动态身份与实例装配。当前只在第四轮内工作，生产、科研、迁都和资源规则写在内容声明，不在 Kernel 增加国家／科技／战争分支。
- 科技挂载最初使用空虚拟前缀，使 `native/source_layout.dsource` 遮蔽兵种布局，46 个兵种定义消失。改为明确的 `technology` 虚拟前缀并恢复原兵种摘要；不接受遮蔽后的摘要作为新基线。两处获准补括号仅增加 `}`，原数值、嵌套和编码不改。
- Algorithm 路径原来读取冻结快照，连续省份累加及队列 scratch 字段无法读取刚写入的值。增加显式 `read_own_writes`：私有候选世界只服务当前算法，组件写批量缓存并在结构／调用边界和结束时校验，事务最终仍由权威提交处理；未声明算法不改变语义。不是让所有算法读其他算法的半提交状态。
- Collection 迭代使用 `{key,value}`，稳定遍历 Object 键或 List 下标。修正集合 Query 对 Value 项的实体式去重，避免不同父列表的下标 0 被合并。`require_trigger` 失败严格拒绝，不以跳过操作代替事务门禁。平方根用定点整数计算，不引入浮点平台差异。
- 动态 Entity 复用 `StableEntityId(definition, ordinal)`，新增命令 tag 12，不改变旧 0..11。存档显式升级 v8，实体序号纳入记录和恢复校验；旧 v7 黄金编码保留，新增 v8 黄金与显式迁移用例。Semantic 创建返回词法绑定，后续操作失败必须整体回滚；这不等于新战争或 load_oob 领域接线已完成。
- 第一批日更新窗口发现重复初始化日期锚点；仅修正测试夹具，运行时拒绝重复初始化的规则不放宽。专项 `round4-window-ctest.log` 的 1/1、104.87 秒在动态 Entity 变更之前，保留为历史结果，不当最终结果。最终批次使用 `round4-final-build.log`／`round4-concentrated-ctest.log`，实际汇总见游戏开发概览。
- 科研日进度原先按 0..1 存储，受既有两位小数约束可能每天舍入为 0。改内容队列为 0..100 百分数，并明确显示单位，不更改 Kernel Decimal 存储标度。新增完成／续研夹具及流亡生产队列清理夹具；人工设置 exile 仅验证队列分支，不冒充吞并／流亡结算。
- 只读追踪 conquer 的 46 个根调用，闭包为 8 份原生文件、76 个 Event（74 国家、2 省份）、77 个选项；无缺失或重复事件 ID，但所有选项缺独立 `option_id`。已询问是否在 `.dsource` 侧显式声明稳定选项身份，不把显示 `name` 默认为身份，也不改写 GBK 原文。
- 原链还需 FROM／THIS 动态 Effect 目标、exists／war_with、end_war／war、split_troops、load_oob、form_government_in_exile、remove_brigade、附庸／同盟等已登记业务依赖。`CHC_Soviet_Support.txt` 是 12 条 military_construction，不是现成单位树；不能忽略、伪装装配成功或用空操作放行。动态实例底座已补不代表这些操作已完成。
- 已提交用户确认：SF_surrender 中两处裸 `comintern` 与 `xingan_region,`；SF_China_librate_war 1000174 中 limit 外置效果和重复 utang 段。现有 Trigger 的 owned 集合用户已定义为所有权／控制权并集，不能因逆向命名相近就改成仅所有权。六处 `cir_global_flag` 在用户回复已修改后磁盘仍为旧拼写，已请求核对保存路径；不增加全局别名或转码绕过。
- 本轮未修改 `hoi3_code`、地图渲染实现或原生 GUI 几何；未提交 Git。未闭合项和集中结果必须明确区分，不将尚未接通的 conquer 链记为完成。
- 当前已实现增量的 Release 全量构建与集中回归 **60/60、759.00 秒**；日更新窗口 124.71 秒，含新动态实例持久化、队列完成／续研与日期边界测试。旧 v7 和 DSL 黄金仍通过，v8 新黄金也通过；这是局部增量验收，不是第四轮交付。
- 用户随后要求直接在原事件补独立 ID，并授权两处 faction 赋值、一处地区逗号及重复 utang 段删除。采用 ISO-8859-1 一一映射的字节视图暂存原文，通过 apply_patch 修改暂存副本，严格对比全部授权区间及原文件 SHA，再还原字节原子写回；保留原始备份。未将 GBK 转为 UTF-8，也没有让解析器识别拼写别名。8 份原文新增 77 个显式 option_id；六处旧拼写已复核为零、正确拼写为六。
- 上述原文写回后，现有 `event_interactive_check` **1/1、6.71 秒**。1000174 的省份移交范围仍单独等待确认，重复删除不等于 limit 语义已经明确；原链冻结、执行和吞并／流亡验收尚未完成。
- 实际交互窗口 PID 512 已核对 Visible=True／Responding=True，`round4-interactive-visible.png` 已查看，未注入正常世界的缺失库存。曾重复启动的 45752 已正常关闭，仅保留一个窗口；截图辅助线程临时切换 DPI 感知后恢复，不更改系统设置。原始文本写回后的 8 份文件非 ASCII 字节序列与各自原始备份完全相同；删除重复段仅另清掉其遗留缩进。
- 2026-11-09 后续确认：1000174 移交整个地区，不受 controlled_by=PRC 限制。仅删除 utang／xikang 两行各自的空 `any_owned = { limit = { controlled_by = PRC } }`，移交目标、顺序及其余字节保留；使用既有字节视图补丁流程，记录 `round4-content-patch/whole-region.json` 与原始备份。范围歧义现已关闭；未单独跑探针、重启窗口或把旧 60/60 当成本次运行结果，conquer 链仍未完成。

### 4.61 第四轮按调整范围收尾（2026-11-09）

- 用户明确选择“先封存已实现部分，原链转下一轮”；本次不继续新增 conquer 的战争／分兵／OOB／附庸／同盟实现，不把尚未冻结的原链改为可执行空操作。第五轮首先承接原链依赖；本批不启动第五轮。
- 收尾仅修改应用查询展示和既有 `CheckSimulation` 验收：未日结时 IC／库存审计标记尚未计算，避免默认零值误导；补充月／年实际计数、有限投入先满足前项、有效入队后出现非法分配的整笔回滚，以及未冻结 1000141 调用前面的 neutrality 修改也不得提交。没有新逐字段探针、引擎领域分支或地图／原生 GUI 几何修改。
- 旧测试窗口 512 正常关闭后集中构建 Release，日志 `round4-checkpoint-build.log`；本批集中范围为 CTest 1..84，日志 `round4-checkpoint-ctest.log`。此处只记录本批结果，旧 60/60 留在 §4.60 作为历史。
- 原文编码、逆向目录和既有工作树增量保留；没有 Git 提交或标签。最终数字、校验和、窗口与问题修复记录在本节续记，状态摘要见游戏开发概览和 `NATIVE_INTEGRATION_CHECKPOINT.md`。
- 集中初验 83/84、1004.78 秒。唯一失败 `native_gui_binding_probe` 是旧断言：JAP 仍期待宽 232，而当前原文为 256×398；CHC 仍期待 242×264，而原文为 269×290。用户明确允许只同步断言，故仅更新该测试，GUI/GFX/纹理不动；GUI 文件 SHA-256 保持 `423c0ca9033fe33cb233a7842fcb6f87bc39dde4f6ae5db5395d5990ba18b94b`。
- 初验全批结束后，用 `ctest --rerun-failed` 复验通过 1/1、0.71 秒；其他 83 项使用未改变的二进制已通过。本批当前 84 项合并全绿，不伪写成一次新的全批 84/84。原始失败和完整日志保留为 `round4-checkpoint-details.log`，复验详情为 `round4-checkpoint-rerun-details.log`。
- 日更新窗口本批 211.32 秒，新增月／年计数、投入优先级、多 Effect 准入回滚及未冻结原链调用拒绝断言全部通过。统一会话 402.05 秒、军事 123.47 秒、生命周期 109.53 秒、正式历史交互 158.36 秒、CLI 启动／重载 104.46 秒；没有用测试资金替代缺失历史初值。
- 1936.1.1 世界指纹 `4fef20461515f578e12745b74524db24`；两份 72174278 字节存档 SHA-256 同为 `79e34af9de6c66548e1ceb331562e101109227dd59add4ab1890237b883dc85d`。二进制／内容／证据哈希记录于 `round4-checkpoint-artifacts.json`，只保证匹配内容与格式的重载。
- 新版正常窗口 PID 57464 已核对 Visible=True／Responding=True，并查看实际截图 `round4-checkpoint-visible.png`；首次日结前明确显示未计算，不再以 IC=0／空缺口表误导。实际日更新 GPU 证据另存 `round4-checkpoint-simulation*.bmp`。截图仅临时调整辅助线程 DPI 感知并恢复，不更改系统设置；未改原生 GUI 几何或地图渲染。第四轮按调整范围封存，停止本轮工作，不启动第五轮。

### 4.62 第五轮运行时编制装配增量（2026-11-09，本轮未完成）

- 按授权关闭旧窗口 57464，补入缺失 cavalry_brigade／militia_brigade；从自用 TFH 文件读取，未覆盖任何已有兵种。来源与哈希见游戏开发概览，当前兵种 Definition 数为 48。
- 增加显式裸词角色参数、嵌套参数路径、声明式 war_with；带引号的 FROM 仍是普通字面值。缺角色 Trigger 遵循 Missing，Effect 拒绝整笔事务。controlled_by 仍读取实际控制关系，不伪称此次额外加入国家 active 门禁；显式国家 Scope 保持原有门禁。
- 用户授权的 IntegerRange 采用半开整数范围，分配前扣预算，反向范围／溢出或预算不足拒绝；instantiate_graph 先创建所有节点再执行初始化。沿用词法上下文与 v8 动态 Entity，不在 Kernel 添加军队、战争或国家分支。
- 通用 instantiate_assembly 使用现有 assembly 声明和源文档；运行时 prototype 必须挂载在既有 entities 模板路径下。最初放在 native/entities 导致定义未被装载，已移至 `units/entities/runtime_node.dentity`，同步实际包摘要。没有放松包摘要门禁。
- 临时国家 Effect 借用 rhineland 上下文时原先没有 world 声明，导致分配计数器角色无法解析；补显式可选 world 角色，由应用从同一主世界注入已声明角色，不猜 FROM／THIS，也不创建隐含世界单例。
- 真实 19A 图首次执行触发 instruction budget exhausted：四个节点都查询 province 5745，每次重新扫描同一省份集合。绑定阶段按实体类型／身份组件／字段／值类型／规范值去重外部引用，在本图创建前解析一次，随后复用词法绑定；不提高预算或建立持久化缓存，先前事务写入仍可见。
- 初期测试代码错误包括持久化类名、集合表达式被误包为常量、夹具程序名称分隔符及 Missing 断言，均已修正。两个新 authoring 诊断不仅要登记，还须保持静态表字母排序；最终该回归通过。中途取消的并行窗口运行、异常退出和构建失败后的旧二进制输出不计作通过。
- 最新 Release 构建通过。针对性 4/4、0.62 秒后，最终集中回归 **83/84、26.53 秒**；唯一失败 `world_map_content_probe` 比较的是旧 emitter 生成的地图合同 manifest 与现有 manifest。当前目录还含既有 buildings／base_values 手写合同，emitter 不生成这两项；本批没有地图变更，不通过重生成覆盖当前合同。原始失败保留，不宣称全绿。整体 diff-check 仍报告此前 production_share／research_allocation 两行的尾空格，未为清警告改写其内容包。
- 实际窗口专项 `--round5-smoke` **通过，退出码 0**。检查真实历史战争关系、19A 的完整 12 节点、重复实例身份、保存重载和继续实例化字节一致、父事务回滚节点及序号，以及缺文件／目录逃逸／未绑定 military_construction 严格拒绝；恢复初始世界后显示原生 Event／球形地图并退出。`round5-assembly.bmp`、`round5-assembly-map.bmp` 已实际查看。
- 证据位于 `Project-Dillen/build-render/round5-final-build.log`、`round5-core-regression-final.log`、`round5-runtime-tests-final.log`、`round5-window-final.log`。本次不是完整窗口组的全量重验，也不是第五轮完成；conquer、军事生产载荷和陆战主链仍明确未完成，不转轮次、不提交 Git。
- 新版正常交互窗口 PID 65856 已打开并核对 Visible=True／Responding=True；`round5-visible.png` 已查看，原生 Event 和球形地图均可见。标题明确为 Integration in progress，侧栏仍复用第二轮检查面板。正常窗口留给用户，未自动执行测试装配；截图仅临时修改辅助线程 DPI 感知并恢复，没有更改系统设置。

### 4.63 第五轮收尾推进：战争事务、角色传播及地图摘要（2026-11-09）

- 用户明确要求完成全部第五轮，当前未完成，未封存或进入第六轮。本节记录实际增量，不把余项改为“以后再做”。参考仅使用已有第五／七／十轮报告与保留导出；具名离战和移除旅核对 `009B80C0`／`009BBF10`，同盟双向回调核对 `00A46A40`／`00A46BF0`；没有新注入观测，也未改逆向目录。
- 新战争通过声明式 world 序号＋通用延迟实例原型创建，不按国家组合预造实体。原型声明最初写成不支持的 instantiate，已改为 `instantiate_initially = no`；真实开局不会自动多一个空战争。只接受原链已用的 target／attacker_goal.casus_belli=conquer，不借解析名称猜其他目标。
- `end_war` 的具名目标是离战方，不是当前 Scope；复用现有战争离开声明的占领清理。当前尚未补附庸联动，不能声称完整战后结算。移除旅按名字而非兵种，稳定遍历只删首个匹配；内容侧临时标记在同笔事务开始／结束复位，失败整笔回滚。
- 首次集中检查暴露包摘要生成脚本把 `.gitkeep` 算进了外交合同摘要；修正为与实际解析输入一致，未禁用摘要检查。随后 `native_event_session_probe` 检出 world 传播新增后舰队事件目的端无该角色；补显式可选声明并验证传递，不放宽 Kernel 对未知角色／错类型的拒绝。
- 地图红项根因为生成器遗漏现存手写 buildings／base_values 合同。增加显式附加合同输入，在写 manifest 前纳入摘要；保留字节并测试重复生成稳定、大小写冲突、目录穿越及 Windows ADS 拒绝，拒绝发生在清理目标之前。真实地图包与渲染未重写。
- 最新 Release 全量构建成功；同一集中集合重新执行 **84/84，24.47 秒**，日志 `round5-close-build-final.log`／`round5-close-regression-final.log`。初验 5/6、随后 83/84 等失败保留在中间日志，不累加通过数。专项真实窗口结果及新版人工窗口状态在根开发报告单列，不使用已关闭 PID 65856 冒充现行窗口。
- conquer 冻结全闭包、流亡／附庸、分兵、军事生产载荷、陆战仍是本轮剩余实现。已询问是否允许表达式上限的通用整数抽样；在答复前没有增加游戏专用随机逻辑或固定骰点。未提交 Git；已有 production_share／research_allocation 两处尾空格未为清警告改写。
- 最终 `--round5-smoke` 退出码 0、178.14 秒，日志明确输出 DIPLOMACY／REMOVAL／INDUSTRY／ASSEMBLY 四组通过；它不是四次逐字段探针，而是同一启动世界、同一窗口的集中事务检查。帧缓冲截图已查看。正常窗口 PID 66392 另行启动，不执行验收注入；Visible=True、Responding=True，`round5-close-visible.png` 已查看。截图只临时切换捕获线程 DPI awareness 并恢复，不修改用户级设置。

### 4.64 第五轮整数抽样、原生 RNG 初始化与明确初值（2026-11-09）

- 用户批准必要通用抽样。`sample_integer` 使用显式流、正 Integer 表达式上限、词法结果绑定；与权重分支共用 rejection sampling，拒绝候选逐次扣预算，计数溢出或后续失败不提交。既有 `semantic_object_probe` 增加大上限、拒绝采样、事务内动态上限、预算逐档失败、越界词法引用、计数耗尽、普通／隔离 Algorithm 和保存重载续跑检查；没有另建逐业务探针。
- 原生世界原来没有初始化 `random_list` 所需的 `dillen.events.effects`；通过独立 world 初始程序声明 seed=0，只在新世界运行。内容命名与种子不进入 Kernel，load 恢复存档状态，不再次执行初始化。
- 对照逆向分兵与构造发现国家历史未声明所需人力／不满度；已询问，用户选择显式默认 0、历史覆盖。仅两项改默认，国家挂接 sentiment 和历史 dissent；其他资源不赋零。没有把 `004C8A40` 清零当作完整开局的逆向结论。
- 首次集中回归 80/84：三个失败因更新内容后尚未同步合同 manifest；一个新测试混淆声明／调用 Source Map。修正摘要并将断言区分为 Effect 声明 source=700、参数与调用 source=701，没有放宽实际绑定或删诊断。最终同一集合 **84/84，23.48 秒**，日志 `round5-rng-regression-final.log`；Release 构建见 `round5-rng-build-final.log`。
- 第一次真实世界启动拒绝 history 摘要，临时脚本复算与实际 Source Layer 摘要不一致。以 Authoring 对实际输入字节计算出的摘要同步 manifest，保留严格冻结检查；未编辑历史原文或关闭摘要验证。最终 `--round5-smoke` **退出码 0，222.52 秒**，新增 STATE／RNG 检查与既有四组事务全部通过，日志 `round5-rng-window-final.log`。
- 实际 GPU 读回 `round5-assembly.bmp`／`round5-assembly-map.bmp` 已查看，国家面板显示 manpower=0、dissent=0，其余未给库存未伪造。测试恢复原始世界后退出，正常交互窗另开；旧 PID 66392 已关闭，当前进程核对写入根报告。
- 第五轮未完成，不封存、不转轮次；通用抽样不是分兵、陆战或完整 conquer 已接通的证据。没有改地图渲染、GUI 几何、原生 GBK 内容或逆向目录，没有 Git 提交。
- 新版正常窗口 PID 62540，标题仍为 `Dillen Round 5 - Integration in progress`。Visible=True、Responding=True；实际 HWND 捕获 `round5-rng-visible.png` 已查看，原生 Event、球形地图与国家人力／不满度可见。仅临时切换捕获线程 DPI 并恢复，没有更改系统设置。

### 4.65 第五轮调整范围收尾与功能移交（2026-11-09）
- 用户最新要求是评估余项、能收尾则收尾、不能收尾按功能分轮，替代此前“不准移交”的进度约束；不替代机制自定义、缺失数据和未知业务严格拒绝。只封存事务／装配基线，不宣称完整第五轮原玩法完成。
- 只读核对逆向总索引、最终总结领域 3/4/5/7/9、最终遗留表 P03-01/P03-02/P05-02/P05-25 和 Ghidra 保留索引，并与当前声明／主世界挂载对照；逆向闭合不代表 Dillen 已实现。陆战／分兵／外交即时结算归六，实际修正归七，军事生产载荷归八，人物和长期占领归九，conquer 全闭包集成归十；细分门槛写入主规划与根开发报告，不在本轮展开这些机制。
- 本次代码只改 `apps/event_test/main.cpp` 的既有集中验收及状态提示、`session_map.hpp` 窗口标题。新增三种未定义 Effect 和未冻结 `1000140` 调用拒绝检查，前置合法 `dissent = 1` 也必须不提交；保存字节与基线相同。没有新增探针、Kernel 分支、内容机制或同义空操作。
- 首次构建 `round5-checkpoint-build.log` 遇 LNK1104：旧窗口 PID 62540 占用可执行文件。核对进程路径后正常关闭该窗口，没有强制终止其他进程；重新全量 Release 构建成功，证据 `round5-checkpoint-build-final.log`。集中相同集合 **84/84、28.89 秒**，证据 `round5-checkpoint-regression.log`，不累计旧数字。
- 实际 SDL/OpenGL 世界验收 `--world 1936.1.1 --subject CHI --round5-smoke` **退出码 0、344.95 秒**；BOUNDARY／STATE／RNG／DIPLOMACY／REMOVAL／INDUSTRY／ASSEMBLY 全部通过，日志 `round5-checkpoint-window.log`。期间持续产生阶段输出并消耗 CPU，没有将较慢装载误报为死锁，也没有趁收尾扩做性能工程。
- 新增诊断分别为 `native_binding.effect_undefined` 与 `native_binding.effect_resolution_failed`（目标不在冻结规则集）；旧有缺来源、目录逃逸和未知 `military_construction` 拒绝保持有效。实际 GPU 读回 `round5-assembly.bmp`／`round5-assembly-map.bmp` 已查看，原生 Event 与球形地图同窗可见。
- 未改地图渲染、原生 GUI 几何、原文编码、逆向目录；不提交 Git，不启动第六轮。前述 §4.62–4.64 保留当时未封存的事实，当前进度以本节和根开发报告最新记录为准。
- 新版正常交互窗口 PID 61292，标题 `Dillen Round 5 - Transaction / Assembly Checkpoint`，Visible=True、Responding=True；实际 HWND 截图 `round5-checkpoint-visible.png` 已查看。捕获辅助线程临时切换 DPI 感知并恢复，不改用户设置。产物清单 `round5-checkpoint-artifacts.json` 保存 25 个选定文件的 SHA-256；不包含全工作树摘要，也不把进程将来持续存活作为保证。

### 4.66 第六轮军事状态与图查询接线（2026-11-09，进行中）
- 用户批准带预算的通用图查询和明确的兵力／组织度基础初始化；没有批准以演示分兵或简化战斗替代本轮完整玩法。当前交付与欠项见根开发报告第六轮，不能把 84 个基础回归通过解释成陆海空游戏已完成。
- Graph Scope 共用解析器、类型解析及事务暂存世界；非负固定点 Dijkstra 可重松弛、稳定同权排序，支持闭包与有序路径。节点／执行预算、零代价环、双向关系及暂存结构变更在既有回归中核对。深度诊断新增后初次集中回归提示冻结诊断清单未登记，已补齐并重跑。
- 初始声明误用比较符 ge（语法应为 gte），真实加载严格拒绝，没有放宽语法。Object Reference 读取原先只支持非引用成员；补齐明确 reference_kind／reference_type 后，可直接通过原 OOB 的类型化引用读取兵种默认值，无需每个单位扫描全部兵种。runtime load_oob 的 after_assembly 下降为同笔事务后续 Effect，使用同一初始化操作符。
- 新可选政府／军事字段暴露既有不一致：创建实体允许缺字段，但保存候选校验拒绝 Null。修复通用可选字段校验和类型化读取：非 required 缺失可保存重载，读取为 Missing；required 缺失仍拒绝。既有 semantic_object_probe 新增缺失／引用种类／类型／重载检查；没有补空串或零绕过存档。
- 第一次真实状态检查因上述存档问题失败，报错原先只写 cannot save initial session；改为携带 persistence／codec 原因。修复后窗口检查又指出测试把“初始化不重复写状态”误当“外部命令序列号不增加”：调用即使无写入也占提交序号。现断言初始化返回空写入集及不会治疗现有损失，保存重载仍逐字节检查，未改命令序列规则。
- 最终集中回归重新选择上一轮相同 **84** 项，**84/84、28.01 秒**，日志 round6-regression-final.log；早先筛选表达式漏掉单数字测试编号，实际为 81 项，不将那次当作完整集合。全量构建日志 round6-build-final.log。新增测试均复用既有目标，没有另建逐业务探针。
- 经用户许可核对路径并正常关闭第五轮 PID 61292，未强制终止其他进程。第六轮真实窗口专项 **退出码 0、219.04 秒**，round6-window-final.log：1340 个初始化单位，262 个显式 strength、1078 个默认 strength；本日期没有显式 organisation 样本。19A 装配、损失不被初始化治疗、真实编制图只读与保存重载通过，最后恢复初始世界。
- round6-foundations.bmp／round6-foundations-map.bmp 两张实际 GPU 读回已查看，Event／球形地图／同一世界部队信息正常；旧调试侧栏标题仍显示 ROUND 2，不更改原生 GUI 几何。正常窗口另行启动，进程与截图记录在根开发报告，不把测试注入世界交给玩家。
- 正常交互窗 PID 65472，标题 Dillen Round 6 - Military Integration In Progress；真实 HWND 可见且 Responding=True。已查看 round6-interactive-visible.png；捕获线程临时调整 DPI 感知后恢复，未更改用户设置。初始历史加载在建窗前执行、仍耗时较长，本批未把无 HWND 的加载阶段误报为已打开窗口，也未扩做性能重构。
- 首次桌面矩形捕获受到其他窗口遮挡，未作为 Dillen 视觉证据保留；改为对目标 HWND 使用 PrintWindow，覆盖无效截图并重新查看，确认标题、原生 Event、同源球形地图与政府／阵营显示。
- 复核发现已有 ProvinceCentroids 使用同一索引栅格及圆周均值，之前询问“没有中心”的前提过强。后续逻辑距离应复用它并定点化／冻结来源，不能受显示 bend 或相机半径影响；当前尚未装配权威边距，不能声称寻路业务或移动已接通。只读引用第五／六／七轮报告和保留 Ghidra 文本，没有改动逆向目录。

### 4.67 第六轮权威度量与本土行军验收（2026-11-11，整轮仍在进行）
- 当前交付和债项以根开发报告第六轮为准；本节覆盖 11 月 9 日中断前的增量和本次恢复验收，不把 §4.66 的“尚未装配度量”当作最新状态。没有扩到战斗、外交通行或其他轮次。
- 省份圆周中心计算抽取到中立 map adapter，显示包装仍保留原 raster 有效性检查；导入生成 center_x／center_y／wrap_width／has_position。冻结精度与 Decimal 两位小数契约一致，生成物仍通过既有 world_map_content_probe 与原始栅格逐字节核对；只同步 geography、实体表及对应摘要，未重写纹理或改省界／岸线。无有效圆周方向与无像素在既有 centroids 回归内明确区分。
- 路径邻居需要控制权量词，故 Scope where 复用既有 Predicate；解析、类型解析、静态闭包和事务暂存执行均接入同一路径。可达闭包可过滤，带目标路径禁止后置过滤。小时声明最初用 ComponentOwners 作为 Graph 起点，因没有静态 Entity 类型被正确拒绝，改为声明明确的 force.node EntityType，没有放松引用类型检查。
- 首次内容装配失败源于新声明将结构化表达式写成 member/key，而正确语法是 field/name。此前解析器在此处返回 false 却没有细项诊断；现补 semantic_object_field_expected 及冻结诊断回归，并为原生绑定／Context 编译失败补上来源名称兜底。没有添加语法别名或放行无效正文。新增诊断测试一度误用了旧 set_field Effect 名，修正测试为已存在的 set_component_field 后重新集中运行。
- 回归还查到“无 type 的叶单位被过滤掉后，剩余已知单位让整个编制看似可动”的风险。声明显式把 regiment／ship／wing 纳入完整性校验，未初始化／缺兵种拒绝；每个成员必须实际有唯一一致的所属国，不以 All(empty)=true 放过孤立成员。已加入现有真实世界验收，不新增逐字段探针。
- 2026-11-11 原生内容新增 halt：有效所属国可取消移动或 blocked 订单，清空路径／进度／余量而不改位置、兵力或归属。现有测试扩展为错误 actor 拒绝、途中取消、取消保存重载、重新下令回当前位置、阻断后取消；同时继续核对整树位置、同 tick 2 边余量、行军中改隶拒绝、缺兵种拒绝、途中重载后相同续跑。
- 全量 Release 构建成功（round6-orders-build.log）；同一集中集合 **84/84、32.55 秒**（round6-orders-regression.log）。真实世界 **退出码 0、267.25 秒**（round6-orders-window.log／round6-orders-timing.log）。样本 CHI 第166师 13302508363455051946，从 7447 到 5400，速度 0.24，26 小时；高速／缺兵种／控制权变化为明确测试注入，测试退出前恢复，不是改原生开局。
- 中断前进程 69728 后续成功完成，旧计时 146,244 秒包含会话中断／等待，不当作性能退化或死锁证据。旧正常窗口 66240 经路径核对后正常关闭；本次新版窗口 PID 75156 可见且响应，实际 HWND 截图 round6-orders-interactive-visible.png 已查看，GPU 两张读回也已核对。正常窗口已有用户交互，不重置其状态。
- 尝试额外验证系统键盘输入时，目标窗口没有取得前台，输入脚本在保护检查处退出；未发送按键、未创建计划中的基线存档，不能将其写成已完成的操作系统热键自动化测试。真实 SDL 窗口、地图交互和声明命令的集中验收已通过；没有绕过前台限制向其他程序输入。
- 正常窗口部队面板现显示下一省份／边长，并标明节点军事值不是编制汇总。原“ROUND 2”调试页标题未改；原生 GUI 几何、GBK 原文、逆向目录均未动。本轮不提交 Git，下一项仍是陆战，不把本土行军完成写成第六轮完成。

### 4.68 第六轮调整范围封存与边界回归（2026-11-11）
- 用户确认只封存已实现部分，功能移交和开发顺序统一写在根开发报告／工程备忘录 §4.5.6；本节只记录技术收尾。§4.67 末尾“仍留第六轮”的进度限制不再是最新授权。
- 行军声明只检查静态 maximum_speed 为正时，乘 0.08 后仍可能量化成 0；动态速度若为 0／负数，小时程序原先可能一直保留 moving。本次在命令暂存计算之后强制要求速度大于 0，失败整笔回滚；小时有效性检查同步要求速度为正，否则 blocked、保留路径与位置。未添加任意最低速度、未修改 Kernel 定点契约。
- 在已有 CheckMovement 中增加明确 0／-0.01 运行字段注入，检查下一 tick 阻断、不动位置、不丢路线、blocked 保存重载一致。没有假称真实开局包含零速度兵种；命令量化守卫由源码核对，窗口注入覆盖的是运行时非正速度分支。
- 同一真实窗口回归补验 split_troops、form_government_in_exile、create_vassal、未冻结 country_event=1000140：前三项诊断为 effect_undefined，末项为 context call target not frozen。合法前置 dissent=1 也不提交，保存字节维持原样，延期不是空操作支持。
- 旧窗 PID75156 有用户交互状态，未得到新一轮关闭确认，故保留而不重置。MSBuild 对应用目标使用独立 OutDir、BuildProjectReferences=false，链接既有未改动的 Release 库；12.05 秒、0 警告／0 错误。只将其记录为应用增量构建，不冒充整仓重编。新二进制为 build-render/round6-checkpoint-bin/dillen_event_test.exe。
- 为避免 CTest 指向旧 exe，原84项集合中83项照常集中执行（83/83、25.76秒）；event_interactive_check 用新版 --check 单独执行（1/1、9.79秒），合计同一84项。未新增逐字段探针，未重复计数。构建、回归、交互日志均为 round6-checkpoint-*。
- 真实世界 --round6-smoke 退出0、344.26秒；1340单位、动态装配不回血、途中存档续跑、26小时行军、两边余量、停止／改道、未知源与权限／无效速度检查均通过。本次同时保留旧窗并启动新正常窗，耗时仅作实测记录，不作为独占环境性能基准。
- 本次两张 GPU 截图 round6-checkpoint-event.bmp／round6-checkpoint-map.bmp 已查看；正常窗 PID74332 标题 Domestic Movement Checkpoint，可见且响应，目标 HWND PrintWindow 截图 round6-checkpoint-visible.png 已查看。旧窗仍在，不把新初始世界当作用户旧会话迁移；未再次尝试系统键盘注入。
- help 补齐 subtree/move/halt/tick 和未实现战斗／完整外交提示；只改测试窗标题，不改原生 GUI 几何或地图。选定源码／声明／二进制／证据哈希落在 round6-checkpoint-artifacts.json；不作为全工作树备份，不提交 Git。

### 4.69 第七轮取整／聚合与实际修正读取（2026-11-11）
- 用户批准基础配置、通用 floor 和 Scope 表达式聚合。新增递归 IR 节点分别在解析、静态绑定、运行时、Query、Native 参数替换及静态依赖选择中贯通；不能只在执行器增加分支。Native 替换／解析时复制聚合子树，避免同一模板两次绑定共享可变节点。冻结依赖遍历对共享聚合节点去重，编译／执行深度和工作预算保持约束。
- floor 若先 DecimalToInternal 四舍五入再除整数会把 2.99999 变成3，并丢掉负微小值的向下取整。本批改为对有限 Decimal 明确 floor，先检查 int64 范围后转换；Integer 不经浮点转换。现有回归覆盖正负边界、最大整数保持、最小 Decimal 整数及溢出，未改变字段存储精度。
- 聚合每次迭代重算表达式，退出恢复词法 frame；同事务先写 count=7 后对三个成员读取可得21，后置拒绝整体回滚。Missing/Empty 可按声明跳过，但类型 Fault 不可吞；require_one 不强制数值，sum/min/max 必须数值。Query 表达式与其他终点冲突严格拒绝，文法变化仍影响原始节点 Presentation 指纹。
- 现有日更新实际消费国家事件 Modifier 的 global_ic／global_resources。资源倍率在省份基数汇总之后、国家基础 IC 配套资源加入之前；参考 phase_04/economy_daily.txt 第三节及 phase_07/economy_politics.txt 第六／八节。查询仍过滤 expires_units >= 当前时间，不依赖物理清理先后；不新建权威修正缓存。其他未实现修正来源不能据此声称已经汇总。
- 开发期发现 graphDepth 变量名接错、诊断冻结清单排序和测试显式 bool 转换问题，均已修正。第一轮三项检查为2/3，修正后四项4/4；最终同一现有集合84/84、30.87秒覆盖这些检查，不合并成88项。最后构建日志 round7-final-build.log，回归 round7-final-regression.log。
- 最终真实读取窗口退出0、100.82秒：原生 Effect 添加0.08永久和0.05计时IC修正，CHI日IC从21到23.73，时限边界有效、下一小时失效，移除／重载、资源增产和原生叶节点攻击读取通过。初次开发期窗口日志错误沿用了 ROUND1 标签，最终已改为 ROUND7 READINGS；不把首轮旧标签当作额外验收。缺省海军属性的空诊断补为 Expression Query value is missing。
- round7-readings.bmp／round7-readings-map.bmp 为实际球面地图与查询视图，均已查看；没有画战斗图标或新造 GUI。最终正常窗口PID69264，路径为 build-render/apps/event_test/Release/dillen_event_test.exe，Visible／Responding均为True，HWND截图 round7-visible.png 已查看。该窗口另开初始世界，不继承旧窗状态；旧74332已按授权正常关闭。
- 本批只完成支撑能力及实际读取消费者，没有完成陆海空战斗。剩余范围仍归第七轮，统一见游戏开发报告；逆向目录、原始GBK及地图几何未改，没有Git提交。

### 4.70 第七轮陆战状态、损失与显式撤离（2026-11-15，整轮未封存）
- 接续 §4.69 的通用能力，新增原生战斗 Component／关系、动态实例与小时调度声明，复用 world 实例序号、事务内读新值、独立 RNG、静态 Definition 汇总及既有距离／移动。公式与门禁全部留在 Dillen-Game；本批未改 Kernel、地图几何、GUI/GFX 布局、原始 GBK 或逆向成果。
- 参考入口为 phase_05/combat.txt、phase_06/naval_air_combat.txt 共用框架和 phase_07/land_units.txt 更正。采用先累计再落地、后来射击能见前面待结算兵力损失、四小时门禁、总兵力和平均组织度阈值；没有把陆军落地比例套到尚未实现的海空战斗。基础补给／天气／经验／将领配置仍明确标记为配置，已有历史经验和国家 Modifier 参与。
- 开发期错误：最初引用并不存在的 war.state.active，已改为双方处于相反参战关系；复合条件误写进仅支持平面比较的 filters，改为既有 where；生成式修改曾误把 value_kind 匹配成赋值，已恢复射击数表达式。都由真实世界加载诊断发现，没有给 Parser 加业务特例或放宽文法。首次伤害测试为 25.32，早于历史经验与撤离扩展，不作为最终结果。
- 实际 CHC 领土未满足“同时邻接 CHI／CHC 两条退路”的测试假设。改为明确记录的 fixture：移动真实编制并临时指定两个真实相邻出口的控制权，保持所有权、兵种属性和原文不变；不把 fixture 当作原生历史事实。普通 engage／retreat 命令不注入位置或控制权。
- 自然样本在四小时后守军被歼灭，旧验收只接受 awaiting_retreat 的断言不完整。修正为严格分别验证自然歼灭（编制删除、参战关系清空、重载）与存活败退。自然歼灭时，另恢复开战存档、显式设置待撤离状态测试撤离；日志标记为独立 fixture，不伪称自然存活或通过改战斗公式迎合测试。
- 本批 Release 构建成功，最终同一集中集合 **84/84、27.94秒**；真实窗口专项 **退出0、236.47秒**。自然样本攻方105315751858545903、守方833975463224391、战斗1518299093920627469，4小时7次命中、总兵力损失25.96；独立撤离27小时到达。覆盖错误actor、重复参战、停止／改隶拒绝、停战与单位消失清理、非瞬移撤离、所有权不变、RNG／存档字节一致续跑和最终初态恢复。日志 round7-combat-build.log、round7-combat-regression.log、round7-combat-final-window.log、round7-combat-final-timing.log。
- 当时自动选退路／无路消灭仍待确认；后续用户要求补齐参考通行依赖，不采用本国邻省简化，最新工作见 §4.71。同省双师不是敌境行军、多编制前线或海空战斗，余项仍归第七轮，不借本批测试封存整轮，不提交 Git。
- 两张实际 GL 读回已查看；正常人工窗口 PID17784 已核对 exe 路径和目标 HWND，标题 Land Encounter Checkpoint，Visible／Responding 均为 True，截图 round7-combat-visible.png 已查看。正常窗口没有自动建立 fixture，也不是从专项中间状态恢复；原生 Event 与球面地图继续共用权威世界。最后只读核验六个变更内容包的磁盘摘要与 manifest 一致。

## 4.71 第七轮通行依赖接线（2026-11-15，整轮未完成）

- 原参考静态链：004EF7C0 组合本国、宗主／附庸／兄弟附庸、同阵营、同盟、共同参战及定向军事通行；004EFA50 另处理省份所有者／控制者；005CE2A0／005CEFB0 检查退海舰队可用性和运力；005A2600 检查通过海域／陆省的封锁；005C5D50 选退路使用邻接关系评分，不是最近距离。证据基于 SHA a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47 的既有导出，本轮未开启新的 REA 调查，也未修改 hoi3_code。
- 日期边界补核：world_materialization_analysis.txt §9、005F1F40、005F3110 联合证明起日条目应用、止日条目撤销；历史装载按 [start,end) 筛选。不是只凭两个字段名称推断；不添加日后自动解约。
- 解析器使用复合字段身份（各段 escaped 后拼接，避免 A.B/C 与 A/B.C 混淆），日期字段复用正整数三元组读取。新增现有 static_definition_table_authoring_probe 用例验证移序身份、SourceSpan、非法／重复／缺失身份以及破损日期的拒绝。时钟在通用初始化程序之前建立，失败丢弃整个 staged session。
- 首次连接错误定位到公开日期函数误放匿名命名空间，已移至正确命名空间。初始真实启动又发现原文有重复同盟区间，RelationAdd 严格拒绝重复；改为内容中的幂等存在检查，没有放宽 World 关系不变量。初始程序错误诊断现包含具体 Effect 失败信息，避免只报程序名。
- 历史包摘要按引擎实际 Source Layer 分类计算结果更新；不能用磁盘上所有 .txt（含未被模板选入的文件）替代引擎文件集。其他变更包按原摘要规则更新。
- 重复授权为幂等的世界变更，不是“从未执行命令”：运行时仍记录成功命令序号。测试从错误的整个存档字节不变要求，修正为成功、零 Effect 命令、零变更和世界 revision 不变；没有为了测试改掉运行时命令契约。重载续跑仍单独比较完整存档字节。目的地敌军兵力按合计而非逐成员检查，并用两支各 0.6 的显式 fixture 验证；未初始化敌军仍拒绝通过。
- 用户授权补入 10 份实际 OOB 引用而缺失的海军定义，均来自 tfh/units；新增文件保持显式数值，未覆盖旧定义。extra_amphibious_defence 是对象而非数值，已按原文子键声明；只登记静态资料，未伪称两栖加成公式已执行。
- 本批集中验收及最终窗口状态统一见根游戏开发概览。新的外交测试明确使用临时控制权／关系布置，核对方向、各关系分支、撤权、敌军合计兵力门禁及重载；之后继续已有陆战专项，最终恢复原世界。不将 fixture 当作自然历史事实。
- 最终 Release 构建成功、集中 84/84（30.35秒）；最终联合专项 PASS，标准错误日志为空。追加 `--keep-smoke-window` 后，专项结束恢复原世界并保留 PID20812，Visible／Responding 均为 True，实际截图已查看；不是以仍运行进程冒称 exit=0。最终证据为 round7-passage-final-window.log／round7-passage-final-error.log，旧 world/timing 日志保留中间失败以便排查。
- 当前仍缺港口海域连接、封锁、完整省份准入例外、船载运力／已载部队及运输失效处理；自动退路评分与无路结算未接通。用户要求的是完整依赖，这些没有被移出第七轮或标为已完成；未改渲染、原生 GUI 几何、既有 GBK 文本或逆向目录，未提交 Git。

## 4.72 第七轮显式邻接、封锁与所有者通行（2026-11-15，整轮未完成）

- 本次继续只读既有导出。0048E520 将 river 编为2、sea编为1、impassable编为3；原先报告把1/2一并推断为河流不够准确。直接核对 SHA a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47 的015BE2E8字节为 sea，结合005A2600区分海域敌舰和陆省敌对控制方；canal 不擅自当作 sea。没有写逆向目录。
- 原行军仅遍历 map.borders，因此显式海峡根本无法进入路线。最终复用 Scope relation.types 合并 borders／connection，通用执行器去重和稳定排序。开发中曾尝试通过初始化程序复制导航关系，已完整撤掉本次新增的临时 Schema／表／初始化文件；最终没有重复导航图或额外初始化阶段，不修改既有地图源。
- 新规则同时进入路径邻居过滤、显式撤离和逐小时到达前重验。舰队须为敌方、非撤退且有子节点才构成海域封锁；移动不等于撤退。withdrawing 是内容字段，显式撤离置位，到达／停止／普通新命令清除。通用保存机制直接保存该字段。
- through 列第153行起的河流记录存在空单元格；全部声明为必填 Integer 会使真实来源装载失败。改为可选 Integer＋声明 empty=omit，不修原 CSV、不补0。解析器只允许 optional field/document_field 的显式省略，保留空格／非空坏值／空块／严格重复的错误，last 下空值删除此前值；已有静态 Definition 测试增加对应用例。
- 所有者友好且所有者／控制者不交战的通行分支取004EFA50。初版接线把出发门禁的 owner lookup 误绑到尚不存在的 destination，冻结诊断定位 native/movement.dsource:57；修为 origin，路径节点仍为 next、逐小时与撤离目标仍为 destination。不是放松命名 Scope 校验。测试明确让中立省的 owner／controller 分离后重验，随后恢复。
- 真实海峡专项使用1434↔1435／through10518，验证它不是栅格接壤；fixture 隔离其他出口，验证新下令拒绝、途中新增封锁、空／友好／撤退舰豁免、失败字节不变和相同 tick 重载一致。不是原生历史舰队自然作战，也不是海军航行／登船测试。全部恢复初态后续跑既有陆战验收。
- 最终构建成功，集中84/84、32.83秒；最终联合窗口专项 PASS，标准错误为空，约269秒包含监测间隔。自然陆战4小时／7命中／25.96损失及独立败退 fixture 27小时保持通过；不把 fixture 误算第二场自然战斗。最终证据为 round7-crossings-final-window.log／round7-crossings-final-error.log、round7-crossings-regression.log、round7-crossings-build.log。
- PID42248实际可见且响应，HWND截图 round7-crossings-visible.png 已查看；两份 round7-combat GL 读回是相同的开局查询画面，不宣称两个不同军事场景。源码和声明存在的当前真实缺口继续记在根开发报告；本次未封存第七轮、未移交未完成业务、未提交Git。

## 4.73 第七轮调整范围封存与第八轮定点建设（2026-11-15）

- 用户本次授权评估后封存可交付部分、余项按功能移交并启动第八轮，替代此前全部余项留在第七轮的限制。完整移交表写入主备忘录§4.5.8和根开发报告；港口／船载／补给归八，自动退路／敌境行动／多编制和海空战斗归九，外交／conquer归十，AI归十一；十四／十五轮不兜底核心玩法。
- 只读phase_08建设／科技报告与phase_15最终状态：00544EF0给出建成与排队容量，00485BD0给出完工加一级；P08-10拥有省份数及P08-12取消退款已闭合，P08-11特殊建筑槽、P08-13项目系数仍不明。没有修改逆向目录或把旧ABI复制进Kernel。用户确认失控施工保留进度暂停、恢复后继续。
- 新operator queue_building_at使用两个显式参数province/building，目标存Entity Reference；复用country.projects和map.buildings.levels。同一实体图做所有权／控制权／陆省门禁与排队容量计数，日更新前复查，完成追加installed账本并更新同一个省份Object；旧无目标项目不自动落地。当前六类普通建筑白名单是原生内容声明，不是Kernel分支；港口／抵抗／核与火箭前置尚未接入，严格拒绝。实践和科技等完整公式仍是第八轮余项。
- 第一遍C++构建误用WorldTransactionResult.message，改为真实API对应的fixture失败诊断；未改变运行时返回契约。第一次集中回归82/84，两个失败均由新内容把Semantic Object写成值对象简写引起（source_layout.dsource:274）；改为field={name=... value=...}，未放松解析器。随后全量同一84项重跑全部通过，25.11秒。初始失败不计入最终通过数。
- 最终Release构建通过，9.85秒；round8-construction-build.log和round8-construction-regression.log。关闭已核对路径的旧Dillen PID42248，不影响逆向或其他程序。构建验收不逐字段跑探针。
- 联合窗口最终PID34796，启动18:48:30，最后两个framebuffer约18:53:01，约271秒；round8-construction-window.log含第七轮PASSAGE／CROSSINGS／LAND DAMAGE及第八轮CONSTRUCTION／WINDOW PASS，round8-construction-error.log为空。保持运行并非exit=0；同步测试阶段不响应输入，结束后Visible和Responding均为True。
- 第七轮自然陆战仍为4小时／7命中／25.96损失；27小时显式撤离是独立败退fixture，不冒称自动撤退。均恢复测试前世界后进入新建设专项。第八轮显式注入四类库存10000和临近完工179.5天，5708省land_fort由0到2，核对投入中、blocked、恢复和installed状态的重载／续跑字节一致；额外一天不重复落地。最后恢复installed checkpoint供交互，不是自然180天模拟，也不是新增资源初值声明。
- round8-construction.bmp是省份等级查询，round8-construction-country.bmp是国家完成队列，两者不同且已查看；round8-construction-visible.png为实际HWND截图。原UI卡片标题仍沿用ROUND2，未更改原生GUI几何；窗口标题为Round8。~控制台province 5708／economy CHI可继续复核。
- 本批未改Kernel、渲染几何、GUI/GFX、原始文本编码或逆向成果，没有Git提交。git diff --check所报source_layout.dsource旧production_share/research_allocation行尾空格在本批前即存在，未借机改无关内容。当前大工作树含前轮增量，不能把git总diff当作本批修改量。内容指纹已同步，旧指纹存档迁移未作承诺。

## 4.74 第八轮整轮集成排错（2026-11-15，未完成验收）

- 图距离测试误调用不存在的ComponentStore::FindField，集中构建定位后改为Find＋已解析slot；没有为测试新增引擎接口。`round8-integrated-build.log`为失败记录，后续build-2至build-5为对应修复构建，最新build-5成功。
- 初次临时CSV审计漏掉definition.csv整行带引号的记录，得到2372港口；改用既有统一语法及ProvinceRasterImport的离线`port_link_import`工具后为2405，原2372海域选择不变。工具检查通过，36个不合格位置明确排除；不找“最近海域”，不修改栅格、positions或地图几何。证据`round8-port-source-check.log`。
- 并行内容曾将call_context当同步helper使用；运行时实际只排入ContextCallEvent，后续读取不能拿到返回值。已将实践计算在日事务内联，不改call_context契约。DispatchTick的各独立调用读取同一快照，不能通过spawn排序使补给看见同tick生产或船队写入，因此flow／convoy／consume合入唯一daily事务；移除其独立descriptor／schema／definition／spawn外壳，不保留两份活动规则。
- 修复声明文法：空Effect校验块、动态Object常量形式、非空List的item语法、不存在的list_element_kind字段。技术schema的7个混合大小写字段违反现有规范名校验，修为规范target、保留显式source映射；未放松Kernel校验。结构括号检查不替代原生Authoring编译。
- 新增业务component误放入受栅格emitter管理的map/contracts，造成重生成和字体／查询等回归失败。迁至map/area_contracts，保持原map/contracts生成内容不变。两个新strategic.dcomponent使用相同虚拟路径，导致国家包少算一个文件（实测缺此文件时SHA即9f19a983…），已将省份文件命名为province_strategic.dcomponent；不是简单把错误hash盖进manifest。
- `.ddefschema`属于Contract，新增生产／战略／船队／导航schema已放units/contracts，科技规则schema放common/static_contracts。收窄机制内容文件掩码，集成handoff移至Project-Dillen/docs/round8，避免说明文本被当原生输入。单位models源及科技递归声明进入显式挂载范围。
- 集中回归依次为71/84、81/84、84/84；最终`round8-integrated-regression-3.log`为26.26秒。此结果仅证明所选基础回归与既有GUI夹具，**未覆盖新整轮世界的可执行性**。实际启动`round8-current-startup.log`仍报科技嵌套OR未知，尚未越过该阻塞进入完整世界冻结／运行。后续修复必须重跑，不沿用84/84。
- 发现运输consumer一度无条件回退静态属性，而科技provider使用ready／effective字段；该回退未获用户批准，已要求去除并对齐真实来源。缺实际模型或有效属性必须拒绝，不以基础strength／organisation初始化授权推导其他属性都可补默认。
- 第八轮未缩减、未移交；军品／科技／补给／运输／战略战仍有真实实现缺口。没有本批整轮窗口PASS、没有新存档续跑证据、没有Git提交。用户待确认的原文等号修正与通用嵌套重复块能力尚不得写成已经批准。

### 本批最终集中复验与只读补证

- `round8-integrated-build-7.log` 构建成功；`round8-integrated-regression-4.log` 为最新 **84/84、26.11秒**。这是当前二进制与内容的所选基础集合，不是把regression-3重命名。实际启动重试 `round8-integrated-startup-2.log` 仍exit=1、7.72秒，首个错误仍为嵌套OR。未启动本批验收窗口，不把早期建设截图或旧存档续跑当作新结果。
- 同源包围盒扩展在现有RasterProvinceCentroid及emitter完成，原u/v/pixels运算不改；宽高按非回绕max-min+1，空省零。现有probe新增跨缝／稀疏／单像素／空省／重建清空检查。`world_map_content_probe --emit-temp` 先输出到build-render/round8-map-metadata，再经apply_patch更新geography、world实体表及两个manifest；四文件与emitter逐字节一致，world_map_content回归通过。1至4分档只在Dillen-Game规则内。
- 现有导出004E1AC0调用00A9CEC0，证实实践>6时必须开方。已修正一份helper和daily三份read（另两处是gain，不误替换），先将实践钳至非负；研究年限／最高等级缺省同步到入队与日更新。已有Decimal不等同于参考千分位逐步截断，未声称逐位等价。
- 运输消费者静态兜底已移除；provider补速度／航程字段及ready/status，仅在完整目录与实际组件可读时发布，国家修正缺口单列。船队生产曾自动将科技cost/time修正补0，与004FD590／600／670／6E0不符，已删除该写入；未知输入保持阻止投入。
- 最新只读补证定位首都邻省无限吞吐writer0049EAB0、补给分省0051AA80、燃油分省004F19F0以及网络／简化模式设置；产出标记不是库存净差，不能复制国家产量到每省。这些证据补入集成记录，但尚未冒称经济／补给已完整接线。
- 船队专项源码审计发现首都区域选池误缩为首都省、吞吐仍literal=no、required_ships缓存可能过时、分配边界与整笔日事务故障范围仍需修复；破交和自动维护未接入。已经列为本轮真实实现缺口，不能只给这些入口填数据就宣称成功。
- 两项待确认不掩盖其他实质欠项：即使允许修复等号和嵌套绑定，仍要完成军品／补给／运输／战略战及真实窗口闭环。未改原始GBK、渲染/GUI几何、逆向目录，未提交Git。并行子代理已收拢关闭，避免答复后继续修改工作树。

## 4.75 第八轮获准嵌套绑定修复（2026-11-15）

- 用户批准ArtilleryTechnologies.txt:112仅补等号、必要通用嵌套重复块收集／键名规范化。实际原文件UTF-8、无CRLF，末尾无LF；apply_patch补等号时也补上末尾LF。除这两处外，回退等号并移去该LF的SHA与原文件9435076b…一致；值0.5、层级和编码不变，未转写其他源文件。
- native_definition_binding新增字段级ValueReadOptions：key_case=lower_ascii只作用于递归Object成员键；nested_repeat=collect对Schema为List的成员按element解析每次赋值并append。原文不改、字符串值不折叠、source_field仍精确匹配；默认旧语义不变。收集List独立于duplicate_fields=last，不以覆盖消除重复条件。未知属性、错误模式、非结构目标及原有类型／必需／深度规则仍严格拒绝；没有新Kernel业务分支。
- 现有static_definition_table_authoring_probe扩充多层收集、不同大小写同键、空块与默认值、String大小写保留、同字段外策略不泄漏、标量冲突、未知成员／错误值、无部分输出及源位置诊断；既有集合内运行，不新增逐字段probe目标。6项相关测试通过后，集中84项通过；6项是子集，不重复计数。
- 内容Schema将allow.or、allow.and、allow.any_owned_province、allow.or.and、allow.or.and.not声明为List<Object>。入队及daily两个门禁使用相同验证／求值逻辑：多个OR彼此AND，单个OR内独立选分支；NOT不把缺值转成成立。源修复后glider_anti_tank_brigade.hard_attack新增对应Decimal声明，没有扭曲原文来适配旧schema。
- 最新构建round8-nested-binding-build-2.log成功；最新集中round8-nested-binding-full-regression-2.log **84/84、24.42秒**。初次完整回归29.14秒为去重生成selector前的结果，保留原日志。新增真实research窗口检查已经编译，但不在84个基础夹具的实际运行范围内，不能冒称其已通过。
- 真实启动越过科技绑定后暴露models/JAP - Ships.txt的seaplane_carrier.1重复。原文250／430两块五项数值及顺序相同，生成models.dsource还曾错误生成两个同key selector，使2条原文变成4次登记。已仅删重复生成selector；最终startup-2仍保留一条原文重复诊断、exit=1，覆盖规则新问题已向用户提出，未擅自启用last或删原文。
- 现有constructionSmoke增加CheckResearchConditions：查真实静态allow与已修正炮兵值；用显式等级／实践夹具覆盖两个OR的独立真假、嵌套NOT边界、missing拒绝、事务无改动及队列保存重载，结束恢复原世界。由于世界尚未启动，该新增窗口检查未运行，无本批窗口PASS或截图。没有改GUI布局、渲染、逆向目录，也没有提交Git；第八轮其余实质欠项未移交。

## 4.76 第八轮型号覆盖与真实目录整合（2026-11-15）

- 用户确认型号采用显式后项覆盖，不改原文。`units/models/load_order.txt` 登记四份文件顺序；`technology/native/models.dsource` 的154个selector均声明 `duplicate_definitions=last file_order_source=models/load_order.txt`，记录内部仍为 `duplicate_fields=reject`。原四文件git diff为空，JAP Ships的250／430行两条均保留；没有套用人物默认策略。
- 旧手算摘要列举了未分类文件，却漏掉历史 `CSJ_1933.TXT`。改为build-local目录审计，复用NativeWorldSessionConfig、两阶段Source Layout注册、FileCatalog与原始SourceBuffer计算摘要，不通过关闭校验或盲抄expected值放行。初次启动定位history／technology／units三层摘要不符；审计确认units四份native/*.dstatic与带technology前缀的research_rules不匹配既有static/definitions模板。
- 将convoys、production、strategic规则移入units/static/definitions，navigation五记录拆为五份单Definition文件；原单文件多记录会触发trailing_tokens，不能伪称已装载。research_rules移入common/static/definitions，与共享原生规则同包；不为错误路径修改通用模板，不把规则放入Kernel。最终common_static_content157、native_unit_content105、native_technology12、native_history11052份有效源进入摘要，清单在round8-source-catalog.tsv。
- daily图入口原用component_owners，只能静态判为Entity而无具体类型；第67／228行的scope_value不能作为typed graph start。仅把入口改成entity_type=dillen.force.node，保留requested筛选。另修正生成的max_strength段三处空and为literal=yes（daily一处、unit_attributes两处）；现有科技源无max_strength贡献，外层完整目录及基础值可用性门禁保留，不修改Kernel空逻辑拒绝语义。
- 窗口首次尝试又发现科技绑定 `*.txt` 把字体OFL.txt当科技；改为实际挂载命名空间 `technology/*.txt`，未删除许可证或排除字体目录。CLI和窗口现在均越过静态绑定／规则编译；最新窗口失败阶段是native state binding，不再是型号、摘要、图引用或许可证。
- 构建round8-model-order-build.log成功；初次基础回归24.33秒，中间24.77秒，**最终round8-model-order-regression-3.log为84/84、24.54秒**。build-local目录审计round8-model-order-catalog-2.log exit=0，完整规则编译通过并核验154个型号、获胜source=models/jap - ships.txt:430；此结果不是世界tick运行或新增研究窗口专项通过。
- 最新CLI startup-5与实际窗口window-2均exit=1：GER历史72行industral_efficiency=3.5、JAP历史159行submarine_torpedoes=1.5不符合整数levels成员声明。扫描现有国家历史共这两处小数等级；不删字段、不修改源、不自动补0或把小数写成进度，已另问用户是否显式取整。
- 只读核对既有逆向，目标exe SHA复核为a742e7ff…eb2ec47。`005ECA90`的005EE47F调用00A69540，后者经00B969F1调用_atol；005EEE40安装CTechnologyChange vtable，005EEE90保存整数，005EEEB0经00533190写科技+218等级。第四轮production_and_research.txt:40也区分int等级与独立进度表。此为该版本静态读取路径证据，不是Dillen规则已获批准或运行观测；未新建逆向会话，未改hoi3_code。
- 本批新增型号来源／组件校验已编入既有CheckResearchConditions，但窗口尚未进入该测试。没有本批可交互窗口、截图或保存续跑PASS，原建设截图仍为旧证据。所有并行子代理已关闭；未修改原生GUI几何、渲染或原始型号／历史文本，未提交Git；第八轮其他实际欠项仍待完成。

### 4.77 第八轮：历史科技小数接线与日更新预算阻塞（2026-11-15）

- 用户未同意舍去小数，要求小数参与科研。315项历史科技字段改为显式Decimal暂存；新增内容初始化program拆分`floor(value)`等级及`fraction*100`百分比，负值拒绝整笔事务、清空输入Object并置已初始化标记。选研将未选进度转入原队列、删除map键；取消保存队列当前进度。原文、通用整数解析、Kernel和已有每日科研公式不改，内容包摘要由实际FileCatalog重算。
- 证据边界：本轮复核exe SHA仍为a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47。既有listing/005e.asm:17283、:17849及00a6.asm:11701、00b9.asm:9649，配合decomp/0053/00533190.c:19，证明历史整数读取后写+218、未写+228；不能推出最终进度必为0。`00532230`／`00532430`分别读取／写出等级及独立进度，第二个数的Q15读取不证明历史`3.5`自动拆分。因此本次保留小数是用户指定Dillen规则，不是声称该二进制已经证实相同行为；未启动新的逆向会话，未修改hoi3_code。
- 首次窗口失败是新测试的日期假设错了：基础GER3.5和JAP1.5分别被1935.12.1的4、1935.1.1的3覆盖，1936快照不应还有50%。测试改为对照1933／1936两个日期，不改历史应用顺序。重复初始化检查用`commit.Changed()==false`及revision不变，而非要求一次成功空事务连命令序号都不变化；失败事务与保存重载仍检查逐字节一致。
- Release全量构建通过，最终应用目标构建`round8-fractional-research-build-5.log`；最终基础集中`round8-fractional-research-regression-final.log`为84/84、25.67秒。CLI `round8-fractional-research-startup.log`显示1936世界已启动：27043实体、154594组件、107848关系、4机制。旧损坏来源、未解析引用等缺口照常保留，未用补零或删字段放行。
- 接线窗口日志`round8-fractional-research-1933-final.log`通过真实3＋50%／1＋50%、入队移动、重复拒绝、取消还原、重选、重载，以及负值回滚；型号获胜行和嵌套条件检查通过。`round8-research.bmp`／`round8-research-country.bmp`为22:54生成，截图显示JAP未选进度submarine_torpedoes=50。该版截图状态提示残留最后一个预期拒绝夹具，后续代码已在专项结束显式改为测试结果提示；这两张截图不作为后来新增日投入检查通过证据。
- `round8-fractional-research-1936-final.log`通过日期覆盖、科研接线、外交／海峡和陆战／撤离／RNG重载，随后建设日更新失败：Algorithm instruction budget was exceeded。没有生成本批建设WINDOW PASS，不把旧round8-construction图片当新证据。
- 为确认不是只保存数字，进一步在既有科研窗口测试中加入真实JAP领导力分配、24 tick、进度增长和重载续跑，不注入科技、进度或资源库存。`round8-fractional-research-daily.stderr.log`明确失败：`daily.dalgorithm:2277`，instructions=63999434，上限64000000。位置属于单位科技属性刷新中的light_cruiser燃料读取段，发生在整笔日更新完成之前；尚未确定累计预算的主要来源，不将这个位置直接称为完整性能根因。没有提高预算、屏蔽日更新或伪造科研增长，实际日投入和建设仍未验收。
- 原生普通窗口复核命令为`--world 1933.1.1 --subject JAP --session`；`~`→`economy JAP`展示未选50%，可选研／取消。严格research-smoke保留日投入失败检查，普通窗口可启动不等于完整周期可玩。军品、补给、运输、战略战等其他缺口仍在第八轮，未迁出。只读审查未发现本批小数接线阻塞问题，所有子代理已关闭；没有Git提交或地图／GUI几何修改。
- 最终普通窗口PID27792已保留，标题为Dillen Round 8 - Historical Research - 1933 JAP；Win32可见标志与Responding均为true，visible.stderr.log为空。系统未允许切到前台，焦点校验后没有发送全局键盘输入；需要用户切换到该窗口自行执行economy JAP。visible.bmp为未通过复核的桌面裁剪，不作为字段显示证据；有效的50%字段图仍是前述22:54专项截图。

### 4.78 第八轮调整范围收尾：查询开销与显式停用网络（2026-11-15至16）

- 用户明确批准“封存已验证部分，余项分类移交”；较大机制欠项按主备忘录§4.5.9归第九至十三轮，不自动启动下一轮。保留旧失败记录，不把修改验收范围说成原范围已经全部完成；没有Git提交或标签。
- 日更新首个通用瓶颈：每次Aggregate复制整个frames数组，并计费frames.size()+1；生成的实际内容拥有大量互不相关上下文槽，嵌套聚合被无关槽数放大。Runtime改为RAII FrameCheckpoint，只记录首次修改的槽及其原值，Aggregate／Graph返回时恢复；filter、predicate、graph_from、edge_cost和聚合迭代写入都经过BindQueryFrame。预算按真实保存／读取工作消耗，没有提高64M声明或加入游戏业务。
- 现有semantic_query_scope_probe扩展：固定2048预算、额外65536个无关槽时结果与指令消耗相同；嵌套Aggregate／Graph重用外层槽，累计距离55且前后主体相同。保留原有低预算拒绝及事务检查。首次构建使用了C++20 map.contains，已改为C++17 find；最终完整Release构建round8-closeout-build-3.log成功，既有identity遮蔽warning未扩展修理。
- 仅优化Frame后，1933日更新失败位置移动到补给区域扫描（round8-closeout-research.stderr.log:daily.dalgorithm:3462）；网络本身仍未闭合。获准缩减后将原生world实体mode/status显式设为deferred/deferred_round8_checkpoint，并在日算法中保留明确状态，不让flow_ready开启，不伪造满足率或扣库存。初次复测仍失败在3467：初始化initialize_supply强写network覆盖实体配置，现已移除该覆盖，仅在内容选择network时设置awaiting_daily_tick。
- 1936联合测试另在daily:1976耗尽预算（round8-closeout-construction-final.stderr.log）。单位有效属性刷新共30处为“全体组件所有者→筛选为已知unit”，形成无必要的全表扫描。改为named unit，比较该组件必需Boolean字段与自身；组件缺失仍产生Missing而不匹配，不补默认值或删除资格条件。8处transport用weight_ready、22处supply.unit用demand_known；内容字段含义及公式不改。
- 未完成网络的区域扫描、静态基础值覆写科技有效值、七处有效港口容量literal=no、空运／到达消费者等并未修完；第九轮启用前必须处理。封存配置仅停用flow／convoy／consume，单位属性、现有经济、生产／科研仍真实执行；不能把这次日更新通过推广为network模式可用。逆向已有证据与仍缺实现的区别保留在docs/round8，不重开逆向或改动hoi3_code。
- 停用配置首次真实日更新越过预算阻塞（已用15700199指令）后，在旧船队入口4520被require_trigger拒绝：该入口原要求flow_ready为真，即使网络明确deferred也会执行断言。给船队外层增加“仅非deferred模式进入”声明，保留内部flow_ready强制检查；不是把尚未准备好的network放行。原verified日志保留这次失败；verified-2记录新增声明少一个右括号的文法失败，已修为多行平衡块，不改解析器容错。
- 两个原生内容包按当前FileCatalog有效源重算，非手抄expect值：native_country_content 19源，摘要a60218d4ac5aa5e2736db80bf8bfc553d197013069ba22745cb4d639f921579d；country_mechanisms 8源，最终摘要5c171747f53b403c5365aaf7f957119ba993428617c9780901a5ed09477143e4。存档指纹已变，不承诺上批存档跨内容版本直接兼容。
- 最终内容与应用上的集中基础回归round8-closeout-regression-final-3.log为**84/84、25.62秒**；前次28.73／25.61／26.50秒和旧25.67秒不作为最终结果。现有GUI、世界、历史、保存、图查询、事务等集中运行，不新增逐业务探针。真实世界科研与建设窗口另行验收，不把84项基础回归当作窗口已完成。
- 最终科研窗口round8-closeout-research-verified-3.log通过：1933历史50%在24tick实际投入后为50.24%，两次从同一存档续跑逐字节一致，取消／重选保留新增进度；deferred状态及days=0/flow_ready=false断言成立。专项最后恢复1933初始世界，截图显示未选50%且stockpiles仍仅原始manpower；显示缺失项未被测试补齐。23:58:41生成两个实际GL截图并已查看，PID37248可见且响应；stderr为空。没有把前次verified失败或普通session当成本次PASS。
- 1936 verified-3通过港口、历史科研、外交、海峡、陆战／撤离及基础建设投入后，因旧测试仍期待state=blocked而失败；当前内容在失属／失控时已经声明blocked_site。仅同步这一断言，不放宽暂停、进度保持或完成检查。关闭旧研究窗口后，最终应用构建round8-closeout-build-4.log成功；verified-4重新运行两个完整专项，未删除联合检查或另造简化探针。
- **最终两窗PASS（11月16日）：** research-verified-4再次通过50→50.24%及全部研究检查；construction-verified-4通过2405条港口连接、日期历史、条件绑定、外交／海峡、自然战果＋显式撤离，再通过建设批量／暂停恢复／完工与逐字节重载。5708省land_fort由0到2，合并两层项目最终形成两项installed、production为空；保留1936.1.3、tick48、revision252。库存10000／实践9／临近完工值为显式夹具，不是自然等待162天。
- 最终GL证据research*.bmp时间00:11:25、construction*.bmp时间00:16:48；两组共四张，科研原生模板与国家状态、建设省份与国家队列已复核。状态条均为supply=deferred/deferred_round8_checkpoint，省份uninitialized/connected=no明确不是补给结算结果。最终PID26996／34880的路径均为本仓库Release事件测试程序，Win32 IsWindowVisible与Responding均为true，两个stderr为0字节。窗口保留供`~`控制台复核，不把仍运行窗口的进程状态说成exit=0。
- 最终源码检查无新增diff空白错误；未修改渲染／GUI几何、原始国家历史或逆向文件，所有并行代理已关闭，未提交Git。该批封存为调整范围工作树checkpoint；完整补给／军品／运输按主备忘录§4.5.9移交，未自动启动第九轮。

## 4.79 第九轮依赖与人物命令集成（2026-11-16）

- 本轮允许补历史引用的缺失科技、并行实施后统一集中验收；没有修改hoi3_code、原始人物／国家历史、地图或GUI几何，没有Git提交。
- 66项均从TFH找到，补入315项目录；目录数量及包摘要按实际FileCatalog更新。科研新增路径同时同步准入和daily两处，未删除条件。
- 首次真实装载发现production.dsource的新增部件验证含空Effect Block；改成all＋唯一Definition门禁，包住真实后续写入，不能用空操作通过编译。失败保留于round9-window.err.log。
- 第二次装载发现科技可选字段直接用于Effect trigger时Missing为不确定；改用Definition Scope存在性过滤，只对已有贡献累计。未改变通用Missing／Fault语义。失败保留于round9-window-2.err.log。
- 第三次独立数值对照发现ic_efficiency=0.025与既有Decimal两位存储的差异。投影改为事务内万分位Integer累积，汇总后一次量化；测试独立按既有fixed_point契约计算预期，不调大容差。未改Kernel精度、源数值或参考规则文件。
- 第四次1933真实科技对照通过315定义／146国／37项贡献及缺口／回滚／重载，但无符合“已任职＋rank=1师指挥官”的样本。改用1936人物日期，允许真实未任职人物显式任命，不造人物或修改历史rank；保留round9-window-4日志，不冒称全专项通过。
- 最终应用构建round9-window-build-4.log通过；基础回归round9-regression-final-2.log为84/84、26.29秒。实际FileCatalog冻结round9-source-catalog-verified.log退出0，154型号及JAP型号430行获胜来源保持一致。
- 所有包摘要由当前有效源重算，未关闭校验；最终真窗口、保存续跑及图像证据待写入此节和游戏开发概览。子代理均已结束，未自行标记整轮完成。
- 人物初次任命成功后的重复调用没有业务写入，但旧测试要求整份存档完全相同，忽略了成功空命令仍消耗通用提交序号。核对KernelRuntime::ApplySemanticTransactionCore／ApplyImmediateCore后，仅将幂等断言改为effects.commands为空、世界revision及任职关系不变；真正的保存重载＋同样明确命令续跑仍要求逐字节一致。未改内核提交日志或人物资格门禁。
- 最终应用构建最初误在链接完成前启动了旧可执行文件，触发LNK1104；已关闭核实路径的测试进程，等待round9-window-build-final-2.log明确退出0后才重启新版。旧final空日志不作为验收证据。
- 最终round9-regression-verified.log为84/84、26.36秒；round9-window-verified.log与round9-research-verified.log均有最终WINDOW PASS。1936完成315定义／146国／37项汇总及CHC真实将领任免／晋降级；1933真实日投入50→50.24%，两日期嵌套研究条件与保存重载通过。没有删除失败用例或用假角色替换真实人物。
- 最终四张GL图于14:13:02／14:13:03生成，球面地图、原生Event模板及同一世界查询已复核；1936 PID46020、1933 PID20532均Visible／Responding=true，verified stderr均为空。两个窗口恢复各自初始历史状态后保留，约7分14秒完成集中同步专项，不承诺该耗时满足最终游戏性能。
- 本批依赖与人物命令通过不等于第九轮整轮通过。network仍deferred，非科技修正／库存路由／军品完整装配／海空与占领情报等余项仍在第九轮；此时补缺失空军定义及最小静态修正读取尚待用户答复，后续授权和实施见§4.80。无Git提交。

## 4.80 第九轮空军与历史修正读取（2026-11-16）

- 用户批准只补实际OOB引用的缺失空军，TFH优先且不覆盖；新增9份，既有58份兵种和参考文件保持不变。`is_rocket`只是静态字段，不作为火箭结算已完成的证据。
- 法律增加七组30项Definition、结构化保留allow和指定日期选择。`laws.txt`反引号获单独批准，仅删除一字节；两处位于allow外的total_ic保持原位、未解释成门禁或修正。未实现换法、政治交互或AI。
- 静态冻结首次因通用static_profile未声明具体Definition类型而拒绝新字段读取。改用已有Object表达式校验部长Definition类型后读取职位字段，没有加入Kernel强制转换或业务特判。`round9-read-catalog-freeze-2.log`及最终`round9-read-catalog-final.log`均退出0，154型号原获胜来源不变。
- 新读源只发布法律、现任职位类型及有效Event Modifier的五项小计，`complete=no`；未知任职／法律保留missing，未接战略资源／难度／triggered等来源单列。没有把小计灌入要求完整值的军品或港口接口，network仍deferred。
- 初版逐国增加初始化ContextProgram，两个真实世界装载超过原基线。对验证过路径的测试进程取调用栈，看到`ApplyContextProgram → ApplySemanticTransactionCore → WorldQuerySnapshot`释放整份ComponentStore。Release无PDB，使用同一组已有obj/lib重链接MAP定位；新旧EXE的.text均为5448704字节，SHA256同为B7DA8E5AB4939BAD6CD1BF8184DC392A7F27496CB43B53A9ED05B476DE2A8589。诊断工具、MAP、原栈留在忽略的build-render中，不改参考工程。
- 据此将新增初始化改成单个world主体、内部遍历国家的原子事务，不再增加146次整世界快照。每国显式refresh仍保留，每日正文仍在原事务里执行；未修改Kernel快照或放松失败门禁。新世界批预算2000万，小于原146国各100万的总额；日预算未变。首次慢进程已关闭，空日志不作为通过证据。
- Release完整构建`round9-read-build.log`通过；最新集中`round9-read-regression-final.log`为84/84、26.05秒。实际FileCatalog刷新并核对24份挂载包摘要无差异。
- 重启后的两个专项已通过新增依赖检查：1936有31个、1933有20个真实历史wing引用新定义；两日期均有30法律、680条选中法律，任职贡献分别681／679。146国五项独立数值对照、缺选中法律撤回／恢复和逐字节保存重载通过；缺项用例是隔离夹具，不修改历史原文。
- 最终`round9-read-window-final.log`与`round9-read-research-final.log`均有WINDOW PASS；原科技／CHC将领／科研重复条件及1933真实50→50.24%日投入复验通过。四张GL截图已检查，时间分别15:06:29／15:06:07。最终PID31680／41628路径核实，Visible和Responding均true，两个final stderr均为空；保留恢复后的初始世界供手工操作。
- 最终24份包摘要复核无差异，针对本批文件的diff空白检查通过。首次慢进程、旧14:13截图及首批回归数字均非本批验收；最新84/84耗时26.05秒，两个窗口从重启到截图约7分48秒／7分26秒。同步专项仍占用UI线程，未宣称启动性能达标。没有改变Kernel、原生GUI几何、渲染或参考目录；未提交Git。

## 4.81 第九轮库存路由与运输到达增量（2026-11-16）

- 用户确认新局显式normal，不新增难度界面。新增17项战略资源静态定义与历史矿藏引用，只读核对参考的+678为有效倍率、同类取max；未以矿藏数量代替可用倍率。完整港口生产者仍未闭合，不启用network。
- 三项并行核对中，非零部件部署发现动态Definition字段访问和事务内复用重算的通用缺口；生成的按兵种展开副本已撤回，原非零门禁保留。是否补两项通用能力已发问，尚未作为已实现。另两项在内容声明内补实际终点／承运关系清理及源／目标库存池记账，隔离验收使用原语义声明，不复制公式冒充真实玩法。
- `round9-closure-catalog-first.log`定位海外回运Object表达式用了错误的literal成员语法，改成semantic field条目；第二次发现.dstatic/.ddefschema单文件只接受一个root，难度政策和修正Schema拆为独立文件，不改解析规则。
- 第四次冻结报告daily未知Component字段；实际为难度读取依赖country.control的layout没有列入native_world required_components。只加入契约，不给国家创建默认AI身份。随后定位movement两条cargo写入在尚未绑定cargo的origin作用域，移入真实cargo遍历内。`round9-closure-catalog-fifth.log`最终退出0，154型号及既有430行获胜来源保持一致。
- 完整Release构建通过。新增隔离库存测试误用了不存在的AlgorithmQueryKind::ComponentOwners，改为现有ComponentType；`round9-closure-window-build-final-2.log`退出0。最终集中`round9-closure-regression-final.log`为84/84、27.31秒；不是旧26.05秒结果。
- 24份挂载包摘要由实际FileCatalog重新核对无差异。为不锁住标准构建目标，窗口使用同一最终EXE的忽略目录副本dillen_event_round9_read.exe和dillen_event_round9_integration.exe；未改源内容装载路径。早期PID47416仅启动后关闭，不作为验收证据。
- 最终`round9-closure-window-final.log`通过新增运输到达／库存池隔离专项及原集成检查；`round9-closure-research-final.log`通过1933真实科研50→50.24%和重载续跑。两日期均核实17Definition／46处矿藏、normal中性与hard缺身份不推算。运输夹具恢复原世界，库存测试使用独立运行时，不将隔离输入当作历史初始化或完整补给验收。
- 新四张GL截图均已检查：1936为20:32:32，1933为20:30:40／41；最终PID28612／23860均Visible及Responding=true，两份final stderr为0。两个窗口分别恢复各自初始世界供操作，启动至截图约10分16秒／8分25秒，同步专项仍占UI线程。标准EXE与两个运行副本SHA256均为F2343BD4E5EBA87B375540033BAD2622EB75C8FC1A22509744C7AF1CF1168D68。旧15:06截图及PID47416不作为本批证据。
- 已修难度来源仅显示ref数字的问题，查询解析政策／修正Definition的文件及行号；本批不声明已知玩家／AI的所有难度分支都已真实验收。24份包摘要最终复核无差异。未改地图／GUI几何、Kernel、原始参考目录，未提交Git；第九轮整体仍实施中。

## 4.82 第九轮动态Definition读取与同步属性重算（2026-11-16）

- 用户批准两项最小通用能力。`definition_fields`保留类型化引用与重复List，显式numeric模式；可选动态String key按slot投影单字段，避免对315项科技反复复制完整宽Schema。复制深度、字节及节点均受预算约束，缺值不补零；不提高131072调试事务预算。
- `apply_effect`绑定期展开成既有IR：一次捕获入口参数、局部名称隔离、同事务读己之写、循环及膨胀预算拒绝。补齐graph.from、neighbors、取消目标等名称处理；没有新增运行时业务opcode或调度路径。
- 首轮集中80/84：三项为新增内容后包摘要未更新，另一项为新增诊断码未登记。同步实际FileCatalog摘要及诊断白名单后83/84；新增native_event_session正例暴露参数捕获Missing。根因为生成quoted Token文本误带引号，修复键名构造，不删除自校验Trigger；原失败目标复验1/1，然后集中复验。
- 内容复核发现支持字段表曾为空，可造成空结果ready；补显式47字段表，并要求字段表／输出非空。发现付费属性缺键仍有静态回退：门禁前移，删除20处回退；legacy无部件／全零且无provider结果路径保留。未增加每tick的单位全目录扫描。
- 第一轮1936真实窗口已走过付费属性的0.97／25、伤损／来源不变、国家科技独立、预算及错误输入回滚检查，随后全零部署失败：world.instance_sequence初始0，而部署直接以0作为实例ordinal。只修生产声明两处为`next + 1`、保持原事务计数推进；不修改通用正整数实例身份契约，也不伪造夹具计数初值。该失败运行不是窗口通过证据。
- 最终Release收拢`round9-generic-build-final-5.log`退出0；`round9-generic-catalog-final-3.log`实际冻结成功、154型号来源不变，24包摘要一致；最新集中`round9-generic-regression-final-3.log`为84/84、27.00秒。29.13秒与83/84均为中间批，不作为最终记录。
- 最终`round9-generic-window-final.log`通过新增付费属性、同步零级部署、非零拒绝／原子回滚、重载及原运输／库存／科技／将领检查；`round9-generic-research-final-2.log`通过1933真实50→50.24%日投入与重载。两个窗口专项均恢复开局，没有把隔离已付款记录当作自然生产结果；没有完成新付费属性的陆战交火专项。
- 四张新GL截图均已查看：1936为22:40:43、1933为22:36:42。最终PID27992／35936均Visible=true且Responding=true，stderr均空并保留；源与副本EXE SHA256为DCBA92813A740B434A0A33FCCC51F6159956D76189E31F2E3D32E3A3D016AF3E。22:28:45启动至截图约11分58秒／7分57秒，同步专项占用界面线程，不能作为通用规模性能通过。前序失败窗口、旧截图和中间回归均不替代这批结果。
- 非零部署仍受最终组织度来源门禁；本批只验实际部件小计与既有消费者，不扩展政治、完整经济或AI。逆向目录只读，地图及原生GUI几何不改，未提交Git。

## 4.83 第九轮实际生产者与冻结条件引用集成（2026-11-18，进行中）

- 经用户确认，新增最小`context_condition`表达式及`missing_predicate_true`布局白名单。复用冻结ContextProgram、当前事务视图和预算，隔离Scope／角色；递归深度32，缺程序、错误角色／类型严格Fault，Missing／Empty不当false。不是新解析栈或业务opcode。
- 编译中修正StringView显式构造及测试optional.subject访问。`round9-final-build-6.log`退出0；第一轮77/84、第二轮80/84均为中间结果。新增诊断码登记、动态身份测试语法、officers复合筛选／空校验块，以及预览与测试漏装载operations/officers依赖修正后，`round9-final-regression-3.log`为**84/84、25.65秒，15:00:11结束**。
- 真实目录检查发现新增声明的`filters`误装AND／OR、重复filters和`effect_body`属性；按既有IR语法修为where／合并比较／body，不为错误声明扩展解析器。并行交接中的军事与占领代理归属曾误派，已暂停核对并重新分派，保留已落盘合法修正，未回退整文件快照。
- `round9-final-catalog-7.log`真实解析仍失败于原生Triggered文件未闭合块。用户授权四处括号和`global_money=-0.25`最小修正、重复数值后项覆盖；布局已显式声明后项覆盖。编辑工具因GBK字节拒绝补丁，未转码、未修改参考目录，已请求在正确工作区路径按原编码保存。核对时文件仍为47664字节、2026-09-25时间，不能把口头确认当作磁盘已修。
- 实际组织度与手工33夹具分开验收；正式部署必须同步重算军官／法律／任职／科技／生效修正／Triggered来源。新窗口用例已补军官、分兵、经验阈值、政策／观察国情报、返回基地、无治疗和保存续跑，但本批真实窗口尚未执行成功，不能写WINDOW PASS或沿用11月16日截图。
- 本批未提交Git。地图渲染和原生GUI几何未改；第九轮仍实施中，缺口未擅自移交。后续实际目录冻结、窗口、保存续跑和最后摘要核对待补，15:00基础回归不是所有在途源码的最终证明。
- 用户再次授权自行保存后，用受原文件SHA约束的字节修复脚本保存五处批准改动：47664→47675字节，GBK与未修改字节保留，LF不改写；旧文件保存在忽略的build-render目录。修改后SHA256为`DA9513D2F47D9ED4E707937927911A22126A0E1421D1E57FBD66B7862A03CCF7`。`round9-final-catalog-9.log`已经越过原文解析，不再将GBK源文件列为当前阻塞。
- catalog10定位到补给startup七处Object字面量语法错误；catalog11捕获编辑中嵌套operator未闭合。暂停并行新增行为、先交接稳定声明再集中解析，未为错声明放宽解释器。用户批准命名空间批量冻结，根规则显式选择`dillen.triggered`，不维护修正ID名单；新增通用代码的集中构建进行中。
- 命名空间增量集中构建`round9-final-build-7.log`退出0；`round9-final-regression-4.log`为84/84、37.38秒。精确命名空间匹配、新程序自动入选、显式ID重叠去重、重复／空／未知命名空间拒绝、依赖闭包和指纹用例均包含在既有测试中。catalog12已越过补给文法修复；刷新挂载摘要后，catalog13定位到原生布局尚未绑定的17处exists，正在按既有用户定义补齐，不增加新规则。
- exists按既有契约补齐；国家移交和控制变更现在先核验国家＋叛军控制边总数，再分类型移除旧控制边，避免留下双控制者。原所有权／active规则不改。已有native_event_session回归新增独立叛军夹具、两类接管／歧义回滚／字节重载与exists判定，build8/regression5为84/84、26.52秒。
- catalog15将缺失程序ID定位为地下set_spread，根因是country/native来源根却声明native/前缀；修正后catalog17发现8个生命周期文件及2个实体／静态定义文件放错模板目录。将它们移入既有algorithms、mechanisms、definitions、spawns、entities、static/definitions目录，不增通配解析捷径；身份和内容不改。
- catalog18的Semantic IR编译错误丢失行号，补透传原issue.sourceSpan并输出未知字段名；catalog19准确指向daily:1663:512的local_ic。根因为两个绑定竞争同一static_modifiers.txt而仅一份被选择，合并Definition块到既有economy_base绑定后，catalog20开始严格导入先前被忽略的数值字段；当前需补齐对应静态Schema，不能删除字段绕过。
- 新编译诊断测试最初误用了legacy语法（regression6／7各83/84），已改为实际Semantic Effect语法。build12退出0；regression8为84/84、24.83秒，含源行号保留用例。上述测试不等同于全部原生目录冻结或新窗口验收；空Triggered块true已获本次确认，仅在该布局声明。
- catalog20后一次性核对15个静态块，补齐5个真实数值字段、无默认且不扩消费者。catalog21／23分别修正军品内联与军官／人物初始化的EntityAny→明确类型选择，保留恰好一个匹配与原门禁；catalog22的5处异类型控制关系union改为分别计数相加，不放宽Kernel关系端点约束。catalog24实际全目录冻结退出0；catalog25额外逐一验证112项Triggered定义对应的冻结程序，154型号来源检查保持通过。
- 16:04:47启动本批1936／1933专项，PID40044／45412，副本EXE SHA256=`76D4417173E4E1B867BFE9C5FB4E7577780E8267D62CC760DE91A84B1C6E8745`与构建产物一致。两份窗口日志前缀为round9-final-window-1与round9-final-research-1；当前仍装配／运行，未确认Visible或WINDOW PASS，不以Responding=true但MainWindowHandle=0冒称窗口已打开。
- 上述两进程随后均因军官全世界初始化条件不确定而退出，规则声明位置`native_world.druleset:218`；不是窗口已经显示。`round9-final-regression-9.log`最新84/84、25.93秒。缺失OOB／兵种引用仍应保留可追溯缺口，不能造军官池或放松必要运行字段来绕过启动失败；正在核查初始化程序对缺失资料的显式分支。
- 根因已定位为无OOB国家缺少`history.fields.oob`却直接object_get；`officers.dsource`加入逐层object_contains门禁，维持source_unavailable／incomplete_unit_definition且不生成池。16:16:53以相同EXE重跑window-2／research-2，PID52804／27328。仅为本次空块规则补入既有native_semantic_binding回归，build13退出0、regression10为84/84／27.92秒；显式空块true仍保留主体门禁，非空未知操作符仍严格拒绝。
- window-2／research-2越过军官初始化，随后在人物经验初始化耗尽预算。根因为每个缺经验人物再次枚举全部人物按ID过滤；改为entity_type一次遍历＋原缺经验筛选，保留原200万预算和严格初始化操作。catalog26完整冻结退出0、regression11为84/84／27.42秒。
- 16:22:55重开window-3／research-3（PID49800／45004）。1933专项在16:31:12生成两份新GL截图、stderr为空，RESEARCH WINDOW PASS；16:31后PID45004 Responding=True、HWND11669496，标题Dillen Round 9 - Research Dependency Integration。截图round9-research.bmp及round9-research-country.bmp已查看；进程留窗，不声称已退出0。
- window-3通过READ／TECHNOLOGY／COMMANDER后报“no real country officer state initialized”，根因为新增测试使用Entities(country.identity)／Entities(commander.state)，而该API按EntityType非组件查询。更正为country／commander，缺值字段断言同步为实际Null槽，而非不存在的字段指针。未改变军官门禁，装配器元数据status／assembly_status／node_count均已核对一致。build14退出0；16:33:41以副本SHA256=`D89B24E2C1360299532D11EFAD14F584C1B66968D80F1F00FA7AEE664C6BFE48`重开window-4，PID28444；保留已通过的1933窗口，不重复同一源码的科研验收。
- 静态预审又发现harness误将“提供器成功发布不完整状态”断言为事务拒绝，以及用三位raw比例直接比较两位Decimal存储。测试已核验ready=false、missing_organisation_inputs、空最终值且不治疗；正式部署的拒绝／回滚门禁不变。数值oracle采用现有量化函数，民兵采样排除非国家所属和双归属。未改producer业务规则。window-4是被主动终止的过时测试，不计通过；build15退出0，regression12为84/84／26.32秒。
- 16:40:21重开window-5，PID35824，副本SHA256=`396D63657E4608830BC1FBCF36CBF6CE545BB92C3F301BC425C34B5DA6ACCA37`；1933的PID45004继续保留。概览的本批小节已收拢为最新结果，中间失败与排错细节留在本节，不再将其混作当前进度。
- window-5越过军官初值核对，在split_troops报definition_fields字段名预算耗尽。核算仅需officers却投影整份兵种定义，改用现有key=officers；缺字段仍走明确constructor零值分支，悬空引用／错误类型仍报错，四次前后刷新与守恒检查均保留。catalog27退出0、regression13为84/84／26.06秒；native_unit_content摘要更新为`8476d434379f96fbfdd4900007ee521f5b60d970c2909f735ee22681921cd9be`。
- 16:49:47重跑window-6（PID17052，同build15副本），16:57前再次因实际分兵Semantic expression预算不足退出；原测试命令预算仍为131072。未提高预算、未砍条件、未伪造成功。READ／DIFFICULTY／TECHNOLOGY／COMMANDER均PASS，完整SPLIT／GROWTH／PAID COMPONENT及后续专项没有PASS。下一步应先量化分兵剩余遍历成本与原子回滚，而非据84项基础回归声称第九轮收尾。

## 4.84 第九轮军队倒戈与前置生产者接线（2026-11-18，进行中）

- 新倒戈状态、围困／评分／每日入口、单接收方转移、真实陆路可达查询及完成战斗历史由内容声明实现。仅扩展通用`aggregate reduce=collect`和算法内`apply_effect`复用，禁止在Kernel加入国家／围困分支。
- 补给的旧`carried`实际为到达回执，不能冒充库存。分设`carried_stock`与`carried_capacity`及就绪／日期字段，未确认的初始库存和容量生产仍显式unknown；评分不把未知当零。逐成员校验非负值、真实正分母和日期，防止错误成员被整圈总量掩盖。
- 源级核查修复了四项易误判：整数日序除法会先四舍五入，改Decimal提升后floor；远处总部的子部队不能被算入本地外围；未知通行前沿不能被当不可达；控制移交后后续圈必须刷新路由。共同参战一方与“只是非敌方”分开，visited按圈和主体登记，不为每个师独立抽签。
- battle历史关系最初落在未挂载的`relations/`而非`relations/schemas/`，catalog2拒绝未知关系。移动到已有挂载目录后catalog3／4退出0，112项Triggered程序及154个型号检查仍通过；不以空配置规避错误。
- `round9-defection-build-1.log`／`-2.log`／`-3.log`均退出0。regression1为81/84，三项实际包摘要未同步；按FileCatalog更新后regression2为83/84、31.09秒，唯一失败为新增`.dalgorithm`内联Effect测试缺Subject入口。补显式Subject外层与诊断、不改捕获／回滚／重载断言，`round9-defection-inline-recheck.log`为1/1、1.85秒。最终集中84项结果须另记。
- 关闭已核对路径的旧科研窗口PID45004。21:57:20启动1936 CHI `round9-defection-window-1`，PID53312，build2副本SHA256=`EF907FA2BD162401EBC33FAE7E509E24A03A95149B368C7ADAC24EB0827A224C`。窗口通过READ／DIFFICULTY／TECHNOLOGY／COMMANDER，以及新增评分和单接收方转移；后两项均为明确隔离输入，不是自动围困／并列均分的端到端证明。
- window1随后仍因真实分兵指令预算耗尽失败，没有最终截图或整合WINDOW PASS。`collect`已经消除军官来源反复List追加，但不得据此声称剩余分兵开销解决。给命令拒绝诊断增加Source ID／行列及实际预算，继续定位，不提高预算或删守恒。
- 额外核查发现动态部署／load_oob新节点未初始化战斗历史，倒戈退战只删边且下一tick转cancelled，未发布已结束记录；正在复用既有内容入口修复，不伪造损失／胜者、不调用撤退消灭。
- 携行库存生产契约及最小单位能否继续拆分已异步询问，未获答复前保留显式缺口。其余第九轮实际缺口不删除、不转后续轮次，也不把新输入结构或基本回归当作完整机制实现。
- 22:20:59启动window2（PID53116），build5副本SHA256=`CCF8C065042777D5850D1FFA2FBF600E6646EF1318AE71DCE7BD381A2EC3CA35`。此前catalog5退出0，集中regression3为**84/84、25.74秒**。GUI标题先标明正在集成检查，不再测试中显示第七轮旧标题。
- 联合专项改为每项恢复同一初始世界后继续收集失败；最后只要存在失败仍抛错退出，不输出整合PASS。window2通过既有读取／科技／任职、新评分及单接收方转移、运输到达、库存路由与科研绑定；运输和库存仍为显式隔离夹具，不能视为完整活跃补给网络。
- window2收集三项真实失败：分兵在`source=582:84:23`的Definition投影耗尽131072；最终组织度负例期待了错误的missing状态；情报到期专项检查的某个tick算法超预算，单凭测试标签不能认定是情报算法。为后者追加实际算法ID、Source行和instructionsConsumed诊断。
- 组织度负例实际保留对象但修改complete／日期／来源，正确状态为`incomplete_or_stale_organisation_inputs`；只修测试状态期望，保留ready=false、最终属性为空、伤损不变和正式部署拒绝检查。并列转移测试另核对完整叶单位、同国唯一父节点、指挥官身份／余数及军官守恒，尚未获得本批PASS。
- 核查修正倒戈输入读取：最终组织度键是`paid_effective_attributes.max_organisation`，而非部件小计的`default_organisation`。这项在window2冻结之后修复，旧评分／直接转移检查不覆盖自动gather路径。
- 用户后续确认最小团／旅保持完整，正在实现并列分配；不再列为待回答。按其要求重新查逆向：phase08§6的005BED80实际转入省库存，phase05§4的005BB950从该省池扣取；单位保存满足率。原生tfh与Dillen定义均为SUPPLYPOOL_DAYS=15（本体30不混用）。已询问是否明确用整圈共享省库存去重计算S，不能按“随身池”标题凭空制造部队私有库存。
- 最新答复已批准共享省池。删除未投用的私有carried_stock／capacity字段及转移快照，保留真实arrival receipt不变；gather按省去重、国库别名再去重，按regiment当日日需×15计算分母，总部不重复计入。供给生产者明确发布inventory_initialized与demand_day；没有强行打开deferred网络或造初始库存。
- catalog6的静默失败经过通用最深节点诊断定位：父gather的图Scope误写require_trigger=yes却缺trigger，catalog7／8定位到624行；一次短上下文补丁误命中另一相同行，随后按完整片段恢复原门禁并只修目标。catalog9再发现多接收方生成器把字符串.text变为裸词undefined；恢复完整战斗收尾块而非删掉业务。catalog10最终退出0，112条件程序／154型号检查保持通过。
- 新解析诊断保留64层限制，新增明确require_trigger缺trigger、最深Effect失败和调用来源；未放宽语法或绕过校验。regression4为83/84、28.85秒，唯一失败是新增诊断未登记冻结清单；补白名单并验证真实解析的code、唯一Error及原文span后，build11退出0，regression5为**84/84、26.56秒**。
- 23:15:42启动window3，PID35496，副本build11 SHA256=`E6BE3062363DF077068B3490ECF26F16BEACCD59C28AAAFEB748F76D578A2610`。本批新增共享省池／国库别名去重、总部排除、过期需求拒绝、可达但零库存拒绝倒戈，以及并列接收方转移检查。仍是明确隔离输入，自动围困和完整物流不能从这些检查推定；实际窗口结果待本批日志。
- window3已通过DEFECTION INPUTS（省池去重、两省同国库去重、真实叶需求2+3乘15、父节点不参与、回执999不计库存、未初始化／过期拒绝、陆路通但零库存不满足倒戈、逐字节续跑）、评分及单接收方转移；既有读取、科技、任职、运输／池路由及科研检查通过。23:35前整批失败退出，不能作为最终留窗。
- window3剩四个失败已分别定位：并列夹具硬选JAP但其军官源未就绪，改为从真实已初始化国家中稳定选取第二接收方；真实split的有限诊断运行用137289条成功，超过正常131072，诊断世界已恢复且正常测试仍报失败，内容优化去除重复单元素包装／投影、不加预算；sources空对象负例触发provider先读取缺成员的Missing，改为先检查来源成员与provider/evidence再读取；tick实际失败为daily算法8877422303883899217、source4:4879、63998143条，位于陆路可达列表逐项追加，不是情报expiry。后两项保留缺项门禁和64m日预算。
- 测试窗口新增仅对显式keep-smoke-window的失败保留：标题写Integration FAILED、退出码仍1、截图写round9-rejected而非成功证据，不输出WINDOW PASS；无keep参数仍失败退出。用于本轮检查，不能用“有窗口”冒充验收通过。
- build12退出0、catalog11退出0，regression6为84/84、26.28秒。23:38:21启动window4（PID37980）后，源码复核发现倒戈在陆路已经证实可达时仍展开整圈、最后才由gather拒绝。将同一个必要条件前置为“当日已证实unreachable”后才展开，未知仍记录缺口；没有把低库存当断补。旧window4于23:39:30在装载阶段终止，不计验收。catalog12退出0后，23:40:07重开window5（PID53344），build12副本SHA256=`81925241A34070F259D2B2313A4B98CB9D5268BC15AA18FD1C88E23F103CD0C6`，等待新实测。
- window5通过评分／共享输入／单方及并列倒戈，完整叶身份、父子关系、人物余数、控制权／军官守恒与重载均通过；真实split131编制377节点在原预算内通过，23国军官就绪、123国来源缺口。regression7为84/84、26.56秒。旧图列表平方开销已去除，但daily仍在possible图计算耗尽63999980条（source4:4885）。非零部署也失败，消息却复用上次“committed”，根因为Require两个实参的求值顺序；已拆开调用与消息构造，不弱化断言。
- 11月19日00:03:27生成round9-rejected.bmp／round9-rejected-country.bmp，后者已查看：球形地图与同世界查询正常，面板初始值已恢复。PID53344随后Responding=True，标题Integration FAILED - Inspection Only；不是完整验收PASS。
- 图查询继续优化只跳过没有实时country.force_node目标的国家；保留所有国家的失效清空、所有邻省通行、reachable与possible两图及64m预算。build13／catalog13退出0；旧窗正常关闭后，00:05:29启动两组剩余失败集中重验recheck1，PID40948，build13副本SHA256=`8F814CDBDE7E474347AB9B2234539463C42F6C4F9FB9FF3911699357B04D4A85`。显式recheck入口仅跑已有paid与tick组、输出REMAINING CHECKS，不冒充全部场景重跑。
- recheck1通过OCCUPATION / INTELLIGENCE：日预算不变，推进边界、观察方隔离、记录替换／物理到期、回滚及重载均通过；不是完整占领经济／雷达／叛军验收。剩余非零部署已获得真实错误：Definition字段读取超131072预算，source599:30:16、消耗131070；旧“committed”确为测试消息求值次序，不是事务成功。regression8为84/84、26.14秒。
- 诊断Source ID不能直接当FileCatalog TSV行号：helper当前workspace599是历史Oranjemund文件，与运行时native布局来源不同，不据此归因该历史文件。继续按实际部署调用链排查重复目录扫描／字段投影；未修改原文、未放宽缺项或预算。失败窗口正常关闭，集中构建下一版有限量化诊断；诊断若使用更大预算仍恢复原世界并保留正常预算失败，不当验收通过。
- build14／catalog14后，00:23:18启动recheck2（PID34508，SHA256=`5B472F101E25D65B6FCEB2214C6009BFEBC60CC1C13D1EB87FA188F3ECD940D2`）。量化记录为DEPLOY committed=0、135862条、required Trigger不满足；正常131072仍失败。两处试探优化没有构成修复证据，均已撤回：尤其从political_values逐层复用贡献值会复制大型Object，不能因少一次静态投影就声称更快。原按key投影本来只复制一个数值。
- 撤回后native_unit_content摘要与catalog13逐字相同，来源缺项修复及已通过倒戈／分兵／日更新优化保留。最终catalog退出0、112/154检查保持通过；`round9-defection-regression-final.log`为84/84、26.23秒。focused diff --check无空白错误，仅现有LF/CRLF提示。没有Git提交，未修改原文编码、地图几何／GUI布局或逆向目录。
- 关闭recheck2失败窗后，00:39:30以build14副本打开普通`--world 1936.1.1 --subject CHI --session`交互会话，PID43088，日志`round9-defection-interactive-final.log/.err`。这是无夹具的初始世界检查窗，不输出完整玩法PASS；装载完成后的实际可见性另记。仍将非零部署及完整物流／海空等列为第九轮未完成，不擅自移交或封存整轮。
- 00:46:13核实普通会话PID43088可见且Responding=True、stderr=0字节；标题明确改为`Dillen Round 9 - Shared Pools / Defection Inspection - Incomplete`。00:46:50按实际窗口物理像素截取并查看`round9-defection-interactive-final.png`（1622×956），原生CHI模板及球形地图正常同屏。首次桌面捕获因DPI虚拟坐标偏移已被正确截图覆盖，不以那张偏移图当证据。保留本窗口给用户检查，不声称未完成的非零部署／自动围困／完整海空与物流已通过。

## 4.85 第九轮生产、整圈倒戈与新增内容集中集成（2026-11-19）

- 本批继续第九轮，未获授权移交余项，未提交Git。只读使用已有逆向成果，不改hoi3_code／参考版本、地图几何、GUI资源或原文编码。
- 真实CHI生产来源缺52004部长：经用户确认，新增独立原生静态Definition，来源为参考TFH国家资料中的同ID记录，不覆盖现有人物或转码GBK原文。
- 零级和非零级生产统一调用最终组织度生产者，取消零级直接写基础组织度的旧路径。正常预算仍131072；recheck5的放大量化在140509条提交成功，仅是定位数据，诊断后恢复世界，正常预算仍失败。
- 成本修正改为最后一次发布organisation.snapshot，避免每次更新小计时复制整份来源快照；保留陆／海／空全部完整性校验。曾尝试仅校验当前军种的做法已撤销，不能描述为最终优化。
- 增量冻结先后暴露refit／modernization空EffectBlock、List的非法element属性、Any主体不能传入typed Effect、静态资料Any引用不能直接definition_fields等错误。改用真实后继Effect门禁、合法List、显式主体类型与唯一静态定义匹配，没有添加noop或解除来源检查。
- 主工作区`round9-completion-freeze-main-2.log`退出0，112个Triggered条件程序和154个型号／获胜来源检查通过，24份挂载包摘要已核对一致。隔离snapshot1／2的中间成功不能替代此结果。
- `round9-completion-build-all-2.log`完整Release构建通过。第一批误选全101项得到90/101，失败包含施工中的摘要／Schema错误；`dds_image_probe`另有3009与旧3006数量断言不符，未修改贴图或该无关断言。第二批按原84项加实际地图模式回归集中复验，不把旧84/84作为当前结果。
- 新完整倒戈用例从真实世界副本构造明确隔离拓扑，检查全陆缘／空陆缘／缺陆缘、全部海缘／缺海缘、零概率和缺需求。实际每日检定不改种子、不抽中为止重试，运行结果需分别报告自然转移／未转移；不冒充历史自然围困或完整补给网络验收。
- 13:27:43启动build-all-2副本`dillen_round9_completion_7.exe`，PID46448，运行`--world 1936.1.1 --subject CHI --round9-smoke --keep-smoke-window`。日志为`round9-completion-window-7.log/.err`；装载、最终窗口与运行结果在本节后续补记，不以进程存在代替通过。
- `round9-completion-regression-2.log`最终85/85、384.60秒；实际map_mode为381.70秒。window7的整圈自动倒戈7/7通过，日执行4411873～4419382条、同日55条；两次正概率抽样225000/1000000均得到607535而未转移，未改RNG。明确计划的单／并列转移另行通过，不能拼成自然命中证据。
- window7仍失败四组：共享输入夹具要求叶直接带位置；零级正式部署150101条超131072；运输空路径触发合法返航而旧断言只接受blocked；库存路由测试仍从旧daily块抽取。保留错误日志，不改写为成功。
- window8修正实际OOB的继承位置夹具后，共享输入和日边界通过，部署仍150101条失败。窗口7／8正常关闭，不保留旧PID作为当前窗口。
- 生产完整性门禁仍保留陆／海／空三支。每支先独立核对真实目录计数，再复用已核对的catalog_size比较evaluations；已知Schema Decimal字段用类型化字段存在检查代替动态字段投影。没有删条件、放宽Missing或提高预算。window9实际诊断降至132274条，仍超正常131072；量化后恢复世界，正常失败保留。日边界组再次通过，窗口9正常关闭。
- 基础兵种字段的三次动态投影改为事务内单元素集合捕获一次，空Object仍保留元素，全部缺项／科技／输出检查不变；没有持久缓存。主目录freeze4退出0，112/154仍通过；build10退出0。
- 修正运输测试时不取消合法返航：检查returning/moving、真实基地和正距离路径、原位置留载、无到达回执、库存／权属不变及保存重载。库存测试改为编译已挂载的game.supply.network/run_supply_convoys并提取原机制块，保留原库存／预算／回滚断言。
- 14:02:35启动build10副本`dillen_round9_completion_10.exe`，PID44656；`--round9-recheck-smoke`现覆盖共享输入、付费部署、运输、库存路由、日边界五组，不冒充全套重跑。最终结果后记。
- `round9-completion-regression-3.log`85/85、370.72秒；地图模式370.70秒。选择严格复用regression2的85项，使用Start行读取名单；初次结果行解析因空格差异只取82项，数量门禁直接停止，未运行缩水集合。
- 只读核对地下消费者测试：现有occupation组没有地下record或非零驻军夹具，日界成功不证明新增长／侦破／扩散执行。后续须在既有窗口函数集中覆盖实际属性来源、0.1兵力／1.0组织门槛、数值省份ID回退、日去重及RNG回滚，不增加逐字段探针或以旧PASS代替。
- window10共享输入、运输返航、库存路由和日边界四组通过；零级部署也已越过正常预算门禁，但非零部署量化134284条，仍超3212。旧附加诊断用game.events调用内部organisation操作符而报undefined，掩盖真正的原始预算错误；删除这条无效的二次诊断，保留全事务有界量化、原世界恢复和正常失败断言，并新增正常成功的指令数日志。
- 最后一次局部去重：在paid_sources和paid_components校验后捕获各科技的兵种块，原未知字段检查／逐属性求和／缺基础值检查复用同一事务内投影。民兵样本原24×7次求和投影变为7次，不跨部件缓存军官／国家修正，不改变来源身份、持久字段、预算或Kernel。
- 最终build11／freeze5退出0，112条件程序／154型号检查通过；24份实际挂载包摘要一致。`round9-completion-regression-final.log`为85/85、375.32秒，实际地图模式375.31秒；没有把全仓101项称作全绿。
- 14:17:51启动新版副本PID39320，SHA256=`18F604789DB1038FED7BE6F422A8D920A82EC3E867E75D5670ED8BF0CD6FEA76`。window11五组全部通过，stderr为0字节；正常零级122260条、非零123086条，预算仍131072，实际最终组织度12.75。独立公式33与真实部署值分开；completed项目和购买等级仍是隔离夹具，不是完整军品付款验收。
- 五组为共享输入／外围、部署、运输／返航、库存路由、占领情报日界；输出明确`REMAINING CHECKS PASS`，不冒充全套window7重跑。14:30:03的`round9-recheck.bmp`和`round9-recheck-country.bmp`来自实际GL读回；前者已查看，原生CHI模板正常。测试结束恢复初始世界；窗口仍保留，不宣称进程退出0。
- 最终实际窗口`round9-completion-final-visible.png`已查看，Visible=True、Responding=True，标题Remaining Checks。负例最后一次Rejected曾残留于UI状态行（不是整批失败）；仅通过实际只读地图点击与国家检查刷新界面，没有隐藏日志或修改世界。选中省份5355，entity833526706655676210，world revision仍393；随后回到CHI资料。PostMessage不驱动实际光标的尝试未当作有效地图选择，最终以实际光标点击结果为准。
- 本批验收修复完成，但第九轮整体仍未封存。完整补给／海空任务战斗／改装周期，以及新地下消费者和战斗经验的实际场景仍有工作；没有转交下一轮。overview仅保留最新结果与边界，过程中间失败集中留在本节。

## 4.86 第九轮新增生命周期接线与完整窗口核验（2026-11-19）

- 本轮只继续第九轮，未提交Git、未移动逆向目录／改地图或GUI几何。旧PID39320已正常关闭。用户确认自行补充原生资源初值；缺supplies、fuel、crude_oil继续保留缺口，不把逆向临时构造零值或测试库存当开局状态。
- `round9-closeout-freeze-1/2.log`暴露Effect展开累计工作超过1048576：同一不可变callee的词元只收集一次，并把改装旧／新报价改为同一语法体上的有序双次执行。保留深度、工作量、调用数和运行预算，不通过抬高上限掩盖问题；回归新增重复展开局部名隔离。
- freeze3暴露空运Graph起点List元素类型不明；freeze4暴露最终组织度Graph目标上的非法后筛选。分别显式标注引用类型、移到合法外层门禁；freeze5/6通过，112个条件程序、154个型号。24份来源包摘要已重新核对。
- `round9-closeout-build-6.log`完整Release构建成功。首次回归因内容修改尚未同步指纹失败，保留`regression-1.log`；最终`round9-closeout-regression-2.log`为85/85、375.11秒，map_mode375.10秒。不是旧批次结果，也没有宣称全101项通过。
- 15:30:23启动完整窗口PID50596，副本`dillen_round9_closeout_6.exe`，SHA256=`3F281BEF4923CDD9CD4196D9A63592EFBE48D3E8A3B26195A77F62EEFEA3714F`。日志`round9-closeout-window-6.log/.err`。分组失败仍继续后续组并恢复世界；同步测试期间窗口不处理输入，不把已出现窗口当验收完成。
- 真实资料、科技、人物任免及分兵通过；自动倒戈7/7测试通过，两次22.5%抽签均607535未命中，observed_transfers=0。单／并列转移及军官守恒由明确隔离计划覆盖，不能称自然倒戈分支已观察。战略七日账本、护航需求及实损回执消费者通过，输入路由／覆盖标记为明确夹具，不代表真实破交生产者完成。
- 完整新增组发现测试错误：付费部件错误限制必须无历史型号；生产锁定实际CHI编制不存在的garrison；升级调用未挂载的game.events；将领只找直属任职；地下机制在首次create前被要求Active。集中修正测试选样／真实生产者准备／真实create推进，不填经验、库存、部件或伪造机制状态。新增`--round9-closeout-smoke`集中复验这五组，未修改的组保留完整窗口证据。
- 另有真实缺口：完整补给begin在原131072预算耗尽，尚未到库存就绪检查；源码一次执行全世界来源／需求／拓扑，不是某个已定位Aggregate公式错误。空运缺真实carrier／库存／当日需求；空战缺实际敌对同位编制及完整当前修正。生产／战斗还缺历史经验与型号等真实输入，不能将所有失败都归因于等待用户补资源。
- 完整window6最终为11/19通过、8/19失败，原世界恢复；`round9-closeout-window-6-visible.png`已查看，球形地图正常、Responding=True。最初关闭后两秒仍在清理，并非死锁；随后确认正常退出才启动新版。
- `round9-closeout-build-7.log`成功，仅重编测试修正，不修改已冻结内容。16:04:46启动五组集中复验PID47992，副本`dillen_round9_closeout_7.exe`，SHA256=`3C7567D04EA905D58C52E2EF97BB3DF3608CBF4B9F500AFA25B454D2E139A6EE`，日志`round9-closeout-window-7.log/.err`。未复验组仍引用本批完整window6，不声称19组全部重跑；最终结果继续追加。
- window7为1/5通过、4/5失败：零级部署122378条，非零123204条，正常131072预算下通过、不治疗、回滚和重载一致；没有适用的实际无型号历史叶，因此新无型号正例明确UNCOVERED。生产仍无满足资料门禁的CHI改装候选；其余暴露共用测试编译器只查NativeSourceDocument、不能选择已声明但无实例文件的纯操作符库，以及战斗夹具同样过早要求所有机制Active。
- 修复测试编译入口从已有共享NativeOperatorLibraries选择纯声明库并保留其嵌套库上下文；未知库仍拒绝，不增加游戏专用分支。战斗夹具在克隆上走真实首次tick，再隔离调度，不伪造Active。地下首次create已在window7实际成功（tick1）。build8集中复验，游戏内容及freeze6指纹保持不变。
- `round9-closeout-build-8.log`构建通过；16:17:04启动PID18008，`dillen_round9_closeout_8.exe`，SHA256=`C4A4EA7217FC6CBDBECB05A33AC7F4117FB501A8E0A5C4405562C62A77E145CC`。旧PID47992正常关闭；本次只复验受影响五组，不重复已通过的战略统计夹具，也不把未修复的补给／空战输入失败隐藏为成功。
- window8最终1/5通过、4/5失败，初始世界恢复。部署零级122378条、非零123204条通过；不存在适用无型号真实样本的分支保持UNCOVERED。改装实际候选资料不完整；升级234次真实单位刷新已执行，但没有可支付升级的有效已安装部件候选。没有填假经验、部件或IC。
- 战斗夹具首次实际tick创建6个机制，隔离时暂停5个；从CHI转选真实CHC攻击方，attacker=833975463224391、defender=105315751858545903、commander=13324083039662738614。总部技术刷新54031条成功，但unit10073967798430802722为historical_model_mapping_missing。地下首次create成功，技术刷新60200条成功，但unit921888537268075861同样缺型号映射。因此本次没有战斗驱动成长或地下扩散的成功运行证据。
- 16:36:18截图`round9-closeout-final-visible.png`显示原世界、1通过4失败和球形地图，Visible／Responding均true。实际鼠标选中省份9778（entity1862282285243723574，owner/controller均FRA），revision仍393，截图`round9-closeout-final-map.png`已查看；再点击原有控制按钮打开1001，`round9-closeout-final-event.png`已查看，CHI原生模板及CSV正文正常，未执行选项。标题仍Integration FAILED - Inspection Only，保持失败退出状态；保留PID18008给用户检查。
- 本批最终状态：底座85/85、冻结112/154、完整窗口11/19与受影响五组1/5分别报告，不合并成虚构的全绿结果。游戏内容在freeze6后未变，build7/8只修测试入口／生命周期准备。定点diff --check无空白错误，仅既有LF/CRLF提示；未提交Git，六个子代理均已停写关闭。第九轮仍未封存，原型号／经验初始化、补给分批预算、真实物流／海空／战略生产者继续留在本轮。

## 4.87 第九轮阻塞移交与第十轮外交开工（2026-11-19）

- 用户新授权将第九轮阻塞移交第十四轮并启动第十轮，主备忘录§4.5.12和游戏概览登记R14-01～07；上节“不移交／留在第九轮”仅为当批历史，不改写旧失败结果。第十轮自身完整外交／conquer任务没有被自动移交。
- 只读取既有参考009B80C0及phase_04停战报告，样本SHA见总索引；未启动新逆向、未修改hoi3_code。军事通行方向直接依据用户条件／效果词条，复用已有关系，未引入Kernel业务。
- 首次`round10-build.log`成功；`round10-source-freeze.log`拒绝给predicate_body附加argument_case（该属性仅为Effect现有能力），删除不受支持的声明，Trigger沿用显式大写tag；没有为大小写便利扩展解析器。Effect仍沿用已有大写规范化。本次无原文编码改写。
- `round10-build-2.log`通过；`round10-regression.log`20/20，6.11秒，涵盖语义绑定／Scope／事务／持久化／原生GUI与架构来源。不是旧85/85重报，也不是101项全量回归。
- `round10-source-freeze-2.log`成功，112个Triggered条件程序和154个型号；唯一内容变化层native_rhineland_events的指纹为335fa1200b5f5845c5f59391305dc089105fce3a198d21822ba501127c4741e1。未修改其余23层指纹。
- 核对路径后正常关闭旧PID18008。启动新版PID18676，`dillen_round10_diplomacy_2.exe`，SHA256=A115E18BDBC5C6C67A707A81CAC11D5F6AFD0AA123ECBE70838E63725D1CAA4B，参数`--world 1936.1.1 --subject CHI --round10-diplomacy-smoke --keep-smoke-window`。日志`round10-window-2.out.log/.err.log`；窗口结果待本批实际完成后追加，不能把进程启动等同于验收通过。
- 窗口17:44:33完成HISTORY／ACCESS／PEACE／DIPLOMACY和GL帧检查，全部PASS，stderr为空。历史加载约六分钟，集中事务／存档测试期间同步执行短时不响应，结束后恢复Responding=True；没有结束测试或跳过负例。最终逐字节恢复初始世界tick0/revision393/27052实体。
- 自动帧`round10-diplomacy.bmp`已查看，原生CHI模板、CSV正文及地图均正常。实际可见窗口`round10-final-visible.png`已查看；再用真实鼠标点击既有Open native Event1001按钮，`round10-final-event.png`已查看，Visible/Responding均true，未点击选项。保留PID18676，不宣称持续运行进程退出0。
- 增加CTest登记`native_diplomacy_window_check`，`round10-test-registration-build.log`通过，原程序与运行副本SHA相同；本次未额外再跑一遍该CTest，实际窗口即上述保留版验收。20/20相关回归、内容冻结和窗口结果分开报告。
- 本次没有改Kernel、地图、GUI几何或GBK原文；`git diff --check`仍报告source_layout中早已存在的production_share／research_allocation行尾空白，不为此改写无关大文件。未提交Git，未创建子代理。完整附庸／流亡／阵营后果及conquer仍是第十轮未完工作，不能因通行／离战切片通过而宣称整轮完成。

## 4.88 第十轮收尾边界与正式交互复验（2026-11-19）

- 用户要求第十轮收尾；源码核对确认尚有完整附庸、吞并／流亡、阵营后果、贸易租借与conquer实质工作，不能把第九轮获准移交套用于第十轮。已询问是调整范围封存并具名移交，还是补完全部机制及R14前置；未获回复前不改归属、不标整轮完成。R10-01～05的实际关闭门槛和参考入口集中于`docs/round10/README.md`。
- 核对009AA110实际调用004E7B00，inherit不是只换省份所有权；009AEBF0与effects.tsv对应release_vassal，执行体1474字节，不能把用户旧词条“无效语句”直接视为可用空操作。当前没有绑定这些效果，本批只验证其严格拒绝，不猜新规则。
- 修正上轮README的样本锁定出处：SHA在phase_04/surrender_and_war_end.txt第3行，不在CURRENT_INVESTIGATION.txt第3行；总索引用途不变，参考目录只读。
- 扩展既有窗口集中检查，不新增逐业务探针：六项未定义外交效果必须给出native_binding.effect_undefined，前置通行授予不能泄漏；1000140未冻结时调用必须拒绝，前置dissent和待选队列不变。新增正式Event1001／Decision new_deal原生按钮、过时操作资格重验、原子字段和保存续跑检查，结束恢复初始世界。
- `round10-closeout-build.log`Release通过，`round10-closeout-freeze.log`成功（112个Triggered条件程序／154个型号）；本批未改游戏声明或包指纹。核对路径后关闭旧PID18676。
- 18:23:48启动PID45224，副本`dillen_round10_closeout_3.exe`，SHA256=`321F05690DBEEFD0851B64DCEB5F35F168729F1640AB2B38832D263783895955`，参数仍为`--world 1936.1.1 --subject CHI --round10-diplomacy-smoke --keep-smoke-window`。日志`round10-closeout-window-3.out.log/.err.log`；85项集中回归为`round10-closeout-regression.log`，最终实际结果随后追加，不把进程启动算通过。
- 本批85项集中回归最终85/85、382.57秒，退出0；24层冻结指纹与首批完全一致。window3各组PASS，但源码复核发现“重新打开Decision后沿用旧按钮ID”会被面板身份门禁提前拒绝，不能作为资格重验的充分证据。修正测试为取当前可见按钮的真实ID，并明确断言PreconditionRejected／NoMatch；旧面板动作拒绝检查另行保留，不改生产规则。
- `round10-closeout-build-4.log`通过。旧PID45224正常关闭，18:31:23启动最终复验PID57172，副本`dillen_round10_closeout_4.exe`，SHA256=`D03480BAA1D62E6AC86D77FE2E4D96DEE7246429CE0E43B5E698B2C5BA15C335`，日志`round10-closeout-window-4.out.log/.err.log`。build4只修测试断言，85项基础回归对应的底座／游戏声明未改；本轮新窗口完整集中复验，不逐字段另开探针。
- 用户已明确回复“封存已验收部分，余项具名移交第十四轮”。主备忘录§4.5.13、游戏概览和docs/round10同步R14-08～12，原R10-01～05编号保留追溯。调整后基线收尾不等于完整外交／conquer实现；不再用本节前述“未获授权”描述当前状态，第十一轮未启动。
- window4最终全部PASS，stderr为0字节；18:38:47写出两个GL截图。当前按钮资格重验明确为PreconditionRejected／NoMatch；Event1001两次从同一初始快照提交均得到CHI neutrality97，Decision new_deal两次同样选择的存档一致，完成后所有测试修改撤回到tick0/revision393/27052实体。
- 最终读取`round10-diplomacy.bmp`，原生模板／正文正常；`round10-closeout-final-visible.png`实际窗口截图已查看，球形地图正常，PID57172的Visible/Responding均true。运行副本和构建目标SHA相同。没有把持续运行进程写成退出0，没有把未实现外交的拒绝写成实现成功。
- 主备忘录当前入口、原生集成checkpoint、游戏概览、round10说明和demo操作说明已同步最终封存范围。只改测试和文档；游戏内容／包指纹、Kernel、渲染、GUI几何、GBK及逆向目录未动。定点diff检查通过，仅既有LF/CRLF提示；没有提交Git或启动第十一轮。

## 4.89 第十一轮同步策略调用与控制归属（2026-11-19）

- 用户批准显式玩家／其余登记国家AI、可替换Dillen策略声明和最小通用同步Context Program调用。实现通过现有Parser／Semantic IR，不引入Lua ABI，不把新策略字段塞入Kernel业务分支。尚未获准缩小或封存第十一轮，经济／科研／外交提议／完整军事规划仍保留本轮未完状态。
- `invoke_context`共享暂存世界、预算和RNG，重新验证完整入口条件；命令列表只返回一次，内层失败丢弃外层已有写入。目标／角色类型和悬空引用、缺失角色、未知入口、递归32层及预算负例进入现有semantic_query_scope回归；native_semantic_binding追加目标和角色表达式的局部Scope改名测试。
- 首次generic回归退出7，原因为测试同时声明默认入口与命名入口，违反现有Context注册契约；拆成独立命名入口程序后通过，不放宽生产门禁。窗口测试首版编译失败是调用现有ApplyMilitaryCommand时误传具名map，已改回角色顺序vector，未新增宿主业务接口。
- 内容冻结先后揭示单文件多component、entity_table不支持fields写法、航空invoke缺右括号和重复require air_return；均修正声明，未对解析器容错放行。控制组件先附着、ai保持optional缺失，只有明确玩家初始化才赋值。
- 变化包最终摘要：country_mechanisms=`fa291e0e808c40a6ac2b7e69957a956488f3dd6e6b5c8992fb75e3e5cca63ee5`，country_contracts=`effdc4b8e867ed4f64948445dedaff4881ef429ee74cfc759aead10760ee315c`，native_country_content=`96de8ccf7e2eb3da2378a69461d44acc910df14af58f776552cdcd0eac77e264`。新增文件后重新生成FileCatalog，再刷新摘要；未用旧TSV漏掉新文件。
- `round11-freeze-final.log`实际冻结通过，112个Triggered条件程序、154型号获胜来源不变。首批`round11-regression.log`为81/85，四项失败指向旧包摘要；修正摘要和完成全量构建后，`round11-regression-final.log`为85/85、357.37秒、退出0。不是旧第十轮85/85重报，也不是所有世界窗口均通过。
- 第一版PID57264窗口通过归属、错峰、正式Decision及重载，但随后新增航空维护和加载后玩家缓存恢复，不作为最终证据。核对路径后关闭该窗口，20:00:27启动PID57228／dillen_round11_policy_2.exe；SHA256=`77F2D75C5643892BB1A62D2213BACCEAC39BEE1B3E08917C9AFD1518B588E6F8`。日志round11-window-2.out.log/.err.log；最终结果随后追加。原第十轮PID57172已正常关闭。
- 新增CTest登记native_ai_policy_window_check；round11-test-registration-build.log通过，构建目标与运行副本SHA一致。实际保留窗口版不再冒称额外运行了一次自动关闭CTest；当前85项选组不包含这个长窗口测试。
- 用户选择继续补查军事需求。只读listing及SHA匹配PE，证实008B7F80整数计数和输出累加，修正旧摘要“缺浮点公式”的归类；恢复008B9710的浮点分支、截断和常数，进一步定位基础设施派生量及战略资源加分。结果保存于Dillen docs/round11/military-demand-evidence.md，没有修改hoi3_code、重建Ghidra或声称运行观测。
- 定点git diff --check通过，只有既有LF/CRLF提示；未改地图／GUI几何、GBK或参考原文，未提交Git。两次组合文档补丁因错误占位上下文被工具拒绝，拆分正确补丁后应用，未绕过apply_patch或转码。
- 最终窗口于20:16:38完成并PASS，stderr为0字节，恢复tick0/revision394/27052实体。实际调度、正式new_deal提交、玩家／非活跃门禁、资格改变拒绝、同样RNG／保存续跑逐字节一致，原Event1001／Decision按钮和未定义外交边界复验通过。没有把航空缺输入查询当作成功返航，更没有把四类未实现规划算通过。
- 已查看GL原生事件图、实际可见球面窗口与控制台截图；实际向验证路径的PID57228发送只读`ai USA`，offset=6／controlled=yes，updates=0对应恢复后的新局。Visible／Responding均true。截图为round11-policy.bmp、round11-final-visible.png、round11-final-console.png；最终窗口保留供用户操作。
- 启动至全部专项约16分11秒，主线程同步测试期间不响应；复用现有round9-stack工具采一次调用栈（round11-window-stack.log），未解析出应用符号，不从裸地址推断瓶颈。随后日志正常完成，没有终止／跳过测试或把启动视为PASS。该耗时不是正常游玩性能验收。

## 4.90 第十一轮按调整范围收尾与策略基线复验（2026-11-19）

- 收尾核对确认经济／科研选择、外交提议、完整陆海空规划和AI事件选项仍缺实质实现，先询问是否调整范围。用户明确确认“封存已验收部分，余项具名移交第十四轮”，主备忘录§4.5.14及游戏概览新增R14-13～17；不将旧批次未获准移交当成最新限制，也不把移交冒充策略完成。
- 修正通用`invoke_context`资格拒绝时只保留外层调用位置的问题：使用被调用条件的sourceSpan，消息保留调用身份。既有semantic_query_scope用例增加资格Fault来源812、内层RNG创建／推进只应用一次、后继失败丢弃所有写入和RNG；不新增逐字段探针，不加入国家／AI专用Kernel分支。
- 窗口`ai TAG`改为读取权威字段后展开unavailable名称，显式区分ai_controlled与active；既有窗口专项新增每个实际缺口名称可见和玩家／AI区分断言。没有在界面另建策略状态、没有改原生GUI几何。
- `round11-closeout-build.log`完整Release构建通过；按上一批同85个测试名称集中运行`round11-closeout-regression.log`，不用变动后的CTest编号误选。实际FileCatalog重新编译并冻结，`round11-closeout-freeze.log`通过：112个Triggered条件程序、154个型号，24层包摘要逐项与首批完全相同。
- 核对旧PID57228确为Dillen副本后正常关闭；20:36:12启动PID58876、`dillen_round11_closeout_3.exe`，参数`--world 1936.1.1 --subject CHI --round11-policy-smoke --keep-smoke-window`。SHA256=`E2DBFB03816CC44DF59A75A3998E7278579B0C9C4DDD7C53AE22A522DF0E9543`；标准输出／错误为`round11-closeout-window.out.log/.err.log`。此处仅记录启动，实际验收结果完成后追加。
- 本次没有修改游戏内容／包摘要、地图、GUI布局、原始GBK或hoi3_code；没有提交Git、没有启动第十二轮。定点diff检查无空白错误，只有已有LF/CRLF提示。一次多文件文档补丁因checkpoint行上下文不完整被拒绝，未应用任何文件；拆分正确上下文后完成，不转码或绕过apply_patch。
- 集中回归最终85/85、376.41秒、退出0；semantic_query_scope及native_semantic_binding均通过，map_mode最后完成（376.39秒）。本组不包含长世界窗口专项，不能重复计数为第86个CTest通过；新窗口仍需等其完整事务／保存／GUI专项实际完成。
- window3于20:46:05完成ROUND11／POLICY WINDOW PASS及两张GL截图，stderr为空，恢复tick0/revision394/27052实体；实际窗口可见且响应。`round11-closeout-visible.png`和原生事件截图已查看。实际输入`ai USA`后发现控制台只显示末8行，九行输出挤掉国家／控制归属首行；`round11-closeout-console.png`保留此问题，不能用字符串级断言冒充完整可见性。
- 将同一只读查询压缩为四行（归属、调度计数、状态、缺口），新增输出行数回归；不改机制和字段。为避免将旧二进制截图当最终结果，重建窗口并集中复验；85项底座所对应代码和内容仍未再改变，实际新窗结果随后追加。
- `round11-closeout-build-4.log`通过；核对路径后关闭PID58876，20:48:29启动PID4996／`dillen_round11_closeout_4.exe`，SHA256=`F3D1EE7292AB1D3671810B08CA4CE2B51FB0C58B5F9419DD074C6C4BE4878EA0`；日志`round11-closeout-window-4.out.log/.err.log`。仍使用同一集中专项，不改变正式事件／Decision或测试资格来加速通过。
- 最终window4于20:58:28全部PASS并写出`round11-policy.bmp`／`round11-policy-map.bmp`，stderr为0字节。玩家／非活跃门禁、重复初始化拒绝、USA错峰、正式new_deal、资格变化、随机流／调度重载逐字节一致及正式Event1001／Decision原生按钮复验均通过；未知外交与未冻结conquer仍严格拒绝。
- 已查看最终原生事件GL截图及实际`round11-closeout-final-console.png`；四行查询同时显示AI USA、ai_controlled=yes／active=yes、offset6和四类unavailable名称。PID4996的Visible／Responding均true，运行副本与当前目标SHA相同。验收结束已恢复tick0／revision394／27052实体，updates=0不是未执行过策略，不向用户留下验收改动。
- 最终启动至专项结束约9分59秒；同步初始化／保存专项的时延不算正常游玩性能通过，也没有跳过负例。窗口保留供交互，长窗口不是重复计为第86项CTest。本次只封存已验收策略基线，R14-13～17仍未实现；主备忘录、游戏概览、checkpoint和round11说明已同步，不启动第十二轮或提交Git。

## 4.91 合并轮正式宿主、声明资源与真实初始化排错（2026-11-19至20）

- 后续实绩：最终基础回归87/87、460.40秒；world3通过且发现按钮标签未由原始Text命令输出，宿主按原按钮声明补文字，避免与已有列表标签重复。`round12-13-world-final.log`在610292ms完成27052实体、revision395并通过Decision／省份只读展示、保存重载；PID31248是该纠偏前版本。用户随后明确拒绝自绘前端，因此这些通过只证明旧宿主／数据通路，不构成新菜单几何验收。
- 2026-11-20纠偏：原`temp_frontend.gui`包含`country_selection_panel/mainmenu_panel`，`menubar.gui`包含`menu/menu_panel/menu_save`，`core.gui`包含`console_wnd/console_entry_wnd`，`eu3dialog.gui`有`DefaultConfirm`。应用新增的自绘shell不是这些原生内容的完整实现，须撤掉；新声明只挂原始文件及绑定，资源缺项严格诊断，不靠拷贝坐标重画同名替代界面。
- 纠偏集中菜单检查首次17/17仍未证明画面对齐：实际截图发现原生CENTER负偏移被现代inset居中规则再次扣去半个控件尺寸，背景被裁半、按钮错位；静态buttonText未按CSV键解析，显示`FE_*`。正式原生宿主现显式启用父锚点偏移坐标与静态文字本地化，根窗口和自动纹理尺寸分支使用同一规则；旧调用者默认行为保留，原始GUI坐标未修改。`round12-13-native-mainmenu-final.png`已实际查看，背景与中文按钮恢复原有布局；不能只凭无崩溃冒称视觉通过。
- 原树的三个同名按钮不靠重画独立子窗绕过，补通用`widgetBinding.path`逐层唯一选择，旧无路径的唯一性检查保留，错误绑定整批拒绝；原生console行按既有entry模板实例化。原`impact`需LiSu32／GB2312、`FPS_Font`需Arial14／ANSI，增加匹配原GFX的显式供应声明与ANSI支持，不替换字体。`FindWindow`与Win32宏冲突在宿主解除，未更名GUI解释器API。
- `round12-13-native-final-world.log`以370705ms建局后，在外交窗口暴露缺挂资源`GFX_checkbox_square`而退出，不能记为完整窗口通过。该精灵实际位于原`country_espionage.gfx`，增加同目录精确资产声明、同步包摘要，不换图片、不隐藏控件。随后将完整原生外交页纳入无需建世界的菜单资源预检，`round12-13-native-final2-tests.log`最终17/17、5.90秒；新的真实世界验证单列`round12-13-native-final2-world.log/.err`。

- 新增`apps/game/dillen_game`，原生顶栏／Event／Decision条目／省份布局复用原`.gui/.gfx`和CSV；共享成熟`NativeMapView`，不改变三级边界宽度或几何。工作包仍属于第12–13轮，未授权封存或移交较大余项。
- 首次全量构建后`round12-13-regression.log`为78/86。失败分别是内容／字体包摘要、interaction_adapter新增presentation_contract依赖未登记架构守卫、GUI精确计数随通用模板改变、system-font被误当bitmap，以及GUI集合误接受Value位置身份。按实际结构修正测试与适配器，不放宽身份／资源校验。原始44个bitmap与2个system请求分开校验。
- `round12-13-regression-2.log`为85/86；最后的真实`map_mode_probe`内存涨至约53GB而主动终止，不能算通过。同期正式窗口PID58192也从约6GB增长到41GB，核对路径后终止。原因是资源初始化对增长的完整SourceMap列表逐省写入，事务保留每个中间值，产生平方级复制；未用提高预算、减少来源检查或跳过真实地图测试绕过。
- 改为现有`aggregate collect/sum`，每资源固定次数写入；紧凑trace保存省份稳定引用和对应产出值，完整path/digest/历史状态仍由省份初始化来源追溯。fixture增加不同省份数量的写入次数不变、完整追溯、历史优先、控制权口径、重载／重复初始化和缺口断言；无Kernel业务或新聚合能力。
- 加可选host初始化阶段回调，正式窗口线程安全显示阶段；不把显示进度接入权威规则。修复后`round12-13-world-2.log`372979ms完成27052实体、revision395建局，内存未再出现前述膨胀；随后顶栏绘制失败。真实缺项是`GFX_button_outliner`定义在未挂载的outliner.gfx；增加显式原生资源声明，不能用空纹理忽略。该次窗口仍记失败，不因为建局成功冒称渲染通过。
- 集成省份面板时，`../../interface`payload被Package路径门禁拒绝；将原生dasset与payload同放interface，并用独立精确源层与manifest，不放宽路径安全约束。省份文字World Query补显式`result=entity`，避免错误继承world结果类型。未使用的完整外交窗口要求impact字体，宿主改为只收集实际挂载窗口及地图文字的字体需求，不凭空替换字体。
- 核对counterarmysize.dds为384×64六帧并查看解码图后，仅更正缺失TGA引用。用户选择mountain_gun三层复用alpine_artillery，改的是内容资源路径，Sprite身份保留。原mapitems.gfx另有TGA缺项，未自行代换或宣称军牌层已实现。
- 输入路由将菜单／确认／事件／控制台的模态命中与底层渲染分开；跨世界重置旧输入。慢tick完成后先发布并重建面板，再安排下一tick，防止连续Busy饿死界面。普通Event／Decision资格拒绝返回原因，不抛成自动暂停故障，遵守用户“事件不自动暂停”的新规则。
- `round12-13-menu-13.log`菜单、字体、纹理及顶栏预检通过；`round12-13-build-final.log`完整Release构建通过。最终集中87项与新世界窗口单列日志`round12-13-regression-final.log`、`round12-13-world-3.log/.err`，本条追加时仍在运行，后续实际结果见游戏开发概览；不把旧85/85计作新结果。

## 4.92 地球仪拖动与省份建筑内在尺寸（2026-11-20）

- 用户反馈球体不动、建筑图标巨大。源检查确认正式省份面板使用原 `province_interface.gui/.gfx`；问题在宿主接线，不以修改原GUI坐标或全局缩放系数遮盖。
- `main.cpp::Event` 将像素差除以1600／900再传给按像素工作的 `MapCameraController::Drag`。移除第二次归一化；不改成熟地图相机／渲染器。现有 `VerifyReady` 走同一Event路由，精确比较80×20像素拖动、释放后停止、滚轮、模态／省份遮挡、1280×720窗口坐标和相机恢复，不仅检查“数值非零”。
- 建筑模板默认Sprite为 `GFX_provinceview_supply`，纹理64×64。旧宿主先解析模板再替换36×24建筑Sprite，故目标矩形错误。改为原生绑定 `item.sprite` 在模板布局前生效，保留原22像素行高、等级条坐标与三帧裁切。
- 首轮集中为16/18：通用动态尺寸不加选择策略会改变CHI Event依赖占位图的既有图槽；另将新绑定命名为 `assets/bindings.dasset` 会在文件目录层遮蔽正式前端同名文件，暴露未隐藏子菜单的 `Arial12_headline` 字体需求。这不是需要新增替代字体。改为独立 `province_bindings.dasset`，通用 `spriteSizing` 默认 `declared`，仅省份建筑显式选择 `selected`。非法策略拒绝、绑定失败不部分生效，旧Event断言不改。
- 曾按省份源ID登记30张专图，但用户得知1154个 `._provimg_*.dds` 实为元数据后要求暂不接图片区；本批已撤回新增图片资产／绑定／相关验收，保留原图与明确未接状态。不得把这块写成已完成。
- 最终Release完整构建与18/18集中回归通过（12.16秒），日志 `round12-13-map-province-final-build.log`／`round12-13-map-province-final-tests.log`。真实世界窗口 `round12-13-map-province-final-world.log/.err` 通过：372008ms、27052实体、revision395，输入／十种建筑尺寸／只读查询／保存重载检查成功，错误日志为空；保留既有缺层诊断，不声称合并轮全部完成。新窗口使用无新控制台方式启动，不再堆积可见辅助终端；旧Dillen测试窗已关闭。
- 实窗PID60864核对路径、可见且响应正常；仅PostMessage模拟拖动未造成可见旋转，不能拿该次截图冒充成功。改用系统鼠标右键按住／移动／释放，球体从非洲转至东亚，前后截图 `round12-13-map-province-fixed-before.png`／`round12-13-map-province-fixed-after-drag.png` 均已查看。程序SHA256为 `3287AA47330C7EE7166456974AE273086A8E8D470DE4113323AFA170DC8ACA59`。原生建筑纹理与背景另作只读解码核对，原DDS未修改，未恢复已撤回的省份图片接入。

## 4.93 省份／选国原生绑定与实际参考进程对照（2026-11-20）

- 最新用户指定中键拖动，§4.92的右键测试只证明旧错误绑定会动，不代表正确操作契约。本批仅改宿主按钮与负例断言，成熟相机数学和边界渲染不动。旧Dillen窗口正常关闭；不关闭用户HOI3进程，不增加可见辅助终端。
- PID17912指向用户参考目录的hoi3_tfh.exe，SHA256为 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`，启动MOD为Shower of Flowers5。Win32正常点击所得杭州省份栏与保留导出相互核对；不将线程快照或静态分析写成函数运行追踪，REA当前原生观测工具Windows不可用。
- 专图优先／地形图回退见 `006de5f0.c`、`0072e710.c`；杭州5639的丘陵图运行版与Dillen哈希相同。西峰9202没有专图，但实际地形尚未验证。1154个AppleDouble不是1154张缺失省份图，图片区仍按用户要求暂停。原生建筑行背景噪点在参考实窗也存在，不擅改DDS。
- 通用GUI绘制原先跳过maskFile；宿主现在绑定明确的旗图＋原mask/frame，验证原maskedflag.fx／maskedflag_greydown.fx并缓存合成图。原生负四分之一圈按参考Y-up投影转换为屏幕顺时针；非直角或异尺寸frame/mask带旋转明确拒绝，不冒称任意FX解释器。蒙版输入使用与draw_list一致的snapshot身份，避免误用文本编辑器的GuiInputWidgetKey导致悬停／按下永远不匹配；选中国旗的实际控件与绘制副本listName同步。
- `adj`恢复邻接列表，`claims`恢复核心旗帜；通行类别未接时隐藏该类别图并记缺口。绿色／灰色标记按DDS像素核实而非猜帧。首批集中17/18：邻接Query的types裸列表被Presentation内容格式拒绝，改为既有两条单关系Query、按实体ID去重合并，任一故障不显示半套列表，不改IR。
- 接原lobby后暴露缺少显式NSimSun12 GB2312供应声明；另一个LiSu impact_small供应高度误写18，原core.gfx实际20。按原定义补正后菜单路径通过，未换字体规避。随后集中18/18、10.28秒（`round12-13-native-panels-final-tests.log`）；这还是下项format修复前的二进制，不直接当最终结果。
- 已查看 `round12-13-native-lobby-loading.png`：原书签背景／说明和蒙版国旗出现，但标题偏左。根因是解释器alignment别名缺少原生 `format`，不是原GUI位置错误；新增合法枚举读取、显式alignment优先级及负例，保留原坐标。最终集中与新版真实世界证据随后追加。
- format新增负例起初误以为严格Schema诊断会令LoadSource立即返回false，实际既有契约积累LoadDiagnostics；只修新测试观察诊断，不改加载行为。该次17/18失败保留在 `round12-13-native-panels-final2-tests.log`。
- 首个真实世界 `round12-13-native-panels-world.log` 在475434ms建局：27052实体、预览revision394；选国／Play、中键及右键负例、十种建筑尺寸、邻接点击、只读与保存重载通过。但截图仍暴露建筑列序、未建等级灰块问题，不把该二进制当最终版。
- 已逐DDS核对正确列序，并从 `006dc380.c:294` 确认未建plupp应隐藏；三帧是绿色、棕橙、灰色，没有黑色空槽帧。以内容 `empty_level_visible=no` 隐藏未建标记，露出原底板，不改背景DDS或36×24尺寸。不能只因第三帧不是绿色，就认定它是未建等级。
- 最终Release构建通过，`round12-13-native-panels-final3-tests.log` 集中 **18/18、11.57秒**；对应测试程序SHA256为 `3363A3F70D495B7375357D3C0AFD415BF8E511FA11EB6FAC32B116A0ABD3B3E3`。新旧结果分别记录，PID65548的中间建局主动中止，不计通过。
- 已查看最终 `round12-13-native-lobby-final3.png`，书签与国家标题按原format居中。该截图在加载阶段，推荐国旗因Busy呈禁用灰色，不能以它证明就绪后仍为灰旗或冒称完整选国设置齐全。另一个无世界展示窗口43716因系统拒绝切前台，实际鼠标脚本在焦点校验处停止，未发送点击，不记录为实际输入成功；该临时窗口已关闭。最终世界输入仍由真实Event路由专项验证，随后追加最终窗口结果。
- 最终 `round12-13-native-panels-final3-world.log` 全部PASS：385103ms、27052实体、预览revision394，玩家确认后不重建；中键像素差、右键不旋转、模态遮挡、邻接选择、只读、保存／重载字节一致通过；Decision4／诊断0、省份缺口9，stderr零字节。已查看最终省份截图，列序及隐藏未建标记与参考实窗相符；原省份GUI／GFX与Event GUI哈希仍与开工时相同。
- 最终窗口PID14160可见、响应正常并保留；再次尝试系统鼠标中键操作同样因前台焦点拒绝而停止，未发送输入，不把它当作实际拖动证据。只有Dillen最终窗及原HOI3参考窗保留，没有新辅助控制台或Git提交。检查既有map_land_coverage_raster缺层诊断，不以本次界面验收宣称全部地图图层完成。

## 4.94 邻接提示、原生省名字体、顶部旗及窗口比例（2026-11-20）

- 顶部黑旗根因是缺玩家旗图绑定，不是原frame/mask坏掉；新增玩家source_tag Query与masked-sprite追加，原93×64框／蒙版／FX路径正确不乱改。ALG/MAD/MOR/TUN/LBY/FLL/RCM缺旗图，具名保留，不替换。
- 原邻接icon此前刻意隐藏，本批读取声明且摘要校验的adjacencies.bin类型，结合权威Query海陆选择原GFX，提示使用PV_* CSV；类型缺失隐藏而非默认绿色通行。宿主此前根本没消费tooltip，补原ToolTip模板、悬停命中／延迟、按文本收拢maxWidth/maxHeight、原背景与字库，非战时通行判断。
- `0084F570`的省名字体是tahoma_60→Arial45chi普通宋体／深灰；此前Arial16_black和16/12距离档为临时显示。`00855EA0`明确时间alpha增长但时钟实现／原秒数未证，1500ms为Dillen显式呈现参数。既有Flat状态只读门控，对称淡出按用户要求，不伪称原版完全等同；字库缩小改独立线性采样，其他帧纹理不变。
- 本次参考进程PID17912及SHA与保留导出一致。REA本机UI工具仍不支持Windows，使用Win32窗口采集；后续焦点校验成功后进行了正常鼠标导航，取得`round12-13-hoi3-labels-land.png`细灰省名实图。早先海上截图不构成文字缺失原因或淡入耗时证据。
- 拉伸变形根因在frontend Draw的width/1600、height/900分轴缩放，不是GUI设计尺寸。现统一min比例，并扩展逻辑布局空间保留原GUI锚点；鼠标命中、输入法、tooltip和地图文字逆变换同步，地图输入维持原坐标路线及中键约定。
- 集中回归与最终世界窗结果在完成后追加；本轮中间世界加载进程在完善tooltip最大尺寸及验收取景／首帧设置时重开，未跑完的启动不计作验收通过。无逐业务探针、无新机制、无原文转码、未修改逆向目录或提交Git。
- 最终`round12-13-labels-flags-ui-final4-build.log`通过，集中19/19（10.30秒）；`final4-world.log/.err`全部PASS、stderr为空，364132ms、27052实体、预览revision394。测试需先绘制确认后的首帧再检查旗图队列；省名取景选可见赤道陆地，不能在默认海面或不允许展开的高纬度把“无字”误报为字体失败。真实鼠标悬停得到完整邻接CSV提示，实际宽／高窗截图保持原旗帜和图标比例；近景细灰省名截图已查看。PID64460保留、1600×900、响应正常，19/19不等于完整合并轮完成。

## 4.95 新省份专图绑定与字号调整（2026-11-20）

- 用户新迁入1160张256×180 DDS（686张32位、392张DXT5、81张DXT1、1张DXT3）；全部通过现有解码器，不再沿用30张真实图／1154个AppleDouble的旧目录统计。一份PDN不装载，12个图像ID尚不在当前地图定义，清单见合并轮RESOURCE_GAPS。
- 原`terrain`并非空白专图容器：它由原GFX缺省资源解析为256×152。本次只在原绘制队列位置替换采样图片，保留目标槽位、裁剪、透明度和后续overlay；通过显式cover裁切上下各14像素，不将256×180照片压扁，也不在队列末尾追加照片覆盖邻接／资源UI。
- 选择依据只取`province.source_id`，内容声明目录／前后缀。无专图时清空并隐藏，重复选择恢复正确图片；不按国家、文件显示名或内部EntityId猜图。实际地形字段仍缺，不能借GUI缺省plains放行。
- 省名字号16→24，原字库、深灰、线性采样、Flat状态门控及1500ms淡入淡出不变；不改变地图控制器、原GUI／GFX或图片字节。
- `round12-13-province-pictures-build.log` Release构建通过；集中`round12-13-province-pictures-tests.log`19/19、39.49秒，含1160张实际解码与图片层级／尺寸／隐藏负例。
- 最终`round12-13-province-pictures-world.log/.err`全部PASS、stderr为空，954832ms／27052实体、预览revision394；宁波源ID5623专图、有图→无图→有图切换、原尺寸与覆盖层、tooltip、只读及保存重载一致通过。首次等待脚本达到轮询期限时应用仍正常初始化，未结束应用或误记成功；继续等待直到完整PASS。约15.9分钟的启动耗时作为当前结果保留，不凭猜测修改无关历史初始化。
- 已查看`round12-13-province-pictures-ready.png`与`round12-13-province-pictures-labels.png`，普通系统鼠标通过目标／焦点校验后展开地图；宁波照片与原旗／邻接覆盖层正确，津德尔省名字号已放大、仍为细灰字体。PID13064可见且响应，最终SHA256=`6F5B00FCEA6F1D0EB7471F44420903A74020621D4C0165DCF6C8133D886E778C`。只保留本次测试窗，无新辅助终端；未改逆向目录、Kernel、地图操作或原GUI/GFX布局。

## 4.96 原生地形图、边界笔刷、共源高光与zoom（2026-11-20）

- 本批前半完成权威地形派生／历史覆盖／Query与原GFX回退。`province_terrain_import` self-test、emit、最终check通过（14187省、11类）；原`province`表只加地形列，源ID、栅格和照片不改。详见`docs/round12-13/NATIVE_TERRAIN_AUTHORITY.md`。
- 原图集以`8×方向码/255`寻址而非`code/32`；原FX有效格区不是整格。旧province／region纹理混合强度还在透明区保留了底色，导致多轨粗线。修正实际line shader的采样与alpha，保留三类线宽0.75／0.86／1，离线4096点截面从双强笔画变为单笔画。证据与当前GL之间的边界见`BORDER_SAMPLING_REVIEW.md`，没有改图集。
- 用户随后的高光反馈暴露独立问题：raw ID黄色混色没有走province resolve，而原resolve只存RGB；土地长折线简化后的一轮Chaikin又把长边切走25%。移除土地Chaikin，改resolve为双ID＋一屏幕像素覆盖率，统一填色／环境／选中／拾取；不增加任何平滑、不改岸线和河流。原native FX是lookup增亮，政治近景约11／地形25的等RGB加亮，不是独立高光DDS。
- 当前参考PID14632的SHA已重新核验为`a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。已正常鼠标点击南雄并截图前后，三点增亮约(10,11,11)、(9,11,11)、(10,11,11)，外省点不变。本轮没有注入或调用跟踪；静态FX、保留capture和当前屏幕证据分别标明。保留导出显示相机FOV约0.785rad、初始化值40，旧capture也记录过高度40；它不等于当前运行时下限，`minzoom`可改变下限。不凭此伪称Dillen参数是原版常数。
- 用户另授权收紧zoom：仅原生宿主nearDistance从0.02→0.07，不改变通用控制器、中键／右键、滚轮步长、FOV或字号24。新实窗同区域不再放大到单省占据大半画面。
- `round12-13-terrain-border-world.log`为中间版，381945ms真实启动并通过当时全部检查，但用户指出高光问题后不作为最终版。其外部3秒阶段计时保留，用于加载诊断；没有改性能代码。初始化科技历史／刷新／生命周期约占83%，未发现同日期预览→选国→Play重复建世界，具体成本及优化顺序见`STARTUP_COST_REVIEW.md`。
- 最终Release全构建通过，`round12-13-highlight-tests.log`25/25、15.93秒。新增既有smoke的`--boundary-check`首次只有整幅对角线夹具未覆盖到AA，原因是跨63/64宽的简化长段触发周期回绕；改成跨度小于半幅、仍带阶梯的局部夹具，保持全部断言，`round12-13-highlight-boundary-check-final.log`通过。其范围为3种局部拓扑×2个zoom，验证颜色重建主导ID、拾取、白色高光、窄AA，另有CPU共源和0.75误差检查；未把此结果外推到跨半幅地图长段。
- `round12-13-highlight-geometry-world.log/.err`最终全部专项PASS且stderr为空：398061ms、27052实体、revision394，读写边界及保存重载一致。二进制SHA256=`A3E222D3F9FE81817EF1484D446CB93B6A820F5EF198BD3E6F369DD7E17D69A5`，PID18612保留。系统中键／滚轮／左击大埔、安远已验证并查看同区域截图，蓝色地块选中仍为淡白增亮，不再变黄；country／province／region保持单线，没有此前长边切角带来的大片漏填。
- 旧测试窗已按授权关闭，HOI3保留，辅助等待和构建进程均结束；未提交Git。`map_land_coverage_raster`缺层与其他合并轮义务仍保留，不把本次画面核对当作原版所有渲染分支完整实现。

## 4.97 顶栏权威状态、原生通知与首次产量（2026-11-20）

- 并行子任务限定IC、政治池、开局money／fuel，统一集成后关闭子代理；规则只在原生内容声明。保留原生topbar／alerts、Query与唯一库存，不改地图／Kernel。参考SHA为`a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`，只使用已有静态导出，不写逆向目录。
- 汇编纠正旧摘要：money槽传入基础IC，不是消费品份额；外交初值先整除5；顶栏leadership_number读军官比例。用户确认首次fuel用无库存门禁能力×30，不能复用参考部队赠予或以fuel=0解除循环。
- 初始化接线早期失败保留于`topbar-authority-world-*.log`：摘要更新遗漏、optional Decimal不能赋null、并行中间稿引用已移除字段、Trigger预检角色缺少静态实体类型。最终用known标志而非null，角色显式world实体Scope和类型化faction列表，内容包重新冻结；没有把解析失败当运行成功。
- `world-5`及广回归map_mode在新加入的`supply.sources::refresh`超过2000万预算。该入口复用现有生产者、无补给流转；新局预算与既有日算法统一为6400万，没有继续无限放大。当前内容`topbar-authority-map-regression.log`1/1、469.11秒通过，`world-7`完整启动通过。
- 广回归`topbar-authority-full-regression.log`实际94/98、542.65秒。除上述已修复项目，其余三项：旧Event宿主Decision源层缺项导致摘要期待`6821fb25…`；地图内容生成器输出与当前已含地形的表不同；DDS实际4139而断言仍3006。本批未修改这些独立问题，不能报告全仓绿色。
- `world-7`中间版417754ms、27052实体、revision398；14读数、27国外交、92国间谍缺口、库存重试幂等与保存重载字节一致通过，stderr空。实际截图发现动态tooltip没有显示：宿主`UpdateTooltip`只接受静态tooltip，虽解析器已读到tooltipSource仍被丢弃。修正宿主同时读取动态来源／本地化键，新增原生IC／补给／外交／军官悬停断言；不能仅凭DataRegistry有文本就声称悬停已工作。
- `topbar-authority-final-build-3.log`构建通过；最终集中`topbar-authority-final-regression.log`18/18、7.61秒。最终实窗在`world-8`单独复验，还增加money／fuel倍率回执、已有库存保留、未知库存不造零、初始化不扣原油的断言；最终结果待实际完成后追加。
- `world-8`的原生动态tooltip断言通过，但BRA/money的新增倍率断言失败。源码核对发现测试直接用宿主double乘法比较，未遵循引擎定点／两位存储契约；同时内容先将gross转Decimal再乘30会提前量化。改为整数gross_milli先乘倍率再除1000入库存，测试复用FixedMultiply／FixedDivide／InternalToStorage精确比较，不加任意epsilon、不删断言。失败日志保留；`world-9`重新验证该最终内容。
- 毫量表达式首稿多余右括号使`world-9`在布局发现阶段退出；修正两行表达式并重新冻结后，`world-10`以419423ms启动，37国money（非零5）、141国fuel（非零14）及全部回执／幂等／重载通过。实鼠悬停截图确认原生动态tooltip；不能把这项通过替代后续真实点击检查。
- 实鼠按下到释放之间经过Poll重建：`ResolveNotices`每帧清空deque，旧pressedSnapshot所指的定义被其他控件复用，曾误触发国家检查／外交面板。改为按通知身份缓存map节点，节点跨帧不销毁；不再只设置app.console而漏改DebugConsole自身状态。回归夹具起初未提供原图集648×32的纹理尺寸，命中区域为零；补齐夹具尺寸后保留跨帧／前项消失断言。`topbar-authority-final-regression-4.log`19/19、7.07秒，最终宿主构建日志`topbar-authority-final-build-6.log`，测试补构建日志`final-build-8.log`。
- `world-11`全部窗口、初始化、幂等及重载断言通过，stderr空；实鼠点击后查看`topbar-authority-final-notice-console.png`，原生通知正确打开诊断控制台。随后正常关闭PID24060，避免锁住下一版书签修复构建。

## 4.98 原生选国书签列表装配错位（2026-11-20）

- 用户截图的首项压住页签、标题和日期贴左截断、右框被裁，不是原生纹理缺失。`AppendStartEntries`只取了list.rect原点，漏了列表边距／首项spacing，又把整行裁到235宽；每帧清空临时定义也会让真实跨帧点击引用失效。
- 原生声明：`lobby.gui:402`，list=(-5,44,235,342)、borderSize=(10,0)、spacing=2；`temp_frontend.gui:1000`行高42，按钮偏移(0,-1)、title=(7,2)、date=(5,20)，保留impact_small／Arial12。
- 同SHA保留逆向：`hoi3_code/_ghidra/export/listing/00a8.asm`中00A8C113读取borderSize第一个word，再由00A8D70B存入统一border；`decomp/00a8/00a8e390.c`普通列表从(border,border)计首项spacing，再逐项累加高度。由此背景应在(5,55)，不是旧(-5,43)。这是已有静态证据，没有声称本次观察参考进程。
- 宿主采用原边距和步进，行模板使用自己的横向范围、保留列表纵向裁切；GUI/GFX及原文本编码不改。动态行按列表名／成员ID缓存定义。现有菜单窗口验收补首项与页签不重叠、完整背景、原字体／文字偏移及右边缘跨帧点击断言。
- `bookmark-layout-build.log`通过；`bookmark-layout-tests.log`7/7、5.75秒。新版PID30632以`--menu-check --keep-window`打开，`PLAYER_BOOKMARK_LAYOUT`／`PLAYER_LOBBY_CHECK`／`PLAYER_MENU_CHECK`通过，stderr空。已查看六行完整列表与1936选中态截图，系统鼠标点击右侧区域成功。首次鼠标发送因没有前台焦点被安全拒绝，激活已核验的Dillen窗口后重试成功，没有向其他窗口发送输入；不用菜单专用窗冒充新的真实世界构建。

## 4.99 八国顶栏来源、原生 tooltip 与边界审计（2026-11-20）

- 用户要求至少七国核对；本批世界验收显式指定 CHI、GER、USA、SOV、ENG、FRA、JAP、ITA。读取主体逐国切换，不修改实际玩家／AI归属；比对实体字段、Query结果、14项格式化读数、真实旗图及保存重载，区分查询正确和来源完整。
- 原六类来源缺口通知误占原生 gameplay 帧，已撤回为诊断。现仅真实可见、可用且已登记的 Decision 触发 frame13；tooltip使用原 CSV，`$LIST$`来自真实资格列表，点击复用原生 Decision 入口。没有把尚无完整生产者的告警写成已接通。
- `topbar-eight-country-regression.log`首轮16/18：架构守卫漏记现有 presentation→map_adapter 的 CMake私有依赖，另有绑定资产摘要过期。仅同步真实边和摘要；没有放宽Kernel依赖。第二轮18/19暴露原 CSV 颜色标记 U+E70D 被错请求为NSimSun字形。
- 原GFX使用`colorcodes`，解释器此前只消费`color_override`。复用已有palette结构识别原字段；布局消费已声明的§X及八组已核实CP936别名，字体建表前只过滤这类零宽控制；未声明PUA不删、CSV原字节不改。`topbar-eight-country-regression-colors.log`21/21、7.28秒；内容集成修正后`topbar-eight-country-final-tests.log`21/21、7.16秒。它们不是八国真实世界或全仓全部测试通过的替代品。
- `world-1`停于色码字形；`world-2`触发apply_effect展开预算1048577。将每日IC／政治生产入口改为已有同步`invoke_context`复用冻结程序，不提升解析预算、不复制公式、不改Kernel。
- `world-3`发现新增`topbar_capacity.dsource`对`static_modifiers.txt`的整条binding遮蔽既有难度定义。删除本批重复布局，将新Definition映射加入既有`economy_base.dsource`，保留原difficulty/base/local定义与严格引用检查。
- `world-4`的历史包摘要辅助脚本按Unicode字符lower，和引擎UTF-8路径字节的ASCII lower不一致；修正辅助计算，同引擎得`5708e035155c3dac37ece7752771995136edd64f6579d7af915c7d74ba6d5bcb`，未改历史文件编码或源文本。
- `world-5`发现未提供任何实例的political_allocation类型未进入冻结Catalog。撤掉尚无实际声明的profile迭代支路，保留历史份额／现有allocation／显式命令，不造假Definition、不把游戏规则塞入Kernel。用户已要求缺省开局值继续按完整逆向路径核实，不采用临时构造0或静态平均分配。
- Kernel盘点98文件，重点审读工作树增量、SourceLock、Semantic/Context、Query与日历；未发现已证业务硬编码。架构守卫修复相对路径、递归、尖括号和未知Kernel引用漏检；反向Runtime friend耦合见独立审计，不把测试通过写成绝对无缺陷。
- 十个旧构建目录已核对未跟踪、无重解析点且无运行程序，合计约41.22GiB；安全清理命令仍被执行环境策略拒绝，未删除、未绕过、未释放空间。两处旧快照含指回真实工程的junction，继续保护。原生历史、逆向证据、玩家存档与当前构建不在清理范围。
- `world-6`通过静态冻结后在政治初始化的Suez真实条件达到每国1m执行预算而失败。核对该条件确实贡献领导力修正，未删除条件或用false放行；把内容入口的执行预算按既有初始化量级设为20m，Kernel解析预算不变。尚未据此声称日更新预算／性能通过。
- 随后逆向补查确认004D2B60 reset实际将领导力四槽各写Q15=8192；不能停留于构造前段临时0。已作为原生Definition接入，历史／已有分配优先；不等同AI调整后的份额。间谍初池不能从reset=0推出最终余额，国内优先级1、初始部署及两次处理阶段的完整前置仍未接齐，见政治开局专项报告。
- `world-7`在一个 .dstatic 内放两个根而被严格拒绝，已拆成独立political_allocation.dstatic，不改解析器放宽文法。新版构建通过；`topbar-eight-country-release-tests.log`21/21、6.78秒。`world-8`继续八国集中验收，最终结果待实际结束追加。
- world8在政治初始化中持续增长：最后采样CPU937.53秒、工作集45,580,779,520字节、私有内存47,386,210,304字节（约44.2GiB），窗口仍响应但不能视作完成。核验exe路径后仅停止PID25920，不动其他进程；临时20m内容执行预算撤回1m，不继续靠扩预算通过。八国Query／重载尚未执行，必须记为未通过，不把stderr空或窗口响应当成功。源码存在逐省list_append完整回执与StagedSemanticWorld保留每步完整字段值的组合，可能形成高额重复保留；还需修复前后对照，未改Kernel或据此声称根因已验证。

## 4.100 选国标题多余tag（2026-11-20）

- 原`lobby.gui:286`的selected_nation_label仅声明名称槽，Arial16、centre、原尺寸与位置；`player_start.hpp:155`却额外拼接`" (" + player_ + ")"`。已删除这段宿主拼接，保留本地化名称与内部身份tag分离。
- 菜单窗口验收新增对当前书签九个唯一国家的名称／原字体／实际绑定检查：ENG、GER、FRA、USA、JAP、SOV、ITA、CHI、CHC。日志逐项输出名称，不以CHI或USA单例外推。
- native-country-title-build.log构建通过，native-country-title-tests.log 5/5、19.14秒。native-country-title-window.log菜单全部通过、stderr空；对PID30432实际点击单人游戏并查看native-country-title-selected.png，标题为“美国”，没有括号tag。保留该菜单专用窗口，不加载地图／世界，不作为§4.99的八国权威数据通过证据。没有修改原GUI/GFX/CSV布局和内容，没有提交Git。

## 4.101 政治初始化整值累计与独立预算阻塞（2026-11-20）

- 逐省更新整个leadership对象、追加完整provinces列表，执行输出和staging pending均保留各步值，提交还构造前后值；形成Θ(N²)载荷，不是仅替换fields_最新值就能消除。已用现有collect/sum改为三次固定写，来源与公式不变；未合并Runtime命令、未清空事件或删条件。
- 加入通用初始化阶段统计：主体数、最大指令／命令数、耗时，失败也报预算消耗。应用既有world-check增加八国政治收据完整性、恒定写入界限、重试与重载断言，尚未运行到该验收阶段。
- political-memory-world在supply.sources阶段越过12GiB监测线而由外部守护停止；不是政治故障复现。第二次外部阈值24GiB，完整通过供给与IC，政治仍达1m预算，451.42秒失败。包装器发现ExitCode空时原会返回0，已修正为未见PLAYER_WINDOW_CHECK成功标记即失败；失败日志保留。
- 将内容政治入口设8m后，political-memory-world3完成全部146国政治初始化：102521ms、最大1699785指令／157命令。政治阶段私有内存采样最大13419372544字节（12.498GiB），全流程最大15002734592字节（13.972GiB，供给阶段），峰值工作集14204715008字节。不能把上游峰值认定为政治泄漏，亦不声称所有启动环节都已优化。
- 后续political_pools初始化完成；再后的startup_production在762169指令处报binary expression arithmetic was rejected，commands=0，源入口rulesets/native_world.druleset:269。未定位具体算术操作前不猜除零／溢出，不填默认值。本轮不扩展另一项资源生产业务修订。
- final-tests 21/21、7.13秒；完整world3在586.81秒退出1，八国Query／重试／重载未执行，整体验收不通过。exe SHA256=A7227A39595554183092643B25DD3859FC8934C63C3C221E319C381E55E73572，country.native摘要094683b520a65dae0796522a850e74884342a4a40823802a60fb1e4ab7f35d5e。
- 旧菜单PID30432已正常关闭，本批验收PID19152、30140、2504均已结束；辅助代理已关闭，未留下新可玩窗，未提交Git。日志、内存TSV及详细报告见docs/round12-13/POLITICAL_INITIALIZATION_MEMORY.md。

## 4.102 组件载荷复制、事实积压与性能测量波动（2026-11-21）

- 用户要求先修性能、暂停后续工程。本批只改通用存储／Runtime及宿主显式消费配置：ComponentRecord值数组独立COW，目标记录写入才分离；缓存节点只读复用、Object更新复制后写；事务命令数组移动传递。默认Retained契约保留，正式客户端DispatchOnly释放外部事实副本，存在算法Event入口时仍按原序保留待分发事件；原生Event／Decision收件箱不受影响。
- 新回归验证未修改记录共享、旧快照隔离、同值／非法写入不分离、删除／清空、事务回滚、事件次序与排空后交付、无订阅者不积压、共享Object节点不被写坏，以及不同消费策略的存档字节一致。没有修改游戏默认值、公式、执行预算、地图／GUI／原文编码或逆向目录。
- 初次CTest误选包含窗口测试；event_interactive_check通过，随后的event_historical_world_check及CTest父进程经身份核验后停止，不计作通过。全体94个probe随后完成91/94（368.53秒）：地图生成物不同、DDS实际4139而旧断言3006、map_mode碰到同一startup_production算术拒绝。未删除失败测试／生成物或修改无关断言来伪造绿色。
- 第一版performance-20261121-world在136.69秒到同一故障点，峰值10640977920字节。随后额外尝试无人留存／无订阅时省略事件载荷构造，回归91/91通过但真实运行明显更慢；performance-20261121-world-final在215.05秒、供给阶段主动停止PID12308。该候选已撤回，world_event.hpp/.cpp无本批保留变更。不能拿未完成运行的低峰值冒充优化结论。
- 最终restored-build通过；restored-regressions为91/91、193.18秒，明确排除上述3项已知失败。最终exe SHA256=E76716AFCD721E4790473E756E5F95C766B021D6C409FC58D4E7635643AD7D8F。
- 最终performance-20261121-world-restored（PID34580）563.7439833秒退出1：峰值私有10658861056字节（9.927GiB），政治阶段7473856512字节（6.961GiB）；对照world3为13.972／12.498GiB。146国政治耗时101233ms；17个完成阶段的主体数、最大指令和最大命令数全部与旧基线相同，未减工作或关条件。
- 耗时不能报稳定改善：旧基线586.81秒，第一版136.69秒，最终563.74秒；最终资源47383ms、供给129100ms、IC32394ms均慢于旧基线。未改source_layouts的采样跨度也逐次增加。撤回额外分支后波动仍在，尚不能归因于该分支、硬件或负载；复制／事实积压修复与内存收益成立，耗时可重复性及剩余热点仍待定位。
- 失败仍为rulesets/native_world.druleset:269的Entity5530043004629424094、country.startup_production::initialize、binary expression arithmetic was rejected、762169指令／0命令。八国Query／政治重试／真实保存重载未执行，不报通过；未补零或删条件。本批无新可玩窗口，测试会话与进程已退出，未提交Git、未批量删历史或旧构建。
- 详细报告：Project-Dillen/docs/round12-13/PERFORMANCE_INITIALIZATION_20261121.md。下一步仍限性能归因；组件表元数据复制、数值键Scope全类型扫描、供给重复刷新和预初始化占用未声称解决，不自动推进后续业务。

## 4.103 共享模板、编译复用与表级写时复制（2026-11-21）

- 用户指出六条复制／编译／留存路径并批准并行集成。本批将公共operators冻结共享，按会话验证与解析；Semantic Effect调用改为模板引用、实参和隔离局部帧，保留调用前参数单次求值、读己之写、父事务预算、RNG与回滚。ReadPath／legacy指令冷字段共享；编译按算法ID／版本／机制类型／Schema缓存；四类主存储和索引改有序持久树，避免首次写入整表深复制。没有加入游戏业务分支。
- 集成首次发现空模板stub在附加调用引用前被原解析器拒绝；改为内部解析参数在空块校验前附加已登记调用，不添加假Effect或放宽作者空块语义。另发现旧测试依赖展开结构、以及country_event模板身份参数被当动态值；只对必须静态解析的String参数（含嵌套转发）特化并入缓存键，未知目标仍编译期拒绝，普通数值参数仍共享。静态已知类型错误前移至解析期，缺失运行值仍验证事务回滚。
- 依赖闭包补遍历模板体、实参、invocationRoles及嵌套Object/List中的Definition引用。解析缓存区分Catalog、布局、角色、类型、读取模式及调用上下文；所有权由强引用维持，不保留悬空AST／library指针。四种后端27个Definition回归均Build=3／Resolve=9／复用18；存储回归检查共享节点、未修改记录、旧快照与失败回滚，不仅比较最终值。
- 最终shared-template-20261121-build6构建通过，无编译警告；focused3为12/12、1.55秒；regressions-final为88/94、64.59秒。本批最初86/94中的两个模板相关失败已修正。剩余6项：demo_0_5_vertical_slice、authoring_frontend_golden、presentation_boundary仍引用用户删除demo；map_mode仍引用已删除presentation/hoi3_1936；world_map_content生成物不一致；dds_image旧断言3006而实际4139。未恢复用户删除目录、删测试或放宽断言。
- 正式窗口入口缺上述Presentation目录，故在现有native_world CLI增加--profile-startup，不装Presentation层，用真实1936.1.1配置并显式DispatchOnly。world1（PID38736）269.9565秒，私有峰值9470226432字节；world2（PID40736）201.3708秒，9468854272字节。政治阶段分别39.533／38.869秒、6322450432／6313762816字节。不是与旧GUI入口严格同条件A/B；source_layouts约89／6秒、补给40.005／65.085秒仍有波动，不选最快值承诺稳定倍率。
- 两次17个阶段主体／指令／命令计数一致；与前批17项主体及命令数一致。模板帧改变内部指令数，未改预算。真实编译统计Build=8／Resolve=8／lower=1／Definition复用=0，不虚称该入口靠多Definition缓存节省编译。完成阶段留存事实与待分发事件均0，默认Retained消费契约不变。
- 两次都退出1，仍是rulesets/native_world.druleset:269:19、Entity5530043004629424094的startup_production算术拒绝，704181指令／0命令；诊断给出initialize_startup_production→initialize_supplies→calculate_supplies调用链。未改业务公式补救，未进行八国Query／真实保存重载，也没有新可玩窗。二进制SHA256=EBEB8FDF219B4DBF9A680B80EDBEE7C3951167519B676AAA5FFA1C38A38E460A。进程／代理均结束，无Git提交。详细边界及原始日志见docs/round12-13/SHARED_TEMPLATE_PERFORMANCE_20261121.md。

## 4.104 生产假溢出、Scope路径膨胀与几何暂存（2026-11-21）

- 用户新增四条性能证据并要求生产先行。增加算术操作数及源位置诊断后，定位startup_supplies.dsource:135:301：5255280000×2293760000的中间乘积12054351052800000000超int64，但除内部尺度10000后的1205435105280000可表示。用通用双字整数乘除修复中间假溢出，保留精度／舍入／真实溢出／除零规则；不修改生产公式、数值上限或缺失初值。先行fixed_point回归及真实启动通过后才集成四路径改动。
- 本批继续共享Event公共效果与入口前置条件；10宏／16选项保持11个共享体、19条调用边，运行时仍执行全部调用并共用原子事务。内部组合模板不占作者32层调用深度，仍检查环及预算。Scope改每跳去重、边访问前收费，32实体全连图四跳在5000预算内得32实体；保留稳定顺序、过滤、Collection重复项及预算失败无部分结果。
- 无订阅者的DispatchOnly只推进原事实序号，不复制外部无人使用的载荷；Retained与算法订阅保持完整事实。补序号边界、失败事务、重载续跑回归。原生初始化仅合并互不依赖的同对象写入，保留逐定义顺序和逐项Decimal舍入；未更改存档／事实协议为差量，也不假称永久保留全量历史不再增长。
- 优化首次真实启动world1在来源校验失败，原因是country.native声明改变后包摘要未同步。依据引擎计算值更新为16d121f580a9b3091dfda7e34524d34a7b91b60474bb003bb17086457e17de9b，未跳过SourceLock；11.76秒失败不计作加载改善。
- 完整成功基线perf-paths-arithmetic-fixed：118.9568秒、9466093568字节私有峰值。最终perf-paths-final-world2（PID34820）：90.8835秒、9272782848字节；约下降2.04%，峰值仍在补给来源大事务。资源命令4375→3792，补给命令368487→363231；政治146国及生产13850命令保持，指令数因通用预算收费有所变化。没有提高预算，不能把合成图优化外推为整世界数量级降幅。
- perf-paths-world-reload（PID40280）102.0717秒退出0，含八国查询／保存重载，92.42秒采样进入命令阶段，峰值9266728960字节。CHI／GER／USA／SOV／ENG／FRA／JAP／ITA完整查询输出重载前后逐项一致；两份119520849字节存档SHA256均17B770E6AED75B801C2F8AA3A8E7C37258605C54AC26C23A769BB79FCD6548EC。原生缺口照常报告，不称全部业务来源完整。CLI程序SHA256为3E92482E2A2BC53B9FD5814B1437E37A6B935636AD0B82859206845376BBE158。
- 几何进一步移除全量通用ribbon→coverage同活、CPU覆盖长期留存及上传重打包；边线／海岸／省份覆盖各以4096段分批，转换临时ribbon为6顶点。归属分组不再重建静态拓扑／覆盖。保留独立legacy对照、退化／回绕及像素检查，没有改变平滑、宽度、拾取或相机规则。
- 最终Release全量增量构建通过；核心12/12、地图5/5；全94项为88/94、120.37秒，仍是上一批6个既有缺夹具／生成物／旧断言失败。显式GL boundary-check退出0，3栅格×2缩放的共享填充／拾取／高光及静态重建次数通过，不是77跳过。
- 1024²四省交错纯陆地CPU压力测试：2095104线段、每类12570624顶点、512批；单批最多24576顶点，覆盖容量1081344字节，边线884736字节。1.6472秒退出0，私有采样峰值287494144字节，峰值工作集311361536字节；没有建立全量参考数组。该样本不含GPU显存或大规模海岸，不能与用户1.75GiB异夹具直接计算降幅；拓扑本体／GPU缓冲仍全量。
- 详细报告docs/round12-13/PERFORMANCE_SCOPES_EVENTS_GEOMETRY_20261121.md；全部本批日志以perf-paths-开头。最终diff检查通过，测试进程／子代理结束，无新可玩GUI窗口、无Git提交；后续界面业务仍暂停。大型单事务历史、主动Retained、其他中间值字节预算仍列性能边界，不把本批写成全部性能问题清零。

## 4.105 初始化留存、求值载荷与暂存记录（2026-11-21）

- 用户最后明确Compiler依赖扫描放第二轮，本轮仅补给执行热点和启动内存生命周期。新增通用ExecutionProfileSession／Span，CLI以`--profile-startup`加`DILLEN_PROFILE_EXECUTION=1`开启Lower／Flush／正式Commit的父子阶段、耗时、私有字节、命令及逻辑载荷计数；Kernel不含平台采样或补给专用分支。
- 只带定位点的本轮基线PID10400：224.6505秒、9273151488字节采样私有峰值。补给起点5489106944字节，Flush前7430062080、后9242210304；暂存制造275662条完整变更后全丢弃。Lower 46.434537秒，包含Flush 6.479271秒；正式提交7.351849秒。不是用旧90.8835秒替代当前对照。
- Host将Catalog、静态定义和表现数据交给独立所有者，保持地址稳定；Workspace在建世界前释放，原始Authoring注册表／缓存在历史装配后、初始化前释放。Source Map、NativeSources、交互绑定仍保留。解析／绑定按需化尚未启动，不声称清除全部运行源数据。
- ExecuteBlock及嵌套Invoke／模板／RNG共用一份有序命令序列；影子字段只指向序列下标，Flush按区间验证，不复制命令。ApplyStaged关闭完整记录及字段旧值捕获，保留验证／存储／回滚；正式Apply／Batch仍生成完整有序事实。子代理与主线程分别实现，集中验收。
- 表达式独占临时值移动，Object更新不再额外复制，真正复用的DAG节点才缓存；首次实现错误地向下传播共享标记，复核发现会让共享最终List保留整条append历史，收尾已改为直接fanout判定并统一早返回节点缓存。结构计划仅在执行器内复用；根预算先检查，首次仍扫描节点表，尚无独立中间值字节预算。
- 最终细粒度profile PID44528：141.4596秒、6665039872字节（6.207GiB），比本轮基线低28.13%；首个初始化前5413629952→3540410368字节。补给Lower 22.837590秒、Flush 1.366576秒，暂存记录0；正式提交5.943644秒、275662记录，峰值转至正式完整历史载荷。命令363231、指令38164245及逻辑载荷327073411字节不变，不能据此声称已达500MB。
- 八国PID42236：151.4692秒退出0（包含查询／重载，138.95秒采样进入命令阶段），峰值6671867904字节。CHI／GER／USA／SOV／ENG／FRA／JAP／ITA完整查询重载前后一致，两个119520849字节存档与上一批成功存档同SHA256=17B770E6AED75B801C2F8AA3A8E7C37258605C54AC26C23A769BB79FCD6548EC。原生来源缺口继续报告。
- 完整项目107项首跑91/107、589.92秒，不能与旧94个`*_probe`过滤集合混用。16个失败中，本批新增生命周期诊断遗漏冻结登记已修复并补误用行为测试；其余为原有6个夹具／生成物问题与本次额外覆盖的9个窗口配置／包摘要／旧启动断言。native_world_startup原来仍断言2机制和14程序，真实世界已为7／230；没有改旧断言制造通过。
- 测量二进制SHA256=4C5EA610C966B473DBA77406A08BE14001C36B80D475273EF9EE5EC3B0D19B3A；随后仅清理两个局部名遮蔽及补测试契约，清理后SHA256=29A0EEFB4EACFDB4AB9820E40926AE7AAD02C188C34BA520D3611B76807EF0DB。构建总耗时分别159.5997／18.0188／20.7452秒，诊断测试补建6.5237秒；时间日志均为execution-memory-*-build-time.log。
- 一次误将复验指向tests子目录，发现它包含80项及重复native_world_startup后，核对父子链只停止本次重复进程；该中止不计验收，并已改用明确94项过滤集合。该重复运行截断了native_world_startup临时输出，不把该文件冒充首跑完整证据；首次完整项目判定保留在execution-memory-all-tests.log。
- 原始日志均在Project-Dillen/build-render/execution-memory-*；详细报告docs/round12-13/EXECUTION_MEMORY_PHASE1_20261121.md。没有改GUI／地图／游戏机制、恢复旧demo或提交Git；后续界面工程仍暂停。正式事务完整历史与未消费Retained仍是边界，Compiler／按需绑定进入下一轮。
- 最终收尾：清警告构建无新增编译警告，核心10/10；补诊断契约后的94个probe复验88/94、132.58秒，新增诊断与释放后误用检查均通过。仍失败的6个probe与上一批一致，额外13项中的9个入口／旧断言失败未在复验中重跑，不宣称完整项目全绿。局部diff检查通过；测试进程和代理均结束，无Git提交。

## 4.106 Catalog、世界与历史留存分项定位（2026-11-21）

- 用户提出剩余约3.3GiB，指定Compiler／InitialWorldBuilder／StandaloneSession。本轮先增加默认关闭的只读`STARTUP_OWNER`对象图报告和`STARTUP_MEMORY`精确阶段点。Catalog／world分别按共享指针去重，world不调用All制造缓存；capacity是下界，MSVC map开销另估，不能与进程Private Bytes混用或跨报告直接相加。
- 只带计量的新基线PID38948，138.5474秒退出0，采样峰值6652325888字节；首初始化前3544031232字节。Catalog已覆盖698218024字节、历史世界392129240字节、原生源码825359358字节；历史布局重复287514952字节，共享算子布局仍留101535912字节平铺token。源码核对仅一次InitialWorldBuilder，不在此重建架构。
- 布局按Binding冻结共享，布局成功解析后释放冗余token并保留AST／原字节／位置；Authoring数据提前到建世界前销毁，Catalog地址稳定；历史使用既有ApplyStaged原子路径，105628写入不变，不再生成原来调用方立即丢弃的128436完整变化。正式运行期记录和订阅不变。
- Compiler依赖工作队列只处理新加入项，Context只读扫描；旧算法转换最多一次，仍保留公开源IR。进一步计量发现大量未实例化编制的相同默认数组；按组件类型／Schema共享精确默认值（Decimal正负零不混同），World Attach共享拥有所有权的载荷、写时分离。没有借用Catalog裸指针或删除未实例化模板。
- 中间构建的新Spawn测试少传参数失败，已修；中间13/14因Host旧断言仍要求建世界后释放Authoring失败，已改成释放在前。共享阶段完整依赖重编304.7337秒；修本次unique弃用警告后最终增量12.9403秒，无新增警告。最终核心14/14；全94个probe为88/94、365.02秒，仍是原有六项旧demo／生成物／DDS数量失败，未改无关测试冒充全绿。
- 最终纯启动PID47464：162.6711秒、峰值5398462464字节；首初始化前2041286656字节。对应内存下降42.40%／18.85%。Catalog capacity414720040、历史世界310982480、原生源码437905014字节。世界仍27052实体／213997组件／118436关系／7机制；初始化前世界来源记录234547248字节capacity，另有141564536字节map结构估算，是后续留存热点。
- 精确释放：编译2410450944；Workspace释放2387935232；Authoring释放1216577536（减少1171357696）；建世界1264013312；历史绑定2040897536；提交2261225472；历史局部释放2041270272。不是只在Start结束采样，亦不调用清工作集掩盖内存。
- 正式补给仍363231命令／5968332载荷值／327073411逻辑字节／275662完整变化，Lower24.069557秒（含Flush1.137150秒）、正式Commit6.277751秒；结束时5375184896私有字节。峰值尚未解决，不能宣称500MB达标。
- 耗时不宣称改善：纯启动本次比基线慢，生产阶段12.768→34.577秒；八国重载运行又回到12.612秒。中间retained-memory-final曾在解析前耗117.429秒，总239.9586秒；该文件名早于最后共享数组改动，不是最终结果。墙钟波动原因未闭合，不推断为杀软／磁盘，也不择优覆盖日志。
- 最终八国PID36648：146.9215秒含查询／重载，134.80秒采样进入命令，峰值5451931648；CHI／GER／USA／SOV／ENG／FRA／JAP／ITA完整投影前后一致，两份119520849字节存档与上一批相同，SHA256=17B770E6AED75B801C2F8AA3A8E7C37258605C54AC26C23A769BB79FCD6548EC。既有原生来源缺口仍保留。
- 最终二进制SHA256=97ED01AE642AF3629669150BE46A89B57D15EBF26CB029A04D078872D62038FC；日志在Project-Dillen/build-render/retained-memory-*，最终纯启动用shared前缀、八国用reload前缀。完整报告docs/round12-13/RETAINED_STARTUP_MEMORY_20261121.md。未改原生内容、地图／GUI或逆向目录，未提交Git；本次是性能CLI验收，没有启动后续功能工程。

## 4.107 事务结构值共享、生产耗时与真实加载完成内存（2026-11-21）

- 用户纠正上批1.901GiB只是初始化前，要求优先处理补给Lower／Commit和startup_production；仅验证内存／加载时间，不跑全局验证、不开窗口。本轮使用相同1936.1.1真实内容、DispatchOnly、隐藏CLI及DILLEN_PROFILE_EXECUTION打点；没有删命令、提高预算或修改游戏公式。
- 修改前新基线PID34524、237.7720秒退出0、私有峰值5441695744字节。到parse_content即111.9198秒，故全程墙钟必须与执行阶段分开；生产本次12.746秒，并未稳定复现用户日志的34.577秒尖峰，不能断言这是COW新回归。
- 源码确认复制路径：字段vector虽共享，分离时仍深复制每个Object/List；表达式字段读取和ObjectGet复制父树；正式提交把命令值、世界值及previous/current各持一份。新增SharedMechanismValue，数组分离只复制句柄，表达式／暂存／正式世界／完整changes复用只读拥有型载荷；修改或导出可变值时Take独占移动、否则复制。子对象Alias保活父载荷，没有借用已释放树。
- 保存写出直接迭代句柄，不触发旧vector只读接口的物化缓存；兼容缓存用call_once／atomic同步，写入遇到缓存先分离。保存wire tag与值序列不变，内存统计按载荷根去重。本轮未运行保存／重载，不能把静态核对写成存档哈希已验收。
- 来源构建移走旧assignments再追加，以emplace避免initializer_list复制。溯源字段被补给、资源、政治及装配内容实际读取，不删除历史或私自改紧凑协议。当前单份来源capacity235895816字节、map估算141564536字节、495747个Object；世界已覆盖capacity318515640字节，句柄本身比旧表示略大，不掩盖这项成本。
- 主目标Release构建213.6216574秒退出0；新头文件登记后的增量21.3685637秒退出0、exe未变。SHA256=94459899728D2FCE2F1BEF07C193D6AB74D6C90BB37B03FCC18ABA534B734C4D。静态发现native_state_binding_probe两处直接.value.data访问，改只读.Read().data，断言原样保留；未运行探针。
- 复测1 PID40792：103.8106秒，峰值3005390848字节；复测2 PID40988：69.4249秒，峰值3001540608字节。均WORLD_STARTUP_PROFILE passed／exit0／stderr为空。新session_ready在Start返回后采样：2367934464／2487422976字节（2.2053／2.3166GiB）。旧版无此采样点，只能比较双方都存在的最后initializer端点，不捏造旧完成值。
- 补给起点1961361408／1958014976→Lower结束2953117696／2949283840→Commit结束3005390848／3001540608。正式提交净增仅52273152／52256768字节，相比基线1796894720显著下降；Lower仍增加约991MB（0.923GiB），不声称全部放大已消除。
- 补给Lower24.373305→17.539759／17.461426秒；Flush1.136413→0.345826／0.330522秒（含于Lower，不重复求和）；Commit6.523467→0.422803／0.411779秒。生产Lower6.424396→1.912874／1.459806秒，Commit4.524743→0.080267／0.049090秒；生产总12.746→2.328／1.697秒，18个initializer累计90.683→34.377／33.214秒。
- 比较三份日志，18个initializer主体／最大指令／最大命令等计数逐项一致；598个正式Commit命令／载荷值／逻辑字节／changes等计数逐项一致，历史105628写入不变。这是同工作量性能对照，不等同于所有值的正确性验证。扫描／编译墙钟波动保留全部记录，没有只选69秒作为稳定承诺。
- 全部本轮证据在Project-Dillen/build-render/transaction-value-*；独立源码diff为transaction-value-changes.patch，改前源码在transaction-value-before/，不混入旧工作树增量。报告docs/round12-13/TRANSACTION_PAYLOAD_MEMORY_20261121.md。没有全局测试／新窗口／Git提交；采样进程和代理退出。后续性能重点仍为Lower结构值构造、单份provenance紧凑化及Retained真实历史增长，其他工程不启动。

## 4.108 补给源码热点、SourceMap注册与有界加载快照（2026-11-21）

- 仅按用户要求复测加载时间和内存；无全局回归、保存／重载或窗口。本轮新基线PID12296为36.019945秒／3003981824字节峰值，补给Lower9.169936秒；不能沿用上批17.46秒Lower推算本轮收益。
- 先增加默认关闭的Expression／Scope／Block源码计时。第一份eval-load-hotspots因65536条容量在补给前用尽而漏记，修为每次Lower结束且无活跃span时输出并清空，另报告truncated_calls；完整诊断eval-load-hotspots-complete无截断。第504行146次全省筛选、2071302次字段读取、2.4635331秒Scope inclusive，证明存在循环内相同查询，不凭印象加全局缓存。
- 实现有限纯String字段筛选缓存（128项／65536成员），按组件字段写入和拓扑代次失效；缓存命中保留预算及最后候选绑定，低预算退回原路径。Collection Count无过滤时直接读取当前容器大小，保留Fault／Missing／Empty及基数。未改业务dsource或放宽预算。
- 优化后热点日志eval-load-optimized-hotspots显示第469行先计算相同筛选，第504行146次全部命中，位置inclusive117800ns；原2071302次读取不再发生。详细诊断39.258362／40.212503秒只用于热点，不用于全程加速比较。
- SourceMap路径／revision索引加ID二分，递增追加替代每次全表sort；Merge复用空闲ID游标。FileCatalog可选单Start快照共用目录和已读字节，32MiB／4096文件、8MiB目录载荷上限，Parse后释放。实测files_reused4185／19732302bytes、directories_reused25、缓存峰值20052031bytes；加载期间改文件需重启快照，未命中的重读摘要不一致明确拒绝。
- 11283份成功结构解析文档释放121123152字节平铺Token；ASTToken、原文／解码数据、Span及损坏／TokensOnly诊断保留。没有改来源协议、删Catalog或把原生内容当缓存删掉。
- 最终两遍PID43576／48408：31.427908／32.741338秒，采样峰值2890698752／2889752576，session_ready2252632064／2277904384。补给Lower7.152200／7.749077秒，Commit0.250427／0.286016秒，生产1.258／1.438秒；基线生产1.230秒，不声称全部阶段加速。18个initializer及598个Commit非时间计数逐项一致，三次exit0／stderr空。
- 新owner快照：补给前336988536→后420049128→ready446200016字节已覆盖world capacity；补给新增83060592字节可定位为supply.province62048336、map.damage15208184、political_values5135696、country.supply668376。map估算另增15259056字节，不能混加多个owner当Private。
- Lower仍增约946MiB，最终Commit只增约50MiB；补给结束后相对起点仍多229.95／334.89MiB，除已定位世界载荷外，未闭合部分不能直接叫泄漏或全部叫分配器保留。单份source.initialization仍235899368容量、495749个Object；新SourceMap索引节点尚未计入原source_map容量，统计有明确覆盖边界。
- 构建78.162942秒、修诊断10.952180秒、最终10.957272秒，全部exit0；最终SHA256=DE18AC79ED7E2B8EAD9AF18ED1EEF79BE863684C5CD59D3E2A0CABBE0672ED3B。独立9文件差异eval-load-changes.patch已做反向--check，未实际回退；生成diff时换行配置不一致曾导致check失败，统一LF及core.autocrlf=false后通过，源码未为此改写。
- 完整报告Project-Dillen/docs/round12-13/EVALUATION_LOADING_MEMORY_20261121.md；日志均在build-render/eval-load-*，最新正式结果after-2。无Git提交、无新窗口，后续玩法工程继续暂停；性能尚未收尾到500MB，未冒用旧回归结果。

### 2026-12-12 合并轮：五面板与 Godot 球面诊断

**可复现的界面故障**

- 决议、法律的首行不是缺少原文坐标。列表的外框、内容起点、带负偏移的子控件共用错误的裁剪边界。原生列表按声明选用整行排布，原框负责裁剪，行原点保留内距和模板坐标。绘制与命中使用同一布局；内阁行允许横向越出列表放置更换按钮。
- 正式启动日志的空军设计器失败点为 `production.refresh` 中的 `production.prices`，当时已消耗 4,999,993 / 5,000,000 条指令，之前的全军种属性和分支查询占 3,263,482 和 1,074,179。按 OpenHOI3 的 `CTypeBuilderView`、`CBuildQueue` 与 `CUnitAvailability`，只取本军种的已解锁候选，复用部件等级和部长来源。无分组不查空键，未研究等级依参考按 0 读取；没有扩大查询预算。师设计器单独按当前来源选模板。
- 科研卡和知识项的末级 Scope 反复指向同一国家，按实体去重时丢行。先完成国家筛选，再按条目输出；不关闭通用去重。政治和情报的饼图、组织度柱、图例和部长色标取按主体发布的数据。情报优先级、筛选、排序和派驻人数取分开的字段，不能用优先级冒充派驻人数。

**地图、性能及文字：只诊断，不改渲染**

- 同一正式构建，Godot 4.7.2 .NET、Vulkan Forward+、RTX 4070 Laptop、1280×800，1936.1.1 CHI，游戏暂停。开启 `DILLEN_PANEL_SMOKE=1` 走 `Project-Dillen/debug/map_host_smoke.gd`，每段等待 5 帧后取至少 1.5 秒的帧末间隔。读数见 `Project-Dillen/build/frontend-test/p36gpu.log`；计时包含整帧，非单个函数或纯 GPU 时间。

| 画面 | 样本帧 | FPS | 中位帧 / P95 / 最大帧（ms） | 每帧绘制调用均值 |
|---|---:|---:|---:|---:|
| 选国 | 11 | 7.3 | 16.1 / 1313.8 / 1313.8 | 16816 |
| 初入世界 | 6 | 3.9 | 18.2 / 1459.6 / 1459.6 | 16886 |
| 外交 | 49 | 32.0 | 30.8 / 33.8 / 42.0 | 17333 |
| 科研 | 26 | 17.1 | 57.0 / 61.5 / 85.2 | 17542 |
| 政治 | 63 | 42.0 | 23.7 / 26.1 / 26.5 | 17242 |
| 情报 | 59 | 39.0 | 25.1 / 28.5 / 44.6 | 17263 |
| 生产 | 67 | 44.2 | 22.3 / 25.6 / 27.9 | 17236 |
| 关闭面板回地图 | 85 | 55.4 | 17.4 / 20.6 / 43.4 | 17116 |

- 选国和入局窗口都被一个极长帧主导，不能把 3.9 当作地图的稳定 FPS。科研的中位帧为回地图的 3.3 倍，绘制调用只多约 2.5%，不支持仅用调用数解释差异。原生桌面日志 `panels36.log` 在打开面板前已有查询预热，不能把卡顿归为每次重新解析全部内容。
- 地图成本：上游默认启用平面视锥裁剪；球面 `OpenHOI3/Map/CMapSurface.cs:65` 禁用了不适用的平面裁剪，东西回绕仍提交三份几何，`Dillen/Rendering/DillenMapShaderAdapter.cs:77` 在片元阶段才丢弃。鼠标或相机变化还可能触发 `Dillen/Rendering/DillenMapPicking.cs:157` 全视口回读，不是每帧必有。面板成本：`Dillen/Host/MapHost.cs:348` 每帧更新及绘制，原生布局与绘制结果经 `Dillen/Interop/NativeGui.cs:69` 拷贝，再由 `Dillen/Host/GuiCanvas.cs:165` 逐批拆分和重绘。下一步先分别量这些区段及渲染线程的耗时、分配与等待，不直接打开平面裁剪。
- 远景异常在选国时已出现。普通政治地图用 `TerrainShader_General_Low`，不是天气云层通道；`MapResources.cs:282` 有叠层和政治底色映射，`MapHost.cs:318` 当前传入全可见。陆地 `Dillen-Game/map/source/fx/hoi3/terrain_2_0.fx:631` 给省色减 0.7，随后分段混色，绿通道也用红通道判断分支，最终乘 1.5；负值会在 `CGodotShaderWriter.cs:468` 被截黑。叠层红通道达到 128 的像素占比很低，不能只靠阈值解释大块暗区。远海另走 `water_include.h:235` 的叠层混合。尚未对同一像素逐通道隔离取证，不能断言是云纹理缺失或同一原因。
- 字体：原生 `core.gfx:828` 的 Arial12 实际是 Arial14chi 位图；0.8 倍界面下 16 像素行高对应 12.8 像素。当前 GUI 纹理不生成 mip，采样器在 nearest / linear 间切换，不等于 OpenHOI3 的字体专用路径。建议在相同字号下先比较 1:1、0.8 倍及像素对齐，再评估字形专用采样；没有调整字体、镜头、地图材质或着色器。

### 2026-12-13 合并轮：参数对话框、数据生产和渲染状态交接

- 决议列表把可提交当成可点击，查看与执行没有分离。现在按声明允许查看被条件锁定的可见决议，隐藏项不可查看；通知、确认、提交仍认真实资格。普通外交与参数型行以列表来源、动作种类、稳定行键分派。拒绝过期行和重验失败。发单后有在途凭据不表示已有双边关系数值，读取前检查 value 是否存在，显式零不丢。
- 实测发现两个初始化与界面不一致点：原生兵种未声明 active 时按 OpenHOI3 的 CUnitAvailability 视为已启用，只有显式 no 需要检查解锁；购买许可没有候选时不能向要求首项种子的 preview_licence_catalogue 发送空列表。保留真实报价程序的前置条件，空目录清除旧报价且不允许购买。原生 checkbox 的帧源校验与实际布局器支持范围对齐。
- 既有本地化及组合文本在显示前展开换行。科研详文和 tooltip 用相同的效果来源；法律每行用模板自带图框，按内容声明收紧行距，保留完整悬停说明。旧问题截图中只出现一个框的是选中项背景，不应替代普通行背景。
- 情报观测使用内容声明提供的种子、序号、幅度、取整方式。通用 seeded_step 不消耗模拟随机流，取样受预算限制；与 OpenHOI3 CRandom 的有符号位移口径一致，不等价于标准库默认 MT。语义探针覆盖首个值、越过 624 项、截断、负序号和低预算。战略战以权威事件流为源，空账本 0.00 与缺少发动该类事件的战斗机制是两件事。
- **地图**：DillenVisibility 在平面投影视口范围内筛选；球面及过渡态按同一形变中心、弧长半径和法线变化上界保守判断地平线和视锥。回绕副本按需创建和显示。拾取复用可见清单，匹配原视口鼠标像素中心后裁为 9×9，使用 RenderingDevice 异步回读 324 字节，检查通道、校验值与视角版本。1280×800 全屏 RGBA8 原始数据量为 4,096,000 字节，此为传输大小对比，不是整帧提速倍数。GPU 验证 13029 被拒、4542 被接受，入局后 4704 被接受，含鼠标按键、旋转、缩放、提示和地图输入。未改变原地图美术、昼夜或天气规则。
- **线程和缓存**：预加载和 GPU 设置后移交原生会话，MapSessionWorker 串行处理命令、推进、投影、GUI 和借用数据的托管复制。主线程仅接收最新完成的快照，纹理更新在主线程确认前保留；退出先请求停止再等待工作线程。地图颜色、分组、模式、选区分开失效，选择省份只更新小型查色表。GUI 按窗口复用布局和绘制层，悬停、浮层、动画独立失效，未变化的批次复用顶点与绘制命令。全局数据版本或尺寸变化仍可能触发整层重排；非零成本。
- **测量**：同一正式桥，参考上一节 1280×800 的稳定视图。回地图 17,116→2,885 次绘制，55.4→240.8 FPS；科研 17,542→3,311 次，17.1→227.4 FPS。新样本中位数／P95 分别 4.1／4.8 ms 和 4.3／5.2 ms。推进采样 238.8 FPS、P95 4.8 ms，恢复暂停。五面板首次开窗的点击至呈现耗时：外交 193.7、科研 118.6、政治 95.0、情报 147.1、生产 35.2 ms。窗口采样与世界初始化耗时分开；这些短样本不覆盖跨日、所有视角、长局内存或所有非零战略战来源。证据见 frontend-test 下 p36gpu.log、gpu-session.log、gpu-check.log。

### 2026-12-13 合并轮：对象覆盖率、选国和省份建造

- **复现入口**：沿用 `Project-Dillen/build/frontend-test`，Release 完整构建。根目录运行 `Project-Dillen/build/frontend-test/tests/Release/native_interaction_panel_probe.exe --assembly`，按 `ASSEMBLY_COUNTRY`、`ASSEMBLY_SOURCE_GAPS`、`ASSEMBLY_MISSING` 区分查询未发布、确实缺输入、非活跃。不要再以 7 国或 10 国命令测试代替全登记主体核查。各国重载前只保留按值复制的身份和读数，不保留跨重载的指针。
- **上游断点**：空任职和缺失法律被当作所有修正均不可信；省份开局风险、占领政策、无编制分支及常备军对消费品的非零贡献没有完整走通。开局按实际来源处理，有军官需求后计算比例，缺失历史／文件不等同于损坏文件。绝对历史值（含零）优先。只收录三项实际缺失的静态单位定义，未覆盖原有兵种、军队或国家文件。
- **默认值作用域回归**：第一次把中立度、凝聚力放在组件缺省值，导致 `native_event_session_probe` 中未初始化主体的 `CHI = { neutrality = 0 }` 意外成立。恢复空组件，把两项缺键初始化移至 `dillen.country.history::publish`，不改断言。重新串行 CTest 94/94（52.53 秒），65 份 CSV 及地图 `world_detail.dtexture` 的 SHA-256 与本批开始一致。
- **显示链**：元首按预览日任职引用取名和图，没有任职清空；旧邻接缓存与省份边集合不完全一致，需在省份查询组显式挂载补表，邻接控件的数据源、贴图和提示同步。邻接缓存重制时须重新核对补表，不能让补表覆盖缓存中的明确类型。
- **建造链**：省份按钮绑定具体位置，生产页报价取消不入队。日更新按项目计投入，成品的唯一 ID 和原生产线的 ID 分开，部署提交必须再次核验位置、权利和容量。地下抵抗使用独立的训练和部署条件；角色传递必须为类型化的 `scope_value`，不能传角色名字符串。验收近完工夹具只存在于测试内，未改游戏工期或资源。

### 2026-12-13 合并轮：鼠标在 Tooltip 内继续移动导致 Godot 闪退

- **证据**：用户的两份 Windows 崩溃转储（进程 40892、2816）和旧版实机复现（14320）均为访问冲突 `0xc0000005`。托管栈为 `MapSessionWorker.Run → Capture → NativeMap.DrawGui → dillen_gui_draw`。原生异常记录指向旧版 `dillen_map_bridge.dll+0x5b56f`，尝试读取 `0x240`；现场为 ToolTip，输入指针为空。不是栈溢出，不能依据进程占用较高就认定为内存耗尽。
- **根因**：旧 `GuiPaint::Window` 将 `frame.input` 的地址写在共享绘制上下文。仅更新提示时静态窗口直接复用缓存，未执行 Window，新建的上下文中无输入，Sprites 却无条件读取。局部重绘临时 WindowFrame 时还可能遗留已失效的地址。旧实机用例只进入、静止、离开，未走同一控件内连续移动。
- **修复**：窗口只在本次绘制的局部上下文传入输入，提示层不继承任何窗口输入。Sprites 允许无输入，正常按钮仍使用各自窗口的按下／悬停态。相同坐标的纯移动不再使已显示提示失效。没有停用缓存、提示或后台线程。
- **对照**：同一 1933 Godot 操作，旧版停在 `DILLEN_TOOLTIP_MOVE_START` 后以 -1073741819 退出；新版完成 48 次移动、离开清除、生产／外交开关和省份点选，以 0 退出。两次进程私有内存采样峰值约 4585 / 4594 MiB，属于采样值，不能据此推断长期内存趋势。见正式构建目录 `gui-hover-before.log`、`gui-hover-after.log`、`map-tooltip-moved.png`。

### 2026-12-13 合并轮：全目录交互装载、决议点击与测试隔离

- 原正式入口只列四份事件和七份决议文本（含探针），部分布局又只选指定身份。现由 `assembly/game.dsession` 对 `events`、`decisions` 分别递归匹配 `**/*.txt`，保留目录前缀；`assembly/interactions` 的两份布局显式声明先严格尝试 UTF-8，失败再按 GBK 解码，保留原始偏移。目录变化仍需刷新包摘要，不关闭内容锁。专用测试事件、三条测试决议及配套声明、包移到 `Project-Dillen/tests/fixtures/native_flag_interactions`。
- `unavailable_interaction = report` 仅用于明确声明的交互布局。结构损坏保留词法来源；同一命名空间的重复身份不取首尾赢家；逐项绑定、冻结，不提交不完整效果。调用目标不可用时连同静态调用方隔离；根规则逐项强制要求的程序仍须成功。普通布局默认严格。测试覆盖必需调用方拒绝、可选调用链隔离与独立程序保留。
- 1933／1936 两次从正式入口逐一比对磁盘与会话，105 份事件、62 份决议各读一次。可结构化文件分别为 100、58；其中 1256 条事件记录、257 条决议记录，冻结可执行程序分别为 85、44。其余 1171 条事件、213 条决议保留来源和不可执行原因。统计仅指当前语料，不是只装载这些程序。按首条诊断，825 条事件缺独立选项身份，319 条事件缺条件操作符；68 条决议缺效果操作符，64 条决议缺可用事件目标。未新增隐式 option_id、无操作效果或本地化文案。
- 事件结构错误首报：`SF_CHI_Anti_Jap_1939#.txt:34`、`SF_CommunistChina_Army.txt:368`、`SF_international_help_antijap#.txt:275`、`SF_japan_southing_strategy.txt:76`、`SF_ManChuIC.txt:304`。决议：`SF_China_liberate_war.txt:350`、`SF_GERSS.txt:116`、`SF_Korea_war.txt:5`、`SF_Poland.txt:5`。行号是解析器定位，不保证就是应当移动括号的位置。已结构化记录的 10 组冲突事件 ID：6501、6502、1000004、1000005、1000006、390030、300111、203121、2020216、190031，涉及 21 条记录。
- 原行选择按钮把可执行条件当作可查看条件，另有旧行绑定。现在标题、问号和选择按钮均只打开同一详情，确认时重验 potential／allow。1933 年 1 月 1 日截图中的 `NanChang_war_JiangXi_Commist` 受 `SF_Anti_koumingtang.txt:20` 的 1933.4.16 限制；未放宽该条件。1936 年实测 `introduction_chi` 确认后人力 1500、同 tick 待选事件 1000002 并完成选择。
- `presentation/player*` 五组包含实际在用的显示／命令绑定，已迁到 `assembly/bindings` 对应的 hud、lobby、flag、diplomacy、province，稳定身份不改。旧独立决议行不再挂载。桌面冒烟存档改在系统临时目录中独占创建，已清理 8 个空测试目录，正式存档位置不变。
- 逐项明细在 `Project-Dillen/build/frontend-test/gui33.log`、`Project-Dillen/build/frontend-test/gui36.log`，检索 `interaction source unavailable:`、`interaction unavailable:`、`desktop session: inspecting decision=`。

### 2026-12-13 合并轮：决议选择直接提交，恢复原生 EventWindow

- 纠正上一条“选择按钮均只打开同一详情”：旧装配层的勾选走 `player.decisions.submit`，上次迁移却把三处点击全部接到 `dip.offer`。绿色的 `DefaultDiplomacyDialog` 只展示 `introduction_chif_desc` 等决议说明，不是事件，也不会在这一步查询背景模板。之前验证了打开确认框以及确认后的待选队列，但没有要求截图中出现事件本身。
- `assembly/interactions/interaction_actions.dasset`：对已满足条件的勾选，传入当前决议行稳定身份，提交时重验，由原文 effect 决定是否有后续事件。没有为任何决议指定必弹事件、没有自动选择选项。外交提议仍用自己的对话框，移除了外交确认路由下的决议分支。
- `presentation/events/assets/event_binding.gui`：真实事件使用 `EventWindow`，补接原有 `Subtitle`。只读 `DecisionPreview` 通过 `windowBinding.layoutFrom` 引用同一批原生布局变体，绑定前从既有窗口定义取布局，不递归构建、不在每帧复制。标题与问号、未满足条件的勾选只显示决议的标题和说明，关闭不提交。此时没有事件原文的配图，不冒充已触发事件。
- 两条路径均使用 `common/event_temp.txt` 的玩家国家分组、`presentation/interface/eventwindow.gui` 的可见条件及默认布局、`eu3dialog.gfx` 指向的 `gfx/interface/event_bg_temp` 资源。原 .gui 几何、DDS、CSV 及规则文件未改。目录及绑定测试检查图案来源、关闭与选项的动作隔离，GPU 测试对窗口区域和实际配图区分别比较，并点选确认返回外交页。
- 装配复测还发现：`country_diplomacy` 直接按 `!event.open` 禁用会误伤事件窗外的外交目录，ENG 打开 1001 时断言失败。已去掉对这项状态的依赖，使用原生窗口命中顺序处理遮挡；保留只读预览关闭及提交前重验。`bg-assembly.log` 记录 146 国装配复测通过。

### 2026-12-13 合并轮：政治远景明暗排查、生产队列、战区与政治情报交互

- **地图仅诊断**。正式 Godot 路径日志为 `BMP orientation: north_up`。以 `Project-Dillen/lib/map/godot/` 为基准，`OpenHOI3/Content/Map/CMap.Dillen.cs:34` 把省份行从北起转为南起；`Dillen/Host/MapResources.cs:283,366` 把 `world_political_relief.dtexture` 映射到 `colormap_political.dds` 并按原顺序创建 RGBA8 图。`OpenHOI3/Map/CMapSurface.cs:425,445,545` 将该地貌与 `map_overlay_tile.dds` 交给 tex4、tex5。`Dillen-Game/map/source/fx/hoi3/terrain_2_0.fx:524,624,651` 按世界 z 正向读取地貌，未反转 V；国家颜色减 0.7 后再混色、乘 1.5，深色区域会被进一步压暗。该分支未采样动态云图。不要翻转省份身份、点击坐标、所有 DDS 或调高环境亮度来掩盖问题。
- **取样依据**：用 `definition.csv`、`sea_starts` 分类 5616×2160 省份 BMP，在 1872×720 政治地貌格上隔行隔列按原图对应中心取点，对照北起行和南北镜像行。112,383 个陆地点中，红通道取常见海面值 35 的占比分别为 0.1% 和 67.9%；子区间 x=[1360,1590)、y=[160,290) 的 7,110 点为 0.1% 和 86.8%。这是 CPU 取样证据，不是 GPU 像素命中率。后续可只在该地貌资源入图时按实际栅格方向转换一次，再同机位对照远近景、海陆与接缝。尚未做改变渲染后的 A/B 验证。
- **原生 GUI**：法律选项原来没有使用 `buttonstate.fx`，禁用按钮也保持绿色。补齐 GFX 声明和禁用态，采用状态与金额从世界复核。战区此前把长串兵种文字放在固定宽度控件里；改为按原栏宽分行的军牌和数量，列表保留原旗帜位置。加载时发现 `chi_star_destroyer.dds` 实际为 PNG；读图按文件头分派并限制尺寸和长度，原文件未转码。生产队列恢复军种底板、军牌、名称和状态读数，日结算重置并回填实际投入，避免无投入时沿用前日速度。
- **政治交互故障**：列表声明的窗口槽名是 `select_list`，行身份从各自的 `gov.release_targets` / `gov.liberate_targets` 读取。候选数从已发布行计算，避免重复执行相同判定。曾把全图威胁传播前置到动员按钮刷新，导致同批省份、顶栏读数超过 500 万指令；已移至实际提交，未放宽预算。若传播资料不足，动员状态本身仍结算，按次记录 `unresolved_mobilization_threat`（时刻、来源、带符号影响量），不伪造双边威胁值；AFG 动员/复员实测两条未结算，后续需补齐投影来源，不能把未结算按当前地图自动补算。
- **验收边界**：`ui16-assembly.log` 的 CJC→CRH 创建傀儡用真实开局候选；解放在同一隔离测试世界中临时设流亡与控制权，归还后验证流亡解除、控制者、候选消失，再恢复原存档。它不是 1936 书签自带的解放对象。未改动书签、地图资源或本地化。

### 2026-12-13 合并轮：政治地貌方向、军牌与部署、战区和外交回执

- **政治地貌**：省份图在读入时已经按地图空间南起行，政治地貌原栅格却是北起行，远景着色直接按世界坐标取样。用 `provinces.bmp` 的定义色与 `default.map` 的海区表筛陆地，在 1872×720 贴图隔像素取对应 3×3 省份区块中心。错误方向下红通道等于海面常见值 35 的占比全球 67.9%（陆地样本 112383），东亚 86.8%（7110），对应方向均为 0.1%。这是诊断指标，不是把所有红通道等于 35 的纹素都判成海。仅给 `world_political_relief.dasset` 声明 `raster_orientation = north_up`，由 `MapResources.cs` 在上传前翻一次，生成端 `province_content_emitter.cpp` 同步输出；不翻拾取、边界、全局 UV 或其他栅格，不补云图。首轮生成一致性回归发现生成端漏发此声明，已修复。
- **可见性与输入**：视野用独立缓冲，缩放只筛军牌。镜头距离与声明中的 `700000/1000000` 严格比较，小于时才投影；外军接触与己方指挥名单分开。高位实体 ID 以十进制无符号串走选择和回查，不能经有符号数或浮点数中转。Godot 实机右键走同一个异步拾取流程；小地图拖动只改镜头，主地图仍中键拖动。复核 `ui17-gpu36.log`：地图拾取 5539、世界修订 1493→1494、可见省份 282、军牌镜头 0.334、小地图中心 (0.834817,0.38929)→(0.158203,0.367647)。
- **交付**：混合队列的 `deployment_queue`、部署地和接收编制须按实际重复控件绑定，不能把数据源名称当作控件名。含大写的兵种如 `For_the_occasion_brigade` 在订货、部署与既有属性计算中使用相同的显式科技键映射，不改兵种实体 ID。隔离测试将真实师订单移至首项并把进度推至最后一日前，随后由正常日结完工，走部署按钮、队列及落点，复核新师实际进入编制且订单消失。
- **战区**：图层级距离是 Decimal；用 Integer 读取会导致需求查询失败。力量字段按 Decimal 显示，换算使用 `1000.0`。实局查询校验要求存在编制、需求和缺额；另用测试会话 `set_plan` 设置 500/501/750/751 对 1000，图标实际为 3/2/2/1，提示非空，随后恢复。不能用“面板可打开”代替数据验收，也不把测试计划注入书签。
- **来信与建国回归**：1936 在隔离世界由 NEP 对玩家发出真实通行申请，核实通知 0→1、点击弹窗、本地化标题和正文、拒绝后 1→0。逐一释放候选并回到原存档时，查询主体集合会重新发布；不要跨发布保留旧迭代器，恢复后重新取得并核对玩家实体。所有测试使用已有 `Project-Dillen/build/frontend-test`，不在内容根目录写临时存档。

### 2026-12-13 合并轮：建国链路查出的三处开局依赖

- 经确认，在 `Dillen-Game/history/units/CDB_1933.txt` 原 161 行新军、234 行新集团军前和原文件尾各补一个闭括号。通过可逆转码副本施加补丁，回写前去掉这三行与原字节逐一核对，GBK、LF 和无文件尾换行均保留，15815→15821 字节。仅更新正式历史包内容摘要，不修改国家标识或单位数值。
- **第一处**：CRH、CTY 共用的编制由 `invalid_source` 变成可读，原先被损坏文件掩盖的 `expeditionary_owner = CHI/CSX` 进入世界。旧逻辑发现任一借调就把整个主体标为 `unresolved_expeditionary_ownership`，CSX 的军官状态已就绪但开局补给会因其他国家引用其标识而被拒绝。依据 OpenHOI3 的 `Units/COfficers.cs` 的 Counted、LandBrigadesInService 和 `docs/mechanics/units.md` §7，保留原始编制计算军官池，现役清单排除接收方借入、同阵营借出计回出借方，跨阵营不由双方重复计入。开局消费品分配按此清单读陆军与动员条件；这不是对战时远征军跨国仓库结算的验收。
- **第二处**：修正现役投影后，CRH 已可进入建军阶段，但 `refresh_unit_organisation_input` 的生产修正门禁因历史中没有海军／空军部长而失败。对照 `Modifiers/CCountryModifiers.cs` 的在任者枚举，开局和运行时共用 `refresh_modifier_inputs`；只有历史明确为 `empty_baseline` 且现在无人任职时，该席位不贡献修正。已写任命却无法解析、在任者缺所任职务类型、法律来源缺失，仍按来源缺口处理。
- **第三处**：测试连续读取 11 个释放候选时，每次恢复后主体重新发布。保留不可变的国家及书签数量，不跨发布持有集合和玩家迭代器；在设计报价校验前重新校验玩家身份。本次未删改军官、补给或建军断言。实测 CJC→CRH 一个工业省建立一个三旅师，元首数 1，军官状态 ready；CSX 补给为计算结果 0，军官需求 3070、池 1842、比率 0.6，不是缺值回填。

### 2026-12-14 合并轮：编制恢复后的日结回滚、生产和走时对照

- **区分现象**：省份按钮原先没传入有效施工目标，以及点击成功后日结事务回滚，是两个问题。前者在 `assembly/province/province_actions.dasset` → `assembly/production/production_site_layout.dsource` 用玩家和工地显式调用，不靠改变省份所有者绕过。连续两次点击后的截图 `panels-site-production.png` 可见同一工地的追加数量。编制清单容器和舰载运输也不能充当可选的军事上级；`units/native/startup_theatre.dsource` 分离了这两件事。走时推进会更换发布版本，地图异步拾取不能仅因版本更新丢弃；选择、镜头和请求仍须匹配，命令提交时重验。
- **故障定位**：在 6 份开局编制补齐后，1936 桌面回归 `ui18-e-36.log` 的 `DESKTOP_ALGORITHM hour=24` 显示 daily_update 用完 144000000，fault=1，停在 `daily.dalgorithm:4542` 的陆路通行图遍历。该行是耗尽位置，不足以证明它耗时最多。开局后第一次日结没有提交，部队未进入完工栏，工业回归亦失败。`kernel_runtime.cpp:811` 按 fail_instance 将出错实例置为失败，日历仍跨日；原 CLI 第二日 tick 48 仅约 0.1 秒且 revision 未再前进，不是加速成功。旧日志 `ui18-clock-*.log` 不可作为正常日结基线。
- **已准许的修改**：日结指令上限 144000000→216000000，保留有限上限、fail_instance 及事务校验。最大桌面样本 174554746，尚余 41445254 条；这不是任意后期世界预算充足的保证。未改并发、调度、内核执行器和 AI。测试现在检查 `LastTickAlgorithms` 和机制 `days`，避免只检查日历。正式 `--assembly` 的 `ui18-verified.log` 日结耗时 24.230 / 21.321 秒，tick 24→48，days 1→2，均 fault=0；完工、部署、拒绝及隔日等级保持都通过。该测试只在验收世界设置临近完工进度。
- **无窗口对照**：同一正式 Release、1936.1.1、新会话，按 8、32、1 串行设置进程级 `DILLEN_WORKER_THREADS`，每次 48 tick，未修改机器或项目默认值。下表是 `ui18-budget-{8,32,1}.log` 的墙钟时间，单位秒；开局单列，日界列只含对应一个 tick。每组一轮，不用于推断最优核心数或宣布确定性完全一致。

| 线程 | 开局 | tick 24 | tick 48 | 两日日界合计 |
| ---: | ---: | ---: | ---: | ---: |
| 8 | 43.031 | 23.978 | 25.642 | 49.620 |
| 32 | 39.842 | 22.933 | 22.728 | 45.661 |
| 1 | 46.938 | 29.011 | 28.816 | 57.827 |

- 三组的 revision 都在 tick 23→24、47→48 分别从 1281→1282、1282→1283。32 线程两次日界比单线程少用约 21% 的墙钟时间，但 CPU 时间合计 61.110 秒，高于单线程的 56.578 秒。
- **实机与并行**：Godot `ui18-h-clock-gpu36.log`：一倍速前 23 次发布累计 23.571 秒，与 `session_playback.dasset` 的 1000 毫秒/速度相符；下次发布间隔 30.413 秒，期间仍绘制 7193 帧。这里量的是可见状态更新，不是精确的算法计时。没有复现三分钟。桌面 `ui18-h-36.log` 仅观察到一次启动初始化，tick 24 全段 24.297 秒，其中日结 23.258 秒。44 个并行批次、290 个分块按序合并，2 次冲突后转串行（含时 7.197 秒），6 次吞吐不足后转串行（含时 2.724 秒）；这些为嵌套区间，不能相加或全部当作浪费。存在回退不等于线程竞争或初始化重跑。
- **其余开销与缺口**：`ui18-h-36.err` 24 次 tick 后首轮查询发布每次 162–163 个未命中，累计 5.478 秒，其中慢查询 `military.contacts` 累计 3.031 秒；这与开局脚本执行是两条路径。可优先追踪日结内各阶段、并行回退涉及的集合和查询依赖失效范围。本轮不修改。1933、1936 的 hour=1 都另有 AI 决议 `context_condition required role is missing: world`（`country/native/initialization/ai.dsource:85`，对照 `decisions/source_layout.dsource:24`、`:46`）；另有未激活外交弹窗与未选取法案等查询的上下文缺失日志。不得将生产专项通过理解为这些路径已修复。
- **集中验收**：现有 Release 完整覆盖构建，`ui18-h-ctest.log` 94/94；`ui18-h-gpu36.log` 核对 9 种图层选择、实体连线、暂停和走时中右键下令、撤令、同一工地连续点击两次、日志过滤/重开和小地图定位。判定日志恢复使用订单文字区域，避免把半透明背景下面的海面动画当作内容变化。未改本地化 CSV 或原始地图栅格。

### 2026-12-14 合并轮：军事面板、选择集合、挂接和地图箭头

- **渲染错位**：`presentation/interface/single_unitpanel.gui` 分窗并不是依次拼满每张底图。对照 OpenHOI3 `docs/mechanics/unitpanel.md`、`CMultiUnitPanel.cs`，主卡下方状态底板向上叠入，父级向上、直属和子编制向下累积。多选改用原生多选模板和行按钮。数值相等比较不能用 `item.ready == item.subunits`（右侧会按字符串常量解释），须对实际数值做范围比较；未任命将领通过有无实际任命行区分，沿用 `NO_LEADER`。
- **关系与操作分离**：此前候选只在打开挂接窗后才查询，不能用于按钮预判；旧改挂命令还允许替换上级。现选中后即核查真实候选；发起挂接须无上级，脱离核实当前唯一父边，不用新建层级的相邻等级规则否定已存在的跨级隶属。成功提交后重发面板查询。地图点击、右侧总览和上下级行同步实体选择；连线遍历每个选中陆军编制的上下级并去重。同省不生成虚线段。
- **框选与命令**：工作线程保留按下、拖动、释放和已选 ID，失焦取消；主线程从发布快照显示选框。组命令通过已有查询逐一解析类型化角色，拒绝无效或重复 ID；`dillen.force.group::move` 校验所有权，对符合条件的编制复用原有命令，不向 Kernel 加军种或国家规则。框选按本引擎现有省份投影锚点判断；驻港、驻场单位不单独显示野外兵牌，没有添加未装载的基地坐标。
- **图层**：按 OpenHOI3 `CUnitCounters.Kind/DrawPointer/DrawPath`、`CCounterLayout`、`CArrowBand` 对照。地图用等效高度和实际投影像素选档；`military.paths` 仅投影己方真实路径。小箭头从 `mapitems.gfx` 取帧，选中路线使用 `arrows.gfx` 和 `arrow.fx`，按途经省份、进度及跨缝短向绘制。没有模拟未产生的路线。
- **验收目录**：`Project-Dillen/build/frontend-test`，原 Release 覆盖构建。Godot Vulkan `ui19-final-gpu36.log`：总览 87 条连线；军牌点选后禁用绿钮不打开选择器，红钮使 1495→1496、连线 1→0，重复脱离不写世界；重新挂接 1496→1497、连线 2，上下级行来回切换仍为 2 且不写世界。框选 158×158 命中 14 支，移除后 13 条路线、13 个方向标；取消选择保留方向标、撤令清空路线。近景重选单支后路线屏幕取样区差异 11.51%，已核 `panels-route-near.png`、`panels-group-order.png`、`panels-superior.png` 和 `panels-subordinate.png`。
- **回归**：`ui19-z-36.log`、`ui19-z-33.log` 均推进至 tick 24 并存档重载通过，军牌查询分别 132、177 条；`ui19-z-ctest.log` 94/94（52.42 秒）。本批未改走时、线程、日结或性能参数；陆军普通行军图像通过不代表已单独实测海空、跨缝、攻击、撤退或战略调动的全部图像。

### 2026-12-14 合并轮：总览边框、部队状态条、将领和兵牌

- **右栏**：原底边按整页定位，短列表下留有大片透明区。现在按筛选、折叠后的可见行序确定页脚，满 30 行不继续向下。实机发现只把标题向上移会让透明部分截获顶栏收起钮：`ui20-d-gpu36.log` 的收起断言失败。改为总览先于顶栏声明，随后收放、展开战区、选择和地图定位均复验。
- **选中面板**：`unitpanel.gui` 和 `single_unitpanel.gui` 是叠合布局。按钮区未声明独立的「移动」按钮；不再放置移动、转场快捷文字按钮。核对父链、头像、兵种与级别图标、直属行人数和状态条。已完成属性优先；历史基础编制仅在两个属性状态均为未初始化、部队已有真实兵力与组织度时才用声明的基础上限。未知补给池不画假满条。
- **裁剪根因**：1933/1936 的查询都有状态值，但 `EmitTexturedProgress` 把本地横向填充段当屏幕裁剪框，经过转角的竖条与其不相交。修成按本地分段裁纹理和目标，保留父级裁剪，普通进度条不变。`gui_draw_list_probe` 加入四分之一填充与旋转后的父裁剪用例。原生将领技能字体 `arial_18` 需要 16px 字体请求，补齐字体包，`font_package_probe` 对三份请求逐一校验。
- **数据边界**：`ui20-scope.log` 的 169 个岗位样本分布于全部 92 个活跃国家。返回候选的标签为 CDB、CGD、CGX、CHC、CHI、CJC、CNM、CQM、CSC、CSD、CSX、CSY、CXK、CXM、CYN、TAN。抽样无候选不等同于此国任何时刻都无人；未导入、未生效、军种不合、已任其他职的记录不会填进空名单。没有为缺表国家制造名字或代填他国人物。
- **验收**：`Project-Dillen/build/frontend-test` 原 Release 目录。全体国家范围 `ui20-scope.log`，书签和存读 `ui20-d-33.log`、`ui20-d-36.log`，CTEST `ui20-f-ctest.log` 94/94；最终 Vulkan `ui20-g-gpu36.log` 由正式会话触发任免并核对近景姓名区域变化，截图 `panels-hq-march.png`、`panels-leaders-rank.png`、`panels-leader-assigned.png`、`panels-leader-dismissed.png`。将领竖排和攻防数值只消费授权投影与原生 `mapitems.gfx`，不改命令结算、走时、线程或性能预算。

### 2026-12-14 合并轮：将领资格黑框、历史外交与运行期外交

- **界面**：将领候选外框与任命热区共用资格条件，独立保留升降职入口。外交选国原来依赖多个中间列表及上一帧视图；现在按显式请求、选中省份所属国、玩家解析目标，`projected_list` 读取本次发布的可见行，列表变空不能复用旧目标。仅用作 reset 的依赖不会在面板关闭后激活该包的主体。外交 `diplostatus_list` 绑定真实关系和原文键。
- **启动**：选定编制内按键收集通行声明。开局为玩家双向联系和历史联系建立有向通道，已存在的关系值优先，明确的 0 不是缺失。参考 OpenHOI3 的 `docs/mechanics/diplomacy.md`、`CTruces`、`CDeclarations`、`CThreat`、`CPactPasses`。贸易从已初始化的真实库存建立别名；首次日结前也可验证陆路。普通和白和提议答复限时与发送在途期限分开，不能用拒绝清空在途限制。
- **宣战**：仅检查发起方在目标控制区内的陆军，不拿对方编制、海空军或全世界无缺口作前置。未写阵营坐标的原点按参考声明。实测宣战命令使用 6,315,463 条指令，桌面命令上限 8,000,000，回归读取同一份声明；未更改日结、走时或全局引擎预算。
- **集中验收**：`Project-Dillen/build/frontend-test` 原目录覆盖构建，`ui21-p-ctest.log` 94/94；`ui21-p-scope.log` 记录 146/92/54（登记／活跃／非活跃）、外交命令隔离分支、恢复开局、两次日界和存读。宣战分支对 GER 使用测试中立度 0，目标 POL；贸易分支 ITA／GER 测陆路现金结算、当日拒绝重复交割和取消，不外推至海运。测试数据不写回历史。
- **实机**：`ui21-p-36.log` 的正式桌面覆盖改量撤稿、通行发单、来信拒绝和 tick 24 存读；补上信息列表后 `ui21-q-gpu36.log` 记录最终 Godot 窗口的 `DILLEN_TREATY_DIALOG`、`DILLEN_LEADER_RANK`、`DILLEN_LEADER`、`DILLEN_PANELS_READY`。未把全部外交组合、战略 AI 或其他面板诊断列作通过。

### 2026-12-14 合并轮：外交状态换行、政治禁用、贸易、投降及真实行军接战

- 外交列表的原生文本框偏移 -20、最大宽度 180、高度 16。只开文本换行不足以解决裁切；为声明了 wrap 的单列列表测量每个实际标题，统一增高、滚动与命中测试，固定行高及全行列表保留原策略。政治按钮曾有资格判断但普通 GFX 未选择着色器，现由内容选择 disabledGrayscale 与亮度，不按名称分支。
- 真实敌对相邻省命令首次复验见 ui22-v-scope.err：单位预检可行，路径构造却把交战控制国当作和平通行目标。发令和逐段到达两个位置都须允许合法的敌对终点，同时保留海峡、特殊连接、禁止战略转移进攻和禁止借道等限制。ui22-aa-scope.log 验证抵达之前无交战、抵达后仅一场战斗。
- 自动战术先读取双方既有正面占用，再抽取战术、计算宽度并选前排，不能在 attacker_used 和 defender_used 产生前读取。第二小时如果已没有两方有效参战者，校验战术及修正清空；双方仍有效才检查周期内保留。首回合技能影响、伤亡账本、回滚、到达战斗见 assembly_combat_acceptance.hpp。
- 事件测试夹具原来各维护一份被调用模板清单，生产与外交扩展后一份漏项，现共用 native_event_dependencies.hpp。按 CEffectSets.Owned 把 any_owned 仅作用于持有省，另保留 Dillen 的 any_owned_province 并集语义，分别校验控制但不拥有的省、重复路径、集合快照和批量失败回滚。没有放宽模板实参类型检查。
- 贸易相关内部 post_land_cash_day / settle_land_cash_day 是兼容名，不再指只有陆路；与确认应答、航线、运输船、实付、账本及撤约相连。战时授权提示按 CTradeRequestDialog.cs:93 从玩家指向对方判断，不从贸易路线反推。正式贸易框的草稿、交易量及撤销和世界级海运测试分别验收；未在窗口中逐一成交所有贸易类型。
- 复验目录 Project-Dillen/build/frontend-test：ui22-aa-scope.log 两日通过；ui22-ae-ctest.log 94/94；ui22-ae-36.log desktop session: passed；ui22-ae-gpu36.log DILLEN_TACTICAL_ORDER cancelled_without_command=true、DILLEN_GROUP_SELECT units=14、DILLEN_PANELS_READY。最终清理一处行尾空白后重签 country_mechanisms，ui22-af-bind.log 冻结成功。未修改 CSV 或重建第二套项目。
- 仍需区分参考规则与当前输入：桌面日志确认 surrender2.txt 的 504/507/518 均因缺 option_id 未形成可选交互，不能用任意序号或白和代替。历史缺口、尚未选中目标时的 gov.law_modifiers / gov.minister_type_modifiers / gov.policy_modifiers 角色缺失和启动期 player.decisions_available / topbar.notices 输入缺失在 ui22-ae-36.err 中仍可见；后续决议、通知、政策和面板测试通过不表示这些诊断均已消失。

### 2026-12-14 合并轮：选国界面与性能核查

**现象、修复和复验**

- 国名在两处被限制为开局后：`assembly/session/desktop_view.dasset` 的查询分组，以及 `assembly/map/desktop_map.dasset` 的 `area_when`。选国时只额外启用同一国名查询与绘制条件，不提前开启军牌、视野或模拟。真实书签切换后 `DILLEN_MAP_AREAS` 分别输出 `regions=63 placed=57`、`regions=61 placed=58`。
- 剧本列表误用 `chat_entry_other`，只送入描述。改用原生 `lobby_chat_text` 的 Arial12 文本框，按 `chatlog` 的 738×130 视口约束 750×18 行，测量和绘制使用同一宽度。用原有 `CONNECTED`、书签标题键和描述键、`PLR_CONNECT`、`FE_PLAYER` 组合当前剧本介绍。参考 OpenHOI3 `CLobby.Say` 及 `CGuiScrollbar`，使用 `core.gui` 的 `standardlistbox_slider` 和 `domesticpanel.gfx` 已有贴图；垂直条的上端是 rightButton，底端是 leftButton。通用列表通过 `scrollToEnd` 显式启用，换项后显示末尾，手动翻阅不被逐帧复位。
- 首次实测发现按钮测试坐标落在正文内、上下图标方向反了，且行原宽会越过列表边缘。修正后，正式 Release 原目录覆盖构建、CTest 串行 94/94（70.73 秒）。Godot 1280×800 从初始菜单进入 1933，滚轮上翻、点下箭头回到底部、拖动滑块、切换 1936。正文采样变化比例依次为 15.83%、0.00%（与初始底部一致）、15.46%、13.77%。截图 `map-lobby.png`、`lobby-wheel.png`、`lobby-bottom.png`、`lobby-drag.png`、`lobby-bookmark.png`。未改本地化、地图着色和仿真规则。

**性能核查（只记录，不更改实现或设定目标）**

证据目录：`Project-Dillen/build/frontend-test`，日志与截图为本机验收产物，不随提交入库。下表区分本次选国采样和前批正式游戏记录，耗时均为墙钟时间。

| 范围 | 数据 | 口径与证据 |
| --- | --- | --- |
| 本次启动 | 准备 13.543 s；初次选择 21.172 s；GUI 预载 23.227 s；地图可用 29.121 s | `ui22-u25b-gpu36.log`，同一起点的累计时间，不能相加；地图 5616×2160、14187 省、1774 图块。 |
| 本次初始 1933 预览 | 静态世界分叉 3 ms；历史绑定至 814 ms，98555 次写入；历史应用至 1246 ms；发布至 7628 ms | `ui22-u25b-gpu36-native.err`，以选择开始为零点。日志记录复用 13370 条日期不变命令；其中 `service_attributes` 区间为 2872→6936 ms，即 4.064 s。该区间包含于选择时间，不是另一次启动。 |
| 本次国名查询 | 1933 为 185.678 ms；1936 为 163.779 ms | 同一原生日志，两次 `map.areas` 查询均成功、未命中缓存。不是单帧耗时，也不是整个书签切换耗时。 |
| 前批面板 | 外交 282.1 ms、科研 302.9 ms、政治 361.0 ms、情报 211.6 ms、生产 80.5 ms | `ui22-u24x-gpu36.log`，首次打开计时。五个面板打开后各 1.5 s 样本的帧时 P95 为 5.8–6.2 ms，不包含长时间模拟负载。 |
| 前批日界 | tick 24：55.259 s、179529300 指令；tick 48：57.184 s、179576371 指令；均 fault=0 | `ui22-u24f-scope.log`，含其他验收负载；819.334 s 是整套装配验收，不是启动耗时。存档 134131692 字节，不是进程内存。 |
| 早期独立对照 | 1936 一倍速前 23 次发布共 23.571 s；下次发布间隔 30.413 s，期间绘制 7193 帧 | `ui18-h-clock-gpu36.log`，见同日“编制恢复后的日结回滚、生产和走时对照”。旧版单独桌面记录 `ui18-h-36.log` 的 tick 24 为 24.297 s。不同版本、并发负载和观测点不可直接折算回归幅度。 |

结论：选国调用了预览初始化并复用部分数据；日志不能证明每次打开面板都重建世界。日界存在长时间等待，前批也观察到并行批次回退和查询重新求值，但不能据此认定线程冲突是唯一原因。当前未得到稳定的三分钟复现、完整长局曲线或本版进程峰值内存数据，未做性能优化。未登记静态资源仍有 `GFX_unit_types_strip`、`GFX_bp_open_manager`、`GFX_bp_toggle_visible`。玩法及验证缺口见游戏开发概览同期核查。

### 2026-12-14 合并轮：海空任务、地图国名、军政面板

- 地图与总览分开：驻地不应导致实体或总览行消失。己方 `military.counters.draw` 与被观察方 `military.contacts` 分别过滤。右键与 Ctrl＋右键分流；原先行点击误将数据源 `military.tactical.rows` 当控件名，实机抛出 `no GUI action binding ... list=orders_list`。三种面板的行命令现在统一绑定原生 `orders_list`，保留数据源和稳定行键。可用 `DILLEN_PANEL_SMOKE=1`、`DILLEN_SERVICE_SMOKE=1` 运行同一个 `map_host_smoke.gd` 的海空分支。
- 空中目标集合迭代需要取行内 value，不能把整行作实体。受控空战和舰队接触验证见 `ASSEMBLY_SERVICE_CONTACT`、`ASSEMBLY_SERVICE_NAVAL_FIRE`；海战回归用限定测试观测条件，正式规则未放宽。空中任务读取实际 sea_air_mission.mode，而非仅凭移动中的 transport.mission 判断制空和截击。
- 国名依据 OpenHOI3 的 `CCountryMapNameLayout`、`CCountryMapNames` 与原生 `default.map`、`core.gfx`。静态连通边只准备一次，按镜头投影文字；避免为每个国家在界面预载中重复图查询。黄字 `Arial12_headline` 实际指向 12px NSimSun，不是更换字体；原 1600×900 基准在 1280×800 先缩成 80%，再滤波。改为默认尺寸原比例、声明单色字形和字体色码表，未向 CSV 添加文本。

### 2026-12-14 合并轮：陆战评分和气泡、海空移动、外交 AI 与特殊结算

- 参考 OpenHOI3 的 CCombatShares、CCombatViewText、CBattleMarkers。原生 combat.gui 的 left_pos/right_pos 是定位锚而非两张可直接渲染的战斗栏。通用 mountBinding 按锚装配双侧模板；地图叠层按声明读取 combat_status / combat_status_close，处理经度接缝、方向、文字和点击，游戏语义与判定保留在 assembly/statistics。第 1 小时有评分但不显示气泡，第 4 小时起可见；总览陆战行也可选中战场并定位。
- 1936 编制原先有实体但没准备完整的舰船和机翼属性。按 CHistoricalModels / CUnits / CSubUnitStats 区分专用型号和默认型号；service_attributes 逐国初始化，桌面实测最大 20,183,025 指令，原 20,000,000 不够。舰队合法性条件修复未绑定的起点，移动与转场复用相同的通行、基地及路径资格。未改调度、日结预算和多线程。
- 阵营目标读取 common/faction_aims.txt，原文两条地名注释为西欧单字节编码，按 windows-1252 解码并保留原始偏移。通用 source=keys 支持按父键匹配子路径；无关、否定条件不转成正向征服目标。按原文序号整理主目标、分段读实时控制者。策略测试为 GER→ITA，提交 2,413,709 条指令，历史关系仍为 200。
- 504 在创建脚本部队时被收费建造的 reserves_penalty_size 前提误挡。按 CScriptedBrigades 的零科技、半兵力和半组织度口径，取脚本旅初建属性，不代替玩家生产资格。没有完整组织度修正输入时不能据此称已精确还原全部组织度上限加成。507/surrender 实测 11,571,348 条指令，正式单次命令限额改为 16,000,000，已移除验收临时预算；504/continue_fight 3,981,969，518/reunite 2,378,668，507/fight_on 11,707。
- 事件 517／530 没有定义，保留原调用并仅对这两个号显式声明 if_defined；不替它们生成事件，不放行其余缺失程序。national_unity 的事件效果复用了 CB 修正算法（按 CCountryEffects / CNationalUnity 进行缩放并限制在 1..100，区别于此前不裁剪的旧事件规则），事件夹具登记战略输入及法律、部长和事件修正三项引用。两个事件回归共享脚本依赖清单，原断言保留。
- 结果见 Project-Dillen/build/frontend-test：ui22-c23m-scope.log 完成 146 个国家、10 个命令样本、两次日界、存读、交战、海空移动和特殊结算。ui22-c23m-36.log 通过正式桌面存读。追加右侧总览入口后 ui22-c23n-bind.log、ui22-c23s-ctest.log（94/94）、ui22-c23s-gpu36.log（DILLEN_TREATY_DIALOG、DILLEN_PANELS_READY）通过。该 GPU 测试没有点击交战气泡或执行海空命令。native.err 仍有无目标时政府、陆军和决议通知的旧缺输入日志，与 ui22-ae 比较类别与数量相同。65 份 CSV 及 world_detail.dtexture 的本轮前后 SHA-256 均相同。
