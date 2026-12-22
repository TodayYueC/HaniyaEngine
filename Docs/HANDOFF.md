# HaniyaEngine 交接 · 2026-12-22

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M2-C` 第 6 轮审查修复已完成并验证，严格停在 `M2-D` 前等待复审

- **分支与提交链（`main`）**：
  - `08e92b3` · `M1` 门禁收敛修复（`M1` 门禁已正式通过，见 [M1Report.md](Contracts/M1Report.md)）
  - `ca8fc1e`..`038bdc3` · `M2` 第 1 波（前置 VVL + `M2-A` 开放几何/纹理/缓冲 + `M2-B` 双层着色 + 第 4 轮审查修复；其中 `038bdc3` 含 `ShaderCommon.hpp` 156 行去重、先完整解析再提交 `jsUpdateMesh` 与 `ShaderDataTests.cpp`）
  - `6b430b1` · `M2-C1`：`haniya_gpu` `binding 3` 存储图像无绑定槽、`storageBindless(tex, mip, layer)` 延迟销毁 2D 视图、显式 `useStorage()`、主深度 `gpu::Sampled`、升级版 `PassGraph.{hpp,cpp}`（环检测/同 Pass 读写冲突/死 Pass 裁剪保持久化副作用/`TexturePool` 别名复用）与 `DeviceCache::ensureTexture`/`ensureBuffer`
  - `e791f95` · `M2-C2`：声明式 `GraphicsPass`/`ComputePass`/命名离屏 RT（`Pipeline.hpp`/`PassCompiler`/`PassBinding`/`CustomPasses`）与默认氛围底座 `std::optional<Atmosphere>`（默认 `std::nullopt` 兼容旧路径；HDR `RGBA16F`、`AgX`/`ACESFilmic`/`Neutral`/`None`、半分辨率 Bloom、距离/高度雾跳过 `canvas`、脏键缓存 IBL 金字塔、1D `N×1` / 3D `N²×N` strip LUT、`ibl`/`atmosphere` 烘焙进 `BakedShaders.inc`）
  - `96625ee` · `M2-C3`：TS `setAtmosphere`/`setRenderPipeline` 与 `compileShader` `compute`/`pass`/`storageTextures`（`PipelineTypes.hpp`/`AtmosphereParse.cpp`/`PipelineParse.cpp`/`PipelineDts.cpp`，零 `\bany\b`）、`Session`/`VulkanObservation`/`V2Command`/`V2VulkanPlayer` 接入、`RenderGraph`/`Atmosphere`/`BakedDraw`/`ScriptM2CTests` 验收、第 5 轮轻微清理（`Resources.hpp` 去重 `bytesPerTexel`、`ShaderDataTests` 非规格化 `0x0200`）与文档同步
  - `3e49f4e` · 第 6 轮 6 项 `[警告]`：AgX 补 2.2 EOTF、缩放目标的 `source(uv)`（含旧 `EffectSource`）、后段 Pass 存在时 `canvas` 最后绘制、同 Pass 采样 + 存储读取冲突、氛围参数校验前移并补齐、线性目标 `AfterPost` 用 `RGBA16F`；回归测试见 `PassCompositionTests.cpp`/`AtmosphereTests.cpp`/`RenderGraphTests.cpp`，均确认在旧代码上失败
  - 收敛提交 `Clean up M2-C bindings, tests, and docs` · 8 项 `[建议]`：代码、测试去重与文档校准（明细见 [Progress.md](Progress.md)）
- **最新已验证结果（2026-12-22）**：
  - Windows MSVC 2022 Release：`build-c4` **59/59**（12.39 s，0 跳过）；`build-vk` 16 项串行回归 **16/16**（63.97 s，双适配器 RTX 4070 SUPER + Intel UHD 770，GPU 测试在 VVL + `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1` 下 **0 错误 0 警告**）。
  - `Tools/BuildTs.py --check` **4/4**；`Tools/PackV2.py --verify`：`Starter.zip` 4,041,843 B，`player.exe` 7,953,408 B，28 文件，`firstPresentMs = 737.06 ms`，零 `*slang*` 文件。
  - WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（1.73 s，零 `_deps`）、headless 核心 5 项 **5/5**（1.24 s）、50 个公开头及 V2 桥接头 `-Wall -Wextra -Wpedantic -Werror -fsyntax-only` 全过；`Engine/Renderer` 源文件（除需烘焙产物的 `Baked.cpp`）与本轮 GPU 测试源仅做语法检查，未在 Linux 链接或运行 Vulkan 测试。
- **未测项**：`GlCompat`（无本机构建，交由 CI）、原生 Ubuntu 24.04 硬件（交由 CI）、人工可见桌面窗口长时手测。

## 下一位 Agent 的第一条具体动作

> **审查停点**：`M2-C`（3 个实现提交 + 2 个第 6 轮修复提交）已全部完成并推送，**当前严格停在 `M2-D` 之前等待复审**。

审核员确认通过后，按 [ImplementationPlan.md](ImplementationPlan.md) 第 3 节启动 **`M2-D`**（`DataTexture`/`CanvasTexture`/`Shader-to-Texture`、TS 数学库与常用几何原语，严禁抢跑 `M2-E..F`）。

## 纠偏警报记录与工作区

- **`M2-C` 触发警报**：`A1`（文件膨胀）→ 拆分 `CustomPasses.cpp` → `PassBinding.cpp`（373 行）+ `CustomPasses.cpp`（394 行）、`PipelineParse.cpp` → `AtmosphereParse.cpp`（149 行）+ `PipelineParse.cpp`（346 行）、`AtmosphereTests.cpp` → `AtmosphereIblLutTests.cpp`（227 行）+ `AtmosphereTests.cpp`（297 行）；本轮 26 个新文件最大 394 行（均 ≤ 400 行）。
- **第 6 轮触发警报**：`A1` → `Renderer.cpp` 在 `M2-C` 中由 1,102 增至 1,253 行（当时漏记），本轮原样外提 `Materials.cpp`（82 行）与 `ViewMath.{hpp,cpp}`（13 + 164 行）后为 1,025 行，仍高于 800 行警戒线，主体是 `record()`。
- **本轮发现、未改（超出审查范围）**：① `haniya v2` 的 `op: "viewport"` 重建观察器后只恢复 `env`，不恢复已设置的 `atmosphere`/`pipeline`；② 无氛围且没有 Pass 采样场景时，自定义 Pass 直接写 `UNORM` 目标而不做 gamma 编码，同一 Pass 在走中间纹理时会被编码，颜色不一致。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录；Windows 严禁并发跑两个 MSBuild `--parallel`，须顺序执行）；`Tools/ts/node_modules/` 已入 `.gitignore`。
