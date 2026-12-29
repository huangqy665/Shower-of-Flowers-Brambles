# Statistics 实际迁移清单

> 2026-12-30：下文为迁移时的清单。现行部队行区分层级和型号，点击分队进入原生 `brigade_view`，装备提示及详情均以所选单位为准。见[接线与复验](../../../Project-Dillen游戏原生内容接入进度记录表.md#L276)。

## 范围、命名与验证状态

- 内容范围为本目录；另经明确授权修改 Project-Dillen/lib/interaction/gui_list_publisher.cpp/.hpp 的通用 sort/pivot/group/tree 消费者。没有向 C++ 增加国家、账本页号、战区或战争业务分支。
- 未修改 root/package/CMake/旧 apps/原 GUI/GFX/CSV/其他域；未构建、运行探针、测试或提交。纯文本协助由 Sagan 在本域文件落盘，不重复覆盖其改动。
- 主线程确认的是较早快照的正式 Prepare/独立 Query Bind；本次 HQ aliases、Audit、列表与动作收尾尚须中央重新验收。本文“已迁”指实际声明及真实消费者，不宣称未经运行的数据结果通过。
- namespace 为 dillen.assembly.statistics；source_layout binding 为 game.assembly.statistics；pattern 仅 statistics_commands.txt；根文件均使用 statistics_ 唯一前缀。
- required program **未增加**：仅 dillen.assembly.statistics::oob_assembled，位于 statistics_source_layout.dsource / statistics_commands.txt；显式 country subject、identity、namespace、trigger/commit_predicate。它是读取 initialization.history.fields.oob.status 的权威只读 predicate，不是世界写命令。
- statistics_state.dasset 只加载新增 statistics_state.gui；payload SHA-256：ccc1c52da410b2445f3a6347ee05f0788962331c0c6fce3f539220797485b0fd。
- 本轮没有业务 Effect 需要复制或按参数生成 IR；世界操作继续复用其他域已有权威程序。本域不能用只读空 entry 冒充 save/rollback 操作。
- **旧已完成职责的声明迁出无遗留，B=0。最后两个共享消费者边界均已实际接入，未转列 D；这不等于中央运行验收已经通过。**

## A：已经落盘的旧完成职责

路径相对本目录。数字列和显示列分开，缺数据不补零；窗口、相机、Line/Pie 绘制与通用缓存的后续接线不重造。

| 旧文件 / 函数职责 | 实际新声明路径 / ID | 迁出内容 |
| --- | --- | --- |
| apps/game/theatre_ledger_panels.hpp / Source::Assembled | statistics_commands.txt / oob_assembled；statistics_source_layout.dsource | 真实 OOB assembled 条件，Query 的 context_condition 消费该程序。 |
| 同文件 / Source::Allies、MakePage(2..4) 国家顺序 | statistics_country_order.dasset / statistics.country_order；statistics_force_countries.dasset / ledger.force_countries | 己方→有领土 outgoing alliance→有领土 incoming alliance→单一 faction 成员去重；账本再接有领土属国。使用真实关系次序，非全局 force ID 代替国家顺序。 |
| 同文件 / ReadForces 主体读取 | statistics_force_identity.dasset / theatre_unit、theatre_unit_location/base/parent | 实际 force id、owner、kind、原名与稀疏位置/基地/父引用；保留未部署单位身份。排除非唯一归属、空 kind 和 manifest。 |
| 同文件 / Synchronize HQ 列表与失效选择回退 | statistics_theatres.dasset / my_theatres、allied_theatres；statistics_hq_selection.dasset / theatre.candidates、theatre.default_reference、theatre.selected_rows；statistics_subjects.dasset / statistics.saved_theatre、statistics.theatre | 使用 Nash 的真实 gui_subject_binding：有效原选中优先，否则第一己方 HQ，再第一盟方 HQ。row_source=theatre.selected_id 精确读稳定 ID，不经浮点、不伪造外部 theatre alias。 |
| 同文件 / Handle(theatre.select) | statistics_actions.dasset / 两个 theatre.select；statistics_lists.dasset / theatre.my_rows、theatre.allied_rows | 精确 name/phase/list 与 itemId；同 HQ 清 statistics.empty 而不动 collapsed，换 HQ 才清 collapsed；选中 ID 与主操作原子提交。 |
| 同文件 / ReadDetail、Handle(theatre.fold) | statistics_hierarchy.dasset / theatre.oob/oob_types/oob_parents；statistics_lists.dasset / theatre.tree；statistics_actions.dasset / theatre.fold | 有效同属、单父的编制后代；真实 parent DFS；仅有效分支可折叠。stable upsert 保留原 row.id，enabled=0/1 切换；collapsed 行记录根引用并匹配 statistics.theatre，旧根的折叠不会污染自动回退的新根。 |
| 同文件 / Append 战区选中标记与树文字 | statistics_hq_text.dasset / theatre.row_name、tree_indent、branch_marker、theatre.row_text、next_collapsed | 选中 “> ”；min(depth,12)*2 空格；分支 +/-；与当前 tree.collapsed 一致。后置文本保存 resolved alias 的精确 ID 到 theatre.selected_id，默认选择可持续。 |
| 同文件 / Display 与树 KindKey 区别 | statistics_hierarchy.dasset、statistics_selected_theatre.dasset、statistics_theatres.dasset、statistics_units_*.dasset、statistics_commanders.dasset / display_key、has_name；hierarchy/type_key | 原名优先，其次 unit type。Display 未知 kind 回退原 kind 字符串；仅独立树类型标题的未知 KindKey 为空，不能混用两种规则。最终本地化见 C。 |
| 同文件 / ReadDetail 兵种摘要 | statistics_theatre_summary.dasset / theatre.forces；statistics_lists.dasset / theatre.force_summary；statistics_summary_text.dasset / theatre.forces | 仅叶兵种，类型必须完整；按原 type 键计数和排序，再本地化并逗号拼接，不重算单位权威属性。 |
| 同文件 / SelectedHqProvince、theatre.goto | statistics_theatre_focus.dasset / theatre.focus_province、theatre.can_focus；statistics_actions.dasset / theatre.goto、statistics.focus | 己方 HQ、唯一 location、has_position、正 source_id；真实 entity_source 交给通用 host=focus。限定 widget 事件；focus 成功后执行完整 reset，失败不执行后续 reset。外层与 focus 子步骤均消费 requires_current=yes/context_subject=country。 |
| 同文件 / Open、Close、Handle 页签导航 | statistics_actions.dasset / panel.theatre、panel.statistics、theatre.close、ledger.close、ledger.overview/economy/misc/military/next/previous；statistics_navigation.dasset | 26 页循环与 0/6/12/13 分组；打开先 Close 等价 reset，清 HQ/折叠/页码/44 个排序键；goto 关闭使用同一 reset。 |
| 同文件 / Sort、Handle(ledger.sort)、逐页排序保留 | statistics_sort.dasset / ledger.sort.current、ledger.headers、ledger.columns.0..21.actions；statistics_actions.dasset / 22 个 ledger.sort；statistics_lists.dasset / ledger.rows.*、ledger.column_buttons.* | 表头提供真实字段与 next_direction，同列反转、新列升序，按页保留；动态 field_source/direction_source；空文本与缺值置后，最终 ID 稳定裁决。没有展开数百个双向视图。 |
| 同文件 / Synchronize、ResetContents 的重置值及上下文切换 | statistics_context.dasset / dillen.assembly.statistics.context；statistics_actions.dasset / statistics.contents_reset、swm.context_reset、statistics.context_reset；statistics_state.gui | event=context_changed subject=country 注册 50 个 scalar reset 与 2 个 type=list 空列表，完整 HQ/折叠/page/sorts、战争选中/初选标记/tab/duration；swm.selected.available 重置为 true 以恢复真实空列表输入。保留窗口开关；alias 前序求值、重置后再消费，正常前进不清状态；相同 stamp 但不同 snapshot 且 publication 不前进也触发。 |
| 同文件 / MakePage(0) | statistics_national.dasset / ledger.countries/factions/victory_points；statistics_lists.dasset / ledger.rows.0 | 有领土国家、阵营、受控省份真实 VP 和稀疏合并；Integer/Decimal 的实际 VP 读取，不填缺少的 offmap/total。 |
| 同文件 / MakePage(1) | statistics_victory_provinces.dasset / ledger.vp_provinces/vp_controllers/vp_neutral/vp_factions/vp_cells、ledger.columns.factions；statistics_lists.dasset / ledger.rows.1 | 正 VP 省份、唯一控制国、中立列、动态阵营交叉列；pivot 到显式省份 rowID。单元格原数字及 general8 显示双列。 |
| 同文件 / MakePage(2..4) | statistics_force_counts.dasset / ledger.columns.2/3/4、ledger.columns.forces、ledger.force_frames/force_rows/force_cells/force_totals；statistics_lists.dasset / ledger.rows.2/3/4 | 己/盟/属国完整国家行；branch/buildable、assembled 和全部类型完整门槛；逐兵种计数、总数、按 type 键动态列与 pivot，原数字用于排序。 |
| 同文件 / MakePage(6..7) | statistics_provinces.dasset / ledger.provinces、ledger.territory.*、ledger.buildings.*；statistics_lists.dasset / ledger.rows.6/7 | 受控省份 manpower/leadership、11 类实际建筑等级与真实稀疏列。 |
| 同文件 / MakePage(8)、Source::Day | statistics_flow_categories.dasset / ledger.flow.categories；statistics_flows.dasset / ledger.flow.crude_oil/converted_to/converted_from；statistics_lists.dasset / ledger.rows.8 | 16 原分类，当日 7 类 refinery_income、当日 settled 的 fuel/crude_used；不填无 producer 的其余资源单元格。 |
| 同文件 / MakePage(9..10) | statistics_strategic_resources.dasset / ledger.strategic_resources/resource_order/resource_provinces/resource_groups/resource_rows/resource_cells、ledger.columns.resources；statistics_lists.dasset / ledger.rows.9/10 | StaticDefinition 的 virtual_path/line/column 和固定前缀 source_key 次序；前九/剩余资源；每资源按原 controls_region 顺序纵向对齐，省份本地化后 pivot。重复格严格拒绝。 |
| 同文件 / MakePage(11) | statistics_convoys.dasset / ledger.convoys；statistics_convoy_places.dasset / ledger.convoy_origins/destinations；statistics_lists.dasset / ledger.rows.11 | routes 的正 id、起终点、ships/escorts；不以数组位置造身份。 |
| 同文件 / MakePage(12) | statistics_ministers.dasset / ledger.ministers.people/personalities/ideologies；statistics_lists.dasset / ledger.rows.12 | 十类真实任职、姓名、personality/ideology、职位；职位序号行身份另保留 person Reference。泛型 static_profile 在本次 object_get 中核验 dillen.person.minister_definition 后读取 definition_fields，不改全局 schema。 |
| 同文件 / MakePage(13..18) | statistics_units_regiment.dasset、statistics_units_ship.dasset、statistics_units_wing.dasset / ledger.units.*、unit_types.*、unit_attributes.*、unit_location.*、unit_parent_location.*、unit_base.*、unit_parent_base.*、unit_ancestor.*；statistics_lists.dasset / ledger.rows.13..18 | 原名/类型、strength/organisation、直接或仅直接父位置/基地、最近同 kind 祖先、每军种原五项 paid_effective 属性；复用已计算权威属性，不复制军事机制。 |
| 同文件 / MakePage(19..21) | statistics_commanders.dasset / ledger.commanders.19/20/21、skill/experience/assignment/trait1..4；statistics_lists.dasset / ledger.rows.19..21 | 正 rank、陆海空分类、当前唯一有效指派及前四 trait；assignment 使用真实 Display。泛型 static_profile 经局部 typed object_get 核验 dillen.commander.definition。 |
| 同文件 / Charts | statistics_pies.dasset / ledger.pie.all/types.*；statistics_lists.dasset / ledger.sorted_pie.all/types.* | count/supply/fuel/reinforcement，后者 max(0,max_strength-strength)；22 三军、23 陆、24 空、25 海，完整门槛、总量 >0.1、正切片、原 ABGR 配色和 label 键序。几何复用原生 Pie。 |
| 同文件 / 标题、固定/动态表头 | statistics_ledger_columns.dasset / ledger.title_key/table/columns；statistics_sort.dasset / ledger.headers；statistics_text.dasset | 26 标题、table 标志、固定/动态列选择、短名回退；各页面表头独立稳定 ID，不用本地化文本作为业务身份。 |
| apps/game/war_statistics_panel.hpp / ReadRows | statistics_war_opponents.dasset / listbox_countries、swm.country_order/country_color/last_peace/begin/end；statistics_lists.dasset / swm.countries | 真实当前敌国、同 origin 开局、accepted 白和、未来排除、双边同边排除、present/order/tag/id 顺序、实际颜色与日历。完整日期提示见 C。 |
| 同文件 / Sync 选择集、Handle 单行/整组选取 | statistics_selection.dasset / swm.choices.all/present/none/current、swm.selection；statistics_actions.dasset / swm.toggle_enemy、swm.select_all/present/none；statistics_lists.dasset / swm.selected、swm.capture_marker | 只首次同步默认选 present；随后按 tag 保留并修剪消失对手，新出现对手不擅自选中。stable upsert match_field=swm.tag；next_selected 0/1；typed swm.selection 为真实 country Reference List。 |
| 同文件 / Handle 标签/周期、Open/Close | statistics_actions.dasset / swm.tab_naval/air/land、swm.duration_1/2/3、panel.war_statistics、swm.close；statistics_view_state.dasset | 本地 tab/duration、旧按钮 frame、关闭/重开保留周期和选择；会话重启由独立 context_reset 清，触发见 B。 |
| 同文件 / Receipts、RecordedRaidImpact | statistics_war_receipts.dasset / swm.convoy_receipts/land_receipts/convoy_impact/convoy_zero_transport_sample | committed 序号/水位/损失/海区/现属门槛，complete ended 非 sea_air 陆战全场实损；匹配 source_sequence/units 战略事件，只有真实零运输损失才发布零增量样本。 |
| 同文件 / LatestReceipt | statistics_war_periods.dasset / swm.convoy_period/land_period；statistics_latest_receipt.dasset / swm.latest_convoy/land、swm.latest_convoy_impact/zero_transport | selected、30/360 日/全冲突、重新开战晚于白和、无和平日期只选全冲突；units→sequence→source 唯一最新；三个中间帧复用，receipt 日历按 world.clock.calendar 解码。 |
| 同文件 / Columns、Scale、Chart 数据 | statistics_war_series.dasset / swm.series_columns/series_metrics/series_points | 14 轴、同长 30/12 槽、非负列、跨敌 total/peak、成对 scale、横轴归一化与 1/100 纵量化；缺列独立不可用，几何仍由原生 Line。没有 ring producer 属 D。 |
| 同文件 / Metrics、Number、Filled、AppendReceipt/AppendRows | statistics_war_readouts.dasset / swm.raw.*、swm.key.*、swm.cmp_top/bottom/_known；C 节文本资产 | typed columns、18 项旧标签、2/1 位小数、1/2 容差、海战低值好/陆战高值好和已知标志；完整文字、日期与 general8 见 C。 |
| 两面板 flag 资源读取 | statistics_resources.dasset / theatre.flag、swm.flag | gui_resource_binding 用真实 tag 选择旗帜，resolver 顺序存在性与 .available；无未消费的资源 kind 或假图。 |
| apps/native_world_inspector.hpp / Audit、NativeCountryAudit::Summary | statistics_audit_raw.dasset / statistics.audit.country_raw/province_raw；statistics_audit_raw_text.dasset；statistics_audit_lists.dasset / country_index/province_index；statistics_audit_results.dasset / country_errors/province_errors/country_gaps/province_gaps/errors/gaps/counts；statistics_audit_summary.dasset / session.audit_summary | 国家 tag 大写去重、缺失身份、active 与 owned/exile 一致性、多首都、缺/非自有首都；省份 ID、多 owner、国家及 rebel controller、无 owner 有 controller；真实 origin path/line/status；全部计数与各前八条 ERROR/GAP。按原国家→省份及规则顺序输出，不是无 producer 的 host。 |

Audit 中原 duplicate-core 防线复用 Project-Dillen/src/world/relation_index.cpp 的权威 endpoint 唯一性：Add 拒绝相同 type/source/target，合法 snapshot 不可能带重复 core 边。未伪造一个恒零 Query，也未把该原诊断归到旧未实现。其余身份字段重复可能真实存在，由通用分组 ordinal 诊断，不做全省份两两 DSL 扫描。

## B：旧已完成而未迁出项 = 0

原 B 的 toggle、sort、pivot、源顺序、默认 HQ、精确选择/重置、树文字及三组文本职责均已落实到 A/C 的实际声明和消费者。没有把旧已完成项转入 D 或交给后续窗口阶段豁免。

最后两项已在消费者真实落盘后接线，现冻结本域。以下是闭合证据，不是待实现 ABI；最终 Prepare/Bind、七国实际读取与回归仍由主线程执行。

| 最后闭合的旧职责 | 实际声明与消费者证据 |
| --- | --- |
| Synchronize / Sync 的相同 stamp 新 snapshot 边界 | statistics_context.dasset 注册 event=context_changed subject=country；gui_query_publisher.cpp 的 resetContext 已包含 snapshot_ != &world && world.Publication() <= publication_，不再仅依赖 stampChanged。50 个标量及 2 个空列表在 country alias 求值后重置，再执行其消费者；成环拒绝。 |
| Handle(swm.toggle_enemy) 的 present/past 行 widget 校验及过期保护 | statistics_actions.dasset 已声明 source_widget_source=swm.action_widget；statistics_selection.dasset 的 swm.choices.current 真正生产 String 字段，present>0 为 background_button_present，否则 background_button_past，再经 statistics_lists.dasset merge 到绑定的 swm.countries。gui_command_router.cpp 在唯一 itemId 行读取该键并严格比较事件 widget，缺行/重复/非 String/不匹配均拒绝，且与 literal source_widget 互斥。31 个旧必要动作绑定同时消费 requires_current=yes/context_subject=country；country 复用 session_subjects 声明。 |

## C：本轮统计文本迁出清单

本节只记录已落盘的真实 gui_text_binding / gui_query_binding，不代表已经运行 Prepare、Bind 或正式数据验证。原 B 的三组文字职责按下表拆开核对；非文本职责见 A，最后共享消费者闭合证据见 B。

| 旧文件 / 函数职责 | 实际新声明路径 / ID | 具体迁出内容 |
| --- | --- | --- |
| apps/game/theatre_ledger_panels.hpp / Cell::Cell(optional<double>) | statistics_text.dasset / dillen.assembly.statistics.text | notation=general integer_mode=precision precision=8 覆盖 VP、动态阵营/兵种计数与总计、manpower/leadership、11 类建筑、实际 refinery 收支、运输船/护航舰、strength/organisation、15 项部队属性、rank/skill/experience。输出 vp.text、points_text、neutral.text、cell_text、total_text、各属性 .text 等；显式对齐旧 double 的 8 有效位显示，保留原数值，缺值不改成零。 |
| 同文件 / Source::Local、Source::Province、MakePage 短名及 ReadDetail 形容词 | statistics_text.dasset / dillen.assembly.statistics.text | 66 组 Local 中间声明合并为 text + fallback_source；Province、short_text、theatre.adjective_translation 使用 key_echo_missing=yes，大小写精确的 key-echo 触发数字/全名/国名回退；删除不能比较两个动态字符串的旧 condition。 |
| 同文件 / Display、ReadDetail OOB_LABEL | statistics_text.dasset / theatre.display_label、theatre.display_name、theatre.name、theatre.oob_label、theatre.formation、theatre.type 及祖先/将领 assignment.name | 原名优先，其次 unit/kind 本地化；display_key 的计算仍由既有 Query 负责。树的类型标题读取独立 type_key，不把 Display 的未知 kind 原串回退混入 KindKey。OOB_LABEL 缺翻译回到原 key，只替首次 COUNTRY_ADJ；无 token 保留模板。 |
| apps/game/war_statistics_panel.hpp / Filled、BindMetrics | statistics_text.dasset / swm.label.*、swm.max_top/max_bottom、swm.our_defender 等 18 项旧输出 | 使用 token_mode=first；fallback_source 与 no_token_source 均指向已经完成 2/1 位格式或“—”的实际值，翻译缺失/为空/模板无声明 token 时返回实值，不把 CSV key 当数值。 |
| 同文件 / Number、AppendReceipt | statistics_receipt_text.dasset / dillen.assembly.statistics.receipt_text；swm.latest_convoy.base_text、swm.latest_land.base_text、swm.receipt_note | 复用已选出的最新 receipt、实际 calendar_decode 年月日和 id/sequence 对齐的 impact/zero_transport；运输附文、impact、陆战损失及单次样本显式使用 notation=general integer_mode=precision precision=8，对齐旧 Number(double)。附文顺序保持运输增量后团结度；只有真实样本存在才追加，optional join 不补造值。 |
| 同文件 / AppendRows | statistics_z_localization.dasset / dillen.assembly.statistics.localized_rows；swm.countries 行的 swm.begin / swm.end | 在稀疏日期已合并后发布原 GUI 键；没有日期时“未记录”，present 优先 Local(SWM_RECORDS_TODAY)，日期模板按 Filled 规则替首次 DATE。listbox_countries 的 swm.country 保留空 tag→“未记录”、其余 Local(tag)。 |
| 同文件 / Append 的缺数据说明与单次运输样本 | statistics_receipt_text.dasset / swm.chart_note、swm.chart_note.linechart_*；statistics_text_queries.dasset / dillen.assembly.statistics.text_queries | 真实 country 主体决定 text_ready；typed 对手/选择决定 text_counts。提示优先级为世界不可用→无对手→未选择→缺完整序列。仅 our_convoy_ic/our_convoy_cargo 且最近 receipt.source 等于玩家、真实 transportDelta 存在时改为“单次”样本；没有假 ring。14 个旧 chart 名均有对应说明输出，显示时机仍由原图表是否可绘制决定。 |
| 同文件 / Open 的 tooltipSource 本地化、RouteInput 的 SWM_BUTTON_SHOW | statistics_tooltip_text.dasset / dillen.assembly.statistics.tooltip_text | 覆盖原 war_statistics_controls.gui 的 17 个 tooltipSource 和 SWM_BUTTON_SHOW；发布相同归一化数据键，缺/空翻译回到原 CSV key，不修改原 GUI/CSV。 |

文本整合契约：

- 新增 Query 只有 swm.text_ready、swm.text_counts、swm.text_latest_owned；entity Query 显式 subject_type=dillen.country / scope name=subject。外部主体仍是 country alias；opponents 从 listbox_countries、selected 从 typed swm.selection、latest 从 typed swm.latest_convoy 读取，无新权威操作、无新 required_context_programs。
- 动态数字列保留 cell 原数值，另发布 column_text（原 column 加 _text）和 cell_text。statistics_lists.dasset 已增加第二组 pivot merge 消费 column_text/cell_text；数值列仍保留原数值参与排序，不按显示字符串排序。
- 最终格式契约：通用 general 的 Integer 默认 integer_mode=exact，保留精确全数字；仅上述旧 Cell/Number(double) 对应的 63 项 general-8 format 显式声明 integer_mode=precision。日期、省份编号、收据整数船数与固定小数格式不变。中央已确认 first 模式保留未声明 token / 裸 $ 原文；本代理未运行验证，实际输出由中央统一验收。
- 本次只做声明与消费者源码对照；未构建、未执行 Query/命令/探针/测试。新资产与改动后的摘要由主线程统一载入、Prepare/Bind 和正式数据验收。

## D：确实原来未完成

- RingReader / SetWarStatisticsRingReader 只有接口，没有注册 producer；不造八列零 ring、不把 receipt 冒充历史月/年/全冲突损失序列。
- 旧账本 offmap/total VP、沉船页、领土四种资源产出、资源流多数单元格、人物可任职位、部队 order 本来没有实际数据，保持空缺。
- 战区姿态、即时需求、目标、当前行动等原控件隐藏，不能把 OpenHOI3 更完整玩法补算成本轮旧完成职责。
- 陆战 loss 是全场实际 strength loss，不是 IC/manpower；运输船非零损失没有完整 IC/吨位转换 producer。
- 旧实际地图链路仅 province index picking→主体/面板及地图/labels；没有已接通 force counter renderer/force visibility/force picking。M13 在主线程，本域不重做。
- 旧 production/division_designer 的 GFX_counter_<type> 选择、expedition 首个 Part child 兵种图确实已完成，但属于其他域，不是 D；本域旗帜声明不冒充它们。

## 主线程最低正式输入与实际发布次序

1. 初始化 statistics_state.gui：statistics.panel String；ledger.page_index Integer 0..25；22 页 field/direction String；swm.open Boolean；tab/duration Integer 0..2；theatre.selected_id **String** "0"；swm.capture_marker.available Boolean false；空 List swm.selected、theatre.collapsed、statistics.empty。force ID 不经有符号/浮点截断。
2. 外部 country alias 必须是真实 dillen.country Entity；绝大多数国家 Query、force_counts、pies 均从它开始。无需旧 ledger_country alias，也无需宿主手造 theatre alias。statistics.theatre 由 subject binding 从 typed HQ 候选解析。
3. 同一常规 GuiQueryPublisher 合并本域常规 Query 和 gui_subject_binding，维持 typed DAG；内部对手/receipt/selection 不再作为同名外部 inputs 重注入。country 的 OOB assembled 使用已有权威初始化事实。
4. 正常阶段：常规 Query → statistics_text/receipt_text/tooltip_text 与资源发布 → statistics_lists → statistics_summary_text/statistics_hq_text/statistics_z_localization。后置 HQ 文本保留 resolved ID，后置日期文本消费已 merge 的 swm.countries。
5. Audit **必须分阶段**：statistics_audit_raw Query → statistics_audit_raw_text → statistics_audit_lists → statistics_audit_results Query → statistics_audit_summary。results 输入为已分组的 country_index/province_index List<Object>；不依赖 country alias。不能声称单个 Query publisher 会自动跨 List/Text 重排。最终 ABI 为 session.audit_summary String 及 .available。
6. war series 仅在有真实 producer 时输入 rings: List<Object>、axis: Integer 1..14；points 另需 swm_enemy: dillen.country。ring 项为 {enemy: country Reference, color: ABGR Integer, slots: [{id: positive Integer, values: Object}]}；values 的键是字符串 0..7，实际缺列保留缺失。不得为通过检查造 ring。
7. 最低可直接发布的只读组：national、provinces、theatres、force_identity、war_opponents、war_receipts（country + 已初始化真实世界）；Audit raw（world，无外部输入）。其余 DAG 依次消费这些 typed 输出与本地状态。
8. 最低动作验收：同/异 HQ 选择后检查折叠是否保留/清除；连续两次 theatre.fold；swm.toggle_enemy 后重发 selection；all/present/none；同列两次/换列/跨页保留 sort；close/goto 成功后的 reset。以真实 source list/itemId 验证失败原子性。
9. 本域已有权威操作验收只能是 oob_assembled 的 trigger/commit predicate，它不写世界。主线程需要的代表性 save/rollback 应选其他域已有世界 Effect，不为统计域伪造一次写命令。

## 性能与证据边界

- scopes 单元素 Object/List 帧保存 pie_units/total/types/slice、war_time/enemy_facts/opponents、series_selection/values/totals/scale、latest_units/sequence/identity、receipt_calendar、saved_choices/choice、force_frames、resource_groups。
- typed DAG 复用已读国家、对手、receipt、计数；不复制 existing 库/权威程序，不按参数重新生成 IR。latest 用线性多次聚合，不为每条候选重扫世界。
- 通用 list 追加 dynamic sort、显式 pivot、分组 ordinal/大小写规范化、折叠根匹配和 empty_as_missing；均由本域实际声明消费。pivot 冲突严格拒绝，group O(N log N)，不是 Audit 的全世界 O(P²) 字符串展开。
- 单视图行预算 100000、树深度预算 1024、Query 仍受统一指令/集合预算；源码大小不是性能证明。真实七国耗时/内存、Decimal 与旧 double 最末位/像素差异交中央运行，不宣称已通过。
- Line/Pie 通用绘制/缓存不重造；列表滚动/原窗口接线仍属后续宿主装配，不借此豁免 B 中的游戏重置语义。

## 参考与地图复用入口

- 对照 Project-Dillen/docs/DSL_ASSEMBLY_GAP_AUDIT.md、DECLARATIVE_ASSEMBLY.md、上述旧 apps；本地 OpenHOI3 的 Statistics、CStatisticSeries、LedgerColumns、TheatreScreenText、HierarchyLines 作为统计/编制职责参考，不移植其宿主代码或补零策略。
- 可复用 statistics_force_identity.dasset / dillen.assembly.statistics.force_identity：theatre_unit 返回 id/owner/kind/name；theatre_unit_location/base/parent 返回 typed 引用；稳定行身份为原 force Reference，不定义地图 visibility/picking 业务。
- apps/native_map_view.hpp Select、apps/game/main.cpp Select/BuildText/CenterOnEntity 属主线程；本域不重复 session 的 map current province→唯一 owner→tag 选择查询。
