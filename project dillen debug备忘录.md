# Project Dillen Debug 与历史开发备忘录

> 本文件保存 2026-08 至 2026-09-28 的开发过程、审查记录、故障注入、性能回归、错误方案与历史门禁数字。
> 它不是当前架构或开发顺序的权威来源；当前结论统一见 `Project Dillen工程开发备忘录.md`。
> 历史段落中的“当前”“下一步”和测试数量均按记录发生时理解，不应据此安排新工作。

> **归档状态：只读参考。** 下文由原工程备忘录整体迁入，保留当时的章节编号、判断过程、失败方案与测试数字，因而会出现已经失效的“当前”“权威”“下一步”等表述。它们只说明历史上下文，不再具有架构裁决权。

### Debug 档案使用规则

- 当前总体架构、能力边界和开发顺序以 `Project Dillen工程开发备忘录.md` 为准。
- Authoring 语法与当前可编写边界以 `Project-Dillen/DILLEN_AUTHORING.md` 为准。
- 存档、稳定身份、ABI、线程与 DSL 冻结面以 `Project-Dillen/FROZEN_CONTRACTS.md` 为准。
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
