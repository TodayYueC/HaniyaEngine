# D04 · 作者层级

`Authoring/Hierarchy.cpp` 处理候选快照。每个节点含维度、可空父级、局部仿射矩阵和显式引用表。局部矩阵来自 TRS，不继承旧实体的 size。允许负缩放，2D 限制在 XY 平面。世界变换按父乘子合成，使用迭代遍历。文档读取器在解析引用后验证整棵树。

`reparent` 保留世界变换。检测循环、跨维度、未知父节点、局部剪切或行列式绝对值小于 1e-12 的新父矩阵时拒绝修改。仅在候选局部矩阵通过检查后提交。编辑器字段回写及事务将在 D07 接入。

`instantiate` 接收完整的旧 ID 到新 ID 映射。源和目标可以是同一棵树。实例保留根的局部变换，内部对象与成员引用指向新身份，外部对象和资产引用不变。独立快照验证后才替换目标。这里只处理作者节点和显式链接，不提供完整的预制体资源编辑界面。

运行 `ctest --test-dir build-doc-audit -C Release --no-tests=error -R "^(AuthorHierarchy|Migration)$" --output-on-failure`。
