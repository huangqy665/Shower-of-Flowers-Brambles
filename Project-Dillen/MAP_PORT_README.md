# Dillen 主地图：OpenHOI3 绘制模块移植

## 工程入口

以下构建命令从 `Project-Dillen` 运行。正式内容入口是相邻的 `../Dillen-Game/assembly/game.dsession`。重复使用同一构建目录，不需要为每次测试另配一套程序。

- 根目录 `CMakeLists.txt`：启用 Godot 主地图、原生共享库、C# 构建目标和 PIC。
- `Launcher/main.cpp`：将 `--window` 转交新的地图宿主。
- `debug/CMakeLists.txt`：使用正式桌面桥的交互场景和 Godot 实机探针；不依赖旧 SDL 窗口。

## 运行结构

| 路径 | 职责 |
| --- | --- |
| `lib/map/godot/OpenHOI3/Map` | 提取的主地图 surface、材质／图层构建与绘制支持 |
| `lib/map/godot/OpenHOI3/Content` | 地图缓存、FX 预处理／解析／翻译、纹理解码及必要内容读取 |
| `lib/map/godot/OpenHOI3/Interface`、`Gfx` | 河流、岸浪、树木、边界及材质资源的必要依赖 |
| `lib/map/godot/Dillen/Rendering` | 球面／平面连续形变、相机适配、极区与身份拾取 |
| `lib/map/godot/Dillen/Host`、`Interop` | 资源适配、启动场景、GUI Canvas 与 C ABI 封装 |
| `lib/map/native` | Dillen 会话、数据、身份、相机和现有 GUI 的原生桥 |
| `lib/map/desktop/map_host_launcher.*` | C++ 启动器与 Godot .NET 进程的连接 |

这条运行路径使用 OpenHOI3 的 C#/Godot 绘制模块和 FX 转换链。Godot 拥有窗口、3D 渲染及 GUI Canvas；Dillen 的 C++ 会话仍拥有世界数据、命令、日期、地图模式、相机策略以及 `dense index → source ID → Entity` 身份关系。没有引入 OpenHOI3 的模拟世界和游戏规则。

保留并接入的主图层包括地形、沙滩、海面、岸浪、河流、河口、陆地边界、水边界和树木。原 FX 顶点程序及材质采样先按原语义执行，再将最终空间位置接到 Dillen 的连续形变和相机。省份拾取使用独立身份通道，复用实际地表几何并读取 Dillen 的原始身份栅格。

现有 GUI 继续由 Dillen 的布局、文字、条件和动作解释器驱动。新增 CPU 绘制输出接口，由 Godot Canvas 消费纹理和有序三角形批次；不另开 SDL 窗口。GUI 的自动时钟按 `desktop_view.tick_interval_source` 和 `tick_enabled_when` 声明推进；没有 GUI 声明时，宿主提供地图模式、选择和显式单步操作。

## 构建

需要支持 C++20 协程的编译器、CMake、.NET 8 SDK，以及 **Godot 4.7.2 的 .NET 版本**。只有 .NET Runtime 不能构建托管项目。本轮在 Windows x64、Visual Studio 2022、.NET SDK 8.0.428 和 Godot 4.7.2 .NET 验证。

在工程根目录运行，下列 Godot 路径替换成自己的实际安装位置：

```sh
cmake -S . -B build-map -DBUILD_TESTING=OFF -DDILLEN_BUILD_MAP_RENDERER=ON -DDILLEN_BUILD_MANAGED_MAP=ON -DCMAKE_BUILD_TYPE=Release -DDILLEN_GODOT_EXECUTABLE="/path/to/Godot.NET"
cmake --build build-map --config Release --target project_dillen_cli --parallel
```

如果 `dotnet` 不在 PATH，配置时同时传入 `-DDILLEN_DOTNET_EXECUTABLE="/path/to/dotnet"`。第一次 C# 构建需要恢复 csproj 指定的 Godot SDK 包。

Windows 可使用同样的 CMake 命令，Godot 参数改为 .NET 版的 `.exe` 路径；多配置生成器运行 `build-map/bin/Release/project-dillen.exe`。Linux 单配置生成器输出 `build-map/bin/project-dillen`。

`project_dillen_cli` 依赖原生桥和托管地图目标。C++ 可为 Release，C# 源工程固定构建 Debug，因为 `Godot --path` 加载该目录的 Debug 程序集。单独打包导出的 Godot 应用属于后续发布步骤，本包提供的是源码工程入口。

输出的原生库位于 `build-map/map-host/native`（多配置生成器在其配置子目录）；启动器会使用 CMake 记录的准确库路径。Godot 工程位于 `lib/map/godot`。主地图不依赖 `DILLEN_BUILD_LEGACY_GL_HELPERS`；该可选开关只保留独立 GL 辅助目标。

只运行游戏可使用上面的 `BUILD_TESTING=OFF`。要验收，重新配置同一个构建目录为 `-DBUILD_TESTING=ON`。以下 Windows 命令使用本轮的构建目录：

```powershell
cmake --build build/frontend-test --config Release --parallel 8
ctest --test-dir build/frontend-test -C Release -j 1 --output-on-failure
.\build\frontend-test\debug\Release\gui_renderer_smoke.exe --desktop-session ..\Dillen-Game\assembly\game.dsession --opening-country
.\build\frontend-test\debug\Release\gui_renderer_smoke.exe --desktop-session ..\Dillen-Game\assembly\game.dsession
cmake --build build/frontend-test --config Release --target map_host_smoke
```

`gui_renderer_smoke` 复用桌面宿主的 C++ 输入、查询、命令、布局和绘制数据，分别覆盖 1933 开局、1936 切换书签及读档；它不是 GPU 验收。`map_host_smoke` 仅在配置了有效的 Godot 执行文件和托管项目时可用，需图形设备，加载真实场景并把 `gpu-session.log` 和 `map-*.png` 输出到构建目录。该目标不在普通 CTest 中自动开窗。

## 启动

```sh
build-map/bin/project-dillen --window --session "/path/to/map.dsession" --graphics-root "/path/to/graphics" --date 1936.1.1
```

Windows 示例：

```powershell
.\build\frontend-test\bin\Release\project-dillen.exe --window --session ..\Dillen-Game\assembly\game.dsession
```

日期属于 Dillen 会话。未指定 `--date` 时使用桌面声明的 `initial_date`；不传 `--session` 时显示选择文件和素材目录的工具面板。相对路径以启动器的工作目录为准。

| 参数 | 用途 |
| --- | --- |
| `--content-root <目录>` | 显式覆盖内容根；默认尊重会话的 `desktop_view.content_root` |
| `--graphics-root <目录>` | 原 FX、terrain 定义、rivers BMP 和材质资源所在根目录 |
| `--mode <id>` | 初始 Dillen 地图模式 |
| `--cache-root <目录>` | 几何缓存位置；默认 Godot 用户目录的 map-cache |
| `--godot <可执行文件>` | 覆盖 CMake 记录的 Godot .NET 程序 |
| `--map-project <目录>` | 覆盖 Godot 工程路径 |
| `--native <动态库>` | 覆盖原生桥路径 |
| `--headless --quit-after-ready 1` | 无界面加载检查；不是 GPU 渲染验收 |
| `--capture <PNG路径>` | 有图形设备时，在就绪后的帧保存画面 |

手动直接运行 Godot 时，应用参数必须放在 Godot 的 `--` 后面，并指定原生库；通过 C++ 启动器运行时无需处理这一分隔。

## 素材与缓存

默认从会话内容根的 `map/source` 读取地图资源，包括 `terrain` 和 `fx/hoi3`，不依赖参考仓库。可用 `--graphics-root` 显式选择另一套匹配的素材。具体路径和各层的 technique 见 `lib/map/godot/RESOURCE_CONTRACT.md`。

地图尺寸、dense 栅格、source ID、动态政治颜色和边界关系来自 Dillen。海省根据 source ID 映射，不能由政治颜色推测；可以通过 `desktop_map.sea_source_ids` 声明，或使用匹配的 `default.map`。

Dillen 原生 raw terrain 一律按北→南读取。外部 BMP 默认遵循原 HOI3 的图像方向；对于已经转成北向图像的素材，设置 `desktop_map.graphics_raster_orientation = north_up`。完整河流 BMP 包含源点和连接关系，只有宽度栅格不足以复用原河流算法，缺失时会给出明确诊断。

缓存按真正参与构建的尺寸、身份、地形、海省、河流及定义内容生成 SHA-256 指纹；文件改变后会选择新缓存目录。Dillen 缓存不再要求已经由其内容系统替代的旧 `provinces.bmp`、`definition.csv` 或 `positions.txt`。缓存自身的 stamp 和结构校验仍保留。

缺 FX、缺 technique/pass、FX 解析或翻译失败会阻止宿主宣布就绪。部分场景初始化异常会被 Godot 自身捕获，因此宿主还显式检查 surface 的初始化结果。

## 已执行的联调与限制

本轮 Windows GPU 验收使用正式 5616×2160 地图（14,187 个省份、1,774 个瓦片），而非合成素材。地图输入与 GUI 共享同一视图与会话，操作结果见仓库根目录的游戏开发概览。

原移植阶段使用真实 Dillen 内容编译、会话和 Entity 生成链，配合临时 200×100、3 省份、2 瓦片的地图输入进行集成。下列数字为该次合成环境记录，不是本轮全图指标：

- C++ 原生桥和 C++ 启动器编译、链接通过。
- 完整 C# 项目编译通过，无编译错误及警告。
- 会话加载、选择、Begin/Pause、地图模式、归属分组和真实 Entity 拾取回传通过。
- 全部 20,000 个像素的省份、地形、水域坐标一致；河源方向和缓存复用／失效检查通过。
- 5 个合成 FX 中 17 个 passes 的翻译及 21 张 DDS/TGA 解码通过。
- 21 个相机姿态、4200 个点的 native／托管／shader 公式对照通过；位置最大差约 `4.77e-7`，原 FX 世界坐标恢复误差小于 `0.000687` 地图像素。
- 现有 GUI 的三角形、纹理、FreeType 文字、按键、文字输入、IME、选择与声明动作联调通过。
- 主地图与带 GUI 的 Godot .NET headless 场景加载到 `DILLEN_MAP_READY` 并正常退出。
- 移除编辑器与编译缓存后的纯源码 Godot 工程，重新构建及首次启动通过。
- CMake 在 `BUILD_TESTING=ON` 下可完成配置和生成；没有执行旧探针构建或整套 CTest。

正式场景冒烟测试不替代帧率测试、全图逐像素对齐、全缩放档及不同显卡的兼容性测试。

原 surface 中保留的战线、层级线、范围圈、投影标记和战斗计划 API 尚未连接 Dillen 对应业务数据；这些不是当前主地图数据接线的一部分。多个独立地图视图和长跨度可选覆盖层的专用曲面细分也不在本次宿主范围。

## 来源与维护

提取内容来自本次上传的 `OpenHOI3-main.zip`，保留其 GPL 许可文件、来源路径及上游 SHA-256 清单。具体适配点见 `OpenHOI3/Content/EXTRACTION.md` 和 `Dillen/Rendering/README.md`。源码中的上游命名空间用于保留来源和算法边界；新增 Dillen 接线放在明确的适配目录。

详细接口说明：`lib/map/native/README.md`。
