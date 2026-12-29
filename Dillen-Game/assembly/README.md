# 正式游戏会话与专语装配

2026-12-30 核对：[game.dsession](game.dsession) 是当前入口。这里是游戏内容，不是引擎的游戏装配层。下方迁移清单和验收日志保留 2026-12-06 的批次范围。 当前会话声明 61 个来源；`openings` 按书签定义收集日期。六个开局、决议预览和桌面回归的验证范围见[接入记录](../../Project-Dillen游戏原生内容接入进度记录表.md#L276)。

## 范围

把根目录 `apps/` 已完成的内容解释、计算、主体选择、查询、命令及界面状态职责迁出。既有权威机制仍由原生声明执行；本目录复用它们，不复制一套世界，不把旧 C++ 函数改名为脚本回调。OpenHOI3 用于核对职责和已证规则，与已确认 Dillen 规则冲突时不自动覆盖。

实际窗口、输入、原生 GUI/GFX 布局、绘制和文件存取继续是通用 C++ 基础设施。第 2 步的无窗口验收与第 3 步的实机验收分开记录。

## 运行桌面会话

按[原生地图构建说明](../../Project-Dillen/MAP_PORT_README.md)构建 `project_dillen_graphics` 后，从仓库根执行下列命令。脚本优先查找 `build/frontend-test/bin/Release/project-dillen.exe`，其次查找 `Project-Dillen/build/frontend-test/bin/Release/project-dillen.exe`。若使用地图预设，则直接运行 `Project-Dillen/build-render/bin/Release/project-dillen.exe`，不必再建一套。

```powershell
& .\Dillen-Game\play.cmd
```

要在命令行单独准备全部剧本，或只验证选定日期，在仓库根用实际构建路径执行以下两种命令之一：

```powershell
$exe = 'build/frontend-test/bin/Release/project-dillen.exe'
& $exe --session Dillen-Game/assembly/game.dsession --initialize-only
& $exe --session Dillen-Game/assembly/game.dsession --date 1936.1.1 --initialize-only
```

不带 `--date` 的 `--initialize-only` 按 `game.dsession` 的 `openings` 声明收集书签，离线生成或读取并验证每个日期的开局。带 `--date` 只检查指定世界，不代替全套产品。两者都不调用 `Begin`，不验证桌面交互、跨日、AI 连续执行或读档。

`play.cmd` 调用同一 `project-dillen.exe --window --session Dillen-Game/assembly/game.dsession`，停在开始界面；不传入默认玩家。主菜单显示前核对冻结内容和所有开局世界。若产品缺失、过期或无效，先在相同缓存目录中重新构建，不在窗口内编译或补建。选书签只从已封存的起始快照接管可写副本，不重放开局程序。场景顺序、按键、点击目标、更新间隔和存档目录见 `session/desktop_view.dasset`；资产、显示规则和操作由本目录的各域声明提供。普通 CLI 仍可不带 `--window` 运行。

进入世界后，从顶栏菜单保存；默认槽位为 `player.dsave`，保存在 `Dillen-Game/saves/`。要在本局恢复该存档，按 `~` 打开原生控制台，输入 `load player.dsave` 并回车。保存／读取不接受越出存档根的路径。实窗验收使用单独的临时目录，不碰玩家存档。

静态 GUI 纹理在显示菜单前准备；确定本局玩家后，通过 `host = preload` 预热 `desktop_view` 中声明 `preload_when` 的查询组。预热只在当前已发布快照上读取，不执行面板命令，不改变正式导航、选择或输入。之后复用同快照、同主体、角色和类型化输入的结果；写入、走时和读档仍使旧结果失效。

`refresh_recovery_action` 声明发布失败后的安全导航，`refresh_retry_action` 对应原生确认键。失败时保留最后完整画面但禁止用旧读数下令；恢复不会重放先前操作。`DILLEN_DESKTOP_PROFILE=1` 可在日志查看查询缓存命中、阶段耗时和失败原因，不把诊断加入本地化或 GUI。

## 迁移索引

| 原职责 | 显式内容入口 | 执行方式 |
| --- | --- | --- |
| `native_world_session.hpp` 源层、根规则集、时钟、初始化顺序 | `game.dsession`、`session/rulesets/assembly.druleset`；复用 `country/native/rulesets/native_world.druleset` | 统一 Frontend/Connector 装配，Prepare 结果跨日期复用；没有新游戏宿主。 |
| `player_start.hpp` 书签、推荐国家、唯一所有者选择 | `session/session_bookmarks.dsource`、`session_queries.dasset`、`session_selection.dasset`、`session_map_selection.dasset` | 真实书签静态定义、类型化国家引用和 active 条件；不以显示名或行号作为国家身份。 |
| `game/main.cpp` 菜单、开始、暂停、速度、保存、控制台 | `session/session_actions.dasset`、`session_transitions.dasset`、`session_menu_actions.dasset`、`session_playback.dasset`、`session_console.dasset` | 本地状态、冻结程序与通用宿主操作按声明路由；动作序列在必要步骤间刷新 Query；覆盖存档须确认相同路径。 |
| `topbar_readings.hpp` 单位、精度、CSV token、通知 | `topbar/topbar_calculations.dasset`、`topbar_text.dasset`、`topbar_notifications.dasset` | 公式在 Query，文本使用原 CSV；没有修改本地化或自造提示文案替换原词条。 |
| `province_panel.hpp` 所有者、国家／叛军控制者、建筑与图片 | `province/province_queries.dasset`、`province_resources.dasset`、`province_text.dasset` | 关系分别读取，控制者唯一性由声明判定；专图与地形图走明确资源候选。 |
| 地图模式、标签和选择对象 | 复用 `presentation/map_world`、`presentation/map_labels` 原资产，`map/map_settings.dasset`、`map/map_text.dasset`、`province/province_actions.dasset` | 世界查询、本地化标签和旧固定显示参数；参数以明确整数比例保存，不改边界几何、镜头或鼠标键位。 |
| Event／Decision 目录、可见／可用、提交及模板条件 | `interactions/` | 原 NativeInteractionPanel 的通用适配，复用原 `.gui/.gfx`、CSV 和已冻结 Context；缺业务严格失败，不空操作放行。 |
| 生产分配、报价、队列、设计器、部署 | `production/` | 参数化请求、整数分配、隔离预演、真实权威提交；详细对应见 `production/migration.md`。 |
| 科研目录、队列、知识、详情、领导力 | `research/` | 同一冻结命令接不同值，显示及资源验证显式声明；见 `research/migration.md`。 |
| 外交列表、胜利点、提议、白和、许可与远征军 | `diplomacy/` | 复用原双边资格、期限及结算，不把和平按钮接成整场战争 peace；见 `diplomacy/migration.md`。 |
| 政治／谍报、内阁、法律、图表与候选 | `government/` | 实际状态／静态定义查询和原有命令；只读旧入口不冒充新提交机制；见 `government/migration.md`。 |
| 战区、编制、统计、战争面板、来源检查 | `statistics/` | 稳定行、分组、图表数据、原始来源排序及存在性诊断；见 `statistics/migration.md`。 |

## 消费契约

1. 加载本目录 `.dsession`，保持原包、Schema、程序及初始化顺序；所有新增模板一次冻结，不随控件输入重新生成 IR。
2. 声明的 `.gui` 本地默认值与既有 GUI 一起加载。Query→文本／资源／稳定列表视图的依赖按声明发布；不能以一次 Bind 替代 Publish。
3. `session/session_subjects.dasset` 及各域主体声明从真实 Query 建立玩家、世界及选中对象。地图输入提供省份源 ID，由 Query 找实体；Reference 不通过浮点数或显示字符串中转。主体种类由声明校验，缺引用不能由外部同名值补成某个默认国家。
4. `host=refresh` 回调重发同一会话的 Query；开始、保存、推进、关闭、镜头定位等宿主操作不计算游戏规则。原子世界修改应放在单笔 Context 中，客户端 action sequence 不是跨事务回滚系统。
5. 预演使用真实程序的独立 COW 世界；正式提交重新验证。世界写入／重载后，声明的本地报价与草案状态失效，不能拿旧快照结果成交。
6. 通用资源解析器必须提供真实 sprite 帧数、位置和解码结果。资源存在性、原 GUI 坐标与后续实际绘制分别验收；不以手画替代图补空缺。
7. 省份邻接图标读取原 `map/source/cache/adjacencies.bin` 的已校验定长记录，由 Query 解释连接类型；不能把地理相邻直接当陆地可通行。记录缺失保持明确缺口。原建筑等级与可视标记分开，控制旗仅在唯一控制者且不同于所有者时显示。
8. 宿主只发布 `host.busy/ready/preview/has_session/operation_pending/preparing` 和预览日期等会话事实；菜单门禁、书签可选性、无领土／未登记等显示由 `session_display.dasset` 计算。外交选择通过 `diplomacy.selection.refresh` 的显式刷新及原子本地写回同步，不在窗口回调里重新实施旧选择规则。
9. `session/session_localisation.dasset` 指定相对游戏内容根的本地化目录、加载顺序、排除表及文本列（从 1 计数，第 2 列）。消费者复用现有 CSV 目录和每个文件声明的编码；不从数组顺序猜语言、不改 CSV 原文。

## 不扩展的边界

- 旧实现自己尚无有效生产者的历史序列、未定义外交／经济／运输后果等仍为缺口；本次不建立另一套规则。
- 缺始值、损坏原文、无合法外交资格、未完成 OOB 等仍显式保留；不因展示需要而补零或删除条件。
- 原 GUI、GFX、CSV、资源编码、根目录只读 `apps/`、OpenHOI3 与逆向目录均未被本轮改写。
- 源码迁出不等于任意参数组合与所有国家都已逐条操作通过。当前缺口及历次实测见[游戏原生内容接入进度记录表](../../Project-Dillen游戏原生内容接入进度记录表.md)。

## 2026-12-06 集中验收入口（历史路径，非当前构建步骤）

在仓库根目录复用同一 Release 构建，不另建演示程序：

- `cmake --build Project-Dillen/build/frontend-test --config Release`：构建全部目标。
- `Project-Dillen/build/frontend-test/tests/Release/native_interaction_panel_probe.exe --assembly`：装载正式声明及 GUI 资源，进入真实世界，按七个国家发布数据、提交并检查重载；`--assembly-bind` 只检查装载和绑定，不能替代这项测试。
- `ctest --test-dir Project-Dillen/build/frontend-test -C Release --output-on-failure`：运行注册的回归。正式语料验收独立于 CTest 计数；两者均不等于已走通正式图形窗口。
- `Project-Dillen/build/frontend-test/debug/Release/gui_renderer_smoke.exe --desktop-session Dillen-Game/assembly/game.dsession`：在原有测试目标中打开真实窗口，经鼠标和键盘走菜单、书签、地图选国、生产、时钟、存读；需要可用的原生显示驱动，不使用离屏驱动代替。

第 2 步的集中日志为 `assembly-current-build.log`、`assembly-current-world.log`、`assembly-current-tests.log`；第 3 步的窗口操作日志为同目录 `desktop-flow.log`，错误输出为 `desktop-flow.err`。各域 `migration.md` 中的「待集中验证」是交接时的记录；最终通过项、实际覆盖和未验边界以根目录《Project-Dillen游戏原生内容接入进度记录表》各步的记录为准。
