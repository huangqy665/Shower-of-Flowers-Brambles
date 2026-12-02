# 双边外交桥接契约

军事和约和贸易需要保存战争或交易条款身份，不使用普通无条款提议入口。普通 AI 的评分来源见 `Project-Dillen/docs/round12-13/DIPLOMACY_SCORE_PROPOSAL.md`，尚未确认的评分不得用于自动答复。

| 冻结的原生 program | subject | 必填角色 | option |
|---|---|---|---|
| `dillen.diplomacy.offer::alliance` | 当前玩家国（发件人） | `recipient: dillen.country` | 无 |
| `dillen.diplomacy.offer::request_access` | 同上（申请通行方） | 同上（授权方） | 无 |
| `dillen.diplomacy.offer::offer_access` | 同上（提出给予通行方） | 同上（将取得权利方） | 无 |
| `dillen.diplomacy.offer::non_aggression` | 同上 | 同上 | 无 |
| `dillen.diplomacy.offer::respond` | 当前玩家国（收件人） | `offer: dillen.diplomacy.offer` | `accept` 或 `reject` |

冻结 subject、role 实例 ID 和 option，不按当前选中国家、行号或种类重查替换目标。答复必须指向当时那一笔 offer，而不是另一笔相同类型提议。旧的 passage grant 是玩家主动授予对方通行的单方动作，不是 request_access。

查询：从国家沿 `dillen.diplomacy.offer_recipient` 的 incoming 得收件，沿 `dillen.diplomacy.offer_sender` 的 incoming 得发件；两者皆为 0..many。行键为 offer 实体 ID，类型 `dillen.diplomacy.offer`。读取 `dillen.diplomacy.offer_state` v1：`kind`（alliance/request_access/offer_access/non_aggression）、`status`（pending/accepted/rejected/expired）。收件箱过滤 pending；能否答复另查程序，不凭 status 推断。沿两种关系的 outgoing 各得唯一一国。不可由 GUI 写状态、协议边或根据 AI 分数代答。

## 查询与提交

- 发送按钮查该 program 的 `trigger`（含去重）。`eligible` 只查双边条件，不阻止该笔待答复提议自身的结算。发送均用默认 entry，不传 option。
- 答复按钮查 `respond.trigger`（可拒绝）或 `respond.can_accept`（可接受）。两者都要绑定收件国和具体 offer。若仅接受条件失效而提议尚未超时，只禁用接受，仍可拒绝。提交时必须由宿主把主体绑定为有权操作的国家；角色匹配不是玩家身份认证。
- **普通提议与白和的答复时限均为 96 游戏小时（含边界）。** 读权威世界时钟；发件时间未知、在未来或已过 96 小时，接受和拒绝均不可执行。即使在期限内点选，提交时也重验；普通 AI 在评分和掷值前重验。迟到不按拒绝处理，不建协议、不改关系或战争、不退还已扣费用。
- 没有发件人撤回 pending 的程序；发件是只读回执，不能执行“取消”。AI 收件程序是内部入口，不绑定 GUI；它也只执行同一个 `respond(offer; accept|reject)`。
- `created_units`、`answered_units`、`expired_units` 为世界绝对日历单位整数，未登记为 -1。每日程序 `dillen.diplomacy.offer_lifecycle::expire_daily`（subject = `dillen.world.state`，无 role/option）只将严格超时的 pending 行改为 expired，并记实际清理时间；不填 answered_units、不再收费或退款，重复调用无副作用。需要由 root 锁定该程序，并由全局跨日入口调用；未到清理时点的迟到单也不可答复。
- 发送/接受共同检查：不同的两个活动国家、不是同一战争的敌对双方、拟建立关系尚不存在。缔盟和不侵犯查双向，也不允许反向重复待答复；请求通行按方向去重，允许相反请求并存。此外发件有独立的有向在途期：A→B 发出后至第 168 小时（含）不能再往该方向发送普通提议，即使已答复或超时；不阻挡 B→A、A→C 或及时答复。它不是答复截止期。
- 接受缔盟写双向 `dillen.diplomacy.alliance`；不侵犯写双向 `dillen.diplomacy.non_aggression`；请求通行只写 `dillen.diplomacy.military_access` 的 **申请国 → 授权国**。拒绝不写协议边。重验、协议边、终态和答复时间位于同一原生事务；校验失败不关闭提议、不作部分结算。
- 新建及重载均以权威世界的 offer 实体、组件和边为准，不重新派发提议或根据协议推断答复。无需国家模板收件箱字段；运行时实例键来自持久化世界序号。只承诺相同 ruleset fingerprint 的新存档，不提供旧规则集迁移。

## 费用与 AI

- **提议给予通行权**与旧 passage 的直接授予分开。按本地 OpenHOI3 的 `COfferRules.IsSelectable` 和 `CPacts.OfferAccess`：发起者要负担得起通行门槛（使用 request_access 价目），实际发送收费是明确的 0。双方不在同一真实阵营；接受仅建 **收件国 → 发件国** 通行边，关系变动 +10；拒绝不建边、不改变关系、不退款。不添加该种类的 AI 评分。与申请方反向发送的申请若要建立同一条边，视为重复；相反的权利不是重复。既有发单写入者登记派遣期限，不签发白和凭据。

- 发起事务按种类从发件国 `dillen.country.stockpiles.amounts.diplo_influence`（decimal）扣费并在提议上保存 `influence_paid`。三种收费请求对应 JOIN_ALLIANCE_INFLUENCE_COST=5、MILACCESS_INFLUENCE_COST=1、NAP_JOIN_INFLUENCE_COST=5；提议给予另有实扣 0 的记录。无余额字段、余额不足或重复发送不建单、不扣钱。接受不再要求剩余余额够付第二遍；仅请求通行被拒时，原额退给原发件人，不重查价目表、不回滚其间其他支出。依据为 phase_06 的执行槽，通行拒绝分支可直接核对 `00a231f0.c` 的 +18==1 与 +A88 加款。
- 缔盟选项检查非流亡目标和双方有效中立度 ≤25。尚无有效中立度的完整生产者：phase_04 日更新 d 的有效值是基础值减非负威胁后钳制。因此已知基础值 ≤25 足以通过；高于 25 或缺值时不猜威胁，暂不能通过。不把基础值当有效值。缔盟／不侵犯的附庸条件依后续 phase_10 对 +F34/+F3C 的校正：发件人非附庸，收件人为独立国或发件人自己的附庸。
- `dillen.diplomacy.offer_ai::inbox`：主体为 AI 国，无角色、无选项。每次 AI 小时任务只处理本国 pending 收件，并核对 session 已初始化、主体是活动 AI 国且不是玩家。仅在结算时写入 `ai_rule`、整数 `ai_score`；仅分数 >30 写入整数 `ai_roll`。未评分是 `ai_rule=not_scored`、无分数／无掷值，不等于 0 分。
- 参考原生 TFH 与 Dillen 的 `ai_diplomacy.lua`：结盟任一方有阵营得 0；双方无阵营且收件人为发件人附庸得 100。请求通行在双方交战、任一方是附庸或授权方有阵营时基础分为 0；本包通行国别覆盖只会保留或归零。TIB 拒绝所有请求；CHC/CGX/CHI/CYN/CXB/CSX 拒绝 JAP 的请求。除此之外不以未知关系、威胁或战略值为零。可接受性重验不通过时不会抽接受随机数。
- phase_05/11 给出评分回调；phase_07 `military_ai_scoring.txt` 第八节闭合答复规则：分数 ≤30 直接拒绝；否则抽 [0,99]，严格小于分数才接受。使用 Dillen 独立的持久化 `dillen.ai.diplomacy` 流，不消费决议 RNG，不声称与 TFH 的 MT 字节流相同。交易不走此入口。

## 关系结算

依 OpenHOI3 的 `CPacts.cs`、`CRelations.Change` 和本地 defines：接受缔盟 +15、接受/拒绝不侵犯 +50/−20、接受通行 +10；拒绝通行仅有玩家参与时 −10。拒绝建盟不是解盟，无关系扣减。按发件方向 `dispatch_window.standing.value` 的 Decimal 加变动、钳制到 [−200,200]，然后把结果写回两个方向；不取平均、不改反向在途时间。历史显式 0 是有效基线；不存在的键不当作 0，也不从反向值或国家 threat 补算。

提议回执的 `relation_result` 区分 `not_settled`、`not_applicable`、`missing_player`、`ambiguous_pair`、`missing_sender_relation`、`applied`。`relation_delta` 记已知名义变动，成功时另有 `relation_before/after`。本包不导入历史数值；缺发件方基线时协议照常答复，但不制造关系数值，不重放回执补账。

### 按需读取有向 R：哪些值可发布

1. 键是（观察国 A，对象国 B）。该方向已有唯一的权威 `standing.value` 就读它，包括 Decimal 0；不要因为反向有值而补写，也不要用历史重置已结算的当前值。
2. 尚无当前值时，先看**开局日、该方向**的历史投影。命中采用其值（包括显式 0）；仅在历史覆盖完整且没有记录时才允许求缺省值。正式历史白名单中的 `diplomacy/relation.txt` 只给出 GER→ITA、SOV→CHI；`diplomacy/NAPs.txt` 只给出 GER↔SOV 的不侵犯区间，不给关系数值。未列出的方向不是已证实的 absent。参考目录不参与取值，国家历史的 `relation_baseline = empty` 也不能证明某一方向无记录。
3. 对非 REB 且双方各有领土的开局国家，参考 `hoi3/script/ai_country.lua:2`：从 25 起，同盟 +125；同盟且双方各自参战再 +75；互为交战方 −200；停战 −100；同政府 +10；同阵营（含双方已知均无阵营）+50，否则 −25。最后钳制到 [−200,200]，只得 A→B。它是**开局基线**，不能用签盟后第一次查询时的局面倒推，也不能每次刷新都覆盖当前值。
4. 外交查询已有盟友、战争双方和阵营；国家历史投影有政府标识；有领土查 `dillen.country.owns_region`，不是控制省数。仍缺开局有向停战事实：参考 `CTruces.Has`，双方正在交战则必无停战，否则要知道 A→B 已知无最近战争，或知道最近战争结束时刻（距今 0..2399 游戏小时算停战）。未建字段、未见活动战争、白和回执或不侵犯条约都不能证明无停战。国家级 `history_threat` 不参与 R，也不提供双边 T。

在历史覆盖与开局事实可用前，**不发布 Lua 缺省 R**。接入验收：A→B 历史显式 0、B→A 确认无记录、双方无阵营且无同盟/战争/停战、政府不同，应分别为 0 与 75；保持其他输入相同、B→A 有停战则为 −25，停战未知则该方向无读数。读档和改变当前联盟后再首次读取，应仍使用同一份开局证据。

## 集成验收（未运行游戏）

宣战声明已将 sender、target 的 outgoing in_faction 与双向 alliance/overlord 分开，未放松任何拒绝条件。

1. A 向 B 缔盟：两国查到同一 pending 行，无协议边；B 的反向缔盟和 A 的重复发送不可用。存档重进，核对行键、双方和发出时间。
2. 错误主体 C／发件人 A 答复应失败。B 接受后核对双向边、终态与答复时间；重载后重放接受、拒绝均不得再结算。
3. A、B 相互请求通行，接受 A 发起的一笔、拒绝另一笔，只应存在 A → B。分别重载 pending 与终态验证，期间切换选中行不能替换冻结的 offer。
4. 提议不侵犯后开战、停用一方或由另一入口先建立协议，接受重验失败不得改变状态和边；单据未超时时仍可拒绝。另验超时后的接受、拒绝及读档重试均不产生结算。正常接受时验证不侵犯双向边及宣战入口的消费（该入口归 Raman）。
5. 发件国余额恰好等于费用时提交，重载后以零余额接受；拒绝请求通行应加回原额一次，重复答复不得退款。余额缺失／不足、重复提议不能改变任何库存。
6. 玩家国持有待答复单不被代答；TIB 收通行单应拒绝且无掷值；符合缔盟前置的无阵营附庸收到宗主国提议，应以 100 分接受并留一枚掷值。普通 NAP 缺战略输入且尚未超时时，跨小时、重载仍 pending，不扣第二次、不消耗 RNG。
7. 在第 96 小时分别接受、拒绝普通单与合格白和单；另一组在第 96 小时冻结、第 97 小时提交，并让 AI 在清理前处理。均不得产生迟到结算、退款或掷值。跨日一次、同日重跑、存档重载后重跑，只留下首次 expired_units，answered_units 仍为 -1；既已接受/拒绝的行不变。
8. 分别用发件方向显式零、缺值但反向有值、接近 ±200 的基线验关系回执；检查镜像结果及独立的反向派遣时钟。

## 玩法决策边界

一般缔盟、通行及 NAP 的完整分数还依赖双边关系、威胁、策略友好／敌意、外交距离、非流亡邻接及国别钩子。本版不使用其他政策的分数，不补零、不默认拒绝。缺分数的未超时提议维持待答复；撤回、解约、带条款和约／贸易另有边界。
