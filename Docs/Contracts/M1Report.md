# M1 里程碑门禁复盘报告（`M1Report`）

**日期**：2026-12-17  
**状态**：`M1` 全部子任务（`M1-A`–`M1-E`）已完成并验证，当前停在 `M2-A` 之前等待审核员复审门禁。

---

## 1. 任务与提交索引

| 阶段 / 编号 | 提交哈希 | 平台与 GPU | 核心交付 |
| --- | :---: | --- | --- |
| `M1-A` | `937ff81` | Windows MSVC 2022 Release + WSL Debian 12 GCC 12.2.0 | `QuickJS-ng v0.18.0` 选型试验与 [D-007](../Decisions/D-007-JsRuntime.md) |
| `M1-B` | `26dc7a4` | Windows MSVC 2022 Release + WSL Debian 12 GCC 12.2.0 | `Engine/Script/` v2 TypeScript 宿主模块与 [Script.md](Script.md) |
| `M1-C` | `3ee12d8` | Windows MSVC 2022 Release（NVIDIA GeForce RTX 4070 SUPER）+ WSL GCC 12.2.0 | `Engine/Runtime/`、Vulkan `player`、`haniya v2` 离屏观察与交互原语 |
| 阶段 1 · 审查修复 | `06e7c7c` | Windows MSVC 2022 Release（RTX 4070 SUPER）+ WSL GCC 12.2.0 | 收紧 `.d.ts`（零 `any`）、热重载零泄漏与原子回滚、边界 fail-fast、输入回放与核心组件 `set`/`remove` |
| 阶段 2 · `M1-D` | `f4de296` | Windows MSVC 2022 Release（RTX 4070 SUPER）+ WSL GCC 12.2.0 | 纯 C11 版本化扩展 ABI（`haniya/ext_abi.h`）、C++20 薄包装（`haniya/ext.hpp`）、动态加载/卸载器与 [Extensions.md](Extensions.md) |
| 阶段 3 · `M1-E` | `HEAD`（随本报告提交落盘，见 `git log -1`） | Windows MSVC 2022 Release（RTX 4070 SUPER）+ WSL GCC 12.2.0 | `Tools/BuildTs.py`、`Samples/Games/Starter/`（Prism Drift + `starter_ext`）、`Tools/PackV2.py`、`Tests/V2Starter.py` 与本报告 |

---

## 2. 退出样例与门禁核对（对照 [ImplementationPlan.md#m1](../ImplementationPlan.md#m1)）

- **目标与退出样例**：第 1 个真实可玩 v2 迷你游戏 `Samples/Games/Starter/`（**Prism Drift**，2D/3D 混合俯视角收集/避障街机小游戏），使用纯 TypeScript + 1 个零修改 `Engine/` 源码的项目级 C++20 原生扩展（`Samples/Games/Starter/Extensions/starter_ext.cpp`），并通过 `Tools/PackV2.py` 打包为脱离源码目录的独立包。
- **逐条核对**：
  1. **TS 类型检查与转译链**：`Tools/BuildTs.py` 从引擎导出单一来源 `@haniya/engine.d.ts`（含 `ext.*` 与 `gen.*`），执行无 `skipLibCheck` 的 `tsc --noEmit --strict`，并用 `esbuild` 将 `src/` 转译至 `dist/`；`--check` 验证 `Tests/Fixtures/V2Smoke` 与 `Samples/Games/Starter` 的入库 `dist/` 与 `src/` 逐字节一致。
  2. **可玩闭环**：`Starter` 完整实现 `开始界面(0) → 游玩(1) → 胜利(2)/失败(3) → 重开`、TS 自绘 UI（`ctx.setLabel`、`ctx.measureText`、`Canvas.scissor` 血量/目标进度条）、键盘与鼠标真实交互、程序化网格（`gen.paint(gen.box, gen.checker)` + 扩展算子 `gen.starter_prism`）、运行时 `ctx.set` 更新（`MeshInstance.tint`、`Canvas.scissor`、`Light.intensity`）、`core.Origin` `member` 标记、短音效触发（`start`/`pickup`/`hit`，无音频设备静音降级）与原生扩展批量步进（`ext.starter_step_hazards`）及原生系统（`starter.pulse`）。
  3. **最小独立打包**：`Tools/PackV2.py --verify` 打包 `player.exe`、`project.haniya`、`dist/*.js`、`fonts/NotoSans-Regular.ttf`、`Sounds/*.wav`、`Extensions/starter_ext.dll`、完整 `licenses/`（含 `quickjs-ng.txt`）及 `manifest.json`，严格排除 `.ts`、`tsc`、`esbuild`、`node_modules`、`slang*` 及开发机绝对路径；解压到仓库外干净临时目录后 `Tests/NoOpenGL.py`、`player --smoke`、`player --hidden --ticks 10`（`SDL_AUDIODRIVER=nonexistent`）与 `player --startup` 全部通过。
  4. **AI 无窗口观察与热重载**：`Tests/V2Starter.py` 在独立打包目录上通过 `haniya v2` 完成录制 → 标题截图 → Space 开局与 `start` 音效 → 鼠标引导与键盘 `D` 拾取碎片及 `pickup` 音效 → 游玩截图（`colorHash` 变化）→ GPU ID 拾取 `player_body` 并核对 `core.Origin`（`member="player"`、`location` 含 `dist/main.js:`）→ 结束录制并复验回放（`matches=true, rebound=false, compared=21`）→ 热重载修改 `dist/rules.js`（`WIN_SCORE=1`）触发胜利（`mode=2`）→ 坏语法重载返回错误（`dist/rules.js:`）且保留旧态。

---

## 3. 阶段 3 主要改动文件与单文件行数

- 新建核心文件（全部 ≤ 400 行，最大为 `Samples/Games/Starter/src/main.ts` **318 行**，转译产物 `dist/main.js` 330 行）：
  - `Tools/BuildTs.py`（209 行）、`Tools/PackV2.py`（239 行）、`Tests/V2Starter.py`（138 行）
  - `Samples/Games/Starter/src/main.ts`（318 行）、`src/rules.ts`（29 行）、`Extensions/starter_ext.cpp`（116 行）、`Extensions/CMakeLists.txt`（19 行）、`project.haniya`（24 行）、`tsconfig.json`（11 行）、`Sounds/{start,pickup,hit}.wav`
- 修改文件：
  - `Engine/Extensions/Bridge.cpp`（379 行，补齐单扩展内重复算子/系统名拦截）
  - `Apps/V2Command.cpp`（351 行，合并 `session->extensions().metrics()` 至 `describe`/`step`）
  - `cmake/Extensions.cmake`（39 行）、`cmake/VulkanHost.cmake`（152 行）、`Tests/Fixtures/V2Smoke/dist/main.js`（与 `BuildTs.py` 输出对齐）

---

## 4. 实测命令、退出码与基线数据

### 4.1 构建与自动化验证

| 命令 | 退出码 | 实测结果（正常 + 异常） |
| --- | :---: | --- |
| `python Tools/BuildTs.py Tests/Fixtures/V2Smoke --build-dir build-vk --config Release --check` | `0` | 通过（1 模块，无 `skipLibCheck` 严格 `tsc --noEmit`） |
| `python Tools/BuildTs.py Samples/Games/Starter --build-dir build-vk --config Release --check` | `0` | 通过（2 模块，含扩展生成的 `ext.*` 与 `gen.starter_prism`） |
| `cmake --build build-c4 --config Release --parallel 9 && ctest --test-dir build-c4 -C Release -j 4 --output-on-failure` | `0` | **58/58** 全通过（5.97 s；含 `ScriptHost`、`ScriptTypecheck`、`Extensions`、`V2Runtime`、`Dependencies`、`BuildInventory`、`NoOpenGL`） |
| `cmake --build build-vk --config Release --parallel 9 && ctest --test-dir build-vk -C Release -j 4 --output-on-failure` | `0` | **82/82** 全通过（81.39 s，含 VVL 校验层零错误、`V2VulkanCommand`、`V2Starter`、`Export`、`WinOrchard/WinValley/WinGlide`） |
| WSL Debian 12 GCC 12.2.0 `HANIYA_BASE_ONLY=ON`（`/tmp/haniya-gcc-base`） | `0` | **13/13** 通过（0.42 s），确认无 `_deps` 目录 |
| WSL Debian 12 GCC 12.2.0 headless（`/tmp/haniya-gcc-full`） | `0` | `starter_ext.so`（16,152 B）零警告编出；`Extensions`、`V2Runtime`、`ScriptHost`、`Dependencies` **4/4** 通过 |
| 全仓库 Markdown 相对链接检查 | `0` | 见提交前实测（0 断链） |

> 异常用例覆盖：`ScriptTypecheck`（5 类类型错被 `tsc` 拦截）、`ScriptHost`/`ScriptEdgeTests`（语法错、循环 import、越权写、内存/中断预算、Publish 期创建资源拒绝、热重载失败回滚与多次热重载零资源泄漏）、`Extensions`（ABI 不匹配、`struct_size` 过小、缺符号、坏/越界路径、初始化返回非零）、`V2VulkanCommand`（失焦防粘滞、缺失 WAV 报错、坏重载保留旧态）、`V2Starter`（坏规则重载定位 `dist/rules.js:` 并保留旧态、打包校验禁止 `.ts`/`tsc`/`esbuild`/`node_modules`/`slang*` 及绝对路径）。

### 4.2 `Starter` 独立包体积、冷启动与无窗口运行基线（Windows MSVC 2022 Release · RTX 4070 SUPER）

- **包体精确字节数**（`Tools/PackV2.py --verify`）：
  - `player.exe`：**7,358,976 B**（7.02 MiB）
  - `Extensions/starter_ext.dll`：**130,560 B**（127.5 KiB）
  - 解压独立目录（27 个文件，含字体、音频、许可与 `manifest.json`）：**8,204,793 B**（7.82 MiB）
  - `Starter.zip`：**3,803,127 B**（3.63 MiB）
- **`player.exe --startup project.haniya` 冷启动（3 次，仓库外干净解压目录，`SDL_AUDIODRIVER=nonexistent`）**：
  - 第 1 次：`readyMs = 602.97 ms`，`firstPresentMs = 644.42 ms`
  - 第 2 次：`readyMs = 602.29 ms`，`firstPresentMs = 644.11 ms`
  - 第 3 次：`readyMs = 624.78 ms`，`firstPresentMs = 673.17 ms`
- **无窗口 `haniya v2` 60 步运行耗时（含进程启动 + Vulkan/VVL 设备初始化 + 离屏环境）**：
  - 1 步请求墙钟：**714.54 ms**；60 步请求墙钟：**644.33 ms**（说明该量级下墙钟主要由进程与 Vulkan/VVL 初始化决定，60 步 CPU 模拟与扩展步进开销处于亚毫秒级；未单独刷微基准）。

---

## 5. 未测项、已知限制与回滚方式

- **未测项**：
  1. 原生 Ubuntu 24.04 硬件与桌面 Vulkan（本地仅测 WSL Debian 12 GCC 12.2.0 无设备构建与单测，原生 Ubuntu 交由 CI）；
  2. 真实可见桌面窗口下的人工手玩长时交互（自动化已覆盖无窗口 `haniya v2` 全流程与隐藏窗口 `player --smoke`/`--hidden`/`--startup`/`--resize`）；
  3. macOS 平台。
- **已知限制**：
  1. `static` 内容生成器在 `M1` 阶段仍于启动加载期求值并上传；构建期剥离与静态双烘焙按路线图在 `M3-B`/`M3-D` 实施；
  2. `Engine/Render` 与 `Engine/Renderer` 契约仍为 `M0` 封闭态（仅增量补充 `Canvas.scissor`），待 `M2-A/B/C` 打开；
  3. `Tools/BuildTs.py` 依赖本地 `Tools/ts/node_modules` 中的 `tsc` 与 `esbuild`（已列入 `.gitignore`，不进入发行包）。
- **回滚方式**：`M1` 全部改动与冻结的旧 v1 / `Engine/GameAPI` 隔离，可通过 `git revert` 任意子提交回退至 `f4de296` / `06e7c7c` / `217a83e`。

---

## 6. 自我纠偏警报记录（`A1`–`A7`）

- **`M1-A`**：无。
- **`M1-B`**：触发 `A1`（初版 `Commands.cpp` 794 行、`Query.cpp` 440 行 → 拆分为 `Register.cpp`/`CoreComponents.cpp`/`Commands.cpp`/`Query.cpp`/`QueryCommit.cpp`，最大 367 行）、`A5`（提取公共 JS 读写辅助至 `Handles.cpp`）。
- **`M1-C`**：无（新文件最大 298 行；既有 `Renderer.cpp` 仅增量 +19 行）。
- **阶段 1（审查修复）**：触发 `A1`（从 `Commands.cpp` 拆出 `HostCalls.cpp` 118 行）、`A5`（将重复 `jsStr`/`strProp` 统一收敛到 `Handles.cpp` `jsOpt*` 辅助）。
- **`M1-D`**：无（新文件最大 `Bridge.cpp` 373 行，公开头零第三方类型泄漏）。
- **`M1-E`**：无（新文件最大 `Samples/Games/Starter/src/main.ts` 318 行）。

---

## 7. `M2` 衔接建议

1. 审核员完成 `M1` 门禁复审后，按 [ImplementationPlan.md#m2](../ImplementationPlan.md#m2) 从 **`M2-A`** 启动开放 `MeshData`（自定义 `VertexLayout` + 局部更新）、`TextureData`（浮点/Cube/RT/Storage）与通用 `GpuBuffer` 契约。
2. `M2` 期间继续保持 `Samples/Games/Starter` 与 `V2Starter` 作为 `M1` 端到端回归守卫，防止开放渲染契约时破坏 v2 脚本、扩展、回放或独立打包路径。
