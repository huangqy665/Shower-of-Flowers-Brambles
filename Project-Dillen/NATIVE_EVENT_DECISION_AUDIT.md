# Native Event/Decision semantic audit

> 历史语义审计。以下数量和路径仅适用于各批次，当前装载范围见[事件](../Dillen-Game/assembly/game.dsession#L173)和[决议](../Dillen-Game/assembly/game.dsession#L184)。事件、决议各按 `**/*.txt` 选源。静态候选数、运行时声明数、可执行效果数不可混用，见[接入进度记录表](../Project-Dillen游戏原生内容接入进度记录表.md#L276)。

## 接线增量（2026-10-16，源码完成，未构建验收）

- 用户确认恢复接线：Decision 的 potential 控制可见，allow 控制可用，提交前必须同时重验；显式空根块为 true，缺少字段仍报错。规则由布局的两条 commit_predicate 和 empty_predicate_true 声明，Kernel 不按旧字段名判断。Event 的空 trigger 与显式调用特例保持不变；未知字段和空嵌套逻辑块不因此放行。
- 通用 Decision 布局用 `operators_from = game.events` 复用 Event 已声明操作符。导入保留原声明 Source Map；跨文件先收集全部布局，缺源、环与同角色族重名严格拒绝。没有新增解析栈、业务 opcode 或隐式覆盖顺序；尚未声明的具名／集合 Scope 和业务操作仍是缺口。
- 原生世界配置已挂载既有旗标 Event `20990001` 与 `NewCoreNativeEffectProbe.txt` 中三条 Decision，Root 显式选择这些程序。Decision 专用布局复用 Event 的 global_flags 声明。它们是**既有验收样本，不是全部正式玩法事件**；本批不按文件扫描批量开启其余交互。
- 原生内容新增 `dillen.world.initial_state` 实体，flags 初始为空，复用普通 Component／存档通路。调用者必须显式提供 `world` 角色，不在 Kernel 内寻找单例、不自动启用 Decision 的测试旗标、不复制夹具中的 dissent／政府等初值。
- 无图形原生世界入口新增 `world` 查询；通用 CLI 提供 `context check`、`context predicate`、`context invoke`，按冻结程序名、主体实体 ID 和显式角色调用。`predicate potential/allow` 可独立查询，`invoke` 仍重验两者。已有图形 Event 测试仍是独立夹具，未改 GUI 布局，也不宣称 Decision 界面已接入真实世界。
- 已在现有回归中编写导入错误、双条件重验、缺角色／未定义操作拒绝、旗标读写和保存重载用例，真实世界启动用例增加五个 Context Program 的登记检查；**没有运行任何构建、探针、测试或窗口**。只按既有摘要算法更新所改包的声明摘要；旧 11/11 不覆盖本批。既有 native_semantic_binding 的旧树形断言仍未修复。

在下一次获准构建后，可先用 `country CHI` 与 `world` 查询取得实体 ID，再调用：

```text
context invoke dillen.events::20990001 <国家实体ID> acknowledge world=<世界实体ID>
context predicate dillen.decisions::new_core_native_decision_direct_probe <国家实体ID> potential world=<世界实体ID>
context predicate dillen.decisions::new_core_native_decision_direct_probe <国家实体ID> allow world=<世界实体ID>
context invoke dillen.decisions::new_core_native_decision_direct_probe <国家实体ID> - world=<世界实体ID>
```

正式世界没有该 Decision 的 enable 旗标时，potential 为假、allow 可为真，但 invoke 必须拒绝；不会为演示成功而写入假初值。新的实体与程序改变 Catalog 指纹，旧内容版本存档不承诺可直接加载，不绕过校验。下一步仍按真实交互需求逐批补绑定，不扩展军事机制或将缺失值当零。

## 收尾核对（2026-10-16，接线实施前，仅源码与既有结果）

结论：**已有原生语料和权威初始状态足以恢复有边界的 Event/Decision 接线；尚不能直接执行全部原生交互。** 不需要先补齐单位类型、装备、战斗、补给等领域。本轮未运行下述 inventory、测试或窗口，未重新统计全量可绑定数量；后文 2026-10-12 的数字仅作历史快照。

### 世界数据与交互接线分层

| 范围 | 当前源码状态 | 接线边界 |
| --- | --- | --- |
| 国家／省份身份、active、所有／控制／核心、首都 | 同一原生世界已初始化；关系不混用 | Event 已声明身份、所有／控制／核心及 controller 等条件；首都、动态具名及集合 Scope 仍需声明与实现 |
| 建筑与显式基本数值 | 省份建筑缺失等级为 0；省份基础值与国家存量分开，缺失数值不补零 | Event 已声明 land_fort；其余资源／建筑读写未因世界有数据就自动成为可执行操作 |
| 人物与任职 | 部长资料与十类任职关系已装配；缺身份显式报告 | Event 的 head_of_state/head_of_government 已沿任职关系比较 source_id，不再缺整个身份／任职底座 |
| 国家／省份旗标 | 历史 set/clr 写入实体上的同一 flags 容器 | Event 已声明条件及部分写入；不建立交互私有副本 |
| dissent、government、ai、faction、变量及全局旗标 | 有部分 Schema／操作符声明，不等于原生世界已有对应状态、容器或 world 角色 | 按所选交互补实际初始化／角色提供；不可采用 Event 夹具中的初值冒充历史 |
| 日期条件 | 启动日期选择历史、初始化来源保存 as_of | 尚未提供交互可读的当前日期绑定；不能把 Runtime tick 或来源日期当成已经实现的游戏日历 |
| Modifier、战争、单位统计及政治运行机制 | 相关状态／业务接线未完整建立 | 查询语义已有用户定义的部分按定义实现；未定义行为继续拒绝，不从参考引擎补规则 |

### 尚未闭合的三个接入点

1. **真实会话挂载**：`apps/native_world_session.hpp` 没有 events/decisions 来源；`country/native/rulesets/native_world.druleset` 仅选择 lifecycle 初始化 Context Program。现有 `tests/native_event_session_probe.cpp` 使用 `sample.event.root` 及独立夹具，主体 dissent=10、government、ai 和 world 实体均为测试输入；它验证通用执行器，不是历史世界与交互已合流的证据。
2. **可执行登记**：通用 Event 布局尚无 namespace、commit_predicate 及显式调用特例配置；专用 fleet/global_flags 布局已经具备相应声明。option_id 要求不等于全部原文已补齐身份。`BuildNativeContextProgram` 严格要求身份、主体和提交条件，不能把 CST 已解析当作完成登记，也不能默认无 trigger 全部可执行。
3. **Decision 操作符与共享规则**：Decision 布局目前只分类 potential/allow/effect 与逻辑树，没有叶条件／Effect 操作符及可执行登记声明；Event 的声明不会自动供 Decision 使用。应复用同一声明式绑定／Semantic IR，不另造解析栈；提交条件仍须由内容显式选择，不按字段旧名称猜测。

国家标识、省份 ID、地区与 owned/neighbor 集合、人物和 Modifier 查询的用户规则以根目录 `Trigger字段待定义清单.md` 及后续确认优先；其中多项已经定义，**不得继续称为等待用户定义**。地区必须使用完整定义，不能拿地图边界过滤结果代替 Trigger 集合。

建议下一步只选择已具备状态、语义明确的完整交互接入原生世界，核对 Trigger → 主体／选项 Effect → 当前世界查询 → 保存重载。遇到未声明业务拒绝整段执行，不删条件、不空操作放行；如果涉及所有权／控制权等变更，还须维护对应不变量，现有启动 active 分类不等于已支持运行期存续更新。本轮只核对，不实施接线。

### 已有证据的限制

上一批 `build-world-acceptance/commander-final-acceptance.log` 为 11/11 定向通过，包含真实 1936.1.1 启动、保存重载及独立 Event Session；不代表两者已在同一会话执行，更不是全仓绿色。既有 `native_semantic_binding_probe` 的旧树形断言失败尚未修复，该项不在这 11 项内。本轮未重跑。世界缺口见 `NATIVE_WORLD_CONTENT_GAPS.md`，本次记录见工程 debug 备忘录 §4.47。

## 盘点工具（按用户安排运行）

Run `Project-Dillen/build-render/tests/Debug/native_corpus_inventory.exe`
from the repository root. Add `--all` for every observed key/shape pair. The
inventory is read-only and uses the same `.dsource` layouts, file catalog and
structured-text parser as the standalone session. Its tab-separated output
contains occurrence counts, declaration counts and one `path:line` example.
Nested Effect/choice entries are **syntactic observations**, not asserted
operators: a block may contain metadata, a dynamic Scope selector or fields
of a structured argument.

`--binding-prefix game.events --data-field picture` inventories the actual
scalar picture values directly from the same CST, including counts and source
locations. It is an authoring audit, not runtime filename-based resource binding.

## Trigger glossary integration (2026-10-12, historical snapshot)

本节记录当时的接线与待确认项，不是当前缺口清单。后续用户已在根目录清单中定义旗标、变量、人物、建筑、具名／集合 Scope 等；当前状态以上方核对和根目录清单为准。

根目录 `条件类词条.txt` 是用户指定的 Dillen 条件语义参考，不再通过原引擎行为
推定规则。词条给出的“等于或超越”解释为包含下界的阈值，不能一律解释为相等。
存在冲突、不确定描述或未收录条件时先询问，不能以默认值或相似拼写补齐。

目前接入十项原生叶条件，新增状态 Schema 均由内容声明，不提供猜测初值：

| 原生条件 | 唯一状态来源 | 解释 |
| --- | --- | --- |
| `tag` | 当前 Scope 的 `dillen.country.identity.source_tag` | 与国家标识相等；不固定读事件主体或玩家 |
| `province_id` | 当前 Scope 的 `dillen.map.geography.source_id` | 与省份标识相等 |
| `is_core` | 当前国家的 outgoing `dillen.country.core_on_region` | 是否存在指定 source_id 的核心省份 |
| `controlled_by` | 当前省份的 incoming `dillen.country.controls_region` | 是否存在指定 source_tag 的控制国家 |
| `owned_by` | 当前省份的 incoming `dillen.country.owns_region` | 是否存在指定 source_tag 的所有国家 |
| `owns` | 当前国家的 outgoing `dillen.country.owns_region` | 指定省份的领土所有权，不是核心主权 |
| `controls` | 当前国家的 outgoing `dillen.country.controls_region` | 是否控制指定省份 |
| `faction` | outgoing `dillen.country.in_faction` → `dillen.faction.identity.identifier` | 是否属于指定阵营；不另存阵营归属副本 |
| `government` | `dillen.country.government.identifier` | 当前政府类型标识相等，无默认政府 |
| `ai` | `dillen.country.control.ai` | 当前国家是否由 AI 控制，无默认 yes/no |

### 已确认的上下文规则

原生 Event `.txt` 中没有 `ROOT` 字段。调用上下文的 `subject` 是事件主体，不能
因此向原文添加 ROOT 关键字，或把旧备忘录的内部称呼当作文本规范。
`FROM` 块绑定显式 `action_source`，`THIS` 块绑定显式 `action_recipient`；二者表示
行为来源／受体，征服只是其中一种场景。受体可以不同于事件主体，不能改用当前
嵌套 Scope、玩家或主体作隐式兜底。块式 Predicate/Effect Scope 均已有声明；
进入／退出嵌套块不改变角色绑定，普通字段仍读取当前 Scope。

当前原生布局把这两个行为角色声明为国家 Entity，`zero_or_one`、`missing = missing`。
这是可改写的模板约束，不是 Kernel 固定类型；未访问的角色不凭空生成主体。
缺少角色保留 Missing，NOT 不将 Missing 当 false 翻转；错类型或超出基数为 Fault。
显式空集合与缺失仍区别处理。未来非国家行为须修改其内容声明，而不是加领域 opcode。

Trigger 的 `controller` 从当前省份沿 controls_region 的 incoming 关系进入控制国家，
不以所有国家替代，FROM/THIS 不随之改变；布局显式使用 Exists，空控制集合为 NoMatch。
错误实体类型不能以空集合掩盖：通用 Resolver 现在检查遍历方向所要求的起点端类型，
country Scope 调用 province controller 等错误带原生 Source Map 拒绝。没有新增游戏
Kernel opcode；仅补通用关系类型检查及块式关系步骤的来源位置。

这些 Scope 声明不等于已经支持 `coup_by = FROM`、`alliance_with = this`、
`relation = { who = FROM ... }` 的完整业务或标量 Reference 参数。未定义操作继续拒绝，
不将 FROM/THIS 的标量引用偷换成普通国家标识字符串。

声明位于 `Dillen-Game/events/source_layout.dsource`。关系条件通过通用
`operation = related_field` 下降为已有 Exists/Relation/Compare IR，不复制领土或
控制状态，也不添加游戏 Kernel opcode。相等匹配用固定 `compare = eq`；关系整体
不存在的判断用外层 NOT，而不是“存在另一个标识不同的关系端点”。
`assignment_compare` 则允许声明式地令 `=` 表示 `>=`，同时保留显式比较符号。
新增 government/control/faction identity 是必要的原生状态合同，不提供正式游戏初值、
历史初始化或政治／外交机制更新规则。沿已有批准规则，通用 Event 布局也接入了
`dissent` Effect 增量；它不意味着 Trigger 的 dissent 阈值已经获准或全部业务能执行。

词条与实际 Event 的逐项对照见 `debug/native_event_trigger_glossary_20261012.tsv`：
实际 143 个词项/形态中 **30** 项在词条里有定义，包含复合 Scope；不是 30 项都已接线。
保留词条来源行、语义原文、Event 来源、频次、声明状态及后续用户确认规则；owns
的原词条核心表述保留作为原文证据，但后续用户确认的领土所有权规则优先。
`exists` 来自词条的明确
示例拼写，不能因此自动给标题拼写 `exist` 登记别名。

最近一次字段审查为 Trigger **184/910**，严格选项 **3/1895**，独立 Effect 正文
**148/1895**（仍含 133 条空正文）；不是同数量的完整可执行 Event，也不是全量回归。
这是用户要求停止自主探针前已获得的结果。未声明条件、选择身份、领域状态、登记
及世界求值仍分阶段验收；嵌套未知 Scope/条件继续让整块拒绝，不保留半个可执行条件。
此前 5/910 是第一批身份条件接线的阶段快照，不再作为最新结果。

### 当时待用户确认（历史记录，勿作为当前询问清单）

- 剩余 20 个未收录标量条件：`has_country_flag`、
  `last_battle_loser_losses`、`last_battle_winner_losses`、
  `has_province_flag`、`dissent`、`ideology`、`alliance_with`、
  `biological_warfare_agent`、`chemical_warfare_agents`、`has_country_modifier`、
  `head_of_state`、`ideology_group`、`head_of_government`、`is_threatend`、`land_fort`、
  `conscription_law`、`energy`、`has_wargoal`、`press_laws`、`rocket_interceptor_tech`。
- 未收录的复合 `check_variable`；其 `which/value` 是参数，不是两个条件。
- 具名国家、地区、数字或党派块仍需
  明确的通用选择器声明，不能因其名称像身份就悄悄进入另一个主体。
- 词条自身的 `manpower_percentage`、`max_manpower`、`max_manpower_greater_than` 含
  不确定说明，暂不作为已确认规则；`total_offensives` 示例拼写冲突不自动修正。

`has_global_flag` 虽未列于这份词条，已有用户确认的 Object 成员查询及显式 world
角色规则；这是普遍接线缺口，不再算未知业务规则。`dissent` 的 Effect 增量规则
不自动决定原生 Trigger `=` 的比较规则；专用测试声明也不成为全游戏隐含契约。
词条已给出的其他条件仍需权威 Schema/关系、参数选择器及状态初始化，不能为统计
派生量另造一批重复真相的布尔/计数字段或伪造世界时钟。

用户现已明确：**探针验证时机由用户决定，不再每个业务分支自行运行**。本轮已有
现存 Native Event Session 的世界条件／角色／事务测试结果；其余集中回归尚未执行，
不能沿用前轮 9/9 宣称当前全量绿色。未改 GUI 布局、原生 Event 正文、根目录词条或
地图。后面的初审表是**接入词条之前的快照**。

## Event Trigger/Effect initial audit (2026-10-12, before glossary integration)

本轮仅审查原生 **Event**，不将结果扩展为 Decision、AI Policy 或其他机制已经完成。
没有修改游戏文本、GUI、Kernel 或 Runtime，没有根据原引擎行为猜测 Dillen 规则。

可复现命令：

```powershell
cmake --build Project-Dillen/build-render --config Debug --target native_corpus_inventory --parallel 8
& Project-Dillen/build-render/tests/Debug/native_corpus_inventory.exe --all --semantic-fields --binding-prefix game.events
```

逐块结果及诊断保存于 `build-render/native_event_semantic_inventory.tsv`。
完整词项/形态汇总见 `debug/native_event_semantics_20261012.tsv`：**741** 行，
其中 Trigger **143** 行、Effect **598** 行，每行保留频次、根级/嵌套位置、
声明覆盖与来源。非 ASCII 键以 `hex:` 保留原始字节，不转写源文件。

### 结论：Trigger 尚不能全部成为可执行条件

| 层次 | 实测结果 | 含义 |
| --- | ---: | --- |
| Event 文档 | 106 | 包含三个专用已登记事件所在文档 |
| 完整结构文档 | 101 | 另 5 份只能 token-only 恢复，不参与语义统计 |
| 索引交互定义 | 1,257 | 不是已登记或唯一身份的程序数量 |
| 实际 Trigger 块 | 910 | 其余 347 条定义没有 Trigger |
| Trigger 字段语义绑定通过 | **0 / 910** | 没有进入 Schema 解析或世界求值阶段 |
| Trigger 词项/形态 | 143 / 5,558 次 | 含 Scope 及复合参数成员，不是 143 个谓词函数 |
| 严格选项字段绑定通过 | **3 / 1,895** | 其余选项缺少声明要求的独立 `option_id` |
| 独立 Effect 正文绑定通过 | **136 / 1,895** | 133 条剔除元数据后为空，另 3 条使用已确认操作 |

审查复用真实 `BindNativeSourceDocument`。逐字段检查隔离其他字段和登记要求；
Effect 正文检查在临时 CST 副本中剔除布局明确声明的选项元数据，再走同一绑定器。
这不为原文补身份、不绕过正式登记，不修改真实选项；**字段绑定通过不等于
Schema 解析通过、可执行登记或 Trigger 在世界中成立**。133 条空正文尤其不能作为
“133 条业务已经实现”的证据。

AND/OR/NOT、嵌套结构、比较符号和声明驱动的 Scope 框架已经存在，五项相关通用
探针通过。但 `game.events` 通用布局没有谓词/Scope 运算符声明；专用 fleet/global-flags
文件中的 `dissent`、`has_global_flag` 声明不会隐式作用于其他文档，且这三个已登记
原生事件本来就是显式调用、没有 Trigger。因此 GUI 正常和已有三条事件可执行，
都不证明 910 个条件块已经完成。

高频未绑定条件包括 `tag` 1,143 次、`province_id` 630、`controls` 490、`war_with` 402、
`FROM` 块 330、`faction` 212、`controller` 块 202、`has_country_flag` 200、
`has_global_flag` 184、`government` 156、`year` 134、`exists` 97、`date` 79。
这些数字也含嵌套观察，不能直接当成独立条件条数。

真实 Event 1000060 在 `events/SF_Japan_Massacring.txt:39` 的 `tag = JAP`、
`war_with`、`has_global_flag`、`CHI` Scope、`year` 均严格报告未声明。
测试程序提取正向 ROOT tag 只用于默认测试主体/玩家，**不是执行这个 Trigger**。

通用绑定仍存在两个可由代码确认的边界，不能仅靠给关键词添加空声明解决：

- Native 运算符参数目前只接受 String/Boolean/Integer/Decimal；Kernel/IR 的
  Reference、Enum、Object/List 能力没有因此自动贯通为原生运算符参数。
- 谓词 Scope 要求块，普通谓词使用标量参数；例如
  `check_variable = { which = ... value = ... }` 的复合参数，以及带标量目标的
  关系查询，都需要通用的声明式参数/表达式绑定。不能把其中 `which/value` 误认作
  两个游戏谓词，也不能为每个业务词增加 Kernel opcode。

`year/date` 的比较规则、各状态初值/缺失语义、来源角色和实际 Schema 仍须内容契约
明确；不能把原文的赋值号一律猜成业务上的相等或阈值判断。5 份损坏文件继续保留
原位置诊断，未自动修正文法或补默认条件。

### Effect：未知规则与未接线分开统计

完整非选项元数据观察为 **598** 个键/形态、**9,865** 次出现；只有 **3** 次操作
在所在文档拥有声明（400/401 的 `dissent`、20990001 的 `set_global_flag`）。
这里仍含结构化参数与 Scope，绝不是 598 个业务 opcode。

根级有 **501** 个键/形态：243 个纯数字块键、77 个与现有国家身份表字面匹配的块键、
129 个其他具名块、52 个标量字段。数字块和身份匹配都只是引用候选，不代表 Scope
已经完成。129 个具名块混合区域、上下文、控制结构与复合操作，也不全部算业务操作。

52 个根级标量字段中，`dissent`、`set_global_flag`、`clr_global_flag` 已有确认契约，
但没有普遍接入。其余 **49** 个根级标量业务字段尚无确认规则，按观察名称列出：

- 旗标：`set_country_flag`、`set_province_flag`、`clr_province_flag`、`cir_global_flag`。
- 状态/资源：`national_unity`、`neutrality`、`manpower`、`energy`、`metal`、
  `rare_materials`、`crude_oil`、`supplies`、`money`。
- 政治/任职：`government`、`capital`、`head_of_state`、`head_of_government`、
  `foreign_minister`、`armament_minister`、`minister_of_security`、`minister_of_intelligence`、
  `chief_of_staff`、`chief_of_army`、`chief_of_navy`、`chief_of_air`、
  `remove_minister`、`organisation`、`popularity`、`coup_by`、`form_government_in_exile`。
- 外交/战争：`create_alliance`、`leave_alliance`、`join_faction`、`leave_faction`、
  `military_access`、`non_aggression_pact`、`end_non_aggression_pact`、`end_war`、
  `create_vassal`、`release_vassal`、`release`、`inherit`、`surrender_inherit`。
- 地理/军事/修饰：`add_core`、`remove_brigade`、`kill_leader`、`load_oob`、
  `remove_country_modifier`。
- 调用：`country_event`。

还有仅在嵌套位置出现、不能漏掉的 `remove_core`、`province_event`、`fuel`、
`set_variable`、`change_variable` 等；复合块包括 `add_country_modifier`、
`add_province_modifier`、`relation`、`threat`、`war`。完整清单保留这些位置，不只看根级。

部分高频观察（根级与嵌套合计）：

| 未确认字段/复合操作 | 次数 | 需要明确的规则，不作默认解释 |
| --- | ---: | --- |
| `add_country_modifier` | 1,159 | 修饰定义、叠加/替换、作用主体、期限单位 |
| `remove_brigade` | 313 | 实体身份、删除范围和关联生命周期 |
| `country_event` | 297 | 目标/来源、调用时机、排队与事务边界 |
| `add_core` / `remove_core` | 285 / 123 | 类型化目标、方向、幂等和关系更新 |
| `relation` | 220 | 目标、方向、加减或赋值、值域 |
| `set_country_flag` | 201 | 主体、生命周期、集合规则 |
| `national_unity` | 84 | 初值、加减或赋值、上下限 |
| `load_oob` | 72 | 文档、实体建构与初始化范围 |
| `war` | 70 | 参与者、目标及状态改变规则 |
| `change_variable` / `set_variable` | 5 / 1 | 变量类型、所属主体、缺失策略与运算 |

`cir_global_flag` 出现 9 次，仍为独立未定义拼写；不自动纠正或等价到
`clr_global_flag`。`name/duration` 各 1,171 次是嵌套参数观察，选项显示 `name` 与
`ai_chance` 已从 Effect 正文排除；`which/value` 同样不能虚增为业务操作。
`THIS/FROM/any_country/any_owned`、国家/地区/数字键须独立处理 Scope/控制声明。

下一步应先提供明确的 Dillen 状态/关系/参数契约和相应通用绑定，再接谓词与操作；
不能借原引擎探针确认 Dillen 的新机制，也不通过空操作、默认 true/false、隐式状态
或相似拼写回退抬高覆盖率。此轮仅加入审查工具选项及报告，原有 inventory 输出
逐行保持一致，空筛选仍失败；五项通用语义/CST 探针通过。

## Current coverage

| Binding | Documents | Token-only recovery | Indexed interactions |
| --- | ---: | ---: | ---: |
| `game.events` | 104 | 5 | 1,254 |
| `game.events.fleet` | 1 | 0 | 2 |
| `game.events.global_flags` | 1 | 0 | 1 |
| `game.decisions` | 63 | 4 | 260 |
| Total | 169 | 9 | 1,517 |

These counts are an inventory snapshot and regression signal, not a target
number of documents or a Dillen content-validity rule. Update corpus probes
alongside intentional native-content revisions; do not preserve malformed
documents merely to keep the counts unchanged.

The inventory has 219 distinct predicate key/shape pairs, 171 decision
Effect-root pairs and 501 event choice-root pairs. These counts are **not**
numbers of engine opcodes. Choice `name` and `ai_chance` are now explicitly
classified as data; `CHI = { ... }` remains a likely dynamic target Scope. The
decision source layout declares semantic operators. The general Event layout
now declares ten native field/relation predicates and confirmed source/recipient
and controller Scopes; it still lacks most native conditions and other Scope
selectors. The file-specific fleet
layout declares the `dissent` predicate and numeric Effect; the global-flags
layout declares Object membership and updates through an explicit world role.
Together their slices register three executable Events. A parsed interaction is not a resolved
or executable interaction.
Structured Event preview is now independent of this semantic acceptance count:
the Event GUI adapter retains all ordered choices and scalar metadata, while
unregistered semantics, ambiguous identities and changed source provenance
remain non-executable. Root `immediate` and `effect` blocks are explicitly
classified by the Event layouts. No new gameplay state was invented to raise
the acceptance count.
The layouts now state the country/region subject type explicitly and classify
option `name`/`ai_chance` as data. These declarations do not yet verify that a
subject Entity Type exists in the frozen catalog or execute its effects.

The state side has its own evidence: `Dillen-Game/history/countries` contains
102 text files. A text scan finds `capital` and `government` in 101 files,
`neutrality` in 99, and `national_unity` in 100; dated blocks may contain
additional assignments. Six files under `Dillen-Game/history/wars` describe
war history. The missing values and date precedence require explicit source
rules, not guessed defaults.
The generic native state layout now indexes 17,108 source-order entries across
all 102 country-history timelines; no country-history file remains token-only.
The fourteen previously invalid files were individually corrected at a
confirmed unmatched brace: eight excess closers were removed, two final
blocks were closed at end of file, and four dated blocks were closed before
the next root-level date. `native_state_timeline_probe --all` lists any future
recoveries. A generic, opt-in typed initializer now resolves declared
Component fields and applies selected history through one atomic transaction;
it does not interpret unmapped entries as Effects. The country layout has no
field mappings, so complete syntax alone does not initialize game state.
The country Entity table has 142 source tags. Two history prefixes, `FLL`
and `RCM`, have no matching table row; strict subject binding must reject
them rather than invent an Entity. A generic date projection and frozen-catalog
identity binder now exist, but no game launch selects a scenario date or
declares enough state mappings to apply country history to the world.
The fourteen top-level files under `history/scenarios` declare `startdate`;
none is a 1936 scenario declaration. A launch must therefore select an
explicit scenario/date rather than deriving 1936 from the package name.

## Generic Event completion (2026-10-09)

The user confirmed the acceptance boundary: complete the generic Event path;
strictly reject gameplay whose Dillen contract is undefined. All six basic
pieces are connected: identity, Trigger, ordered atomic Effect, option control,
picture control and text box. Unknown leaves/effects fail with source-linked
diagnostics and cannot produce a partial registered program. No gameplay
operations were replaced by successful no-ops.

The GUI now draws the declared real bitmap font, wraps/localizes descriptions,
handles CRLF/blank lines and clips glyphs. Option text and click rows share the
same scroll state; row tokens cannot be reused across invocations or panel
instances. Failed transactions retain their displayed diagnostic. The picture
manifest contains 247 uniquely matched corpus references plus one placeholder;
124 unmatched references and five structurally damaged documents remain explicit
content defects, not silently corrected engine semantics. Three existing Events
remain executable; 1,257 structurally valid entries remain inspectable.

Delayed dispatch, semantic invocation persistence, AI selection rules and
undeclared domain operations are separate, explicitly deferred work. This
completion does not assert that every migrated Event can execute, that missing
artwork/localization has been supplied, or that a graphical-window visual review
has occurred. The next interaction document should reuse this path instead of
adding another Event parser/controller foundation.

## Dillen design review

### Event-first acceptance slice (2026-10-08)

The user selected Event completion before expanding Decision or other native
document semantics. `native_event_session_probe` loads the actual
`Dillen-Game/events/PrideOfTheFleet.txt` and its dedicated layout, rather than a
rewritten event fixture. Events 400/401 use independent `option_id` values and
typed Decimal increments to `dillen.country.sentiment.dissent`, with no clamp.
The native Schema requires an explicit initial value; only the test subject
declares 10.0. Existing countries are not assigned a guessed zero.

The `dillen.events.fleet` Package is a deliberately selected slice: use the
events directory as its source root, no virtual prefix, and include only
`PrideOfTheFleet.txt`, `pride_of_the_fleet.dsource` and
`packages/fleet_events.dpackage`. It does not claim the remaining event files
are ready. The country contracts Package supplies the Schema. The test Ruleset
selects the two qualified program names through normal Authoring and Freeze.
Strict binding, explicit choice, transactional updates, independent entry IDs
and world Save/Load are tested. Semantic choice/context replay and automatic
dispatch from another event or on_action are still separate missing work.

Use `native_corpus_inventory --binding-prefix game.events` for Event-only
evidence, including the fleet and global-flags child bindings. It reports 106 documents, 1,257
indexed interactions and five structurally invalid documents. A prefix matching
no documents fails instead of producing a vacuous successful inventory. The
remaining 1,254 indexed interactions are not covered by these execution slices;
metadata indexing and operator-name counts are not semantic acceptance.

### Shared-state Event slice (2026-10-09)

The real Event 20990001 in `events/NewCoreNativeEffectProbe.txt` now has an
independent `option_id` and joins the same strict load/freeze/ID-call test.
The user confirmed case-sensitive global flag membership, idempotent set/erase
and a mandatory explicitly supplied typed `world` role. Native declarations
lower these to generic Object Contains/Set/Erase expressions and existing
Component writes; neither runtime nor kernel knows flag names or singleton IDs.
`dillen.script.flags` requires an Object field without a guessed default.
Only the test fixture supplies its world Entity and initial members.

Select `NewCoreNativeEffectProbe.txt`, `global_flags.dsource` and
`packages/global_flag_events.dpackage` from the events source root without a
virtual prefix; load its `dillen.script.contracts` dependency from
`Dillen-Game/common/contracts`. Explicit source filters now also bound layout
discovery. The two dedicated Event layouts use explicit root and `events/`
pattern aliases: the same-named Decision file remains a Decision with three
indexed interactions, not an accidentally captured Event source.

Tests cover the actual flag-setting Event plus declaration-driven query/erase
variants, repeated updates, case sensitivity, retained unrelated keys, missing
or mistyped world roles, staged reads, failure rollback and world Save/Load.
The separate generic Object probe covers dynamic keys and structured values
in unrelated editor/inventory domains. This is not semantic choice replay,
automatic cross-event dispatch, or acceptance of other flag-using Events.

### Frozen condition query gate (2026-10-09)

Registered Predicate fields now freeze into the program's typed query table,
using program-scoped `ContextPredicateId` identities derived from layout-declared
field names. Independent predicates are resolved even with optional broad
auditing disabled; an invalid non-submission predicate cannot evade compilation.
Static-definition scopes used only by an independent query also join selection
closure. Case-insensitive source spelling and file moves do not rename the
layout's query identity; repeated condition identities are rejected.

Runtime APIs check a program's submission condition or a specified independent
condition by ID through the shared Semantic evaluator, without selecting an
option or executing Effects. Presentation can use the same IDs against retained
snapshots; stale successful queries do not authorize a later submission.
The real fleet Events verify read-only behavior against identical serialized
world state; they still have no authored trigger, so no trigger query is
fabricated. Generic/native fixtures verify independent false conditions do not
veto the selected commit guard, source provenance, role cardinality, absent
subjects, unknown/foreign IDs, budget faults and current-authority revalidation.

This gate adds no new accepted Event count: three real Events remain covered,
with 1,254 indexed interactions still outside execution acceptance. It does not
implement Event GUI, scheduling, choice replay or new gameplay semantics.

### Architecture boundary

The shared syntax parser, Source Layout, native binders and optional session
bootstrap contain no Event/Decision/country-key dispatch in generic code.
Game-specific paths, interaction names, subject types, filename-prefix length
and mapped fields are declared in `.dsource`; this direction matches Dillen's
native-content architecture. Token-only recovery is diagnostic preservation,
not permission to compile a partial interaction or state.

The current state layout supports declared filename-prefix or unique root-field
subject identity and `ymd_dots` positive-integer date tuples. Its initializer
writes explicitly mapped scalar, Object and List Component fields. Objects
merge recursively, Lists append, and nested type conflicts replace the older
value; initialization starts from compiled Entity defaults. Root structure
comes from the Schema, nested structure uses explicit wrappers. Cross-document
writes to the same subject field are rejected rather than scan-order-dependent.
Reference history values still need an explicit identity-binding contract.

Native Trigger fields can now resolve against the frozen Catalog and evaluate
through the shared read-only Semantic Query evaluator with an explicit subject.
Strict session binding performs this resolution; invalid fields retain source
diagnostics, and failed rebinding clears stale executable predicates. Explicit
context roles now bind FROM-like content operators without a synthetic invocation.
Body/choice field Effects type-resolve at strict load. Choice identity fields and
the submission predicate are now explicit layout declarations; an authoring
helper assembles a selected choice and guard into a typed context transaction.
Generic Semantic IR lowering stages all supported world operations on an isolated
world using the same WorldTransactionExecutor. The runtime submission entry
revalidates the declared guard against current authority before committing.
Explicitly namespaced interactions now register as generic context programs;
Rulesets select qualified names, the Catalog freezes typed entry IDs and resolved
transactions, and the runtime invokes them by ID. Duplicate names fail rather
than overwrite. Delayed interaction dispatch and semantic choice persistence
remain open. Native non-field operator bindings and structured arguments still
need explicit declarations. The generic explicit-call Event path is complete;
these unresolved declarations prevent full-corpus gameplay execution, rather
than preventing the basic Event controller from existing. Syntax/display
coverage is not approval of undefined domain rules or semantic persistence.

High-frequency observations give the first vertical slices:

| Context | Example keys | Needed contract or behavior |
| --- | --- | --- |
| Trigger leaf | `tag`, `province_id` | typed country/province identity and subject Scope |
| Trigger relation | `controls`, `war_with` | control/war relations with defined missing-state behavior |
| Trigger state | `has_country_flag`, `has_global_flag` | associative flag state and membership query |
| Effect state | `set_country_flag`, `set_global_flag` | associative flag mutation in a transaction |
| Effect scheduling | `country_event` | event identity, target, due time and deterministic queue |
| Effect object | `add_country_modifier`, `relation` | structured argument construction and mutation |
| Dynamic Scope | `FROM`, `THIS`, country tags | context capture and typed entity lookup, not per-tag opcodes |
| Choice data | `name`, `ai_chance` | localization key and AI weighting, not Effects |

## Sources without a complete syntax tree

The lexer accepts the nine remaining Event/Decision sources, but structured
parsing rejects two with excess closing braces, six with unclosed blocks, and
one with an empty assignment. This is source-text damage or incomplete
content, **not evidence for a missing Dillen grammar production**. Dillen
rejects these files as incomplete native content until they are explicitly
revised or excluded; the former engine's tolerance is irrelevant to that
decision.
`syntax.unterminated_block` now identifies the innermost unmatched opening
brace; `syntax.expected_value` identifies the empty assignment instead of the
following `=`. The first diagnostic does not enumerate all errors in a file:
for example, `sf_international_help_antijap#.txt` has three excess closing
braces, and `sf_japan_southing_strategy.txt` has five unclosed blocks.

| Virtual path | First parser diagnostic |
| --- | --- |
| `decisions/sf_china_liberate_war.txt:350` | unexpected closing brace; source encoding is not UTF-8 |
| `decisions/sf_gerss.txt:116` | assignment without a value |
| `decisions/sf_korea_war.txt:5` | unterminated block opened here |
| `decisions/sf_poland.txt:5` | unterminated block opened here |
| `events/sf_chi_anti_jap_1939#.txt:34` | unterminated block opened here |
| `events/sf_communistchina_army.txt:368` | unterminated block opened here |
| `events/sf_international_help_antijap#.txt:275` | unexpected closing brace |
| `events/sf_japan_southing_strategy.txt:76` | unterminated block opened here |
| `events/sf_manchuic.txt:304` | unterminated block opened here |

The repaired country-history files are `CDX`, `CFJ`, `CHN-Hejian`, `CJY`,
`CSC`, `CSJ`, `CTS`, `CYS`, `CJS`, `CNM`, `CQM`, `CSD`, `CSY`, and `USA`.
`events/SF_yaert.txt` also had one verified excess closing brace removed.
Their changes are confined to braces; no assignment value was invented.

Do not silently discard these sources or change them merely to make the parser
green. Decide the intended Dillen content meaning, then use an explicit,
versioned content correction or a source-linked rejection. Never synthesize
Effect semantics from tokens or defer content validity to the former engine.

## Event-first closure gates

`NATIVE_INTERACTION_CONTRACT_PROPOSAL.md` records the confirmed explicit
subject/source/recipient, invocation, scheduling, choice and atomic-execution contract. These
parts now have the generic explicit-call Event path, without waiting for optional
AI or polling rules. Scheduling and semantic persistence remain separate gates;
the completion boundary is the user's confirmed generic Event closure.

The user's clarified priority is the complete basic Event: identity, Trigger,
Effect, option controls, picture and text boxes. Flag/variable operands belong
inside expressions; adding another state subsystem or accepted sample is not
an Event completion gate.

1. Preserve the complete ordered Event and choice syntax independently of
   semantic registration. This now covers all 1,257 structured Event entries;
   five damaged Event documents remain isolated with their original diagnostics.
2. Connect the existing GUI interpreter to text, pictures and ordered choices.
   `NativeInteractionPanel` and the optional Event GUI Package now do this,
   including localization callbacks, dynamic sprites and disabled unbound
   previews. Picture keys still need explicit resource declarations; the
   picture manifest now registers all 247 referenced keys with an exact unique
   existing file, plus the no-picture placeholder. The remaining 124 keys are
   unresolved; no substitute artwork or filename aliases are invented.
3. Route registered choices through the frozen ID submission boundary, with
   provenance checks, current eligibility revalidation and one atomic body-plus-
   choice transaction. This works for the existing registered Events, rejects
   stale/repeated clicks, and adds no guessed game state.
4. Complete only the Trigger/Effect semantics actually required by native
   Events, through content declarations and existing generic expressions/Scopes.
   Undefined leaves retain source-linked diagnostics and cannot execute.
   Native structured arguments and non-field binding remain declaration gaps; do not
   translate observed keyword counts into kernel opcodes. Ask for undeclared
   gameplay rules rather than inventing defaults or inferring former-engine behavior.
5. After proving the Event path, reuse it for Decision and other interaction
   documents. Delayed dispatch and semantic invocation persistence remain
   separate gates, not prerequisites for parsing/displaying the Event structure.

Native historical state still requires explicit state contracts and an explicit
scenario date. The generic bootstrap does not supply absent initial state or
invent universal zero defaults.

Implement the confirmed explicit subject and `FROM`/`THIS` behavior-role contract;
keep AI weighting separate until its rules are declared. Test absent versus
empty state, Scope cardinality, execution and scheduling with
native authoring fixtures and migrated content. Historical observations may
inform design discussion, but neither the HOI3 process nor the reverse
platform is a semantic authority, runtime dependency or compatibility layer.

## 2026-10-13: filled contracts and first structured operands

The user filled `Trigger字段待定义清单.md` and supplied `效果类词条.txt`.
They are native Dillen semantic references, not a request to infer former-engine
behavior. Party scopes remain explicitly deferred. Other supplied definitions
are no longer all classified as unanswered; absent implementation and absent
authoritative data remain distinct from ambiguous contracts.

The general Event layout now declares scoped country/province flag presence and
updates, explicit-world global flags, current-country dissent thresholds,
structured variable checks/set/add, and government assignment. Variable keys
belong to the current Scope. Checks on absent keys are false, not comparisons
against a fabricated zero. Addition alone has an explicitly declared zero
initializer for an absent key; an existing value is never reset. Arguments
accept at most one representable decimal place. No formal country/world initial
values were invented and history flag initialization is not yet connected.

Binding uses generic parameter-field declarations, typed Object reads, existing
Object updates and staged field transactions. Country/province ownership is
enforced by a generic required-Entity-type Scope assertion at resolve/runtime,
not a game-keyword branch. Missing whole state still propagates its diagnostic;
typed default reads do not conceal wrong member types. Flags and variables are
separate Object fields, not new Event state systems.

Source-lock content digests were maintained for the script-contract and fleet
packages. Existing probe files contain added parameter, precision, type,
missing-key/default and staged-read cases, but no build, probe, CTest or runtime
audit was run, following the user's instruction. **184/910 Trigger fields,
3/1895 choices and 148/1895 Effect bodies remain historical audit numbers,
not measured coverage of this revision.** New declarations do not by themselves
authorize all Events or supply missing world components. Dynamic country,
province and complete named-region selection, relation/reference arguments,
timed modifiers, battle-derived state and random dispatch remain unfinished;
unresolved glossary details are recorded in section 7 of the root checklist.

### Province fort levels and normalized weighted Effects

The user confirmed that land_fort reads the current province, and random_list
normalizes by total weight. They approved explicit persistent RNG streams,
atomic selection-plus-branch submission, no draw consumption on failed
transactions, and strict missing-stream errors. These rules supersede the
old glossary's country wording and percentage-total limit.

The Event layout declares land_fort via a fixed Object member and a typed
province Scope; missing keys are NoMatch. A required building-level Object
Schema was added without guessed scenario values. Its map-contract package
digest is maintained, without changing map rendering or geometry. The Event
layout declares integer-weight random_list via a generic weighted Effect
Block and the explicit stream dillen.events.effects. Every branch remains
strictly bound; unsupported business does not become an empty branch. Bounded
rejection sampling avoids modulo bias; nested draws advance the staged stream
before running their branch. Algorithm command batches also retain their own
pending stream updates instead of re-reading stale RNG snapshots.

The existing native-binding, Object and Scope/Effect probe files contain added
weight, type, Source Map, missing-stream, counter, nesting, budget and rollback
cases. They were **not built or run**. No new executable coverage count is
claimed. Scenario building state and seeded stream creation, named province
selection, other random/AI operators and semantic interaction replay remain
separate work; the old audit numbers are still historical evidence only.

### Defined contracts are not implementation questions

The root checklist already defines country/province identity scopes, complete
named-region sets, owned/neighbor selections, current modifier validity and
person appointments. Their missing bindings are engineering work, not a request
for the user to repeat those definitions. Old unanswered headings and counts
in the checklist were corrected without changing the user's original answers.

head_of_state/head_of_government now use the generic related_field lowering:
current country to its corresponding current appointment relation, then compare
the person's Integer source_id. Country and person types are declared in native
Schemas; no internal Entity ID is inferred from the argument and no duplicate
appointment number is stored on the country. Absent appointments/persons do not
match. Required person identity has no invented initial value. Authority must
still supply the person identities and appointment relations, and the remaining
defined scopes/modifier queries still need implementation. The existing binding
probe has added declaration/Source Map cases, but was not built or run.
