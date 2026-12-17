# M1 里程碑门禁复盘报告（`M1Report`）

**日期**：2026-12-17  
**状态**：`M1` 全部子任务（`M1-A`–`M1-E`）及门禁审查收敛修复已完成并验证，当前停在 `M2-A` 之前等待审核员复审门禁。

---

## 1. 任务与提交索引

| 阶段 / 编号 | 提交哈希 | 平台与 GPU | 核心交付 |
| --- | :---: | --- | --- |
| `M1-A` | `937ff81` | Windows MSVC 2022 Release + WSL Debian 12 GCC 12.2.0 | `QuickJS-ng v0.18.0` 选型试验与 [D-007](../Decisions/D-007-JsRuntime.md) |
| `M1-B` | `26dc7a4` | Windows MSVC 2022 Release + WSL Debian 12 GCC 12.2.0 | `Engine/Script/` v2 TypeScript 宿主模块与 [Script.md](Script.md) |
| `M1-C` | `3ee12d8` | Windows MSVC 2022 Release（NVIDIA GeForce RTX 4070 SUPER）+ WSL GCC 12.2.0 | `Engine/Runtime/`、Vulkan `player`、`haniya v2` 离屏观察与交互原语 |
| 阶段 1 · 审查修复 | `06e7c7c` | Windows MSVC 2022 Release（RTX 4070 SUPER）+ WSL GCC 12.2.0 | 收紧 `.d.ts`（零 `any`）、热重载零泄漏与原子回滚、边界 fail-fast、输入回放与核心组件 `set`/`remove` |
| 阶段 2 · `M1-D` | `f4de296` | Windows MSVC 2022 Release（RTX 4070 SUPER）+ WSL GCC 12.2.0 | 纯 C11 版本化扩展 ABI（`haniya/ext_abi.h`）、C++20 薄包装（`haniya/ext.hpp`）、动态加载/卸载器与 [Extensions.md](Extensions.md) |
| 阶段 3 · `M1-E` | `b04df56` | Windows MSVC 2022 Release（RTX 4070 SUPER）+ WSL GCC 12.2.0 | `Tools/BuildTs.py`、`Samples/Games/Starter/`（Prism Drift + `starter_ext`）、`Tools/PackV2.py`、`Tests/V2Starter.py` 与初版门禁报告 |
| `M1` 门禁收敛修复 | `HEAD`（随本提交落盘，见 `git log -1`） | Windows MSVC 2022 Release（RTX 4070 SUPER）+ WSL GCC 12.2.0 | 修复 B1（扩展加载原子提交）、B2（`Player`/`Game` 补齐 `licenses/earcut.txt`）、B3（无头无 Vulkan `Session::dumpDts` + `BuildTs.py`）、Ubuntu CI `esbuild` 检测与全部 7 项警告/建议 |

---

## 2. 退出样例与门禁核对（对照 [ImplementationPlan.md#m1](../ImplementationPlan.md#m1)）

- **目标与退出样例**：第 1 个真实可玩 v2 迷你游戏 `Samples/Games/Starter/`（**Prism Drift**，2D/3D 混合俯视角收集/避障街机小游戏），使用纯 TypeScript + 1 个零修改 `Engine/` 源码的项目级 C++20 原生扩展（`Samples/Games/Starter/Extensions/starter_ext.cpp`），并通过 `Tools/PackV2.py` 打包为脱离源码目录的独立包。
- **逐条核对**：
  1. **TS 类型检查与转译链**：`Tools/BuildTs.py` 通过无头、无 Vulkan 且不调用 `simulation.start()` 的 `RuntimeTests --dump-dts`（`Session::dumpDts`）导出单一来源 `@haniya/engine.d.ts`（含 `ext.*` 与扩展 `gen.*`），执行无 `skipLibCheck` 的 `tsc --noEmit --strict`，并用 `esbuild` 将 `src/` 转译至 `dist/`（写入模式自动清理过期 `.js`）；`--check` 在 `build-vk` 与无头 `build-c4` 下均验证 `Tests/Fixtures/V2Smoke`、`Samples/Games/Starter` 以及引用 `SampleExtension`（读写 TS 组件 `demo.Val`）的临时工程全部通过。
  2. **可玩闭环**：`Starter` 完整实现 `开始界面(0) → 游玩(1) → 胜利(2)/失败(3) → 重开`、TS 自绘 UI（`ctx.setLabel`、`ctx.measureText`、`Canvas.scissor` 血量/目标进度条）、键盘与鼠标真实交互、程序化网格与棋盘材质（`gen.paint(gen.box, gen.checker)` + `ctx.material("arena_floor")` + 扩展算子 `gen.starter_prism`）、运行时 `ctx.set` 更新（`MeshInstance.tint`、`Canvas.scissor`、`Light.intensity`）、`core.Origin` `member` 标记、短音效触发（`start`/`pickup`/`hit`，无音频设备静音降级）与原生扩展批量步进（`ext.starter_step_hazards`）及原生系统（`starter.pulse`）。
  3. **最小独立打包**：`Tools/PackV2.py --verify` 打包 `player.exe`、`project.haniya`、`dist/*.js`、`fonts/NotoSans-Regular.ttf`、`Sounds/*.wav`、`Extensions/starter_ext.dll`、完整 `licenses/`（含 `quickjs-ng.txt` 与 `earcut.txt`）及 `manifest.json`，拒绝绝对路径与 `..` 越界，严格排除 `.ts`、`tsc`、`esbuild`、`node_modules`、`slang*` 及开发机绝对路径；解压到仓库外干净临时目录后 `Tests/NoOpenGL.py`、`player --smoke`、`player --hidden --ticks 10`（`SDL_AUDIODRIVER=nonexistent`）与 `player --startup` 全部通过。
  4. **AI 无窗口观察与热重载**：`Tests/V2Starter.py` 在独立打包目录上通过 `haniya v2` 完成录制 → 标题截图 → Space 开局与 `start` 音效 → 鼠标引导与键盘 `D` 拾取碎片及 `pickup` 音效 → 游玩截图（`colorHash` 变化）→ GPU ID 拾取 `player_body` 并核对 `core.Origin`（`member="player"`、`location` 含 `dist/main.js:`）→ 结束录制并复验回放（`matches=true, rebound=false, compared=21`）→ 热重载修改 `dist/rules.js`（`WIN_SCORE=1`）触发胜利（`mode=2`）→ 按 `R` 重开（`mode=1, score=0, hp=3`）→ 热重载触发受伤 `hit` 音效与失败态（`mode=3, hp=0`）→ 坏语法重载定位 `dist/rules.js:` 且保留失败态。

---

## 3. 主要改动文件与单文件行数（`M1-E` + 门禁收敛修复）

- 新建核心文件（全部 ≤ 400 行，最大为 `Samples/Games/Starter/src/main.ts` **323 行**）：
  - `Tools/V2Common.py`（54 行）、`Tools/BuildTs.py`（184 行）、`Tools/PackV2.py`（235 行）、`Tests/V2Starter.py`（160 行）
  - `Samples/Games/Starter/src/main.ts`（323 行）、`src/rules.ts`（29 行）、`Extensions/starter_ext.cpp`（116 行）、`Extensions/CMakeLists.txt`（19 行）、`project.haniya`（24 行）、`tsconfig.json`（11 行）、`Sounds/{start,pickup,hit}.wav`
- 收敛修复涉及的既有文件：
  - `Engine/World/Simulation.{hpp,cpp}`（新增原子 `addSystems`）、`Engine/Extensions/Bridge.cpp`（398 行，原子提交 + `errBuf` NUL 终止 + `dts_sig`/名称校验）、`Engine/Extensions/Loader.cpp`、`Engine/Extensions/include/haniya/ext.hpp`
  - `Engine/Script/{Schema.cpp,Host.cpp,Handles.cpp,Register.cpp,Resources.cpp,Internal.hpp,include/haniya/script/Host.hpp}`、`Engine/Runtime/{Project.cpp,Session.cpp,include/haniya/runtime/Session.hpp}`
  - `Apps/V2Command.cpp`（351 行）、`Apps/V2VulkanPlayer.cpp`、`cmake/{Extensions.cmake,Script.cmake,VulkanHost.cmake}`、`Tools/Export.py`、`ThirdParty.md`、`Tests/Contracts/{ExtensionTests.cpp,BadExtension.cpp,RuntimeTests.cpp}`、`Tests/ScriptTypecheck.py`

---

## 4. 实测命令、退出码与基线数据

### 4.1 构建与自动化验证

| 命令 | 退出码 | 实测结果（正常 + 异常） |
| --- | :---: | --- |
| `python Tools/BuildTs.py Tests/Fixtures/V2Smoke --build-dir build-vk --config Release --check` | `0` | 通过（1 模块，无 `skipLibCheck` 严格 `tsc --noEmit`） |
| `python Tools/BuildTs.py Samples/Games/Starter --build-dir build-vk --config Release --check` | `0` | 通过（2 模块，无头 `RuntimeTests --dump-dts`） |
| `python Tools/BuildTs.py Samples/Games/Starter --build-dir build-c4 --config Release --check` | `0` | 通过（无 Vulkan `build-c4` 无头目录） |
| `cmake --build build-c4 --config Release --parallel 9 && ctest --test-dir build-c4 -C Release -j 4 --output-on-failure` | `0` | **58/58** 全通过（9.45 s；含 `Extensions` 原子回滚与 `BadExtension5`、`ScriptTypecheck` 含 5 负例错误码/行号断言 + `SampleExtension` `BuildTs.py` 与过期 `.js` 清理、`V2Runtime`、`Dependencies`、`BuildInventory`、`NoOpenGL`） |
| `ctest --test-dir build-vk -C Release -j 4 -R "^(Dependencies|BuildInventory|ScriptHost|ScriptTypecheck|Extensions|V2Runtime|V2VulkanCommand|V2Starter|Export)$" --output-on-failure` | `0` | **9/9** 全通过（38.27 s；含 `Export` 校验 `earcut.txt`、`V2Starter` 含胜利/重开/失败/坏重载、`V2VulkanCommand`） |
| `b04df56` 基线全量 `ctest --test-dir build-vk -C Release -j 4 --output-on-failure` | `0` | **82/82** 全通过（81.39 s；其中 8 项底层 Vulkan 测试启用 VVL 零错误，见下方 VVL 口径说明） |
| `python Tools/PackV2.py Samples/Games/Starter --build-dir build-vk --config Release --out <tmp>/Starter --zip <tmp>/Starter.zip --verify` | `0` | 通过（`Starter.zip` 含 `licenses/earcut.txt`、`NoOpenGL.py` + `player --smoke/--hidden/--startup` 全绿） |
| WSL Debian 12 GCC 12.2.0 `gcc -std=c11 -Wall -Wextra -Wpedantic -Werror -x c -fsyntax-only Engine/Extensions/include/haniya/ext_abi.h` | `0` | 零警告通过 |
| WSL Debian 12 GCC 12.2.0 `HANIYA_BASE_ONLY=ON`（`/tmp/haniya-gcc-base`） | `0` | **13/13** 通过（0.41 s），确认无 `_deps` 目录 |
| WSL Debian 12 GCC 12.2.0 headless（`/tmp/haniya-gcc-full`） | `0` | `starter_ext.so` 与 `BadExtension1..5.so` 编出；`Extensions`、`V2Runtime`、`ScriptHost`、`Dependencies` **4/4** 通过 |
| 改动与全仓库 Markdown 相对链接与锚点检查 | `0` | 0 断链、0 坏锚点 |

> **VVL 校验层诚实口径**：`build-vk` 中仅底层测试 `Gpu`、`Rhi`、`Renderer`、`Observation`、`Stage3DemoVulkan`、`InFlight`、`Window`、`BakedDraw` 通过 `validation_env` + `validation_args` 启用了 VVL 且零错误；`Gpu.hpp` 默认 `validation = false`，因此 `V2VulkanCommand`、`V2Starter`、`haniya v2`（`Apps/V2Command.cpp`）与 `player`（`Apps/V2VulkanPlayer.cpp`）当前默认未启用 VVL 也未挂 `validation_env`。

### 4.2 `Starter` 独立包体积、冷启动与 [Roadmap.md §6](../Roadmap.md#6-每次里程碑验收必留证据) 指标台账（Windows MSVC 2022 Release · RTX 4070 SUPER）

- **包体精确字节数**（`Tools/PackV2.py --verify`，含 `licenses/earcut.txt`）：
  - `player.exe`：**7,364,096 B**（7.02 MiB）
  - `Extensions/starter_ext.dll`：**130,560 B**（127.5 KiB）
  - 解压独立目录（**28 个文件**，含字体、音频、许可与 `manifest.json`）：**8,210,786 B**（7.83 MiB）
  - `Starter.zip`：**3,805,100 B**（3.63 MiB）
- **`player.exe --startup project.haniya` 冷启动（仓库外干净解压目录，`SDL_AUDIODRIVER=nonexistent`）**：
  - `b04df56` 3 次实测：`readyMs = 602.97 / 602.29 / 624.78 ms`，`firstPresentMs = 644.42 / 644.11 / 673.17 ms`
  - 本次补齐 `earcut.txt` 后复验：`readyMs = 597.70 ms`，`firstPresentMs = 637.60 ms`
- **无窗口 `haniya v2` 墙钟（未开 VVL，含进程启动与 Vulkan 设备初始化）**：
  - 1 步请求：`714.54 ms`；60 步请求：`644.33 ms`（墙钟由进程与 Vulkan 初始化主导，60 步 CPU 模拟开销处于亚毫秒级）。
- **`Roadmap.md §6` 其余逐帧指标（诚实标注未测，不填 0）**：
  - 逐帧时间 `P50 / P95 / P99`：**未测**（`M1` 未加装逐帧采样）
  - CPU / GPU 分项耗时：**未测**（`M1` 未加装逐帧采样）
  - Draw Call 计数：**未测**（`M1` 未加装逐帧采样）
  - 峰值内存与显存：**未测**（`M1` 未加装逐帧采样）

---

## 5. 未测项、已知限制与回滚方式

- **未测项**：
  1. 原生 Ubuntu 24.04 硬件与桌面 Vulkan（本地仅测 WSL Debian 12 GCC 12.2.0 无设备构建与单测；GitHub Actions `native.yml` 负责 Ubuntu 24.04 + llvmpipe 自动化验证）；
  2. 真实可见桌面窗口下的人工手玩长时交互（自动化已覆盖无窗口 `haniya v2` 全流程与隐藏窗口 `player --smoke`/`--hidden`/`--startup`/`--resize`）；
  3. 逐帧 `P50 / P95 / P99`、CPU/GPU 分项、Draw Call、峰值内存与显存（`M1` 未加装逐帧采样）；
  4. macOS 平台。
- **已知限制**：
  1. `static` 内容生成器在 `M1` 阶段仍于启动加载期求值并上传；构建期剥离与静态双烘焙按路线图在 `M3-B`/`M3-D` 实施；
  2. 因 `render::Resources` 当前仅支持 `Transaction::replace(MeshHandle)`，热重载若修改生成资产的纹理或材质，旧 `MaterialHandle` 会被 `releaseUnusedAssets` 释放，已 `spawn` 实体需通过 `ctx.set` 刷新 `ctx.material(key)`（待 `M2-B` 补齐材质/纹理原地替换）；
  3. `Engine/Render` 与 `Engine/Renderer` 契约仍为 `M0` 封闭态（仅增量补充 `Canvas.scissor`），待 `M2-A/B/C` 打开；
  4. `Tools/BuildTs.py` 依赖本地 `Tools/ts/node_modules` 中的 `tsc` 与 `esbuild`（已列入 `.gitignore`，不进入发行包）。
- **回滚方式**：`M1` 全部改动与冻结的旧 v1 / `Engine/GameAPI` 隔离，可通过 `git revert` 任意子提交回退至 `b04df56` / `f4de296` / `06e7c7c` / `217a83e`。

---

## 6. 自我纠偏警报记录（`A1`–`A7`）

- **`M1-A`**：无。
- **`M1-B`**：触发 `A1`（初版 `Commands.cpp` 794 行、`Query.cpp` 440 行 → 拆分为 5 文件，最大 367 行）、`A5`（提取公共 JS 读写辅助至 `Handles.cpp`）。
- **`M1-C`**：无（新文件最大 298 行；既有 `Renderer.cpp` 仅增量 +19 行）。
- **阶段 1（审查修复）**：触发 `A1`（拆出 `HostCalls.cpp` 118 行）、`A5`（统一 `jsOpt*` 辅助至 `Handles.cpp`）。
- **`M1-D`**：无（新文件最大 `Bridge.cpp` 373 行，公开头零第三方类型泄漏）。
- **`M1-E`**：无（新文件最大 `Samples/Games/Starter/src/main.ts` 318 行）。
- **`M1` 门禁收敛修复**：触发 `A5`（`Tools/BuildTs.py` 与 `Tools/PackV2.py` 重复的 `find_ext_binary`/工具查找/路径校验逻辑 → 抽取至共享模块 `Tools/V2Common.py` 54 行）。

---

## 7. `M2` 衔接建议

1. 审核员完成 `M1` 门禁复审后，在 `M2-A` 开放渲染契约前，先为 `haniya v2` 增加 `--validation` 开关并为 `V2Starter`、`V2VulkanCommand` 挂载 `validation_env`，让 v2 端到端场景全程纳入 VVL 守卫。
2. 按 [ImplementationPlan.md#m2](../ImplementationPlan.md#m2) 从 **`M2-A`** 启动开放 `MeshData`（自定义 `VertexLayout` + 局部更新）、`TextureData`（浮点/Cube/RT/Storage）与通用 `GpuBuffer` 契约，并持续保持 `V2Starter` 作为 `M1` 端到端回归守卫。
