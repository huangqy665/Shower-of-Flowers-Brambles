# Project-Dillen 原生 GUI 接线核查

## 2026-12-30 界面核验与静态清单

正式验证：`realLogTarget180` 在 1941 书签重现下述日志左键行为，按下／释放的控件及焦点、后续时钟失败记录在 [集成复验](Project-Dillen游戏原生内容接入进度记录表.md#L109)。右键在参考端走 `CSession` → `CMessagePopups.OpenSettings` → `CMessageSettingWindow`。现有 [消息类型](Dillen-Game/presentation/interface/messagetypes.txt) 包含 `PARTISANS`、`PATROLTRACK` 等，但逐类型的 `MessageSettingWindow` 及其 `log_button`、`popup_button`、`onmap_button`、`pause_button` 组合未在现有布局中找到。[菜单总设置](Dillen-Game/presentation/interface/menubar.gui#L331) 为另一窗口，当前由 [HUD 绑定](Dillen-Game/assembly/bindings/hud/assets/bindings.gui#L76) 隐藏。没有把分类过滤或菜单总设置冒充逐条设置。

[报告定位](Dillen-Game/assembly/session/desktop_view.dasset#L38)：对照 OpenHOI3 的 `CMessageGotos.Of` 与 `CSession.GoToMessage`，游击报告、巡逻跟踪两类日志从原行的 `province` 取目标。[宿主](Project-Dillen/lib/desktop/desktop_model.cpp#L404) 在记录时复制声明指定的值，不保留查询行指针，也不根据汉字地名反查。[按钮](Dillen-Game/assembly/map/map_menubar.gui#L266) 仅在目标为正时启用，[点击](Dillen-Game/assembly/map/map_menubar_actions.dasset#L7) 只设置原有地图焦点，不提交世界命令。短预热 `logTarget180` 的按下、释放命中同一控件，第一个仙居报告定位至 5640，世界版本不变，第二条同名报告未覆盖第一条。未用游击样本代替巡逻实局点击、日志右键消息设置或无目标消息的验证。

[核查脚本](Project-Dillen/debug/native_gui_coverage.py) 从 [repeatBinding](Dillen-Game/presentation/events/assets/event_binding.gui#L27) 跟到 [旧列表改名、隐藏和新列表挂载](Dillen-Game/assembly/interactions/display/event_windows.dsource#L158)。现在 `--list choices` 末列给出实际使用列表的路径与声明位置。四个国家模板都走 `EventWindow/EventChoiceViewport/event_options`（第 23、52、81、110 行），省份独立走 `Event_Province_Window/event_province_options`（第 175 行）。在内存中分别模拟旧列表仍显示、两个列表均隐藏、上层容器隐藏、数据源不匹配，16 次均报告 `choice-route?`，恢复后回到 5 条唯一匹配。这是静态可达性，不是点击验收；正式事件手选与回滚证据见 [本轮记录](Project-Dillen游戏原生内容接入进度记录表.md#L90)。

从仓库根复跑下列只读命令。以下数字替代旧批次的**静态分母**，不覆盖当时的运行证据。 最新决议预览、IC 解锁、部队详情和海军路线的交互验证见[整包记录](Project-Dillen游戏原生内容接入进度记录表.md#L276)。

```powershell
python -B -X utf8 Project-Dillen/debug/native_gui_coverage.py
python -B -X utf8 Project-Dillen/debug/native_gui_coverage.py --list issues
python -B -X utf8 Project-Dillen/debug/native_gui_coverage.py --list choices
```

| 检查 | 当前读数 | 如何判断 |
| --- | --- | --- |
| GUI／GFX 选源 | 100 份 `.gui` 选 86，52 份 `.gfx` 选 34；另有 `.sgui`、`.sgfx` 各 2，均未选 | 共 156 份中选 120 份；再计 1 份布局 `.dsource`，摘要匹配 121/121 |
| 展示声明及结构路径 | `.dasset` 选 562/564；56 个桌面入口、186 处查询组引用。所选节点 2,980 个，追到 2,526 个，未追到 454 个 | 未追到的 428 个在原生界面，26 个在装配目录。按节点计，不与 2,591 个到达上下文混算 |
| 按钮和复选框 | 有直接事件 625、禁用 36、隐藏 61、待查 32 | 待查指静态路径不足以判定交互，并非已证实失效；列表路由另计 |
| 事件选项列表 | 国家 4 个变体、省份 1 个窗口的路由均唯一 | 脚本 2.3 保留同一窗口跨绑定块生成的列表。此前 4 条 `binding-target?` 是脚本丢弃列表导致的误报，不是游戏少了 4 个事件 |
| 纹理路径 | 7 个原路径风险：`GFX_button_war_overview`、`GFX_event_bg`、`GFX_unittype_icons`、`GFX_vc_strip` 和陆战、海战、殖民三个 Floater 背景 | 需结合使用条件核对。[地图菜单](Dillen-Game/assembly/map/map_menubar.gui#L55) 的 `modifier_progress` 在 `spriteTypes` 中，是已选进度条资源，不是未追到的控件。脚本 2.3 已按所属块区分，两张 DDS 和覆盖图均在 `gfx/interface/SemperFi` |
| 纹理引用复核 | 上列 7 个名字在 2,591 个可达上下文中均没有直接 Sprite 引用 | 在装配、展示和脚本文件中逐词检索，仅命中各自的 GFX 声明。保留缺路径提示，不认定为 7 处在用界面缺图；动态拼名不在静态结论内 |
| 省份、天气与命令 | 建筑布局、Sprite、36×24 DDS 各 10 项；天气 6 个控件为条件显示，14 个天气图标声明入选；82 条命令路径可追（70 条同路径、12 条别名） | 类型、位置、尺寸及 Sprite 对照有 59 条一致、23 条不同。仅证明声明关系，不证明天气模拟结果、实际像素和点击后结算 |

12 月 28 日无窗检查包括原生内阁候选的点击、部队拆分／升级／自动命令、师模板编辑、战区多前线需求与实际入队、地图查找／修正／胜利条件、作战计划管理和省份图标落点。入口为现有 `native_interaction_panel_probe` 的 `--assembly-countries`、`--assembly-interfaces` 和 `--assembly-operations`；三者不是三个构建。已选模板、按钮命中与权威命令分别断言，不能推论所有原生控件均可用。作战计划的手绘路径、原计划文件导入导出和跨会话共享不在该证据内。

[OOB](Dillen-Game/assembly/statistics/military_panel.gui#L949) 的 `theatre_forces_button` 和[生产页](Dillen-Game/presentation/interface/economy_panels.gui#L47) 的 `theatres_assign_button` 均引用既有 `THEATRE_ASSIGN_TROOPS_DESC` 并路由到 `dillen.force.theatre::assign`。参照 `CProductionView` 隐藏独立的 `theatres_calc_button`。OOB 点击、驻地及隶属关系见 `--assembly-funded-operations` 的人工分支；`countries173` 和正式预热的 `realCountries174` 另从生产页对 ARG 和 JAP 执行按钮点击、提示、保持原面板检查；ARG 仅有占位总部，接收命令但不改编制。前者 3 次、后者 258 次预热，均为无窗真实绑定分派，不是窗口截图验收。历史表中旧的隐藏标记只反映旧批次。

补充证据：`realIf144` 通过战斗详情查询（4 个空军编队、5 个联队、海军参战双方可见、无关观察者不可见），也通过跨国同号部长身份和任职校验。`realCountries144` 通过介绍事件分流及手选应答。`war140` 由正式桌面命令在无窗模式选 1941.12.7 和 CHI，进入世界并观测战斗开始／结束；9 小时处的移动事务失败另记在进度表。以上均不是窗口像素对比，且不代表 `--assembly-interfaces` 整体通过。

2026-12-29 直接修正原始文件后重跑上述脚本：`country_event=747`、`province_event=574`、决议 `entries=284`；`parse-review` 和 `other-top` 均为空。数字是定义数，不是可执行数。运行时证据见[进度记录表](Project-Dillen游戏原生内容接入进度记录表.md#L276)。

### 2026-12-28：指挥线、字形及空军命令

- [指挥线几何](Project-Dillen/lib/map/gl/surface_overlays.cpp#L60) 的原始端点存在，不代表曲面中段能画出来。原先用一个长四边形连接地表两点，弯曲后中间可能落进球内；缩远还会出现投影宽度不足一像素。现在按地图长度细分，宽度与纹理进度沿路径连续，在接缝取短边并按可见范围补副本。[着色器适配](Project-Dillen/lib/map/prepare/Dillen/Rendering/DillenMapShaderAdapter.cs#L183) 用同一投影在屏幕空间补足半宽 0.75 像素；[图层](Project-Dillen/lib/map/prepare/OpenHOI3/Map/CMapSurfaceEffects.cs) 不再让地形深度把线段切断。保留边界和背面的裁剪；兵牌遮住的线、离开视口的线和地平线后的线不算缺失。
- [即时文字布局](Project-Dillen/lib/presentation/gui/gui_text_layout.cpp#L43) 原先依据右锚计算笔尖，却按另一块区域的右边界裁字。两者相差一个文字边距，足以让“没有命令”的最后一个字被整字丢弃。居中和右对齐现在共用各自的排版与截断边界，保留父级裁剪。未加宽 OOB 控件，未改中文文本。嵌套窗口列表按实际父窗口顺序、位置和行裁框布局，不再统一拿第一扇窗口的范围截取。
- [字形来源](Project-Dillen/lib/presentation/text_atlas.cpp) 保留原字体和字号；位图字库覆盖度以 102/255 为界输出 0 或 255，FreeType 使用单色目标，Windows 备用字形取 `GGO_BITMAP`。GUI、地图文字和测量后的文本四边形使用 `PointClamp`，在 [OpenGL](Project-Dillen/lib/presentation/gl/gui_renderer.cpp#L118) 直接读取第 0 层单个纹素。字体颜色、控件透明度和地名淡入淡出独立处理，没有把地形、头像、普通背景纹理改成二值图。非整数缩小时不做平滑插值，可能出现像素台阶。
- [空军命令](Dillen-Game/assembly/statistics/air_orders_panel.gui#L23) 对照 [原始 orders.gui](Dillen-Game/presentation/interface/orders.gui) 和背景边界调整：不把背景的负偏移重复算入内容；姿态、优先权分别落在左右值框，时间栏在标题下方，脚部控件在窗口内。横向轨道按同一滚动条实际滑块宽度折算，点击轨道取滑块中心，拖动滑块保留抓点。测试同时检查普通比例及二倍比例的点击、拖动、末端限位和命令提交。
- 复现使用既有 Release：在测试配置下给 `project-dillen.exe --window --headless --smoke --session Dillen-Game/assembly/game.dsession` 设置 `DILLEN_SMOKE_OOB=root`、`DILLEN_SMOKE_CHAIN_STEPS=32`、`DILLEN_SMOKE_CHAIN_CAPTURE=build/frontend-test/interfaces-root-zoom-`，另一次仅设置 `DILLEN_SMOKE_ICONS=1`、`DILLEN_SMOKE_AIR_ORDERS=1`。单独用 `gui_renderer_smoke.exe --desktop-session Dillen-Game/assembly/game.dsession --opening-country` 配合 `DILLEN_SMOKE_ORDERS=1` 和 `DILLEN_SMOKE_AIR_COMMIT=1` 验证下令。图像、输入命中和世界提交分开检查。

#### 2026-12-28：正式开局与多分辨率实测

- 同一套 Release、同一套完整的六日期产物。使用 `DILLEN_INITIALIZATION_MODE=required`、`DILLEN_INITIALIZATION_TRACE=1`。日志和截图在 `build/frontend-test/interfaces-〈标识〉.err/.out/.png`。四档标识分别为 `root237`／`air237`（1280×800）、中插 `Small`（1024×768）、`Wide`（1600×900）、`Fhd`（1920×1080），例如 `airSmall237`。用 `DILLEN_SMOKE_VIEWPORT=宽x高` 切换，未让可见窗口跳过选国。
- 指挥线：叠加 `DILLEN_SMOKE_CHAIN_PIXELS=1`。每档缩放 32 步，距离 0.077778～2.0，弯曲度 0.031428～1。每帧比对选中的 106 条真实链接的顺序与内容；另用[像素检查](Project-Dillen/debug/map_host_smoke.hpp#L41)，按实际最窄线宽 0.2，在同一帧地表中心的 96×64 窗口比较关闭与启用水平、斜向、竖向、反斜向测试线的像素差。共 128 帧、512 个方向检查，最大连续漏绘为 0 像素。这个值不是对被军牌、国名遮挡处或所有相机经纬度的承诺。
- OOB：标准尺寸另存 32 张 `root237-zoom-*.png`。取父级状态行和五条子级状态行各自的纯黄色像素，将最小横纵坐标平移至原点；160 个“没有命令”样本均与父行一致，每个 166 个前景像素，状态字无中间色。非整数倍率只要求保留四字和无插值，不将不同像素网格下的笔画数作相等断言。小分辨率有单色字形缩小时的锯齿与细笔画损失。
- 空军：四档实际选中基地中的联队、以 Ctrl＋右键打开面板。原来的冒烟测试写死了图标避让区域，1024×768 时把仍能点击的机场排除；[改为悬停查验真实 GUI 遮挡](Project-Dillen/debug/map_host_smoke.hpp#L344)后，小窗实际命中港口 5621（957,583）与机场 5681（123,732）。不移动游戏内图标。另用 `realOpening235` 复查轨道、两端按钮、拖动上下限、区域禁用、姿态、优先权、日期、取消和正式下令。制空命令有 22 个目标，指定时刻前是 `before_start`，不是提前执行。

## 2026-12-21 集成复核

以下是 12 月 17 日静态报告之后的增量。后文注明“尚未运行”的断言以当时为准，不替代本节的实测记录。

- 重跑 `python -B -X utf8 Project-Dillen/debug/native_gui_coverage.py` 和 `--list issues`。153 份 GUI/GFX 中 112 份入选，另有事件布局绑定；113/113 个摘要匹配。2,804 个所选物理节点中 2,332 个有结构路径，472 个未追到，选源外另有 1,056 个。军事命令 82 个声明全部匹配（70 个直接路径、12 个别名）。10 组建筑的布局、精灵及 36×24 资源相符，天气图层 14 项。以上不是逐项可用性结论。
- 26 条“没有直接事件”中包括 19 个背景、两个盾徽、一个日志文字控件，以及四个按模板选取的 `EventOptionButton`。四个 `binding-target?` 指向 `assembly/interactions/display/event_windows.dsource:158`，这里先将原列表改槽名并隐藏，再通过挂载的 `EventChoiceViewport` 绑定选择列表。选项按列表项身份分发（`lib/interaction/native_interaction_panel.cpp::ResolveWidgets` 和 `lib/desktop/desktop_model.cpp`），不应给四张背景或选项增加重复点击。仍有六个旧 GFX 路径查无同名文件，见下方原清单。未追到的模板与不在选源内的内容仍待逐用途判断。
- 桌面集成日志位于 `build/frontend-test/native-graphics-<用例>.out`，用例非发布资产。`districtcheck` 中事件 105/105 文件、1,321 个实例声明；决议 62/62 文件、284 个声明，无漏注册。1933 CHI 的 `introduction_chif` 产生 1001118；600、700、6501.occurrence.2 走实际选项回执。通过重复、接收者、一次性、FROM 和资格检查。此处为旧工作树回执；当前以唯一数字 ID 和正式来源复验为准。
- B02：`annex-cases7` 陆战攻击/防守战术、将领、2 小时损耗、行军接战和开局回读通过。B04：`coast41c` 海区 11184 有 31 舰实际接战。B05：`encounter41e` 目标 14172，CHI/JAP 接战后第 2 小时 CHI 撤退。B06：`shatter7` 对武汉的轰炸、详情轮次、旧战斗退出及保存。B08：`districtcheck` 实际拖动航程、角度、宽度，拒绝禁用形状，空优中心 5494、22 目标，核对开战前等待与取消。另有 `seaLanding5` 第 324 小时卸载、`tokyoload9` 载机转场、`weather4` 天气提示命中。这里区分预置交战、桌面自动下令和 CLI 推时；没有用日志计数代替逐像素或全部空白状态的核查。

### 原生文字与真实交互复验（2026-12-21）

- `Project-Dillen/lib/desktop/desktop_gui_fonts.hpp` 的位图原色、覆盖度及轮廓字形图集上传均为点采样，`lib/presentation/gl/gui_renderer.cpp` 对非线性页面设置放大、缩小均为 `GL_NEAREST`。不对贴图、按钮或地表统一关闭滤波。省名样式残留的 `font_filter = linear` 已改为 `nearest`，同步 `Dillen-Game/presentation/map_labels/packages/map_labels.dpackage`；`lib/map/native/map_text_layer.cpp` 和 `tests/assembly_map_projection_cases.hpp` 拒绝不一致的声明。未替换原生字形、字号、着色或本地化表；原图集透明度、文字淡入淡出并非采样滤波。
- 正式 `project-dillen.exe --window --session Dillen-Game/assembly/game.dsession --headless --smoke --capture <输出.png>`，分别设置 `DILLEN_SMOKE_OOB=root` 和 `DILLEN_SMOKE_ICONS=1`，不能两项一起设置。实际检查 `build/frontend-test/native-graphics-point21oob.png`（OOB、地图省名）和 `build/frontend-test/native-graphics-point21.png`（图标轮选后的空军面板）。1280×800，距离 0.07，OOB 选中 1 项，图标普通点击、轮选、Shift 路径通过，无陈旧命中；两次静止 60 帧均未重复上传可见表。不是所有分辨率和 DPI 的像素对比。
- `native-graphics-nearest-assembly21.out`：完整 `native_interaction_panel_probe --assembly` 通过，146 国、92 活动国、10 国执行样本，316.643 秒含存档、加载、场景变更与断言，不是启动时间。两个日界均无事务错误。另有 `native-graphics-finalgui21.out` 的实际桌面按钮、滑条、决议和响应检查。复核 `native_gui_coverage.py` 仍有 26 条没有直接事件、4 条绑定目标待识别、6 条纹理路径待核；`weather_map.py --check` 已核对 1949104 字节、83702 有向边。天气图存在不表示气象的每一种情况均已实测。

### 军事、战区与省份交互增量（2026-12-21）

- 同日较晚快照：`native_gui_coverage.py` 计入 83 个 GUI、32 个 GFX、另列事件布局，116 个载荷摘要吻合；41 个 GUI/GFX/SGUI/SGFX 在选源外。2,804 个所选物理节点中结构可达 2,338 个，466 个仍未追到，选源外 1,056 个。所选 531 / 全部 533 个 dasset。543 个按钮或复选框有事件，61 个恒禁用，59 个隐藏，26 个待审。绑定目标 4、纹理路径 6、无直接事件 26 的分组数未变。下方较早清单不随本节自动刷新。
- `orders36h`、`landstrike41h`、`drop44e`：空军面板下令、现役战略轰炸战损与跨日修复、遭遇抵抗的空降。另有 `sea-loadA` 载运上岸、`weather-tailA` 交战时天气层、`weather-kielA` 舰队位置天气提示。`military-guiD` 对照战区 489 的单个前线、请求与实入队、实际状态图标和提示；不是两条独立前线均衡的证明。地图与面板的建筑匹配数不可互换。
- 较早 P1「省份非建筑操作」已不再是全关。`district41h` 在 1941.12.7 书签上实测同盟请求的增删和撤回，逐国门禁、隐蔽行动点数、侦察／破坏和窃取作战计划后可见性。总部省 6142 的目标分值 260→360→360→360→260，不因两个请求叠加两次；不合资格的 CHI 不能代为请求。上述回归含为制造边界条件而设置的显式初值。
- `rising41g` 在省份面板双向轮换地下组织任务，宁波扩散至天台、日结起义实际建军与战斗，再加载存档。`volunteer41j` 检查了单省起义和流亡政府全面起义门槛、0/2 与 1/2 的提示及收件日志。新军的 OOB 和大纲读取原有番号模板；`insurgent41d` 跨日观测 AI 管理的两个组织，在恢复玩家后处理事件 193904 并保存。门槛、来源及限制详见 `Project-Dillen原生lua桥接备忘录.md` 第 19–23 节。
- 尚未归为“全部通过”：未选源的计划编辑器、未确认的旧资源路径、部分多选项事件排版和作用域、未命中的控件与天气组合；静态扫描给出的 255 个决议候选不是实际运行时冻结数。这里没有用占位素材、另写中文或重复绑定填补报告数字。
- 按完整精灵名在 `presentation` 与 `assembly` 的 GUI、GFX、dasset、dsource 中交叉检索，六项缺路径的名称（`GFX_button_war_overview`、`GFX_event_bg`、`GFX_unittype_icons`、`LandFloaterBackground`、`NavalFloaterBackground`、`NewColonyFloaterBackground`）仅见各自的 GFX 声明。该结果排除不了动态拼接，但也不能据此认定当前六个实际面板缺图；不将旧 `GFX_event_bg` 指给已单独装配的事件模板。

## 2026-12-17 静态原始清单

**静态快照 v2.3（核查脚本 v2.2） · 2026-12-17（UTC+8）**。对象是共享工作区当时的 Dillen-Game 和 Project-Dillen，不是发行包或正式构建验收。全文路径未写项目前缀时相对 `Dillen-Game/`；表内 `I/` = `presentation/interface/`，`A/` = `assembly/`，`P/` = `presentation/`。行号为对应声明起点，不代表已执行。

## 先看结论

**153 份 GUI/GFX 系文件中选中 112 份，选源外 41 份；另有 1 份会话选中的 GUI 绑定载荷 `event_windows.dsource`。** 共 113 个载荷摘要匹配。选中布局的 2,768 个物理节点中 2,296 个有桌面结构路径，472 个未追到；另有 1,056 个节点在选源外。结构路径可以经过关闭的控件，不是功能通过率。

### v2.3 对 v2.2：哪些可以关单

|证据层|新增或修正|结论边界|
|---|---|---|
|选源和路径| `I/province_panel_sprites.dasset:1` → `provincepanel.gfx`（会话 source 起始行 322，序 268，6 个精灵）；`I/battleplans_sprites.dasset:1` → `battleplansinterface.gfx`（243，231，31 个精灵）。|两个文件的显式纹理路径均找到。此前 4 次选源外引用归零，均是关闭状态的上下文。不是已开放 37 项功能，也不是省份十行建筑图的来源。|
|专窗和选项| `I/event_province_window.dasset:1` → `event_province_window.gui`（222，223）；`A/interactions/event_windows.dasset:1` → `display/event_windows.dsource`（403，422）。|专窗 7/7 结构到达，新增 1 条重复绑定。国家四变体及省份共 5 个选择路由均有唯一四元组候选。关闭“没有专窗或按钮声明”；不关闭跨作用域、图文、位置或执行。|
|误报剔除|原生战术 82 项有替代路径，原先 14 处声明差异本次未再检出；战区兵力显示有替代单元；战略统计 18 个提示键能按注册表大小写规则追到。|不再要求重挂 orders、点亮 forces、重复声明提示。战斗挂点和纯装饰不加动作。只有一份外部 GFX 与已选文件字节相同。|
|战斗、大纲、地图|combat 物理路径 46 → 88，关闭此前 42 个断点；仅 2 个定位锚自身恒关。single_unitpanel 20 → 35，新增 15 个路径。空图输出由 3 项增至 5 项。|大纲活动轰炸按所属关系分 8/9 栏，不再要求 member；与第 3 栏共用原开关。详情、退却、产出、记录均有候选，不据此宣称已通过运行。|
|战区、提示与范围|前线改为按 sector 取请求。交互提示已改为 outline；脚本旧 `tips` 视图不能识别新语法，本报告另核直接键。|本轮只修改 `A/diplomacy/outliner_queries.dasset` 和本报告。其余是并行集成快照。未改测试、脚本、包或注册，未执行构建和正式程序。|

### 缺口优先队列

|优先级|可由当前证据确定|建议交接与禁止的捷径|
|---|---|---|
|P0-1 战斗|活动、已完成、参战方和省份受袭归属有不同门控。现成 --assembly 只覆盖部分陆战；没有找到自动生成合格空战或活动轰炸并检查详情的正式桌面用例。|优先按文末 B02、B05、B06 验真实行 ID、去重、权限、空军退却回滚和产出；不要等结算后才看活动窗。|
|P0-2 战区|前线和总部不再共用同一请求来源；前线有行级需求和按 sector 的投影。|仍核两条不同需求的前线和实际队列结果，特别是点击后刷新、排序和资格变化。|
|P0-3 事件/外交决议|分窗结构已补。国家窗按固定起点向下排，参考以条数从下向上定位；有 5 条国家事件声明含 3–4 个选项。效果和资格提示只投影部分字段。|核国家主体带省份作用域的选择、积压队列、禁用提示、图片回退、末行命中。不要把提示当权威规则。|
|P0-4 战术、建筑、天气回归|战术路径 70＋12；面板建筑 10 行、地图建筑 9 项、轮选 3 链、天气 6 控件和 6 图均有声明候选。|这些不是新增缺控件。先跑 B08 和 B-01 至 B-09、B-14 至 B-16，尤其舰船普通右键直移、视野撤销、每小时图标与色层分离。|
|P1 计划、战略效果|计划管理 47 节点在选源外、两个菜单入口关闭；未定位独立战略效果窗。|编辑器、触发修正、战争统计、外交决议、战区、资源账本分开验。未经原生窗口与真实数据支持不互相代用。|
|P1 省份非建筑操作|隐蔽行动和协作恒关或断开，地下网络两项恒禁用。|补名单、权限、可选对象与提交链后再开放，不能批量改 visibleWhen。|
|P2 通用复核|4 个动作字段缺本会话同名声明；53 次数据引用未被脚本匹配（其中 5 个新增键有人工候选），6 条选源内纹理路径未定位。|见文末具体条目；历史宿主或名称相近不是正式桌面可用证明。|

## 版本与复核方法

- 脚本：`Project-Dillen/debug/native_gui_coverage.py`，Python 3.8.6 标准库，`-B` 禁止写字节码，`-X utf8` 统一终端输出。脚本 SHA-256：`77f3a986f245a4dbc3502ff3317ff6d6663acdb2e57b3b3dcd0ec70303c72163`。
- 输入清单：844 项，SHA-256：`3e52aeabe72a61ae94e5f6b9487d09e51be862c5f81f74aef22b38378472afc5`。按游戏相对路径排序，每项用「文件字节 SHA-256、两个空格、正斜杠路径、LF」拼成 UTF-8 再求摘要。包括会话、所有扫描到的 dasset、GUI/GFX 系载荷、建筑定义与站点命令、事件/决议 txt。**不是包摘要**；不含 C++、参考项目、纹理字节、其余规则、存档或运行时缓存。纹理存在性、DDS 头与候选目录需要另行复跑。并行修改不是原子快照。
- 旧 `Project-Dillen/debug/native_gui_coverage.md` 是别的快照；其中天气六控件被隐藏的结论不适用于本次。比较版次时先对照 `manifest`、选源和口径，不能比较两个不同分母的百分数。
- 参考以本地 `OpenHOI3-main` 为准，检索使用 `rg --no-ignore`。未运行引擎、编译、修改包、提交版本或写出临时结果。

### 复跑（仓库根，PowerShell）

```powershell
$a = 'Project-Dillen/debug/native_gui_coverage.py'
python -B -X utf8 $a
python -B -X utf8 $a --list manifest --match '^(audit|snapshot)'
python -B -X utf8 $a --list files
python -B -X utf8 $a --list coverage
python -B -X utf8 $a --list branches
python -B -X utf8 $a --list windows --match '^untraced|^outside'
python -B -X utf8 $a --list widgets --match 'unit_order/|order_entry/|province_view/|building_member/|EventWindow/|DecisionPreview/'
python -B -X utf8 $a --list layers
python -B -X utf8 $a --list focus --match '^(combat|plans|orders|theatres|weather|buildings|decisions|Event)'
python -B -X utf8 $a --list uses --match 'provincepanel|battleplansinterface'
python -B -X utf8 $a --list mirrors
python -B -X utf8 $a --list overlaps --match '^unique'
python -B -X utf8 $a --list choices
python -B -X utf8 $a --list event_images --match '^unresolved|options=[034]'
python -B -X utf8 $a --list tips --match '\t(none|partial)\t'
python -B -X utf8 $a --list data --match '^normalized'
python -B -X utf8 $a --list orders
python -B -X utf8 $a --list routes --match 'military[.]tactical|air[.]orders|player[.]decisions|province[.]construct|^unresolved'
python -B -X utf8 $a --list groups --match 'province|weather|order|decision|event'
python -B -X utf8 $a --list edges --match 'EventWindow|DecisionPreview|order_entry|building_member'
python -B -X utf8 $a --list actions --match '^check|event[.]choose|decisions[.]submit'
python -B -X utf8 $a --list data --match '^check'
python -B -X utf8 $a --list providers --match 'weather|building|tactical'
python -B -X utf8 $a --list graphics --match 'billboardtype|missing:'
python -B -X utf8 $a --list sprites --match 'order_|provinceview_|daynight'
python -B -X utf8 $a --list pictures --match '^unknown|^parse-review|^other-top'
python -B -X utf8 $a --list buildings
python -B -X utf8 $a --list maps
python -B -X utf8 $a --list picks
python -B -X utf8 $a --list weather
python -B -X utf8 $a --list issues
rg --no-ignore -n 'WindowName|ButtonType|OffsetName' OpenHOI3-main/lib/OpenHOI3.Interface/Events/CEventWindowLayout.cs
rg --no-ignore -n 'orders_list|_sync|_priority|_stance' OpenHOI3-main/src/Screens/COrdersWindow.cs
rg --no-ignore -n 'CMapBuildings.Next|Snowed|Temperature.Raw' OpenHOI3-main/src/Map/CMapView.cs
```

去掉 `--match` 可列出该视图全部 TSV 证据。目录与声明位置请以 `files` 的加载序、dasset 行、会话行、摘要状态为准；不是按文件名猜测挂载。检查无文件写出参数。

### 证据分级与分母

1. **选源**：按 `assembly/game.dsession` 的 source 路径和 include/exclude 匹配 520 份 dasset 中的 518 份；取 gui_source 的物理 payload、load_order 和 asset_digest。按 `Project-Dillen/lib/presentation/gui_asset_catalog.cpp:76、82、112、144` 的 kind 与 format 识别载荷，不能只看 .gui 扩展名。本次额外载荷 `A/interactions/display/event_windows.dsource` 内有 7 条控件/重复绑定、0 个位置锚，本身不新增物理控件。未模拟虚拟路径遮蔽、包优先级冲突、依赖装载、根注册或整个包摘要。目录中存在或摘要正确都不足以证明运行时挂载。
2. **结构**：48 个桌面根名，168 条组引用；按入口、父子、85 条列表边、5 次 layoutFrom、11 次 mountBinding、23 次 repeatBinding 展开。不同变体及模板副本允许多次出现，回指原声明统计物理节点，副本另计 2,331 个到达上下文。根的 when、模板行数、交互当前性与条件表达式均未求值。
3. **控件**：2,331 个上下文中，1,490 个有覆盖绑定，1,056 个有数据字段，567 个有直接事件，115 个有动态精灵源，1,187 个有静态精灵引用；类别重叠。显隐按自身恒关 101、祖先恒关 115、自身条件 489、默认 1,626 分类。默认不代表祖先或根当前打开。恒禁用 79；隐藏与禁用是两种不同状态。
4. **动作**：608 次直接事件字段中 604 次有候选、4 次待查；1,181 次声明内 step 目标均有同名候选，包括未追到的动作。无同名候选是检查线索，有候选仍需核 phase、source_widget、列表、条件、角色、参数、上下文与权威执行结果。676 个按钮/复选框中：显式隐藏或祖先关闭 62，剩余恒禁用 66，剩余有直接事件 525、待看 23。
5. **数据**：1,337 次字段引用中 770 次精确同名、18 次按注册表去两端空白及 ASCII 小写后有候选、496 次是动态来源、53 次待核。未验证本地化字典、行字段类型、可用性、组激活时序或值域；不能将本地化键按“无查询”判错。
6. **图形**：1,187 次静态引用的分类是路径可定位 1,161、图表 16、颜色条 10、仅在选源外 0。普通精灵子集共 2,036 条（选中 1,734、外部 302，含 GUI 内嵌定义）；全部 GFX 系有名块为 2,567 条（1,886 / 681），也含字体、嵌套动画、对象等，不等于可直接渲染的独立资源。两种口径不可相加。
7. **局限**：轻量分词，UTF-8 BOM 优先、失败按 Latin-1，非正式语法分析器。只识别脚本列出的控件、事件与数据字段；未覆盖未知标签、所有别名、缩放裁剪、重叠优先级、穿透、脚本生成控件、动态加载路径和着色器行为。图形只追查常见 textureFile/1/2，含部分 TGA→DDS 与 gfx 根回退；未核模型、动画、effect、所有辅助纹理、像素透明度或解码结果。对选源外内容不做功能必要性判断。

### 重点控件分层（`--list layers` / `--list focus`）

| 族 | 总 | 外 | 断 | 关 | 祖关 | 禁 | 事件? | 事件 | 列表源 | 按钮? | 数据 | 余 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `EventWindow` | 28 | — | — | — | — | — | — | 4 | — | 4 | 16 | 4 |
| `Event_Province_Window` | 7 | — | — | — | — | — | — | 1 | — | 1 | 4 | 1 |
| `buildings` | 14 | — | — | — | — | 10 | — | 1 | 2 | — | — | 1 |
| `combat` | 94 | — | — | 2 | — | — | — | 2 | 9 | — | 61 | 20 |
| `decisions` | 33 | — | — | 8 | — | — | — | 7 | 1 | 4 | 8 | 5 |
| `orders` | 115 | — | — | — | — | — | — | 53 | 4 | 3 | 30 | 25 |
| `orders-original` | 82 | 82 | — | — | — | — | — | — | — | — | — | — |
| `plans` | 49 | 47 | — | 2 | — | — | — | — | — | — | — | — |
| `province-rest` | 62 | — | 6 | 9 | 3 | 2 | — | 6 | 2 | — | 25 | 9 |
| `theatres` | 66 | — | 6 | 2 | — | — | — | 8 | 5 | 1 | 25 | 19 |
| `war-statistics` | 96 | — | — | — | — | — | — | 12 | 1 | 1 | 48 | 34 |
| `weather` | 7 | — | — | — | — | — | — | 1 | — | — | 6 | — |

- 每行按列从左向右互斥归类。外/断为选源外或未追到的**物理节点**；其余是已追到的**布局上下文**。关、祖关、禁为自身恒关、祖先恒关、自己或结构父级恒禁；不推演列表实例、动态条件及根窗口 when。事件? 是至少一项无同名候选，事件为都有；后续依次为有 dataSource、无直接事件的按钮、其他有数据字段、剩余。最后一类含框架、图形、静态文字、挂点，也可能有缺数据的容器。不是所有按钮都应能点。
- 战术 115 包括日期和替代行，不与 82 个基线相加。战斗按 combat.gui 计。战区 66 = 52 个原布局节点＋兵力 5＋需求 5＋未追到的独立 theatre_oob_entry 4；计划包含两个菜单入口。决议 33 = 列表与条目 5＋预览四变体 28。天气含省份条六项和地图模式按钮；地图 billboard 不在 GUI 分母。
- `--list mirrors` 仅证明 `P/gfx/interface/country_technology.gfx` 与 `I/country_technology.gfx` 的 SHA-256 相同（153 个有名块），不建议重复挂载。`--list overlaps` 对外部 1,056 个节点按最终完整路径和类型找已到达上下文：201 个单候选（外部科技 GUI 98/129、orders 70/82、unitpanel 33/145），855 个无匹配；没有对这些名称自动建边。科技 GUI 本身不是字节镜像，不能整类销账；战术仅另认可 12 个确定的滑块别名。
- 除战术外，先单列 `I/single_unitpanel.gui`（35 到达、106 未追到，含 sup_unit_status、sup_buttons_window、combat_entry 和子项模板）及选源外 `I/unitpanel.gui`（含重编及将领选择）。前者不是战斗详情窗，后者不是缺 145 个按钮；应逐根核对现用 military_multi、military_leader_picker 等替代布局，不按名称合并。设置、多人、编辑器和其他菜单的分支看全表，不因数量大而自动接入。

## P0 · 战术面板

### 入口与提交链

`I/orders.gui:2、127、297、946` 是本次对照基线而非实挂载荷。实际 `A/statistics/military_panel.dasset:6`（序 736）和 `air_orders_panel.dasset:6`（序 739）进入桌面；`A/session/desktop_view.dasset:52` 起分别要求世界、面板关闭、单位可用、战术打开、非部署及军种条件。参考 `OpenHOI3-main/src/Screens/COrdersWindow.cs:21、81、139–166、249–272、341–352、394、480` 区分列表选择、提示、同步、时段、区域与多选。海空标题均取 military.tactical.title；重定向时参考第 142 行保留初始标题，需单独核数据是否随目标重写。

|检查点|声明或实现证据|验收边界|
|---|---|---|
|普通右键、Ctrl 右键| `A/map/desktop_map.dasset:247` 单选 military.move、多选 military.group_order，Ctrl 两支 military.tactical.open；`Project-Dillen/lib/map/desktop/map_session.cpp:297、720` 保留按下时修饰键，桥接按 secondary_ctrl_action 分支。| `A/statistics/military_actions.dasset:55` 海军优先直移或转场，`group_orders.dasset:214` 有群组直提路径。普通海军右键不应弹盘；Ctrl 应开盘。需实测重定向、停止、非法目标、松键时序。|
|Shift 和区域| `A/statistics/air_orders_map.dasset:5` 起有 shift_primary_when、shift_secondary_when、region、circle、cone、连通与适用任务门槛；`A/map/desktop_map.dasset:252` 有重定向与距离、角度输入。|核 Shift 增删、切换形状、范围边界、单选/多选、退出清空。存在门控不等于所有任务都能编辑区域。|
|陆军| `group_orders.dasset:64、123、189、200` 打开、选行、刷新提交、`dillen.force.group::land_order`。同步勾选只在 tactical_move 显示；接受按钮检查目标、省份及可执行计数。|核三类选项、同步时间、批量一致性、取消不提交。|
|海军|同一 accept 经 commit 到 `military.service.issue`；`military_actions.dasset:115、133、141、148` 有批量、单体与运输分支。|姿态与优先级箭头、任务切换后的保留和条件必须实测。|
|空军| `air_orders_actions.dasset:125、129、137、145` 先刷新，按批量、立即路径或排程分派；`service_orders.dsource:67` 可转入 `dillen.force.missions::air_order`，`units/native/missions.txt:14` 为对应条目。|分别检查即时和排程、昼夜、连续、起止日期、形状、群组选项。入口存在不证明每项参数已消费。|
|两项舰载任务| `air_orders_queries.dasset:489、503、823、825` 的候选/投影与 `air_orders_actions.dasset:74、80` 的 carrier_protection、rebase_carrier 同键；`units/native/missions.dsource` 可查相应 kind。|不是两枚独立原生按钮。核动态行出现条件、目标身份、任务提交后状态和拒绝路径；不能由字符串出现断言权限正确。|

### 控件逐项对照（82 个物理节点）

陆军 11、海军 14、空军 54、共享条目 3；对应直接事件节点 3、6、26、1。军 = `A/statistics/military_panel.gui`，空 = `A/statistics/air_orders_panel.gui`。只将三个滑块下的 ds_ 前缀映射为 range_/angle_/width_，共 12 项；不做任意模糊配对。差异列仅比控件类型、直接 position/size 块与静态精灵键；“—”表示此列未检出差异或无直接字段，不代表等价、缺陷或不显示。多个拖动阶段相同动作合并；详情及条件见 `--list orders`。

| 原行 | 原生相对路径 | 目标:行 | 差异 | 直接事件或动作 | 数据源 |
| --- | --- | --- | --- | --- | --- |
| 2 | `land_unit_order` | 军:48 | — | — | — |
| 13 | `land_unit_order/background` | 军:51 | — | — | — |
| 22 | `land_unit_order/title` | 军:54 | — | — | `textsource=province.view.name` |
| 35 | `land_unit_order/orders_list` | 军:59 | — | — | `datasource=military.tactical.rows` |
| 47 | `land_unit_order/sync_checkbox` | 军:141 | — | `military.tactical.toggle_sync` | `framesource=military.tactical.sync_frame` |
| 56 | `land_unit_order/sync_title` | 军:146 | — | — | — |
| 68 | `land_unit_order/daytime_title` | 军:126 | — | — | `textsource=military.tactical.daytime_title tooltipsource=military.tactical.daytime_tip` |
| 79 | `land_unit_order/daytime_icon` | 军:131 | — | — | `framesource=military.tactical.daytime_frame tooltipsource=military.tactical.daytime_tip` |
| 86 | `land_unit_order/daytime_icondesc` | 军:136 | — | — | `textsource=military.tactical.daytime_name tooltipsource=military.tactical.daytime_tip` |
| 98 | `land_unit_order/cancel` | 军:151 | — | `military.tactical.cancel` | — |
| 109 | `land_unit_order/accept` | 军:155 | — | `military.tactical.accept` | — |
| 127 | `naval_unit_order` | 军:161 | — | — | — |
| 138 | `naval_unit_order/background` | 军:164 | — | — | — |
| 155 | `naval_unit_order/title` | 军:167 | — | — | `textsource=military.tactical.title` |
| 168 | `naval_unit_order/orders_list` | 军:170 | — | — | `datasource=military.tactical.rows` |
| 179 | `naval_unit_order/stance_label` | 军:174 | — | — | `tooltipsource=air.orders.stance_tip` |
| 191 | `naval_unit_order/stance_value` | 军:177 | — | — | `textsource=naval.orders.stance_text tooltipsource=air.orders.stance_tip` |
| 204 | `naval_unit_order/decrease_stance_button` | 军:181 | — | `naval.orders.decrease_stance` | `tooltipsource=air.orders.stance_tip` |
| 214 | `naval_unit_order/increase_stance_button` | 军:185 | — | `naval.orders.increase_stance` | `tooltipsource=air.orders.stance_tip` |
| 223 | `naval_unit_order/priority_label` | 军:189 | — | — | `tooltipsource=air.orders.priority_tip` |
| 235 | `naval_unit_order/priority_value` | 军:192 | — | — | `textsource=naval.orders.priority_text tooltipsource=air.orders.priority_tip` |
| 248 | `naval_unit_order/decrease_priority_button` | 军:196 | — | `naval.orders.decrease_priority` | — |
| 258 | `naval_unit_order/increase_priority_button` | 军:200 | — | `naval.orders.increase_priority` | — |
| 269 | `naval_unit_order/cancel` | 军:204 | — | `military.tactical.cancel` | — |
| 280 | `naval_unit_order/accept` | 军:208 | — | `military.tactical.accept` | `tooltipsource=naval.orders.accept_tip` |
| 297 | `air_unit_order` | 空:28 | — | — | — |
| 308 | `air_unit_order/background` | 空:31 | — | — | — |
| 317 | `air_unit_order/title` | 空:34 | — | — | `textsource=military.tactical.title` |
| 330 | `air_unit_order/orders_list` | 空:37 | — | — | `datasource=military.tactical.rows` |
| 341 | `air_unit_order/area_selection_title` | 空:41 | — | — | — |
| 353 | `air_unit_order/point_target_button` | 空:44 | — | `air.orders.point` | `framesource=air.orders.point_frame tooltipsource=air.orders.point_tip` |
| 359 | `air_unit_order/region_target_button` | 空:48 | — | `air.orders.region` | `framesource=air.orders.region_frame tooltipsource=air.orders.region_tip` |
| 365 | `air_unit_order/cone_target_button` | 空:52 | — | `air.orders.cone` | `framesource=air.orders.cone_frame tooltipsource=air.orders.cone_tip` |
| 371 | `air_unit_order/circle_target_button` | 空:56 | — | `air.orders.circle` | `framesource=air.orders.circle_frame tooltipsource=air.orders.circle_tip` |
| 377 | `air_unit_order/range_slider` | 空:67 | — | — | — |
| 394 | `air_unit_order/range_slider/ds_SliderButton` | 空:77 `range_SliderButton` | — | `air.orders.drag_range` | `dragvaluesource=air.orders.range` |
| 403 | `air_unit_order/range_slider/ds_TrackButton` | 空:71 `range_TrackButton` | — | `air.orders.track_range` | — |
| 413 | `air_unit_order/range_slider/ds_upButton` | 空:84 `range_upButton` | — | `air.orders.less_range` | — |
| 420 | `air_unit_order/range_slider/ds_downButton` | 空:88 `range_downButton` | — | `air.orders.more_range` | — |
| 428 | `air_unit_order/range_label` | 空:60 | — | — | — |
| 440 | `air_unit_order/range_value` | 空:63 | — | — | `textsource=air.orders.range_text` |
| 452 | `air_unit_order/angle_slider` | 空:100 | — | — | — |
| 469 | `air_unit_order/angle_slider/ds_SliderButton` | 空:110 `angle_SliderButton` | — | `air.orders.drag_angle` | `dragvaluesource=air.orders.angle` |
| 478 | `air_unit_order/angle_slider/ds_TrackButton` | 空:104 `angle_TrackButton` | — | `air.orders.track_angle` | — |
| 488 | `air_unit_order/angle_slider/ds_upButton` | 空:117 `angle_upButton` | — | `air.orders.less_angle` | — |
| 495 | `air_unit_order/angle_slider/ds_downButton` | 空:121 `angle_downButton` | — | `air.orders.more_angle` | — |
| 503 | `air_unit_order/angle_label` | 空:93 | — | — | — |
| 515 | `air_unit_order/angle_value` | 空:96 | — | — | `textsource=air.orders.angle_text` |
| 527 | `air_unit_order/width_slider` | 空:133 | — | — | — |
| 544 | `air_unit_order/width_slider/ds_SliderButton` | 空:143 `width_SliderButton` | — | `air.orders.drag_width` | `dragvaluesource=air.orders.width` |
| 553 | `air_unit_order/width_slider/ds_TrackButton` | 空:137 `width_TrackButton` | — | `air.orders.track_width` | — |
| 563 | `air_unit_order/width_slider/ds_upButton` | 空:150 `width_upButton` | — | `air.orders.less_width` | — |
| 570 | `air_unit_order/width_slider/ds_downButton` | 空:154 `width_downButton` | — | `air.orders.more_width` | — |
| 578 | `air_unit_order/width_label` | 空:126 | — | — | — |
| 590 | `air_unit_order/width_value` | 空:129 | — | — | `textsource=air.orders.width_text` |
| 602 | `air_unit_order/second_target` | 空:159 | — | — | — |
| 614 | `air_unit_order/stance_label` | 空:163 | — | — | `tooltipsource=air.orders.stance_tip` |
| 626 | `air_unit_order/stance_value` | 空:166 | — | — | `textsource=air.orders.stance_text tooltipsource=air.orders.stance_tip` |
| 639 | `air_unit_order/decrease_stance_button` | 空:170 | — | `air.orders.decrease_stance` | `tooltipsource=air.orders.stance_tip` |
| 649 | `air_unit_order/increase_stance_button` | 空:174 | — | `air.orders.increase_stance` | `tooltipsource=air.orders.stance_tip` |
| 658 | `air_unit_order/priority_label` | 空:178 | — | — | `tooltipsource=air.orders.priority_tip` |
| 670 | `air_unit_order/priority_value` | 空:181 | — | — | `textsource=air.orders.priority_text tooltipsource=air.orders.priority_tip` |
| 683 | `air_unit_order/decrease_priority_button` | 空:185 | — | `air.orders.decrease_priority` | — |
| 693 | `air_unit_order/increase_priority_button` | 空:189 | — | `air.orders.increase_priority` | — |
| 702 | `air_unit_order/day_checkbox` | 空:193 | — | `air.orders.day` | `framesource=air.orders.day_frame` |
| 711 | `air_unit_order/day_title` | 空:197 | — | — | — |
| 722 | `air_unit_order/night_checkbox` | 空:200 | — | `air.orders.night` | `framesource=air.orders.night_frame` |
| 731 | `air_unit_order/night_title` | 空:204 | — | — | — |
| 742 | `air_unit_order/both_checkbox` | 空:207 | — | `air.orders.both` | `framesource=air.orders.both_frame` |
| 751 | `air_unit_order/both_title` | 空:211 | — | — | — |
| 843 | `air_unit_order/from_label` | 空:214 | — | — | — |
| 855 | `air_unit_order/to_label` | 空:217 | — | — | — |
| 867 | `air_unit_order/continous_checkbox` | 空:220 | — | `air.orders.toggle_continuous` | `framesource=air.orders.continuous_frame tooltipsource=air.orders.continuous_tip` |
| 876 | `air_unit_order/continous_title` | 空:224 | — | — | — |
| 887 | `air_unit_order/daytime_title` | 空:227 | — | — | `textsource=military.tactical.daytime_title tooltipsource=air.orders.daytime_tip` |
| 898 | `air_unit_order/daytime_icon` | 空:231 | — | — | `framesource=air.orders.daytime_frame tooltipsource=air.orders.daytime_tip` |
| 905 | `air_unit_order/daytime_icondesc` | 空:235 | — | — | `textsource=air.orders.daytime_name tooltipsource=air.orders.daytime_tip` |
| 917 | `air_unit_order/cancel` | 空:239 | — | `air.orders.cancel` | — |
| 928 | `air_unit_order/accept` | 空:243 | — | `air.orders.accept` | `tooltipsource=air.orders.accept_tip` |
| 946 | `order_entry` | 军:214 | — | — | — |
| 954 | `order_entry/checkbox` | 军:216 | — | `military.tactical.choose` | `framesource=item.check_frame` |
| 963 | `order_entry/name` | 军:220 | — | — | `textsource=item.label tooltipsource=item.naval_order_tip` |

- v2.0 → v2.1：陆、海、空根由 294×388、294×490、374×608 回到 400×400；陆军列表由 220×140 回到 270×250，两个昼夜文本恢复 instantTextBoxType。空军三轨恢复原始 y=20 且不声明 size，三右端按钮 y=120；起止标签 y=440。合计 4＋1＋9＝14 个差异节点。原有动作、数据、日期模板与 12 个唯一子名保留。
- 这里比对的是声明，不是屏幕热区。`Project-Dillen/lib/presentation/gui/gui_interpreter.cpp:6387` 起按横向滚动条的父范围、边宽、部件名重排；不能把轨道的 y=20 或按钮的 y=120 直接当点击坐标。根默认不裁切子控件，`Project-Dillen/lib/desktop/desktop_gui.cpp:224` 自顶向下逐控件命中。超出 400 的子控件、空白区遮挡、日期组件与扩大后的列表、轨道真实贴图高度仍需动态复核。
- 三个 background 是按钮类型但未见直接事件，不据此添加动作。标题、标签、说明、图标、列表容器需按数据或子项理解。共享 order_entry 由陆海使用；空军另走 `air_order_entry/checkbox`（空:251）到 military.tactical.choose。额外日期部件不计入原生 82 项，空:261、317 有日期模板和重复绑定；陆军另见军内 datewidget。

## P0 · 战斗详情、活动大纲与完成记录

|层|Dillen 证据（本节文件默认在 `A/statistics/`）|规则核对与验收边界|
|---|---|---|
|入口与身份|`A/map/desktop_map.dasset:89、95、96` 的徽标与 `A/diplomacy/outliner_actions.dasset:98、103、129–134` 的列表都按真实战斗 ID 选择。`battle_selection.dasset:5` 用 military.battle.selected 从 military.battles 解析 military.fight；`A/session/desktop_view.dasset:55、143–147` 要求世界、无面板、无选军、省窗及部署关闭、fight/view 可用。|`OpenHOI3-main/src/Screens/CCombatWindow.cs:205` 核存续和参战。`battle_scores.dasset:14–32、329–337` 分活动陆战与 sea_air_active，区分 engaged 和 bombing，要求攻击关系；轰炸可无守方编队。地图活动徽标仍按陆战路径验；其他域走大纲，不能用完成记录打开详情。|
|模板和侧栏|`battle_panel.gui:45–105` 从 left_pos、right_pos 挂陆、海、空；陆战四列 committed/reserves → division_option；海战 positioning 与 parts → ship_l_option / ship_r_option；空战 air_rows → wing_option；背景按 view.domain 切换。`battle_detail.dasset:30、87、231、245`。|`CCombatWindow.cs:98、120、155–160、231`。88/88 物理可达，展开 94 上下文；仅 `I/combat.gui:327、335` 两挂点自身恒关，非漏显。核切域清空、同一单位多战的行身份、列裁剪、舰船方向精灵与定位提示。|
|主动权、战术与修正|`battle_panel.gui:46、98、103、106、122`、`battle_text.dasset:11–15`、`battle_detail.dasset:261`；`military.battle.modifiers` → combat_modifier，按可解析图标显示并给提示，12 项 BM 键可定位；陆战双方 skill 作严格比较，战术反制另算。|`CCombatSideView.cs:81–84` 与 `CCombatWindow.cs:239–250`。只关闭“恒关、无列表源”；不能从图标键或将领名推断所有修正、主动权值与参考逐轮等价。|
|退却而非关闭|`battle_panel.gui:105` → `battle_actions.dasset:13–16`，requires_current，actor=player，subject=military.fight，`military.battle.view.can_retreat` 与 `battle_retreat.dsource` 的权威门控配套。海战须 hours > 3，空中分支见 450–473。|`CCombatWindow.cs:133–140、234–236`。核所属方、状态、有效路线及竞态。`units/native/sea_air_combat.dsource` 的 retreat_air 接受后还要求 moving、withdrawing=yes、非空 route 才能按阶段结束；不能把隐藏、close 或已发送请求算作成功。|
|轰炸对象与栏位|`units/native/sea_air_combat.dsource:4112–4145` 建立 phase=bombing、attacker、field、defender_owner、frame.order，而非必有 member。`A/diplomacy/outliner_queries.dasset:53–104、105–169、229–243` 的同一 sea_air 查询对 engaged 保留 2/3 栏和成员计数；对 land_bombing、naval_bombing、ground_bombing 用进攻或防守编队的所属国、或真实 defender_owner，按有无己方进攻关系落 8/9。须有进攻关系与正 source_id；按战斗发一行，不按单位展开，空组不出标题。|`OpenHOI3-main/lib/OpenHOI3.Interface/Screens/EOutlinerSection.cs:16–17`、`COutlinerContents.cs:72–74`、`COutlinerText.cs:29–30、45–46、113`。我方 OL_WE_BOMB、受袭 OL_BOMB_ON_US；不补假双方数量。原参考有独立开关名，当前 `A/diplomacy/outliner.gui:38–40、81–82、140–147` 无两枚单独开关，**共用 aircombat_frame=2**。无守方编队按受袭归属显示是与游戏现有详情资格对齐的扩展；核无数量时 battle_info 不串旧值。|
|产出与存量|`battle_detail.dasset:145、170、206、231` 组装 structures/stores/output/air_rows。strategic_bombing 取建筑实级与有效值、正基准产出；logistical_strike 区分本省 amounts 与 pool_country 的国家库存。`battle_text.dasset:16–20` 按千分值展示。|对照 `CAirCombatText.cs`、`CBombingOrders.cs:192–218`。produce 与 pool 不是同一资源；用实际有值行核帧、文本和上下限。没有命中不等于必然损坏；不可借空战行伪造资源。|
|地图记录|`A/map/map_modes.dasset:446–489、553、563、573` 只取 completed、完成时间在 [now − 7 × units_per_day, now] 内的适用域，按控制、双方归属及主体条件分别聚合；三图见下表。|`OpenHOI3-main/lib/OpenHOI3.Interface/Map/CAirMapIcons.cs:17–21`、`src/Map/CAirMapLayer.cs:185–195`。两方向图形已有输出；测试同省叠放、控制权变化、恰满七天与下一时刻、未参与国。不是新点击入口。|

**独立静态验证**：用核查脚本的解析树，按 `Project-Dillen/lib/interaction/gui_query_publisher.cpp:1303–1314` 的 typedFields（含原行 value）在内存解释 outliner.sea_air → outliner.rows 用到的表达式子集；重复 relation.types 从原行读取。6 域（含未知）× 3 阶段 × 3 玩家身份 × 2 空战开关 × 2 海战开关 × 2 进攻关系有无 × 4 防守来源（owner、编队、两者、均无）= **1,728 组合**，核行数、栏位、标识、省份、标题与计数字段有无。另复核战斗行算式夹具及 2,048 个正行键不冲突样本。仅为手写内存模型，未执行语义编译器、跨帧缓存、真实世界或 GUI；不覆盖全部错误值和 ID 空间。

## 战略相关入口分账

### P0 · 战区与前线

- 参考 `OpenHOI3-main/src/Screens/CTheatreView.cs:48–60、147–169、192–201`。实际 `A/session/desktop_controls.gui:40` → desktop.theatre，`desktop_view.dasset:66、300–314` → country_theatres 及查询组。`A/session/desktop_panel_lists.gui:349–359` 的 my_theatres、allied_theatres → theatre_entry；selected_theatre 的 country_icon 显示旗帜与提示，参考第 150 行只设国家，不能算缺动作。两个 topcolor 节点未追到，另有 `I/theatre_ledger_controls.gui:25` 旧 theatre_oob_entry 4 节点未追到；不是这两张列表的实际模板。
- **可关“整栏无数据”**：原 forces 恒关，改用 theatre.force_summary → theatre_force_cell 与 forces_label 提示；`A/statistics/theatre_bindings.gui:35–58` 有三类姿态、空需求文本、非空 theatre.need_summary → theatre_need_cell、目标、行动、areas → area_entry。自有可聚焦总部才选中，盟方定位只关闭窗口，见 `theatre_actions.dasset:18–33`，与参考一致。需查折行、缺计数图、切换对象后的残留。
- **前线请求已分开，待验收回写**：`theatre_bindings.gui:71–79` 的 forces_needs 读 item.front_needs，build 看本行 evaluated 后的 can_build、need_count 和己方总部。`theatre_actions.dasset:58–70` 以 list=theatre.fronts、row=item 调 `theatre.front_orders.request`，总部在 75–83 取 `theatre.build_request`；`theatre_build.dasset:75–95` 按 sector > 0 和 row_key=sector 投影前线，`theatre_plan.dasset:214、394–395` 从 sectors 和 requirements 取行。与 `OpenHOI3-main/src/Screens/CAreaEntry.cs:63–85` 分前线预览的方向一致。仍须核请求内省份、换行后的身份、两条队列增量是否正确。
- `theatre_actions.dasset:51` 把预览写到 theatre.front_previews，不是更改总部命令。`CAreaEntry.cs:63–85` 同样按总部显示 current_odds，本地切换姿态并刷新需求。odds_with_reinforcements 恒关，当前参考未找到其同名消费，不能推断应填第二套数值。

### P1 · 计划编辑、战略效果与战争统计

|入口|核查结论|规则依据及下一步|
|---|---|---|
|计划编辑器| `I/menubar.gui:1030、1039` 的 menubar_plans_toggle/open 在 `A/map/map_menubar.gui:39、40` 恒关。`I/battleplansinterface.gui` 未选源，battleplans_window 38、battleplan_tool_option_entry 1、battleplan_entry 8。新 GFX 31 项仅两名被上述静态关闭入口引用。| `OpenHOI3-main/src/Screens/CBattlePlanWindow.cs:81–94、101–125` 需要 listbox_plans、当前/历史/已存三组动作、tools、options_window、text_prompt_window 和编辑状态。先确认原生编辑对象、工具、地图输入、可见与保存权限。不能把计划菜单接到战区或战术命令。|
|战略效果|没有从扫描的原生 GUI 定位 modifier_window / modifier_list；`I/modifier_interface.gfx` 6 个精灵在选源外。| `OpenHOI3-main/lib/OpenHOI3.Interface/Screens/CStrategicEffectsText.cs:21`、`src/Screens/CStrategicEffectsView.cs:41、47、99` 以触发修正为对象。先确认原始布局是否另供，不能擅造窗口或拿政策修正、战略资源表替代。|
|战略战争统计| `A/session/desktop_controls.gui:42`、`desktop_view.dasset:68` → swm_window；`I/stratwarfaremanager.gui` 96/96 结构到达，12 个直接事件上下文，无恒关、恒禁；bg 为背景。选中国家、三个标签、时间段、图表与关闭见 `I/war_statistics_controls.gui:12–76`。| `OpenHOI3-main/src/Screens/CWarfareView.cs:16、64–94`。18 次大写 tooltipSource（含顶栏 1）对应 `A/statistics/statistics_tooltip_text.dasset:5–22` 小写 name。`Project-Dillen/lib/presentation/gui/gui_data.cpp:42、231、318、391` 注册/读取均规范化，故撤销名称漏接警报；未验证本地化值、时间序列、敌方集合和筛选结果。|
|外交决议|外交面板下的 decisions_listbox，不是上述三个窗口。|见下一节；必须分开核资格、预览、提示和提交。|

## P0 · 事件和决议

### 实际入口、变体与缺口

- `I/eventwindow.gui` 序 222，`P/events/assets/event_binding.gui` 序 320。原文件 28 个物理节点；temp_chi、temp_chc、temp_jap、temp_normal 四变体及 DecisionPreview 的 layoutFrom 副本合计 56 个上下文。这里追踪的是可能路径，不是四个同时打开的事件窗。
- `A/session/desktop_view.dasset:81–83` 要求世界且 event.open 并按 event.window 分开国家和省份，DecisionPreview 另要求外交面板及 decisions.preview.open。`P/events/assets/event_binding.gui:22–35`（国家）和 `A/interactions/display/event_windows.dsource:2–21`（省份），两个事件窗标题、副标题、描述取 event.rendered_title/subtitle/desc（localized=no），图片取 event.image。文本替换见 `A/interactions/event_text.dasset:16、26、36`，不是直接显示旧字段。
- **国家**：`P/events/assets/event_binding.gui:27` 的 EventOptionButton / event_option_offset → event_options / event.options，item.fields.name 本地化，后加 item.effect_tip。`A/interactions/events.dasset:5–13` 主体 dillen.country。**省份**：`I/event_province_window.gui:2、71、86` 的 Event_Province_Window / EventPOptionButton / event_province_option_offset，标题等三项、图片、背景及选项的 7 个物理节点均追到；覆盖文件第 9 行起以 event_province_options / event.province_options、item.label、item.effect_tip 重复选项。`A/interactions/province_events.dasset:5–16` 用 dillen.map.region、action_province、action_recipient 和 incoming owns_region；不能把不同主体合并。
- 两条链共用 event.interactive 和 event.choose。`--list choices` 按 **窗口＋重复列表名＋数据源＋动作名** 查候选，各变体各一条。`Project-Dillen/lib/interaction/native_interaction_panel.cpp:551、723、775、790–791` 有窗口发布、交互门、点击窗口/列表校验与主体类型筛选；仍需验证真实收件者、当前选项、队列及状态变化。`OpenHOI3-main/lib/OpenHOI3.Interface/Events/CEventWindowLayout.cs:33–50` 以运行时 scope.Province 是否为正切窗，而不是按事件文件标签；**国家主体附省份上下文**不能仅由静态类型断言等价。
- **位置差异**：参考 `CEventWindowLayout.cs:58`、`OpenHOI3-main/src/Screens/CEventWindowView.cs:142`，零起算第 i 项 y = H − (n + 1 − i) × dy。省份 H=700、原生锚 (378,45)，`native_interaction_panel.cpp:752–755` 的末偏移 565、步长 45 结合 `Project-Dillen/lib/presentation/gui/gui_interpreter.cpp:6611`、`Project-Dillen/lib/presentation/gui/gui_runtime.cpp:1051–1056` 得末项 y=610，与参考吻合。国家窗仅 stepPosition，按 `gui_interpreter.cpp:5744–5760、6637、6879` 从模板 y 向下步进；四变体首项 y=609/602/602/286，H=680/680/680/368、dy=30，非条数自适应。这是布局路径推算，不证明具体变体已打开。单项参考 y=620/620/620/308；四项时应先验最后一项是否被裁切或需滚动。国家 0/1/2/3/4 选项声明数分别为 1/599/90/4/1；省份 1/2 项 35/539。取 `events/Soviet.txt:126`（2104，4 项）、`events/AnschlussOfAustria.txt:5`（1101，3 项）、`events/SF_Itaily_event.txt:51`（203117，0 项）作边界，不能由原始数量推断最终可见行数。
- **决议显示与执行（2026-12-29）**：正式选源从 `A/bindings/diplomacy/assets/decision_panel.gui`、`A/interactions/decision_entry_visibility.gui:6` 到 `diplomatic_decision_entry`。`A/interactions/decisions.dasset` 以 `potential` 决定行是否存在；同一外交页随权威快照重新筛选、重算 `allow`，保持可执行项逆序在前，不再使用 `disable_only`。名称和信息图标可查看已显示的不可执行项，`select_button` 只接受 `item.eligible`。`A/interactions/interaction_actions.dasset` 分发提交，`A/interactions/decision_layouts.dsource` 的 `commit_predicate` 同时复核两式；历史上已采用的决议按日期复用原 `effect`，不走按钮。旧 `P/decisions/assets/decision_binding.gui` 不在正式会话选源中。
- 预览明确隐藏 Subtitle、event_images，合计 8 个恒关变体上下文；重复按钮取 decisions.preview.controls 并走 player.decisions.dismiss，不应把它算作事件选择。需要实测列表刷新、新出现决议、已提交条目、重复点击及关闭后焦点回落。

### 选项与决议提示：有入口，不等于描述完整

`OpenHOI3-main/src/Screens/CDiplomacyView.cs:100、816`、`CDecisionEntry.cs:40、52–60、80–88` 区分列表刷新、资格、条件与效果；`CEventWindowView.cs:105–113、154、175` 另有即时效果与作用域。当前 `A/interactions/display/event_windows.dsource:25–26` 为 info_icon、select_button 取 item.allow_tip、item.effect_tip。`A/interactions/decisions.dasset:15、56` 的 outline 按 allow、effect 分根；`decision_text.dasset:4–18` 消费 projected.allow/effects。事件 `events.dasset:33`、`province_events.dasset:67` 的 effects 由 `event_text.dasset:48、60` 用 template_source 消费。轻量解析成功的事件未见顶层 immediate 块。

**下表为原文修正前的历史结果，不作为当前计数。脚本版本局限**：脚本 v2.2 的 `--list tips` 只识别旧 row_field/row_number/row_flag，因此国家/省份/决议 allow/effect 的非空首键组各 707/1,094/193/255 全报 none，**不能解释成提示全部缺失**。下表是本次独立内存复核，不是脚本原输出：

|可解析块|outline 键数|全部直接首键有候选|部分|无直接匹配|空|未直接匹配举例（块数）|
|---|---:|---:|---:|---:|---:|---|
|国家 option 795|51|157|268|282|88|set_country_flag 187、option_id 96|
|省份 option 1,113|9|1,014|76|4|19|set_province_flag 37、clr_province_flag 21|
|决议 allow 221|34|99|56|38|28|国家作用域 chi 21、ger 14|
|决议 effect 255|51|2|191|62|0|set_country_flag 197、set_global_flag 58|

复核法：每个 tips 行取 matched 与 review 的并集，按窗口和根选上述 outline；取其 `line = { key = … }` 的不同键，小写后做直接集合比较。无首键计空，非空按交集是否等于全体、部分或零分类。option 排除 name、ai_chance、trigger。`Project-Dillen/lib/interaction/native_interaction_panel.cpp:157–211、304–336` 还处理作用域、编号键、组和反向等；国家标签不是必缺文案，匹配首键也不证明子项、目标、参数、本地化或执行完整。不应自动给旗标或元数据造提示。

### 图片键与内容诊断

`assembly/game.dsession:169` 起对 events、decisions 使用递归 txt 来源。此处是按其**物理目录**补查，不模拟原生文本导入器的容错、覆盖或内容可达性。

|分组|扫描结果|解释|
|---|---|---|
|事件|105 文件；747 个 country_event、574 个 province_event。|按顶层声明计，不去重 ID、不做资格判断。|
|事件图|1,321 条中 571 次 picture 精确匹配选源精灵且路径可定位；373 次没有非空 picture；377 次未命中，涉及 162 种不同键。|377 次中 28 次有同名散图候选，349 次在所查目录也未命中。不是 377 个损坏资源。|
|决议|62 文件；在 diplomatic_decisions 下识别 284 个子块。|不等于当前国家可见条目数。|

**按实际候选顺序再查**：`A/interactions/event_resources.dasset:4–7` 先同叶名 TGA、再 DDS、再 sprite；`Project-Dillen/lib/interaction/gui_resource_publisher.cpp:133` 校验叶名并取第一个可解析元数据。`--list event_images` 在本机按上述顺序查文件与已选精灵，不能证明正式目录、资源元数据、解码和跨平台大小写。与前表按精灵直接比对是两个角度，不可相加。

|主体标签|TGA 候选|DDS 候选|仅精灵候选|未给图|有键无候选|
|---|---:|---:|---:|---:|---:|
|国家|6|185|0|208|348|
|省份|388|20|0|165|1|
|合计|394|205|0|373|349|

349 次共 140 种键，省份仅 `events/SF_super_event.txt:182` 的 conque_China_superevent。下方 162 键仍按原始精灵口径保留。参考 `CEventWindowLayout.cs:48–56`、`CEventWindowView.cs:112–124` 无图回退不同。原 GUI 基础精灵为 `I/eventwindow.gui:24` GFX_event_no_image 与 `I/event_province_window.gui:24` GFX_prov_event_no_image，`I/eu3dialog.gfx:127、135` 均有 DDS。`gui_interpreter.cpp:6127` 仅在动态值非空时覆盖；仍需交叉验证上一张图清除与回退，而不是给每个键造默认映射。

`P/events/assets/event_pictures.gfx` 有 248 个精灵，含 dillen_event_no_image，不能仅凭其存在就推定未匹配图自动回退。例如 `events/BattleLost.txt:611` 的 rotterdam 找到 Rotterdam.tga，`:1327` 的 Elalamein2 找到 ElAlamein2.tga；`events/SF_Allice_anti_Asix_1937.txt:1` 的 EFU 未找到同目录候选。散图只按 `P/gfx/pictures/events` 直下文件 stem 忽略大小写比对，后缀限 DDS/TGA/PNG/BMP/JPG，未验证内容、目录外资源和动态回退。应优先核实原生读取/别名及真实回退，不造图，不自动重命名。

<details>
<summary>162 个未命中精灵键（按声明出现次数，保留大小写）</summary>

`china_surrendered`×50、`CHI_flag`×30、`CHI_Flag`×28、`CHC_flag`×15、`JAP_Flag`×11、`JAP_flag`×8、`Event1100101`×6、`Event3000083`×6、`CHC_Flag`×5、`EFU`×5、`Event3000`×5、`jirecha_army`×5、`SIK_flag`×5、`SLHJ`×5、`CXB_Flag`×4、`DFZX`×4、`SPA`×4、`vcty`×4、`ZZFA`×4、`Event1000149`×3、`Event1000152`×3、`Event3000089`×3、`CCCPD`×2、`CHI_Event_1000065`×2、`China_Event_1000020`×2、`chongqing_n`×2、`civil_china_war`×2、`Elalamein2`×2、`Event1000024`×2、`Event19362`×2、`international_help1`×2、`japnorth_China6`×2、`Kanglian_4`×2、`Komingtang_uprise_picture1`×2、`Korean_Conflict1picture`×2、`ManChu_developP9`×2、`news_paper`×2、`news_picture9`×2、`PRC_Flag`×2、`ROC_Flag`×2、`rotterdam`×2、`SF_CommunistChina_Army2`×2、`SF_CommunistChina_Army4`×2、`SF_HundredRegiments1`×2、`VCTO`×2、`zhongtiaoshan`×2、`_flag`×1、`CH_flag`×1、`CH_Flag`×1、`CHC_Event_2000075`×1、`chi_gov_revolution10picture`×1、`chuanjun`×1、`Clique_army_arrange_option1`×1、`conque_China_superevent`×1、`CXM_flag`×1、`dianjun`×1、`EF`×1、`Event1000026`×1、`Event1000027`×1、`Event1000082`×1、`Event1000084`×1、`Event10000842`×1、`Event1000087`×1、`Event1000140`×1、`Event1000141`×1、`Event1000155`×1、`Event1000164`×1、`Event1100081`×1、`Event110010`×1、`Event129`×1、`Event19361`×1、`Event193610`×1、`Event193611`×1、`Event193614`×1、`Event19363`×1、`Event19364`×1、`Event19365`×1、`Event19367`×1、`Event19368`×1、`Event19369`×1、`ICP`×1、`international_help2`×1、`international_help3`×1、`international_help4`×1、`international_help5`×1、`Japan_Preparing_1`×1、`Japan_Preparing_3`×1、`Japan_Preparing_4`×1、`japnorth_China1`×1、`japnorth_China10`×1、`japnorth_China11`×1、`japnorth_China12`×1、`japnorth_China13`×1、`japnorth_China14`×1、`japnorth_China2`×1、`japnorth_China3`×1、`japnorth_China4`×1、`japnorth_China5`×1、`japnorth_China8`×1、`japnorth_China9`×1、`JH`×1、`jiangyin`×1、`jizhong_army`×1、`Kanglian_1`×1、`Kanglian_2`×1、`komingtang_destory_anti1`×1、`komingtang_destory_anti2`×1、`komingtang_destory_anti3`×1、`komingtang_destory_anti4`×1、`komingtang_destory_anti5`×1、`komingtang_destory_anti6`×1、`komingtang_destory_anti7`×1、`komingtang_destory_anti8`×1、`komingtang_destory_anti9`×1、`Korean_Conflict2picture`×1、`Korean_Conflict3picture`×1、`Korean_Conflict4picture`×1、`Korean_Conflict5picture`×1、`Korean_Conflict6picture`×1、`ManChu_developP10`×1、`ManChu_developP11`×1、`ManChu_developP12`×1、`ManChu_developP3`×1、`ManChu_developP4`×1、`ManChu_developP5`×1、`ManChu_developP6`×1、`ManChu_developP8`×1、`ManZhou_developP1`×1、`ManZhou_developP2`×1、`ManZhou_developP7`×1、`MIC`×1、`news_picture0`×1、`news_picture1`×1、`news_picture10`×1、`news_picture2`×1、`news_picture3`×1、`news_picture4`×1、`news_picture5`×1、`news_picture6`×1、`news_picture7`×1、`news_picture8`×1、`NRA_Flag`×1、`pinghan`×1、`SF_CommunistChina_Army1`×1、`SF_CommunistChina_Army10`×1、`SF_CommunistChina_Army11`×1、`SF_CommunistChina_Army12`×1、`SF_CommunistChina_Army13`×1、`SF_CommunistChina_Army14`×1、`SF_CommunistChina_Army3`×1、`SF_CommunistChina_Army5`×1、`SF_CommunistChina_Army6`×1、`SF_CommunistChina_Army7`×1、`SF_CommunistChina_Army8`×1、`SF_CommunistChina_Army9`×1、`SF_HundredRegiments2`×1、`songhu`×1、`songhukuibai`×1、`SOV_flag`×1、`taierzhuang`×1、`YB`×1、`YJ`×1

</details>

2026-12-29 复跑 `python -B -X utf8 Project-Dillen/debug/native_gui_coverage.py --list pictures --match '^parse-review|^other-top'`：原来 7 处解析失败和 11 处非常规顶层已消除。此命令只检查结构，不代替资源加载和决议条件查询。

## P0 · 省份、建筑与天气

### 省份建筑行

`A/session/desktop_view.dasset:56、165` 的省份窗与查询组门控不同；不能只看是否选中省份。`I/province_interface.gui` 有 82 个节点，其中 76 个结构到达、6 个未追到。`A/province/province_display.gui:40`、`A/bindings/province/assets/province_bindings.gui:44` 绑定 building_member，`I/province_interface.gui:580` 的 building_icon 分别经左右列表动作 `A/province/province_actions.dasset:27、44`。

列说明：定义 = `common/buildings.txt`，行声明 = `A/province/province_buildings.dasset`，路由/动作 = `A/province/province_actions.dasset` 的 case 与 action，站点命令 = `A/production/production_site_commands.txt`，GFX = `I/province_interface.gfx`。脚本按定义序列中点切列，跳过 show_for_province=no，检查 sprite 键、列与顺序、同列路由、program 名和 site_order ID；参考 `OpenHOI3-main/src/Screens/CProvinceView.cs:313` 和 `OpenHOI3-main/lib/OpenHOI3.Interface/Screens/CProvinceBuildingRows.cs`。这里不验证实际价格、权限、排队完成或部署命中。

| 建筑 | 定义行 | 列/序 | 行声明 | 路由/动作 | 站点命令 | GFX 行 | DDS（36×24） |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `air_base` | 12 | 左/0 | 13 | 37/61 | 1 | 231 | `prov_build_airfield.dds` |
| `naval_base` | 25 | 左/1 | 14 | 38/64 | 8 | 249 | `prov_build_navalbase.dds` |
| `coastal_fort` | 39 | 左/2 | 15 | 39/67 | 15 | 237 | `prov_build_coastfort.dds` |
| `land_fort` | 54 | 左/3 | 16 | 40/70 | 22 | 243 | `prov_build_landfort.dds` |
| `anti_air` | 67 | 左/4 | 17 | 41/73 | 29 | 225 | `prov_build_aa.dds` |
| `radar_station` | 84 | 右/5 | 18 | 54/76 | 36 | 261 | `prov_build_radar.dds` |
| `nuclear_reactor` | 111 | 右/6 | 19 | 55/79 | 43 | 255 | `prov_build_nuclear.dds` |
| `rocket_test` | 123 | 右/7 | 20 | 56/82 | 50 | 267 | `prov_build_rocket.dds` |
| `industry` | 135 | 右/8 | 21 | 57/85 | 57 | 219 | `prov_build_factory.dds` |
| `infra` | 148 | 右/9 | 22 | 58/88 | 64 | 273 | `prov_build_infra.dds` |

- 10 条均匹配预期布局，DDS 头都是 36×24。地下网络 `common/buildings.txt:96、107` 明确 show_for_province=no，未计入十行；industry、infra 可在面板出现但 onmap=no。不是地图缺两图。
- 省份网络 spawn_partisan、spawn_underground 在 `A/bindings/province/assets/province_bindings.gui:13、14` 禁用；`A/province/province_display.gui:18` 起恒关隐蔽行动与协作相关控件。allied_coop_item 的 4 节点、cov_ops_mission_entry 的 2 节点未追到。同文件系 `province_bindings.gui:15` 的 underground_mission 已有帧、提示、左右键 next/previous 和权限条件，不是两枚 spawn 的替代。参考 `OpenHOI3-main/src/Screens/CProvinceView.cs:111–129、373–389、404–427、464、519、539`，需按选区、玩家权限与目标名单分别核查；不能只改 visibleWhen。

### 地图图形（独立于普通 sprite）

`I/mapitems.gfx` 序 261。表中建筑源行来自 `common/buildings.txt` 的 onmap=yes，名称取 `A/map/map_province_buildings.dasset:6`，类型取 `A/map/desktop_map.dasset` 的 badge_type；天气源行是 `A/map/weather_layers.dasset:111` 的图形名单块。按选源 GFX 的**类型与名称**查找，25 项各有唯一候选，不依据同名普通 sprite。空图/海图分别是 `A/map/desktop_map.dasset:26、28` → `A/map/map_modes.dasset` 的 5/5 个显式 graphic 字段；未写 graphic_type 时走 badge_type，见 `Project-Dillen/lib/map/native/dillen_map_bridge.cpp:968、1025、1427`。只查已声明的输出和可直接关联的枚举，不是对参考图形全集求差。帧省略表示未显式填写 noOfFrames。

| 对象名 | 来源:行 | GFX 行 | scale | 帧声明 | DDS 头 | 贴图（相对 gfx/mapitems） |
| --- | --- | --- | --- | --- | --- | --- |
| `building_air_base` | 建筑:12 | 162 | 2.5 | 2 | 512x256 | `building_airbase.dds` |
| `building_naval_base` | 建筑:25 | 236 | 2.5 | 2 | 512x256 | `building_navalbase.dds` |
| `building_coastal_fort` | 建筑:39 | 176 | 2.5 | 省略 | 64x64 | `building_coastfort.dds` |
| `building_land_fort` | 建筑:54 | 230 | 2.5 | 省略 | 64x64 | `building_landfort.dds` |
| `building_anti_air` | 建筑:67 | 143 | 2.5 | 省略 | 64x64 | `building_aa.dds` |
| `building_radar_station` | 建筑:84 | 256 | 2.5 | 省略 | 64x64 | `building_radar.dds` |
| `building_underground` | 建筑:96 | 149 | 2.5 | 7 | 448x64 | `building_underground.dds` |
| `building_nuclear_reactor` | 建筑:111 | 250 | 2.5 | 省略 | 64x64 | `building_nuclear.dds` |
| `building_rocket_test` | 建筑:123 | 262 | 2.5 | 省略 | 256x256 | `building_rocket.dds` |
| `weather_partialcloud_simple` | 天气:111 | 408 | 2.5 | 省略 | 64x64 | `weather/simple_partcloud.dds` |
| `weather_cloud_simple` | 天气:111 | 434 | 2.5 | 省略 | 64x64 | `weather/simple_fullcloud.dds` |
| `weather_rain_simple` | 天气:111 | 355 | 2.5 | 省略 | 64x64 | `weather/simple_raincloud.dds` |
| `weather_thunderstorm_simple` | 天气:111 | 382 | 2.5 | 省略 | 64x64 | `weather/simple_stormcloud.dds` |
| `weather_snow_simple` | 天气:111 | 309 | 2.5 | 省略 | 64x64 | `weather/simple_snowing.dds` |
| `weather_snow_storm_simple` | 天气:111 | 332 | 2.5 | 省略 | 64x64 | `weather/simple_snowstorm.dds` |
| `large_air_base` | 空图:498 | 169 | 2.5 | 2 | 512x256 | `building_airbase.dds` |
| `large_anti_air` | 空图:532 | 156 | 2.5 | 省略 | 64x64 | `building_aa.dds` |
| `air_bombed_us_icon` | 空图:553 | 218 | 3.5 | 省略 | 64x64 | `mapevent_bombed_us.dds` |
| `air_bombed_them_icon` | 空图:563 | 224 | 3.5 | 省略 | 64x64 | `mapevent_bombed_them.dds` |
| `air_battle_icon` | 空图:573 | 212 | 3.5 | 省略 | 64x64 | `mapevent_airbattle.dds` |
| `large_naval_base` | 海图:659 | 243 | 2.5 | 2 | 512x256 | `building_navalbase.dds` |
| `naval_raider_attacked_icon` | 海图:687 | 206 | 3.5 | 省略 | 64x64 | `mapevent_raiderbattle_them.dds` |
| `naval_raider_defended_icon` | 海图:759 | 200 | 3.5 | 省略 | 64x64 | `mapevent_raiderbattle_us.dds` |
| `naval_convoy_raided_icon` | 海图:867 | 194 | 3.5 | 省略 | 64x64 | `mapevent_convoyattacked_us.dds` |
| `naval_convoy_sunk_icon` | 海图:894 | 188 | 3.5 | 省略 | 64x64 | `mapevent_convoyattacked_them.dds` |

- 建筑：`map.building_inventory`（行 19）只读建筑、地理及图形输入；`map.province_icons`（45）按静态定义分组；`map.building_occupancy`（75）只遍历已有机场/港口组的站点，以所在地入边查驻留，排除被搭载者，空中单位还须位置等于基地、舰队须在非海区。不是每次单位移动重建全省清单，也不是每次变化严格只处理一个站点。依赖失效仍可能重查两个站点子集。
- `map.building_frames`（153）叠加 map.vision 与驻留，等级 2 才显示细节；`A/map/map_vision.dasset:93` 有 observation 等级门槛。`Project-Dillen/lib/desktop/desktop_map_projection.cpp:355` 对独立帧查询建索引；图形名和 dense ID 用于平均 O(1) 查帧，不能把整批刷新说成 O(1)。`Project-Dillen/lib/interaction/gui_query_publisher.cpp:1244` 缓存命中仍按原消耗计预算，验收需区分 cacheHit、evaluated、依赖溢出和实际耗时。
- 参考 `OpenHOI3-main/lib/OpenHOI3.Interface/Map/CMapBuildings.cs:85、91、132` 要求等级、情报、停驻和锚点；当前 9 个上图定义均声明 visibility=yes。未证明将来 visibility=no 的附加定义有等价门控。无定位条目时应核实原生标签点回退。**锚点预解析、编译缓存、架构检查由集成方另行处理**，此表不据声明保证锚点可用。

### 建筑轮选 · v2.3 复核

参考 `OpenHOI3-main/src/Map/CBuildingIcons.cs:28、149`（圆形命中、后画优先），`CAirMapLayer.cs:256`、`CMapView.cs:1686、1691、1699`（大机场、单位标记、普通建筑），`OpenHOI3-main/lib/OpenHOI3.Interface/Map/CMapBuildings.cs:150、177`（机场按所属基地、港口按驻留，按 ID 轮选）。

|命中图形|玩家专语来源|约束|
|---|---|---|
|building_air_base| `A/map/map_province_buildings.dasset:134、180` 的 map.building_air_homes，行键 id、source_id 为基地|从 player 对应国家出发，仅 air、无 carried_by、恰一条 base；不按当前位置截掉外出单位。|
|building_naval_base| `A/statistics/military_counter_views.dasset:5` 的 military.counter_markers，原始投影 `military_counters.dasset:286`，取 base_source_id|来源是玩家名册；`military_counters.dasset:35、46` 起排除搭载，navy 只在非海区用当前所在地，未用归属基地代替驻港。|
|large_air_base|同机场，设置 icon_pick_front|早于普通军标。大港口仅共用定位键，不另扩展点击范围；以普通港口判定。|

- `A/map/desktop_map.dasset:51` 起声明图形、类、来源列表、站点字段、最低等级 2、半径比例 660/1000、无单选时起始下标 1 与 Shift 条件。`marker_select = map.select_unit` 指向 `A/session/session_actions.dasset:8`。原有 inset 与战斗徽标优先，其他 GUI 已消费的按下不参与图标选择。
- `Project-Dillen/lib/desktop/desktop_map_projection.cpp:467` 起复用同一帧查询的等级向量，含独立于模式色层的视野。`Project-Dillen/lib/map/native/dillen_map_bridge.cpp:1440、1944、2043、2085` 的 ProjectIconLayer 缓存可见图形中心和半径；IconMarkerAt 按显示层及逆绘制序命中，检查等级、GUI 修订和当前玩家军标行键交集，不读 passive 列表，缺数据不选。按行 ID 升序，使用唯一当前选择的后继，末尾回绕；未选中或多选时从下标 1 开始。没有把图标帧 1 当作必要条件，机场只有外出单位时也可选。
- 普通点击在松开时重验图形、位置和 ID；Shift 已有选择时不混选，拖动沿用框选，Ctrl 不对图标执行下属扩展。隐藏、无候选时不伪造选择；原有地图/省份输入可继续。配置只服务有指挥权的玩家，不回退为观察者任意国家。脚本 `--list picks` 的 3 条 candidate 表示资源、列表字段、动作候选及条件声明存在，不证明视野表达式实际值、点击或选择结果。

### 天气与提示

|入口|声明证据|未证明的结果|
|---|---|---|
|省份条| `A/map/weather_strip.gui:4` 起六项全部受 province.weather.available 控制。day_night、weather_icon、ground_status_icon 用帧；temperature_txt 用文本；wind_icon 用提示；wind_status 用值和提示。生产端见 `A/bindings/province/assets/weather.dasset`、`A/map/weather_text.dasset`。|条件成立时才有内容。核昼夜切换、温度小数、进度归一化、风与地面提示；参考 `OpenHOI3-main/src/Screens/CProvinceView.cs:361`。|
|模式、图标| `A/map/desktop_map.dasset:16` 绑定 map.weather.layers，天气组见 `A/session/desktop_view.dasset:128`。GFX 共 14 个 weatherBillboardType，查询只列 6 个 simple 图；x_milli/y_milli 是绝对中心，非建筑锚偏移。|六图均 64×64、scale 2.5；参考 `OpenHOI3-main/src/Map/CWeatherLayer.cs:18、56、115` 主动取 _simple；不等于另外 8 个定义漏接。核连续小时变更、多图同省、地图边缘与缩放。|
|色层、树| `mode_paint_on.weather = groups`、`mode_tree_variants.weather = yes`；`A/map/weather_layers.dasset:94` 以 -5000 与温度差限在 0/1。参照 `OpenHOI3-main/src/Map/CMapView.cs:553–564、861`、`src/CSession.cs:2199`、`src/Map/CUnitCounters.cs:187–196`。消费见 `Project-Dillen/lib/desktop/desktop_map_projection.cpp:387、442`、`lib/map/gl/surface_renderer.cpp:594`。|逐小时变化来自世界查询，不是 C++ 计时器。验 -5000 不变、-5001 变体 1；仅图标/树变化时色层不重刷，模式或归属分组变化时重算，切出再入无残留。|
|悬停| `A/map/desktop_map.dasset:49` 配置整数 map.hover_source_id、hover_when；`A/map/weather_hover.dasset:60` 消费 source_id，`A/map/weather_tooltip.dasset:33` 拼接，`A/session/desktop_view.dasset:10、132` 门控，`Project-Dillen/lib/desktop/desktop_gui.cpp:200` 读取配置。`lib/map/native/dillen_map_bridge.cpp:2334–2337、2707` 在旧门仍打开时清零，再切换门，关闭时直接返回。|发布门是世界且天气，显示门还排除面板、菜单、控制台、事件等。实测同省不变、离开归零、切出只清一次、其他模式鼠标移动不因该输入使 GUI 失效。|

## 文件级清单

### GUI 读表说明

- 全部 97 份 .gui（选中 80，外部 17）以及 2 份 .sgui（均外部）。`I/` 直下普通 GUI 36/50 选中；另有 assembly 43 份、presentation/events 1 份。序为 gui_source 的 load_order；“—”为选源外。两份虽有对应载荷声明但会话未选的是 `P/decisions/assets/decision_binding.gui` 与 `P/runtime_gui/assets/runtime_gui.gui`。
- R/U/X = 物理声明中有结构路径 / 已选但未追到 / 选源外。上下文/关 = 展开后上下文总数 / 自身或祖先恒关数。事件/数据为该文件**原布局**被应用覆盖后的上下文数，非点击数或生产者数。绑定/锚是该文件内 widgetBinding、mountBinding、repeatBinding 的声明合计 / positionType 数，不是生效证明。仅含绑定、状态或锚点的文件没有物理控件时仍可工作。
- 最后一列按“父节点已追到或没有父节点”截取断开子树的第一层，子控件不逐项重复。选源内共 132 个断开分支起点、选源外 145 个；用 `--list widgets --match '^untraced|^outside'` 看所有后代。未追到不等于确认永远不可达，可能是宿主直调、动态模板或有另一套布局。恒关但结构可达的节点另列。

### 已选 GUI（80）

| 文件 | 序 | R/U/X | 上下文/关 | 事件/数据 | 绑定/锚 | 未追到或未选源的分支起点（名称:行） |
| --- | --- | --- | --- | --- | --- | --- |
| `I/eventwindow.gui` | 222 | 28/0/0 | 56/8 | 8/32 | 0/4 | — |
| `I/country_diplomacy.gui` | 223 | 105/11/0 | 106/10 | 32/38 | 0/9 | `topcolor_diplomacy:3`、`goal_overview_entry:832`、`alignment_icon:1094`、`faction_symbol_icon:1121`、`drift_entry:1300` |
| `I/event_province_window.gui` | 223 | 7/0/0 | 7/0 | 1/5 | 0/1 | — |
| `I/topbar.gui` | 225 | 48/0/0 | 48/0 | 14/35 | 0/0 | — |
| `I/alerts.gui` | 226 | 0/3/0 | 0/0 | 0/0 | 0/3 | `alerticon_window:5` |
| `I/temp_frontend.gui` | 230 | 78/34/0 | 78/54 | 3/5 | 0/0 | `select_nation_label:3`、`multiplayer_entry_server:844`、`multiplayer_entry:916`、`scenario_entry:1050`、`savegameentry:1102`、`local_game_entry:1165`、`local_game_text:1191`、`naming_window:1219`、`connection_log_text:1293` |
| `I/menubar.gui` | 232 | 81/41/0 | 81/38 | 29/24 | 0/5 | `minimap_bg:3`、`minimap_pic:11`、`minimap_overlay:18`、`bg_main_menus:26`、`logtext:33`、`diplomessageicon_entry_window:71`、`message_entry:533`、`save_game_entry:618`、`chat_entry:644`、`chat_entry_other:691`、`chat_list:732`、`short_player_entry:1345`、`player_entry:1377`、`endgame_dialog:1422` |
| `I/core.gui` | 233 | 6/16/0 | 6/0 | 0/3 | 0/0 | `ChatMemberText:65`、`ToolTip:76`、`FPS_Counter:88`、`PauseText:104`、`PauseText_2:117`、`testbaricon:132`、`standardlistbox_slider:141`、`standardlistbox_noslider:192` |
| `I/eu3dialog.gui` | 234 | 22/62/0 | 22/0 | 5/7 | 0/3 | `icon_merchant:2`、`AllyCallDialog:108`、`ShieldedInformationDialog:366`、`DefaultPopup:454`、`CombatStartPopup:652`、`VCConfirm:907`、`capture_ship_entry:995` |
| `I/lobby.gui` | 236 | 42/1/0 | 42/14 | 3/8 | 0/2 | `shield:526` |
| `I/province_interface.gui` | 270 | 76/6/0 | 76/12 | 7/52 | 0/0 | `allied_coop_item:701`、`cov_ops_mission_entry:746` |
| `I/country_politics.gui` | 289 | 129/2/0 | 129/1 | 27/72 | 0/0 | `topcolor_politics:3` |
| `I/country_espionage.gui` | 290 | 104/41/0 | 104/2 | 18/47 | 0/6 | `topcolor_espionage:3`、`espionage_country_entry:1165`、`spy_mission_entry:1254`、`spy_unitbrowse_entry:1372`、`spy_basebrowse_entry:1450`、`foreign_minister_entry:1506`、`spy_production_queue_entry:1584` |
| `I/hoi3ledger.gui` | 301 | 37/9/0 | 37/20 | 7/2 | 0/17 | `topcolor_statistics:2`、`ledger_nation_flag:445`、`pie_text:452`、`pie_heading:464`、`no_pie_data_window:476`、`TableHeaderText:511`、`TableItemText:523` |
| `I/country_theatres.gui` | 301 | 50/2/0 | 50/2 | 8/28 | 0/0 | `topcolor_theatres:3` |
| `I/theatre_ledger_controls.gui` | 303 | 0/29/0 | 0/0 | 0/0 | 40/0 | `ledger_pie_colour_0:2`、`ledger_pie_colour_1:3`、`ledger_pie_colour_2:4`、`ledger_pie_colour_3:5`、`ledger_pie_colour_4:6`、`ledger_pie_colour_5:7`、`ledger_pie_colour_6:8`、`ledger_pie_colour_7:9`、`ledger_pie_colour_8:10`、`ledger_pie_colour_9:11`、`ledger_pie_colour_10:12`、`ledger_pie_colour_11:13`、`ledger_pie_colour_12:14`、`ledger_pie_colour_13:15`、`ledger_pie_colour_14:16`、`ledger_pie_colour_15:17`、`ledger_pie_colour_16:18`、`ledger_pie_colour_17:19`、`ledger_pie_colour_18:20`、`ledger_pie_colour_19:21`、`ledger_pie_colour_20:22`、`ledger_pie_colour_21:23`、`ledger_pie_colour_22:24`、`theatre_oob_entry:25`、`ledger_header_hit:40` |
| `I/stratwarfaremanager.gui` | 304 | 96/0/0 | 96/0 | 12/55 | 0/0 | — |
| `I/war_statistics_controls.gui` | 305 | 0/2/0 | 0/0 | 0/0 | 64/0 | `swm_chart_note:2`、`swm_receipt_note:5` |
| `I/single_unitpanel.gui` | 309 | 35/106/0 | 35/12 | 4/12 | 0/0 | `sup_unit_status:121`、`sup_objectives:326`、`sup_current_orders:448`、`sup_unit_stance:493`、`sup_stance_change:533`、`sup_desired_assets:565`、`sup_power_ratios:601`、`sup_odds:664`、`sup_buttons_window:891`、`combat_entry:1108`、`childunit_entry:1180`、`subunit_entry:1423`、`select_upgrade_entry:1597` |
| `I/combat.gui` | 311 | 88/0/0 | 94/2 | 2/72 | 0/0 | — |
| `I/oobbrowser.gui` | 313 | 26/7/0 | 26/9 | 5/9 | 0/0 | `oob_leader_entry:246` |
| `P/events/assets/event_binding.gui` | 320 | 0/0/0 | 0/0 | 0/0 | 10/0 | — |
| `I/country_production.gui` | 340 | 114/36/0 | 114/1 | 26/28 | 0/2 | `topcolor_production:3`、`ai_need_entry:1254`、`convoy_entry:1330`、`production_trade_item:1441`、`energy_trade_icon:1513`、`metal_trade_icon:1521`、`raremat_trade_icon:1529`、`oil_trade_icon:1537`、`supplies_trade_icon:1545`、`money_trade_icon:1553`、`fuel_trade_icon:1561`、`production_trade_goods:1572`、`production_strat_resource:1585` |
| `I/country_technology.gui` | 341 | 124/5/0 | 124/0 | 37/56 | 0/373 | `topcolor_technology:3`、`country_leadership_sliders:835`、`detail_entry:851` |
| `I/brigaderbuilder.gui` | 342 | 79/0/0 | 79/0 | 27/35 | 0/0 | — |
| `I/airbuilder.gui` | 343 | 77/0/0 | 77/0 | 25/34 | 0/0 | — |
| `I/shipbuilder.gui` | 344 | 97/5/0 | 97/5 | 30/40 | 0/0 | `shipbuild_possible_model_entry:1160` |
| `I/sidebar.gui` | 346 | 16/28/0 | 16/3 | 3/5 | 0/1 | `sidebar_provinces:8`、`sidebar_army:48`、`sidebar_air:100`、`sidebar_naval:150`、`sidebar_combat:199`、`unitbrowse_entry:421`、`basebrowse_entry:496` |
| `I/divisiondesigner.gui` | 349 | 142/0/0 | 142/10 | 39/67 | 0/0 | — |
| `A/statistics/statistics_state.gui` | 390 | 0/0/0 | 0/0 | 0/0 | 0/0 | — |
| `A/bindings/hud/assets/bindings.gui` | 401 | 0/0/0 | 0/0 | 0/0 | 84/0 | — |
| `A/bindings/lobby/assets/start_bindings.gui` | 410 | 0/0/0 | 0/0 | 0/0 | 28/0 | — |
| `I/expedition.gui` | 411 | 23/0/0 | 23/3 | 7/10 | 0/0 | — |
| `I/share_technology.gui` | 412 | 20/0/0 | 20/0 | 7/9 | 0/0 | — |
| `I/sharing_bindings.gui` | 413 | 0/0/0 | 0/0 | 0/0 | 11/0 | — |
| `A/bindings/diplomacy/assets/war_choice_dialog.gui` | 416 | 23/14/0 | 23/3 | 5/11 | 21/0 | `wargoal_state_item:210`、`WarCallRequestDialog:243` |
| `A/bindings/diplomacy/assets/licence_dialog.gui` | 417 | 32/12/0 | 32/2 | 11/14 | 30/0 | `LicenceReplyDialog:347` |
| `A/bindings/diplomacy/assets/diplomacy_trade_dialog.gui` | 418 | 61/0/0 | 61/2 | 26/18 | 0/0 | — |
| `A/bindings/diplomacy/assets/diplomacy_offers_dialog.gui` | 419 | 12/0/0 | 12/2 | 2/4 | 0/0 | — |
| `A/bindings/diplomacy/assets/decision_panel.gui` | 420 | 0/0/0 | 0/0 | 0/0 | 116/0 | — |
| `A/interactions/decision_entry_visibility.gui` | 421 | 0/0/0 | 0/0 | 0/0 | 5/0 | — |
| `I/government_panels.gui` | 429 | 0/0/0 | 0/0 | 0/0 | 149/0 | — |
| `A/government/government_local_state.gui` | 431 | 0/0/0 | 0/0 | 0/0 | 17/0 | — |
| `A/session/session_local_state.gui` | 431 | 0/0/0 | 0/0 | 0/0 | 0/0 | — |
| `I/economy_panels.gui` | 431 | 0/0/0 | 0/0 | 0/0 | 155/0 | — |
| `I/economy_builders.gui` | 432 | 0/0/0 | 0/0 | 0/0 | 219/0 | — |
| `I/economy_research.gui` | 435 | 0/0/0 | 0/0 | 0/0 | 44/0 | — |
| `I/divisiondesigner_bindings.gui` | 436 | 0/0/0 | 0/0 | 0/0 | 106/0 | — |
| `A/production/production_state.gui` | 440 | 0/0/0 | 0/0 | 0/0 | 0/0 | — |
| `A/research/research_state.gui` | 441 | 0/0/0 | 0/0 | 0/0 | 0/0 | — |
| `A/research/research_view_state.gui` | 442 | 0/0/0 | 0/0 | 0/0 | 0/0 | — |
| `A/diplomacy/diplomacy_state.gui` | 443 | 0/0/0 | 0/0 | 0/0 | 0/0 | — |
| `A/research/research_resource_bindings.gui` | 490 | 2/0/0 | 2/0 | 0/1 | 63/0 | — |
| `A/province/province_display.gui` | 650 | 0/0/0 | 0/0 | 0/0 | 48/0 | — |
| `A/map/weather_strip.gui` | 651 | 0/0/0 | 0/0 | 0/0 | 6/0 | — |
| `A/bindings/province/assets/province_bindings.gui` | 652 | 0/0/0 | 0/0 | 0/0 | 34/0 | — |
| `A/session/desktop_controls.gui` | 700 | 0/0/0 | 0/0 | 0/0 | 55/0 | — |
| `A/session/desktop_panel_lists.gui` | 701 | 23/0/0 | 23/0 | 8/19 | 187/3 | — |
| `A/session/session_head_of_state.gui` | 702 | 0/0/0 | 0/0 | 0/0 | 1/0 | — |
| `A/production/production_slider_bindings.gui` | 710 | 0/0/0 | 0/0 | 0/0 | 17/0 | — |
| `A/research/research_slider_bindings.gui` | 710 | 0/0/0 | 0/0 | 0/0 | 26/2 | — |
| `A/production/production_builder_bindings.gui` | 711 | 0/0/0 | 0/0 | 0/0 | 257/0 | — |
| `A/diplomacy/diplomacy_trade_bindings.gui` | 712 | 0/0/0 | 0/0 | 0/0 | 35/0 | — |
| `A/diplomacy/diplomacy_sharing_panel.gui` | 717 | 0/0/0 | 0/0 | 0/0 | 12/0 | — |
| `A/diplomacy/diplomacy_licence_panel_bindings.gui` | 718 | 0/0/0 | 0/0 | 0/0 | 19/0 | — |
| `A/diplomacy/diplomacy_expedition_panel.gui` | 719 | 0/0/0 | 0/0 | 0/0 | 11/0 | — |
| `A/diplomacy/diplomacy_war_panel.gui` | 720 | 0/0/0 | 0/0 | 0/0 | 15/0 | — |
| `A/production/production_build_dialog.gui` | 721 | 25/0/0 | 25/0 | 7/9 | 24/0 | — |
| `A/production/production_queue_bindings.gui` | 722 | 0/0/0 | 0/0 | 0/0 | 16/0 | — |
| `A/production/production_unit_deployment.gui` | 723 | 16/0/0 | 16/0 | 2/7 | 16/0 | — |
| `A/government/spy_coup.gui` | 725 | 0/0/0 | 0/0 | 0/0 | 1/0 | — |
| `A/map/map_menubar.gui` | 726 | 4/0/0 | 4/0 | 0/1 | 37/0 | — |
| `A/diplomacy/notices.gui` | 730 | 4/0/0 | 4/0 | 3/4 | 9/2 | — |
| `A/diplomacy/outliner.gui` | 731 | 30/0/0 | 30/0 | 20/23 | 8/0 | — |
| `A/statistics/military_panel.gui` | 736 | 148/0/0 | 148/1 | 34/78 | 59/0 | — |
| `A/statistics/military_multi.gui` | 737 | 22/0/0 | 22/0 | 5/12 | 2/0 | — |
| `A/statistics/military_leader_picker.gui` | 738 | 67/0/0 | 67/0 | 23/28 | 11/0 | — |
| `A/statistics/air_orders_panel.gui` | 739 | 72/0/0 | 72/0 | 35/33 | 1/3 | — |
| `A/statistics/battle_panel.gui` | 742 | 0/0/0 | 0/0 | 0/0 | 89/0 | — |
| `A/statistics/theatre_bindings.gui` | 742 | 5/0/0 | 5/0 | 0/4 | 35/3 | — |

### 选源外 GUI / SGUI（19）

| 文件 | 序 | R/U/X | 上下文/关 | 事件/数据 | 绑定/锚 | 未追到或未选源的分支起点（名称:行） |
| --- | --- | --- | --- | --- | --- | --- |
| `P/decisions/assets/decision_binding.gui` | — | 0/0/0 | 0/0 | 0/0 | 2/0 | — |
| `P/gfx/interface/country_technology.gui` | — | 0/0/129 | 0/0 | 0/0 | 0/373 | `topcolor_technology:3`、`country_technology:24`、`country_leadership_sliders:835`、`detail_entry:851`、`current_research_entry:881`、`tech_category_entry:1002`、`tech_category_skill_entry:1028`、`tech_entry:1073`、`tech_slider:1205` |
| `I/battleplansinterface.gui` | — | 0/0/47 | 0/0 | 0/0 | 0/0 | `battleplans_window:4`、`battleplan_tool_option_entry:353`、`battleplan_entry:360` |
| `I/brigadeview.gui` | — | 0/0/27 | 0/0 | 0/0 | 0/0 | `brigade_view:3`、`brigade_detail:135`、`sunk_ship:179`、`sunk_ships_view:234` |
| `I/cgm.gui` | — | 0/0/53 | 0/0 | 0/0 | 0/5 | `cgm_window:4`、`cgm_diplo_slider:404`、`cgm_leave_faction:541`、`cgm_tech_plus:551`、`cgm_tech_minus:559`、`cgm_tech_reset:567`、`cgm_tech_clear_all:575`、`cgm_underground_build:586` |
| `I/chat.gui` | — | 0/0/21 | 0/0 | 0/0 | 0/0 | `chat_window:3`、`chat_item:76`、`chat_inbox_window:99`、`channel_window:119`、`user_item:157` |
| `I/china_anti_jap.sgui` | — | 0/0/54 | 0/0 | 0/0 | 0/0 | `china_anti_jap:2` |
| `I/convoys.gui` | — | 0/0/52 | 0/0 | 0/0 | 0/0 | `convoy_details:5`、`convoy_settings:384`、`convoy_province_entry:516`、`convoy_creation_window:560` |
| `I/credits.gui` | — | 0/0/5 | 0/0 | 0/0 | 0/0 | `CreditsText:6`、`CreditsTextBold:20`、`CreditsBar:34`、`CreditsWindow:42` |
| `I/election.gui` | — | 0/0/17 | 0/0 | 0/0 | 0/0 | `minister_entry2:6`、`ElectionResultPopup:89` |
| `I/hoi3ledgericons.gui` | — | 0/0/61 | 0/0 | 0/0 | 0/0 | `ledger_sort_str:3`、`ledger_sort_org:10`、`ledger_sort_cw:16`、`ledger_sort_sa:22`、`ledger_sort_ha:28`、`ledger_sort_aa:34`、`ledger_sort_def:40`、`ledger_sort_tou:46`、`ledger_sort_ap:51`、`ledger_sort_arm:56`、`ledger_sort_ad:61`、`ledger_sort_sof:67`、`ledger_sort_speed:73`、`ledger_sort_sup:79`、`ledger_sort_sc:85`、`ledger_sort_fc:91`、`ledger_sort_con_a:97`、`ledger_sort_sea_a:103`、`ledger_sort_sub_a:109`、`ledger_sort_air_a:115`、`ledger_sort_shore:121`、`ledger_sort_sea_d:127`、`sort_strat_a:133`、`ledger_sort_air_d:140`、`ledger_sort_sur_det:146`、`ledger_sort_air_det:152`、`ledger_sort_sub_det:158`、`ledger_sort_visibi:164`、`ledger_sort_trans:170`、`ledger_sort_range:176`、`ledger_sort_distance:182`、`ledger_sort_hull:189`、`ledger_sort_pos:195`、`air_base_icon:201`、`naval_base_icon:207`、`industry_icon:214`、`coastal_fort_icon:221`、`land_fort_icon:228`、`anti_air_icon:235`、`underground_icon:242`、`infra_icon:249`、`radar_station_icon:256`、`nuclear_reactor_icon:262`、`rocket_test_icon:268`、`ledger_uranium_icon:275`、`ledger_aluminium_icon:280`、`ledger_rubber_icon:285`、`ledger_heavy_water_icon:290`、`ledger_tungsten_icon:295`、`ledger_fur_icon:300`、`ledger_black_soil_icon:305`、`ledger_cinchona_icon:310`、`ledger_helium_icon:315`、`ledger_gold_icon:320`、`ledger_horses_icon:325`、`ledger_antibiotics_icon:330`、`ledger_ballbearings_icon:335`、`ledger_prefab_ship_facilities_icon:340`、`ledger_dockyard_facilities_icon:345`、`ledger_oil_refinery_icon:350`、`ledger_automotive_industry_icon:355` |
| `I/lendlease.gui` | — | 0/0/15 | 0/0 | 0/0 | 0/0 | `lendlease_distribution_window:5`、`lendlease_country_entry:46` |
| `I/metaserver.gui` | — | 0/0/79 | 0/0 | 0/0 | 0/0 | `MetaseverMainLoginWindow:10`、`MetaserverLoginWindow:71`、`MetaseverMainWindow:192`、`CreateMetaGameWindow:245`、`JoinGamePassword:389`、`NetworkInfoWindow:478`、`ConnectionFailedWindow:547`、`DefaultActionWindow:612`、`ChannelListActionWindow:650`、`ChannelSelectionItem:734`、`ChannelUserSelectionItem:772`、`GameListActionWindow:868`、`GamesInfowindow:934`、`Infowindow:976`、`ChannelUserListing:1003`、`MetaserverChatWindow:1014`、`chat_message:1108` |
| `I/nudge.gui` | — | 0/0/33 | 0/0 | 0/0 | 0/0 | `nudge_window:3`、`building_item:331` |
| `I/orders.gui` | — | 0/0/82 | 0/0 | 0/0 | 0/3 | `land_unit_order:2`、`naval_unit_order:127`、`air_unit_order:297`、`order_entry:946` |
| `I/parliament.sgui` | — | 0/0/25 | 0/0 | 0/0 | 0/0 | `parliament_window:2` |
| `I/settings.gui` | — | 0/0/208 | 0/0 | 0/0 | 0/0 | `menu_settings:12`、`menu_settings_ingame:1102`、`SettingsMustRestartWindow:2207` |
| `I/unitpanel.gui` | — | 0/0/145 | 0/0 | 0/0 | 0/2 | `unitpanel:3`、`multi_unitpanel:194`、`leader_selection_panel:406`、`leader_trait_filters:621`、`leader_trait_filter_entry:653`、`leader_entry_land:686`、`leader_entry_naval:786`、`leader_entry_air:886`、`trait_entry:988`、`reorg_window:1016`、`reorg_entry:1168`、`reorg_entry_right:1308`、`attachment_selection_panel:1446`、`unit_assignment_entry:1512` |
| `P/runtime_gui/assets/runtime_gui.gui` | — | 0/0/3 | 0/0 | 0/0 | 0/0 | `dillen_map_runtime_gui:2` |

### GFX 读表说明

共 52 份 .gfx（选中 32，外部 20）及 2 份 .sgfx（均外部）。`I/` 直下普通 GFX 为 31/50。统计有 name 的块、其中脚本识别的普通精灵、可达控件静态引用唯一落到此文件的名称数/引用次数、未定位的纹理路径出现次数。引用不排除恒关上下文；不含动态字段、专用地图查找和非 GUI 消费。**零静态引用不能判定资源闲置**。例如 event_pictures 走事件字段、mapitems 走专用图形类型。此外 `A/statistics/military_panel.gui` 内嵌 6 条精灵、22 次静态引用，不在下列 GFX 分母里。

### 已选 GFX（32）

| 文件 | 序 | 有名块 | 精灵 | 引用名/次数 | 缺路径 |
| --- | --- | --- | --- | --- | --- |
| `I/core.gfx` | 220 | 142 | 53 | 20/127 | 1 |
| `I/eu3dialog.gfx` | 221 | 41 | 41 | 24/51 | 3 |
| `I/country_diplomacy.gfx` | 224 | 28 | 28 | 24/74 | 0 |
| `I/topbar.gfx` | 224 | 48 | 48 | 37/76 | 0 |
| `I/alerts.gfx` | 225 | 2 | 2 | 0/0 | 0 |
| `I/country_politics.gfx` | 225 | 23 | 23 | 22/71 | 0 |
| `I/outliner.gfx` | 226 | 19 | 19 | 14/20 | 0 |
| `I/country_technology.gfx` | 226 | 153 | 153 | 53/64 | 0 |
| `I/domesticpanel.gfx` | 227 | 32 | 32 | 4/25 | 1 |
| `I/country_espionage.gfx` | 228 | 23 | 23 | 11/19 | 0 |
| `I/temp_frontend.gfx` | 229 | 80 | 80 | 34/72 | 0 |
| `I/wardialog.gfx` | 229 | 1 | 1 | 1/1 | 0 |
| `I/battleplansinterface.gfx` | 231 | 31 | 31 | 2/2 | 0 |
| `I/menubar.gfx` | 231 | 69 | 68 | 39/46 | 1 |
| `I/stratwarfaremanager.gfx` | 235 | 13 | 13 | 13/35 | 0 |
| `I/mapitems.gfx` | 261 | 68 | 0 | 0/0 | 0 |
| `I/provincepanel.gfx` | 268 | 6 | 6 | 1/2 | 0 |
| `I/province_interface.gfx` | 269 | 47 | 47 | 22/36 | 0 |
| `P/events/assets/event_pictures.gfx` | 290 | 248 | 248 | 0/0 | 0 |
| `I/hoi3ledger.gfx` | 300 | 6 | 6 | 3/6 | 0 |
| `I/country_theatres.gfx` | 300 | 64 | 64 | 9/12 | 0 |
| `I/ledger.gfx` | 305 | 32 | 32 | 2/2 | 0 |
| `I/cgm.gfx` | 306 | 22 | 22 | 2/2 | 0 |
| `I/strategic_resources.gfx` | 307 | 17 | 17 | 1/1 | 0 |
| `I/unitpanel.gfx` | 308 | 123 | 123 | 67/98 | 0 |
| `I/combat.gfx` | 310 | 52 | 52 | 20/29 | 0 |
| `I/oobbrowser.gfx` | 312 | 6 | 6 | 5/8 | 0 |
| `I/country_production.gfx` | 339 | 168 | 168 | 113/265 | 0 |
| `I/sidebar.gfx` | 345 | 10 | 10 | 3/5 | 0 |
| `I/counters.gfx` | 347 | 263 | 263 | 1/15 | 0 |
| `I/SF_brigade.gfx` | 348 | 18 | 18 | 0/0 | 0 |
| `I/combatmodifiers.gfx` | 348 | 31 | 31 | 1/1 | 0 |

### 选源外 GFX / SGFX（22）

| 文件 | 序 | 有名块 | 精灵 | 引用名/次数 | 缺路径 |
| --- | --- | --- | --- | --- | --- |
| `P/gfx/interface/country_technology.gfx` | — | 153 | 153 | — | 0 |
| `I/JAP_sp_avatars.gfx` | — | 28 | 0 | — | 0 |
| `I/SF_traits.gfx` | — | 13 | 13 | — | 0 |
| `I/UK_Vehicles_unitpack.gfx` | — | 38 | 0 | — | 0 |
| `I/arrows.gfx` | — | 10 | 0 | — | 0 |
| `I/avatars.gfx` | — | 234 | 0 | — | 0 |
| `I/battlearrow.gfx` | — | 26 | 0 | — | 0 |
| `I/chat.gfx` | — | 8 | 8 | — | 0 |
| `I/chatfonts.gfx` | — | 2 | 0 | — | 0 |
| `I/china_anti_jap.sgfx` | — | 64 | 23 | — | 1 |
| `I/datewidget.gfx` | — | 4 | 4 | — | 0 |
| `I/ingamelobby.gfx` | — | 1 | 1 | — | 0 |
| `I/metaserver.gfx` | — | 14 | 14 | — | 0 |
| `I/microgui.gfx` | — | 11 | 11 | — | 0 |
| `I/modifier_interface.gfx` | — | 6 | 6 | — | 0 |
| `I/nudge.gfx` | — | 3 | 3 | — | 0 |
| `I/options.gfx` | — | 2 | 2 | — | 0 |
| `I/parliament.sgfx` | — | 11 | 11 | — | 0 |
| `I/settings.gfx` | — | 12 | 12 | — | 0 |
| `I/tooltipicons.gfx` | — | 2 | 2 | — | 0 |
| `I/traits.gfx` | — | 26 | 26 | — | 0 |
| `I/vc_interface.gfx` | — | 13 | 13 | — | 1 |

### 未定位纹理（选中 6、外部 2）

| 选源 | 图形名 | 位置 | 脚本未定位的纹理 |
| --- | --- | --- | --- |
| selected | `GFX_event_bg` | `I/core.gfx:425` | `gfx/interface/event_bg.tga` |
| selected | `LandFloaterBackground` | `I/eu3dialog.gfx:158` | `gfx/interface/napoleon_interface/battle_popup.dds` |
| selected | `NavalFloaterBackground` | `I/eu3dialog.gfx:166` | `gfx/interface/napoleon_interface/naval_popup.dds` |
| selected | `NewColonyFloaterBackground` | `I/eu3dialog.gfx:175` | `gfx/interface/napoleon_interface/colony_popup.dds` |
| selected | `GFX_unittype_icons` | `I/domesticpanel.gfx:193` | `gfx/interface/unit_types.tga` |
| selected | `GFX_button_war_overview` | `I/menubar.gfx:250` | `gfx/interface/napoleon_interface/war_overview_button.dds` |
| outside | `GFX_china_anti_jap_region_map` | `I/china_anti_jap.sgfx:2` | `gfx/china_map.bmp` |
| outside | `GFX_vc_strip` | `I/vc_interface.gfx:32` | `gfx/interface/SemperFi/vc_strip.dds` |

这些是定义处路径问题，并非 8 个已证实画面错误。v2.1 的 4 次选源外控件引用已全部落在已选源：`I/menubar.gui:1030、1039` 的 GFX_bp_toggle_visible、GFX_bp_open_manager，`I/combat.gui:327、335` 的 GFX_unit_types_strip。对应 `A/map/map_menubar.gui:39、40` 与 `A/statistics/battle_panel.gui:21、22` 分别为显式关闭与挂载后隐藏的定位图标。`--list uses` 可按精灵名反查文件、行号和显隐；六条选源内缺路径均未成为上述静态引用的目标。

## 结构可达但功能待核

### 自身静态关闭（101 上下文）

这里只列自身恒关，另外有 115 个仅因祖先关闭的后代；用 `--list widgets --match 'ancestor-off|disabled'` 查看祖先关闭与恒禁用项。关闭可能是已刻意保留的空位，不要机械开启。

| 窗口或模板 | 直接静态关闭的路径（× 为上下文数） |
| --- | --- |
| `country_selection_panel` | `multiplayer_menu`、`multiplayer_connect_menu`、`easymode_panel`、`tutorial_panel`、`settings`、`mainmenu_panel/nudge_button` |
| `lobby` | `lobby_chat_edit`、`multiplayer`、`save_games`、`scenarios`、`cgm_bookmarks`、`singleplayer/icon_factions`、`singleplayer/wars_label` |
| `menubar` | `chat_window`、`menubar_panel_bg`、`button_goto`、`menubar_plans_toggle`、`menubar_plans_open`、`menubar_goals_button`、`menubar_modifiers_button`、`map_zoom_in`、`map_zoom_out`、`minimap_bg_shadow`、`messagelog_window/log_bg` |
| `single_unitpanel` | `select_upgrade_window`、`sup_stance_change_window`、`military_stack/sup_body/subunits_origin`、`military_stack/sup_body/sup_subunits/positioning`、`military_stack/sup_body/sup_subunits/sup_loaded/select_air` |
| `oobbrowser` | `theatre_forces_button`、`split_button`、`split_window` |
| `combat` | `left_pos`、`right_pos` |
| `province_view` | `covert_ops_icon`、`open_cov_ops`、`cov_ops_points`、`cov_ops`、`allied_cooperation`、`set_cooperation`、`cooperation_bg`、`coop_label`、`cooperation_list` |
| `country_diplomacy` | `cgm_diplo_bg` |
| `ledger` | `graph_background`、`checkbox_autosend`、`textbox_autosend` |
| `division_designer` | `save_template`、`selected_brigade_green`、`selected_brigade_orange`、`selected_brigade_red`、`combined_arms_indicator_1`、`combined_arms_indicator_2`、`combined_arms_indicator_3`、`combined_arms_indicator_4`、`combined_arms_indicator_5`、`combined_arms_bonus_value` |
| `DefaultDiplomacyDialog` | `diplo_popup_chance_bg`、`chance_string` |
| `TradeDiplomacyDialog` | `diplo_popup_chance_bg`、`chance_string` |
| `DeclareWarDialog` | `wargoal_state_select` |
| `LicenceDialog` | `diplo_popup_chance_bg`、`chance_string` |
| `ExpeditionDialog` | `diplo_popup_chance_bg`、`chance_string` |
| `DecisionPreview` | `event_images`×4、`Subtitle`×4 |
| `menu` | `menu_message_settings` |
| `country_espionage` | `own_country_info/foreign_spy_actions_indicator`、`country_info/target_priority_label` |
| `country_theatres` | `selected_theatre/forces` |
| `ship_builder_window` | `selected_ship_window/shipbuild_model_selection` |
| `diplomatic_country_entry` | `threat`、`icon_energy`、`icon_metal`、`icon_raremet`、`icon_oil`、`icon_supplies`、`icon_fuel`、`icon_money` |
| `queue_entry` | `original_country` |
| `deployment_entry` | `counter_size` |
| `deployment_target_entry` | `counter_type`、`counter_size` |
| `expedition_entry` | `location` |
| `faction_member_entry` | `cgm_faction_leave_icon` |
| `possible_policy_entry` | `possible_indicator` |
| `area_entry` | `odds_with_reinforcements` |
| `loadedunit_entry` | `counter_type`、`counter_size`、`order`、`objective`、`org_bar`、`str_bar` |

### 动作与数据

- 四次未命中同名动作均为 `division.sort`：`I/divisiondesigner.gui:1177、1188、1198、1208` 的 brigade_picker/sort_off、sort_ic、sort_mp、sort_time，绑定于 `I/divisiondesigner_bindings.gui:81` 起。其他带后缀的 division.sort.* 不是同一个动作。历史 `apps/game/player_panel_tabs.hpp:65`、`apps/game/division_designer.hpp:104` 另有处理分支；不是当前 Project-Dillen 正式路径证据，也不能把 economy.builder_sort.* 直接连到不同列表。
- 23 次没有直接事件的可见候选按钮中，19 次是 Background/background/bg（含事件和预览变体），另有 lobby/singleplayer/player_shield、country_theatres/selected_theatre/country_icon、map_logtext/messagelogbutton、single_unitpanel/.../sup_loaded/select_land。可能只承担图形、遮挡或行级事件；不得据此虚构命令。
- 剔除 18 个注册表规范化候选后，以下 53 次数据引用按 48 个键合并，列第一个出现位置。包含本地化、动态行、宿主状态等候选；未在脚本候选库匹配，不意味着实际缺值。完整行及覆盖位置用 `--list data --match '^check'`。

| 待查数据键 | 出现数 | 首个路径及位置 |
| --- | --- | --- |
| `production.automation.label` | 1 | `country_production/automation_setting` `I/country_production.gui:90` |
| `production.automation.deployment_frame` | 1 | `country_production/auto_deployment_checkbox` `I/country_production.gui:189` |
| `production.automation.slider_label` | 1 | `country_production/slider_automation_setting` `I/country_production.gui:616` |
| `production.placement.options.receivers` | 1 | `production_unit_deploy/unit_count` `A/production/production_unit_deployment.gui:27` |
| `production.placement.options.sites` | 1 | `production_unit_deploy/site_count` `A/production/production_unit_deployment.gui:39` |
| `gov.politics_mode.label` | 1 | `country_politics/automation_setting` `I/country_politics.gui:119` |
| `gov.intelligence_mode.label` | 1 | `country_espionage/automation_setting` `I/country_espionage.gui:82` |
| `division.template.1.name` | 1 | `division_designer/divdesign_button1` `I/divisiondesigner.gui:113` |
| `division.template.1.frame` | 1 | `division_designer/divdesign_button1` `I/divisiondesigner.gui:113` |
| `division.template.2.name` | 1 | `division_designer/divdesign_button2` `I/divisiondesigner.gui:125` |
| `division.template.2.frame` | 1 | `division_designer/divdesign_button2` `I/divisiondesigner.gui:125` |
| `division.template.3.name` | 1 | `division_designer/divdesign_button3` `I/divisiondesigner.gui:135` |
| `division.template.3.frame` | 1 | `division_designer/divdesign_button3` `I/divisiondesigner.gui:135` |
| `division.template.4.name` | 1 | `division_designer/divdesign_button4` `I/divisiondesigner.gui:145` |
| `division.template.4.frame` | 1 | `division_designer/divdesign_button4` `I/divisiondesigner.gui:145` |
| `division.template.5.name` | 1 | `division_designer/divdesign_button5` `I/divisiondesigner.gui:155` |
| `division.template.5.frame` | 1 | `division_designer/divdesign_button5` `I/divisiondesigner.gui:155` |
| `division.template.6.name` | 1 | `division_designer/divdesign_button6` `I/divisiondesigner.gui:165` |
| `division.template.6.frame` | 1 | `division_designer/divdesign_button6` `I/divisiondesigner.gui:165` |
| `division.template.7.name` | 1 | `division_designer/divdesign_button7` `I/divisiondesigner.gui:175` |
| `division.template.7.frame` | 1 | `division_designer/divdesign_button7` `I/divisiondesigner.gui:175` |
| `division.template.8.name` | 1 | `division_designer/divdesign_button8` `I/divisiondesigner.gui:185` |
| `division.template.8.frame` | 1 | `division_designer/divdesign_button8` `I/divisiondesigner.gui:185` |
| `division.template.9.name` | 1 | `division_designer/divdesign_button9` `I/divisiondesigner.gui:195` |
| `division.template.9.frame` | 1 | `division_designer/divdesign_button9` `I/divisiondesigner.gui:195` |
| `division.template.10.name` | 1 | `division_designer/divdesign_button10` `I/divisiondesigner.gui:205` |
| `division.template.10.frame` | 1 | `division_designer/divdesign_button10` `I/divisiondesigner.gui:205` |
| `division.template.11.name` | 1 | `division_designer/divdesign_button11` `I/divisiondesigner.gui:215` |
| `division.template.11.frame` | 1 | `division_designer/divdesign_button11` `I/divisiondesigner.gui:215` |
| `division.template.12.name` | 1 | `division_designer/divdesign_button12` `I/divisiondesigner.gui:225` |
| `division.template.12.frame` | 1 | `division_designer/divdesign_button12` `I/divisiondesigner.gui:225` |
| `division.state.size` | 1 | `division_designer/size_value` `I/divisiondesigner.gui:294` |
| `division.state.allowed` | 1 | `division_designer/allowed_value` `I/divisiondesigner.gui:316` |
| `division.state.parallel` | 1 | `division_designer/paralell_value` `I/divisiondesigner.gui:903` |
| `builder.presentation.parallel` | 3 | `brigade_builder_window/paralell_value` `I/brigaderbuilder.gui:331` |
| `diplomacy.dialog.offer_next.dismiss_key` | 1 | `DefaultDiplomacyDialog/DeclineButton` `A/bindings/diplomacy/assets/diplomacy_offers_dialog.gui:114` |
| `dip.target_faction_frame` | 1 | `country_diplomacy/country_info/faction_symbol_icon` `I/country_diplomacy.gui:402` |
| `diplomacy.trade.draft.trade.fuel.place` | 1 | `TradeDiplomacyDialog/fuel_slider/landslider_SliderButton` `A/bindings/diplomacy/assets/diplomacy_trade_dialog.gui:143` |
| `diplomacy.trade.draft.trade.supplies.place` | 1 | `TradeDiplomacyDialog/supplies_slider/landslider_SliderButton` `A/bindings/diplomacy/assets/diplomacy_trade_dialog.gui:226` |
| `diplomacy.trade.draft.trade.crude_oil.place` | 1 | `TradeDiplomacyDialog/crude_slider/landslider_SliderButton` `A/bindings/diplomacy/assets/diplomacy_trade_dialog.gui:306` |
| `diplomacy.trade.draft.trade.metal.place` | 1 | `TradeDiplomacyDialog/metal_slider/landslider_SliderButton` `A/bindings/diplomacy/assets/diplomacy_trade_dialog.gui:386` |
| `diplomacy.trade.draft.trade.energy.place` | 1 | `TradeDiplomacyDialog/energy_slider/landslider_SliderButton` `A/bindings/diplomacy/assets/diplomacy_trade_dialog.gui:466` |
| `diplomacy.trade.draft.trade.rare_materials.place` | 1 | `TradeDiplomacyDialog/rare_met_slider/landslider_SliderButton` `A/bindings/diplomacy/assets/diplomacy_trade_dialog.gui:546` |
| `research.no_caption` | 1 | `current_research_entry/cancel` `I/country_technology.gui:993` |
| `division.counter_frame` | 2 | `brigade_entry/counter_size` `I/divisiondesigner.gui:944` |
| `builder.size_frame` | 3 | `brigade_entry_3/counter_size` `I/brigaderbuilder.gui:688` |
| `exp.counter` | 1 | `expedition_entry/counter_type` `I/expedition.gui:204` |
| `exp.location` | 1 | `expedition_entry/location` `I/expedition.gui:232` |

其中新增的 5 个键不是已证实的缺值：`A/production/production_queries.dasset:9、58–62、362–371` 定义并投影 production.automation 的 label、slider_label、deployment_frame；`A/government/government_values.dasset:7–28` 的两种 mode 对象含 label，`government_local_state.gui:22、28` 读取。候选来源与 GUI 实际发布、组激活仍分开验。

## 正式验收交接

1. 保持本次静态结果与正式整合结果分列。先核架构检查、包摘要、源遮蔽、编译缓存与正式启动日志，再按 manifest 复跑；脚本不会修改这些内容。
2. 记录国家、时间、存档、面板、缩放、修饰键和点击目标；每个入口同时看界面状态、动作分派、权威接受或拒绝以及实际状态变化。多国、不同事件变体、非玩家、无有效对象、空列表和视野不足都要覆盖。
3. 单测矩阵优先：海军普通右键与 Ctrl 对照，空军区域和时段、批量与两项舰载任务；国家/省份事件分窗与多选项、决议禁用查看与提交；建筑从队列到完工、占用和撤离、部署与建筑拾取；连续天气小时、临界温度、归属变化及悬停切换。
4. 性能验收分别记录静止、平移、缩放、换小时和单位移动时的查询命中、指令计费、实际耗时、投影次数和上传量。仅依赖静态分层不能证明无重扫、不卡顿或全国家可用。

### 战斗／战术 B02、B05、B06、B08：自动进入与断言

这里沿用战斗交接的**无连字符**编号；后面 B-02 / B-05 / B-06 / B-08 是旧的地图与输入回归，不是同一组。以下只核过源码、剧本和静态输入，**没有运行**。命令供整合方在仓库根、已构建目标可执行且正式会话依赖已更新时使用；可执行文件名替换为实际路径。探针可能创建存档，使用独立验收环境。

|用例|现成入口和覆盖|还要补测|
|---|---|---|
|B02 陆战详情|`native_interaction_panel_probe --assembly`。`Project-Dillen/tests/native_interaction_panel_probe.cpp:365` → `assembly_acceptance.hpp:152、349` → `assembly_combat_acceptance.hpp:358–438、634–749`。固定 1936.1.1，按世界现存战争两侧找合格师、指挥官和战场，在隔离事务中调整位置，执行 dillen.combat::land，检查真实标题 1、战术名 2、四个列表槽和人数，推进两小时后还原。`--assembly-bind` 会提前返回。|可作为基线，不是原地自动交战；看 ASSEMBLY_COMBAT_START / LEADERS / WINDOW / HOUR 和最终 opening=restored。没有自动核左右主动权、修正图标提示、真实徽标点击。|
|B05 空战退却|未找到对正式会话的现成一键用例。`apps/event_test/round9_sea_air_acceptance.hpp:315–354` 只在另一宿主寻找已有合格同省空中相遇；没有这种状态会 BLOCKED，不负责造战或点击退却。|优先取实际 engaged 存档；其次用下述双侧输入创造相遇。不能拿驻场、地图记录、轰炸阶段或已结束战斗代替。|
|B06 轰炸产出|有可选剧本和原生任务，无现成覆盖大纲→详情→记录的测试分支。可从 CHI 单侧操作进入，受袭视角另测。|须在有效小时内观察 bombing；仅有完成图标不能算面板通过。另测无防守编队，及只有归属国但无可退单位的反例。|
|B08 空军战术|`Project-Dillen/debug/gui_renderer_smoke.cpp:7–14` → `tests/desktop_session_scenario.hpp:1753–1834、1923、2055–2060、2480、2510`。下列三个非空环境变量与 `--opening-country` **同时使用**，否则可能只走默认剧本、GER 或取消路径。|已有用例模拟选省与动作、控件点击和拖动，不会替代地图修饰键实测。断言 targets > 1；整合方此前观测的 22 不是硬编码目标或本轮复测值。|

```powershell
# B08，独立 PowerShell 进程中设置；SmokeOption 以非空判断，"0" 也会开启。
$env:DILLEN_SMOKE_1936 = '1'
$env:DILLEN_SMOKE_ORDERS = '1'
$env:DILLEN_SMOKE_AIR_COMMIT = '1'
gui_renderer_smoke --desktop-session Dillen-Game/assembly/game.dsession --opening-country
```

**正式桌面入口**：`project-dillen --window --session Dillen-Game/assembly/game.dsession`。`Project-Dillen/lib/map/desktop/map_host_launcher.cpp:40–73` 的桌面参数没有 `--player`；`--headless` 非 smoke 默认一次退出，不能驱动以下流程。不要套用旧 apps/game 的 `--start --player`。下列序列是可给 GUI 驱动器的**输入方案**，不是已存在的命令行开关或保证自动发生的世界事件。

1. 依 `A/bindings/lobby/assets/start_bindings.gui:4、20、29、38` 和 `desktop_session_scenario.hpp:609–622`：single_player_button → 按日期选 start.bookmarks 行点 bookmark → 等 host.preview_date 与 start.date 相同、预览就绪 → 按省号 Pick(source_id,0,0) → 确认 start.map_owner.tag、start.tag、start.ready → play_button，等 host.begun、app.world、session.player_tag、暂停。1941.12.7 选 CHI 点 **7523**，JAP 点 **5315**，WJW 点 **7508**（若会话准入）；1936.1.1 选 CHI 点 **5494**。这些是源省号，不是实体 ID、列表索引或屏幕坐标。使用 `common/bookmarks.txt:41、76`；每案从独立开局或对应存档重放。
2. 真实国家、编队与战斗 ID 均从当次世界解析。关闭遮挡事件、部署和其他菜单，验证 app.command；找本国编队按 unit_kind、所在地、基地和子项核实，不凭显示名选首个同名项。按整小时推进并等发布完成，见目标状态立即暂停；设上限（建议 48 游戏小时），逾限记录最后一个资格、路线、任务、相遇和结算状态，标为未触发，不能补状态或当通过。
3. 共用大纲入口：按需点 outliner_view_landcombat 或 outliner_view_aircombat 到相应 frame=2；在 outliner_list 找 row_type=battle 且 section、source_id 与真实战斗 id 均匹配的行，点 battle_name；断言 military.battle.selected、military.fight、view 指向同一 ID，窗口可见。关开开关、选另一战、退场再点击旧行均不得复活旧对象。只看标题不算通过。

#### B02 · 不改世界的备选输入

- `history/wars/Chinesecivilwar.txt:6–9、28–31` 在 1936 有 CHI/CHC 对立，可供既有探针挑选；实际首对不保证。若要走自然移动而非探针重定位，优先 **1941.12.7 CHI 5653 → 5623**，对面 JAP；备用 CHI **5622 → 5640**。`history/units/CHI_DayOfInfamy.txt:804、717`、`JAP_DayOfInfamy.txt:855、862` 有双方 division；`history/provinces/china/` 的 5653、5623 等控制历史与 `history/wars/SinoJapaneseWar.txt:7、34–36、163` 对应。只读解码 `map/source/definition.csv` 与 24 位 `provinces.bmp`，两对均有四邻像素边；不是运行时通行性或必然接战的证明。
- 选该师，对目标普通右键或 Ctrl+右键点 enabled 的 tactical_move → accept。等真实 active，走徽标或大纲 1 栏。比较 attacker_skill / defender_skill：高方单亮，同值双灭。使用真实可任命的不同技能将领重开测不等情形；无样本标未覆盖。`military.battle.indicator` 在 defender_countered 时为 2，否则 attacker_countered 时为 3，否则 1；按真实修正行逐个比图标与 tooltip，战术更换后核旧行消失。

#### B05 · 最接近的原生相遇条件

- 1941.12.7，`history/units/CHI_DayOfInfamy.txt:2850` 的 **7523** 两个 interceptor 与 `JAP_DayOfInfamy.txt:967` 的 **7508** 两个 interceptor。两组起始 location=base，**不是开局空战**。7508 当日控制是 WJW，不因有 JAP 编队而视为 JAP 省。双侧可下令的隔离驱动中，各以真实国家为 actor，各自选上述 air，目标 **14172**（`history/provinces/china/14172 - XinQiang.txt:7` 后为 CHI），分别请求 `air_superiority`，point、period=2、continuous=yes、同一合法开始时刻。须先核双方基地、有效航程、任务行 enabled、补给、时段和返回路径；若任一不满足，取两侧**实际合法目标交集**中非双方基地、可同时抵达者。普通单人桌面不能同时替敌方发布命令，不保证 AI 出动；无双侧驱动时只能等待真实遭遇或从存档接入。
- `units/native/sea_air_combat.txt:2`、`sea_air_combat.dsource:14–139、1037–1136`：以 hostility 与 trigger 的实际结果为准，两方同省、独立基地、处于合资格任务与空中状态、有效子项及燃料、没有冲突中的成员关系。等 sea_air_active / air / engaged 且本人有参战编队 → 大纲 **3** → retreat_button。核命令 `dillen.assembly.battle::retreat`、actor=player、清排程、moving + withdrawing + route、活动行消失。另测关窗不退、非本人、无合法航段、结束后旧 ID；不应误写另一场或单方清计划。

#### B06 · 原生产出与受袭输入

- **1941.12.7 CHI 7523 → 7508**。`history/countries/CHI - Nationalist China.txt:361–362` 选 `CHI_DayOfInfamy.txt:2841–2849` 的四个 tactical_bomber，非下一组 interceptor。`units/tactical_bomber.txt:42` 基准 strategic_attack=1.50；`history/provinces/china/7508 - Wuhan.txt:8–11、20–23` 载 metal 5、energy 12、rare_materials 3、industry 2，1940.3.1 转 WJW；`history/wars/SinoJapaneseWar.txt:124–125` WJW 入对侧。核实时 controller、战争关系与有效属性，不能仍以 JAP 当该次受袭国。点 `strategic_bombing`，point、period=2、stance=0、continuous=yes、开始为当前合法小时，须 enabled、draft.supported、service.ready；看 `air_orders_actions.dasset:125–149` 的实际立即／排程分支。`units/native/missions.dsource:1407–1425`、`scripts/dillen_airsea.lua:1112–1119` 还要核敌方控制、有效翼及已有任务占用，别先送另一队占位。
- 期望出现 sea_air_active / bombing / **ground_bombing**、frame.order=strategic_bombing（`scripts/dillen_airsea.lua:660`；不是 land_bombing），`battle.field` 为 7508。CHI 大纲 **8**、受袭 WJW **9**；实际无关联第三国不可见，不混入 3 或海军 2。单次试验只验证当前玩家视角，另侧须同事件的授权观察或反向实测。按基准未变时，`military.battle.output` 的 goods_frame 5/6/7 对应 maximum_raw 5000/12000/3000，无正原油量不出 4；current_raw 对照当时 air_production_raw，未写入才看基准。建筑行核 industry 实级与有效值；另开 `logistical_strike` 核 stores 帧 1/2 和真实库存，不能借用产出值。
- 要覆盖没有守方编队的受袭行，另选当时没有 defender 关系但有真实 defender_owner 的省；7508 有驻军，不能只凭静态 OOB 判为零守方。另一个可试的受袭视角是 JAP **5834** 混编（`JAP_DayOfInfamy.txt:974`）对 CHI **7523**，先查有效航程，不满足则跳过。完成后大纲行消失，改在空图核方向、数量与过期。

#### B08 · 已有自动输入与补测

- 1936 CHI，`history/units/CHI_1936.txt:769、775` 两支 air 在 **5681**。现有用例从 outliner.units 取首个 air，SetSelectedSource(5494) → military.tactical.open → 5539 → air.orders.retarget → cone_target_button、优先级加一，cursor_distance=4000、cursor_bearing=90000 后核 radius=16、angle=90、slider_radius=0。拖 range、姿态加一、夜间三次、continous_checkbox、起始 hour_up、cancel。确认没有提交。
- 重开 5494；核 cone、stance=1、priority=1、continuous=true、period=2；从 military.tactical.rows 顺序取首个 enabled 的 air_intercept 或 air_superiority。改圆形、拖 range、点夜间、姿态加一、连续开关、起始小时加一，确认 ready 后 accept。核 execution.state=before_start、kind 与选项一致、period=1、stance=2、start 一致、targets>1。另经真实地图 Ctrl+右键、Shift 增删、region、cone 三滑块及多选重做，不能把动作注入当鼠标命中。

旧编号补充：B-02 可沿 B08 扇形阶段做；B-05/06/08 可从 **1936.1.1 JAP 5315** 起步，`history/provinces/japan/5315 - Tokyo.txt:12–13` 两设施各 10，`history/units/JAP_1936.txt:769、776、1094、1100` 等有同省海、空多队。以当次视野和驻留为准；换非相关国家核低视野负例，被动接触与按下后撤销视野仍需实际状态，不能直接改 visibility。

### B 型动态验收清单（均待集成方执行）

以正式构建、正式发布世界及当前图形包为准。每项记录分辨率、UI 比例、模式、世界时刻、选中 ID、前后命令与错误日志。至少用两个不同国家重复涉及所有权的项目。下表均为预期，不是运行结果。

|编号|准备及操作|通过条件|
|---|---|---|
|B-01|常用与较小视口分别打开三窗，移动窗口；点击陆军列表末行、日期四组箭头、同步、海空底部接受与取消。|日期与列表互不截获，底部超根控件仍可见可点，未误触底图、其他菜单或相邻按钮。|
|B-02|空军圆形/扇形下逐一按三滑块左右端、轨道中点、拖动把手跨界后释放，再切到不适用形状。|各自独立变化且封顶；禁用时不改值，不启动框选；起止标签及日期无错误遮挡。|
|B-03|单舰、同类多选分别普通右键合法目标，再 Ctrl+右键；空军 Shift 点击增删区域，再取消、重新打开、接受。|普通右键不弹战术盘，Ctrl 打开；区域、姿态、时段和选军数量与提交一致，取消无命令。|
|B-04|可见机场有本国三队，按 ID 记 A < B < C；其中一队外出，一队换驻，另放友方、敌方和被搭载对象作负例。|三队均符合时从空选开始 B→C→A→B；外出但仍以此为基地可选，换驻后消失；不选他国或被搭载对象。|
|B-05|同省机场和港口，舰队从本港出海再停他港；依次试单队、空港和多队。|只选实际在港的本国舰队，唯一候选重复仍是自身；空港不生成选择，停靠与机场归属逻辑互不混淆。|
|B-06|在视野不足、仅有被动接触、可见三种状态点击相同位置；按下后暂停切换视野或使单位离开，再松开。|等级不足、资料缺失、目标变更均不泄漏单位或选中旧 ID；不从接触列表补选。|
|B-07|叠放军标与机场，在普通/空军模式切换；点击图标中心与半径外，测试跨省锚点、边界、远缩隐藏、换模式。|普通军标优先，大机场先于军标；按绘制位置而非鼠标底下省份判定，图形隐藏后无旧热区。|
|B-08|已有选择时 Shift 点建筑、从图标拖框、右键下令；打开部署、菜单、事件或战术盘后点击图标区域。|不混编、不抢框选或右键，不穿透模态与部署；关闭后恢复。|
|B-09|建造完工、驻留变化、单纯陆军移动、静止与平移各取一段采样。|图标及占用帧正确更新，静止不重复投影；普通移动不使 building_inventory 因 location 失效，air_homes 无当前位置依赖。记录查询预算与实际耗时，不凭静态代码判过。|
|B-10|从活动战斗徽标进入，再换战斗、结束、退出，分陆/海/空及非参与者观察。|核真实 ID、权限、左右成员与模板，已结束记录不能打开旧对象。主动权、修正、退却按上文无连字符 B02/B05/B06 逐项核状态与拒绝条件。|
|B-11|总部有两条需求不同的前线；依次预览姿态、定位、从两行与总部提交，再切盟方。|逐次比对需求、省份集合、请求与队列；不可用总部请求覆盖不同的前线。盟方不可建造；切换后无残留预览。|
|B-12|国家四变体、省份、国家主体带省份上下文交替入队，试 0/1/2/3/4 项、真实图→缺图→无图。|窗口互斥、图不串用、逐项位置与提示符合真实作用域；不吞最后一项，不重放旧命令，零选项不造成无法关闭。|
|B-13|外交决议按可用、禁用、过期、AI 管理分组；查看条件/效果，开关预览，重复点击与重新进入。|区分可见、能检查和可提交。提示和实际规则逐条比，不把描述当资格；禁用与失效项无提交，执行一次后列表正确刷新。|
|B-14|空军转场、舰载值勤与舰载转场分别单选、多选，比较合法/失效对象；改时段、姿态、优先级、目标后提交或取消。|动态条目、标题、提示、时刻、区域和收到的实际命令一致；无资格时拒绝，不从名称推断可用。|
|B-15|天气模式同省悬停、跨省、打开遮挡、移出、切至非天气连续移动；跨小时、归属变化、温度 −5000/−5001。|六控件、六图、树、色层与提示按各自门控变化；非天气只清一次，图标更新不强制色层重传，切回无残留。|
|B-16|战争统计三标签、时间段、敌方筛选，空图双方记录、无记录和过期；对比图标与战斗详情入口。|图表与提示各自有正确来源；按数据方向显示，不泄漏不可见信息。计划编辑、战略效果窗口未接前保持独立待办，不以战争统计通过代替。|
