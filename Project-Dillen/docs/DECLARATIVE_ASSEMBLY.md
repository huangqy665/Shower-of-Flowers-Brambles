# 声明式会话、输入与展示接线

日期：2026-12-03。对应盘点：`DSL_ASSEMBLY_GAP_AUDIT.md` 的 C1～C4、B1～B3 通用接口部分。

本文件说明实际已实现的语法与接口；不是完整游戏装配完成报告。下面的 `tools`、`sample` 是用法示例，不是引擎认识的游戏身份。业务计算仍由 Query／Trigger／Effect 承担。

## 1. 会话声明

`DeclaredSession` 读取一个 `.dsession`，经过现有共享语言前端，再由 Connector 绑定成 `StandaloneSessionConfig`，没有增加词法器或游戏应用层。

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

- `Prepare`：准备并持有可共享结果，此时还没有日期世界。
- `Select(date)`：复用准备结果，装配该日期世界；有时钟声明时必须提供日期。失败保留旧会话，不把半成品替换进去。
- `Begin`：完成预览暂停点后的初始化；不重复创建该世界。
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

通过现有 CSV Catalog 的查询回调取得文本；不另读 CSV、不修改原文。只接受数值精度、截断／就近显示、前后缀及 `$TOKEN$` 替换。**不接受 scale、manpower_base_format 等数值业务换算**；单位转换和公式在上游 Query 中完成。缺值不补零；缺词条保留 missing，未绑定 token 保留原文并标记不可用。大整数不先转 double，避免身份／精确读数丢失。

原生 `PieChartType`／`LineChartType` 是 GFX 资源，由 `iconType.spriteType` 引用，不新增政治／战争专用控件。图表 `valueSource` 指向既有列表：

- 饼图行：`value`（非负）、`color`（AABBGGRR 整数）；饼图资源 `size` 是半径。
- 线图行：`x/y`（已由内容归一化至 0～1，x 递增）、`color`；沿用资源 size、linewidth、outline、allwaystransparent。
- 仅生成通用绘制几何，保留 GUI 父级布局、裁剪、透明度与顺序。每图最多 4096 行、16384 四边形，尺寸／预算或输入不合法时明确报告，不伪造统计数据。

## 6. 迁移与验收边界

这些能力使旧装配层的参数拼 IR、结构列表构造、宿主动作分支、政治图表私绘等不再是必需接口；但**并未自动将旧业务 C++ 翻译成专语**。旧 `status_readouts` 中的人力计算、外交及生产组合命令、国旗／图片／标签策略和交互目录仍应在下一步逐项改写或挂接现有声明。不能把本文件的新绑定形式直接当作旧资产已全部消费。

没有恢复 `apps`，没有修改 GUI／GFX／本地化及 OpenHOI3／逆向目录。下一阶段才以正式 Dillen 内容复用这些通路，恢复同一正式游戏窗口；本轮接口回归和 GPU smoke 不等同于真实国家、完整菜单或完整玩法验收。
