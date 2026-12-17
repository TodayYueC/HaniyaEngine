# HaniyaEngine 交接 · 2026-12-17

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md（当前节 M1）](ImplementationPlan.md#m1) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态

- **分支与基线**：`main`，已完成 **`M1-A`**（`937ff81`）与 **`M1-B`**（v2 TypeScript 宿主模块 `Engine/Script/`）。
- **当前里程碑**：**`M1` · v2 端到端最小可玩闭环**（即将进入 `M1-C`）。
- **`M1-B` 已验证结果**：
  - `Engine/World/` 新增极简通用动态池挂接（`registerPool`/`unregisterPool`/`mutablePool`/`addPayload`/`removePayload`/`readPool`/`writePool`），未改冻结的 `Engine/GameAPI`（Lua）。
  - 新增 `cmake/Script.cmake`（`haniya_quickjs` + `haniya_script`）与模块化拆分的 `Engine/Script/`（12 个 `.cpp` + 2 个公开头，单文件最大 `Commands.cpp` 367 行、`ScriptTests.cpp` 393 行，公开头零 JS/JSON 泄漏，已受 `Dependencies.py` 负向用例守卫）。
  - 覆盖 9 种组件字段（`f32/f64/i32/bool/vec2/vec3/vec4/entity/string`）、TypedArray 1 万实体批查询与回调后 `JS_DetachArrayBuffer`、64 位 `EntityId`（$>2^{53}$）与 `Seed64`、单调 `Pending` 令牌防跨步混叠、ES 模块 `import` 与循环导入拦截（`graph.cycle`）、只读越权写拦截（`access.undeclared`）、语法错行列定位、热重载状态迁移与失败保留旧态（语法/中断/内存预算）、内容图捕获与单一来源 `.d.ts` + `describe()`。
  - Windows MSVC 2022 Release `build-c4`：**56/56** 全通过（含 `ScriptHost` 与真实 `tsc --noEmit --strict` 的 `ScriptTypecheck`、`Dependencies`、`BuildInventory`、`NoOpenGL`）。
  - WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **13/13**（零 `_deps`）且 `ScriptTests` `-Wall -Wextra -Wpedantic` 零警告通过。
  - **未测项**：原生 Ubuntu 24.04（由 CI 覆盖）。

## 下一位 Agent 的第一条具体动作：`M1-C`

按 [ImplementationPlan.md#m1](ImplementationPlan.md#m1) 执行 **`M1-C`（v2 接入 `player`、离屏观察与交互原语）**：

1. 在 `Engine/Render` + `Engine/Renderer` + `Engine/Script/CoreComponents.cpp` 补齐 2D 裁剪矩形（`Canvas.scissor`）并同步支持 GPU ID 拾取与 CPU 拾取；在 `Engine/Platform` 补齐 `logicalWidth`/`logicalHeight`/`displayScale`/`setSize`。
2. 新建 `Engine/Runtime/`（`Project`、`Session`）、`Apps/V2Input.hpp`（失焦清空防粘滞）、`Apps/V2Text.hpp`（复用 `haniya_text`）、`Audio/V2SdlAudio.{hpp,cpp}`（无设备静音不崩溃）。
3. 将 v2 接入 `Apps/VulkanPlayer.cpp`（`V2VulkanPlayer`）与无窗口 `haniya v2`（`V2Command`），补齐 `Tests/Fixtures/V2Smoke/`、`RuntimeTests` 与 `V2VulkanCommand.py`，完成 `build-c4` + `build-vk`（含 VVL 与 staged `NoOpenGL`）全回归并提交推送。

## 纠偏警报记录与工作区

- **`M1-B` 触发警报**：
  - `A1（文件膨胀）` → 初版 `Engine/Script/Commands.cpp`（794 行）与 `Query.cpp`（440 行）超 400 行阈值 → 拆分为 `Register.cpp`（242 行）、`CoreComponents.cpp`（163 行）、`Commands.cpp`（367 行）、`Query.cpp`（220 行）、`QueryCommit.cpp`（156 行）。
  - `A5（胶水蔓延）` → `Commands.cpp`/`Register.cpp`/`CoreComponents.cpp` 重复了 JS 数值/数组/字符串读取辅助 → 提取公共 `jsReadNumber`/`jsReadFloatArray`/`jsReadString`/`jsCompName` 至 `Handles.cpp`。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录）；`Tools/ts/node_modules/` 已入 `.gitignore`。
