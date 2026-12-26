# Dillen 原生主地图

正式窗口是 `project-dillen --window`，由 SDL3 建立 OpenGL 4.3 Core 上下文。地图、拾取、GUI 和输入都在同一个进程，不启动另一个宿主。游戏规则、相机参数、资源和交互仍由会话及内容声明提供。

## 构建和启动

仓库根执行（Windows x64、VS 2022、CMake、.NET 8 SDK 在 PATH）。以下路径与 [play.cmd](../Dillen-Game/play.cmd) 对齐。已有其他构建树时可以复用该树并直接执行其程序，不要为了匹配脚本重复构建。使用已经生成的匹配图形包时，可在未设置 `DILLEN_GRAPHICS_SESSION` 的构建树只建 `project_dillen_cli`，用 `--graphics-package` 指定包，此时不需要 .NET。

```powershell
$session = (Resolve-Path Dillen-Game/assembly/game.dsession).Path
$build = 'Project-Dillen/build/frontend-test'
cmake -S Project-Dillen -B $build -G 'Visual Studio 17 2022' -A x64 -DDILLEN_BUILD_MAP_RENDERER=ON "-DDILLEN_GRAPHICS_SESSION=$session" -DBUILD_TESTING=ON
cmake --build $build --config Release --target project_dillen_graphics --parallel 10
& "$build/bin/Release/project-dillen.exe" --window --session $session
```

配置了 `DILLEN_GRAPHICS_SESSION` 的桌面构建可直接双击 `project-dillen.exe` 进入主菜单。无参数启动和单独指定 `--window` 时，默认会话相对可执行文件定位，不依赖当前工作目录。显式指定 `--window --session <文件>` 可覆盖默认会话；单独传入 `--session <文件>` 仍进入命令行模式。

另一种方式是在 `Project-Dillen` 使用配置预设 `dillen-map-renderer-windows-x64` 和构建预设 `dillen-map-renderer-windows-x64-release`。对应程序为 `Project-Dillen/build-render/bin/Release/project-dillen.exe`，并非 `play.cmd` 查找的路径。两种构建方式都将 `map.dgl` 放在可执行文件旁；构建和运行应使用同一 `DILLEN_INITIALIZATION_CACHE`。缺少图形包时不会尝试现场运行编译器。

| 参数 | 用途 |
| --- | --- |
| `--session FILE` | 桌面未配置默认会话或导出地图输入时必需。桌面初始日期读 `desktop_view.initial_date`，可用 `--date YYYY.M.D` 覆盖。进入无窗 CLI 新建带时钟的世界时须显式传 `--date`。 |
| `--content-root DIR` | 覆盖会话素材根目录。 |
| `--graphics-package FILE` | 默认加载可执行文件旁的 `map.dgl`。 |
| `--mode ID` | 选择一个已声明图层。 |
| `--headless` | 隐藏窗口，真实 GL 上下文，首帧后退出。需要设备支持 OpenGL 4.3。 |
| `--capture FILE` | 将一个实际绘制的帧保存为 PNG，不参与省份拾取。 |
| `--headless --smoke` | 仅测试构建，走主菜单、选国、拖动、缩放、拾取和暂停进入游戏。可设 `DILLEN_SMOKE_LAYERS=1`、`DILLEN_SMOKE_PANELS=1` 扩展检查。 |

## 资源与执行边界

1. `lib/map/native/CMakeLists.txt` 先构建正式程序。仅离线命令 `--export-map-input` 将初始化层已识别的地图资源、栅格和省份身份表写入构建目录，不创建窗口。
2. `lib/map/prepare/Graphics.csproj` 为独立离线工具。沿用 OpenHOI3 地理生成、地表、边界、树木、河流、海浪、FX 与纹理解码代码，生成静态 VBO/EBO 数据、图层表、海雾采样、路径样式及去重后的 GLSL。写完临时文件再替换目标。缓存位于 `graphics/<配置>/cache`；构建机工具不放进发行目录。资源契约见 [RESOURCE_CONTRACT.md](lib/map/prepare/RESOURCE_CONTRACT.md)。
3. `lib/map/gl/surface_device.cpp`、`surface_renderer.cpp` 启动校验 DILGL004、地图声明摘要、尺寸、完整来源 ID、通道和索引。省份图标锚点由前端在 `--export-map-input` 解析，图形包按稠密 ID 保存各组坐标，不在地图首次显示时读取位置文件。GL 设备相关的着色器编译、链接和静态上传在首帧前完成。位图纹理按尺寸分组，静态网格由切片引用，绘制时按可见集合、材质和缓冲区合批。未准备的 effect 或错误的图形包直接报错，不启动补编。变更图形输入后重新构建图形目标。
4. `surface_state.cpp` 从同一份相机快照计算视图和保守裁剪，保留原 FX 用于地表解码的矩阵。曲面、平面、接缝、层级线和行军路径用同一投影。地表同时写颜色和 R16UI 身份，不通过颜色反查。悬停使用异步读回，点击精确读取一个当前像素，过期视图不提交。
5. `lib/map/desktop/map_session.cpp` 以独占工作线程推进会话。只读 `contracts/map_snapshot.hpp` 向主线程发布相机、变更表、GUI 批次与待上传纹理，不跨线程共享会话借用指针。原生 UI 复用 GL 程序与未变顶点区间。详见 [native/README.md](lib/map/native/README.md)。

移植来源清单及许可位于 `lib/map/prepare/OpenHOI3` 下的 `Content` 和 `Map`。根目录 `CHANGED_FILES.csv`、`PORT_VALIDATION.json` 是历史移植报告，不是当前构建输入。
