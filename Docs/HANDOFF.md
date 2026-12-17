# HaniyaEngine 交接 · 2026-12-17（D-006 方向修订后）

> **接手必读**：[D-006](Decisions/D-006-OpenCoreAndTypeScript.md) 与 [执行手册第 1 节（M1–M4）](ImplementationPlan.md#rules)。
> **立刻停止旧任务**：**不要**继续做 P02 内置几何算子，**不要**向 `Engine/GameAPI`（Lua）新增绑定，**不要**给旧 v1 加功能，**不要**继续跑 960×540 微基准刷榜。

## 当前状态

- **分支与基线**：`main`，最近代码提交 `b893365`（P01 Milestone 1）。本轮完成了全仓库核心文档的方向纠偏重写（仅改文档，未改 C++/CMake 代码，未重跑构建）。
- **唯一现行路线**：**M1 → M2 → M3 → M4**（垂直切片，详见 [ImplementationPlan.md](ImplementationPlan.md#m1)）。
  - **M1（当前）**：v2 端到端最小可玩闭环（TypeScript（直观零样板 API）+ 轻量 JS 运行时 + v2 接入 `player`/观察 + 输入/音频/2D 原语 + 首个 C++ 原生扩展 + 第 1 个可独立打包运行的真实迷你游戏）。
  - **M2**：打开 `Render/Renderer` 封闭契约（自定义顶点属性/局部更新、HDR/Float/Cubemap/RT、**双层着色：自动继承实例化/阴影/剔除/IBL/拾取的 `vertex/surface/light/sky/fog` 风格化钩子 + 完整顶点+片元逃生舱**、程序纹理原语、轻量 RenderPass + 深度采样 + Compute、开箱高颜值默认氛围 HDR/ACES/AgX/Bloom/雾/IBL、最小核心几何原语）+ 轻量热重载预览器。
  - **M3**：依赖图与增量缓存、`static` 生成器构建期求值与剥离（发行调用 = 0）、**几何与程序化渲染/光影双烘焙**（去重/实例化/LOD/meshlet、Shader-to-Texture 静态材质烘焙、程序天空 → IBL 烘焙、1D/3D LUT 烘焙、Shader 预编译、可选 `.glb` 导出）、二进制分块与独立发行、E01/E02 对照 Three.js 实测。
  - **M4**：`Packages/` 可选扩展包（Jolt/Box2D 物理、骨骼动画、Recast 导航、Clipper2/manifold 等）+ 统一桌面编辑器（**程序化即普通模型**：与 `.glb` 同构融合、自由拖动修改并保留非破坏覆盖、一键解绑/导出 `.glb`）+ 清理旧 v1/Lua/raylib。

## 防跑偏红线（写代码前逐条核对）

1. **垂直切片门禁**：M1 真实可玩迷你游戏未在干净目录独立打包跑通前，禁止启动 M2/M3 或横向加无关功能。
2. **单一脚本语言**：v2 正式新项目只支持 **TypeScript**（+ **C++20 项目级原生扩展** + **Slang**）；禁止再往 Lua (`Engine/GameAPI`) 加代码，禁止引入第二套脚本语言或 6–7 语言绑定体系。
3. **禁止封闭大字典**：M2 之前不重启 P02；复杂几何、物理、动画、UI 一律放项目代码或 `Packages/` 可选包。
4. **禁止无目标刷榜**：不新增与当前里程碑验收无关的 `build-*` 跑分目录。
5. **禁止 v1 倒灌**：旧 v1 与 5 个旧样例已冻结，不为它们加功能，也不为了兼容 v1 限制 v2 设计。
6. **控制文件体量**：遵循 `AGENTS.md` 模块化要求，避免再写出 1,500+ 行单文件胶水（`Modules.cpp` 1,982 行与 `ContentBindings.cpp` 1,499 行是反面教材）。
7. **风格化钩子不得破坏通用管线**：自定义 `vertex` / `surface` / `light` / `sky` / `fog` 钩子必须默认自动继承实例化、阴影、GPU 剔除、IBL 与 GPU ID 拾取，不逼迫 AI 为换画风重写整套管线。

## 下一步直接任务：`M1-A`

按 [执行手册 M1](ImplementationPlan.md#m1) 从 **`M1-A`（JS 运行时选型与 v2 项目契约）** 开始：

1. 在独立小试验目录实测轻量、MIT/宽松许可的嵌入式 JS 运行时（首选 `QuickJS-ng` / `QuickJS`；不默认引入重型 V8），记录二进制增量、冷启动、内存、1 万实体批更新耗时、Windows（MSVC）与 Ubuntu 编译情况、许可证与固定 SHA-256。
2. 明确 TS 转译策略（开发/构建期将 `.ts` 转译为 JS，发行包不带 `tsc`）与 `@haniya/engine` `.d.ts` 单一来源生成方案。
3. 定稿 64 位 `EntityHandle` 与 64 位种子的安全编码（**禁止**直接传给精度仅 2^53 − 1 的 JS `number`）及最小 `project.haniya` v2 清单。
4. 产出 `Docs/Decisions/D-007-JsRuntime.md` 并附实测数据与复现命令，随后依次推进 `M1-B` → `M1-C` → `M1-D` → `M1-E`。

## 仓库资产现状（基于 `b893365`）

- **保留底座（零 Lua 依赖）**：`Engine/{Base,Platform,Gpu,World,Text,Assets,Import,Content,Schema}`、`Authoring`。`contentc` 与 `earcut.hpp 2.2.4` 保留。
- **保留内核、M2 打开契约**：`Engine/Render`、`Engine/Renderer`（当前 `MeshData` 写死 5 属性、`TextureData` 仅 `RGBA8/R8`、`MaterialData`/`MeshInstance` 仅 `float[4]`、`Renderer` 仅暴露 `shade(Surface)` 与 `effect(float2)` 且无自定义顶点/RT/深度/Compute）。
- **冻结待替换**：`Engine/GameAPI`（Lua 5.4，3,914 行，**仅接入 `Apps/ModuleCommand.cpp`**，未接入 `player` 或编辑器）与 `Samples/Games/*.lua`（共 247 行）。
- **冻结参考**：旧 v1 根目录文件、`Compatibility/V1`、raylib 旧路径、`Samples/{Harbor,Switchback,Glide,Orchard,Valley}.json` 与旧导出脚本。
- **阶段 G（独立搁置）**：Vulkan 1.3 RHI 与渲染器已验证可用，v2 直接以 Vulkan 为主力。G05-F 异机硬件复测（Intel GL、AMD S2 同画质、原生 Linux 硬件）独立保留，不阻塞 M1–M3；OpenGL 兼容后端不拖累 M2 开放契约上限。详见 [StageG.md](StageG.md) 与 [RenderBenchmark.md](Contracts/RenderBenchmark.md)。

## 本地工作区与未提交项

- **常用构建目录**：`build-c4`（双关）、`build-vk`（仅 Vulkan）、`build-doc-audit`（双后端含 SDL GL）。`build-c4` 内曾预下载 `manifold v3.0.1`、`Clipper2 1.5.4`、`meshoptimizer v0.23` 源码归档（均未接入）：**M1/M2 不接入**，`meshoptimizer` 留待 M3-C 评估，另两者留待 M4-A 可选包。
- **`AGENTS.md`**：存在用户的本地未提交修改（新增“代码要求”与“完成一定任务后直接提交推送”），**保持原样，切勿回滚或误覆写**。
- **`stash@{0}`**：保留作 C02 早期历史对照，不再整体 apply。
- **历史跑分目录**：根目录 `build-g6-*` / `build-g7-*` 为阶段 G 历史测量数据，暂留作证据（勿再新增同类目录）。
