# Trigger 未绑定与歧义字段定义清单

创建日期：2026-10-12；状态更新：2026-10-13。本文件记录用户已填写的 Dillen 原生规则和实际接线状态，不是原引擎语义猜测清单。原始问题保留作历史记录，不代表还需要你重新定义已经回答的项目。

## 1. 范围与填写说明

- 本次主范围是 `Dillen-Game/events` 已审查的原生 Trigger 块，沿用已有静态审查表并对照当前 `.dsource`；不运行探针、构建或测试。
- 不包含 Effect、AI 权重／mean_time_to_happen 中的其他条件入口或 Decision 全量条件，不据此宣称所有原生条件已经盘清。
- 143 个键／形态及 133 项未声明观察来自 2026-10-12 的接线前快照，不是当前未定义数量，也不是 133 个业务函数。
- 第二节保留 **20 个标量条件＋1 个复合条件**的原始问题及用户答复；第三节的 **26 项**已有根词条说明。填写过的规则直接用于实现，不重复索要定义；实际状态见第七节。
- 第四节的 **83 个块名**是接线前观察，国家、省份、地区和 owned/neighbor 集合规则已由用户按族定义；党派族另按后续指示暂缓。国家／省份标识不是各自的业务 opcode。
- `which/value` 是 check_variable 的参数，不另当两个条件。审查名使用 ASCII 小写，不改源文件，也不推定标识值不区分大小写。
- 频次与位置保留原 Event 快照；不为更新文档重新运行探针，不改用户原词条、Event 正文或 GUI。

用户填写及后续确认优先。只对真正未给出的新细节询问，不把“绑定器未实现”“状态尚未装配”误报为“用户未定义”。未规定的初值和别名不会猜测。

### 已确认，不必再定义

`tag`、`province_id`、`is_core`、`controlled_by`、`owned_by`、`owns`、`controls`、`faction`、`government`、`ai` 已有声明。owns 是领土所有权，is_core 是核心，你的后续确认覆盖词条里 owns 的旧核心描述。

`FROM` 是显式行为来源，`THIS` 是显式行为受体，征服只是其中一种场景；THIS 不等于当前嵌套 Scope，也不默认等于事件主体。`controller` 进入实际控制国家，不取所有国家。原生 Event 没有 ROOT 字段。

`has_global_flag` 已接入通用 Event 布局，使用显式 world 角色；是否可执行仍取决于权威状态装配与冻结入口，不再次索要定义。

## 2. 条件契约：原始问题与用户定义

### T01 `has_country_flag`

- 形态／次数：标量，200 次。
- 来源：[`Dillen-Game/events/belgium.txt:18`](Dillen-Game/events/belgium.txt#L18)。
- 真实示例：`not = { has_country_flag = bomb_the_bridges_over_meuse }`。
- 需要明确：旗标属于哪个国家上下文，检查键存在还是某个值？名称是否区分大小写？不存在键与状态未初始化如何区分？

**你的定义：** country_flag你理解为“国家常量”，作用域为country，其键通过event或decision的effect语句（set_country_flag）或history静态定义初始化（set_country_flag）和严格确定国家归属。因为键一般作为触发游戏内行为（不单单只用于event和decision的条件判定）的条件检查，后续调用时检查键存在即可，=后的常量存在时候返回值为真，名称必须严格区分大小写。


### T02 `has_province_flag`

- 形态／次数：标量，23 次。
- 来源：[`Dillen-Game/events/airbattlelost.txt:1446`](Dillen-Game/events/airbattlelost.txt#L1446)。
- 真实示例：`has_province_flag = schweinfurt`。
- 需要明确：旗标属于哪个省份，检查键存在还是某个值？名称是否区分大小写？缺少省份状态时如何处理？

**你的定义：**province_flag你理解为“省份常量”，作用域为province，其键通过event或decision的effect语句（set_province_flag）或history静态定义（set_province_flag）初始化和严格确定省份归属。因为键一般作为触发游戏内行为（不单单只用于event和decision的条件判定）的条件检查，后续调用时检查键存在即可，=后的常量存在时候返回值为真，名称必须严格区分大小写。


### T03 `check_variable`

- 形态／次数：复合块，1 次。
- 来源：[`Dillen-Game/events/sf_china_librate_war.txt:396`](Dillen-Game/events/sf_china_librate_war.txt#L396)。
- 真实参数示例：

```text
check_variable = {
    which = PrepareLibrateTaiwan
    value = 15
}
```

- 需要明确：which 标识谁的变量，允许哪些类型？value 是相等或阈值比较？未定义变量如何处理，不能自动当成零。

**你的定义：**which的=后为变量名，键名只允许字符串。若变量数值大于等于value的=后的值则判定为真。变量通过event或decision的effect语句（例如：change_variable = { which = "PrepareLibrateTaiwan" value = 5 } ）进行赋值。在变量一般赋值后定义，不赋值不定义。


### T04 `last_battle_loser_losses`

- 形态／次数：标量，200 次。
- 来源：[`Dillen-Game/events/battlelost.txt:16`](Dillen-Game/events/battlelost.txt#L16)。
- 真实示例：`last_battle_loser_losses = 1000`。
- 需要明确：“上一场战斗”由谁提供、指哪场？loser 是否指战斗败方？losses 按人数、单位数还是其他口径计量，`=` 如何比较？

**你的定义：**根据作用域进行区分，若是scope为country则以tag的国家提供最近一场战斗的信息；若是scope为province，则由战败方中在该province参战人数最多者提供最近一场战斗的信息。loser为战败方，losses按人数计量，人数大于等于=后数字则判定为真。没有战斗上下文时忽略触发


### T05 `last_battle_winner_losses`

- 形态／次数：标量，200 次。
- 来源：[`Dillen-Game/events/battlelost.txt:15`](Dillen-Game/events/battlelost.txt#L15)。
- 真实示例：`last_battle_winner_losses = 1000`。
- 需要明确：“上一场战斗”和 winner 的取值来源是什么？损失单位及比较规则是什么？没有战斗上下文时如何处理？

**你的定义：**根据作用域进行区分，若是scope为country则以tag的国家提供最近一场战斗的信息；若是scope为province，则由战胜方中在该province参战最多者提供最近一场战斗的信息。winner为战胜方，losses按人数计量，人数大于等于=后数字则判定为真。没有战斗上下文时忽略触发


### T06 `dissent`

- 形态／次数：标量，15 次。
- 来源：[`Dillen-Game/events/coups.txt:10`](Dillen-Game/events/coups.txt#L10)。
- 真实示例：`dissent = 10`。
- 需要明确：Trigger 读取谁的 dissent？数值单位和 `=` 比较规则是什么？已确认的 Effect Decimal 增量不自动决定这个判定。

**你的定义：**此为当前游玩对象的社会不满度，值大于等于=后的值判定为真。此量为权威主世界初始化


### T07 `ideology`

- 形态／次数：标量，8 次。
- 来源：[`Dillen-Game/events/politicalevents.txt:688`](Dillen-Game/events/politicalevents.txt#L688)。
- 真实示例：`ideology = national_socialist`。
- 需要明确：判断国家、执政党、人物或哪个对象的意识形态？与 government/ideology_group 如何区分？是精确标识比较还是归属判断？

**你的定义：**此为游戏内对象的意识形态（后续在common补齐静态定义）


### T08 `ideology_group`

- 形态／次数：标量，3 次。
- 来源：[`Dillen-Game/events/sf_chemical_weapon.txt:4`](Dillen-Game/events/sf_chemical_weapon.txt#L4)。
- 真实示例：`ideology_group = fascism`。
- 需要明确：判断哪个对象的意识形态组？组与 ideology 的归属在哪里声明？对象缺少相应数据时如何处理？

**你的定义：**此为游戏内对象的意识形态组（后续在common补齐静态定义）


### T09 `alliance_with`

- 形态／次数：标量，7 次。
- 来源：[`Dillen-Game/events/changkufentincident.txt:17`](Dillen-Game/events/changkufentincident.txt#L17)。
- 真实示例：`not = { alliance_with = JAP }`。
- 需要明确：哪种关系算结盟，阵营相同是否也算？目标为国家标识、FROM、THIS 时如何取对象？没有对应关系时如何判断？

**你的定义：**阵营相同自动默认为结盟，具体关系将会在外交中定义。没有对应关系判定为假


### T10 `has_country_modifier`

- 形态／次数：标量，4 次。
- 来源：[`Dillen-Game/events/austria.txt:13`](Dillen-Game/events/austria.txt#L13)。
- 真实示例：`not = { has_country_modifier = political_crisis_in_austria }`。
- 需要明确：检查修饰已存在还是当前有效／某个数值？属于哪个主体？过期、未初始化及缺失定义如何处理？

**你的定义：**检查修饰当前对于该tag是否有效即可，过期、未初始化或确实则判定为假


### T11 `head_of_state`

- 形态／次数：标量，4 次。
- 来源：[`Dillen-Game/events/politicalevents.txt:1868`](Dillen-Game/events/politicalevents.txt#L1868)。
- 真实示例：`head_of_state = 12001`。
- 需要明确：数字是否为人物／部长稳定标识？判断当前任职者还是人物存在／其他事实？读取哪个国家的任职关系？

**你的定义：**数字为人物、部长稳定标识，所属国家读取该tag的任职关系即可。若不存在或不任职则判定为假


### T12 `head_of_government`

- 形态／次数：标量，2 次。
- 来源：[`Dillen-Game/events/unitedkingdom.txt:84`](Dillen-Game/events/unitedkingdom.txt#L84)。
- 真实示例：`head_of_government = 1002`。
- 需要明确：数字是否为人物／部长稳定标识？判断当前政府首脑还是其他任职／存在事实？所属国家如何取得？

**你的定义：**数字为人物、部长稳定标识，所属国家读取该tag的任职关系即可。若不存在或不任职则判定为假


### T13 `press_laws`

- 形态／次数：标量，1 次。
- 来源：[`Dillen-Game/events/politicalevents.txt:779`](Dillen-Game/events/politicalevents.txt#L779)。
- 真实示例：`press_laws = propaganda_press`。
- 需要明确：值是当前法律标识、法律组内采用项还是其他对象？判断主体及取值关系是什么？

**你的定义：**值是当前法律标识，所属国家读取该tag，若未采用此法律则判定为假


### T14 `conscription_law`

- 形态／次数：标量，1 次。
- 来源：[`Dillen-Game/events/politicalevents.txt:536`](Dillen-Game/events/politicalevents.txt#L536)。
- 真实示例：`conscription_law = service_by_requirement`。
- 需要明确：值是当前法律标识、法律组内采用项还是其他对象？是否与 press_laws 使用同一类选择规则？

**你的定义：**是


### T15 `has_wargoal`

- 形态／次数：标量，1 次。
- 来源：[`Dillen-Game/events/wargoals.txt:11`](Dillen-Game/events/wargoals.txt#L11)。
- 真实示例：`NOT = { has_wargoal = FRA }`。
- 需要明确：真实参数 FRA 看起来是国家标识。是对该国存在任意战争目标，还是目标类型／当前战争内目标？主体、目标和战争上下文如何取得？

**你的定义：**对该国存在任意战争目标，主体即为该tag


### T16 `energy`

- 形态／次数：标量，1 次。
- 来源：[`Dillen-Game/events/politicalevents.txt:1753`](Dillen-Game/events/politicalevents.txt#L1753)。
- 真实示例：`NOT = { energy = 20000 }`。
- 需要明确：读取谁的能源库存、产量、收支或其他量？单位和 `=` 比较规则是什么？没有初始化时如何处理？

**你的定义：**该tag的能源，值大于等于=后的值返回为真。此量为权威主世界初始化


### T17 `biological_warfare_agent`

- 形态／次数：标量，4 次。
- 来源：[`Dillen-Game/events/sf_chemical_weapon.txt:7`](Dillen-Game/events/sf_chemical_weapon.txt#L7)。
- 真实示例：`biological_warfare_agent = 1`。
- 需要明确：指科技等级、装备／资源数量、研究状态还是其他数据？读取哪个主体，`= 1` 的意义和单位是什么？

**你的定义：**指科技等级，主体为该tag，=后面为等级，当前等级大于等于=后数值返回为真


### T18 `chemical_warfare_agents`

- 形态／次数：标量，4 次。
- 来源：[`Dillen-Game/events/sf_chemical_weapon.txt:6`](Dillen-Game/events/sf_chemical_weapon.txt#L6)。
- 真实示例：`chemical_warfare_agents = 1`。
- 需要明确：指科技等级、装备／资源数量、研究状态还是其他数据？是否与 biological_warfare_agent 同类，`= 1` 如何判断？

**你的定义：**指科技等级，主体为该tag，=后面为等级，当前等级大于等于=后数值返回为真


### T19 `rocket_interceptor_tech`

- 形态／次数：标量，1 次。
- 来源：[`Dillen-Game/events/politicalevents.txt:1834`](Dillen-Game/events/politicalevents.txt#L1834)。
- 真实示例：`rocket_interceptor_tech = 1`。
- 需要明确：指科技等级、研究完成还是其他状态？读取哪个主体，`= 1` 是相等、至少一级还是存在？

**你的定义：**指科技等级，主体为该tag，=后面为等级，当前等级大于等于=后数值返回为真


### T20 `land_fort`

- 形态／次数：标量，2 次。
- 来源：[`Dillen-Game/events/maginotsudeten.txt:23`](Dillen-Game/events/maginotsudeten.txt#L23)。
- 真实示例：`land_fort = 10`。
- 需要明确：判定当前省份陆地要塞等级、数量还是其他状态？`= 10` 如何比较？没有建筑与未初始化是否区别处理？

**你的定义：**指要塞等级，主体为该tag，=后面为等级，当前等级大于等于=后数值返回为真，若无则返回假

**后续确认（2026-10-13）：**land_fort 读取当前省份 Scope 的要塞等级，不读取国家级指标；以上“该 tag”的表述由此确认替代。


### T21 `is_threatend`

- 形态／次数：标量，2 次。
- 来源：[`Dillen-Game/events/politicalevents.txt:638`](Dillen-Game/events/politicalevents.txt#L638)。
- 真实示例：`is_threatend = 40`。
- 需要明确：真实参数是数值 40，词条 is_threatened 的示例却是 yes/no。是否真为拼写别名？若是，数值如何解释；若不是，判定什么量？不能改拼写后直接套 Boolean。

**你的定义：**这个就是数值，数值来源于任意国家，只要有任意国家的威胁度对对象大于等于=后的数值，该字段判定为真


## 3. 已有语义但未绑定：可沿用或修订

这些字段在 `条件类词条.txt` 中已经说明。没有异议就沿用，不必重写；需要修订时填最后一列。没有接线不等于要再发明一套 Event 能力，也不表示权威世界状态已经存在。

| 编号 | 词项 | 当前词条定义 | 形态／次数 | 词条／事件来源 | 你的修订 |
| --- | --- | --- | --- | --- | --- |
| K01 | `war_with` | 如果该国家与某国家战争中则返回真值 | scalar／402 | [`条件类词条.txt:232`](条件类词条.txt#L232)；[`Dillen-Game/events/airbattlelost.txt:2138`](Dillen-Game/events/airbattlelost.txt#L2138) |  |
| K02 | `year` | 如果年份为该年份或以后 | scalar／134 | [`条件类词条.txt:299`](条件类词条.txt#L299)；[`Dillen-Game/events/annexationofalbania.txt:97`](Dillen-Game/events/annexationofalbania.txt#L97) |  |
| K03 | `exists` | 如果该国家存在 | scalar／97 | [`条件类词条.txt:8`](条件类词条.txt#L8)；[`Dillen-Game/events/annexationofalbania.txt:89`](Dillen-Game/events/annexationofalbania.txt#L89) |  |
| K04 | `date` | 如果时间为该日期以后 | scalar／79 | [`条件类词条.txt:307`](条件类词条.txt#L307)；[`Dillen-Game/events/newsevents.txt:22`](Dillen-Game/events/newsevents.txt#L22) |  |
| K05 | `region` | 如果该省份位于某个地区中则返回真值 | scalar／65 | [`条件类词条.txt:282`](条件类词条.txt#L282)；[`Dillen-Game/events/encirclement.txt:717`](Dillen-Game/events/encirclement.txt#L717) |  |
| K06 | `organisation` | 如果该国家执政党组织度等于或者超越这个数值则返回真值 | scalar／34 | [`条件类词条.txt:116`](条件类词条.txt#L116)；[`Dillen-Game/events/coups.txt:12`](Dillen-Game/events/coups.txt#L12) |  |
| K07 | `war` | 如果该国家正在战争中则返回真值 | scalar／25 | [`条件类词条.txt:224`](条件类词条.txt#L224)；[`Dillen-Game/events/france.txt:183`](Dillen-Game/events/france.txt#L183) |  |
| K08 | `popularity` | 如果该国家执政党支持率等于或者超越这个数值则返回真值 | scalar／24 | [`条件类词条.txt:124`](条件类词条.txt#L124)；[`Dillen-Game/events/coups.txt:13`](Dillen-Game/events/coups.txt#L13) |  |
| K09 | `units_in_province` | 如果该省份中的单位数量等于或者超越这个数值则返回真值 | scalar／15 | [`条件类词条.txt:286`](条件类词条.txt#L286)；[`Dillen-Game/events/belgium.txt:15`](Dillen-Game/events/belgium.txt#L15) |  |
| K10 | `month` | 如果月份为该月份或以后 | scalar／12 | [`条件类词条.txt:303`](条件类词条.txt#L303)；[`Dillen-Game/events/changkufentincident.txt:20`](Dillen-Game/events/changkufentincident.txt#L20) |  |
| K11 | `national_unity` | 如果该国家的国家凝聚力等于或者超越这个数值则返回真值 | scalar／10 | [`条件类词条.txt:72`](条件类词条.txt#L72)；[`Dillen-Game/events/austria.txt:10`](Dillen-Game/events/austria.txt#L10) |  |
| K12 | `num_of_revolts` | 如果该国家的叛乱数目等于或者超越这个数值则返回真值 | scalar／7 | [`条件类词条.txt:108`](条件类词条.txt#L108)；[`Dillen-Game/events/uprisings.txt:12`](Dillen-Game/events/uprisings.txt#L12) |  |
| K13 | `national_socialist` | 如果该党派支持度和组织度等于或高于这个值则返回真值 | block／5 | [`条件类词条.txt:290`](条件类词条.txt#L290)；[`Dillen-Game/events/coups.txt:185`](Dillen-Game/events/coups.txt#L185) |  |
| K14 | `is_in_any_faction` | 如果该国家是/否处于任何阵营则返回真值 | scalar／3 | [`条件类词条.txt:14`](条件类词条.txt#L14)；[`Dillen-Game/events/finnishwinterwar.txt:355`](Dillen-Game/events/finnishwinterwar.txt#L355) |  |
| K15 | `vassal_of` | 如果该国家是某国家的傀儡则返回真值 | scalar／3 | [`条件类词条.txt:220`](条件类词条.txt#L220)；[`Dillen-Game/events/changkufentincident.txt:13`](Dillen-Game/events/changkufentincident.txt#L13) |  |
| K16 | `government_in_exile` | 如果该国家是/否处于流亡则返回真值 | scalar／2 | [`条件类词条.txt:2`](条件类词条.txt#L2)；[`Dillen-Game/events/molotovribbentroppact.txt:369`](Dillen-Game/events/molotovribbentroppact.txt#L369) |  |
| K17 | `lost_national` | 如果该国家丢失的核心省份数目等于或者超越这个数值则返回真值 | scalar／2 | [`条件类词条.txt:34`](条件类词条.txt#L34)；[`Dillen-Game/events/belgium.txt:11`](Dillen-Game/events/belgium.txt#L11) |  |
| K18 | `surrender_progress` | 如果该国投降倾向等于或高于这个值则返回真值 | scalar／2 | [`条件类词条.txt:294`](条件类词条.txt#L294)；[`Dillen-Game/events/finnishwinterwar.txt:164`](Dillen-Game/events/finnishwinterwar.txt#L164) |  |
| K19 | `metal` | 如果该国家的钢铁等于或者超越这个数值则返回真值 | scalar／1 | [`条件类词条.txt:56`](条件类词条.txt#L56)；[`Dillen-Game/events/politicalevents.txt:1778`](Dillen-Game/events/politicalevents.txt#L1778) |  |
| K20 | `num_of_vassals` | 如果该国家的傀儡数目等于或者超越这个数值则返回真值 | scalar／1 | [`条件类词条.txt:112`](条件类词条.txt#L112)；[`Dillen-Game/events/politicalevents.txt:1044`](Dillen-Game/events/politicalevents.txt#L1044) |  |
| K21 | `rare_materials` | 如果该国家的稀有金属等于或者超越这个数值则返回真值 | scalar／1 | [`条件类词条.txt:128`](条件类词条.txt#L128)；[`Dillen-Game/events/politicalevents.txt:1803`](Dillen-Game/events/politicalevents.txt#L1803) |  |
| K22 | `supplies` | 如果该国家的补给等于或者超越这个数值则返回真值 | scalar／1 | [`条件类词条.txt:152`](条件类词条.txt#L152)；[`Dillen-Game/events/sf_china_librate_war.txt:375`](Dillen-Game/events/sf_china_librate_war.txt#L375) |  |
| K23 | `total_amount_of_planes` | 如果该国家的飞机等于或者超越这个数值则返回真值 | scalar／1 | [`条件类词条.txt:168`](条件类词条.txt#L168)；[`Dillen-Game/events/sf_china_librate_war.txt:354`](Dillen-Game/events/sf_china_librate_war.txt#L354) |  |
| K24 | `total_amount_of_ships` | 如果该国家的舰船等于或者超越这个数值则返回真值 | scalar／1 | [`条件类词条.txt:172`](条件类词条.txt#L172)；[`Dillen-Game/events/sf_china_librate_war.txt:334`](Dillen-Game/events/sf_china_librate_war.txt#L334) |  |
| K25 | `total_ic` | 如果该国家的总计IC等于或者超越这个数值则返回真值 | scalar／1 | [`条件类词条.txt:180`](条件类词条.txt#L180)；[`Dillen-Game/events/sf_china_librate_war.txt:374`](Dillen-Game/events/sf_china_librate_war.txt#L374) |  |
| K26 | `truce_with` | 如果与某国家有停战协议则返回真值 | scalar／1 | [`条件类词条.txt:208`](条件类词条.txt#L208)；[`Dillen-Game/events/annexationofalbania.txt:86`](Dillen-Game/events/annexationofalbania.txt#L86) |  |

**另外：has_global_flag** 检查共享 world 主体的区分大小写字符串集合中是否有键，角色由调用方显式提供；这份语义已经确认，未普遍接线而已。

### 若需要，请补充以下对象／计量口径

- organisation/popularity：国家 Scope 的执政党值已有词条；进入具名党派块时读取哪个党派，见 S04。
- lost_national：词条规定丢失核心省份数 >= 阈值；“丢失”按所有权、控制权，还是某个历史／行为事实计算？
- region：Trigger 地区归属采用哪份定义？是否也限定 #SF-Editing 之前，还是允许全部具名地区？不自动继承地图边界规则。
- total_amount_of_planes/ships：按单架／单舰、编制单位、部队实体还是其他口径计数？
- total_ic/surrender_progress：读取哪个权威数值／比例口径？不自动换算百分数或加上下限。
- year/month/date：既有包含阈值规则保持，month 是当年月份；读取显式游戏时钟，不读取现实时间或猜默认日期。
- exists：已声明国家定义与世界中活跃国家是否同一种“存在”事实？若有差异请说明。

**你的补充／修订：**lost_national的丢失按所有权计算；region允许全部具名地区，不自动继承地图边界规则；total_amount_of_planes/ships按单架／单舰计算；total_ic/surrender_progress由对象提供具体的ic和投降度；exists检查该国家是否存在，若不存在或未声明则判定为假即可


## 4. Scope／集合选择器：按族定义

以下各族已由用户给出选择与聚合规则，按答复实现，不再按拼写猜测或重复要求定义。各条旧问题仅保留来源记录；党派族依后续指示暂缓。

### S01 `any_owned_province`

3 次；示例 [`Dillen-Game/events/belgium.txt:12`](Dillen-Game/events/belgium.txt#L12)。

请明确：是否只取当前国家拥有的省份，还是包含控制省份？是否任一成员满足就成立，集合为空如何处理？

**你的定义：**包含控制省份，任一成员满足就成立，集合为空则判定为假


### S02 `any_neighbor_province`

12 次；示例 [`Dillen-Game/events/belgium.txt:14`](Dillen-Game/events/belgium.txt#L14)。

请明确当前主体类型、邻接关系来源、是否含海上邻接／跨海通道，以及块内条件和空集合的规则。

**你的定义：**主体为某一region或province，邻接包含海上邻接和跨海通道，块内有任一成员满足就成立，空集判定为假


### S03 `any_neighbor_country`

1 次；示例 [`Dillen-Game/events/politicalevents.txt:1613`](Dillen-Game/events/politicalevents.txt#L1613)。

请明确国家邻接是按省份所有权、控制权还是单独关系取得；是否含海邻接；怎样聚合成员条件。进入此块仍保留显式 FROM/THIS 角色。

**你的定义：**按省份控制权取得，不含海邻接，任一满足则整体满足


### S04 党派／意识形态具名块

national_socialist 已在词条作为例子说明但未绑定；另有五个未定义块名。请选择党派、意识形态还是意识形态组；对象属于哪个国家；内部 organisation/popularity 读指定对象还是执政党；对象缺失如何处理。不按相似名称自动登记别名。

**你的统一定义：**


| 审查名 | 次数 | 来源示例 |
| --- | ---: | --- |
| `fascistic` | 5 | [`Dillen-Game/events/coups.txt:147`](Dillen-Game/events/coups.txt#L147) |
| `leninist` | 4 | [`Dillen-Game/events/coups.txt:82`](Dillen-Game/events/coups.txt#L82) |
| `stalinist` | 4 | [`Dillen-Game/events/coups.txt:114`](Dillen-Game/events/coups.txt#L114) |
| `social_conservative` | 1 | [`Dillen-Game/events/coups.txt:11`](Dillen-Game/events/coups.txt#L11) |
| `social_democrat` | 1 | [`Dillen-Game/events/coups.txt:46`](Dillen-Game/events/coups.txt#L46) |
| `national_socialist` | 5 | [`Dillen-Game/events/coups.txt:185`](Dillen-Game/events/coups.txt#L185) |

### S05 国家标识块候选

46 个三字母块名，仅按文本形态归组，不自动宣称都是已登记国家。请给统一选择规则：是否以标识选取国家后判断整块；从定义还是当前世界查找；未出现、已灭亡、标识未定义如何区别；大小写是否敏感。

**你的统一定义：**以标识选取国家后判断整块，从当前世界查找，未出现、已灭亡或标识未定义统一判定为假即可，可不区分大小写


| 审查名 | 次数 | 来源示例 |
| --- | ---: | --- |
| `chi` | 47 | [`Dillen-Game/events/naturaldisasters.txt:20`](Dillen-Game/events/naturaldisasters.txt#L20) |
| `chc` | 33 | [`Dillen-Game/events/naturaldisasters.txt:30`](Dillen-Game/events/naturaldisasters.txt#L30) |
| `usa` | 28 | [`Dillen-Game/events/navalbattlelost.txt:260`](Dillen-Game/events/navalbattlelost.txt#L260) |
| `ger` | 26 | [`Dillen-Game/events/battlelost.txt:3180`](Dillen-Game/events/battlelost.txt#L3180) |
| `jap` | 26 | [`Dillen-Game/events/battlelost.txt:3448`](Dillen-Game/events/battlelost.txt#L3448) |
| `sov` | 21 | [`Dillen-Game/events/battlelost.txt:1601`](Dillen-Game/events/battlelost.txt#L1601) |
| `cxb` | 19 | [`Dillen-Game/events/naturaldisasters.txt:33`](Dillen-Game/events/naturaldisasters.txt#L33) |
| `hol` | 14 | [`Dillen-Game/events/navalbattlelost.txt:1013`](Dillen-Game/events/navalbattlelost.txt#L1013) |
| `eng` | 13 | [`Dillen-Game/events/annexationofalbania.txt:87`](Dillen-Game/events/annexationofalbania.txt#L87) |
| `fra` | 13 | [`Dillen-Game/events/battlelost.txt:3221`](Dillen-Game/events/battlelost.txt#L3221) |
| `cgx` | 12 | [`Dillen-Game/events/battlelost.txt:3607`](Dillen-Game/events/battlelost.txt#L3607) |
| `csx` | 11 | [`Dillen-Game/events/naturaldisasters.txt:27`](Dillen-Game/events/naturaldisasters.txt#L27) |
| `cjc` | 10 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `csd` | 10 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `cyn` | 10 | [`Dillen-Game/events/naturaldisasters.txt:39`](Dillen-Game/events/naturaldisasters.txt#L39) |
| `pol` | 10 | [`Dillen-Game/events/battlelost.txt:3174`](Dillen-Game/events/battlelost.txt#L3174) |
| `por` | 10 | [`Dillen-Game/events/navalbattlelost.txt:1088`](Dillen-Game/events/navalbattlelost.txt#L1088) |
| `cdb` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `cgd` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `cnm` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `cqm` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `csc` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `csy` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `cxk` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `sik` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `sra` | 9 | [`Dillen-Game/events/sf_spansh.txt:14`](Dillen-Game/events/sf_spansh.txt#L14) |
| `tib` | 9 | [`Dillen-Game/events/sf_anti-japanese_politics.txt:195`](Dillen-Game/events/sf_anti-japanese_politics.txt#L195) |
| `ast` | 8 | [`Dillen-Game/events/navalbattlelost.txt:1197`](Dillen-Game/events/navalbattlelost.txt#L1197) |
| `fin` | 7 | [`Dillen-Game/events/finnishwinterwar.txt:164`](Dillen-Game/events/finnishwinterwar.txt#L164) |
| `prc` | 5 | [`Dillen-Game/events/sf_china_librate_war.txt:180`](Dillen-Game/events/sf_china_librate_war.txt#L180) |
| `vic` | 4 | [`Dillen-Game/events/battlelost.txt:3224`](Dillen-Game/events/battlelost.txt#L3224) |
| `ita` | 3 | [`Dillen-Game/events/navalbattlelost.txt:1280`](Dillen-Game/events/navalbattlelost.txt#L1280) |
| `crh` | 2 | [`Dillen-Game/events/sf_anti_jap_grat_wall.txt:143`](Dillen-Game/events/sf_anti_jap_grat_wall.txt#L143) |
| `spr` | 2 | [`Dillen-Game/events/sf_spansh.txt:236`](Dillen-Game/events/sf_spansh.txt#L236) |
| `unn` | 2 | [`Dillen-Game/events/sf_korea_war_event.txt:83`](Dillen-Game/events/sf_korea_war_event.txt#L83) |
| `wjw` | 2 | [`Dillen-Game/events/sf_japan_invasion_rentland#.txt:42`](Dillen-Game/events/sf_japan_invasion_rentland#.txt#L42) |
| `aus` | 1 | [`Dillen-Game/events/encirclement.txt:582`](Dillen-Game/events/encirclement.txt#L582) |
| `bel` | 1 | [`Dillen-Game/events/encirclement.txt:112`](Dillen-Game/events/encirclement.txt#L112) |
| `chb` | 1 | [`Dillen-Game/events/sf_badnews_war.txt:45`](Dillen-Game/events/sf_badnews_war.txt#L45) |
| `cjs` | 1 | [`Dillen-Game/events/sf_japan_massacring.txt:101`](Dillen-Game/events/sf_japan_massacring.txt#L101) |
| `cze` | 1 | [`Dillen-Game/events/encirclement.txt:906`](Dillen-Game/events/encirclement.txt#L906) |
| `hun` | 1 | [`Dillen-Game/events/encirclement.txt:214`](Dillen-Game/events/encirclement.txt#L214) |
| `lit` | 1 | [`Dillen-Game/events/encirclement.txt:939`](Dillen-Game/events/encirclement.txt#L939) |
| `man` | 1 | [`Dillen-Game/events/changkufentincident.txt:13`](Dillen-Game/events/changkufentincident.txt#L13) |
| `spa` | 1 | [`Dillen-Game/events/spanishcivilwar.txt:293`](Dillen-Game/events/spanishcivilwar.txt#L293) |
| `swe` | 1 | [`Dillen-Game/events/finnishwinterwar.txt:354`](Dillen-Game/events/finnishwinterwar.txt#L354) |

### S06 数字块键候选

22 个数字块名。是否按显式省份标识选择省份；从定义还是当前世界查找；未知／未加载省份怎么处理？不能默认原文数字就是内部 Entity ID。

**你的统一定义：**按显式省份表示查找省份，因为此province id为固定权威数值，所以从当前世界查找即可，未知或未加载省份则统一判定为假


| 审查名 | 次数 | 来源示例 |
| --- | ---: | --- |
| `4530` | 2 | [`Dillen-Game/events/newsevents.txt:53`](Dillen-Game/events/newsevents.txt#L53) |
| `1409` | 1 | [`Dillen-Game/events/newsevents.txt:317`](Dillen-Game/events/newsevents.txt#L317) |
| `1861` | 1 | [`Dillen-Game/events/newsevents.txt:383`](Dillen-Game/events/newsevents.txt#L383) |
| `1910` | 1 | [`Dillen-Game/events/belgium.txt:83`](Dillen-Game/events/belgium.txt#L83) |
| `1964` | 1 | [`Dillen-Game/events/newsevents.txt:229`](Dillen-Game/events/newsevents.txt#L229) |
| `2081` | 1 | [`Dillen-Game/events/belgium.txt:84`](Dillen-Game/events/belgium.txt#L84) |
| `2197` | 1 | [`Dillen-Game/events/belgium.txt:55`](Dillen-Game/events/belgium.txt#L55) |
| `2311` | 1 | [`Dillen-Game/events/belgium.txt:54`](Dillen-Game/events/belgium.txt#L54) |
| `2822` | 1 | [`Dillen-Game/events/maginotsudeten.txt:93`](Dillen-Game/events/maginotsudeten.txt#L93) |
| `2857` | 1 | [`Dillen-Game/events/newsevents.txt:361`](Dillen-Game/events/newsevents.txt#L361) |
| `3150` | 1 | [`Dillen-Game/events/maginotsudeten.txt:22`](Dillen-Game/events/maginotsudeten.txt#L22) |
| `4279` | 1 | [`Dillen-Game/events/newsevents.txt:295`](Dillen-Game/events/newsevents.txt#L295) |
| `4694` | 1 | [`Dillen-Game/events/newsevents.txt:471`](Dillen-Game/events/newsevents.txt#L471) |
| `5611` | 1 | [`Dillen-Game/events/newsevents.txt:251`](Dillen-Game/events/newsevents.txt#L251) |
| `5719` | 1 | [`Dillen-Game/events/sf_china_librate_war.txt:311`](Dillen-Game/events/sf_china_librate_war.txt#L311) |
| `5728` | 1 | [`Dillen-Game/events/sf_china_librate_war.txt:302`](Dillen-Game/events/sf_china_librate_war.txt#L302) |
| `5746` | 1 | [`Dillen-Game/events/sf_china_librate_war.txt:308`](Dillen-Game/events/sf_china_librate_war.txt#L308) |
| `5757` | 1 | [`Dillen-Game/events/sf_china_librate_war.txt:305`](Dillen-Game/events/sf_china_librate_war.txt#L305) |
| `5825` | 1 | [`Dillen-Game/events/newsevents.txt:449`](Dillen-Game/events/newsevents.txt#L449) |
| `6394` | 1 | [`Dillen-Game/events/newsevents.txt:405`](Dillen-Game/events/newsevents.txt#L405) |
| `782` | 1 | [`Dillen-Game/events/newsevents.txt:339`](Dillen-Game/events/newsevents.txt#L339) |
| `7989` | 1 | [`Dillen-Game/events/newsevents.txt:427`](Dillen-Game/events/newsevents.txt#L427) |

### S07 地区／具名集合块候选

7 个具名块。请说明引用哪种定义与集合、按任一／全部／计数或何种规则聚合、空集合／重复成员／重叠地区如何处理，以及 #SF-Editing 后的定义是否参与 Trigger。不能仅凭地图边界推导。

**你的统一定义：**直接读取 region.txt 中 rehe_region 的省份列表，当全部province均被控制时则判定为真。#SF-Editing 后的地区虽然不画地图边界，事件条件仍允许引用，同一省份重复列出只算一次，不同地区包含同一省份不影响判定。如果地区没有省份，条件判定为不满足即可。


| 审查名 | 次数 | 来源示例 |
| --- | ---: | --- |
| `rehe_region` | 14 | [`Dillen-Game/events/sf_anti_jap_grat_wall.txt:25`](Dillen-Game/events/sf_anti_jap_grat_wall.txt#L25) |
| `hebei_region` | 6 | [`Dillen-Game/events/sf_northchina_selfgov_1936.txt:83`](Dillen-Game/events/sf_northchina_selfgov_1936.txt#L83) |
| `finland_etela_kannas` | 2 | [`Dillen-Game/events/finnishwinterwar.txt:153`](Dillen-Game/events/finnishwinterwar.txt#L153) |
| `finland_raja_karjala` | 2 | [`Dillen-Game/events/finnishwinterwar.txt:154`](Dillen-Game/events/finnishwinterwar.txt#L154) |
| `northeast_anti_japanese_united_army_base` | 2 | [`Dillen-Game/events/sf_northeast_anti_japanese_united_army.txt:46`](Dillen-Game/events/sf_northeast_anti_japanese_united_army.txt#L46) |
| `fujian_region` | 1 | [`Dillen-Game/events/sf_fujian_event.txt:10`](Dillen-Game/events/sf_fujian_event.txt#L10) |
| `manchu_china_region` | 1 | [`Dillen-Game/events/sf_northeast_anti_japanese_united_army.txt:47`](Dillen-Game/events/sf_northeast_anti_japanese_united_army.txt#L47) |

## 5. 根词条歧义及当前语料未观察到的项目

未在本轮 Event Trigger 快照中观察到，不等于其他入口、后续文本或 MOD 不会使用。

### A01 `manpower_percentage`

原词条含“人力百分比（人力增长？）”。请明确分子／分母或增长口径、0–1／0–100／其他尺度及比较规则。

**你的定义：**不确定，暂不使用


### A02 `max_manpower`／`max_manpower_greater_than`

两项均标“不确定”。请分别定义读取的量和 `=` 的含义；是否显式同义？不能凭 greater_than 的名字猜成严格大于。

**max_manpower 的定义：**不确定，暂不使用

**max_manpower_greater_than 的定义：**不确定，暂不使用

**二者关系：**


### A03 `exist`／`exists`

标题为 exist，示例和真实 Event 为 exists。请确认规范拼写及是否支持显式别名；不会自动登记。

**你的定义：**以事件内采用为主，不存在别名


### A04 `total_offensives`

描述是进攻战役数，但示例写成 total_defensives。请确认规范拼写、取值对象和比较规则。

**你的定义：**改为防御战役数，数值大于等于=后数值则判定为真


### A05 可选的其他口径补充

- num_of_ports 与 total_num_of_ports 是否同义，若不同各自计数范围是什么？    **同义**
- unit_has_leader 的“每一个”、unit_in_battle 的“任意”在没有单位时怎样判断？      **判断为假**
- has_province_modifier 的词条写“省份变量”，示例是 modifier 名称；请区别修饰项和普通脚本变量。
- relation 的 who 支持哪些显式对象引用，关系方向和缺失数值怎样处理？词条已给出的 >= 语义不另猜。

**你的补充：**num_of_ports 与 total_num_of_ports **同义**；unit_has_leader 的“每一个”、unit_in_battle 的“任意”在没有单位时**判断为假**；modifier修饰处理即可，词条内写的不严谨；who仅支持国家tag和this、from，关系方向由主体指向受体，数值缺失判定为假


### 未在当前 Event 快照观察到且未声明的根词条（45 个标题）

保留现有完整说明供修订，不要求重新写已有定义。歧义项在 A01–A05 留了单独填写位置；已绑定 is_core/owned_by 不混入本表。

| 标题 | 已有描述／示例 | 来源 | 你的修订 |
| --- | --- | --- | --- |
| `exist` | 如果该国家存在 举例: exists = 国家代码 | [`条件类词条.txt:6`](条件类词条.txt#L6) |  |
| `is_possible_vassal` | 如果该国家是/否可以被释放成为傀儡国则返回真值 举例: is_possible_vassal = yes / no | [`条件类词条.txt:18`](条件类词条.txt#L18) |  |
| `is_subject` | 如果该国家是/否傀儡国则返回真值 举例: is_subject = yes / no | [`条件类词条.txt:22`](条件类词条.txt#L22) |  |
| `is_threatened` | 如果该国家是/否感觉被威胁则返回真值 举例: is_threatened = yes / no | [`条件类词条.txt:26`](条件类词条.txt#L26) |  |
| `lost_IC` | 如果该国家的浪费IC等于或者超越这个数值则返回真值 举例: lost_IC = x | [`条件类词条.txt:30`](条件类词条.txt#L30) |  |
| `manpower` | 如果该国家的人力等于或者超越这个数值则返回真值 举例: manpower = x | [`条件类词条.txt:38`](条件类词条.txt#L38) |  |
| `manpower_percentage` | 如果该国家的人力百分比（人力增长？）等于或者超越这个数值则返回真值 举例: manpower_percentage = x | [`条件类词条.txt:42`](条件类词条.txt#L42) |  |
| `max_manpower` | 如果该国家的最大人力等于或者超越这个数值则返回真值（不确定） 原文：Returns true if the country’s maximum manpower is equal to x or higher. 举例: max_manpower = x | [`条件类词条.txt:46`](条件类词条.txt#L46) |  |
| `max_manpower_greater_than` | 如果该国家的最大人力等于或者超越这个数值则返回真值（不确定） 原文：Returns true if the country’s maximum number of manpower is equal to x or more. 举例: max_manpower_greater_than = x | [`条件类词条.txt:51`](条件类词条.txt#L51) |  |
| `minister_alive` | 如果存在该部长则返回真值 举例: minister_alive = “部长序号” | [`条件类词条.txt:60`](条件类词条.txt#L60) |  |
| `military_access` | 如果该国家拥有某国的军事通行权则返回真值 举例: military_access = tag | [`条件类词条.txt:64`](条件类词条.txt#L64) |  |
| `money` | 如果该国家的金钱等于或者超越这个数值则返回真值 举例: money = x | [`条件类词条.txt:68`](条件类词条.txt#L68) |  |
| `neighbour` | 如果该国家与某国家邻接则返回真值 举例: neighbour = tag | [`条件类词条.txt:76`](条件类词条.txt#L76) |  |
| `neutrality` | 如果该国家的中立性等于或者超越这个数值则返回真值 举例: neutrality = x | [`条件类词条.txt:80`](条件类词条.txt#L80) |  |
| `non_aggression_pact` | 如果该国家与某国家有互不侵犯条约则返回真值 举例: non_aggression_pact = tag | [`条件类词条.txt:84`](条件类词条.txt#L84) |  |
| `num_in_faction` | 如果某阵营的国家数目等于或者超越这个数值则返回真值 举例: num_in_faction = x | [`条件类词条.txt:88`](条件类词条.txt#L88) |  |
| `num_of_allies` | 如果该国家的盟友数目等于或者超越这个数值则返回真值 举例: num_of_allies = x | [`条件类词条.txt:92`](条件类词条.txt#L92) |  |
| `num_of_cities` | 如果该国家的城市地形数目等于或者超越这个数值则返回真值 举例: num_of_cities = x | [`条件类词条.txt:96`](条件类词条.txt#L96) |  |
| `num_of_convoys` | 如果该国家的运输舰数目等于或者超越这个数值则返回真值 举例: num_of_convoys = x | [`条件类词条.txt:100`](条件类词条.txt#L100) |  |
| `num_of_ports` | 如果该国家的港口数目等于或者超越这个数值则返回真值 举例: num_of_ports = x | [`条件类词条.txt:104`](条件类词条.txt#L104) |  |
| `relation` | 如果该国家与某国家的关系数值等于或者超越这个数值则返回真值 举例: relation = { who = tag value = y } | [`条件类词条.txt:132`](条件类词条.txt#L132) |  |
| `revolt_percentage` | 如果该国家的叛乱比例等于或者超越这个数值则返回真值 举例: revolt_percentage = x | [`条件类词条.txt:136`](条件类词条.txt#L136) |  |
| `strat_allies_impact` | 如果该国家因为盟友带来的战略影响等于或者超越这个数值则返回真值 举例: strat_allies_impact = x | [`条件类词条.txt:140`](条件类词条.txt#L140) |  |
| `strat_bomb_impact` | 如果该国家因为轰炸带来的战略影响等于或者超越这个数值则返回真值 举例: strat_bomb_impact = x | [`条件类词条.txt:144`](条件类词条.txt#L144) |  |
| `strat_convoy_impact` | 如果该国家因为运输舰带来的战略影响等于或者超越这个数值则返回真值 举例: strat_convoy_impact = x | [`条件类词条.txt:148`](条件类词条.txt#L148) |  |
| `threat` | 如果该国家的威胁等于或者超越这个数值则返回真值 举例: threat = x | [`条件类词条.txt:160`](条件类词条.txt#L160) |  |
| `total_amount_of_divisions` | 如果该国家的师级单位等于或者超越这个数值则返回真值 举例: total_amount_of_divisions = x | [`条件类词条.txt:164`](条件类词条.txt#L164) |  |
| `total_defensives` | 如果该国家正在进行的防御战役数目等于或者超越这个数值则返回真值 举例: total_defensives = x | [`条件类词条.txt:176`](条件类词条.txt#L176) |  |
| `total_num_of_ports` | 如果该国家的港口数目等于或者超越这个数值则返回真值 举例: total_num_of_ports = x | [`条件类词条.txt:184`](条件类词条.txt#L184) |  |
| `total_offensives` | 如果该国家正在进行的进攻战役数目等于或者超越这个数值则返回真值 举例: total_defensives = x | [`条件类词条.txt:188`](条件类词条.txt#L188) |  |
| `total_of_ours_sunk` | 如果该国家被击沉的舰船数目等于或者超越这个数值则返回真值. 举例: total_of_ours_sunk = x | [`条件类词条.txt:192`](条件类词条.txt#L192) |  |
| `total_sea_battles` | 如果该国家曾经经历的海战数目等于或者超越这个数值则返回真值 举例: total_sea_battles = x | [`条件类词条.txt:196`](条件类词条.txt#L196) |  |
| `total_sunk_by_us` | 如果该国家击沉的舰船数目等于或者超越这个数值则返回真值. 举例: total_sunk_by_us = x | [`条件类词条.txt:200`](条件类词条.txt#L200) |  |
| `total_we_bomb` | 如果该国家正在被轰炸的省份数目等于或者超越这个数值则返回真值 举例: total_we_bomb = x | [`条件类词条.txt:204`](条件类词条.txt#L204) |  |
| `unit_has_leader` | 如果该国家的每一个单位都拥有将领则返回真值 举例: unit_has_leader = yes / no | [`条件类词条.txt:212`](条件类词条.txt#L212) |  |
| `unit_in_battle` | 如果该国家的任意单位正在战斗则返回真值 举例: unit_in_battle = yes / no | [`条件类词条.txt:216`](条件类词条.txt#L216) |  |
| `war_exhaustion` | 如果该国家的战争厌倦度（War Exhaustion）等于或者超越这个数值则返回真值 举例: war_exhaustion = x | [`条件类词条.txt:228`](条件类词条.txt#L228) |  |
| `continent` | 如果该省份位于该大陆中则返回真值 举例: continent = “name of continent” | [`条件类词条.txt:238`](条件类词条.txt#L238) |  |
| `empty` | 如果该省份没有单位则返回真值 举例: empty = yes / no | [`条件类词条.txt:246`](条件类词条.txt#L246) |  |
| `has_building` | 如果该省份有一种特定的建筑则返回真值 举例: has_building = “building type” | [`条件类词条.txt:250`](条件类词条.txt#L250) |  |
| `has_province_modifier` | 如果该省份有一种特定的省份变量则返回真值 举例: has_province_modifier = “name of modifer” | [`条件类词条.txt:254`](条件类词条.txt#L254) |  |
| `is_blockaded` | 如果该省份被封锁则返回真值 举例: is_blockaded = yes / no | [`条件类词条.txt:258`](条件类词条.txt#L258) |  |
| `is_capital` | 如果该省份是首都则返回真值 举例: is_capital = yes / no | [`条件类词条.txt:262`](条件类词条.txt#L262) |  |
| `nationalism` | 如果该省份的民族主义等于或者超越这个数值则返回真值 举例: nationalism = x | [`条件类词条.txt:266`](条件类词条.txt#L266) |  |
| `port` | 如果该省份是港口则返回真值 举例: port = yes / no | [`条件类词条.txt:274`](条件类词条.txt#L274) |  |

## 6. 后续使用边界

- 原始观察中的 which/value 属于 T03 的复合参数，不另外当两条 Trigger。
- coup_by、set_country_flag、set_variable 等 Effect 不列入本表；同名 Trigger 与 Effect 不自动共享比较／赋值语义。
- FROM/THIS 块式角色已确认，不表示带 FROM/THIS 标量参数的全部操作已完成 Reference 接线。
- 填写定义不等于已经有初始化、派生计算和可执行登记；不以默认零／false或空操作冒充支持。
- token-only 恢复文件不进入完整语义统计；本表不自动修复其文法。
- 你填写后按确认规则逐项接线；运行验证依照你指定的时机集中进行。

来源：`条件类词条.txt`；`Project-Dillen/debug/native_event_trigger_glossary_20261012.tsv`；当前 `Dillen-Game/events/source_layout.dsource`；对话中已经确认的规则。

## 7. 2026-10-13 接线进展与补充确认

本节不覆盖你在各条填写的定义。清单已补充大量规则；先前的“未定义”分类是填写前的观察，不再代表这些条目仍未获定义。定义明确、声明接线、权威数据初始化、运行验收分开记录。

- T06 后续确认：dissent 读取当前 Scope 的国家，不读取玩家国家；`=` 为大于等于。通用 Event 和专用舰队布局均已声明该阈值规则，GUI 玩家模板身份不受影响。
- T03 后续确认：变量归属当前 Scope，允许一位小数；未赋值的变量条件为假。`set_variable` 直接赋值；`change_variable` 缺失键先以 0 初始化，再执行增减，已有值不重置。参数和初始化值均由 `.dsource` 声明，超出精度不静默取整。
- 已接线：has_country_flag、has_province_flag、has_global_flag、check_variable；Effect 的 set_country_flag、clr_country_flag、set_province_flag、set_global_flag、clr_global_flag、set_variable、change_variable、government。国家／省份旗标沿当前 Entity 归属，全局旗标只读显式 world 角色；名称保留大小写。
- S04 后续确认：党派对象的具体机制尚未确定，暂不接入，也不以政府类型代替。T07/T08 的意识形态静态内容仍待你补充。
- 旗标／变量 Component 要由权威主体显式装配；空 Object 是存储容器，不定义任何具名变量。缺失容器不伪造为完整世界状态。history 的 set_country_flag/set_province_flag 初始化仍需声明式状态入口，未借 Event Effect 绕过历史加载。
- 本轮未运行构建、探针、CTest 或窗口测试；新增用例留在既有测试文件，等你指定时集中执行。旧统计不作为本轮覆盖率。

### 契约确认与剩余细节

1. **已确认并接线：**T20 land_fort 读当前省份 Scope 的要塞等级，`=` 为大于等于。建筑 levels 容器中无该键判假，不构造国家聚合指标；容器／主体缺失仍报状态诊断，未发明正式初值。
2. T04/T05 “没有战斗上下文时忽略触发”是否表示本次条件为假／事件不触发，而不是删除该条件后继续放行？省份多人参与数并列的选择规则也尚未定义，暂不接入战斗派生状态。
3. **已确认并接线：**random_list 按总权重归一化，不受 100 限制。用户采用显式持久化 RNG 流、选择与分支同笔事务、失败不消耗流、缺失流严格报错的规则。当前原生布局声明整数字面权重与 dillen.events.effects 流；零权重不选中，全零／负数／空列表／总和溢出拒绝。随机种子及流的创建仍由权威初始化显式提供，不自动创建全局流，也不按旧词条补“不执行”的百分比余项。
4. 建筑增级注明最高 10，但未说明超限／负等级是拒绝还是截断；未擅自选择。
5. add_country_modifier 已确认 duration=-1 为永久、同主体同名永久实例重复添加幂等。本批仅接 us_new_deal 的类型化静态引用，不实现经济公式。缺省 duration、有限期时钟、add_province_modifier 与 remove 规则仍未定义，不隐含放行。
6. create_vassal 的“目标国家的傀儡”方向不明确；release_vassal 的“无效语句”和 random_owned 的旧引擎重复调用缺陷不自动转为 Dillen 空操作或限制。
7. clr_province_flag 未见于新效果词条；没有仅按拼写类比接受。cir_global_flag、war_exhuastion 等拼写也不自动登记为别名。

国家／省份／地区具名 Scope 的选择规则已获定义；2026-11-08 已接动态身份与完整 region.txt 集合导入，不复用仅为地图边界裁剪的地区集合。省份邻接等剩余实现继续按已确认规则推进，不把缺少实现称为缺少用户定义。

本次进一步接入 land_fort 与 random_list 的声明式语义，复用同一 Semantic IR 和 RNG 事务／存档状态；不等于完成所有建筑 Effect、随机百分比块、AI Policy、具名省份 Scope 或事件语义重放。新增用例未运行，验证时机仍听用户安排。

### 已定义项目的实现责任

2026-11-08 增量：S05 国家键与 S06 数字省份键已通过公共声明接入原有 EntityType Query/身份字段过滤，Decision 复用 Event 操作符；支持国家键大小写归一化、当前世界缺失目标判假及非活跃目标过滤。随后接入 S01 所有权／控制权并集的 exists、S03 按控制权取非海省邻国且排除自身及非活跃国家、S07 全量地区 Definition 与去重成员关系。具名地区按非空且全部成员满足判断；只接受已登记的地区键，不用宽泛匹配将未知业务块放行。S02 已合并双向栅格邻接与原始 adjacencies.csv 明示连接；该表 river 连接另供陆邻国使用，sea/canal 不当陆邻接。没有由静态连接推导通行、外交或运河控制机制。集合语义有既有回归，正式 Event 1001/1002 不含大集合，仍不能用它们的主世界 GUI 通过结果声称任意大集合预算已验收，详见 `Project-Dillen/NATIVE_INTEGRATION_CHECKPOINT.md`。

国家标识（S05）、省份 ID（S06）、具名地区（S07）、owned/neighbor 集合（S01—S03）、Modifier（T10 及补充词条）、人物任职（T11/T12）均已有用户定义。未接线是实现任务，不是待用户补定义；不能继续用“缺机制契约”笼统搁置这些已明确的 Trigger。

- 国家与省份查当前世界，未知／未出现／已灭亡或未加载按对应定义判假，原文省份 ID 不当内部 Entity ID。
- 地区读完整 region.txt，包括 #SF-Editing 后定义；省份去重、地区重叠不互相排斥、全部成员满足且空集合为假，不借用地图边界裁剪集合。
- 2026-11-08 用户进一步确认：`peace`（114 处）与 `ai_prio`（30 处）保留为地区静态标记，不改变成员与全称规则；Trigger 成员仅取数字省份 ID。损坏键的原字节保持不变，内部身份通过内容声明显式转义，不改游戏原文或推定标记机制。
- any_owned_province 包含控制省份，any_neighbor_province 包含海邻接及跨海通道，any_neighbor_country 按控制权取陆邻接；各族按用户的任一／空集规则处理。
- 2026-11-08 后续接线：省份邻接合并双向栅格边界与 `adjacencies.csv` 明示连接，sea/river/canal 原文类型、Through、Comment 均保留；河流连接另供陆邻国查询，不将运河通行机制或外交访问规则推定为已实现。11 种已有建筑等级、energy、流亡政府和经用户确认的 neutrality / national_unity 已声明读取；缺失数值不补零。
- 同轮确认：`secede_province` 同时移交所有权与控制权，原／新所有者的 active 与变更同笔维护；核心关系独立。neutrality / national_unity 仅保存明确历史 Decimal，Effect 加减不隐含上下限。正式 Event 1001/1002 新增独立 option_id；显示用 name 保留。
- Modifier 判定当前是否有效，过期／未初始化／缺失为假。查询规则已明确；新增／移除 Effect 的其他未给出的细节与此分开，不重复询问同一规则。
- head_of_state/head_of_government 已按明确规则接入通用 Event 声明：沿当前国家对应的当前任职关系比较人物的稳定原文 source_id。无对应人物或任职关系为假，不推断姓名，不将数字当内部 Entity ID，不另存国家上的任职者编号副本。

2026-10-16 状态核对：人物身份、静态资料引用与十类任职关系已接入权威历史初始化，缺失人物显式列出；不再将整项底座列为未接入。国家／省份／具名地区及集合 Scope、Modifier 查询仍需继续完成实现。随后恢复接线：Decision 已通过 operators_from 复用 Event 声明，原生世界入口仅挂载已有旗标交互验收样本；不表示全部交互已接入。用户确认 potential 控制可见、allow 控制可用且提交同时重验，显式空根块为真、字段缺失报错。新源码与回归用例尚未构建运行，不宣称已全部验收。
