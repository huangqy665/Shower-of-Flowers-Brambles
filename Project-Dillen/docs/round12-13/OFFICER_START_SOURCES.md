# 玩家顶栏军官：1936.1.1 来源与集中验收

**实树补验（2026-11-28）：** 正式游戏在 1933、1936 两个书签完成八国顶栏读取、真实决议点击及重载测试。1933 CHI 已修正一个提前闭合的战区括号和两个省份数字后的间隔号，313 个现役叶均有兵种定义。1933 的军官池／需求为 14,592／24,320；1936 为 9,474／15,790。两者都是由部队算得的 60%，不是直接展示历史倍率。逐国结果、日志与窗口截图见[合并轮测试报告](../../../Project-Dillen游戏原生内容接入进度记录表.md#2026-11-28外交页的开局决议与顶栏实测)。

军官栏显示全国有效比率，不是历史 `officers_ratio`。旧正式窗口记录在 `Project-Dillen/build-render/player-integration-world.log`：第 140 行 CHI 60%，其余七国在各自的 `PLAYER_TOPBAR_COUNTRY ... officers` 行不可用。下表是本次按当日国家历史、选中的 **Dillen** 编制及兵种定义逐叶复算的开局预期，不是新的窗口、存档或整机实测。

| 国家 | 选中 OOB 状态 | 已定型叶 / 全部叶 | 初始总池 | 原始需求 | 顶栏 |
|---|---|---:|---:|---:|---:|
| CHI | 完整，原有定义已齐 | 247 / 247 | 9,474 | 15,790 | 60% |
| ENG | 完整，补 2 个廓尔喀团的同一类型 | 274 / 274 | 12,015 | 12,015 | 100% |
| JAP | 完整，补 30 个团的 5 种类型 | 443 / 443 | 30,540 | 30,540 | 100% |
| GER、USA、FRA | `invalid_source`，各自的国家历史选中了结构无效的编制 | — | — | — | 缺失 |
| SOV、ITA | `missing_source`，选中的两份 1936 文件不在 Dillen 历史层 | — | — | — | 缺失 |

**为何英日可恢复。** `Dillen-Game/history/units/ENG_1936.txt:278`、`:285` 的两个 `gurkha_brigade` 各需 130；补前已知 11,755，不能当作总需求。日本编制中 `engineer_brigade` 19、`armored_car_brigade` 2、`light_armor_brigade` 4、`motorized_brigade` 4，各需 100；`marine_brigade` 1，需 130；原已知 27,510。六份定义逐一取自本地 `hoi3/tfh/units/` 的同名文件（廓尔喀文件名 `Gurkha_brigade.txt`），不是为军官数制造的占位兵种。核对了完整赋值与现有单位 Schema；仅行尾和尾部空白正规化。历史类型按定义根键而非文件名匹配：`transport_ship` 原已在 `units/transport.txt`。三国均无显式历史池、无选中外借标记，无正需求的支援叶被初始强度／组织度筛掉。

**为何另五国不恢复。** 逐标记排除引号、注释后，三个已选文件在 EOF 仍有未闭合块（GER、FRA 从第 1 行的 theatre 开始，USA 从第 2 行开始；这不证明应在 EOF 自动补括号）。现有装配器只给完整结构生成节点和 `node_count`。不换用 TFH 同名的另一套 OOB，不从坏文件抓取能读的几行冒充完整军队。GER 的历史倍率 1.5 仍可知，但不能据此发布 140%，更不能倒算池。SOV、ITA 后建的总部即使存在，也不能补出失载的原编制。

## 来源与字段

- 复核的修改版 `hoi3/hoi3_tfh.exe` SHA-256：`a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。以下地址是静态证据，不是此轮原版运行观测。已有导出 `hoi3_code/_ghidra/export/tokens.tsv` 的 0x542 / 0x543，配合 `005F16A0 → 00417C50`（池 +C4）与 `005F1A00`（倍率 +1C），区分历史 `officers` 与 `officers_ratio`。`OpenHOI3-main/lib/OpenHOI3.Content/History/CCountryHistory.cs:298` 亦分开读取两者。新增映射只将显式、按日期选中的池记入 `history_amounts.pool`；书签原文未声明时该成员不存在。
- 初始加池：`hoi3_code/world_construction_2026-10-15/run_01/readable/099_adapting_history_assembly.txt` 的 0065B651–0065B71D 逐建制读聚合 +118，再按非零历史倍率缩放、截去千分位以下部分、加到已有池。选中且已解析的历史中，倍率为零／未指定时，`initialization_ratio=1` 是**单位贡献倍率**，不是全国比率。`OpenHOI3-main/lib/OpenHOI3.Sim/Units/CUnits.cs:244`、`:278` 区分按建制加池和逐叶需求：无正面宽度的陆军支援叶只有强度 ≥ 0.1 且组织度 ≥ 1 才贡献初始池；舰艇和航空叶不走这个门。只依赖当前军事初始化确实提供的属性；显式负池的逐建制钳位顺序未复现，保留历史输入，暂不发布总池。
- 全国需求与比率：`hoi3_code/_ghidra/export/decomp/0050/005004f0.c`、`0041/00417c80.c`；`OpenHOI3-main/lib/OpenHOI3.Sim/Units/COfficers.cs:23`。需求统计包括弱支援叶；比率是池 / **已归属的全国需求**，受 `MAX_OFFICERS` 限制（`Dillen-Game/common/defines.lua:232`）。只在需求确知为零时才独立得到 1；未知分母不是零。Dillen 输出字段保留既有 Decimal 精度，不声称任意分数比率都与原二进制逐千分位一致。
- 完整 manifest 且实有节点数吻合才记 `oob_part_count`。有效类型的叶给出 `oob_typed_count` 和 `oob_known_required`（已知小计）；全部叶通过才有 `oob_raw_required`。合法兵种定义省略 officers 用已证构造零（00482350），不能用它代替缺失定义。外借归属未闭合时，本国 OOB 原始需求和可证的初始池仍保留，`required`、`ratio` 不以本地小计替代。同阵营他国编制中指名的出借国也保护。`initialized=yes` 仍表示完整可供转移／刷新，不表示“曾读到任一数值”。
- 后建总部不是历史赠池。后置入口只从实际 `origin=startup_theatre` 的 regiment、所属国家、theatre 父关系及兵种定义记录 `startup_theatre_part_count`、`startup_theatre_required`。没有实际叶则不写 0。完整国家如需刷新，只重算当前需求和比率、不加池；缺原始 OOB 的国家即使有一旅需求 100 也只发布独立小计，不填全国字段。不含每日训练、完整远征军归属或部署队列的小时重算。

## 注册与可测条件

1. 已有层 `native_unit_content` 的根 `*.txt` 和 `native/*.dsource` / `native/*.txt` 覆盖六个兵种、`units/native/source_layout.dsource` 中六个唯一 alias 以及 `units/native/officers.dsource` / `officers.txt`。复用 `dillen.country.officers` v1 及原有国家挂载；`native_history` 已覆盖 `history/countries/source_layout.dsource`。不需注册第二个来源层、GUI 查询、国家组件或初始世界实体。
2. 保留 `dillen.officers.initialization::initialize` 在历史装配、`dillen.force.initialization::military` 后、生成战区前。另在 `required_context_programs` 登记 `dillen.officers.initialization::after_startup_theatre`，在 `initial_world_programs` 紧随实际的 `dillen.force.startup_theatre::initialize` 调用，主体 `dillen.world.state`。不要用第二次初始赠池代替此调用。
3. 集成方统一刷新本支涉及的 `dillen.unit.contracts`、`dillen.unit.native`、`dillen.history.native`；root 登记另计其所属 `dillen.country.native`。这些摘要与 root 均未由军官支线修改。按完整合并后的树冻结，不能沿用旧摘要。本支不需要独立构建。
4. 源级检查：八国逐叶复算；六份完整定义与各级 Schema 字段；显式池、弱支援、部分未定型、真零需求、负历史倍率、同阵营借出／借入、二次后置不加池等边界。现有 Release `native_semantic_binding_probe` 通过。更宽的既有 `native_source_layout_probe` 在无关 `decisions/chi_opening.dsource:18` 的 `logical_none` 属性退出，未当作通过。未单独构建或运行正式八国世界。
5. 摘要冻结后即可从 **新建** 1936.1.1 世界集中验收：对照上表检查三国的池、需求、总比率和其余五国的缺项；对 SOV/ITA 只在实有新增总部时检查独立小计；保存重载后逐项一致。不要拿旧存档或三个国家的静态结果代表整机验收。
