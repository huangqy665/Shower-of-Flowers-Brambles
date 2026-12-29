# Dillen-Game 文件树

`Dillen-Game` 是正式游戏内容根。**2026-12-30 核对**：[正式会话](assembly/game.dsession) 选择根规则集 `dillen.native_world_root` v1 和扩展 `dillen.assembly.commands` v1，共声明 61 个 `source` 块。这里统计的是来源声明，不是不同的物理目录数，也不是实局中生效的规则数。

- [装配与启动](assembly/README.md) · [桌面构建与图形包](../Project-Dillen/MAP_PORT_README.md)
- [游戏专语规则](../Project-Dillen游戏专语接线规则.md) · [接入进度与未通过项](../Project-Dillen游戏原生内容接入进度记录表.md)

## 规则

1. 一级目录表达领域，不产生加载语义；`.dpackage`、Source 配置和 Root Ruleset 才决定装配。
2. 每个 Source Layer 必须且只能拥有一个 Package Manifest。
3. Contract、Mechanism、Content、Presentation 不得因为物理位置相邻而混入同一 Source Layer。
4. 每个文件必须具有唯一 Package 所有者；未封装草稿不会被隐式加载。
5. `common/` 不是全局命名空间。正式使用其中定义的 Package 必须显式声明依赖。
6. Presentation 不进入权威 Ruleset Fingerprint；改变 Gameplay Meaning 的内容不得伪装为 Presentation。

## 当前目录

| 路径 | 职责 |
| --- | --- |
| [assembly/](assembly/) | 会话、初始场景、命令、交互及各领域查询与展示绑定。不是引擎中的 C++ 游戏装配层 |
| `common/`、`common/contracts/`、`common/static_contracts/` | 公共定义、契约与显式选入的 `defines.lua`；不等于扫描整个 common 目录 |
| `country/contracts/`、`country/native/`、`country/mechanisms/` | 国家契约、原生定义、初始化和运行算法 |
| `units/`、`diplomacy/native/`、`technology/`、`production/map_world/` | 编制、外交、科研内容和生产机制；源层的依赖与选择以实际包为准 |
| [theater/](theater/) | [战区计划契约与内容](assembly/game.dsession#L521)：计划工具定义、设置和绑定；不从目录名推测加载范围 |
| `map/contracts/`、`map/area_contracts/`、`map/world/` | 省份、区域、关系契约与地图世界内容 |
| [map/source/](map/source/README.md) | 地理源数据；初始化和离线图形准备均有消费者，不能作为普通构建缓存清理 |
| `history/` | 按书签投影国家、省份、编制、将领、战争、外交等；外交文件用会话白名单 |
| `events/`、`decisions/` | 两个源层各选 `**/*.txt`，清单名不限制为单个事件或决议；收录不等于所有条件、效果均通过 |
| `scripts/` | `native_lua` 选取 Lua 策略模块，由统一前端和初始化层准备，调用边界见 [Lua 备忘录](../Project-Dillen原生lua桥接备忘录.md) |
| `presentation/`、`localisation/` | 原生 GUI、GFX、贴图、字体和本地化资源。资源存在、声明可达与真实交互是三种不同的检查 |

旧 Demo 路径不再是正式内容入口。小型 Authoring 用例见 [引擎测试夹具](../Project-Dillen/tests/fixtures/authoring/)。

## 新增机制

新增机制应优先建立领域目录，例如：

```text
economy/
├─ contracts/          # 可选，独立 Contract Source Layer
├─ official/           # 一个 Mechanism Source Layer
│  ├─ packages/
│  ├─ mechanisms/
│  └─ algorithms/
└─ scenario_content/   # 可选，独立 Content Source Layer
   ├─ packages/
   ├─ definitions/
   └─ spawns/
```

以上三个目录若同时启用，必须分别注册为 Source Layer，不能把 `economy/` 整体注册为一个 Source Layer。
