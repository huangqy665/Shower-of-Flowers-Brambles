# 主地图渲染适配边界

## 保留的绘制管线

`OpenHOI3/Map/CMapSurface.cs` 与其 BattlePlans partial 保留原来的地图缓存、材质参数、FX technique 选择和图层构建算法。地形、沙滩、海面、岸浪、河流、河口、陆地边界、水边界与树木继续使用原 FX 输入语义及材质资源。`CGodotShaderWriter` 翻译原 FX，`DillenMapShaderAdapter` 只接管最终空间放置与曲面裁剪。

当前宿主提供 Dillen 主地图数据、颜色、边界关系、选择与相机。保留的战线、层级线、范围圈、投影标记和战斗计划绘制 API 不会自行生成游戏业务数据；接入这些 API 时应由 Dillen 提供对应纯数据。

## 坐标与相机

原材质顶点程序先完整运行，包括打包边界顶点、岸浪与河流的解码。适配器使用原 clip 的 `xy/w`、原投影缩放及原视图逆矩阵恢复地图世界位置，避免对 clip 深度反投影时丢失很小的图层高度。

OpenHOI3 世界中，像素中心使用整数坐标，x 向东、z 向北、y 为图层高度。恢复后的真实地图坐标为：

```text
map_u = (world_x + 0.5) / width
map_v = 1 - (world_z + 0.5) / height
grid_u = map_u - look_at_u + 0.5 + copy_shift
grid_v = map_v
```

`map_uv` 用于 Dillen 的北向起算身份栅格；`grid_uv` 用于以相机经度为中心的连续平面／球面形变。不能将两者互换，也不能在一个跨接缝三角形的顶点上分别对 u 取小数部分，否则会在三角形内部产生跨地图插值。

`SetDillenView(DillenMapView)` 继续更新原材质所需的平面相机参数。最终可见位置由 Dillen 的解析形变计算，图层高度沿解析法线偏移。`CameraTransform` 是 native `BuildMapViewMatrix(CameraInGridSpace(camera))` 的逆变换；最终 clip 使用 Godot 的 `PROJECTION_MATRIX * VIEW_MATRIX`，由 Godot 处理当前图形后端的投影约定。

陆地保留全部原输入属性细分；海面网格按块裁剪，保留原三份经度坐标、UV 和外侧半像素边缘。主图层按实际顶点范围登记，陆界先解码 ±1000 角标。只有跨越相机经度切口且可能可见时才创建相邻副本，后续仅切换变化的渲染层。片元仍裁剪到 `grid_uv.x` 的 `[0,1]` 范围；更换复制实例的材质时须使用 `SetDillenMaterial`。

`DillenVisibility` 使用最终相机和垂直视角，不使用原平面剔除器。平面按相机空间包围盒裁剪。弯曲时以同一形变下的块中心为球心：经纬参数按 2π / 地图宽度换算后，两方向导数正交、长度至多 1，故半对角长加图层高度余量能包住整块及其三角形。法线偏差至多为半对角长乘 bend，只有整块的法线与视线点积上界为负时才按地平线排除。若更换 FX 顶点解码或增加位移，须同步核对平面与高度余量。

## 极区与遮挡

`DillenPolarCaps` 使用与 native 相同的极区 padding 公式延展地图纬度带。它只提供视觉覆盖，其省份身份固定为 0。原 FX 的 `ZENABLE=0` 不再关闭曲面地图的深度测试；同时根据解析法线剔除背面，以免背面的边界透过球体显示。

`DillenMapShaderAdapter` 使用渲染全局参数，当前宿主预期只有一个活动地图视图。若今后同时显示使用不同相机或形变的两个地图，需要将这些参数隔离为各视图自己的材质参数。

## 省份身份通道

`DillenMapPicking` 使用独立 SubViewport，复用实际可见的陆地、沙滩、海面与极区网格及其原 FX 顶点程序。它保留原片元的丢弃条件，将最终颜色替换为 Dillen dense index 的字节编码。该通道读取 native 的原始身份栅格，不通过政治颜色推测省份。

R 保存低字节，G 保存高字节，B 保存 `(low + 17 * high) & 255` 校验字节。身份纹理使用最近邻 `texelFetch`；目标关闭 MSAA、屏幕 AA、TAA、缩放和颜色调整。对于线性输出管线，写入前执行显式 sRGB 逆转换。校验失败报错，不发布损坏的身份。

`RequestPick` 合并悬停请求，`PickAsync` 优先处理点击。拾取复用可见列表与屏幕包围盒，只切换进入或离开局部区域的实例。原视口 W×H、像素 (x,y) 对应 9×9 方形目标中心：两相机固定垂直视角，方形投影的 clip.xy 乘 H/9，再加 (W−2x−1, (2y+1−H)×投影 Y 符号) × clip.w / 9，深度不变。`FramePostDraw` 后在渲染线程提交 `TextureGetDataAsync`，一次返回 324 字节，依赖 RenderingDevice。视图修订变化则丢弃结果，不回退整屏同步读取。

## 材质错误处理

`CEffectShaders.Strict` 默认关闭，保持上游可选材质的诊断行为。Dillen 宿主开启后，缺少 FX、technique、pass，或者 FX 解析／翻译出现 diagnostics，都会抛出带资源名的异常，不能以跳过主图层的方式宣布地图就绪。

Godot 不保证将 C# `_Ready` 的异常从 `AddChild` 传回调用者。因此宿主在添加 surface 后必须调用 `EnsureDillenReady()`；surface 会保存初始化异常并停止 `_Process`，由该方法将失败交回宿主。

## 本次验证的边界

本次完成了实际 GodotSharp API 编译、合成材质夹具的 FX 翻译与缓存构建，以及 native／C#／shader 公式对照。原商业游戏的图像和 FX 资源不随代码附带，合成夹具不能证明所有外部素材包的最终外观相同。

- 17 个 FX passes 的 Dillen 适配代码生成通过。
- 21 个相机姿态、4200 个地图点：形变位置最大误差 `4.77e-7`，法线 `2.38e-7`，native／Godot 视图变换差为 0；原材质世界坐标恢复误差小于 `0.000687` 地图像素。
- 全部 65536 个 dense index 的数学 sRGB 编码往返无错误。
- 实际 Godot 4.7.2 .NET headless 宿主分别加载主地图与 GUI 夹具，均完成 `DILLEN_MAP_READY`（200×100、3 省、2 瓦片）并以 0 退出，无场景构建、挂起或清理错误。

运行环境没有可用显示服务器，未执行真实 GPU 画面与省份读回像素验证。全部 65536 个身份值的数学 sRGB 往返检查通过，但这不能代替实际驱动的输出检查。真实资源下的渲染性能、窗口缩放、接缝处像素和 GPU 颜色输出仍需要在图形环境中验收。
