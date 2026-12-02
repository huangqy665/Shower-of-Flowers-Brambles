# 开局外交证据隔离样本

这是测试输入，不是历史资料。不要将本目录挂载为正式内容。

1. 在隔离的游戏根目录共用正式内容，单独复制 `Dillen-Game/history`、`Dillen-Game/diplomacy/native` 及其包清单。
2. 将 `opening_evidence.txt` 放入副本的 `history/diplomacy`，将 `positive_relation.dstatic` 放入副本的 `diplomacy/native/static/definitions`，更新这两个副本的包摘要。后者等价于本目录 `relation.txt` 的静态投影，只用于验证已有关系正证；不开放正式历史白名单。
3. 用正式游戏执行 `--repo-root <隔离根> --history-check <本目录/samples.tsv的绝对路径> --date 1936.1.1 --player CHI`。同方向的显式 0 单独保留；反向和其他书签不串值；绝对小时 0 与已知无日期不同。
4. 将 `conflicting.txt` 的记录追加至副本的 `opening_evidence.txt` 并更新历史包摘要。选 1936.1.3：同一方向、同一书签同时有上次战争日期和已知无日期，必须整笔拒绝，不得进入 WORLD_READY。
5. 另追加 `future_war.txt` 并更新副本摘要。在 1936.1.2 书签，前一天的证明不参与；当天的 `last_war_units` 晚于开局，必须在发布阶段拒绝。
6. 追加 `invalid_proofs.txt` 并更新副本摘要，分别用 1936.1.4 至 1936.1.8 启动。依次为显式 0 与 absent 冲突、两份 absent、同值的两份战争日期、未知观察国、未知目标国，都必须在初始化时失败而不产生部分提交。
7. 验开局同刻重发时，只在隔离的 `diplomacy/native` 加入 `repeat_opening.dsource` 和 `repeat_opening.txt`，在隔离规则集冻结 `fixture.opening::repeat`，把它以世界为主体排在正式初始化之后。它通过 `invoke_context` 再发一次正式命令；1936.1.1 的 27 条断言在第二次发布后读取。不要给正式规则集加这个验收入口。
8. 重发夹具先将唯一有历史回执的有向关系的实时 `standing.value` 改为 47，保留 `standing.history_value`。在 1936.1.9 的隔离书签再次运行同一 TSV：9 条断言要求读到 `found(0)`、`event=end`、`rank=1`，而不是实时的 47、absent 或反向关系；该书签没有上次战争证据。
