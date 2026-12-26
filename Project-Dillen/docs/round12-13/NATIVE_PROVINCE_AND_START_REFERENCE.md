# 原生省份栏与选国界面对照

日期：2026-11-20。最初范围为省份信息栏、原生选国界面及中键输入纠偏；后续用户替换专图后授权接入，最新状态见下节。参考证据与当时资源快照保留，不扩展领域机制。

## 新省份专图接入

- 新目录有1160张可实际解码的DDS，全部256×180；另有一份PDN编辑源，不作为运行时图片。旧30张专图／AppleDouble统计不再代表当前目录。
- `player_province/assets/view.dasset` 显式声明目录、`provimg_`前缀、`.dds`后缀及原`terrain`控件。选择依据为现有`province.source_id`权威Query，不使用实体内部ID或历史文件显示名。
- 保留原GUI位置、原GFX解析得到的256×152槽位和绘制顺序；`picture_fit=cover`是本次显式呈现配置，对256×180专图上下各裁14像素，不拉伸照片、不遮住后绘制的覆盖层。全界面仍走同一个等比例视口。
- 本批后续已接 `province.terrain` 权威查询：无专图时经原 `GFX_terrainimg_<类别>` 解析地形图；地形或资源缺失才隐藏并诊断，不把缺省plains当事实。地形来源及初始化规则见 `NATIVE_TERRAIN_AUTHORITY.md`。
- 1148张文件名ID出现在当前`map/source/definition.csv`，另外12张有效DDS暂无当前地图ID，原样保留，详见`RESOURCE_GAPS.md`。它们不创建省份或新地理事实。
- 本批集中回归19/19通过，含1160张实际解码、图片槽位／等比例裁切／层级／隐藏测试；真实世界窗口及保存重载结果另记游戏开发概览。

## 证据边界

- 运行目标：PID17912，`D:\80th_special_version\原版测试\钢铁雄心3荣光时刻402汉化版\hoi3\hoi3_tfh.exe`；命令行 `-mod=mod/Shower of Flowers5.mod`。
- 程序SHA256：`a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`，与保留逆向导出一致。MOD声明位于 `tfh/mod/Shower of Flowers5.mod`，实际内容目录为 `tfh/mod/Shower of Flowers5`。
- 本轮只观察参考进程、枚举线程状态和正常点击地图；未暂停线程、未写进程内存、未改参考文件。线程状态不等同于函数调用轨迹。当前REA原生运行时工具只支持macOS，不能将其不可用状态描述成已完成Win32注入跟踪。
- 实窗截图：`build-render/round12-13-hoi3-reference-current.png`、`build-render/round12-13-hoi3-reference-map.png`。后者实际显示杭州省份栏、丘陵提示、邻接列表、国旗与核心。没有为取得选国截图退出用户当前游戏；选国对照采用用户提供的截图、原GUI/GFX及保留前端路径报告。
- 静态入口：`hoi3_code/world_construction_2026-10-15/frontend_path_analysis.txt`、`phase_12/gui_schema.txt`，以及 `_ghidra/export/decomp/006d/006de5f0.c`、`0072/0072e710.c`。静态分支与实窗观察分别记录，不混称。

## 省份图片区来源

1. 原 `province_interface.gui` 的 `terrain` 是图片控件，不是 `prov_pictures` 目录专用控件。
2. 参考路径优先尝试 `gfx/interface/prov_pictures/provimg_<源省份ID>.dds`；不存在时按省份实际地形选择 `GFX_terrainimg_<地形>`。
3. 这些普通地形图在 `presentation/interface/province_interface.gfx` 中声明，实际资源位于 `presentation/gfx/interface/prov_terrain_*.dds`。例如 hills 对应 `prov_terrain_hills.dds`，mountain 对应 `prov_terrain_mountains.dds`，不能只用文件名拼接绕开GFX声明。
4. 杭州源ID为5639，实际显示丘陵图；运行版与Dillen的 `prov_terrain_hills.dds` 内容哈希一致，尺寸256×152。历史文件名为 `5639 - Tonglu.txt`，文件名不替代本地化显示名或源ID。
5. 西峰源ID为9202，已核查有效资源层无 `provimg_9202.dds`；尚未核实其实际地形，不能仅凭截图把具体图片写成已确认结论。
6. 更换前的30张真实省份专图与1154个AppleDouble元数据文件数量，不能解释为“其余所有省份均缺图片”。专图不是必需覆盖，普通省份已有地形图资源；实际未闭合的是省份权威地形字段及其查询绑定。原GUI缺省plains不是每省地形的事实。

上述为当时调查。本次已在既有世界的 geography 组件接入地形；省份栏只读取同一权威值，不新增一套由界面猜测地形的事实源。当前实窗参考PID14632与原记录SHA相同，旧PID17912仅属上一批观察。

## 布局与输入约束

- 省份栏以 `province_interface.gui/.gfx` 为权威；`adj` 用作邻接列表，`claims` 用作核心国旗，不用所有权文字或核心计数替换原容器。
- `maskedShieldType` 需要旗图、蒙版和原框图，并使用 `maskedflag.fx` 的状态效果；不允许用矩形旗或文字占位冒充正确接入。
- 建筑列序按实窗及实际DDS核对：左为air_base、naval_base、coastal_fort、land_fort、anti_air；右为radar_station、nuclear_reactor、rocket_test、industry、infra。图形外观不可靠，不能将雷达图猜成陆堡。`006dc380.c:294` 起对超出已建等级的plupp走隐藏分支，已建／损坏／施工帧另行分支；未建黑槽来自原底板，不是灰色第三帧。当前仅展示已具备的等级，不伪造施工或损坏状态。
- 选国使用 `lobby.gui`、`temp_frontend.gfx` 与 `common/bookmarks.txt`；`temp_frontend.gui` 的 `country_selection_panel` 是主菜单，不能把点击单人游戏直接开固定国家当成选国界面。
- Dillen的 `lobby.gui` 与运行参考TFH／MOD覆盖文件经文本比较一致，仅字节换行表示不同；并非误用了基础版布局。选国的难度／各领域自动管理设置尚未接入，不把这部分归为缺失纹理或已完成功能。
- 中键旋转／拖动、左键选取、滚轮缩放；右键不改为相机旋转键。只纠正宿主输入按钮，不改成熟地图相机算法、边界或渲染几何。

## 已核查资源缺项

- `province_interface.gfx` 的47处纹理引用、`temp_frontend.gfx` 的80处纹理引用均可按现有TGA／同名DDS解析规则找到资源。
- `core.gfx` 中旧 `gfx/interface/event_bg.tga` 无对应文件；它不是当前省份栏或选国路径所用图片，不因此改动已正常的Event专属模板。
- 天气、地面状态、邻接通行类别、合作及情报等缺少已绑定世界值时，必须明确记录为数据／接线缺口，不能填原GUI示例值。资源存在不等于机制已经实现。

集中构建、回归与新版实窗结果写入根目录 `Project-Dillen游戏原生内容接入进度记录表.md`，本报告不借用前一版本18/18作为本次结果。
