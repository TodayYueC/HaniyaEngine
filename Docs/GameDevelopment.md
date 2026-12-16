# 游戏编程与扩展边界

## 现在可运行的路径

以 [Glide 场景](../Samples/Glide.json) 和 [Lua 脚本](../Samples/Scripts/Glide.lua) 为例。在仓库根目录运行，`haniya` 代表本机构建出的命令行程序。

```sh
haniya describe
haniya assets Samples/Glide.json
haniya simulate Samples/Glide.json Samples/Glide.replay.json --tick 61
haniya observe Samples/Glide.json - Samples/Glide.replay.json --tick 61
```

先查看支持的命令和格式，再检查脚本与资产。模拟结果中的 `metrics.speed` 可用于检查滑行，观察命令需要图形上下文，`-` 跳过 ID 图写盘。修改可信项目副本的加速度后，用相同输入比较第 61 步速度和最终游戏状态。

当前每场景只能绑定一个脚本，返回固定步回调。`position` 读位置，`velocity`、`tint` 暂存写入，`metric` 输出数值。可调用受限数学函数。`session` 是作者编辑入口，不能从 Lua 直接调用。具体配额、输入和返回值见 [README](../README.md) 与 [Script.cpp](../Engine/Script.cpp)。现有脚本无法任意创建几何、注册组件或编写渲染阶段。

## 目标接口与示例

以下是**语言无关的伪代码**，用于评估候选 API，当前 CLI 和 Lua 均不接受这些调用。

```text
定义组件 信号灯(相位, 周期)
构建 街区(种子, 路网, 路面材质)
    路面 = 网格(顶点, 索引, UV, 法线)
    输出("road", 路面, 路面材质)
    对每个 路口
        输出(路口.持久键, 资产("灯柱"), 路口.变换, 信号灯(0, 12))
运行 每固定步(dt)
    批量查询(信号灯, 材质实例)
        更新相位并写入实例发光参数
    收到交互时生成临时引导路径
```

这里生成的路面可提前构建，灯柱复用同一模型，信号相位属于每个实例。

### 程序化创作（目标接口，依据 [D-004](Decisions/D-004-ProceduralAuthoring.md)）

下例示意语义层级，确切名称在 P02–P05 中确定，当前尚未实现：

```lua
local gen = require "haniya.gen"

api.generator{
    name = "city.block",            -- lifetime 默认为 "static"：构建期求值，发行包不含本函数
    params = {seed = 7, floors = {8, 20}, width = 24},
    build = function(b, p)
        local rnd = b:random(p.seed)
        local street = gen.curve.catmull{{-60, 0, 0}, {0, 0, 12}, {60, 0, 0}}
        b:mesh("road", gen.sweep(street, gen.shape.rect(12, 0.2)), b:material("asphalt"))
        b:instances("lamps", gen.scatter.along(street, {spacing = 15, offset = 7}), b:asset("Models/lamp.glb"))
        local tower = gen.box(p.width, 3, p.width):array{count = rnd:int(p.floors[1], p.floors[2]), step = {0, 3, 0}}
        b:mesh("tower", tower:bevel(0.1), b:material{base_color = gen.color.oklch(0.7, 0.05, 250), roughness = 0.6})
        b:instances("windows", gen.facade.grid(tower, {cell = {1.5, 3}}), b:asset("Models/window.glb"))
    end,
}
```

- 每个调用返回不可变的内容描述，由引擎本机批量求值并缓存。
- 灯与窗是带成员键的实例集合，可以单独选中、覆盖或提取。
- 同样的写法用于 2D：`gen.path`、`gen.shape`、矢量填充与描边、TileMap 与散布。
- 需要运行时变化时声明 `lifetime = "dynamic"`，并提供局部更新函数，使用同一套算子。运行时允许添加、移除、重挂对象及组件。游戏自行定义规则，验收时不应添加专用的“信号灯”引擎枚举。2D 可用同一套组件驱动地块通行与精灵变化。

| 能力 | 最低设计要求 |
| --- | --- |
| 快速使用 | 常用任务用少量调用完成。可查询模块、类型、默认值、单位、示例、版本、可用阶段和错误修复建议 |
| 深入扩展 | 支持自定义数据、模块、事件、资源生命周期、批量读写、顶点与纹理缓冲、材质、Shader、相机、灯光及后处理 |
| 组合玩法 | 暴露动画、物理查询、输入、UI、粒子、音频、导航、存档与网络能力。约定更新顺序、坐标空间和失效句柄行为 |
| 迭代 | 区分构建期、编辑预览和运行时权限。热重载验证状态版本，迁移失败继续使用旧模块并返回源码位置 |
| 验证 | 固定输入和种子复现，支持追踪系统耗时、事件、对象来源及运行错误。拒绝越界数据、循环依赖及无效引用 |

采用扩展 Lua 作为比较基线，另选至少一种候选实现同样的 2D 玩法和 3D 生成任务。记录代码改动范围、类型诊断、批量与逐对象调用成本、热重载、启动、内存、发行增量和维护复杂度。语言与底层渲染后端分别决策。详见[贡献与技术选型](Development.md)。
