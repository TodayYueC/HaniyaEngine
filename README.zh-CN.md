# HaniyaEngine

[English](README.md) · **简体中文**

**由 AI 主导开发的游戏引擎。** 原生 C++20 与 Vulkan，2D 与 3D 并重，采用 [MIT 协议](LICENSE)。

HaniyaEngine 为 AI Agent 完成整个游戏而设计：理解工程、编写代码、运行游戏、观察画面、定位问题、修复、验证，直到打包发行。人决定做什么、把握方向，并且随时可以亲自动手。

> **当前状态：0.1 开发预览。** 下文的 Agent 闭环已经能在一个完整的小游戏上跑通，但引擎还不能用于商业项目，详见[当前进度](#当前进度)。

## 为什么要 AI 原生

多数引擎是围绕“人坐在编辑器前”设计的。AI 在里面工作，要面对二进制资产和藏在面板里的设置，判断结果只能靠一张截图。它写得出代码，却不知道是哪段代码画错了那个像素，只能反复猜。

加一个对话框，或者包一层命令行，解决不了这个问题。引擎的每个系统本身都要能被 AI 读懂、操作和检验。HaniyaEngine 的设计由此而来：

- **AI 能独立完成全部工作。** 核心研发不依赖编辑器。编辑器留给想查看、调整和确认的人。
- **画面上的一切都能解释。** 从一个像素可以查到对象、网格、材质，以及创建它的那行代码。
- **结果靠验证，不靠假设。** 固定步模拟、脚本化输入和录制回放，让 AI 能检验自己的改动。
- **犯错的代价很低。** 报错指明文件和行号，热重载失败时，运行中的游戏保持原样。
- **引擎提供能力，不规定内容。** 组件、系统、几何、着色器和规则都由 AI 自己定义，做一种新玩法不应该需要改引擎源码。
- **上下文也是成本。** 只有一种脚本语言、一份自动生成的类型文件，输出结构化并支持批量操作，以减少 Token 消耗和调用次数。
- **不绑定服务商。** 接口就是读写 JSON 的命令行，能执行命令的 Agent 都能使用。

## Agent 开发闭环

以下步骤现在就能完成，大多通过 `haniya v2` 执行，不需要窗口或编辑器：

| 步骤 | AI 使用的能力 |
| --- | --- |
| 理解 | 运行 `haniya` 就能看到全部命令、工程结构和起步步骤；`describe` 以 JSON 列出模块、组件、系统和生成器，`dts` 返回准确的 TypeScript 接口，也可以只查一个词 |
| 创作 | TypeScript 编写玩法与内容，Slang 编写着色器，C++20 扩展承担重计算 |
| 运行 | `step` 按固定步推进，`input` 输入按键、鼠标和文字 |
| 观察 | `capture` 把画面渲染为 PNG，`audio` 报告触发过的音效 |
| 追溯 | `query` 从像素查到实体、网格、材质、深度和源码位置 |
| 修复 | `reload` 与 `shader` 替换运行中的代码，失败时返回诊断并保留旧版本 |
| 验证 | `recordStart`、`recordFinish` 与 `replay` 重跑一段过程，报告最早出现差异的那一步；`haniya test` 运行游戏自带的测试，失败时给出所在步、对象与数值 |
| 提速 | `haniya profile` 把一帧的耗时分到系统、脚本片段、绘制阶段与 GPU Pass，并指出最慢的部分 |
| 发行 | `haniya pack` 生成独立的文件夹与 ZIP，检查后在空目录中试运行 |

例如，AI 查询示例游戏中的一个像素，会得到如下结果（有删减）：

```json
{
  "op": "query",
  "pixel": [787, 360],
  "depth": 0.41402336955070496,
  "hit": {
    "mesh": "player_body",
    "material": "player_mat",
    "origin": {
      "member": "player",
      "system": "starter.bootstrap",
      "location": "src/main.ts:94:24"
    }
  }
}
```

这个位置就是创建玩家的那次 `ctx.spawn` 调用。用 `haniya scripts` 转译过的工程带有源码映射，位置直接指向 TypeScript 源码。发行包不含映射，此时给出 JavaScript 的位置，例如 `dist/main.js:117:24`。

## 支撑 AI 主导的能力

AI 要主导开发，就需要足够的创作空间，做出来的东西也必须经得起真实游戏的检验。引擎的其他部分都为此服务。

- **用代码自由创作。** 玩法、世界、几何、纹理、UI 和渲染都可以编程，追求 Three.js 那种让 AI 得心应手的直接。渲染只是其中一部分：几行着色器钩子就能改变画风，同时保留阴影、剔除和拾取；钩子不够用时，还有自定义 Pass 和 Compute。
- **代码是建模工具。** 目标是让 AI 用代码搭出的模型和地图，在构建后成为真正的模型和真正的地图：可以像导入的 `.glb` 一样选中、拖动和导出，重新生成时保留人工修改，玩家直接加载。模型已经做到，整张地图是当前的重点（M3）。
- **构建期优化。** 静态几何、纹理、天空光照和着色器在构建时生成，玩家不必承担生成的开销。其中几何与 CPU 生成的贴图已完成，其余在 M3 进行。
- **引擎只补 AI 缺的部分。** 渲染、物理、网络收发、后台线程这类能力由引擎提供；存档系统、联机同步、界面和玩法由 AI 编写。
- **原生运行。** 相机、光照、动画和玩法等必须实时计算的部分，由 C++20 与 Vulkan 1.3 执行。TypeScript 在开发时直接运行，发行构建时编译成机器码。

```text
┌──────────────────────────────────────────────────────────────┐
│ 4. 游戏项目     玩法、UI、关卡、生成规则、着色器             │
├──────────────────────────────────────────────────────────────┤
│ 3. 可选扩展包   物理、动画、导航、2D 工具                    │
├──────────────────────────────────────────────────────────────┤
│ 2. 开放内核     ECS、渲染、内容图、构建、观察                │
├──────────────────────────────────────────────────────────────┤
│ 1. 原生运行层   C++20、Vulkan 1.3、SDL3、Slang               │
└──────────────────────────────────────────────────────────────┘
```

AI 和人通常只在第 4 层工作。内核保持精简，大型系统以可选扩展包的形式加入。

## 当前进度

| 领域 | 状态 |
| --- | --- |
| TypeScript 运行时、热重载、C++ 扩展、输入、音频、文字 | 可用（M1） |
| 无窗口 Agent 闭环、独立打包 | 可用（M1） |
| 开放的几何、材质、着色器钩子、自定义 Pass、Compute 与氛围 | 可用（M2） |
| 用代码绘制纹理、数学与几何库、手柄、触摸、窗口与完整声音控制 | 可用（M2） |
| 第一批主流素材格式：PNG、JPEG、BMP、TGA、GIF、HDR、glTF、GLB、OBJ、WAV、OGG、MP3、FLAC、TTF、OTF | 可用（M2） |
| 抗锯齿、阴影设置、渲染缩放、步间平滑移动 | 可用（M2） |
| 强类型事件、玩家改键、文字输入、逐帧性能查询、游戏自动测试 | 可用（M2） |
| 保存即重载的预览窗口、风格化 3D 示例 | 可用（M2） |
| 增量构建、剥离静态生成器、场景文件 | 可用（M3） |
| 代码搭的地图成为真实地图、在预览窗口中直接编辑 | 可用（M3） |
| 发行构建把脚本编译成机器码 | 可用（打包的电脑需有 C 编译器） |
| 第三方代码包、文件与网络等基础接口 | 可用（M3） |
| 着色器预编译与材质烘焙、免编译开发包 | 可用（M3） |
| 物理、骨骼动画、导航与 2D 扩展包，由 AI 主导制作的完整小游戏 | 计划中（M4 前半） |
| 更多素材格式：其他图片格式、FBX 与 DAE 模型、流式音乐、视频 | 计划中（M3 至 M4，见[格式清单](Docs/Decisions/D-008-AssetFormats.md)） |
| 大世界、更多阴影类型、遮挡剔除、体积雾 | 计划中（M4 后半，见[能力清单](Docs/Decisions/D-009-CapabilityFirst.md)） |
| 人与 AI 共用的统一桌面编辑器 | 计划中（M5） |
| 完整的 2D 与 3D 代表游戏、v1.0 | 计划中（M6） |

AI 目前还不能查询物理状态。开发与硬件测试主要在 Windows 上进行，Linux 由 CI 使用软件 Vulkan 驱动构建和测试。

旧 v1 路径（Lua 脚本、raylib、现有桌面编辑器，以及 Harbor、Switchback、Glide、Orchard、Valley 样例）已经冻结，将在 M6 移除。计划见[路线图](Docs/Roadmap.md)，测试证据见[进度台账](Docs/Progress.md)。

## 快速体验

需要 CMake 3.24+、Python 3.9+、C++20 编译器（Windows 为 Visual Studio 2022）和支持 Vulkan 1.3 的驱动。首次配置会联网下载以 SHA-256 固定的依赖。

**1. 构建**

```powershell
cmake -S . -B build-vk -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=ON -DHANIYA_BUILD_PLAYER=ON -DHANIYA_GRAPHICS_TESTS=ON
cmake --build build-vk --config Release --parallel
```

**2. 打包并试玩示例游戏**

[Prism Drift](Samples/Games/Starter/src/main.ts) 是一个用 TypeScript 编写、带一个 C++ 扩展的街机小游戏。

```powershell
Copy-Item build-vk/extensions/Release/starter_ext.dll Samples/Games/Starter/Extensions
build-vk/Release/haniya.exe pack --out build-vk/pkg/Starter Samples/Games/Starter
& "build-vk/pkg/Starter/Prism Drift.exe"
```

**3. 像 AI 一样玩**

把下面的内容保存为 `build-vk/request.json`。它会开始游戏、向右移动 20 步、截图，再查询一个像素上是什么。

```json
{
  "viewport": [1280, 720],
  "ops": [
    { "op": "step", "count": 2 },
    { "op": "input", "keysDown": [44] },
    { "op": "step" },
    { "op": "input", "keysDown": [7] },
    { "op": "step", "count": 20 },
    { "op": "capture", "path": "build-vk/play.png" },
    { "op": "query", "x": 787, "y": 360 }
  ]
}
```

```powershell
build-vk/Release/haniya.exe v2 build-vk/pkg/Starter build-vk/request.json
```

`capture` 不会覆盖已有文件。再次运行前，请删除 `build-vk/play.png` 或换一个路径。

**4. 打开 3D 示例，边改边看**

[海湾灯节](Samples/Games/StylizedBay/src/main.ts) 是一个风格化 3D 游戏：代码生成的建筑、导入的模型、自定义的水面、天空与光照着色器，以及 10 万个 GPU 粒子。保存 `.ts` 或 `.slang` 文件后，窗口会自动重载。

```powershell
build-vk/Release/haniya.exe preview Samples/Games/StylizedBay
```

![海湾灯节](Docs/Images/StylizedBay/title.jpg)

**5. 修改游戏**

修改 `Samples/Games/Starter/src` 中的文件后，重新转译脚本，再重复第 2 步。

```powershell
build-vk/Release/haniya.exe scripts Samples/Games/Starter
```

**6. 不用本仓库，制作自己的游戏**

免编译开发包是一个文件夹，不需要编译器、Python 或 Node.js，用法见其[说明](Docs/Kit.md)。

```powershell
cmake --install build-vk --config Release --component Kit --prefix HaniyaKit
HaniyaKit/haniya.exe new MyGame
```

<details>
<summary>运行测试，或进行无图形构建</summary>

```powershell
ctest --test-dir build-vk -C Release --output-on-failure
```

Windows 无图形构建：

```powershell
cmake -S . -B build-c4 -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=OFF
cmake --build build-c4 --config Release --parallel
ctest --test-dir build-c4 -C Release --output-on-failure
```

Ubuntu 24.04 无图形构建（需要 `build-essential cmake python3`）：

```sh
cmake -S . -B build-c4 -DCMAKE_BUILD_TYPE=Release -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=OFF
cmake --build build-c4 --parallel 4
ctest --test-dir build-c4 --output-on-failure
```

Linux 图形构建需要的其他软件包见 [CI 配置](.github/workflows/native.yml)，更多 CMake 选项见[依赖边界](Docs/Contracts/Dependencies.md)。

</details>

## 文档

| 想做什么 | 阅读 |
| --- | --- |
| 作为 AI Agent 参与引擎开发 | [AGENTS.md](AGENTS.md)，然后是[交接文档](Docs/HANDOFF.md)和[执行手册](Docs/ImplementationPlan.md) |
| 用引擎做游戏 | [游戏编程指南](Docs/GameDevelopment.md) |
| 了解目标与架构 | [产品设计](Docs/HaniyaEngine.md)、[技术方案](Docs/TechnicalDesign.md)、[架构](Docs/Architecture.md) |
| 查阅脚本与扩展接口 | [脚本](Docs/Contracts/Script.md)、[扩展](Docs/Contracts/Extensions.md)、[渲染器](Docs/Contracts/Renderer.md) |
| 浏览全部文档 | [文档索引](Docs/README.md) |

## 仓库目录

| 路径 | 内容 |
| --- | --- |
| `Engine/` | 核心模块：ECS、脚本、渲染、GPU、内容、文字与运行时 |
| `Authoring/` | 对象身份、层级、人工覆盖与编辑历史 |
| `Apps/` | 播放器、`haniya` 命令行与已冻结的 v1 编辑器 |
| `Samples/Games/Starter/` | 新架构的示例游戏 |
| `Samples/Games/StylizedBay/` | 风格化 3D 示例 |
| `Tools/`、`Tests/`、`cmake/` | 构建与打包工具、测试、固定版本的依赖 |
| `Docs/` | 设计、决策、路线图、契约与进度 |

## 许可证

HaniyaEngine 采用 [MIT 协议](LICENSE)。第三方组件及其许可证见 [ThirdParty.md](ThirdParty.md)。
