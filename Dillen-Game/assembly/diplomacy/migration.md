# 外交迁移登记

## 当前交付与验证边界

本目录是实际 SourceLayout、Query、动作、文本、资源和列表声明，不是新 kind 元数据清单。只改 `Dillen-Game/assembly/diplomacy/`；不改引擎、旧 apps、根/package、CMake、原 GUI/GFX/CSV 或其他域，不构建、不跑探针/测试、不提交。

本次状态按下表逐项读。独立投影、带参数预演、真实提议与权威结算是不同入口，不能以其中一项的测试代替其余项。运行窗口接线按用户要求另阶段。

主线程反馈此前逐资产 Query Bind 已越过外交；全局 Bind 随后发现与既有 presentation 的 `diplomacy.alignment` 重名。新业务 Query 已改为 `diplomacy.assembly.alignment`，投影与本地选择同步；旧 `dillen.presentation.diplomacy.values` 保持不动。全目录实体国家 Query 已显式声明 `subject_type=dillen.country`，有 scopes 的 Query 显式绑定 `root=subject name=subject`；新增征召正文 Query 的主体类型明确为 `dillen.diplomacy.offer`。

本次最终补丁的新增资产、动作链和真实读取结果仍由主线程统一 Prepare/Bind/七国执行验收。**本域未运行构建、Prepare、探针或测试；下列数目只是声明静态清单，不是通过数。**

## source 与消费者

- `diplomacy_layout.dsource` + `diplomacy_commands.txt`；binding=`game.assembly.diplomacy`，namespace=`dillen.assembly.diplomacy`，pattern 仅 `diplomacy_commands.txt`。
- `diplomacy_state.gui` 只保存本地默认值。其 `gui_source` 包装、摘要、中央 guiData 默认值及 root/package 装配由主线统一维护，本域不生成第二份。Query、subject、invalidation、列表、文本、资源和动作须装入各自的通用消费者。
- `diplomacy_subjects.dasset` 声明国家选择和征召收件主体；`diplomacy_dialog_subjects.dasset` 声明面板玩家、已提交目标、预览归属及对话框所持实体。不重声明会话的 world/player/country/province/selected_province。
- 预演资产 canonicalName：`dillen.assembly.diplomacy.licence_quote`、`dillen.assembly.diplomacy.licence_accept_preview`、`dillen.assembly.diplomacy.licence_reject_preview`。只经 router 的 `preview_asset` 消费，不加入常规 Query 发布。accept/reject 各自单根文件。
- 每次普通发布顺序为 **Query → Text → Resource → List → Text**：末轮 Text 读取已排序的 `diplomacy.relation_facts.sorted` 并 join `$LIST$`。国家选择与对话框回写之间的重发次序见下文；发布本身不执行世界命令。
- `diplomacy.licence.display` 是 quote 与 model 的稳定 design rowID 合并，并按真实 definition_source 的 virtual_path/line/column/key 排序；正常 Query publisher 需传同一会话 StaticDefinitionRegistry。来源元信息只投影于常规 models，不要求 COW router 提供注册表。`licence.order` 和本地 select 对该列表均已有精确 action+phase+list 绑定。
- 原 native GUI/GFX/CSV 可保留；原静态内容与下表 source 继续由主根供给。`packages/` 若存在是主线程产物，不属于本域生成。

| 现有目录 Dillen-Game/diplomacy/native 下的 source | 配对内容 | binding |
| --- | --- | --- |
| menu_actions.dsource | menu_actions.txt | game.diplomacy.menu |
| offer_commands.dsource | offer_commands.txt | game.diplomacy.offers |
| pact_commands.dsource | pact_commands.txt | game.diplomacy.pact_commands |
| passage_commands.dsource | passage_commands.txt | game.diplomacy.passage_commands |
| treaty_actions.dsource | treaty_actions.txt | game.diplomacy.treaty_actions |
| war_actions.dsource | war_actions.txt | game.diplomacy.war_actions |
| economic_actions.dsource | economic_actions.txt | game.diplomacy.economic_actions |
| faction_actions.dsource | faction_actions.txt | game.diplomacy.faction_actions |
| lend_lease.dsource | lend_lease.txt | game.diplomacy.lend_lease |
| sharing_actions.dsource | sharing_actions.txt | game.diplomacy.sharing |
| expedition.dsource | expedition_commands.txt | game.diplomacy.expedition |
| licence.dsource | licence.txt | game.diplomacy.licence |
| settlement_white_peace.dsource | settlement_white_peace.txt | game.diplomacy.white_peace |
| opening_evidence.dsource | opening_pair_commands.txt | game.diplomacy.opening_evidence |


另外依赖现有 `Dillen-Game/technology/native/models.dsource`（其 models/load_order 与 JAP/USA planes/ships 文本）、unit/technology定义和 `dillen.technology.unit_model`。型号专语沿用生产域声明的计算结构，但本域不要求加载生产域展示资产、不复刻其 native mechanism。world clock/calendar、expedition_rules、country/force/map/faction/war/dispatch/offer/licence schemas 与初始化、offer_lifecycle、threat_projection.dsource + threat_projection.txt（binding=game.diplomacy.threat_projection）、生产输入/技术原生依赖继续由原根提供。

共享效果只经既有 `game.diplomacy.licence::{model_price,runs_post}`、`game.diplomacy.economic_actions::{slider_buy,slider_sell}` 与固定上下文程序复用；沿用 read-own-writes。普通提议/white_peace 的96h与 channel门禁保留；licence 两个日历月不同。没有整场 peace 映射。

## 会话别名与类型化身份来源

| alias / role | 旧来源 | 实际新声明路径 / ID | 引用类型与消费 |
| --- | --- | --- | --- |
| player（本域不声明） | diplomacy_view.hpp::Bind 的 player 参数 | 主线程 assembly/session/session_subjects.dasset；session.player → start.selected | Entity dillen.country，权威会话玩家优先，选国输入只作为主线程声明的回退。 |
| selected | DiplomacyView::Bind、Refresh 的国家选择 | diplomacy_subjects.dasset 的 selected 从实体候选中取值 | 先保留有效选中对象，再取已选省份的活跃所有者，最后回退玩家。筛选排序不替玩家改选。 |
| diplomacy_requested（内部别名） | country/aligner/relation_country 的 event.itemId | diplomacy_subjects.dasset；query=diplomacy.countries.all，field=country，row_source=dip.selected_id | 只验证原本地 String 行ID。选择 Query 声明可选 requested 角色（0..1）；Missing 可以继续选择，Fault/BudgetExceeded 原样阻止选择和回写。 |
| call_receipt | WarChoiceDialog::OpenReceipt 的 id；WarCallReceipts::Read/Inbox | diplomacy_call_receipt.dasset / diplomacy.assembly.call.inbox 从 diplomacy.receipts.call_ally 过滤 dip.can_respond；diplomacy_subjects.dasset / call_receipt，field=receipt，row_source=war_choice.receipt_id | Entity dillen.diplomacy.offer。不把发件箱或已失效提议作为可回复弹窗主体；本地 receipt 动作设置 String ID，reset/back 清零后别名 Missing。正文 Query 继续使用此真实别名。 |
| offer（动作角色，不是别名） | PendingOffer / LicenceOrders::Read / ExpeditionDialog::Receipts | 每条 action 的 role.query/field=receipt/row=item | 对应 offer、licence 或 expedition 实体，声明指定，无 host 类型分支。 |
| war/target/unit（动作角色，不是别名） | WarChoiceDialog::Key；ExpeditionDialog::selected_ | action 明写原 Query 的 war/target/unit 字段与 row=item | 类型由 Query 引用和 SourceLayout 的 context_role 契约校验。 |
| world/outward/inward/faction/pact（程序角色） | PrepareDeclaredRoles/Endpoints | diplomacy_layout.dsource 中的角色 Scope、唯一性和权威谓词 | 由专语计算，不要求 GUI host 读 Dillen 组件或关系；world 会话别名仍只由主线程所有。 |

以上国家选择和征召收件别名均是实际 gui_subject_binding，不再要求调用方从 C++ 读取外交字段构建 Subjects map。命令 router 消费同一个 publisher 已解析的主体；session 源须与本域资产共同 Bind。未知十进制 rowID、"0"、空 String 或找不到行均仅 Missing；非十进制/溢出/错误值类型/错误 Reference 类型属于 Fault，消费者不会继续候选回退。

- dip.selected_id、dip.relation.choice、dip.relation.subject、war_choice.receipt_id 均改为 String。相关点击使用 local=set_value、type=string，避免 select_item 的 int64 转换截断 uint64 稳定行ID；附加 set.* 和清零保留槽位类型。
- 28个 recipient Query 的输入改为 selected_country_available:Boolean，统一 data=selected.available。初始回退成功时即为 true，不再因本地槽仍是 "0" 而错误屏蔽已存在的 selected；别名缺失时为 false，正常空列表/Empty 门禁保留。权威程序的角色契约不放宽。
- alignment 重名已通过使用 diplomacy.assembly.alignment 消除；未来全局 Bind 仍以主线程日志为准。

## 国家选择同步的实际消费者 ABI

`diplomacy_subjects.dasset` 的 `selected` 是实体别名。点击国家时，用 `dip.selected_id` 从 `diplomacy.countries.all` 取 `country` 引用。没有这项选择时，优先使用 `diplomacy_selection_queries.dasset` 对已选省份查询的 `diplomacy.assembly.focus_owner`；最后使用 `diplomacy_dialog_context.dasset` 的 `diplomacy.assembly.viewer`。缺省不选排序首行。查询故障不得当作缺失。

`diplomacy.assembly.selection` 以玩家为主体、`selected` 为目标。`id` 在查询间保留实体引用，仅在写回本地界面时转为精确的十进制字符串。`tag`、`player_tag` 和 `relation_choice` 分别供本地化、玩家上下文和关系页使用。初始选择不依赖列表视图先行生成。
4. Query 输出 id/tag/relation_choice/player_tag/empty；selected 通过 id 从 diplomacy.countries.all 的真实 country Reference 解析。内部 diplomacy_requested 可选角色保证原请求的 Fault/BudgetExceeded 不被候选算法吞掉；未知合法ID仅 Missing，允许正常首项回退。

统一 refresh 的精确入口：

- `click`、无列表事件统一调用 `diplomacy.selection.refresh`：两次 `diplomacy.selection.publish`（既有 `host=refresh`）后调用 `diplomacy.selection.commit`。已完成两次当前世界发布的调用方也可直接调用 commit。
- `diplomacy.selection.write` 以 `diplomacy.assembly.selection.available` 为门禁，写入国家 ID、tag、关系选择、初始化标记、玩家 tag 和 `dip.dialog.target_id`。对话框通过 `projected_list` 读取本次发布的集合查询，只使用当前可见的行身份；集合变空后不能继续使用上一帧的候选。显示与提交仍分别检查资格。
- commit 再发布一次，让失效规则看到**已提交的目标**；`diplomacy.dialog.commit` 只从可用的 `*_next` 和已知状态的 alias 原子回写；最后再发布，让依赖看到清除或保留后的实体与按钮状态。不能从旧 view 或旧 target 复核弹窗。
- 筛选/排序/选择及新 publication 共用该入口。refresh 回调只发布，不递归进入上述动作，不执行世界命令。打开中的许可 COW 重算另见 B5；中央事件回路须独立验收。

## 正常初始与空选择的最低初始化

- player 来自主会话已声明别名，类型为 Entity dillen.country；本域不能重声明。dip.selected_id 初始 String "0"，dip.selection.initialized 初始 false，dip.selection.player_tag 初始空 String。完成下述两轮只读发布后，选择 Query 按当前 view 选择 player 或首项；selected 不再有无条件 player fallback。
- 常规 Query publisher 无须外部 selected/call_receipt map；Query 与 subject DAG 自行解析依赖。war_choice.receipt_id 初始 String "0"，call_receipt 缺失是正常未打开状态，各正文 Query 按 missing=empty 处理，而不是伪造 offer=0。
- 若直接调用 Query 而不经 publisher，28个带选择门禁的 Query 输入现在是 selected_country_available:Boolean；无选择传 false，其余未使用角色可省略；有选择传 true 并提供真实 recipient。使用 publisher 时自动绑定 selected.available。命令 SourceLayout 仍严格 exactly_one，不因空UI放宽权威门禁。
- 空表时选择 Query 返回 id="0"、tag=""、relation_choice="0"、empty=true；selected 正常 Missing，commit 仍可清空本地选择。后续筛选恢复时 initialized 已为 true，因此选择真正首项，而不是再次跳回 player。

| 本地输入 | 正常空选择默认值 |
| --- | --- |
| dip.selected_id、dip.relation.choice、dip.relation.subject、war_choice.receipt_id | String "0" |
| dip.selection.initialized | Boolean no |
| dip.selection.player_tag | 空 String |
| dip.filter.mode | String all |
| dip.filter.faction、dip.filter.continent | 空 String |
| dip.country.descending | Boolean no |
| licence.draft.serial、licence.draft.parallel | Integer 1 |
| licence.draft.price_place、trade.edit.place | Integer 500 |
| sharing.selected_key、exp.selected_key | 空 String |
| exp.selected_id | Integer 0 |
| exp.fleet_cleared | Boolean no |
| exp.tab | String army |
| exp.opened | 空 GUI List |

其余默认值直接加载 `diplomacy_state.gui`（窗口关闭、滚动0、receipt/choice清空、dip.empty空串）。`exp.collapsed` 旧本地槽仍保留，但真正折叠列表是 Query `diplomacy.expedition.collapsed`，由 opened 补集产生，因此不依赖 replace_list 重分配的ID。内部 DAG 输入 `diplomacy.licence.candidates`、五 status 列表、`diplomacy.war_records` 和 `diplomacy.expedition.selection` 由同一个 Query publisher 提供，不得用未经类型化的假GUI对象填充。

preview 的 candidates/serial/parallel/price_place 或 request:Object 由对应 action 正常输入转发；普通启动不执行预演。空选择、未打开对话框不需要提供 preview request、offer、unit 或 war alias。初始无列表也不能触发 required command 来“初始化”。

## 已实现职责：旧文件/函数 → 新声明

路径均相对本目录；旧文件均位于 `apps/game/`。每行只承诺列出的职责，不以一行映射冒充整个旧类逐分支等价。

| 旧文件/函数 | 新声明路径/ID | 实际职责 |
| --- | --- | --- |
| diplomacy_offers.hpp::Refresh/DirectActions/PrepareDeclaredRoles；diplomacy_action_rows.hpp | diplomacy_menu.dasset / diplomacy.actions；diplomacy_layout.dsource / visible_*/enabled_*/submit_*；diplomacy_commands.txt / 35 个菜单项 | 菜单顺序、可见/可发、国家/world/dispatch/faction/pact 的类型化角色与唯一性；25条直接提交复用原权威。 |
| diplomacy_passage.hpp::Refresh/Submit | diplomacy_menu.dasset；diplomacy_actions.dasset / dip.send.revoke_access | 撤销通行的门禁与提交，不从 GUI 推导外交边。 |
| diplomacy_offers.hpp::ReadPending/ReadOrdinaryReceipt/Submit | diplomacy_receipts.dasset / diplomacy.receipts.<kind>；diplomacy_actions.dasset / dip.reply.<kind>.* | 11类普通提议、收发双方、时间、接受/拒绝资格和原 native 响应。 |
| diplomacy_offers.hpp::WhiteProposals/ReadWhiteReceipt | diplomacy_war_choices.dasset / diplomacy.white_peace.proposals；diplomacy_receipts.dasset / diplomacy.white_peace.inbox/outbox；send_white_peace | 只接受原 terms.eligible 的 bilateral white_peace；发送使用 channel；未把整场 peace 映射为白和。 |
| diplomacy_offers.hpp::ExistingTradeDraft/EditTrade；economic_action_parameters.hpp::NextTradeEdit | diplomacy_trade.dasset；diplomacy_layout.dsource / set_trade_place；diplomacy_actions.dasset / trade.place.* | 六商品0..1000 slider；冻结差值后以100/10/1循环调用共享 slider_buy/slider_sell，不按参数重生成 IR。 |
| diplomacy_offers.hpp 发送/放弃/取消交易分支 | diplomacy_actions.dasset / trade.send/trade.discard/trade.cancel；diplomacy.trade.cancellable | 复用现有 propose/edit/cancel 门禁；没有增加交易运输、市场或护航玩法。 |
| war_choice_dialog.hpp::Endpoints/Listed/Choices/Admits；diplomacy_treaty_actions.hpp::CallCandidates/OpposingWar | diplomacy_war_choices.dasset / diplomacy.choices.*、diplomacy.call.attacker/defender；issue_call 与四种目标的专门入口 | 仅 aquire_all_cores/barbarossa_war_goal/china_war_goal/restore_france；trigger+can_goal 复核；call 使用真实 side 关系行ID、war/target 引用。 |
| diplomacy_view.hpp::Bind/Handle/Refresh 的国家选择；war_choice_dialog.hpp::OpenReceipt | diplomacy_dialog_context.dasset / diplomacy.assembly.selection；diplomacy_subjects.dasset / selected、call_receipt、diplomacy_requested；diplomacy_local_actions.dasset / diplomacy.selection.commit、refresh | 保留有效目标、按省份所有者和玩家回退。列表选项与可回复征召由专语绑定。 |
| war_call_receipts.hpp::Read/Inbox/SameInvitation/Respond | diplomacy_receipts.dasset / diplomacy.receipts.call_ally；confirm_call_accept/confirm_call_reject | 展示快照复核 receipt、sender/recipient、双方tag、war、target、created_units、dialog_until、automatic、value；调用原 respond_call 后断言最终状态。conflict/versus 从当前 war_call Schema 读取。 |
| diplomacy_treaty_actions.hpp::FreezeNap/AddedGoals | diplomacy_treaty_records.dasset / diplomacy.nap.signature、diplomacy.added_goals | signed_nap.recorded 门禁下读取签署记录；按参战双方读取新增目标，不复制条约结算。 |
| expedition_dialog.hpp::Rebuild/Offered/Rows | diplomacy_expedition.dasset / diplomacy.expedition.send/return/reclaim；diplomacy_view_queries.dasset / diplomacy.expedition.parents；diplomacy_lists.dasset / *.tree | controller/owner/lender 筛选、父子、名字、种类、parts、位置；army/air/navy tab 进入 Query 过滤；通用 parent DFS 和 depth。三棵树均按 exp.key 使用 natural 比较；见 B4。 |
| expedition_dialog.hpp::Handle 的选择/展开/取消分支 | diplomacy_parameter_queries.dasset / diplomacy.expedition.collapsed、diplomacy.expedition.selection；diplomacy_local_actions.dasset / exp.* | exp.opened 为空即初始全折叠；展开/折叠保留 rowID；重复普通选择清空，重复舰队选择设置 fleet_cleared；theatre 不可选；后代 check_frame、编制 size；整组本地重置。成功世界提交后由 sequence 调用 exp.decline；失败不会执行关闭步骤。fleet_cleared 走纯本地 exp.agree_cleared。 |
| expedition_dialog.hpp::Forecast | diplomacy_parameter_queries.dasset / exp.return_date、exp.reclaim_date；diplomacy_text.dasset / exp.return_forecast、exp.reclaim_forecast | 读取既有 clock/calendar 和 expedition_rules 的天数，calendar 解码并本地化月份；不把日期交给 C++ 外交逻辑。 |
| expedition_dialog.hpp::Issue/Reply/Receipts/Inbox；parameter_receipts.hpp::Respond 远征分支 | diplomacy_receipts.dasset；expedition_send/return/reclaim；confirm_expedition_accept/reject | 原发送/归还/召回/答复权威；确认比较提议、双方、tag及 unit，提交后断言状态；不空写旧字段来充当断言。 |
| parameter_receipts.hpp::Rows/ExpeditionText/Format | diplomacy_receipts.dasset、diplomacy_licence_receipts.dasset；diplomacy_text.dasset / 各列表的 dip.receipt.body/title/label | 征召 COUNTRY/LIST，许可双方/数量/金额，远征 pending/accepted/rejected、入/出方向、类型、地点、编制数量、头部与正文。地点无值时不伪造本地化文本。 |
| sharing_knowledge.hpp::Own/Read；sharing_dialog.hpp::Choices/Partners/Allowed | diplomacy_sharing.dasset / diplomacy.sharing.pair、choices、theories、menu；diplomacy_menu.dasset / diplomacy.menu.choices | B3 主线已回执。菜单分别读取分享、停止两组可见/可用布尔值，不从是否存在一个可发送理论推导整行可见性。 |
| sharing_dialog.hpp::PrepareStop/ConfirmStop/Shared | diplomacy_parameter_queries.dasset / sharing.stop_request、diplomacy.sharing.shared；confirm_stop_sharing；diplomacy_actions.dasset / dip.send.stop_sharing | 保留有序类别 List，核对展示的 sender/recipient/完整类别快照，再调用原 stop_sharing；停止提示使用首类别与接收方名字，另发布 shared_names。 |
| sharing_dialog.hpp::Handle 的本地选择/取消 | diplomacy_sharing.dasset / next；diplomacy_local_actions.dasset / sharing.select、sharing.open、sharing.decline | 同一理论重复点击取消选择；id/key/chosen 原子更新；打开/关闭/滚动整组重置。 |
| licence_catalogue.hpp::Unlocked/Power/Refresh | diplomacy_licence_power.dasset / diplomacy.licence.power_sources、power_inputs、checked_power；diplomacy_licence_catalogue.dasset / diplomacy.licence.candidates | B3 主线已回执；候选读取 checked_power 的逐项校验结果，不以旧简化公式充抵。 |
| licence_catalogue.hpp::ProjectCosts/Refresh；licence_dialog.hpp::ReadTerms | preview_licence_catalogue；diplomacy_licence_quote.dasset / diplomacy.licence.catalogue；diplomacy_actions.dasset / licence.preview_catalogue | 在真实 COW 副本调用共享 model_price，以投影的 unit_costs/political reserves_penalty_size.total 计算 manpower、quantity、money/fee/可选状态；gui_preview_queries 不被常规 publisher 用权威世界覆盖。 |
| licence_catalogue.hpp 调用 EconomyPanels::SetModel 的型号职责 | diplomacy_licence_models.dasset / diplomacy.licence.models；diplomacy_text.dasset / licence.model；diplomacy_lists.dasset / diplomacy.licence.display | 沿用 production_model_queries.dasset 的已声明型号计算结构，绑定 seller、按候选 design 行计算；最近/精确型号、缺组件、Roman、+*后缀；现有 format variant 组合实现国家型号→通用型号→单位名Roman的顺序本地化回退。没有复制原生效果机制。 |
| licence_orders.hpp::CanOpen/Send | buy_licence/purchase_licence；diplomacy_actions.dasset / licence.order | 再次核对设计资格、serial/parallel 1..99、现金、金额及乘积边界；共享 model_price 后 runs_post，不按报价专门化 IR。 |
| licence_orders.hpp::Read/Inbox/StaysOpen/DebtPrincipalMilli | diplomacy_licence_receipts.dasset；licence_accept/reject | 类型化设计/双方、费用/债务/时间，真实 month_lengths 的两日历月和战争/现金/战时债务门禁；与普通96h严格区分。 |
| parameter_receipts.hpp::LicenceOptions；licence_orders.hpp::Answer | preview_licence_accept/reject；diplomacy_licence_reply_preview.dasset、diplomacy_licence_reject_preview.dasset；confirm_licence_accept/reject | 同一冻结 respond 程序 COW accept/reject，查询投影最终状态；实际确认复核显示的设计/serial/parallel/money/双方/身份，并用提交后断言保证结果，失败整事务回滚。 |
| licence_orders.hpp::ExpireInvalid | diplomacy_commands.txt / expire_invalid_licences；diplomacy_actions.dasset / licence.expire_invalid | 遍历当前 seller 的 pending，按现有 licence_accept 门禁选失效项并调用原拒绝；是实际维护命令，不是元数据。未擅自接 root 日程；调用阶段由主统一装配。 |
| diplomacy_view.hpp::Refresh/Handle 的筛选与本地状态 | diplomacy_countries.dasset；diplomacy_view_queries.dasset / diplomacy.factions、continents、alignment；diplomacy_ui_queries.dasset / diplomacy.country_view；diplomacy_local_actions.dasset | 七国家筛选、major/邻接/阵营/洲；固定阵营/洲选项、alignment x/y短整数范围和向零取整；国家/资料页/排序/滚动整组重置。原代码没有另一个需实现的“alignment三角投影公式”。 |
| diplomacy_standings.hpp::Read/WholeTowards | diplomacy_details.dasset / diplomacy.standings.live/opening；diplomacy_lists.dasset / diplomacy.relations.* | 唯一live优先、无live才读opening证据；保留未知，拒绝越界、向零取整；稀疏列按rowID合并，本地化名称或数值稳定排序、missing-last。 |
| diplomacy_details.hpp::Read 的关系去重/原始战争目标 | diplomacy_facts_queries.dasset / diplomacy.relation_facts、diplomacy.goals.by_us/at_us、diplomacy.wars_without_goal_record；diplomacy_text.dasset / dip.status.* | typed DAG 消费五关系列表和 war_records；每国固定fact键去重、敌方关系合并、by_us/at_us/无原始goal记录分列；按本地化国名排序后跨行生成 LIST 文本。 |
| diplomacy_details.hpp 政体/党派资料；diplomacy_view.hpp 的旗帜 | diplomacy_details.dasset；diplomacy_text.dasset / dip.government、dip.ruling_party；diplomacy_resources.dasset | 动态政体/意识形态_tag本地化；国旗、理论图标、许可counter由统一 resource 存在性消费者选择。 |
| diplomacy_victory.hpp::Refresh/Territory::HeldShare/FactionTip | diplomacy_victory.dasset；diplomacy_text.dasset / dip.faction_tip | world/owned/held/unaccounted；负VP触发失败；叛军不算本国持有；分母与未归属门禁；WHO/PERCENT/OUR/TOTAL，整数VP零位、非整数两位、百分比两位。 |
| war_choice_dialog.hpp::ReplyText | diplomacy_call_receipt.dasset / war_choice.reply、diplomacy.assembly.call.opponents/allies/guarantees/overlords；diplomacy_text.dasset / war_choice.reply.description | 完整敌方名单、进攻/同盟/附属/保证/警告原因、目标盟友/保证国/唯一宗主警告；按原关系顺序、国家名缺词条回退tag，全部数据读取在 Query。不是 parameter_receipts 的单目标简写冒充整段正文。 |
| licence_dialog.hpp::Append 的缺人力提示与目录排序 | diplomacy_licence_quote.dasset / licence.manpower_each；diplomacy_text.dasset / licence.tip；diplomacy_licence_models.dasset 的 definition_source 投影；diplomacy_lists.dasset / diplomacy.licence.display | 本地化单位名、BUYLICENCE_MPCOST 一位人力提示；counter 与 enabledWhen=licence.can_select 复用已有 native GUI 与 resource 输出。目录按原定义文件位置排序，不把哈希ID当源顺序。 |
| licence_dialog.hpp::Escape/Handle；war_choice_dialog.hpp::Escape/Handle；sharing_dialog.hpp::Handle；expedition_dialog.hpp::Handle | diplomacy_actions.dasset / 动作续接序列；diplomacy_local_actions.dasset / reset/back/decline | 世界叶动作成功才执行本地关闭；失败保留弹窗。receipt列表关闭/取消的许可拒绝、征召关闭拒绝与Escape不拒绝分开；非receipt征召确认页 back/escape 回列表。各列表精确匹配，不靠重复同key绑定。 |

## 独立计算的接线与输入边界

1. `diplomacy_war_snapshot.hpp::DeclarationFrame` → `diplomacy.declaration_snapshot.request`、`preview`、`live`。国家、省份及条款由显式调用方传入；`dillen.assembly.diplomacy::preview_declaration_snapshot` 在独立预演中计算 33000 FIFO 影响。正式宣战仍只消费已有合法帧，不会因有 `player`／`selected` 自动造帧；旧函数同样没有调用侧。输入、顺序及示例见 `diplomacy_declaration_snapshot.md`。
2. `economic_action_parameters.hpp::ProjectEmbargoThreat` → `diplomacy.embargo.spread_milli`。返回独立 Object；它不替代正式禁运及结算时对已有威胁值的校验。输入是严格校验的打包图：不可达省份的坏边也报错，不宣称与旧 helper 对损坏图的惰性报错时机一致。契约和正反夹具见 `diplomacy_embargo_projection.md`。

## 本轮静态迁出：B3 菜单、B4 排序与 B5 生命周期

- **B3（主线已交付）**：`diplomacy.sharing.menu` 以独立字段发布门禁；`diplomacy.menu.choices` 逐个绑定 `diplomacy.sharing.menu.*` 的四个 Boolean 标量，`share_technology` 的 visible/enabled 只取 `share_visible/share_enabled`，`stop_sharing` 只取 `stop_visible/stop_enabled`。不可见不产行；可见但不可用仍产灰行。`diplomacy.actions` 与最终 `diploaction_list` 沿用这些结果。世界提交仍走原权威。许可 Power 的交付映射见上表。
- **B4**：旧 `expedition_dialog.hpp::NaturalLess/Rebuild` 按连续数字段长度、再按同长段的字节比较（保留前导零）；其余字符按原顺序。发送、归还、召回三棵 `diplomacy.expedition.*.tree` 都明确以 `exp.key` 升序、`comparator=natural` 排同级节点。复用现有 GuiListPublisher 的缺值置后、最终 rowID 平局及父子 DFS；不是新加引擎 comparator。
- **B5 菜单顺序**：旧 `diplomacy_offers.hpp::MenuRank/Refresh`、`main.cpp::RefreshParameterRows/AppendOffers`、`diplomacy_action_rows.hpp::AppendOfferRows` 和 `parameter_receipts.hpp::Rows` 分别给出固定操作排名、参数回执行序和普通回执实体顺序。现以 `diplomacy.menu.choices` + `diplomacy.menu.ordinary` 生成一个 `diplomacy.actions`，发布为 `diploaction_list`。白和按可提议战争逐项、取消贸易按可撤路线逐项；参数回执排在普通回执之前，普通回执跨种类按真实 offer ID（不按本地化名或创建时间）。外目标只看双方，自己/无目标仍可看普通收发件；等待行不可点击。显示行保留原 typed source 与实体 ID，不用行位置提交。
- **B5 目标与会话**：`diplomacy_{player,dialog,publication,preview}_invalidation.dasset` 使用通用 world/context 通知。面板玩家变化才重新初选国家；目标变化、退出面板、重载/回退等上下文边界放弃旧目标的弹窗、确认、选择和展示快照，不执行拒绝或任何世界命令。正常向前 publication 只使派生的许可预览过期，不把本地草稿、窗口和选择逐 tick 清空。
- **B5 同目标刷新**：对照 `war_choice_dialog.hpp::Refresh/RefreshReceipt`、`war_call_receipts.hpp::SameInvitation` 和 `expedition_dialog.hpp::Offered/Rebuild`：战争项按模式、目标和战争身份复核；无效选择回到列表，变更/不可答的邀请才关闭回复。远征按仍可提供的单位而非当前可见 tab/折叠行判断，保留其余本地状态。`licence_dialog.hpp` 与 `licence_orders.hpp::StaysOpen` 则区分目录设计、草稿条款和收件存续（待处理、双方、两日历月含截止时刻、未交战）；不能支付不是自动关闭的理由。声明见 `diplomacy_dialog_candidates.dasset`、`diplomacy_dialog_selection.dasset`。
- **B5 显示快照**：按 `diplomacy_offers.hpp::Preview/PrepareDeclaredRoles` 和 `main.cpp::SyncOfferDialog` 比较普通预览的行身份、双方、战争与角色集合；贸易另查当前 draft。分享列表在打开时冻结；停止分享和远征回复保持当时展示的类别/条款，实际答复核对真实请求；失败不把另一条新回执当原件提交。见 `diplomacy_dialog_context.dasset`、`diplomacy_dialog_requests.dasset` 和 actions/local_actions 的打开、复核、成功后关闭路径。

**待主线运行验收**：装载上述资产及 `diplomacy_state.gui` 后，执行 Prepare、全量 Bind 和七国场景。覆盖同目标前进 tick、目标 A→B→A、退出重开、同 stamp 重载/回退、选择失效/仍有效、同 ID 改条款、许可可见但付不起、混合入/出件以及同级 `2/02/10` 排序。统一窗口须在只读发布/回写结束后消费 `diplomacy.dialog.preview_work`（按 order，使用行中 action/source/row 精确派发），使已打开的目录或许可收件 COW 重算；不要在 refresh 回调重入，也不要把 condition=false 的 sequence 当跳过。no-list 按钮路由、COW 工作项被实际调度及最新资产装载结果以主线回执为准；静态接线不等于已通过运行验收。

## 已消费的动作续接 ABI

`action={name=... phase=click [list=...] [condition="..."] sequence={step=action.name ...}}`；叶动作仍使用 program/local 的原 role/input/parameter 绑定。router按 name+phase+list 精确查找；sequence沿用事件上下文，遇未处理或失败立即停止；condition=false 是失败而非跳过。顺序为“权威提交 → 本地reset”，不声称跨多个世界事务回滚。纯本地附加set.*原子性沿用现有消费者。该能力已经使用，不再列作待建/待接。

已解决项不再算能力阻塞：scope+expression、显式subject_type、object_contains作为Boolean表达式包装、单根资产、纯后置断言、COW preview_asset、typed DAG、string rowkey、资源fallback、列表merge/sort/parent/collapsed、local多键、动作sequence均有实际声明。GUI发布依赖顺序和会话alias契约另按本文执行；不能因为声明存在就声称七国读写验收已经通过。

## 真正旧实现范围之外

- 不扩展原未完成的完整交易运输/海路/护航/市场行为，只迁已有 draft/slider/propose/cancel 职责。
- 不扩展未完成的一般和约/整场 peace 或更多白和玩法，保持既有 bilateral terms/channel。
- `*_check.hpp` 是旧检查/探针，不迁为游戏规则；有检查文件不等于已迁运行功能。

## required_context_programs

本域冻结 **93 项**；相对早期 90 项增加以下三项。下列原生引用清单单列，最终以正式会话的 root/package 为准。

```text
dillen.assembly.diplomacy::confirm_stop_sharing
dillen.assembly.diplomacy::expire_invalid_licences
dillen.assembly.diplomacy::preview_declaration_snapshot
```

### 本域93项

```text
dillen.assembly.diplomacy::add_selected_goal_aquire_all_cores
dillen.assembly.diplomacy::add_selected_goal_barbarossa_war_goal
dillen.assembly.diplomacy::add_selected_goal_china_war_goal
dillen.assembly.diplomacy::add_selected_goal_restore_france
dillen.assembly.diplomacy::add_war_goal
dillen.assembly.diplomacy::alliance
dillen.assembly.diplomacy::buy_licence
dillen.assembly.diplomacy::call_ally
dillen.assembly.diplomacy::cancel_lend_lease
dillen.assembly.diplomacy::cancel_nap
dillen.assembly.diplomacy::confirm_call_accept
dillen.assembly.diplomacy::confirm_call_reject
dillen.assembly.diplomacy::confirm_expedition_accept
dillen.assembly.diplomacy::confirm_expedition_reject
dillen.assembly.diplomacy::confirm_licence_accept
dillen.assembly.diplomacy::confirm_licence_reject
dillen.assembly.diplomacy::confirm_stop_sharing
dillen.assembly.diplomacy::declare_limited_war
dillen.assembly.diplomacy::declare_limited_war_aquire_all_cores
dillen.assembly.diplomacy::declare_limited_war_barbarossa_war_goal
dillen.assembly.diplomacy::declare_limited_war_china_war_goal
dillen.assembly.diplomacy::declare_limited_war_restore_france
dillen.assembly.diplomacy::declare_war
dillen.assembly.diplomacy::declare_war_aquire_all_cores
dillen.assembly.diplomacy::declare_war_barbarossa_war_goal
dillen.assembly.diplomacy::declare_war_china_war_goal
dillen.assembly.diplomacy::declare_war_restore_france
dillen.assembly.diplomacy::dissolve_alliance
dillen.assembly.diplomacy::embargo_off
dillen.assembly.diplomacy::embargo_on
dillen.assembly.diplomacy::expedition_reclaim
dillen.assembly.diplomacy::expedition_return
dillen.assembly.diplomacy::expedition_send
dillen.assembly.diplomacy::expire_invalid_licences
dillen.assembly.diplomacy::guarantee
dillen.assembly.diplomacy::invite_faction
dillen.assembly.diplomacy::issue_call
dillen.assembly.diplomacy::join_faction
dillen.assembly.diplomacy::licence_accept
dillen.assembly.diplomacy::licence_reject
dillen.assembly.diplomacy::non_aggression
dillen.assembly.diplomacy::offer_access
dillen.assembly.diplomacy::offer_lend_lease
dillen.assembly.diplomacy::preview_declaration_snapshot
dillen.assembly.diplomacy::preview_licence_accept
dillen.assembly.diplomacy::preview_licence_catalogue
dillen.assembly.diplomacy::preview_licence_reject
dillen.assembly.diplomacy::purchase_licence
dillen.assembly.diplomacy::recall_expedition
dillen.assembly.diplomacy::renounce_access
dillen.assembly.diplomacy::request_access
dillen.assembly.diplomacy::request_debt
dillen.assembly.diplomacy::request_lend_lease
dillen.assembly.diplomacy::return_expedition
dillen.assembly.diplomacy::revoke_access
dillen.assembly.diplomacy::revoke_debt
dillen.assembly.diplomacy::send_expedition
dillen.assembly.diplomacy::send_white_peace
dillen.assembly.diplomacy::set_trade_place
dillen.assembly.diplomacy::share_aeronautic_engineering
dillen.assembly.diplomacy::share_artillery_theory
dillen.assembly.diplomacy::share_automotive_theory
dillen.assembly.diplomacy::share_base_strike_doctrine
dillen.assembly.diplomacy::share_cas_focus
dillen.assembly.diplomacy::share_chemical_engineering
dillen.assembly.diplomacy::share_electornicegineering_theory
dillen.assembly.diplomacy::share_fighter_focus
dillen.assembly.diplomacy::share_fleet_in_being_doctrine
dillen.assembly.diplomacy::share_grand_battleplan_theory
dillen.assembly.diplomacy::share_human_wave_theory
dillen.assembly.diplomacy::share_infantry_theory
dillen.assembly.diplomacy::share_jetengine_theory
dillen.assembly.diplomacy::share_mechanicalengineering_theory
dillen.assembly.diplomacy::share_militia_theory
dillen.assembly.diplomacy::share_mobile_theory
dillen.assembly.diplomacy::share_nav_focus
dillen.assembly.diplomacy::share_nuclear_physics
dillen.assembly.diplomacy::share_rocket_science
dillen.assembly.diplomacy::share_sealane_interdiction_doctrine
dillen.assembly.diplomacy::share_spearhead_theory
dillen.assembly.diplomacy::share_strategic_air_focus
dillen.assembly.diplomacy::share_submarine_engineering
dillen.assembly.diplomacy::share_superior_firepower_theory
dillen.assembly.diplomacy::share_tac_focus
dillen.assembly.diplomacy::share_technology
dillen.assembly.diplomacy::start_align
dillen.assembly.diplomacy::start_influence
dillen.assembly.diplomacy::stop_align
dillen.assembly.diplomacy::stop_influence
dillen.assembly.diplomacy::stop_lend_lease
dillen.assembly.diplomacy::stop_sharing
dillen.assembly.diplomacy::trade
dillen.assembly.diplomacy::white_peace
```

### 直接引用native83项

```text
dillen.diplomacy.economic::begin_trade
dillen.diplomacy.economic::cancel_trade
dillen.diplomacy.economic::edit_trade
dillen.diplomacy.economic::embargo_off
dillen.diplomacy.economic::embargo_on
dillen.diplomacy.economic::propose_trade
dillen.diplomacy.economic::request_debt
dillen.diplomacy.economic::respond_debt
dillen.diplomacy.economic::respond_trade
dillen.diplomacy.economic::revoke_debt
dillen.diplomacy.economic::rows
dillen.diplomacy.expedition::reclaim
dillen.diplomacy.expedition::respond
dillen.diplomacy.expedition::return
dillen.diplomacy.expedition::rows
dillen.diplomacy.expedition::send
dillen.diplomacy.faction::invite_faction
dillen.diplomacy.faction::join_faction
dillen.diplomacy.faction::respond
dillen.diplomacy.faction::rows
dillen.diplomacy.faction::start_align
dillen.diplomacy.faction::start_influence
dillen.diplomacy.faction::stop_align
dillen.diplomacy.faction::stop_influence
dillen.diplomacy.lend_lease::cancel_lend_lease
dillen.diplomacy.lend_lease::offer_lend_lease
dillen.diplomacy.lend_lease::request_lend_lease
dillen.diplomacy.lend_lease::respond
dillen.diplomacy.lend_lease::rows
dillen.diplomacy.lend_lease::stop_lend_lease
dillen.diplomacy.licence.purchase::order
dillen.diplomacy.licence.reply::respond
dillen.diplomacy.menu::rows
dillen.diplomacy.offer::alliance
dillen.diplomacy.offer::non_aggression
dillen.diplomacy.offer::offer_access
dillen.diplomacy.offer::request_access
dillen.diplomacy.offer::respond
dillen.diplomacy.opening_evidence::pair
dillen.diplomacy.pact::dissolve_alliance
dillen.diplomacy.pact::guarantee
dillen.diplomacy.pact::renounce_access
dillen.diplomacy.passage::revoke
dillen.diplomacy.sharing::rows
dillen.diplomacy.sharing::start_aeronautic_engineering
dillen.diplomacy.sharing::start_artillery_theory
dillen.diplomacy.sharing::start_automotive_theory
dillen.diplomacy.sharing::start_base_strike_doctrine
dillen.diplomacy.sharing::start_cas_focus
dillen.diplomacy.sharing::start_chemical_engineering
dillen.diplomacy.sharing::start_electornicegineering_theory
dillen.diplomacy.sharing::start_fighter_focus
dillen.diplomacy.sharing::start_fleet_in_being_doctrine
dillen.diplomacy.sharing::start_grand_battleplan_theory
dillen.diplomacy.sharing::start_human_wave_theory
dillen.diplomacy.sharing::start_infantry_theory
dillen.diplomacy.sharing::start_jetengine_theory
dillen.diplomacy.sharing::start_mechanicalengineering_theory
dillen.diplomacy.sharing::start_militia_theory
dillen.diplomacy.sharing::start_mobile_theory
dillen.diplomacy.sharing::start_nav_focus
dillen.diplomacy.sharing::start_nuclear_physics
dillen.diplomacy.sharing::start_rocket_science
dillen.diplomacy.sharing::start_sealane_interdiction_doctrine
dillen.diplomacy.sharing::start_spearhead_theory
dillen.diplomacy.sharing::start_strategic_air_focus
dillen.diplomacy.sharing::start_submarine_engineering
dillen.diplomacy.sharing::start_superior_firepower_theory
dillen.diplomacy.sharing::start_tac_focus
dillen.diplomacy.sharing::stop
dillen.diplomacy.treaty::cancel_nap
dillen.diplomacy.treaty::rows
dillen.diplomacy.treaty::signed_nap
dillen.diplomacy.war_actions::add_selected_goal
dillen.diplomacy.war_actions::call_ally
dillen.diplomacy.war_actions::call_choice
dillen.diplomacy.war_actions::choices
dillen.diplomacy.war_actions::declare_limited_war
dillen.diplomacy.war_actions::declare_war
dillen.diplomacy.war_actions::respond_call
dillen.diplomacy.white_peace::propose
dillen.diplomacy.white_peace::respond
dillen.diplomacy.white_peace::terms
```

此列表不替代原 native 的传递初始化/调度依赖。expire_invalid_licences 已可由明确命令调用；本域不擅自将其接进原日程。

## Query清单

### diplomacy_countries.dasset

- `diplomacy.countries.all`
- `diplomacy.countries.self`
- `diplomacy.countries.unaligned`
- `diplomacy.countries.neighbours`
- `diplomacy.countries.major`
- `diplomacy.countries.faction`
- `diplomacy.countries.continent`
- `dip.our_neutrality`

### diplomacy_details.dasset

- `diplomacy.standings.live`
- `diplomacy.standings.opening`
- `diplomacy.status.allies`
- `diplomacy.status.overlords`
- `diplomacy.status.subjects`
- `diplomacy.status.access_from`
- `diplomacy.status.access_to`
- `dip.neutrality`
- `dip.government_key`
- `dip.country_tag`
- `dip.ruling_ideology_key`
- `diplomacy.war_records`
- `diplomacy.relations.countries`

### diplomacy_expedition.dasset

- `diplomacy.expedition.send`
- `diplomacy.expedition.return`
- `diplomacy.expedition.reclaim`

### diplomacy_licence_catalogue.dasset

- `diplomacy.licence.candidates`
- `licence.money_milli`

### diplomacy_licence_receipts.dasset

- `diplomacy.receipts.licence`
- `licence.debt_principal_milli`

### diplomacy_menu.dasset

- `diplomacy.menu.choices`
- `diplomacy.menu.ordinary`
- `diplomacy.actions`

### diplomacy_receipts.dasset

- `diplomacy.receipts.alliance`
- `diplomacy.receipts.non_aggression`
- `diplomacy.receipts.request_access`
- `diplomacy.receipts.offer_access`
- `diplomacy.receipts.request_debt`
- `diplomacy.receipts.invite_faction`
- `diplomacy.receipts.join_faction`
- `diplomacy.receipts.trade`
- `diplomacy.receipts.request_lend_lease`
- `diplomacy.receipts.offer_lend_lease`
- `diplomacy.receipts.call_ally`
- `diplomacy.white_peace.inbox`
- `diplomacy.white_peace.outbox`
- `diplomacy.receipts.expedition`

### diplomacy_sharing.dasset

- `diplomacy.sharing.pair`
- `diplomacy.sharing.choices`
- `diplomacy.sharing.theories`
- `diplomacy.sharing.menu`

### diplomacy_trade.dasset

- `trade.good.crude_oil`
- `trade.good.fuel`
- `trade.good.supplies`
- `trade.good.metal`
- `trade.good.rare_materials`
- `trade.good.energy`
- `diplomacy.trade.draft`
- `diplomacy.trade.cancellable`

### diplomacy_victory.dasset

- `dip.victory.world`
- `dip.victory.owned`
- `dip.victory.held`
- `dip.victory.unaccounted`
- `dip.retained_vp_share`
- `diplomacy.faction_victory`

### diplomacy_war_choices.dasset

- `diplomacy.choices.declare_war.aquire_all_cores`
- `diplomacy.choices.declare_war.barbarossa_war_goal`
- `diplomacy.choices.declare_war.china_war_goal`
- `diplomacy.choices.declare_war.restore_france`
- `diplomacy.choices.declare_limited_war.aquire_all_cores`
- `diplomacy.choices.declare_limited_war.barbarossa_war_goal`
- `diplomacy.choices.declare_limited_war.china_war_goal`
- `diplomacy.choices.declare_limited_war.restore_france`
- `diplomacy.choices.add_selected_goal.aquire_all_cores`
- `diplomacy.choices.add_selected_goal.barbarossa_war_goal`
- `diplomacy.choices.add_selected_goal.china_war_goal`
- `diplomacy.choices.add_selected_goal.restore_france`
- `diplomacy.white_peace.proposals`
- `diplomacy.call.attacker`
- `diplomacy.call.defender`

### diplomacy_treaty_records.dasset

- `diplomacy.nap.signature`
- `diplomacy.added_goals`

### diplomacy_licence_quote.dasset

- `diplomacy.licence.catalogue`

### diplomacy_licence_reply_preview.dasset

- `licence.can_accept`

### diplomacy_licence_reject_preview.dasset

- `licence.can_reject`

### diplomacy_view_queries.dasset

- `diplomacy.assembly.alignment`
- `diplomacy.expedition.parents`
- `diplomacy.factions`
- `diplomacy.continents`

### diplomacy_ui_queries.dasset

- `licence.serial_plus_value`
- `licence.serial_minus_value`
- `licence.paralell_plus_value`
- `licence.paralell_minus_value`
- `licence.price_less_value`
- `licence.price_more_value`
- `diplomacy.country_view`

### diplomacy_parameter_queries.dasset

- `sharing.stop_request`
- `diplomacy.sharing.shared`
- `exp.return_date`
- `exp.reclaim_date`
- `diplomacy.expedition.collapsed`
- `diplomacy.expedition.selection`

### diplomacy_facts_queries.dasset

- `diplomacy.relation_facts`
- `diplomacy.goals.by_us`
- `diplomacy.goals.at_us`
- `diplomacy.wars_without_goal_record`

### diplomacy_licence_models.dasset

- `diplomacy.licence.models`

### diplomacy_selection_queries.dasset
- `diplomacy.assembly.focus_owner`

### diplomacy_dialog_context.dasset
- `diplomacy.assembly.viewer`
- `diplomacy.assembly.selection`

### diplomacy_call_receipt.dasset 新增收件主体来源

- `diplomacy.assembly.call.inbox`

### B4/B5 对话框 Query

- `diplomacy_dialog_context.dasset`、`diplomacy_preview_owner.dasset`：`diplomacy.dialog.panel_player`、`targets`、`offer_roles`、`preview_owner`（以下均同 `diplomacy.dialog.` 前缀）。
- `diplomacy_dialog_candidates.dasset`：`exp_units`、`war_options`、`licence_inbox`；`diplomacy_dialog_selection.dasset`：`exp_next`、`licence_next`、`war_next`、`offer_next`、`relation_next`。
- `diplomacy_dialog_requests.dasset`：`sharing_choices`、`stop_request`、`confirm_expedition`、`confirm_call_ally`、`confirm_licence`、`preview_work`。

## 核验与冻结交接

- filters仅保留比较语法，完整谓词使用where；外部国家 Query 显式声明 subject_type=dillen.country；Query role为name/reference_kind/reference_type/minimum_count/maximum_count，SourceLayout role仍entity_type/cardinality/missing。
- object_contains/context_condition作为表达式放在compare中；没有为了内容扩大parser别名。
- 6个 confirm 的提交后纯断言保留 trigger、require_trigger和scope min/max；无空写假效果；通用纯断言补口由主实施。
- 所有新文件一文件单根；集合先解包value；many Value行显式row_key，不把下标0当身份；新型号列与报价按design引用相合。
- 文本依赖放入同一个 diplomacy_text.dasset，保证其声明内先有输入文本再format/join；无跨文件排序假设。
- 国家选择、对话框派生状态与预览归属由上述单根 Query/subject/invalidation/action 声明处理；`selected_country_available` 是 Boolean，国家/回执行身份按精确十进制 String 传递。B4/B5 不引入 SourceLayout、世界命令或新引擎键。
- call.opponents 移除 presentation 不接受的裸 types 联合列表，改以国家 Scope 保留原敌对阵营谓词；exp.return_date/exp.reclaim_date 的固定规则引用为 constant→reference，年/月/日/日内unit共8处全部使用已核 parser 和 Resolver 的 calendar_decode(part, units_per_day, units_per_tick, month_lengths, value)，当前时刻仍由原 calendar 读取。
- 本域只做源码/声明静态核对：invalidation 的 reset/erase 均在单根 content 内；菜单四个 Boolean 绑定与生产者相符；三棵远征树均指定 natural。不构建、不跑 Prepare/探针/运行测试。主线负责新摘要、正式 Prepare、全量 Bind 和七国执行；旧快照结果不替代本版验收。
