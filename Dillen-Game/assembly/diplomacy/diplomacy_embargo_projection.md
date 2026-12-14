# B2：读取禁运传播量

这是 `ProjectEmbargoThreat` 的**结算前**投影，不是推断能否禁运、模拟提交或读取旧账。两个资产均为已有的 `gui_query_binding`；每次投影求值只做一次 FIFO，不按观察国重跑，也不假设跨发布缓存。

| Query | 输入 | 成功值 |
|---|---|---|
| `diplomacy.embargo.snapshot` | `subject=entity`，`subject_type=dillen.country`，发布主体别名 `selected` | 一个投料 Object；禁运调用链把 **recipient** 当作 feared，不用玩家的首都。 |
| `diplomacy.embargo.spread_milli` | `subject=world`、无角色，唯一 `context_input` 是 Object `snapshot`；`content.input.data=diplomacy.embargo.snapshot` | 一个 `Object<TAG,Integer>`，即有符号千分值。排除 feared，其余国家各一项，包含真实的零。 |

二者都用 `result=expression cardinality=zero_or_one missing=empty`。读取整表用 `GuiQueryPublisher::FindValue("diplomacy.embargo.spread_milli", std::nullopt, "")`，读取单国把最后一个参数换成原样 TAG，例如 `"BBB"`。这是 typed value，不是 GUI 文本。也可在下游 Query 用 `data=diplomacy.embargo.spread_milli` 绑定 Object。没有外部世界命令、写回、时钟或余额依赖；也不代替 on/off 的权威重验。

## 生产者实际依赖

- 使用唯一 `dillen.country.capital_region`、非流亡、该国的 `dillen.country.controls_region` 以及 `dillen.diplomacy.threat_origin.seat == dillen.map.geography.source_id > 0`。座席依赖既有开局及控制/首都变更维护；缺证据不任选一个省。
- 从 `dillen.diplomacy.walk_geometry` 的定义 `dillen.diplomacy.threat_geometry.nodes` 原样取包。分区遍历全部 `dillen.country` 的 `identity.source_tag` 和**控制**关系；另列实际存在且无控制边的省，不把未覆盖的节点填成无人。静态逐行核对当前原生包：含哨兵 14,188 个节点、83,702 个有序邻接项，步长均在 1..4；未用排序后的边或地图距离代替。
- 直接消费两个冻结 Context Program 的三个谓词：`dillen.diplomacy.threat::profile` 的 `impact`、`resistance`（含来源历史/任职证据），以及 `dillen.diplomacy.faction::country` 的 `unaffiliated`（含已知不在阵营的证据）。不把 `embargo.ready` 当结果：它还校验非零项的既有 `felt_milli`，与纯投影不同。
- 与 native `sample_ready/settle_sample` 一致：impact 读国家元首、政府首脑、外交部长、安全部长，resistance 仅读前两席。由 `dillen.source.static_profile.definition` → `dillen.person.minister_definition` → `dillen.minister_type.definition` 的 `threat_impact/threat_resistance` 逐席转 milli。阵营来自 `in_faction`、`faction.identity.identifier` 与 `dillen.ideology_group.definition.faction.tag`；无阵营观察国按 `political_values.alignment` 到各组 `position` 的定点距离选组，平手次序 fascism、democracy、communism。最后的 weight 用**所选组与 feared** 的距离，不是观察国到 feared 的距离。没有唯一可用因子的观察国保留在分区中，不伪造 rate。

## 投料与失败合同

| `snapshot` 字段 | 类型及含义 |
|---|---|
| `graph` | Integer List，按节点编号连写 `[step, degree, neighbour…]`；完整保留邻接次序。节点 0 为原生哨兵；从旧零基数组造测试包时插入 `[1,0]`，真实节点、首都、边和分区索引统一加一。step 是**目的省**的 span 档（阈值 30/60/90）。 |
| `start`、`exclude` | 真实首都节点 Integer、feared 的 String TAG。所有 TAG 非空、不是 `"---"`、不重名；exclude 必须存在。 |
| `impact_milli`、`has_faction_group` | Integer ∈ [−1,000,000, 1,000,000]、Boolean；显式 false 有效，缺值无效。 |
| `unassigned`、`partitions` | 前者为明确无人控制的节点 List（不放 0），后者为 `{key: TAG, nodes: Integer List, rates: Object List}` 的 List。只有首次遇到、余量为正的非 feared 控制者才需要唯一有效 rate：`resistance_milli` ∈ [−1,000,000, 1,000,000]，`alignment_factor_milli` ∈ [−1, 1,000,000]。缺 rate 不是零抵抗。 |

实际算子是 `fifo_partition_fold(graph, parameters)`：`start/exclude/unassigned/partitions`、`sentinel=0`、`limit=99999`、`loss=130`、`divisor=1000`。传入的 `budget` 是 `whole=(1000+impact_milli)/(has_faction_group?1:2)`，`minimum=whole*50/1000`，rate 转为 `{pass:1000-resistance_milli, weight:alignment_factor_milli}`。两次定点除法均向零截断。入队看抵抗后的余量，不看最终 change；严格更短的路径可以重新入队，但不覆盖已标记国家的首次结果。整表各项通过 ±1,000,000,000 检查后才可读。

- **Ok**：恰一项 Object；只有 feared 时，成功值是一个空 Object，而非零项结果。
- **Empty**：例如首都/阵营/影响证据缺失、非法 TAG、所需 rate 缺失或越界、控制覆盖不全、结果超界；无部分表。
- **Fault / BudgetExceeded**：坏包、冲突控制权、错误值类型是 Query 级故障；真实指令预算耗尽单独报告。两者均无表、无写入，下次可用更正输入或新预算重试。距离初值 99999 **不是** 指令上限；解析图、分区覆盖、每次出队及扫描的邻边都经运行时 `ConsumeWork`。
- **ABI 边界**：输入是原生打包几何，不是可空的原始省数组。`FifoPartitionFold` 会先验整包；未达省的坏边也报 Fault，而旧 helper 只访问出队省的邻表。缺邻表不能编码为合法的零邻边；裸调用者须提供由有效 span 转出的 1..4，通用 fold 本身只要求正步长。若需要对任意未打包、带缺值的省表逐次重现旧错误时机，需另议通用遍历合同；这里未修改引擎，也不宣称这种输入等价。

## 给统一验收的完整数据

`Project-Dillen/tests/assembly_embargo_cases.hpp` 是测试夹具，不编入游戏；每项都构造完整的 `MechanismValue::Object inputs`（含外层 `"snapshot"`）、预算、精确状态和完整预期 Object 或 `nullopt`。只有数据构造器，没有另一份传播实现。例如最小正反例的实际输入分别为：

```json
{"snapshot":{"graph":[1,0,1,1,2,1,0],"start":1,"exclude":"AAA","impact_milli":0,"has_faction_group":true,"unassigned":[],"partitions":[{"key":"AAA","nodes":[1],"rates":[]},{"key":"BBB","nodes":[2],"rates":[{"resistance_milli":0,"alignment_factor_milli":1000}]}]}}
```

预期 `Ok`，恰一项 `{"BBB":870}`。下面同一节点有控制者但无 rate：

```json
{"snapshot":{"graph":[1,0,1,1,2,1,0],"start":1,"exclude":"AAA","impact_milli":0,"has_faction_group":true,"unassigned":[],"partitions":[{"key":"AAA","nodes":[1],"rates":[]},{"key":"BBB","nodes":[2],"rates":[]}]}}
```

预期 `Empty`，`items.empty()`；不是 `{"BBB":0}`。

以下片段用于临时 C++ probe。传实际解析的 `diplomacy_embargo_projection.dasset` 的 `asset`、冻结 `catalog` 和对应的只读 `world`；使用项目的 `query_evaluator.hpp`、`algorithm_execution_budget.hpp` 和标准头 `<algorithm>`、`<cstdint>`、`<initializer_list>`、`<optional>`、`<stdexcept>`、`<string>`、`<utility>`、`<vector>`。不需要伪造 selected 或加载大地图来测这个纯 Query。

```cpp
const auto declared = std::find_if(asset.queries.begin(), asset.queries.end(), [](const auto& query) {
    return query.name == "diplomacy.embargo.spread_milli";
});
if (declared == asset.queries.end()) throw std::runtime_error("spread_milli not declared");
dillen::kernel::CompiledQueryBinding compiled;
std::string message;
if (!dillen::kernel::CompileQueryBinding(declared->binding, catalog, compiled, message))
    throw std::runtime_error(message);
const auto cases = dillen::tests::AssemblyEmbargoCases();
for (const auto& sample : cases) {
    dillen::kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = sample.instructionBudget;
    dillen::runtime::AlgorithmExecutionBudget budget(policy);
    const auto result = dillen::runtime::EvaluateQueryBinding(compiled, world, catalog,
        {dillen::kernel::QuerySubjectKind::World, 0}, budget, {}, &sample.inputs);
    const bool matches = sample.spread
        ? result.items.size() == 1 && result.items.front().value == dillen::kernel::MechanismValue(*sample.spread)
        : result.items.empty();
    if (result.status != sample.status || !matches)
        throw std::runtime_error(std::string(sample.name) + ": " + result.message);
}
```

重点观察 `fifo` / `ordered_neighbours`：图、国家、rate 均相同，**仅交换首都的两条边**，CCC 从 110 变 240；`first_mark_blocks_then_shorter_path_reopens` 则检验首次抵抗截断后，较短路仍能穿过已标记国家。除纯 Query 之外，建议在既有已初始化世界以选定接收国发布一次，核对 typed DAG、成功后失去有效首都时旧表消失，以及投影前后世界 revision 与 `felt_milli` 均不变。
