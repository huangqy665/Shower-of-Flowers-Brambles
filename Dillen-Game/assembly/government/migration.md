# 政治／情报迁移交付状态

## 2026-12-27 开局空位及同号部长

- 参照 OpenHOI3 的 `CPolitics`、`CMinisterPosts`，名册补位不以是否拥有领土为前提。先保留明确任命，按日期、可任岗位、同党、同组和名册顺序补空；无适合人选保留空位。选举、玩家换人仍各走自己的政体与任职资格，不用默认人选绕过资格。
- 选举日期按 `COrderOfBattleReader`、`CPolitics` 和 `CElections` 分层处理。`game.assembly.cabinet::initialize_election` 在开局从所选编制根记录读取 `last_election`，其次取国家静态日期，均缺时用书签日；后续保留已有锚点。只读该日期实际选中的编制，不前借未来编制。美国 1941.12.7 与 1944.6.22 因此分别用 1940.11.8 和 1940.11.5。
- 同一编号的不同国家档案由 `dillen.modifier.inputs::minister_profiles` 提取。受任国有本国档案时，显示、特质、历史任命、事件和修正均取本国档案；确属跨国引用才用已有回退档案。一个职务重复列多种特质时沿用参考读取器的首个值。保留人物引用稳定，不为重号增造人物。
- 在 1936.1.1，92 个活动国共 879/920 实职，54 个不活动国有 49 国至少一名部长、合计 439 个任职；10 组异名档案由 `Project-Dillen/tests/assembly_minister_identity_cases.hpp` 检查，另有两次实际任命及读档隔离。

## 2026-12-26 内阁候选与任命

- 开局仍由 `CMinisterPosts` 对应的资格和既有任职关系补空位；没有合格人选时保留空职，不新建伪人物。缺历史文件的政体标识为空，不能据此开放所有意识形态。
- `government_cabinet.dasset` 的 `gov.minister_pool` 使用当前国家名册、已移除名单、游戏日期和政体准入；`government_cabinet_views.dasset` 按选中职务挑出实际候选，以人物实体而非职位或行号作为行键。颜色、特质、修正和图像由已有资源与本地化声明解析。
- `common/government_positions.txt` 仅显式 `changeable = no` 固定职位。政体的同名 yes/no 字段用于选举，不是换人权限。当前任职者可以出现在列表里，但不能再次任命；无其他合格者时入口禁用。
- `government.choose_minister` 先调用 `dillen.assembly.cabinet::choose`，国家为主体，`nominee` 为人物，`post` 为职位键。提交时重新校验名册、日期、移除状态、政体、职位和现任；成功才关闭弹窗。沿用 `install_ministers`，保留原政治工作区并刷新修正输入。
- 依据：本地 OpenHOI3 的 `CGovernmentReader.ReadPositions`、`CPoliticsScreenText.Choices/MayReplace` 与 `CChangeMinisterCommand`。验收入口为 `native_interaction_panel_probe --assembly-countries`。下文为迁移时的历史基线。


## 范围、冻结与验证

游戏内容仅修改 `Dillen-Game/assembly/government/` 的新文件及本文。按追加授权，另修改 `Project-Dillen/lib/interaction/gui_command_router.{cpp,hpp}` 和既有 `Project-Dillen/tests/gui_query_publisher_probe.cpp` 的动作测试，补通用门禁、稳定行校验及顺序动作；没有加入政府业务 C++。不修改旧 apps、原 GUI/GFX/CSV、root、package、CMake 或其他域。没有执行构建、探针、测试或提交；新增测试代码由主线程统一运行。目录内 `packages/` 由主线程管理，不属于本域编辑。

本轮已写入核定的旧完成读取、列表、文本、资源选择、图表数据和动作声明及所需通用消费者代码，包括 grouped text、first line、六位有效数字及本地事件校验。这是声明／代码迁出状态，不是正式数据运行通过结论。当前没有已知仍待编写的本轮旧完成数据／动作迁移项；真正旧未实现提交单列 D。仅原生窗口接线和绘制适配按用户原约定分阶段，不把数据计算或门禁转交下一阶段。

主线程报告前一一致性快照已经通过正式 Prepare／语义冻结；本次收尾增量仍须主线程统一重新验证。中央即时解析指出 `government_modifier_rows.dasset` 的 `where/object_contains` 误用后，已批量改正三处：用 `compare left=object_contains op=eq right=yes` 包成 Predicate。中央 Bind 指出外部 Entity 主体无静态类型后，8 个文件的全部 43 个 `subject=entity` Query 均增加主线程提供的 `subject_type=dillen.country`，包含 `government_country`；保留原 `required_entity_type`。主体名称收尾时，43 个 Query 均先声明 `scope={root=subject name=subject required_entity_type=dillen.country}`，既有 country／player 通过 `root=named context=subject` 显式绑定，不依赖隐式名。World Query 继续使用自己的 collection／role scope，不伪装成 Entity 主体。本域没有修改 parser。

最终别名增量的静态核对：27 个 `.dasset` 均为单个 `presentation_asset` 根；89 个 Query、6 个 `government_*` Subject alias、32 个 action/phase/list 三元组无重复。10 个文件的全部 46 个 Entity Query 都有 `subject_type=dillen.country` 和显式 `name=subject` Scope。依据真实 input／role／subject／candidate／row_source 构建的本域 Query＋alias 依赖图无环，所有候选 Query 和 alias source 均有声明。全域声明采用唯一 `government_*` 文件名，不自建 package。此检查只是源结构和依赖静态核对，不是引擎解析、编译、正式数据运行或性能测试。

最终冻结时的验收状态：

| 验收层 | 当前证据／状态 |
| --- | --- |
| 正式内容 Query 独立 Bind | 主线程最新报告仅统计域剩余两处错误；本域 Query 不在剩余错误清单。此结论来自中央报告，不是本域自行运行。 |
| 全局 actions／text／list／resource Bind | 待中央执行；不标记通过。 |
| 七国实际 Query 读取／文本／列表／资源发布 | 待中央执行；未运行的数据不标记完成或语义等价。 |
| home_priority 实际提交及 save／rollback | 待中央执行；已有权威程序复用和动作声明，不等于本轮已提交验证。 |
| Release 构建／既有 probe／97 回归／性能 | 由主线程统一运行；本域尚未收到最终结果，不宣称通过或性能基线不变。 |

## required_context_programs

唯一必需程序，未增加：

- `dillen.assembly.government::cycle_home_priority`

其声明路径为 `government_source_layout.dsource`／`government_commands.txt`，binding 为 `game.assembly.government`，pattern 精确匹配 `government_commands.txt`，namespace 为 `dillen.assembly.government`。

必须加载既有操作符库 `game.government.espionage`。前置条件复用 `native_home_priority`；效果通过 `apply_effect` 调用既有 `advance_home_priority` 共享模板。不复制间谍分配机制，不按点击参数重新生成 IR，不新增任命或改法提交。

## 已落地的旧完成职责

下表的“已落地”指存在真实 Query、文本／资源／列表发布器或动作消费者；不表示本次增量已通过主线程运行验收。

| 旧文件／函数职责 | 实际新声明路径／ID | 已落实的语义 |
| --- | --- | --- |
| `apps/game/government_panels.hpp::ReadIntelligence` 本国读数 | `government_values.dasset`／`gov.free_raw`、`gov.home_raw`、`gov.neutrality_raw`；`government_text.dasset`／`gov.free`、`gov.home`、`gov.neutrality` | free 非负且不超 int 上界后截断；home 除 1000 后截断；有效中立度仍仅保留旧“已知且不大于 0 显示 0”的能力；不可读数显示 ???，不补假数据。 |
| `ReadIntelligence` 优先级与资格 | `government_values.dasset`／`gov.has_home_priority`、`gov.home_frame`、`gov.has_foreign_priority`、`gov.foreign_frame`、`gov.can_home_priority` | home 0..3 整数及 frame+1；仅 native_home_priorities 且 foreign_priority=0 有外派 frame；沿用权威 home_priority 条件。 |
| `HomePriorityProgram/HomePriorityArguments/Handle(home_priority)` | `government_actions.dasset`／`government.home_priority` → `dillen.assembly.government::cycle_home_priority` | 唯一实际世界提交；主体 player，无额外输入／角色，共享既有权威模板；仅 intelligence 页、gov.can_home_priority、own_priority 控件且非列表事件可进入。 |
| `ReadPolitics` 政体、任期、执政党、阵营 | `government_country_values.dasset`；`government_display_choices.dasset`；`government_z_localization.dasset`／`gov.government`、`gov.election`、`gov.party`、`gov.faction` | 读取实际政府与国家定义；vassal／国家专属 CSV 回退；终身制与正任期覆盖；继续使用 TERM_DURATION 的 YEARS token；阵营 frame 来自原 ideology_group.faction.icon，限定 1..3。 |
| `ReadPolitics` 可见性、战略战数值 | `government_country_values.dasset`／`gov.revolt`、`gov.mobilize`、`gov.demobilize`、三类 impact raw；`government_z_localization.dasset`／`gov.convoys/allies/bombs`；`government_text.dasset`／对应 tip | 原流亡／动员标志；固定两位、红负／绿加号正／黄零、§W 结束；原 POL_SW_* CSV 提示。没有新增动员或起义提交。 |
| `ReadCabinet/Profile/Colour` 内阁数据 | `government_cabinet.dasset`／`gov.cabinet` | 十个原职位、真实任职关系与静态部长定义；职位定义作为稳定 ID；前后列、原职位顺序、姓名空值 ???、特质、头像键、党派与颜色。色值无效不冒充有效颜色。 |
| `ReadCabinet/Refresh` 分栏与候选 | `government_cabinet_views.dasset`／`minister_list1`、`minister_list2`、`minister_list_select_new`；`government_list_views.dasset`／`gov.ministers.first/second/candidates`；`government_z_localization.dasset`／`gov.ability`、`gov.detail` | 分栏复用已发布内阁；原先只显示在任者，现按上节实际候选处理；最终 view 按稳定 ID 合并一次本地化与资源列，按 gov.order 排序。说明按父职位逐行聚合；ability 为首条可用修正；空修正时 detail 仅为职位标题。 |
| `ReadParties` 党派读数与图例 | `government_parties.dasset`／`gov.political_legend`；`government_z_localization.dasset`；`government_list_views.dasset`／`political_legend` | 原十党派顺序；values 整个 popularity/organization 成员不存在时才回退 history_*；区分未知与零；无效颜色仍保留名称行，图表只取有效颜色。名称与双行提示实际本地化；一般数值使用 notation=general、precision=6，不再用普通 join 的数字转换替代旧格式。 |
| `apps/game/government_graphics.hpp::SetParties` 图表数据 | `government_parties.dasset`／`gov.popularity_chart`、`gov.organization_chart` | 饼图要求有效颜色党派全部已知非负、总量大于 1；floor 千分百分数后 ties-to-even；依源顺序截断超 100 的尾部，透明尾项保留不足 100 的留白；组织度仅 0..100，整数截断后归一化。输出通用 AABBGGRR 色值，不再依赖旧私绘公式。 |
| `ReadParties/ReadPolitics/PresentIntelligence` 图表与执政色门禁 | `government_display_completeness.dasset`／`gov.pie`、`gov.organization`、`gov.has_ruling_colour`、`gov.ruling_color`、`gov.has_faction` | 消费实际图表／党派 Query，组织图限定 politics；沿用缺值不可见，不造图表数值。 |
| `ReadPolitics` 法律组、当前法、候选 | `government_laws.dasset`／`gov.law_options`、`laws_listbox`、`law_list`；`government_z_localization.dasset`／各列表 `gov.detail` | 分组与实际 selected 引用；候选 current；组名、国家专属法律名及回退；逐行合并全部当前法律／候选修正说明，未选当前法显示 ???。空 choice_group 已在 Scope 入口拦截。 |
| `ReadPolitics` 占领政策组与候选 | `government_laws.dasset`／`policies_listbox`、`policy_list`；`government_z_localization.dasset`／`policy_list.gov.detail` | 读取 selections 对应的实际国家与政策；国家实体作为组行 ID，政策定义作为候选 ID；真实当前标志与本地化；候选说明按政策父 ID 聚合。空 policy_country 已在 Scope 入口拦截，避免空键 object_contains Fault。没有伪造政策提交。 |
| `Modifiers` 数值读取与逐条本地化 | `government_modifiers.dasset`、`government_policy_modifiers.dasset`、`government_minister_type_modifiers.dasset`；`government_modifier_rows.dasset`；`government_z_localization.dasset` | 三份共享字段目录取自现有 Schema，排除 source_order/cost/source_id 与嵌套对象；实际存在的数值才生成条目。原角色检视 Query 与全列表 Query 共用目录。MODIFIER_* → 原字段 CSV 回退、缺词条使该行不可用；七类修正行采用 general precision6，完整说明和首行由真实 grouped join 消费。 |
| `ReadIntelligence` 国家读数与过滤 | `government_intelligence.dasset`／`country_listbox` | 排除玩家和无领土国家；major 或已知 base_ic>100；邻省唯一所有者／控制者相同；unaligned 排除选中目标；按阵营及首都大陆过滤。威胁仅读玩家 felt_milli，未知值与非负已知值分开。 |
| `ReadIntelligence/PresentIntelligence` 默认目标与失效回退 | `government_intelligence.dasset`／`gov.default_target`；`government_selected_reference.dasset`／`gov.selected_target`；`government_target_reference.dasset`／`gov.effective_target`；`government_display_completeness.dasset`／`gov.target`、`gov.ministers`；`government_subjects.dasset` | 默认按最高已知威胁及最小 registry.position；无已知威胁时选最早登记国家。选择以本地稳定 ID 在未按 UI 筛选的真实国家引用列表中查找，不再把 tag 当实体身份；失效时按声明回退默认 Reference。有效 ministers 状态仍由请求位与选择有效性共同决定。显示主体和选中引用均由真实 gui_subject_binding 消费，不要求宿主维护政府 alias。 |
| `Open/Handle(country)/ReadPolitics/ReadCabinet` 选择身份映射 | `government_reference_queries.dasset`／`gov.country_references`、`gov.player_reference`、`gov.cabinet_traits`；`government_target_reference.dasset`／`gov.target_reference`；`government_subjects.dasset`；`government_selection_text.dasset` | 本地国家 ID→Entity Reference、法律／政策候选 ID→StaticDefinition Reference、职位 ID→当前部长特质 Reference；政治页取玩家，情报页取有效外国目标。打开情报页原子记录默认 ID 与 tag，默认目标缺失时两者均为空；ID 走原始 Reference 的十进制文本，不经浮点格式化或字符串伪造 Reference。 |
| `PresentIntelligence/Handle(sort*)` 排序 | `government_list_views.dasset`／`gov.countries.*`；`government_list_choices.dasset`／`gov.country_view`；`government_display_state.dasset`／`gov.next_reverse` | 按 OpenHOI3 的情报屏规则，国名、威胁、秘密行动点与间谍等级共用方向，优先级固定从高到低且仍切换下一次方向；未知数值排在已知值之后，同值按登记序，选择用稳定 ID。法律／政策组、候选顺序仍走独立视图。 |
| `ReadIntelligence/BindFilters` 任务和筛选目录 | `government_intelligence.dasset`／`our_spy_missions`、`spy_missions`、`gov.filters`；`government_list_choices.dasset`／`government.factions/continents` | 原三本国任务、八外国任务、三阵营、六大陆；原 CSV 与 GFX_sort_* 键；分离原列表身份并按 $item:gov.key 映射筛选，不靠数组显示位置猜业务身份。 |
| `ImageFile/Flag/ReadCabinet` 资源选择 | `government_resources.dasset`；`government_resource_visibility.dasset` | 原 flags、country_bg、portraits 路径和阵营 sprite 通过 gui_resource_binding 顺序存在性解析；空头像／empty_position／empty_minister_position 不候选，画像使用已实现 source_leaf=yes 拒绝路径分量；发布真实 path.available 再映射旧可见键。旧无 fallback 的资源仅声明原候选，不造占位图；resolver 解码责任见接线契约。 |
| `Open/Close/Handle` 本地状态转移 | `government_local_state.gui`／`government_local_state.dasset`；`government_actions.dasset`；`government_display_state.dasset` | panel.politics/intelligence、关闭整组重置；返回清 popup/preview；国家选择清 ministers 请求；法律／政策／两列内阁选择原子写 group/post/tag/title/ID、清互斥选择与 preview；inspect_option 两列表分支；四普通筛选、阵营、大陆、排序和生产／内阁切换。均真实 set_values/set.*，单个 local 动作失败原子回滚；声明页／popup／目标／威胁门禁，所有列表动作验证实际稳定行存在。 |

字段目录和稀疏修正行的具体 ID：

- `gov.law_modifier_fields`、`gov.policy_modifier_fields`、`gov.minister_modifier_fields`：一次发布的共享字段目录。
- `gov.law_modifier_rows`：全部法律选项的实际修正，父引用为法律定义。
- `gov.law_group_modifier_rows`：复用前者，将当前法律的条目映射到法律组稳定 ID，不再重读或重算修正。
- `gov.policy_modifier_rows`：实际政策候选的修正，父引用为政策定义。
- `gov.cabinet_modifier_rows`：实际内阁特质的修正，父引用为职位定义。

这些稀疏行先生成 `gov.modifier_line`，再由 6 个按目标稳定行 ID 匹配 `gov.parent` 的 join 消费：法律总选项、法律候选、当前法律组、政策候选、内阁完整修正及首行能力。条件为 `gov.modifier_line.available`，按源字段顺序跳过缺 CSV 行；首行使用 `limit=1`。源 Empty 是空列表，源 Fault 不冒充合法空说明。

## 通用 router 增量与测试交接

- `condition` 读取当前本地数据；本域所有动作先检查真实 `gov.active`，防止 inactive 玩家继续打开／操作。`source_widget` 精确匹配事件控件；`event_source=widget` 拒绝列表名／行标志，`event_source=list` 要求声明 list 及事件行身份。没有声明门禁的既有动作保留原路由方式。
- `sequence={ step=action_name ... }` 是 program／host／local 之外的互斥执行目标。子动作沿用事件 phase、list、稳定行 ID 和参数；每步按原路由精确 list 优先、无 list 后备规则重新派发。子动作自身的参数和门禁继续生效。
- `parameter={name=键 value=""}` 允许显式空字符串，并覆盖同名事件参数；缺 value 字段、空 name 或重复字段仍拒绝。`host=refresh` 与其他 host 名一样由宿主回调处理，成功返回后 sequence 才进入下一步；本域没有实现或假定窗口 Query 刷新消费者。
- Bind 验证子动作存在、phase／list 可达性、直接／间接环及展开总步数不超过 256（含嵌套调用）。空 sequence、重复 sequence、混合执行目标和超额展开均拒绝；失败 Bind 不替换旧路由。
- 首个失败子动作立即停止；保留此前真实已提交的 Context 事务及最后事务结果，不宣称跨 host／世界原子性。支持主线 `initialize_player(Context) -> begin(host)` 与 `select_item(local) -> select(host)`，本域不改主线会话声明。
- 既有 `gui_query_publisher_probe.cpp::CheckActionGuardsAndSequences` 增加缺行／零 ID／缺列表／不可用列表、条件／来源拒绝、稳定 ID 而非 index、顺序及失败停止、Context 后 host、host 失败保留已提交世界、子动作缺失／环／256 边界／嵌套预算／失败 Bind 保留旧路由案例；另覆盖 local 清空、host 传递空参数及缺 value／空 name／重复 value 拒绝。原 `CheckListActionRouting` 补真实列表测试输入并调用该函数；未运行这些测试，未改 Nash 的文本测试区。
- router 的 `Subjects` 直接使用 `GuiQueryPublisher::SubjectMap`。命令主体、角色和只读预演先消费 `HasSubjectBinding()`／`Subjects()`；声明别名缺失或世界快照过期时拒绝，不回退同名宿主旧值。未声明的外部种子仍兼容；预演传播 Entity／Relation／MechanismInstance／StaticDefinition 类型。序列每个子动作重新取当前发布结果，`local selection -> host refresh -> Context` 不缓存选择前的别名。
- 既有 probe 新增 `CheckDeclaredActionSubjects`，覆盖未发布、声明值覆盖宿主同名值、真实稳定行提交、过期拒绝、缺行／删行不回退、未声明 alias 兼容、COW 预演别名、选择后 refresh 序列。只写入测试用例，未运行；由主线程统一编译和执行。

## 真正旧未完成玩法（D）

- 任命部长：旧候选窗只有当前任职者，Replace/Select 禁用，没有执行任命的提交链。 此项已由 2026-12-26 接线替代。
- 修改法律、占领政策：旧代码只打开／预览候选，提交禁用；OpenHOI3 的 Change/资格/成本不自动算作旧 Dillen 已完成功能。
- 动员／复员／流亡起义、释放国家／建立傀儡等：旧按钮未提交权威命令。
- 外国间谍优先级、任务优先级、政变、外国真实 spy level/covert/资源情报／生产队列／抓捕等：旧 UI 禁用、隐藏或 ???。本域不扩新玩法、不伪造外国读数。

## 消费契约与仅窗口阶段延期的部分

- Query 与 Subject 由同一消费者按 input／role／subject／候选依赖排序发布。Reference 保持类型；row_source 只用于查找 Query 稳定行，不把 ID 字符串直接变成实体或静态定义。
- `player` 复用主线 `session_subjects.dasset` 的声明，本域不重复声明。`government_subjects.dasset` 实际拥有六个别名：`government_selected_country` 取 `gov.country_references` 的 `gov.selected_id` 行；`government_target` 先选中行、再 `gov.default_target.country`；`government_country` 先 `gov.player_reference`、再 `gov.target_reference`（两个 Query 按页面互斥）。关闭态保留玩家只读投影，情报页无合法外国目标时不回退玩家。
- `government_law` 先取 `law_list` 的 `gov.preview_id` 行，后取 `laws_listbox` 的 `gov.choice_id` 行 `gov.modifier_reference`；`government_policy` 取 `policy_list` 的 `gov.preview_id` 行；`government_minister_type` 取 `gov.cabinet_traits` 的 `gov.choice_id` 行 `trait`。候选／职位的实际引用和类型来自 Query，不需要政府专用宿主翻译函数。没有选择时按 Query 的 missing 策略发布，不造有效候选。
- 本次新增 Query 名称为 `gov.country_references`、`gov.player_reference`、`gov.cabinet_traits`、`gov.target_reference`。原 `gov.selected_target`、`gov.effective_target` 保留输出名但迁到对应 reference 文件，移除旧 tag 搜索和中间选择公式；`required_context_programs` 未变化。新增 alias／文本资产及 router 增量尚须中央重新 Prepare／Bind／正式数据验收，不将前一快照结论套用于新增文件。
- 本地初始数据由真实 gui_source 的 `government_local_state.gui` 提供。ministers 请求位为 Boolean `gov.ministers_requested`；`gov.ministers` 是实际 Query 输出，不再作为请求位写入。
- Resource 发布在 Text 前；Text 使用原 CSV；最终 List views 在 Text 后，才能按本地化名称排序并合并头像／颜色／名称列。国家 widget 依据 `gov.country_view` 选择实际 view。
- 两列内阁／候选最终使用 `gov.ministers.first/second/candidates`：基础 Query 保留选择字段，list merge 将同 ID 的 gov.cabinet 文本和资源补齐。不重复四套本地化计算。
- 原 `country_politics/country_espionage` 窗口、候选模板、滚动复位、坐标／裁剪、国旗 mask、顶部平铺、原 PieChartType 和组织条填色的实际运行窗口接线按用户约定后续阶段处理。未增加未消费的 scroll/reset/layout 元数据冒充这部分实现。
- 原名字对应现有 `presentation/interface/government_panels.gui` 及原政治／谍报 GUI；`government.continent` 对应旧 `BindFilters` 给现有 `continent_button` 模板追加的动作。新最终 list view 名只作输出 ID，不冒充已有 GUI 控件；后续新控件／实例名须用 overlay，不修改原 GUI，也不填造 oldname。
- 原图表资源仍为 `GFX_political_popularity_chart`／`GFX_political_popularity_chart_small`，组织条仍为原 *_org。画像 basename 拦截已由 source_leaf 消费。资源 resolver 的“可用”应包含受限路径和图片可解码检查；运行窗口加载与解码失败诊断不得遗漏。通用 resolver 不认识国家或部长规则。

## 性能和证据边界

内阁、党派、任期等重写为 scopes 的单元素 Object 中间帧和具名值，消除了先前数百 KB～MB 的递归字符串公式展开。内阁视图复用已发布列表，图表复用党派读数。修正目录只声明一份，原角色检视与完整列表共用；按实际存在的数值发稀疏行，当前法律组只映射父 ID，不复制机制体或再次读取整套世界。真实 grouped join 负责文本合并，没有展开数百个固定文本列。

固定职位、党派及法律组目录来自当前正式 common 原始内容；行 ID 的 ordinal 组合是本目录源数据的稳定内部身份，不作为国家／法律权威 ID 提交。若将来扩展源目录，须同步维护该目录，不声称已实现任意模组动态排序设施。

本域没有运行性能测量，因此不宣称时间／内存基线已经测得不变。全构建、97 回归、七 tag 正式数据只读发布以及代表命令 save/rollback 由主线程统一验收；未将尚未收到的结果写成通过。

本地 OpenHOI3 参考职责：`CPoliticsScreenText.cs` 的政体／任期／党派／图表和候选展示，`CEspionageLists.cs` 的国家集合／威胁与默认目标，`CLaws.cs` 的资格和提交分离，`CSpyPlacing.cs` 的权威间谍分配。它们用于核对旧语义，不用于把旧 D 未实现项扩建成新玩法。
