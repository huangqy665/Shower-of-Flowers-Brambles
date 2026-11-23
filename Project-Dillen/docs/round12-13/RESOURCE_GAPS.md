# 合并轮：supplies / fuel / money 开局产量缺口

## 本批冻结状态（2026-11-20，优先于下文旧状态）

- IC 地方损伤、建筑系数、已解析地方/非核心修正、全国现有来源和科技已进入实际算式。
  完整基础 IC 与部分来源计算分开，未建模租借/参考扣减账本不封锁现有 IC。
- supplies 已有需求、六槽 Q15、有效修正、毛产量及最终缺库存×30生产者；
  startup_production 已直接调用，历史显式零保留，缺数据不创建库存键。
- 战略资源求值实际记录日期，按相关字段判定缺口，不因无关资源缺口封锁全部产量。
- 已修失败重试：补给只有保留/入库成功才 initialized=yes；
  外层三库存未齐可重试，兼容旧失败标记，money/fuel 补缺机会不削弱。
- 真正未闭合：和平非零现役军队的有效中立度/最大威胁投影；
  预备役动员状态、借调分支；部分非核心/占领/叛乱风险来源。
  参考规则已知，不需要用户猜比例，也不能把这些缺机制写成零。
- 非零省份 money 支路、完整参考扣减/能源转换/租借、日调度 Q15 消费未闭合；
  首次 fuel 已确认规则不变，无需再询问库存门禁。
- 两个 attach、三个 schema、四个包摘要由主代理集成，见 TOPBAR_CAPACITY_CONTRACT.md。
  本批未跑测试/构建/游戏，未改 Kernel；真世界八国结果由主代理集中记录。

以下保留先前调查记录，旧“supplies 无 producer”及失败初始化描述以本段和
STARTUP_PRODUCTION_EVIDENCE.md 第8节为准。

初始调查：2026-11-19；初始化结论更新：2026-11-20。旧调查是静态核对，不是执行验收；本批完整调用点复核见 `STARTUP_PRODUCTION_EVIDENCE.md`，构建与窗口结果另记游戏开发概览。

## 2026-11-20 更正与已确认规则

- 工业 money 的乘法输入是基础 IC，不是消费品份额；可用 IC 是外层执行门禁。不能再将“缺消费品分配”列为 money 的直接阻塞。国家 money 总产量还需省份产出与实际修正来源。
- 新局六个工业槽的原生分配已经查明：消费品取实际需求份额，其余五槽等分剩余份额，保留定点截断；尚缺的是需求和产量输入，不再询问任意分配比例。
- 用户已明确燃料首次规则：历史值优先；缺失时采用**无燃料库存门禁的炼油能力×30**，仍受原油、IC、科技及修正约束。该规则不扣原油、不发放一天产出；随后日结算仍使用原有库存门禁。以下旧条目中“首次门禁规则未确定”已被此项取代。
- 顶栏只显示成功查询的当前权威值。已知零与缺失分开；没有完整来源时显示缺口通知，不能通过界面补零、调用一天结算或恢复旧赠予来解除缺口。

## 1. 已定规则与结论

- 历史显式库存优先；仅对缺失库存使用**已定义、输入完整的国家开局产量 × 30**。不能把库存、净收支、日结算回执或构造默认值当作产量。
- **supplies 与工业 money 的产量计算没有读取本资源库存的固有必要。** money 的独立声明入口已新增；supplies 的开局需求、分配及完整输入仍未接齐，不是需要另猜一个倍率。
- **fuel 的日结算有库存依赖，首次补缺采用用户另定的无库存门禁能力。** 两条路径分开，不能临时写 fuel=0 后调用一天结算。
- 当前没有可以不补输入、直接为所有国家提供这三项缺省库存的完整路径。缺失继续具名保留；本报告不代表真实世界启动或产量验收通过。

## 2. 逐项对照

| 项目 | 已有入口与可复用部分 | 仍缺输入 / 不能复用为初值的部分 |
| --- | --- | --- |
| supplies | 参考 `0051AA80 → 0051ADD0`：分配份额、可用 IC、`IC_TO_SUPPLIES`、科技和修正、槽效率，按 Q15 顺序计算。Dillen 已在日更新中声明这段算式，可拆成不扣资源、不入库的产量读取。见 S1、D1。 | 没有明确开局 `allocation.supplies_share`；需要可追溯的开局有效 / 可用 IC、有效科技与修正、分配效率。现有日结算要求 supplies 已有库存，属于“计算与入库绑在一起”的依赖，不应通过补零或执行一天来绕开。 |
| money | `00518C50 → 00518F00` 实参为基础 IC，与 `IC_TO_MONEY`、`global_money` 按定点顺序计算；可用 IC 仅作外层门禁。新增 `startup_production` 声明，并绑定省份 money 历史以核实零基数。 | 真实基础 IC、完整相关修正仍可能未知；非零省份 money 产出支路尚未接通。旧 IC 赠予不是毛产量，缺输入不填库存。 |
| fuel | `startup_production` 实现首次无库存门禁能力×30；既有 `refine_supply_fuel` 保留日结算门禁及扣原油。两者不互相冒充。 | 正原油情形仍要求已计算 IC、科技和相关修正；原油显式零可证明零产出，原油缺失不可。日结算部分分支仍缺八项原油收入生产者；这不是首次规则未确定。 |

## 3. 可以无环推进的最小路径

1. 先使用已批准的省份初值规则，得到有完整来源的 energy / metal / rare_materials / crude_oil 库存；其中有缺口的国家继续保留缺口。
2. 从现有建筑、控制关系、科技和修正读取中拆出**指定日期 IC 计算**；再使用已有资源约束计算可用 IC。`daily.dalgorithm:1616` 的可用 IC 读取 energy、metal、rare_materials，不读取 supplies / money / fuel，因而这条依赖可以在三项初值之前完成。不能读取 `daily.available_ic` 的构造默认 0 代替计算。
3. supplies 按已证开局需求分配；money 不依赖消费品份额。各自输入齐备后计算毛产量并乘 30 补缺失库存，输入不足保留具名缺口。
4. 产量计算与结算分开：不推进 tick、不扣工业资源、不发放一天产出、不调用补给运输，也不复用旧开局赠予。完整路径应保留输入来源与初始化日期；只在新局执行，读档不重算。

这是声明层可继续实现的无环拆分，不是已完成的 producer。`normal_distribution_factor=1`、`ic_to_supplies=7`、`ic_to_money=0.08` 已在内容配置中存在，可复用；它们不能补足未知分配或未知 IC。

## 4. fuel 的日结算依赖与首次规则

旧依赖环是 `缺失 fuel 库存 → 炼油是否允许 → 开局 fuel 产量 → ×30 → fuel 库存`；现由用户确认的首次无库存门禁能力规则打断。

- 已有显式 fuel 时，这项初值本来就应保留，不能为执行炼油再覆盖它。
- 参考门禁包括燃料库存上限、燃料与 365 天原油收入的比较，以及原油库存是否达到燃料的一半。已知 fuel 且 `crude_oil >= fuel / 2` 时，现有声明有不依赖收入项的计算分支；这不解决 **fuel 缺失** 的情况。
- 收入分支要求 `home / convoyed_in / repayment / traded_for / conversion / vassal_transfer / back / exile_transfer` 八项与当前日期一致。这些输入用于参考门禁，不是新的燃料毛产量；不得把它们或任意净收支直接乘 30。
- `record_refinery_available_ic` 只是复制已经算出的日更新 IC 并记录日期，不会生成开局 IC；`refinery_receipt` 也是结算结果，不是独立 producer。
- 首次循环边界已确认；后续仍须补齐日结算真实收入生产者。不能因此删除日门禁或把未提供的库存当零。

## 5. 证据位置

以下代码路径均相对仓库根目录；行号对应本次只读核对。逆向结论来自既有静态证据，样本 SHA-256：`a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`，不声称进行了新的运行时验证。

- **S1 补给**：`hoi3_code/world_construction_2026-10-15/phase_04/economy_daily.txt:69`；保留导出 `hoi3_code/_ghidra/export/decomp/0051/0051add0.c:16`。毛产量与后续按网络分配 / 库存入账分别记录，不能把省份分配份额再当独立产出。
- **S2 金钱**：`hoi3_code/world_construction_2026-10-15/phase_05/politics.txt:17`；保留导出 `hoi3_code/_ghidra/export/decomp/0051/00518f00.c:12`。导出在投入乘积上做非负处理，随后逐步定点乘系数 / 修正；不能仅凭摘要改成任意最终截断公式。省份支路见 `hoi3_code/world_construction_2026-10-15/phase_07/economy_politics.txt:88`，其中还明确记载了 money / fuel 全国修正索引错位，不能无说明照搬该错误。
- **S3 燃料**：`hoi3_code/world_construction_2026-10-15/phase_07/economy_politics.txt:108`；保留导出 `hoi3_code/_ghidra/export/decomp/004f/004f19f0.c:37`（库存 / 收入门禁）、`hoi3_code/_ghidra/export/decomp/004f/004f19f0.c:87`（IC 限额与原油）、`hoi3_code/_ghidra/export/decomp/004f/004f19f0.c:112`（扣原油、科技 / 修正和产出）。
- **D1 补给声明**：`Dillen-Game/units/native/supply_accounting.dsource:15` 仅由显式命令写 supplies_share；`Dillen-Game/country/mechanisms/algorithms/daily.dalgorithm:1967` 起检查分配、库存与其他输入，`:2053` 起计算，`:2080` 入库，`:2081` 初始化回执中的 fuel=0。此处零不是炼油判断结果。
- **D2 配置与旧赠予**：`Dillen-Game/common/static/definitions/supply.dstatic:4`；`Dillen-Game/country/contracts/components/supply_country.dcomponent:4` 的 allocation 默认空；`Dillen-Game/country/contracts/components/daily.dcomponent:4` 的 IC 默认零；`Dillen-Game/country/native/initialization/supply_startup.dsource:170` 的 money 是 `normal_newgame_004D6230` 赠予。该旧入口虽已冻结，但不在当前 `Dillen-Game/country/native/rulesets/native_world.druleset:239` 的初始程序序列中，不能为填本次缺口而改用它。
- **D3 炼油声明**：`Dillen-Game/country/native/initialization/supply_sources.dsource:5`（复制日 IC）、`Dillen-Game/country/native/initialization/supply_sources.dsource:14`（炼油）、`Dillen-Game/country/native/initialization/supply_sources.dsource:119`（八项收入）、`Dillen-Game/country/native/initialization/supply_sources.dsource:182`（收入未形成的具名缺口）、`Dillen-Game/country/native/initialization/supply_sources.dsource:211`（实际结算）。
- **D4 已有输入刷新不是完整 producer**：`Dillen-Game/country/native/initialization/supply_sources.dsource:303` 刷新建筑、修正等来源；`:428` 起仅在受控省份 local IC 数据及日期完整时汇总 basic_ic。它不自动产生消费品分配，也不等同于日更新的 available_ic。可用 IC 的资源约束见 `Dillen-Game/country/mechanisms/algorithms/daily.dalgorithm:1616`。

## 6. 本报告不改变的事项

不改变已确认的 ×30、历史优先、manpower / dissent 默认 0。后续初始化接线已同步来源回执和包摘要；未完成输入仍保留缺口，不将前次失败或中止的启动记为通过。集中构建与真实运行结果见游戏开发概览本批报告。

## 7. 2026-11-20 省份图片区资源核对（更换前快照）

- 更换前的`presentation/gfx/interface/prov_pictures` 有30张真实 `provimg_<源ID>.dds`，均为256×180；1154个 `._provimg_*.dds` 是AppleDouble元数据，不是可解码图片，不能计作图片资源。
- 原 `province_interface.gui` 的图片区为 `terrain`，原缺省Sprite为 `GFX_terrainimg_plains`（256×152）；原GUI/GFX、DDS和布局不改写。
- 已有参考导出 `006de5f0.c` 与 `0072e710.c` 表明专图缺失后会取实际地形图；当前权威 `dillen.map.geography` 没有地形类别字段。不能把原GUI缺省图解释为所有省份均是平原，也不能把地图显示分类偷偷写成新权威规则。
- 用户获知实际资源情况后明确要求“先不做这块接入”。本批撤回新增的省份专图GFX登记与图片绑定，保留原资源和明确未接状态，不新增平原默认图或猜地形回退；本批仅验收地图拖动与建筑图标尺寸修复。

### 后续实进程对照纠正

- 30张专图不是全部省份图片来源。已对照运行中的相同SHA参考版本：普通省份走 `province_interface.gfx` 的 `GFX_terrainimg_*`，图片实际位于 `presentation/gfx/interface/prov_terrain_*.dds`，不是 `prov_pictures`。杭州5639使用 `prov_terrain_hills.dds`，与运行版资源哈希相同。西峰9202没有专图，但本次未核实其实际地形，不猜具体回退图。
- 本次省份GFX的47处、选国所用 `temp_frontend.gfx` 的80处纹理引用均能解析；相关界面的失败不能归咎于普遍缺图片。旧 `core.gfx` 的 `event_bg.tga` 缺文件，但不属于本次省份／选国路径；不动已正常Event模板。
- 此阶段图片暂停接入，后续新资源与专图接入状态以下节为准。权威地形回退、天气等数据缺口，与纹理文件缺失分别记录。证据及观察边界见 `NATIVE_PROVINCE_AND_START_REFERENCE.md`。

### 新资源与当前接线（2026-11-20）

- 用户更换后的1160张DDS均通过引擎实际解码：686张未压缩32位、392张DXT5、81张DXT1、1张DXT3，全部256×180；一份PDN编辑源不参与装载。专图已按`province.source_id`绑定原GUI控件，不改原图片内容。
- 1148张对应当前地图定义；以下12个专图ID不在当前`map/source/definition.csv`中：14194、14209、14212、14213、14214、14215、14225、14226、14230、14236、14263、14264。只登记差异，保留文件，不为图片新增省份。
- 缺专图省份已接`province.terrain`权威Query，再由原`GFX_terrainimg_*`解析地形图片；11类纹理均存在。缺地形或GFX/纹理时仍明确诊断，不复用上一省图片、不统一按平原。初始化与来源核对见`NATIVE_TERRAIN_AUTHORITY.md`。
