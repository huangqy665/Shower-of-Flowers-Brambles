# 玩家外交与决议绑定

正式入口为 `Dillen-Game/assembly/game.dsession`。本目录提供外交页绑定及查询声明，原生窗口、纹理和字体仍由 `presentation` 挂载。物理目录不决定包、资产或命令的稳定身份。

- `native_events`、`native_decisions` 分别递归读入游戏内容下的全部事件、决议文本。测试专用数据在 `Project-Dillen/tests/fixtures/native_flag_interactions`，不进正式根规则。
- `assembly/interactions/{event,decision}_layouts.dsource` 声明条件、效果和身份。文法错误保留来源；重号不选择赢家；无稳定选项身份、未绑定操作或调用目标不可用时整项不可提交。
- `country_diplomacy.gui` 定义 `decisions_listbox` 和 `diplomatic_decision_entry`。行的绑定只在 `assembly/interactions/decision_entry_visibility.gui` 声明；不要再挂载旧的独立事件行绑定。
- `potential` 决定可见性。标题、问号和未满足条件的勾选只打开 `DecisionPreview`。已满足条件的勾选按行的稳定身份直接调用 `interaction_submit`，提交前重验 `potential` 和 `allow`，不借用外交提议的确认窗口。
- `presentation/events/assets/event_binding.gui` 中的 `layoutFrom = EventWindow` 在装载绑定时复用本文件绑定前的所有布局变体，保留原生背景、位置、字体、拖动设置及选项间距。预览只显示决议的本地化标题、说明和关闭按钮。真正的待选事件从自己的字段取标题、副标题、配图、正文和选项；两者都按玩家国家选择模板。
- 通过正式构建中的 `gui_renderer_smoke --desktop-session Dillen-Game/assembly/game.dsession --opening-country` 检查逐文件覆盖、冻结结果、只读详情、直接提交与待选事件，使用 `DILLEN_SMOKE_1936=1` 切换书签。
