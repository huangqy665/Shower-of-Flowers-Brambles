# 引擎内 Event 可交互测试

这是 SDL/OpenGL 测试窗口，使用 Dillen 的实际加载、冻结程序、GUI 解释器、字体/图片后端和事务入口；不是静态截图或浏览器模拟。原有独立 Event 模式不加载地图，`--session` 模式在同一窗口中接入同一权威世界的地图投影。

## 启动

在仓库根目录运行：

```powershell
cmake -S Project-Dillen -B Project-Dillen/build-render -DDILLEN_BUILD_MAP_RENDERER=ON -DDILLEN_BUILD_HOI3_ORACLE=OFF
cmake --build Project-Dillen/build-render --config Debug --target dillen_event_test --parallel 8
& Project-Dillen/build-render/apps/event_test/Debug/dillen_event_test.exe
```

`DILLEN_BUILD_MAP_RENDERER` 是已有 SDL/OpenGL 后端的构建开关；只有显式 `--session` 模式加载地图。可通过 `--repo-root <path>` 显式指定仓库根；默认向上查找当前工作目录。

## 第一轮：统一世界会话

### 第六轮本土行军 checkpoint（调整范围）

用 `--world 1936.1.1 --subject CHI --session` 打开真实历史、原生 Event 与球形地图的统一测试窗；`--round6-smoke` 执行同窗集中验收并自动退出。此 checkpoint 只覆盖初始化、编制查询、本土行军、停止／改道和存档续跑，不代表完整军事或外交玩法。

按 `~` 打开控制台，`help` 可查看命令；保持原始开局时可用：

```text
force 13302508363455051946
subtree 13302508363455051946
move 13302508363455051946 5400 CHI
tick 1
save Project-Dillen/build-render/my-movement.save
halt 13302508363455051946 CHI
load Project-Dillen/build-render/my-movement.save
tick 25
```

该真实师从 7447 行军到 5400，原始基础速度下共 26 小时。世界已经变化时，先用 `forces CHI`／`force <id>` 核对所属国、位置和路线，不能把固定样本当作弊指令。只允许本国控制的陆地；外交通行、敌境攻击、海空移动尚未实现。零／负速度阻断而非无限保留 moving；未知业务与错误 actor 严格拒绝、不部分提交。完整功能移交及最新测试证据见根目录 `project dillen游戏开发概览.md` 第六轮。

### 第五轮事务／装配 checkpoint

最新统一会话仍用 `--world 1936.1.1 --subject CHI --session`；`~` 控制台可执行以下原生事务：

```text
effect CHI war = { target = JAP attacker_goal = { casus_belli = conquer } }
wars
effect CHI end_war = JAP
effect CHI create_alliance = JAP
effect CHI leave_alliance = JAP
effect CHI load_oob = 19A.txt
forces CHI
effect CHI 9143 = { industry = 1 }
effect CHI dissent = -5
effect CHI random_list = { 1 = { neutrality = 1 } 3 = { neutrality = 2 } }
save round5.save
load round5.save
```

`remove_brigade = "名称"` 删除同名中的首个旅，不按兵种类型删除；不存在同名旅时不修改编制。战争的 `conquer` 参数只登记该目标，不代表投降原链已执行。按用户最新收尾安排，陆战／分兵／流亡／附庸及离战联动归第六轮，实际修正归第七轮，军事生产载荷归第八轮，完整 conquer 闭包归第十轮；这些功能仍未完成，未声明业务继续拒绝。窗口标题的 Transaction / Assembly Checkpoint 只表示第五轮调整后的基线，不表示完整玩法。

原生世界由内容初始化程序创建 `dillen.events.effects` 随机流，种子显式写为 0；保存／重载继续原随机进度，不重新播种。人力和不满度已按用户最新规则显式默认 0，历史有值则覆盖；钱、能源等其余未声明初值继续缺失。`sample_integer` 是供机制声明使用的通用 Effect，不是新增的国家业务词条。

`--round5-smoke` 沿用同一真实世界窗口，集中检查上述已实现事务、随机流初始化与续跑、默认状态、重复调用、失败回滚及存档重载；额外检查延期的 split_troops、form_government_in_exile、create_vassal 及未冻结 conquer 调用被拒绝，前面的合法 dissent 操作也不提交。输出 `round5-assembly.bmp` 和 `round5-assembly-map.bmp`，最后恢复初始世界。它不是 conquer 76 事件全闭包或陆战测试。最新结果统一见根目录 `project dillen游戏开发概览.md` 第五轮。

在仓库根目录运行已构建的 Release：

```powershell
& Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --session
```

- 世界完成装载后创建可见窗口。底图是现有地图后端的球形所有权概览，使用同一 `StandaloneSession` 的 Query；不是第二个世界，也不替换原有完整地图渲染程序。
- 玩家由开局 `--subject` 明确指定。随后打开其他主体的 Event 不改变玩家和模板；只有重新开局可以更换玩家。缺失模板仍明确拒绝，不编造默认背景。
- 右侧测试控件可打开正式事件 1001、关闭事件查看地图、丢弃当前局重新装载，以及显示带原文位置的初始化缺口。
- 关闭事件后，地图上按住右键或中键拖动，滚轮缩放，左键选择省份并显示其原文 ID/权威 Entity。沿用原地图控制器和省份质心缩放锚点；原生窗口、右侧控件和控制台阻止地图输入穿透。
- 按 `~` 打开控制台：`world` 查看共享版本；`close` 收起事件；`gaps` 查看来源诊断；`newgame 1936.1.1 CHI` 以指定日期/玩家重新开局。`newgame` 会丢弃未保存修改和待选队列；不是读档。
- 现有 `event`、`decision`、`call`、`pending`、`resume`、`tick`、`save`、`load` 继续使用同一个 Runtime。未知业务仍拒绝执行。重新开局在独立候选 Session 后台装载，期间地图仍可操作，世界命令暂停，拒绝重复开局；Ready 后才由 UI 线程切换，不在后台修改活动世界。
- 同一进程内重新开局复用已经加载的 GUI/字体/预览资料；展示包指纹变化会拒绝切换并要求重启程序，不进行未声明的展示热重载。
- `--session-check` 无窗口检查共享查询、地图输入路由、原生按钮修改、时钟/待选、保存恢复、无效开局拒绝、后台重新开局与旧面板动作拒绝；`--session-smoke` 还创建实际 SDL/OpenGL 窗口，核对 GPU 拾取、装载时持续绘帧，读回事件/地图两帧，然后退出。后者登记为 `native_world_session_window_check`，截图位于 `build-render/round1-session-event.bmp` 和 `round1-session-map.bmp`。

本轮计划和最新验收结果见仓库根目录 `project dillen游戏开发概览.md`。不把原有回归数字算作本轮结果。

## 真实历史世界模式

### 第五轮进行中的编制事务检查

`--world 1936.1.1 --subject CHI --round5-smoke` 在原窗口检查 `19A.txt` 的重复动态装配、失败回滚和存档续跑，保存 `build-render/round5-assembly*.bmp`。这不是第五轮全部玩法或 conquer 闭包的验收。

普通 `--session` 窗口可按 `~` 输入 `effect CHI load_oob = 19A.txt`，然后用 `forces CHI`、`force <ID>` 查询。重复调用创建新的实例；`save`／`load` 同时保存分配序列。调试 Effect 显式传入当前世界角色，不自动猜 FROM／THIS。未知字段、缺失引用、预算不足或不支持的 `military_construction` 来源均拒绝，不能当成零部队装配成功。

```powershell
cmake --build Project-Dillen/build-render --config Release --target dillen_event_test --parallel 8
& Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI
```

此模式复用主世界的实际国家、省份、历史初始化、资料与规则集，不加载下文独立玩法测试夹具。启动完成后打开同一原生 EventWindow，默认正式 Event 1001；主体和测试玩家为 CHI，背景仍依玩家 tag 选择。默认不进行每日轮询，也不模拟莱茵兰 Decision 的派发。缺失数据明确显示 missing，不给 dissent 等补初值。首次装载可能需要数分钟，窗口在世界准备完成后显示。

- 按 `~` 打开控制台，`world` 查看当前主体、实际世界 revision、游戏日期/小时/tick 与已初始化数值。
- `tick` 推进一个逻辑步，`tick 25` 推进 25 步；当前原生内容声明每步一小时、每日 24 小时、固定无闰年月长，因此 1936.1.1 00:00 推进后为 1936.1.2 01:00。不启动实时循环或每日轮询。单次调试命令最多 1000000 步；出错报告已完成步数，不将多步推进宣称为整批原子操作。
- `event 1001` / `event 1002` 使用正式文本、CSV、图片和已冻结程序，选项各令当前国家 neutrality 减 3；1936.1.1 的 CHI 从 100 依次变为 97、94。这是显式测试调用，不表示原生决议已经可用。
- `save Project-Dillen/build-render/manual-world.sav` 保存；`load Project-Dillen/build-render/manual-world.sav` 恢复日期锚点、权威 tick、世界与待选择调用状态，关闭当前面板。直接测试用 event 重新打开，已登记调用用下述 resume 恢复；只支持同内容指纹的重载，不保存窗口位置或滚动等 UI 状态。
- 仍可预览其他原生事件，但未登记的业务严格拒绝执行；原有独立场景按钮及其文字不显示。关闭事件后可用 `~` 再次调用，不退出程序。

历史模式还可使用 `call 1001 CHI` 登记一个可保存的待选择调用；重复输入保留多个独立序号，不增加 tick，也不自动执行选项。`pending` 列出当前调用身份及到期 tick，`resume <序号>` 恢复该调用的原生面板与显式主体。点击成功后 Effect 与调用消费同笔提交，失败保留，已消费序号不能重用。保存时会保存未选调用；重载后用 pending/resume 继续，而不是再次用 call 创建副本。原来的 event 命令仍为直接测试/预览入口，未登记业务不能借 call 绕过校验。原生标量 country_event 已下降到同一调用入口；当前没有自动弹窗队列或 AI 选择。

含 Context Program 的 Ruleset 指纹已加入调用协议签名；旧版 checkpoint 存档不保证直接加载。存档布局与已有无调用程序的黄金值不变，不能用旧二进制验收新调用存档。

`--world 1936.1.1 --subject CHI --check` 登记为 `event_historical_world_check`：先经控制台输入 `tick 25`，再通过同一 GUI 路由点击 1001/1002 和正式 Decision new_deal，核对非零 tick 提交、真实数值、资格变化后的提交拒绝与 save/load/save 字节一致；同时验证窗口关闭后不会残留独立测试控件。还检查原生 Effect 片段向 CHI 调用正式 1001、未选保存/恢复/GUI 提交及一致续跑，以及有限期 Modifier 不刷新、等号时有效、次 tick 物理清理和重载一致。它是不创建可见窗口的自动检查，不替代人工显示验收。日期 Trigger 的可配置日历回归在既有 native_event_session_probe 中；没有从日期接线推导每日轮询。

一次手工验收可依次输入 `world`、`event 1001`，收起控制台后点击选项，再查看 neutrality；随后 `call 1001 CHI`、`pending`、`save Project-Dillen/build-render/manual-world.sav`，用 `resume <实际序号>` 选择。载回该存档后仍可用同一序号继续。`tick 25` 检查日期推进，`decision new_deal USA` 检查正式决定。Event 测试玩家须具有 `common/event_temp.txt` 声明的模板（如 CHI），不会给 USA 或其他未声明玩家编造模板。

## 控制台打开原生事件

### 已登记省份事件

真实世界模式可输入 `event 18050 province:630 CHI`：主体是明确指定的省份 630，玩家 CHI 仅决定现有模板，绝不从省份所有者/控制者推断。原文查询世界 first_nuke 旗标，未设置时点击选项将其设置；再次打开会因条件不满足而禁用。这只是通知事件的文本/旗标/GUI 通路，不产生核武或伤害。

可用 `call 18050 province:630` 登记待选，随后 pending、save/load、resume 走同一入口；call 沿用当前玩家，应先保持有已声明模板的玩家，例如 CHI。国家事件仍使用国家 tag，省份不能充当玩家。其余五条 nuke_events.txt 交互和原文仍可预览，但没有获得执行登记。

`event_historical_world_check` 同批验证国家→省份、省份→省份调用的角色与显式 world、原生面板选择、缺角色拒绝、未选存档和续跑一致；不新增探针程序或窗口布局。

按 **~ 所在按键**（Esc 下方、数字 1 左侧，不必按 Shift）呼出/收起控制台。输入 `event 400` 或 `event 12301` 后回车，再按 ~ 收起即可查看事件。`event 400` 使用已冻结的原生程序；`event 12301` 展示原生花园口事件的真实 CSV 文本与图片，但尚未登记玩法语义。预览选项支持居中文字、悬停及按下效果；点击会明确报告未登记原因，不执行效果、不修改世界状态。`event 22222` 可测试具有真实本地化选项文本的预览。

支持 `help`、退格及上下键历史；Esc 先关闭控制台，关闭后再按 Esc 才退出窗口。打开控制台时事件窗口不接收鼠标点击、滚轮或拖动。未知 ID、重复 ID、损坏源与未冻结业务均不以猜测或空操作处理；重复 ID 报出定义来源，不按扫描顺序选一条。

命令格式为 `event <id> [subject_tag] [player_tag]`。**模板只看玩家所游玩国家的 tag，不看事件主体或事件的 tag。** 测试按已确认规则默认将玩家设为事件主体：如 `event 1000060` 读取该事件明确的 ROOT 条件 `tag = JAP`，绑定已声明的 JAP 测试主体，并以 JAP 玩家显示日式模板，无须手动补 JAP。只有 ROOT 必须成立的 AND 分支中的正向 tag 赋值参与测试默认主体选择，不从 NOT、OR、其他 Scope、选项 Effect、标题或文件名猜国家；没有这种明确声明时沿用当前调用主体，冲突时须显式指定。此操作仅选择测试接收主体，不意味着整个 Trigger 已通过或业务已经可执行。

可输入 `event 22222 JAP` 查看日式模板，`event 22222 CHC` 查看 CHC 模板，`event 22222 CHI` 切回 CHI 模板；这类显式调用事件自身没有固定 tag。可用 `event 1000060 JAP CHI` 验证“事件主体 JAP、玩家 CHI”时使用 CHI 模板，ROOT 不受玩家模板影响。两个可选 tag 均只匹配测试世界中已声明实体的权威 `source_tag`，不构造虚假主体；无效选择不改变已有事件、主体或玩家。重置恢复测试声明的初始主体与玩家。模板分组读取 `Dillen-Game/common/event_temp.txt`，未匹配或多重匹配不默认选择第一套。正式游戏不使用这项测试默认规则，玩家身份必须由游戏会话提供。

该热键是所有后续系统/游戏调试统一保留的入口。命令模型位于 Presentation 的通用 `DebugConsole`，事件命令只在测试应用登记，不向 Kernel 加业务命令。

## 可以直接操作的测试

| 右侧按钮 | 操作和预期 |
| --- | --- |
| 原生 Event 400 | 点击左侧选项，权威 dissent 从 10 变成 8，面板关闭 |
| 原生 Event 401 | 执行原文中的 +2；从 8 恢复到 10 |
| Trigger / ROOT | dissent 不等于 10 时选项禁用；等于 10 时，主体先 +2，选项读取事务内 12 再 -2，最终仍为 10 |
| 六选项 | 将鼠标放在左下选项列表内滚轮滚动；文字和点击区域同步，最后一个选项执行 +2 |
| 原生旗标 | 显式传入 world 角色，右侧显示实际 Object 成员已经加入 |
| 未定义业务 | 显示原文件行号与 `native_binding.effect_undefined`；选项不能执行，状态不变 |
| 预算失败开关 | 开启后打开 Event 400 并点击选项，资格查询或 Effect 因预算不足被拒绝；数值不变，错误可见，面板不关闭 |
| 重置 | 从测试声明重新加载独立世界，恢复 dissent = 10 和原始旗标；不是向真实游戏世界强写默认值 |
| 重新检查资格 | 重新读取当前权威状态检查 Trigger；成功显示不替代提交前重验 |

控制台关闭时 Esc 或窗口关闭按钮退出。窗口缩放时绘制与鼠标坐标使用同一变换。

Event 背景与标题区域可按住左键拖动；选项、列表和其他已绑定交互优先，禁用选项也不会变成拖动区域。移动后的图片、文字、选项、裁剪和点击区域从同一个窗口根布局计算。松开或失焦终止拖动；失焦取消未提交的按钮按下。重置恢复原文声明的位置。

原生选项按钮使用 `.gfx` 引用的 `buttonstate.fx` 四态效果：正常保持纹理，悬停 RGB 加 0.1，按下 RGB 减 0.1，禁用按原文亮度权重灰度化；不虚构三帧贴图。按下后移出按钮恢复正常效果，在另一行松开不提交原选项。

未声明文字对齐的按钮默认居中，显式对齐仍优先；文字使用真实按钮矩形与字体度量放置，不调整原生 GUI 坐标。预览输入状态 `event.interactive` 与权威执行资格 `event.ready` 分开，预览仅在测试调用端显式开启；已登记事件的 Trigger 不通过时仍禁用，提交前资格重验保持不变。

## 内容和边界

历史世界模式新增 `decision new_deal USA` 控制台命令：复用 `country_diplomacy.gui` 的 `diplomatic_decision_entry` 与对应 `.gfx`，按原生 `decisions_listbox` 放置，名称取现有 CSV；不重建外交窗口或修改原文布局。potential 决定显示，potential/allow 与 active 门禁共同决定执行，点击前重验，旗标和永久修饰实例同笔提交。可用 `save/load` 检查重载。

当前只登记 `new_deal`。同文件其他决定保留源文，不宣称可执行。event_modifiers.txt 的 696 项静态资料已全部导入并保留来源；原决定的 `-1` 为永久单实例。操作符同时支持按天的非负有限期、有效实例重复不刷新、显式移除和内容机制到期物理清理，不代表经济/军事加成公式已实施。缺省持续期、真正缺失的定义仍拒绝；有限期路径由上述自动检查调用原生片段验收，不改写正式决定的持续期。旧窗口和旧指纹存档不会自动升级。

- 实际加载 `Dillen-Game/localisation` 的 65 个 CSV，第二列用于当前中文文本。`load_order.tsv` 显式声明每个文件的顺序与 UTF-8/GBK 编码；后行、后文件覆盖，空末行不回退，单文件排除声明保持有效，不改写源 CSV。非法编码/CSV 行保留文件、行号与原始字节位置诊断；错误末行不偷偷取前行。400/401 的六条测试替代文本已移除，标题、正文和选项直接查询真实 CSV。
- CSV 引号、引号内分号、双引号转义及多行字段按数据字段解析；文本中的字面 `\n` 在展示阶段变为换行，不修改原文。`$COUNTRY$`、舰名等占位符目前保持原样，未提供明确调用上下文时不编造替换值。
- 控制台复用统一原生前端读取全部结构有效 Event；五个结构损坏文件隔离并报告。已冻结程序仍按当前资格与事务规则执行，其他内容仅展示；缺失图片使用已有显式无图资源并报告，不改变原生窗口几何或擅自补美术。
- 400/401/20990001 直接读取 `Dillen-Game/events` 的原生文本，未改写正文。
- 三个带国家身份的测试主体来自 `content/entities/chi.dentity`、`content/entities/chc.dentity` 与 `content/entities/jap.dentity`，world 沿用 `tests/fixtures/native_event_session` 的显式声明；测试专用 Root Ruleset 位于 `content/rulesets/event_test.druleset`。主体均是独立测试内容，不是正式历史世界初始化。
- Trigger/六选项场景是此目录中的独立测试内容；操作符沿用已确认的 typed Decimal 加减、ROOT、limit 和原子事务规则。
- 故意未定义的样例不声明可执行命名空间，不能进入冻结调用表；初始化时仍经过严格绑定器，且必须得到预期的 Source Map 错误。其余场景验证严格绑定，并仅提交已经冻结的入口。
- Event 窗口直接加载 `Dillen-Game/presentation/interface/eventwindow.gui`、`core.gfx`、`eu3dialog.gfx`。这些原生内容文件已按新增国家模板调整布局、字体与背景资源引用；`event_binding.gui` 仍只登记数据/动作绑定，不另造窗口布局，不允许覆盖位置、尺寸、字体或静态精灵。
- 选项复用原生顶层 `EventOptionButton` 模板与 `event_option_offset` 位置资源；按钮尺寸来自实际 DDS，重复行间距来自位置资源。Text box 使用原文 `maxWidth/maxHeight`；换图不改变默认精灵定义的图片控件尺寸。文字、绘制和点击均使用同一已解析几何。
- CHI 标题与所有模板的选项按钮保留 `.gfx` 黑色位图字体样式；CHC/JAP 标题使用 `EventTitleVertical` 声明的 NSimSun 22 像素正立竖排，正文保持 `Arial14_black` 的 NSimSun 13 像素。平台字体请求分别在 `font.dasset`、`vertical_font.dasset` 显式声明，按字体族、字号和字符集共同匹配，不接受缺字或字体替代；额外字形来自实际原生事件文本，不复制/分发系统字体。位图中文仍按描述文件声明的 GB2312/GBK 原始编号读取，不能把 Unicode 码点直接当字形编号。
- CHC 按实际背景布局：左页上半部左框为等比例图片，右框为竖排标题，下半部为正文与选项，右页印刷内容不叠加控件。新版 JAP 的右页图片框扩大为 232×378，竖排标题移入更窄的右框；左页正文和选项位置不变。三个背景均通过 `.gfx` 对应各自的 `event_bg_temp/*.dds`，不改写 DDS。
- 右侧场景按钮和测试本地化文案仍在 `presentation/assets/controls.gui` 单独声明，不冒充正式 Event 布局或游戏本地化。以前手写的 `dillen_event_panel` 仅保留为 `tests/fixtures/interaction_panel_gui` 中的通用适配器测试 fixture，不再由原生测试窗口加载。
- 不添加 Kernel 游戏 opcode、兼容/语义映射层、默认 world 单例或隐式游戏初始状态。
- 目标是完整实现已有 Dillen 原生内容，不是复刻原引擎。已接入上述原生按钮效果和窗口拖动；当前系统字体提供器是 Windows 实现。FX 后端目前实现的是已核对的 `buttonstate.fx` 程序，以规范化换行后的源码摘要验证，不按文件名猜效果；其他或改写后的 shader 明确报 `gui.effect_unsupported`，不能把此能力宣称为任意 HLSL 编译器。

## 自动验证

### 第四轮封存范围：日更新与队列

仍用 `--world 1936.1.1 --subject CHI --session` 打开可交互球形地图。控制台 `economy CHI` 查询 IC、显式库存、每日计数及队列的稳定 ID／进度；首次日结前会标记尚未计算，不把默认零值当作已结算结果。以下命令走原生声明和同一权威事务，不直接改测试显示：

```text
effect CHI production_share = 0.5 research_allocation = 1
effect CHI queue_building = land_fort queue_building = air_base
effect CHI queue_research = militia_smallarms
economy CHI
tick 24
effect CHI cancel_project = 1
save round4.save
load round4.save
```

队列可变长，按声明顺序投入；取消不重编号，重复科研和无效分配拒绝整笔事务。建筑完成进入待部署列表，尚不落地到省份或创建部队；科研进度单位为百分数，100 为完成，完成一级后按声明续研。当前仅导入 `militia_smallarms`、`cavalry_smallarms`，不是完整科技目录或完整先决条件实现。

国家历史未给出的 energy、metal、rare_materials、crude_oil 不补默认值，`economy` 会显示缺失；这些资源缺失时不能拿测试库存假称真实世界可生产。`--simulation-smoke` 的显式库存、临近完工进度和流亡标志仅是隔离的验收夹具，正常窗口不注入这些数值。此模式注册为 `native_simulation_window_check`，集中覆盖队列准入／取消／完成／续研、日更新、跨月／跨年、保存重载和同输入续跑，并输出 `round4-simulation.bmp`、`round4-simulation-map.bmp`。

用户已确认第四轮先封存已实现的周期／队列，原生 conquer 投降链和吞并／流亡转入下一轮，不以人工设置流亡标志的队列清理测试代替结算验收。未冻结的原链事件可以预览但不能执行，`country_event = 1000141` 等调用严格拒绝，不会因为此前 Effect 合法而部分修改世界。动态实例使当前存档格式升至 v8；旧版本需要显式迁移，内容指纹也必须匹配，不承诺旧窗口存档直接加载。当前测试结果和未闭合项以根目录 `project dillen游戏开发概览.md` 为准。

### 第二轮：国家／省份生命周期

`--world 1936.1.1 --subject CHI --session` 沿用同一个球形地图和原生 Event 窗口。右侧 `Inspect player country` 查询玩家；关闭事件后左键点省，显示独立 owner/controller、核心、声明首都、建筑与显式数值。`Audit` 核对全世界身份、单值关系和 active；初始化来源不冒充后续变更日志，未给出的资源仍为 missing。

`~` 控制台新增以下测试入口；它们不是正式外交/战争按钮，也不是完整外部命令 Replay：

```text
country CHI
province 630
audit
effect CHI 630 = { change_controller = JAP }
effect CHI 630 = { secede_province = JAP }
effect CHI 630 = { add_core = JAP }
effect CHI capital = 630
save round2.save
load round2.save
```

`effect` 将输入交给当前原生操作符声明及通用事务绑定器；未声明业务或未知目标严格拒绝。此入口提供国家主体；若上下文明确声明 world，则传入当前会话已登记的世界主体，不猜 FROM／THIS。缺少其他必需上下文仍按契约拒绝。`change_controller` 只改控制权，要求省份已有唯一所有者；`secede_province` 同时移交所有权和控制权、重算旧／新所有者 active，不改变核心。`capital` 只替换声明首都；第二轮没有每日迁都，后续第四轮已接声明首都失属迁移，但仍不是实际补给首都。保存/重开局沿用已有入口，不隐式补齐资源初值或开始周期模拟。

`--world 1936.1.1 --subject CHI --lifecycle-smoke` 登记为 `native_country_lifecycle_window_check`：真实历史开局后集中验证身份/来源、控制权独立修改、首都唯一及条件读取、核心幂等、原子拒绝、失去最后领土后的主体门禁和同实体复活、保存重载及地图查询一致，并恢复初始状态。实际 SDL/OpenGL 截图保存为 `build-render/round2-lifecycle-event.bmp` 和 `round2-lifecycle-map.bmp`。结果和尚存缺口见根目录 `project dillen游戏开发概览.md`，不以旧测试结果代替本轮验收。

`dillen_event_test --check` 不创建窗口，但通过同一 GUI EventRouter 和 action bridge 模拟实际鼠标点击，验证提交、Trigger 拒绝、事务内新值、滚动后的稳定选项身份、显式 world、预算回滚、重复点击和未定义诊断；同时独立解析原始 `.gui` 核对位置、模板、字体、正文尺寸与按钮真实纹理尺寸。还验证四态效果、移出/失焦取消、原生背景拖动、移动后的文字与滚动末项点击，以及 `event 1000060` 默认 JAP 玩家、JAP 事件/CHI 玩家分离、无效玩家不破坏面板、NOT/OR/其他 Scope 的 tag 不被当作 ROOT 接收国。此模式登记为 `event_interactive_check` CTest。`native_gui_binding_probe` 验证真实布局与严格绑定；`native_gui_interaction_probe` 验证实际 FX 源码、未知 shader 拒绝、稳定行身份、效果批次隔离及独立名称的可移动窗口。`gui_renderer_smoke` 读取实际 GPU 像素，验证加减色、灰度、着色顺序及效果不泄漏到后续批次。

`dillen_event_test --smoke` 完成相同验证后创建隐藏 GL 窗口，上传真实字体/图片，绘制滚动列表，并经 SDL 控制台输入 `event 1000060`，核对控制台关闭后的新版日式背景实际像素；随后打开 CHC 模板，同样验证帧缓冲。分别保存 `Project-Dillen/build-render/event_jap.smoke.bmp` 与 `Project-Dillen/build-render/event_chc.smoke.bmp`；需要可用的图形桌面。无参数时是留给人工操作的可见窗口。

## 第七轮读取与修正验收（战斗仍未完成）

正常窗口：`--world 1936.1.1 --subject CHI --session`；按 `~` 后可使用：

```text
modifiers CHI
combat_profile 27336832554240718
effect CHI add_country_modifier = { name = nationalization_of_private_sector duration = -1 }
effect CHI add_country_modifier = { name = economic_boost duration = 1 }
modifiers CHI
tick 24
country CHI
tick 1
modifiers CHI
```

初始 CHI 示例中 global_ic 从 0 变为 0.13；第一天 IC 从无修正的 21 变为 23.73，第 25 小时计时项失效后汇总为 0.08。数值是该日期原生数据下的验收样本，不在 Kernel 或控制台中硬编码计算。`combat_profile` 面向有兵种定义的叶节点；该 ID 属于本批冻结内容，不保证编辑 OOB 后仍相同。缺失海军属性等输出 UNAVAILABLE，不补零。

查询读取实际永久／计时实例和静态定义，不维护第二份修正缓存。`common/static/definitions/combat_base.dstatic` 的满补给／零未接修正是已批准的基础配置，不表示天气、补给或将领机制已经运行。该读取专项本身不是交战、损失、撤退或海空战斗验收；11 月 15 日陆战增量见下一节。

`--world 1936.1.1 --subject CHI --round7-readings-smoke` 集中验证原生 Effect 添加、汇总、日更新、到期、移除、保存重载与只读不变性，结束前恢复初始世界；截图为 `build-render/round7-readings.bmp` 与 `round7-readings-map.bmp`。此参数不是第七轮全玩法验收。

## 第七轮通行依赖测试（非完整撤退或海运）

指定日期开局装载同盟／附庸区间；`country <tag>` 的初始化来源可追到外交历史 Definition。控制台 `access USA CHI yes` 表示 USA 允许 CHI 通行，`access USA CHI no` 撤销，方向不可倒置；这只是显式状态测试命令，不包含外交费用或 AI 接受规则。同盟／阵营／附庸家族／共同参战也参与通行，`move` 的主体与行军限制仍有效；权限变化会在后续小时重验。

`--round7-combat-smoke` 先集中验证外交历史、单向权限、友好所有者／中立控制者通行、撤权与重载，再验证原生 1434↔1435 海峡的敌舰封锁与逐小时阻断，最后运行陆战专项。海峡 fixture 会临时布置编制、舰队归属／撤退状态和控制权，并隔离起点其他路线，避免绕路掩盖封锁；友舰、撤退舰和空舰队不阻断。各项结束恢复初始世界，普通窗口不自动注入 fixture。港口、船载运力、登离船和自动选退路仍未完成，不能将海峡验证当作海运／完整撤退验收。

追加 `--keep-smoke-window` 可在所有专项断言及截图通过后保留同一个可交互窗口，无须再次等待世界装载；已恢复初始世界，不会保留测试外交／战斗注入。默认专项仍自动退出。可输入 `country MON` 查看开局宗主、同盟及外交历史文件行号；授权后用 `country CHI` 核对 `access into`，用 `country USA` 核对 `granted to`。

## 第七轮陆战测试（同省双师增量，非整轮完成）

正常窗口仍用 `--world 1936.1.1 --subject CHI --session`。按 `~` 后输入 `combat_demo`，会明确建立测试布置：移动真实 CHI／CHC 编制到同一省，并临时指定两个相邻出口的控制国。**这会修改当前测试世界；不是历史战斗或正式进攻命令。** 不修改兵种属性、所有权、国家存量或战争关系。需要保留当前状态时先 `save <path>`。

随后使用 `battles`、`battle <战斗ID>`、`tick 1`；命令返回双方编制 ID 和可用出口省份 ID。四小时后按实际结果检查 `attacker_lost`／`defender_lost`；若状态为 `awaiting_retreat`，存活败方可用 `retreat <编制ID> <出口省ID> <国家tag>` 显式撤离，再推进时间。若为 `ended`，可能已经歼灭，不再给被删除编制下令。部队按既有地图距离与速度移动，不瞬移；移动中可保存／重载。`force <编制ID>` 查看位置与行军；师容器字段不是全师合计，可用 `subtree <师ID>` 找叶节点再查询其兵力。

普通命令 `engage <师ID> <敌师ID> <国家tag>` 不做 fixture 注入，只允许现有位置相同、所属国正在交战且未被其他战斗锁定的受支持陆军师。当前不支持远程开战、敌境进攻行军、自动退路选择或海空战斗；不能把这些命令当作完整军事 UI。

集中专项：`--world 1936.1.1 --subject CHI --round7-combat-smoke`。测试错误主体／重复参战／改隶与停止拒绝、双方暂存伤害、四小时门禁、停战／单位消失、显式撤离、RNG 与保存重载，结束恢复测试前世界。自然战果若为歼灭，则另从开战存档显式设置败方待撤离状态验证撤离；日志明确区分这两个场景，不称第二段为自然战斗。窗口与最终结果记录在根开发报告；不把读取专项或同省战斗专项称为整轮通过。

## 第八轮：建设／科研 checkpoint（2026-11-16，调整范围）

用户已批准封存已验证部分、余项分类移交，不能据此声称原计划第八轮整体完成。历史科技小数按用户要求显式拆成等级＋下一等级百分比进度，不改原文或通用整数解析。两个日期的选研、取消、保存重载，以及实际日投入与建设窗口的最终结果，以根目录 `project dillen游戏开发概览.md` 第八轮最新收尾条目为准。

此checkpoint新开局由内容声明`supply.mode=deferred`、`status=deferred_round8_checkpoint`，窗口状态条也显示该值。未完成网络flow／convoy／consume不执行，不扣库存、不伪造补给满足率；现有经济、生产／科研和单位属性刷新仍执行。不要将模式改回network来宣称完整后勤已实现：区域遍历成本、有效科技输入覆盖、港口容量与实际库存消费者仍移交第九轮。原有缺失资源／科技定义仍严格拒绝。

建设专项现包含型号后项来源／五项组件校验，以及真实 smallwarship_radar 的两个独立 OR 及嵌套 AND/NOT 测试：只有两个 OR 都满足才允许入队，缺失等级不因 NOT 而通过，拒绝必须不改世界；成功队列保存重载一致。条件组合测试中的科技等级／实践为明确的隔离夹具，测后恢复；历史小数测试使用原始历史值，不注入等级／进度。

历史科技窗口：

```powershell
Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1933.1.1 --subject JAP --session
```

`1933.1.1`下GER的`industral_efficiency`为3级＋50%，JAP的`submarine_torpedoes`为1级＋50%。`1936.1.1`已有后续历史分别覆盖为4／3级，不能要求旧50%仍存在。`~`后输入`economy JAP`查看未选进度，`effect JAP queue_research = submarine_torpedoes`把同一进度移入队列；`effect JAP cancel_project = <队列中显示的ID>`取消，重选保留进度。不会自动选研或分配领导力。GER该项仍缺静态定义，历史可读不等于可选研究。

严格专项为`--round8-research-smoke --keep-smoke-window`（替换`--session`）。它在1933真实历史上显式分配领导力1、推进24 tick，要求实际研究进度超过50%，然后验证取消／重选及逐字节重载续跑；不注入科技、进度或库存，并检查补给模式仍明确停用。1936日期只验证后续历史覆盖，不强求旧50%存在。旧daily:2277预算故障详见debug§4.77；本批修正上下文复制及当前单位全表扫描开销，6400万上限不变。普通窗口可启动不替代这项严格验收。

第七轮已按用户最新授权收拢，尚缺的运输、自动退路及战斗玩法按功能移交，详见根开发报告；不把第七轮旧段落中的“不移交”当作当前计划。

集中窗口命令：

```powershell
Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --round8-construction-smoke --keep-smoke-window
```

先重验第七轮外交／海峡／陆战专项，再验证省份目标建设。最后保留**明确注入库存与临近完工进度的测试世界**，不是自然等待180天。`~` 打开控制台；`economy CHI` 查看队列与完成记录，`province <省份ID>` 查看同一权威建筑等级；目标省份ID和等级变化见日志及状态提示。地图仍可拖动／缩放／选取。

最终联合窗口样本为CHI的5708省，land_fort=2，两个订单先合并为一个两层项目，再逐次完工为两项installed记录；保留在1936.1.3／tick48。可使用 `province 5708` 或 `economy CHI`；库存10000、实践9和临近完工进度均为测试注入。新开局才恢复历史，不会自动把测试库存写回源文件。

2026-11-16集中结果：Release构建、84/84基础回归、两个真实世界专项及各自GL窗口均通过。科研实测50%→50.24%，取消／重选和重载保留进度；建设失控为blocked_site且进度不变，恢复后继续，重复更新不重复安装。日志为build-render/round8-closeout-{research,construction}-verified-4.log；这是停用未完成补给网络后的调整范围验收，不是network模式或完整经济验收。

```text
effect CHI production_share = 1 queue_building_at = { province = <本国拥有且控制的陆省ID> building = land_fort }
tick 24
economy CHI
province <同一省份ID>
save round8-test.save
load round8-test.save
```

当前声明将同省、同建筑订单合并到最后一个匹配项目，保留项目ID与进度、累加 remaining；按队列顺序消耗已有IC，不补历史缺失库存。港口资格读取权威 port_sea，不用建筑名称白名单猜测；地下抵抗等缺少完成状态的特殊项目仍拒绝。已建等级加排队层数不得超过静态上限；不裁剪原有超上限历史。施工中失去所有权／控制权或容量不足时保留进度、暂停投入，恢复后继续；完工记录标记 installed，不能再次落地。

`queue_building` 无省份目标，完成记录不等同于建筑已部署。军品、船队、运输与补给声明仍缺完整实际输入与生命周期，按用户授权移交第九轮；跨国经济归第十轮、自动策略归第十一轮，接口与门禁见 `Project-Dillen/docs/round8/`。调试命令 `invoke <qualified_program> <subjectID> [roleIDs...]` 直接调用冻结的通用 ContextProgram，角色按声明顺序给出；它不补输入、不绕过资格、不自动造库存。`province` 查询展示同一栅格导出的包围盒及补给状态；包围盒不改变球面地图中心和渲染几何。

## 第九轮依赖集成窗口

2026-11-16追加：两种专项读取显式 `normal` 难度和17项战略资源Definition，核对历史矿藏的类型化引用、原文行号，以及非normal且缺玩家／AI身份时不推算加成。`economy <TAG>` 可查难度政策／修正来源；`province 7482` 或 `province 1341` 可查真实矿藏来源。矿藏存在不等于国家已经获得有效倍率，完整港口修正仍有门禁。

1936专项追加运输到达与库存池路由测试。运输使用真实编制／地图并明确注入隔离的容量、重量、速度、航程和港口控制；库存路由抽取同一daily声明的IR片段，在独立运行时测试国家池／地方池、同池零转移、守恒、缺键拒绝及重载。前者不代表真实燃油／补给已完成，后者不覆盖全日网络和完整航线验证；专项结束不把夹具留在可交互世界。完整结果以本批报告为准。

本批追加空军／法律／任职读取验收：两种专项都会核对9种新增空军定义的真实OOB引用、指定日期法律选择、实际任职对应的类型、五项修正小计及缺项撤回／重载。`economy <TAG>` 显示 `non-tech=partial_declared_sources complete=no`；这是已有来源的小计，不是完整国家修正。可用 `invoke dillen.modifier.inputs::refresh <国家实体ID>` 显式刷新只读派生快照；该命令不改变法律或任职。完整生产／港口输入门禁和补给deferred保持不变。

```powershell
Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --round9-smoke --keep-smoke-window
Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1933.1.1 --subject JAP --round9-research-smoke --keep-smoke-window
```

第一个专项核对315项科技目录、国家派生贡献及来源、缺定义撤回／恢复、负等级回滚、真实编制将领任免／晋降级及重载；随后复验真实历史科研和新增反潜科技的嵌套条件。将领资格使用1936已有日期资料，不向1933伪造rank。第二个专项验证1933历史半完成科研的真实日投入。未知定义和负等级使用明确隔离夹具，结束恢复各自初始世界；不把补给停用状态说成完整物流或第九轮全部玩法已完成。最新通过／失败结果见根目录游戏开发概览。

第一个专项还核对实际付费部件属性：在已有民兵实体上隔离写入完整部件表，检查软攻击0.97、基础组织度小计25、不恢复伤损、不随国家科研免费升级、无效部件整笔回滚及重载；另用明确的已付款项目夹具检查零级／非零部署的事务内实例化和同步重算，组织度来源不完整或过期仍必须拒绝。该夹具不代表完整生产付款链，最新实际通过／失败以游戏开发概览为准。`force <实体ID>`显示付费属性、就绪状态及明确缺口；专项结束恢复原世界。

2026-11-18追加倒戈集中检查：概率边界、共享省库存／国库别名去重、当日日需×15、总部不重复计算、零库存但陆路可达时拒绝倒戈，以及单／并列接收方转移、军官守恒、控制权而非所有权、预算失败和存档续跑。库存与转移计划均为明确隔离夹具，不能据此宣称真实围困、完整补给或第九轮全部完成。按`~`输入`defection`读取当前日检定和回执；`force <实体ID>`读取真实需求日期和补给来源。共享省池未初始化、需求过期或陆路状态未知时不伪造评分。

按`~`打开控制台，`economy JAP`查询科技状态及来源；`commander <实体ID>`查看人物的当前rank、任职与静态来源，`force <实体ID>`查看编制。专项日志给出实际选取的actor／force／commander实体ID；这些不是原文人物编号。

```text
invoke dillen.commander.dismissal::dismiss <forceID> <actorID>
invoke dillen.commander.assignment::assign <forceID> <actorID> <commanderID>
invoke dillen.commander.rank::promote <commanderID> <actorID>
invoke dillen.commander.rank::demote <commanderID> <actorID>
```

命令必须满足声明资格，陆军晋降级会撤职；重复指派原将领不再次扣组织度。普通窗口只需将`--round9-smoke --keep-smoke-window`替换为`--session`，不会执行隔离测试。所有内容变更参与规则指纹，不承诺旧轮存档跨版本兼容。

可用`--round9-recheck-smoke --keep-smoke-window`集中重验共享输入／外围、付费部署、运输到达、库存路由、日更新边界，以及新增的生产、升级、战斗成长、战略统计、补给、地下抵抗、空运和空战八组。`--round9-closeout-smoke`只运行本批修改的付费部署、生产、升级、战斗成长、地下抵抗五组；不重复其余已运行且本次未修改的组。两种选组入口的日志及成功截图均标为`REMAINING CHECKS`／`round9-recheck`，不是完整集成PASS。保留失败窗口时，标题明确为`Integration FAILED - Inspection Only`，退出状态仍为失败，截图写入`round9-rejected`而不覆盖成功证据；去掉`--keep-smoke-window`则正常失败退出。

新增组会明确区分真实历史来源与隔离公式夹具；缺资源、经验、历史型号或有效任务输入时保留失败／缺口，不给初始化字段补零。专项会反复保存完整世界，运行时可能长时间不处理窗口输入；请以日志中的`CHECK START`／`CHECK PASS`和最终汇总判断进度，不把“窗口已出现”当作验收结束。普通交互请使用`--session`，不运行这些夹具。

2026-11-19新增集中用例：完整`--round9-smoke`包含`defection automatic cycle`，不在`--round9-recheck-smoke`里。它复制当前真实世界，再明确构造隔离的陆圈／海岛邻接与库存输入，实际执行收集、外围检查、评分、每日抽样及条件转移，检查同日去重、预算失败回滚与存档续跑。输出实际随机结果，不改种子或重试直至倒戈；未自然出现的分支不能算作已覆盖。此用例不是历史开局自然围困、完整补给生产或全部第九轮玩法验收。

零级和非零级付费部署现在都读取真实最终组织度生产者；正常命令预算仍为131072。失败时若输出`DIAGNOSTIC`，即使较大预算诊断提交成功也不计为通过，诊断后恢复原世界。最终通过／失败及窗口证据统一见根目录游戏开发概览。

## 第十一轮策略基线窗口

```powershell
Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --round11-policy-smoke --keep-smoke-window
```

这里 `--subject CHI` 明确指定新局玩家，不是AI的国家筛选规则。其余登记国家标为AI，非活跃国家不运行；控制归属保存在权威世界，读取存档后界面恢复存档玩家。测试完恢复新局快照，再打开正式Event1001；球形地图和原生GUI几何不变。正式候选new_deal由实际Decision命令执行，未实现的经济、科研、外交和战略规划不被冒充为可用。

按 `~` 打开控制台：

```text
ai USA
ai CHI
tick 24
ai USA
country USA
save round11-test.save
load round11-test.save
```

`ai`显示ai_controlled／active、每日偏移、最后评估时间、评估／提交次数、航空返航次数与展开的缺口名称，不再仅显示list[4]。每日Decision抽样不是每次都通过，资格成立且分数达到门槛才提交；执行后new_deal资格改变，不会每日重复加同一结果。小时航空维护只消费已有有效属性和命令资格，缺输入显示不可用，不伪造返航成功。手动`invoke`是独立显式调用，不等于自动每日去重。

自动关闭入口为CTest `native_ai_policy_window_check`；只需正常交互则以`--session`替换专项参数，避免重复运行集中存档／专项验收。用户已确认按策略基线封存第十一轮，经济／科研／外交提议／完整军事规划／AI事件选项移交R14-13～17；不是完整自主AI已实现。实际结果与关闭门禁以根游戏开发概览和`docs/round11/README.md`为准。

## 第十轮外交与原生交互基线（历史操作说明）

```powershell
Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --round10-diplomacy-smoke --keep-smoke-window
```

集中验证历史附庸及来源、原生军事通行与既有命令互通、两场战争中的直属附庸离战和控制归还、原子回滚及保存续跑。收尾版本还提交正式Event1001和Decision new_deal的原生按钮，检查资格变化后的提交拒绝；未声明的六类外交Effect和未冻结conquer调用必须连同其前置修改一并拒绝。

正常结束恢复原始历史世界，保留球形地图、`~`控制台和原生GUI。测试失败时窗口标题含FAILED，不能凭画面出现当作通过。只需交互而不跑隔离夹具时，将专项参数换成`--session`。CTest的自动关闭入口为`native_diplomacy_window_check`。

手动检查可在控制台输入：

```text
effect USA military_access = CHI
country CHI
effect USA end_military_access = CHI
decision new_deal USA
event 1001
```

`country CHI`的`access into`读取同一权威通行关系，授予方向与Trigger查询方向不同。正式Decision只登记既有旗标／Modifier实例，不代表经济公式已经完成。用户已确认第十轮按该基线封存，完整附庸／吞并流亡／阵营后果／贸易租借／conquer移交第十四轮R14-08～12，依赖未就绪仍严格拒绝，详见`docs/round10/README.md`及根目录游戏开发概览。
