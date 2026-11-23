# 外交与间谍池接线契约

政治池内容接线契约
日期：2026-11-20；初始化、历史映射、每日调用及顶栏已集成；完整增长输入生产者仍有缺口。

一、边界与权威接口

专属组件与规则已注册并挂接国家；历史映射、启动序列和每日入口已接入，
顶栏读取唯一库存。未修改 Kernel、地图或 hoi3_code，不创建第二套资源库存。

库存唯一权威仍为 dillen.country.stockpiles.amounts 的两个可选 Decimal 键：
  diplo_influence：外交影响力，普通游戏单位，不是原生乘 1000 的整数。
  spies：可用/未派出的间谍池，保留小数；不是 country+1160 中已部署间谍的总数。
缺键代表不可用，不是零。显式历史 0.0 必须保留。专属组件只存输入、初始化证据和日更新回执，
不创建第二份可供 GUI 读取的库存。work 是内部临时状态，正常日更新结束清空。

dillen.country.political_pools.initialization[池名]：
  initialized=yes + status=preserved_existing_pool：保留原有 Decimal，并记录对应历史字段证据。
  initialized=yes + status=computed_base_ic：外交初值已算，附 base_ic、amount、source。
  initialized=no + status=missing_base_ic：base_ic_known!=yes 或尚无有效 base_ic，不补零，可在依赖就绪后重试。
  initialized=no + status=missing_startup_spy_inputs：新局最终间谍池未闭合，仍不写 spies。
初始化完成的单个池不再重置，失败的池可重试。初始快照不是当前余额。
本初始化只遍历 active=yes 且 source_tag!=REB 的国家。

二、外交新局初值与历史优先

证据均限于现有 hoi3_code 资料所绑定的样本：
  hoi3_tfh.exe SHA256 a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47。
本轮未重新读取或运行该可执行文件；这些是静态快照结论，不是当前二进制或运行态验证。

hoi3_code/_ghidra/export/decomp/004d/004d6230.c:609：
  param_1[0x2a2] = ((int)param_1[0x183] / 5) * 1000。
listing/004d.asm 的 004D70EE..004D7108 明确读 country+60C、整除 5、乘 1000、写 country+A88。
因此 Dillen Decimal = floor(daily.base_ic / 5)，而非 base_ic/5 的连续小数，也不再乘 1000。
仅在 daily.base_ic_known=yes 时读取 IC 代理的 daily.base_ic，并继续要求其存在且非负；
不使用 ic、available_ic、capacity_known 作为替代。base_ic_known=no 时即使残留合法旧数值也不初始化外交池。
capacity_known 是可用 IC 的资源约束信息，不代替 base_ic_known，也不能阻止已知 base_ic 的外交初值。
Decimal optional 不通过写 null 清除；失效时只将 base_ic_known 置 no。本模块不修改 IC 状态。

原生 004D6230 直接赋值；“显式历史/已有池优先”是本次用户要求的 Dillen 合并策略，
不能把原生读档读取器误称为原生历史初值覆盖顺序。
field_dict/country_004ccda0.tsv：token 0x6CE=diplo_influence，0x272=spies。
listing/004c.asm：004CE7C1 -> country+A88；004CD02A -> country+1170。
导入器必须先完成所选日期的历史应用，再调初始化；本模块不自行解析或选择历史文件。

三、为何没有把间谍构造零当作完整开局

1. decomp/004c/004c8a40.c:709 与 listing/004c.asm:004C9AD1 证明构造时 country+1170=0。
2. decomp/004d/004d6230.c:610 后的间谍初始化写的是 country+1160 的目标国记录，
   每条 0xF8 字节，按关系、阵营、意识形态等计算部署数；不是可用池 +1170。
3. decomp/0065/0065a2b0.c:2234 一带 / listing/0065.asm:0065C1E9..0065C21E：
   国家适配还遍历领导力四槽并执行 vf+0。汇编证实此处传入领导力量为 0，
   不能把它算成一次有产量的日增长；但谍报槽仍执行派出逻辑，可能消费已有可用池。
4. decomp/0068/00682c20.c:97 附近与 listing/0068.asm:00682E1A：
   后续启动处理对 country+44 为真的国家调用 004DA530 国家日更新。
   decomp/004d/004da530.c:952 一带再用 +BD8 的总领导力执行四槽。
5. decomp/0051/0051ed00.c:45 先增加 +1170，随后按目标优先级/容量分配，
   :159 附近再扣除派出量。因此构造零不等于适配完成后的剩余池。

完整缺口：所选开局的四槽有效份额、+BD8 权威总领导力、country+44 的参与状态、
各目标部署量/优先级/上限与遍历游标、启动期日结算次数及顺序。
没有这些输入就不能给所有新局国家宣称 spies=0.0，也不能把已部署间谍合计当作可用池。
本交付只保留历史/已有 spies；未恢复的终态留缺键并给出明确状态。
外交这里交付的是已证初值，不声称已重放全部原生启动期外交收支。

四、日更新接口与必要输入生产者

调用：
  apply_effect = { library = game.country.political_pools operator = update_political_pools
                   target = country argument = 当前非负日序号 }
日序号由现有日调度提供，必须随日期单调递增；同一天重复执行不会重复入账。
本算子没有注册每日事件、没有运行 AI、没有创建份额，也不直接信任 daily.leadership 默认值。

先写 dillen.country.political_pools.inputs[池名] 为对象：
  day                 Integer，与调用日序号一致。
  source              非空 String，生产者及来源标识。
  opening_pool        Decimal，必须等于调用前该池余额，防止陈旧输入重复使用。
  leadership          Decimal，当前权威 country+BD8 等价值，已完成修正和共享科技扣减。
  share_q15           Integer，槽的原生 Q15 份额，范围 0..32768。
  efficiency_q15      Integer，槽的原生 Q15 效率，非负；1.0 对应 32768，不能缺省猜测。
spies 还必须有：
  distribution_complete Boolean，明确为 yes。
  dispatched            非负 Integer，本次增加后由权威分配器算出的实际派出人数。

输入来源与尚需集成的生产者：
- 份额：004CCDA0 case 0x49B -> 004613F0 -> 004C88F0 读取并应用 leadership 列表；
  country+5E4 顺序是 [军官、外交、谍报、科研]，槽+8/+C 为 Q15 份额。
  运行时 CChangeLeadershipCommand.vf+18=005575B0 按同一顺序写槽份额。
  Dillen-Game/scripts/ai_tech_minister.lua 的 BalanceLeadershipSliders 也可发此命令，
  这里只列出来源，绝不调用它或把它当作玩家自动分配。
  本批只读复核：history/countries/source_layout.dsource 已有 diplo_influence/spies 的 Decimal 映射，
  尚未找到 leadership 四槽映射。research_allocation 是现有科研预算，不是其余槽的剩余份额生产者。
- 效率：004C8A40 的四槽构造代码（:914 起）明确 +10=32768、+14=0，合成 Q15 初始 1.0；
  同时份额构造为 0，但不能用构造状态覆盖所选历史或后续命令后的最终份额。
  生产者须显式提供当前槽值，缺输入就阻止本次更新。
- 总领导力：004D9170 遍历控制省份，累加
  max(0,(province leadership + local_leadership) * max(0,1+local_leadership_modifier))，
  加 global_leadership，再乘 (1+global_leadership_modifier+technology leadership_gain)，
  至少 1.0；按 SHARE_TECH_LEADERSHIP_COST 与共享科技记录扣费，必要时取消记录。
  运算按原生千分整数分步截断。修正索引 32..35 见 export/modifier_table.tsv。
  当前 daily.dalgorithm 的 base global_leadership + 省份基础 leadership 求和未闭合这些修正和扣费，
  不能将其直接标成权威并填入本接口。本模块不另做不完整的总领导力生产者。
- 转换率：phase_05/politics.txt 第五节；decomp/0051/0051e4b0.c、0051ed00.c；
  当前 Dillen-Game/common/defines.lua 的 LEADERSHIP_TO_DIPLOMACY=0.5、LEADERSHIP_TO_SPIES=0.15。
  专属静态规则存为整数 500/150（千分单位）；未自动绑定 defines.lua，改配置时须同步规则。
- 派出量：0051ED00 的后半段；目标 country+1160 记录、MAX_NUMBER_OF_SPIES、
  达到上限 70% 时降低一档的优先级、3..1 档位顺序和各档游标。
  它是派出机制，不是 AI 修改优先级。调用者必须按“原池+本次产量”计算实际派出量，
  并与目标国记录更新在同一权威事务提交；不得只为解除门控填 dispatched=0。
  当前未接生产者，因此非历史间谍池及完整间谍日结算仍不宣称已完成。

日增长按 Q15/千分整数逐段换算，而非一次浮点乘积：
  leadership_milli=floor(leadership*1000)
  leadership_q15=floor(leadership_milli*32768/1000)
  allocated_q15=floor(share_q15*leadership_q15/32768)
  allocated_q15=floor(allocated_q15*efficiency_q15/32768)
  diplomacy_rate_q15=floor(diplomacy_rate_milli*32768/1000)
  diplomacy_gain_milli=floor(floor(allocated_q15*diplomacy_rate_q15/32768)*1000/32768)
  spies_gain_milli=floor(floor(allocated_q15*1000/32768)*espionage_rate_milli/1000)
  diplomacy_after=max(0,before+diplomacy_gain_milli/1000)
  spies_after=before+spies_gain_milli/1000-dispatched

只在现有库存与全部输入均有效时更新对应池，不从零合成缺失池。
间谍分配输入尚未就绪时记录 gain，但不把纯毛产量写成顶栏可用余额。
派出量不得超过 floor(before+gain)。本模块不写目标国记录。
daily[池名].status 为 missing_pool_or_allocation_inputs、invalid_or_stale_inputs、
awaiting_spy_distribution 或 applied；成功回执含 day/before/gain/after/input。
last_days[池名] 仅在成功入账时推进；缺输入可同日重试，成功后同日或更早日期无效果。
不要在 daily 调度后再用启动初始化重新填池；回放/读档沿用已有池与 last_days。

五、顶栏与集成位置

topbar leadership_number 不是领导力池：
  export/strings.tsv:7653 的字符串 VA=015CBD24；
  listing/006c.asm:006CB16E 选中该控件，006CB194 读 country+D4；
  decomp/006c/006c9fa0.c:792 附近乘 100 得到百分比。
  country+BD8 才是总领导力。顶栏应绑定已有 dillen.country.officers.ratio，
  例如 ratio=1.2 -> 120%，且依据 officers.status/initialized 判断是否已知。

集成约束（前3项及第5项已接入；第4项已接每日入口，完整输入生产者尚缺）：
1. 注册 political_pools.dcomponent、political_pools.ddefschema、political_pools.dstatic 与 dsource；
   把专属组件挂到国家。不要给 stockpiles.amounts 两个键增加默认零。
2. 在所选日期历史应用中映射 Decimal：
   source=diplo_influence -> component=dillen.country.stockpiles target=amounts member=diplo_influence member_kind=decimal；
   source=spies -> 同组件 target=amounts member=spies member_kind=decimal。
   所选历史没有该字段时不写键；遵守现有日期选择和来源证据机制。
3. 在 ruleset 的必需交互清单与启动程序序列中接
   dillen.country.political_pools::initialize（world.state），放在历史/lifecycle/IC 初始化之后、
   PlayerTopbarReadings 首次发布之前；外交推导要求 base_ic_known=yes，不要求资源约束 capacity_known 为真。
4. 每日权威领导力、槽值、目标分配输入准备之后调用 update_political_pools；
   缺生产者时可以调用并得到缺口回执，但不得补猜测值。首次初始化不会自动增长一次。
5. 顶栏显示/通知订阅 stockpiles.amounts 的对应键变动；军官比例订阅 officers.ratio 及其就绪状态。
   初始化/每日缺口说明读 political_pools.initialization/daily；不要把 inputs/work 变动当作余额变化。
   spies 缺键要显示不可用/缺数据，不能显示零，也不能按零触发“无可用间谍”通知。
   只在整个权威事务完成后发布顶栏读数，避免分配中间态。

六、专项测试要求

下列为完整边界用例清单，不代表逐项已经运行；本批实际执行的集中回归及真实世界初始化／幂等／重载检查见游戏开发概览。

T1 显式历史优先：diplo_influence=7.25、spies=2.5、base_ic=30、base_ic_known=no；
   初始化后仍为 7.25/2.5；显式 0.0 同样保留；非政治库存键完全不变。
T2 外交取整/Decimal：fixture 必须显式设置 base_ic_known=yes；
   缺外交键时 base_ic=0/4.999/5/29/30 -> 0.0/0.0/1.0/5.0/6.0。
   ic 或 available_ic 改成另一数不影响结果；capacity_known=no 不阻断已知 base_ic。
T3 外交未知：base_ic_known=no 且残留 base_ic=29.0 -> 外交键仍缺，missing_base_ic；
   同一国家将 base_ic_known 置 yes 后重试 -> Decimal 5.0。测试失效分支不得给 Decimal 字段写 null。
   另测新建实例未提供 base_ic，或 base_ic_known=yes 但 base_ic 为负，均保持缺键；
   补合法 base_ic 且 base_ic_known=yes 后可重试；已初始化后 IC 变化不重置余额或初始快照。
T4 间谍未知：无 spies 时即使构造默认零存在于原生证据，也不新增键；
   返回 missing_startup_spy_inputs。以后导入显式 spies 再重试，记录 preserved_existing_pool。
T5 缺输入/无自动分配：inputs={}、缺份额、缺效率、缺权威领导力或缺池，均不改余额；
   初始化不写任何 inputs；其他池有完整输入时可独立更新。
T6 已证增长：day=1、source=fixture、opening_pool=6.0、leadership=10.0、
   share_q15=8192、efficiency_q15=32768 -> 外交 7.25，gain=1.25。
   另以 spies=2.0 及相同投入、distribution_complete=yes、dispatched=1 -> 1.375，gain=0.375。
T7 间谍完整性：不提供分配确认/派出量或 dispatched>floor(before+gain)，余额和 last_days 不动；
   回执 awaiting_spy_distribution。显式完整且真实的 dispatched=0 才允许保留全部产量。
T8 输入新鲜度：day 不匹配、opening_pool 不匹配、source 空、share_q15<0 或 >32768、
   efficiency_q15<0，均不入账。错误值类型按 DSL 契约报错，不做隐式数值替代。
T9 幂等：同日成功重调以及倒序日期不再增长；首次缺输入可同日补齐重试；
   下一日只处理新的 day/opening_pool。非 active 国家和 REB 不改变。
T10 定点回归：leadership=1.0、share_q15=3277、efficiency_q15=32768：
    外交 gain=0.049（不是连续乘法的 0.050）；间谍毛产量=0.015。
T11 顶栏：ratio=1.2 且就绪显示 120%，不读 daily.leadership；
    缺 spies 与显式 spies=0.0 的显示和通知状态不同；成功入账触发对应权威读数通知。

七、2026-11-20 首次只读机制复核与阻塞交接（追加实现见第八节）

本节是保留静态证据的规则提取，不是生产者实现或验收通过声明。
本批只修改本契约；没有修改政治池组件、算子或静态规则，没有注册新入口，
没有写入 spies=0、dispatched=0 或 complete=yes。没有运行测试、构建或游戏。
现有外交初值、历史/已有池优先及有条件日更新接口保持原样；本次要求的完整补齐尚未完成。
以下地址仍仅绑定第二节记录的证据样本，不表示重新验证了当前可执行文件。

7.1 复用检查的实际结果

- Dillen-Game/technology/native 与 country/native/initialization/technology_effects.dsource
  已有科技等级到 technology.scalars.leadership_gain 的计算，后续必须复用，不能另建科技效果表。
  使用前须保证 catalog_ready、missing 和 source_levels 与当前 projects.levels 相符，不能只见键就当当前值。
- 本批在 Dillen-Game 的 dsource/dalgorithm/dcomponent/drelation/ddefschema 中，
  按 share_tech/share_technology/shared_tech/sharing/tech_shar 检索，未找到原生共享科技
  country+6F0..+6F4 的有序记录、接收方反向记录及取消算子。科技效果汇总不是共享科技扣费机制。
- Dillen-Game/espionage/ 的 mission/analyst 是 dossier 可见性、watches 关系与任务结果示例，
  不是 country+1160 的部署记录，也没有 +1170 余额或三个分档游标。
  country/native 的地下抵抗、陆海观察路径同样不能替代本分配器。
  这是上述当前内容范围内的检索结论，不宣称其它分支或后续并行交付不存在实现。
- country/native/initialization/modifier_inputs.dsource 仍明确保留
  controlled_province_modifiers、espionage_and_computed_modifiers 等未闭合来源。
  不能把基础 global_leadership、受控省份基础值与科技加成相加后直接提升为完整 +BD8。

7.2 已可明确提取的领导力与四槽规则

004D9170 的整数规则（decomp/004d/004d9170.c；修正索引见 modifier_table.tsv:33）：
  所有下列输入和中间量均为千分 Integer；div0 表示有符号整数除法向零截断。
  对每个控制省份 p，而不是每个拥有省份：
    factor_p = max(0, 1000 + local_leadership_modifier_p)
    contribution_p = max(0, div0((base_leadership_p + local_leadership_p) * factor_p, 1000))
  subtotal = sum(contribution_p) + country_global_leadership
  gross = max(1000, div0(subtotal *
           (1000 + country_global_leadership_modifier + technology_leadership_gain), 1000))
  共享科技收费/取消之后才能得到 net，net/1000.0 才是四节 leadership 的输入。
  不能把 floor 当作负数 div0 的通用替代；不能先对每一项加成做浮点求和再统一舍入。

共享科技取消不是简单 min(count, affordable)：
  listing/004d.asm:004D9372..004D9381 选择当前有序向量末项的目标国，再调用 00507C10。
  decomp/0050/00507c10.c 会移除对该目标国的匹配记录，并在接收方 +6A8 对应项
  确实指回供给国时清除反向记录；每次移除后重算记录数及成本，直到保留至少 1.0 领导力。
  因此不能只写一个扣费数、截断记录数量，或只删供给方记录。
  当前 defines.lua 的 SHARE_TECH_LEADERSHIP_COST=1.0；费用输入及记录顺序仍须来自同一权威状态。

四槽固定顺序是 officers/diplomacy/espionage/research：
  decomp/004c/004c8a40.c:914 起，份额低/高字均为 0，效率低字 32768、高字 0；
  谍报槽 +28/+2C/+30/+34 四个游标构造为 1，其中日分配实际使用 +34/+30/+2C。
  这些是构造规则，不是所选开局最终分配。
  004CCDA0 case 0x49B 在 004613F0 读取后，负份额先归零；大于 Q15 1.0 的值
  按百分数除以 100（listing/004c.asm:004CD832..004CD879），再按列表顺序交给 004C88F0。
  005575B0 则按命令顺序直接更新 Q15 份额，并在变化时调用槽 vf+10；不是从科研份额推导其它三槽。
  历史读取规范化和运行时命令不可混成同一种无来源的 Decimal 写入。
  本批没有把构造零或 ai_tech_minister.lua 的策略缺省值导入为玩家/国家最终份额。

7.3 已可明确提取的间谍派出规则

证据：decomp/0051/0051ed00.c，listing/0051.asm 的 0051ED00 函数。
  先按四节定点规则将毛产量加入可用池，再进行目标派出；零产量调用也执行派出。
  M = MAX_NUMBER_OF_SPIES；当前 defines.lua 中为 15。
  降档阈值是 int(M*0.7 + 0.01) 个间谍，当前为 10 个，不是 10.5 个。
  effective_priority = clamp(priority - (deployed_milli >= threshold*1000 ? 1 : 0), 0, 3)。
  先按国家原生索引从 1 起统计未满容量目标的档位人数，再按 3、2、1 档处理。
  每档 quota = max(1, div0(div0(pool_milli,1000), bucket_count))，从该档持久游标向后遍历。
  派出阶段另要求目标 country+CF8>0，并重算该目标的有效优先级；统计阶段没有这个过滤。
  派出数由 quota 与 M-div0(deployed_milli,1000) 取小决定；余额不足一个间谍时停止当前遍历。
  成功派出更新目标部署量、扣除可用池、推进游标，并调用 004DDD80 刷新目标国家修正。
  是否保留游标或复位为 1，取决于本轮是否派出以及游标是否到达国家索引尾部。
  因此“按 active 国家遍历一次”或“对所有目标均分”都不是等价实现。

注意：现有接口限制 dispatched<=floor(before+gain) 是提交保护，不是原生整个分配循环的证明。
原生循环没有逐目标把派出数再 min 到当前余额；分档计数、重算优先级和游标必须一起核对。
若集中验收发现真实分配回执被该保护拒绝，应保留输入和逐目标轨迹再修正契约，
不得通过谎报 dispatched、钳制实际部署数或提前推进 last_days 绕过。

7.4 尚不能安全生成开局终值的具体边界

1. 004D6230:610 起的初始部署不是池余额。其输入包括 Lua 非历史关系生成、
   关系/阵营/意识形态及 004F8AB0 条件；本批没有完成这些输入到现有 Dillen 状态的逐项等价映射。
   005100D0 的绑定名在 listing/0051.asm:005100D3 为 AI_GenerateNonHistoricalRelation。
   00510120 还从 015C0F34 绑定另一个 Lua 回调；本批读取的导出未给出该字符串的可确认名称/行为，
   不以相邻函数名、默认关系或任意 tag 分支补齐。
2. 0065A2B0:1619 先计算领导力；新局分支 :1728 执行 004D6230；
   :2234 一带执行零投入四槽适配；:2667 再进入 00682C20。
   0065A2B0:2013 另有清除 country+44 的分支，而 00682C20 按该字节调用国家日更新。
   当前 lifecycle.active 与这个原生参与字节的等价性、启动前后各次份额及派出输入没有闭合，
   因此不能把“所有 active 国家额外增长一次”作为默认开局规则。
3. 第 7.1 节缺少的完整修正、共享科技记录/取消及部署状态，都是可用余额的直接依赖，
   不是只差把已有输入接到 update_political_pools。保留接口不得冒充这些生产者。

7.5 后续集成必须提供的内容，而不是新增完成标志

- 历史先于初始化：复用已存在的 diplo_influence/spies 映射，保留显式零和已有 Decimal；
  leadership 列表由集成者按已选日期送入四槽应用规则，区分历史、读档和运行时命令。
- 当前领导力生产：输入是控制省份及完整省份/国家修正、现有科技标量、有序共享记录和反向记录；
  输出须附逐省贡献、收费/取消轨迹及当前净领导力，不能只提供 source/complete。
- 间谍生产：以一份权威部署表和持久游标执行第 7.3 节；部署变化与可用池余额同事务提交。
  将真实本次派出量交给现有四节接口；不能把示例任务系统或缺部署表当成“实际派出为零”。
- 开局生产：明确第 7.4 节的阶段、参与集合与调用顺序后，再提交最终剩余池。
  历史/已存池优先是本项目合并策略，不能重放新局派出以覆盖该池。
- 启动 ruleset、history/source_layout、daily.dalgorithm 与公共 package 接线仍由集中集成负责。
  在这些依赖实际落地前，本模块不提供虚构的新生产入口名，不把现有缺口回执改为成功。

集中验收补充项（仅列要求，本批未执行）：
  控制与拥有省份不同；本地/国家负修正的 div0；科技等级变更导致旧标量失效；
  多条共享记录指向同一目标时按末项目标取消并清理反向记录；取消后保留至少 1.0 领导力；
  四槽历史百分数/比例两种输入及命令原始 Q15；当前 M=15 的 9.999/10.000 降档边界；
  无省份目标计入分档但不接受派出；跨档重算与游标续跑；零投入适配仍可能派出；
  历史/读档池不被新局逻辑覆盖；启动参与集合不等于任意 active=yes 集合。

八、追加实际实现与最小主集成

本节替代第七节“本批只修改契约”的交付状态。已新增独立可执行内容，未运行测试、构建或游戏，
未修改 daily.dalgorithm、ruleset、history/source_layout 或公共 package。

新增文件：
  country/contracts/components/political_leadership.dcomponent
  country/contracts/static/schemas/political_allocation.ddefschema
  country/native/initialization/political_producers.dsource / political_producers.txt
现有 political_pools 规则新增 share_technology_cost_milli=1000，来自当前 SHARE_TECH_LEADERSHIP_COST=1.0。

实际 API，library 均为 game.country.political_producers，target 均为国家：
  initialize_political_growth(yes)：取当前 world.clock/calendar 的实际日序，调用 prepare_political_growth，
    不调用 update_political_pools，不入账；静态交互为 dillen.country.political_producers::initialize。
  initialize_political_slots(yes)：保留已有 allocation；否则读取历史 shares；确无历史时使用已证 native_reset 四项8192。
    通用 allocation_profile 支路仍停用；本次只接明确的 dillen.country.political_allocation.native_reset 规则。
  set_political_slots(yes)：读取 command 的 source、递增 revision、四项 shares_q15、四项 efficiencies_q15；
    验证后原子替换 allocation。份额 0..32768；不推导科研剩余份额，不自动调用 AI。
  refresh_political_leadership(day)：按 controls_region 实算逐省千分贡献，汇总本国 base、法律、部长、
    事件、难度及现有触发修正；复用 refresh_technology 的 leadership_gain，执行原生千分截断和最低值规则。
  calculate_political_allocations(day)：按四槽 Q15 份额和效率计算有效投入及外交/间谍毛产量，不写库存。
  prepare_political_growth(day)：顺序调用初始化、领导力、有效投入/毛产量计算；生产当前日真实 inputs。
  run_political_growth(day)：prepare 后调用现有 update_political_pools；外交与间谍分别门控。

输出都位于 dillen.country.political_leadership：
  leadership.declared_gross_milli / provinces / country_sources：已经计算的声明来源结果及逐项证据；
    status=partial 时不是可用净领导力，不能给顶栏或库存入账使用。
  leadership.gross_milli：完整来源的扣费前值；net_milli/value：完整、可支付共享成本后的净值。
    缺共享记录仍保留已算贡献，但不生成 net_milli；缺数据不会变成完整零值。
  projection[officers/diplomacy/espionage/research]：实际 Q15/千分有效投入及 partial/complete、day、basis。
  growth[diplo_influence/spies].gain_milli/gain：实际定点毛产量；basis=declared_gross 时仅为部分来源测算。
    growth.status=complete 只表示该池增长输入已生产，不代替 political_pools.daily 的入账回执。
  missing：缺完整国家修正、科技、逐省来源或共享记录的具体原因。work 不承载权威余额。

最小主集成清单：
1. 注册新组件和 producers.dsource；allocation schema 当前仅保留声明，不是可执行依赖；给国家 attachcomponent
   dillen.country.political_leadership；同步现有 political_pools 静态规则/schema，再由主集成更新包摘要。
2. 历史应用中 source=leadership -> component=dillen.country.political_leadership target=history_shares；
   顺序为军官/外交/谍报/科研。当前可执行版本仍要求四项 Decimal，混合 List 支持的阻塞见本节末尾。
   history_source 为空时，从 dillen.source.initialization.history.fields.leadership 校验
   status=applied、component=dillen.country.political_leadership、field=history_shares，再取父对象 history.path。
   字段来源节点本身没有 path；不需用户手写来源字符串。显式已有 history_source 不覆盖。
   未声明 leadership 时保留空列表，不补四个零。保留已有 diplo_influence/spies 映射。
3. 历史/lifecycle/修正/科技及 world.clock 初始化后，每国调用 dillen.country.political_producers::initialize
   （交互）或 initialize_political_growth(yes)（bool 算子），以便新局读取实际贡献与 partial/complete，
   而不是仅初始化 slots。其 day 表达式与当前 daily.dalgorithm 的 run_political_growth 调用一致：
   floor(calendar.units * 1.0 / units_per_day)，包括相同 calendar、origin_units、origin_tick、units_per_tick 与月长表。
   不传硬编码 0，不执行余额入账。原 initialize_slots 交互保留供仅分配初始化使用。
   world5 的 unknown Static Definition type 阻塞修正：移除 library 中未实例化的 political_allocation 遍历支路；
   保留 schema/可选 allocation_profile 字段但当前不读取，不新增占位 Definition；显式分配使用 set_political_slots 命令。
   尚无已证通用固定默认 profile。hoi3/tfh/script/ai_tech_minister.lua:85 的 BalanceLeadershipSliders
   按军官比例、外交点、强国/阵营、总领导力和活动影响数量计算；不能把其策略起始常量当作开局终值。
4. 每日先刷新国家/省份修正和科技，再调用 prepare_political_growth(day)，或直接 run_political_growth(day)。
   day 与现有日调度及 triggered_fields.day 使用同一日历日序号。只需刷新领导力时用 refresh_political_leadership(day)。
   prepare 会替换两个池的旧输入；真实间谍分配回执必须在 prepare 之后、update_political_pools 之前附加，不能先写后被覆盖。
5. 省份完整来源选择器在 dillen.supply.province.inputs.political_leadership_sources 写 day、source、
   static_sources/event_sources 的当前实际来源对象快照；本算子核对日期及与现有来源表的一致性。
   没有该清单仍计算现有贡献，但保持 partial；国家来源同时沿用 modifier_inputs 的完整性与 missing。
6. sharing 是本国实际对外共享记录快照：{ day, source, records=List }；空清单必须来自已加载的权威来源，
   不由本算子自动创建。计算实际条目成本；不足以保留 1.0 领导力时报告 sharing_cancellation_required，不执行外交取消玩法。
   原生字典有 share_technology(0x75D)/shared_technologies(0x75E)；后者不能直接当作本国对外共享条目数。
   本次逐项检查的当前内容仅见 defines 费率、字典字段；history/diplomacy 源仅映射 alliance/vassal，
   country history 源未映射这两个字段，当前原生组件/关系/schema 未找到对应记录契约。

本轮未闭合项严格限定：完整来源选择清单的主集成、共享记录快照、无历史 spies 的初始剩余池及实际派出回执。
这些不阻止 partial 贡献、四槽有效投入和毛产量计算；不会将 partial 输出伪装为余额。
用户已要求以逆向结果为准，不采用“构造池0、未声明优先级全0、不派出”的自定义替代策略。
已证原生 reset 的国内优先级为1、新局有两次国家日处理；最终剩余池仍须阶段输入和真实派出回执，不能填0。

接线便利追加后的冻结边界：
  已实现 initialize 国家交互、bool prepare wrapper、真实日历日序及历史来源自动提取。
  未实现 Integer/Decimal 混合 history_shares 的类型分派：当前源码检索没有 is_type；
  authoring_parser.cpp 的 ParseSemanticPredicate 在未识别形式处报 semantic_trigger_unknown，
  semantic_algorithm_executor.cpp 的 ObjectGet 在实际 kind 与 value_kind 不同时直接 Fault。
  因此不能先 object_get Decimal 再乘 1.0，也不能用 default 掩盖 Integer；都在乘法前失败。
  NativeState 的 List 导入明确保留各项推断类型，而字段来源结构已在 native_state_binding.cpp 核实。
  按“不得新增 parser、不支持须报告”的约束，本轮不写不存在的 is_type 语法，不声称混合 List 已支持。
  主代理若提供已支持的 is_type/未强制读取前的数值类型分派能力，才能在内容侧分支读取 Integer/Decimal，
  再 binary * 1.0 收敛到 Decimal。此前不要将混合历史列表作为已支持的验收用例。
  未修改主代理负责的历史映射、ruleset 或 daily；未执行测试、构建或新局 8tag 验收；本写集冻结。

九、world6 故障后紧凑接入（2026-11-20）

本节覆盖第八节关于没有已证默认 profile 的旧结论；证据链详见 POLITICAL_STARTUP_RE_AUDIT.md。
已在 native/static/definitions/political_allocation.dstatic 新增真实 Definition（每个 .dstatic 一个根，不能追加进 political_pools.dstatic）：
  dillen.country.political_allocation.native_reset，shares={0.25,0.25,0.25,0.25}。
来源是 004C8A40 末尾及 0067BAF0 调用的 004D2B60 reset；004D47B3–004D4835 对领导力四槽写8192，
不是 IC 六槽，也不是用户自定义平均值。沿现有 normalize_initial_slots 生产四槽 share_q15=8192、efficiency_q15=32768。
仅在已有 allocation 为空、history_shares 为空、history_source 为空，且 history.fields.leadership 缺失，
或其 status 为 missing/catalog_baseline 时接入；已核实 native_state_binding.cpp:617 会为默认空列表记录 catalog_baseline。
显式历史 applied、unbound、invalid_date 等来源不被 fallback 掩盖，即使其列表为空。结果 allocation.encoding=native_reset、profile=该真实Definition，
allocation_status=applied_native_reset；之后调用保留既有 allocation。initialize 仍 prepare、不入账。

triggered 预算核对：本生产者分别调用 refresh_triggered_field(global_leadership/global_leadership_modifier)。
现有 units/native/triggered_inputs.dsource 先用 definition_fields 是否含请求字段筛选，才求 potential/trigger；
本次静态目录核对分别5项和20项、交集为空。Suez 只属于后者，直接贡献 global_leadership_modifier=0.12，
不是无关条件；每次 refresh 内没有为了这两个字段重复求同一个 Suez 条件。因此不删除或禁用条件，保留当前求值链。
其他消费方请求不同修正字段时可能求同一条件，但不能拿另一个字段的 total 充当领导力修正。

现有可复用回执位于 political_values.values.triggered_fields[字段]，结构包含：
  complete、country、field、valid_at_units、day、catalog_size、evaluations[source_key].{matched,source,contribution}、total。
这些是共享生产者实际求值后的回执，不是另造 complete。当前没有世界状态修订号/同一时刻变更失效键；
只凭 day 或 valid_at_units 相同就无条件跳过求值，会在同一时刻历史/控制/阵营更新后复用旧结果。
因此本批不新增这种缓存旁路。后续若主线在依赖更新后的同一稳定阶段统一刷新，才可传递该阶段回执并去重；
字段、国家、时间、目录及失效约束必须一起匹配。不得复用 supply/global_supplies 的汇总数代替领导力贡献。

上述20m试验在world8内存异常后已撤回。现已将逐省累计收据改成固定三次聚合，并再次验证1m不足，之后内容入口设有限8m上限：political-memory-world3的146国全部通过，最大1,699,785指令／157命令，政治阶段采样11.4～12.5GiB。Kernel预算机制未修改，内存修复不依赖跳过条件或放宽事务检查。
最终完整世界仍被后续startup_production算术拒绝阻断，八国Query／重载尚未执行；详见POLITICAL_INITIALIZATION_MEMORY.md，不沿用此处旧代理阶段结论作为完成报告。
只更新本 dsource、political_pools.dstatic 与本契约；请主线集中刷新相应摘要。未运行测试/构建/游戏。
动态 AI 仍缺调用许可/原生命令定点转换及特定分支活动影响计数；间谍仍缺两阶段净领导力/参与集合/部署游标回执。
本批不扩动态 AI、外交或间谍部署，领导力 partial/complete 门控保持不变，完成后重新冻结。
