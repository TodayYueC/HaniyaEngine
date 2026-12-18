# HaniyaEngine 交接 · 2026-12-18

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M2` 第 1 波及第 4 轮审查修复全部完成，停在 `M2-C` 前等待复审

- **分支与提交链（`main`）**：
  - `08e92b3` · `M1` 门禁收敛修复（`M1` 门禁已正式通过，见 [M1Report.md](Contracts/M1Report.md)）
  - `ca8fc1e` · `M2` 前置 VVL 守卫（`haniya v2 --validation/--require-validation`、`V2VulkanCommand`/`V2Starter` 挂 VVL + 3 条 `08e92b3` 建议）
  - `da94689` · `M2-A` 开放几何/纹理/缓冲契约（灵活 `VertexLayout` + 局部更新、8 种 `PixelFormat`/`Cube`/`2DArray`/RT/Storage、通用 `GpuBuffer`、原地 `replace(Texture/Material)`、TypedArray 绑定与严格 `.d.ts`）
  - `f7ec752` · `M2-B` 双层着色契约（完整 PBR 贴图槽、命名 Uniform Block、自定义纹理与只读 SSBO、完整管线状态、`displacementBounds`、5 风格化钩子 + `Raw` 逃生舱、`line N:C:` 诊断回滚、`haniya v2` `shader`/`env` op）
  - `807e080` · 第 4 轮审查 4 项 `[警告]` 修复（带色无显式法线 SoA 局部更新回退完整上传保平滑法线、`expandsR8`/`supportsSrgb` 收紧 `srgb` 校验与 TS 默认值 + `Storage`/`RenderTarget` 跳过自动 mipmap、禁止 `Cube`/`Tex2DArray` 绑定 2D 材质槽、`components` 1..4 校验防截断回绕）
  - 本提交 · 第 4 轮审查收敛优化（`Sky` 拒绝资源绑定、属性 FNV-1a 哈希碰撞查重、`ShaderCommon.hpp` 着色器 `A5` 去重、空 `pixels` `TextureData::bytes()` 逻辑预算、原子 `jsUpdateMesh`、`BuildInventory.py` 登记与 `F16`/`U16`/`U32` + `Mat3`/`Mat4`/`Int`/`Uint` GPU 解码实测）
- **最新已验证结果**：
  - Windows MSVC 2022 Release：`build-c4` **59/59**（25.97 s，0 跳过，`ScriptTypecheck` 通过）；`build-vk` 14 项串行回归（`Dependencies`/`BuildInventory`/`Gpu`/`Rhi`/`Renderer`/`InFlight`/`BakedVariants`/`BakedDraw`/`Observation`/`OpenRenderer`/`DualLayerShader`/`V2VulkanCommand`/`V2Starter`/`Export`）**14/14**（47.85 s，`OpenRenderer`/`DualLayerShader` 覆盖 RTX 4070 SUPER + Intel UHD 770 双适配器，且与 `BakedDraw`/`Gpu`/`Rhi`/`Renderer`/`InFlight`/`Observation`/`V2VulkanCommand`/`V2Starter` 全部通过真实 VVL + 同步校验 **0 错误 0 警告**）。
  - `Tools/BuildTs.py --check` **4/4**（`Tests/Fixtures/V2Smoke` 与 `Samples/Games/Starter` × `build-c4`/`build-vk`）。
  - `Tools/PackV2.py --verify` 打包 `Starter.zip`（3,906,435 B，`player.exe` 7,608,320 B，28 文件，`firstPresentMs = 1058.98 ms`，包内零 `*slang*` 文件，`player` 保持零 Slang 编译器依赖）。
  - WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（零 `_deps`）；headless 核心 5 项（`OpenRender`/`Dependencies`/`ScriptHost`/`Extensions`/`V2Runtime`）**5/5**（0.36 s）。
- **未测项**：`GlCompat`（无本机构建目录，仅静态核查、交由 CI 验证）、原生 Ubuntu 24.04 硬件（交由 CI）、人工可见桌面窗口长时手测。

## 下一位 Agent 的第一条具体动作

> **复审停点**：`M2` 第 1 波及第 4 轮审查修复已全部完成并推送，**当前严格停在 `M2-C` 之前等待复审**。

审核员确认通过后，按 [ImplementationPlan.md](ImplementationPlan.md) 第 3 节启动 **`M2-C`**（轻量声明式 `GraphicsPass`/`ComputePass`/离屏命名 RT + HDR `RGBA16F` + AgX/Bloom + IBL 预过滤金字塔，严禁抢跑 `M2-D..F`）。

## 纠偏警报记录与工作区

- **`M2` 第 1 波累计警报**：`A1`（文件膨胀）→ 拆分 `Renderer.cpp`（1,607 → 1,102 行）与各新模块，所有新文件均 ≤ 400 行；`A5`（重复片段）→ 抽取 `Engine/Renderer/ShaderCommon.hpp`（146 行）消除 `Shaders.hpp`/`ShaderHooks.hpp`/`ShaderHookEntries.hpp` 266 行重复 Slang 代码。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录；Windows 严禁并发跑两个 MSBuild `--parallel`，须顺序执行）；`Tools/ts/node_modules/` 已入 `.gitignore`。
