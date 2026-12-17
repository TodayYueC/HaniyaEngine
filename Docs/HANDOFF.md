# HaniyaEngine 交接 · 2026-12-17

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md（当前节 M1）](ImplementationPlan.md#m1) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md)。完整文档索引见 [Docs/README.md](README.md)，六大方案详析见 [TechnicalDesign.md](TechnicalDesign.md)。
> **立刻停止旧任务**：**严禁**继续做 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态

- **分支与基线**：`main`，最近代码提交 `b893365`（`M0` 基线）。本轮完成全仓库文档体系重构与 `AGENTS.md` 重写（仅改文档，未改 C++/CMake 代码，未重跑构建）；已删除 3 份过期/易致跑偏文档（`Docs/Need.md`、`Docs/StageG.md`、`Docs/Development.md`），新增 `Docs/README.md` 与 `Docs/TechnicalDesign.md`。
- **当前里程碑**：**`M1` · v2 端到端最小可玩闭环**（尚未开始编码）。
- **全周期路线（`M0 → M6/v1.0 → Post-1.0`，见 [Roadmap.md](Roadmap.md)）**：
  - `M1`（当前）：TS 宿主（直观手感）+ 轻量 JS 运行时 + v2 接入 `player`/观察 + 键鼠/音频/2D 原语 + 首个 C++ 扩展 + 第 1 个真实可玩迷你游戏。
  - `M2`：双层开放渲染契约（自动继承实例化/阴影/剔除/IBL/拾取的风格化钩子 + 底层逃生舱）+ 程序纹理 + 高颜值默认氛围（HDR/AgX/ACES/Bloom/雾/IBL）+ 最小几何原语 + 轻量热重载预览器。
  - `M3`：依赖图与增量缓存、`static` 生成器剥离（发行调用 = 0）、几何 + 程序化渲染/光影双烘焙（Shader-to-Texture / IBL / LUT / SPIR-V / `.glb` 导出）、二进制分块与独立发行、E01/E02 对照 Three.js。
  - `M4`：`Packages/` 可选扩展包生态（Jolt/Box2D、骨骼动画、Recast、Clipper2/manifold/xatlas/FastNoise2/地形/散布/2D 矢量、UI 控件库、粒子、音频流送、存档）。
  - `M5`：统一桌面编辑器（**程序化即普通模型**：与 `.glb` 同构融合、自由拖动修改并保留非破坏覆盖、万级实例按需提升、一键解绑/导出 `.glb`）。
  - `M6`：双完整代表项目、Windows/Linux 跨平台与 Steam 发行验收、**彻底清理旧 v1 / Lua / raylib**、发布 `v1.0`。

## 下一位 Agent 的第一条具体动作：`M1-A`

按 [ImplementationPlan.md#m1](ImplementationPlan.md#m1) 执行 **`M1-A`（JS 运行时选型与 v2 项目契约）**，先过 `AGENTS.md` 开工前 5 问自检：

1. 在 `Tests/Trials/` 建独立小试验，接入固定 SHA-256 的轻量 MIT 嵌入式 JS 运行时（首选 `QuickJS-ng` / `QuickJS`；不引入 V8），实测：可执行体积增量、冷启动、空 VM 内存、1 万实体 TypedArray 批量更新耗时、Windows（MSVC）与 Ubuntu（GCC）编译情况、许可证。
2. 确定 TS 开发期转译链（`.ts → ES2020+ .js`，发行包不带 `tsc`）与 `@haniya/engine` `.d.ts` 单一来源生成策略。
3. 定稿 64 位 `EntityHandle` 与 64 位种子安全编码（**禁止**直接传给精度仅 2^53 − 1 的 JS `number`，首选 `bigint` branded type 或不透明句柄并测精度），以及最小 `project.haniya` v2 清单与 C++ 扩展版本化 C ABI 草案。
4. 产出 `Docs/Decisions/D-007-JsRuntime.md`（含原始数据与复现命令），更新 [Progress.md](Progress.md) 与本文件并提交推送，然后转入 `M1-B`。

## 仓库资产现状（`M0` / `b893365`）

- **保留的零 Lua 底座（17,686 行）**：`Engine/{Base,Schema,Platform,Gpu,World,Text,Assets,Import,Content}`（11,979 行）+ `Engine/{Render,Renderer,Systems}`（5,707 行，其中 `Render`/`Renderer` 在 `M2` 打开封闭契约）；另 `Authoring`（1,229 行）。
- **冻结待 `M6-D` 清理**：`Engine/GameAPI`（Lua 5.4，3,914 行，**仅接入 `Apps/ModuleCommand.cpp`**，未接 `player`/编辑器）、`Samples/Games/*.lua`（247 行）、旧 v1 根目录文件（2,875 行）、`Compatibility/V1`、raylib 旧路径、旧 5 样例。
- **阶段 G（独立搁置）**：G05-F 异机硬件复测（Intel GL、AMD S2、原生 Linux 硬件）独立保留，不阻塞 `M1`–`M5`；历史数据见 [RenderBenchmark.md](Contracts/RenderBenchmark.md)。

## 工作区与纠偏记录

- **常用构建目录**：`build-c4`（双关）、`build-vk`（仅 Vulkan）。`build-c4` 内预下载的 `manifold`、`Clipper2`、`meshoptimizer` 归档均未接入——`M1`/`M2` 不接入，`meshoptimizer` 留待 `M3-C`，另两者留待 `M4-D`。
- **`stash@{0}`**：保留作早期 C02 历史对照，不再整体 apply。
- **历史跑分目录**：根目录 `build-g6-*` / `build-g7-*`（26 个）为阶段 G 历史测量数据，勿再新增同类目录。
- **本轮纠偏警报**：无（本轮为按用户指令执行的文档全面重构与防跑偏约束落地）。
