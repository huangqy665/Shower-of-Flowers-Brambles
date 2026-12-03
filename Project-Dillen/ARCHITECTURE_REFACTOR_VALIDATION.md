# 架构重构修复与集中验收

日期：2026-12-03。依据：用户取消游戏装配层、拆分 Frontend/Connector、统一源码所有权、改造递归执行与持久化、迁移图形库后的工作树。

## 结果

复用 `build/frontend-test`，Visual Studio 2022 x64，开启 `BUILD_TESTING`、`DILLEN_BUILD_PRESENTATION`、`DILLEN_BUILD_MAP_RENDERER`。不恢复旧游戏客户端，不增加新的测试可执行目标，也没有另开构建目录。

| 验收 | 本轮结果 |
| --- | --- |
| Release 全目标构建 | 成功，退出码 0 |
| Release 全套 CTest | **97/97 通过，0 失败，24.08 秒** |
| Debug 全目标构建 | 成功，退出码 0 |
| Debug 全套 CTest | **97/97 通过，0 失败，228.54 秒** |
| 1024 层 EffectBlock | 两种配置均通过解析、连接、冻结编译、执行、保存、重载与续跑 |
| 资产与包摘要 | GUI 源文件及所属 economy_panels 包的摘要重新计算并核对一致 |
| 补丁检查 | `git diff --check` 通过 |

CTest 使用 `--output-on-failure -j 4`。这里是测试套件耗时，不是正式游戏启动耗时或性能基准。Debug 最长项为真实地图耐久测试，228.39 秒；不把 Debug 数字当 Release 性能回归。

## 修复清单

1. **共享源码接口迁移遗漏**：补齐交互适配器、语料工具和相关测试中的 SourceBuffer 指针访问。保留用户已有的七份测试迁移，不恢复按值复制的旧接口。
2. **写时复制回归**：`ComponentStore::SetField` 的兼容重载不再先复制整个 Store 再调用共享值重载，避免独占写入也被迫分离。保留修改前值、无变化／无效操作不分离、快照隔离及失败回滚检查。
3. **内存统计遗漏**：修复 Catalog 对“空但已 reserve 的共享列表”漏算，以及先访问空版本再访问同一缓冲区的较长版本时重复计容量的问题。新增回归验证容量只计一次。旧测试改为依据持久化容器和共享句柄统计；世界比较不再调用会生成物化缓存的 `Read()`，避免测试本身改变测量结果。
4. **表现资源错误分流**：Presentation Compiler 仅将 `kind = ui_binding` 编为控件树。地图模式等有结构化 content 的载荷仍作为载荷保留；空 UI binding 继续严格拒绝。已有控制树测试同时覆盖这两条路径。
5. **地图私有语法入口**：地形解析改用公共 `syntax::ParseStructuredText`，保留类别、颜色、索引和水域投影。补上引号／转义、无效结构不覆盖旧结果、1024 层未投影元数据的测试。架构门禁仅新增 map_adapter 对公共 syntax 的合法依赖。
6. **地图生成器携带演示玩法**：删除 `DemoProductionSlice` 及其机制、算法、能力和 UI 的 C++ 生成分支。生成器不再创建或删除 `production/map_world`；新增检查保证重复生成不会删除相邻手写游戏内容。
7. **测试误依赖旧装配层／已删目录**：必要 DSL 样本迁入 `tests/fixtures/authoring` 和 `tests/fixtures/session`，保留原始字节与黄金摘要；不还原到 Dillen-Game。地图模式采用显式小世界夹具，图像合成与图片布局的通用实现移入 `lib/presentation/asset`，测试不再包含旧 apps 头文件。国旗资源检查覆盖七个 tag，但这不是七国玩法验收。
8. **内容演进后的验收失配**：补齐原生操作库依赖与真实字段清理测试钩子；同步多 binding 布局、当前 Decision 分类和冻结后不保留源 IR 的既有契约。1492 个交互项与 169 份文档对应现行声明；历史效果专用布局不再按旧数值冒充可执行交互。原先故障／缺失／回滚等负例仍保留。
9. **GUI 语料装载顺序**：先装载正式窗口，再应用绑定覆盖；备用同名布局单独检查，不混成重复窗口。补齐 `current_research_entry` 已声明 tooltip 所缺的 400×256、14 号样式（与现有资源一致），更新资产与包摘要。没有更改本地化、窗口几何或显示文本。
10. **生成结果核对失配**：地图比对复用既有 `province_terrain_import` 的投影实现，按 positions 和显式 terrain rules 生成后再比对，不再把单纯栅格结果冒充已投影的权威地形。删除失效 `hoi3-oracle` 构建／测试预设。

## 边界

- 以上证明当前引擎目标和现有回归恢复可用，不证明已取消装配层之后的完整玩家客户端可玩。没有把旧 `dillen_game` 接回构建，也没有本轮完成新游戏启动器。
- 1024 层验收是 EffectBlock 的实际端到端路径，不代表所有语义树均无深度限制。模板调用 32、结构值等 64 的既有安全限制未放宽。
- GUI corpus 仍明确保留已知未支持的图表类型与声明／生成控件数量差异；图形后端 smoke 通过不等于全部游戏页面交互完成。图像效果仍严格拒绝未实现的 shader，不声称通用 FX 编译已经完成。
- 未更改 localisation、原始历史文本、逆向目录、参考引擎或地图操作／着色规则。未修改存档格式与游戏规则，没有提交 Git。
- Debug 构建仍有既有第三方代码页警告及未改动文件的变量遮蔽警告；本轮没有转码第三方源码或为消除警告扩大改动。

## 日志与复验

日志均位于同一构建目录，后续运行可覆盖这些文件：

- `build/frontend-test/architecture-fix-build.log`：Release 全目标构建。
- `build/frontend-test/architecture-fix-release-ctest.log`：Release 全套测试结果。
- `build/frontend-test/architecture-fix-debug-build.log`：Debug 全目标构建。
- `build/frontend-test/architecture-fix-debug-ctest.log`：Debug 全套测试结果。
- `build/frontend-test/architecture-fix-debug-details.log`：Debug 完整测试输出，包括 1024 层回归的执行与重载证据。

在仓库根目录、CMake 已加入 PATH 的开发终端中：

```powershell
cmake --build Project-Dillen/build/frontend-test --config Release --parallel 8
ctest --test-dir Project-Dillen/build/frontend-test -C Release --output-on-failure -j 4
cmake --build Project-Dillen/build/frontend-test --config Debug --parallel 8
ctest --test-dir Project-Dillen/build/frontend-test -C Debug --output-on-failure -j 4
```
