# 双边提议：原生窗口接线

无载荷提议按 Parfit 的 `Dillen-Game/diplomacy/offer_interface.md`，白和按 Raman 的 `Dillen-Game/diplomacy/white_peace_interface.md`。界面只消费程序和已发布的查询结果，不分配游戏实体，不写外交关系，不根据分数代对方答复。

| 原生控件 / 触发时机 | 宿主绑定 |
| --- | --- |
| 进入世界、换玩家或选中国家变更 | 关闭旧实例；从当前会话取 `dillen.presentation.diplomacy.offers` 声明，调用 `offers.Open(declaration, localisation, runtime, player, target, policy, message)`。无选中国时可传空实体，仍有该玩家的收发件。 |
| 世界发布新快照 | `offers.Refresh(runtime, policy, message)`；重新投影列表。不要缓存旧行地址，也不要在每帧运行事务。离开 / 重载时调用 `Close()`。 |
| `country_diplomacy.diploaction_list` / `diploactionentry.button_diploaction` | 原 GUI 只定义一个列表和一个行模板，不规定五项。用 `diplomacy_action_rows.hpp` 的 `AppendPassageRows`、`AppendOfferRows` 投影，保留完整 64 位键。已解析文本不再二次本地化；`dip.enabled` 是当前快照的资格，不是“有这一行”。白和沿用 `PEACETITLE`、`PEACENEWDESC` / `PEACEREQDESC`，无让步结果行取 `PEACENEWWITHE`。 |
| `diplomacy.submit` | 只接原生列表按钮的 click。白和收件使用独立行键空间 `diplomacy.white_peace.inbox`：按原始 offer ID 找到该单的答复控件，不能直接把实体 ID 当作命令。其余动作继续按原动作 ID 分派到 `offers.Preview` 或 `passage.Submit`。 |
| `DefaultDiplomacyDialog` | 已附原版 `hoi3/interface/diplomacydialog.gui` 的普通外交窗口及绑定，不创建交易 / 许可等假弹窗。宿主挂载窗口并以 modal 拦截底层点击。复制 Preview 值而非保存行指针；设置 `dip.offer.open/title/description/agree_title/decline_title/can_agree/can_decline`（对应 `Dialog` 字段）。选国、换玩家、关闭窗口、读档时丢弃预览；新快照只按原行 ID 刷新，找不到关闭。 |
| `AgreeButton` → `diplomacy.offer.agree`；`DeclineButton` → `diplomacy.offer.decline` | 校验源窗口、按钮、click 和模态状态，取打开时冻结的 `Dialog.agree/decline`。ID 为零只关闭草稿；非零调用 `offers.Execute(id, runtime, currentPlayer, currentTarget, policy, message)`，不要按当前行、国家或种类替换 action ID。提交完成后重新投影；已提交但后续刷新失败时显示返回的诊断，不重试事务。 |
| 收发件 | `offers.Pending()` 按真实 offer ID 排序。选外方仅保留与该国往来；无选择/选本国读本国整箱，但不能对本国发起动作。每份收件只占一行、两枚独立的 `accept/reject` 句柄；失去接受资格仍可开框拒绝。即使答复行没有绘制，两选项仍由 `FindRow` 按原句柄重验。发件 `Sent` 行只读，`cancel == 0`；关闭草稿不拒绝、不撤单。 |

普通发单清单取 `diplomacy_offers.dasset:bilateral_proposals`。先按所选两国和原生 `eligible` 判断是否适用，余额/去重/在途等即时门禁取 `trigger`，不是永久灰掉一个固定菜单。四种发单都不当场建约；接受另查 `respond.can_accept`，拒绝查 `respond.trigger`。正好 96 小时仍可答，97 小时起两项都不能执行；168 小时有向派遣冷却是另一件事。余额缺失不是零，已知的零不是“缺值”。不注册发件撤回，不引入 GUI 评级或自动答复。

给予通行有两个独立原生动作 ID。`PW_SEND · OFFERMILACCTITLE` 打开提议草稿，以所选对方填 `OFFERMILACCNEWDESC`，按“发出”只建单；收件人按原 offer 读 `v4.csv:MILACCOFFDESC`，以发件国填 COUNTRY，按钮是 ACCEPT/DECLINE。与本地 `COfferAskText.Description` 的给予分支相同，不套用方向相反的 MILACCREQDESC。`LEDGER_ORDER · OFFERMILACCTITLE` 才是单方命令，tooltip 前置 `IMMEDIATEEFFECT`；不能通过提议按钮直接提交 grant。发件已在等答复用 `TS_WAITING`，不用“取消”。所有动作文本和模态标题均从现有 CSV 取，不另造翻译。

| 已接动作 | 发出时、答复时及所选国资格 |
| --- | --- |
| 征服宣战（Dillen 限定结算） | 个人确认，不待外国答复。唯一 world、选定目标、玩家国一同冻结，查询及提交 `settlement::declare_conquer(action_recipient, world)`；仅 `new_war_pair` 命中时列出。只认此次 commit 新建、攻方为玩家、守方为对方且目标为 conquer 的 war。不是 OpenHOI3 的通用 Declare War / Declare Limited War，不代表完整 CB、中立度或召盟资格。 |
| 缔盟 / NAP / 申请通行 / 提议给予通行 | 收件人同意才建边。申请是发件国 → 收件国；提议给予是收件国 → 发件国。后者按 `COfferRules.Cost/IsSelectable` 要求现有余额足以支付 1，按 `CPacts.OfferAccess` 实扣 0；接受 R +10，拒绝不扣不退。两张相反权利可共存；新“给予”和反向“申请”要求同一权利时去重。 |
| Dillen 直接授予 / 撤销本国授予的通行 | 保留独立的 `passage::grant/revoke(recipient)`。按 **所选国 → 玩家** 边，在两国不同、活动且不互战时二选一；授予/撤销切换后产生新行号，旧按钮不能反向执行。此立即动作不是 OpenHOI3 的双方 OfferMilitaryAccess；也不采用其撤销时同时清两向的行为。 |
| 放弃他国给予本国的通行 | 新 `pact::renounce_access` 只删 **玩家 → 所选国** 边，不影响反向。两国不互战、非同一阵营；发件方有至少 1 点、已装配的 OOB，所有非 manifest 单位各有唯一归属和实际位置、该省有唯一所有国且不是授权国。未定位的子单位、海区所有者未知等均不冒充“没有驻军”。合格后 R −10、不扣点。 |
| 解除已生效同盟 | 新 `pact::dissolve_alliance`：两条条约边均存在，两国均活动、非附庸、各自都没有活动战争。确认即解除两向边，发件国付 1，按 defines 的 −50 再 −30 分次钳制并镜像。不是拒绝结盟，更不是撤回待答复单。 |
| 保证独立 | `pact::guarantee` 是单方承诺，不创建待答复单。确认时重验双方、当前有向派遣凭据、阵营名册和至少 5 点余额；同事务更新关系和有开始日期的保证记录，扣 5 点，登记 168 小时派遣。阵营是否连带取静态规则；有记录的期限由世界日界清理。普通撤保不是原 GUI 的行动。 |
| 上述两项解约的共同门禁 | `recipient, world, outward, inward` 四个必填角色。两份已存在的有向记录各唯一、发件向 R 确实有值（含显式 0）、共享派遣已核实到当前游戏时、严格过在途截止；另查普通派遣去重时钟。发出同一事务只延长发件向截止到 H+168。没有凭据可能整局都不可点，不为解锁创建 channel、写 verified_units 或从反方向补 R。 |

**白和查询与发送。** 按玩家和所选国家所处的对立战争，分别查询 `white_peace::terms.eligible(recipient, war)`；这一步不需要派遣凭据，是否一攻一守等资格由权威程序判断。条款符合且存在唯一匹配的有向通道时，才检查 `white_peace::propose(recipient, war, channel)`。没有当前有效的权威凭据不开放发送，不创建通道、不伪造有效期。

**白和收件与答复。** 独立绑定 `white_peace_state` v1 的 sender、receiver、war、status、created_units、answered_units。每笔玩家待答复单在原生操作列表中只占一行，键是完整 offer ID，两个选择属于打开的答复框。接受和拒绝均指向原单的 `white_peace::respond(sender, war, offer)`；接受还要满足 `can_accept`。待答复单的 answered_units 保留原始 -1；提交后按原单核对终态、双方、战争和时间。重载不按两国重新匹配战争，不调用旧 `offer::respond`、整场停战或投降机制。

**AI 接续门禁**：参考 `hoi3_code/world_construction_2026-10-15/phase_15/deep_items.txt` D06 与 `Dillen-Game/scripts/ai_diplomacy.lua`。普通外交答复须先有对应种类、双方及国家回调的真实分数；分数 ≤30 拒绝，否则按 MT19937 取数模 100，小于分数才接受。贸易走独立分支。评分 / 抽样要在权威调度中使用可存读的随机状态，然后以收件人提交同一个 respond；不能用 UI 随机数、固定概率、Decision 阈值或刷新频率代替。

## 尚不能开放的 OpenHOI3 操作与实施次序

列表证据是本地 `OpenHOI3-main/lib/OpenHOI3.Interface/Screens/CDiplomacyActions.cs` 的 `Rows/IsGreyed` 和 `CWarActions.cs`；执行证据是 `OpenHOI3.Sim/Agreements/COfferRules.cs`、`CPacts.cs`、`Commands/COfferCommand.cs` 及对应 Wars/Trade/Aid 子系统。是否列出、是否可点击、proposal 是否立即生效、是否需要对方答复是四个不同问题。

| 次序和未接操作 | 先补的权威状态／规则，再接的入口及验证 |
| --- | --- |
| 1. 各种派遣；撕毁 NAP | 有向派遣缺正证时不能从没有 pending 推断“可派”。NAP 先持久化签约日、禁破月窗和各阶段边境兵力比，再同事务解绑、扣费、变 R、传播威胁；不借用解盟。保证独立已有单方命令，见上表。 |
| 2. 完整普通/有限宣战、召盟、追加目标、带条款和谈 | 实装 `CDeclarations.IsSelectable/IsValid` 区分、目标所有地/CB、有效中立度与对手威胁、停战、在途、驻军、NAP 和新建/扩大/召盟后果；有限战争另需阵营规则。召盟冻结具体战、侧和敌国，区别直接加入与需答复的呼叫。追加目标是有冷却的直接变更，和谈是双方授权代表、让步表与接受事务。不得用管理级 join/leave/peace、投降、吞并或流亡替代。 |
| 3. 邀请/加入阵营；靠拢/停止；影响/停止；禁运/取消 | 入阵营两方向均需提议与答复，先证实领袖/加入者、外交距离、准入限制和副作用。靠拢、影响、禁运是直接变更；按真实有向记录、强国/领袖、修正、费用及战争条件开相应开始或停止行。禁运还要按发起者处理威胁、关系及实际贸易路线，不是设置一个 UI 标志。 |
| 4. 商品贸易/取消，债务许可/撤销，租借两向的发起/停止 | 带条款的贸易接受后才建唯一 route，取消锁定具体 route（原版是贸易清单），日结 `settle_land_cash_day` 不是签约；陆路现金先验，再接海运、债务和失效。债务是询问可否赊账/债权人单方撤权，不清债务余额，撤权费按实际债务人。租借先证实资格、方向、运输路径及交付账，再分双边请求/供给及单方取消/停止。 |
| 5. 科技共享/停止、生产许可、远征军派遣/退回/召回 | 科技共享是即时的指定理论门类及维护成本，不用“许可”替代；生产许可需卖方答复、型号/等级/串并行、钱或债以及真实生产订单。远征先冻结可借单位树和双方身份，批准后转交，退回和召回针对同一借出记录，不靠反转国家标签。 |
| 不设假动作 | 没有已发普通/白和提议的通用撤回 ABI；没有可从参考实现直接搬来的 AI 分数。不把取消草稿、玩家拒绝、自然过期和解除生效协议合并。 |

## 主线程接点与验收

1. 主规则集已锁定 `dillen.diplomacy.offer::offer_access` 及 `dillen.diplomacy.pact` 下的 `dissolve_alliance`、`renounce_access`、`guarantee`。保证记录使用 `dillen.diplomacy.guarantee_book`；沿用已有的历史装配与世界日界入口，不另加初始化或每日回调。
2. 合并后刷新 `dillen.diplomacy.contracts`、`dillen.war.native`、`dillen.presentation.player_decisions` 和 root 所属 `dillen.country.native` 四包的 content_digest。新版费率记录沿用已全选的静态定义。GUI 字节变更时先更新 decision_panel 声明的 asset_digest。
3. `apps/game/main.cpp` include `diplomacy_action_rows.hpp`；`RebuildPanels` 中 passage 循环换 `apps::AppendPassageRows(actions, passage_)`；`AppendOffers` **保留会话绑定/刷新/预览更新**，只把最后的行循环换 `apps::AppendOfferRows(actions, offers_)`。无需加新 click/control；原 white inbox 命名空间仅处理收件，发件不再被误滤。去掉 passage 提交后按旧行回找标题，直接使用 Submit 的 message。
4. 旧烟测不再断言 passage 恒为两行、执行后旧行还在、外交必有 request_access，或发件有 cancel ID。改验同一对国家每次至多一个适用通行动作，grant/revoke 交替但句柄不复用；结构不适用不列，资金/派遣门禁可灰；发件无答复/撤回，收件有两个选项而只占一行。切换到无关国家、换玩家、读档后试旧句柄不得改世界。
5. 在隔离世界分别验证：限定宣战只增加一场有精确双方/goal 的战，再次/反向不新建；offer_access 发送不建边不扣费，拒绝无退款、接受仅建反向边；在 H+96/H+97 重放接拒，两种超时均不结算。对解约用已有双向记录：A→B 的 R=0、B→A=37，解盟后双向均 −80、费用只扣 A 一次；删 A→B 基线、撤销时钟凭据或让第三国对 B 开战则不动。放弃通行须有可靠位置，验驻军/未知位置阻断、成功时保留反向权限、H+168 再发仍被拦。这些是运行验收条件，不是本批构建/游戏通过声明。
6. 测试助手 `Project-Dillen/tests/diplomacy_action_rows_check.hpp` 的 `CheckDiplomacyActionRows(passage, offers, player, selected, now)` 在已绑定桥上只读检查键空间、所选国、一单一行、原单两选项、只读发件及到时禁答；now 传权威日历绝对小时，不传 tick。可在正常、96/97 小时、加载及切换目标分支分别调用。
