# HaniyaEngine 交接 · 2026-12-18

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M2-C` 全部完成并验证，严格停在 `M2-D` 前等待审查

- **分支与提交链（`main`）**：
  - `08e92b3` · `M1` 门禁收敛修复（`M1` 门禁已正式通过，见 [M1Report.md](Contracts/M1Report.md)）
  - `ca8fc1e`..`038bdc3` · `M2` 第 1 波（前置 VVL + `M2-A` 开放几何/纹理/缓冲 + `M2-B` 双层着色 + 第 4 轮审查修复；其中 `038bdc3` 含 `ShaderCommon.hpp` 156 行去重、先完整解析再提交 `jsUpdateMesh` 与 `ShaderDataTests.cpp`）
  - `6b430b1` · `M2-C1`：`haniya_gpu` `binding 3` 存储图像无绑定槽、`storageBindless(tex, mip, layer)` 延迟销毁 2D 视图、显式 `useStorage()`、主深度 `gpu::Sampled`、升级版 `PassGraph.{hpp,cpp}`（环检测/同 Pass 读写冲突/死 Pass 裁剪保持久化副作用/`TexturePool` 别名复用）与 `DeviceCache::ensureTexture`/`ensureBuffer`
  - `e791f95` · `M2-C2`：声明式 `GraphicsPass`/`ComputePass`/命名离屏 RT（`Pipeline.hpp`/`PassCompiler`/`PassBinding`/`CustomPasses`）与默认氛围底座 `std::optional<Atmosphere>`（默认 `std::nullopt` 兼容旧路径；HDR `RGBA16F`、`AgX`/`ACESFilmic`/`Neutral`/`None`、半分辨率 Bloom、距离/高度雾跳过 `canvas`、脏键缓存 IBL 金字塔、1D `N×1` / 3D `N²×N` strip LUT、`ibl`/`atmosphere` 烘焙进 `BakedShaders.inc`）
  - 本提交 · `M2-C3`：TS `setAtmosphere`/`setRenderPipeline` 与 `compileShader` `compute`/`pass`/`storageTextures`（`PipelineTypes.hpp`/`AtmosphereParse.cpp`/`PipelineParse.cpp`/`PipelineDts.cpp`，零 `\bany\b`）、`Session`/`VulkanObservation`/`V2Command`/`V2VulkanPlayer` 接入、`RenderGraph`/`Atmosphere`/`BakedDraw`/`ScriptM2CTests` 验收、第 5 轮轻微清理（`Resources.hpp` 去重 `bytesPerTexel`、`ShaderDataTests` 非规格化 `0x0200`）与文档同步
- **最新已验证结果**：
  - Windows MSVC 2022 Release：`build-c4` **59/59**（27.39 s，0 跳过，`ScriptTypecheck` 通过）；`build-vk` 16 项串行回归（`Dependencies`/`BuildInventory`/`Gpu`/`Rhi`/`Renderer`/`InFlight`/`BakedVariants`/`BakedDraw`/`Observation`/`OpenRenderer`/`DualLayerShader`/`RenderGraph`/`Atmosphere`/`V2VulkanCommand`/`V2Starter`/`Export`）**16/16**（67.31 s，`RenderGraph`/`Atmosphere`/`OpenRenderer`/`DualLayerShader`/`BakedDraw` 覆盖 RTX 4070 SUPER + Intel UHD 770 双适配器，且全部 GPU 测试在 VVL + `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1` 下 **0 错误 0 警告**）。
  - `Tools/BuildTs.py --check` **4/4**（`Tests/Fixtures/V2Smoke` 与 `Samples/Games/Starter` × `build-c4`/`build-vk`）。
  - `Tools/PackV2.py --verify` 打包 `Starter.zip`（4,041,351 B，`player.exe` 7,952,384 B，28 文件，`firstPresentMs = 690.70 ms`，包内零 `*slang*` 文件，`player` 保持零 Slang 依赖）。
  - WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（1.08 s，零 `_deps`）；headless 核心 5 项（`OpenRender`/`Dependencies`/`ScriptHost`/`Extensions`/`V2Runtime`）**5/5**（0.78 s）。
- **未测项**：`GlCompat`（无本机构建，交由 CI）、原生 Ubuntu 24.04 硬件（交由 CI）、人工可见桌面窗口长时手测。

## 下一位 Agent 的第一条具体动作

> **审查停点**：`M2-C`（3 个独立提交）已全部完成并推送，**当前严格停在 `M2-D` 之前等待审查**。

审核员确认通过后，按 [ImplementationPlan.md](ImplementationPlan.md) 第 3 节启动 **`M2-D`**（`DataTexture`/`CanvasTexture`/`Shader-to-Texture`、TS 数学库与常用几何原语，严禁抢跑 `M2-E..F`）。

## 纠偏警报记录与工作区

- **`M2-C` 触发警报**：`A1`（文件膨胀）→ 拆分 `CustomPasses.cpp` → `PassBinding.cpp`（373 行）+ `CustomPasses.cpp`（394 行）、`PipelineParse.cpp` → `AtmosphereParse.cpp`（149 行）+ `PipelineParse.cpp`（346 行）、`AtmosphereTests.cpp` → `AtmosphereIblLutTests.cpp`（227 行）+ `AtmosphereTests.cpp`（295 行）；本轮 26 个新文件最大 394 行（均 ≤ 400 行）。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录；Windows 严禁并发跑两个 MSBuild `--parallel`，须顺序执行）；`Tools/ts/node_modules/` 已入 `.gitignore`。
