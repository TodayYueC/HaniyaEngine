# HaniyaEngine 交接 · 2026-12-18

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M2` 第 1 波（前置 VVL + `M2-A` + `M2-B`）已完成，停在 `M2-C` 前等待审查

- **分支与提交链（`main`）**：
  - `08e92b3` · `M1` 门禁收敛修复（`M1` 门禁已正式通过，见 [M1Report.md](Contracts/M1Report.md)）
  - `ca8fc1e` · `M2` 前置 VVL 守卫（`haniya v2 --validation/--require-validation`、`V2VulkanCommand`/`V2Starter` 挂 VVL + 3 条 `08e92b3` 小建议）
  - `da94689` · `M2-A` 开放几何/纹理/缓冲契约（灵活 `VertexLayout` + 局部更新、8 种 `PixelFormat`/`Cube`/`2DArray`/RT/Storage、通用 `GpuBuffer`、原地 `replace(Texture/Material)`、TypedArray 绑定与严格 `.d.ts`）
  - 本提交 · `M2-B` 双层着色契约（完整 PBR 贴图槽、命名 Uniform Block 无 `float[4]` 上限、自定义纹理与只读 SSBO、完整管线状态、`displacementBounds`、`vertex`/`surface`/`light`/`sky`/`fog` 钩子 + `vsMain`/`fsMain` 逃生舱、`line N:C:` 诊断与回滚、`haniya v2` `shader`/`env` op 与文档同步）
- **最新已验证结果**：
  - Windows MSVC 2022 Release：`build-c4` **59/59**（8.38 s）；`build-vk` **85/85**（119.77 s，0 失败、0 跳过），其中 `Gpu`/`Rhi`/`Renderer`/`InFlight`/`OpenRenderer`/`DualLayerShader`/`Window`/`Observation`/`V2VulkanCommand`/`V2Starter` 全部启用真实 VVL + 同步校验且 **0 错误 0 警告**（`DualLayerShader` 通过 RTX 4070 SUPER 与 Intel UHD 770 双适配器）。
  - `Tools/BuildTs.py --check` 4/4 通过（`Tests/Fixtures/V2Smoke` 与 `Samples/Games/Starter` × `build-c4`/`build-vk`）。
  - `Tools/PackV2.py --verify` 打包 `Starter.zip`（3,903,478 B，`player.exe` 7,604,736 B，28 文件，`firstPresentMs = 799.85 ms`，包内零 `*slang*` 文件，`player` 保持零 Slang 编译器依赖）。
  - WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（0.98 s，零 `_deps`）；headless 核心 5 项（`OpenRender`/`Dependencies`/`ScriptHost`/`Extensions`/`V2Runtime`）**5/5**（0.34 s）。
- **未测项**：`GlCompat`（无本机构建目录，仅静态核查、交由 CI 验证）、原生 Ubuntu 24.04 硬件（交由 CI）、人工可见桌面窗口长时手测。

## 下一位 Agent 的第一条具体动作

> **审查停点**：`M2` 第 1 波（前置 VVL + `M2-A` + `M2-B`）已完成并推送，**当前严格停在 `M2-C` 之前等待审查**。

审核员确认第 1 波通过后，按 [ImplementationPlan.md](ImplementationPlan.md) 第 3 节启动 **`M2-C`**（轻量声明式 `GraphicsPass`/`ComputePass`/离屏命名 RT + HDR `RGBA16F` + AgX/Bloom + IBL 预过滤金字塔，严禁提前抢跑 `M2-D..F` 之外的特性）。

## 纠偏警报记录与工作区

- **`M2` 第 1 波触发警报**：`A1`（文件膨胀）→ 拆分 `Engine/Renderer/Renderer.cpp`（1,607 → 1,102 行）至 `DeviceObjects.hpp`/`DeviceUpload.cpp`/`TextureUpload.cpp`/`MaterialPipelines.cpp`/`RendererInternal.hpp`，并将新文件按职责拆分为 `Validation.cpp`/`ShaderHooks.hpp`/`ShaderHookEntries.hpp`/`MaterialParse.cpp`/`ShaderParse.cpp`/`DualLayerShaderTests.cpp`/`MaterialContractTests.cpp`（全部新文件均 ≤ 400 行）。未触发 `A2`–`A7`。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录；Windows 上严禁并发跑两个 MSBuild `--parallel`，须顺序执行）；`Tools/ts/node_modules/` 已入 `.gitignore`。
