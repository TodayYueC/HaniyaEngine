# HaniyaEngine

**AI Native · Open Core · Compile-Time Materialization · Native Performance · MIT Open Source**

HaniyaEngine 是一款采用 [MIT](LICENSE) 协议开源、面向 AI 原生开发、个人与小型团队的现代原生 2D / 3D 游戏引擎。

> **核心理念**：开发时像 Three.js 一样用代码自由创作（几何、纹理、光影与渲染风格）；构建时把能固化的部分实体化与烘焙为普通原生资产；运行时以 Vulkan 1.3 原生性能稳定执行；在编辑器中让程序化产物与普通 `.glb` 模型无缝融合、自由拖动修改。

---

## 当前状态（诚实口径）

**当前处于 0.1 开发预览与 `v1 冻结 → v2 重构` 阶段，尚未达到商业发行标准。**

- **已沉淀的 v2 原生底座（`M0` / `b893365`，零 Lua 依赖，17,686 行 C++20）**：ECS 运行时与固定步调度（`World`）、SDL3 平台层（`Platform`）、Vulkan 1.3 薄 RHI（`Gpu`，volk/VMA/Slang/Bindless/Compute）、现代渲染器内核（`Renderer`）、FreeType + HarfBuzz SDF 文字（`Text`）、无设备规范化导入与内容图（`Assets`/`Import`/`Content`/`contentc`）、作者身份与覆盖模型（`Authoring`）。
- **尚未完成的 v2 关键能力**：TypeScript 运行时（取代已冻结的 Lua 过渡模块 `Engine/GameAPI`）、v2 接入 `player` 与交互原语、双层开放渲染契约、构建期几何与渲染/光影双烘焙、可选扩展包、统一桌面编辑器。
- **旧 v1 单场景路径（已冻结作参考）**：包含 5 个旧样例（`Harbor`、`Switchback`、`Glide`、`Orchard`、`Valley`）、raylib 桌面预览与 `Tools/Export.py` 导出，不再投入新功能，将在 `M6` 统一清理。旧命令参考见 [V1 契约](Docs/Contracts/V1.md)。

## 四层架构与技术栈

```text
┌──────────────────────────────────────────────────────────────┐
│ 4. 游戏项目层   玩法、专属 UI、关卡、生成规则、Shader（AI/人） │
├──────────────────────────────────────────────────────────────┤
│ 3. 可选扩展包   Packages/：物理、动画、导航、UI、高级几何等    │
├──────────────────────────────────────────────────────────────┤
│ 2. 开放引擎内核 ECS、原语、双层开放渲染、内容图、构建器、感知  │
├──────────────────────────────────────────────────────────────┤
│ 1. 原生运行层   C++20、Vulkan 1.3、SDL3、Slang、内存与线程    │
└──────────────────────────────────────────────────────────────┘
```

- **引擎核心**：C++20 / CMake
- **图形与着色**：SDL3 + 自有薄 RHI (`haniya_gpu`) + Vulkan 1.3+ + Slang（OpenGL 仅作显式兼容路径）
- **主力脚本/创作语言（v2，M1 起）**：TypeScript（构建期转译 + 轻量嵌入式 JS 运行时，单一 `.d.ts` 契约）
- **高性能原生扩展**：C++20 项目级扩展（`Extensions/<Name>/`，版本化 C ABI，无需修改 `Engine/` 源码）

## 文档导航

完整权威层级与索引见 **[Docs/README.md](Docs/README.md)**。

| 想做什么 | 入口文档 |
| --- | --- |
| AI Agent 接手开发 | [AGENTS.md](AGENTS.md) → [Docs/HANDOFF.md](Docs/HANDOFF.md) → [Docs/ImplementationPlan.md](Docs/ImplementationPlan.md) |
| 理解产品目标与四层边界 | [Docs/HaniyaEngine.md](Docs/HaniyaEngine.md) · [D-006](Docs/Decisions/D-006-OpenCoreAndTypeScript.md) |
| 阅读六大核心技术方案分析 | [Docs/TechnicalDesign.md](Docs/TechnicalDesign.md) |
| 查看 `M0 → v1.0` 全周期演进路线 | [Docs/Roadmap.md](Docs/Roadmap.md) |
| 核对已实测的真实进度与缺口 | [Docs/Progress.md](Docs/Progress.md) |
| 查阅长期架构不变量（A2.0） | [Docs/Architecture.md](Docs/Architecture.md) |
| 查阅编程模型、资产、构建与编辑器目标 | [GameDevelopment](Docs/GameDevelopment.md) · [Assets](Docs/Assets.md) · [Build](Docs/Build.md) · [EditorDesign](Docs/EditorDesign.md) |
| 查阅第三方依赖与许可证 | [ThirdParty.md](ThirdParty.md) · [LICENSE](LICENSE) |

## 构建与测试（当前 `M0` 基线）

需要 **CMake ≥ 3.24**、**Python ≥ 3.9**、**C++20 编译器**（Windows 为 VS 2022）。首次配置联网拉取 SHA-256 固定的依赖；GPU 测试需要支持 Vulkan 1.3 的驱动，无设备时自动跳过。

```powershell
# 1. 无图形/工具构建（Base + World + Import + Content + contentc）
cmake -S . -B build-c4 -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=OFF
cmake --build build-c4 --config Release --parallel
ctest --test-dir build-c4 -C Release --output-on-failure

# 2. 仅 Vulkan 构建（现代渲染底座，v2 主力验证目录）
cmake -S . -B build-vk -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=ON -DHANIYA_BUILD_PLAYER=ON -DHANIYA_GRAPHICS_TESTS=ON
cmake --build build-vk --config Release --parallel
ctest --test-dir build-vk -C Release --output-on-failure
```

Ubuntu 24.04（需安装 `build-essential cmake python3` 及桌面依赖）：

```sh
cmake -S . -B build-c4 -DCMAKE_BUILD_TYPE=Release -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=OFF
cmake --build build-c4 --parallel 4
ctest --test-dir build-c4 --output-on-failure
```

更多 CMake 开关与依赖守卫见 [Docs/Contracts/Dependencies.md](Docs/Contracts/Dependencies.md)；旧 v1 桌面预览、CLI 与导出命令见 [Docs/Contracts/V1.md](Docs/Contracts/V1.md)。

## 仓库目录

- `Engine/`：v2 核心 C++20 模块（`Base`、`Schema`、`Platform`、`Gpu`、`World`、`Systems`、`Render`、`Renderer`、`Text`、`Assets`、`Import`、`Content`；`GameAPI` 为已冻结 Lua 过渡模块；根目录残余旧 v1 文件已冻结）。
- `Authoring/`：v2 身份、层级、覆盖、事务与日志。
- `Apps/`：播放器、CLI 观察入口与旧编辑器（v2 接入 `player` 从 `M1-C` 开始）。
- `Graphics/`、`Audio/`、`Compatibility/`：旧 v1 兼容与音频/图形支持。
- `Samples/`：旧 v1 5 样例（冻结）与过渡 Lua 模块示例（`Samples/Games/`）。
- `Tests/`、`Tools/`、`cmake/`：契约测试、构建与导出工具、固定哈希依赖配置。
- `Docs/`：设计总纲、方案分析、ADR、路线图、执行手册、契约与交接文档。

## 许可证

项目自有源码采用 [MIT License](LICENSE)。第三方组件及各自授权与归属见 [ThirdParty.md](ThirdParty.md)。
