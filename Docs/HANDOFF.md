# HaniyaEngine 交接 · 2026-12-17

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md（当前节 M1）](ImplementationPlan.md#m1) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态

- **分支与基线**：`main`，已完成 **`M1-A`**（`937ff81`）、**`M1-B`**（`26dc7a4`）与 **`M1-C`**（v2 接入 Vulkan `player`、离屏观察与交互原语）。
- **当前里程碑**：**`M1` · v2 端到端最小可玩闭环**（即将进入 `M1-D`）。
- **`M1-C` 已验证结果**：
  - 新增无设备 `haniya_runtime`（`cmake/Runtime.cmake`、`Engine/Runtime/{Project,Session}`，单文件最大 186 行，公开头零第三方类型泄漏，已入 `Dependencies.py` 负向守卫）；`world::replay` 新增可选 `afterStep` 回调并隔离 `V2TextBridge` 每会话状态。
  - `Engine/Render` + `Engine/Renderer` + `Engine/Script/CoreComponents.cpp` 落地 2D `Canvas.scissor`（颜色/ID 拾取/CPU 拾取/增量更新同步）；`Engine/Platform/Window` 补齐 `logicalWidth`/`logicalHeight`/`displayScale`/`setSize`；`Apps/V2Input.hpp` 失焦/最小化清空防粘滞；`Audio/V2SdlAudio.{hpp,cpp}` 无音频设备静音不崩溃。
  - 接入 Vulkan `player`（`Apps/V2VulkanPlayer.cpp`，201 行）与无窗口 `haniya v2`（`Apps/V2Command.cpp`，298 行；新文件最大 298 行），`cmake/VulkanHost.cmake` 与 `Tools/Export.py` 补齐 `licenses/quickjs-ng.txt`；顺手修复 `Engine/Script/Schema.cpp` `.d.ts` 中多余 `declare`（TS1038）。
  - Windows MSVC 2022 Release `build-vk`（含 VVL）：**80/80** 全通过（含 `V2VulkanCommand`：`haniya v2` 截图/GPU ID 拾取/scissor 裁剪/`core.Origin`/文字测量/失焦无粘滞/音效/隔离回放 `compared=3`/坏重载保留旧态 + `player --smoke` 在 `SDL_AUDIODRIVER=nonexistent` 下通过 + `player --hidden --ticks 3 --resize 640x360` + `Export`）。
  - Windows MSVC 2022 Release `build-c4`：**57/57** 全通过；staged `Player` 安装后 `Tests/NoOpenGL.py` 通过（1 binary, 65 maps，含 `quickjs-ng.txt` 与 `NotoSans-Regular.ttf`）；`Tests/Fixtures/V2Smoke/src/main.ts` 通过无 `--skipLibCheck` 的 `tsc --noEmit --strict`；WSL Debian 12 GCC 12.2.0 通过 `RuntimeTests`、`ScriptTests`、`ReplayTests`。
  - **未测项**：原生 Ubuntu 24.04（由 CI 覆盖）；真实交互桌面窗口人工手测（已由无窗口 `haniya v2` 与隐藏窗口 `player --smoke`/`--resize` 自动化覆盖）。

## 下一位 Agent 的第一条具体动作：`M1-D`

按 [ImplementationPlan.md#m1](ImplementationPlan.md#m1) 执行 **`M1-D`（项目级 C++ 原生扩展入口）**：

1. 定义版本化 C ABI 公开头 `Engine/Extensions/include/haniya/ext_abi.h`（按 [D-007](Decisions/D-007-JsRuntime.md) 草案，含 `HANIYA_EXT_ABI_VERSION`、注册内容图算子/ECS 系统/TS 批量函数表）与头文件-only C++20 包装 `haniya/ext.hpp`。
2. 实现跨平台动态库加载/卸载器（Windows `LoadLibraryW` / POSIX `dlopen`），校验 ABI 版本与导出符号并在不匹配/缺失时返回清晰错误不崩溃；接入 `Engine/Runtime/Session`（按 `project.haniya` 的 `extensions` 列表加载）。
3. 在 `Tests/Contracts/ExtensionTests.cpp` 中编译独立测试扩展（零修改 `Engine/` 源码），验证加载、TS 调用、内容图算子/系统注册、安全卸载，以及 ABI 不匹配/缺失符号/坏路径等异常用例。

## 纠偏警报记录与工作区

- **`M1-C` 触发警报**：无（全部新增文件 ≤ 298 行；既有文件 `Engine/Renderer/Renderer.cpp` 原 1,584 行仅增量 +19 行用于 `Canvas.scissor`）。
- **`M1-B` 触发警报**：`A1`（初版 `Commands.cpp` 794 行、`Query.cpp` 440 行 → 拆分为 5 文件，最大 367 行）、`A5`（提取公共 JS 读取辅助至 `Handles.cpp`）。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录）；`Tools/ts/node_modules/` 已入 `.gitignore`。
