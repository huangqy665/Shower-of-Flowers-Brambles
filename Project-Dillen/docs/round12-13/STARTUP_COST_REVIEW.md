# 2026-11-20 启动耗时调查（仅诊断，不实施优化）

## 结论与证据边界

当前证据不支持“同一次正常预览、选国、Play 重复构建权威世界”。`apps/game/main.cpp` 的同日期预览复用同一 Session；`ConfirmStart()` 只登记玩家，不再次调用 `InitialWorldBuilder::Build()`。现有窗口验收还比较 Session 身份、tick 与选国前后保存字节。换日期或显式重新开局会重新加载，属于另外一次请求。

慢点更符合“一次建局中反复全量复制与嵌套扫描”。这不是已经量化的耗时占比，不能将全部时间归因于某一个函数。

| 已有运行记录 | WORLD_READY | 实体数 / revision |
| --- | ---: | --- |
| `build-render/round12-13-labels-flags-ui-final4-world.log` | 364132 ms | 27052 / 394 |
| `build-render/round12-13-province-pictures-world.log` | 954832 ms | 27052 / 394 |

后一记录约 15 分 55 秒，为前者的 2.62 倍，多 590700 ms。其他记录也出现过 828406 ms，不能仅凭命名把变慢归因于新省份图片。原日志没有逐阶段时间戳，无法据此确定额外 590.7 秒是否来自解析、初始化、地图、分页或系统竞争。

`WORLD_READY` 从异步世界加载请求起计时，包含解析、冻结、初始化、地图准备及首次发布；不包含更早的菜单初始化，也不包含随后窗口自检和保存重载。不要混用这些计时口径。

## 本批外部阶段计时

`build-render/round12-13-terrain-border-timings.tsv` 对同一次1936 CHI启动每3秒读取既有阶段日志，并采样进程CPU／内存，未修改加载代码。应用报告 `WORLD_READY=381945ms`（约6分22秒），仍为27052实体、revision394；同一会话完成选国和保存重载自检。

| 阶段 | 外部观察耗时（约） |
| --- | ---: |
| technology_history → technology_refresh | 123.3秒 |
| technology_refresh → modifier_inputs | 123.5秒 |
| lifecycle → resource初始化 | 69.3秒 |
| resource初始化 → prepare_map_assets | 18.1秒 |
| prepare_map_assets → Ready | 6.0秒 |

前三段约占本次启动的83%，采样边界有约3秒误差；它们是初始化阶段而不是重复构建世界。该结果支持优先分析科技对象增长、定义扫描及事务／查询快照成本，但尚不是函数级占比。没有实施优化，不能将本次比旧954832ms快解释为优化收益，也不能以单次耗时代表稳定性能。

## 源码确认的成本

1. **逐主体初始化放大全世界复制。** `src/host/standalone_session.cpp` 对每个初始化程序、每个匹配主体分别调用 `ApplyContextProgram()`。`src/runtime/kernel_runtime.cpp` 在前置条件处发布视图；`StagedSemanticWorld` 复制 Store，`Publish()` 又将完整查询快照按值复制；`src/world/world_transaction_executor.cpp` 为事务回滚再次复制 Store，提交后发布。这里是“主体数 × 世界数据规模”，不是再次建局。
2. **定义查询重复扫描。** `src/runtime/semantic_algorithm_executor.cpp` 的 `StaticDefinitionType` 每次遍历全部静态定义再筛类型。`country/native/initialization/technology_effects.dsource`、`modifier_inputs.dsource` 将其置于国家、资源省份、部长处理内部。需要索引，但必须保留声明规定的稳定遍历顺序。
3. **增长对象逐项复制。** 科技历史初始化逐项 `object_set(levels)`；读取整个 Object、产生完整新 Object、保留中间写入命令，使累计复制随条目数呈平方增长形状。不能以丢弃 Source Map、read-own-writes 或事务预算来换速度。
4. **同一预览地图重复强制刷新。** `apps/native_map_view.hpp` 的 `Bind()` 已刷新；主线程 `apps/game/main.cpp::Publish()` 又强制刷新，复制查询快照并逐省查询。地图重复刷新不等于世界重复构建。
5. **菜单与正式世界重复解析部分显示声明。** 这是独立工作，但不是先后构建两个权威世界。冻结中的宏展开也有多次遍历与克隆，应测量后再决定缓存范围。

排除两项误判：`requireNativeSemanticBinding` 的可选第二轮绑定在当前游戏配置未启用，不能算成已发生的双重绑定；曾造成数十 GB 内存的旧资源追溯列表逐项重写已经修复，不能继续当作当前未修原因。

## 建议执行顺序（尚未实施）

| 优先级 | 方案 | 收益与风险 |
| --- | --- | --- |
| 0 | 在集中启动验收中按现有阶段输出外部时间戳、CPU 与内存；必要时再加内部性能采样 | 先分清墙钟等待、CPU 工作与内存压力，不凭旧总时长分配占比 |
| 1 | 复用不可变查询快照句柄，去掉 staging 的额外按值复制 | 高潜在收益；必须保证快照生命周期、隔离与回滚 |
| 2 | 冻结目录按 Definition 类型及稳定身份字段建立索引 | 降低嵌套扫描；结果排序、缺失语义不变 |
| 3 | 科技等增长 Object 聚合构造后写入，或提供通用结构化增量事务 | 避免平方复制；保持中间读取语义与来源追溯 |
| 4 | 利用发布版本，消除同一快照的第二次强制地图刷新 | 范围小；切换 Session、重载时仍正确失效 |
| 5 | 测量后再考虑初始化批处理、写时复制、持久化编译缓存 | 高潜在收益，但涉及顺序、预算、事件和指纹，不能无验收改造 |

本次不修改加载、调度、事务或缓存实现。地形内容接线与边界笔刷修复不作为“启动优化”计功。优化的后续验收应固定内容指纹、日期、玩家、构建配置及机器负载，比较多次启动，并复验世界字节一致性与交互回滚。
