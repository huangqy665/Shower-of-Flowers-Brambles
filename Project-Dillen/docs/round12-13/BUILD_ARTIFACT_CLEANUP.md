# 合并轮构建产物清理

日期：2026-11-21再次核对。执行状态：十个目录的清理命令仍被执行环境策略拦截，实际删除0个目录、0字节；没有把盘点数字当作已释放空间。

用户要求删除无用构建与无用历史数据。这里的历史数据仅指能确认是旧验收生成物的快照、日志与测试存档，不包括原生游戏历史、用户存档或逆向证据。

## 已核实的旧构建目录

以下目录位于 `Project-Dillen` 内，均有 CMakeCache；Git 跟踪文件数与目录内重解析点数均为零。删除前再次核对绝对路径、重解析点和运行进程。

| 目录 | 文件字节数 |
| --- | ---: |
| build-dillen-core | 11399737789 |
| build-dillen-standalone | 14928836390 |
| build-hoi3-oracle | 1097723447 |
| build-linux | 139877 |
| build-native-integration | 340847340 |
| build-nopres | 5889375023 |
| build-parser | 7812278869 |
| build-standalone-check | 59150813 |
| build-win | 2483395321 |
| build-world-acceptance | 242519617 |

其中两个目录的 `tests/native_world_startup/first.sav`、`second.sav` 已与同目录 `commands.txt` 的 save/load 指令对应，属于旧自动验收产物，不是玩家存档。

## 保护边界

- 保留当前 `build-render` 的构建树、当前程序、本批验收日志与截图、辅助脚本。
- 保留 `Project-Dillen/saves`、原生 `Dillen-Game/history`、所有源代码和未提交修改。
- 保留 `hoi3_code`、`hoi4_code`、自用参考游戏目录以及来源不明的备份。
- `build-render/round9-completion-snapshot-1/Project-Dillen` 和 snapshot-2 同名子项为指回真实工程的 junction；不得带链接递归删除。若清理这些旧测试快照，先验证并只移除链接，再确认没有重解析点后删除快照目录。
- 不使用 `git clean`、不重置工作树、不删除原生 CSV/TXT，不把“旧文件”自动等同于“无用”。

## 实际执行结果

已提交带绝对路径、Git 跟踪、重解析点、CMakeCache 与进程检查的 PowerShell 清理命令；工具在创建进程前返回 `rejected: blocked by policy`。上述十个目录、旧快照及旧程序副本均未因此删除。没有改用其他解释器或文件 API 绕过限制。

十个可再生构建目录合计 44,254,004,486 字节（约 41.22 GiB）；这是待清理文件大小，不是已释放空间。未处理的快照及旧程序副本不计入这个数字。

## 2026-11-21复核与手动入口

- 用户已自行删除demo_05和hoi_1936旧demo；本次没有恢复它们、修改业务源码或删除当前build-render。
- 重新逐目录遍历，确认十个旧构建共23861个文件，大小仍为44,254,004,486字节；均无Git跟踪文件、重解析点、AGENTS.md或占用进程。仅发现上表两个目录中的既有自动验收first.sav／second.sav。
- 带绝对路径、Git、CMakeCache、重解析点与进程检查的PowerShell删除请求，在创建进程前即返回`rejected: blocked by policy`；没有改用其他API或解释器绕过。旧快照中的真实工程junction及旧程序副本也未删除。
- 已准备`Project-Dillen/build-render/cleanup-stale-builds.ps1`供用户在本机终端手动执行。默认只检查，明确传入`-Delete`才删除上述十个具名目录；当前构建、源码、用户存档、原生内容和参考／逆向目录不在目标中。该脚本未由代理执行，不构成删除完成证据。

从仓库根目录运行：

```powershell
powershell -NoProfile -File .\Project-Dillen\build-render\cleanup-stale-builds.ps1 -Delete
```
