# HaniyaEngine 交接 · 2026-12-26

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M3` 全部完成，`M4` 进行中（维护者 2026-12-25 已发话继续）

- **`M4-K`** 进行中：第一部分已完成——点光与聚光阴影图集、多盏平行光投影、柔和阴影，契约见 [Renderer.md](Contracts/Renderer.md) 的“点光与聚光阴影、柔和阴影”。**还没做**：环境光遮蔽、屏幕空间反射、反射探针、层级深度遮挡剔除。
- **`M4-M`** ✅：三个能玩完的小游戏 `Cairn`、`Glimmer`、`Skerry`，数据与接口缺口见 [Games.md](Contracts/Games.md)。
- **`M4-I`** ✅：2D 包 `2d-kit`，扩展接口升到 ABI 8，`ctx.updateTexture` 与分部分的渲染管线，契约见 [2D.md](Contracts/2D.md)。
- **`M4-E`** ✅（分三步提交）：① 寻路包 `navigation-recast` 已完成，契约见 [Navigation.md](Contracts/Navigation.md)；② 声音包 `audio-streaming` 已完成，扩展接口升到 ABI 7，契约见 [Audio.md](Contracts/Audio.md)；③ 文字已完成：双向排版、断行、分段样式与彩色字形在内核，标记、图标与链接在 `text-extended`，契约见 [Text.md](Contracts/Text.md)。
- **`M4-C`** ✅：骨骼动画包，扩展接口升到 ABI 6，契约见 [Animation.md](Contracts/Animation.md)。
- **`M4-B`** ✅：3D 与 2D 物理包，扩展接口升到 ABI 5，契约见 [Physics.md](Contracts/Physics.md) 与 [Extensions.md](Contracts/Extensions.md) 第 3b 节。
- **`M4-J`** ✅：预制体、场景的打开、切换与叠加，契约见 [Scenes.md](Contracts/Scenes.md)。
- **`M4-A`** ✅：可选扩展包与裁剪，契约见 [Packages.md](Contracts/Packages.md)。

- **`M3-F`** ✅：退出验收、全部数据、未测与未达到的内容见 [M3Report.md](Contracts/M3Report.md)。

- **`M3-E`** ✅（分四步提交）：① 内容文件分块、并行读取、`ctx.assets` 按需加载，契约见 [Cook.md](Contracts/Cook.md) 与 [Outside.md](Contracts/Outside.md)，已完成；② 渲染管线后台创建、上传显卡不停顿，契约见 [Renderer.md](Contracts/Renderer.md) 的“不停顿的管线与上传”，已完成；③ 加载时窗口保持响应，契约见 [Runtime.md](Contracts/Runtime.md)，已完成；④ 免编译开发包、`haniya scripts`、`pack`、`verify`、许可证收集与两种模板，契约见 [Package.md](Contracts/Package.md)；`Tools/` 里的 `BuildTs`、`PackV2`、`TsPackages`、`V2Common` 与 npm 安装步骤已删除。
- **`M3-G`**：主流格式的图片、字体、模型与声音，块压缩，C++ 扩展的内容输入与字体，契约见 [Import.md](Contracts/Import.md) 与 [Extensions.md](Contracts/Extensions.md)；格式库在 `Engine/Formats`，与主程序的接口是 `Engine/Import/FormatModule.hpp`。
- **`M3-D`**：发行版不编译着色器；贴图、材质、天空与调色可以烘焙，契约见 [Cook.md](Contracts/Cook.md)，样例 `Samples/Basics/BakedLook`。
- **`M3-C`**：几何与批次优化，契约见 [Renderer.md](Contracts/Renderer.md) 的“几何优化”。
- **`M3-H`**：开放渲染能力，契约见 [Renderer.md](Contracts/Renderer.md)、[Extensions.md](Contracts/Extensions.md) 第 3a 节；`haniya describe shaders` 列出全部着色器接口。
- **`M3-O`**：玩家文件、网络、世界状态、后台任务、代码生成的声音与不开窗口的服务端，契约见 [Outside.md](Contracts/Outside.md)，小样例在 `Samples/Basics`（`SavedGame`、`EndlessMap`、`LiveMusic`、`Together`、`NoiseVolume`、`InkCartoon`、`LanternHall`、`MirrorPond`、`WindyMeadow`）。
- **`M3-N`**：`haniya` 自带 v2 说明书、`haniya new`、npm 包、约 0.6 秒的重载，契约见 [Script.md](Contracts/Script.md) 第 13、14 节，实测见 [Progress.md](Progress.md)。
- **`M3-M`**：发行构建把脚本编译成机器码，目标达到，见 [D-011](Decisions/D-011-CompiledScripts.md)。
- **`M3-L`**：预览窗口按 `F6` 直接编辑，契约见 [Editing.md](Contracts/Editing.md)。
- **`M3-K`**（`81cf44b`、`9ae3ede`）：静态地图、人工改动、断开联系、`.glb` 导出与 `haniya edit`，契约见 [Editing.md](Contracts/Editing.md)，实测见 [Progress.md](Progress.md)。
- **`M3-B`**：静态生成器剥离、发行输出 `haniya build --out`、来源查询 `haniya trace`、统一工程文件与场景加载，契约见 [Cook.md](Contracts/Cook.md) 与 [Runtime.md](Contracts/Runtime.md)。
- **`M3-A`**：构建图、磁盘缓存与 `haniya build`，契约见 [Cook.md](Contracts/Cook.md)。
- **`M2` 的结论**：[Roadmap](Roadmap.md) 的退出样例达到；与 Three.js 相比「无核心自由度缺口」部分达到；另有未达到与未测项。全部写在 [M2Report.md](Contracts/M2Report.md)。

## 2026-12-23 起的新规则与新排期（维护者确认，[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md)）

- **小任务不再全量测试**：只构建受影响的目标，跑相关测试并实际用一次；推送后不等 GitHub CI。双显卡、性能对比、长时间运行、WSL 与完整打包留到大阶段的退出任务（[AGENTS.md](../AGENTS.md) 第 4.5 节）。
- **`M3-B` 之后的顺序**：`M3-K` 静态地图 → `M3-L` 预览窗口直接编辑 → `M3-M` 脚本编译 → `M3-N` AI 入口与代码包 → `M3-O` 基础接口 → `M3-H` → `M3-C` → `M3-D` → `M3-G` → `M3-E` → `M3-F`。

## 已验证

- 抗锯齿与阴影各档、`StylizedBay` 在 RTX 4070 SUPER 和 UHD 770 上的耗时见 [Renderer.md](Contracts/Renderer.md) 与 [M2Report.md](Contracts/M2Report.md)。
- 真实窗口：微软拼音输入中文、鼠标锁定、改键后重开、预览窗口热重载，逐项结果见 `M2Report.md` 第 8 节。
- 推送后的 GitHub CI 结果以仓库 Actions 页面中最新提交的记录为准。

## 未测与未达到

- **未测**：Windows 上真实写满的磁盘（`ctx.files` 的 `full`）；跨互联网的真人联机；无显示器的 Linux 主机上的 `player --server`；高刷新率显示器；实体手柄与触摸屏；原生 Ubuntu 硬件 GPU；超过 2^31 个顶点的 OBJ。
- **未达到**：UHD 770 在 1080p 默认画质下约 19 帧（渲染分辨率 0.75、FXAA、低阴影时 P95 约 32 帧）；与 Three.js 相比的核心缺口见 `M2Report.md` 第 3 节，由 `M4-K` 补齐。
- RTX 4070 SUPER 的垂直同步节奏：该机上 FIFO 呈现不限帧，原因未查明；需要稳定帧率时用 `maxFps`。

## 纠偏警报记录与工作区

- **A6**（`M4-K`）：正式测试发现只重画一部分灯的阴影图时没有清空原来的内容，物体移走后影子还在 → 重画前清空那几张图，测试在 `ShadowTests` 的 `testKept`。
- **A6**（`M4-M`）：截图时报“缓冲已销毁”，查明是视图重建时漏掉了一个缓冲 → 与其他缓冲一起延后，测试在 `OptimizeTests` 的 `one list`。
- **A6**（`M4-M`）：CI 上 `GameGlimmer` 超时，原因是软件显卡逐帧重放 1.3 万步 → 软件显卡只重放短的测试，完整重放在有显卡的电脑上跑，每个游戏必须有短测试。
- **A6**（`M4-I`）：2D 包的报错测试没有报错，查明是引擎用了旧结果：辅助函数的参数里还有别的调用（如 `Array.from(…)`）时，堆栈指向内层调用，外层的改动没有进入缓存键 → 取最外层的调用，测试在 `ReuseTests` 的 `nestedCalls`。
- **A6**（`M4-I`）：四个包的手册都说可以按 `entity` 提问，实际会报错（JSON 里实体是文字）→ 在引擎提问入口统一还原，测试在 `Tests/Packages.py`。
- **A4**（`M4-I`）：改贴图的一小块要整张上传、可选包加 Pass 会覆盖游戏的管线、扩展不能成批读写实例 → 都作为通用接口补上。
- **A6**（`M4-E`）：函数用传入的图片定义素材时，发行构建失败，查明是把参数当成了制作它的调用 → 只选真正做出它的调用，测试在 `ReleaseTests` 的 `kits`。
- **A6**（`M4-E`）：CI 发现 `player.exe` 里有构建目录的路径，来自 libopus 的检查代码 → 编译时去掉路径，检查保留。
- **A6**（`M4-E`）：无法排版的标签以前被悄悄跳过 → `ctx.setLabel` 在调用处报错。
- **A6**（`M4-E`）：由对象里的函数制作的静态内容会使构建失败，查明是检查时把观察代码当成了函数的内容 → 比较前去掉，测试在 `ReleaseTests` 的 `kits`。
- **A4**（`M4-E`）：原料文件与加工结果会一起进发行版 → 通用选项 `{ input: true }`，没有为声音写专用代码。
- **A4**（`M4-E`）：两个可选包都移动物体时，调度器要求声明先后，而写了对方的名字又会在对方不存在时报错 → `after` 与 `before` 支持 `"名字?"`。
- **A1**（`M4-C`）：`ext_abi.h` 与各导入器变长 → 拆出 `ext_content.h`、`GltfRig`、`FbxRig`、`DaeRig`、`GltfWriteRig`；`DaeRig.cpp` 为 414 行，是单一职责的读取器，不再拆。
- **A6**（`M4-C`）：`Background` 测试在驱动缓存为空时偶尔失败，查明是新出现的物体先于它的运动向量管线画出，残留旧画面 → 两条管线都就绪才开始画，测试改为每次使用新着色器，稳定走到这条路。
- **A6**（`M4-C`）：CI 上 `V2Scenes` 报内存增长，查明是 glibc 给每个线程各留一块内存，80 轮后稳定 → 测试在 Linux 上只用一块来测，容差不变。
- **A4**（`M4-B`）：原生系统只能读列，拿不到世界位置、网格与文字 → 作为通用接口补进扩展 ABI，没有为物理写专用代码。
- **A4**（`M4-J`）：测试时发现脚本读不到嵌套物体的世界位置 → 补 `ctx.worldMatrix`。
- **已知风险**：
  - Intel UHD 770：持久化纹理在同一列表内先画后采时，只有布局转换会采到上一帧内容；复用同一图像的临时纹理也一样；`PassGraph` 与 `Graph` 的 `execute` 已加全局内存屏障规避，成因未确认。
  - 升级 QuickJS-ng 时，`cmake/QuickJs.cmake` 的补丁位置可能变化，配置阶段会报错，须逐处核对。
- **本机选显卡**：`haniya` 的命令用 `--gpu`；测 `player` 时在它旁边放 `build-vvl` 的 `vulkan-1.dll`。
- **未重现的失败**：`V2Shaders` 在一次串行测试中失败，之后 7 次都通过，当时的输出没有留下；再失败时先存下完整输出。
- **程序崩溃时**：Windows 的崩溃转储在 `%LOCALAPPDATA%\CrashDumps`。用环境变量 `_LINK_=/MAP:文件` 重新链接同一份代码得到符号地址，就能把转储里的地址对应到函数。
- **运行测试前先完整构建** `build-vk`，否则旧的测试程序会照样通过（`6d0a68a` 的 CI 因此失败）。
- **常用构建目录**：`build-c4`、`build-vk`，保持 31 个，不要新增；Windows 上不要同时跑两个 MSBuild `--parallel`；测试运行期间不要改 CMake 文件。

## 连续开发指令（维护者，2026-12-23）

维护者要求连续完成 `M3`–`M6` 全部任务和终审游戏 `M6-F`，中途不等待审查、不询问。文档中“等待审查”“由维护者确认”的停点一律取消，按北极星、[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) 第 7 节与 11 条红线自行决定，理由写进文档。顺序：

- `M3-K→L→M→N→O→H→C→D→G→E→F`
- `M4-A→J→B→C→E→I→M→K→N→L→O→D→G→H→F`
- `M5-A→B→C→D→F→E`
- `M6-A→B→C→D→F→E`

只在 `M3-F`、`M4-F`、`M5-E`、`M6-E` 做全量验证、写阶段报告并要求 CI 通过。换三种思路仍解决不了的，记入下面的阻塞清单，先做别的，每个阶段结束前回来再试。

`Net` 在 CI 上反复失败的原因已找到并修好：所用的 ENet 只声明了“不限流”标志而从不检查，网络一抖动就主动丢掉不可靠消息（满载时 300 条只到 31 条，修好后 266 条以上）。

**阻塞清单**：无。

**待维护者处理**：无。

## 下一位 Agent 的第一条具体动作

**维护者 2026-12-26 要求暂停**：等维护者发话后再继续。

接着做 `M4-K` 的其余部分（[ImplementationPlan.md](ImplementationPlan.md) 对应行），顺序与方案：

1. **环境光遮蔽**：先画一遍不透明物体的深度，半分辨率计算 GTAO，模糊并放大；只乘在环境光上，写了 `ambient` 钩子的画风不受影响，关闭时没有开销。草稿在维护者电脑的工作区里（`Engine/Renderer/Occlusion.*`、`ScreenShaders.hpp`），未提交、未加入构建、没有编译过；其中改编了 Intel XeGTAO（MIT），入库时要在 `ThirdParty.md` 登记并安装许可证。
2. **屏幕空间反射**：在材质里对那张深度求交，取上一帧的颜色，找不到时退回环境或探针。
3. **反射探针**：带范围盒的组件，拍六个面，用现有的 IBL 代码预过滤。
4. **遮挡剔除**：用上一帧可见的大物体画深度并生成层级深度，再剔除；保持原来的绘制顺序，画面与拾取必须一致。

然后按上面的顺序继续。

`M3` 留下、需要记住的：

- NVIDIA 显卡上进程内存每帧约增加 80 字节，判断来自驱动，见报告第 8.4 节；引擎自己的内存不增长。
- 类型检查器与 C 编译器在这台机器上各有一次偶发的异常退出，根因未查到；前者再出现时看工程的 `.haniya/tsc.log`。
- 重启后回放有一次约百分之一的样本不同，未重现。
- 查内存增长的办法：临时替换全局的 `operator new`，记录预热后仍存活的分配与调用栈，再用 `_LINK_=/MAP:文件` 得到的符号表对应到函数。
