# HaniyaEngine 交接 · 2026-12-24

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M3-F` 之外的 `M3` 任务全部完成，下一步 `M3-F`

- **`M3-E`** ✅（分四步提交）：① 内容文件分块、并行读取、`ctx.assets` 按需加载，契约见 [Cook.md](Contracts/Cook.md) 与 [Outside.md](Contracts/Outside.md)，已完成；② 渲染管线后台创建、上传显卡不停顿，契约见 [Renderer.md](Contracts/Renderer.md) 的“不停顿的管线与上传”，已完成；③ 加载时窗口保持响应，契约见 [Runtime.md](Contracts/Runtime.md)，已完成；④ 免编译开发包、`haniya scripts`、`pack`、`verify`、许可证收集与两种模板，契约见 [Package.md](Contracts/Package.md)；`Tools/` 里的 `BuildTs`、`PackV2`、`TsPackages`、`V2Common` 与 npm 安装步骤已删除。
- **`M3-G`**：主流格式的图片、字体、模型与声音，块压缩，C++ 扩展的内容输入与字体，契约见 [Import.md](Contracts/Import.md) 与 [Extensions.md](Contracts/Extensions.md)；格式库在 `Engine/Formats`，与主程序的接口是 `Engine/Import/FormatModule.hpp`。
- **`M3-D`**：发行版不编译着色器；贴图、材质、天空与调色可以烘焙，契约见 [Cook.md](Contracts/Cook.md)，样例 `Samples/Basics/BakedLook`。
- **`M3-C`**：几何与批次优化，契约见 [Renderer.md](Contracts/Renderer.md) 的“几何优化”。
- **`M3-H`**：开放渲染能力，契约见 [Renderer.md](Contracts/Renderer.md)、[Extensions.md](Contracts/Extensions.md) 第 3a 节；`haniya describe shaders` 列出全部着色器接口。
- **`M3-O`**：玩家文件、网络、世界状态、后台任务、代码生成的声音与不开窗口的服务端，契约见 [Outside.md](Contracts/Outside.md)，小样例在 `Samples/Basics`（`SavedGame`、`EndlessMap`、`LiveMusic`、`Together`、`NoiseVolume`、`InkCartoon`、`LanternHall`、`MirrorPond`、`WindyMeadow`）。
- **`M3-N`**：`haniya` 自带 v2 说明书、`haniya new`、npm 包、约 0.6 秒的重载，契约见 [Script.md](Contracts/Script.md) 第 13、14 节，实测见 [Progress.md](Progress.md)。
- **`M3-M`**：发行构建把脚本编译成机器码，目标达到，见 [D-011](Decisions/D-011-CompiledScripts.md)。
- **`M3-L`**：预览窗口按 `F6` 直接编辑，契约见 [Editing.md](Contracts/Editing.md)。
- **`M3-K`**（`81cf44b`、`9ae3ede`）：静态地图、人工改动、断开联系、`.glb` 导出与 `haniya edit`，契约见 [Editing.md](Contracts/Editing.md)，实测见 [Progress.md](Progress.md)。未测：导出的 `.glb` 在其他软件中打开；图形类测试与 Linux 留到 `M3-F`。
- **`M3-B`**：静态生成器剥离、发行输出 `haniya build --out`、来源查询 `haniya trace`、统一工程文件与场景加载，契约见 [Cook.md](Contracts/Cook.md) 与 [Runtime.md](Contracts/Runtime.md)。
- **`M3-A`**：构建图、磁盘缓存与 `haniya build`，契约见 [Cook.md](Contracts/Cook.md)。
- **窗口与截图颜色一致**（`3cab4aa`）。
- **`M2` 的结论**：[Roadmap](Roadmap.md) 的退出样例达到；与 Three.js 相比「无核心自由度缺口」部分达到；另有未达到与未测项。全部写在 [M2Report.md](Contracts/M2Report.md)。
- **第 12 轮修复**：改键存盘失败不再退出游戏（`c50eb88`）；大量物体同时瞬移的耗时改为线性（`3380e5b`）；`setTextInput` 的说明改正（`7d60737`）；README 与报告结论同步，真实窗口补测完成。
- **`M2-H`**（`f66b18f`）、**`M2-I`**（`044c16e`）、第 11 轮审查意见（`697959a`、`9dc6e55`）均已完成。
- **`M2-F`**：`haniya preview`（`37b9338`）；`Samples/Games/StylizedBay` 与 AI 闭环测试 `Tests/StylizedBay.py`（`8dd8a91`）；样例推动的引擎修复（`e75cd68`、`dc4b7c3`）。

## 2026-12-23 起的新规则与新排期（维护者确认，[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md)）

- **小任务不再全量测试**：只构建受影响的目标，跑相关测试并实际用一次；推送后不等 GitHub CI。双显卡、性能对比、长时间运行、WSL 与完整打包留到大阶段的退出任务（[AGENTS.md](../AGENTS.md) 第 4.5 节）。
- **`M3-B` 之后的顺序**：`M3-K` 静态地图 → `M3-L` 预览窗口直接编辑 → `M3-M` 脚本编译 → `M3-N` AI 入口与代码包 → `M3-O` 基础接口 → `M3-H` → `M3-C` → `M3-D` → `M3-G` → `M3-E` → `M3-F`。
- **编号变动**：原 `M3-I` 拆为 `M4-J` 与 `M4-N`，原 `M3-J` 改为 `M4-O`，`M3-H` 中的阴影、遮蔽、反射与遮挡剔除移到 `M4-K`。

## 已验证（2026-12-23）

- 第 14 轮修复之前（`556c1d4`），`build-c4` 与 `build-vk` 全部测试通过，数量见 [Progress.md](Progress.md)；`build-vk` 串行运行，校验层与同步校验 0 错误 0 警告。修复之后只在 `build-vk` 跑了 `Cook`、`CookProject`、`Release`，其余留到阶段验收。
- 抗锯齿与阴影各档、`StylizedBay` 在 RTX 4070 SUPER 和 UHD 770 上的耗时见 [Renderer.md](Contracts/Renderer.md) 与 [M2Report.md](Contracts/M2Report.md)。
- 真实窗口：微软拼音输入中文、鼠标锁定、改键后重开、预览窗口热重载，逐项结果见 `M2Report.md` 第 8 节。
- 推送后的 GitHub CI 结果以仓库 Actions 页面中最新提交的记录为准。

## 未测与未达到

- **未测**：Windows 上真实写满的磁盘（`ctx.files` 的 `full`）；跨互联网的真人联机；无显示器的 Linux 主机上的 `player --server`；高刷新率显示器；实体手柄与触摸屏；原生 Ubuntu 硬件 GPU；超过 2^31 个顶点的 OBJ。
- **未达到**：UHD 770 在 1080p 默认画质下约 19 帧；与 Three.js 相比的核心缺口见 `M2Report.md` 第 3 节，由 `M3-H`、`M4-C` 与 `M4-K` 补齐。
- RTX 4070 SUPER 的垂直同步节奏：该机上 FIFO 呈现不限帧，原因未查明；需要稳定帧率时用 `maxFps`。

## 纠偏警报记录与工作区

- **A4**（`M3-F`）：核对自由度时发现脚本读不到导入模型的几何 → 补 `ctx.readMesh` 与 `g.readModel`。
- **A6**（`M3-E`）：测试发现被略过的物体补上时残留旧画面 → 修正时间抗锯齿的历史，没有放宽测试。
- **A1**（`M3-B`）：`Engine/Cook/Strip.cpp` 写到 578 行 → 拆出 `Watcher` 与 `Rewriter`。
- **A1**（`M3-M`）：`Engine/Script/Native/Abi.h` 写到 501 行 → 拆出 `Inline.h`。
- **A1**（`M3-L`）：`Apps/SceneEditing.cpp` 写到 487 行 → 拆出 `SceneEditingView.cpp`。
- **A1**（`M3-K`）：`Gltf.cpp` 与 `Placement.cpp` 过长 → 拆出 `GltfMesh`、`Extras`、`PlacedParts`、`PlacedFields`、`PlacedQueries`、`Take`。
- **A1**：`Device.cpp`、`Session.cpp`、`V2Command.cpp`、`V2Host.cpp`、`SmoothingTests.cpp` 过长 → 按职责拆分后再加功能。
- **已知风险**：
  - Intel UHD 770：持久化纹理在同一列表内先画后采时，只有布局转换会采到上一帧内容；复用同一图像的临时纹理也一样；`PassGraph` 与 `Graph` 的 `execute` 已加全局内存屏障规避，成因未确认。
  - 升级 QuickJS-ng 时，`cmake/QuickJs.cmake` 的补丁位置可能变化，配置阶段会报错，须逐处核对。
- **本机选显卡**：`haniya` 的命令用 `--gpu`；测 `player` 时在它旁边放 `build-vvl` 的 `vulkan-1.dll`。
- **未重现的失败**：`V2Shaders` 在一次串行测试中失败，之后 7 次都通过，当时的输出没有留下；再失败时先存下完整输出。
- **程序崩溃时**：Windows 的崩溃转储在 `%LOCALAPPDATA%\CrashDumps`。用环境变量 `_LINK_=/MAP:文件` 重新链接同一份代码得到符号地址，就能把转储里的地址对应到函数。
- **运行测试前先完整构建** `build-vk`，否则旧的测试程序会照样通过（`6d0a68a` 的 CI 因此失败）。
- **CI**：`8a95a03` 及以前的失败只剩 `NativeExtension`（样例的光线追踪读取不存在的命中），已修；结果以最新提交为准。
- **常用构建目录**：`build-c4`、`build-vk`，保持 31 个，不要新增；Windows 上不要同时跑两个 MSBuild `--parallel`；测试运行期间不要改 CMake 文件。

## 连续开发指令（维护者，2026-12-23）

> **2026-12-25 维护者更新**：`M3` 阶段全部完成（含 `M3-F` 的报告、推送与 CI 通过）后暂停，**不要开始 `M4`**，等维护者发话再继续。

维护者要求连续完成 `M3`–`M6` 全部任务和终审游戏 `M6-F`，中途不等待审查、不询问。文档中“等待审查”“由维护者确认”的停点一律取消，按北极星、[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) 第 7 节与 11 条红线自行决定，理由写进文档。顺序：

- `M3-K→L→M→N→O→H→C→D→G→E→F`
- `M4-A→J→B→C→E→I→M→K→N→L→O→D→G→H→F`
- `M5-A→B→C→D→F→E`
- `M6-A→B→C→D→F→E`

只在 `M3-F`、`M4-F`、`M5-E`、`M6-E` 做全量验证、写阶段报告并要求 CI 通过。换三种思路仍解决不了的，记入下面的阻塞清单，先做别的，每个阶段结束前回来再试。

`Net` 在 CI 上反复失败的原因已找到并修好：所用的 ENet 只声明了“不限流”标志而从不检查，网络一抖动就主动丢掉不可靠消息（满载时 300 条只到 31 条，修好后 266 条以上）。

**阻塞清单**：无。

**待维护者处理**：无。

## `M3-F` 进度（2026-12-25，未完成）

- **全新 Agent 的合作游戏**：完成，名为 THAW，约 2 小时 37 分钟，只凭开发包与公开文档，从标题到结局可玩。它找到的引擎问题已全部处理：
  - 修好：界面相机什么也看不见时，场景中的不透明物体消失；带默认值的解构写法让 `haniya pack` 生成无法编译的 C；同一步刚生成的实体不能用 `ctx.has` 询问；`ctx.dt` 不是精确的 1/60；`gen.*` 写错参数名时报错看不懂。
  - 新增：`haniya relay`（坏线路）、`haniya describe player`、`defineTest` 的 `maxSteps` 与 `arguments`、`ctx.net.host` 的 `address`。
  - 改进：某个函数编译失败时发行版照常完成，只有它解释执行并写入报告。
- **自由度**（D-010 第 7 节第 1、2 条）：`Tests/Freedom` 由 `V2Release` 运行。构建做好的地图在游戏中被移动、换材质、弯曲、删除、加回、切开；工程与发行版一致，固化与不固化的画面逐像素相同。为此补上 `ctx.readMesh` 与 `g.readModel`。
- **`E01`**：正式数据在 `Tests/Benchmarks/Results`。两块显卡上三种来源的绘制、实例、三角形与显存一致；GPU 耗时相差不超过 0.9%；CPU 在 UHD 770 上不超过 2.2%；RTX 4070 SUPER 上 25 轮复测，“导入”版多 2.0%，“混合”版多 4.4%（0.03 毫秒）。画面有 5 到 7 个边缘像素不同，原因是 `.glb` 只存分解后的位置、旋转与缩放，矩阵末位有别，不是渲染故障。
- **`E02`**：两个独立 Agent 已用本引擎与 Three.js 完成同一任务，双方的画面已查看；比较结果待写入报告。
- **第一次出现的文字会卡顿**，已修好：FreeType 生成距离场时每个拉丁字母约 3.2 毫秒、汉字约 10.7 毫秒，改为自己计算后是 0.03 与 0.07 毫秒，边角处的个别错误像素也消失。村庄第 2 步由 52 毫秒降到 1.7 毫秒；独占机器时 12,000 帧中最慢约 16 毫秒，之前的 35 毫秒没有重现，可能来自文字或当时抢占显卡的其他程序。
- **未查明**：重启后回放有一次约百分之一的样本不同，未重现。
- THAW 已复核：新引擎下 9 项测试通过，打包版在单程 100 毫秒、2% 丢包的线路上双机状态一致。新引擎还发现它的菜单从来不能用鼠标点击（写了 `mousePressed(0)`，以前没有提示）；按键编号现在由类型检查拦下。
- **未做**：全量验证（双显卡、校验层、WSL、长时间运行、打包、CI）、`M3Report.md`。

## 下一位 Agent 的第一条具体动作

继续 `M3-F`（[ImplementationPlan.md](ImplementationPlan.md) 对应行）：从上面的“未做”接着做：全量验证（`build-vk` 串行全部测试、`build-c4`、双显卡、WSL、长时间运行、打包、CI），写成 `Docs/Contracts/M3Report.md`。

各任务留给 `M3-F` 的项目：Linux 上的窗口应答、管线后台创建与 `pack`；UHD 770 在 1080p、渲染分辨率不低于 75% 时 P95 不低于 30 帧；导出的 `.glb` 在其他软件中打开；关闭 `M3-H` 各能力时的帧时间对比；其他显示缩放下的预览窗口；Linux 上编译后脚本的速度。
