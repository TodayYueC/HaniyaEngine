# R05 · 游戏模块

位于 `haniya_gameapi`，头文件为 `Modules.hpp`，链接 [World](World.md)、Lua 5.4 和 nlohmann/json，不依赖 Systems、图形或旧 Scene。约定来自 [A08](../Architecture.md#a08)。语言选择见 [D-001](../Decisions/D-001-GameLanguage.md)。

**模块**。每个 `Source` 给出模块名、诊断用路径和 Lua 文本，文本返回表 `{name, version, requires, register(api), save(), restore(state, fromVersion)}`。`name` 必须与来源名一致，为小写标识符。`requires` 列出依赖模块，按依赖拓扑注册，循环返回 `graph.cycle` 并给出整条环，例如 `a -> b -> a`；未知依赖返回 `component.missing`。每个模块独占一个 VM，只开放 base（去掉 load、loadfile、dofile、collectgarbage、require）、string（去掉 dump）、table、math（去掉 random、randomseed）和 utf8，`print` 写入有上限的模块日志。

**注册**。`api.component("模块.Name", {字段 = api.number{default, min, max}})` 声明运行时组件，字段种类为 number、integer、boolean、vec3 和 entity，名称为小写标识符并按名称排序存储。默认值必须满足范围，未给默认值时取 0 或最近的边界。`api.system{name, phase, reads, writes, after, before, run}` 声明系统，阶段为 begin、pregame、physics、postgame、publish，默认 pregame。组件和系统名必须以模块名开头。所有检查与 [R02](Schedule.md) 相同：未知名称、阶段矛盾、同阶段写冲突、循环都在 `load` 或 `reload` 时报告。组件以 `World::registerRecord` 存为定长 double 记录，与 C++ 组件共用名称空间与查询。

**批量读写**。`ctx:query({"模块.Name", "core.Transform"}, function(b) ... end)` 一次拿到同时拥有全部组件的实体。`b.n` 为数量，`b.entity[i]` 为实体编号，`b.Name.字段[i]` 为列数组，vec3 为 `.x/.y/.z` 三列，`core.Transform` 为 position、rotation（x、y、z、w）和 scale。回调返回后先解析全部列，任一值类型错误、超出范围或变换非法，整批都不写入。只写回回调改过的值，所以回调内的 `ctx:set` 不会被未改动的列覆盖。只声明读取的列被改动时返回错误，提示加入 writes，不会静默丢弃。单个实体用 `ctx:get` / `ctx:set`。

**结构命令**。`ctx:spawn{[名称] = 值}` 返回负数令牌，`ctx:add`、`ctx:remove`、`ctx:destroy` 接受实体编号或本次运行的令牌，全部经命令缓冲在 PostGame 之后整组提交。实体编号为 `(代次 << 32) | 槽位` 的 Lua 整数，0 表示空。entity 字段只存槽位和代次，读取方用 `ctx:alive` 判断是否仍有效。`ctx:action`、`ctx:pressed`、`ctx:released` 读取本步动作，`ctx:metric` 写入宿主可读的数值。`ctx:random()`、`ctx:random(m)`、`ctx:random(m, n)` 取自系统的种子流，语义同 `math.random`。游戏安装 `core.Origin` 后，`ctx:spawn` 自动记录模块、系统、脚本行和 tick。`Modules::bindings()` 和 `fieldNames()` 供回放报告使用，见 [Replay](Replay.md)。

**渲染资源**。宿主在 `Services` 中提供 `render::Resources` 和可选的模型导入函数后，`ctx:mesh`、`ctx:texture`、`ctx:material`、`ctx:model` 才可用，否则报“rendering is not enabled”。网格用平铺数组（`positions = {x, y, z, ...}`），索引、子网格起点和材质槽都从 1 开始，诊断中的序号也从 1 计。资源编号在最高字节带种类，把材质当网格传入会直接报错。同一步内创建的资源先暂存：系统失败、整组命令提交失败或模拟停止都会整体回滚，提交成功后才生效。`ctx:model(路径)` 每个路径只导入一次，返回 `{mesh, materials, low, high}`。`ctx:material` 还接受 `shader`、`params` 和 `unlit`。引擎组件 `core.MeshInstance`（含 `params`）、`core.Canvas`（`layer`、`order`）、`core.Light`、`core.Lens`（含 `viewport`、`order`）通过 `get`、`set`、`spawn`、`add`、`remove` 读写，字段与校验见 [Render](Render.md) 和 [Pipeline](Pipeline.md)；批量查询只覆盖模块组件和 `core.Transform`。

**预算**。`Budget` 限制单个 VM 内存（默认 32 MiB）、每次 register、系统运行、save 或 restore 的 VM 指令数（默认 500 万）、每次系统运行的结构命令数（默认 2 万）、指标数量和日志字节。内存超限与指令超限返回 `counter.exhausted`，消息说明哪项预算。脚本错误返回 `script.error`，消息带 `路径:行号:`，批量列错误还给出组件、字段和实体槽位。运行期错误路径为 `systems.<系统名>`，与其他系统一样使模拟停止。

**热重载**。`reload(全部来源)` 只在两步之间调用。依次编译并注册新模块，比较组件字段，在新名称集合上校验新调度，再把旧 VM `save()` 的纯数据（表、字符串、数字、布尔，深度 32 以内）复制到新 VM 调用 `restore(state, 旧版本号)`。任何一步失败都返回带文件和行号的错误，旧模块、组件、调度和世界保持不变，继续运行。字段种类改变、旧版有 save 而新版没有 restore 都拒绝重载，提示重启预览。全部通过后才提交：保留同名字段的值，新增字段取默认值，删除的组件连同数据移除，系统在下一步开始生效。

**能力描述**。`describe()` 输出 JSON，包含模块、组件字段的种类、默认值和范围，系统的阶段与读写声明，Lua API 签名，以及当前预算，可直接作为 AI 修改模块的上下文。

运行 `ctest --test-dir build-doc-audit -C Release -R "^GameAPI$" --output-on-failure`。GameAPITests 覆盖不改 C++ 声明组件和系统、1 万实例批量写入、坏字段与越权诊断、沙箱、指令和内存预算、模块循环与未知依赖、七种重载失败保留旧版、成功重载迁移记录与状态、两次运行一致，以及实体引用、结构命令和批内 `ctx:set`。
