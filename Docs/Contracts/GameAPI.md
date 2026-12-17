# R05 · 游戏模块（Lua 过渡实现，已冻结）

> [!WARNING]
> **已冻结（2026-12-17，见 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)）**：本页仍准确描述当前仓库 `Engine/GameAPI/` 中的 Lua 5.4 代码（目前**仅接入 `Apps/ModuleCommand.cpp`**，未接入 `player` 或编辑器）。v2 主力语言已改为 **TypeScript + 轻量 JS 运行时 + C++ 原生扩展**；**禁止**继续向本模块追加新的 Lua 绑定或 P02 算子，待 M1 TS 运行时验收通过后替换。

## P01 · 声明式内容图

示例 [Foundry](../../Samples/Games/Foundry/Modules/foundry.lua) 让同一个模块创建 3D 箱体和 2D 棋盘格标牌。运行以下命令，无窗口获取算子签名、生成器身份、摘要、帧、颜色和对象来源。

```powershell
build-vk/Release/haniya.exe module Samples/Games/Foundry Samples/Games/Foundry/observe.json
```

在模块的 register 内声明节点。key 在模块内唯一，inputs 按位置匹配，允许前向引用。参数必须是有限数值。ctx:generated 在系统中取得单一模型部件的 mesh、materials、low 和 high。多次读取复用资源，首次创建随固定步事务发布。

```lua
api.generator{key="body", op="box", params={width=2, height=1, depth=3}}
api.generator{key="tiles", op="checker", params={width=64, height=64, tile=8}, seed=9}
api.generator{key="painted", op="paint", inputs={"body","tiles"}}
-- Inside the system, after declaring writes to core.Transform and core.MeshInstance
local model = ctx:generated("painted")
ctx:spawn({["core.Transform"]={}, ["core.MeshInstance"]={
    mesh=model.mesh, materials=model.materials
}}, "painted")
```

| 算子 | 输入与默认参数 | 结果 |
| --- | --- | --- |
| panel | width=1, height=1 | 中心在原点、正面朝 +Z 的矩形 |
| box | width=1, height=1, depth=1 | 带各面法线和 UV 的 24 顶点箱体 |
| checker | width=64, height=64, tile=8，整数范围 1–2048 | RGBA8 棋盘格，种子决定相位 |
| paint | 模型、颜色图 | 保留原层级，替换基色纹理 |
| ribbon | width=1、length=1、height=0、segments=16、control1=0、control2=0、endX=0 | 在 XZ 平面沿三次贝塞尔路径生成带状网格 |
| combine | 两个单部件模型 | 保留材质槽与纹理引用，合并成单个网格 |
| smooth | 模型 | 对完全重合的位置按面积平均法线，保留 UV、颜色及索引 |
| polygon | rings，外轮廓后接可选孔洞 | XY 平面填充，正面朝 +Z |
| extrude | rings，depth=1 | 沿 +Z 拉伸并封闭前后盖、外壁和孔壁 |

## P02 · 几何算子首批

[Street](../../Samples/Games/Street/Modules/street.lua) 通过 ribbon 生成路面和中心线，combine 为同一网格的两个材质槽，信号灯与导引线通过 box 和 smooth 生成。生成的单部件网格采用声明的 key 作为拾取名称。现有 ctx:mesh 可继续直接提供顶点和索引。

```lua
api.generator{key="bend", op="ribbon", params={
    length=24, width=3, segments=48, control1=5, control2=-3, endX=2
}}
```

路径从 (0, height, 0) 出发，向 -Z 延伸。两个控制点位于长度的 1/3 和 2/3，control1、control2 和 endX 分别指定其横坐标和终点横坐标。宽度沿切线的水平垂线测量。V 根据采样弧长归一化。segments 必须为 1–65536 的整数。零切线、非水平路径和局部翻折的三角形返回错误。当前不检测远隔区段的交叉。

C++ 使用 [Geometry.hpp](../../Engine/Content/include/haniya/content/Geometry.hpp)。combine 要求两个输入均为单位变换的单节点单网格，顶点属性一致，材质槽合计不超过 8 个。合并不焊接顶点。smooth 可用于平滑跨 UV 接缝的法线，硬边模型应保留原法线。

### 带孔轮廓

[Cutout](../../Samples/Games/Cutout/Modules/cutout.lua) 复用同一轮廓生成 2D 徽章与 3D 外壳。运行 `build-vk/Release/haniya.exe module Samples/Games/Cutout Samples/Games/Cutout/observe.json`，最后两次查询位于两个孔中心，应返回空命中。

```lua
local rings = {{-2,-2, 2,-2, 2,2, -2,2}, {-1,-1, 1,-1, 1,1, -1,1}}
api.generator{key="badge", op="polygon", rings=rings}
api.generator{key="housing", op="extrude", rings=rings, params={depth=0.7}}
```

每个环至少三个点，按 x、y 交替排列，不重复首点。自动统一绕序。单节点总计最多 2048 点，坐标绝对值不超过 1,000,000。拒绝连续共线、重复点、自交、轮廓相触、孔在外部或孔嵌套。拉伸深度须大于零。盖面 UV 按外轮廓包围盒归一化，侧面每条边独立展开。C++ 的 polygon 接口用深度 0 表示平面。

### 生命周期和热重载

模块支持 static 和 load。前者只使用声明种子，后者混入会话种子。原生 [Graph](../../Engine/Content/include/haniya/content/Graph.hpp) 另支持 dynamic 和自注册算子。只有 dynamic 的 Request 能获取 tick。原生算子属于受信任代码，必须保持纯函数行为并在修改算法时递增版本。Lua 暂未开放每帧生成任务。

描述与输出分开记录。模块名与成员键派生稳定 AssetId。recipe 汇总算子版本、参数、生命周期、种子和输入内容摘要。digest 只跟踪实际规范化产物，也由 contentc 输出。二者用于内存求值与诊断，不能当作发行包校验。每图最多 4096 个节点，依赖深度上限 128。参数越界、缺失输入、环和越级生命周期依赖都会中止候选求值，保留上次成功结果。

模块命令的 `describe` 操作输出 operators 和 generators。用 `{"op":"reloadModule","name":"foundry","code":"完整 Lua 源码"}` 在当前会话尝试重载，不写回文件。相同图复用不可变内容，只重算受影响节点，输出变化时更新使用旧网格的实例，保留实例变换、颜色和手工替换的材质槽。删除仍被使用的生成器会报告冲突。失败后原模块继续运行。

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
