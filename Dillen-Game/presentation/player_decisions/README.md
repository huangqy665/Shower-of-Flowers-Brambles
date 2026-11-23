# 原生玩家 Decision 面板接入

实现：`Project-Dillen/apps/game/decision_panel.hpp` 中的 `dillen::apps::PlayerDecisionPanel`。
此包独立于 GUI/字体包，直接复用 `country_diplomacy.gui` 的 `country_diplomacy` 窗口及 `decisions_listbox`，不再声明自绘窗口、分页按钮或详情区域，不创建 SDL 窗口，也不宣称完整外交业务已接通。
四个补充 GFX 引用声明放在 `presentation/interface` 与 payload 同目录，资产哈希及 `native_decisions/player_decisions` 包摘要已同步，不保留跨目录 payload 或占位摘要。原 GUI/GFX、DDS、字体包和原文编码未改动；主控的集中构建／窗口结果以根游戏开发概览为准。

## 挂载

将 `PlayerDecisionSourceLayers()` 的返回值追加到正式 presentation 的挂载清单；这些层不提供 Kernel 规则。

| 层 | 根目录 | priority | includePatterns |
| --- | --- | --- | --- |
| player_decision_interface | Dillen-Game/presentation/interface | 236 | country_diplomacy.dasset、country_diplomacy_sprites.dasset、native_politics_sprites.dasset、native_technology_sprites.dasset、native_domesticpanel_sprites.dasset、native_espionage_sprites.dasset、packages/native_decisions.dpackage |
| player_decision_binding | Dillen-Game/presentation/decisions | 245 | 空，加载该包原有声明 |
| player_decision_panel | Dillen-Game/presentation/player_decisions | 270 | 空，加载本包声明 |

如果主控已挂载相同原生声明，去重，不要重复加载 `guiBindings`。已有 core/eu3dialog 和 native fonts 继续由 PlayerFrontend 的原挂载提供。
`interface/native_politics_sprites.dasset`（225）直接引用同目录 `country_politics.gfx`，提供原窗口的 `GFX_country_bg/GFX_close_button` 等资源；`interface/native_technology_sprites.dasset`（226）引用同目录 `country_technology.gfx`，提供 `GFX_bg_mainshadow`。不复制 GFX 定义或纹理，不加载政治／科研业务窗口。
本包的绑定 `load_order = 420` 必须晚于原生外交布局/精灵（223/224）与 Decision 绑定（321）。
`interface/native_domesticpanel_sprites.dasset`（227）直接引用同目录 `domesticpanel.gfx`，提供原 `standardlistbox_slider` 所用精灵；这里只补资源挂载，不代表已实现原生滚动条 thumb 拖动。本次宿主仅接滚轮，拖动继续保留为缺口。
新资产名 `dillen.presentation.player_decisions.panel`，manifest 名 `dillen.presentation.player_decisions`。
`interface/native_espionage_sprites.dasset` 引用原 `country_espionage.gfx`，提供 `GFX_checkbox_square`，不是新增情报业务。
摘要更新 `native_decisions` 精确挂载的六份 `.dasset` 及 `player_decisions` 的 `assets/decision_panel.dasset`；补充 GFX 引用的 asset digest 取原始 GFX 字节，不转写来源，不修改字体包。

## API

```cpp
apps::PlayerDecisionPanel decisions;
apps::PlayerDecisionPanel::RoleBindings roles;
roles["world"] = {{kernel::MechanismReferenceKind::Entity,
    kernel::StableEntityTypeId("dillen.world.state").value,
    apps::NativeWorldClockBinding().entity.value}};

std::string error;
const bool opened = decisions.Open(frontend.Interpreter(), panelAsset,
    session.NativeSources(), localisation, session.Runtime(), player,
    roles, policy, error);
```

- `panelAsset` 从已经加载的 presentation assets 按上述 canonicalName 查找，不在调用方复制业务参数。
- `player` 必须是当前玩家国家，不是当前选中的外交对象或事件主体。
- `roles` 由主控显式给出；缺失角色保持缺失，不把玩家推定为 FROM/THIS，也不合成世界单例。
- `Open` 只采用已有 `game.decision_text` 解析结果；不扫描 CSV 来造决议，不自行解析或执行脚本。新局、换玩家或替换 runtime 后必须重新 Open。
- `Refresh(runtime, policy, error)` 在权威发布变化后调用；不会修改世界。返回 false 表示面板/世界绑定失效，不表示“没有可执行决议”。
- `Entries()` 提供完整文本、来源、potential/allow 结果、visible/enabled/diagnostic 状态和拒绝原因。
- `Diagnostics()` 返回损坏来源，`Data()` 返回详情展示数据，`LastResult()` 返回提交结果。

## 显示与动作

```cpp
auto widgets = decisions.ResolveWidgets([&](const auto& data) {
    return frontend.Context(data);
});
auto text = decisions.BuildTextCommands();
frontend.extraWidgets.insert(frontend.extraWidgets.end(), widgets.begin(), widgets.end());
frontend.extraText.insert(frontend.extraText.end(), text.begin(), text.end());
```

每帧由主控统一清理并汇总各外部面板输出；不要在本面板内清除其他面板。
必须先调用 `ResolveWidgets`，再取该帧的 `BuildTextCommands`；后者不单独重算布局。
`Open/Refresh/Handle/Submit/Close` 后重新输出该帧。关闭/换世界时清除前端过期输入状态。
`TextRepertoire()` 返回动态文字，可供主控按变化调用 `frontend.ExtendText`，不要每帧重建字库。

- 非提交动作交 `Handle(event)`：名称/信息图标选择条目、原生关闭按钮关闭；原有自绘分页与诊断切换动作已移除。
- `player.decisions.submit` 交 `Submit(event, runtime, policy)`；它只接收本面板当前行的 `select_button` 点击，使用权威当前 tick。
- `Submit` 只调用已有 `NativeInteractionPanel::Submit`，重验 potential/allow 后执行已冻结程序；无任意 script/Effect 编译入口。
- 成功后该行轮换 UI 身份，旧点击不能重复提交；仍符合条件的决议可通过新按钮再次执行，不擅加一次性或冷却机制。
- 使用主控现有 Busy/异步命令门禁，禁止同时运行 Refresh/Layout 与 Submit。不要把后台线程持有的面板数据同时交给前端。

### 主控最小接入调整

- 入口继续调用 `Open`；外交 topbar 的 `app.decisions` 不需要换 API。宿主只追加本面板返回的原生窗口一次，不要再单独绘制同一个 `country_diplomacy`。
- 字体收集改为实际可见原生控件：标题 `impact`，条目和静态标签 `Arial12`，按钮 `Arial12_black`；不以替换字体规避缺失。`country_info` 的未接线资料和自动化状态已显式隐藏，其他无操作入口控件禁用，不显示虚构国家读数。
- 滚轮在无模态窗口且 `!Busy()` 时，先调用 `ScrollAt(x, y, steps)`。坐标使用前端逻辑坐标，steps 正值向上；返回 true 即消费，不传地图。之后重建外部面板与前端布局。列表内部按原行高＋spacing 滚动，无新分页控件。
- `TooltipAt(x, y)` 返回命中原生行的名称、CSV 说明、不可用原因及来源，包含禁用执行按钮的说明；交共享原生 `core.gui::ToolTip` 消费者。不得新画 Decision 详情弹窗。点击名称／信息图标后同样可从 `Data().ResolveText("decisions.tooltip")` 读取。当前宿主若尚无原生 tooltip 消费者，需要由主控接入，不能只返回文本便宣称悬停提示已显示。
- `Entries()/Diagnostics()/Data()` 保留所有未绑定、损坏和查询失败诊断，交现有诊断输出；不把这些项目放进 potential 成立的玩家列表。
- 关闭按钮继续通过已有 `Handle` 路由；如主控将 Escape 优先用于关闭当前外交窗口，调用 `Close()` 并重建即可。本面板没有新增 SDL 输入或窗口。
- 原列表的 `standardlistbox_slider` 引用保留；本适配通过 `ListViewport()/ScrollOffset()/MaximumScroll()/SetScrollOffset()` 提供滚动状态，不另画滚动条。原生 scrollbar 的可视化／拖拽应接共享列表消费者，未接入前不得称完整滚动条交互已完成。

## 真实语义与缺口

- 默认列表只显示 potential = Match 的决议；allow 或其他提交资格不成立时禁用原生执行按钮并展示原因及可用 Source Map。
- 无命名空间、未冻结、来源不符、重复身份、查询故障保留为诊断数据，不冒充 potential 成立；不再为诊断另造玩家窗口。potential 明确为 false 的决议不混进诊断条目。
- 同时检查布局声明包含 potential 与 allow 两项提交条件，不能靠只有一个查询条件放行。
- `.dasset` 显式声明标题 `_title`、说明 `_desc` 的 CSV 键后缀。缺失/损坏键显示原键并报告，不自动借用 Modifier 文本。
- 已发现 `new_deal_title` 有 CSV 项，未找到 `new_deal_desc`；需要内容作者补齐说明，面板不编造。
- `country_diplomacy` 原居中偏移（-555,-344）和 1120×768 尺寸不变；`decisions_listbox` 原位置（50,565）、290×135、边距（10,10）、spacing=1 不变；`diplomatic_decision_entry` 原300×20以及名称／信息图标／执行按钮相对几何不变，不收缩条目、不重画背景。
- 当前解释器的重复模板绑定会新造容器，不能直接挂进已有列表，因此面板仅将原生条目实例平移到原生列表内，边距、行距与裁剪读取既有定义，不引入另一套布局尺寸。
- 本批只增加展示和调用适配，不补未定义的决议业务，不构造新 Kernel。

集中验收应包含：原生根窗口／容器／条目几何、当前玩家过滤、allow=false 禁用、条件变化后的旧按钮提交拒绝、成功后旧行 ID 拒绝、未绑定条目诊断、列表滚动／裁剪、CSV 缺失、关闭／换世界旧动作拒绝、原生按钮命中与悬停。本说明不是本批测试通过结论。
