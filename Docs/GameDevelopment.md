# 游戏编程指南

用 HaniyaEngine 做游戏时，AI 或开发者写什么、怎么运行、哪些由引擎提供。接口以引擎生成的 `.d.ts` 为准，细则见 [Script.md](Contracts/Script.md)、[Runtime.md](Contracts/Runtime.md) 与 [Extensions.md](Contracts/Extensions.md)。

> 旧 v1 的 Lua 脚本与 `Engine/GameAPI` 已冻结，新游戏不要使用。

**不需要先读文档**：直接运行 `haniya`，它列出全部命令、工程结构与起步步骤；`haniya describe v2` 这样写给出某条命令的全部操作和可以照抄的例子；`haniya dts --find geometry` 只取出提到某个词的接口声明。

## 1. 三种语言

| 语言 | 用来写什么 |
| --- | --- |
| **TypeScript** | 玩法、场景、模型与贴图的生成、界面、关卡 |
| **Slang** | 着色器、后处理与 GPU 计算 |
| **C++20 扩展**（可选） | 接入第三方库，或极重的计算；不需要改 `Engine/` 源码 |

开发包（`cmake --install <构建目录> --component Kit` 得到的文件夹）自带全部工具，不需要安装编译器、Python 或 Node.js。

开发时脚本由轻量运行时直接执行，保存即重载。`haniya build --out` 用本机的 C 编译器把同一份脚本编译成机器码，结果不变，密集计算快约 5–45 倍（实测与边界见 [D-011](Decisions/D-011-CompiledScripts.md)）。所以密集计算的速度要在发行输出上测量：`haniya profile <发行目录>`。

## 2. 工程结构

```text
MyGame/
├── project.haniya     # 工程清单
├── src/               # TypeScript 源码，main.ts 为入口；*.test.ts 是自动测试
├── Shaders/           # Slang 着色器
├── Scenes/            # 场景文件，可选
├── Extensions/        # C++ 扩展，可选
├── licenses/          # 别人的模型、声音和库的许可证，打包时自动带上，可选
├── dist/              # 由 src/ 转译得到，不要手改
└── .haniya/           # engine.d.ts 是全部接口声明，供编辑器与 AI 阅读；不入库
```

`src/` 之外还可以有 `package.json` 与 `node_modules/`，见第 5 节。

模型、贴图与声音可以放在工程内任何目录。

## 3. 一个能运行的例子

```powershell
haniya new MyGame
haniya test MyGame
haniya preview MyGame
haniya pack --out Out/MyGame MyGame
```

`haniya new` 写出一个能运行的小游戏：代码生成五座塔组成的场景，用左右键移动一个金色的球，并带一个自动测试。资产、材质、场景、组件、系统各有一处，照着改即可。`--template 2d` 写出 2D 版本：用代码画出图片，左右移动篮子接星星并计分。新工程带有给 AI 的 `AGENTS.md`。

更完整的例子是 [Starter](../Samples/Games/Starter/src/main.ts)（2D 街机小游戏，带 C++ 扩展）和 [StylizedBay](../Samples/Games/StylizedBay/src/main.ts)（风格化 3D 游戏，带自定义着色器、导入模型、界面与自动测试）。完整的游戏有三个：[Cairn](../Samples/Games/Cairn/src/game.ts)（3D 动作）、[Glimmer](../Samples/Games/Glimmer/src/game.ts)（2D 平台）与 [Skerry](../Samples/Games/Skerry/src/game.ts)（双人联机），做法与数据见 [Games.md](Contracts/Games.md)。

## 4. 常用命令

每条命令的参数以 `haniya describe <命令>` 为准。

| 目的 | 命令 |
| --- | --- |
| 新建工程 | `haniya new <目录>` |
| 查接口 | `haniya dts --find <词>`，`haniya dts --out engine.d.ts <工程>` |
| 类型检查并转译 | `haniya scripts <工程>`；其他命令发现 `dist/` 过期时会自动执行 |
| 打开窗口，保存后自动重载；按 `F6` 用鼠标修改场景 | `haniya preview <工程>` |
| 不开窗口运行、截图、拾取、录制与回放 | `haniya v2 <工程> <请求.json>` |
| 运行游戏自带的测试 | `haniya test <工程>` |
| 查出一帧中最慢的部分 | `haniya profile <工程>` |
| 当联机的服务端运行，不开窗口 | `haniya serve <工程> -- <给游戏的参数>` |
| 在本机模拟延迟与丢包 | `haniya relay <主机端口> --delay 50 --loss 2` |
| 固化静态内容，输出玩家运行的工程 | `haniya build <工程> --out <目录>` |
| 不开窗口修改场景，列出或撤回人工改动，导出 `.glb` | `haniya edit <工程> <请求>`，见 [Editing.md](Contracts/Editing.md) |
| 从发行内容查回源码 | `haniya trace <来源表> <位置或资产>` |
| 打包成玩家运行的文件夹与 ZIP，并解压到空目录试运行 | `haniya pack --out <目录> <工程>` |
| 不依赖工程，检查一个打好的包 | `haniya verify <游戏.zip>` |

自己构建引擎时，`haniya` 位于 `build-vk/Release/`。自定义着色器在构建时全部编译好；写在脚本里的着色器用 `defineShader` 声明，规则见 [Cook.md](Contracts/Cook.md) 的“着色器预编译”。

## 5. 使用 npm 包

噪声、寻路、数学这类只做计算的 npm 包可以直接用：在工程目录执行 `npm install simplex-noise`，然后 `import { createNoise2D } from "simplex-noise"`。`haniya scripts` 把用到的部分打包进 `dist/npm/`，新旧两种模块格式都支持；许可证收集在 `dist/npm/licenses.txt`，发行时放进 `licenses/npm.txt`。

需要浏览器或 Node.js 的包不能用。构建时会指出哪个包需要哪个 Node.js 模块；运行时才用到 `document`、`setTimeout`、`fetch` 等的，报错中说明原因和替代做法。没有写明许可证的包会得到提示，发布前请先确认。

## 6. 代码写出来的东西，最后是真正的模型和地图

| 内容 | 写法 | 玩家运行时 |
| --- | --- | --- |
| 模型、贴图、声音等固定内容 | `defineAsset`，默认 `static` | 直接加载，不运行生成代码 |
| 不随时间变化的着色器：石材、云天、调色 | `bake.material`、`bake.texture`、`defineSky`、`bake.grade`，例子见 `Samples/Basics/BakedLook` | 直接使用图片，不再每帧计算 |
| 固定的地图 | `defineScene`，用循环、函数与分组摆放；也可以写场景文件，两者可混用 | 直接加载，不运行摆放代码；每个物体都能单独编辑，脚本仍能用 `ctx.sceneObject` 找到并修改 |
| 每局不同的内容 | `defineAsset` 的 `lifetime: "load"` | 开局时生成一次 |
| 敌人、子弹等临时出现的物体 | 系统中的 `ctx.spawn` | 运行时创建，模型仍是提前做好的 |

- `static` 内容不能读取时间、随机数或未声明的文件，否则构建时报错并指向源码行；需要随机时用带种子的 `SeededRng`。
- 给物体起稳定的名字（`member`），重新生成后才能对上人工改动，拾取时也能查到来源。

## 7. 哪些自己写

引擎只提供 AI 写不出来或写了跑不快的部分，其余都由游戏自己决定，分工见 [D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) 第 2 节。

- **自己写**：玩法规则、存档系统、联机同步、界面控件、多语言、动作状态机、过场、粒子、破碎、天气与画风。
- **引擎提供**：渲染、输入、声音、文字与自动合批；物理用可选包 `@haniya/physics-jolt`（3D）或 `@haniya/physics-box2d`（2D），骨骼动画用 `@haniya/animation-gltf`：给导入的或代码写的角色播放、混合动作，做 IK、贴地与布娃娃。寻路用 `@haniya/navigation-recast`：导航网格随世界变化，角色互相避让。长音乐、3D 声音、混响与效果用 `@haniya/audio-streaming`。带颜色、图标、链接的文字，表情与文本框的光标用 `@haniya/text-extended`。2D 游戏的精灵动画、图集、九宫格、瓦片地图、2D 灯光与相机，以及 Aseprite 和 Tiled 的文件用 `@haniya/2d-kit`。`haniya describe packages` 列出全部可选包与手册。
- **为此提供的基础接口**：`ctx.files` 读写玩家的文件，`ctx.net` 收发网络消息，`ctx.capture` 与 `ctx.restore` 读出和恢复世界，`defineTask` 把费时的计算放到其他处理器核心。用法见 [Outside.md](Contracts/Outside.md)，可以直接参考的小样例在 `Samples/Basics`：`SavedGame` 是能升级旧版本的存档，`EndlessMap` 是边走边生成的无限地图，`LiveMusic` 是实时合成的音乐，`Together` 是能断线重连的联机。
- **还没有的接口**：全部缺口与任务编号见 [D-009](Decisions/D-009-CapabilityFirst.md)。

## 8. 写法要点

- **用 `console.log` 查问题**：`haniya v2` 与 `test` 的结果在 `log` 中给出打印的内容，`preview` 输出 `log` 事件。对象按 JSON 显示。
- **实体 id 是 `bigint`**，不要转成 `number`。`ctx.spawn` 返回的 id 可以保存并跨步使用；当步只能对它用命令（`add`、`setTransform` 等）。
- **一次处理很多物体时用 `ctx.query` 的数组列**，不要逐个 `get` 与 `set`：后者的耗时在引擎一侧，编译也不会变快。
- **单步超过几毫秒的计算放进 `defineTask`**，如生成地形，否则画面会停顿。
- **文字**：`ctx.setLabel` 的 `text` 可以是分段数组，各段有自己的颜色、字号与描边；`ctx.layoutText` 给出每个字母的位置。阿拉伯文等默认字体没有的文字，要在 `project.haniya` 的 `fonts` 中加一个字体。规则见 [Text.md](Contracts/Text.md)。
- **3D 游戏中的文字与界面**用第二台相机：`lens: { orthographic: true, height: 720, layers: 2, order: 1 }`，放在 `z = 10`；界面物体加 `Canvas` 组件，图层设为 2，主相机的 `layers` 设为 1。例子见 `Samples/Basics/SavedGame`。
- **不要改写内置函数**（如 `Math.sin`、数组的迭代器），否则发行版的脚本退回解释执行。改写 `Math.random` 没有影响。
- **改画风先用着色器钩子**（`vertex`、`surface`、`light`、`sky`、`fog`、`effect`），阴影、实例化、剔除与拾取自动保留；不够用时再写完整着色器、自定义 Pass 或 Compute。写法、例子与可用的全部类型和函数见 `haniya describe shaders`。
- **热重载失败时旧版本继续运行**，报错给出 TypeScript 的文件与行列。
