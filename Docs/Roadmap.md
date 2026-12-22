# HaniyaEngine 全周期演进路线图（M0 → v1.0）

**版本**：v2.2 · 2026-12-22 · 按 [D-008](Decisions/D-008-AssetFormats.md) 与 [D-009](Decisions/D-009-CapabilityFirst.md)，主流资产格式与登记的能力缺口须在 `M6` 代表项目开工前全部补齐。v2.0（2026-12-17）依据 [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) 与 [TechnicalDesign.md](TechnicalDesign.md) 制定。

本路线图规划 HaniyaEngine **从当前代码基线（`M0` / `b893365`）到最终完整商业可用引擎（`v1.0` / `M6`）及 `Post-1.0`** 的完整演进路径。推进严格以**真实可运行退出样例与实测证据**为准，不按日历、代码行数或主观百分比宣称完成度。

---

## 1. 诚实起点：`M0` 当前状态（`b893365`）

- **已沉淀的零 Lua 原生底座（17,686 行）**：`Base` (312)、`Schema` (147)、`Platform` (310)、`Gpu` (4,334)、`World` (2,611)、`Systems` (753)、`Render` (2,265)、`Renderer` (2,689)、`Text` (790)、`Assets` (1,423)、`Import` (467)、`Content` (1,585)，另 `Authoring` (1,229)。
- **关键缺口（为何此刻 v2 尚不可用）**：
  1. `Engine/GameAPI`（Lua，3,914 行）仅接入 `Apps/ModuleCommand.cpp`，**未接入 `player` 与编辑器**；已按 D-006 冻结，待 M1 替换为 TypeScript。
  2. `Render`/`Renderer` 契约封闭（固定 5 顶点属性、`RGBA8/R8`、`float[4]` 参数、仅 `shade(Surface)` / `effect(float2)`），`haniya_gpu` 能力尚未释放。
  3. 尚无依赖图、磁盘缓存、静态生成器构建期剥离、程序化渲染烘焙与 v2 二进制独立发行包。
  4. 旧 v1（根目录 2,875 行 + raylib + 5 样例）可运行但与 v2 割裂，已冻结作参考。

---

## 2. 演进总图（垂直切片推进）

```mermaid
flowchart LR
    M0["M0 当前基线\nb893365 底座"]
    M1["M1 最小可玩闭环\nTS + Player + C++扩展"]
    M2["M2 开放渲染与自由度\n双层Shader + 氛围 + 预览"]
    M3["M3 构建期双烘焙与发行\n几何+光影烘焙 + 对标Three.js"]
    M4["M4 可选扩展包生态\n物理/动画/导航/高级几何/UI"]
    M5["M5 统一桌面编辑器\n程序化即GLB + 人机协作"]
    M6["M6 1.0 发行与清理\n跨平台 + 代表项目 + 去v1"]
    P1["Post-1.0 长期扩展\n联机/移动/Metal/WebGPU"]

    M0 --> M1 --> M2 --> M3 --> M4 --> M5 --> M6 --> P1
```

---

## 3. 六大里程碑总览（`M1`–`M6`）与退出门槛

每个里程碑的详细任务拆解、代码落点与禁止事项见 [ImplementationPlan.md](ImplementationPlan.md)。

| 里程碑 | 定位与核心目标 | 核心交付物 | 硬性退出门槛（未过禁进下一阶段） | 阶段达成标志 |
| --- | --- | --- | --- | --- |
| **M1** | **v2 最小可玩闭环** | 锁定轻量 JS 运行时（`D-007`）；TS 宿主与 `@haniya/engine` `.d.ts`（Three.js 式直观手感）；v2 接入 `player` 与离屏观察；键鼠/窗口/DPI/短音效/2D 裁剪/文字原语；项目级 C++ 原生扩展 C ABI | 用 TS（+ 1 个最小 C++ 扩展）做出 **第 1 个真实可玩迷你游戏**（含自绘 UI、文字、音效、键鼠交互、程序化网格），在干净目录独立打包跑通一局；AI 可无窗口回放、截图、拾取、改规则复测 | **v2 首次真正能做游戏** |
| **M2** | **Three.js 级自由度与风格化渲染** | 开放 `VertexLayout`/局部更新、多格式纹理/RT/Cubemap/`GpuBuffer`；**双层着色**（自动继承实例化/阴影/剔除/IBL/拾取的 `vertex/surface/light/sky/fog/effect` 钩子 + 完整顶点/片元逃生舱）；程序纹理原语（`DataTexture`/`CanvasTexture`）；轻量 RenderPass/Compute；默认氛围（HDR/AgX/ACES/Bloom/雾/程序天空/IBL）；最小核心几何原语；第一批主流格式（PNG/JPEG/BMP/TGA/GIF/HDR、glTF/GLB/OBJ、WAV/OGG/MP3/FLAC）；放开脚本、资源与导入的固定上限；手柄、触摸、鼠标锁定、全屏与完整声音控制；抗锯齿、阴影设置与渲染插值；轻量热重载预览器 | 1 个真实 **3D 风格化交互场景** 同时展示：程序化建筑 + 导入 `.glb`（共享同一风格光影）+ IBL + 自定义 `vertex` 水面/风吹草 + `light` 风格化着色 + 深度描边后处理 + 10 万级 Compute 粒子 + TS 自绘 UI；支持热重载；Vulkan 校验层零错误 | **达成 Three.js 核心创作自由度** |
| **M3** | **构建期双烘焙与零开销发行** | 统一构建图与不可变缓存；场景编译与 `static` TS 生成器剥离；**几何优化**（去重/保留成员映射的实例化与簇合批/`meshoptimizer` LOD 与 meshlet）；**程序化渲染/光影固化**（Shader-to-Texture 静态材质烘焙、程序天空 → IBL 烘焙、1D/3D LUT 烘焙、KTX2 可选压缩、Slang 变体预编译）；静态生成资产导出标准 `.glb`；点光与聚光阴影、环境光遮蔽、屏幕空间反射、遮挡剔除、多渲染目标、3D 纹理与原生 Vulkan 出口；后台加载；第二批主流格式（WebP/EXR/DDS/KTX2/SVG/PSD、FBX/DAE 静态模型、WOFF/BMFont）与构建期统一转换；二进制分块与 v2 独立发行包 | 删除全部源码、TS 生成脚本与原始资产后干净运行；**`static` 生成器运行时调用 = 0**；正式包运行时 Shader 编译 = 0；完成 **E01**（程序化/导入/混合三版效率一致）与 **E02**（独立 Agent 对照 Three.js）实测报告；对比烘焙前后 GPU 帧时间 | **兑现“Three.js 自由度 + 远超性能”** |
| **M4** | **可选扩展包生态（`Packages/`）** | 包清单 `package.haniya` 与按需裁剪（构建期包不进玩家包）；首批官方包：`physics-jolt`、`physics-box2d`、`animation-gltf`（骨骼/蒙皮/轨道/混合）、`navigation-recast`、`geometry-clipper2`、`geometry-manifold`、`geometry-xatlas`、`noise-fastnoise2`、`terrain-scatter`、`vector-2d`、`ui-kit`、`particles`、`audio-streaming`、`video`、`save-state`、`net-client`、`text-extended`；FBX/DAE 骨骼动画、长音乐流式播放、直接播放 MP4/WebM；体积雾、景深、运动模糊、贴花等高级画面效果 | 分别用 1 个 **3D 动作/生存原型**（Jolt + 骨骼 `.glb` + 导航 + 地形散布 + 存档）和 1 个 **2D 游戏原型**（Box2D + 2D 矢量/TileMap + UI）验证按需组合；未启用包零体积增重 | **具备完整商用游戏领域能力** |
| **M5** | **统一桌面编辑器与人机协作** | 后端无关的 `Operations/` 工程操作与统一观察服务；基于 SDL3 + Vulkan + ImGui 的单一工作区（无简洁/专业双模式）；视口/Gizmo、层级、检查器、资产浏览器、构建/性能/控制台；**程序化即普通模型**无缝拖动编辑（非破坏三方覆盖、万级实例选中按需提升、一键解绑/导出 `.glb`）；圈选审查与前后对照 | 人与 AI 分别完成同一套任务（导入 `.glb` + 程序化街区 + 拖动修改/改色 + 重跑 TS 保留覆盖 + 一键导出 `.glb` + 圈选拒绝/接受提案 + 保存重开 + 独立导出），2D 与 3D 各一次，记录操作录像/截图与失败恢复 | **真正好用的人机混合创作工作区** |
| **M6** | **1.0 发行与旧架构清理（v1.0）** | 完结两款完整代表项目（3D 混合风格化街区 + 独立 2D 运输游戏）；Windows 与 Linux 干净目标机长时稳定性与性能验收；Steam PC 发行流（安装/更新/存档迁移/离线符号/崩溃定位）；外部开发者复现文档；归档兼容点并**彻底移除旧 v1、`Engine/GameAPI` Lua 与 raylib** | 两个代表项目在 Windows + Linux 无开发环境目标机通过完整游玩、存档升级与回退；默认构建零 raylib/Lua/旧 v1 残留；[D-008](Decisions/D-008-AssetFormats.md) 必须支持的格式与 [D-009](Decisions/D-009-CapabilityFirst.md) 登记的能力在代表项目开工前全部通过，发布前复验；全仓库成熟度与已知限制如实发布 | **HaniyaEngine v1.0 正式发布** |

---

## 4. `Post-1.0` 长期扩展（`M6` 之后按需立项）

以下方向在 `v1.0` 稳定前**绝不**挤占主线资源：
- **多人联机包**（权威服务器固定步、增量快照、预测回滚、断线重连）；
- **更多资产格式**（USD、Alembic；常用格式已提前到 `M2`–`M4`，见 [D-008](Decisions/D-008-AssetFormats.md)）；
- **更多图形后端与平台**（macOS / iOS 原生 Metal 或 KosmicKrisp、Windows/Xbox D3D12、Android Vulkan）；
- **高端渲染特性包**（实时光线追踪、硬件 Mesh Shader、动态 GI、体积云、FSR/DLSS；抗锯齿与体积雾已提前到 `M2`–`M4`。项目可经 `M3-H` 的原生 Vulkan 出口提前自行接入，见 [D-009](Decisions/D-009-CapabilityFirst.md)）；
- **Web 导出**（WebGPU + WASM，仅在原生 PC 成熟后单独立项，不倒逼原生架构妥协）。

---

## 5. 逐阶段能力矩阵

`—` 未开始 · `◐` 原型/部分 · `●` 核心可用 · `★` 完整/成熟 · `🔒` 冻结历史

| 能力域 | M0（现状） | M1 | M2 | M3 | M4 | M5 | M6（v1.0） |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| v2 TypeScript + `.d.ts` + 热重载 | — | ● | ● | ★ | ★ | ★ | ★ |
| C++ 项目级原生扩展 | — | ● | ● | ● | ★ | ★ | ★ |
| v2 `player` 可玩运行与键鼠/音频/2D 原语 | — | ● | ● | ★ | ★ | ★ | ★ |
| 双层开放渲染（风格化钩子 + 逃生舱 + 默认氛围） | ◐（底层有） | ◐ | ● | ★ | ★ | ★ | ★ |
| 程序纹理（`DataTexture`/`CanvasTexture`/Shader 烘焙） | ◐（基础） | ◐ | ● | ★ | ★ | ★ | ★ |
| 构建期几何 + 渲染/光影双烘焙 & `static` 剥离 | — | — | — | ● | ★ | ★ | ★ |
| 程序化与 `.glb` 同构融合 & 导出 `.glb` | ◐（数据层） | ◐ | ◐ | ● | ● | ★ | ★ |
| 无固定上限的资源与脚本预算（[D-009](Decisions/D-009-CapabilityFirst.md)） | ◐ | ◐ | ● | ★ | ★ | ★ | ★ |
| 手柄 / 触摸 / 鼠标锁定 / 完整声音控制 | — | — | ● | ● | ★ | ★ | ★ |
| 抗锯齿 / 多光源阴影 / 环境光遮蔽 / 遮挡剔除 / 体积效果 | — | — | ◐（抗锯齿） | ● | ★ | ★ | ★ |
| 主流图片 / 模型 / 音频 / 视频 / 字体格式（[D-008](Decisions/D-008-AssetFormats.md)） | ◐（导入库） | ◐ | ◐（第一批） | ◐（第二批） | ● | ● | ★ |
| 物理 / 骨骼动画 / 导航 / 高级几何 / UI 包 | — | — | — | — | ● | ★ | ★ |
| AI 无窗口观察与自动化验证闭环 | ◐（仅 CLI） | ● | ● | ● | ● | ★ | ★ |
| 轻量实时预览器 | — | — | ● | ● | ● | 融入编辑器 | 融入编辑器 |
| 统一人工桌面编辑器（含拖放/覆盖/圈选） | 🔒（旧 v1） | 🔒 | 🔒 | 🔒 | 🔒 | ● | ★ |
| 跨平台（Win/Linux）独立发行与去 v1/Lua/raylib | 🔒（旧 v1） | ◐（最小包） | ◐ | ● | ● | ● | ★ |

---

## 6. 每次里程碑验收必留证据

1. 提交哈希、平台、CPU/GPU/驱动、CMake 配置、分辨率、种子与固定输入；
2. 真实运行截图、GPU ID 拾取与 `core.Origin` 追溯结果、可独立运行的打包产物；
3. 冷启动、首帧、帧时间 `P50 / P95 / P99`、CPU/GPU 分项、Draw Call、峰值内存与显存、包体体积（与关闭优化版对照，缺测标“未测”，禁填零）；
4. M3 起另记：`static/load/dynamic` 生成器调用计数、运行时 Shader 编译计数、冷/增量/无改动构建耗时、程序化 vs 导入 vs 混合三版对比、烘焙 vs 实时 FBM/天空 GPU 耗时，以及 E02 对照 Three.js 的代码量/Token/首次成功率/修改效率；
5. M5 起另记：人工与 AI 完成同一任务的耗时、误操作、恢复步骤与工具调用次数。
