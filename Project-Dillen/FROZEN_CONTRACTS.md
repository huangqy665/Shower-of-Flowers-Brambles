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

| 冻结项 | 守卫 |
| --- | --- |
| `kCurrentRuntimeSaveFormatVersion = 7` | `runtime_save_image.hpp` 常量；黄金字节间接锁定。v7 在身份尾部追加规范 `sourceMapDigest`；v6 仍可解码为空摘要，但加载进 v7 Catalog 必须经过显式迁移。命令 variant tag 未改变 |
| `MechanismCommandOperation` 8 个备选项的**位置** | `runtime_save_codec.cpp` 逐项 `static_assert` + `variant_size_v` |
| `WorldCommandPayload` 12 个备选项的**位置** | 同上 |
| `WorldEventPayload` 20 个备选项的**位置** | 同上（这些字节从不读回，但是 Replay Checksum 的输入） |
| 规范世界的存档**字节数与校验和** | `persistence_replay_probe` 黄金值（692 字节 / `6290769945900638804`） |
| 规范回放的 `finalStateChecksum` / `factStreamChecksum` | 同一探针黄金值 |
| **全部 12 种命令载荷 + 全部 8 种 Mechanism 操作**的字段顺序与编码（1 种在第一条事务、其余 7 种在第二条） | 同一探针 `CheckFrozenCommandEncoding()`（552 字节 / `1664665223613206486`）+ **全部 20 个 tag 逐项对位**（外层 12 个 `WorldCommandPayload`，内层 8 个 `MechanismCommandOperation`）。**追加备选项必须同时在该探针里追加一条构造它的命令**，否则新 tag 不在黄金覆盖内。 |
| 上述全部值**跨平台一致** | Windows MSVC / Linux GCC / Linux Clang 三平台 CI 阻塞门禁 |
| Authoring 源文件的 `content_digest` 稳定性 | `.gitattributes` 对全部 `.d*` 扩展名固定 `eol=lf` |

## 2. 稳定身份

| 冻结项 | 守卫 |
| --- | --- |
| 全部 `Stable*Id` 的哈希函数、归一化规则、哈希域字符串 | `mechanism_ids_probe` 冻结十六进制期望值 |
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
| **Diagnostic** | 160 个 `dillen.authoring.*` 稳定码 | `authoring_diagnostic_contract_probe`：源码级注册表比对 + 30 个端到端触发 |
| Slot 按**字段名排序**分配，源码顺序不是契约 | 作者可自由重排字段而不影响编译产物 | Compile 黄金值（换序不动，改名即动） |
| 授权扩展名的 `eol=lf` | `content_digest` 是原始字节的 SHA-256，行尾漂移即身份漂移 | `.gitattributes` 覆盖全部 15 个扩展名；Parse 黄金值编码文件大小，CRLF 回归会被抓 |

**加法性规则**：新增指令、操作数来源、归约、运算符一律只能追加，**不得改变既有构造编译出的字节**。`invoke_capability payload_from` 以可选尾段加入黄金编码：旧的常量载荷编码保持原样，只有新构造追加读路径编码；完整覆盖夹具当前锁定为 2582 / `5867319647378757321`。

**硬性规则**：`EncodeInstruction` 每加一个 `case`，`tests/fixtures/dillen_dsl_v1/algorithms/coverage.dalgorithm` **必须同时加一条构造它的指令**。没有被构造过的备选项等于没有被冻结。2026-09-01 一天之内在这上面栽了三次（`AddField` 内层 tag 7、`SetComponentFieldComputed`、按角色寻址的两个操作码），三次都是加了编码分支而没加夹具构造，三次都是全套测试在黄金一字未动的情况下全绿。2026-09-01 的计算式 `set_component_field` 走了同一条路：操作码编入而夹具未使用时黄金保持 2462 不动，夹具用上新构造后才移到 2509。

## 6. 模块分层

| 冻结项 | 守卫 |
| --- | --- |
| 8 个 Standalone 模块的依赖方向（kernel ← world ← runtime ← persistence 等） | `architecture_guard_probe` 源码级 include 闭包检查 |
| Standalone 源码不引用 HOI3 / oracle / compatibility | 同上 |

## 7. 已知缺口（本清单的诚实部分）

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
