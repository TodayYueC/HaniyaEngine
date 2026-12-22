# HaniyaEngine 执行手册（M1–M6）

**版本**：P3.0 · 2026-12-17 · 依据 [D-006](Decisions/D-006-OpenCoreAndTypeScript.md)、[TechnicalDesign.md](TechnicalDesign.md) 与 [Roadmap.md](Roadmap.md) 全新编写。

本手册是**唯一现行开发执行清单**。接手开发前必须先读 [AGENTS.md](../AGENTS.md) 与 [HANDOFF.md](HANDOFF.md)。历史 P1 阶段（F01–F06、D01–D08、R01–R09、阶段 G、C01–C02、P01 Milestone 1）已完成或冻结，原始详文保留在 Git 历史（提交 `b561146` 及之前），本手册只保留紧凑映射表。

---

## 1. 铁律与执行规则

1. **严格按序、垂直切片**：按 `M1 → M2 → M3 → M4 → M5 → M6` 推进。当前里程碑的**退出样例**未通过验收前，禁止启动下一里程碑或横向加无关功能。
2. **禁止范围漂移**：每个任务表下方都写了**“本阶段明确禁止”**；触碰即违反 [AGENTS.md](../AGENTS.md) 红线。
3. **单文件与模块化纪律**：核心与绑定按职责拆分为清晰小文件（单文件警戒线见 [AGENTS.md](../AGENTS.md)），公开头严禁泄漏 JS 运行时、Vulkan、SDL、Slang、ImGui 或第三方库类型。
4. **先验证、再交付**：禁止通过删测试、放宽容差或跳过校验过关；每完成一个子任务，立即更新 [HANDOFF.md](HANDOFF.md) 与 [Progress.md](Progress.md) 并按规范提交推送。
5. **诚实口径**：`M0` 基线 `b893365` 中旧 v1 与 `Engine/GameAPI`（Lua）均已冻结，不得拿旧 v1 测试当作 v2 验收通过。

---

<a id="m1"></a>
## 2. M1 · v2 端到端最小可玩闭环

**目标**：彻底打通 `TS 源码 → 转译/加载 → v2 World → Vulkan player 真实运行 & 独立打包 → AI 无窗口观察`，落地首个项目级 C++ 原生扩展，跑通第 1 个真正可玩的 v2 迷你游戏。

| 编号 | 前置 | 核心交付 | 主要代码落点 | 验收标准（含异常用例） |
| --- | :---: | --- | --- | --- |
| **M1-A** | M0 | **JS 运行时选型与 v2 项目契约**。实测锁定轻量 MIT/宽松许可嵌入式 JS 运行时（首选 `QuickJS-ng` / `QuickJS`；不默认引入 V8），测体积增量、冷启动、内存、1 万实体批更新、MSVC/GCC 编译与许可证；定稿 TS 开发期转译链（发行包不带 `tsc`）；定稿 64 位 `EntityHandle` / 种子安全编码（禁直传 `number`）；定稿最小 `project.haniya` v2 清单与 C++ 扩展极简 C ABI 草案 | `Tests/Trials/`、`cmake/`、`Docs/Decisions/D-007-JsRuntime.md`、`ThirdParty.md` | Windows 与 Ubuntu 编译通过；覆盖 `EntityHandle` 超过 2^53 精度不失真；记录语法错误行列与完整原始基准数据 |
| **M1-B** | M1-A | **v2 TypeScript 宿主模块**。新建 `Engine/Script/`（模块化拆分为宿主/组件/查询/内容图/资源/类型导出等小文件，取代冻结的 Lua `GameAPI`）。API 表面保持 Three.js 式的直观简洁（函数/对象组合、TypedArray、避免冗长字符串键嵌套），底层捕获为不可变 `Engine/Content` 图与稳定 `MemberRef`。支持：组件（`f32/f64/i32/bool/vec2/vec3/vec4/entity/string`）、TypedArray 批量列读写、系统与固定步调度、实体增删与层级、ES 模块 `import`、热重载失败保留旧版、内存/中断预算、单一来源生成 `@haniya/engine` `.d.ts` 与 `describe` | `Engine/Script/`、`Tests/Contracts/ScriptTests.cpp`、`Docs/Contracts/Script.md` | 同一声明产出 `.d.ts` 与运行时校验；`tsc --noEmit` 在运行前拦截类型错；循环 `import`、越权写、语法错、超预算均定位行列并保留旧态；公开头零 JS 类型泄漏 |
| **M1-C** | M1-B | **v2 接入 `player`、观察与交互原语**。将 v2 `World` + `Script` 接入 Vulkan `player`（脱离仅挂 `ModuleCommand.cpp` 的状态）与无窗口离屏观察命令（截图、GPU ID 拾取、`core.Origin` 追溯、回放）。向 TS 暴露最小交互原语：键盘、鼠标位置/按键/滚轮、窗口尺寸/DPI、2D 裁剪矩形（scissor）、文字绘制与测量（复用 `haniya_text`）、基础短音效触发 | `Engine/Runtime/`、`Apps/VulkanPlayer.cpp`、`Apps/`、`Engine/Render/` | `player` 打开 v2 窗口响应键鼠与缩放；无窗口 `haniya` 命令输出同一帧颜色图、ID 拾取与源码来源；失焦无粘滞输入；无音频设备静音不崩溃 |
| **M1-D** | M1-C | **项目级 C++ 原生扩展入口**。实现版本化 C ABI（`haniya/ext_abi.h`）与头文件-only C++20 包装（`haniya/ext.hpp`），支持项目目录 `Extensions/<Name>/` 编为动态库（DLL/SO），零修改 `Engine/` 源码即可注册内容图算子、ECS 系统或导出 TS 批量函数，随项目构建与打包 | `Engine/Extensions/`、`Samples/Games/`、`Tests/Contracts/ExtensionTests.cpp` | 独立扩展零改 `Engine/` 编译、加载、由 TS 调用并安全卸载；ABI 版本不匹配或缺失导出符号返回清晰错误不崩溃 |
| **M1-E** | M1-D | **M1 退出演示 + 最小 v2 独立打包**。用 TS（+ 1 个最小 C++ 扩展）制作第 1 个真实可玩迷你游戏（如 2D/3D 混合俯视角收集/避障，含 TS 自绘开始/计分/结束 UI、键鼠交互、文字、音效、至少 1 个程序化网格），并交付最小 v2 独立打包命令（含依赖/许可，脱离源码目录运行） | `Samples/Games/Starter/`、`Tools/`、`Docs/Contracts/M1Report.md` | 干净目录双击 `player` 玩通一局；AI 无窗口完成回放、截图、拾取对象、改一条规则后复测通过；记录冷启动、包体与帧时间基线 |

- **M1 明确禁止**：重启 P02 堆几何算子；修改或扩展 `Engine/GameAPI`（Lua）；重做桌面停靠编辑器；开发骨骼/物理引擎/光照烘焙/KTX2/联机；给旧 v1 加功能；新增无目标跑分目录。

---

<a id="m2"></a>
## 3. M2 · Three.js 级底层自由度与风格化渲染（当前焦点）

**目标**：打开 `Engine/Render` 与 `Engine/Renderer` 封闭契约，交付“高颜值默认氛围 + 双层着色（风格化钩子 + 底层逃生舱）+ 程序纹理 + 最小几何原语 + 轻量热重载预览器”。**完成 M2 即达到 Three.js 核心创作自由度。**

| 编号 | 前置 | 核心交付 | 主要代码落点 | 验收标准（含异常用例） |
| --- | :---: | --- | --- | --- |
| **M2-A** | M1-E | **开放几何、纹理与 GPU 缓冲契约**。`MeshData` 支持灵活 `VertexLayout`（保留默认紧凑快路径 + 任意自定义属性）与局部动态更新（`updateVertices/Indices`）；`TextureData` 支持 `RGBA8/R8/RG8/RGBA16F/RGBA32F/R16F/R32F/D32F`、`2D/Cube/2DArray/RenderTarget/StorageTexture`；暴露通用 `GpuBuffer`（Uniform/Storage/Indirect）并支持 TS TypedArray 零/低拷贝提交 | `Engine/Render/`、`Engine/Renderer/`、`Engine/Script/` | 契约测试覆盖自定义属性、局部更新仅传改动区段、浮点纹理读取、越界/非法格式拒绝；Vulkan 校验层零错误 |
| **M2-B** | M2-A | **双层着色契约（风格化钩子 + 底层逃生舱）**。`MaterialData` 补齐完整 PBR 贴图槽（albedo/normal/metallicRoughness/AO/emissive）、命名 Uniform Block（取消 `float[4]` 限制）、任意自定义纹理/采样器、只读 SSBO 与混合/深度/剔除状态。**① 高层钩子**：Slang `vertex` / `surface` / `light` / `sky` / `fog`，**自动继承**实例化、阴影、GPU 剔除（含 `displacementBounds` 扩张）、IBL、雾与 GPU ID 拾取；**② 底层逃生舱**：完整自定义 `vsMain` + `fsMain`。编译失败保留旧版并定位行列 | `Engine/Render/`、`Engine/Renderer/`、`Engine/Script/` | `vertex` 钩子实现风吹草/起伏水面且阴影与 ID 拾取同步不漂移；`light` 钩子实现卡通/暖冷阴影且自动支持多灯与阴影；完整逃生舱实现溶解 Shader；报错定位到 Slang 行列不黑屏 |
| **M2-C** | M2-B | **轻量 RenderPass / Compute 与高颜值默认氛围**。开放命名离屏 RenderTarget（支持固定/按比例尺寸，如 `0.5x`）、声明式 `GraphicsPass`（可插槽、可读颜色与深度）与 `ComputePass`，RenderGraph 自动插入屏障与瞬时纹理别名复用。补齐默认氛围底座：线性 HDR（`RGBA16F`）、`AgX`（默认）/`ACESFilmic`/`Neutral` 色调映射、可控 Bloom、距离/高度雾、默认程序天空与 IBL（Cubemap + Irradiance + Prefilter + BRDF LUT）、可选 1D/3D 调色 LUT | `Engine/Renderer/`、`Engine/Script/` | 实现基于深度的多 Pass 轮廓描边、离屏 RT 监视器、10 万级 GPGPU Compute 粒子；程序化物体与导入 `.glb` 自然共享同一 IBL 与雾效；依赖环/读写冲突返回可读错误，同步校验零警告 |
| **M2-D** | M2-A | **轻量程序纹理与最小核心几何原语**。提供 `DataTexture`、轻量 2D 绘制纹理 `CanvasTexture`（矩形/圆角/路径填充描边/渐变/文字，不引 Skia/浏览器）与单次 GPU `Shader-to-Texture` 采样；提供正交 TS 数学库（`Vec2/3/4`、`Quat`、`Mat4`、`Ray`、`Box3`、`SeededRng`）与极简核心几何原语（基础基本体、曲线采样、带孔轮廓与拉伸（复用 `earcut`）、合并/法线/切线、射线检测） | `Engine/Content/`、`Engine/Script/`、`Engine/Renderer/` | 全部带完整 `.d.ts` 与退化输入测试；`CanvasTexture` 能绘制清晰带中文文字的路标与渐变；TS 可直接用 `BufferGeometry` 式 TypedArray 构造任意网格 |
| **M2-E** | M2-B | **C++ 扩展渲染/算子桥接与 glTF 完整材质打通**。打通 `Engine/Import` 的 glTF/GLB 全 PBR 贴图槽（metallicRoughness/AO/emissive）与层级直接进入 v2 场景，与程序化输出在光照、缩放、朝向与坐标系上逐项一致；扩展 C++ ABI 支持注册自定义 GPU/几何算子 | `Engine/Import/`、`Engine/Extensions/`、`Engine/Runtime/` | 同一简单模型分别由 TS 生成与 `.glb` 导入，在相同相机/IBL/灯光下视觉与包围盒一致 |
| **M2-F** | M2-C, M2-D, M2-E | **M2 退出演示 + 轻量热重载预览器**。交付一个无停靠面板的轻量实时预览窗口（自动监听 TS/Slang 变更热重载、自由相机、报错叠层、基础帧时统计）；制作 1 个真实 **3D 风格化交互场景**（程序化建筑 + `CanvasTexture` 招牌 + 导入 `.glb` 道具 + 自定义 `sky`/IBL + `vertex` 水面/风吹草 + `light` 风格化着色 + 深度描边 + 10 万 Compute 粒子 + TS 自绘 UI） | `Apps/`、`Samples/Games/StylizedBay/`、`Docs/Contracts/M2Report.md` | 预览窗口流畅交互且改 TS/Slang 秒级热重载；AI 无窗口截帧、GPU ID 拾取、修改 Shader 并验证无回退；附与 Three.js 核心能力对照表（无核心自由度缺口） |

- **M2 明确禁止**：开发大型停靠式桌面编辑器；在内核堆叠 CSG/倒角/细分/侵蚀地形/UI 控件库；以 OpenGL 3.3 兼容下限阉割 Vulkan 开放契约（GL 不支持项明确报错即可）。

---

<a id="m3"></a>
## 4. M3 · 构建期双烘焙与零开销发行

**目标**：把几何与程序化渲染/光影中所有可固化项彻底前移到构建期，玩家端运行与普通原生引擎资产无异，并输出标准 `.glb` 导出与 E01/E02 对照 Three.js 实测。**完成 M3 兑现“自由度 + 远超性能”。**

| 编号 | 前置 | 核心交付 | 主要代码落点 | 验收标准（含异常用例） |
| --- | :---: | --- | --- | --- |
| **M3-A** | M2-F | **统一依赖图与不可变磁盘缓存**（原 C03/C04）。导入节点、TS 生成器节点、Slang 编译节点与烘焙节点作为统一构建图一等节点；规范 SHA-256 构建键、并行任务池、不可变缓存、取消、失效传播与空间上限回收 | `Engine/Cook/`（或 `Tools/Cook/`）、`Engine/Assets/`、`Tests/Contracts/CookTests.cpp` | 改单个生成参数只重算受影响子图；无改动二次构建 0 内容转换；循环依赖输出完整环；取消/写入中断不破坏旧缓存 |
| **M3-B** | M3-A | **场景编译与 `static` 生成器剥离**（原 C05）。区分 `static` / `load` / `dynamic` 生命周期；在审计沙箱中求值 `static` TS 生成器（读 `Date.now` / `Math.random` / 未声明文件 / 运行态精确报错到 TS 行列）；输出静态产物、动态入口与离线来源映射 | `Tools/Cook/`、`Engine/Script/` | 发行产物不含任何 `static` 生成器源码/字节码；运行时 **`static` 生成器调用计数 = 0**；`load`/`dynamic` 保留并单独计数 |
| **M3-C** | M3-B | **几何与批次优化**（原 O01 精简）。网格/材质/纹理/Shader 按 `digest` 去重；保留 `MemberRef` 映射的自动实例化与空间簇合批；实测评估并固定接入 `meshoptimizer`（MIT）做顶点缓存/过绘制优化、多级 LOD 与 meshlet 切分；每项优化可单独开关对照 | `Tools/Cook/`、`cmake/`、`ThirdParty.md` | 逐项开关对照画面、GPU ID 拾取、人工覆盖与显存；不破坏剔除粒度与拾取；重排后身份一致 |
| **M3-D** | M3-B | **程序化渲染/光影固化与 `.glb` 导出**（原 O02 深化）。① 显式标注的静态程序纹理与静态 `surface` 片元（Shader-to-Texture，审计拒绝 `uTime`/`viewDir`）离线渲染烘焙为普通 PBR 贴图（+ mip，可选 KTX2 BC/ASTC 压缩）；② 静态 `sky` 烘焙为 **Cubemap + Irradiance/Prefilter IBL**；③ 静态调色/卡通色阶烘焙为 **1D/3D LUT**；④ Slang 变体全量预编译 + 管线缓存；⑤ 支持将任意 `static` 生成资产（网格 + 烘焙贴图 + 层级）导出为**标准 `.glb`** | `Tools/Cook/`、`Engine/Renderer/` | 对比“实时多层 FBM + 实时天空”与“烘焙贴图 + 烘焙 IBL”的 GPU 帧时间收益与画质误差；正式包运行时 Shader 编译 = 0；导出的 `.glb` 可重新导入引擎与原场景一致 |
| **M3-E** | M3-C, M3-D | **二进制分块与 v2 原生发行包**（原 C06/C08）。显式小端定宽二进制资源块、运行清单、按需加载/卸载、许可证自动收集、离线调试映射与独立 ZIP 校验。发行 `player` **禁止链接** `Authoring`、构建器、Slang 编译器、TS 转译器与构建期专用包（可选静态链入 C++ 扩展） | `Engine/Runtime/`、`Tools/Cook/`、`Tools/ExportV2.py` | 删除全部源码、TS 生成脚本与原始资产后，在干净目录独立启动、游玩与回放；损坏块/缺依赖/缺许可/残留源路径明确拒绝 |
| **M3-F** | M3-E | **M3 退出验收：E01 / E02 真实对标 Three.js**。用 1 个真实复杂 3D 混合街区与 1 个 2D 场景，实测程序化 vs 导入 `.glb` vs 混合三版运行效率（E01，目标 Draw Call/三角形/显存在容差内一致，帧时间差初值 ≤ 3%）；由独立 Agent 分别用 HaniyaEngine 与 Three.js 完成同一组 2D/3D 创作与修改任务（E02），记录全部原始数据 | `Docs/Contracts/M3Report.md`、`Tests/Benchmarks/` | 报告与原始数据入库；所有门禁（`static` 调用 = 0、Shader 编译 = 0）通过；如实记录与 Three.js 的胜负项与缺口 |

- **M3 明确禁止**：抢跑大型停靠编辑器；开发复杂的通用编译器自动静态切片（Shader-to-Texture 用显式声明 + 简单依赖审计即可）。

---

<a id="m4"></a>
## 5. M4 · 可选扩展包生态（`Packages/`）

**目标**：建立轻量包机制，将所有高难度通用领域能力封装为按需引入的 `Packages/` 可选包（优先复用成熟 MIT/宽松许可开源库），不让简单游戏承担额外体积。

| 编号 | 前置 | 核心交付 | 验收标准 |
| --- | :---: | --- | --- |
| **M4-A** | M3-F | **包规范与按需裁剪器**。定义 `package.haniya`（版本、兼容 ABI、依赖、许可证、运行时/构建期标记、C++ 目标、TS 入口）；构建器自动解析依赖并裁剪未引用包与构建期专用包 | 依赖冲突/循环报错；构建期包（如几何预处理）绝不出现在发行 `player` 或 ZIP 内 |
| **M4-B** | M4-A | **物理包**：`physics-jolt`（3D 刚体/关节/CCD/角色控制器/射线/静态网格与凸分解预处理，MIT）与 `physics-box2d`（2D 物理，MIT） | 堆叠、斜坡、射线、触发区与构建期碰撞烘焙测试通过；2D 项目不链接 Jolt |
| **M4-C** | M4-A | **专业资产与骨骼动画包**：`animation-gltf`（glTF 2.0 骨架、蒙皮权重/逆绑定、GPU 蒙皮、关键帧轨道、混合、形变目标、动画事件，保持与阴影/ID 拾取同步） | 外部带骨骼动画 `.glb` 角色在风格化街区中正常行走、混合、投射同步阴影并可 GPU 拾取 |
| **M4-D** | M4-A | **高级几何与程序化包**（大部分为构建期专用包）：`geometry-clipper2`（BSL-1.0）、`geometry-manifold`（Apache-2.0）、`geometry-xatlas`（MIT）、`noise-fastnoise2`（MIT）、`terrain-scatter`（分块地形、侵蚀、泊松盘/曲线/表面/密度图散布）、`vector-2d`（SVG 路径、填充/描边/虚线/SDF） | 各自带退化输入测试、`.d.ts` 与许可登记；散布 5 万实例只产生实例集合，不创建 5 万脚本对象；构建期包不进发行包 |
| **M4-E** | M4-A | **通用玩法辅助包**：`navigation-recast`（Recast/Detour，zlib）、`ui-kit`（可选布局与基础控件库，含 UI 命中查询）、`particles`（2D/3D Compute 粒子预设）、`audio-streaming`（流式音乐与 3D 空间音频）、`save-state`（版本化存档与迁移助手） | 各自通过最小正常与异常测试（动态封路、中文长文/分辨率适配、设备断连、存档版本升级） |
| **M4-F** | M4-B..E | **M4 退出演示：双真实游戏原型**。① **3D 动作/生存原型**（程序化地形散布 + Jolt + 骨骼 `.glb` + 导航 + 粒子 + 存档 + 自定义风格化光影）；② **2D 游戏原型**（Box2D + `vector-2d`/TileMap + `ui-kit` + 音频） | 两个原型均可独立打包游玩，验证未启用包零体积增重 |

---

<a id="m5"></a>
## 6. M5 · 统一桌面编辑器与人机协作

**目标**：建立真正好用、与 AI 共享同一套事务与数据的统一桌面工作区（详见 [EditorDesign.md](EditorDesign.md)），核心兑现**“程序化即普通模型”**的无缝编辑体验。

| 编号 | 前置 | 核心交付 | 验收标准 |
| --- | :---: | --- | --- |
| **M5-A** | M4-F | **统一工程操作与观察服务**（原 T01/T02）。`Operations/` 封装注册式命令、批量查询、预演、差异、提交、冲突与保存；统一观察服务整合帧、对象、`MemberRef`、资产、源码位置、UI 覆盖与性能，支持字段筛选与差量 | CLI、编辑器、Agent 对同一快照执行相同操作产生完全一致的差异；过期帧与遮挡不误判 |
| **M5-B** | M5-A | **单一工作区骨架**（原 T03）。基于 SDL3 + Vulkan + Dear ImGui，取消简洁/专业双模式，统一标题 **HaniyaEngine**（无装饰 Logo）；项目管理、停靠布局、命令路由、焦点、快捷键与未保存恢复 | 窄窗、高 DPI、跨显示器正常；重置布局不丢选择、撤销栈或未保存状态 |
| **M5-C** | M5-B | **“程序化即普通模型”核心编辑体验**（原 T04）。2D/3D 视口导航、选择与变换手柄（移动/旋转/缩放/吸附）、层级、检查器、资产拖放、材质/灯光预览；**对程序化生成物与 `.glb` 完全一致地直接拖动、修改、删改、挂组件**，自动写入非破坏 `MemberRef` 三方覆盖；万级重复实例默认合批、点选即时按需提升；支持生成器参数实时预览、跳转 TS 源码、**一键解绑/固化与导出 `.glb`** | 拖动/改色程序化树与窗后重跑 TS 生成器，人工改动保留；冲突时弹出 `B/H/N` 三方审查；一键固化/撤销完整可逆 |
| **M5-D** | M5-C | **试玩、圈选审查与构建面板**（原 T05/T06）。独立试玩副本（暂停/单步）、圈选写意见（关联 `MemberRef`/源码/截图）、前后拖动对照、提案保留/拒绝；控制台、性能、依赖、构建进度（可取消）与一键导出 | 圈选不触发外发；点击构建/Shader 报错直跳文件行列；取消构建不破坏旧包 |
| **M5-E** | M5-D | **M5 退出演示与外部接手演练**（原 T07）。人与 AI 分别完成同一套 2D 与 3D 混合创作、覆盖、导出 `.glb`、提案审查、保存重开与独立发行任务；验证外部 Agent 仅凭文档与 `Docs/Contracts/` 即可独立完成增量任务 | 记录录像/截图、耗时、误操作、工具调用与 Token；发现需改核心或隐含规则的障碍先修补再关闭 M5 |

---

<a id="m6"></a>
## 7. M6 · 生产打磨、跨平台发行与旧架构清理（v1.0）

**目标**：交付面向 PC（Windows / Linux）与 Steam 的商业级 `v1.0`，并彻底卸下旧 v1 历史包袱。

| 编号 | 前置 | 核心交付 | 验收标准 |
| --- | :---: | --- | --- |
| **M6-A** | M5-E | **两款完整代表项目**（原 V01）。① **3D 混合风格化街区**（程序化建筑/道路/窗实例 + 外部 `.glb` 骨骼角色 + 人工灯具与覆盖 + 自定义光影与交互 + 存档）；② **独立 2D 运输游戏**（生成地块 + 手绘站点 + 动态改线 +  UI + 音频 + 存档） | 两项目分别由人与无人值守 AI 完成端到端修改与发行；复测 E01/E02 |
| **M6-B** | M6-A | **跨平台性能、稳定性与生产诊断**（原 V02/X08）。Windows + Linux（原生硬件，非仅软件驱动）长时运行、多轮重启、内存/显存泄漏检查、设备丢失恢复、离线符号与崩溃定位、包体与启动审计 | 满足预先写下的预算；缺测平台明确标注 |
| **M6-C** | M6-B | **独立发行与 Steam 渠道验证**（原 V03/V04）。Windows/Linux 无开发环境干净目标机安装、游玩、存档升级与回退、补丁更新、许可证与归档校验 | 脱离源码/工具/编辑器/网络正常运行；损坏包明确拒绝 |
| **M6-D** | M6-C | **彻底清理旧架构**（原 V06）。打上最终兼容 Git tag 后，正式移除旧 v1 根目录文件（`Scene.cpp`/`Script.cpp` 等）、`Compatibility/V1`、冻结的 `Engine/GameAPI`（Lua 5.4）、`raylib`、`Samples/` 旧 v1 5 样例及对应冻结契约，同步清理 `CMakeLists.txt`、`ThirdParty.md` 与 CI | 默认构建零 raylib / Lua / 旧 v1 残留；依赖体积与编译时间显著下降 |
| **M6-E** | M6-D | **v1.0 发布决策与文档终审**（原 V05）。输出各模块成熟度表、已知限制、外部开发者从零构建复现验证与发布说明 | 全部 M1–M6 证据可复现；正式标记 `v1.0` |

---

<a id="mapping"></a>
## 8. 旧编号映射表（追溯历史提交用）

| 旧阶段/编号 | 现行归属 | 当前状态 |
| --- | --- | --- |
| 阶段 1–3（`F01`–`F06`, `D01`–`D08`, `R01`–`R09`） | `M0` 历史底座 | 已完成（`R05` Lua 与 `F05`/`R04`/`R08` 已冻结，待 `M6-D` 清理） |
| 阶段 G（`G01`–`G05`） | `M0` 现代渲染底座 | `G01`–`G04` 及 `G05` 候选已完成；`G05-F` 异机复测独立搁置 |
| `C01`、`C02` | `M0` 导入与依赖底座 | 已完成并保留 |
| `P01` | `M0` 内容图底座 | Milestone 1 已完成（`Engine/Content` 保留；Lua 绑定冻结待 `M1-B` 替换） |
| `P02`（批量内置算子） | `M2-D`（极简原语）+ `M4-D`（高级包） | **已暂停** |
| `C03`、`C04` | `M3-A` | 待执行 |
| `P03`、`P04` | `M2`（开放渲染）+ `M4-D`/`M4-E`（包） | 已拆解 |
| `C05`、`O01`、`O02`、`C06`、`C08` | `M3-B` / `M3-C` / `M3-D` / `M3-E` | 待执行 |
| `P05` | `M2-C` + `M3-B` + `M4-C`/`M4-E` | 已拆解 |
| `E01`、`E02` | `M3-F` | 待执行 |
| `T01`–`T07` | `M5-A`–`M5-E` | **后置** |
| `X01`–`X07` | `M4-B`–`M4-E` | 转为可选扩展包 |
| `X08` | `M6-B` | 待执行 |
| `V01`–`V06` | `M6-A`–`M6-E` | 待执行 |

---

<a id="commands"></a>
## 9. 当前可用构建与验证命令（`M0` 基线）

Windows Release 常用目录（仅用于回归现有底座，勿新增无关跑分目录）：

```powershell
# 双后端关闭（基础 + 无设备导入/内容图）
cmake --build build-c4 --config Release --parallel 9
ctest --test-dir build-c4 -C Release -j 4 --output-on-failure

# 仅 Vulkan（现代渲染底座，v2 主力验证目录）
cmake --build build-vk --config Release --parallel 9
ctest --test-dir build-vk -C Release -j 4 --output-on-failure
```

<a id="evidence"></a>
## 10. 任务验收记录模板

每个子任务完成后，在 [Progress.md](Progress.md) 或专项报告中按需填写以下字段：

```text
任务编号 / 提交哈希 / 平台与 GPU
目标与对应退出样例
主要改动文件与单文件最大行数
执行命令、退出码、实测结果（正常 + 异常）与原始数据/日志路径
未测项、已知限制与回滚方式
是否触发 AGENTS.md 纠偏警报（无 / 触发项与处置）
```
