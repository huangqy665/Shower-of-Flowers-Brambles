# 引擎内 Event 可交互测试

这是独立的 SDL/OpenGL 测试窗口，使用 Dillen 的实际加载、冻结程序、GUI 解释器、字体/图片后端和事务入口；不是静态截图或浏览器模拟，不加载地图。

## 启动

在仓库根目录运行：

```powershell
cmake -S Project-Dillen -B Project-Dillen/build-render -DDILLEN_BUILD_MAP_RENDERER=ON -DDILLEN_BUILD_HOI3_ORACLE=OFF
cmake --build Project-Dillen/build-render --config Debug --target dillen_event_test --parallel 8
& Project-Dillen/build-render/apps/event_test/Debug/dillen_event_test.exe
```

`DILLEN_BUILD_MAP_RENDERER` 是已有 SDL/OpenGL 后端的构建开关，并不意味着此窗口加载地图。可通过 `--repo-root <path>` 显式指定仓库根；默认向上查找当前工作目录。

## 控制台打开原生事件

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
| 预算失败开关 | 开启后打开 Event 400 并点击选项，Effect 被拒绝；数值不变，错误可见，面板不关闭 |
| 重置 | 从测试声明重新加载独立世界，恢复 dissent = 10 和原始旗标；不是向真实游戏世界强写默认值 |
| 重新检查资格 | 重新读取当前权威状态检查 Trigger；成功显示不替代提交前重验 |

控制台关闭时 Esc 或窗口关闭按钮退出。窗口缩放时绘制与鼠标坐标使用同一变换。

Event 背景与标题区域可按住左键拖动；选项、列表和其他已绑定交互优先，禁用选项也不会变成拖动区域。移动后的图片、文字、选项、裁剪和点击区域从同一个窗口根布局计算。松开或失焦终止拖动；失焦取消未提交的按钮按下。重置恢复原文声明的位置。

原生选项按钮使用 `.gfx` 引用的 `buttonstate.fx` 四态效果：正常保持纹理，悬停 RGB 加 0.1，按下 RGB 减 0.1，禁用按原文亮度权重灰度化；不虚构三帧贴图。按下后移出按钮恢复正常效果，在另一行松开不提交原选项。

未声明文字对齐的按钮默认居中，显式对齐仍优先；文字使用真实按钮矩形与字体度量放置，不调整原生 GUI 坐标。预览输入状态 `event.interactive` 与权威执行资格 `event.ready` 分开，预览仅在测试调用端显式开启；已登记事件的 Trigger 不通过时仍禁用，提交前资格重验保持不变。

## 内容和边界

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

`dillen_event_test --check` 不创建窗口，但通过同一 GUI EventRouter 和 action bridge 模拟实际鼠标点击，验证提交、Trigger 拒绝、事务内新值、滚动后的稳定选项身份、显式 world、预算回滚、重复点击和未定义诊断；同时独立解析原始 `.gui` 核对位置、模板、字体、正文尺寸与按钮真实纹理尺寸。还验证四态效果、移出/失焦取消、原生背景拖动、移动后的文字与滚动末项点击，以及 `event 1000060` 默认 JAP 玩家、JAP 事件/CHI 玩家分离、无效玩家不破坏面板、NOT/OR/其他 Scope 的 tag 不被当作 ROOT 接收国。此模式登记为 `event_interactive_check` CTest。`native_gui_binding_probe` 验证真实布局与严格绑定；`native_gui_interaction_probe` 验证实际 FX 源码、未知 shader 拒绝、稳定行身份、效果批次隔离及独立名称的可移动窗口。`gui_renderer_smoke` 读取实际 GPU 像素，验证加减色、灰度、着色顺序及效果不泄漏到后续批次。

`dillen_event_test --smoke` 完成相同验证后创建隐藏 GL 窗口，上传真实字体/图片，绘制滚动列表，并经 SDL 控制台输入 `event 1000060`，核对控制台关闭后的新版日式背景实际像素；随后打开 CHC 模板，同样验证帧缓冲。分别保存 `Project-Dillen/build-render/event_jap.smoke.bmp` 与 `Project-Dillen/build-render/event_chc.smoke.bmp`；需要可用的图形桌面。无参数时是留给人工操作的可见窗口。
