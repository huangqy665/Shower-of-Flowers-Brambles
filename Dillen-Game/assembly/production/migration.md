# 生产、工业、师设计迁移交付

## 状态与边界

本目录交付真实 source_layout / Query / action / text / resource / list / guiData 声明。内容仅写入 Dillen-Game/assembly/production；本轮后续明确授权的唯一例外是 Project-Dillen/lib/presentation/gui/gui_declarative_data.cpp 的通用本地列表 P1/P2 修补。没有修改该 hpp，不改包、root、schema、CMake、旧 apps、原 GUI/GFX/CSV 或其他域。没有构建、探针、提交或本域自行性能验收。

主线程已确认前一一致性快照通过正式 Prepare / 语义冻结；本次收尾新增 prices、details、selection、文字组合、本地状态、IC 独立读数与手势快照、来源排序和资源约束，并补全部国家 Query 的 subject_type=dillen.country 与显式 scope name=subject，必须由主线程重新摘要和验证。这里的“声明完成”不等于已通过运行等价验收。本轮报告的 P1～P6 声明实现已闭合，下面逐项列出落点及中央尚需运行的验收；没有把本轮未运行的内容当作测试通过，也没有把旧完成职责移交下轮。

所有根文件使用 production_ 前缀，只有本 migration.md 例外。命令 namespace 为 dillen.assembly.production，source_layout binding 为 game.assembly.production，pattern 仅 production_commands.txt。未自写 package。

## Required Context Programs（仍为九项）

```text
dillen.assembly.production::order_unit
dillen.assembly.production::order_division
dillen.assembly.production::order_convoy
dillen.assembly.production::order_escort
dillen.assembly.production::order_building
dillen.assembly.production::cancel_production
dillen.assembly.production::deploy
dillen.assembly.production::set_ic_locks
dillen.assembly.production::set_ic_distribution
```

production_commands.txt 声明以上九项。validate_unit 是 production_source_layout.dsource 中的共享 apply_effect 模板，不是第十个 Context Program。旧 dillen.production::convoy_batch / escort_batch 仍是只读资格查询的现有依赖。新 prices/details/selection/IC 读数均为 Query，没有增加 required program。production.ic.allocations 替代原 production_ic 数值 Query；production_ic 现在是保持旧列表名的稀疏合并 view。动作的 query 来源已同步为 production.ic.allocations。

## 文件与消费者

| 文件 | 实际消费者 / canonicalName |
| --- | --- |
| production_source_layout.dsource、production_commands.txt | 既有 Native Source Layout；game.assembly.production |
| production_queries.dasset | gui_query_binding / dillen.assembly.production.queries |
| production_controls.dasset | gui_query_binding / dillen.assembly.production.controls |
| production_figures.dasset | gui_query_binding / dillen.assembly.production.figures |
| production_prices.dasset | gui_query_binding / dillen.assembly.production.prices |
| production_ic_queries.dasset | gui_query_binding / dillen.assembly.production.ic_queries |
| production_division_queries.dasset | gui_query_binding / dillen.assembly.production.division_queries |
| production_quote_queries.dasset | gui_query_binding / dillen.assembly.production.quote_queries |
| production_model_queries.dasset | gui_query_binding / dillen.assembly.production.model_queries |
| production_details.dasset | gui_query_binding / dillen.assembly.production.details |
| production_unit_preview.dasset | gui_preview_queries / dillen.assembly.production.unit_preview |
| production_division_preview.dasset | gui_preview_queries / dillen.assembly.production.division_preview |
| production_actions.dasset | gui_action_binding / dillen.assembly.production.actions |
| production_text.dasset | gui_text_binding / dillen.assembly.production.text |
| production_resources.dasset | gui_resource_binding / dillen.assembly.production.resources |
| production_list_views.dasset | gui_list_binding / dillen.assembly.production.list_views |
| production_invalidation.dasset | gui_invalidation_binding / dillen.assembly.production.invalidation；event=world_changed |
| production_state.dasset、production_state.gui | gui_source / dillen.assembly.production.local_state；GuiDeclarativeDataStore |

每个 .dasset 只有一个 presentation_asset 根。原 actions 中夹带的 controls、text 已拆开。state 的资源引用与文件摘要在 production_state.dasset，主线程统一更新最终包摘要。

## 逐职责映射：旧完成职责已落的实际声明

下表严格列实际计算/读取/资格/操作，不以 action 名或未消费 kind 充数。实现状态和未运行的验收分开记录，不能由声明存在或 Bind 成功推断运行等价。

| 旧文件 / 函数职责 | 新路径 / ID | 实际实现 |
| --- | --- | --- |
| production_ic_budget.hpp::Load | production_ic_queries.dasset / production.ic.snapshot、production.ic.allocations：ic_base、ic_seed、ic_valid、ic_load_*、ic_aid_* | 从显式 ic_budget、当日 live 或有效 startup seed 取 Q15；校验六项范围/总和、mask、援助上限；保留 production/supplies 投影修正；容量毫 IC、先结清再执行援助限额五毫容差。 |
| production_ic_budget.hpp::Settle、Move | 同文件 / ic_move_seed、ic_move_1～5、ic_move_final | 排除 moving/锁项，按旧 slot 次序分配整数商和余数、夹上下限、回补 moving；固定六槽最多五个其余可调项，不做参数化 IR 重生成。 |
| production_ic_budget.hpp::Encode、Pack | 同文件 / ic_encoded、ic_excess、ic_final、ic_display、ic_pin、ic_command | 仅预览移动时重算，普通显示与切锁不重分摊余数。锁项保留原 share；其余向下取整；顺序扣 excess；32768 比例、66000 进位、两段 pin 编码；大容量用商余分解避免 amount*32768 中间溢出。 |
| economy_production.hpp::StoreProductionIc | production_source_layout.dsource / execute_set_ic_distribution、execute_set_ic_locks | 重验当前 capacity/mask 和 changed，必要时同一事务先共享 set_locks 解锁，再共享 set_distribution；单独切锁校验当前掩码和单一位变化，不改写分配。 |
| economy_production.hpp::HandleProductionIc：锁、加减、need、拖动数值 | production_actions.dasset / economy.ic_lock、ic_more、ic_less、ic_need、ic_drag、ic_cancel；production.ic.allocations Query | +/-10 毫 IC，need-pin，drag_start 固定移动槽，drag 更新 normalized，release/drag_end 提交编码；同名跨 phase；数值、限额与可移动资格由 Query 生成，独立 need 结果参与可 pin/红色比较。press/drag_start 原子捕获 shares/capacity/locks/aidLimit；gesture_current 具名帧比较旧快照，变化时 effective_moving=-1，预览回到当前分配、command.changed=false，权威提交拒绝旧拖动。release/drag_end 成功后 sequence 重置手势。锁定行可在滑块或轨道上右键解锁，不能拖动；全锁后至少解除两行才能互相调配。 |
| economy_production.hpp::ReadProductionIc、SupplyNeed | production_ic_queries.dasset / production.ic.need.consumer、production、supply、supply_empty、reinforcement、reinforcement_empty、upgrade | 队列 cost 或 convoy/escort 规则与 modifier；当日 consumer demand；no-force/no-trade 零需求；typed force demand_day/demand_known 与供应状态；补给 Q15 rate 换算；no_reinforcement_work；不把旧未知增援/升级/补给量补成零。 |
| economy_production.hpp::ReadProductionIc 的库存发布 | production_details.dasset / production.inventory；production_text.dasset / economy.energy 等、economy.convoys/escorts/nukes | 库存整值截断、核弹两位；运输船/护航舰库存加“(+在造批数×batch_size)”；缺少库存字段的 known 标志与破折号。 |
| economy_production.hpp::AppendProductionIc 中的数据与文本 | production_ic_queries.dasset / production.ic.capacity、snapshot、shares、rows、zero、allocations；production_text.dasset / economy.ic_title、ic_amount、ic_need；production_list_views.dasset / production_ic、production.ic.sorted | 六固定身份、screen_row、金额、需求标签、百分比位置、援助 marker 比例；金额和需求按毫数转两位；按 screen_row 排列。容量、份额、每项需求独立评估；容量未知但份额有效时保留百分比，容量为0时即使份额未知也显示0.00，其他未知项显示破折号，不用0伪造已知。allocations 不再依赖整组 needs，因此未知需求不会隐藏已知分配。 |
| economy_production.hpp::LoadProductionDefinitions、ReadBuildLimits、SetChoices | production_queries.dasset / queue、division.catalog；production_source_layout.dsource / validate_unit | 分支、buildable/usable_by/default-active/科技解锁；现役类型计数、生产及 ready parts 计数；陆军/海军比例分组、minimum/max-percentage 配额；投产前同一个共享模板再校验。 |
| economy_production.hpp::ReadFigures | production_figures.dasset / production.unit_figures；production_quote_queries.dasset / builder.statistics | 国家科技字段读成共享 all_techs；每单位 unit_changes、unit_figures、unit_stats 中间帧；base+逐级 delta 的 raw 整数；零 delta 不依赖不存在的 level；逐列 known。师的 initialized 缺级补零与单型号缺级未知分别保留。 |
| economy_production.hpp::DesignEfficiency、PriceDesign（列表报价） | production_prices.dasset / production.prices | 永久/未到期修正、十个政府职位部长特性；实践值 5 基准、正差>1 平方根、折扣封顶、科技等级和、预备役与修正上下限；整数 raw、显式 storage 边界；共享国家效率 scope 在单位循环外。queue 消费实际价格而不是把基础 build_cost 当最终报价。 |
| economy_production.hpp::SortChoices；division_designer.hpp::Handle sort | production_queries.dasset / queue.sort_value、sort_known；production_division_queries.dasset / division.choices；production_actions.dasset / economy.builder_sort.<column>、division.sort.<column>；production_list_views.dasset | 查询选择活动列、方向、known 优先及价格列；每列保存下一方向；每域仅一个活动排序视图，不为全部列预排数十份列表。师同分 key 顺序；单单位 source_path/source_line/稳定ID，同分组件 source_path/source_line/source_column/key；metadata 由真实 StaticDefinition Reference 投影，不默认伪来源。默认选择也消费同一来源键；String min 使用已提供的通用 unsigned UTF-8 比较。 |
| economy_production.hpp::SetChoices 的选择保留/默认选择 | production_queries.dasset / production.selection | 保留仍存在的选定 key；否则选活动排序列的首个已知/最小排序值；空列表返回空 key 而非假型号。请求、型号、统计、详情、资源均消费同一个 resolved key。best_candidates→best_path(String min)→best_line→best_index 具名帧恢复来源路径/行号/稳定ID同分顺序；空列表仅使用内部空哨兵。分支/选择动作与预演刷新后通过 production.selection.accept 保存真实默认 key，后续排序不重新选首项。 |
| economy_panels.hpp::PreviewOrder | production_actions.dasset / economy.preview；production_unit_preview.dasset / economy、builder.quote | 使用同一个 order_unit 冻结程序和真实 request/subject/world 在 COW 上运行；验证前缀队列不变且只增加一行、id/key/kind/serial/reserve、人力余额；实际人力从新增队列/最终余额读。IC/工期只在投影世界读刷新后的权威输入计算，不伪造不存在的队列 price 字段。预览资产不参加常规全量发布。 |
| economy_production.hpp::SetDesign 的价格、时长、资金颜色 | production_unit_preview.dasset / builder.quote；production_details.dasset / builder.presentation、builder.funding；production_text.dasset | serial 总人力、总天数，>365 天转月；当前生产 IC 余量与成本三色；practical 原始影响整数拆分，避免两位 storage 丢位；序列按钮范围1～99，parallel=1。preview sequence 先将旧 can_order 置 false、旧报价字段 .available 置 false，再运行 COW；失败不会遗留旧可下单状态。production_invalidation.dasset 在首次及 world revision/tick/publication 变化时失效所有预览标记、清除旧报价；成功预演必须再通过 preview.accept 的投影可用条件，才恢复字段 .available 和 can_order，部分投影也不能误放行。 |
| economy_production.hpp::SetModel | production_model_queries.dasset / builder.model；production_quote_queries.dasset / builder.components | 国别历史型号表、默认至少10型、组件 change/default-zero、距离和、首个最近/精确型号、科技等级与年份；缺失等级不编造型号；不由宿主按兵种名判断规则。 |
| SetModel 的本地化、罗马等级、装备文本 | production_text.dasset / production.model.*、economy.unit_name、production.equipment.*、builder.equipment、economy.unit_desc | 真实 key_source 与 roman；用 format 条件先把 missing/空候选归一为空，再按互斥条件连接首个非空候选；国别→通用→罗马名称；YES/NO、非空装备等级/年份；source_list/field/condition 跨行连接陆军装备说明。没有新造 fallback kind。 |
| SetModel/NativePhoto 的资源候选、师图片、counter/practical/listbutton | production_resources.dasset / builder.photo、builder.practical、division.photo_path 及队列/师行 resource | texture 国别型号→通用型号→0号图顺序 first-exists；sprite 专组按钮→通用按钮、counter/practical/size。counter/practical 与单单位按钮 exact_frames=1，单单位 size exact_frames=6，师 size min_frames=1；动态源 source_leaf=yes。模板 resource min_frames=1，frame 文本只在 selected 且真实 .frames>=2 时选2，否则1。NativePhoto 跳过 change=false 与 SetModel 在 nearest 距离中不计该组件等价；仅 exact 匹配规则不同，照片路径无需复制另一套算法。 |
| division_designer.hpp::Load、Fits、CanAdd | production_queries.dasset / division.maximum、division.catalog；production_division_queries.dasset / division.choices、division.state | 旧基数4+科技 division_size；草案非空/大小、可用陆军类型、重复类型累计×serial 配额；候选 enabled；模板 Fits 与同一 catalog；未初始化科技时不把容量当正常4。 |
| division_designer.hpp::Handle add/remove/template/back | production_actions.dasset / division.add、remove、template、clear、open、back；production_division_queries.dasset / division.templates、template_1～12 | append_list_item、按负 priority 稳定插入、remove_list_item、replace_list、clear_list；set.* 原子重置 preset/can_order/serial/open；前12个国家模板保持原模板顺序。新行 Integer ID 传入 Query，动态 source/max_items 和事件行 enabled 校验已补；中央仍须验证非空草案与失败原子性。 |
| division_designer.hpp::Render 的师属性和 on-complete | production_division_queries.dasset / division.parts、division.total、division.photo；production_figures.dasset；production_text.dasset | 逐槽属性/known；整数 raw 汇总 speed=min、armor/piercing=max、org/softness=平均、其余sum；空师0；强度百分倍、千位逗号/缩写，软度百分比；每旅 practical 与三位四舍五入、符号、补零、裁尾零。非空草案按本轮修补后的独立槽 ID 发布，仍需中央实际运行验收。 |
| division_designer.hpp::Preview、Handle order | production_source_layout.dsource / execute_order_division；production_actions.dasset / division.preview、division.order；production_division_preview.dasset / division | 先验证全部旅、2～最大容量、空 authoritative draft、累计配额，再 apply_effect begin/append/queue；预演重验队列前缀、新行/parts 顺序和引用、component_levels、草案清空、实付人力；失败回滚同一冻结事务。 |
| economy_panels.hpp::ProductionAction、Invoke 的已支持命令 | production_source_layout.dsource / 九个 execute_*；production_actions.dasset | 单位/预备役/师/运输船/护航舰/可后部署建筑/取消/陆海空与建筑部署，调用现有 game.production、game.events、game.production.ic_budget 模板，不复制权威支付、退款、部署机制。 |
| economy_panels.hpp::Refresh、ReadSites：队列/待部署/建筑/目标 | production_queries.dasset / build_queue、deployment_queue、production.buildings、production.deploy.targets | 真实 project ID、状态/remaining/progress、队列目标省份；只读已完工状态和拥有且控制陆地；project=0 返回空候选；部署提交再经原生 authority 检查基地等资格；province 正整数排序。 |
| economy_panels.hpp::ProjectName、选择/关闭/返回/筛选重置 | production_text.dasset / economy.name、economy.target；production_actions.dasset / builder.*、unit_select、deploy_*、ic_cancel；production_state.gui | 原 key→BUILD_CONVOY/BUILD_ESCORT→原文 key 的名字回退；分支切换复位连造/预备役/选择/排序；选择失效报价；部署返回/关闭；真实 guiData 默认值由 gui_source 注册。成功下单 sequence 调用 builder_close；成功师投产 sequence 清空 division.design、关闭师窗口并复位 serial/preset/can_order；失败不执行成功收尾。 |
| production_builder.hpp::LockedBranch | production_model_queries.dasset / production.branches | 非空候选分支；buildable/tag过滤；所有默认未激活；current active_units 或 activator 等级全0。不把空分支当锁定。 |

## P1～P6 实现落点与验收状态

这些编号是本轮旧完成职责迁移检查，不是旧功能缺口。没有用 Bind 成功代替真实运行验收。

| 编号 | 本轮实际落点 | 状态 / 尚需验收 |
| --- | --- | --- |
| P1 | gui_declarative_data.cpp：append/replace 为每个复制行分配独立 ID，同时以 Integer 覆盖 fields["id"]；避开现有及源复制行 ID。production_division_queries.dasset / division.parts 按该新槽 ID 发布。 | 实现已补；中央验证重复添加同型号与替换后的 id==row.id、各槽不同、排序/删除身份稳定。 |
| P2 | 同文件：max_items 与 source 走 ResolveActionValue；显式动态 source 解析为空拒绝；replace_list 检查事件源稳定行存在且 enabled 非 false。 | 实现已补；中央验证 $data:division.maximum、$item:source；拒绝时目标、附加 set.* 和 ID 分配器均不变。 |
| P3 | production_queries.dasset / production.selection 的 best_candidates、best_path、best_line、best_index；queue 与 builder.components 的来源 metadata；production_list_views.dasset 对应视图。 | 声明已补：String min 按通用 unsigned UTF-8 顺序，随后按行号和原稳定ID次序；线性收集/归约，不采用逐对 O(n²) 比较。production.selection.accept 在刷新后保存默认 key。中央需验证同优先级、多来源文件、显式选择保留和空列表。 |
| P4 | production_resources.dasset 使用 exact_frames/min_frames/source_leaf；production_text.dasset / division.templates.frame 消费 .available/.frames 与 selected。 | 实现已补；中央 resolver 必须提供真实帧数，不能用仅字符串 resolver 冒充 metadata。照片 nearest 与 NativePhoto 等价，缺等级时只走0号候选。 |
| P5 | production_invalidation.dasset：100 个显式 reset/erase 目标；production_actions.dasset：共享 quote.invalidate、preview.reset→refresh→program→accept、订单成功 cleanup、IC finish；gesture_current/matches/effective_moving。 | 声明已补：world_changed（含首次）失效旧预览；本地分支/型号/连造/预备役/草案变化调用同一共享清理；失败及部分投影保持 can_order=false，只有有效 COW 投影通过 accept 才开放可用字段。需要旧 Query 的 prepare/program 间显式 host=refresh，按 phase 注册。中央仍需运行失败预演、成功重预演、同世界普通重发保留报价、真实世界变化清旧报价及过期 IC 手势拒绝。 |
| P6 | production_ic_queries.dasset 的独立 capacity/snapshot/shares/各 need/allocations，production_list_views.dasset 稀疏合并，production_text.dasset 金额→已知零容量→百分比→破折号。 | 内容分解已补，不再是余项。无 forces 的0需求与 active force 需求分开，时钟/补给单项不可读不会吞掉生产队列需求、容量和其他槽。 |

截至本补丁，先前核定的旧完成职责没有留待下轮的内容余项，P1～P6 均有真实消费者/规则/动作落点。此结论仅指实现清单已闭合，不宣称本轮新增文件已通过中央 Prepare、全局绑定、七国实际读取/提交、97回归或性能对照。

production_builder.hpp::CountryView::Open/Paint 是旧只读验收夹具与窗口回调所有权管理，没有把它移成游戏规则或声称新窗口已运行。其底层渲染、文本布局、滚动裁剪与实际窗口挂接属于用户明确另分阶段的工作；可见候选、选择规则、草案数据和动作本轮已提供/逐项标边界。

## 真正旧未完成 / 不扩展的玩法

- 旧 parallel 固定1，不新增并行产线、任意部件等级编辑、师预备役或新训练规则。
- 旧生产队列没有生产重排命令；旧面板的重排实现属于研究，不迁入本域。
- 旧不具备完整闭合的增援、升级，以及缺来源/有贸易等情形的补给需求；这些仍应 unknown，不填零。
- 不实现研究/领导力，不引入 OpenHOI3 超出旧 Dillen 行为的新部署政策。

## 真实默认值、输入与测试

`division.maximum` 是开局师规模的唯一读数。`division.catalog.unlocks` 先筛选可建陆军并发布稳定兵种引用；`division.catalog.usage` 只对有 `minimum_of_type` 或 `max_percentage_of_type` 限制的合格兵种计算配额。`division.catalog` 取上述同一次发布的结果，无限额显示 `remaining=-1`、限额耗尽不列入可选项。这样不会为目录每一行重扫全部科技与部队；没有按国家／兵种特判，也没有提高查询预算。

production_state.gui 使用 guiData/value/list，由 production_state.dasset 的 gui_source 注册；没有假单位 key、假项目 ID、假价格。初始 branch=none、selected key为空、serial=1、reserve=false、两种 can_order=false、空 division.design、preset=0；sort.column=prio、ascending=false，各列下一方向=false；IC moving/pin=-1、mode=amount、normalized=0.0、requested=0、before_capacity/locks/limit/share_0～5=-1；deploy.project=0、dismissed=false。

全部普通 Query alias 为 player（真实 dillen.country Entity）；production.world 查询唯一 dillen.world.state。中间 production.unit_figures、production.prices、division.catalog、division.parts、production.ic.snapshot、production.ic.need.*、production.ic.allocations、division.maximum、production.selection.key 由 Query typed DAG 产生，不手填模拟结果。普通消费者不得自动发布 gui_preview_queries；普通 GuiQueryPublisher 绑定 production_invalidation.dasset 负责世界变化失效。preview.accept 才设置最终 can_order，本身的 COW Query 只投影验证后的实付/报价，不提前开放下单。

代表性中央验收动作：economy.build_convoy/click → refresh → dillen.assembly.production::order_convoy → refresh，request 来自 production.batch.request 的空 Object，world 来自 production.world；active 且非流亡国家成功后队列加一行 convoy/remaining=1/state=queued，行 ID 为原 next_id，next_id+1；保存/恢复应还原。该验收不替代预备役、非空师草案/重复配额、IC边界、真实 COW 预演以及 P1～P6。

单单位/师预演分别是 economy.preview、division.preview，经同一 order_unit/order_division 程序，只在 COW 上运行；request 包含提交参数和 before_queue/before_manpower/expected_id 供投影一致性校验。原世界/RNG/收件箱不应改变，由主线程断言。

## 体量、性能与证据

- IC 用固定六槽中间 List，Settle 最多五轮；价格用 raw 乘积/舍入/存储边界独立 singleton scope；连续几十层 object_set 投影已改为直接 Object，未提高递归上限。
- unit_figures 用 all_techs、unit_changes、unit_figures、unit_stats 具名帧，单位/师排序每域只发布一个活动视图，另有组件来源视图与 IC 稀疏合并视图；不按型号/连造参数生成 IR。
- 权威投产、付款、部署、退款均 apply_effect 既有库。普通列表价格与隔离 COW 的选中价格各一个固定 Query 路径；没有每行/每参数再生成机制体。它们读取不同世界视图，不将普通世界缓存冒充 COW 结果。
- 当前内容文本约1.2 MB，包含全部表格字段、六槽算法、草案、模板、价格、格式/回退和动作；不是已通过性能基线的证明。大国单位/科技与 force 关系聚合仍需主线程比较预算和时间，不能提高预算掩盖退化。
- 已修本轮集中 Prepare 报出的 source 单文件多根、object_set 深链、require_trigger 同块 trigger；常量 trigger 使用经确认的 { literal = yes }。本轮收尾仍待主线程一致性摘要/Prepare/回归，未自行运行任何构建或探针。
- 参考 Project-Dillen/docs/DSL_ASSEMBLY_GAP_AUDIT.md、DECLARATIVE_ASSEMBLY.md；本地 OpenHOI3 Construction/CBuildQueue、CBrigadeOrder、CDeployment 与 Economy/CProduction、CIndustrialCapacity。仅核对职责，不复制 C#/C++ 业务到引擎。


### 中央验收最小输入与新增断言

- 直接只读：dillen.assembly.production.queries、controls；普通全量发布先载 production_state.gui，player alias 为真实 country。IC input-free 起点是 production.ic.rows / capacity / snapshot / production.ic.need.*；其余上下游输入由 typed DAG 连接。
- 本地类型：serial/preset、排序方向对应 guiData 中 Integer/Bool；division.design 是 List<Object>，来自已发布候选/模板动作，不手填 Reference 字符串；before_* 九值均 Integer，初始-1，开始手势时从 baseline_* 原子复制。
- 行输出合并次序：先 Query，再按稳定 ID 合并为 production_ic；production.ic.sorted 只排序，不修改来源。报价实际命令输入 query=production.ic.allocations，list=production_ic 或 production.ic.sorted，二者路由都显式声明。host=refresh 的集成刷新需在 Query 后重发这些合并 view，再执行稳定行读取；不能仅刷新 Query 而保留旧 view 行字段。
- 资源与文字需要依赖顺序：模板帧文字读资源 .frames；组件说明读 production.components.sorted；兵种按钮/型号资源读其文字键。主线程后续通用发布调度须满足这些已声明依赖，不可只绑定而不发布；实际窗口接线仍另阶段。
- P6 对照：容量未知/有效份额→百分比；容量0/无效份额→0.00；单项需求缺来源→仅该项破折号；有效分配不被其他需求 unavailable 隐藏。无 forces 与有贸易的补给未知仍按旧规则，不新增算法。
- IC 对照：press/drag_start 后任意 shares/capacity/locks/aidLimit 与 before_* 不同，effective_moving=-1、当前分配不被旧拖动覆盖、changed=false；不得重新用新快照把旧手势变成有效提交。
- 本轮未自行构建、探针或测试；新增声明与授权 cpp 补丁需中央重新 Prepare/Bind 和运行验收，不声称97回归已通过。


### 最终新增绑定与固定点核对

- 新 presentation 资产：production_invalidation.dasset / dillen.assembly.production.invalidation，kind=gui_invalidation_binding，properties.event=world_changed；需主线程纳入 presentation 源层并刷新摘要，没有新 required_context_program。
- production.refresh 是既有 host=refresh 的声明别名，显式覆盖 click、press、release、drag_start、drag、drag_end。不是新宿主业务方法，不在引擎识别生产/师设计名称。
- preview.reset 先使原始报价字段不可用；program 运行同一冻结程序及 COW 投影；accept 以经济验证与 builder.quote.available（师为 division.available）为条件，成功才恢复原始字段 .available 与最终 can_order。未通过 Query 的 Empty/Missing/Fault 不得凭事务成功显示可下单。
- world_changed 不把 COW Query 当普通世界查询重跑；显式 reset 预览布尔标记，erase 旧实付、项目、报价、时长及派生文本/状态。相同世界重发不清除仍有效的 COW 报价。
- 静态核查没有使用先计算 1/32768 或极小小数再乘 raw 的公式。IC Q15 乘除、余量、份额编码、百分比毫数均在整数域处理后才换算显示单位；这不是未执行的数值回归结果。
