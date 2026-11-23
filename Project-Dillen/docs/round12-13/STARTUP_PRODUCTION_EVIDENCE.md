# 开局 supplies / money / fuel：初始化路径复核

日期：2026-11-20。起点：`RESOURCE_GAPS.md`；本报告补充并纠正其部分判断，不改写该文件。

范围：只读 `hoi3_code` 已有报告、反编译、汇编及当前 Dillen 声明；未启动 REA/Ghidra、未运行目标、未测试或构建。所有地址仅适用于 `hoi3/hoi3_tfh.exe`，本轮只读 SHA-256 核对结果为 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。以下是静态证据，不是运行时验收。

## 1. 交付结论与对旧缺口的纠正

1. **开局工业分配规则已找到，不再需要猜分配比例。** 国家构造时份额为零，但 `0065A2B0` 的新局分支随后覆盖它们：消费品取需求份额，其余五槽各取剩余份额的五分之一，包含租借槽。应保留 Q15 截断顺序，不把舍入余量补给某一槽。
2. **money 的工业产出不是“消费品份额 × 可用 IC”。** `00518C50` 调 `00518F00` 时实际传入 `1000` 和 `country+60C × 1000`，即基础 IC；消费品份额及效率只参与后面的资源消耗等计算。旧 `phase_05/politics.txt:18` 摘要及由它延伸的“money 缺消费品开局分配”判断须以本轮调用点汇编纠正。
3. **fuel 的原版初始边界不是简单构造零。** `004D6230` 先向库存加入部队需求相关赠予，之后才有日更新炼油。用户的“历史优先、缺失为开局毛产量 ×30”替换了这套赠予规则；查明原版边界不等于获得授权把赠予重新塞回缺省 fuel 的门禁输入。
4. 参考开局还执行世界日更新、补给暖机、月更新及小时主体。**不能通过调用这些过程取得开局毛产量**：其中有库存增减、转换、运输和其他状态写入。计算入口必须是纯读取/算术拆分。
5. 首次调查时只形成静态报告；随后用户确认燃料规则，现已增加 `startup_production.dsource/.txt` 的有界实现，见第7节。输入不齐的国家仍保留缺口，不声称三项全国开局产量已经全部就绪；实际运行验收另见游戏开发概览。

用户已定规则保持不变：历史显式库存（含显式零）优先；只对缺失库存使用已定义、完整的国家毛产量 ×30；未知继续具名保留；读档不重算。

## 2. 从构造到首次经济更新的证据链

| 阶段 | 已核对的实际行为 | 对本任务的约束 |
| --- | --- | --- |
| 国家构造 `004C8A40` | `country+5F4` 六槽依次为租借、消费品、生产、补给、增援、升级；各槽 `+8/+C=0`，效率 `+10/+14=32768/0` | 这是对象初值，不能当新局最终份额 |
| 国家适配前段 `0065B2C5` | 汇编显式压入参数 `0` 调 `004F0CC0` | 此处 `+604` 不是开启资源约束/能源转换后的日结算 IC |
| 新局专属分支 `0065B4D4` | `world+D9C != 0` 跳至 `0065B7C9`；零分支依次调 `004D59D0`、`004FFED0`、`004D6230`、`005004F0`、`004FA020` | 法律归一、OOB、国家后处理、部队统计、消费品需求有明确顺序；读档替代路径跳过本段 |
| `004D6230` | 开头再调 `004F0CC0(country,0)`；中间加入旧资源赠予；后段有科技刷新、Lua Laws、修正刷新、部长等后处理 | 不能仅因入口算过 IC，就假设后续所有修正已与该 IC 处于同一快照 |
| `0065B50A` 至 `0065B620` | 从 `004FA020` 结果计算份额，写六槽后再覆盖消费品槽 | 真正的新局分配生产者，详见第 3 节 |
| 省份适配、信息缓存、网络建立 | 依次到 `00689B20` 等补给网络过程 | 首都/省份库存与毛产量不是同一个概念 |
| `0065CB2E` | 新局分支调用世界日更新 `00682C20`；其中对有效国家调用 `004DA530` | 原引擎开局不是仅构造对象后即停止 |
| 国家日更新 `004DB434` 起 | `004F1F50` 资源产出入库 → `004FEE70` → `004F0CC0(country,1)` → `004F19F0` 炼油 → IC 槽逐个执行 | 第一次炼油读取的是先前库存及此前步骤更新的统计/IC，而非未经处理的构造零 |
| `0065CC64` | 再调 `00678AB0`；其内部有补给流转、单位扣补给、部分库存快照恢复，以及尾部 `00682C20`、`00683B50`、`00682630` | 部分恢复库存不等于整个过程无副作用，不能把暖机当 Query |

关键来源：

- `hoi3_code/_ghidra/export/decomp/004c/004c8a40.c:805`：六槽构造和顺序。
- `hoi3_code/_ghidra/export/listing/0065.asm:12458`：`0065B2C2 PUSH 0` 与 `0065B2C5 CALL 004F0CC0`。
- `hoi3_code/world_construction_2026-10-15/run_01/readable/099_adapting_history_assembly.txt:1063`：新局分支、OOB/国家后处理/需求/分配连续汇编；同段在持久导出 `listing/0065.asm:12576` 可交叉核对。
- `hoi3_code/_ghidra/export/decomp/004d/004d6230.c:127`、`:548`、`:578`、`:588`、`:690`：IC 初算、旧赠予及后处理。
- `hoi3_code/world_construction_2026-10-15/adapting_history_outer_stage.txt:88`：后续适配与新局/反序列化分支的汇编定位。
- `hoi3_code/_ghidra/export/decomp/0068/00682c20.c:84`：有效国家 `+44` 门禁及国家日更新。
- `hoi3_code/_ghidra/export/listing/004d.asm:10554`：资源/IC/炼油与槽执行顺序；`004DB4C7` 起还排除 index 0 / REB 的槽执行，不能无条件给每个定义国家套日更新产量。
- `hoi3_code/_ghidra/export/decomp/0067/00678ab0.c:224`、`:247`、`:311`：暖机内真实写入、局部恢复及日/月/小时后处理。

这条链确认的是相关初始化主干及依赖顺序，不声称穷尽所有场景/CGM/AI 后处理。不能把 `0065B620` 时点的初始份额直接称为所有后处理完成后的运行时观测值。

## 3. supplies：开局份额已闭合，需求输入不能省略

### 3.1 精确份额规则

令 `demand_milli` 为 `004FA020` 的千分制定点输出，`trunc_div` 为有符号整数除法向零截断：

```text
consumer_q15 = trunc_div(demand_milli * 32768, 1000)
other_q15    = trunc_div(32768 - consumer_q15, 5)
slots[0..5]  = other_q15
slots[1]     = consumer_q15
supplies_q15 = slots[3]
```

汇编先用 `demand_milli << 30` 除 `0x1F40000`，再用 `(0x8000-consumer_q15)<<15` 除 `0x28000`；上述式子是对应的整数表达。循环步长为 4、终值 `0x18`，因此是六槽全写，然后单独改消费品槽，不是“只把剩余给生产/补给”。证据：`099_adapting_history_assembly.txt:1077`、`:1106`、`:1130`。

份额变动回调 `vf+10` 的六种目标均是 `00ABF890`，该导出只有 `return`；故此处不存在隐藏的再分配。证据：`hoi3_code/_ghidra/export/vtables.tsv:2573`、`:2585`、`:2597`、`:2609`、`:2621`、`:2633`；`hoi3_code/_ghidra/export/decomp/00ab/00abf890.c:5`。

效率 `1.0` 在这个构造/赋值时点有直接证据，**份额零则明确被覆盖**。后续动态效率仍须使用所选产量快照的有效值，不能拿构造效率遮盖后续来源缺失。

### 3.2 需求依赖

`004FA020` 选择战争/和平需求修正（`country+DA8` 的 `+140/+148`），加 `004F9F10`，再钳制到千分制 `[10,1000]`。

和平且 `country+604 != 0` 时，附加项来自：

```text
ratio_milli      = trunc_div(active_land_subunits * 1000, allocation_phase_ic)
army_extra_milli = trunc_div(ratio_milli * 250, 1000)
neutral_factor  = clamp(trunc_div(effective_neutrality_milli * 1000, 100000), 0, 1000)
extra_milli     = trunc_div(army_extra_milli * neutral_factor, 1000)
```

战争或该 IC 为零的分支附加为零；不能把“没有读取到输入”当成进入零分支。

`005004F0` 在需求调用之前重新统计 `+108C`，涉及陆军类型判定、预备役/动员、部队归属以及借入/相关队列分支；不是简单把所有单位或所有旅计数。`allocation_phase_ic` 是这一分配时点的 `+604`，不能偷换为资源约束后新算出的 `available_ic`。现有参考路径先以 `param_2=0` 算 IC，首次日更新才以 `param_2=1` 重算。

来源：`hoi3_code/_ghidra/export/decomp/004f/004fa020.c:15`；`hoi3_code/_ghidra/export/decomp/004f/004f9f10.c:17`；`hoi3_code/_ghidra/export/decomp/0050/005004f0.c:16`；`hoi3_code/world_construction_2026-10-15/phase_07/economy_politics.txt:8`。第七轮已补第五轮的需求附加项缺口，不应继续把整个 `004F9F10` 算法列作未知。

### 3.3 毛产量与仍缺的生产者

`0051ADD0` 按顺序做 Q15 的份额 × IC、乘 `IC_TO_SUPPLIES`、乘 `1 + supplies 科技 + global_supplies`、乘槽效率。每步有截断，尾部另有异常数值分支；不能合并成一次浮点乘法后再截断。国家/省份入库、工业资源扣除在 `0051AA80` 的其他部分，不属于纯产量计算。

来源：`hoi3_code/_ghidra/export/decomp/0051/0051add0.c:16`；`hoi3_code/world_construction_2026-10-15/phase_04/economy_daily.txt:69`。

**当前缺口应缩小为数据/阶段生产者，而不是待用户决定份额：**

- 同一开局日期下的战争状态、有效中立度、按参考筛选的现役陆军子单位数、战争/和平需求修正。
- 分配时点 IC 与产量时点 IC 的明确区分及来源；另一 IC 代理应提供基础/有效/可用 IC，而非仅一个默认 decimal。
- 同期补给科技、国家修正及效率来源完整性。原料库存齐备不证明这些来源齐备。

在本轮检查的 `country/native`、`units/native`、`diplomacy/native` 的 `.dsource` 中，未检出消费品需求/有效中立度的同名显式生产者；这是有界检索结论，不排除其他通用解释入口。未把存在 OOB/修正初始化程序等同于上述统计已经完成。

## 4. money：调用点汇编纠正产量输入

### 4.1 实际传参及纯公式

`hoi3_code/_ghidra/export/listing/0051.asm:11344` 起：

```text
00518C7B  ECX = [slot+18]             国家
00518C7E  EAX = [country+60C]         基础 IC，而非 +604
00518C84  EAX *= 1000
00518C8E  写入第三个栈参数 = EAX
00518C97  写入第二个栈参数 = 1000
00518C9D  CALL 00518F00               第一个参数为槽对象
```

`00518F00` 内部（`listing/0051.asm:11547`；`decomp/0051/00518f00.c:12`）按顺序计算：

```text
input_milli = max(trunc_div(1000 * (base_ic_integer * 1000), 1000), 0)
money_milli = trunc_div(input_milli * ic_to_money_milli, 1000)
money_milli = trunc_div(money_milli * (1000 + global_money_milli), 1000)
```

该调用没有传消费品份额或效率，`00518F00` 本体也不读取它们。不能因函数挂在消费品槽下就假定它使用消费品投入。只有最前面的投入乘积被钳到非负；不得擅自在最后增加另一个 `max(0,...)` 改变定点规则。

产出调用还受槽入口接收到的 IC 参数非零门禁控制（`listing/0051.asm:11336` 起）；国家日更新传的是 `country+604 << 15`（`listing/004d.asm:10607`）。因此基础 IC 是乘法输入，可用 IC 是外层是否执行该产出分支的输入，不是同一个依赖。

第二个调用者 `004F0570` 也读 `country+60C`，但传入 `0x7530=30000` 而不是 `1000`，随后乘法律费用系数；这是法律费用路径，不能把它得到的 30 日金额再当日产量乘 30。证据：`hoi3_code/_ghidra/export/listing/004f.asm:449`。

### 4.2 基础 IC 项仍不等于全国 money 毛产量

`004F1F50` 对受控省份调用 `004A6EB0` 的资源下标 2–6，其中下标 2 是 money；不在首都网络的省份也有自身产出，只是存放位置不同，不能漏计或把运输重复计为毛产量。

- `hoi3_code/_ghidra/export/decomp/004f/004f1f50.c:76`、`:113`、`:188`：受控省份及两种网络路径。
- `hoi3_code/_ghidra/export/decomp/004a/004a6eb0.c:14`：读 `province+270+index*4`，省份 money 基数为 `+278`；非零时再读地方/全国修正。
- `hoi3_code/world_construction_2026-10-15/phase_07/economy_politics.txt:88`：省份 money 的全国表项实际是 `global_fuel`，而非 `global_money`。这是参考数据表错位，不应与工业 money 的正确 `global_money` 混淆；如改变它须单独说明规则。
- `Dillen-Game/history/provinces/source_layout.dsource:34`：当前显式产量绑定涵盖 energy/metal/rare_materials/crude_oil 等，没有 money 基数绑定。本轮未完成参考 `+278/+29C` 从构造、历史到省份适配的全部赋值核对，不能把缺绑定当成全国省份 money 已证为零。

因此：**无需再等待消费品份额来计算工业 money 项；但不能把这个分项冒充完整国家 money 后直接 ×30。** 最小剩余工作是基础 IC/外层门禁/`global_money` 快照，以及省份 money 的明确基数生产者或完整的全零证明。

## 5. fuel：原版门禁、真实先行库存与新规则缺口

`004F19F0` 的读路径是普通国家的代理首都池 `province+15C`，流亡政府用 `country+9F8`。库存布局中 `+C` 是 fuel、`+14` 是 crude_oil；非流亡与流亡不能混用池。

用千分制库存表达，正向有效 IC 为整数：

```text
if fuel_milli >= 99000000:
    refinery_fuel_milli = 0
else if fuel_milli > 365 * crude_income_milli
        and crude_milli < trunc_div(fuel_milli, 2):
    refinery_fuel_milli = 0
else:
    refining_input_milli = min(trunc_div(available_ic_integer, 2) * 1000, crude_milli)
    refinery_fuel_milli = trunc_div(refining_input_milli * (1000 + refinery_tech_milli), 1000)
    refinery_fuel_milli = trunc_div(refinery_fuel_milli * (1000 + fuel_conversion_milli), 1000)
```

这里尤其注意 **IC 先整数除以 2，再乘 1000**，不是对任意 decimal IC 直接除 2。例如参考整数 IC 为 3 时，原油上限是 1，不是 1.5。原汇编 `004F1B4F` 至 `004F1B5C` 可直接核对。没有证据允许删库存门禁或把无门禁最大炼能称为实际毛产量。

收入合计读国家偏移 `+9E8/+A78/+7A8/+85C/+8C8/+880/+910/+784`。完整生产者与日期/阶段对应关系仍须确认；现有声明给八项命名不等于八项已经有权威值。已知 fuel 且原油足够达到半燃料门槛时，可用逻辑等价的短路避免未知收入；这不解决 fuel 自身缺失的分支。

证据：`hoi3_code/_ghidra/export/decomp/004f/004f19f0.c:29`、`:37`、`:87`、`:112`；`hoi3_code/_ghidra/export/listing/004f.asm:1911`、`:1987`；第七轮 `economy_politics.txt:108`。原函数实际扣原油、记统计、向省份/首都入库，不能直接调用来填初始产量。

### 原版为何不需要用未知 fuel 反求自身

在首次 `00682C20 → 004DA530 → 004F19F0` 之前，新局已经过 `004D6230`：

- 先给 crude_oil/metal/energy/rare_materials 加基于 IC 和日期因子的旧赠予。
- 首都 money 为零时还加另一笔旧赠予；这与用户“历史显式零优先”也不相同。
- 遍历部队需求，按同一日期相关因子分别累计 supplies 与 fuel，再写入首都库存 `+164/+168`。证据：`decomp/004d/004d6230.c:548`、`:578`、`:588`。
- 随后的首轮国家日更新还先产生省份资源和执行 `004F0CC0(...,1)` 的转换，再炼油。原油门禁基准也不一定等于用户新规则刚填完的初始原油库存。

因此，**原版的门禁前状态已经是经过初始化的状态，不是“fuel 构造默认 0 就是开局规则”。** 即使某国因为真实部队需求为零而得到零，也必须由完整需求来源证明，不能由缺字段推出。

### 调查时的规则边界（随后已由用户确认，见第7节）

保持 ×30 不变时，需要为“历史 fuel 缺失”定义一个**独立于待生成 fuel 库存、带来源与阶段的炼油门禁基准**，或者明确新规则采用何种不同于参考有门禁实际产量的产量定义。现有参考静态路径只证明旧赠予先行，没有证明用户的新 ×30 规则下应选哪一个替代基准。

调查时没有选择 `fuel=0`、任意固定点或旧赠予替代，也没有把库存净收支当毛产量。用户随后明确首次不使用燃料库存门禁；`missing_fuel_gate_baseline_after_x30_policy` 已关闭，日炼油门禁继续保留。这是新规则替换后的边界问题，不是还没找到 `004F19F0` 算式。

## 6. 接入约束与剩余输入清单

以下区分集成入口与仍缺的输入；实际接线以第7节及游戏开发概览的本批结果为准：

1. 保持历史/日期、外交、科技、部队和修正来源先初始化。先确认国家适用性、来源完整状态和日期，不把组件存在、默认 0 或通用 `initialized` 当作具体经济输入已知。
2. 保持已有原料库存初始化：历史优先；其余使用已批准来源与 ×30。得到可追溯的 energy/metal/rare_materials/crude_oil 后，再由 IC 代理给出独立的基础 IC、分配阶段 IC、产量阶段可用 IC。
3. 当前启动顺序为原料库存、`supply.sources::refresh`、`capacity::initialize`、政治池、`startup_production::initialize`。money／fuel 已挂无结算产量过程；supplies 仍须取得独立分配阶段快照，不能偷换为产量阶段 IC。
4. supplies 使用第 3 节分配生产者和纯 Q15 算式；money 使用第 4 节基础 IC 分项加已证明的省份分项；fuel 只在第 5 节独立边界及所需来源齐备后计算。分项结果不得直接标为国家总量完整。
5. 总量已知后仅给**仍然缺失**的库存写 `gross_startup_production * 30`；显式零也算已有值，不得覆盖。保留输入来源、选定日期/阶段、各分项、完整性、最终缺口。
6. 现有 `resource_initialization` 会结束时标 `initialized=yes` 并为三项留下 gap record；不能简单重跑它期望重新补齐。新增后置入口已更新 money／fuel 对应记录，supplies 未完成的缺口继续保留。
7. 新过程只挂新局一次入口，带独立持久化完成状态；读档只恢复已有库存与快照，不重算。不要挂到 daily/tick/载入后通用 refresh，不调用旧 `seed_supply_newgame` 或 `refine_supply_fuel`。不以首次读取顶栏触发库存写入。

建议继续保留的具名缺口：

| 缺口 | 补齐所需最小内容 |
| --- | --- |
| `missing_startup_consumer_demand_sources` | 战争状态、有效中立度、参考筛选的现役旅数、需求修正、分配时点 IC；比例本身已经有证据，不再要求猜 |
| `missing_startup_ic_snapshot` | 基础/分配阶段/产量阶段 IC 分开，整数语义、来源及阶段明确 |
| `missing_startup_supply_modifiers` | 同期科技、global_supplies、效率及完整性证明 |
| `missing_startup_global_money_snapshot` | 同期完整 global_money；不能仅因字段不存在补零 |
| `missing_province_money_production_sources` | 省份 money 基数、修正及受控省份覆盖，或完整零产出证明 |
| `missing_refinery_income_sources_when_required` | 门禁实际需要的八项原油收入、来源及阶段 |

逆向目录保持只读；后续内容实现与集成已新增执行程序并同步包摘要。测试、构建与真实窗口结果单独记录，不将静态调查当作运行验收。

## 7. 后续有界实现交接：money 与用户已确认的首次 fuel

本节取代前文“没有执行程序”以及“fuel 边界待用户决定”的当前状态描述；前文保留为先前调查记录。本次新增 `country/native/initialization/startup_production.dsource/.txt` 与 `country/contracts/components/startup_production.dcomponent`，没有修改现有规则集、包摘要或日结算文件；未构建、未测试。

### 省份 money 的最小初始化证明

- `00494700` 构造直接将 `province+278/+29C` 置零（`decomp/0049/00494700.c:123`、`:132`）；`00496480` 重置也分别清零（`:301`、`:308`）。
- 确切可覆盖源是**省份历史 `money`**，不是国家 money 库存：`005FCED0` 的 token `0x46A` 构造 `005FF960(index=2)`（`decomp/005f/005fced0.c:310`；`listing/005f.asm:15824`）。
- `005FF9C0` 正向回放经 `00494610` 得 `province+28C`，经 `00494600` 得 `province+268`，各调 `00523C80` 写 `pool+8+2*4`，因此同时写 `+29C` 与 `+278`。逆向回放恢复保存值。证据：`listing/005f.asm:18218`、`:18244`、`:18260`；`decomp/0052/00523c80.c:8`。
- 读档的 `current_producing.money` / `max_producing.money` 也可覆盖两者（`00495880` token `0x485/0x486` → `CGoodsPool` reader `00523A90`）。不能把新局缺省零推广成读档重置规则。
- 本次有界检索：Dillen 普通省份历史 10,641 个 `.txt`，参考普通省份历史 10,652 个 `.txt`，均没有 `money` 声明；场景省份目录未检出相应声明。场景中的 USA 国家文件有 money，属于国家库存，不是反例。没有对应历史写入时，当前与最大 money 产出保留构造零；`004A6EB0` 遇基数零直接返回，不读取可选修正。省份日恢复还受 `+29C` 上限约束，不能凭正恢复速度产生正的 money 基数。
- 运行入口不盲信构造零：逐受控省要求已装载历史的 path/digest/as_of，并要求 money 历史字段状态为 missing 且无实际金额，或 applied/catalog_baseline 且金额确为零。非零基数留具体省份缺口，本次不扩展该分支的修正计算。

**已由主控在现有省份历史 `state` 映射加入：**

```text
field = { source = money component = dillen.map.base_values target = amounts member = money member_kind = decimal }
```

这会让现有历史装载器自动生成 `history.fields.money.status=missing/applied`，无需新省份组件、无需扫描器或新增运行时文件 IO。没有此映射时记录 `missing_money_history_binding_or_nonzero_base`，不会把未绑定解释成已证零。

### 可直接挂载的接口

- 新组件：`dillen.country.startup_production`，版本 1，挂到国家；持久化 `initialized/anchor/work/modifier/money/fuel`。没有外部 input receipt-only 门槛。
- 新局一次程序：`dillen.country.startup_production::initialize`，world 主体。在历史/原料库存、真实修正与战略资源来源、科技及 capacity 刷新之后调用；不挂读档或 daily。现有国家库存 money/fuel（包括显式零）无条件优先保留。
- 纯读取/计算算子：`game.country.startup_production::calculate_money(country, yes)`、`::calculate_fuel(country, yes)`。只写专属计算结果及现有 triggered 查询缓存；不写库存，不扣原油，不产生日产 receipt，不推进 tick。新局程序另将成功结果 ×30 写入仍缺失的对应库存，并更新 `resource_initialization.records` 的对应项。
- 共用 `::source_readiness(country, base_ic|available_ic)` 直接读取实际 IC 生产者：基础 IC 守卫 `daily.base_ic_known=yes`，可用 IC 守卫 `daily.capacity_known=yes`。启动序列保证先刷新来源与容量再计算产量；该算子并不独立重算任意未来日期的来源。不会读取 optional base_ic 的 null，不把字段默认零当已知。
- money 保留 `00518C50` 的可用 IC 外层门禁；可用 IC 已知为零且省份分项已证零时得零。正值分支采用 `00518F00`：基础 IC × `IC_TO_MONEY` × `(1+global_money)`，分步千分制定点截断，加已证明的零省份分项。当前已接 IC 执行模型与完整参考经济分别记录，不宣称全国 IC 来源全部完成。
- `::collect_startup_modifier(country, global_money|fuel_conversion)` 共用同一纯聚合：已登记 laws/ministers/events/difficulty 定义的可选字段未声明贡献零；战略资源用已完成的当日 `supply.strategic_values` 计数；触发修正调用现有 `game.triggered.inputs::refresh_triggered_field` 并检查 complete/时间。没有使用泛化的 `modifier_inputs.complete` 阻塞全部字段。真正缺失的已选法律/部长等来自 `modifier_inputs.missing`，战略访问缺口来自 `strategic_missing`，触发条件缺口保留原回执。

### fuel 新规则与可用来源

用户已确认：**首次 fuel = 无 fuel 库存门禁的炼油能力 ×30**，历史优先。实现不读 fuel 来算能力，不需要八项收入门禁，不借用旧赠予。money／fuel 均保留整数 `gross_milli` 到倍率计算完成，再转为引擎Decimal库存；不能先把毛产量量化到两位小数后再乘30。回执 `gross` 仅为可显示小数，精确倍率依据是 `gross_milli`。

```text
input_milli = min(floor(nonnegative_integer_available_IC / 2) * 1000,
                  floor(authoritative_crude_oil * 1000))
after_tech_milli = floor(input_milli * (1000 + technology_milli) / 1000)
fuel_milli = floor(after_tech_milli * (1000 + fuel_conversion_milli) / 1000)
startup_fuel = fuel_milli / 1000 * 30
```

- 原油显式为 decimal `0.0`：直接输出已知零，不要求 IC、科技或其他全国修正就绪；原油缺失绝不补零。权威 IC 算出的炼油输入为零时同样短路。
- 原油为正时，使用 `daily.capacity_known` 守卫的现有机制实算 available_ic；`capacity_complete` 另表明完整参考范围是否齐备。回执标注 `model_scope=dillen_current_content`，不把已有部分模型冒充完整参考模型，也不通过 `record_refinery_available_ic` 偷渡构造默认零。
- 科技用现有 `technology.scalars.refinery_efficiency`，检查初始化、目录、source_levels 与 projects.levels、真实 missing；修正用上述共用 fuel_conversion 聚合，与 supply_sources 的纯来源算式一致，不复制其日结算写入。
- 因子要求有效且不低于零；保留整数 IC 先除 2 再乘 1000 的顺序。正式库存只有初始化最后一步写 fuel，不扣 crude_oil、不写 supply.refinery_receipt/production_receipt。

此前版本在尝试结束后无条件设置 initialized；本批已纠正：只有历史保留或成功写入才完成，missing 回执允许显式重试，money/fuel 也不被外层失败标志锁死。成功库存不覆盖；新组件挂载和包摘要待主集成，八国验收结果由主代理记录。

## 8. 本批内容冻结交付（2026-11-20）

本节替代前文“supplies 没有独立 producer”和“失败初始化不可重试”的旧状态。
未改 daily.dalgorithm、ruleset、公共 package 摘要、C++ 或 Kernel；未执行测试、构建、游戏。

### 已实际接通的 producer

- 现有 `startup_production::initialize` 内逐国调用
  `game.country.startup_supplies::initialize_supplies`，不是只登记入口。
- `calculate_supplies` 实算需求基项、可证附加项、六槽 Q15、科技和全国修正、Q15 毛产量。
  不推进日期、不扣工业资源、不执行运输或任何一天结算。
- 历史 supplies 键存在（含零）保留；缺失且成功时实际写
  `stockpiles.supplies = (gross_q15 * 30) / 32768`，最后才转 Decimal；
  同步 `resource_initialization.records.supplies`。
- money/fuel 算式、历史优先、先乘30及首次 fuel 无 fuel 库存门禁保留；
  修正收集已直接调用同一 `capacity_sources::collect_modifier`。
- 新组件只保存真实计算中间值、分配和回执，无外部待填写的需求/份额/IC 输入接口。

### 需求范围和真正缺口

战争状态读既有战争关系；分配阶段读当前 `daily.ic`，
毛产量另读受库存约束的 `daily.available_ic`，不能互换。
需求修正实际收集 war/peace_consumer_goods_demand，包含原 base_values、
法律、部长、阵营、事件及可求值 triggered 等。

已闭合的附加项分支：战争、分配 IC 为零、非正 neutrality 在非负威胁下的零因子，
以及完整 OOB/归属/预备役/动员筛选得到现役陆军子单位为零。
陆军统计只数 regiment，读取其父单位预备役标志；不是数所有 force nodes。
未知 mobilized 不默认 no；外借/借入标记存在时保留缺口，不冒充借调已实现。

父单位 is_reserve 传播至 regiment 的证据：
`phase_03/oob_materialization.txt:184`。
威胁非负钳制：`_ghidra/export/decomp/004f/004f50a0.c:201` 后的下界处理。

和平、现役陆军非零且有效中立度不能证明为零，仍缺最大威胁投影。
参考在需求前调用 `004E6A70`，再从关系 +5C 计算并钳制 +A90，
然后才执行 `004D6230/005004F0/004FA020`：
`_ghidra/export/decomp/0065/0065a2b0.c:1668`、`:1732`。
构造 +A90=0 和原始 neutrality 都不能替代这一步。
这些是来源生产者缺口，不是等待用户重定比例或允许补零的规则。

需求完整后严格执行 consumer_q15=trunc(demand_milli*32768/1000)，
other_q15=trunc((32768-consumer_q15)/5)；保存全部六槽及未分配余数。
租借槽是已证分配的一槽，不代表实现租借系统。

### 毛产量与已知零

按 0051ADD0 顺序截断 share×IC、IC_TO_SUPPLIES、1+科技+global_supplies、槽效率；
负修正换算 Q15 时向零截断。效率来自已证新局阶段和现有 normal_distribution_factor。
可用 IC 确为零、或实算 supplies_q15 为零时，可独立证明零毛产量，
不让无关未知来源封锁这两个分支。其他 missing 回执不创建库存键。

原始六槽存于 `startup_supplies.allocation`，未先量化成低精度 decimal 再算库存。
本批不改 daily 的 decimal allocation 消费路径；后续日调度/生产滑块的原始 Q15
接线仍是单独事项，不属于本次新局库存生产者闭合声明。

### 重试和集成契约

`startup_supplies.initialized=yes` 只在 preserved_existing 或
computed_country_startup_production 且 supplies 库存键存在时设置。
失败保持 no；guard 同时支持修复旧版本“initialized=yes 但 supplies 仍缺”的状态。

外层 `startup_production.initialized=yes` 只在 supplies/money/fuel 三个库存键都存在时设置。
任一仍缺即允许显式重试，已存在资源继续保留，不重复赠予、不覆盖显式零；
money/fuel 不会被补给失败或外层旧标志锁死。
启动入口仍仅在新局序列中，未添加读档重算程序；同一开局快照补齐来源后可重试。

文件、两个 attach、三个 schema、四个包摘要清单见 TOPBAR_CAPACITY_CONTRACT.md 第5节。
仅完成声明结构/差异静态复核；不提前宣称主代理的八国真世界验收通过。
