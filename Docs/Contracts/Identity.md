# D01 · 工程身份索引

`haniya_authoring` 的 `IdentityIndex` 属于单个工程的候选快照。使用 `generateId<T>(source)` 从调用方提供的随机源分配标识，测试使用固定种子，正式创建时使用系统熵。读取已有文档始终解析原 ID，不能按顺序重新分配。

先添加场景和对象，再添加生成成员及资产。显示名允许重复，路径和别名只用于定位。路径使用正斜线，拒绝越界、空段和 ASCII 大小写冲突。实际读取时仍须由文件层校验符号链接和平台规则。移动操作仅更新索引，不移动文件。

每个 owner 与字段路径只能绑定一次。允许先绑定后解析。`unresolved` 返回缺失引用，`validate` 阻止未解决的强引用。`users` 以 ID 排序并去重。修改引用或删除对象时先构造新索引再校验，不直接替换现用快照。D07 再接入事务。

运行 `ctest --test-dir build-doc-audit -C Release --no-tests=error -R ^Identity$ --output-on-failure`。
