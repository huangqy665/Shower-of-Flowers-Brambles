# 顶栏 IC 与开局直接依赖契约

更新：2026-11-20，本批内容补丁。替代本文件先前“仅建筑与事件参与执行”的说明。
参考样本 SHA-256：`a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`，本批已只读核对。
只做静态证据和声明结构复核；没有运行测试、构建、游戏或 Kernel 修改，不是八国验收通过声明。

## 1. 保留 API 与数值语义

保留 `game.country.capacity::refresh_capacity/constrain_capacity/initialize_capacity` 和
`dillen.country.capacity::initialize`；`capacity.txt` 不变。
每次刷新撤销 `base_ic_known/capacity_known/capacity_complete` 并重新生成 `daily.totals.capacity`。
旧数值不可绕过对应 known 标志读取。

- `base_ic_known`：所有控制省份的当前日完整地方 IC 都已产出，才发布 `base_ic`。
- `capacity_known`：本次现有内容机制的有效 IC、三种工业库存约束均实际算出。
- `capacity_complete`：保留原“完整参考范围”的含义，本批仍为 no；不能拿它封锁现有计算。
- `totals.capacity.direct_sources_complete`：地方、全国修正、科技这组直接来源是否完整；不包括租借与参考专用扣减账本。
- `totals.capacity.scope/execution_basis` 必须随读数检查。部分来源计算不是完整 HOI3 数值。

## 2. 真正进入执行式的地方来源

`supply_sources.dsource` 的现有刷新入口继续负责生产，而不是等外部填写新输入：

1. 复用 `map.damage.effective_raw.industry`、实际 `building.industry.ic`、
   省份 `static_sources/event_sources`。
2. 按控制国的真实 core 关系加入 `non_core.local_ic`，已在 static_sources 中选中的项不重复加入。
3. 当前证据完整的叛乱风险分支继续生成 `production_ic_raw/day`。
4. 新增 `production_resolved_ic_raw/day/source` 是上述真实计算的输出：完整地方结果优先；
   不完整时保留已解析地方项的计算及原 `missing.production_local_ic`，绝不伪造完整地方结果。
5. 历史记录有 path/digest，且 industry 明确标为 missing、建筑和有效损伤表均无 industry 时，
   生成“没有工业建筑”的可证零。不是把历史读取失败或未知损伤解释成零。

capacity 优先汇总全部当前日完整地方结果：
`base_ic = trunc((base_values.ic*1000 + sum(max(0, local_ic_raw)))/1000)`。
若只能汇总全部当前日 resolved 地方结果，则把该有界小计用于现有执行 IC，
但不设置 `base_ic_known`；记录 `resolved_base_ic`。
若连这组来源都未齐，保留原可执行名义建筑路径并明确标记
`nominal_buildings_resolved_modifiers`，不能把它对外冒充真实基础 IC。

## 3. 真正进入执行式的全国来源

新增 `game.country.capacity_sources::collect_modifier(string)`；
`dillen.country.capacity_sources` 只存本次计算的 work/receipt，不接受外部 complete 或数值输入。

实际汇总法律、部长、当前事件、难度、base_values、政府、阵营、war/peace、
dissent×静态系数、流亡政府、战略资源、按字段评估的 triggered、
控制省份的现有全国投影。静态条件项的系数从原 `common/static_modifiers.txt`
经独立 schema 绑定，不硬写 -0.01 或需求基值。

- 已解析定义没有该可选字段才贡献零。
- 不具备真实状态的非零条件项保留具名 missing，不写数字零。
- 战略资源按相关字段筛选；无该字段的非空目录可证明零。
  实际战略资源求值结束写 `strategic_evaluation_day`，仅该字段相关资源的缺口阻塞该字段；
  不再用所有战略资源的总缺口封锁无关产量。
- triggered 复用既有潜在条件/触发条件可求值检查；未知不是 false。
- receipt.parts 仅含已实际算出的项；receipt.total 是其小计。
  只有 missing 为空时 complete=yes，纯开局产量读取修正时仍检查此标志。
- 现有 IC 执行使用明确标记的已解析小计，不因未实现租借等大系统停止。
  缺口项没有 total/value，不能把此小计称为完整全国修正。

`technology.scalars.ic_modifier` 在 initialized、catalog_ready、等级快照一致、
真实 missing 为空时加入；不是 ic_efficiency。
先形成整数基础，再以 `1000 + global_ic_milli + technology_milli` 计算有效整数 IC，最小 1。
`daily.ic` 是实际计算结果，不再只给来源诊断而仍执行旧事件式。

## 4. 资源约束与范围

同一刷新时刻，三项库存键真实存在才执行：
`available_ic = max(0, min(ic, energy/2, metal, rare_materials*2))`。
显式零产生 known=yes 的零；缺库存不补零。此函数不扣库存。

参考 +95C/+960/+964、能源转油日账本、租借到账和扣减次序不在本批实现；
receipt 仍明确记录边界，不伪造 received_ic=0，也不把它们变成现有 IC 的总门禁。

## 5. 主代理集成清单

本批没有修改 daily.dalgorithm、ruleset、公共 package 摘要或 C++。

新增内容文件：
- `country/native/initialization/capacity_sources.dsource`、`capacity_sources.txt`
- `country/native/initialization/startup_supplies.dsource`、`startup_supplies.txt`
- `common/static_content/topbar_capacity.dsource`

新增独立 contracts：
- `country/contracts/components/capacity_sources.dcomponent`
- `country/contracts/components/startup_supplies.dcomponent`
- `common/static_contracts/static/schemas/topbar_modifier.ddefschema`

源路径以 Dillen-Game 为根。主集成将它们纳入各自现有内容/contract 包的发现与摘要，
并在既有国家挂载列表追加：

```text
attach = { source_package = dillen.country.native entity_type = dillen.country component = dillen.country.capacity_sources schema_version = 1 }
attach = { source_package = dillen.country.native entity_type = dillen.country component = dillen.country.startup_supplies schema_version = 1 }
```

刷新摘要的包：`dillen.country.native`、`dillen.country.contracts`、
`dillen.common.static_content`、`dillen.common.static_contracts`。
无需新增世界初始化程序：现有 startup_production 已直接调用
`game.country.startup_supplies::initialize_supplies`；
money/fuel 的修正收集已直接转入同一 capacity_sources producer。
独立国家入口 `dillen.country.startup_supplies::initialize` 可用于内容调用，但不应重复加入世界启动表。

启动顺序保留：
历史/科技/Modifier → 资源初值 → supply.sources::refresh → capacity::initialize
→ political_pools → startup_production::initialize。
后续需重新求值时也必须先刷新真实地方/战略来源；本批不改变 daily 调度。

## 6. 集中验收要点

CHI/GER/USA/SOV/ENG/FRA/JAP/ITA 各自的 Query 必须与本国字段对照，
同时记录 base_ic_known、capacity_known、scope、direct_sources_complete、各来源 missing。
不能因数值可读便宣称完整来源闭合，也不能把完整参考范围缺口当作所有 Query 失败。
补给验收另对照 `startup_supplies.allocation` 的六槽原始 Q15、`receipt.gross_q15`、
最终本国 stockpiles.supplies 和 resource_initialization.records.supplies。
若仍缺真实和平需求，验收应报该国的具名缺口，不填统一初值。

