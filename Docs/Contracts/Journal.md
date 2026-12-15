# D08 · 协作文件恢复与来源查询

`DocumentLock` 在整个工程内串行化协作读写。同一时间只能持有一把锁。持久的 .haniya-author.lock 是锁的锚点，不要手动删除。读取 v2 工程若有 .haniya-author.pending 则拒绝继续，显式运行 `haniya_document 工程目录 --recover`，确认返回的文档组。恢复只用于可信的自有工程。执行前保留工程备份。

`publish` 接受同一批已有作者文件的旧字节和候选字节，路径限定为 project.haniya 及 Scenes/ 下按 ID 命名的 JSON。先在锁内核对输入、版本、身份和修订号，再记录完整前后版本，分文件替换并写入提交标志。调用者负责在提交前验证候选工程、引用和依赖。未提交的日志恢复旧组，已提交的日志完成新组。出现第三方版本时保留日志和现有文件，返回冲突供人工比对。不要把日志随游戏分发。

本阶段验证协作进程中断与锁竞争，不保证断电持久性，不支持任意外部工具同时写入、新建或删除文件。测试使用独立子进程模拟四个中断点。该存储层尚未成为旧版编辑器的默认保存路径。

`haniya_document 工程目录 --source 对象ID` 返回所属场景、修订、对象及引用资产。现有编辑器检查器的 Source 节显示已打开 v1 场景、实体、模型、贴图与场景脚本。v2 全量工程编辑、成员级源码和 GPU 命中联动仍待后续接入。

验收命令为 `ctest --test-dir build-doc-audit -C Release -R "^(Journal|Session|Migration|Panels)$" --output-on-failure --no-tests=error`。
