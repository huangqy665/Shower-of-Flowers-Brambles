# 补给求值、SourceMap 与前置加载优化

日期：2026-11-21。范围仅限性能定位、加载时间和内存；未运行全局测试、存档重载或 GUI，未推进后续游戏工程，未提交 Git。

## 1. 本轮结果

使用同一真实 `Dillen-Game`、1936.1.1、Release 隐藏 CLI、现有 DispatchOnly 配置。修改前重新运行基线，不能拿上批 69 秒或 17.46 秒的记录直接作为本轮对照。基线与正式复测均开启 `DILLEN_PROFILE_EXECUTION`；详细表达式分析另跑，不混入正式性能结果。

| 指标 | 本轮修改前 | 修改后第1遍 | 修改后第2遍 |
| --- | ---: | ---: | ---: |
| 采样器全程墙钟（秒，包含退出） | 36.019945 | 31.427908 | 32.741338 |
| Start 返回的 session_ready 累计时间（秒） | 34.769454 | 29.660972 | 30.710052 |
| 进入解析内容阶段的累计时间（秒） | 4.581169 | 3.057090 | 3.013255 |
| 进入 resolve_and_freeze 累计时间（秒） | 7.548317 | 4.555718 | 4.482675 |
| 编译完成累计时间（秒） | 13.632948 | 9.652267 | 9.802312 |
| 补给 Lower（秒） | 9.169936 | 7.152200 | 7.749077 |
| 补给正式 Commit（秒） | 0.236582 | 0.250427 | 0.286016 |
| 补给整个 initializer（秒） | 10.017 | 8.015 | 8.752 |
| startup_production 整个 initializer（秒） | 1.230 | 1.258 | 1.438 |
| 18 个 initializer 累计（秒） | 17.707 | 15.853 | 16.685 |
| Private 采样峰值（字节） | 3003981824 | 2890698752 | 2889752576 |
| Private 采样峰值（GiB） | 2.7977 | 2.6922 | 2.6913 |
| session_ready Private（字节） | 2379988992 | 2252632064 | 2277904384 |
| session_ready Private（GiB） | 2.2165 | 2.0979 | 2.1215 |

- 两遍全程耗时下降 12.75%／9.10%，补给 Lower 下降 22.00%／15.49%；峰值仅下降 3.77%／3.80%，不是内存问题已经解决。
- 所有三次正式启动 exit=0、stderr 为空、`WORLD_STARTUP_PROFILE passed`。18 个 initializer 的主体／指令／命令等非时间计数逐项一致；598 个正式 Commit 的命令数、载荷值数、逻辑字节数和 changes 等非时间计数逐项一致。
- 补给仍是 38164245 峰值逻辑指令、363231 命令、5968332 载荷值、327073411 逻辑载荷字节、275662 changes。没有通过减命令、调高预算、跳过内容或改变公式提速。
- 相同工作量计数不等于所有状态值已逐项验证；本轮未重跑既有功能回归。生产和最终 Commit 没有显示稳定提速，不把其他阶段的波动隐藏掉。

## 2. 先测出的真实求值热点

新增默认关闭的 `SEMANTIC_PROFILE`，按父执行阶段、SourceId、源偏移、节点种类汇总 Expression／Scope／Block 的调用次数、inclusive/self 耗时、顶层集合总量与最大值、缓存命中。

完整优化前诊断 `eval-load-hotspots-complete.log`：

- `initialization/supply_sources.dsource:504` 的 EntityType 字符串字段过滤，在 146 个国家循环中重复扫描全部 14187 个省份，每次返回相同的 46 个结果。
- 对应字段读取 2071302 次；Scope inclusive 为 2.4635331 秒，其中 self 0.7381079 秒。字段及上下文等子节点时间已包含在 inclusive 中，不能重复相加。
- 第312行的无过滤 Collection Count 构造了只为计数使用的临时成员包装；最大集合长度为11，14187次调用。另有确实需要逐成员的 Collection Scope，保留原逻辑。

优化后诊断 `eval-load-optimized-hotspots.log`：

- 第469行已经计算过同一字段筛选，产生46个结果；第504行146次均命中缓存，不再执行该位置2071302次字段读取。该位置Scope inclusive为117800ns。此数字仅表示该热点，不代表整个补给阶段同等倍数提速。
- 第312行无过滤 Count 的一个Scope inclusive从原来的临时集合构造改为直接读取当前集合长度，优化后14.3405ms；仍需枚举的相邻Scope保持枚举，未删除游戏操作。
- 详细诊断会增加计时与输出成本，优化前39.258362秒、优化后40.212503秒的全程不能当作关闭详细诊断的加载基准。正式基准使用上一节的两遍结果。
- 第一次诊断 `eval-load-hotspots.log` 曾因65536条汇总上限在补给前耗尽而漏记补给位置；已修为每次Lower结束、没有活跃语义span时输出并清空。完整前后两份诊断均没有 `truncated_calls`。旧不完整诊断保留，不作为热点证据。

## 3. 实际修改及语义边界

### 求值器

- 只缓存纯 `EntityType + 单个String字段等值常量过滤` 的结果，不缓存任意Expression或有副作用条件。键包含实体类型、组件、字段、静态基数和常量；每个执行器最多128项、65536个成员，常量长度最多1024字节。
- 暂存世界跟踪被缓存字段的写入代次；同一事务后续写入该字段立即使相关缓存失效。创建、销毁、附加组件及其他非纯字段事务保守提升拓扑代次。不跨事务或世界共享缓存。
- 命中仍按原逻辑工作量收费，并恢复最后候选的Scope绑定；预算不足则回到原求值路径，保留失败位置与预算语义。不能因优化让原本越界的脚本获得无限执行机会。
- 无过滤Collection Count每次读取当前List／Object，直接计数而不创建全部 `{key,value}` 临时成员；保留Missing／Empty／Fault、基数及预算检查。不是把集合值永久缓存。

### SourceMap

- 文档ID使用有序数组二分查找；路径＋revision使用拥有型索引查冲突。递增ID直接追加，取消每次注册后对整表重新排序。
- 非递增ID按位置插入，仍可能有线性移动，但正常递增装载不再进行全表扫描／排序。Merge的空闲ID从已扫描位置继续查找，映射按源ID顺序生成，不反复sort。
- Duplicate／Conflict／Replace规则、文档确定性顺序、来源闭包和摘要接口不变。新增索引不是另一套身份系统。
- 本轮没有单独测SourceMap秒数，不能把前置阶段全部改善归因于它。

### FileCatalog与生命周期

- 单次Start的布局目录与内容目录共用可选FileCatalogSnapshot，分类／摘要／Parse复用已读字节；读取改为64KiB缓冲。快照文件数据限32MiB、4096项；目录记录预算8MiB，另限根目录和成员数量。
- 实测复用4185次文件读取、19732302字节；目录实际枚举19次、复用25次；文件缓存峰值20052031字节，目录计量3372234字节。Parse后释放快照，不作为长期常驻副本。
- 这些预算针对已计量载荷，路径容器、索引节点和分配器元数据额外占用，不承诺整个快照对象严格只有40MiB。
- 快照限定一次Start内来源不变；缓存命中的文件使用同一读取内容。缓存未命中而重读的文件若摘要与Build不同则报 `file_catalog.source_changed`，不将新旧摘要混合。加载期间修改内容需要重新Start／Clear；未传快照的FileCatalog仍直接读取。
- 成功结构解析的原生文档在Resolve前释放冗余平铺Token，实测11283份、capacity 121123152字节（115.51MiB）。保留AST自带Token、原始／解码字节、Span及历史数据；不释放仅Token或损坏文档的诊断信息。直接Parser接口不变。
- 没有删除runtime仍引用的Catalog，也没有重写 `native_state_binding` 的公开溯源值结构。

## 4. 补给完成与真正就绪的归属

通过 `DILLEN_PROFILE_OWNER_PROGRAM=dillen.supply.sources::refresh` 选择initializer前后世界快照；Host不硬编码补给程序名。session_ready在Start返回后追加世界和原生源码owner统计。

两遍复测的世界已覆盖capacity一致：

| 位置 | capacity字节 | MiB |
| --- | ---: | ---: |
| 补给执行前 | 336988536 | 321.38 |
| 补给执行后 | 420049128 | 400.59 |
| session_ready | 446200016 | 425.53 |

补给后增加83060592字节（79.21MiB），已定位到具体世界组件：

| 组件 | 已计量capacity增加字节 |
| --- | ---: |
| dillen.supply.province | 62048336 |
| dillen.map.damage | 15208184 |
| dillen.country.political_values | 5135696 |
| dillen.country.supply | 668376 |

世界组件另列map结构估算从156557176变成171816232字节，增加约14.55MiB；不是可与所有owner报告任意叠加的进程实测。

第1遍Private：补给前1846493184 → Lower结束2838450176 → Commit结束2890698752 → initializer释放局部结果后2087616512。第2遍分别1846296576 → 2838085632 → 2889752576 → 2197454848。

- Lower仍净增约946.00／945.84MiB；Commit只再增约49.83／49.27MiB。大额求值分配仍是主问题。
- initializer结束相对起点仍多约229.95／334.89MiB，其中79.21MiB可直接归属新增世界载荷。剩余部分尚无完整堆归属；不能把它直接判定为泄漏，或反过来全部归咎于分配器保留。
- 执行器临时结果、缓存和事务结果在该快照前按作用域释放；这说明其对象生命周期结束，不保证堆分配器立即向OS归还Private页。
- session_ready的单份 `dillen.source.initialization` 仍为235899368字节capacity、495749个Object，另列141565352字节map估算。没有冒称这约225MiB已被消除。
- Catalog已覆盖capacity为426607496字节；原生语法capacity260145144字节，平铺Token仍22696056字节，原始／解码文本逻辑量28058606字节，另有布局和时间线。仅Token／损坏文档保留Token是有意的，不是清理漏项。
- owner统计未覆盖所有容器、分配器和辅助缓存；新SourceMap路径索引节点和键也未进入原有source_map capacity统计。不同owner可能共享载荷，不能把报告加总当作Private。

后续性能工作应继续沿剩余Object构造／更新和命令版本留存定位；溯源紧凑化需要同时迁移实际读取者并保持Source Map与保存契约，不能单方面把正在被脚本读取的Object改成索引后宣称完成。本批不扩展该协议迁移。

## 5. 日志、构建与复现

全部原始文件位于 `Project-Dillen/build-render/`：

- 本轮修改前：`eval-load-baseline.log`、`.tsv`、`.err`、`-summary.log`，PID12296。
- 最终复测：`eval-load-after-1.log`、`eval-load-after-2.log`及各自`.tsv`／`.err`／`-summary.log`，PID43576／48408。先看第2遍`.log`即可同时看到执行阶段、owner和session_ready。
- 源码位置热点：`eval-load-hotspots-complete.log`（优化前，PID22484）、`eval-load-optimized-hotspots.log`（优化后，PID47036）。通过`parent=1846`定位本轮补给Lower，不把parent编号当永久程序身份。
- 构建：`eval-load-instrumented-build.log`、`eval-load-hotspots-build.log`、`eval-load-optimized-build.log`；各自`-time.log`记录78.162942／10.952180／10.957272秒，均exit0。初版环境变量读取的弃用警告已修，最终构建无新增警告。
- 独立本轮源码差异：`eval-load-changes.patch`，仅9个源码文件；本轮修改前快照在`eval-load-before/`，不以整个脏工作树diff冒充本批修改。反向`--check`通过，没有执行回退。
- 最终exe SHA256：`DE18AC79ED7E2B8EAD9AF18ED1EEF79BE863684C5CD59D3E2A0CABBE0672ED3B`；基线exe SHA256：`94459899728D2FCE2F1BEF07C193D6AB74D6C90BB37B03FCC18ABA534B734C4D`。

性能复测命令（仓库根目录；详细热点开关默认不设）：

```powershell
$env:DILLEN_PROFILE_EXECUTION = '1'
$env:DILLEN_PROFILE_OWNER_PROGRAM = 'dillen.supply.sources::refresh'
Remove-Item Env:DILLEN_PROFILE_SEMANTIC -ErrorAction SilentlyContinue
& Project-Dillen/build-render/shared-template-profile.ps1 -Run eval-load-repeat
```

需要源码位置诊断时另设 `$env:DILLEN_PROFILE_SEMANTIC='1'`，采用不同Run名称避免覆盖正式基准。采样器约250ms轮询，采样峰值不等于没有漏采的瞬时峰值；输出和owner遍历也有成本。本轮没有开窗、全局测试、保存重载或游戏正确性验收，未达到500MB内存目标。
