# 军官、外交点、间谍：展示与验收

三项均使用 `hoi3/tfh/interface/topbar.gui` 的 `Arial12` 数字框和相邻图标。Dillen 的 `topbar.gui`、`topbar.gfx` 与 TFH 副本仅换行不同；三个 `GFX_icon_*` 声明的 `.tga` 按现有 `ResolveAssetPath` 解析为 `.dds`，与 `hoi3/gfx/interface` 的三张图逐字节一致。GUI 中的 `text = "100"` 是布局样文，不是初值；没有第二个数字框。

| 数字控件 / 图标 | 数字与副指标 | 数字悬停 | 图标悬停（依次） |
| --- | --- | --- | --- |
| `leadership_number` / `icon_leadership` | 当前玩家 `dillen.country.officers.ratio` × 100，向零截断，带 `%`；原比例 `<0.5` 红、`[0.5,0.9)` 黄、`≥0.9` 绿 | `OFFICER_NUMBER2_IRO` | `OFFICERS_IRO`、`OFFICERS_DRO` |
| `diplomacy_number` / `icon_diplomacy` | `dillen.country.stockpiles.amounts.diplo_influence`，向零取整；净变化未知时不着趋势色 | `DIPDETAILS_IRO` | `DIPLOINF_IRO`、`DIPLOINF_DRO` |
| `espionage_number` / `icon_espionage` | 同一库存的 `spies` **剩余可用池**，向零取整；整人数大于 99 才显示 `99+`，不改查询值 | `FREE_SPIES` | `ESPIONAGE_IRO`、`ESPIONAGE_DRO` |

图标的 IRO/DRO 仍共用前端的单一悬停通道，按原文换行，不声称复现两段延时。`FREE_SPIES` 在 `localisation/espionage.csv`，军官详情在 `v1.csv`，其余在 `interface.csv`，均按现有 `load_order.tsv` 解码。没有新增翻译。军官着色只给数字控件；`topbar.officers` 保留纯数字百分比供验收/日志读取。

## 权威边界

- 军官只在 `officers.initialized=yes` 时读 `ratio`、`pool`（`OFFICERS`）、`required`（`NEED`）和 `sources` 条数（`DIVISIONS`）。来源是一条 regiment/ship/wing 一个回执，不是师部数。已知空清单可计 0，未初始化的默认空清单不能。缺每天实际训练量（原生一位小数）及其招募修正明细；`projection.officers.allocated_milli` 是投入，不填 `$DAILY$`。
- 外交 `$PRODUCED$` 只读所选国家 `political_leadership.growth.diplo_influence.gain_milli` 整数：要求 `status=complete`、`basis=net`、回执日等于已初始化世界时钟的当前日。按千分单位换算、截断到两位，这是 Dillen 的领导力毛产出，不是每日净变动。缺持续影响他国的同期维护费 `$UPKEEP$`，也就缺 `$DAILY$` 和正/零/负的绿/黄/红趋势色。不能用一次性提案费用、毛增长或前后余额差代替。
- 间谍只显示已发布的 `stockpiles.amounts.spies`，不显示重置值、已部署人数、日训练量或中途派出回执。政治初始化是否生产出某国剩余池由权威侧验收；无键时显示 `—`，显式零显示 `0`。缺失 tooltip 参数保留原 CSV 占位并记 `topbar.tooltip_unresolved`；不显示开发诊断文字。

## 证据与独立入口

- 静态原样本 `hoi3/hoi3_tfh.exe` SHA-256 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。`hoi3_code/_ghidra/export/listing/006c.asm`：`006CAF0C` 起为外交趋势/整数，`006CB12E` 起为军官色阶/百分比，`006CB346` 起为间谍池和溢出标签；`006CE23A` 起按**图标或数字控件名**选键，`006CFFF0` 填军官详情。`00A5ACA0` 是按位截断而非四舍五入的千分数格式器。REA 读回 `015D27B8 = 39 39 2B 00`（`ev_4154ed7ae82d63c31af5451c11e08cd3ac72120be5e1a22da99eb0e44aa58106`）；`015B5C50` 三色为 `A7 47 / A7 59 / A7 52`（`ev_d3cdba3fc96dcb9e43a10f7a0cf65afa7ef6ad9a4948648dcec1ebc29b67efb0`）。
- 集中生成新测试程序后，在仓库根运行 `ctest --test-dir Project-Dillen/build-render -C Release -R "^native_topbar_flag_probe$" --output-on-failure`。当前 PowerShell 的 `ctest` 不在 PATH；可用构建缓存中的 `CMAKE_CTEST_COMMAND`，或直接运行 `.\Project-Dillen\build-render\tests\Release\native_topbar_flag_probe.exe`。该 probe 读取实际声明、GUI/gfx 和 CSV，以受控查询输入检查六个绑定、截断/颜色/溢出、明确零与失效后不留旧值；不需要启动世界或执行外交交互。旧二进制不能验收新代码。
- **真实世界入口建议，尚未实现**：独立对已发布会话执行 `GuiQueryPublisher::Publish` → `PlayerTopbarReadings::Publish`；换国、跨日、读档时同帧对照库存、军官回执、毛产回执及六处真实悬停，确认世界 tick/revision 与保存内容不被发布改变。至少覆盖库存有/无、`partial`、过期和同日完整毛产；不要以 `--world-check` 先行外交断言的成败判断本链。本次只做源数据、表达式、摘要的静态核对；未构建、未运行新 probe 或游戏，包摘要留集中刷新。
