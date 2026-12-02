# 白和：GUI/结算接口 v1

本接口只处理不割让所有权的普通外交和谈。它不是投降、吞并、执行 CB、为同盟谈判或通用的结束战争。没有合格 war 或发报凭据是正常状态：不发单、不代答。不要修改旧 offer 的 kind 或复用其 respond。

## 冻结的调用

命名空间为 `dillen.diplomacy.white_peace`。以下角色均为显式实体 ID、exactly_one；宿主须另外核实 subject 是有权操作的玩家国。

| program | subject | roles | 查询 / 提交 |
|---|---|---|---|
| `::terms` | 发起国 | `recipient: dillen.country`, `war: dillen.war` | 只读 `eligible`，不能当发送资格 |
| `::propose` | 发起国 | 同上，加 `channel: dillen.diplomacy.dispatch_pair` | `trigger` 为真才允许默认 entry；没有 option |
| `::respond` | 收件国 | `sender: dillen.country`, `war: dillen.war`, `offer: dillen.diplomacy.white_peace` | `trigger` 管拒绝；`can_accept` 管接受；option ID 为 `reject` / `accept` |

列表以 offer 实例 ID 为行键；从该行读取两个国家和具体 war ID，一起冻结。切换国家/战争/行或重载，不可把重新查询到的同名对象替换进旧命令。没有唯一 channel 时不要提交带空角色的命令。UI 不写时钟、资格、目标、省份或回执。

## 字段与责任

| 实体 / v1 component | 字段 | 含义 |
|---|---|---|
| `dillen.diplomacy.white_peace` / `dillen.diplomacy.white_peace_state` | `sender`, `receiver`, `war` | 分别为 country、country、war 的实体引用；由发送事务绑定，终态仍保留 |
| 同上 | `status` | 模板默认 `unissued`；已发为 `pending`；终态 `accepted`、`rejected` 或 `expired` |
| 同上 | `created_units`, `answered_units`, `expired_units` | 世界绝对游戏小时，整数；未设置为 -1。超时只记清理时间，不记答复时间。收件箱按 receiver + pending 过滤，按钮另查答复程序 |
| `dillen.diplomacy.dispatch_pair` / `dillen.diplomacy.dispatch_window` | `sender`, `receiver` | 同样是 country 引用，**有方向**；每个方向只能有一个权威实例 |
| 同上 | `verified_units` | 整数，默认 -1；须由共享外交派遣状态的生产者核实到当前时刻 |
| 同上 | `enroute_until` | 可缺省整数，缺省不是 0。现在必须严格晚于该值才能发送；发出后同事务记为现在 + 168 原生日期单位（24 单位/日） |

两个模板 `dillen.diplomacy.white_peace.runtime`、`dillen.diplomacy.dispatch_window.runtime` 均不初始实例化。普通提议发出会登记同方向的在途期限，但不据此签发 `verified_units`。要实际开放白和发送，仍须由涵盖该方向外交派遣的权威生产者核实到当前时间；不能用“本地没有 pending”替代。原生没有本操作专用的点数扣费或拒绝退款证据，不借用通行/同盟定价。

注册由 root 负责人合并：在 `required_components` 锁定上述两个 component（均 v1）；在 `required_context_programs` 锁定 `dillen.diplomacy.white_peace::terms`、`dillen.diplomacy.white_peace::propose`、`dillen.diplomacy.white_peace::respond`。两个模板由 `required_entity_definitions = { all = yes }` 涵盖。与普通提议共用 `dillen.diplomacy.offer_lifecycle::expire_daily`，在全局跨日时调用一次，无白和专用启动或每日程序。不要要求开局存在 offer、channel 或合格国家对。

从发出到第 96 游戏小时（含）可以答复。第 97 小时起，即使仍为 pending、或命令是在期限内选定，接受及拒绝在提交时均失败，不改 war、省份或费用。下一次全局每日清理只把 pending 行登记为 expired；重复清理不改时间，不经过拒绝分支。

## 可证明的无让步子集

- 两个不同活动、非流亡、无阵营国家；所指 war 恰一攻一守，两个签署者恰占相反侧。两国若还在另一场战争中互为敌国，拒绝；不影响其各自与第三国的战争。
- 本版只识别现有事件 `war` 写出的运行时记录：`war.state.key = runtime`，`values` 恰含 `goal = conquer`、匹配实际攻方的 `attacker` 引用、匹配实际守方的 `defender` 引用。普通协议和平清掉这条双方目标，不执行投降路径的征服效果。未知或额外条款、目标错配、历史目标缺失全部拒绝；**不是**把历史投影中没有 goal 当成无条件白和。
- 对两国所有领土核实所有者和控制者唯一；不在本国控制下而有任何非所有者核心声明时拒绝，不能把应裁决所有权的情形当成只退控制。此条件比原版宽泛的媾和保守；不代表有第三国核心永远禁止和谈。
- 同一 war 只许一笔 pending，不分发起方向。接受时重新检查以上条件、绑定身份和当前状态。接受的同一事务只归还“A 拥有/B 控制”和“B 拥有/A 控制”的控制边，移除该 war 的两条成员边、清除已核实的三字段目标记录、写接受回执；不销毁 war 身份。第三国所有/控制的领土、所有核心权、其他战争、余额、关系及威胁不写。拒绝只写该 offer 的终态与答复时间；双方仍交战。若仅和谈资格失效，未超时的单仍可拒绝；若提议已超时，按通用提议契约不进入接受或拒绝结算，不改变战争或省份状态。

## 依据及验收

参考样本 SHA-256 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。phase_07/diplomacy.txt 二；phase_03/war_runtime_integration.txt 八；phase_04/surrender_and_war_end.txt 七.4。保留代码：00A41330 / 00A41370 分别检验有效与可选；00A41E30 汇总双方领土结果，两张让步表均空走 PEACENEWWITHE（00A420B4）；005038A0/004A36C0 为不能忽略的所有权候选/变更；00A3F710 仅接受分支结算，004E7190 归还控制，移除成员清理目标。常规和平不是 004E9220 → 0047A950 的投降/完成目标路径。00A0E120 + 00A4A550 对未答复派遣写入有向关系截止期，004E3ED0 与当前日期比较；这不是外交点费用。

原生 country_diplomacy.gui 的 diploaction_list/diploactionentry 和 eu3dialog.gui 的答复控件仅是展示。diplomacy.csv 的 PEACENEWDESC/PEACEREQDESC 同时容纳 RESULT，PEACENEWWITHE 与 PEACENEWPROVUS/THEM 是不同结果，不能从按钮推断必然白和。六份历史战争原文都含 war_goal，现在由 history/wars/source_layout.dsource 按日期和原顺序保存到 dillen.war.state.history_goals。保存声明不代表目标可结算，不能把这份列表等同于白和资格、当前唯一目标或整场和平。

集成验收应覆盖：反向发单去重；冒用收件人/war/offer；同日外交在途的严格边界；待答后出现新参战国、新目标或领土主张；双方互占返还、第三方占领保留；拒绝/重载/重放接受均不重复结算。没有共享派遣凭据时，正式世界仍应正常启动，发送保持不可用。
