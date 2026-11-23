# 原生省名、邻接类型与顶部国旗

## 证据与范围

2026-11-20，针对本批三项界面反馈，不扩展机制、不改中键旋转／拖动、右键用途、地图边界或地形。参考进程 PID17912，运行文件 SHA256 为 `a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47`，与保留导出对应。REA 的本机 UI 采集接口不支持当前 Windows 主机；实际画面通过 Win32 窗口采集及验证目标／焦点后的鼠标观察，不声称进行了线程注入或帧内追踪。逆向目录只读。

## 省名

- `hoi3_code/_ghidra/export/decomp/0084/0084f570.c` 的字体查找使用 `tahoma_60`。原生 `presentation/interface/core.gfx` 把该样式绑定到 `Arial45chi`，颜色 `0xff333333`；字库声明为普通宋体、45像素、行高52，不是此前临时使用的 `Arial16_black`，字库规格也不是屏幕字号。
- `0085/00855ea0.c` 为新标签初始化 alpha=0，然后按 `min(255, (t-t0)*170)` 增长；`0086/008608d0.c` 把该值写入绘制颜色。时间源虚调用的实际实现未闭合，不能把1.5个时间源单位直接称为原版1.5秒。`0085/0085c6f0.c` 的原相机字段阈值也不能换算成 Dillen distance。
- 当前按用户要求读取既有相机的 Flat 状态，完全展开后淡入，离开后淡出；不改相机算法。`map_labels/assets/province_style.dasset` 显式声明1500ms、单一24逻辑像素字号及字库线性采样；后续按“省名过小”反馈从16放大50%，不加粗、不改字库或淡入淡出。这些是可编辑的 Dillen 显示参数，对称淡出不冒充已逆向确认的原行为。
- 省名仍经权威省份 Query、CSV 与既有地图中心投影定位，没有第二套省份几何。移除0.18距离处分成16／12像素的字号突变；其他GUI帧纹理仍保持原采样，不给全部界面做模糊化。
- 运行参考实图 `build-render/round12-13-hoi3-labels-land.png` 已查看，可见中国陆地区域细灰省名。截图证明显示外观，不证明精确淡入毫秒数。

## 邻接类型与提示

- 保留原 `province_interface.gui` 的 `adj_member/adj_icon/adj_text` 位置、大小及列表交互，用原GFX中的 open／ocean／strait／river／impassable图，不手画替代符号。
- 相邻实体仍取权威 borders／connection Query；类型按显式声明且核对摘要的 `map/source/cache/adjacencies.bin` 读取，海陆来自目标省份 Query。缓存不新增实体或邻接关系，也不代替军事／外交通行资格。
- `006d/006dcd40.c`、`0048/0048dfa0.c` 与 `listing/006e.asm` 给出类型和 `PV_*`／`PV_*_DESC` 文本入口；提示经当前CSV装载顺序解析。类型缺失／未知或查询故障明确诊断并隐藏图标，不用绿色横条冒充成功。

## 顶部玩家旗

- 原 `topbar.gui` 的 `player_flag`、`topbar.gfx` 的 `GFX_topbarflag` 已有正确93×64 frame/mask及FX。黑块不是旗框路径错误，而是没有把玩家旗图追加到蒙版渲染队列。
- `player_topbar/assets/flag.dasset` 通过玩家主体的 `dillen.country.identity.source_tag` Query 选择 `gfx/flags/<tag>.tga`，不跟随当前查看省份或事件的tag；缺图不替换为别国旗。
- 核查到 `ALG/MAD/MOR/TUN/LBY/FLL/RCM` 缺少对应旗图，须补内容。已核查的顶部旗框、蒙版和旗图路径正确，故不为“更改GUI”而改动有效原路径；未来实际路径变更应同步对应声明。

## 窗口等比例缩放

窗口拉伸不再分别用 width/1600 与 height/900 压缩每个控件。呈现层统一取二者较小值；多出的宽／高转为逻辑布局空间，继续由原GUI的定位与锚点处理，不拉伸旗帜、图标或字体，也不给地图增加黑边。

鼠标GUI命中、滚轮列表、输入法候选区域、tooltip边界和地图文字投影都使用同一比例。地图选取与中键拖动保留原来的独立输入坐标规则，不借UI修正改变地图操作。已加宽窗／高窗真实宿主检查；渲染允许像素栅格边缘的四舍五入，不将它当作非等比例缩放。

## 集中验收

最终Release构建通过；`build-render/round12-13-labels-flags-ui-final4-tests.log`为19/19、10.30秒。`final4-world.log/.err`真实1936 CHI窗口全部PASS、stderr为空，364132ms装载27052实体；国旗、原鼠标规则、地图省名淡入淡出、邻接提示及只读保存重载一致均通过，不沿用旧18/18。

实际1280×900／1600×720窗口、邻接悬停及全展开近景截图已逐张查看：`round12-13-labels-flags-ui-tall.png`、`wide.png`、`tooltip.png`、`flat.png`。该批最终PID64460恢复1600×900并保留，SHA256为`FE8F1B55FA75885DD6F3D25C4980A95D83451FE4704CC92B9C452C1382F3544C`。当时照片尚未接入；后续新专图和24像素字号的独立验收见游戏开发概览最新小节，不沿用此批结果。原有`map_land_coverage_raster`缺层仍显式报告，整个12／13合并轮仍在实施。
