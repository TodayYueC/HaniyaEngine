# HaniyaEngine 核心技术方案与深度分析

**版本**：v1.0 · 2026-12-17 · 依据 [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) 与 [HaniyaEngine.md](HaniyaEngine.md) 编写。

本文是 HaniyaEngine 的**工程方案总分析**，针对六大核心架构问题给出候选方案对比、取舍依据、数据流、接口形态、诚实边界与风险对策。所有 `M1`–`M6` 的具体实现任务（见 [ImplementationPlan.md](ImplementationPlan.md)）均以本文为设计基准。

> **核心命题（场景与渲染创作）**：服务于[由 AI 主导开发的北极星](HaniyaEngine.md#01-核心立意与北极星)。AI 在 Three.js 中能写出比 Godot/Unreal 更惊艳、画风更统一的作品，但 Three.js 把几何生成、程序纹理、Shader 编译与海量 draw call 全压在玩家运行时。HaniyaEngine 要同时实现：
> **① Three.js 级 AI 代码自由度与直观手感** + **② 构建期几何与程序化渲染/光影双烘焙（玩家端与普通 `.glb` 资产无异）** + **③ 原生 Vulkan 1.3 实时性能与稳定** + **④ 程序化产物在编辑器中与普通 `.glb` 无缝融合编辑**。

---

## 1. 语言栈与脚本运行时方案

### 1.1 游戏/创作层语言对比

引擎核心固定为 **C++20**，GPU 着色与计算固定为 **Slang**。下表评估游戏与 AI 创作层语言（结论为 [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) 的 A1）：

| 候选方案 | AI 编写准确率与 Three.js 心智契合 | 静态类型契约 | 模块化与生态 | 运行时体量与冷启动 | 原生计算性能 | 胶水维护成本 | 结论 |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | --- |
| **TypeScript + 轻量 JS 运行时 + C++ 扩展** | **极高** | **极强（`.d.ts`）** | ES 模块 + 极广（纯算法 npm 可复用） | **轻**（QuickJS 系为百 KB～1 MB 级） | 开发时低（解释执行），发行时编译成机器码（[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md)） | 中（仅维护 1 套） | **采纳** |
| Lua 5.4（原 D-001） | 中（缺类型、与 TS 生态割裂） | 无（仅运行时报错） | 弱（沙箱禁 `require`） | 极轻 | 中 | 中（已写 3,914 行，未接 Player） | **弃用/冻结** |
| Luau | 中 | 有（但需双份维护声明） | 弱 | 较轻（Analysis 138 MB） | 中高 | 中 | **否决** |
| 纯 C++20（项目 DLL 热重载） | 高（但样板多、门槛高） | 极强 | 强 | **零 VM** | **极高** | 极低 | **仅作原生扩展层** |
| C# / .NET / Mono | 高 | 极强 | 强 | 重（几十 MB 级，AOT 复杂） | 高 | 高 | **否决** |
| Rust | 中高（借用检查拖慢迭代） | 极强 | 强 | 零 VM（编译慢） | 极高 | 高 | **否决** |
| 6–7 语言大杂烩（TS+Lua+C+++Python+WASM+IDL） | 高但碎片化 | 割裂 | 割裂 | 极重 | 参差 | **灾难级** | **明确否决** |

**为什么不保留 Lua 做双轨？**
- 截至 `b893365`，`Engine/` 共 24,475 行，`Engine/GameAPI`（Lua）已达 3,914 行（全引擎第二大模块），却仅被 `Apps/ModuleCommand.cpp` 调用；`Samples/Games/*.lua` 合计仅 247 行。
- 每新增一个底层渲染或交互原语，双轨意味着双倍胶水、双倍文档、双倍测试与双倍 AI 上下文开销。因此 **v2 只维护 TypeScript 唯一一套正式脚本 API**。

### 1.2 嵌入式 JS 运行时候选（`M1-A` 实测锁定）

| 运行时 | 许可证 | 典型体积增量 | C/C++ 嵌入与跨平台 | JIT / 性能 | 确定性与预算控制 | 定位 |
| --- | --- | --- | --- | --- | --- | --- |
| **QuickJS-ng / QuickJS** | MIT | **最小**（约 0.5–1.5 MB） | 极简 C 源码，CMake 直编 | 解释执行（无 JIT，iOS/主机友好） | **极佳**（内置内存上限、中断回调） | **M1-A 首选候选** |
| Hermes | MIT | 中（数 MB～10+ MB） | 较重（构建时间长） | 字节码预编译，冷启动快 | 良好 | 仅当 QuickJS 实测不达标时对照 |
| V8 | BSD-3 | **极重**（15–40+ MB） | 极重（GN/Ninja 工具链） | 极高（JIT） | 较差（内存/启动重） | **默认不采用** |

**关键原则**：JS 运行时被严格隔离在新的 `Engine/Script/`（取代旧 Lua `GameAPI`）内部，**任何 JS 引擎头文件不得泄漏到公开头**。若未来需要替换 JS 运行时，TypeScript 业务代码与 `@haniya/engine` `.d.ts` 保持零改动。

**发行时编译成机器码（`M3-M`，[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) 第 3 节）**：2026-12-23 实测，同一段玩法代码在 QuickJS-ng 中比 V8 慢约 20 倍，密集数值循环慢约 85 倍。因此开发与发行使用两种执行方式：开发时直接解释执行，保存即重载；发行构建把同一份 TypeScript 编译成机器码。做法是把 QuickJS 的字节码翻译成 C，由打包机器的 C 编译器编译，约为 V8 耗时的 2–2.4 倍，结果与开发时一致，见 [D-011](Decisions/D-011-CompiledScripts.md)。

### 1.3 TypeScript 转译、`.d.ts` 与跨边界数据设计

1. **开发/构建期转译，发行包不含编译器**：开发工具与构建器将 `.ts` 转为标准 ES2020+ JS（`M1-A` 评估 `esbuild` / `swc` / `tsc` 调用策略，类型检查由 `tsc --noEmit` 承担，作为 AI 改完代码后的第一道毫秒～秒级静态门禁）。
2. **单一来源 `.d.ts`**：引擎内置 API 与用户 `defineComponent` / `defineGenerator` / C++ 扩展均输出机器可读的 `describe` 元数据，并据此生成 `@haniya/engine` `.d.ts`（或由单一 schema 同步校验），确保类型定义永不漂移。
3. **64 位句柄安全编码（硬约束）**：
   - JS `number` 是 IEEE-754 双精度浮点，安全整数上限为 2^53 − 1。
   - `EntityHandle`（含 `worldId / slot / generation`）与 64 位种子**禁止**以原始 `number` 裸传。
   - `M1-A` 从以下方案中择一实测定稿：
     - *方案 1（首选）*：JS `bigint`（QuickJS 原生支持，或 opaque branded type `type EntityId = bigint & { readonly __brand: "EntityId" }`）——零堆对象分配（视引擎实现）、无精度丢失、可直接作 `Map` 键与 `===` 比较；
     - *方案 2*：不透明轻量宿主对象（class/userdata）或双 `u32`（`slot`, `generation`）。
4. **高性能批量边界**：
   - 严禁“1 万次逐实体跨边界属性 setter”作为热路径（脚本编译成机器码后，跨边界的开销仍在）；
   - 批量 ECS 查询使用 **TypedArray 列视图**（`Float32Array` / `Int32Array` / `Uint32Array`）按块暴露，回调结束后整批校验并写回（或使用只读/dirty-range 缓冲）；
   - 网格顶点、索引、纹理像素、Shader uniform 与实例矩阵全部通过 `Float32Array` / `Uint8Array` / `Uint32Array` 一次性提交，**避免 JS 对象数组逐项拆箱**。
5. **npm 生态边界**：明确支持纯 ES 模块算法库（数学、噪声、寻路、状态机、颜色、数据解析），明确不支持依赖浏览器 DOM、`window`、`document` 或 Node.js `fs/net` 的包；构建期提供清晰报错定位。现状：工程导入 npm 包会报 `module not found`，由 `M3-N` 实现。

---

## 2. 项目级 C++ 原生扩展与 `Packages/` 扩展包方案

### 2.1 两类原生扩展方式

| 形态 | 适用阶段 | 机制 | 优缺点 |
| --- | --- | --- | --- |
| **动态库扩展（DLL / SO / DYLIB）** | 开发期与 M1 默认 | 项目 `Extensions/<Name>/` 编为共享库，导出极简版本化 C ABI 入口 `haniya_extension_register(const HaniyaHostApi*, HaniyaExtensionDesc*)` | 改扩展无需重编引擎；隔离 C++ STL ABI 差异；支持快速重启/热重载 |
| **静态链接扩展** | M3/M6 发行可选 | 发行构建时把项目扩展与选中的 `Packages/` 直接静态链入 `player` | 零动态加载开销、单文件交付更干净、LTO 友好 |

**为什么坚持极简版本化 C ABI？**
- Windows MSVC Debug/Release 或不同编译器版本的 C++ STL 内存布局不兼容；用纯 C 结构体（含 `abi_version`、`struct_size`、函数指针表）作为跨模块边界，引擎只需提供一个**头文件-only 的 C++20 薄包装（`haniya/ext.hpp`）**，扩展作者就能用舒适的 C++20 编写代码而无 ABI 崩溃风险。
- 扩展可注册 4 类能力：**① 内容图原生算子**（自动参与缓存与构建期剥离）、**② ECS 原生系统**、**③ 导出给 TS 的批量原生函数**（同时提供签名以生成 `.d.ts`）、**④ 资产导入器**。
- 需要引擎尚未封装的图形能力时，扩展可包含独立的可选头文件取得原生 Vulkan 句柄（`M3-H`）。普通扩展与公开头仍不接触 Vulkan 类型。

### 2.2 `Packages/` 可选扩展包规范（四层架构第 3 层）

```text
Packages/
├── physics-jolt/         # package.haniya + C++ 封装 + TS 声明 + 示例 + 许可
├── physics-box2d/
├── geometry-clipper2/    # 2D 布尔与偏移
├── geometry-manifold/    # 3D 实体 CSG
├── geometry-xatlas/      # 自动 UV 展开
├── noise-fastnoise2/     # SIMD 噪声与高度场
├── animation-gltf/       # 骨骼、蒙皮、轨道与混合、IK、重定向
├── 2d-kit/               # 精灵动画、图集、九宫格、TileMap 与 2D 灯光
├── navigation-recast/    # 导航网格烘焙与寻路
├── audio-streaming/      # 长音乐流式播放与 3D 空间音频
├── text-extended/        # 彩色字体、从右到左与复杂文字排版、富文本
├── video/                # Ogg Theora、WebM 与 MP4 播放，画面输出为普通纹理（D-008）
└── terrain-scatter/      # 地形分块、侵蚀与泊松散布
```

- 每个包独立声明 `package.haniya`（名称、版本、兼容引擎 ABI、许可证、依赖、C++ 目标、TS 入口、是否仅构建期使用）。运行时包必须提供 `describe` 与状态查询，供 AI 无窗口观察。
- **按需携带**：2D 解谜游戏不引入 `physics-jolt`、`animation-gltf` 或 `terrain-scatter`，保持零体积/零内存负担。
- **构建期专用包**（如 `geometry-manifold`、`geometry-xatlas`、`navigation-recast` 烘焙端）只进入开发与构建工具，**绝不进入最终玩家发行包**。
- **AI 沉淀路径**：AI 在具体游戏 `src/` 或 `Extensions/` 中沉淀出的通用模块，只要补齐 `.d.ts`、退化测试与许可，即可平滑提升为 `Packages/` 包供后续游戏复用。界面控件、存档、联机同步、多语言、补间与粒子等系统默认由项目编写（[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) 第 2 节），整理成源码供选用，不作为官方必做的包。

---

## 3. Three.js 级直观 API 与内容图捕获方案

### 3.1 为什么原有 API 对 AI 不友好

旧版 Lua（如 [street.lua](../Samples/Games/Street/Modules/street.lua)）迫使 AI 写：
```lua
api.generator{key="surface", op="ribbon", params={length=30, width=6, segments=1}}
api.generator{key="road", op="combine", inputs={"surface", "stripe"}}
```
问题在于：**① 字符串键拼装易出错**、**② 缺少 IDE/TS 类型补全**、**③ 表达复杂嵌套结构与循环极其笨拙**（AI 习惯写 Three.js 式的 `Group`、循环、`BufferGeometry`、直接传对象引用与数学变量）。

### 3.2 双层统一设计：直观表层 + 不可变内容图底层

```text
AI 编写的直观 TypeScript 代码（函数组合、循环、对象引用、TypedArray、Scene/Group）
                          │
            ┌─────────────┴─────────────┐
            ▼                           ▼
   static / load 资产与场景生成器     dynamic 运行时系统与交互
   （在审计上下文中执行，自动捕获为    （在 60 Hz 固定步 / 帧边界执行，
     不可变 Content Graph + MemberKey） 批量更新 ECS / 动态缓冲 / GPU）
            │                           │
            ▼                           ▼
   M3 构建期实体化、烘焙与优化       原生 Vulkan + JS 运行时 / C++ 扩展
```

- **表层直觉**：支持类似 Three.js 的简洁构造（`defineAsset`、`defineScene`、`Group`、`Mesh`、`Material`、`Texture`、`CanvasTexture`、`BufferGeometry`），函数参数直接带 TS 类型与默认值，**不强迫用字符串键手连 DAG**。
- **底层严谨**：
  - 每次 `asset.mesh(key, geo, mat)` 或 `group.add(child, { key: "W03" })` 自动生成层级 `MemberRef`（如 `["B17", "east", "W03"]`），确保身份稳定；未显式提供 `key` 的纯装饰元素标记为“集合匿名装饰”，默认整批合并，不制造虚高实体数。
  - 原生算子调用返回不可变内容描述句柄，仍复用已验证的 `Engine/Content` 节点摘要（`recipe`）与产出摘要（`digest`）做去重与局部增量求值。
  - 保留三种生命周期：`static`（默认，构建期求值并剥离）、`load`（加载时按会话种子求值一次）、`dynamic`（运行时按需或每帧更新）。`static` 上下文严格审计墙钟、未声明文件、随机数未定种子与运行时状态，违规时直接报错并指向 TS 源码行列。

### 3.3 用代码写的静态地图（`M3-K`）

`M3-B` 完成后，`defineAsset` 声明的模型已在构建时固化，但把它们摆进世界仍由脚本在启动时执行，人工改动只能保存在场景文件的物体上。`M3-K` 让摆放也成为静态内容（[D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) 第 1 节）：

```text
TypeScript 静态场景（循环、函数、分组；放置生成的模型、导入的 .glb、灯光与组件）
      │  构建时执行一次，读取时间、随机数或运行状态会报错
      ▼
场景数据：每个物体有稳定身份、来源、变换、材质与组件  ←── 人工改动与断开联系的物体
      │
      ├─ 预览窗口与编辑器：和导入的模型一样选中、拖动、复制、删除、导出 .glb
      └─ 玩家：直接加载，不含生成与摆放代码
```

- 与手工场景文件共用一套数据与加载路径，不为“代码写的地图”另建格式或渲染路径。
- 重复物体仍是实例集合，选中其中一个时才单独提升（见 6.3）。
- 游戏中才出现的物体继续用 `ctx.spawn`。构建报告列出在启动时创建且此后不变的物体，提示可以改成静态。
- 具体接口（如 `defineScene`）由实现任务确定，要求是保持 Three.js 式的直接写法，不强迫手写身份字符串；没有给出名字、因而无法稳定识别的物体，须明确告知其人工改动可能无法保留。

---

## 4. 双层开放渲染与风格化管线方案（`M2` 核心）

### 4.1 现状诊断（`b893365`）

`Engine/Gpu`（4,334 行）已支持 Vulkan 1.3、Bindless、Compute、时间线信号量、多队列与上传环，但被 `Engine/Render` 与 `Engine/Renderer` 的 4 处硬编码契约卡死：
1. `MeshData` 写死 5 个属性，无自定义属性与局部缓冲更新；
2. `TextureData` 仅有 `RGBA8` / `R8`，无浮点/HDR/压缩/Cubemap/Array/RT；
3. `MaterialData` 仅有 2 张贴图与 `float[4]` 参数；
4. `Renderer` 仅暴露 `float4 shade(Surface)` 与无参 `float4 effect(float2 uv)`，无顶点 Shader、无自定义 RenderPass/RT/深度采样/Compute。

### 4.2 开箱即用的高颜值默认氛围底座

在 Three.js 里 AI 只需 20 行就能搭出好看的场景氛围，HaniyaEngine 必须默认提供：
- **线性 HDR 渲染管线**（`RGBA16F` 主颜色缓冲）；
- **可切换色调映射**：`AgX`（默认，高光不过曝、色彩过渡自然，非常适合风格化与写实）、`ACESFilmic`、`Neutral`、`None`；
- **可控物理/阈值 Bloom**（降采样 + 升采样金字塔，半分辨率起步）；
- **距离雾与高度雾**（支持与天空色/太阳方向散射融合）；
- **程序天空与 IBL 环境光**（内置简洁的 gradient / Rayleigh-Mie 默认天空，并自动预过滤为 Cubemap + Irradiance + Prefilter GGX + BRDF LUT）；
- **柔软方向光级联阴影**（已有 3 级联 PCF，补齐阴影偏移调优与淡出）；
- **可选 1D/3D 调色 LUT**。

### 4.3 双层着色契约：风格化钩子 + 底层逃生舱

#### 第一层：可插拔风格化钩子（覆盖 90% 的 AI 创作需求）

解决 Three.js `ShaderMaterial` **“一写自定义 Shader 就断开阴影、光照、雾、实例化、后处理”** 的最大痛点。引擎用 Slang 模板/接口封装统一的前向/阴影/ID 通道骨架，AI 只需编写**任意一个或多个**钩子函数：

| 钩子 | 典型用途（10–30 行 Slang） | 自动继承的引擎能力 |
| --- | --- | --- |
| `vertex(inout VertexInput v, DrawContext ctx)` | 风吹草、树叶摇曳、海面波浪、顶点挤出/抖动、广告牌 | 自动同步到**阴影通道**与 **GPU ID 拾取通道**（阴影和拾取不漂移！）、GPU 实例化与剔除 |
| `surface(inout Surface s, SurfaceContext ctx)` | 三平面映射、世界空间苔藓/积雪、程序噪声粗糙度、溶解裁剪 | PBR、IBL、级联阴影、分簇光照、雾、ID 拾取 |
| `light(Surface s, LightSample l, LightContext ctx) -> float3`；环境光与反射光由 `ambient(Surface s, AmbientContext ctx) -> float3` 决定 | **卡通色阶（Toon Ramp）、吉卜力暖冷阴影偏移、边缘光（Rim）、半兰伯特、水彩/素描阴影** | 所有平行光/点光/聚光、分簇加速、阴影衰减、HDR、Bloom |
| `sky(float3 dir, EnvContext ctx) -> float3` | 落日、赛博朋克夜空、云层渐变、异星天空 | 自动参与 **M3 IBL 烘焙**，让 `.glb` 与程序化物体统一受这套天空照亮 |
| `fog(float3 color, float depth, float3 worldPos, EnvContext ctx) -> float3` | 风格化色彩雾、垂直雾墙、远景水墨淡出 | 不透明与透明物体统一应用 |
| `effect(PostContext ctx) -> float4` | 基于**颜色 + 深度 + 法线（可选）**的描边、暗角、色差、油画、像素化 | 可声明半分辨率、命名参数与输入纹理 |

> **关键设计**：当 `vertex` 钩子修改了顶点位置时，材质声明 `displacementBounds`（保守包围盒扩张量），GPU 视锥剔除与阴影投射自动据此扩张 AABB，避免被误剔除。

#### 第二层：底层完全逃生舱（覆盖 10% 的极限效果）

- **灵活 `VertexLayout` 与 `MeshData`**：
  - 保留紧凑默认快速路径（不降低现有渲染性能）；
  - 允许追加任意自定义属性（如 `aColor2`, `aWeight`, `aBoneIdx`, `aPhase`, `aCustom0..3`，支持 `F32/F16/U8Norm/U16/U32` 与 1–4 分量）；
  - 支持**缓冲局部动态更新**（`updateVertices(offset, bytes)` / `updateIndices(...)`），走 `haniya_gpu` 传输队列上传环，不再整份替换。
- **多格式 `TextureData` 与 `BufferHandle`**：
  - 支持 `RGBA8`, `R8`, `RG8`, `RGBA16F`, `RGBA32F`, `R16F`, `R32F`, `D32F`（及 M3 压缩格式 `BC1/BC3/BC4/BC5/BC7/ASTC` via KTX2）；`M3-H` 增加 3D 纹理、`RG16F`、`R11G11B10F`、16 位与整数格式（[D-009](Decisions/D-009-CapabilityFirst.md)）；
  - 支持 `2D`、`Cube`、`2DArray`、`RenderTarget`、`StorageTexture`；
  - 暴露通用 `GpuBuffer`（Uniform / Storage / Indirect / Vertex / Index），可从 TS TypedArray、C++ 扩展或 Compute Shader 读写。
- **完整自定义材质与管道状态**：
  - 完整 PBR 贴图槽（`baseColor`、`normal`、`metallicRoughness`、`occlusion`、`emissive`）+ 任意数量命名自定义纹理与采样器 + 命名 Uniform Block（不再限 `float[4]`）+ 只读 SSBO 绑定；
  - 支持完整自定义 `vsMain` + `fsMain`；
  - 可配置混合模式（Opaque/Mask/AlphaBlend/Additive/Multiply/Premultiplied）、深度测试/写入、背面剔除、多边形偏移；`M3-H` 增加模板、多渲染目标与逐目标自定义混合。
- **轻量声明式 RenderPass 与 Compute Pass**：
  - 游戏/包可创建命名离屏 RenderTarget（支持固定尺寸或按主视口比例缩放，如 `0.5x`）；
  - 可注册 `ComputePass`（`shader`, `bindings`, `dispatch(x, y, z)`）与 `GraphicsPass`（插槽：`BeforeShadow` / `BeforeOpaque` / `AfterOpaque` / `AfterTransparent` / `BeforePost` / `AfterPost` / `Offscreen`）；
  - 内部 RenderGraph 校验依赖无环并**自动插入管线屏障与瞬时纹理别名复用**。

### 4.4 轻量程序化纹理原语（对标 Three.js `CanvasTexture` / `DataTexture`）

AI 在 Three.js 里做出高颜值细节的核心利器之一是 `CanvasTexture`（用代码画木纹、砖缝、路标、渐变、仪表盘、Toon Ramp）。HaniyaEngine 提供三种方式：
1. **`DataTexture`**：TS 直接写 `Uint8Array` / `Float32Array` 像素数据（最轻、最确定）；
2. **轻量 2D 绘制缓冲（`CanvasTexture`）**：支持矩形、圆角矩形、路径填充/描边、线性/径向渐变、文字绘制（复用 `haniya_text`），在开发/构建期栅格化为 `TextureData`（不引入浏览器或 Skia 等巨型依赖，M2 采用极简 CPU/GPU 绘制原语）；
3. **Shader-to-Texture**：在 GPU 上跑一次 Slang 片段/Compute（如 FBM 噪声、Voronoi、大理石、高度转法线、粗糙度、Toon Ramp），直接生成普通纹理（见 §5.2）。

### 4.5 OpenGL 兼容后端退让策略

- M2 的开放契约严格以 **Vulkan 1.3+** 为基准设计。
- 显式开启的 SDL3 GL 3.3 兼容后端仅用于基础 2D/无光照/回退能力，遇到不支持的自定义 Shader/Compute/HDR/RT 特性时**明确返回可读错误**，绝不倒逼 Vulkan 契约降级。

---

## 5. 构建期实体化与“几何 + 渲染/光影”双烘焙方案（`M3` 核心）

这是 HaniyaEngine **“开发期像 Three.js，玩家期像普通原生引擎”** 的核心引擎。

### 5.1 统一构建图与不可变缓存

```text
输入快照（TS 源码、Slang、.glb/纹理/音频、场景、覆盖、种子、平台/画质配置）
   │
   ▼
统一构建图（每个节点 = 工具名 + 版本 + 规范参数 + 种子 + 直接输入 SHA-256 + 依赖产物 SHA-256）
   ├─ 命中不可变磁盘缓存 → 零计算直接复用
   └─ 未命中 → 并行任务执行 → 写临时产物 → 校验摘要 → 原子切换清单
```

- **开发预览模式**：仅求值可见与改动子图，跳过慢速离线压缩（BC/ASTC）与重度光照烘焙，追求秒级/亚秒级反馈。
- **发行构建模式**：执行完整优化闭包，输出定宽小端二进制分块、运行清单与离线调试映射；**剥离** `static` 生成器、Slang 编译器、TS 转译器、构建期专用 `Packages/` 与原始未引用源资产。

### 5.2 几何优化 + 程序化渲染/光影三层固化

| 类别 | AI 写出的原始形态 | M3 构建期处理 | 玩家运行时形态 | 与关闭优化对照的收益与约束 |
| --- | --- | --- | --- | --- |
| **静态地图**（`M3-K`） | TS 用循环与函数摆放的建筑、树木、灯光与导入模型 | 构建期执行一次，得到带稳定身份的物体，合并人工改动 | 与手工场景相同的场景数据，直接加载 | 发行期摆放代码调用 = 0；每个物体仍可选中、编辑、断开联系与导出 |
| **静态几何** | TS 程序化建筑、道路、地形、树木 | 构建期求值 → 按 `digest` 去重 → 保留成员映射的自动实例化 / 空间簇合批 → `meshoptimizer` 顶点缓存/过绘制优化、多级 LOD 与 meshlet 切分 → 碰撞预处理 | 与导入 `.glb` **完全同构**的二进制静态网格与实例缓冲 | 发行期 `static` 调用 = 0；draw call 从数千降至数个～数十个；**不得破坏拾取与剔除粒度** |
| **静态程序纹理与静态片元材质（Shader-to-Texture）** | `CanvasTexture`、像素循环、或仅依赖 UV/世界坐标/局部法线/曲率的 `surface` 片元（如 8 层 FBM 砖墙/木纹/锈迹） | 显式标注 `bake: { size, channels }`（或由静态输入审计识别无时间/视角/动态灯依赖）→ 构建期在 GPU 上离线渲染到 `albedo/normal/roughness/metallic/ao/emissive` 贴图 → 生成 mip → 可选 KTX2（BC/ASTC）压缩 | 普通 PBR 静态贴图材质 | 玩家 GPU 不再每像素每帧重复算多层 FBM；法线/数据贴图保持线性不转 sRGB；若含 `uTime`/`viewDir` 则保留实时路径并给出提示 |
| **程序天空与自定义氛围光** | AI 写的 20–80 行 `sky` / 环境氛围 Slang | 构建期对静态天空求值到 Cubemap → GPU 预过滤 Irradiance（漫反射）+ Prefilter GGX（镜面）IBL | 预过滤 Cubemap + IBL 贴图（可压缩） | 运行时一次采样替代整段大气散射/云层计算；**导入 `.glb` 自动融入同一套自定义光影** |
| **风格化调色与色阶** | 静态色彩曲线、电影调色公式、卡通分阶函数 | 构建期采样烘焙为 1D Ramp 或 3D LUT（如 16³ / 32³） | 单次硬件三线性纹理查表 | 消除重复复杂色彩空间数学；支持画风热切换 |
| **Shader 与管线** | 自定义 Slang 钩子与完整 Shader | 构建期按实际使用的宏/钩子组合全量预编译为 SPIR-V + 管线缓存元数据 | 预编译 SPIR-V，发行包不带 Slang 编译器 | 运行时 Shader 编译次数 = 0，消灭 Three.js 首次入镜卡顿 |
| **可选静态光照**（`M4-O`） | 声明为 `static` 的局部灯与环境 | 按需烘焙球谐光照探针网格（Probes）或静态光照贴图（Lightmap） | 探针/光照贴图采样 | 仅用于静态对象；动态灯与动态角色照常实时计算 |
| **标准 `.glb` 导出（往返）** | 任意 `static` 生成资产 | 支持将实体化后的网格 + 烘焙 PBR 贴图 + 层级导出为标准 `.glb` | 供外部工具使用 | 方便美术丢进 Blender/Substance 精修后再导回引擎 |

### 5.3 诚实边界：哪些必须实时运行？

引擎**不会**虚假承诺“把所有渲染都变成零开销”。以下内容天生依赖运行态，必须每帧实时执行：
- 依赖 `camera/viewDir` 的效果（菲涅尔、视角边缘光、折射/反射、基于深度的描边、视差遮挡、体积云 Raymarching）；
- 依赖 `time` 或输入的动画（风吹草、起伏水面、闪烁霓虹、火焰/粒子、角色骨骼蒙皮、可破坏物体）；
- 动态太阳/移动光源/实时阴影与动态遮挡。

对这些内容，优化手段是**原生 Vulkan 1.3 + GPU 驱动剔除/间接绘制 + Bindless + Compute + 静态部分与动态部分拆离**（例如：一块带苔藓和风吹的布，把静态布纹+苔藓烘焙成贴图，运行时只跑轻量的 3 行顶点摆动 + 普通贴图采样！），以及**半分辨率渲染昂贵后处理/体积效果**。

---

## 6. 程序化即普通模型（Procedural-as-Asset）与融合方案

### 6.1 统一数据同构

无论一个物体来自 **TS 生成器**、**导入 `.glb`** 还是 **人工摆放**，经过 `Engine/Content` 与构建期实体化后，都产出完全相同的三元组：
- 规范化 `MeshData`（带稳定派生 `AssetId`）；
- 规范化 `MaterialData` 与烘焙/导入 `TextureData`（同一线性光照空间、同一 IBL、同一雾、同一阴影、同一风格化 `light` 钩子）；
- 规范化场景节点树（右手系、+Y 向上、−Z 向前、米制、四元数旋转、`MemberRef`）。

因此不存在“程序化专属渲染路径”，**程序化街道 + 导入 `.glb` 角色 + 手工路灯天然处于同一套光影与视觉世界**。

### 6.2 两种无缝编辑模式（复用 `Authoring` A05 三方合并）

| 模式 | 用户视角 | 底层机制 | 重新生成 TS 代码时的行为 |
| --- | --- | --- | --- |
| **① 实时联动（Live-linked，默认）** | 像普通 `.glb` 一样直接点选、拖动、旋转、缩放、改材质、改参数、删除、挂组件 | 改动记录为针对 `MemberRef` 的非破坏性覆盖（保存旧基值 `B`、人工值 `H`） | 未改动的成员随新代码更新；用户拖动/换色的成员**自动保留**；若代码与人同时改同一字段则触发 `B/H/N` 三方冲突面板 |
| **② 一键固化/解绑（Detach / Bake）** | 选中某栋楼或某棵树点击“转为普通资产/模型” | 分配独立 `ObjectId`，在原生成器中记录该 `MemberRef` 排除项，可选写出静态资产或 `.glb` | 彻底脱离生成器，成为 100% 普通静态模型；撤销可一起恢复 |

### 6.3 万级重复实例的性能与可编辑性平衡

- 一万片草叶、一万扇窗户在运行时和默认编辑器层级中**不是** 1 万个笨重的脚本/ECS 对象，而是**1 个带 `MemberRef` 索引表的 GPU 实例集合**；
- 在编辑器视口（M5）中点击任意一扇窗：GPU ID 通道命中 → 解析出 `MemberRef`（如 `["B17", "east", "W03"]`）→ **按需即时提升**为可拖动/可改色/可删除的覆盖条目，未选中的其余 9,999 扇窗继续保持零开销合批。

---

## 7. 关键风险与缓解策略

| 风险 | 严重度 | 缓解策略 |
| --- | :---: | --- |
| QuickJS 解释执行太慢，AI 写的复杂玩法跑不动（已实测确认） | 高 | 已由 `M3-M` 解决：发行构建把 TypeScript 编译成机器码（[D-011](Decisions/D-011-CompiledScripts.md)）；JS 运行时完全隐藏，切换不影响游戏代码；TypedArray 列视图、C++ 扩展与 Compute 继续可用 |
| 风格化 Slang 钩子组合导致 Shader 变体爆炸 | 高 | 限制钩子入口为正交固定集合；只编译项目实际引用的材质组合；开发期按需编译并缓存，发行期静态遍历入口闭包预编译；复用 Bindless 减少管线状态切换 |
| `vertex` 钩子位移导致阴影/拾取漂移或误剔除 | 中 | 阴影与 ID 通道自动复用同一 `vertex` 钩子；强制或默认提供保守 `displacementBounds` 扩张 AABB |
| Shader-to-Texture 自动识别静态片元过于复杂 | 中 | M3-C 采用**显式声明 + 简单静态依赖审计**（不造复杂的通用编译器静态分析器）：标注可烘焙的静态 `surface` 若引用 `uTime`/`viewDir` 直接报错提示拆分 |
| TS 直观 API 破坏确定性或泄露外部 I/O | 中 | `static` 上下文仅运行于受控沙箱，注入确定的 seeded RNG 与受审计 `FileReader`；屏蔽/拦截 `Date.now`、`Math.random`、未声明路径并精确报错到 TS 行列 |
| 跨会话 AI 再次跑偏（堆算子/加语言/刷跑分/抢跑编辑器/过度防御） | 高 | 在 [AGENTS.md](../AGENTS.md) 写入 11 条硬红线（含禁止过度防御性编程）+ 强制自我纠偏协议（开工前 5 问、开发中 `A1`–`A7` 警报、完成前 6 项审计、里程碑垂直切片门禁） |
