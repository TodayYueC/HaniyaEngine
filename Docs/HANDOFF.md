# HaniyaEngine 交接 · 2026-12-17

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md（当前节 M1）](ImplementationPlan.md#m1) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态

- **分支与基线**：`main`，已完成 **`M1-A`**（JS 运行时选型与 v2 项目契约）。
- **当前里程碑**：**`M1` · v2 端到端最小可玩闭环**（`M1-A` 已验收，即将进入 `M1-B`）。
- **`M1-A` 已验证结果**：
  - 锁定 `QuickJS-ng v0.18.0`（MIT，SHA-256 `28bcd89aa3683fd2a946537e5ce3f11cc46b5cbf3383c7561aaef3df5ff9f1dd`，仅编 4 个核心 C 文件，不编 `quickjs-libc.c`）；详见 [D-007](Decisions/D-007-JsRuntime.md)。
  - Windows MSVC 2022 Release：体积增量 +1.00 MiB、空 VM 95.1 KiB、冷启动 159.0 µs、1 万实体 TypedArray 批更新 1.07 ms（f64）/ 1.16 ms（f32）、`checksum=127808`。
  - WSL Debian 12 GCC 12.2.0 `-O2`：体积增量 +1.20 MiB、空 VM 104.4 KiB、冷启动 88.3 µs、1 万实体批更新 0.70 ms（f64）/ 0.63 ms（f32）、`checksum=127808`。
  - 异常用例：64 位 `EntityId`（$>2^{53}$）与 `Seed64` `bigint` 精确往返、裸 `number` 拒绝、语法错定位 `broken.js:3:11`、中断/内存/栈限额触发且旧 VM 保留。
  - 默认关闭 `HANIYA_JS_TRIAL=OFF` 回归：`build-c4` Release `54/54` 全通过。
  - **未测项**：原生 Ubuntu 24.04 硬件（由 GitHub Actions `native.yml` 覆盖）。

## 下一位 Agent 的第一条具体动作：`M1-B`

按 [ImplementationPlan.md#m1](ImplementationPlan.md#m1) 执行 **`M1-B`（v2 TypeScript 宿主模块 `Engine/Script/`）**：

1. 在 `Engine/World/` 增补极简动态池挂接（`registerPool`/`unregisterPool`/`mutablePool`/`addPayload`/`removePayload`），不触碰冻结的 `Engine/GameAPI`（Lua）。
2. 新建 `cmake/Script.cmake` 与模块化拆分的 `Engine/Script/`（宿主、64 位句柄、TypedPool、Runtime、TypedArray 批查询、命令、资源、内容图、单一来源 `.d.ts` + `describe`）。
3. 补齐 `Tests/Contracts/ScriptTests.cpp`（含 `tsc --noEmit` 类型拦截、循环 `import`、越权写、语法错行列、超预算保留旧态）与 `Docs/Contracts/Script.md`，更新 `Dependencies.py` 与 `BuildInventory.py`，验证提交推送后转入 `M1-C`。

## 仓库资产与工作区

- **常用构建目录**：`build-c4`（双关）、`build-vk`（仅 Vulkan）。勿新增 `build-*` 跑分目录。
- **冻结待 `M6-D` 清理**：`Engine/GameAPI`（Lua 5.4）、`Samples/Games/*.lua`、旧 v1 根目录文件、`Compatibility/V1`、raylib 旧路径、旧 5 样例。
- **本轮纠偏警报**：无。
