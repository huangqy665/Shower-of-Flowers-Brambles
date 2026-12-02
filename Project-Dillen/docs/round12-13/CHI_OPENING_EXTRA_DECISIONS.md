# CHI：1933 / 1936 开局额外决议

不含 `SF_Beginning`。以下是**参考 MOD 原文、原引擎读取规则与书签历史**的静态核查，不是原版窗口截图或 Dillen 执行回执。`potential` 决定可见，`allow` 决定可点；先判断原引擎会不会登记，再算条件。月份和日期都从 1 起，日期下界包含当天。

| 原决议（原 CSV 称名） | 1933.1.1 | 1936.1.1 | 判据 |
| --- | --- | --- | --- |
| `NanChang_war_JiangXi_Commist`（结束第四次围剿） | 可见，不可点 | 不可见 | 1933 双方存在、5725 长汀由 CHC 控制、无同名全局旗；CHI 不是 JAP 傀儡，无 `Long_March`，但未到 4.16。1936 已过 `not = { year = 1935 }`，且 5725 自 1934.10.12 起归 CHI 控制。原效果依次为设同名全局旗、`end_war = CHC`。 |
| `chi_army_revolution`（启动陆军改革） | 次日才可见、可点 | 不可见 | 日期下界 1933.1.2；CHI 控制 5494 南京、未对日作战。效果只设本国 `GersupportA_chi`；1936 开局已有此旗且达到年份上限。 |
| `chi_army_revolution2`（整理地方部队） | 不可见 | 次日才可见、可点 | 1933.6.1 历史设 `GersupportA_chi`。1936.1.1 已有前旗、无 `GersupportA_chi2`、控制南京，仍不满足 `date = 1936.1.2`。原效果只设本国后旗。 |
| `Anti_jap_front_great_wall` / `Anti_jap_front_great_wall_win` | 均不可见 | 均不可见 | JAP 在 1934.1.1 才设 `the_war_attack_great_wall`；1936 已有 CHI 历史在 1935.6.1 设的同名参战全局旗、1933.6.1 设的战败全局旗。胜利项的多子句 NOT 遇战败旗即假；且 5019、4886、4934、4935、5055、4981 六省两期开局分别全由 CRH、CJD 控制，非 CHI。 |
| `TKsupportA_chi`（组建装甲团） | 日期未到 | 条件本会通过，但**原版不登记** | `SF_Kuomintang_Army.txt:5` 起首即是裸 `SOVWCHI_chi`，第 75 行的装甲团仍在顶层，第 142 行才有类别块。不能为它补包裹、用顶层通配符或只设旗假装成功。即使另作修复，事件 `SF_KuomintangArmy.txt:48` 的 553 选项要求 `load_oob = "CHI_TK_SupportA.txt"`；现有原编制首行的 division 缺闭合（Dillen 装配拒绝非结构化源）。 |

**输入与排除。** 参考安装 `原版测试/钢铁雄心3荣光时刻402汉化版/hoi3/tfh/mod/Shower of Flowers5.mod` 明确 `replace_path = "decisions"`，不并入 vanilla 决议。逐文件检查替换目录全部 62 个 TXT，含非 SF 文件、顶层条目和无主体 tag 的条件，不按文件名或是否出现字符串 CHI 筛选。除介绍文件和下述三个括号损坏文件外，244 个类别内决议块均有主体 tag 条件（包括 OR 及排除 tag）。未发现额外可确认的无 tag 通用原决议：

- `Specials.txt:673` 的 `prepare_for_war` 明文 `not = { tag = CHI }`，且要求和平；不能借用 TFH 基础版的同名定义。`SF_Korean.txt` 的多国 OR 虽含 CHI，却要求对日作战。`NewCoreNativeEffectProbe.txt` 的三个无 tag 交互仅在 Dillen 验收数据中。
- `SF_Xian_Incident.txt` 的主体是 CDB、CXB、CSC/CXK/CSY/CJC 或 JAP；`CHI = { country_event = … }` 是收件方，不是主体。`SF_Liangguang_Shibian.txt` 四个主体是 CHC、CDB、CJC、CSD，均非 CHI。
- `Chinesecivilwar.txt:6` 起 CHI 与 CHC 交战，1936.12.12 才移出；`SinoJapaneseWar.txt` 中 CHI 直到 1937.7.7 才参战。1936 的华北项还缺 `independent_CJD`（JAP 国旗）、`JAP_invassion_northChina_Heibei`（CHI 国旗）与 `JAP_slef_northChina`（全局）；仅有 `JAP_invassion_northChina` 不等价。北平 4979、天津 5018 两期分别由 CRH、CJC 控制；统一决议所需的 8955 两期均由 SIK 控制。
- `SF_China_liberate_war.txt` 的 `not = (` 和错位括号会把 `effect`、`ai_will_do` 暴露成类别子项；`SF_Poland.txt` 将华沙起义的 POL 条件错套在第二层 `potential`；`SF_Korea_war.txt` 有未闭合块。原引擎对损坏语料是否露出无名/空效果行，未做实窗裁决。不把它们当作有原名、完整效果的通用决议。

复查入口：`Dillen-Game/common/bookmarks.txt:23`、`history/countries/CHI - Nationalist China.txt:127`、`history/countries/JAP - Japan.txt:259`、`history/provinces/china/5725 - Changting.txt`、`history/provinces/china/5494 - Nanjing.txt`、`history/diplomacy/PuppetStates.txt`（后三类路径均相对 `Dillen-Game`）。两份待挂原文与参考 MOD 除 CRLF/LF 外一致；称名直接使用 `localisation/SF_major_event.csv` 的原键与描述。

参考 EXE SHA-256：`a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。在 `hoi3_code/_ghidra/export`，`tokens.tsv:1666` 起分别为 political/diplomatic 类别；`listing/0099.asm:13450` 起只接受这两个 token，其他顶层键跳向报错，`:13652` 有 “Corrupt Decision Table Entry”。`decomp/0099/00998e30.c:339` 可见出当前文件循环，不搜后面的类别补救。`CNotTrigger` 的求值见 `decomp/009d/009d12c0.c:13`：任一子句为真即返回假，故布局用 `logical_none = not`。

**交接（尚未挂载）。** 在 `native_new_deal` 的现有 `decisions` 虚拟前缀下各加一对文件；仅选以下三个原 ID，不通配同文件的其他决议。

| 原始 TXT | 新 layout | 程序（前缀 `dillen.decisions::`） |
| --- | --- | --- |
| `SF_Anti_koumingtang.txt`（UTF-8） | `chi_opening_nanchang.dsource` | `NanChang_war_JiangXi_Commist` |
| `SF_kmt_revolution.txt`（GBK） | `chi_opening_army_reforms.dsource` | `chi_army_revolution`、`chi_army_revolution2` |

三项原效果均不直接调用事件。不加 event whitelist、编制、GUI 或本地化文件；也未启用后续会读取这些旗标的独立事件。长城参战的 `12210 → 190020` 属后续战役，而非开局依赖。

集成后，从仓库根目录按日期单独运行，例如 `Project-Dillen/build-render/apps/game/Release/dillen_game.exe --player CHI --date 1933.1.1 --history-check Project-Dillen/tests/data/player_opening_decisions.tsv`；另测表中两次 1.2、1936.1.1、1933.4.15/16。表内 `visible no` 要求已登记，故不为未登记的装甲团写这种断言。`submit committed` 检查真实按钮提交后恢复基线；若手工验收不回滚，应额外检查置旗后原项消失、南昌执行后 CHI/CHC 停战。阈值样例使用指定日期的原始历史，不假设从 1 月推演到 4 月时 AI 一定维持同一局势。
