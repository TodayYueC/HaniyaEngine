<p align="center">
  <img alt="HANIYA 开源 2D / 3D 游戏引擎" src="Docs/Images/Showcase/banner.jpg" width="100%">
</p>

<h1 align="center">HaniyaEngine</h1>

<p align="center">
  <strong>面向 AI 开发的开源 2D / 3D 游戏引擎</strong><br>
  使用 TypeScript 创作，由 C++20 与 Vulkan 原生运行
</p>

<p align="center">
  <a href="LICENSE"><img alt="许可证：MIT" src="https://img.shields.io/badge/license-MIT-blue.svg"></a>
  <img alt="平台：Windows 与 Linux" src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-lightgrey.svg">
  <img alt="图形接口：Vulkan 1.3" src="https://img.shields.io/badge/graphics-Vulkan%201.3-red.svg">
  <img alt="状态：0.1 开发预览" src="https://img.shields.io/badge/status-0.1%20preview-orange.svg">
</p>

<p align="center">
  <a href="README.md">English</a> · <strong>简体中文</strong>
</p>

<table>
  <tr>
    <td width="50%"><img alt="像素风 2D 场景：月夜、灵狐、暗影怪与挂满灯笼的古树" src="Docs/Images/Showcase/moon-fox.png"></td>
    <td width="50%"><img alt="写实 3D 场景：森林小溪" src="Docs/Images/Showcase/forest-brook.jpg"></td>
  </tr>
</table>

<p align="center"><sub>以上场景均由 HaniyaEngine 渲染。左：带动态光照的 2D 像素场景；右：写实 3D 场景。<br>场景使用了 <a href="https://polyhaven.com">Poly Haven</a> 的 CC0 扫描素材。</sub></p>

## 简介

HaniyaEngine 是一款轻量的原生游戏引擎，支持 AI Agent 独立完成游戏开发的全过程：编写代码、运行游戏、查看画面、定位问题、测试和打包。引擎功能均提供命令行接口，可以接入任何能执行命令的 AI 工具。

开发者也可以使用预览窗口实时查看效果，并直接调整场景。

## 目录

- [核心特性](#核心特性)
- [功能列表](#功能列表)
- [快速开始](#快速开始)
- [代码示例](#代码示例)
- [示例项目](#示例项目)
- [开发进度](#开发进度)
- [从源码构建](#从源码构建)
- [文档](#文档)
- [参与贡献](#参与贡献)
- [许可证](#许可证)

## 核心特性

- **完整的 AI 开发流程**：命令使用 JSON 输入输出，无需打开窗口即可推进游戏、模拟输入、截图、测试和打包。
- **画面可追溯**：从画面上的任意像素，可以查到对应的物体、材质和源码行。
- **自由的程序化创作**：几何、贴图、材质、天空、光照和后处理都可以用代码编写，创作方式与 Three.js 相近。
- **统一的内容管线**：代码生成的模型和地图会在构建时转换为普通资产，可以选中、移动、更换材质和导出 `.glb`。重新生成时保留手工修改。
- **原生运行性能**：模型、贴图和着色器在构建时准备完成，TypeScript 在发行时编译为机器码。
- **开放的渲染系统**：可以用少量着色器代码改变画风，也可以编写自定义 Pass、Compute 或原生 Vulkan 扩展。
- **轻量易用**：开发包约 170 MB，无需安装编译器、Python 或 Node.js。模板游戏打包后约 7 MB。

## 功能列表

| 类别 | 功能 |
| --- | --- |
| **游戏逻辑** | TypeScript、实体组件系统、固定步模拟、事件、npm 纯计算包、C++20 扩展 |
| **渲染** | PBR 材质、实例化、GPU 剔除、自动 LOD、平行光阴影、环境光照、雾、泛光、调色、TAA、MSAA、渲染缩放 |
| **着色器** | Slang、着色器钩子、完整着色器、自定义 Pass、Compute、多渲染目标、3D 纹理、模板测试、像素读回 |
| **程序化内容** | 几何生成、2D 画布、SDF、挤出、车削、随机数种子、构建期烘焙、运行时生成 |
| **场景编辑** | 选中、移动、旋转、缩放、复制、删除、撤销，支持窗口与命令两种操作方式 |
| **网络** | 可靠与不可靠消息、WebSocket、HTTP、无窗口服务端、弱网模拟 |
| **输入** | 键盘、鼠标、手柄、触摸、按键设置、中文输入法 |
| **音频** | 音效与音乐播放、3D 空间音频、程序化声音合成 |
| **系统** | 存档、后台线程、资源按需加载、窗口与画质设置 |
| **调试与测试** | 热重载、自动测试、录制与回放、CPU 与 GPU 性能分析 |
| **发行** | 一键打包、许可证收集、完整性校验、自动试运行 |

### 支持的素材格式

| 类型 | 格式 |
| --- | --- |
| **模型** | glTF、GLB、FBX、OBJ、COLLADA |
| **图片** | PNG、JPEG、WebP、BMP、TGA、GIF、SVG、PSD、HDR、OpenEXR、DDS、KTX、KTX2 |
| **音频** | WAV、Ogg Vorbis、MP3、FLAC |
| **字体** | TTF、OTF、TTC、WOFF、WOFF2、BMFont |

## 快速开始

### 环境要求

- Windows 或 Linux，64 位
- 支持 Vulkan 1.3 的显卡与驱动

### 1. 获取开发包

打开 [GitHub Actions](https://github.com/TodayYueC/HaniyaEngine/actions/workflows/native.yml) 中一次成功的构建，登录后在 Artifacts 中下载：

- Windows：`HaniyaEngine-windows-2022`
- Linux：`HaniyaEngine-ubuntu-24.04`（解压后需恢复可执行权限）

也可以[从源码构建](#从源码构建)。

### 2. 创建项目

在开发包目录中运行以下命令。添加 `--template 2d` 可创建 2D 项目。

```powershell
./haniya new MyGame
```

### 3. 启动预览

保存代码、着色器或场景后，预览窗口会自动更新。按 `F6` 可以编辑场景。

```powershell
./haniya preview MyGame
```

### 4. 测试与打包

```powershell
./haniya test MyGame
```

```powershell
./haniya pack --out Out/MyGame MyGame
```

打包结果包含可直接运行的文件夹和 ZIP。安装 C 编译器后，打包时会将脚本编译为机器码。

### 使用 AI 开发

让 AI Agent 运行 `haniya`，即可获取命令说明、项目结构和示例位置。新项目中附带供 AI 阅读的 `AGENTS.md`。

## 代码示例

以下代码创建一个模型和一张地图，并让中间的塔持续旋转：

```ts
import { Quat, Transform, defineAsset, defineMaterial, defineScene, defineSystem, gen, geometry } from "@haniya/engine";

const tower = defineAsset("tower", () => gen.mesh(geometry.merge([
  geometry.box({ width: 2, height: 4, depth: 2 }),
  geometry.transform(geometry.cylinder({ radiusBottom: 1.6, radiusTop: 0, height: 1.8 }), { position: [0, 2.9, 0] }),
])));

const stone = defineMaterial("stone", { baseColor: [0.55, 0.6, 0.7, 1], roughness: 0.8 });

defineScene("yard", (scene) => {
  for (let i = 0; i < 5; i++) {
    scene.add(`tower${i}`, { mesh: tower, material: stone, position: [(i - 2) * 5, 0, -8] });
  }
  scene.add("camera", { lens: {}, position: [0, 5, 12] });
  scene.add("sun", {
    light: { kind: "directional", intensity: 1 },
    rotation: Quat.fromAxisAngle([1, 0.4, 0], -0.9),
  });
});

defineSystem({
  name: "game.spin",
  writes: [Transform],
  run(ctx) {
    const tower = ctx.sceneObject("yard", "tower2")!;
    const angle = Number(ctx.tick) * ctx.dt;
    ctx.set(tower, Transform, { rotation: Quat.fromAxisAngle([0, 1, 0], angle) });
  },
});
```

AI Agent 可以通过 JSON 请求运行游戏、截图并查询像素：

```json
{
  "viewport": [1280, 720],
  "ops": [
    { "op": "step", "count": 30 },
    { "op": "capture", "path": "shot.png" },
    { "op": "query", "x": 640, "y": 480 }
  ]
}
```

```powershell
./haniya v2 MyGame request.json
```

查询结果包含物体、材质和源码位置（节选）：

```json
{
  "mesh": "tower",
  "material": "stone",
  "origin": {
    "member": "tower2",
    "location": "src/main.ts:12:81"
  }
}
```

## 示例项目

| 项目 | 说明 |
| --- | --- |
| [StylizedBay](Samples/Games/StylizedBay) | 海湾灯节：完整的风格化 3D 游戏，包含自定义水面、天空、光照和 GPU 粒子 |
| [Starter](Samples/Games/Starter) | 2D 街机小游戏，包含 C++ 扩展 |
| [Together](Samples/Basics/Together) | 联机游戏，支持断线重连 |
| [EndlessMap](Samples/Basics/EndlessMap) | 使用后台线程生成的无限地图 |
| [LanternHall](Samples/Basics/LanternHall) | 使用自定义渲染流程实现的多光源场景 |
| [InkCartoon](Samples/Basics/InkCartoon) | 描边与平涂卡通渲染 |

更多示例见 [Samples/Basics](Samples/Basics)。

## 开发进度

当前版本为 **0.1 开发预览**。接口可能发生变化，暂不建议用于商业项目。

| 里程碑 | 主要内容 | 状态 |
| --- | --- | --- |
| **M1** | TypeScript 运行时、热重载、C++ 扩展、独立打包 | 已完成 |
| **M2** | 开放渲染、程序化创作、输入、音频、预览窗口 | 已完成 |
| **M3** | 内容构建、场景编辑、脚本编译、网络、存档、开发包 | 验收中 |
| **M4** | 物理、骨骼动画、寻路、2D 工具、预制体、大世界、高级光影、视频 | 计划中 |
| **M5** | 桌面编辑器 | 计划中 |
| **M6** | 代表作品、稳定性、平台发行、v1.0 | 计划中 |

**已知限制**

- 暂不支持物理与骨骼动画，点光和聚光暂不支持阴影，均计划在 M4 提供。
- Windows 是主要开发平台。Linux 目前仅在软件渲染环境中测试。
- 集成显卡在高分辨率下的性能仍在优化。

完整计划见[路线图](Docs/Roadmap.md)，测试记录见[开发进度](Docs/Progress.md)。

## 从源码构建

### 依赖

- CMake 3.24 或更高版本
- Python 3.9 或更高版本
- 支持 C++20 的编译器（Windows 使用 Visual Studio 2022）

首次配置时会自动下载固定版本的第三方依赖。

### 编译

```powershell
cmake -S . -B build-vk -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=ON -DHANIYA_BUILD_PLAYER=ON -DHANIYA_GRAPHICS_TESTS=ON
```

```powershell
cmake --build build-vk --config Release --parallel
```

### 生成开发包

```powershell
cmake --install build-vk --config Release --component Kit --prefix HaniyaKit
```

### 运行测试

```powershell
ctest --test-dir build-vk -C Release --output-on-failure
```

Linux 所需的软件包和构建选项见 [CI 配置](.github/workflows/native.yml)。

## 文档

| 文档 | 内容 |
| --- | --- |
| [游戏编程指南](Docs/GameDevelopment.md) | 从创建项目到打包的完整说明 |
| [脚本接口](Docs/Contracts/Script.md) | TypeScript 运行时与接口 |
| [系统接口](Docs/Contracts/Outside.md) | 文件、网络、后台任务与声音 |
| [渲染器](Docs/Contracts/Renderer.md) | 材质、着色器与渲染流程 |
| [场景编辑](Docs/Contracts/Editing.md) | 预览窗口与编辑命令 |
| [素材导入](Docs/Contracts/Import.md) | 格式支持与导入规则 |
| [C++ 扩展](Docs/Contracts/Extensions.md) | 原生扩展接口 |
| [架构](Docs/Architecture.md) | 模块划分与依赖关系 |

全部文档见[文档索引](Docs/README.md)。

## 参与贡献

欢迎通过 [Issues](https://github.com/TodayYueC/HaniyaEngine/issues) 报告问题或提出建议。参与引擎开发前，请阅读 [AGENTS.md](AGENTS.md) 中的开发规范。

## 许可证

HaniyaEngine 使用 [MIT 许可证](LICENSE)。第三方组件的许可证见 [ThirdParty.md](ThirdParty.md)。
