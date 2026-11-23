# 脚本共享与事务复制粒度审计（2026-11-21）

本批只处理性能，不推进玩法、不改变国家初值、地图、GUI、原文编码或执行预算。用户确认并行修改，统一集成、集中验收。工作区原有大量未提交内容，本报告不把它们算作本批成果。

## 六条路径的根因与处理

| 路径 | 核对结论 | 本批处理 |
| --- | --- | --- |
| RuntimeCompiler | 依赖闭包反复 Build，同一算法被多个 Definition 重复 Build、Resolve、lower | 单次 Compile 缓存源 IR；算法 ID/version＋机制 type/schemaVersion 缓存编译结果。各 Definition 保留独立身份，共享不可变 Semantic Program；加入实际 Build/Resolve/lower/reuse 计数 |
| Native Source | 公共 operators 的字符串、属性表随文档反复复制，后续 Authoring 又覆盖复制一次 | Binding 冻结共享只读表，Document 仅持共享引用；冻结放在库环境装配之后，保留 syntaxOwner 生命周期 |
| Native Binding | 每文档验证整表，调用库时克隆语法、代参并递归展开整棵 body | Authoring 会话内缓存已验证表与已解析 body；Effect 保存模板引用、实参和目标上下文，运行时使用隔离调用帧；嵌套库环境显式传递，避免引用失效或库间串用 |
| Semantic IR | 每个节点内嵌很少使用的大型 ReadPath／legacy 指令；源和解析后 IR 的副本随定义数放大 | ReadPath、compiledReadPath、operation、compiledOperation 改为共享只读冷字段；模板解析结果按类型、词法上下文和解析环境缓存，不以实体实例为键 |
| Transaction stores | staging 起初只是共享指针，但首次写入会深复制整张记录表及索引；组件值级 COW 仍不能消除表级复制 | Entity、Component、Relation、Mechanism 的记录表及索引使用有序持久树；只分离写路径和修改记录。保留旧快照、排序、原子失败回滚与现有事务边界 |
| World facts | Retained 不消费会累积；算法分发副本与外部留存副本不是同一队列 | 核对并保留前批显式 Retained／DispatchOnly 契约。正式客户端选 DispatchOnly；存在 Event 算法订阅时仍必须保留待分发事件，不用 TTL 静默丢事件 |

## 不能以优化名义改变的语义

- 调用参数先在调用方求值一次，再切到显式目标；模板内部局部名不泄漏，仍可读取调用方声明的词法上下文。
- 调用共享同笔事务、RNG、读己之写和预算；不另开可提前提交的子事务。
- 错误保留定义位置与调用位置；没有新增按国家、兵种或游戏字段区分的 Kernel 分支。
- 模板必须参与静态依赖闭包与指令预算检查，不能因不再展开而漏冻依赖或绕过限制。
- 缓存区分 Catalog、layout、角色、读取模式及类型环境，不跨独立世界盲用 slot；不采用进程全局缓存。
- `call_context` 的目标身份仍须在冻结时确定。只有用于该身份的 String 参数（包括嵌套转发）参与模板特化键；普通数值实参不参与，不因数值不同复制程序。未知目标仍在编译期拒绝，不能以共享模板为由延后校验。
- 历史批量装配已经是一笔事务；逐主体初始化仍按既有声明顺序运行。没有为了缩短时间把所有主体合成改变失败边界的大事务。

## 仍保留的复制边界

- Predicate／Scope 已缓存语法解析，绑定参数和解析上下文时仍生成独立结果；不是所有节点都实现参数化调用。
- 模板按当前可见的词法绑定签名缓存；尚未做自由变量裁剪，因此不同上下文签名仍可能产生不同解析版本。“同一模板一次”指相同类型、布局与解析环境，不是跨不兼容环境强行共用槽位。
- legacy 字节码的 Definition 外壳及 stages 容器仍有副本；主要原生 Semantic body 已共享。受控脚本的实例状态不能共享为可变对象。
- 改写一个组件时仍复制该组件值数组；改写 Mechanism 时仍有目标实例的 staging 副本。索引发生变化时复制受影响的 ID 数组，不复制所有索引桶。
- AlgorithmInbox 的有序 pending 数组和较小 RNG 表仍按原结构 COW；没有声称所有世界容器都达到单字段复制。
- 真有待消费事件时队列增长是待处理工作，不会为了压低内存而删除；Retained 的调用方仍须 DrainEvents。

## 集中验收

Release 全量构建通过（`build-render/shared-template-20261121-build6.log`，没有编译 warning/error）。集中专项 **12/12，1.55 秒**；随后所有 `probe$` **88/94，64.59 秒**。本批模板、编译缓存、原子执行、存档重载、SourceMap、架构守卫及持久树检查通过，不沿用前批 91/91。

全套六项失败均仍保留：

| 测试 | 当前失败原因 |
| --- | --- |
| demo_0_5_vertical_slice_probe | 用户已删除 `demo_0_5`，旧 Source Layer 不存在 |
| authoring_frontend_golden_probe | 仍引用已删除的 `demo_0_5` |
| presentation_boundary_probe | 仍引用已删除的 `demo_0_5` |
| map_mode_probe | 正式配置仍引用用户已删除的 `presentation/hoi3_1936` |
| world_map_content_probe | 提交的地图实体表与现有栅格重新生成的结果不同（1011973／887561 字节），包摘要亦不同 |
| dds_image_probe | 资源已为 4139 个 DDS，旧断言仍为 3006 |

未为变绿恢复用户删除的目录、改地图生成物或放宽资源断言。日志：`build-render/shared-template-20261121-focused3.log`、`shared-template-20261121-regressions-final.log`。前一全套为 86/94；其中本批新模板导致的静态调用身份解析及旧展开结构断言已修正，最终不再失败。

现有 `runtime_catalog_probe` 的四种后端组合各装载 27 个 Definition、3 个算法版本键、9 个布局组合：实际 Build=3、Resolve=9、复用=18；Semantic 路径 lower=0，legacy 路径 lower=9。相同键的 Semantic Program 指针相等，不同布局／Schema／算法版本隔离，实例可变值仍独立。Release 下 `sizeof(ExpressionNode)=504`、`sizeof(Effect)=592` 字节；未测修改前同构二进制的尺寸，不能宣称具体缩减百分比。

注意：当前真实世界入口只有 8 个算法编译键，实测 Build=8、Resolve=8、lower=1、Definition 复用=0。因此不能把本次真实启动改善全部归功于“多 Definition 算法缓存”；这一优化由多 Definition 回归证明，真实入口同时受原生算子／模板复用和事务复制粒度影响，未做单因素消融测量。

## 真实世界两次测量

旧窗口入口因上述已删除目录不能直接复跑；本批在现有 `dillen_native_world` 增加 `--profile-startup`，沿用真实世界配置但不装入 Presentation 层，显式 DispatchOnly，完成或严格失败后退出。不是恢复旧场景，也不是改变游戏内容。对照旧 GUI 入口的耗时／峰值只能作历史参考，不能当作受控 A/B 提速倍数。

```powershell
Project-Dillen/build-render/apps/Release/dillen_native_world.exe Dillen-Game 1936.1.1 --profile-startup
```

本批二进制 SHA256：`EBEB8FDF219B4DBF9A680B80EDBEE7C3951167519B676AAA5FFA1C38A38E460A`。两次依次执行，不与构建／回归并跑；每250ms采样，24GiB／900秒外部保护均未触发。

| 测量 | 到拒绝点耗时 | 私有内存峰值 | 政治阶段私有峰值 | 退出 |
| --- | --- | --- | --- | --- |
| shared-template-20261121-world1 | 269.9565 秒 | 9470226432 字节（8.820 GiB） | 6322450432 字节（5.888 GiB） | 1，既有生产算术拒绝 |
| shared-template-20261121-world2 | 201.3708 秒 | 9468854272 字节（8.819 GiB） | 6313762816 字节（5.880 GiB） | 1，同一拒绝 |

| 初始化阶段 | 前批历史记录 | 本批第一次 | 本批第二次 |
| --- | --- | --- | --- |
| resource_initialization | 47.383 秒 | 25.692 秒 | 22.388 秒 |
| supply.sources | 129.100 秒 | 40.005 秒 | 65.085 秒 |
| capacity | 32.394 秒 | 17.273 秒 | 17.586 秒 |
| political_producers，146国 | 101.233 秒 | 39.533 秒 | 38.869 秒 |

- 两次均完成相同的17个初始化程序；主体数、最大指令数、最大命令数逐项一致。与前批比，17项主体数与最大命令数仍全部一致，未少装对象、少写状态或关闭条件。由宏展开改为调用帧后，内部指令计数改变，不能宣称指令数与旧实现完全相同；既有预算值没有提高。
- 每个完成阶段 `retained_facts=0`、`pending_algorithm_events=0`；未丢弃订阅者所需事件。共享模板的调用／定义位置也保留在真实失败诊断中。
- 两次均在 `rulesets/native_world.druleset:269:19`、Entity `5530043004629424094` 的 `country.startup_production::initialize` 拒绝，704181指令／0命令。调用链为 `initialize_startup_production → initialize_supplies → calculate_supplies`，错误仍是 `binary expression arithmetic was rejected`。没有猜测除零原因、补库存或放宽算术检查；缺兵种等已有来源诊断同样保留。
- **完整启动仍未成功**。八国顶栏Query、政治重试和真实世界保存重载没有执行；通过的保存／回滚检查来自本批现有回归，不能替代这项真实验收。本批没有新可玩窗口，不推进后续玩家界面工程。
- 内存两次可复现，但耗时仍波动：`source_layouts`采样跨度分别约89秒与6秒，补给阶段也有40／65秒差异。未做独立I/O／负载归因，不能把最快值当稳定承诺。补给仍执行38162865条指令、产生368487条命令；索引桶数组、单记录值数组、实际事务变更载荷及未裁剪的词法捕获仍有成本，未声称所有复制和全部性能热点已消失。

原始证据为 `build-render/shared-template-20261121-world1.log/.err/.tsv` 和 `shared-template-20261121-world2.log/.err/.tsv`。两进程均已退出，辅助代理与测试会话已结束；没有提交Git或清除用户历史资料。

对照记录为 `PERFORMANCE_INITIALIZATION_20261121.md`：旧基线到启动生产拒绝点 586.81 秒／13.972 GiB；前批最终版本 563.74 秒／9.927 GiB。该入口原有 `startup_production` 算术拒绝；必须区分“到同一故障点变快”和“完整世界启动成功”。
