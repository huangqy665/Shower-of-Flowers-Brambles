# B1：显式宣战快照，不是宣战提交

`apps/game/diplomacy_war_snapshot.hpp:47` 是纯函数；旧 C++ 树中只有定义，没有调用侧。正式普通／有限宣战不供应下面的三个输入，也不调用此预演。

正式入口在 `war_actions.dsource`。新战争已有 `actor.war_record.declaration_frames[recipient_tag]` 时，`declaration_inputs` 仍核对双方、时刻、序列和各观察国余额；坏帧不回退。无此键时，`pair_facts.can_project` 用实局地图、控制者、发起国影响和受宣国经核实的首都核对传播，`prepare_declaration` 在提交事务内生成命名序号与影响。休战和中立度在提交前另查，不能用传播结果代替资格。普通／有限宣战消费后只擦除本目标的键。扩大战争不另行传播。

## 调用约定

在同一冻结快照上，显式调用方通过 `GuiQueryPublisher::Publish(..., inputs)` 提供以下**类型化原始值**。正式会话没有声明这些输入的供应者；不能让宿主或 UI 因为已有 player／selected 就扫描世界、猜 acting capital、补零或生成一张 delta 表。

| 外部输入 | 内容 |
|---|---|
| `declaration_terms: Object` | `actor, recipient` 是国家数组下标；`acting_capital` 是省数组下标。整数 `units, sequence, last_war_units, effective_neutrality_milli, war_ceiling_milli, name_order, impact`；Boolean `actor_has_faction_group`。没有 impact 不出帧。 |
| `declaration_countries: List` | 每项 `country: Ref<dillen.country>, tag: String`；可选整数 `felt_from_actor, resistance, alignment_factor`。按旧数组顺序，不按 tag 排。 |
| `declaration_provinces: List` | 每项 `span: Integer, edges_in_source_order: List<Integer>`，可选 `controller`（国家下标）。只有起点的 `region: Ref<dillen.map.region>` 必需。全部下标从 0 开始；缺 controller 表示无人，显式 −1 不是合法下标。可选项缺失用省略键表示。 |

以下短名均带前缀 `diplomacy.declaration_snapshot.`：

- **输入整理**：`words` 只读省数组，`observers` 校验非零且唯一的国家引用，`origin` 按原下标取省引用。`request` 读取三者的类型化输出和原始条款／省数组，形成单个 Object；它不是结果帧。这里的 `subject=world` 没有实体表或关系扫描。不要单独注入 `declaration_words/members/origin` 代替依赖图。
- **实际消费者**：独立动作 `preview` 从 `request.actor` 取主体，整份 `request` 传给 `dillen.assembly.diplomacy::preview_declaration_snapshot`（默认 entry，无 roles）。使用 `preview_asset`，不是 `ApplyContextProgram`。COW 承载者必须是本会话带 `war_record` 的国家。动作不要求玩家或所选国等于它。
- **输出**：只有预演成功，路由才把本次调用的 `request` 供给 `live`。它按 `request.actor / recipient_tag` **只读返回的 COW 快照**中的帧，不计算或读取全世界。主线可在 `GuiCommandResult.preview` 上评价该 Query 取原始 Object；失败不使用上次的显示值。正式世界、余额、序号和已有帧均不改变。没有普通菜单动作、日程或权威宣战入口引用 B1。
- **装配**：本域新增的 SourceLayout binding 是 `game.assembly.diplomacy.declaration_snapshot`，只匹配 `diplomacy_declaration_snapshot_commands.txt`。如登记集中验收依赖，仅上述一个新 Context Program；根、包和摘要由主线统一处理。

## 为什么只复用 FIFO

OpenHOI3 的 `CDeclarations.cs:177` 仅对新战争，以发起国为威胁源、**收件国 acting capital** 为起点调用 `CThreat.SpreadOverMap`；B1 保留传入起点。现有 `threat_projection.txt` 的 embargo（1000）和 leave_nap（5000）用 feared 国的首都、直接结算余额，不是 33000 的只读帧。复用 `threat_projection.dsource:4460` 使用的 **同一个** `fifo_partition_fold`，不调用 settle、不再写一套遍历，也不把成品余额相减当 delta。原地图的冻结 geometry 是正式地图的输入，不得覆盖本接口显式传入的省表，否则连坏边都可能被掩盖。

打包只把原 span 映射为 1/2/3/4，保留每行的有向边、重复边及其顺序，不做排序、去重或寻路。FIFO 排除 actor，以 99999 初始化距离；whole 为检查溢出的 `33000*(1000+impact)/1000`，无阵营再除 2。下限 `whole/20`、每步损失 130。一个控制者只在首次正到达时要求两项修正；阻抗后的 left 决定入队，不是对齐后的 delta。所有除法向零截断。缺 felt 的零变化输出 −1，非零变化必须有非负 before，正向相加不能溢出。

## 集中验收向量（未运行）

| 省下标 | span | 有向邻接 | 控制者 |
|---|---:|---|---|
| 0（起点，有 region 引用） | 29 | [1, 2] | 无 |
| 1 | 30 | [] | 1 |
| 2 | 90 | [0] | 1 |

- `words` 的 `word` 列严格为 **[1,2,1,2, 2,0, 4,1,0]**；稳定行 ID 为 **[1,2,3,4, 5,6, 9,10,11]**。只有 `request.graph` 末尾另加隔离行 `[1,0]`，`sentinel=3`，原下标不移动；原边指向 3 必须拒绝。
- 取 A/B/C 三个不同国家引用，actor=0、recipient=1、acting_capital=0；units=17、sequence=0、last_war_units=−1、有效中立度／上限=0、name_order=1、impact=0、有阵营。B 的 felt=7、resistance=0、alignment_factor=1000；C 三项均缺。预期 `base_milli=33000`，仅 `impacts.B={observer:B,before_milli:7,delta_milli:32740}` 和 `impacts.C={observer:C,before_milli:-1,delta_milli:0}`。改首行边序为 [2,1]，B 只取 32480；原序、无阵营时为 16240。
- 将唯一通路改成 A→B→C：B resistance=1000 时不入队，C 缺修正仍可出帧；B resistance=0、alignment_factor=0 时 B 虽是零变化却继续入队，C 缺修正则整帧失败。
- 分别试 actor=recipient、下标越界、零／重复身份、空／重复 tag、不可达省的负 span／坏边／坏控制者、缺起点引用；负 units/sequence、last 不在 [−1,units]、中立度不在 [0,100000]、负上限、name_order=0、缺 impact、乘积溢出均不得返回帧。非零 delta 缺 felt 或正向越过 INT64_MAX 亦失败；等于上界可通过。
- 不给三组输入，仅绑定相同 player/selected，不得得到 request 或触发 FIFO。成功和失败各核对正式世界未变；预置其他 peer 帧应保留。单独走原宣战入口不得自动调用此预演。
