# 政治开局只读核对：reset、动态份额与可用间谍池

日期：2026-11-20。调查时以 world6 冻结状态为准；后续最小接入状态见末尾第6节。
证据来自保留的反编译、汇编、绑定目录和本地 Lua；未运行测试、构建、游戏或验收。
主集成代理报告 world6 曾到 lifecycle 初始化、回归 21/21（7.16s）；不是本报告自行验证的结果。
样本重新计算 SHA-256：`hoi3/hoi3_tfh.exe` = `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。

## 1. 重要更正：已经找到真实 reset 四槽基值

此前“尚无已证固定 profile”的结论需要收窄：当时漏读了构造函数末尾的 reset，不能继续据此阻止份额生产。

- `004C8A40` 先分配四槽，暂写 share=0、efficiency=32768；但函数最后调用 `004D2B60`。
- `0067BAF0` 世界重置也逐国调用 `004D2B60`，然后才进入后续历史/存档装载。
- `004D2B60:997–1014` 明确对 **country+5E4 的领导力四槽**，不是 +5F4 的 IC 六槽，计算：
  `share_q15 = trunc(0x40000000 / (slot_count << 15)) = 8192`，四槽各写一次。
- 汇编 `listing/004d.asm` 的 `004D47B3–004D4835` corroborates：+5E8 减 +5E4、除以4得到槽数；
  `004D47D2` 有符号除法；`004D4809/480F` 写各槽 +8/+C。
- 顺序由 `004C8A40:914` 后的构造确定：军官、外交、谍报、科研；因此是四项 **0.25**，不是自定义平均策略。
- `004CCDA0` 的 leadership 历史列表随后经 `004613F0/004C88F0` 覆盖份额；命令执行 `005575B0` 也能覆盖。

可立即实施的边界：已有 allocation/存档/明确命令不动；有历史 shares 时走历史；只有确实没有这些来源时，
采用 `native_reset` 四项8192。此时 allocation 可完整，但领导力/增长/间谍余额仍按各自真实依赖标 partial/complete。
不能把 reset 份额冒充“AI 调整后的份额”，也不需要先实现外交 AI 才能采用这条已证 reset 规则。

## 2. 动态分配路径与完整变量规则

### 2.1 调用路径，不把 AI Tick 当作无条件开局回调

`00888020 -> 008888C0` 建立 CAITechMinister；`008AE7D0` 初始化 sliders/research 两个开关。
`008888C0/00888F30` 根据玩家及会话自动化设置修改 +5C/+5D：两者均开、仅科研、仅滑块、均关。
`008894E0 -> agent.vf+24(0089CA90) -> vf+28(008AEAD0)`；有 agent 激活/倒计时门控。
`008AEAD0` 还要求 `(country_index+3)%24 == (world_date-43800000)%24`，再经
`008AF280 -> 008AF200 -> Lua TechMinister_Tick(minister, sliders, research)`。
汇编 `008AEC49–008AEC60` 分别传 +5D/+5C；phase_11/lua_callbacks.tsv 确认名字。
只有 sliders=true 才调用 `BalanceLeadershipSliders(..., true)` 并 Post 命令。
`008A5C90` 不是这条滑块入口；`00510120` 的 015C0F34 已确认为 `Laws`，不是未知分配回调。

### 2.2 TFH 当前脚本规则

来源 `hoi3/tfh/script/ai_tech_minister.lua:85–190`；当前 `Dillen-Game/scripts/ai_tech_minister.lua:86` 的该函数同样包含以下规则。
base `hoi3/script/ai_tech_minister.lua` 是另一版本，不能混入其 .08 谍报/.15 外交缺省值。
TFH autoexec require 此模块；本报告没有运行脚本或替用户选择额外 mod overlay。

输入：军官比例、外交点、净总领导力、IsMajor、HasFaction、活动影响数量。
策略起始值：军官=.10、外交=.08、谍报=.03，科研最后取余。

1. 军官比例 <1：军官=.50+.03，谍报=0，标记军官短缺；随后外交 .08 也移给军官。
   所以此分支四份额为 `.61, 0, 0, .39`，不依赖活动影响数量或阵营。
2. 否则比例 <1.05：军官=.30；<1.2：.20；<1.3：.10；>1.39：0；其余保留 .10。
3. major 且非短缺：外交点 >50 时，外交份额=活动影响数量/总领导力（数量为0则0）；否则保留 .08。
4. 非 major 且非短缺：外交点 >20 时0；>15时 .08/4；>10时 .08/2；否则 .08。阈值都是严格大于。
5. 外交份额>0时再封顶：major、有阵营、净领导力>=25，外交投入上限4.5；其他上限0.5。
   `外交份额 = min(上限, 净领导力*原外交份额)/净领导力`。
6. 科研份额按脚本次序 `((1-谍报)-外交)-军官`；四项投入分别乘净领导力。
7. Post `CChangeLeadershipCommand(country, 军官, 外交, 谍报, 科研)`；命令执行 `005575B0` 写四槽。

重要细节：IsMajor 不是只读声明 major。绑定目录确认其目标 `004F8AB0`：
`country+15C != 0 OR base_IC(country+60C) >= 101`。
活动影响数量由 `004FBEA0` 逐国统计目标国对本国 relation+2C 非空，不能拿联盟数/阵营成员数代替。

命令定点转换也不能复用历史 floor 规则：Lua 绑定接收四个 float；`00557330` 先将负数归0，
求和并逐项除以总和，保留原生 float32 转换，再乘32768、按正数加0.5截断。
汇编 `005573CE–00557590`；本轮直接读取 PE 常数 0160A308=0.5、0160A348=32768、0160A350=-0.5。
未来内容实现必须保留命令转换语义；不能声称简单 `floor(share*32768)` 与它等价。

## 3. 现有状态能复用什么，真正缺什么

| 变量 | 当前原生内容来源 | 使用条件/真正边界 |
|---|---|---|
| 军官比例 | `dillen.country.officers.ratio`，`units/native/officers.dsource` | 检查 initialized/ready，复用现有 recompute；不拿 history_ratio 默认0冒充结果 |
| 外交点 | `stockpiles.amounts.diplo_influence`、现有 political_pools 初始化 | 保留历史；无历史已有 base_IC/5 初值生产，不需再建外交库存 |
| major 声明 | `dillen.country.definition.major`，common/static_content 已映射 | 结合已就绪 `daily.base_ic` 的 >=101 条件；不写 tag 分支 |
| 阵营 | `dillen.country.in_faction`，history join_faction/leave_faction 已映射 | 复用关系和历史来源结果，不把未解析目标当无阵营 |
| 净领导力 | `political_leadership.leadership.net_milli/value` | 复用当前生产者；不以 declared_gross 或 daily.leadership 默认0代替 |
| 活动影响数量 | 本次核对 diplomacy/country contracts 与外交 history layout 未找到对应记录源 | **只阻塞 major、军官比例>=1、外交点>50 的分支**；其他分支不依赖它 |
| 自动滑块许可 | `control.ai`、`ai.session.player` 已有 | AI/玩家身份可读；玩家“只自动科研/只自动滑块”等完整会话设置尚无等价字段，不能强改玩家 allocation |

因此不是“先做完整外交/共享科技才能分配”：reset 份额完全独立；军官短缺分支也不需外交关系计数。
其他动态分支按实际所用变量单独门控。净领导力的完整来源/共享扣费仍只影响需要它的结果；
当前未找到共享记录 schema/history 映射这一事实不取消已能计算的省份/国家/科技贡献。
本轮也核对了 `Dillen-Game/espionage`：cover/watches/dossier 是示例暴露/观察机制，不是原生国家间已部署数、优先级和游标。

## 4. 间谍池：reset、初始部署、开局增长必须分开

### 4.1 新发现的准确起点

`004D2B60:127` 将可用池 country+1170 清0；`0052D750` 清每个目标记录的部署/优先级/任务；
`004D2B60:1035` 再把 **本国目标优先级设为1**，并设国内反间谍任务。
汇编 `004D4927` 写优先级1；`004D4937/4938/493D` 传任务0、值1到 `0052D4D0`。
这否定了“所有未声明优先级都视为0、不派出”的替代方案。游标初值1来自四槽构造。

`004D6230:610` 写的是 country+1160 的初始已部署数，不是从 +1170 可用池扣出来的数。
对非REB且有省份的源/目标，令 generated_relation 为 Lua `AI_GenerateNonHistoricalRelation`：

- 关系值从25开始；联盟+125且双方均处战争再+75；双方战争-200；停战-100；政府相同+10；阵营相同+50、否则-25。
- 部署整数分数：关系<-100 加1，关系<0 再加1，邻国+1，代理首都同洲+1；
  双方均有有效且不同阵营+2，执政意识形态不同+1，战争+2，联盟-2，自身目标+3。
- 非 IsMajor 的源国先有符号除2，随后乘1000并钳制到原生界限。
- 汇编 `004D7211/7218/7221` 确认比较源/目标代理首都；`004D729D/729F` 确认 IsMajor 检查源国。
  Lua 绑定及直接 PE 读取确认 relation+14=HasAlliance、+20=HasWar。
  +F58 邻国表来自 `004E21E0` 的控制省份邻接遍历，不应拿国家名称顺序推断。

### 4.2 最终余额并非 reset 0：新局有两次国家日处理

已证普通新局（world+D9C=0）主干：

1. reset -> 历史/OOB等 -> `0065A2B0` 内 `004D6230` 初始部署及 Laws。
2. `0065C1E9–0065C21E` 四槽以0投入适配；谍报槽即使0产量也会检查派出。
3. `0065CB2E -> 00682C20 -> 004DA530 -> CDistributeEspionage::vf0(0051ED00)`：真实 +BD8 投入。
4. **还有第二次**：`0065CC64 -> 00678AB0(0,0) -> 00679157 -> 00682C20`；
   之后 `00678AB0` 调月处理、小时主体。不能只看第一处日调用或简单断言“开局额外增长一次”。

每次 `0051ED00` 先加定点毛产量，再按有效优先级3→1、桶人数、容量和持久游标派出。
M当前定义为15，降档阈值 `int(M*.7+.01)=10`；统计阶段与实际派出阶段的目标资格不同。
只有实际派出阶段要求目标 +CF8>0；游标可使下一次调用先扫到末尾而没有再次访问本国。
因此也不能把余额简化为“累计产量的小数部分”或“累计毛产量减初始已部署人数”。
两次处理间国家/省份刷新、事件可能改变领导力/部署，不能未经证明直接用 `2*当前gain`。
原生 country+44 在 reset 末尾设1；特殊场景再过滤。当前 lifecycle.active 不自动等价于该参与字节。

## 5. 冻结后建议的一次性最小接入

以下都是**待批准的方案/API，不是本轮已经落盘的能力**。

1. 优先补 `initialize_political_slots` 的真实 native_reset fallback：四项8192、效率32768、来源标注上述地址。
   可新增真实 `native_reset_4way` Definition（shares={0.25,0.25,0.25,0.25}）后恢复读取支路，
   或用独立政治规则直接供算子读取；不得空实例、tag分支、覆盖历史。未到卸载/接入窗口前均不改代码。
2. `calculate_native_political_policy(day)`：从第3节现有状态实算动态四槽，记录原始输入、命中分支和命令Q15结果。
   `apply_native_political_policy` 仅在真实 AI/自动滑块许可及对应调用阶段提交既有 set_political_slots；
   不实现外交提案、科研项目挑选、谍报任务AI。缺计数只挡用到计数的分支，不拖住其他结果。
3. `prepare_native_spy_startup(stage)`：新增独立政治启动记录，分别保留 reset_pool、实际增长、实际派出、阶段号；
   在阶段输入不全时只发布 partial 诊断，不写顶栏库存。历史/已有 spies 始终优先，不重放覆盖。
4. 可先做**仅国内优先级**的已证窄分支：确认来自 reset 且尚无历史/命令改优先级，外部目标优先级为0，
   初始国内部署按同一生成公式计算。只需国内记录和真实游标/遍历位置，不需完整外交部署玩法。
   不能删除外部部署的既有事实，或把该窄分支伪装成整个世界谍报完整。

间谍最终池仍有三个具体前置：
- 两次原生开局处理的参与集合/阶段顺序及对应净领导力快照；现有 initialize 是 prepare 不入账，必须保持，不偷偷执行两次 daily。
- 目标记录、优先级和游标的权威状态；国内窄分支至少要知道本国原生索引/遍历位置及尾界，当前国家 identity 无原生 index 字段。
- 若已有历史/命令启用外部目标，需提供这些目标的部署/优先级/资格数据；此时才要求通用派出路径，不要求外交 AI。

当前已实现 API 仍只有：initialize/initialize_slots/update ContextProgram；initialize/refresh/calculate/prepare/run/set 各政治算子。
本报告没有新增 reset fallback、动态 policy 或间谍启动 producer；也没有改变 world6 的输入包及任何摘要。
可验收现有真实贡献与 partial 回执；无历史 spies 的最终池不能据本报告标 complete。

## 6. 调查后实际接入

已接入第5节第1项 reset fallback：`country/native/static/definitions/political_allocation.dstatic` 提供四项0.25，现有 normalize 算子生成各8192。历史和已有 allocation 优先，来源缺失才回退，不执行AI重新分配，不冒充动态策略已经接通。world7发现一个 .dstatic 追加多个根的错误后改为上述独立文件；world8继续集中验收。

第5节第2～4项仍是方案，不是已实现能力。world6的1m预算失败与world8的内存异常均不能记录为成功。后续已消除逐省收据平方累计写，并用有界8m内容入口完成146国政治初始化（最大1,699,785指令），未改逆向规则；完整世界和八国Query仍受后续资源生产算术错误阻断。当前实测结果见POLITICAL_INITIALIZATION_MEMORY.md，不再沿用20m试验作为当前配置。
