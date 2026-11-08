# 权威世界原生内容缺口

核对日期：2026-10-16；启动日期：1936.1.1。依据当前原生内容、统一解析器及实际启动结果，不以逆向参考目录替代缺失内容。

## 最小框架收尾边界

本次收尾仅阅读源码与上一批已有结果，未构建或运行测试。范围是**指定日期、推进模拟之前的权威初始世界**，不是全部历史机制和整套游戏运行规则。

- 已接入国家／省份身份，分离所有权与控制权，核心／首都关系，以及国家启动 active 分类。
- 已接入建筑等级、原文明确给出的省份基础值／国家存量、已有资料的人物与任职；缺失基本数值不补零，缺任职身份不造人。
- 初始化来源与缺口可查询；上一批真实 1936.1.1 启动及保存／重载／再保存已有一致性结果。不是所有日期和所有字段的完整验收，也不覆盖后续 Effect 修改的完整来源追踪。

在用户允许显式内容缺口的前提下，这一最小框架有源码及既有结果支撑，可以收尾并作为有边界的交互接线基础。下列 OOB／军事人物切片保留并冻结；单位类型、装备、战斗、补给、资源公式及政党／意识形态机制不是收尾前置条件，历史 unbound 也不是待实现业务的百分比。缺失／损坏原文保持原样，不用逆向参考文件填补。

2026-10-16 收尾之后，源码已为真实世界挂载既有旗标 Event／三条 Decision 验收样本，并声明原生空旗标世界实体；其余交互尚未开放，不导入夹具初值。新增双条件重验与声明复用尚未构建／运行验收，旧独立夹具与启动结果不能证明本批实际历史世界执行成功。接入范围及缺口见 `NATIVE_EVENT_DECISION_AUDIT.md`；尚无全量绿色结论，文末记录的是前批验收。

## OOB 选择与装配

- 73 个国家历史选中了 OOB；其中 28 国装配了 2390 个节点（含 28 个文档根，不能将节点数当作战斗单位数）。
- 36 个选择引用缺失文件，9 个选择引用文法损坏文件（对应 8 份独立文件）；未创建占位部队，也未回退到旧编制。用户已确认允许带显式缺口启动。
- 缺口写入各国初始化来源 Object 的 `oob` 条目：`status = unresolved`，`assembly_status = missing_source/invalid_source`，保留引用位置及文件身份，随存档保存。
- `forces TAG` 查询已装配层级统计；`country TAG` 查询选择状态；`coverage unresolved` 输出缺口。没有装配不等于该国没有部队。
- 源文件未修正、未从其他目录补拷；下一步修复损坏原文或补齐缺失来源需要用户授权与内容确认。

### 1936.1.1 选中但未装配的完整清单

| 国家历史引用位置 | 选中文件 | 原因 |
|---|---|---|
| `Dillen-Game/history/countries/afg - afghanistan.txt:91` | `Dillen-Game/history/units/afg_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/alb - albania.txt:85` | `Dillen-Game/history/units/alb_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/arg - argentina.txt:18` | `Dillen-Game/history/units/arg_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/ast - australia.txt:91` | `Dillen-Game/history/units/ast_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/aus - austria.txt:96` | `Dillen-Game/history/units/aus_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/bhu - bhutan.txt:92` | `Dillen-Game/history/units/bhu_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/bol - bolivia.txt:91` | `Dillen-Game/history/units/bol_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/bra - brazil.txt:18` | `Dillen-Game/history/units/bra_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/bul - bulgaria.txt:18` | `Dillen-Game/history/units/bul_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/can - canada.txt:95` | `Dillen-Game/history/units/can_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/cch - xibei army.txt:16` | `Dillen-Game/history/units/cjc_1933.txt` | 文件缺失 |
| `Dillen-Game/history/countries/cha - chahaer_anti_japanese_amry.txt:18` | `Dillen-Game/history/units/cah.txt` | 文件缺失 |
| `Dillen-Game/history/countries/chl - chile.txt:18` | `Dillen-Game/history/units/chl_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/col - colombia.txt:18` | `Dillen-Game/history/units/col_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/cos - costa rica.txt:18` | `Dillen-Game/history/units/cos_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/crh - shangan alliance.txt:13` | `Dillen-Game/history/units/cdb_1933.txt` | 文法损坏 |
| `Dillen-Game/history/countries/csc - sichuan clique.txt:127` | `Dillen-Game/history/units/csc_1936.txt` | 文法损坏 |
| `Dillen-Game/history/countries/cts - tiansongyao.txt:16` | `Dillen-Game/history/units/29a.txt` | 文法损坏 |
| `Dillen-Game/history/countries/cty - rehe.txt:13` | `Dillen-Game/history/units/cdb_1933.txt` | 文法损坏 |
| `Dillen-Game/history/countries/cwj - westtujusatan.txt:16` | `Dillen-Game/history/units/cwj_oob.txt` | 文法损坏 |
| `Dillen-Game/history/countries/cxm - xinjiang clique.txt:16` | `Dillen-Game/history/units/cxm_1936.txt` | 文法损坏 |
| `Dillen-Game/history/countries/eth - ethiopia.txt:18` | `Dillen-Game/history/units/eth_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/fin - finland.txt:18` | `Dillen-Game/history/units/fin_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/fra - france.txt:19` | `Dillen-Game/history/units/fra_1936.txt` | 文法损坏 |
| `Dillen-Game/history/countries/ger - germany.txt:459` | `Dillen-Game/history/units/ger_1936.txt` | 文法损坏 |
| `Dillen-Game/history/countries/gre - greece.txt:18` | `Dillen-Game/history/units/gre_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/hun - hungary.txt:18` | `Dillen-Game/history/units/hun_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/irq - iraq.txt:75` | `Dillen-Game/history/units/irq_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/ita - italy.txt:18` | `Dillen-Game/history/units/ita_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/nep - nepal.txt:92` | `Dillen-Game/history/units/nep_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/omn - oman.txt:68` | `Dillen-Game/history/units/omn_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/pan - panama.txt:18` | `Dillen-Game/history/units/pan_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/par - paraguay.txt:18` | `Dillen-Game/history/units/par_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/phi - philippines.txt:18` | `Dillen-Game/history/units/phi_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/pol - poland.txt:18` | `Dillen-Game/history/units/pol_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/pru - peru.txt:18` | `Dillen-Game/history/units/pru_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/rom - romania.txt:18` | `Dillen-Game/history/units/rom_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/sik - sinkiang.txt:18` | `Dillen-Game/history/units/sik_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/sov - soviet union.txt:19` | `Dillen-Game/history/units/sov_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/spr - republican spain.txt:118` | `Dillen-Game/history/units/spr_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/tib - tibet.txt:91` | `Dillen-Game/history/units/tib_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/tur - turkey.txt:18` | `Dillen-Game/history/units/tur_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/usa - usa.txt:197` | `Dillen-Game/history/units/usa_1936.txt` | 文法损坏 |
| `Dillen-Game/history/countries/yem - yemen.txt:68` | `Dillen-Game/history/units/yem_1936.txt` | 文件缺失 |
| `Dillen-Game/history/countries/yug - yugoslavia.txt:18` | `Dillen-Game/history/units/yug_1936.txt` | 文件缺失 |

### 已挂载编制语料的文法问题

当前 265 份编制文本中，统一解析器报告以下 66 份存在结构问题。该表包括非当前日期选择的文件，不等于另外 66 个启动缺口；每项列出解析器给出的首个结构诊断，修复一处并不保证该文件其余结构已经正确。

| 原文位置 | 诊断 |
|---|---|
| `Dillen-Game/history/units/12a.txt:1:13` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/29a.txt:31:20` | assignment has no value before the next relation |
| `Dillen-Game/history/units/cdb_1933.txt:118:10` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/center_surport.txt:37:2` | unexpected closing brace |
| `Dillen-Game/history/units/cgx_1949.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/cgx_guixi_zhengb1.txt:1:8` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/cgx_guixi_zhengb2.txt:57:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chc_1933.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chc_1941.txt:605:1` | unexpected closing brace |
| `Dillen-Game/history/units/chc_1944.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chc_1946.txt:1416:1` | unexpected closing brace |
| `Dillen-Game/history/units/chc_balu_1old.txt:64:12` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chc_fourth_army.txt:360:25` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chc_guizhou.txt:43:21` | unexpected closing brace |
| `Dillen-Game/history/units/chc_third_army.txt:1:14` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_1933.txt:1032:1` | unexpected closing brace |
| `Dillen-Game/history/units/chi_1938d.txt:1039:25` | assignment has no value before the next relation |
| `Dillen-Game/history/units/chi_1944.txt:1518:10` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_1946.txt:1402:8` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_1948.txt:1553:1` | unexpected closing brace |
| `Dillen-Game/history/units/chi_dayofinfamy.txt:2832:1` | unexpected closing brace |
| `Dillen-Game/history/units/chi_heny.txt:7:14` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_nit.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_sf_ct.txt:177:4` | unexpected closing brace |
| `Dillen-Game/history/units/chi_sf_st.txt:101:13` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_slt.txt:1:14` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_tk_supporta.txt:1:12` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/chi_tsa.txt:109:1` | unexpected closing brace |
| `Dillen-Game/history/units/chi_y.txt:9:97` | expected a scalar or block value |
| `Dillen-Game/history/units/cnm_1938d.txt:1:8` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/cqm_1938d.txt:1:8` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/cqm_1949.txt:1:12` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csc2.txt:27:25` | assignment has no value before the next relation |
| `Dillen-Game/history/units/csc_1936.txt:2:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csd_1938d.txt:62:35` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csx_1938d.txt:5:9` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csx_japsupporta.txt:1:8` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csxtwt.txt:1:12` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csy_1938.txt:5:9` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csy_1946.txt:1:13` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/csy_1948.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/cwj_oob.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/cxm_1936.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/cxm_ksd.txt:1:12` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/eng_1944.txt:726:1` | unexpected closing brace |
| `Dillen-Game/history/units/eng_dayofinfamy.txt:763:9` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/eng_yd.txt:75:2` | unexpected closing brace |
| `Dillen-Game/history/units/ffi.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/fra_1936.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/ger_1936.txt:1:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/ger_spa.txt:9:7` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/ita_spa.txt:2:9` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/jap_cher.txt:32:5` | unexpected closing brace |
| `Dillen-Game/history/units/jap_daaoz.txt:607:13` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/jap_hza.txt:157:13` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/jap_sa1944.txt:61:13` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/jap_shanghai.txt:191:1` | unexpected closing brace |
| `Dillen-Game/history/units/krxfa_chc.txt:5:10` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/n4a.txt:57:2` | unexpected closing brace |
| `Dillen-Game/history/units/sov_1946.txt:2899:1` | unexpected closing brace |
| `Dillen-Game/history/units/sov_the_army_in_goikasouse.txt:414:1` | unexpected closing brace |
| `Dillen-Game/history/units/sov_the_army_of_notthern.txt:317:13` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/sov_the_army_of_unklin.txt:333:1` | unexpected closing brace |
| `Dillen-Game/history/units/usa_1936.txt:2:11` | block opened here is not closed before end of file |
| `Dillen-Game/history/units/usa_dayofinfamy.txt:459:90` | expected a scalar or block value |
| `Dillen-Game/history/units/xibei_army.txt:73:1` | unexpected closing brace |

## 军事人物与编制引用

- 2026-10-16 挂载 `history/leaders` 的 28 份原文；27 份通过记录结构检查，登记 **1823 个军事人物实体**。人物 ID 与部长 ID 分离，归属取记录 `country`，不取文件名；`load_order.txt` 明确后文件覆盖，静态资料和日期历史使用同一获胜记录。
- `Dillen-Game/history/leaders/JAP.txt:4608:1` 出现未注释的 `******追加...` 分隔文本，不符合具名记录块结构。按用户批准的整文件策略，**整份 JAP.txt 不登记**；之前已读到的记录也不保留。原文未修补，启动诊断列明位置；不宣称该文件只有这一项问题。
- 该文件另有 `maxskill` 拼写（如 `JAP.txt:10986`），未擅自等同于 `max_skill`。本轮整份排除，未来修复并重新启用前仍需确认该字段，不能以宽松别名隐藏歧义。
- `rank` 按日期和同日原文顺序初始化，未到日期／未提供仍缺失，`0` 不解释为死亡、退役或任职禁令。显式 skill、max_skill、loyalty 保存为数值，重复 trait 保留为静态列表；没有接入特质加成、晋升或指挥效果。
- 1936.1.1 已装配 OOB 的 **19 条 `leader` 引用**接入类型化 `dillen.force.commander` Relation，本日期这些已装配节点无新增缺人物引用。未装配 OOB 和其他日期不在此结论范围内。
- 缺目标引用采用 `missing_target = report`，保存来源与 unresolved 身份，不造人物、不使用部长同号替代；文件级结构缺口通过启动诊断报告，不能误称所有文件级缺口已变成世界实体。
- 可用 `commander 501214` 查询 CQS 人物、静态来源和同日最后值 `rank = 4`；`commander 76331` 查询军事人物与实际编制任职关系。资料及字段来源随现有世界存档保存。

## 尚未接线的语义

- 军事人物的任职资格、晋升、死亡／退役及特质效果未定义；已保存资料与显式任职引用不等于军事机制已实现。
- OOB `type` 目前保存显式字符串键，不宣称已经解析单位类型 Definition 与装备、战斗规则。
- 文件根的选举、法律等元数据及其他未声明字段保留来源并列为 `unbound`，不挪用旧引擎行为推导 Dillen 规则。
- 国家／省份未声明的基本数据仍缺失；资源静态定义和运行公式、全局旗标世界主体路由、生命周期运行期维护及政党／意识形态业务仍待推进。
- 既有任职引用仍缺 14 个人物身份、影响 34 个任职项：`3000029, 52004, 513010, 513009, 87010, 87011, 87012, 87013, 87014, 87015, 87016, 60001, 804006, 501004`。不造占位人物。

## 验收范围

OOB 批次 11 项定向 CTest 全部通过，包含真实 1936.1.1 启动与保存／重载／再保存字节一致；夹具另覆盖切换日期仍可加载旧日期存档、重复名称独立身份、同日最后选择、严格引用错误原子拒绝和缺失来源显式记录。军事人物增量另在同一组回归中验证多记录日期、静态／历史覆盖一致、缺失 rank 与显式零、整文件排除、空目标集合的缺引用报告及存档重载。

未运行全量 CTest；上一批已记录的 `native_semantic_binding_probe` 旧断言失败未在本批修复，不能据此宣称全仓绿色或权威主世界全部完成。详细日志、计数及摘要见工程 debug 备忘录 §4.45、§4.46。

