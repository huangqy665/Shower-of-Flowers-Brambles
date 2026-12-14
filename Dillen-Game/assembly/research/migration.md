# 科研／领导力迁移登记

## 最终交接状态

资源约束／position 可见性、单位 Effects 分组及完整文本、领导力 prepare→commit→成功后本地赋值均已补为真实声明，旧的三项待实现说明已删除。内容已冻结交主线程集中验收；不把解析、独立 Bind 或旧快照结果写成七国运行／提交／性能通过。步间刷新已按主线程确认的现有 HostOperation ABI 显式声明，数据计算与动作顺序不再留给窗口阶段。

本域只改 assembly/research 内域唯一文件及本文件；未改引擎、旧 apps、原 GUI/GFX/CSV、root、package、CMake、其他域，没有构建、探针、测试或提交。packages/ 是主线程管理的集成产物，不属于本域修改。

主线程已反馈前一一致性快照通过正式 Prepare／语义冻结；此后收尾增量仍需主线程重新验证。本文件不把前一快照结果套用于最新文件，也不预填七国执行、97 回归或性能测试通过。

## 集成入口

- namespace：dillen.assembly.research。
- source_layout binding：game.assembly.research。
- 命令文件：research_commands.txt。pattern 只匹配 research_commands.txt，alias 只匹配 assembly/research/research_commands.txt。
- Entity Query 全部声明 subject_type=dillen.country，并显式声明 root=subject/name=subject；外部 subject_role=player。country、technology、clock 是内部 Scope，不是额外 aliases。World Query 不假设隐式 subject。
- 根 Object 的 snapshot、intent、captions、detail_metadata、folder_frames 均有显式 projection；不是只返回不可见 Object 再引用未发布子键。
- 本次新增资产：research_effect_groups.dasset（dillen.assembly.research.effect_groups）；research_resource_bindings.dasset（dillen.assembly.research.resource_bindings）引用同目录 research_resource_bindings.gui，load_order=490。原始 GUI/GFX 不改。
- 读取既有 technology/native 静态定义、类别、规则与 dillen.technology.requirements::<source_key>::allow；权威变更只复用已有效果模板。
- presentation/content 源层、摘要、根注册和窗口挂载由主线程统一处理，本目录不自建 package。

### required_context_programs（未增加，仍为八项）

```text
dillen.assembly.research::set_leadership
dillen.assembly.research::queue_research
dillen.assembly.research::toggle_research
dillen.assembly.research::cancel_research
dillen.assembly.research::research_first
dillen.assembly.research::research_up
dillen.assembly.research::research_down
dillen.assembly.research::research_last
```

新 gui_preview_queries 使用同一个 set_leadership，不产生新 Context Program。静态科技 allow 仍属已有 technology/native，非本域新增程序。

## 已迁旧完成职责：实际落点

| 旧文件／函数或职责 | 新声明路径／ID | 实际计算、消费及边界 |
| --- | --- | --- |
| apps/game/research_leadership.hpp::ValidGross、Cents、MoveToCents、Step | research_leadership.dasset / research.leadership_preview | 保留 Q15=32768、gross 上限 INT64_MAX/(2*32768)、整数分取整、端点、同内点不动、至少一个 share 的方向修正、锁定上限、饱和后再均分、屏幕 3→0 余数顺序。相邻一分不可精确达到时不产生可提交预览，不放宽步进规则或缩小上限。 |
| ResearchLeadershipDrag::Editable、NativePair | research_leadership.dasset / research.leadership_preview；research_source_layout.dsource / submit_leadership | 校验移动槽未锁且存在未锁同伴；屏幕 research/espionage/diplomacy/officers 转原生 officers/diplomacy/espionage/research，并按 65536 打包。 |
| research_readings.hpp::Clock::Gross；economy_panels.hpp::ReadLeadership | research_leadership.dasset；research_leadership_inputs.dasset / research.leadership_snapshot | 当日时钟、gross_status、allocation_status、revision、share/efficiency、总量及镜像锁检查；本地 pins 不写入世界。snapshot 输出原组及四个原份额，供拖拽捕获。 |
| ResearchLeadershipDrag::Move；economy_panels.hpp::LeadershipTrack | research_leadership_inputs.dasset / research.leadership_intent | normalized 限幅、与初始 normalized 相同则通过 preserve 保留原份额，释放阶段仍保持此规则。滑块转换为整数分；轨道将 (pointer-left-thumb/2)/(width-thumb) 改写为整型分子／分母，以商余分帧计算目标分，避免先量化归一化比例再乘 gross；宽度必须大于 thumb。几何来自实际控件测量，业务换算不交给 C++。 |
| HandleLeadershipDrag 的数据快照与过期拒绝 | research_leadership_inputs.dasset / research.leadership_intent；research_leadership_interactions.dasset / economy.leadership_drag、economy.leadership_track_drag | 捕获 row/gross/revision/mirror/pins/四个 original share/initial normalized/from_track，后续不匹配不产出 intent。合法 drag_end sequence 先清除 dragging，保留 drag_finalizing 校验态，再用释放坐标计算、提交、成功后清理；后续步骤失败也不恢复显示拖拽。末次坐标更新后显式 research.refresh，再由 commit 消费新 intent；成功后清理并再次刷新。 |
| economy_panels.hpp::CommitLeadership | research_commands.txt / set_leadership；research_source_layout.dsource / submit_leadership | 权威提交重验 gross/revision/mirror/整组原值；四个槽唯一、范围正确、锁定槽不变、总量正确；无变化不调用原生效果。apply_effect 复用 game.technology.algorithms::set_research_leadership，不按参数重生成 IR。 |
| LeadershipClick 的锁与步进草案 | research_leadership_inputs.dasset / research.pin_next 行字段；research_leadership_interactions.dasset / economy.leadership_lock、more、less、track | 继承锁不可解除，本地锁 XOR；按稳定行 ID 选槽。原 press/click 双事件替换为同一 click 的 sequence：research.leadership.prepare_more/less/track → commit → success，外层检查 source_widget/event_source。prepare 与 commit 之间、success 之后均显式 research.refresh；commit 只消费共享 solver 的新 request，不复制求解器。 |
| economy_panels.hpp::DiplomacyNeed；SetResearchQueue 的科研 need | research_readings_additions.dasset / research.diplomacy_need、research.research_need | 活跃 influence pact 计数、ended_units=-1、upkeep_due 一致性、原政治规则 diplomacy_rate_milli、两次整数除法及溢出门禁；无影响关系时为零。科研 need 为真实队列数量*100 分。 |
| LeadershipClick 的 need 目标与暂时解除本地 pin | research_leadership_inputs.dasset / research.leadership_intent、research.leadership_need_research、research.leadership_need_diplomacy | need 仅用于科研/外交；临时移除移动槽本地 pin，不解除镜像继承锁。economy.leadership_need 的 sequence 依次 prepare_need、capture_pin、commit、pin_success；pin_after 保存到 pending_pin，仅命令成功（含 unchanged/no-op）后赋给 research.pins，失败停止而不 pin。prepare 后 refresh，capture_pin 再读取新 pin_after；成功后再次 refresh。 |
| ResearchLeadershipDrag::Points；AppendLeadership 的预算文字 | research_leadership_inputs.dasset / research.leadership_live_rows、research.leadership_preview_rows；research_views.dasset / research.leadership_live、research.leadership_preview；research_leadership_display.dasset | typed DAG 读取唯一预览 Object 的 shares，不复制求解器；真实/预览各四个稳定槽；两位显示、SLIDER_NEED、外交不足红色/足够白色、其他无色。need 未知不补零；通过 research.need.available 区分。 |
| economy_panels.hpp::ResearchCaptions | research_readings_additions.dasset / research.captions；research_preview_captions.dasset / research.preview_captions；research_reading_text.dasset / research.leadership_label、research.projects_label、research.preview_projects_label | 总标题、两位总量、CURR/MAX 替换、项目数超出 ceil(allocatedMilli/1000) 时黄否则绿；真实与预览分别使用实际/草案 share，避免依赖未更新的本地预览数值。research.visible_projects_label 通过 variant/join 在有效拖拽预览与实时标题间选择；本目录 GUI binding 实际消费此键，不把该选择留给 C++。 |
| economy_panels.hpp::LoadTechnologies 的静态字段／分类 | research_queries.dasset / research.technology_catalog；research_readings_additions.dasset / research.folders、research.card_metadata、research.detail_metadata、research.queue_metadata | 读取真实 source_key/folder/层数与年份规则、类别组；卡片按当前 folder 筛选；详情、型号、描述、图像及位置候选所需键均由内容产生。research_resources.dasset 使用真实 metadata resolver，research_resource_bindings.gui 用 *.available 作可见性门禁，并读取 folder_frames 的显式投影。 |
| DisplayLevel、TargetYear、CanAdvance、ResearchEligible、MayStartResearch | research_queries.dasset / research.technologies、research.detail；research_source_layout.dsource / start_research | 显示缺省等级 0 与开研要求显式等级分开；首层/后续年份、单层/最高等级限制、有效知识、分类成员及 allow 门禁；重复入队拒绝；正式提交重新检验，不只信任按钮。 |
| sharing::Read／Own；economy_panels.hpp::ReadKnowledge | research_readings_additions.dasset / research.knowledge、research.inputs；research_queries.dasset 与 research_source_layout.dsource 的有效知识门禁 | 无 provider 时保留 own 原值，不把负 own 错夹成 0；有 provider 时按旧规则 max(own.value_or(0),senderOwn.value_or(0))，要求有效且非自身的 country sender；负有效值不可用；技能帧 1..21、低于 0.1 显示“-”、其他截断一位。未知知识仍保留分类／输入图标行，has_value=false 隐藏数值与 indicator；传输槽的数值占位不作为已知知识参与资格计算。 |
| AppendResearchInputs 的输入类别／权重数据 | research_readings_additions.dasset / research.inputs；research_reading_text.dasset | 从实际 research_bonus_from 块逐项取类别和数值权重，只接收 theoretical/practical 成员，读取有效知识、帧和 full/small 图标键。行身份源于不可变定义块及块内字段序号，不是过滤后 UI 行号。 |
| Refresh、SetResearchQueue 的实际队列与顺序／进度 | research_queries.dasset / current_research；research_views.dasset / research.queue | 读取 projects.research 正 id、原始位置、key、下一层及进度；重排与取消不使用 UI 索引作身份；按稳定 id 合并元数据、资金及 ETA，再按 research.position 排序。 |
| SetResearchQueue 的顺序供资与未知状态 | research_queries.dasset / research.queue_funding | 一次分类，区分已知可研、已知不可研与未知；按合格序号分配每项最多 1 点；未知资格且仍有余额时阻断其后资金读数，余额已耗尽时保留后续零资金；缺科技定义直接阻断后续。没有逐项重扫所有前驱的平方级算法。 |
| SetResearchQueue 的成本与 ETA；research_readings.hpp::Clock::Finish | research_eta.dasset / research.queue_eta、research.queue_unfunded；research_reading_text.dasset / research.date | 复用供资行的 id/key/progress，不二次按 ID 扫队列；计算知识实践折扣、sqrt 分支、difficulty、超前年份、剩余进度/投资与 ceil；读取既有 technology.rules.native。按 world.clock.calendar 参数使用 calendar_decode 解码绝对完成 units；本地化月份；零投资“?”，未知不造日期。 |
| research_readings.hpp::QueueLevel；SetResearchQueue 的名称 | research_reading_text.dasset / economy.level、economy.name（research.queue 视图行） | roman 仅 1..3999，范围外明确空串；可重复科技在有效下一层范围追加数字，单次科技保留名称。 |
| Refresh 卡片名称与最大层数 | research_reading_text.dasset / economy.name（tech_tree 视图行） | 单次保留名；可重复显示 next / maximum；达到上限用 TECH_AT_MAX，缺上限词条退回名称，不用空词条制造后缀。 |
| SetDetail、ResearchDifficulty 的文字 | research_text_selectors.dasset / research.start_key；research_reading_text.dasset / economy.selected_name、selected_level、selected_desc、selected_difficulty、selected_year、research.start | 下一层标题、_desc、国家型号→通用型号→单次名称/重复名称后备；由已实现 variant+prefix_source 条件遮罩及 join 真正消费。难度 <3 绿、>5 红、其余黄；卡片与详情均用 notation=general/precision=12 对齐旧 Format；已完成单层隐藏年份/难度；排队时 cancel，否则 ITEM_RESEARCH_START。 |
| research_effects.hpp::Effects 的数值／筛选／片段格式 | research_effects.dasset / research.effects_country、units、terrain、tactics、missions、decay、unlock_units、unlock_buildings、flags；research_effects_text.dasset | 42 个 unitFigures、40 个 countryFigures；usable_by；一层解锁；地形别名与四种调整；15 类任务；decay、tactic、armor、布尔项；非零筛选、层数倍数、单位、本地化、精度、正号/unsignedGain、利弊颜色均已落地。普通单位和地形片段现在由 research_effect_groups.dasset 统一输入，在 views 中按 group/block/order 排序，再以 match_field=research.group_id 分组；每单位一个“简称: 片段, 片段”行，空组和无本地化组不输出。 |
| Effects 的最终有序文本 | research_effect_groups.dasset / research.effects_unit_parts、research.effects_unit_groups；research_effects_text.dasset / research.effects_section.*、research.effects | 按旧顺序：解锁单位、解锁建筑、单位／地形分组、国家属性、布尔项、tactic／armor、任务、decay。source_list + condition + grouped match_field 真正消费行文字，variant 遮罩排除空段；最终 research.effects 无空段占位行或多余末尾换行。单位原始行／分组结果亦保留，不把整个计算交给宿主。 |
| Handle 的开研／取消／toggle／首上末下 | research_commands.txt；research_source_layout.dsource；research_actions.dasset；research_navigation.dasset | apply_effect 复用 game.events::{queue_research,cancel_project} 与 game.technology.algorithms::reorder_research。toggle 在变更前捕获 queued 状态，只走一个分支；取消拒绝生产 ID。 |
| Handle 的选择／详情关闭／切页／返回／面板关闭 | research_navigation.dasset / economy.research_select、detail_close、research_filter、folder.*、research_close、research_return、panel.tech | 按 name+phase+list 分流 tree/queue；$item 取稳定行字段；切选择时保留或重置效果滚动，换 folder 重置树滚动；关闭/返回/打开整组重置选择、pins、dragging/drag_finalizing、pending_pin、步进、滚动及错误状态。原布局不改，最终窗口路由统一接线。 |
| 既有命令的真实只读预演 | research_command_preview.dasset / dillen.assembly.research.command_preview；research_leadership_interactions.dasset / economy.leadership_preview_command | preview_asset 走既有 set_leadership 的 COW 预演，再读取预演世界四槽并发布实际 share 与 expected_share。不复制权威机制体，也不以本地算式冒充已执行的权威预演。 |

| LoadTechnologies／AppendKnowledge／AppendResearchInputs 的资源筛选 | research_resources.dasset；research_resource_bindings.gui / tech_entry、tech_category_entry、tech_category_skill_entry、tech_slider、country_technology | 图标／完成类别 exact_frames=1，skill indicator exact_frames=21；缺 metadata 严格不可用。照片 source_leaf=yes；科技／类别 *_position 以及 leadership_slider_start/offset 要求真实 position 元数据。缺 position 的卡片／分类隐藏，缺图片隐藏相应控件；输出定位键与 x/y，不复制坐标表。 |
| AppendLeadership 的步进／拖动／need 控件资格 | research_leadership_inputs.dasset / research.leadership_controls；research_views.dasset；research_resource_bindings.gui / tech_slider | 四个稳定槽各检查 -1/+1 分；只计算目标舍入、方向修正、锁定上限和所得分是否严格等于请求分，不再运行一份重分配求解器。editable 要求正 gross、移动槽未锁且存在未锁同伴；need 还要求已知 need 与无继承锁。can_more/can_less/editable 被 enabledWhen 实际消费。 |

## 复用与性能约束

1. 领导力唯一求解器仍为 research.leadership_preview：Object/List 中间帧保存每个共享公式；只有四槽、三轮有界饱和重分配。新增 intent、显示与 caption 只读取结果或做常量规模换算。controls 仅四槽×两方向，不复制三轮份额重分配；source 帧不是指数展开的字符串公式。
2. typed DAG 使用现有 input.data/input.list，读取上游原始 Object/List；没有自造 query_source 属性。solver 的 effective_pins 来自 intent；其他本地 pins Query 仍读 research.pins。
3. Effects 的 research.effects_catalog 一次读取不可变单位目录，units/terrain 共用；已移除四处 Object row_key。剩余身份只用 Integer、Reference、String。单位目录、源块、源字段的非负序号以分帧 Cantor 配对生成正 Integer；不依赖科技等级、国家筛选或 UI 排序，溢出保留 checked-int64 故障，不缩小旧数值规则。
4. 队列供资为固定次数线性分类／分组／前缀计数；ETA 直接消费携带原项目字段的供资结果。原生效果通过 apply_effect 共享，不按点击参数重建 IR。
5. 目录 Query 不带空 scopes；所有 Entity Query 显式声明 subject 类型与 named subject。已修复 presentation_query_scopes_empty 和隐式 subject 问题，并补齐 Object 子键投影。Q15 不乘极小倒数常量：分数用整数 gross*share、integer_quotient 和最后的 /100.0 转换；仅显示归一化在末步 share/32768.0，原 share 始终保留 Integer。轨道目标分采用整数分子／分母与商余帧，未改 kernel Scale。
6. 单位片段数值格式合并为一份模板，不再分别复制单位／地形格式。当前 generic grouped join 的按组扫描成本仍须主线程纳入性能比较；未执行性能测试，不能把文件体积或结构审查写成性能基线通过。主线程记录 Prepare、执行预算、耗时和内存。

## 最低运行输入与发布顺序

加载 research_state.gui、research_view_state.gui 初值，或等价设置全部本地数据。player alias 必须对应当前已初始化国家；用真实 technology source_key/folder 进行选择，不硬编码不存在的科技。

新增 leadership_mode 默认 direct。intent 的 pointer_x、track_left、track_width、thumb_width 是 Integer 像素；drag_normalized、drag_initial 是 Decimal；dragging/drag_finalizing/drag_from_track 是 Boolean；row/pins/pending_pin/step/cents/revision/gross/mirror/四个捕获 share 是 Integer。真实几何测量与事件坐标由通用控件层提供，不在引擎里实现科研换算。

发布顺序固定为 Query → Resource(metadata) → List → Text：所有 gui_query_binding 一次 Bind/Publish，形成 snapshot→intent→solver→preview、funding→ETA、effects_catalog→units/terrain→unit_parts/groups 的 typed DAG。资源写原始行，List 合并原始稀疏列并排序，Text 在 tech_tree/research.queue/research.knowledge_sorted/leadership 最终视图及 effects 排序视图上格式化；无需在文本和列表之间反复刷新。窗口宿主不能仅 Bind 而不执行消费者。

最低只读覆盖：research_queries.dasset（technology_catalog、technologies、detail、current_research、queue_funding）；research_leadership_inputs.dasset（snapshot、intent、controls、live/preview rows）；research_leadership.dasset（leadership_preview）；research_readings_additions.dasset（knowledge、inputs、need、captions、metadata）；research_eta.dasset（queue_eta/unfunded）；research_effects.dasset + research_effect_groups.dasset（九族片段、统一单位片段与分组头）。全部输入列表来自这些上游 Query；不需要调用者伪造列表。选中详情只需 String selected_key/folder；leadership locals 使用两份 guiData 文件的类型初值，几何测试额外填写合法 Integer track_left/track_width/thumb_width/pointer_x。World catalog 可不提供 player；Entity Query 必须提供正确类型 player。

preview_asset 不属于普通 Query 发布批次，由 router 在 COW 成功后运行。切换国家、世界或读档时须重置本地拖拽状态并重新 Publish，不能复用旧世界 publication；本目录已提供整组重置声明，宿主生命周期路由属于统一窗口接线。

## 单事件动作链与本轮实际验收接口

research_leadership_interactions.dasset 显式声明同名 research.refresh 的 click 与 drag_end 两个 action，target 为现有 host=refresh。sequence 顺序为：

- more/less/track：prepare → refresh → commit → success_local → refresh。
- need：prepare_need → refresh → capture_pin → commit → pin_success → refresh。
- drag_end：finish_begin（dragging=no、drag_finalizing=yes）→ 更新末次坐标 → refresh → commit → success → refresh。

HostOperation 的 refresh 回调必须对同一 GuiQueryPublisher 调用 Publish，使用当前 runtime Query snapshot、已有 subject aliases 和实际 local registry。主线程已确认中央验收提供此通用回调；回调不识别科研，不重算科研公式。它保证本地意图变更后的 request 不是旧缓存，并使权威提交后再发布新状态；不存在以未消费属性冒充刷新的情况。

sequence 失败即停，need 不执行成功 pin。合法 drag_end 进入 finish_begin 即清除显示拖拽，仍以 finalizing 校验原快照；后续失败不恢复拖拽，成功清理或下一手势／导航重置 finalizing。没有新增 finally、调度系统或科研专用 engine 分支。unchanged normalized 的 preserve 也覆盖释放阶段，不能因 dragging 已清除而重新移动份额。

## 旧已完成职责的内容余项

本表覆盖的旧科研／领导力职责没有再列入窗口阶段的内容余项。上列新 Query、projection、文本、资源、列表与 action sequence 均是实际消费者的声明；仍须由主线程执行全局 Bind、七国真实读取、save/rollback 代表性命令及性能比较。本域没有执行这些验证，不把“声明完成”写成“验收通过”。原窗口创建、事件／几何采集、通用 HostOperation 注册与绘制仍按约定统一接线，不能在该阶段重写本表业务计算。

## 原实现未完成项：单列

对本次指定的研究／领导力文件，没有确认可用于抵扣上述职责的“原本未完成”功能。未知知识、缺规则/资源/本地化、无当日收据、allow 不可求值或科技尚未初始化，属于旧实现已有的未知／禁用分支，不是允许本轮补造数据的理由。

生产、顶栏、政治等其他域不在本域完成数内；运行窗口创建、绘制及宿主统一挂载由后续窗口阶段处理，本轮中央验收已约定通用 refresh 回调；本域内容没有把数据筛选、Effects、ETA 或领导力动作顺序延期。

## 对照与主线程验收

- OpenHOI3-main/lib/OpenHOI3.Interface/CSliderGroup.cs::Move、Settle：等分与饱和重分配参考；保留旧 apps 自己的 Q15、两位分数与反向余数顺序，不改成 OpenHOI3 千分规则。
- OpenHOI3-main/lib/OpenHOI3.Sim/Research/CResearch.cs::MayResearch、MayResearchNext、ShareOut：区分资格、下一层与队列供资；ETA 使用既有 Dillen 规则，不偷换游戏公式。
- 七个 tag 至少执行实际 Query：静态目录、四槽、选中科技详情、有效知识、队列/资金/ETA、Effect 分支；unknown/missing/empty 与 fault/budget_exceeded 分开记录。
- 代表性权威动作：current_research 中 can_up=true 的稳定 id 执行 economy.research_up／dillen.assembly.research::research_up；验证恰上移一位、进度不变，再 save/rollback 比对并重新发布。无可上移项目应记录前提不满足，不能算命令通过。
- 领导力额外核对不可精确一分、锁定/饱和/余数、过期快照、unchanged 不调用 native、COW 无权威写入；严格保留完整 int64 候选，算术通用修复由主线程验收。
