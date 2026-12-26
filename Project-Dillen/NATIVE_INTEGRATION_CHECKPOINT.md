# 原生交互集成 checkpoint

> **历史记录。** 以下“最新”指各批次当时的实现、测试和进程，旧 `apps/` 路径不是现行入口。当前请查[接入进度记录表](../Project-Dillen游戏原生内容接入进度记录表.md)、[游戏会话](../Dillen-Game/assembly/README.md)和[性能记录](../Project-Dillen性能重构备忘录.md)。

2026-11-21最新性能批：组件值按记录写时复制、表达式缓存只读复用、命令载荷移动及正式客户端事实消费策略已落地，保留事务／快照／事件顺序与存档语义；不改业务和预算。Release通过，最终选定91/91（193.18秒）；全体94项中地图生成物、DDS数量断言和map_mode启动生产错误三项仍红。最终同点真实装载563.74秒（旧586.81秒），私有内存采样峰值13.972→9.927GiB，政治阶段12.498→6.961GiB；146国政治初始化完成。但首测136.69秒未稳定复现，资源／补给／IC和解析耗时仍需定位，不能称性能全部完成。启动生产算术拒绝未绕过，八国Query／真实世界重载仍未到达，后续业务继续暂停。测试进程已结束，无新可玩窗、未提交Git。完整证据见`docs/round12-13/PERFORMANCE_INITIALIZATION_20261121.md`与debug§4.102；下文为历史批次。

2026-11-20最新收敛：政治初始化的逐省完整列表累计写已改为固定三次聚合，Kernel/Runtime事务行为不改。真实1936世界146国政治初始化全部完成（102.521秒，单国最大1,699,785指令／157命令），政治阶段私有内存采样11.4～12.5GiB，未复现旧44.2GiB增长；内容入口保留8m有限上限，原1m已证不足。最终回归21/21、7.13秒。完整启动仍在后续startup_production遭遇算术拒绝，八国逐项Query／重载验收尚未运行，第一步仍未全部补齐。所有本批测试进程已退出，不把旧PID30432当作当前窗口。详见`docs/round12-13/POLITICAL_INITIALIZATION_MEMORY.md`及debug§4.101；以下状态按时间保留。

2026-11-20最新状态：选国标题已去除宿主自行追加的括号tag，只显示原生本地化名称；九国名称检查和5/5界面回归通过，保留PID30432菜单专用测试窗，截图已查看。顶栏批的21/21回归不代表真实世界通过：八国world8在政治初始化中私有内存增长至约44.2GiB，已主动停止并撤回临时预算扩大；第一步仍未完成，未推进下阶段。清理仍被执行策略阻止。下段“正在验收”是此前进度，最新结果以本段及游戏开发概览为准。

2026-11-20 当前批正在集中验收：按用户要求将真实世界检查扩展为 CHI／GER／USA／SOV／ENG／FRA／JAP／ITA 八国逐项权威 Query、国旗及保存重载对照，不以 CHI 代表整体。tooltip 改为原生 CSV 键，色码读取原 GFX `colorcodes`；源数据缺口退出 gameplay alerts，只有真实可执行 Decision 使用原生 frame 13 通知。集中 21/21（7.28秒）已通过，但八国真实世界尚未通过：先后暴露声明展开预算、静态布局重复覆盖、历史包路径摘要与空 Definition 类型冻结问题，不能沿用下文旧 world-11 报告无误。Kernel 审查未发现已证游戏业务硬编码；反向 friend 耦合另列。旧构建清理已盘点，删除命令被执行环境拦截，未释放空间。最终结果以游戏开发概览本批节及新日志为准。

下列“六类通知／诊断控制台”是已纠正的上一批方案，不是当前原生通知实现。

2026-11-20最新追加修复：原生书签列表统一边距、首项spacing及横向裁切恢复，保留原GUI/GFX/字体；跨帧动态控件身份固定。Release构建及菜单/GUI集中7/7（5.75秒）通过，六行完整布局和1936右侧点击选中截图已查看。当前保留PID30632为菜单专用测试窗，不初始化世界；之前顶栏world-11的权威世界验证仍单独有效。详见debug§4.98与游戏开发概览，不标记完整列表交互已经完成。

2026-11-20最新顶栏增量：14项权威读数、原生alerts六类通知、动态tooltip和国家本地化接入；缺失与显式零分开。开局复用已有省份来源生产者后计算当前IC、外交及money／fuel；首次fuel按用户确认的无库存门禁能力×30，仍受原油／IC／科技／修正约束，历史优先且不扣原油。原生内容保存初始化依据和缺口，Kernel／地图／逆向目录不改。集中19/19（7.07秒），`topbar-authority-world-11.log`真实窗口、27国外交／92国间谍缺口、37国money／141国fuel、幂等及重载全部通过；实鼠点击通知正确打开诊断控制台，截图已复核。广回归94/98中的本批预算失败已修复并单独通过，其余三项独立失败保留，不声称全仓绿色。supplies初始化、完整政治日增长、完整IC全国来源仍未闭合，合并轮不封存、不自动推进下一阶段、未提交Git。随后按用户截图追加原生书签装配纠偏，结果见游戏开发概览与debug§4.98；旧PID24060已关闭，不视作新布局窗口。

2026-11-20最新增量：权威地形Query与原生`GFX_terrainimg_*`回退已接，专图仍优先；旧“无专图隐藏”仅保留为历史阶段。三级边界按原笔刷有效区／8位编码修正，移除土地长边Chaikin；填色、高光与陆地拾取共用双侧ID覆盖，原黄色着色改为FX式淡白增亮。宿主最近距离0.02→0.07，字号、GUI几何及中键规则不动。Release全构建、集中25/25（15.93秒）、局部边缘GPU回归均通过，最终真实世界398061ms／27052实体／revision394，保存重载一致；PID18612保留。已查看梅州／大埔、安远近景截图；详细证据及剩余视觉边界见游戏开发概览最新节和`docs/round12-13/BORDER_SAMPLING_REVIEW.md`。加载只做计时及方案，未改性能实现。下面旧PID／地形未接结论均为旧批记录；合并轮未封存、未提交Git。

2026-11-20当前增量：用户更换后的1160张省份专图按权威`province.source_id`接入原`terrain`槽位；明确cover裁切保比例，不改原GUI尺寸或层级；无专图时清空并隐藏，实际地形回退仍待权威查询。省名字号16→24，原字库／Flat门控／淡入淡出及中键规则不变。新Release构建和集中19/19（39.49秒）通过，真实世界`round12-13-province-pictures-world.log/.err`全部PASS、stderr为空，954832ms／27052实体，保存重载一致。已查看宁波专图及放大省名实窗截图，PID13064保留且响应。下面“省份图片暂不接”均属早前阶段记录，不是当前指令；最新结果及12个图像ID差异见游戏开发概览“新省份专图与省名字号”。

2026-11-20最新界面反馈修复：顶部玩家国旗经权威tag绑定原GFX旗框／蒙版，邻接分类图标及CSV tooltip已接；省名改用原`tahoma_60/Arial45chi`，读取既有Flat状态进行时间淡入淡出。窗口拉伸统一比例，原GUI锚点、命中／输入法／tooltip与地图文字同步；中键／右键及地图几何不改。最终`round12-13-labels-flags-ui-final4-tests.log` **19/19、10.30秒**，真实世界`final4-world.log/.err`全部PASS且stderr为空，364132ms／27052实体，保存重载一致。实际宽窗／高窗、悬停提示与近景省名截图已查看，PID64460保留。具体证据、1500ms的Dillen呈现参数边界及7个缺旗tag见`docs/round12-13/NATIVE_LABELS_ADJACENCY_TOPBAR.md`；合并轮不封存，未提交Git。

2026-11-20最新省份／选国纠偏：**中键旋转／拖动，右键不旋转**，早前右键截图仅为旧错误版本证据。省份原邻接列表、核心／归属蒙版国旗、建筑已建绿色标记及未建隐藏逻辑已接；选国使用原lobby、书签、旗帜及同一权威日期预览，确认才初始化玩家。新增读取原GUI `format` 的对齐语义，不改原布局或相机算法。CGM／多人／独立场景／存档浏览／胜利条件、难度／领域自动管理设置及元首完整展示仍未接，合并轮不封存。省份图片已查明专图优先、普通地形图回退，仍待权威地形查询和接入确认；证据见 `docs/round12-13/NATIVE_PROVINCE_AND_START_REFERENCE.md`。本批最终测试结果见游戏开发概览新增报告，不沿用下方历史18/18或旧PID。

2026-11-20界面纠偏：迁入的 `.gui/.gfx` 是布局／资源权威。正式宿主继续复用世界、Query与事务，但撤掉另行设计的菜单、状态条和Decision外壳，直接绑定原生窗口；不重排原GUI，不把禁用控件或只读界面当作完整玩家操作。纠偏前87/87与world-final通过仅作该版本证据，新菜单结果单独记录于游戏开发概览，整轮仍未完成。

上述最新批次最终结果：`round12-13-native-panels-final3-tests.log` **18/18、11.57秒**，`round12-13-native-panels-final3-world.log/.err` 全部专项通过且错误日志为空；385103ms完成真实日期预览，选国／确认不重建、输入／邻接、只读与保存重载一致性通过。PID14160为保留的最终窗口；原生选国及省份截图已查看。省份图片仍未接入，数据／界面未完清单保留。详见游戏开发概览最新小节与debug§4.93。

同日输入／省份尺寸修复：宿主拖动按像素传给现有地图控制器；建筑Sprite在布局前绑定，尺寸按声明选择，其他Event固定槽位不变。省份图片区按用户最新要求暂停，原资源未动。本批集中18/18通过，真实世界窗口检查通过，另以系统鼠标拖动实窗并查看前后截图确认球体旋转；结果见游戏开发概览与 `round12-13-map-province-final-world.log/.err`。这不是完整界面或全部地图图层完成标记。

当前实施（2026-11-19起）：第12／13轮合并为完整玩家端，范围未缩减。正式入口为`apps/game/dillen_game`；异步会话、通用GUI输入／Query、资源初始化、Event通用模板、省份／Decision面板及地图文字正在集中验收。玩家事件不自动暂停。资源缺口见`docs/round12-13/RESOURCE_GAPS.md`，操作／图层义务见`docs/round12-13/OPERATIONS.md`；完整业务面板、动态图层和全流程尚未完成，不封存本轮。新测试过程及最终窗口以根游戏开发概览为准；旧第十一轮结果不算本轮结果，旧PID4996已关闭。

最新封存（2026-11-19）：第十一轮已按用户确认的策略基线范围收尾；经济／科研选择、外交提议、完整军事规划及AI事件选项具名移交第十四轮R14-13～17。保留显式玩家／AI保存、通用invoke_context、每日错峰Decision和小时航空维护入口；不声称实际成功返航或全部AI可玩。收尾修正被调用条件故障Source Map，验证嵌套RNG回滚，控制台四行完整展开归属和AI缺口。军事需求补查见`docs/round11/military-demand-evidence.md`，参考目录只读；未自动启动第十二轮，没有提交Git。下面第十轮和第十一轮首批的旧进度仅描述历史时点。

本次收尾Release构建／冻结通过，24层包摘要未变（112个Triggered程序／154个型号），基础回归85/85、376.41秒。最终`round11-closeout-window-4.out.log`于20:58:28完成ROUND11／POLICY WINDOW PASS，stderr为空：玩家／非活跃门禁、错峰真实Decision、原生GUI、重验／回滚及RNG／调度保存续跑通过。最终窗口PID4996可见且响应，恢复tick0／revision394／27052实体；`ai USA`归属和缺口已在实际画面复核。副本`dillen_round11_closeout_4.exe`与构建目标SHA256相同：`F3D1EE7292AB1D3671810B08CA4CE2B51FB0C58B5F9419DD074C6C4BE4878EA0`。首批85/85及旧PID57228／58876不作为当前窗口；详细报告见游戏开发概览和debug§4.90。

历史批次（2026-11-19）：第十轮按用户确认的“封存已验收部分，余项具名移交第十四轮”范围收尾。保留外交历史／来源、通行脚本与权威关系、直属参战附庸离战和已具备的正式Event/Decision通路；完整附庸、吞并／流亡、阵营／外交后果、贸易租借、conquer分别登记R14-08～12，第九轮原阻塞仍为R14-01～07。严格拒绝不是这些机制已经实现，不能绕过军事／库存／运输缺口。主备忘录§4.5.13、`docs/round10/README.md`与根目录游戏开发概览保留当批证据；本文件下方旧轮结果按历史保留。当时第十一轮未启动，未创建Git提交或标签。

本批收尾已验收：Release构建／冻结通过，85/85集中回归（382.57秒），最终`round10-closeout-window-4.out.log`真实窗口通过且stderr为空。新增正式Event／Decision按钮、当前动作资格重验、未知外交／未冻结conquer严格拒绝、原子回滚与保存续跑；世界恢复tick0/revision393。PID57172窗口保留，SHA256=`D03480BAA1D62E6AC86D77FE2E4D96DEE7246429CE0E43B5E698B2C5BA15C335`；本批未改游戏声明或24层冻结指纹。调整后的第十轮基线封存，不是原完整外交范围已经完成。

历史批次（2026-11-16）：第八轮已按用户批准的“封存已验证部分，余项分类移交”范围收尾，不是完成原计划的全部机制，也不自动启动第九轮。已修正通用聚合／图查询复制整个上下文的开销，并将单位属性刷新中的30处全体组件所有者扫描改为当前单位读取；日预算仍为6400万。未完成补给网络保留原型但由原生内容显式声明mode=deferred、status=deferred_round8_checkpoint，初始化不再覆盖模式，flow／convoy／consume不执行、不伪造库存或满足率。新版窗口状态条显示该边界。

Release完整构建及最终窗口增量构建通过（round8-closeout-build-3.log、round8-closeout-build-4.log）；最终内容上的集中基础回归84/84、25.62秒（round8-closeout-regression-final-3.log）。两个最终真实窗口均PASS：1933 JAP历史科研50%→50.24%，重载续跑一致；1936 CHI的5708省land_fort由0到2，批量合并、暂停恢复、完工及重载一致。日志为round8-closeout-research-verified-4.log、round8-closeout-construction-verified-4.log，stderr均为空。窗口PID26996／34880可见且响应，最终GL截图已复核；建设库存／实践／临近完工进度为明示夹具，科研日投入不注入这些值。完整报告见根游戏开发概览“最新收尾”，不复用旧失败／截图。

移交：第九轮先完成有效科技、军品、补给／船队及运输，再接部队任务／战略战；跨国偿付、贸易／租借及完整外交／conquer归第十轮，自动分配及AI归第十一轮，完整GUI／动态表现归第十二／十三轮。具体门禁见主备忘录§4.5.9和docs/round8，不把这些核心欠项推到第十四／十五轮验收期。历史小数规则、缺失定义和库存的严格拒绝保留；排错见debug §4.78。未提交Git或创建标签。

上一批已验证基线：Release构建、集中84/84（25.11秒）、第七轮联合专项及第八轮定点建设真实窗口通过；5708省land_fort从0到2，保存重载一致。旧窗口PID34796已为新版构建关闭。详见根游戏开发报告第八轮和debug §4.73，不将首条建设通路计为第八轮整体完成。

**历史入口（2026-11-15，第七轮收尾／第八轮启动时）：** 第七轮封存已验收的陆战／通行基础，第八轮首项为既有生产队列的省份目标与建筑落地。施工失去所有权或控制权时保留进度并暂停，恢复后继续。此后的实际移交范围以上方第八轮收尾及主备忘录§4.5.9为准，不把本段旧分工当作当前完成情况。

**第五轮已按用户最新授权封存为“事务与运行时装配基线”；最新状态见末节“2026-11-09：第五轮调整范围收尾”。** 完整玩法未实现，按功能归入第六至十轮；中间批次保留为历史记录，原“不得移交”的进度限制已被本次授权替代。仍为工作树 checkpoint，未创建 Git 提交或标签。

**十五轮游戏工程的后续进度：** 本文件保留原生交互集成批次的 checkpoint；新的逐轮实现与窗口化测试以根目录 `Project-Dillen游戏原生内容接入进度记录表.md` 为准，不把下文旧验收数字当作新一轮结果。计划见主备忘录 §4.5.4。

**后续路线（2026-11-08，文档调整，非新增实现）：** 用户采用“机制自定义与现有引擎底座保持不变，按各轮逆向成果合理重实现默认游戏规则”的初期策略，并指定 `hoi3_code/CURRENT_INVESTIGATION.txt` 为各轮概况入口。根目录 `Project-Dillen核心设计方案.md` §1.3、§4.5 已按该文件区分逆向事实索引和 Dillen 逐轮对照方法，不再把自行归纳的领域排期当作确认路线。下文“不启动经济/战争/AI”等限定描述本 checkpoint 的交付范围，不是后续永久禁令；既有具体 Dillen 规则与严格缺口继续有效。本次未构建或运行测试，未更新实现统计、指纹与验收结果，也未改逆向目录。

## 2026-11-08：阶段 1 — 恢复可用基线

- 起点：`06fea6d07`；本 checkpoint 是工作树中的已验证增量，尚未建立 Git 提交或标签。
- 修正 `native_semantic_binding_probe` 的旧树形假设；先严格验证国家主体 `active` 门禁，再检查其包裹的谓词，不移除或放宽生产门禁。
- 修复 `.dsource operators_from` 已有读取分支被属性白名单提前拒绝的问题。沿用已有导入缺失、循环、重名与来源保留校验。
- 增加有虚拟目录前缀的 Package Manifest 分类；保留根路径模板身份、优先匹配和全部既有黄金值。Decision 挂载不再因找不到 Manifest 而失败。
- 补登记 8 个上一批代码已有但遗漏登记的 Authoring 诊断码；没有通过修改黄金校验和掩盖回归。

### 集中验收

配置：Windows x64、VS 2022、Release，`BUILD_TESTING=ON`、`DILLEN_BUILD_STANDALONE_RUNTIME=ON`；Presentation、地图与逆向 Oracle 均关闭。

构建目录：`Project-Dillen/build-native-integration`。本轮最终构建成功，CTest **58/58**，75.38 秒；日志 `baseline-build-4.log`、`baseline-ctest-4.log`。前几轮分别发现断言、导入属性、挂载分类和黄金分类差异，最终修复生产原因并保留旧黄金契约。旧 11/11 不作为本 checkpoint 证据。

真实世界在 `1936.1.1` 启动：24784 实体、96355 组件、84052 关系、0 Mechanism；挂载 5 个已声明 Context Program。现有 `native_event_session_probe` 覆盖 Decision 双条件查询、提交前重验、显式 world 角色及保存重载。真实世界测试检查挂载及初始化，不代表正式游戏交互已验收。

真实世界 save/load/save 两份各 69385958 字节，SHA-256 均为 `6331f29d4e39d49cdd2da67d4cfd0394c7f9c7709963ef608248b34e75ce77e4`。保留已有内容缺口（unresolved=79 等），没有编造初值或修补原文。

### 后续顺序及边界

1. 阶段 1 已完成上述无界面配置的验收；不宣称所有构建组合或 GUI 已通过。
2. 阶段 2：已定义的动态身份、owned/neighbor、完整地区集合及现有状态读取。声明复用 Query/Semantic IR，不逐国家或建筑写代码分支。
3. 阶段 3：既有状态 Effect 与内容声明的不变量维护；未知领域机制保持严格诊断。
4. 阶段 4：正式 Event/Decision 与同一历史世界、原生 GUI、原子提交和重载的完整验收；不以旗标样本代替。
5. 阶段 5：前述稳定后再接日期/tick、派发、调度和挂起保存；未定义的机制规则不从逆向行为推定。

本阶段未改 Kernel/World/Runtime/Persistence、地图、逆向资料或游戏原文；未打开窗口。

## 2026-11-08：阶段 2 首批 — 动态身份 Scope

- 原生操作符声明支持 `root = entity_type`、`query_type`，以及可选的 `key_pattern`、`key_type`、`key_case`、`identity_component`、`identity_field`。后者按调用处块键生成类型化身份过滤，复用原有 EntityType Query 与 Semantic Scope，不按国家或省份分支执行。
- Event 公共声明新增两类 Trigger Scope：三字母国家键查 `dillen.country.identity.source_tag`（大写归一化、过滤非活跃主体），数字省份键查 `dillen.map.geography.source_id`。源省份 ID 不当内部 Entity ID，未知或未加载目标返回 NoMatch。Decision 通过既有 `operators_from` 复用这些声明。
- 显式命名操作符优先；重叠的动态匹配严格报错。错误正则、未声明的块名、溢出的整数身份、标量冒充 Scope、无效类型或未使用的关系配置均不静默接受。嵌套 Scope 不重绑显式 FROM/THIS 角色。
- 扩展既有 `native_semantic_binding_probe` 和 `native_event_session_probe`，没有新建逐业务探针。覆盖通用非国家键、来源 Span、冲突诊断、大小写、未知对象、跨层嵌套、角色不变、目标失活后条件更新、重载后查询恢复。
- 本批构建及集中 CTest 再次 **58/58**（80.78 秒），日志 `scope-build.log`、`scope-ctest.log`。真实世界原有启动/保存/重载回归通过；动态身份的运行用例当前在既有交互测试世界中验证，未冒充真实世界正式交互验收。

### 仍未完成，按原顺序继续

- 阶段 2 尚缺 owned/neighbor、全量具名地区集合与剩余已定义状态读取。没有重写用户集合规则，没有截断 `#SF-Editing` 后的地区。
- 当前动态身份以现有类型枚举＋身份过滤下降，不绕过执行预算。全省份查询的工作量随已加载实体数增长；真实世界 GUI 集成时必须核对组合查询的预算，现有独立 Event 测试窗的 512 指令预算不能直接作为全世界查询验收依据。本批未擅自提高 Kernel 默认预算。
- 阶段 3—5 未开始：关系 Effect 的 active 一致性、正式交互 GUI/事务完整通路及最小动态世界仍待完成。没有暗加资源初值、建筑上限或 Modifier 时序规则。

## 2026-11-08：阶段 2 第二批 — 集合与完整地区

### 已完成

- `any_owned_province` 对当前国家的所有权与控制权路径作 exists 并集；`any_neighbor_country` 沿控制省份的双向陆邻接查控制国家，排除自身与非活跃国家。复用公共 Scope 语法下降成既有 Query/IR；本批路径组合仅用于只读 exists，不冒充通用集合 count 或批量 Effect。
- 完整 `map/source/region.txt` 以静态 Definition、地区实体、成员 Relation 接入同一主世界：2250 个地区、21152 条去重成员关系；包含 `#SF-Editing` 后定义，不改变地图渲染。地区重叠独立，未删除原文重复成员。
- 具名地区 Scope 只匹配已登记 Definition，再查当前世界身份；以非空且全部成员满足为真。缺少当前世界实体或空地区为假；未知业务块仍拒绝，嵌套保持 FROM/THIS 显式角色。
- 用户确认的 `peace`（114 处）、`ai_prio`（30 处）作为静态标记保留，Trigger 成员仅取数字 ID。通用 `source = items` 投影必须消费全部源项，未声明标记、结构错误、重叠映射均报错。
- 原文含 `catalu�a_region` 损坏名称；不猜原名、不改原文件，内容显式声明身份转义，内部用合法符号保存原字节对应身份，`source_key` 仍保存原文。Definition、实体、关系源及选择器使用一致的声明。
- 静态 Relation table 从声明的 Definition 字段装配成员关系；重复目标去重、不同来源可重叠。修复 Kernel 通用编译闭包遗漏实体组件初值中 StaticDefinition 引用的问题；没有地区／国家专用内核分支。存档仍严格拒绝悬空引用。
- 原生世界 CLI 支持 `area <原文地区键>`，显示成员、静态标记及 `static_source=原文路径:行号`，不另建世界或窗口。

### 集中验收结果

沿用阶段 1 的 Windows x64/Release 无界面配置。最终构建成功，CTest **58/58**，78.21 秒；日志 `collections-build-4.log`、`collections-ctest-4.log`。未新增独立探针程序、未改单项黄金值；在既有用例中覆盖多路径嵌套、非活跃邻国、地区非空全称、重叠成员、未知业务拒绝、角色保持、关系变化及重载，以及静态资料闭包／裁剪。诊断注册表新增 1 项至 189。

真实世界 `1936.1.1`：27034 实体、98605 组件、105204 关系、0 Mechanism，仍为 5 个 Context Program；既有显式内容缺口 `unresolved=79` 保留。地区检查：`rehe_region` 13 成员、`SF_Shanghai` 4 成员、`france_mondane` 4 成员、`finland_etela_kannas` 3 成员，后两者分别保留 peace / ai_prio。保存重载后再次核对 SF_Shanghai 与原文来源。

两次存档均为 70246058 字节，SHA-256 均为 `10e3f38820f957b4a71b44ba3dcbec74cad055fb42711f22bb8a63c3f7653728`。这是新内容指纹下的重载一致性，不承诺此前 checkpoint 存档跨指纹加载。

### 剩余边界

- 阶段 2 未全部完成。`any_neighbor_province` 所需海邻接／跨海通道尚未完整接入：当前 `map.world` 邻接只有栅格边界来源，不能把 `map/source/adjacencies.csv` 的通道遗漏后仍声称支持。已有建筑、数值、旗标与任职状态读取仍按原计划收尾。
- 新集合谓词的运行回归在既有交互测试世界完成；真实世界本批验证的是地区数据装配、来源查询和保存重载，尚非正式 Event/Decision 的 GUI 交互验收。大集合执行预算仍须在正式交互挂接时验证。
- 阶段 3—5 仍未开始。本批未改游戏原文、渲染、逆向资料；未打开窗口、未提交 Git。新增与既有增量仍在工作树，debug 排错细节见根目录备忘录 §4.50。

## 2026-11-08：阶段 2—4 增量 — 状态、事务不变量与正式 Event

本节为最新状态；前面各批保留为历史证据，不能将其“未开始”描述当作当前进度。仍是 `06fea6d07` 之上的工作树 checkpoint，未提交或打标签。

### 状态与连接

- 原始 `map/source/adjacencies.csv` 由声明式表格前端投影为统一 CST/Source Map，再进入既有静态 Definition/Relation table。字段、分隔符、终止行、过滤及重复源合并均在内容声明，不按文件名或地图业务写 C++ 分支。表格支持单行引号字段及双引号转义；多行引号严格拒绝，不宣称替代本地化 CSV 的全部语法。
- 174 条原始连接（147 sea、19 river、8 canal）保留类型、Through、Comment；形成 172 条去重连接及 19 条陆连接。省份 neighbor 使用双向栅格与明示连接；国家 neighbor 的额外陆连接仅取 river。不推导运河权限、行军或外交通行机制。完整地区及标记规则沿用上一批，地图渲染不改。
- 接入 11 种已有建筑等级、energy、流亡政府和 neutrality/national_unity 的读取。两项政治数值由国家历史明确赋值，保存在内容声明的 Object 成员中；缺失成员仍缺失，不造 0，已有数据不裁剪。

### Effect 与不变量

- 原生 operator 可声明 typed argument 与通用 Effect Block body；仅对 IR 常量中的 `$argument` 作类型化替换，不运行字符串宏或动态 opcode。Source Map 保留声明与调用来源；复用已有解析、语义解析和事务执行。
- Effect Block 支持显式最小／最大匹配数，默认保持旧行为；动态国家／省份 Effect 目标要求唯一存在。RemoveRelation 支持显式关系类型与两端上下文，下降为已有 WorldCommand；未增加国家／领土 Kernel 操作码或存档命令格式。
- 省份 Scope 下 `add_core/remove_core = TAG` 幂等修改核心关系；不与所有权／控制权混用。`secede_province = TAG` 按本轮确认同时移交所有权与控制权，原／新所有者 active 与变更同笔维护；流亡政府失去最后领土仍活跃，获地国家可重新活跃。读取本笔事务新值，失败全回滚。
- neutrality/national_unity 按显式 Decimal 增减，无隐含上下限；缺初值拒绝并回滚先前修改。回归包含小数、负值、未知目标、多次转移、幂等核心、失活／复活、流亡及保存重载。

### 正式 Event 与真实世界

- 正式 `ReoccupationOfTheRhineland.txt` 中 1001/1002 各新增独立 `option_id = acknowledge`，仅这两行原文增量；标题、正文、name、图片、Effect 不变。专用布局复用公共操作符并冻结到主世界。没有为了验收删条件、改 Effect 或新增旗标示例。
- 现有 `dillen_event_test --world 1936.1.1 --subject CHI` 复用主世界启动、原生 EventWindow/gui/gfx、65 份 CSV、模板和交互适配器；不加载独立玩法夹具。控制台仍由 `~` 打开，支持 event/world/save/load；未登记业务保留明确拒绝。
- 1001/1002 通过显式调用，在同一历史世界由 GUI 点击令 CHI neutrality 从 100 → 97 → 94；保存后加载再保存字节一致。已打开面板后让主体失活，提交前重验拒绝且 revision 不变；恢复存档后可继续。无 trigger 的显式调用例外仍套用内容声明的 active 门禁，不能绕过。
- 这是正式 Event 的通路验收，不是莱茵兰 Decision、跨事件调度或原引擎行为复现。当前窗口使用 CHI 是显式测试主体，并未宣称该事件由历史机制对 CHI 自发触发。

### 当前世界与集中验收

- 无界面 Windows x64/Release 本批最终构建及 CTest **58/58，78.96 秒**：`build-native-integration/formal-world-build-5.log`、`formal-world-ctest-5.log`。不是旧 11/11，也不是仅单项通过。
- Presentation 配置最终集中验收 **3/3，132.53 秒**：`event_interactive_check`、`event_historical_world_check`、`native_interaction_panel_probe`；日志 `build-render/formal-event-build-9.log`、`formal-event-ctest-9.log`。其中真实历史 GUI 路由测试 132.52 秒；这是三个相关用例，不是全部 97 个 Presentation 配置测试或 GPU 自动验收。
- 已打开可见窗口 `Dillen Native World - 1936.1.1 - CHI`，核对处于 `WinSta0/Default` 桌面并检查目标窗口截图：`build-render/formal-world-visible-9.png`；原生标题、正文、选项正常显示，没有右侧独立夹具控件。控制台截图 `formal-world-console-9.png` 显示实际 27034 实体、CHI neutrality=100/national_unity=50、dissent=missing 及原文损坏诊断。可用 `~`、`event 1001` / `event 1002`、`world`、`save/load` 人工检查。
- 真实世界 `1936.1.1`：27034 实体、98751 Component、105395 Relation、0 Mechanism、7 个 Context Program；已有 `unresolved=79` 保留。初始化 coverage：applied=64228、assembled=28、catalog_baseline=125946、empty_baseline=17149、missing=72801、no_history=3592、unbound=14834。它们是条目状态，不是已实现机制的比例。
- 主世界 save/load/save 均为 70281942 字节，SHA-256 `57ce669fafcc5cb83e5bbb923fd40c61a840dfa5025b89258c1f4a929f1ce401`；本次直接核验两文件相同。不承诺旧内容指纹下的存档跨版本兼容。

### 明确剩余范围

- 阶段 2：现有任职谓词覆盖 head_of_state/head_of_government，其他任职读取不能视为已全覆盖。大集合组合查询的主世界预算尚需正式交互检验，不能用两个简单 Event 证明任意集合性能。
- 阶段 3：国家 Scope 数字形式的核心 Effect、地区／owned 集合批量 Effect 仍待需求驱动接线。拥有同名 Trigger 不等于 Effect 已实现；未知 Modifier、建筑超限、资源初值或领域机制仍不猜测。
- 阶段 4：正式 Decision 的 GUI/原子变更/重载链未完成。已有样本覆盖 potential/allow 的双条件重验，但不是正式内容验收；现有 Event 面板要求显式选项，Decision 的无选项提交及原生界面绑定仍须接通。检查过的 new_deal 尚需 Modifier 实例及 duration=-1 等规则；莱茵兰决议还需日期、战争／联盟、单位计数、关系／威胁、缺失资源和跨事件调用。不得删这些依赖以声称完成。
- 阶段 5 未启动。tick 仍为 0，历史截止日期不是当前日历推进契约；没有引入每日轮询、MTTH、AI 选项策略或到期顺序。
- 本批没有改地图渲染、`.gui` 布局、逆向成果、原始 region/adjacencies 或原生资源编码。仅同步用户既有 eventwindow.gui 的资产摘要。排错过程和另行发现的通用 optional/Null 持久化问题见 debug §4.51。

## 2026-11-08：批量 Effect 与正式 Decision 收尾

本节替代上一批“明确剩余范围”中的已完成项；仍为工作树 checkpoint，没有提交或标签。

### 声明与通用边界

- 十类部长任职谓词复用 related_field；缺少任职关系返回假，不推导资格。
- 数字省份 add_core/remove_core 和国家标识形式使用声明式参数模式重载；多重命中拒绝，不按注册顺序选分支。目标不存在或歧义回滚；重复增删核心幂等。
- 具名地区（含 #SF-Editing 后定义）和 owned 批量 Effect 已接通。owned 为所有权与控制权的稳定去重并集；成员在该 Effect Block 执行前捕获，内部关系变化不造成重复或漏执行，limit 可读取已暂存的新值。邻接 Query 原有语义不变。
- Kernel 仅新增通用多 Relation 遍历，端点类型必须一致；集合与额外遍历计入预算。Authoring 允许结构化双参数绑定到通用 Effect Body，不增加游戏 opcode 或改变存档 tag。
- 用户确认 `duration=-1` 为永久，同主体同名永久实例重复添加幂等。当前只显式导入 `us_new_deal` 的静态定义，用国家组件 Object 的类型化 StaticDefinition 引用登记，不把 Modifier 混成旗标。有限期、缺省时长、移除和经济公式仍未实现，未知定义或非 -1 持续期拒绝整笔操作。
- 正式 `USA.txt:new_deal` 原文不修改；potential/allow 均在提交前重验。只注册这一条决定，同文件 gear_up_for_war 的原始 CST 保留但不投影为可执行交互；全语料布局测试明确区分这种选取与丢失源文。
- 无选项面板使用唯一的 UI 操作身份而非伪造选项 ID，可直接绑定原生 `diplomatic_decision_entry/select_button`。布局、按钮贴图和字体来自既有 country_diplomacy.gui/gfx，名称来自 CSV，位置来自原生 decisions_listbox；没有重做外交窗口或修改原生 GUI 几何。

### 集中验收与产物

- 无界面 Release 本批最新 **58/58，160.81 秒**，`build-native-integration/batch-effects-build-5.log`、`batch-effects-ctest-5.log`。覆盖新重载、双参数、集合去重、事务回滚、缺任职关系、真实启动与重载；不是沿用上一批结果。
- 真实世界：27034 Entity、98897 Component、105395 Relation、0 Mechanism、8 Context Program；unresolved=79 保留。两个存档均为 70286991 字节，SHA-256 `b44e68f5d76a7cc85b797589e5c1f320a8570d75ced9a1ed9c174d1628605e25`，逐文件核验相同。只保证当前内容指纹的重载一致性。
- 先保留旧可见窗口，以同一 MSBuild 项目重定向 OutDir 输出候选产物进行检查；收到用户“结束进程”后核对路径并结束 PID 43028，完成正常路径 `build-render/apps/event_test/Release/dillen_event_test.exe` 重建。没有重开可见窗口，不宣称新 UI 已人工/GPU 验收。
- Presentation 最终相关集中 **3/3，94.52 秒**：event_interactive_check、event_historical_world_check、native_interaction_panel_probe；日志 `build-render/decision-final-build.log`、`decision-final-ctest.log`。正式 1001/1002 继续通过；new_deal 在真实 1936.1.1 世界经原生按钮同时写 nd 和永久类型化实例，重复添加保持单实例，未知定义/有限时长回滚前置旗标，重载后资格变化拒绝再次提交。不是全部 Presentation 测试或所有决定的验收。

### 未扩大范围

阶段 5 的运行时代码尚未接入，时间规则已按用户授权查证（下一节）；跨事件调用、确定性调度及挂起保存仍待接线。没有复制 HOI3 轮询、MTTH、AI 或经济公式。正式 Decision 的有限通路不证明所有 Modifier 或其他决定可执行，也不证明大集合组合查询的任意性能。地图、逆向目录、原始游戏文本编码均未改动。本批 debug 统一记录于根目录 debug 备忘录 §4.52。

### 阶段 5 时间规则：参考依据（实现进度见下一节）

用户明确允许 tick 时长及日历参考本仓库逆向成果。已结合第四轮时钟报告、第十轮原始月长字节、第十四轮更正和第十五轮最终汇总核对；这是该修改版的静态证据，不是本轮进程观测。

- 一个权威逻辑步对应一游戏小时；24 小时一天，固定 365 天一年，不设闰年。
- 月长为 `31,28,31,30,31,30,31,31,30,31,30,31`；不是每月 30 天，也不是带闰年的公历。
- 依据：`hoi3_code/world_construction_2026-10-15/phase_04/daily_update_schedule.txt:8`；月长原始证据 `phase_10/run_15/600_month_length_table.response.json`，地址 0x01713294 的 48 字节，证据 ID `ev_edcc0658d3fe8c5c61ab3f2fccdd3f6e0944cd4f806417a623651add06415b5e`。样本 SHA-256 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。
- 第十四轮 `residual_quick.txt:20` 仅确认速度五档；档位与现实时间间隔的换算仍未闭合，不从逻辑小时推导墙钟速率。
- Dillen 后续通过内容声明日历与单位，Kernel 的 tick 仍为通用计数；不带入参考实现的日期常量偏移 43800000、内存偏移、同步命令或每日/月度业务调用。
- 最小下一步为持久化启动日期锚点、从既有权威 tick 查询当前日期、显式单步及跨日/月/年和保存重载验收。既有历史正整数三元组截取规则不偷偷改写；日历推进必须另行校验锚点有效性。跨事件派发、到期顺序和 AI 不与此次日历取值混为一项。

## 2026-11-08：阶段 5 首批 — 声明式日期与显式推进

本节为当前进度，替代前文“阶段 5 尚未实施”的状态。仍为 `06fea6d07` 之上的工作树 checkpoint，未提交或打标签。

### 实现范围

- 日历使用既有 `.ddefschema/.dstatic`，原生内容声明每步 1 小时、每日 24 小时及固定无闰年月长；`host/world_clock` 仅处理可配置的正整数单位与固定月长周期。Kernel、存档编码和原历史正整数三元组截取规则本批不变；动态日期锚点另行严格校验，不接受该日历中的 2 月 29 日。
- 日期锚点、起点 tick、初始化状态及类型化日历引用存入同一权威 world Component。启动只初始化一次；当前日期由存档中的锚点与权威 tick 推导，不保留另一份可变日期或从本次启动参数重建旧存档日期。非法绑定、错型、缺失日历、负数、无效日期及整数溢出明确拒绝。
- 无图形入口支持 `clock`、`tick [count]`；既有原生 GUI 的 `~` 控制台支持 `tick [count]`，`world` 显示当前日期、小时及 tick。逐步调用原有 `RunTick`，不另起调度器、墙钟循环或每日轮询。多步推进不是一笔原子事务；失败报告已完成步数，不虚称全部回滚。
- 原生 Event/Decision 提交改用当前权威 tick，不再固定为 0；推进后刷新当前面板资格，提交前仍重验。GUI 布局、素材、地图、逆向目录及原始游戏文本编码均未改变。

### 本批集中验收

- 无界面 Release 构建与全量 CTest **58/58，79.25 秒**：`build-native-integration/clock-build-2.log`、`clock-ctest-2.log`。
- 相关 Presentation CTest **3/3，89.47 秒**：`build-render/clock-gui-build-2.log`、`clock-gui-ctest-2.log`。不是全部 97 项 Presentation 测试，也没有新开可见窗口或进行本批人工/GPU 验收。
- 既有会话回归新增非原生日历（每日 10 单位、每 tick 3 单位、月长 2/3），验证声明独立性、跨日/月/年、无闰年、重复初始化、无效日期及溢出拒绝。既有排队 WorldTransaction 在存档重载后同 tick 执行，最终保存字节与连续运行一致；另一启动日期的会话载入旧档仍使用旧档锚点。
- 真实世界：27034 Entity、98898 Component、105395 Relation、0 Mechanism，8 个已声明 Context Program；`unresolved=79` 仍保留。1936.1.1 00:00 的 tick 0 推进至 1936.1.2 01:00 的 tick 25，保存后再推进至 tick 49，重载准确返回 tick 25。
- 两份真实世界存档均为 70287341 字节，SHA-256 `94f3b8eaf806a4309594cf502ca58dd4d4720cd20438d8e5909412fe426acdd7`，逐文件核对一致；仍只保证相同内容指纹的重载，不承诺旧 checkpoint 存档跨指纹兼容。
- 正式 GUI 回归通过控制台输入 `tick 25`，随后 Event 1001/1002 在 tick 25 提交，CHI neutrality 仍为 100 → 97 → 94；USA `new_deal` 同样在 tick 25 通过原生按钮提交。资格变化拒绝、事务回滚、永久单实例及保存重载继续通过。没有新增逐业务探针程序。

### 尚未完成

- 当前日期已有 Host 查询，尚未绑定成原生日期 Trigger；不能把 UI 显示日期等同于脚本日期条件已接线。
- 排队 WorldTransaction 的回归不等于跨事件 Context Program 调用、延迟事件资格重验或挂起选择的语义级保存。上述交互调度仍待沿既有原语接入，不把预先下降的旧状态事务当成未来事件执行。
- 有限期 Modifier、到期处理/更新顺序、墙钟速度映射、AI/MTTH/冷却仍未实现或未定义；不从日历参考擅自补业务规则。后续只补这条最小动态通路，不扩大经济、军事或全部历史解析范围。

## 2026-11-08：阶段 5 第二批 — 独立调用与待选存档

本节为最新工作树 checkpoint，更新前文“挂起选择尚未保存”的状态；不是全部跨事件脚本已经接线，未提交 Git。

### 用户规则与实现

- 同主体、同事件、同 tick 的重复调用各自保留，使用既有 Inbox 单调序号，按到期 tick/提交序号稳定列出；调用优先级固定为 0，不去重，不添加已执行标记或冷却。未声明延迟的调用在父事务成功后同 tick 进入待选择，不偷加一个逻辑小时，也不自动选择第一项。
- 复用 Algorithm Inbox/WorldTransaction/存档编码，不创建第二个调度器或并行权威状态。内置的通用调用协议使用独立 `context_call:` 哈希域，区别于普通算法通知；普通通知仍必须在未来 tick，到期调用不会被普通广播阶段取走。显式未来 tick 的调用未到期不能选择。
- `PrepareContextCall` 只准备命令；调用发布随父事务同笔提交，失败连同序号分配回滚。保存冻结程序、类型化主体和角色，保留 missing/empty 区别。`ApplyContextCall` 从当下状态重新检查资格、执行已选入口，Effect 与调用消费原子提交；失败保留，已消费序号拒绝重用。不是提前保存一笔按旧世界下降的 Effect。
- 入队严格检查已登记程序、载荷形状/类型及引用。主体以后失效时保留调用身份和诊断，不造主体、不过期默认放行；允许该待选状态保存，执行仍由既有 missing/empty/fault 规则拒绝。冻结程序/静态引用以及普通通知的保存校验不放宽。
- 既有原生面板支持按调用序号恢复并重验。历史世界控制台新增 `call 1001 CHI`、`pending`、`resume <序号>`；复用原生 EventWindow、CSV、按钮及提交路由，不新增窗口布局。原 event 命令仍是直接调试/预览，call 则创建可保存的独立待选实例。
- 调用协议 v1 加入**含 Context Program 的 Ruleset 指纹**；否则旧二进制可能把未来调用误当普通通知读取并丢弃。存档磁盘版本/编码/tag 不变，旧无调用程序的黄金值不变；旧含 Context Program 的 checkpoint 存档不保证直接跨协议加载。新协议 ID 增加独立 golden，不重置原值。

### 最终集中验收

- 无界面 Release 全量 **58/58，78.45 秒**，`build-native-integration/context-calls-build-3.log`、`context-calls-ctest-3.log`。
- 相关 Presentation **3/3，99.94 秒**，`build-render/context-calls-build-3.log`、`context-calls-ctest-3.log`。不是全部 97 项 Presentation 测试，没有新开可见窗口或宣称人工/GPU 验收。
- 既有 native_event_session 回归覆盖同笔/跨笔同 tick 重复请求、独立序号、父事务回滚、未到期拒绝、选择资格重验、预算/缺选项拒绝、重复消费拒绝、主体删除后的保留及保存、角色恢复、未知程序存档拒绝和相同明确选择续跑字节一致。没有新增逐字段探针程序。
- 正式历史 GUI 通过控制台 call/pending/resume，在 tick 25 保存 Event 1001 待选调用，恢复原生面板提交，再载回未选档重复同一选择，最终权威保存字节一致。原有 1001/1002 和 USA new_deal 全通路继续通过。
- 主世界仍为 27034 Entity、98898 Component、105395 Relation、0 Mechanism，8 个 Context Program，unresolved=79。当前目录指纹 `c90bb7a817a3c62c1112e001ffeec040`；主世界 save/load/save 均 70287341 字节，SHA-256 均 `4bc34f669d25b8c24cf33c563e22655f33e05b01a926f95c9ba8deb4d80e0b84`。该主世界启动存档不含待选调用；待选保存另由上述会话/GUI 回归证明。

### 下一步边界

`country_event/province_event` 的原生操作符声明及下降仍未接入本调用入口，不能因调试控制台可登记就宣称原文跨事件已执行。下一步优先补这条文本通路及实际调用处的显式角色绑定，继续拒绝未知业务；不新增领域模拟。日期 Trigger、原生延迟单位、完整外部选择命令日志、有限期到期/更新顺序及独立 AI 仍分别待完成或定义。

## 2026-11-08：五阶段最小通路收尾

### 范围核对

| 阶段 | 当前最小交付 |
| --- | --- |
| 1 基线 | 主体 active 门禁与断言一致；Decision 双条件重验、操作符复用、正式世界挂载纳入集中回归 |
| 2 Scope/状态 | 动态国家/省份、owned/neighbor、含 #SF-Editing 后的完整地区、已有建筑/旗标/数值/十类任职读取，复用 Query/Semantic IR |
| 3 Effect/不变量 | 已定义数值/旗标、核心、双权领土移交与 active 同笔维护、稳定集合批量效果、类型化 Modifier 实例；未知业务严格拒绝 |
| 4 正式交互 | 1936.1.1 权威世界中正式 1001/1002 与 USA:new_deal，原生 GUI/GFX/CSV、提交重验、原子变更、查询与保存重载；原文条件未删减 |
| 5 最小动态世界 | 同一日历与日期 Trigger、标量文本跨事件调用、确定性独立待选及保存恢复、有限期 Modifier 查询失效和物理清理 |

这不是全部原生 Event/Decision、全部历史或领域机制完成。此前已批准的原子主体/选项执行、显式选择与角色、未知业务拒绝等 Dillen 契约继续优先，不照搬参考引擎的完整行为。

### 本批补齐

- `call_context` 复用既有 ContextCall/Inbox/WorldTransaction；目标身份静态冻结，目标 Scope 与角色由声明给出，不自动扩张 required_context_programs。先登记所选程序签名再解析体，前向/互相调用不依赖文件顺序；互相引用只登记待选请求，不递归执行。入队角色类型与已提供集合基数均校验。
- 原生标量 country_event/province_event 已有操作符声明。国家调用显式传父主体为 action_source、目标为 action_recipient；省份调用传 action_province，当前来源要求国家，不猜省份 owner。入队对被调用程序条件求值：NoMatch 跳过，Missing/Empty/Fault 回滚；选择时仍重验。同 tick 重复请求独立编号、父事务失败全部回滚、无自动选项或额外小时延迟。
- 原生 year/month/date 通过通用 Predicate Body 和类型化引用读取相同 clock/calendar。Host 与 Semantic IR 共用 `FixedCalendar`；支持不同月长、日单位和 tick 单位，不将原生月长或日期偏移写进 Kernel。未初始化、无效日期及溢出严格拒绝；月编号沿既有 Dillen 声明为 1 基。
- Modifier：`-1` 永久，非负整数 duration 按声明日历的天数换算；有效同名实例不刷新、不重复。有限实例保存类型化 Definition 引用和绝对截止单位，截止等于当前时间仍有效，严格小于才失效；显式移除同时处理永久和有限期。只有已导入的 us_new_deal 定义，未实现经济加成公式。
- 用户明确要求物理清理：新增内容 `country/mechanisms` 包，`modifier_expiry` 机制沿已有 RunTick 的 Tick 算法阶段运行，用通用 Object Filter 删除过期成员。沿原有调度阶段顺序，没有第二队列、墙钟定时器或内核 Modifier 分支。第一步严格越过截止时刻即清理，永久实例不参与过滤；实例和机制按原存档契约保存。

### 参考证据与采纳边界

本次只读核对既有静态逆向成果，没有启动或修改逆向会话；样本 SHA-256 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`。

- `hoi3_code/world_construction_2026-10-15/phase_10/script_semantics.txt` 的 Scope、332/333、331 节，以及同目录 `run_15/332_e_country_event.response.json`、`333_e_province_event.response.json`、`331_e_add_country_modifier.response.json`：标量调用、来源/目标和有效实例不刷新。没有据此引入原引擎 RNG、AI 或 immediate 提前提交。
- `phase_10/run_15/530_country_modifier_add.response.json`：持续期按 24 小时/天换算；Dillen 使用内容日历的 units_per_day，不复制二进制偏移或负数哨兵。此前已确认的 -1 永久语义不改。
- `phase_07/run_11/538_modifier_refresh.response.json`（004DDD80）：国家 Modifier 表的严格 `< now` 到期移除与后续经济聚合。只采纳有效期及移除，经济聚合不进入本轮。第十四轮同编号文件是另一条计时标记路径，未混当 Modifier 证据。

### 集中验收

- Windows x64 / VS2022 / Release，无界面最终 **58/58，75.03 秒**，日志 `build-native-integration/five-stage-build-final.log`、`five-stage-ctest-final.log`。包含新增前向/循环调用闭包回归，不沿用旧 11/11 或上一批数字。
- 相关 Presentation 最终 **3/3，244.57 秒**，日志 `build-render/five-stage-build-verified.log`、`five-stage-ctest-verified.log`：event_interactive_check、event_historical_world_check、native_interaction_panel_probe；包含 Modifier 缺失/有效/截止等号/到期/永久查询断言。不是全部 Presentation 测试，耗时包括多次真实世界保存/重载与显式 tick 清理。
- 扩展现有测试，不新增逐业务探针：非原生日历日期条件、未初始化/非法日期拒绝、文本同 tick 调用及角色、父事务回滚、待选保存重载、未知/未冻结目标拒绝、显式选择后的相同字节续跑。
- 正式 GUI 回归保持 1001/1002/new_deal，并用原生 Effect 片段 `CHI = { neutrality = -1 country_event = 1001 }` 验证父事务先完成、子事件不自动执行、原生面板选择、未选存档恢复及相同选择续跑。该片段是测试输入，不冒充新增正式事件或莱茵兰完整决定。
- 有限期路径用真实世界和已导入静态定义验证：加 1 天、重复 30 天不刷新、24 步截止等号仍有效、第 25 步物理移除、移除后再添加和显式删除、等待到期保存/恢复后结果字节一致。正式 new_deal 仍为永久实例，原文不改。
- 当前主世界：27034 Entity、98898 Component、105395 Relation、1 个内容清理 Mechanism、8 Context Program；unresolved=79 保留。指纹 `02048ab4371bbc46072a6b749127ea3d`；两份启动存档均 70288822 字节，SHA-256 均 `0c0284707d4450e2004cdbb31ceacfe40d431657424e949e9575d1c336289c01`。只保证相同内容指纹重载，不承诺跨旧 checkpoint 迁移。
- 已打开并保留可见窗口 `Dillen Native World - 1936.1.1 - CHI`（本轮 PID 37532），启动参数 `--world 1936.1.1 --subject CHI`。核对 IsWindowVisible，并查看目标窗口截图 `build-render/five-stage-visible.png`：原生 CHI 背景、1001 标题/CSV 正文和选项实际可见，不只检查句柄。可按 `~` 使用 world、event、decision、call/pending/resume、tick、save/load；操作顺序见 `demo/event_test/README.md`。窗口显示核对不等于全部模板/GPU 效果人工验收。

上述收尾时的剩余项已在下一节逐项处理，不再作为未经分类的开放工程清单。

## 2026-11-08：剩余边界统一处置

用户明确确认：**只补齐现有静态资料和交互通路，验证严格拒绝与保存重载；新领域机制及完整外部命令日志单列后续，不启动实现。** 以下处置不把“暂不实施”写成“已实现”。

| 原边界 | 本轮处置 | 验收或进入后续的条件 |
| --- | --- | --- |
| 原生 days 块式调用 | 明确不支持，不再列作等待逆向的通用缺口 | 第十四轮已核对全部读取器：days 属于 MTTH，不属于调用 Effect；块式调用回归严格拒绝。Dillen 若新增该语法，须另给内容契约；显式 tick 延迟不变 |
| 省份主体/来源与正式样本 | 接通正式 18050、国家来源和省份来源、显式 world、原生窗口选择与待选保存 | 国家/省份来源分别为类型化 action_source/action_source_province；目标为 action_province，不猜 owner/controller；其他省份业务不自动登记 |
| 已有 Modifier 静态资料 | 从只导入 us_new_deal 改为导入 event_modifiers.txt 全部 696 项 | 类型化数值、原键与 Source Map 保留。只登记资料和实例，不执行经济/军事加成 |
| Modifier 缺省时长 | 明确拒绝，已有 -1/非负整数契约保持 | 缺失 duration 的回归必须报错；没有从反编译片段臆造构造初值 |
| 经济公式、资源缺失初值、建筑超限、战争/外交/部队、AI/MTTH/冷却 | 按用户确认排除本轮 | 需要独立的 Dillen 内容机制、状态与规则；不能因逆向有同名功能直接搬进 Kernel |
| 完整外部命令 Replay | 按用户确认不启动新日志系统 | 保持待选存档及相同明确选择续跑；不冒称记录了完整外部输入，也不扩展存档格式 |
| 任意集合性能 | 不作无限范围承诺 | 现有预算和稳定集合规则不变；本轮只报告实际世界、实际交互和集中回归 |
| 未声明国家 GUI 模板 | 缺失/歧义仍拒绝 | 省份主体使用显式玩家国家的已有模板，绝不从省份所属国推断；不新造 USA 背景 |
| 地图/GUI 几何/编码/逆向目录/Git | 保持隔离 | 未改地图、原生 GUI/GFX/纹理、逆向目录或提交；两处原生文本最小更改见下文 |

### 实现与证据

- 补核 `hoi3_code/world_construction_2026-10-15/phase_14/residual_quick.txt:128` 的 Q20：304 个读取器中 days 只由 CMeanTimeToHappen 处理，country_event/province_event 的整数读取路径没有延迟子键。它补强第十轮的推断；不能将 MTTH days 当成跨事件延迟语义。仍是相同 SHA-256 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47` 的静态证据，不是本轮进程观测。
- 第十轮 `run_15/333_e_province_event.response.json` 明确区分根国家与根省份来源。通用 CallContext 增加显式 `@subject_if_type_matches` 绑定：仅向声明类型匹配的角色传主体，不匹配保持 Missing；未知角色或普通严格映射错型仍报错。原生省份调用声明两个来源槽，Kernel 不出现国家或省份业务分支。world 由父调用显式传入，缺失不造单例。
- `select_identity` 只选择语义绑定/冻结，不删除 CST 或界面可预览交互。nuke_events.txt 六条仍可读，只有 18050 获准冻结；原生全文投影仍为 1516、Event 预览仍为 1257，损坏文件仍为 5。未选项保持“未登记”，不能空操作执行。
- 18050 仅按原文查询/设置 first_nuke 世界旗标、显示 CSV/图片/选项；没有制造核武、伤害、投弹或自动广播机制。只为这条已选 Event 新增独立 `option_id = acknowledge`，name 仍是显示键；原文件编码不变。测试应用用 `province:<数字ID>` 明确选主体，模板取玩家，不改原生布局。
- 全量静态接线保留原文系数及名称（包括 supply_consumplies/suseptibility 等拼写），不据名称猜修正含义。用户允许仅将 `event_modifiers.txt:2862` 的 `money = - 0.1` 修为 `money = -0.1`；没有改值、补默认量或实施 money 公式。包摘要按实际虚拟路径和原字节重算。

### 本批验收

- 无界面 Release 最新 **58/58，127.73 秒**：`build-native-integration/boundaries-build-2.log`、`boundaries-ctest-2.log`。旧 58/58 仅是历史，不替代本次结果。未知 days 块/缺省 duration 必须诊断并无部分绑定；Source Map、原黄金值与严格门禁继续通过。
- 相关 GUI 最终 **3/3，294.70 秒**：`build-render/boundaries-build-final.log`、`boundaries-ctest-final.log`。包括 event_interactive_check、event_historical_world_check、native_interaction_panel_probe；正式 18050 的两种来源均经原生按钮选择并重载复验。不是全量 Presentation/GPU 验收。
- 主世界 27034 Entity、98898 Component、105395 Relation、1 Mechanism 不变；冻结交互增为 **9**，Modifier Definition 为 **696**，unresolved=79 仍如实保留。当前指纹 `b529657f6771f49d67586931ec946464`；两份存档均 70289324 字节，SHA-256 同为 `641bea5f872d88c81239ccc69e27cb87e557dde1e9460c396b37bab5d799fa96`。仍只保证相同内容指纹重载。
- 正式省份回归分别从国家和另一省份调用同一省份事件，检查类型化来源与目标、缺 world 拒绝、同 tick 未自动执行、原生选项选择、旗标与调用消费同笔提交、待选保存/恢复及相同选择字节一致；false Trigger 不登记新调用。不是核武机制或全部省份事件的验收。
- 操作说明见 `demo/event_test/README.md`；本批排错和最终相关 GUI/窗口结果见根目录 debug 备忘录 §4.56。
- 已重开当前 Release 测试窗口（本轮 PID 37828，1936.1.1/CHI），用指定 HWND 的 PrintWindow 截图核对实际原生 1001 画面，产物 `build-render/boundaries-visible.png`。18050 的原生按钮通路由上述自动回归验证；手工测试请按 `~` 输入 `event 18050 province:630 CHI`。未点击可见窗口选项，未宣称所有模板或省份图片均已人工/GPU 验收。

## 2026-11-09：第四轮调整范围封存

用户最新确认：**先验收、封存已实现的周期／队列，conquer 原链转下一轮；不声称原链已经完成。** 此范围替代第四轮早先必须完成全投降链的交付要求。第五轮尚未启动，不在此 checkpoint 提前扩展战争、外交或部队规则。

### 封存面

- 同一历史 Session 的显式小时推进、固定月长日历、日／月／年计数，以及已接基础产出／IC、首都失属迁移和投降进度查询；不补缺失国家库存。
- 可变长、有稳定项目 ID 的建筑／科研队列：准入、分配、取消、按序投入、建筑完成进入待部署列表，已声明两项科研的完成与续研。并非所有生产载荷、科技目录或部署机制。
- 通用 Collection 快照遍历、必须满足的 Effect 条件、算法显式事务内读取、定点平方根和动态 Entity 创建／词法绑定；游戏规则位于内容声明。v8 保存实例 ordinal，旧 v7 需显式迁移，原黄金编码不重置。
- 既有国家／省份／编制／战争、原生 GUI／CSV／控制台继续使用同一权威世界；未日结的 IC 和库存审计显示尚未计算，不以默认零冒充结果。

### 严格边界及下一轮入口

- conquer 的 46 个根调用、76 个事件、77 个显式选项 ID 已盘点并保留原文修正；未冻结为可执行闭包。未登记调用必须拒绝整笔事务，前面的合法数值操作也不得先提交。
- 第五轮首先接动态 FROM／THIS 目标和原链实际依赖的新战争、结束战争、分兵、动态 OOB／军事生产、流亡、附庸／同盟，再验收原生吞并／流亡；不得以独立替代结算或空操作绕过。
- 原文 1000174 的整个地区移交规则已由用户确认并写回；缺省资源、完整经济、实际代理首都、科技先决条件／目录、建筑部署等未实现部分仍见游戏开发概览，不能因封存而标成完成。

### 本批验收与入口

- 基线 HEAD 为 `06fea6d0763fae134d7f4d1111b7e2c29151aebd`，封存的是工作树，不是新 Git 提交；用户已有增量保留。
- Release 构建成功；集中初验 **83/84、1004.78 秒**，唯一旧 GUI 布局断言经用户批准同步后，失败项复验 **1/1、0.71 秒**。当前 84 项合并通过，不称作一次新的 84/84 运行，也不沿用旧 60/60。日志为 `build-render/round4-checkpoint-build.log`、`round4-checkpoint-ctest.log`、`round4-checkpoint-gui-build.log`、`round4-checkpoint-rerun.log`。
- 当前主世界为 27040 Entity、99202 Component、105403 Relation、2 Mechanism、14 Context Program，指纹 `4fef20461515f578e12745b74524db24`；unresolved=785 保留。两份启动／重载保存均为 72174278 字节，SHA-256 同为 `79e34af9de6c66548e1ceb331562e101109227dd59add4ab1890237b883dc85d`。
- 正常可交互窗口 PID 57464 已核对可见、响应正常，并查看 `build-render/round4-checkpoint-visible.png`；日更新窗口验收截图另存 `round4-checkpoint-simulation.bmp`／`round4-checkpoint-simulation-map.bmp`。正常窗口未注入测试库存；自动验收中的资金夹具显式标明。
- `build-render/round4-checkpoint-artifacts.json` 记录本批二进制、内容、存档和证据的 SHA-256。本次工作树 checkpoint 按确认范围完成，停在第四轮；conquer 仍严格拒绝，第五轮没有提前开工。
- 复验：`ctest --test-dir Project-Dillen/build-render -C Release -I 1,84 --output-on-failure -j 2`。覆盖通用内核／语义／持久化、正式历史启动与原生 GUI／控制台；不宣称全量地图 GPU 或完整游戏验收。
- 人工入口：`Project-Dillen/build-render/apps/event_test/Release/dillen_event_test.exe --world 1936.1.1 --subject CHI --session`。按 `~` 输入 `close`、`economy CHI`、`tick 24`、`save round4.save`、`load round4.save`；正常会话没有自动测试资金。

## 2026-11-09：第五轮装配增量（历史未封存记录）

- 用户允许补入两份缺失兵种、事务内模板图实例化和带预算的整数范围遍历；旧窗口 57464 已按授权关闭。新能力由通用 IR／装配布局承载，国家、单位和战争规则仍在内容声明中，逆向目录只读。
- 原生参数补显式 FROM／THIS 引用与嵌套参数路径；新增声明式 `war_with`。`load_oob` 使用原文和既有 assembly 布局，每次创建独立运行时实体，显式 world 组件持有序号；分配、引用、初始化及后续 Effect 同笔回滚，序号与图均随既有 v8 存档保存。
- 最新 Release 构建成功；集中回归 **83/84、26.53 秒**，唯一未处理失败是地图合同包与旧生成器产物的摘要差异。本批未重写地图包或修改生成器，不能称当前全仓绿色。此范围排除了完整历史窗口组；不沿用第四轮窗口测试数字。
- 实际 `--world 1936.1.1 --subject CHI --round5-smoke` **退出码 0**：真实 19A 编制每次 12 节点、重复调用、保存／重载／续跑一致、父事务失败回滚及未知来源拒绝通过；已查看两张 `round5-assembly*.bmp` 截图。日志见 `build-render/round5-window-final.log`、`round5-core-regression-final.log`、`round5-final-build.log`。
- **第五轮未完成，不进入第六轮。** conquer 76 事件闭包、新战争／流亡／附庸同盟／分兵等依赖、军事生产载荷和陆战连续玩法仍未接通。`CHC_Soviet_Support.txt` 不是普通编制树，严格拒绝未知 military_construction，而非装配空军队冒充成功。
- 本轮报告及人工窗口状态以根目录 `Project-Dillen游戏原生内容接入进度记录表.md` 第五轮为准，排错见 debug §4.62。没有新 Git 提交／标签，也没有将第五轮标为封存。
- 新版正常窗口 PID 65856 已核对可见且响应正常，`build-render/round5-visible.png` 已查看。沿用人工入口 `--world 1936.1.1 --subject CHI --session`；按 `~` 输入 `effect CHI load_oob = 19A.txt` 和 `forces CHI` 可检查新增部队，`close` 关闭事件后可操作球形地图。正常会话没有自动执行装配测试或注入缺失资源。

## 2026-11-09：第五轮收尾推进（历史未封存记录）

- 本次用户确认要求第五轮全部既定工作；不是再次批准封存部分或转移 conquer。第六轮未开始。
- 原生声明补动态 conquer 战争、具名对象离战、双向同盟、按名称移除首个旅及省份工业增减；依赖通用事务与动态实例，Kernel 未新增游戏业务。
- 跨事件 world 角色显式传递；舰队事件补可选角色，严格角色名与类型检查保留。地图离线生成的手写合同纳入同一包摘要，真实地图与 GUI 不变。
- 最新 Release 构建通过，集中回归 **84/84、24.47 秒**，日志 `build-render/round5-close-build-final.log`／`round5-close-regression-final.log`。专项真实窗口与人工窗口以根目录第五轮最新报告为准；不沿用前批 83/84 或旧 PID。
- 当批未交付：conquer 76 事件全闭包、流亡／附庸及其联动、分兵、军事生产载荷、陆战移动至撤退／领土后果。通用整数抽样当时待确认，后续授权与实现见下一节；没有以固定随机结果或空操作放行。详见根报告及 debug §4.63。
- 本次专项窗口退出码 0、178.14 秒，日志 `round5-close-window-final.log`；两张 `round5-assembly*.bmp` 已查看。正常交互窗口 PID 66392 可见且响应正常，`round5-close-visible.png` 已查看；它不是第五轮玩法完成标记。

## 2026-11-09：第五轮通用抽样与明确初值（历史未封存记录）

- 用户批准通用整数抽样；`sample_integer` 的上限是 Integer 表达式，绑定是词法局部值，区间为 `[0,upper)`。与既有权重分支共用无偏拒绝采样；失败、预算不足和 draw count 耗尽不提交随机进度。未引入新的 RNG、游戏 opcode 或存档格式。
- 同一能力覆盖交互事务、普通 Algorithm 快照读取、显式 read-own-writes Algorithm；新世界按内容程序创建 seed=0 的 `dillen.events.effects`，重载不重置。
- 用户新确认：仅人力和不满度采用显式默认 0，历史有值时覆盖。默认位于内容组件声明，国家挂接 sentiment，历史 dissent 可覆盖；其他资源初值不变。构造函数 `004C8A40` 是参考，不能把其清零等同于原引擎完整开局流程；本次采用的是用户批准的 Dillen 规则。
- Release 集中构建通过；同一集合重新运行 **84/84、23.48 秒**，日志 `build-render/round5-rng-build-final.log`／`round5-rng-regression-final.log`。真实窗口、截图和最新人工进程状态以根开发报告最新一节为准；旧 PID 66392 已关闭。
- 第五轮仍未完成；抽样及缺失初值障碍已解除，不再列为待授权。conquer 全闭包与陆战未因这项底座补齐而自动实现，仍在第五轮原范围内，不转第六轮。排错见 debug §4.64；没有 Git 提交。
- 本批真实窗口退出码 0、222.52 秒，`round5-rng-window-final.log`；GPU 事件／球形地图截图已查看。另开的正常窗口 PID 62540 已核对可见且响应正常，`round5-rng-visible.png` 已查看；`~` 控制台入口及测试命令见根报告。

## 2026-11-09：第五轮调整范围收尾

本次授权是“能收尾的收尾，不能收尾的按功能分类进相应轮次”。只封存已实现基线，不再要求第五轮同时完成全部战争、生产和脚本机制；未实现项并未变成已实现。

- 收尾面：普通编制动态装配、基础战争／离战／同盟、命名移除旅、工业／不满度、通用整数抽样、声明初值及其原子性／保存续跑。人力与不满度之外的缺失初值规则不改。
- 移交主责：第六轮陆战／分兵／外交结算及其状态资料；第七轮实际修正；第八轮军事生产载荷；第九轮人物作用与长期占领；第十轮 conquer 全闭包。即时关系、active 与跨国编制引用清理不能延后到其他轮次。
- 第六轮按“陆战与部队 → 外交即时结算 → 原定海空与军事 AI”推进；第十轮消费已完成领域机制，不重写另一套行为。完整依赖、规模与验收条件见根开发报告的“收尾评估与移交”表。
- 本次代码仅在原 `--round5-smoke` 中增加未实现分兵／流亡／附庸／未冻结征服调用的整笔拒绝检查，调整测试窗标题与状态提示；不修改 Kernel 或 Gameplay，不放宽任何未知业务。
- 本批 Release 集中构建通过；同一回归集合重新运行 **84/84、28.89 秒**，日志 `build-render/round5-checkpoint-build-final.log`、`round5-checkpoint-regression.log`；不是引用上一批数字。
- 真实世界 `--round5-smoke` **通过，退出码 0、344.95 秒**，日志 `build-render/round5-checkpoint-window.log`；新增严格拒绝检查确认延期业务不会提交前面的合法 dissent。两张 GPU 读回图已查看，原生 Event 和球形地图共用权威世界；不是只有无界面探针通过。
- 新版正常交互窗 **PID 61292**，可见且响应正常；`build-render/round5-checkpoint-visible.png` 已查看。选定源码／内容声明与二进制／证据哈希见 `build-render/round5-checkpoint-artifacts.json`，不是全工作树摘要。第五轮按上述调整范围封存。
- 未创建 Git 提交／标签，不宣称原计划陆战或 conquer 完成；本次不启动第六轮。

## 第六轮第一批记录（2026-11-09，不是完成 checkpoint）

- 已补通用 Graph Scope、类型化 Object Reference、可选缺失保存／读取一致性；原生声明接入政府／阵营历史及兵种基础强度／组织度初始化，OOB 动态装配共用初始化声明。
- 本批全量构建通过；同一 84 项回归重新执行 84/84、28.01 秒。真实世界 `--round6-foundations-smoke` 退出码 0、219.04 秒，核对 1340 个初始化单位、装配与重载；两张 GPU 读回已查看。详细结果见根目录 `Project-Dillen游戏原生内容接入进度记录表.md` 第六轮，不沿用第五轮窗口证据。
- 当时权威路径度量、移动／战斗／撤退、分兵、外交区间历史和流亡／附庸／离战联动、海空／军事 AI 尚未完成；后续更新见下一节。未移交、未封存，不提交 Git。

## 第六轮本土行军更新（2026-11-11，整轮仍未完成）

- 同一省份栅格中心计算由地图导入与显示共用；权威中心坐标／回绕宽度冻结入地图声明及摘要，路径与速度不依赖球面相机。Graph 邻居 where 共用既有谓词；无效度量与未知兵种不捏造可动状态。
- 原生内容接通本国控制陆地上的下令、停止／改道、逐小时余量、整树到达、途中失权阻断；所属国权限、编制位置与行军中改隶门禁保持一致。停止不会瞬移或回血，owner／controller 不因普通本土移动改变。
- 本批全量 Release 构建通过；集中 **84/84，32.55 秒**；真实世界 `--round6-smoke` **退出码 0，267.25 秒**，含真实师级 26 小时行军、途中保存续跑、2 边同 tick 余量、停止／改道与拒绝回滚。日志 `build-render/round6-orders-*.log`；不能引用包含中断等待的旧耗时。
- 正常交互窗口 PID 75156 已核对可见且响应；实际 HWND 截图 `build-render/round6-orders-interactive-visible.png`。窗口和详细测试步骤见根开发报告；未重置用户已进行的交互，也未提交 Git。
- 陆战／撤退／领土后果、split_troops、完整外交历史与结算、海空及军事 AI 仍归第六轮。下一项是陆战通路，不将未实现项移出本轮或写成完成 checkpoint；第七轮数值修正等边界不变。

## 第六轮调整范围封存（2026-11-11，已封存轮次 checkpoint）

用户确认“封存已实现部分，余项按功能安排后续轮次”，替代上一节不准移交的旧进度限制。**仅本土行军与编制基础封存，完整军事／外交没有完成。** 最新分工见工程备忘录 §4.5.6 与根开发报告，不能把上方历史记录作为当前归属。

- 封存项：同源栅格距离、预算图查询、明确军事初值、开局／动态 OOB 共用初始化、本土行军／停止／改道／逐小时到达、权限阻断、途中保存续跑。非正速度不再无限停留 moving；延期业务严格拒绝。
- 新一轮 Release 应用增量构建通过（12.05 秒，0 警告／0 错误），复用此次未改动的既有库。为了保留旧窗口与用户状态，独立输出 `build-render/round6-checkpoint-bin/dillen_event_test.exe`，没有覆盖旧运行中的可执行文件。
- 原集中集合本次 **83/83 CTest，25.76 秒＋新版 --check 1/1，9.79 秒**，合计同一 84 项；旧 CTest 的交互入口被排除，改用新版实际执行，未混用旧二进制结果。日志 `build-render/round6-checkpoint-regression.log`／`round6-checkpoint-interaction.log`。
- 真实 `--world 1936.1.1 --subject CHI --round6-smoke` **退出 0，344.26 秒**；1340 单位、动态装配、字节一致重载、真实师26小时行军、停止／改道、余量及非法状态阻断通过。延期分兵／流亡／附庸／未冻结 conquer 调用均在合法前置 Effect 后整笔拒绝，未改动世界。日志 `round6-checkpoint-window.log`／`round6-checkpoint-timing.log`。
- 两张 GPU 读回已查看；新版正常交互窗 PID **74332**，Visible=True／Responding=True，标题 Domestic Movement Checkpoint，截图 `round6-checkpoint-visible.png`。旧 PID 75156 保留；不声明旧指纹存档自动兼容新声明。
- 选定源码／声明及实际二进制／证据摘要：`build-render/round6-checkpoint-artifacts.json`。这是明确范围的工作树证据清单，不是全仓可恢复快照或 Git 标签；没有 Git 提交。
- 移交主责：第七轮陆战／海空结算与实际修正，第八轮海空移动／任务运输和补给部署，第九轮分兵／人物／编制操作，第十轮外交执行前置及 conquer 接线，第十一轮军事 AI。即时世界不变量跟随对应机制同笔维护，不转交后续清理；第十二至十五轮不兜底缺失核心玩法。
- 本次不启动第七轮，不改 Kernel、地图渲染、原生 GUI 几何、原始 GBK 内容或逆向目录。完整报告在 `Project-Dillen游戏原生内容接入进度记录表.md`，技术排错见 debug §4.68。

## 第七轮读取增量（2026-11-11，未封存整轮）

- 已实现用户批准的通用 floor、Scope 表达式聚合／Query 共用和内容声明基础战斗配置；业务仍留在 Dillen-Game。没有改 Modifier 实例、到期或保存格式。
- 已有永久／计时实例跨静态定义的有效汇总用于日更新 global_ic／global_resources 和单位 soft_attack／hard_attack 资料查询；不添加缓存实体，不把未知海军属性补零。
- 本批 Release 构建通过；集中 **84/84，30.87 秒**；真实 `--round7-readings-smoke` **退出0，100.82秒**，CHI IC 21→23.73、资源增产、到期／移除、只读不变和字节一致续跑通过。日志 `round7-final-build.log`／`round7-final-regression.log`／`round7-final-window.log`／`round7-final-timing.log`。
- 新正常窗口 **PID69264** 已验证可见且响应，原生 Event 与球面地图同窗；截图 `round7-visible.png`，命令见 demo README。旧74332窗口已正常关闭；未提交 Git。
- **尚未完成第七轮**：陆战状态与射击／伤害／撤退／领土、海空战斗仍待实现，不将统计读取验收当作战斗完成，不转交后续轮。完整报告见根游戏开发概览第七轮，技术记录见 debug §4.69。

## 第七轮陆战增量（2026-11-15，整轮仍未封存）

- 本批新增内容声明的战斗实体、参与关系、独立 RNG、同省双师开战、逐小时双方开火／暂存损失；已有 Modifier、历史经验及基础配置参与计算。显式撤离复用第六轮距离／移动，单位移除和停战不能留下永久参战锁。
- `combat_demo` 是明确标记的编制位置／出口控制权测试注入，不是历史开局自然交战。普通开战、撤离命令仍执行内容资格检查；没有添加 Kernel 军事规则。
- 本轮最新验收结果统一见根 `Project-Dillen游戏原生内容接入进度记录表.md`；旧 84/84 读取测试不替代本批结果。敌境推进、自动撤退政策、多编制与海空结算仍未闭合，不将首个同省战斗通路写成第七轮完成。
- 本批 Release 构建通过；集中 84/84、27.94 秒；真实 `--round7-combat-smoke` 退出 0、236.47 秒。自然 4 小时歼灭与独立败退状态 fixture 的 27 小时撤离分别验证，不能混为自然完整战争。保存重载／RNG、停战与实体移除清理通过；证据 `round7-combat-*`，排错见 debug §4.70。

## 第七轮通行依赖增量（2026-11-15，未封存）

- 最新授权：自动撤退不采用“仅本国邻省、最近距离”，先补原参考所需的通行依赖。已接同盟／附庸日期历史、单向军事通行权及关系门禁；开局来源保存原文 Definition 引用。日期起止边界已有导出调用链证据，不是猜测。
- 只补 OOB 实际引用且缺失的 10 份海军定义，未覆盖已有原生内容。海军静态资料可装载不等于运输、登陆或海战可执行。
- 港口／封锁、完整准入例外、舰队运力占用与登离船、自动退路评分／无路结算仍待完成；敌境推进、多编制前线及海空战斗仍归第七轮。不能将外交通行增量写成完整撤退或全轮验收。
- 最新构建、集中回归、真实世界联合专项与人工窗口证据见根游戏开发概览，排错见 debug §4.71；本轮没有 Git 提交。

## 第七轮邻接／封锁收尾增量（2026-11-15，整轮未完成）

- 行军、显式撤离与逐小时推进直接组合既有栅格接壤和显式连接；不复制导航图、不改地图几何。参考 0048E520／005A2600 接 type=sea 的 through 封锁，已验收跨海峡陆军遭敌舰阻断及友舰／撤退舰／空舰队豁免；不将该结果扩称海军航行已经完成。
- 友好所有者／中立控制者的通行分支已接；through 采用可选 Integer 和显式 empty=omit，空 CSV 不补0。规则仍在内容，Kernel 不新增业务；通用空值导入回归合入既有测试。
- 最终 Release 构建、84/84（32.83秒）与真实世界联合专项通过；PID42248 留窗、初态恢复、Visible／Responding 均为 True。实际日志与截图、约269秒联合耗时及 fixture 边界见根游戏开发概览，排错见 debug §4.72；未提交 Git。
- 港口／船载运输、其余准入例外、自动退路、敌境推进、多编制及海空结算仍归第七轮。此增量不封存整轮，也不承诺旧内容指纹存档迁移。
