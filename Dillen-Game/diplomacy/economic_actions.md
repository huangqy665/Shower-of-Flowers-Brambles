# 经济外交接线

命名空间 `dillen.diplomacy.economic`，来源 `native/economic_actions.{dsource,txt}`。下表所有主体都是获授权的 `dillen.country`；括号内是**有序、各 exactly_one** 的实体角色。没有标明 entry 的调用使用默认 entry。列表查询不是发送许可；提交时必须对同一主体、角色实例和 entry 重验，不按国家对重找另一笔单。

| 程序 | 调用／结算 |
|---|---|
| `rows(recipient)` | 纯查询；可见性谓词 `request_debt`、`revoke_debt`、`embargo_on`、`embargo_off`、`trade`。另有 `bound/debt_terms/land_cash/opponents` 供规则内部复用。 |
| `request_debt(recipient)` | 债务人发件，先扣自己的 1.00 外交点，只产生 `kind=request_debt,status=pending`；不产生借款、许可或偿还。 |
| `respond_debt(offer; accept/reject)` | 只有原收件国可答。接受才建一条 `debt_permission`：发件人（债务人）→收件人（债权人）。拒绝无退款、无关系变化。 |
| `revoke_debt(recipient)` | 债权人单方撤销目标→自己的许可。检查发起人有两项原定义所需外交点（本版均为 1）；实际由**目标债务人**扣 1，最低 0。两国钱款和未偿本金不动。 |
| `embargo_on(recipient, world, outward, inward)` | 两个角色均为 `dillen.diplomacy.dispatch_pair`，按发起→目标及反向绑定唯一实例。建立发起→目标禁运，终止两向该国对的所有已知可终止路线，发起国付 1，发起方向关系 −30 后钳制并镜像；扩散对**目标国**的威胁。全部同一事务。 |
| `embargo_off(recipient)` | 仅原发起国可撤销，按此刻的地图/首都传播负向威胁（不是撤回先前数额），威胁不低于 0。不退费、不恢复关系或路线。 |
| `begin_trade(recipient)` | 建立 `kind=trade,status=draft` 的原单；六轨居中，不发外交官、不扣费、不产生路线。同方向已有草稿则重开原实例，不再新建。 |
| `edit_trade(offer; entry)` | 仅原发件人且仅 draft；六个货物键各有 `_buy/_sell`、`_buy_10/_sell_10`、`_buy_100/_sell_100`、`_reset`。步数按原窗刻度，不是数量/价格。另有 `discard`，只关闭草稿。 |
| `propose_trade(recipient, offer)` | 发件人以该原单提交。按实际 B→A 关系、冻结单价和六轨生成双向各七项，保存 `quoted_relation`，扣 3，记时并变 pending；此后不可改条款。 |
| `respond_trade(offer; accept/reject)` | 拒绝无路线；接受重验封存条款（不按新关系重新报价）及当前路线规则，创建恰好一个 `trade_route.runtime`，持久化 offer→route 和 route→from/to，A→B 关系 +15 后钳制并镜像。**接受不交割货物或金钱**。 |
| `cancel_trade(recipient, offer)` | 任一签约方，以另一方及原 accepted 单标识精确活动路线。只关闭该路线，关系 −15，不收取消费，不等在途外交官，但本次通知仍登记派遣。 |
| `post_land_cash_day(offer)` | 内部，只由原 from 国在本国经济日步逐条调用；再次证明条件后才调用已有库存子步骤。不是面板按钮。 |
| `answer_debt_ai(offer)`、`debt_inbox()` | 内部，接现有 `dillen.diplomacy.offer_ai::inbox` 的 AI 国家小时处理点。与其他种类混排时按原待答顺序，对命中的债务单调用前者，保留共享 RNG 顺序。后者是复用同一逐单程序的独立批处理，两种接口不要同时接。 |
| `declaration_cleanup(recipient)`、`close_war_routes(recipient)` | 内部，均要求已经是交战双方。前者只用于宣战双方，清**两个方向**的许可；后者用于 SetPairWar 的每个实际国家对，关闭两向路线。在加入敌对边后／清除最后一条敌对边前调用，同交易提交。不要对所有参战者执行债务清除。 |

**注册。** 现有 `diplomacy/contracts` 和 `diplomacy/native` 源根已可发现这些文件。根冻结上述 16 个程序和命名空间。新增 v1 组件 `dillen.diplomacy.economic_threat`（附到各国，包括非玩家／非活动国）、`dillen.diplomacy.trade_payload`（只附到新非初始定义 `dillen.diplomacy.economic_trade.runtime`，已声明）；新增 v1 关系 `dillen.diplomacy.debt_permission`、`dillen.diplomacy.embargo`、`dillen.diplomacy.economic_route`（offer→trade_route）。债务不需附国家组件。不注册初始动作、初始路线、第二个时钟或第二套 inbox。沿用 `offer_state/offer_sender/offer_recipient`、`trade_terms/trade_from/trade_to`、`world.instance_sequence` 和 RNG stream `dillen.ai.diplomacy`。库存日步还读取国家资源初始化、来源历史、首都关系和 `dillen.supply.province` 的库存别名。父线程统一修改国家模板、root、manifest/依赖及摘要。

**派遣与答复。** 冻结 `CheckContextProgram`；回答单另查该 respond 的 `can_accept`，拒绝用 `trigger`。派遣用现有绝对小时／按需创建的有向窗口，写 `enroute_until = now + 168`，不伪造白和所需的 `verified_units`。单方动作留 `status=applied` 通知而非待批准的申请。不走 `offer::respond`。普通 `offer_lifecycle::expire_daily(world)`（world 为主体，无角色）已覆盖两种 pending 单，96 小时含边界，不重复注册。未知 AI 分数保持 pending，不自动拒绝；已知默认零分不掷骰，法／英发件、身在同盟国、收件为正与日本交战的中国时按本地 Lua 覆盖为 100，留一个 0..99 的掷值并走相同的 respond。

**原窗与字段。** 原件 `hoi3/interface/diplomacydialog.gui` 的 `DefaultDiplomacyDialog`、`TradeDiplomacyDialog` 使用原 `country_diplomacy.gfx`；不需要新增文本、图或装饰。所有条款均读选中 offer 的 `dillen.diplomacy.trade_payload`。六个 `slider_places` 整数键为 `crude_oil/fuel/supplies/metal/rare_materials/energy`，对应 `crude_slider/fuel_slider/supplies_slider/metal_slider/rare_met_slider/energy_slider`。每轨 0..1000，中点 500。以 `(place - 500) × quantity_per_step` 填 `TRADE_DAY.$VAL$`，显示两位；Decimal 步长在 begin 时从本版规则写入（`defines.lua` 的 MAX_DAILY_TRADE=100；每千分格为 0.10）。正数从收件国买，负数向其卖。`AgreeButton` 只提交已读回的草稿，`DeclineButton` 对未送出的草稿用 discard；不要取消 pending。当前报价及滑块绑定见 [diplomacy_trade.dasset](../assembly/diplomacy/diplomacy_trade.dasset)，收件字段见 [diplomacy_receipts.dasset](../assembly/diplomacy/diplomacy_receipts.dasset)。

| 动作 | 原标题 / 提示 / 正文或来信 |
|---|---|
| 请求／撤销举债 | `ALLOWDEBTTITLE/ALLOWDEBTDESC/ALLOWDEBTNEWDESC/ASKDEBTREQDESC`；`REVOKEDEBTTITLE/REVOKEDEBTDESC/REVOKEDEBTNEWDESC`。允许正文的 NAME 是收件方阵营，YEAR=本版 50，COST=1；撤销 NAME 是目标国家。 |
| 实施／取消禁运 | `EMBARGOTITLE/EMBARGODESC/EMBARGONEWDESC`；`CANCELEMBARGOTITLE/CANCELEMBARGODESC/CANCELEMBARGONEWDESC`。正文填 RECIPIENT，实施另列 `DIP_INFLUENCECOST`。 |
| 贸易 | `TRADETITLE/TRADEDESC`；原条款窗 `TRADENEWDESCTWO`，接收 `TRADEREQDESC`（COUNTRY、FROM、TO），两份七项均取原单；`CANCELTRADETITLE/CANCELTRADEDESC/CANCELTRADENEWDESC`。 |

**可执行范围。**

- 禁运按钮有成对的实际事务，不是纯 UI 开关；**没有完整地图威胁证据时两者均不执行**。实施还要求无同盟／共同真实阵营、双方均非附庸、未交战、关系起点存在。基础中立度已 ≤65 时可证明有效中立度不过线；基础值更高但有效值可能达标的情况不猜。其他生产者的未核实活动贸易路线/船队会阻止整笔实施，而非悄悄跳过。
- 地图生产者须按 `CThreat.SpreadOverMap` 用目标的 acting capital、原始邻接顺序、宽高之和、现控制者、威胁影响和抵抗修正、阵营／意识形态坐标因子生成整张表。纯函数 `ProjectEmbargoThreat` 接收冻结输入；controllerIndex=-1 表示已知无人控制，缺值不同于无人。所有观察国（除目标自身）须恰有一项，包括已证实的零。权威生产者将表写入目标的 `spread_milli`，同笔写 `spread_capital/spread_units`；非零项还须观察国 `felt_milli[目标TAG]` 有真实既有值。当前小时不符、首都不符或证据缺项一律不提交。任何会改变传播的输入在**同小时**变化也须由权威方使帧失效；成功消费后 `spread_units=-1`。没有这样的快照生产者时保留 -1，不让 GUI 填表，不能把历史国家 threat 当双边余额。
- 贸易限有领土、非流亡、双方均未参战，从发件侧真实所有权邻接且邻省由收件方拥有并控制的陆路现货。须有唯一双向 standing，不对缺方向补 0。封锁、双自由赠予阵营、以物易物、空单、不可用的运力均不冒充现金成交。价格按 `CTradeRules.Cost` 每项截断到千分之一，再求和；若现金不能由现有两位 Decimal 无损承载则不收发单费。不同原单可有不同活动路线；取消／禁运不返还已交割数量，解禁不复活旧路线。
- `post_land_cash_day` 接 `CTick` 的国家交易阶段（本国日偿债后、Apply IC 前），单线程按 from 和稳定路线次序调；非 from、过期/休止/封锁/不再能证实陆路、缺七项来源、错误首都库存别名或已尝试日均不发放今日凭据。仅当每项有来源历史或有效计算回执，且唯一首都的 `alias_initialized/capital_alias/pool_country` 均匹配，才在**同一事务**临时设置 `cleared_land_cash_day`，调用 `dillen.diplomacy.settlement::settle_land_cash_day`（from 主体，`route` 角色），随即撤销凭据。交割或库存不足均消费 `last_attempt_day`；缺资格时不冒充失败交割。该入口只完成库存子步骤，不发布未经实现的全经济贸易统计。
- **未开放的按钮／规则：** 海运／赠予／战时赊购需路线可达性、买方港口/运输船/护航、效率、失效拆船与债务分录；完整 AI 贸易需 `DiploScore_OfferTrade`、失活货物和每小时限一单。完整债务 AI 需每日余额、支出/本土资源因子和美国的 IsFriend／有效中立度；本金累积及 `CDebts` 日偿独立于 permission。租借的请求／提供／停止需有效中立度、交战与陆/海通路、赠与/收取双边簿、权重、小时效率和船只回收、Q15 分配/受资源限制的 IC/收件余数；现有分配滑条不是交付。许可证需选定实际可生产单位、串/并行数、卖方等级、单位售价、现金或战债及生产入队的同笔结算。技术共享需真实理论类别、双方自有/共享能力、替换旧来源、领导力扣减和每日撤销。均未注册假接受。兼并／放傀儡的强制撤约也须在相应机制接线，不能调用玩家撤销并错误收取费用。

**检查与正式验收。** 未编译、启动或重写摘要。静态核对原窗六轨、六种单价、步长以及实际声明的字段/关系/角色/entry；用独立的内存夹具解释声明（不是引擎实测）。378 个报价向量覆盖六种货物、七档关系和九处滑轨位置。另验旧报价保存、损坏条款拒收、双向三条路线的精确拆除、AI 零分与国别覆盖、七项来源和逐日防重。正式构建建议按以下场景验收：

1. A 付 1 请求，B 接受只建 A→B；B 撤销，在 A 只剩 0.40 时扣至 0，B 的外交点、双方钱款及既有本金不动。测试错收件人、重复确认、第 96/97 小时答复与第 168/169 小时再发；读档后仍不重扣。
2. 入向关系 0 时，买 10 燃油价格 5.625，必须禁发；买 20 则精确 11.25。发件扣 3；改选另一国／换单不能发送。已发单即使关系变化仍按旧报价，篡改封存金额则拒绝接受。接受时无库存变化，只有一个 offer→route。
3. 从国、到国各有 100 钱和燃油，首都别名及七项来源均真实：交割后钱 88.75／111.25、燃油 120／80；同日重读/重放不再改。次日卖方仅有 5 燃油时，整笔不动。缺来源/错别名时连尝试日也不消费。
4. A↔B 三条双向路线和 A↔C 一条：威胁未投影、反向冒充或有未知船队时，禁运无部分写入；合格时只关三条，发起方付费且 −190 钳制到 −200。取消须新帧、不退费、不复活路线。官方运行中还须核对 RNG、内核运行预算、通知、保存重载及原窗渲染。
