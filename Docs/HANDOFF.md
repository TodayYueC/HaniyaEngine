# HaniyaEngine 交接 · 2026-12-17

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M1` 全部完成并完成门禁收敛修复，等待复审

- **分支与提交链（`main`）**：
  - `937ff81` · `M1-A`（QuickJS-ng v0.18.0 选型与 [D-007](Decisions/D-007-JsRuntime.md)）
  - `26dc7a4` · `M1-B`（`Engine/Script/` v2 TypeScript 宿主与 [Script.md](Contracts/Script.md)）
  - `3ee12d8` · `M1-C`（`Engine/Runtime/`、Vulkan `player`、`haniya v2` 离屏观察与交互原语）
  - `06e7c7c` · 阶段 1 审查修复（零 `any` `.d.ts`、热重载零泄漏/原子回滚、边界 fail-fast、键鼠回放与核心组件 `set`/`remove`）
  - `f4de296` · `M1-D`（纯 C11 版本化扩展 ABI、C++20 薄包装、动态库加载/卸载与 [Extensions.md](Contracts/Extensions.md)）
  - `b04df56` · `M1-E`（`Tools/BuildTs.py`、`Samples/Games/Starter/` + `starter_ext`、`Tools/PackV2.py`、`Tests/V2Starter.py` 与初版 `M1Report.md`）
  - `08e92b3` · `M1` 门禁收敛修复（B1 原子扩展提交、B2 `Player`/`Game` 补 `licenses/earcut.txt`、B3 无头无 Vulkan `Session::dumpDts` + `BuildTs.py`、Ubuntu CI `esbuild` 检测及 7 项警告/建议）
- **最新已验证结果**：
  - `Tools/BuildTs.py --check` 在 `build-vk`（`V2Smoke`/`Starter`）与无头 `build-c4`（`Starter` 及 `SampleExtension` 读写 `demo.Val`）全通过。
  - Windows MSVC 2022 Release（RTX 4070 SUPER）：`build-c4` **58/58**（9.45 s）；`build-vk` 9 项必测回归（`Dependencies`/`BuildInventory`/`ScriptHost`/`ScriptTypecheck`/`Extensions`/`V2Runtime`/`V2VulkanCommand`/`V2Starter`/`Export`）**9/9**（38.27 s）；底层 8 项 Vulkan 测试启用 VVL 零错误，`V2VulkanCommand`/`V2Starter`/`haniya v2`/`player` 默认 `validation=false` 未挂 VVL（待 `M2-A` 前补齐）。
  - `Tools/PackV2.py --verify` 打包 `Starter.zip`（**3,805,100 B**，`player.exe` 7,364,096 B，`starter_ext.dll` 130,560 B，**28 文件**，含 `licenses/earcut.txt`），干净解压目录通过 `NoOpenGL.py`、`--smoke`、`--hidden` 与 `--startup`（`firstPresentMs = 637.60 ms`，无音频设备静音降级）。
  - WSL Debian 12 GCC 12.2.0：`ext_abi.h` 严格 C11 零警告；`HANIYA_BASE_ONLY=ON` **13/13**（零 `_deps`）；headless `Extensions`/`V2Runtime`/`ScriptHost`/`Dependencies` **4/4** 通过。
- **未测项**：原生 Ubuntu 24.04 硬件（交由 CI）、人工可见桌面窗口长时手玩、逐帧 `P50/P95/P99`/CPU-GPU 分项/Draw Call/峰值内存显存（`M1` 未加装逐帧采样）、macOS。

## 下一位 Agent 的第一条具体动作

> **门禁停点**：`M1` 全部完成并已更新 [M1Report.md](Contracts/M1Report.md)，**当前停在 `M2-A` 之前等待审核员复审门禁**。

审核员确认 `M1` 门禁通过后，按 [ImplementationPlan.md#m2](ImplementationPlan.md#m2) 启动 **`M2-A`**：
1. 先为 `haniya v2` 增加 `--validation` 并为 `V2Starter`/`V2VulkanCommand` 挂载 `validation_env`；
2. 扩展 `Engine/Render` `MeshData`（灵活 `VertexLayout` + 局部更新）、`TextureData`（浮点/Cube/RT/Storage）与通用 `GpuBuffer`；
3. 补齐 `Engine/Renderer` Vulkan 支持与 `Engine/Script` TypedArray 绑定及契约测试（VVL 零错误），保持 `V2Starter` 回归全绿。

## 纠偏警报记录与工作区

- **`M1` 累计警报**：`M1-B`（`A1`/`A5`）、阶段 1（`A1`/`A5`）、门禁收敛修复（`A5` → 抽取 `Tools/V2Common.py` 55 行）；`M1-A`/`M1-C`/`M1-D`/`M1-E` 均无警报。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录）；`Tools/ts/node_modules/` 已入 `.gitignore`。
