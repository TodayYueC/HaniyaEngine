# HaniyaEngine 交接 · 2026-12-17

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M1` 全部完成，等待门禁复审

- **分支与提交链（`main`）**：
  - `937ff81` · `M1-A`（QuickJS-ng v0.18.0 选型与 [D-007](Decisions/D-007-JsRuntime.md)）
  - `26dc7a4` · `M1-B`（`Engine/Script/` v2 TypeScript 宿主与 [Script.md](Contracts/Script.md)）
  - `3ee12d8` · `M1-C`（`Engine/Runtime/`、Vulkan `player`、`haniya v2` 离屏观察与交互原语）
  - `06e7c7c` · 阶段 1 审查修复（零 `any` `.d.ts`、热重载零泄漏/原子回滚、边界 fail-fast、键鼠回放与核心组件 `set`/`remove`）
  - `f4de296` · `M1-D`（纯 C11 版本化扩展 ABI、C++20 薄包装、动态库加载/卸载与 [Extensions.md](Contracts/Extensions.md)）
  - `HEAD` · `M1-E`（`Tools/BuildTs.py`、`Samples/Games/Starter/` + `starter_ext`、`Tools/PackV2.py`、`Tests/V2Starter.py` 与 [M1Report.md](Contracts/M1Report.md)）
- **阶段 3（`M1-E`）已验证结果**：
  - `Tools/BuildTs.py --check` 在 `V2Smoke`（1 模块）与 `Starter`（2 模块，含 `ext.*` 与 `gen.starter_prism`）均通过无 `skipLibCheck` 的 `tsc --noEmit --strict` 与 `esbuild` 逐字节校验。
  - Windows MSVC 2022 Release（RTX 4070 SUPER）：`build-c4` **58/58**（5.97 s）、`build-vk`（含 VVL 与 `V2Starter`）**82/82**（81.39 s）。
  - `Tools/PackV2.py --verify` 打包 `Starter.zip`（3,803,127 B，`player.exe` 7,358,976 B，`starter_ext.dll` 130,560 B，27 文件），干净解压目录通过 `NoOpenGL.py`、`--smoke`、`--hidden` 与 3 次 `--startup`（`firstPresentMs` 644.4 / 644.1 / 673.2 ms，无音频设备静音降级）。
  - WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **13/13**（零 `_deps`）；`starter_ext.so`（16,152 B）零警告编出，`Extensions`/`V2Runtime`/`ScriptHost`/`Dependencies` **4/4** 通过。
  - 全仓库 Markdown 相对链接检查 0 断链。
- **未测项**：原生 Ubuntu 24.04 硬件与桌面 Vulkan（交由 CI）、人工可见桌面窗口长时手玩、macOS。

## 下一位 Agent 的第一条具体动作

> **门禁停点**：`M1` 全部完成并已产出 [M1Report.md](Contracts/M1Report.md)，**当前停在 `M2-A` 之前等待审核员复审门禁**。

审核员确认 `M1` 门禁通过后，按 [ImplementationPlan.md#m2](ImplementationPlan.md#m2) 启动 **`M2-A`（开放几何、纹理与 GPU 缓冲契约）**：
1. 扩展 `Engine/Render` `MeshData` 支持灵活 `VertexLayout`（保留默认紧凑快路径 + 任意自定义属性）与局部动态更新（`updateVertices`/`updateIndices`）；
2. 扩展 `TextureData` 支持 `RGBA8/R8/RG8/RGBA16F/RGBA32F/R16F/R32F/D32F` 与 `2D/Cube/2DArray/RenderTarget/StorageTexture`，并新增通用 `GpuBuffer`（Uniform/Storage/Indirect）；
3. 补齐 `Engine/Renderer` Vulkan 支持与 `Engine/Script` TypedArray 绑定及契约测试（VVL 零错误），保持 `V2Starter` 回归全绿。

## 纠偏警报记录与工作区

- **`M1` 累计警报**：`M1-B` 触发 `A1`/`A5`；阶段 1 触发 `A1`（拆出 `HostCalls.cpp` 118 行）、`A5`（收敛 `jsOpt*` 辅助至 `Handles.cpp`）；`M1-A`/`M1-C`/`M1-D`/`M1-E` 均无警报。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录）；`Tools/ts/node_modules/` 已入 `.gitignore`。
