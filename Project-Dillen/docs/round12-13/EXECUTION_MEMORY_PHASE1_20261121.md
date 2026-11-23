# 执行与初始化内存：第一轮（2026-11-21）

本轮按用户最后给定的优先级处理补给刷新、暂存事务及初始化前的构建数据留存。`BuildCompileSelection` 的整批 IR 复制／依赖工作队列、Ruleset 按需绑定放到第二轮，不在这轮混入编译选择重构。未修改原生规则、资源初值、执行预算、地图、GUI、逆向成果或存档格式；未恢复已删除的旧 demo。

## 根因与边界

1. **构建与运行数据重叠**：`StandaloneSession::Start` 原来让解析 Workspace 和 AuthoringSession 的注册表、绑定缓存一直跨越全部初始化程序；运行期还依赖同一个 Session 的 Catalog，因此不能直接清空。现在 Catalog、静态定义及表现资产有独立所有权，交接指针而不移动 Catalog 本体；原始解析 Workspace 在建世界前释放，历史／嵌套实例装配结束后、初始化程序前释放 AuthoringSession。NativeSources／AST、BoundNativeInteractions、Source Map 仍保留，供交互、动态绑定和诊断使用；没有冒称这些运行必需数据也已消除。
2. **表达式中间容器**：此前每个节点结果存进缓存，父节点再按值复制，ObjectSet 又复制一遍 Object。现在单次使用的结果移动交接，ObjectGet 从独占临时对象取出成员，ObjectSet 直接更新独占临时对象。只有直接被复用的 DAG 节点缓存结果，不能把共享标记递归扩散到整个 append 链。DefinitionFields 等提前返回也统一进入该缓存路径；同一求值中的重复纯节点不再重复解析与计费。不同求值仍读取当前事务状态，不跨 Effect 缓存世界值。
3. **重复分析的限制**：共享节点计划在一个执行器内按不可变表达式复用，根节点的预算检查在容器分配前。首次使用仍需扫描该表达式的节点表，尚未把结构信息提前冻结到 Catalog；这不是独立的字节预算，也不能宣称未执行分支没有任何元数据开销。该剩余项随第二轮编译数据处理，不增加或放宽现有执行额度。
4. **三份命令载荷**：此前递归 Block 输出、pending 事务和字段影子表同时复制大值。现在同一事务只有一份有序命令序列；影子表保存序列下标，读取仍看到最近写入。Flush 只验证尚未处理的序列区间，嵌套模板、InvokeContext 和随机抽样共用它；最外层成功后一次移交最终命令。没有合并、重排或删除同字段的中间写入。
5. **暂存变更记录**：旧 Flush 对私有世界也生成完整旧值／新值记录，调用者随后直接丢弃。新的 `ApplyStaged` 使用相同验证与存储提交路径，但在构造记录前关闭捕获，返回独立诊断类型；字段旧值也不再为暂存模式复制。正式 Apply／Batch／事件发布仍保留完整有序记录。失败仍丢弃私有存储，RNG、动态身份、调度序号不泄漏。机制执行器内部单次操作的临时变更尚未全部省略。

## 精确定位

CLI 在 `--profile-startup` 且设置 `DILLEN_PROFILE_EXECUTION=1` 时开启附加日志；默认关闭。Runtime 仅输出通用阶段／主体／计数，Windows 私有字节和工作集由应用回调采集，没有把平台测量或游戏业务放入 Kernel。

- `semantic_transaction`：整个语义事务。
- `lower_effects`：LowerSemanticContextEffects 前后。
- `staged_flush`／`staged_apply`：私有世界的批量／即时验证前后。
- `final_commit`：ApplyImmediate 前后，包含正式事实记录。
- 每条记录有父子编号、耗时、私有字节、工作集、命令数、值节点数、载荷逻辑字节、变更数。新增 `command_storage_bytes` 是命令 vector 的容量字节；区间提交时仍表示整份共用序列容量，不能与命令区间大小混淆。
- `payload_logical_bytes` 递归统计受测命令中的 MechanismValue 和字符串，并非进程分配器实际占用，不包括容器节点开销及全部辅助元数据，不能拿它代替 Private Bytes。

本轮修改前重新构建了只带定位点的基线，而不是拿上一轮 90.8835 秒当同一配置的当前结果：`execution-memory-baseline.log/.err/.tsv`，PID10400，成功退出0，全程224.6505秒、250ms采样私有峰值9273151488字节。补给阶段开始5489106944字节；Flush前7430062080、Flush后9242210304。该次 Flush 生成275662条最终不用的变更；Lower共46.434537秒（含Flush 6.479271秒），正式提交7.351849秒。补给命令363231条、逻辑值节点5968332个、逻辑载荷327073411字节。

## 验收记录

中间实现的 `execution-memory-optimized.*` 保留作排错证据，不当成收尾结果。收紧 DAG 缓存后的 `execution-memory-final.*`（PID44528）成功退出0，141.4596秒；下表均为相同诊断开关、1936.1.1、DispatchOnly配置，耗时含诊断开销，不与旧的无细粒度日志计时混用，也不是多次运行的统计保证。

| 指标 | 本轮修改前 | 本轮收尾测量 |
| --- | ---: | ---: |
| 完整 profile 进程耗时 | 224.6505秒 | 141.4596秒 |
| 250ms采样私有峰值 | 9273151488字节（8.636GiB） | 6665039872字节（6.207GiB） |
| 首个初始化事务前私有字节 | 5413629952 | 3540410368 |
| 补给事务前私有字节 | 5489106944 | 3574484992 |
| 补给 Flush 后私有字节 | 9242210304 | 4909461504 |
| 补给 Lower耗时，包含Flush | 46.434537秒 | 22.837590秒 |
| 补给 Flush耗时 | 6.479271秒 | 1.366576秒 |
| 补给正式提交耗时 | 7.351849秒 | 5.943644秒 |
| 补给阶段总耗时，含宿主收尾 | 58.004秒 | 33.389秒 |
| 暂存变更记录数 | 275662 | 0 |
| 正式变更记录数 | 275662 | 275662 |

峰值下降28.13%，本次 profile 全程缩短37.03%。补给命令363231条、逻辑载荷327073411字节及指令38164245均保持；生产初始化仍是13850命令、12345正式变更，未删业务步骤降耗。新峰值已经移到**正式提交**：其前后私有字节4887015424→6641766400。构建数据提前释放与暂存记录消除有效，但正式历史载荷仍是大头，距离500MB很远。

Release全量增量构建159.5997秒；DAG收紧后的构建18.0188秒。日志为 `build-render/execution-memory-build.log`、`execution-memory-final-build.log`，对应 `*-build-time.log` 含完整总耗时。后者发现两处局部名遮蔽警告，已仅重命名消除，清警告后的复验另记。源码审计未发现 journal 导致嵌套模板／Invoke／SampleInteger 命令丢失或乱序。

核心回归10/10，1.33秒，`execution-memory-final-focused.log`。增加／覆盖：Object/List DAG别名隔离和最终长列表复用、低预算拒绝、journal区间及相对失败索引、原子回滚与RNG／调度／身份序号不泄漏、正式before/after记录、诊断开关不改变存档、Catalog交接地址稳定、释放后初始化与Session重启。

八国真实验收 `execution-memory-reload.*`（PID42236，不开细粒度执行日志）成功退出0；全程151.4692秒，138.95秒采样进入命令阶段，峰值6671867904字节。该时间含查询、保存和重载，不能当纯启动耗时。CHI／GER／USA／SOV／ENG／FRA／JAP／ITA完整查询输出重载前后逐项一致；两份119520849字节存档不仅彼此一致，也与上一批成功启动存档同SHA256：`17B770E6AED75B801C2F8AA3A8E7C37258605C54AC26C23A769BB79FCD6548EC`。缺失人物／兵种／OOB等原生来源照常报告，没有补零或隐藏来源缺口。独立核对日志：`execution-memory-verification.log`。

测量及八国验收二进制SHA256：`4C5EA610C966B473DBA77406A08BE14001C36B80D475273EF9EE5EC3B0D19B3A`。本次CMake完整项目发现107项测试，而上一批94项是按`*_probe`过滤的集合，不是完整项目，也不是单一子目录；两者不能混用。

### 完整项目与本批遗留修复

- `execution-memory-all-tests.log`：107项首跑91通过／16失败，589.92秒。额外13项中，event_interactive、player_menu、map_renderer_smoke、gui_renderer_smoke通过；7个world窗口入口在初始化早期失败，原因是Source Layers重复／无效目录；historical_event入口拒绝旧native_decision_interface包摘要；native_world_startup完成启动、49tick推进及保存重载后，被旧`mechanisms=2`断言拒绝（现世界为7，world_context_programs也已是230而非旧14）。这些不是此前94项覆盖的结果，不冒充整套绿色。
- 首跑另发现本批新增`dillen.authoring.runtime_data_released`未登记诊断冻结表。这是本批缺陷，已补清单，并增加转移RuntimeData后再次Resolve必须返回该诊断的真实行为检查；不把这一失败归咎于旧夹具。
- 两处局部变量遮蔽仅重命名；清警告全量构建20.7452秒、核心复验10/10（1.45秒），`execution-memory-clean-build.log`、`execution-memory-clean-focused.log`。诊断契约与行为检查补齐后构建6.5237秒，`execution-memory-contract-build.log`。测量后没有再改运行行为；清理后CLI的SHA256为`29A0EEFB4EACFDB4AB9820E40926AE7AAD02C188C34BA520D3611B76807EF0DB`，没有用它冒充前面测量二进制的SHA。
- 曾误启动`build-render/tests`目录复验，该目录实际有80项且包含耗时的native_world_startup；确认进程父子链后仅停止该重复运行，再改为明确`-R '_probe$'`的94项集合。`execution-memory-final-probes.log`是中止记录，不计验收；`execution-memory-final-probe-set.log`才是正式收尾复验。此次中止重写了native_world_startup的临时输出日志，不再把该临时输出当作首跑完整日志；首跑判定以`execution-memory-all-tests.log`为准。
- 正式收尾复验94项为88/94，132.58秒；本批诊断契约和释放后行为检查均通过。剩余6项与上一批probe集合一致：demo_0_5_vertical_slice、authoring_frontend_golden、presentation_boundary引用已删场景；map_mode引用已删hoi3_1936；world_map_content生成物不同；dds_image数量旧断言。全项目其余13项没有在该次复验重新运行，保留首跑9项失败，不把分批结果写成一次107项全绿。
- 最终局部diff检查通过，测试进程与并行代理已结束。没有保持新的GUI窗口。日志和报告保留，未进行Git提交。

## 尚未解决的性能边界

- 正式事务仍保留每次完整变更，反复改写大 Object/List 时仍可能产生大量历史值；本轮不通过丢弃订阅／回放需要的事实伪造低内存。
- 主动选择 Retained 又不消费历史的调用者，仍会增长；本轮不改变已有消费契约。
- 编译选择之前的全量绑定、依赖反复构造 IR，以及运行必需原生 AST 的压缩／按需载入仍待第二轮审计。数据释放不能逆向消除已经发生的构建峰值。
- 没有声称达到500MB目标；只按同一配置的实测阶段与最终结果报告收益。正式玩家界面后续工程仍暂停，无 Git 提交。
