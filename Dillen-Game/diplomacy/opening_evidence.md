# 开局有向证据 ABI

`dillen.diplomacy.opening_evidence::initialize`：主体 `dillen.world.state`，无角色、无选项。紧随 `dillen.diplomacy.initialization::history` 运行，不依赖 `opening_country`，不注册每日或额外初始实体。预检和 Effect 均要求时钟已初始化，且当前绝对小时等于 `origin_units`；在这个时刻允许显式重发，已有发布标记不是拒绝条件。每次只替换观察国溯源中的两个开局证据键和世界的 `opening_evidence_units`；属于同一事务，失败时原快照保持不变。无证据时不造国家对、协议或派遣凭据。

`dillen.diplomacy.opening_evidence::pair`：纯查询，主体为观察国，唯一必填角色 `target: dillen.country`。先查 `bound`：时钟已初始化，且证据已经在此世界的 `origin_units` 发布。在同一世界版本上分别查 `relation_found / relation_absent`、`last_war_known_date / last_war_known_none`。某轴两个均不命中即为该轴 unknown（无值）；角色或绑定错误不是 absent 或 known_none。即使没有运行国家快照，这些谓词也可读取；推进时间后仍可读取原书签；读档不自动重发。

在命中后读观察国组件 `dillen.source.initialization.history`。以下两个 Object 均以目标国的 `source_tag` 为键；不要查反向或用行号。行内 `observer`、`target` 为 country 实体引用，`bookmark_units` 为精确的起始绝对小时。

| 行键 | state | 载荷与出处 |
|---|---|---|
| `opening_relation[tag]` | `found` | `value: Decimal` 原样取自 `standing.history_value`，包括 0；`source` 引用 `dillen.diplomacy.history_interval`；`event`、`event_units`、`rank` 取历史回执。绝不读当前 `standing.value`。 |
| 同上 | `absent` | 无 value；`source` 引用逐方向、逐书签的已核实无历史证据。已结束的历史是 found(0)，不属于 absent。 |
| `opening_last_war[tag]` | `known_date` | `last_war_units: Integer`（与世界时钟相同纪元），范围为 0 到书签小时，均含端点；`source` 为对应证据引用。 |
| 同上 | `known_none` | 无日期；`source` 为明确证实该方向截至书签未有上次战争的证据引用。无在战、无战争日期行都不构成这种证明。 |

可选的 UTF-8 输入虚拟路径是 `diplomacy/opening_evidence.txt`，并非必备语料。记录类型为 `relation_absent`、`last_war_date`、`last_war_none`；共需 `observer`、`target`（精确国家 tag）、`bookmark`（年.月.日）、`source`（可追溯的权威出处标识）。只有 `last_war_date` 应给出非负整数 `last_war_units`。投影 Definition type 为 `dillen.diplomacy.opening_proof`，prefix 为 `dillen.diplomacy.opening_proof.`；其 `source` 字段为原文出处字符串。不要从“某文件应存在”生成负证据；不支持通配范围。

按（观察国、目标国、书签）判定冲突。历史正证（包括显式 0 或到期后的 0）与 `relation_absent` 并存、战争日期与 `last_war_none` 并存、同一轴有多份覆盖证明（即使数值相同）、匹配书签的国家端点不存在或不唯一、战争小时不在闭区间 `[0, origin_units]`，都使整笔初始化失败。不以正证、文件顺序或后一条证明覆盖冲突。历史区间本身仍按既有时间顺序选出回执，不同书签或反向并非同一轴的重复证明。无证据不建行；不计算 HasTruce、R 缺省值或 T。
