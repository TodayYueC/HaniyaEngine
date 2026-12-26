# HaniyaEngine 文档总索引

> **单一真相源（Single Source of Truth）**：本仓库精简并锁定了文档结构。每份文档只负责单一职责；若任意两份文档表述冲突，**严格按下方权威层级由高到低裁决**。

## 1. 权威层级与文档地图

| 层级 | 文档 | 状态 | 唯一职责 |
| :---: | --- | :---: | --- |
| **1** | [AGENTS.md](../AGENTS.md) | 现行（强制） | AI Agent 启动协议、11 条不可逾越红线、自我纠偏机制、验证节奏、代码纪律（推送细则在不入库的本地文件 `AGENTS.local.md`） |
| **2** | [D-006 · 精简开放内核与 TypeScript](Decisions/D-006-OpenCoreAndTypeScript.md) | 现行（最高 ADR） | 2026-12-17 方向纠偏审计、四项正式决定、既有资产去留与防跑偏红线 |
| **3** | [HaniyaEngine.md](HaniyaEngine.md) | 现行 | 产品定位、北极星（AI 主导开发）、场景与渲染准则、四层架构、冲突裁决优先级、内核/包/项目/延后边界与成熟度评级 |
| **4** | [TechnicalDesign.md](TechnicalDesign.md) | 现行 | 六大核心工程方案的深度分析与取舍（语言/运行时、C++ 扩展与包、TS 直观 API、双层开放渲染、构建期双烘焙、程序化即普通模型） |
| **5** | [Roadmap.md](Roadmap.md) | 现行 | 从当前基线（`M0`）到 `v1.0` 完整引擎（`M1`–`M6`）及 `Post-1.0` 的全周期演进路线与能力矩阵 |
| **6** | [ImplementationPlan.md](ImplementationPlan.md) | 现行 | 可执行的 `M1`–`M6` 任务拆解、代码落点、验收标准、禁止事项、旧编号映射与证据模板 |
| **7** | [Architecture.md](Architecture.md) | 现行（A2.0） | 长期模块依赖方向、身份/空间/事务/ECS/渲染/构建/观察不变量（`A01`–`A16`） |
| **8** | [HANDOFF.md](HANDOFF.md) · [Progress.md](Progress.md) | 动态更新 | `HANDOFF.md` 是跨会话交接接力棒（下一步第一条动作）；`Progress.md` 是经实测核验的客观进度台账 |

### 专题指南与规范（服从上表）

| 文档 | 对应阶段 | 说明 |
| --- | --- | --- |
| [GameDevelopment.md](GameDevelopment.md) | 现行 | 用引擎做游戏的指南：工程结构、可直接运行的示例、常用命令，以及哪些由引擎提供、哪些自己写 |
| [Assets.md](Assets.md) | 现行 + M3–M4 | C02 `contentc` 规范化导入现状，以及程序化与 `.glb` 同构资产流程 |
| [Build.md](Build.md) | M3 进行中 | 依赖图、增量缓存、几何与程序化渲染/光影双烘焙、二进制分块与发行验收 |
| [EditorDesign.md](EditorDesign.md) | **M5 后置** | 统一桌面工作区与“程序化即普通模型”交互规范（M1–M4 不抢跑） |
| [AgentFeedback.md](AgentFeedback.md) | 现行/M5 | AI 无窗口感知与协作闭环（旧 v1 `feedback`/`inbox` 已冻结） |
| [ThirdParty.md](../ThirdParty.md) | 现行台账 | 当前仓库实际固定版本与 SHA-256 的第三方依赖与许可证 |

### 架构决策记录（`Docs/Decisions/`，不可变历史 + 状态头）

- [D-001](Decisions/D-001-GameLanguage.md) · Lua 5.4（**已取代**，见 D-006）
- [D-002](Decisions/D-002-RenderBackend.md) · 保留 raylib（**已取代**，见 D-003）
- [D-003](Decisions/D-003-ModernRendering.md) · Vulkan 1.3+ 主力 + SDL3 + Slang（**现行，开放契约部分由 D-006 修订**）
- [D-004](Decisions/D-004-ProceduralAuthoring.md) · 程序化创作与构建优化（**现行，语言/标准库归属/双烘焙由 D-006 修订**）
- [D-005](Decisions/D-005-Text.md) · FreeType + HarfBuzz SDF 文字（**现行**）
- [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) · 精简开放内核、TypeScript 与 M1–M6 重排（**现行，最高 ADR**）
- [D-007](Decisions/D-007-JsRuntime.md) · 嵌入式 JS 运行时选型（QuickJS-ng）、TS 转译链、64 位句柄与扩展 C ABI（**现行**）
- [D-008](Decisions/D-008-AssetFormats.md) · 主流图片、模型、音频、视频与字体格式，`M6` 代表项目开工前必须完成（**现行，修订 D-006 的格式安排**）
- [D-009](Decisions/D-009-CapabilityFirst.md) · 能力优先：放开无依据的上限，登记能力缺口与排期（**现行，补充 D-006**）
- [D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) · 代码产出真实的模型与地图，脚本随包编译成机器码，引擎与 AI 的分工，小任务只测功能（**现行，补充 D-006 与 D-009，修订 D-007 的发行方式**）
- [D-011](Decisions/D-011-CompiledScripts.md) · 发行构建把脚本编译成机器码：做法、实测与边界

### 实现契约（`Docs/Contracts/`）

仅描述**当前仓库已实现代码**的接口与测试，不代表最终目标设计：
- **保留底座（现行）**：`Base.md`、`Schema.md`、`Identity.md`、`Hierarchy.md`、`Generation.md`、`Overrides.md`、`Session.md`、`Journal.md`、`World.md`、`Schedule.md`、`Systems.md`、`Replay.md`、`Assets.md`、`Dependencies.md`、`Gpu.md`、`Frame.md`、`Text.md`、`RenderBenchmark.md`。
- **v2 新增契约与门禁报告（现行）**：[Script.md](Contracts/Script.md)、[Extensions.md](Contracts/Extensions.md)、[Packages.md](Contracts/Packages.md)、[2D.md](Contracts/2D.md)、[Import.md](Contracts/Import.md)、[Cook.md](Contracts/Cook.md)、[Package.md](Contracts/Package.md)、[Runtime.md](Contracts/Runtime.md)、[Scenes.md](Contracts/Scenes.md)、[Physics.md](Contracts/Physics.md)、[Animation.md](Contracts/Animation.md)、[Navigation.md](Contracts/Navigation.md)、[Audio.md](Contracts/Audio.md)、[Text.md](Contracts/Text.md)、[Editing.md](Contracts/Editing.md)、[Outside.md](Contracts/Outside.md)、[Games.md](Contracts/Games.md)、[M1Report.md](Contracts/M1Report.md)、[M2Report.md](Contracts/M2Report.md)、[M3Report.md](Contracts/M3Report.md)。
- **M2 已开放的契约（现行）**：[Render.md](Contracts/Render.md)、[Renderer.md](Contracts/Renderer.md)。
- **已冻结（历史/待替换）**：`GameAPI.md`（R05 Lua）、`Pipeline.md`（R08 raylib）、`V1.md`（含旧 v1 快捷命令参考）、`V1Game.md`、`Baseline.md`、`Migration.md`。

## 2. 按角色推荐阅读顺序

- **AI Agent 接手开发**：只需先读 `AGENTS.md` → `HANDOFF.md` → `ImplementationPlan.md`（仅当前里程碑节）→ `D-006` 与 `D-010`，再直接看对应源码。
- **人类开发者/贡献者**：`README.md`（英文，中文版为 `README.zh-CN.md`，两份须同步修改）→ `HaniyaEngine.md` → `TechnicalDesign.md` → `Roadmap.md` → `ThirdParty.md`。
- **外部复用与授权**：核心源码始终为 MIT；任何新引入的第三方库或开源模块片段须在 [ThirdParty.md](../ThirdParty.md) 登记版本、SHA-256、许可证与分发范围，且类型不得泄漏进公开头。

## 3. 已清理的过期文档（保留于 Git 历史）

2026-12-17 清理了三份导致冲突或范围膨胀的文档（如需追溯可查提交 `b561146` 之前的 Git 历史）：
- `Docs/Need.md`：早期未分优先级的全量愿景，已由 `HaniyaEngine.md` 与 `D-006` 替代。
- `Docs/StageG.md`：旧 `506cf3b` 阶段 G 微计划，实测事实已保留在 `Contracts/RenderBenchmark.md` 与 `Progress.md`。
- `Docs/Development.md`：与 `AGENTS.md`、`Docs/README.md`、`TechnicalDesign.md` 重复的短指南。
