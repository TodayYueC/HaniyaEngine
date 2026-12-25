# R02 · 固定步与调度

位于 `haniya_world`，头文件为 `Clock.hpp`、`Actions.hpp`、`Commands.hpp`、`Simulation.hpp`。只依赖 Base 与 [World](World.md)。约定来自 [A07](../Architecture.md#a07)。

**时钟**。`FixedClock::make(hz, maxSteps)` 默认 60 Hz、最多追赶 8 步。内部按“纳秒 × 频率”整数累积，不产生浮点漂移。超出上限的时间计入 `dropped` 并且永不模拟，`alpha` 只供呈现插值。负值或超过一小时的单次输入返回 `range.invalid`。验证、回放和服务器直接调用 `Simulation::step`，不经过时钟。

**动作**。`Actions::queue(tick, 名称, 值)` 登记某一步要采样的动作，同一步按到达顺序生效。目标 tick 已采样时返回 `range.invalid`。`pressed` 与 `released` 只在变化的那一步为真，`value` 与 `down` 保持到下次变化。`applied()` 按实际消费的 tick 记录全部输入，原样重新登记即可重放。设备到动作的映射属于平台层。

**系统**。`System` 声明名称、阶段（Begin、PreGame、Physics、PostGame、Publish）、读写的组件或事件名称、同阶段的 `after` / `before`（写成 `"名字?"` 时，那个系统不存在也不报错）。提交阶段内置在 PostGame 与 Publish 之间，不接受用户系统。`start` 依次检查：
- 未知组件或事件返回 `component.missing`，未知系统返回 `value.invalid`。
- Publish 写组件，或约束与阶段先后矛盾，返回 `schedule.conflict`。
- 同阶段循环返回 `graph.cycle`，消息给出整条环，例如 `b -> c -> a -> b`。
- 同阶段两个系统写同一组件却没有先后路径，返回 `schedule.conflict`。事件可多方写入，不算冲突。
其余并列系统按名称排序，结果与注册顺序无关。`order()` 返回“阶段/名称”。启动后 `addSystem` 返回 `world.locked`，改用 `replaceSystems(移除名称, 新系统, 已知名称判定)` 在两步之间替换。它按 `start` 的全部规则校验替换后的整套系统，失败时调度不变；单步执行中调用返回 `world.locked`。`observeCommits` 在每步提交后通知是否成功，系统失败或提交失败都通知失败，供资源事务随命令一起生效或回滚。`checkReplace` 只校验不替换，热重载用它在提交前预检新名称集合。R09 起，`seed` 在第一步前设置种子，`StepContext::random` 给每个系统独立的随机流，`observeSystems` 在每个成功的系统之后回调，`queuedEvents` 给出各通道排队的事件数，均供 [Replay](Replay.md) 使用。命令缓冲另有 `addRecord` / `removeRecord`，提交时检查宽度和有限值。

**单步**。顺序为采样动作 → 交换事件 → Begin 到 PostGame 的系统 → 提交 → Publish 系统 → tick 加一。系统运行期间世界被冻结，只能写已有组件的值，结构变化只能记入 `ctx.commands()`。`StepContext` 的 `each`、`read`、`write`、`setTransform`、`worldTransform`、`parent`、`children`、`emit` 和 `events` 都按声明检查，层级读取算作读取 `core.Transform`，越权返回 `access.undeclared`，调用不生效，系统返回后整个模拟停止。系统返回错误或抛出异常时同样停止。错误路径为 `systems.<名称>`，消息带 tick。停止后 `step` 一直返回同一错误，tick 不再前进。

**命令**。`spawn` 返回只在本步有效的 `Pending` 令牌，同一步的其他系统也可使用。可记录 destroy（连同子树）、add、remove、setTransform（不存在则添加）和 setParent（保留局部值）。提交时按系统执行顺序和局部序号合并，先在叠加视图上校验整组：失效、跨世界或已在本组销毁（含祖先被销毁）的目标，跨步令牌，未注册类型，重复添加，删除不存在的组件，非法变换，父子成环，以及超出实体上限。任何一项失败都不改世界，错误路径为 `commands.<系统>[序号].<字段>`。之前的系统已改过组件值且无法回滚，因此模拟停止，由检查点或回放重来。校验通过后按顺序应用。应用阶段若仍失败属于引擎缺陷，错误路径以 `commit.` 开头并说明世界已部分提交。

**事件**。`registerEvent<E>("模块.名称")` 与组件共用名称空间。第 N 步发出的事件只在第 N+1 步可读，第 N+2 步开始时丢弃，所以不会在同一步内递归触发。整步内无人读取的事件计入 `StepReport::expired`。事件中的句柄可能已失效，读取方用 `check` 诊断。`registerStream<T>` 注册同步流：写入后同一步内可读，下一步开始时清空，不计过期。读取流的系统必须排在每个写入者之后，否则 `start` 返回 `schedule.conflict`。宿主在 `step` 之后用 `read<T>()` 取本步的流或本步收到的事件，用于接触、音效请求等输出。

**确定性**。相同的系统、初始世界和动作记录逐 tick 产生相同的结构、组件和事件顺序。浮点结果依赖同一编译产物，跨平台比较留到 R09。

运行 `ctest --test-dir build-leaf -C Release -R "^Schedule$" --output-on-failure`。ScheduleTests 覆盖时钟追赶与舍弃、动作采样、排序、循环与冲突诊断、两次运行及按记录重放逐 tick 一致、改一个输入后首个差异 tick、整组提交失败不留残余、跨步令牌、越权访问、Publish 记录命令和事件过期。
