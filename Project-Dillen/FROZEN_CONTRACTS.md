# 冻结契约面（Demo 0.2 Kernel Contract Freeze）

> **权威性**：本文列出的是 Demo 0.2 冻结的契约面。工程总裁决权仍在
> `Project Dillen工程开发备忘录.md`；本文是它 §4.2 的可检查展开，冲突时以备忘录为准。

冻结不是"以后别改"，而是：**改动这些东西必须是显式决定，并留下痕迹。**
每一项都注明由什么守卫。**没有守卫的项已诚实标出** —— 那是下一步该补的地方，
不是可以随便改的地方。

## 0. 变更规则

1. **纯加法**：新增指令、新增命令 tag（追加到 variant 末尾）、新增 Save 版本，
   都不破坏已冻结语义 —— 允许，只需补上对应守卫。
2. **破坏性变更**：改字段顺序/编码、重排 variant、改语义 —— 需要
   **(a)** 升 `kCurrentRuntimeSaveFormatVersion`、**(b)** 提供 Migration、
   **(c)** 修订备忘录 §4.2 并记录理由、**(d)** 更新对应黄金值。
3. **禁止**：因为某个守卫报错就直接改黄金值/断言让它通过。守卫报错时先回答
   "这是意外还是有意"，答案是"意外"就修代码。

## 1. 存档与回放格式

2026-11-08 原生交互增量：`.dsource` 的 Effect `body` 复用同一 Semantic Effect Block parser，`"$argument"` 只替换类型化常量，不展开语法、字段名或代码。`minimum_matches` / `maximum_matches` 默认保持原集合行为；显式单目标缺失或不唯一会拒绝整笔事务。已有 `remove_relation` 可显式给出 Relation type 与两个 Entity 上下文，仍下降到原有 RemoveRelation 命令。未增加命令 tag、未改变存档 v7 或旧字节黄金值。无 trigger 的显式调用只豁免该条件字段，不能绕过布局声明的 subject guard。回归由 `native_event_session_probe`、`event_historical_world_check` 及原语义／持久化用例覆盖。

| 冻结项 | 守卫 |
| --- | --- |
| `kCurrentRuntimeSaveFormatVersion = 8` | `runtime_save_image.hpp` 常量。v8 为 Entity Record 追加 `creationOrdinal`；v7 解码为 ordinal=0，加载进当前 Catalog 仍需显式迁移。v7 的 `sourceMapDigest` 和旧字段编码保留；不自动升级旧存档 |
| `MechanismCommandOperation` 8 个备选项的**位置** | `runtime_save_codec.cpp` 逐项 `static_assert` + `variant_size_v` |
| `WorldCommandPayload` 13 个备选项的**位置** | 同上；原 tag 0..11 不动，`EntityInstantiateCommand` 仅追加为 tag 12，v7 编解码拒绝此新 tag |
| `WorldEventPayload` 20 个备选项的**位置** | 同上（这些字节从不读回，但是 Replay Checksum 的输入） |
| v7 规范世界的存档**字节数与校验和** | `persistence_replay_probe` 保留原 v7 黄金值（692 字节 / `6290769945900638804`）；同一世界的 v8 编码每个 Entity Record 多 8 字节 |
| 规范回放的 `finalStateChecksum` / `factStreamChecksum` | 同一探针黄金值 |
| v7 原有 **12 种命令载荷 + 8 种 Mechanism 操作**的字段顺序与编码（1 种在第一条事务、其余 7 种在第二条） | 同一探针 `CheckFrozenCommandEncoding()` 保留 552 字节 / `1664665223613206486`，旧 tag 逐项对位不变 |
| v8 动态实例记录及 tag 12 的字段顺序与编码 | `CheckEntityInstanceEncoding()` 同时构造旧 CreateEntity 和新 InstantiateEntity，锁定 218 字节 / `9307636825100956352`；覆盖 ordinal、往返、旧版本拒绝。追加备选项必须有对应构造与编码断言 |
| 上述全部值**跨平台一致** | Windows MSVC / Linux GCC / Linux Clang 三平台 CI 阻塞门禁 |
| Authoring 源文件的 `content_digest` 稳定性 | `.gitattributes` 对全部 `.d*` 扩展名固定 `eol=lf` |

## 2. 稳定身份

| 冻结项 | 守卫 |
| --- | --- |
| 全部 `Stable*Id` 的哈希函数、归一化规则、哈希域字符串 | `mechanism_ids_probe` 冻结十六进制期望值 |
| 动态 Entity 使用 `StableEntityId(definition, ordinal)` | 复用既有身份函数，不另造哈希域。旧 CreateEntity 的 ordinal=0 不变；Semantic `instantiate_entity` 必须显式提供正整数，重复身份拒绝，不从名称或扫描顺序分配。序号分配规则由内容声明负责 |
| `StrongId` 的内存布局（`sizeof` / `alignof` / trivially-copyable / standard-layout） | `mechanism_ids.hpp` 内 21 条 `static_assert` |
| Ruleset Fingerprint v5 的计算输入与顺序 | `content_digest_golden_probe` + `runtime_catalog_probe` + 存档黄金值；Source Lock 后追加规范 Source Map 摘要 |
| Source Map 规范摘要不依赖临时 `SourceId`，但依赖文档、Span、来源角色与 Transform 身份 | `source_provenance_probe` 的重编号等价与 Transform 变更用例 |

## 3. Capability 调用 ABI v1（fire-and-forget）

| 冻结项 | 守卫 |
| --- | --- |
| `invoke_capability` 的 DSL 形状（`capability delay priority payload [target_role] [version]`） | `capability_invocation_probe` + `authoring_pipeline_probe` |
| `provides_capabilities` 的两种写法（裸名 / `requirement` 范围块） | 同上 |
| 加载期版本协商：只在 Package Lock 提供集内解析，不相交即编译拒绝 | `capability_invocation_probe` 三个拒绝用例 |
| 一个契约身份只能由一个锁定 Package 提供 | `RejectAmbiguousCapabilityProviders` + 探针用例 |
| 广播 / `target_role` 定向投递语义 | `capability_invocation_probe` 端到端用例（含判别力验证） |
| `InvokeCapabilityCommand` 的字段与 Save v5 布局 | 上表命令编码黄金值 |

**不在冻结范围**：`RuntimeCapabilityContract::operations`。多 Operation / 返回值 /
关联 ID 属于 **Capability ABI v2**，将以纯加法引入。

## 4. 线程契约

| 冻结项 | 守卫 |
| --- | --- |
| 只有算法派发可并行；提交 / 稳定标识分配 / 事件与快照发布 / RNG 推进永远单线程 | 备忘录 §3.9；派发本身已改为两相位（枚举序建计划 → 按计划下标填槽位），`thread_contract_probe` 守住"填槽顺序不影响任何权威字节" |
| Query 快照面：Entity / Component / Relation / Mechanism / **Scheduled Event Inbox**（2026-09-01 新增，只读） | 各子快照按值持有 CoW 载荷，发布是引用计数递增 |
| 派发结果写入由枚举位置决定的槽位，与完成顺序无关 | `thread_contract_probe`：整个世界跑两遍（正序填槽 / 逆序填槽），存档镜像与 Fact Stream 必须逐字节相同。Event 相位两条投递路径均覆盖（自定向 + 宿主广播扇出），最大计划 144 项 |
| 线程数不影响权威输出（1 线程与 N 线程存档逐字节相同） | **仍待补** —— 上一条证明的是顺序无关性，不是并发执行下的内存安全；实现 worker pool 时必须同时提供 1-vs-N 对拍探针 |

## 5. Authoring DSL —— 作者可见契约

外部 Package 作者写的是这一层。它与存档格式有一处**不对称，且不利于作者**：存档格式变了有版本升级 + 迁移可走，**DSL 变了没有迁移机制**，已写的内容只能手改。所以这四面按可观察结果分别冻结。

| 面 | 冻结项 | 守卫 |
| --- | --- | --- |
| **Parse** | 哪些文件被认领、分类成什么格式、同虚拟路径由哪一层胜出 | `authoring_frontend_golden_probe`：3912 字节 / 校验和 `1278464547742860928` |
| **Resolve** | Package Lock 与 Source Lock 的锁定身份 | 同上：3137 字节 / 校验和 `15737711886577553487` |
| **Compile** | 字节码与 Slot 布局 | `authoring_compile_golden_probe`：2582 字节 / 校验和 `5867319647378757321` |
| **Diagnostic** | 189 个 `dillen.authoring.*` 稳定码（2026-11-08） | `authoring_diagnostic_contract_probe`：源码级注册表比对 + 既有端到端触发 |
| Slot 按**字段名排序**分配，源码顺序不是契约 | 作者可自由重排字段而不影响编译产物 | Compile 黄金值（换序不动，改名即动） |
| 授权扩展名的 `eol=lf` | `content_digest` 是原始字节的 SHA-256，行尾漂移即身份漂移 | `.gitattributes` 覆盖全部 15 个扩展名；Parse 黄金值编码文件大小，CRLF 回归会被抓 |

**加法性规则**：新增指令、操作数来源、归约、运算符一律只能追加，**不得改变既有构造编译出的字节**。`invoke_capability payload_from` 以可选尾段加入黄金编码：旧的常量载荷编码保持原样，只有新构造追加读路径编码；完整覆盖夹具当前锁定为 2582 / `5867319647378757321`。

2026-11-08 基线修复：诊断注册表补入已存在的 `initial_entity_component_invalid`、`initial_world_program_invalid`、`static_entity_invalid`、`static_entity_source_dependency`、`static_entity_source_schema`、`static_selection_invalid`、`weight_invalid`、`weighted_selection_invalid`（均带 `dillen.authoring.` 前缀）；未删除或重命名旧码。新增仅匹配带目录前缀 Package Manifest 的分类模板，根目录模板及原有 Parse/Resolve/Compile 黄金值保持不变。新增路径分类由既有 `authoring_pipeline_probe` 覆盖；这不是存档格式或既有 DSL 的破坏性变更。

2026-11-09 第四轮通用增量：Semantic IR 仅追加 `Collection` Scope、`ListAppend`、`SquareRoot`、`InstantiateEntity`。Collection 枚举单个 Object/List 的 `{key,value}` 快照；List 保留顺序、重复值和 Integer 下标，Object 以 String 键稳定枚举，不按 Entity 身份去重 Value 迭代项。`require_trigger=yes` 将条件不满足变为整笔事务失败，缺省仍为旧的条件跳过。平方根使用有范围检查的整数定点实现，不以平台浮点开方改变存档数值精度。

`semantic_program.read_own_writes=yes` 显式启用算法内私有候选世界；同一算法后续读取可见此前 Effect，不改变未声明算法的快照语义，也不跨算法泄漏未提交状态。Context Program 沿用原有事务内读取规则。`instantiate_entity={entity_type definition ordinal bind}` 在创建成功后将新 Entity 绑定给后续声明；使用前绑定、同名绑定及嵌套上下文泄漏均拒绝，后续失败回滚创建。以上不引入生产、科技或战争专用 opcode；动态实例的磁盘变更按第 1 节显式升至 v8。

**硬性规则**：`EncodeInstruction` 每加一个 `case`，`tests/fixtures/dillen_dsl_v1/algorithms/coverage.dalgorithm` **必须同时加一条构造它的指令**。没有被构造过的备选项等于没有被冻结。2026-09-01 一天之内在这上面栽了三次（`AddField` 内层 tag 7、`SetComponentFieldComputed`、按角色寻址的两个操作码），三次都是加了编码分支而没加夹具构造，三次都是全套测试在黄金一字未动的情况下全绿。2026-09-01 的计算式 `set_component_field` 走了同一条路：操作码编入而夹具未使用时黄金保持 2462 不动，夹具用上新构造后才移到 2509。

## 6. 模块分层

2026-11-08：Scope Relation 步可显式使用 `types = { ... }`，各类型须具有相同端点类型，运行时稳定去重并计入预算；原 `type` 单边遍历不变。Effect 声明可用互斥的 `argument_pattern` 重载，调用若命中多项则拒绝；结构化参数通过声明的 `argument_field/value_field/value_type` 绑定 `$argument/$value`。这些是通用 IR/Authoring 增量，没有新增磁盘 tag、游戏 opcode 或修改既有黄金值。

2026-11-08 日期接线：可选 Host 时钟绑定复用既有静态 Definition、Component 和权威 tick；日历单位/月长由内容声明，当前日期从持久化锚点推导，显式推进仍调用 RunTick。没有新增 Kernel 游戏规则、存档字段/tag 或改变原历史三元组语义；新增内容会改变内容指纹。已验证世界状态与排队 WorldTransaction 的重放，不代表 Context Program 挂起调用/选择的语义级持久化已完成。

2026-11-08 集合接线增量：新增 `dillen.authoring.static_relation_invalid`；Source Layout 增加显式裸项列表投影、Definition 键选择及共享 Scope 路径声明，静态 Relation table 可从 Definition 成员列表生成去重关系。新增身份转义只在 `identity_encoding = escaped` 等明确声明下启用，保留原文键及原有默认身份规则。Kernel 仅修复实体组件初值中 StaticDefinition 引用的编译闭包，不引入地区或国家业务。IR、存档编码和旧黄金值不因本批修改；新增内容会改变内容指纹，不承诺跨指纹旧存档直接重载。

| 冻结项 | 守卫 |
| --- | --- |
| 原生模块的依赖方向（kernel ← world ← runtime ← persistence 等） | `architecture_guard_probe` 源码级 include 闭包检查 |
| Standalone 源码不引用 HOI3 / oracle / compatibility | 同上 |

2026-11-08 待选择调用：复用 Algorithm Inbox 的既有事件编码，以独立 `context_call:` 哈希域识别通用 Context Program 请求；新增身份已加入 golden，未重置旧值。普通通知仍拒绝非未来 tick，调用可以同 tick 登记并等待明确选择，消费与 Effect 原子提交。动态主体随后失效时保留其身份、重验拒绝，不阻断待选存档；入队的引用有效性、程序和载荷类型仍严格校验。含 Context Program 的 Ruleset 指纹加入 `dillen.runtime.context_call.v1`，主动隔离不认识该协议的旧引擎；磁盘编码/版本/tag 不变，不承诺旧含 Context Program 的存档跨新协议加载。没有新增游戏 opcode。

## 7. 已知缺口（本清单的诚实部分）

2026-11-08 边界收尾：`select_identity` 仅限制原生交互的语义绑定/登记，完整 CST 和可预览交互不裁剪；命名空间内的身份缺失/重复字段仍严格诊断。`@subject_if_type_matches` 是显式的类型条件角色绑定，不匹配保留 Missing；普通映射继续严格拒绝错型，未知角色不容错。没有新增存档字段、命令 tag 或隐藏游戏目标推断。

2026-11-08 五阶段收尾的加法性边界：Semantic IR 追加 `CallContext`、`Calendar`、`CalendarDate` 与 `ObjectFilter`，Authoring 追加 `predicate_body` 及显式引用目标读取；复用原来的事务、收件箱和结构化值编码，不分配新的磁盘命令 tag。调用目标须已由 Ruleset 显式选中，先冻结全部签名再解析程序体，使前向/互相引用不依赖文件顺序。日历取值、调用角色及 Modifier 清理规则在内容包声明，Kernel 不认识 country/Modifier 的业务名称。旧 Parse/Resolve/Compile 与存档黄金值继续通过既有集中回归；新内容摘要使实际世界指纹改变，不承诺旧 checkpoint 存档跨指纹兼容。

- **线程契约只守住了一半** —— 顺序无关性已由 `thread_contract_probe` 守住（逆序填槽必须产出逐字节相同的存档与 Fact Stream）。**并发执行下的内存安全仍无守卫**，1-vs-N 对拍探针必须与 worker pool 同批落地。
  另需记录：冻结当时契约描述的结构**并不存在** —— 派发在过滤循环里用 `push_back` 追加结果，执行顺序与槽位顺序是焊死的，根本无法并行。结构已补齐（两相位），这条留在这里是为了提醒：冻结一个从未执行过的契约，就是冻结一个假设。
- ~~**Authoring DSL 语法面无黄金锁定**~~ —— **已闭合（2026-08-31）**，见第 5 节：Parse / Resolve / Compile / Diagnostic 四面均已锁定。
- **DSL 定点标度只冻了存储侧** —— 存储标度 10⁻²（两位小数）是冻结契约；表达式内部标度 10⁻⁴ 不进存档、不进 Query、不进 Package，可随时调整。改**存储**标度会改掉所有既有存档。
- ~~**`role → Mechanism 字段` 的读取已可正确解析，但角色仍无法绑定**~~ —— **已闭合（2026-09-01）**。编译期按角色声明的 `reference_type` 解析目标 layout（未声明即拒绝；此前静默按**调用方自身** layout 解析，字段同名即读到错误槽位）；写入侧由 `.dspawn` 的 `roles` 键提供，支持 `mechanism_instance = { mechanism definition ordinal }`。**没有新增 variant 备选项，Save 版本未变**——所需结构 （`MechanismSpawnDefinition::initialRoles`、注册期校验、编译器下降、实例创建）此前就已齐备，缺的只是解析器读那一个键。运行期重绑定的 `SetRole` 操作**有意不加**：算法无法得知自己刚创建实例的 ID，该操作只能写字面 `(definition, ordinal)`，表达力与静态绑定相同，却要为此永久钉一个磁盘 tag。详见备忘录 C2。
- ~~**`cancel_event` 无 DSL 语法**~~ —— **已闭合（2026-09-01），但不是按序列号闭合的**。按序列号取消永远不会有语法：序列号在 `AlgorithmInbox::Schedule()` 即提交期分配，VM 发出命令时它还不存在；把它写回字段需要给 `ScheduledEventScheduleCommand` 加目标槽位，那是存档格式变更，且暴露的是内部标识而非作者语义。
  改为把 **Inbox 暴露为 Query 快照面**，新增 `cancel_events = { type = X }`，运行期展开成 N 条既有的 `CancelEvent` 命令。**无新命令、无新 variant 备选项、Save 仍是 v5**；按 N 计费；只能取消本实例自己的事件。
- ~~**内层 variant tag 未逐项对位**~~ —— **已闭合（2026-08-31，2026-09-15 扩至 20 项）**：`CheckFrozenCommandEncoding` 现对全部 20 个 tag 逐项断言（外层 12 个 `WorldCommandPayload` + 内层 8 个 `MechanismCommandOperation`）。判别力已用注入验证：读侧对调内层 tag 4/5（两者均无载荷，字节数与外层 tag 全不变——正是旧检查漏掉的那一类），被精确捕获。
- ~~**Migration 链只有一条测试路径**~~ —— **已闭合（2026-09-01）**：`CheckMigrationChain` 覆盖两步链走通（值 1→12→123，顺序错即数值不同）、断链拒绝为 `PathMissing`、版本倒退步骤在**注册期**即被拒、同版本指纹成环被检出。环检测实为**双重**：visited 集合 + 应用步数上限，单独关掉任一道仍会终止。
- **黄金值可被人为重置** —— 没有任何机制能阻止有人直接改数字。这最终靠评审
  纪律，本文第 0 节的规则就是评审时的对照标准。
