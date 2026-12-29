# 声明式会话、输入与展示接线

最初记录于 2026-12-03，对应[专语职责盘点](DSL_ASSEMBLY_GAP_AUDIT.md)的 C1～C4、B1～B3。2026-12-30 核对正式入口：[会话](../../Dillen-Game/assembly/game.dsession) · [桌面声明](../../Dillen-Game/assembly/session/desktop_view.dasset) · [接入与验收](../../Project-Dillen游戏原生内容接入进度记录表.md)。

本文件说明实际已实现的语法与接口；不是完整游戏装配完成报告。下面的 `tools`、`sample` 是用法示例，不是引擎认识的游戏身份。业务计算仍由 Query／Trigger／Effect 承担。

正式入口的 [`openings`](../../Dillen-Game/assembly/game.dsession#L7) 从定义表的日期字段枚举开局。初始化层准备各日期的世界；桌面在 `required` 模式下只选择已准备的开局。独立探针使用 `auto` 构造检查点，不代表正式会话在选国时编译内容。

[决议目录](../../Dillen-Game/assembly/interactions/decisions.dasset#L11) 成对声明 `inspection_list` 和 `inspection_open`。预览绑定当前目录中的条目身份，不按标题重找；失去可见性时关闭。能预览不等于能执行，提交时还要重新检查资格。

## 1. 会话声明

`DeclaredSession` 通过统一前端读取 `.dsession`，Connector 校验会话声明，[初始化层](../src/Initialization_Layer/session_declaration_loader.cpp)再生成 `StandaloneSessionConfig`。没有独立游戏装配宿主。以下以夹具示范可用字段，不表示正式会话也启用同一组开关。

```text
session = {
    root = { name = sample.native_state.root version = 1 }
    source = { name = content path = native_state_session priority = 0 }
    require_native_binding = yes
    clock = {
        entity_type = sample.native_state.actor
        entity = sample.native_state.first
        component = sample.clock
        version = 1
        calendar = profile
        origin_units = epoch
        origin_tick = started_at
        initialized = ready
        units_per_day = day_units
        units_per_tick = step_units
        month_lengths = periods
    }
}
```

这是 `tests/fixtures/declared_clock_session.dsession` 的形式。`path` 相对声明文件；可重复声明 `source`、`extension`，源层支持 `virtual_prefix`、重复 `include`／`replace`。`preview_until` 指定既有初始化程序的暂停点。时钟所有身份和字段名必须明写，不默认国家、世界单例或小时制。`retain_all_sources`、`retain_events` 默认关闭，分别保留运行期交互来源、采用 DispatchOnly 事件策略；需要完整保留时显式开启。

生命周期复用现有设施：

- `Prepare`：准备并持有跨日期可复用的内容。未指定 `preview_until` 且 `require_native_binding`、`retain_all_sources`、`retain_events` 都为假时可使用持久化初始化产物，实际策略由 `DILLEN_INITIALIZATION_MODE` 决定。
- `Select(date)`：按日期恢复或构建对应世界。有时钟声明时调用方必须给出日期；正式桌面的初始日期从 `desktop_view` 读取，CLI 应显式传 `--date`。世界尚未开始且日期不变时可复用，失败不会替换原会话。
- `Begin`：如有预览暂停点则完成剩余初始化，成功后释放暂存。正式会话未设暂停点，不重复建世界。`--initialize-only` 不调用 `Begin`，遇到未完成的预览返回错误。
- `Advance`：按已声明时钟推进；客户端暂停不改变权威时间规则。
- `Save/Load`：复用现有持久化；未完成初始化不能保存／载入，跨不相容 Catalog 存档拒绝，成功读档后暂停。
- `ReturnToSelection`：释放日期世界，保留准备结果。

同一 CLI 宿主支持 `--session <文件> --date <年月日> --no-prompt`；不能与旧 `--root/--source/--content-root/--extension` 混用。旧命令行方式仍保留。GUI 桥 `GuiSessionOperations` 提供 select、begin、return、pause、advance、save、load；存储位置通过通用回调取得，不在引擎内固定游戏存档目录。日期、暂停值、步数、存档槽可用 `date_source` 等从本地数据读取；`success_target/success_value` 仅在操作成功后设置本地界面阶段。

显式 `*_source` 必须存在且可用，不能缺失后回退到字面参数或无日期选择。暂停来源接受 Boolean，步数接受 Integer，日期／存档槽接受 String；文字形式仍按各操作严格解析。错误类型、空日期或 `.available=false` 在改变会话／访问存档前拒绝。

## 2. 一次冻结、多次调用的值参数

原生 `.dsource` 的 `interaction` 可重复声明：

```text
context_input = { name = amount kind = integer }
context_input = { name = design kind = list }
```

支持 Integer、Decimal、Boolean、String、Reference、Object、List；参数必须提供，不能有重复或额外名字。当前原生交互布局声明名字与类型，业务范围、结构成员约束在 Trigger 中表达。IR 使用既有字段 Schema 校验；Query 的 `context_input` 还可使用既有 `minimum_number`、`maximum_number`、集合长度和引用类型约束。

表达式用 `{ input = amount }` 读取参数。它是一个参数读取节点，不会复制／特化程序体；`SemanticEffectArguments.inputs` 是本次调用帧。预检与正式效果使用同一份帧，事务回滚、预算、来源诊断不变。通过公共 `PrepareContextCall` 排队时参数进入已有待选载荷，并随存档保存；没有输入的旧载荷仍接受。

并行 Effect 的投机执行显式携带同一只读输入帧，不能在分派工作时丢失参数。声明了元素类型的 List 在遍历校验前按长度消耗预算；参数验证失败不进入事务提交。

边界：现有内部 `invoke_context`／`call_context` 不会自动继承外层输入。需要参数的内部调用必须先有明确映射，未提供就拒绝；不能因为主体相同而暗传参数。本次打通的是外部值输入和共享效果模板中的读取，不声称新增了所有内部跨程序参数映射语法。

## 3. Query、结构化列表与草案预览

`gui_query_binding` 在原有 `queries` 中声明类型与计算，`content` 只描述输入来源和输出投影。例如：

```text
presentation_asset = {
    name = tools.preview
    kind = gui_query_binding
    properties = { subject_role = selected }
    queries = {
        query = {
            name = preview.rows subject = entity result = expression cardinality = exactly_one
            context_input = { name = draft kind = list }
            expression = { input = draft }
        }
    }
    content = {
        input = { query = preview.rows name = draft list = design }
        projection = {
            query = preview.rows rows = list row_key = id
            field = { name = amount path = amount }
        }
    }
}
```

这里演示原样发布草案；报价、分配、比例等实际计算必须改写 `expression`，不能在发布器内补公式。`input` 二选一 `data`（标量）或 `list`（本地草案行字段）；显式调用帧与声明来源不能重复提供同名参数。列表转换和投影均在追加前消耗预算，不以无限复制换便利。

- `rows=list` 要求查询返回一份 List；每项的 `row_key` 必须是唯一正 Integer 或非零 Reference。不会自动把数组下标或显示名称当身份。
- `rows=results` 沿用 Scope 成员身份，可显式改用 `row_key`。`field.path` 支持 `details/amount` 等嵌套 Object 访问。
- 单值 Object 可把字段发布为 `query_name.field_name`。原始类型化结果同时保留，Reference 传回命令时不是显示字符串。
- 集合行重排不改 ID；重复身份、缺投影字段或预算耗尽不会发布半份集合。状态仍区分 missing／empty／fault／budget_exceeded。
- Query 的 `context_role` 声明引用约束；`content.role={name=... source=...}` 可把它映射到调用环境中的别名。`subject=world` 的查询无需伪造实体或提供外部主体；可从全局 Scope 与草案筛选得到主体引用。
- 发布结果绑定当前 Catalog、快照 publication、地址、tick 和 revision；提交时拒绝陈旧发布。换会话必须重新 Bind／Publish，不保存旧世界地址；同 revision 的存档重载也须重新发布。
- 上述过期门禁也适用于通过 `data`／`list` 直接读取发布键的命令，不能换一个绑定入口绕过；独立本地草案不等于已发布的世界快照，提交仍由权威前置条件重验。标记不可用的数据不能作为有效输入提交。

## 4. 声明式动作路由

`GuiCommandRouter` 消费 `gui_action_binding`，不会按业务动作名分支：

```text
presentation_asset = {
    name = tools.actions kind = gui_action_binding
    content = {
        action = {
            name = confirm phase = click program = tools::set_amount
            subject_query = selection.target
            input = { name = amount data = draft.amount }
        }
        action = {
            name = pause phase = click host = pause
            parameter = { name = paused value = toggle }
        }
    }
}
```

每项必须选择一个 `program`、`local` 或 `host`。本地动作复用 `GuiDeclarativeDataStore`，不改权威世界；host 动作复用上一节宿主操作；program 执行已冻结 Context Entry 并重验其前置条件。

- 主体可来自调用环境 `subject=selected`，或来自类型化 `subject_query`；后者可配 `subject_field`、`subject_row=item`。
- `role={name=recipient source=selected}` 或 `role={name=recipient query=targets field=reference row=item}`。引用种类、类型与目标有效性仍由权威执行器校验。
- `input` 从 `data`、`list` 或 `query` 三者之一读取；Query 输入可指定 `field` 与 `row=item`。
- 行动作必须声明 `list`，事件需携带相同列表名及稳定行 ID。UI 位置不是实体身份。
- `phase` 显式选择 click、press、release、drag_start、drag、drag_end、hover_enter、hover_leave；内容可令 drag 仅更改草案、drag_end 才提交。
- 可指定 `entry` 及额外预检 `predicate`；不能以预检代替程序提交时的检查。错误输入或失效行不会改世界。

## 5. 通用文本与原生图表

`GuiTextPublisher` 消费 `gui_text_binding`：

```text
content = {
    format = { name = display.amount source = preview.amount precision = 2 rounding = nearest }
    text = { name = display.tooltip key = EXISTING_CSV_KEY
        token = { name = NUM source = display.amount }
    }
}
```

通过现有 CSV Catalog 的查询回调取得文本；不另读 CSV、不修改原文。接受数值精度、截断／就近显示、前后缀及 `$TOKEN$` 替换。2026-12-04 增加显式 `divisor`／`divisor_source`，让整数存储单位在最后显示时换算，避免提前经过 Decimal 导致精度丢失；不认识 manpower 等业务名称，也不改变权威数值。游戏公式仍由 Query 提供。缺值不补零；缺词条保留 missing，默认未绑定 token 保留原文并标记不可用。默认大整数不先转 double，避免身份／精确读数丢失。

原生 `PieChartType`／`LineChartType` 是 GFX 资源，由 `iconType.spriteType` 引用，不新增政治／战争专用控件。图表 `valueSource` 指向既有列表：

- 饼图行：`value`（非负）、`color`（AABBGGRR 整数）；饼图资源 `size` 是半径。
- 线图行：`x/y`（已由内容归一化至 0～1，x 递增）、`color`；沿用资源 size、linewidth、outline、allwaystransparent。
- 仅生成通用绘制几何，保留 GUI 父级布局、裁剪、透明度与顺序。每图最多 4096 行、16384 四边形，尺寸／预算或输入不合法时明确报告，不伪造统计数据。

## 6. 迁移与验收边界

本节保留 2026-12-03 接口批次的边界。2026-12-04 的正式内容迁移入口为 `Dillen-Game/assembly/game.dsession`；各领域的迁移清单及本轮测试结果另见[装配说明](../../Dillen-Game/assembly/README.md)和接入进度记录表，不沿用本节的旧验收数字。

这些能力使旧装配层的参数拼 IR、结构列表构造、宿主动作分支、政治图表私绘等不再是必需接口；但**并未自动将旧业务 C++ 翻译成专语**。旧 `status_readouts` 中的人力计算、外交及生产组合命令、国旗／图片／标签策略和交互目录仍应在下一步逐项改写或挂接现有声明。不能把本文件的新绑定形式直接当作旧资产已全部消费。

没有恢复 `apps`，没有修改 GUI／GFX／本地化及 OpenHOI3／逆向目录。下一阶段才以正式 Dillen 内容复用这些通路，恢复同一正式游戏窗口；本轮接口回归和 GPU smoke 不等同于真实国家、完整菜单或完整玩法验收。

## 7. 正式内容迁移使用的通用约束

- Query 的 `subject_type` 只用于 `subject=entity`，编译时检查 Catalog、求值时检查实际实体。没有 Scope 链的标量 expression 沿用原有 `subject` 上下文；一旦声明 Scope 链，链中的具名上下文必须显式命名，`subject_type` 不为它创建别名。
- 多个 Query 的 `input.data`／`input.list` 引用同批 Query 输出时，按依赖图读取原始类型化值，而不是把 Reference 或 Object 绕经显示字符串。环路拒绝，整批共享预算；没有输入的前提不等于一个成功的空值。
- `gui_subject_binding` 以 `subject={name=... query=... field=... row_source=...}` 从真实 Query 引用建立主体，或以多个 `candidate` 声明 Missing／Empty 时的回退顺序；`source` 只能引用另一已声明主体。主体与 Query 在同一依赖图中求值，Fault／预算错误不能回退；命令读取 `Subjects()`，已声明但缺失的主体不能用外部同名值冒充。
- `projection.field.definition_source` 支持 `virtual_path`、`source_name`、`line`、`column`，`path` 必须指向真实 Static Definition 引用。调用方传入同一会话静态注册表；缺注册表或无效引用不能伪造出处。原文排序可以用这些字段，不依靠哈希 ID 排序冒充源顺序。
- 整数加减乘、min/max 和整数 sum 保持 int64 精度并检查溢出；除法等仍遵从现有 Decimal 语义。`calendar_decode` 解码声明的绝对单位及月长；不是新加某款游戏日历。
- `gui_list_binding` 负责稳定 ID 合并、树形展开、过滤和排序；列表转换不改变权威数据。内容选择的列名／方向也须由显式来源提供，不能在 C++ 识别统计页号。
- `gui_resource_binding` 按声明候选顺序解析资源。`exact_frames`／`min_frames` 校验 sprite 元数据，`source_leaf=yes` 限制外部名称为安全文件基名，`kind=position` 要求实际 GUI 名称及有限坐标。简单字符串解析器不能冒充已取得帧数／位置；缺资源公开 unavailable，不画替代图案。
- `gui_text_binding` 继续调用既有本地化目录。`notation=general` 的 precision 是有效数字，固定小数和罗马数字也是通用显示选择；实际单位换算、百分比及游戏公式写在 Query。按稳定父行关联的 join 可汇总稀疏文本，避免将几百个固定效果列塞进 C++。
- general 默认仍完整显示 Integer；需要将整数也按有效位格式化时必须声明 `integer_mode=precision`。`divisor` 与 `divisor_source` 互斥、须有限且非零，不用于罗马数字。`fallback_source`、`key_echo_missing`、`token_mode=first`、`no_token_source` 显式保留原界面的翻译回退和首项替换；错误类型与上游 Fault 不被回退吞掉。join 的 `part.optional=yes` 只跳过 Missing／Empty／空串，不忽略 Fault。
- 动作 `sequence={step=...}` 按声明顺序执行，循环或超出 256 步的组合拒绝，失败后不执行后续步。**客户端序列不是多事务原子提交**；必须原子的世界改动应合并进同一 Context Effect。`host=refresh` 等宿主回调需先完成声明发布，再执行读取它的下一步。
- `condition`、`source_widget`、`event_source` 只约束客户端入口，不替代权威资格重验。成功清理、最终拖动值和草案失效规则由内容动作组合表达。Query 在世界写入／重载之后必须重新发布。
- `source_widget_source` 与字面 `source_widget` 互斥；它要求绑定列表，以唯一稳定行 ID 读取非空 String 后匹配实际控件名。重复／缺失行、错型或错误控件拒绝，不使用显示索引或全局键回退。
- `requires_current=yes` 可让本地／宿主／序列入口也要求当前 Runtime、Catalog 和 Query 发布；附加 `context_subject` 必须是可用的声明主体。外部同名主体只能相同，不能替换缺失的声明主体。它不替代最终权威程序的条件检查。
- `gui_invalidation_binding` 的 `world_changed` 在世界发布失效时执行声明的 reset／erase；`context_changed` 只在主体、Catalog、回滚／重载边界清状态，正常向前 tick 保留。相同 stamp 但不同 snapshot 且 publication 未前进也视作重载。主体求值、重置、依赖本地值的 Query 按依赖图排序；空 List 重置不是空 String。
- `preview_asset` 在独立写时复制世界执行同一冻结程序并发布预演 Query；不按滑块或型号参数生成新 IR，不提交正式世界，也不能将预演结果用于绕开正式提交重验。
- `gui_console_binding` 把已经由控制台分词的参数按声明类型写入本地状态并派发同一动作。错误类型／数量在派发前拒绝；`output_source` 只读取已有发布值，不另造游戏检查器。
- `gui_condition_groups` 通过明确的 `source`、`subject_source` 使用原有条件组解析器；已知组但主体缺失为 false，未知表达式返回未处理以交回原条件系统。不推断事件主体等于玩家主体。
- 通用存档操作可声明 `confirm_target`／`confirm_path_target`，宿主提供槽位存在性查询；确认必须匹配当前路径。存档写入仍由通用存储回调负责，不在引擎中写死游戏文件名。
- `gui_binary_table` 按内容声明的定长记录、u32le 字段偏移和计数组读取二进制展示数据；绑定检查 SHA-256、文件／组／行预算和截断，发布只读取 `group_source` 选中的一组。回调必须在分配前执行文件上限检查。它不解析另一套文本语言，不认识地理连接类型；这些数值的含义仍由内容 Query 决定。
- 本地 `toggle_list_item`／`upsert_list_item` 以稳定行 ID 或声明的 `match_field` 操作真实列表；重复身份、无效行及错型在改动前失败，不按显示索引冒充对象。嵌套树、pivot 及动态列排序仍由同一通用列表发布器处理。

`gui_source` 中的 `guiData` 与布局共用已经验过摘要的文档和加载顺序。目录装载时验证初值，失败保留旧目录；`GuiAssetCatalog::CreateDataStore()` 生成独立的本地状态。宿主无需按面板列文件、重读源码或补默认值。

绑定已有 ListBox 时，`widgetBinding = { name = … template = … }` 可指定原文里独立定义的行窗口，不必新造列表或抄写行坐标。行内的 `item.*` 条件和父窗口条件沿用同一套条件求值。行与打开后的交互面板从同一绑定取得标题、说明和本地化回调；列表身份不依赖翻译后的文字。

`kind = localisation_csv` 在一个会话中唯一。`LocalisationCsvCatalog::LoadDeclared(assets, contentBase, message)` 从声明取得 `directory`、`load_order`、`exclusions` 和从 1 起算的 `text_column_one_based`；路径从显式内容根解析，不以进程工作目录猜游戏名。每份 CSV 使用顺序表里的编码，重复键沿用原有确定性覆盖规则，查到的文本保留文件、行与字节位置。GUI 可以共享同一目录，不必为每个面板加载一遍。

这些声明适配器不拥有操作系统窗口。实际窗口阶段应复用它们和原 GUI/GFX，提供输入、资源元数据、文件读写、刷新、镜头及绘制回调；不能借宿主回调重新编写已迁出的国家选择、价格、外交或统计规则。

## 桌面入口

启用 GL 后，同一正式宿主增加 `--window --session <file>`。会话须声明唯一 `kind=desktop_view`：`content_root` 相对会话文件，`save_directory` 相对内容根；`initial_date` 选择初始预览，`startup_action` 初始化界面值，不隐含开始游戏。场景按 `window={name when}` 的声明顺序绘制，`group={when asset …}` 限制需要发布的查询；地图拾取与键盘快捷键按声明的 `pick`、`key` 路由。桌面服务只消费 GUI 数据、调度通用宿主动作并呈现已发布的世界，不在平台输入回调中访问正在初始化或变更的权威世界。

`tick_enabled_when` 和 `tick_interval_source` 必须成对给出。播放仅在会话已开始、未暂停且条件为真时推进；窗口绘制帧数不决定模拟步数。后台任务独占会话，主线程只读取上次完整发布的数据，保存／重载与其他命令串行。

若展示发布失败，窗口保留上一次完整的界面与地图，不允许从旧帧提交世界命令或自动走时。可用 `status_target` 显示原因，并将原生确认控件的动作声明为 `refresh_retry_action` 以重新读取；重读不重放已经提交的命令。
