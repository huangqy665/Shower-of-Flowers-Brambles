# 原生顶栏与通知 tooltip 绑定

2026-11-27 更新：`OFFICER_NUMBER2_IRO` 的 `OFFICERS`、`NEED`、`DIVISIONS` 分别绑定权威军官池、总需求和已初始化的单位来源条数；`DAILY` 仍缺。`tooltip_part` 与数值 `part` 使用相同的 Query 可用性和格式，但不拼入顶栏数字。未得到有效来源时保留 CSV 占位。决议通知按当前已发布世界查询，在换国／成功读档时重置旧交互上下文。以下各节是先前批次记录，本次正式游戏八国验收见根目录游戏开发概览。

## 本批范围与验收状态

只改 `apps/game/topbar_readings.hpp`、`tests/native_topbar_flag_probe.cpp`、本文件，以及 `Dillen-Game/presentation/player/assets/` 下的 `status_readouts.dasset`、`bindings.gui`、`bindings.dasset`。不改 `main.cpp`、`frontend.hpp`、原生 GUI、CSV 或 package 摘要；不提交。原文件均为 UTF-8 无 BOM、LF，保持不变。CSV 按已有 `load_order.tsv` 的 GBK/UTF-8 声明读取，不转码落盘。

按集中验收要求，本批**没有运行测试、构建或游戏**。新增 probe 断言等待主代理统一执行；不沿用以前的运行结果作为本批证据。

## 实际来源与边界

- `Dillen-Game/presentation/interface/topbar.gui` 声明了下表图标和数字控件，但这些控件没有直接写入 tooltip 本地化键。此处是以真实控件名和已有 CSV 键建立显式桥接，不声称 GUI 原文已经声明了这些键，也不声称恢复了原引擎全部动态 tooltip 算法。
- `alerts.gui` 的 `alerticon_window/alerticon` 声明原生图标与布局，没有 tooltip 键。`alerts.gfx` 声明 `GFX_alerticons` 为 18 帧。决议通知采用已通过静态代码核对的 frame 13 与既有 CSV 键，不仅凭图片推断业务。
- `interface.csv:129` 起已有静态说明和动态模板；`v1.csv:54` 有较新的军官详细说明。应用继续通过现有 `LocalisationCsvCatalog` 的加载顺序与排除表解析，不新增 CSV 键或硬编码中文 tooltip。
- 当前前端只有一个 tooltip 文本通道；按声明顺序合并原有 IRO/DRO/详情文本，仅补换行。原文的颜色标记与未绑定占位符保留，不改写译文，不添加库存标签、实现说明或错误信息。

## 控件与本地化键

每行的数字控件和图标均绑定到对应 `topbar.<name>.tooltip`；数值仍由原 `topbar.<name>` 提供。

| name | 数字控件 / 图标 | CSV 键（按显示顺序） |
| --- | --- | --- |
| energy | energy_number / icon_energy_small | ENERGY_IRO, ENERGY_DRO |
| metal | metal_number / icon_metal_small | METAL_IRO, METAL_DRO |
| rare_materials | raremat_number / icon_raremat_small | RAREMAT_IRO, RAREMAT_DRO |
| crude_oil | oil_number / icon_oil_small | CRUDE_OIL_IRO, CRUDE_OIL_DRO |
| supplies | supplies_number / icon_supplies_small | SUPPLIES_IRO, SUPPLIES_DRO |
| fuel | fuel_number / icon_fuel_small | FUEL_IRO, FUEL_DRO |
| money | money_number / icon_money_small | MONEY_IRO, MONEY_DRO |
| manpower | manpower_number / icon_manpower | MANPOWER_IRO, MANPOWER_DRO, MANPOWER_DETAILS_IRO, MANPOWER_DETAILS_DRO |
| dissent | dissent_number / icon_dissent | DISSENT_IRO, DISSENT_DRO, DISSENTV_IRO |
| national_unity | national_unity_number / icon_national_unity | NATIONAL_UNITY_IRO, NATIONAL_UNITY_DRO |
| ic | ic_number / icon_ic_small | IC_IRO, IC_DRO, IC_NUMBER_IRO |
| diplomacy | diplomacy_number / icon_diplomacy | DIPLOINF_IRO, DIPLOINF_DRO, DIPDETAILS_IRO |
| espionage | espionage_number / icon_espionage | ESPIONAGE_IRO, ESPIONAGE_DRO |
| officers | leadership_number / icon_leadership | OFFICERS_IRO, OFFICERS_DRO, OFFICER_NUMBER2_IRO |

除 `OFFICER_NUMBER2_IRO` 在 `v1.csv` 外，上表键均来自 `interface.csv`。`leadership_number` 是原生控件名，不把军官比例改解为科研领导力。`SPIES_NUMBER_IRO` 说的是每日培训，不是当前可用间谍池，因此不套用到当前池读数。

## 动态参数与严格缺口

数值参数仅给 `IC_NUMBER_IRO` 两项接入现有权威查询：

| 参数 | 查询 | 来源与守卫 |
| --- | --- | --- |
| BASE | player.ic_base | player_values.dasset → dillen.country.daily.base_ic；已有 base_ic_known 查询过滤，加发布后的 .available |
| AVAILABLE | player.ic_available | player_values.dasset → dillen.country.daily.available_ic；已有 capacity_known 查询过滤，加发布后的 .available |

替换只接受 `.available=true` 且实际为有限 double/int64 的当前查询值，格式与对应读数一致。布尔值、缺失值、非有限值、不可用但残留的旧值均不替换。此处显示现有 Dillen 已计算的 IC，不把 `capacity_known` 当作 `capacity_complete`；原完整性说明仅进入控制台诊断。

以下原文占位保留，并由 `Diagnostics()` 报告 `topbar.tooltip_unresolved`，不补零、不用其他池值冒充：

- `IC_NUMBER_IRO` 的 `$WASTED$`。
- `MANPOWER_DETAILS_IRO/DRO` 的 `$NEED$`、`$USED$`、`$MONTHLY$`、`$BASE$`；这里的 BASE 不等于 IC 的 BASE，绑定不跨模板泄漏。
- `DISSENTV_IRO` 的 `$CHANGE$`。
- `DIPDETAILS_IRO` 的 `$DAILY$`、`$PRODUCED$`、`$UPKEEP$`。
- `OFFICER_NUMBER2_IRO` 的 `$OFFICERS$`、`$DIVISIONS$`、`$NEED$`、`$DAILY$`；不从军官比例反推人数或需求。

`alert_national_decisions_delayed` 的 `$LIST$` 显式绑定为 `binding = { token = LIST source = player.decisions_list }`。source/query 必须恰好声明一个非空选择器，同时声明（包括空值）、重复声明或两者缺失均拒绝。query 沿用已有声明读数的数值规则；source 只读取实际 string，且对应 `.available` 必须是实际 bool true，不把数字、布尔值或其他类型转为字符串。缺值、不可用或错误类型保留原占位并记录诊断；有效空字符串可以替换为零长度内容。字符串中的换行和字面 `$...$` 原样插入，不递归解释、不额外本地化、不生成列表内容。

缺少有效本地化、回调返回空或回传键名时，该段不显示，记录 `topbar.localisation_missing`，不以键名或自造说明替代。缺少库存时数字仍为已有的 `—`，已有 CSV 说明仍显示；query/status/message 及原因只进入诊断。

## 通知与控制台分离

原四类 source-gap、`pending_choices` 和泛 `completed_projects` 已全部从玩法 `notice` 改为独立 `diagnostic` 声明。它们在 Publish 中按原条件输出到 `Diagnostics()`，不再创建图标、不占通知位置，也不绑定点击动作。工业与军官的 `detail` 仍拼接独立读数诊断，不读取 tooltip。

唯一的玩法通知为：

```text
name = national_decisions
condition = player.decisions_available
frame = 13
action = app.decisions
tooltip keys = alert_national_decisions_instant, alert_national_decisions_delayed
```

两个键来自 `Dillen-Game/localisation/v3.csv:4`、`:5`。每次 Publish 通过与 reading 相同的 CSV/占位符逻辑更新 `national_decisions.tooltip`；widget 的 `tooltipSource` 指向该键，清空静态 tooltip 和 tooltipLocalizationKey，避免二次本地化或显示诊断。明确 action 由声明读取，不再硬编码 `status.notice`。保留原生布局、稳定 listItemId 与跨帧 definition 地址；本地化缺失导致 tooltip 为空时仍能点击 `app.decisions`。

`Notice(id)` 仅兼容返回可见通知可选的控制台诊断，绝不等同 tooltip。当前真实决议通知不声明诊断，因此返回空串是正常行为，集成不得再要求它非空。旧六类诊断应读 `Diagnostics()`，不通过 Notice 获取。

已证原生映射：frame 9 为 `alert_wasted_ic`、11 为 `alert_lack_of_troops`、14 为 `alert_mobilized_in_peace`，不能给调试缺口或通用交互借用。`FUN_006012f0` 将 `alert_national_decisions` 注册为序号 12，`FUN_00607fe0` 用序号加一选帧。证据见 `hoi3_code/_ghidra/export/decomp/0060/006012f0.c:271`、`00607fe0.c:85`，并已对照 listing；目标 SHA256 为 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。这是静态映射，不是本批运行验收。

本批不增加军品部署通知：泛 completed 含其他类型及历史状态，生产界面也尚未接通，不能用通知假装点击闭环。

## 主代理接入

无需改 Bind/Publish/ResolveNotices/Notice 原签名。新增 localizer 在 Bind 与 Repertoire 之前接入：

```cpp
topbarReadings_.SetLocalizer(frontend_.localize);
topbarReadings_.Bind(assets_, frontend_.Interpreter());
frontend_.ExtendText(topbarReadings_.Repertoire());
```

回调应使用已加载 CSV，返回已展开原文 `\\n` 的 UTF-8 文本；现有 `Localize()` 符合要求。缺键回传原键名也会被读数层拒绝。`Repertoire()` 包含本地化原文与控制台诊断所需字符。

`Diagnostics()` 返回最近一次 `Publish()` 的查询缺口、本地化缺口、未绑定占位记录及满足条件的六类独立诊断；在读取完本次所有 reading 后计算诊断条件，每次 Publish 重建，不跨帧累积。主代理可在统一验收或日志路径输出，不能把这些记录拼回 tooltip：

```cpp
for (const auto& diagnostic : topbarReadings_.Diagnostics())
    std::cout << "PLAYER_TOPBAR_DIAGNOSTIC " << diagnostic << '\n';
```

主代理负责在每次顶栏 Publish 前，使用独立只读 DecisionPanel 查询 model 对当前玩家刷新 `player.decisions_available`，并将真实 registered/visible/enabled/无诊断条目的 CSV 标题以换行连接，发布为 `player.decisions_list` 字符串；成功刷新时设置 `player.decisions_list.available = true`。不依赖已打开的玩法面板、不读取关闭后的旧缓存；查询失败时列表 available 为 false，决议可用布尔值同样为 false；成功但没有可用决议时发布空列表字符串和 false 的决议可用布尔值。换国/读档同样刷新。本批只消费这些输入，不增加或复制决议机制。

通知点击直接走主程序已有 `app.decisions` 入口，不打开诊断控制台。VerifyTopbar 不应再要求 source-gap 通知存在或 Notice 非空；可用决议为 false 时通知条为空是正确结果。顶栏数字、图标都有真实绑定；悬停时应选未被相邻原生控件遮盖的实际命中位置。

`bindings.gui` 的 SHA256 已同步进其 `.dasset`：`c9fdead6fdfe818f24c7f2f3fcba530decc415189633056bc09dc507e37cdaef`。本批未改 package 摘要，由主代理集中处理。

## 待集中验收

扩展 `native_topbar_flag_probe` 覆盖真实 GUI 与 bindings 加载、14 项数字/图标绑定、真实 CSV 文本、IC 两参数替换及未知占位保留、缺失和错误类型不造值、六类诊断不产生玩法图标、决议布尔值控制 frame 13、CSV tooltip 动态发布、跨帧点击 `app.decisions`、消失时取消点击、重现时身份稳定，以及本地化缺失/恢复后仍可导航。文本绑定追加覆盖 source/query 互斥、选择器缺失/重复/空值、CSV 标题换行字符串更新、有效空字符串、缺失数据、错误数据类型、错误或缺失 availability、失效后旧内容清除与恢复、插入字符串不递归解释。原国旗验证保持不变。

至少 8 tag 的查询/显示循环、真实悬停和决议通知打开玩法面板仍由主代理在 `main.cpp` 的集成检查实施。本文件不宣称这些检查已经通过。

## 追加：颜色控制的 CP936 字节证据

本节补记后续真实窗口启动故障与最小文字通路修复，不改写前文各阶段当时的验收状态。本次仅追加文档，三个文字布局文件保持冻结；没有重跑测试、构建或游戏。

`NSimSun / 59149` 中的 59149 即 U+E70D。它不是需要补造的内联图标：`Dillen-Game/localisation/interface.csv:177` 的 `DIPDETAILS_IRO` 在文件零基字节偏移 9977（0x26F9）包含：

```text
A7 47 2B 24 50 52 4F 44 55 43 45 44 24 A7 57
      +  $  P  R  O  D  U  C  E  D  $
```

也就是原生 `§G+$PRODUCED$§W` 的控制字节。按现有 GBK/Windows CP936 整段解码时，`A7 47` 被当作一个双字节字符，得到 U+E70D；随后编码为 UTF-8 得到 `EE 9C 8D`。同一行的 `A7 52` 与 `A7 57` 分别是红色与白色切换。`interface.csv:157` 的 `IC_NUMBER_IRO` 也以 `A7 59`/`A7 57` 包围动态参数；`v3.csv:4` 的决议通知标题同样使用这两个序列。

本次只读用 `[Text.Encoding]::GetEncoding(936)` 对以下八组原始字节重新核对，结果如下。大小写不能合并；最后一列是原生文件的声明值，而不是修复代码自造的颜色常量。

| 原生控制 | 原始字节 | CP936 解码 | 该码点的 UTF-8 | Arial12 声明 RGB |
| --- | --- | --- | --- | --- |
| §B | A7 42 | U+E708 | EE 9C 88 | 0, 0, 255 |
| §G | A7 47 | U+E70D | EE 9C 8D | 0, 255, 0 |
| §R | A7 52 | U+E718 | EE 9C 98 | 255, 50, 50 |
| §W | A7 57 | U+E71D | EE 9C 9D | 255, 255, 255 |
| §Y | A7 59 | U+E71F | EE 9C 9F | 255, 189, 0 |
| §b | A7 62 | U+E728 | EE 9C A8 | 0, 0, 0 |
| §g | A7 67 | U+E72D | EE 9C AD | 176, 176, 176 |
| §r | A7 72 | U+E738 | EE 9C B8 | 160, 50, 50 |

作为区分，正常 GBK 编码的 U+00A7 本身为 `A1 EC`；此处原文件使用的是单字节控制前缀 `A7` 加 ASCII 颜色码。不能据此删除整个 PUA 区间，也不能改写 CSV、删掉 tooltip 内容或给系统字体添加假 glyph。

## 追加：原生 palette 来源与实际修复责任

- `Dillen-Game/presentation/interface/core.gui:77` 声明 `ToolTip`，`:80` 指定 `font = "Arial12"`。
- `Dillen-Game/presentation/interface/core.gfx:828` 声明 Arial12，`:829` 映射到 Arial14chi，`:831` 的 `colorcodes` 给出上表八项。`:813` 是 Arial16 的同名颜色表，不是另一个硬编码 fallback。
- `BitmapFontResource.colorOverrides` 原本已经存在。准确缺口是解析器原先只认 `color_override`，未消费原生 `colorcodes` 拼写，同时布局未应用颜色控制；不能概括为完全没有颜色表实现。Kernel 审计代理补齐别名，当前 `gui_interpreter.cpp:4638` 同时读取两个表名，`:4658` 写入已有 `colorOverrides`。
- 本代理冻结的 `gui_text_layout.hpp/.cpp` 将当前字体声明过的 `§X` 和上表 PUA 别名作为零字形宽度控制，逐字应用该字体 `colorOverrides` 的色值；不改变可见字形的换行、对齐、竖排、裁剪和推进规则。未声明的控制及其他 PUA 不删除。
- 共享 API 为 `std::string GuiTextGlyphRepertoire(std::string_view text, const GuiInterpreter& interpreter)`。它只在字形集合收集副本中滤除已声明颜色控制，保留可见文本、换行及其他 PUA；不修改 Catalog/TooltipText 原文。布局仍按当前字体的表解析，不把全局字形集合的声明并集当成渲染 fallback。
- 主代理已将共享 API 接入 `FontBackend::Load`、`frontend::ExtendText` 和 `frontend::PrepareTooltipText`。NSimSun 报错来自全局共享 extraText 的系统字体建表，不证明 ToolTip 实际使用 NSimSun。过滤发生在建表/追加字形前，避免将 `§` 与颜色码拆开跨缓存处理。

三个冻结文件本次只读记录的 SHA256：

| 文件（Project-Dillen 下） | SHA256 |
| --- | --- |
| src/presentation/gui/gui_text_layout.hpp | 680e62689f1d6388d83ee143656341277a0140fcbf1bedccee18f9cc57478c23 |
| src/presentation/gui/gui_text_layout.cpp | d6cda0c480e813100ef1bb2e9f68703630a877c626ff94cc008a57914152a966 |
| tests/gui_text_layout_probe.cpp | a2fdc410de5d10d4c2866bff8a30094ca8aaa5952a8afa23bbaf17df1168803d |

## 追加：主集成日志回报

以下完成状态来自**主代理集中验收日志摘要，经本轮任务消息回报**，不是本代理执行或独立重放的结果；不补造命令、逐项日志路径或进程号。

| 验收项 | 主集成回报 | 边界 |
| --- | --- | --- |
| 集中回归 | 21 项全部通过，总耗时 7.28 秒 | 主代理统一执行；本代理未跑 |
| 真实窗口 | 原 NSimSun/U+E70D 色码错误消失 | 主代理真实窗口回报，不等同整轮玩法验收完成 |
| world3 | 正在完整编译/初始化 | 回报时仍进行中，不记录为成功或通过 |

冻结的 `gui_text_layout_probe.cpp` 已增加声明色值消费、八组 PUA 与 `§X` 等价、控制不请求 glyph/不占宽度、大小写区分、wrap/左中右对齐/CRLF/tab/竖排几何，以及未声明控制和其他 PUA 保留的断言。上述集中回归与真实窗口结果补充了前文的“待集中验收”状态；至少 8 tag、world3 后续初始化和完整玩法闭环仍以主代理各自明确回报为准，不从这 21 项结果外推。
