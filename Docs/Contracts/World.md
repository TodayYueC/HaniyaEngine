# R01 · 运行时世界

`haniya_world` 只依赖 `haniya_base`，进入基础构建。通过 `<haniya/world/World.hpp>` 使用。实现见 [A07](../Architecture.md#a07)，依赖检查见[边界](Dependencies.md)。

**身份**。每个 World 构造时取得进程内唯一的非零 ID，不可复制或移动。句柄由世界 ID、槽位和代次组成。`check` 依次报告 `id.invalid`（空句柄）、`handle.foreign`（其他世界）和 `handle.stale`（已销毁或代次不符），不修改状态。槽位按后进先出复用，代次加一。代次耗尽时该槽永久退役，旧句柄不会命中新对象。`Limits::maxEntities` 超限返回 `counter.exhausted`。

**组件**。C++ 类型先用 `registerComponent<T>("模块.名称")` 在本世界注册，类型或名称重复返回 `component.duplicate`，未注册返回 `component.missing`。每种组件一个池，含按槽位的稀疏索引、稠密句柄和稠密数据。删除用末项回填并修复索引。外部只拿句柄和借用引用，不暴露稠密位置。`find` 对失效句柄返回空。稀疏索引按最大槽位分配，后续按页分配时不改接口。

**查询**。`each<A, const B>(fn)` 从最小的池开始，按该池的稠密顺序访问同时持有全部组件的实体。`batch<T>(fn)` 一次交出连续的句柄和数据片段。回调内可写组件值，也可嵌套只读查询。创建、销毁、增删组件、改层级、首次添加变换等结构操作返回 `world.locked` 且不生效，需在查询返回后执行，R02 的命令队列负责排队。回调抛出异常时自动解除借用。`World::Freeze` 用同样的方式冻结整个世界，调度器在系统运行期间使用，`locked()` 报告当前是否冻结。引用只在回调内有效。`structureVersion` 在每次结构变化时递增，供后续查询缓存与渲染提取判断失效。

**变换**。内置组件 `core.Transform` 存局部位置、单位四元数和缩放。只能通过 `setTransform` 写入，查询时须声明为 `const Transform`，编译期拒绝可写访问。非有限值或非单位四元数返回 `value.invalid`。`setParent` 把子节点追加到父节点末尾并拒绝自身或后代形成的环（`graph.cycle`）。默认保持世界姿态，若需要剪切或父矩阵奇异则返回 `value.invalid` 且不修改。传入 `keepWorld = false` 时保留局部值。没有变换的实体按单位矩阵参与层级。

世界矩阵按需缓存。修改局部值或层级时标记整棵子树为脏，已脏节点不再下探。`worldTransform` 只重算脏的祖先链，`updateTransforms` 一次刷新全部。全部遍历为迭代实现，两万层链条无递归。`destroy` 销毁整棵子树，先移除父子关联再清理各组件池，保留世界姿态的子节点需先 `setParent(child, nullopt)`。

**运行时组件**。`registerRecord(名称, 宽度)` 注册由脚本声明的组件，每行是 1 到 4096 个有限 double，与 C++ 组件共用名称空间和类型编号。`addRecord` 检查宽度、有限值和重复，`record` 按句柄取行，`removeRecord` 与实体销毁同样回填。`reshapeRecord(类型, 新宽度, 转换)` 逐行重排，供模块热重载保留旧字段；`unregisterRecord` 连同数据移除，不能移除 C++ 组件。`join(类型列表, 回调)` 从最小池遍历同时拥有全部类型的实体，期间世界被借用锁定。字段含义由 [GameAPI](GameAPI.md) 维护，世界只保证布局。

**线程**。单写者，未加锁。查询、变换缓存和临时数组都属于调用线程。后台任务只能拿复制出的数据，结果回到所属线程后再写入。

运行 `ctest --test-dir build-leaf -C Release -R "^(Base|World|Dependencies)$" --output-on-failure`。WorldTests 覆盖首中尾删除、同槽复用、跨世界、查询中修改与异常解锁、限额、层级保持世界姿态、剪切拒绝、子树销毁、两万层链条及十万实体批量写入。
