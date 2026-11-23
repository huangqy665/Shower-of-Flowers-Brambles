# 同步 Context Program 调用

已获用户批准的通用能力，不是 AI 专用 opcode；使用同一 Authoring Parser、Semantic IR 和冻结 Catalog。

```text
invoke_context = {
    target = selected_subject
    namespace = declared.commands
    identity = { field = { source = component component = declared.state name = command } }
    entry = selected_entry
    roles = {
        actor = { scope_value = caller }
        targets = { list = { item = { scope_value = destination } } }
    }
}
```

- `target` 可省略，使用当前 Effect 主体；指定时引用已声明具名 Scope。主体类型和实际存在性由被调用程序的已解析主体契约重验。
- `namespace` 是显式、非限定字符串；`identity` 是恰好一个非空、非限定 String 表达式。拼接后的程序必须已在冻结闭包中，不能据文本任意加载代码。动态身份不自动扩展冻结闭包，仍需规则集显式 require 程序或命名空间。
- `entry` 可省略，表示真正的默认入口；不是“第一个选项”。显式入口必须存在，不推断玩家或 AI 选项。
- `roles` 的值是类型化 Reference 或 Reference List 表达式。只传明确给出的角色，不自动继承 FROM、THIS、world 或父程序主体。缺失、数量、引用类型和悬空引用按被调用契约检查，未知角色拒绝。
- 调用先发布暂存写入，再重验所选入口的完整 precondition；因此前一条 Effect 的写入对被调用条件可见，被调用 Effect 的写入也对后续调用者可见。
- 被调用资格检查失败保留该条件报告的Source Map，不用外层调用位置覆盖实际故障来源；调用身份仍包含在诊断消息中。
- 所有嵌套调用共享同一执行预算、暂存世界和 RNG。失败撤销整笔外层事务，不留下前置字段修改、随机流推进或策略处理标记；成功结果只应用一次。
- 嵌套调用深度最多32；未知程序、入口、非法角色及预算耗尽均失败。Algorithm 使用该能力时须声明 `read_own_writes = yes`；非暂存执行拒绝调用。该通路不授予额外权限，不跳过领域入口门禁。
- `call_context` 仍是异步/待选调用；`context_condition` 仍是只读条件查询。三者不能互相冒充。`.dsource` 操作符复用会同时改名调用目标和角色表达式中的局部 Scope。

相关既有回归：`semantic_query_scope_probe`验证前后读写、命令不重复、入口、缺失/未知/悬空角色、资格故障来源、嵌套RNG创建／推进只应用一次及后继失败整笔回滚、递归和预算；`native_semantic_binding_probe`验证复用后的Scope卫生性。真实世界随机流和保存续跑在`native_ai_policy_window_check`验收，结果以根游戏开发概览为准。
