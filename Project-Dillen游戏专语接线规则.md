# Project Dillen 游戏专语接线规则

**2026-12-30 核对。** 正式内容从 [game.dsession](Dillen-Game/assembly/game.dsession) 开始。下文的 `sample` 用例说明写法，不是必须加入正式会话的包。通用语法、加载选择和运行时可执行性需分别验证。

| 阶段 | 入口与边界 |
| --- | --- |
| 选择来源 | `.dsession` 指定根规则集、扩展、时钟、路径、虚拟前缀及筛选；会话文件不是普通玩法包。见[声明式装配](Project-Dillen/docs/DECLARATIVE_ASSEMBLY.md) |
| 解析 | [前端注册表](Project-Dillen/src/parser/frontend/language_frontend.cpp) 将路径分派到文档解析器。`.dsource` 用于声明原生来源、布局和语义，不是让内核猜测任意 `.txt` 的游戏含义。详见[原生来源布局](Project-Dillen/NATIVE_SOURCE_LAYOUT.md) |
| 连接与准备 | `src/parser/connector` 处理绑定、语义下降和注册，`src/Initialization_Layer` 编排来源核验、构建或恢复冻结目录、历史投影和世界初始化。下文 Runtime Compiler 指准备阶段的编译器，不是逐 tick 编译 |
| 正式执行 | 主体、角色、类型化输入进入已冻结的查询或命令。展示层读快照，效果通过权威事务提交。不得在 GUI、宿主或引擎按国家和游戏对象名另写规则 |
| Lua | `.lua` 由同一前端生成模块，初始化时 `PrepareScripts`；`script_call` 只传值和接收声明类型的结果，不等同于受控 Script VM。接口、限制和实际调用见 [Lua 备忘录](Project-Dillen原生lua桥接备忘录.md) §23.4 |

**原生文件修正边界。** [事件](Dillen-Game/assembly/interactions/event_layouts.dsource#L7)和[决议](Dillen-Game/assembly/interactions/decision_layouts.dsource#L7) 用 `mode = document`。语法错误回原文件修正，保持编码及换行；重号事件须在原文分配唯一数字 ID，并同步对应调用。`.dsource` 声明布局、语义和绑定，不做补括号、替换行或按加载顺序改号。修订后复核受影响的包摘要和初始化产物。

决议 `potential` 决定是否列入，`allow` 决定可见时能否执行；预览不得绕过任一条件提交。验证需区分隐藏、显示但禁用和可执行，并在状态变化后复查。见[原文修正与回归记录](Project-Dillen游戏原生内容接入进度记录表.md#L276)。

## 1. 目录与扩展名

| 虚拟目录 | 扩展名 | 根语句 | 输出 |
| --- | --- | --- | --- |
| `packages/**` | `.dpackage` | `package_manifest` | `PackageManifestRegistry` |
| `capabilities/**` | `.dcapability` | `capability_contract` | `RuntimeCapabilityContractRegistry` |
| `components/**` | `.dcomponent` | `component_schema` | `ComponentSchemaRegistry` |
| `entities/**` | `.dentity` | `entity_definition` | `EntityDefinitionRegistry` |
| `relations/schemas/**` | `.drelation` | `relation_schema` | `RelationSchemaRegistry` |
| `relations/definitions/**` | `.drelationdef` | `relation_definition` | `RelationDefinitionRegistry` |
| `mechanisms/**` | `.dmechanism` | `mechanism_template` | `MechanismSchemaRegistry` |
| `algorithms/**` | `.dalgorithm` | `algorithm_descriptor` | `AlgorithmRegistry` |
| `definitions/**` | `.ddefinition` | `mechanism_definition` | `MechanismDefinitionRegistry` |
| `spawns/**` | `.dspawn` | `mechanism_spawn` | `MechanismSpawnDefinitionRegistry` |
| `static/schemas/**` | `.ddefschema` | `static_definition_schema` | `StaticDefinitionSchemaRegistry` |
| `static/definitions/**` | `.dstatic` | `static_definition` | `StaticDefinitionRegistry` |
| `static/definitions/**` | `.dstatictable` | `static_definition_table` | `StaticDefinitionRegistry` |
| `rulesets/**` | `.druleset` | `root_ruleset` / `extension_ruleset` | `RulesetComposer`、`RulesetRegistry` |
| `entities/**` | `.dentitytable` | `entity_table` | 批量实体定义，见 §3.6 |
| `relations/definitions/**` | `.drelationtable` | `relation_table` | 批量关系定义，见 §3.6 |
| `spawns/**` | `.dspawntable` | `spawn_table` | 批量机制实例声明 |
| 已选展示源 | `.dasset` | `presentation_asset` | 展示数据与绑定声明 |

路径可以继续包含子目录。文件类型由虚拟路径和扩展名确定，根语句与文件类型不匹配会产生错误。

### 1.1 Package 与 Source Layer 身份

每个参与 Authoring 的 Source Layer 必须包含且只能包含一个有效的 `.dpackage`。该 Manifest 是该层全部有效 Source Artifact 的唯一 Package Owner；同一层缺少 Manifest、存在多个 Manifest，或该 Package 未进入当前 Root 的 Package Lock，都会在 Runtime Compile 前被拒绝。

`content_digest` 不是任意占位字符串。Authoring Pipeline 会按虚拟路径稳定排序该层除 `.dpackage` 自身以外的全部有效 Source Artifact，以 `dillen.package.content.v1` 帧格式计算 SHA-256，并要求结果与 Manifest 中的 64 位小写十六进制摘要完全一致。Manifest 自身不进入 Package 摘要，以避免自引用；但 Manifest 文件仍进入 Source Lock，因此修改 Manifest 也会改变 Ruleset Fingerprint。

Source Lock 的每一项同时保存 `PackageId + PackageVersion + Source Layer + Virtual Path + Fingerprint + Size`，并额外锁定整张 Source Map 的规范 SHA-256 摘要。该摘要覆盖文档稳定身份、Span、来源角色与版本化 Transform 身份，但不依赖进程内临时 `SourceId` 分配。因此一个文件不仅被锁定内容与明确的 Package 版本，生成来源链变化也会改变 Ruleset Fingerprint。Root Ruleset 所在 Source Layer 同样必须拥有自己的 Package Manifest，并把该 Root Package 列入 `required_packages`。

## 2. Mechanism Template

```text
mechanism_template = {
    name = dillen.demo.counter
    version = 1
    fields = {
        field = {
            name = value
            kind = integer
            required = yes
            default = 0
            minimum_number = 0
        }
    }
    roles = {
        role = {
            name = owner
            reference_kind = entity
            minimum_count = 0
            maximum_count = 1
        }
    }
}
```

字段支持 `null`、`boolean`、`integer`、`decimal`、`string`、`reference`、`list` 和 `object` 类型声明。Component Schema 的 `default` 和单条 Entity Definition 的 Component 字段可使用 `{ object = { ... } }`、`{ list = { ... } }` 等结构化初值；`entity_table` 行仍只承载标量，但 `columns = {}` 可附着只使用 Schema 默认值的 Component。其他初值位置仍按各自语法限制解析。

## 3. Algorithm Descriptor

```text
algorithm_descriptor = {
    name = dillen.demo.counter_algorithm
    version = 1
    backend = declarative
    entry_points = { create tick command }
    deterministic = yes
    execution_policy = {
        instruction_budget = 4096
        script_slice_instruction_budget = 256
        script_memory_limit_bytes = 65536
        wall_clock_warning_microseconds = 50000
        failure_policy = fail_instance
    }
    program = {
        create = {
            transition_lifecycle = active
        }
        tick = {
            add_field = {
                field = value
                value = 1
            }
        }
        command = {
            set_field = {
                field = value
                value = 0
            }
        }
    }
}
```

`backend` 可声明为 `declarative`、`script` 或 `native`。`declarative` 必须提供 `program`，`script` 必须提供 `script`，且对应程序的阶段必须与 `entry_points` 完全一致。当前 Declarative 最小指令集如下：

| 指令 | 作用 | 约束 |
| --- | --- | --- |
| `set_field` | 把标量常量写入当前 Mechanism Instance 字段 | 值必须满足目标字段 Schema |
| `add_field` | 对当前整数或小数字段加常量 | 只允许数值字段；整数溢出和非有限小数会失败 |
| `transition_lifecycle` | 提交生命周期转换 | 必须满足 Kernel 生命周期转换规则 |
| `create_entity` | 按 Entity Definition 创建 Entity | Definition 必须已冻结 |
| `set_component_field` | 写入指定 Entity 的 Component 字段（常量或计算值） | Entity、Component 与字段必须存在；常量形式要求类型匹配，计算形式要求目标为数值字段 |
| `add_relation` | 在两个稳定 Entity 之间增加 Relation | 必须满足 Relation Schema |
| `spawn_mechanism` | 按 Spawn Definition 创建机制实例 | Spawn 必须进入 Frozen Catalog |
| `schedule_event` | 向 Algorithm Inbox 调度确定性事件 | 使用 Tick 偏移、优先级和标量 Payload；`delay` 必须为正 |
| `invoke_capability` | 向某 Capability Contract 的提供者发一次调用（默认广播，`target_role` 可定向单个） | 请求版本区间必须与组合 Ruleset 中某契约相交；`delay` 必须为正；不引用任何提供者 Entity / Instance ID |
| `create_rng` | 创建稳定 RNG Stream | Stream ID 必须有效且不能重复 |
| `advance_rng` | 按期望 Draw Count 推进 RNG Stream | Draw Count 不一致时事务拒绝 |

`invoke_capability` 是**单向、单 Operation、无返回值、无关联 ID** 的 fire-and-forget 调用 —— 即 **Capability ABI v1**，本节描述的语义在 Demo 0.2 定稿。契约的 `operations` 字段尚未接入调用点；将来的多 Operation / 返回值 / 关联 ID 属于 v2，会以纯加法方式引入，不改变本节语义。`invoke_capability = { capability = <契约名> payload = <标量> delay = <正整数> priority = <整数> target_role = <角色名> version = <正整数> }`（`target_role` 与 `version` 可选）。

- **版本协商**：`version` 请求一个精确契约版本；省略则接受任意版本。加载期 Runtime Compiler 只在 **Package Lock 声明为某锁定包所提供**的契约版本里区间内取最高；与之都不相交时编译报错（不静默取 latest，也不扫描整个 Registry）。定义契约的 Package 其 manifest 须用 `provides = { capability = { name = <契约名> version = <正整数> } }` 声明所提供的版本；一个 manifest 每个契约只能声明一个版本。提供端 `provides_capabilities` 同样解析为具体版本；只有版本相符的提供者会收到投递。
- **定向**：省略 `target_role` = 广播，运行期按稳定 Instance ID 顺序投递给每个 `provides_capabilities` 命中且版本相符的实例（零提供者是无害空操作）。`target_role` 命名调用方机制自身的一个角色 Slot，运行期从该 Slot 读出目标实例，只投递给它；该实例必须存在并提供相符版本，否则事务拒绝（定向未命中是作者错误）。角色 Slot 未绑定 mechanism 实例时算法 Fault。

`set_field` 与 `add_field` 可附加 `when`，当前支持 `field_equals`、`query_at_least`、`scheduled_event`、`rng_modulo` 和 `capability_invoked`。`capability_invoked = <契约名>` 是 `scheduled_event` 在 Capability 派生事件类型上的语法糖，用于提供者在 `event` 阶段识别一次 Capability 调用。Query 可统计 Entity、Component、Relation 或 Mechanism Type；Event 与 RNG 条件只读取同代际 Snapshot。

`set_field` / `add_field` 可用 `from_payload = yes` 代替 `value`，改用当前 Scheduled Event / Capability 调用的 Payload 作为操作数（仅在 `event` 阶段有效；`add_field` 要求数值字段）。这样提供者能读取消费者发送的数值，而不必知道消费者是谁。

### 3.1 统一 Semantic Program

Declarative Algorithm 可以用 `semantic_program` 代替 `program`；两者严格互斥。旧 `program` 与 Controlled Script 的事务指令也会先规范化到同一 Semantic IR，因此运行期只有一条 Scope → Trigger → Effect → `WorldTransaction` 路径。

```text
semantic_program = {
    command = {
        effect_block = {
            scope = { root = invocation name = self }
            trigger = { literal = yes }
            effects = {
                schedule_event = {
                    target = self
                    type = dillen.interaction.accepted
                    delay = 1
                    payload = {
                        object = {
                            field = { name = id value = sample.action }
                            field = { name = accepted value = yes }
                        }
                    }
                }
            }
        }
    }
    event = {
        effect_block = {
            scope = { root = invocation name = self }
            trigger = {
                scheduled_event = { type = dillen.interaction.accepted }
            }
            effects = {
                set_mechanism_field = {
                    target = self
                    field = last_payload
                    value = { event_payload = yes }
                }
            }
        }
    }
}
```

- Scope 根支持 `invocation`、`current`、`named`、`role`、`entity_type`、`component_owners`、`relation_type`、`mechanism_type`、`static_definition`；`steps` 可执行多跳 Relation 遍历，也可用 `endpoint = source|target` 将 Relation 集合投影回 Entity。`filters` 使用类型化比较，命名 Scope 是词法上下文，集合按 Stable ID 排序、去重。
- Trigger 支持 `literal`、`compare`、`and`、`or`、`not`、`exists`、`all`、`count`、`scheduled_event` 与 `rng_modulo`。运行结果统一区分 Match、No Match、Missing、Empty 与 Fault；空集满足 `all`，不满足 `exists`，计数为零。
- Expression 支持标量常量、`event_payload`、旧 `read_path`、`scope_value`、Mechanism / Component / Static Definition `field`、数值 `binary`、递归 `list` 和 `object`。Boolean、String、Reference、Enum、List 与 Object 保留自身类型，不经过数值强制转换。
- Object 按键表达式使用 `object_contains = { object = <表达式> key = <表达式> }`、`object_set = { object = <表达式> key = <表达式> value = <表达式> }`、`object_erase = { object = <表达式> key = <表达式> }`。对象和键须为单值 Object/String，键可动态求值但不可为空；contains 检测存在而非成员真假，set 替换或插入，erase 移除不存在的键仍成功。后两者返回新 Object，不修改输入；结构化 value 保留类型，Missing/Empty/Fault 按操作数结果传播，复制受工作预算约束，实际写回仍使用既有字段 Effect。
- 类型化成员读取为 `object_get = { object = <表达式> key = <表达式> value_kind = decimal }`。当前接受非 Reference 的值种类；成员实际类型不符为 Fault，键不存在为 Missing。可显式添加同类型的 `default = <表达式>`，只在键缺失时求值，不掩盖成员类型错误或整个 Object 缺失。原生变量条件用 contains 后 get 明确实现未定义为假；Effect 的零初始化由内容声明提供，不是内核默认值。
- Scope 可写 `required_entity_type = sample.actor`，验证遍历后选出的 Entity 类型；静态类型未知或不同拒绝编译，运行时也验证身份的真实类型。错误类型不会被当成空集合，不改变集合排序、去重或原有角色缺失策略。
- 通用 Effect Block 可写 `rng_stream = sample.choice weights = { 2 3 0 } blocks = { effect_block = { ... } effect_block = { ... } effect_block = { ... } }`。权重与子块逐项对应且非负，总和须为正且不溢出；不能同时写直接 effects 或 sequence。概率为各项权重／总和，不限 100，仅执行一个正权重子块，零权重不会执行。流必须由权威初始化或前序事务显式创建；采用有预算限制的拒绝采样，抽样计数与选中效果一同提交，失败不消耗权威流。嵌套／连续选择读取暂存随机状态；普通 Algorithm 的未提交随机变化也在本次命令批中暂存，不重复读取旧快照计数。旧的非加权块顺序规则不变。
- Effect Block 可递归嵌套并批量作用于 Scope 集合。当前通用 Effect 为 `set_mechanism_field`、`add_mechanism_field`、`set_component_field`、`transition_lifecycle`、`create_entity`、`add_relation`、`remove_relation`、`spawn_mechanism`、`schedule_event`、`cancel_events`、`create_rng`、`advance_rng`、`invoke_capability`、`destroy_mechanism`、`destroy_entity`。
- `add_relation` 的 `source` / `target`、字段写入和事件目标都引用词法 Scope，而不是硬编码实例。`schedule_event` 与 `invoke_capability` 的 `payload` 接受完整类型化 Expression；省略 `invoke_capability.target` 表示广播。

已迁入的 Event / Decision 显式文本是 Dillen 原生内容，由共用语法前端和内容声明的 Source Layout 提取互动结构；Kernel 不识别 `country_event`、`decision`、国家或省份等业务词。声明完整的 Trigger 叶节点与字段 Effect 可编译到共享 Semantic IR，命名空间内的交互可登记为通用 Context Program，经 Ruleset 显式选择、Catalog 冻结后按 ID 调用；实际游戏布局仍缺机制与操作符声明，不能据通用夹具宣称全部迁入内容已有运行时语义。

### 读路径与计算式赋值

`set_field`、`add_field` 与 `set_component_field` 都可以用 `left` 代替 `value`，把写入的值改成一个
**读路径**求值的结果。`left` 与 `value` / `from_payload` 互斥。可选的 `op` 与 `right`
必须成对出现，构成一次二元运算：

```text
set_field = {
    field = base_income
    left = {
        role = capital
        relation = { type = dillen.demo.owns  direction = outgoing }
        component = dillen.demo.resources
        field = ore
        reduce = sum
    }
}

add_field = { field = balance  op = sub  left = { self_field = income }  right = { constant = 3.0 } }
```

读路径有且只有一个**根**：`constant`（字面量）、`event_payload`（当前事件载荷）、
`self_field`（本实例字段）或 `role`（本机制的一个角色 Slot）。`role` 根可选地经
`relation = { type = <关系名> direction = outgoing | incoming }` 走一跳，然后以
`component = <组件名> field = <字段名>` 读实体 Component，或以 `field = <字段名>` 读机制字段。
多个目标时用 `reduce` 归约：`require_one`、`sum`、`count`、`min`、`max`。
`op` 支持 `add`、`sub`、`mul`、`div`、`min`、`max`。

**算术全程走定点**：存储精度两位小数，内部精度四位，四舍五入远离零。中间结果不经过浮点，
溢出、除零与非有限值一律拒绝而不是静默产生 NaN。目标字段的**声明类型说了算**——把小数表达式写进
整数字段会舍入到整数，不会把字段类型改掉。

**`add_field` 的计算形式提交的是增量，不是绝对值**。这不是优化：绝对值是对派发期 Snapshot 算的，
同一阶段只要有两个以上调用写同一字段（Capability 多发送者汇聚正是这个形状），
它们会读到同一个陈旧基数并互相覆盖。增量没有基数。

**`set_component_field` 的计算形式提交绝对值**，因为 Component 字段目前没有 `add` 形式，
不存在同阶段汇聚。将来若增加，必须按同样的理由改成增量。

加载期由 Runtime Compiler 把字段名解析为 Definition 专属的 32 位 Slot，并生成无字符串、无循环的冻结字节码；运行期内建 VM 只读取当前 Instance，按顺序生成 `WorldTransaction`，不直接修改权威世界。空阶段合法，可用于声明当前阶段暂时无操作。

`execution_policy` 可省略并使用上例默认值。`instruction_budget` 必须大于零，是决定执行是否失败的确定性预算。`wall_clock_warning_microseconds` 只控制非权威运行诊断，设为 `0` 可关闭警告；它不会中止算法、丢弃事务、记录权威 Fault 或改变生命周期。旧字段 `timeout_microseconds` 暂作为同义兼容入口保留，但不再具有 Timeout 语义。Declarative 阶段若在加载期已超过指令预算，会直接拒绝注册或编译。`failure_policy` 支持：

| 值 | 失败后的权威状态 |
| --- | --- |
| `isolate_instance` | 保持当前生命周期，但隔离该实例的后续 Algorithm 调度 |
| `pause_instance` | Active 实例转为 Paused；Created 实例转为 Failed；同时隔离 |
| `fail_instance` | 非终态实例转为 Failed；同时隔离 |

每次故障会在 Mechanism Instance 中记录 Fault Code、阶段、次数和 Tick。恢复必须通过事务清除 Fault；若实例处于 Paused，还需在同一事务中显式恢复为 Active。

若 Descriptor 声明 `destroy`，进入 Completed 或 Failed 的非隔离实例会执行 Destroy 阶段；Destroy 输出与实例删除在同一事务提交。仍被其他 Mechanism Role 引用的实例不会删除，定向到已删除实例的待处理 Algorithm Event 会被原子取消。

受控 Script 使用 Dillen 自有的确定性字节码，不嵌入宿主 Lua。示例：

```text
algorithm_descriptor = {
    name = dillen.demo.controlled_script
    version = 1
    backend = script
    entry_points = { tick }
    execution_policy = {
        instruction_budget = 64
        script_slice_instruction_budget = 8
        script_memory_limit_bytes = 4096
    }
    script = {
        state = {
            iteration = 0
        }
        tick = {
            add_state = { state = iteration value = 1 }
            add_field = { field = value value = 1 }
            jump_if_state_equals = {
                state = iteration
                value = 10
                target_instruction = 4
            }
            yield = yes
            halt = yes
        }
    }
}
```

Script 的控制层指令：`set_state`、`add_state`、`jump`、`jump_if_state_equals`、`yield`、`halt`，以及不带 `when` 的 `set_field` / `add_field` / `transition_lifecycle`。跳转目标是当前阶段的零基指令下标，也可等于阶段长度表示完成。

除此之外，Script 阶段可直接写 **Declarative 后端的任意通用事务指令**——`create_entity`、`set_component_field`（含计算形式）、`add_relation`、`remove_relation`、`spawn_mechanism`、`schedule_event`、`cancel_event`、`create_rng`、`advance_rng`、`invoke_capability`——以及带 `when` 条件（`field_equals` / `query_at_least` / `scheduled_event` / `capability_invoked` / `rng_modulo`）、`from_payload = yes` 或 `left` 读路径的 `set_field` / `add_field`。它们与 Declarative 用同一套加载期下降和运行期执行（`EmitBytecodeTransaction`），语义完全一致，只是嵌在 Script 的控制流里。

状态类型由初值固定；`script_memory_limit_bytes` 约束全部持久状态的确定性结构化占用。达到 `script_slice_instruction_budget` 或执行 `yield` 时，VM 在指令边界抢占，把状态与 Program Counter 通过同一 World Transaction 提交；二者进入 Save 和 Replay。内存越界会丢弃整次输出并按 Failure Policy 记录权威 Fault。

`native` 继续通过宿主显式注册的 Executor 执行。Declarative VM 与 Controlled Script VM 都在指令边界消费确定性预算；Native Executor 获得协作式 Budget Tracker。墙钟耗时只写入当次 `AlgorithmInvocationResult` 诊断报告，不进入 Authoritative World、Save、Replay Checksum 或 Failure Policy。Kernel 不会不安全地强杀任意 C++ 回调；真正的进程级卡死保护必须由非权威 Host Watchdog 提供。

## 3.5 角色绑定

角色槽由 `.dmechanism` 的 `roles` 声明，由 `.ddefinition` 或 `.dspawn` 的 `roles` 填写。
两处语法相同，区别只有一个：**目标可以是什么**。

```text
# .ddefinition —— 只能指向 Entity
roles = {
    capital = { entity = { entity_type = dillen.demo05.country  definition = dillen.demo05.alvara } }
}

# .dspawn —— 还可以指向 Mechanism Instance
roles = {
    treasury = {
        mechanism_instance = {
            mechanism   = dillen.demo05.national_budget
            definition  = dillen.demo05.alvara_budget
            ordinal     = 0
        }
    }
}
```

Definition 是在任何实例存在之前写的，所以它只能命名 Entity —— Entity 的稳定 ID 由
`(entity_type, definition)` 直接导出。Spawn 是实例被创建的地方，实例 ID 由
`(mechanism, definition, ordinal)` 确定性导出，所以这里才是命名 Mechanism Instance
第一个有意义的位置。`ordinal` 可省略，默认 0，也就是 `count = 1` 的 Spawn 唯一产生的那个实例。

一个槽可以写多个目标（受 `maximum_count` 约束），`entity` 与 `mechanism_instance` 可以混写，
但必须与 Schema 声明的 `reference_kind` 一致，否则注册期拒绝。

`reference_kind = mechanism_instance` 的槽上，Schema 的 `minimum_count` 由
**Spawn 注册**强制，而不是 Definition 注册：Definition 层根本无法满足它，在那里要求它
只会让这一类 Schema 无法注册。约束没有放松，只是移到了唯一能满足它的地方。

绑定到不存在的实例不会被静默吞掉：读路径在运行期第一次求值时就报
`read path target Mechanism field is missing` 并按 Failure Policy 记录 Fault。

本节描述机制角色的装配期绑定。调用 Context 时显式传入角色或值参数并不重写机制实例的角色绑定，参见[声明式装配](Project-Dillen/docs/DECLARATIVE_ASSEMBLY.md)。

## 3.6 批量表格：`entity_table` 与 `relation_table`

一个生成的世界是成千上万个同形状、且只会被整体重新生成的 Entity 与 Relation。
把它写成一文件一对象不是品味问题：Source Lock 会为每个文件留一条目，
每条目都被哈希进 Ruleset Fingerprint，Package 的 `content_digest` 要覆盖每个文件。
参考世界地图是 14187 个 Entity 和 41693 个 Relation——一文件一对象即 55880 条 Source Lock 记录。

```text
# entities/**/*.dentitytable
entity_table = {
    entity_type = dillen.map.region
    name_prefix  = dillen.map.region_
    component = {
        type = dillen.map.geography
        schema_version = 1
        columns = { source_id }        # 列名，顺序即行内取值顺序
    }
    rows = {
        row = { 1  1 }                 # 第一个值是名字后缀，其余按 columns 顺序
        row = { 2  2 }
    }
}

# relations/definitions/**/*.drelationtable
relation_table = {
    relation = dillen.map.borders
    schema_version = 1
    name_prefix = dillen.map.border_
    source_entity_type = dillen.map.region
    target_entity_type = dillen.map.region
    source_prefix = dillen.map.region_
    target_prefix = dillen.map.region_
    rows = {
        row = { 1_2  1  2 }            # 名字后缀、源后缀、目标后缀
    }
}
```

表格**不引入任何新的内核概念**：它产出的 `entity_definition` 与 `relation_definition`
和单条形式产出的完全相同，注册、校验、冻结路径也完全相同。
它属于 **Content** 包，和它折叠的单条形式一样。

行写成 `row = { ... }` 而不是扁平的值流，是为了让**坏行有自己的 span**——
表格通常是生成的，而生成内容恰恰是错误最难读的内容。
行内值的个数必须等于 `1 + 全部 columns 之和`，否则报 `table_row_arity`。

**Ruleset 侧**：一个 Ruleset 默认只选它点名的定义（闭包裁剪）。
点名 55880 个只是把庞大文件从内容挪进 Ruleset，所以有整体选择形式：

```text
required_entity_definitions   = { all = yes }
required_relation_definitions = { all = yes }
```

它是 opt-in 的，且**受 Package Lock 约束**——"全部"指已锁定的 Package 声明的全部，
不是磁盘上的全部。需要裁剪时照旧逐条 `requirement = { ... }`。

**生成内容的行尾**：`.dentitytable` 与 `.drelationtable` 已在 `.gitattributes` 中钉为 `eol=lf`。
`content_digest` 是对原始字节的 SHA-256，而生成内容没人逐行审阅——
CRLF 检出在 Package 摘要失败之前完全不可见。

## 3.7 静态 Definition：组合与批量表格

静态 Definition 是 Schema 校验过的只读参考数据。单条形式写在 `.dstatic`：

```text
# static/definitions/**/*.dstatic
static_definition = {
    name = dillen.test.region_special
    type = dillen.test.region       # 必须有同名 .ddefschema
    schema_version = 1
    extends = dillen.test.region_base   # 可选
    abstract = no                       # 可选，默认 no

    fields = {
        label = "Special region"
        metadata = { object = { priority = 9 } }
    }
}
```

### 组合语义：整字段替换，仅此一种

`extends` 指向**同一 `type`、同一 `schema_version`** 的另一条 Definition，构成一条任意深度的链。
合并规则只有一条：**子条声明的字段整条替换基条的同名字段**。

- 列表被整条替换，不追加、不按元素合并；
- 对象被整条替换，不按 key 合并——子条重新声明 `metadata`，基条 `metadata` 里的其他 key 一并消失；
- 子条未声明的字段原样继承。

之所以不提供深合并：深合并会让"这条 Definition 到底是什么"只能靠回放覆盖栈回答，
而且**浅规则以后可以长出显式合并算子，深规则无法在不破坏既有内容的前提下收紧**。

`abstract = yes` 的条目是模板：它**不做必填字段校验**（模板本就不是一个可用对象），
且**永远不会成为 Definition**——任何 Ruleset 选不到它，任何闭包到不了它，任何 Frozen Catalog 里没有它。

组合在**全部源文件读完之后**一次性求解，因此 `extends` 可以指向任意文件里的基条，
结果与文件顺序无关。循环、缺失基条、`type` 或 `schema_version` 不一致都在加载期报错。
展平发生在加载期：结果 Definition 自带合并后的值，`extends` **不留下任何运行期引用，也不产生闭包边**。

### 批量表格 `static_definition_table`

```text
# static/definitions/**/*.dstatictable
static_definition_table = {
    type = dillen.test.region
    schema_version = 1
    name_prefix = dillen.test.region_
    base = dillen.test.region_base       # 可选，每行都 extends 它

    columns = {
        column = { name = label }
        column = { name = weight }
        column = {
            name = terrain
            reference_type = dillen.test.terrain      # 该列是静态引用
            reference_prefix = dillen.test.terrain_   # 行内只写后缀
        }
        column = { name = tint  list_size = 3 }       # 定长列表列：吃掉 3 项
    }

    rows = {
        row = { alpha  "Alpha region"  3  plains  62 122 189 }
    }
}
```

行内值的个数必须等于 `1 + 各列宽度之和`（标量列宽 1，`list_size = N` 的列宽 N），否则报 `table_row_arity`。

**`list_size` 是定长的，写在表头而不是逐行推断**：行之所以能用位置表示，前提就是每行形状相同；
变长单元格会让行根本无法做 arity 校验，而且少写一个值会静默顶掉后面所有列。
`list_size = 0` 直接拒绝——想放一个值就别写 `list_size`。
`list_size` 可以和 `reference_type` 同时用，得到一列引用组成的列表。

**除此之外，行只能承载标量**：行内一项是裸 token，挂不住单条形式里的 `object` / `reference` 标签。
需要对象值时用 `base` 指向的 abstract Definition——**共享结构写在模板里，表格只写每行真正不同的部分**。

和 `entity_table` / `relation_table` 一样，表格**不引入任何新的内核概念**：
每行产出的 Definition 与单条形式完全相同，各自拥有独立的 `StaticDefinitionId`，
因此 **Ruleset 选择与闭包裁剪的粒度一点没变**——一万行的表格不会把一万条塞进只要三条的构建。

> 注意：静态 Definition 目前**没有** `required_static_definitions = { all = yes }` 这样的整体选择形式，
> 仍需逐条 `requirement = { type = ... name = ... }`。加上它会按类型整体拉取，
> 是对闭包裁剪粒度的真实削弱，属于单独决策，尚未做。

`.dstatictable` 已在 `.gitattributes` 中钉为 `eol=lf`，理由与其他批量形式相同。

Root Ruleset 可显式声明 `required_static_definitions = { all = yes }`。
Authoring 在 Package Lock 确定后展开被锁定包的全部具体静态 Definition，
再冻结最终 Ruleset；不会把其他已加载但未锁定包的内容选入。
Extension 仍需逐项声明，不能使用 `all` 绕过根规则的增项策略。
未声明 `all` 的既有显式选择与闭包裁剪保持不变。
已有原生文本可通过 `.dsource` 的 `definition` 接入同一系统，
见 [原生来源布局](Project-Dillen/NATIVE_SOURCE_LAYOUT.md) 的 Native static Definitions。

## 4. Mechanism Definition

```text
mechanism_definition = {
    name = dillen.demo.default_counter
    mechanism = dillen.demo.counter
    schema_version = 1
    algorithm = dillen.demo.counter_algorithm
    algorithm_version = 1
    provides_capabilities = { dillen.demo.market_pressure }
    fields = {
        value = 5
    }
}
```

Definition 在 Resolver 的 Resolve 阶段绑定已经冻结的 Schema 与 Algorithm；未知字段、错误类型、缺失必填字段和悬空 Algorithm 会被拒绝。可选的 `provides_capabilities` 列出该 Definition 的实例响应的 Capability Contract；每项可以是裸契约名（接受 Ruleset 锁定的任意版本），也可以是 `requirement = { name = <契约名> minimum_version = <正整数> maximum_version = <正整数（不含）> }` 声明可接受的版本范围。Runtime Compiler 在其范围内解析为一个具体契约版本并纳入依赖闭包，无兼容版本时拒绝。

## 5. Mechanism Spawn

```text
mechanism_spawn = {
    name = dillen.demo.initial_counter
    mechanism = dillen.demo.counter
    definition = dillen.demo.default_counter
    count = 2
    fields = {
        value = 9
    }
}
```

Spawn 在 Definition 冻结后解析，可覆盖 Definition 的标量初值，但必须继续满足 Schema。

## 6. Root Ruleset

```text
root_ruleset = {
    name = dillen.demo.root
    version = 1
    allow_additions = { mechanism_schema mechanism_definition mechanism_spawn algorithm }
    required_schemas = {
        dillen.demo.counter = 1
    }
    required_algorithms = {
        dillen.demo.counter_algorithm = 1
    }
    required_definitions = {
        requirement = {
            mechanism = dillen.demo.counter
            name = dillen.demo.default_counter
        }
    }
    required_spawns = {
        requirement = {
            mechanism = dillen.demo.counter
            definition = dillen.demo.default_counter
            name = dillen.demo.initial_counter
        }
    }
}
```

`allow_additions` 使用 `package`、`mechanism_schema`、`component_schema`、`relation_schema`、`mechanism_definition`、`entity_definition`、`relation_definition`、`mechanism_spawn`、`algorithm` 或 `capability`。

## 7. Extension Ruleset

```text
extension_ruleset = {
    name = dillen.demo.audit_extension
    version = 1
    priority = 20
    target_root = dillen.demo.root
    target_minimum_version = 1
    target_maximum_version = 2
    required_algorithms = {
        dillen.demo.audit_algorithm = 1
    }
}
```

只有 Launch Selection 明确选择的 Extension 会参与组合。目标 Root、版本区间、允许类别和契约冲突均由 `RulesetComposer` 验证。

## 8. 当前边界

- 已完成 Package、Capability、Component、Entity、Relation、Mechanism、Algorithm、Definition、Spawn 与 Ruleset 进入 Registry 和 Frozen Runtime Catalog 的纵向闭环。
- 已支持 Root / Extension 外部定义、显式选择、确定性组合和 Fingerprint。
- Definition 与 Spawn 的外部初值当前只支持标量；结构化 List / Object / Reference 初值尚未接入。
- 多 Package Source Layer、Package Lock、逐 Source Artifact 与 Source Map 摘要已进入 Frozen Catalog、Ruleset Fingerprint 和 Persistence Identity。
- Runtime Compiler 只冻结 Root / Extension 组合所选择的依赖闭包；未选择的 Schema、Algorithm、Definition、Spawn 及其无关依赖可以存在于已加载 Registry，但不会进入 Frozen Catalog 或初始权威世界。
- Declarative Algorithm 已完成 `外部程序 → Query/Condition/通用事务解析 → Slot/Stable ID 编译 → Frozen Bytecode → 内建 VM → WorldTransaction` 的可执行闭环；当前指令集刻意保持无循环。
- Destroy、确定性指令预算、单实例 Fault 隔离、三种失败策略和显式恢复已接入权威事务与 Query Snapshot；墙钟阈值只产生非权威诊断。
- 受控 Script 已完成 `外部语法 → Slot 编译 → 确定性 VM → 指令边界抢占 → 权威状态/Continuation 事务 → Save/Replay` 闭环，并与 Declarative 后端完全对齐：全部通用事务指令 + `when` 条件经同一套下降与运行期执行（`EmitBytecodeTransaction`），只是可嵌在 Script 的跳转/yield 控制流里。
- Capability 调用：消费者只写契约名（可加 `version` 精确请求、`target_role` 定向单个提供者）；加载期把版本区间解析为具体版本，运行期按稳定顺序投递给版本相符的提供者。跨机制交互不引用对方的 Mechanism Type 或 Instance ID。

## 9. 原生文档与共享 Query Binding

原生显式文本与 Dillen 作者文本共用语法前端。当前管线是：

```text
Native Source / Authoring Text / GUI Text
    → shared Lexer and CST
    → content-declared Source Layout or Authoring Binder
    → source-linked interaction structure or Authoring IR
```

`*.dsource` 声明路径、互动项、身份字段、角色和逻辑词；原生文档保留未知字段、重复字段、原始顺序、结构化值与逐节点 Span。结构异常文档退回 token 保存并排除互动绑定，不由部分结构创建 Runtime 对象。详见 [原生来源布局](Project-Dillen/NATIVE_SOURCE_LAYOUT.md)。

历史初始化新增声明式 `member`／`member_kind`，将标量赋值写入 Object 指定成员而不覆盖同级数据；可用 `provenance_component`／`provenance_field` 将来源、日期及缺失／未绑定状态写入普通 Object Component，随既有存档保存。关系默认严格解析，只有显式 `missing_target = report` 且声明来源字段时才允许记录缺失目标而不建伪实体。Root 的 `initial_entity_components` 按显式源包和 Entity 类型附着 Schema 默认值，不改共享 Entity 表或 Kernel。完整语法、冲突与初始化溯源边界见 [原生来源布局](Project-Dillen/NATIVE_SOURCE_LAYOUT.md)；2026-10-15 已通过本切片 9 项定向测试，包括真实原生世界启动与保存／重载字节一致性，不代表全部历史机制或全量回归已验收。

后续同日增量：静态生成 Entity 可用 `source_definition = yes` 直接保存其来源 Definition 引用；历史 `field` 可声明 Entity／Static Definition 身份解析，或通过 `set_member`／`erase_member` 对显式 Object 容器按源值键名初始化。均复用现有值、身份和事务系统；该批尚未接入嵌套实例。验收单列于工程 debug 备忘录 §4.44，不复用前一批 9/9 结论。

随后接入 `.dsource assembly`：显式历史字段选择一个文件，递归节点按主体、文件与层级序号派生身份。所有候选在冻结前登记为 `instantiate_initially = no`，只对截止日期最后选中的树提交创建／字段／关系事务；日期变化不改变 Catalog 身份。未选文件不形成世界实体。显式 `unavailable_source = report` 允许缺失或损坏源保留未装配记录并继续启动，必须写入选择主体的来源 Object，不能把未装配视为零部队。语法与边界见 [原生来源布局](Project-Dillen/NATIVE_SOURCE_LAYOUT.md)，该批结果见 debug §4.45。该批次不包含后续单位类型引用接线；来源是否齐全另见接入进度记录表。

2026-10-16 军事人物增量使用通用记录历史：`state.item_path`＋`identity_from_key` 从同一文件提取独立主体，`timeline_field` 显式指定日期包装块；`record_definition_type`／`record_definition_prefix` 使日期历史只取静态 Definition 覆盖顺序中的同一获胜记录。`unavailable_structure = report` 按声明排除整个损坏文件，不装配半份人物，不放松字段类型检查。原生内容明确分离部长／军事人物身份，按记录 `country` 归属、按日期保存 `rank`，不推导死亡或任职资格；OOB `leader` 复用类型化关系与缺引用来源记录。详细验收单列于 debug §4.46。

所有阶段共享 `dillen::source` 的文档身份、Span、SHA-256 摘要、诊断和 Source Map。`.dsource` 通过 `namespace` 明确登记命名空间，`choice_identity` 明确选项身份字段，`commit_predicate` 明确提交条件；Ruleset 以 `required_context_programs = { namespace::identity }` 选择定义，扩展策略对应 `context_program`。类型化入口通过 `ApplyContextProgram` 从冻结 Catalog 取得事务并重验资格后提交，文件路径不参与程序 ID。同命名空间重名报错，不能按扫描顺序覆盖。已出现的声明条件随程序冻结，`ContextPredicateId` 取父程序身份和布局中的条件字段名；`CheckContextProgram` 查询提交条件，`QueryContextPredicate` 按 ID 查询独立条件，不执行 Effect，也不把其结果当授权凭据。共享 Snapshot 求值入口保留 Source Map、类型/基数检查及预算；这不是 Event GUI 或新的 GUI 声明语法。延迟交互调用及语义级 Save/Replay 尚未完成。旧 `external`、`import_pipeline` 与 Mapping Profile 已删除。

共享 Query Binding 支持 Entity、Relation、Mechanism Instance、Static Definition 与无伪造 ID 的 World 根；`scopes` 可书写词法嵌套 Scope、多跳 Relation 遍历、Relation `source` / `target` 投影、命名/Current 上下文、Filter、Predicate、稳定排序去重与 `exactly_one` / `zero_or_one` / `many` 静态基数。输入主体与终端类型分离，终端既可落到 Entity、Mechanism 或 Static Definition 字段，也可用 `result = scope_value` 直接返回 Scope 的类型化值或引用；全部结果保留 `MechanismValue` 类型，并携带产生该值的 Scope Subject 作为稳定项身份。`missing = skip|empty|fault` 在有无 Scope 两条路径使用同一语义。Mechanism Panel 与 Map Mode 使用同一 Query 编译和求值入口。

普通 `query_value` 控件只接受 `exactly_one` / `zero_or_one`，并在编译期拒绝 `many`。集合使用 `query_list`，它只接受 `many`，按 Query 的稳定 iterator 生成行，并使用每项的 Scope Subject 作为稳定键；`empty_text` 和 `fault_text` 分别呈现空集合/缺失与 Fault/预算耗尽，绝不执行 `many -> first`：

```text
content = {
    panel = {
        query_list = {
            query = neighbours
            size = fill
            row_size = 20
            text = "Neighbour: "
            empty_text = "None"
            fault_text = "Unavailable"
        }
    }
}
```

纯 Dillen Demo 1.0 位于 `demo/dillen_demo_1_0`，展示两个独立机制包、真实包依赖、可替换 Root Ruleset，以及两个机制**仅通过 `dillen.demo1.market_pressure` Capability Contract**交互（互不引用对方类型）。

## 原生 Event 的结构化展示

### 有预算的整数范围与事务图装配

`{ integer_range = { begin = <Integer 表达式> end = <Integer 表达式> } }`
生成半开区间 `[begin,end)` 的 List，步长为 1。两端相等为空列表；反向、类型不符或预算不足拒绝，分配前计入预算。可交给既有 `root = collection`，仍使用稳定 `{key,value}` 项，不引入战斗专用循环。

Effect `sequence` 支持 `instantiate_graph = { nodes = { node = { entity_type = ... definition = ... ordinal = ... bind = first } } body = { ... } }`。节点使用既有 `instantiate_entity`，绑定名非空且唯一；先创建全部节点，再执行 `body`，以便声明内部引用和关系。最多 4096 个显式节点，绑定只在图块内可见，创建或初始化失败回滚整个事务。它不自动复制任意对象图，也不猜测关系或字段的业务含义。原生文件装配另见 [原生来源布局](Project-Dillen/NATIVE_SOURCE_LAYOUT.md) 的 `instantiate_assembly`。

### 持久化整数抽样

`sample_integer = { stream = <显式 RNG 流名> upper = <Integer 表达式> bind = <局部名> }`

这是 Effect 而非 Query 表达式，生成均匀的半开区间 `[0,upper)` Integer，供同一词法块后续语句通过 `scope_value` 读取。`upper` 必须是单值 Integer 且运行时大于零；流必须已由内容声明创建；绑定不能遮蔽已有上下文，也不能逃出所在块。上限为 1 仍消耗一次抽样。

使用既有确定性 RNG 与拒绝采样，和权重分支共用采样实现；不使用取模偏差、系统时间或另一个随机状态。每次候选抽样计入执行预算，流的 draw count 耗尽、预算不足或后续事务失败均不提交随机进度。存档保存既有 seed/draw count；同样的世界、流与命令在重载后继续一致，不增加存档格式。声明 `read_own_writes = yes` 的 Algorithm 与交互事务可使用本事务刚写入的上限；普通 Algorithm 保留既有快照语义。

原生世界的 `country/native/initialization/random.txt` 在新世界初始化时通过声明创建 `dillen.events.effects`（seed = 0，可在声明中替换）。重载不重新播种；分兵概率、命中、伤害等业务规则不属于此能力。

### 展示通路

Event 的 id、Trigger、主体 Effect、选项及展示元数据使用同一个 CST 与声明式布局。`NativeInteraction::choices` 保留有序选项、显式身份与每个原始字段；未知条件/Effect 不会被丢弃，也不因此获得执行许可。通用 Event 布局已声明 `immediate` / `effect` 主体块和独立 `option_id` 身份字段。

通用 `invoke_context` 可在暂存事务内同步调用已冻结 Context Program：显式目标、动态 String 身份、入口及类型化角色，调用时重验资格，前后读取本事务新值，共享预算／RNG／原子回滚；Algorithm 须声明 `read_own_writes = yes`。它不同于生成待选调用的 `call_context`，也不会替 AI 选择事件选项。完整语法和严格边界见 [上下文调用契约](Project-Dillen/docs/round11/context-invocation.md)。

可选 `dillen::interaction_adapter` 的 `NativeInteractionPanel` 将这些数据接到已有 GUI 解释器：`Open` 持有共享原文并绑定显式主体/角色，`Refresh` 检查冻结程序来源及当前资格，`ResolveWidgets` 生成可点击的列表行，`BuildTextCommands` 使用相同列表状态生成随行滚动并裁剪的文字，`Submit` 经现有 GUI action bridge 调用冻结 ID 事务入口。GUI 绑定的窗口、列表、动作及数据前缀由调用方指定，不从游戏字段名推断；数据键大小写遵循源布局声明。主体 Effect 先于选择 Effect，失败整笔回滚并保留诊断；展示资格不替代提交重验。缺失身份、未绑定语义、过期/其他面板点击或文本摘要与冻结来源不符时只允许预览。

`Dillen-Game/presentation/events` 是独立 Presentation Package，声明文本、本地化回调、图片和选项控件；图片须由显式 `.gfx` 资源声明提供，缺失资源产生诊断而非推断路径。同时显式挂载 `Dillen-Game/presentation/fonts`，提供控件声明的 `Arial14chi` 与既有字体回调。文本绘制支持自动折行、长词/UTF-8 分行、CRLF、空行、行距及裁剪。适配器和 GUI 包不进入 Standalone 的权威依赖闭包，也不在权威包图声明 Presentation 依赖。详细字段投影与调用边界见 [原生来源布局](Project-Dillen/NATIVE_SOURCE_LAYOUT.md)；这不表示所有游戏操作符已绑定，也不包含事件派发/语义级重放。
