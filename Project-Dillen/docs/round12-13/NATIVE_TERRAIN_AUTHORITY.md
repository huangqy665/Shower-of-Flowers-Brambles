# 省份权威地形与原生 GFX 图片

日期：2026-11-20。范围仅为地形初始化、查询与省份栏图片，不引入战斗、天气或移动规则。

## 参考证据

参考程序 SHA256 为 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`，本次重新核实运行进程 PID14632。以下地形算法来自保留静态导出，不冒充本次已经逐指令动态跟踪。

- `_ghidra/export/decomp/0048/0048fbb0.c` 读取 `positions.txt`：token `0x3d2` 为 `text_position`，写入省份模板 `+0x3c/+0x40`；token `0x256` 为 `unit`，写入 `+0x64/+0x68`。海区显式文字位置同时覆盖单点位置，仍遵守原文件赋值顺序。
- `_ghidra/export/decomp/0048/00489ba0.c` 先从单点读取类别；陆省在文字位置取整后的 20×20 窗口统计，只计属于该省的像素，选计数最大的类别，平票按类别声明先后。没有得票则保留单点类别；陆省选中水类时取第一个非水类别。原代码的1737特殊单点规则放入内容声明，不放入 Kernel。
- 原始窗口偏移为每轴 `[-10,9]`。这不是整个省份的多数类别，也不是界面从省份中心随意取色。
- 原始位置文件以南侧为原点；Dillen 的两张源栅格已转为北朝上。导入时统一转换 `row = height - 1 - y`，不更改地图几何、边界或既有中心坐标。
- 位置缺省并不等于没有地形。`004917a0` 在读取位置覆盖之前，以省份栅格包围盒的整数中点初始化unit，文字位置为该点Y减2；零中点保护也由原规则显式声明。海区仅在原文显式给text_position时同步覆盖unit，不把所有海区缺省采样点一律上移2像素。导入工具重用同一源栅格，不用显示质心猜这些默认值。

本次输入SHA256：provinces.bmp=`b77c496c940843b73b2d352dc60cb418a15f97e8806b12b904ece7de947d6757`；terrain.bmp=`99584b31528b2aa47d7681a06d900c2419359b35f2985f97f3f3a96955a633c9`；terrain.txt=`e6562997bc7add09d7ad918333aeb6387129c841250b1de0deb8228c7580bb57`；positions.txt=`9b431ae046151f66753af6f98627b67353c361fc65cd20861eddff7fe39570dc`。这些是内容源，不把当前进程内存当作新世界的状态源。

## Dillen 数据通路

1. `debug/province_terrain_import` 读取原有省份栅格、地形栅格、地形分类声明和位置文件；以既有世界表的 `is_sea` 为水陆权威，不重新判定水陆。
2. `map/source/province_terrain_rules.txt` 显式保存采样规则。派生结果写入既有 `world.dentitytable` 的 `dillen.map.geography.terrain`，既有 ID、海陆、中心和尺寸列保持原值。运行时不另建第二份地形世界，也不在省份栏重新扫描位图。
3. `history/provinces/source_layout.dsource` 将历史中的显式 `terrain` 接到同一字段，沿用日期截取、覆盖及历史来源追溯。没有历史声明时保留栅格派生值。
4. `province.terrain` 是统一 TypedQuery。省份栏先查 `provimg_<source_id>.dds`；无专图时由查询值选择 `GFX_terrainimg_<类别>`，再由原 `province_interface.gfx` 解析纹理路径。例如 `mountain` 实际解析到 `prov_terrain_mountains.dds`，不猜文件名。
5. 所有图片仍在原 GUI 的256×152 `terrain`槽位绘制，保留等比例视口、裁剪、覆盖层与顺序。切换选省会清除旧绑定。缺地形、缺GFX或缺实际资源时明确诊断，不擅自使用 plains。

## 可复核入口

- `province_terrain_import --check Dillen-Game`：重算派生地形并核对已登记世界表；不写源文件。
- `province_terrain_import --emit Dillen-Game`：输出更新表供审查，不直接覆盖原文件。
- 对源栅格、位置或分类做修改后，应重新派生并更新包摘要；省份历史变更由原初始化通路处理。
- 集中验收核对11种原生地形GFX及专图；真实世界窗口检查“专图→权威地形图→专图”和保存重载。具体本次结果在游戏开发概览，不引用旧结果冒充新验收。

本次导入工具 self-test、emit及最终`--check`均通过：14187省、11类别、源栅格5616×2160，未分类地形像素0。26种未登记省份颜色沿用既有栅格导入的无省份哨兵，不为它们创建省份。静态派生样本：5639为hills，与此前已观察的杭州图片类别一致；9202为mountain，5623为plains。180份显式历史地形声明会通过原历史初始化覆盖基值，具体日期世界由集中窗口验收验证。
