# D-003 · 渲染架构修正：现代显式 API 为主，OpenGL 退为可选兼容后端

**状态**。Vulkan 1.3+ / SDL3 / Slang 主力底座**继续生效**。**2026-12-17 按 [D-006](D-006-OpenCoreAndTypeScript.md) 修订**：下文中“用户只写表面函数”与“游戏接口沿用 `ctx:mesh` / `params[4]`”的封闭限制已解除，将在 **M2** 升级为双层开放渲染契约（风格化钩子 + 底层完整逃生舱）；阶段 G 的 G05-F 异机复测独立搁置，v2 直接以 Vulkan 为主。日期 2026-12-16（2026-12-17 修订）。

本记录取代 [D-002](D-002-RenderBackend.md) 中“raylib 5.5 继续作为渲染后端”的结论。D-002 的实测数据保留，作为 OpenGL 基线。阶段 G 完成前，现有 raylib 路径照常运行，回归测试不变。但不再在它上面开发新的渲染能力。

## 为什么修正

HaniyaEngine 的目标是轻量、高性能、AI 原生，并且具备现代专业游戏的制作能力。D-002 只检查了 R08 的四项硬要求，都已满足。它没有回答现有基础设施的上限够不够。按本次修正后的目标逐项看，OpenGL 3.3 加 rlgl 的路径受到以下限制：

| 能力目标 | OpenGL 3.3 / rlgl 的上限 | 影响 |
| --- | --- | --- |
| 多线程渲染 | 单个上下文、单线程提交 | 大场景的 CPU 提交无法并行 |
| GPU 驱动渲染 | 没有间接绘制计数、计算着色器（需要 4.3）和无绑定资源 | 剔除、LOD 和批次只能在 CPU 上做 |
| 异步资源上传 | 没有独立的传输队列和显式同步 | 加载时出现卡顿，R08 只能同步上传 |
| 现代显存管理 | 驱动自行管理，无法查询预算，也无法别名复用 | 大场景显存不可控 |
| 高级光照、阴影、后处理 | 能做，但缺少计算着色器和多目标，代价高 | 画质上限低 |
| Mesh shader、光线追踪、可变速率着色 | 不可用 | 写实渲染方向受阻 |
| 工具 | 着色器错误只能从驱动日志里解析，GPU 计时和调试能力弱 | 诊断困难，对 AI 不友好 |

另外，raylib 把窗口、输入、音频、图像解码和 OpenGL 绑定在一起：剔除 OpenGL，也就失去了窗口和输入。所以“允许在构建时完全剔除 OpenGL”这一要求本身，就要求先替换平台层。

## 候选与判断

以下事实取自 2026 年的公开资料（文末列出来源），只能确定选型方向。性能结论须由阶段 G 的实测给出。

| 方案 | 能力上限 | 平台 | 维护与生态 | 判断 |
| --- | --- | --- | --- | --- |
| **Vulkan 1.3+**（volk + VMA 直接实现） | 无绑定资源（descriptor indexing，2026 年起有 `VK_EXT_descriptor_heap`）、buffer device address、动态渲染、sync2、时间线信号量、多队列、mesh shader、光线追踪、设备端生成命令 | Windows、Linux、Android 原生。Apple silicon 上经 KosmicKrisp（已通过 Vulkan 1.4 一致性，需 macOS 26），Intel Mac 和 iOS 经 MoltenVK | 校验层、RenderDoc、Nsight 齐全，Slang 原生支持。代码冗长，由引擎内部吸收 | **主力后端** |
| Direct3D 12 | 与 Vulkan 相当，Agility SDK 更新快，有 work graphs、Shader Model 6.9 | 仅 Windows 和 Xbox | 只有 Windows 受益，且 Windows 上的 Vulkan 驱动质量已足够 | 暂不实现。触发条件见下 |
| Metal 4 | 显式参数表与驻留集，可扩展到数千资源 | 仅 Apple | 需要另写一套后端和 MSL 代码生成 | 先用 KosmicKrisp。Apple 成为发行目标后再实测原生后端 |
| WebGPU（Dawn / wgpu） | 没有标准的无绑定资源、mesh shader 和光线追踪 | 含 Web | 适合 Web 导出 | 不作为主力，Web 导出研究时再评估 |
| SDL3 GPU | 刻意取最小公共集，官方明确暂无 mesh shader 和光线追踪计划，每阶段 4 个 uniform 槽 | 广 | zlib，轻量 | 上限不够，不作为 RHI。**SDL3 的平台层另外采用** |
| NVRHI | D3D11/12 与 Vulkan，绑定集模型 | 无 Metal、无 OpenGL | MIT，NVIDIA 维护 | 作为 G01 的对照候选，与自写薄 RHI 比较 |
| Diligent Engine | 广，含 GL 与 Metal | 广 | Apache-2.0，偏完整框架 | 体量和抽象层级偏重，不采用 |
| bgfx | 提交模型偏旧，没有无绑定资源 | 广 | BSD-2 | 上限不够 |
| OpenGL 3.3/4.x | 见上表 | 广 | 成熟 | **只作可选兼容后端** |

### 结论

- **RHI。** 引擎自有一层薄 RHI，模块名为 `haniya_gpu`，按 Vulkan 1.3+ 的概念设计：无绑定资源、显式队列与同步、子分配显存、多线程录制。第一版只实现 Vulkan 后端。接口保持窄小，日后加 D3D12 或 Metal 后端时不必改动上层。G01 用同一渲染路径比较自写 RHI 与 NVRHI（代码量、CPU 提交时间、能否接入 descriptor heap），如果 NVRHI 不弱于自写方案，就改用 NVRHI。
- **Vulkan 版本。** 基线为 Vulkan 1.3。本机 Intel 核显只提供 1.3.293，按它保底。Vulkan 1.4 和 Roadmap 2024/2026 的特性按能力检测启用，例如 `VK_EXT_descriptor_heap`、mesh shader、设备端生成命令。缺少时退回同一 RHI 内的等价路径，不退到 OpenGL。
- **OpenGL。** 退为兼容后端，由 CMake 选项 `HANIYA_RENDER_OPENGL` 控制。阶段 G 完成后默认关闭，必须显式开启。关闭时不编译、不链接、不打包任何 OpenGL 代码。它只实现上层渲染器接口（消费 `render::Frame`），不进入 RHI。现代管线的任何能力都不以它为下限。
- **着色器。** 统一使用 Slang。它是 Khronos 托管的开源编译器（Apache-2.0 附 LLVM 例外），可从同一份源码输出 SPIR-V、DXIL、Metal 和 GLSL，兼容后端也用它生成 GLSL。用户的自定义材质和着色器只写表面函数与参数声明，绑定、变体和管线由引擎生成。

## 依赖重审：raylib 各部分的去留

| raylib 提供的部分 | 现在的用处 | 处理 | 替代（许可证） |
| --- | --- | --- | --- |
| 窗口、输入、手柄（GLFW） | Player、编辑器 | 替换 | SDL3（zlib），同时提供 Vulkan surface、高 DPI、文件对话框 |
| rlgl / OpenGL 绘制 | `FrameRenderer`、编辑器、v1 绘制 | 替换为现代渲染器。现有实现迁为兼容后端，之后去掉 raylib，改为 SDL3 GL 上下文加 glad | 自有渲染器 + Vulkan |
| 图像解码（stb_image） | 纹理 | 改为直接使用，并补充 GPU 纹理格式 | stb_image（MIT / 公有领域）；KTX2 与 Basis Universal（Apache-2.0） |
| 音频设备与解码（miniaudio） | Mixer、Playback | 改为直接使用 | miniaudio（MIT-0 / 公有领域） |
| 模型（cgltf） | 旧 GLB 导入 | 替换 | fastgltf（MIT），网格优化用 meshoptimizer（MIT） |
| 字体（stb_truetype） | HUD | 过渡期沿用。多语言排版在 X05 换 FreeType + HarfBuzz | stb_truetype → FreeType（FTL）+ HarfBuzz（MIT） |
| raymath | 少量 | 删除 | `haniya/base/Math.hpp` |

其他依赖：
- **Vulkan 本身。** volk（MIT）负责加载函数，Vulkan Memory Allocator（MIT）管理显存，Vulkan-Headers（Apache-2.0 / MIT）。
- **工具。** Tracy（BSD-3）做 CPU 与 GPU 剖析，只进开发构建。
- **编辑器。** Dear ImGui（MIT）改用 SDL3 + Vulkan 后端。

所有第三方库都用 FetchContent 固定版本和 SHA-256，并在 ThirdParty.md 中登记。引擎自身保持 MIT。Apache-2.0 组件随包附带 NOTICE。

**基础构建的规则也随之调整**。F02 时规定“基础构建不含第三方库”，原因是隔离窗口、图形和虚拟机，并不排斥成熟的数据处理库。今后无平台依赖的成熟库（fastgltf、stb_image、meshoptimizer、miniaudio 的解码器、KTX）可以进入无设备目标。仍然禁止的是窗口、图形 API、虚拟机和编辑器依赖。C01 自写的 JSON 读取器在 C02 时一并评估换用成熟库。

## 渲染架构（目标）

```text
World ─提取→ render::Frame（不可变快照，已有）
           → Renderer：渲染图 + GPU 场景 + 2D 批处理 + ID 通道
           → haniya_gpu（RHI）：资源 / 无绑定 / 队列 / 上传 / 同步 / 多线程录制
           → Vulkan 后端（默认）  |  OpenGL 兼容渲染器（可选，消费 Frame）
```

- **线程。** 模拟线程产出 `Frame`。渲染线程构建当帧的渲染图，录制工作分给任务系统，多线程录制命令。上传线程经传输队列和暂存环形缓冲区提交，用时间线信号量与绘制同步。
- **GPU 场景。** 实例、变换、材质和网格区段常驻 GPU 缓冲区，按 `Frame` 的差异增量更新。计算着色器完成视锥剔除、层级深度遮挡剔除和 LOD 选择，再用间接绘制加 draw count 提交。没有改动的对象不产生 CPU 开销。
- **渲染图。** 按资源读写声明自动插入屏障、别名复用瞬时资源并排定异步计算。它满足 A11 原有的“读前未写、重复写、反馈环”检查。
- **光照与材质。**
  - 金属度-粗糙度 PBR，含法线、遮挡、自发光贴图和图像光照。
  - 分簇光照，支持大量点光源和聚光灯。
  - 方向光用级联阴影，局部光用阴影图集。
  - 后处理：TAA、Bloom、自动曝光，色调映射用 AgX / ACES。
  - 以后再加 SSAO、SSR、体积雾和全局光照，可按画质档位开关。
- **2D。** 使用同一个 RHI：精灵与 TileMap 实例化批处理、SDF 文字、2D 光照和独立后处理。纯 2D 不经过 3D 管线，也不支付 3D 的开销。
- **拾取。** ID 通道复用 GPU 场景和同一套剔除结果，保持 R08 的“与 CPU 拾取一致”测试。
- **显存。** 用 VMA 子分配，每帧读取 `VK_EXT_memory_budget` 预算，超过预算时按流送优先级降级。
- **游戏接口不变。** 游戏和 AI 仍只用 `ctx:mesh`、`ctx:material{shader=…, params=…}`、`ctx:model`、`core.Light`、`core.Lens`、`core.Canvas`。后端切换对游戏工程透明，现有 Street 与 Transit 不改一行代码就能在新后端运行，这一点也是验收项。

## 验证方法（阶段 G）

不用简单 Demo 或理论性能做结论。以下场景都用固定相机路径、固定输入和固定种子：
- **S1 城市街区（3D）。** 在 Street 基础上生成 200 栋楼、5 万个窗实例、500 个导入道具（Samples 模型）、一盏带阴影的太阳光和 64 盏点光源。相机巡游 60 秒。
- **S2 真实资产场景（3D）。** 有授权的写实 glTF 场景，用 Intel Sponza 或 Amazon Lumberyard Bistro（CC-BY 4.0），带多材质 PBR 贴图。
- **S3 大型 2D。** 在 Transit 基础上放 10 万个精灵、512×512 TileMap、2000 个文字标签和 2D 光照。
- **S4 流送压力。** 渲染 S2 的同时反复装载和卸载其资产，测上传造成的卡顿。

测量设备为本机 RTX 4070 SUPER（Vulkan 1.4）和同机 Intel 核显（Vulkan 1.3）。Linux 必须在原生系统上测，WSL 结果不算，没测之前标记为“未测”。对照组是现有 raylib/OpenGL 渲染器在它能渲染的范围内的结果，与新渲染器比较。

逐项记录：
- CPU 帧时间（模拟、渲染线程、提交分列）；
- GPU 帧时间（各阶段时间戳）；
- 帧时间 P50 / P95 / P99 / 最大值，以及超过中位数两倍的卡顿次数；
- Draw call、dispatch 和三角形数；
- 峰值内存和显存；
- 冷、热加载时间；
- 画面质量：对参考图做 FLIP 比较，以及与 OpenGL 基线的差异；
- 空播放器和完整包的体积、启动时间。

**确认 Vulkan 为主力后端的条件**：
- 预算在测量前写下，没有依据时先测基线；
- 同等画质下 S1–S3 的 CPU 和 GPU 帧时间不劣于基线；
- P99 帧时间在预算内；
- 拾取一致性和全部回归测试通过；
- 关闭 OpenGL 的构建能通过全部测试，包内不含 OpenGL 代码。

不满足时记录原因，回到候选表重新选择。

## G01 结果：RHI 选型（2026-12-16）

`RhiTrial`（`-DHANIYA_RHI_TRIAL=ON`）让 `haniya_gpu` 和 NVRHI（提交 648f745，Vulkan 后端）执行同一个工作负载：
- 使用同一份 Slang 编译出的 SPIR-V，在 1024×1024 RGBA8 目标上绘制；
- 4096 次独立绘制，每次带推送常量；
- 一次 65536 实例的实例化绘制；
- 每组 30 帧，取中位数。两边逐像素对比，差异为 0。

本机连续 3 轮，结果稳定：

| GPU | 后端 | 4096 次绘制：录制 / 提交至完成（ms） | 实例化：录制 / 提交至完成（ms） |
| --- | --- | --- | --- |
| RTX 4070 SUPER | haniya_gpu | 0.120–0.123 / 0.064–0.067 | 0.004–0.006 / 0.085–0.089 |
| RTX 4070 SUPER | NVRHI | 0.150–0.153 / 0.073–0.075 | 0.006–0.007 / 0.093–0.098 |
| UHD Graphics 770 | haniya_gpu | 0.173–0.175 / 0.873–0.888 | 0.014–0.015 / 1.378–1.385 |
| UHD Graphics 770 | NVRHI | 0.176–0.179 / 0.706–0.707 | 0.015–0.016 / 1.086–1.096 |

- **工作负载代码。** 两个后端分别计数标记之间的非空、非注释行：`haniya_gpu` 43 行，NVRHI 82 行。NVRHI 需要输入布局、绑定布局与绑定集、帧缓冲、暂存纹理，以及显式的上传与清屏命令。
- **CPU 录制。** 在 NVIDIA 上，自写 RHI 比 NVRHI 快约 20%；在 Intel 上两者持平。初版每个列表都新建命令池，在 Intel 上录制慢到 0.50 ms；改为复用命令池后降到 0.17 ms。
- **提交到完成。** 上表中，Intel 上自写 RHI 比 NVRHI 慢约 0.17–0.29 ms。G02 查明这主要是测量顺序造成的，见下一节。在 NVIDIA 上，自写 RHI 不慢于 NVRHI。
- **descriptor heap。** 这个 NVRHI 版本的源码中没有 `VK_EXT_descriptor_heap`。RTX 4070 SUPER 已经支持该扩展。自写 RHI 可以在 G02 直接按 heap 设计无绑定资源表；NVRHI 则需要分叉维护。
- **集成成本。** NVRHI 的 Vulkan 头公开定义 `VK_USE_PLATFORM_WIN32_KHR`，会带入 `windows.h`。静态构建时，应用要自己提供并初始化 vulkan.hpp 的分发器。它的绑定集模型以 D3D12 为中心，也没有 Metal 后端。

**结论：继续使用自写的 `haniya_gpu`。** 它的代码更少，CPU 录制不慢于 NVRHI，还能直接采用 descriptor heap。NVRHI 只保留为可选的对照程序，不进入引擎。Intel 上的提交差距是 G02 的必修项，G04 用基准场景复测。

### G02 复测：Intel 差距的原因（2026-12-16）

- **加入 GPU 计时。** `RhiTrial` 两边都加了 GPU 时间戳：自写 RHI 用 `DeviceOptions::timing`，NVRHI 用计时查询。
- **找到原因。** 按 G01 的跑法（每块 GPU 先跑自写 RHI，再跑 NVRHI），差距出现在 GPU 执行时间里：0.69 对 0.44 ms。但 NVRHI 自己的 GPU 时间在 0.44 到 0.68 ms 之间漂移。根源是核显频率随负载爬升：先跑的一方总在冷频率下被测。
- **改进测法。** 现在每块 GPU 先把两边各跑一遍预热，再交替先后顺序跑 6 轮，每列取中位数。
- **排除的因素。** 修正测法之前，曾逐项单独去掉以下因素，都没有明显变化：加载操作清屏（改为 DONT_CARE）、存储操作、列表间的全局屏障、无绑定描述符集的绑定与布局、视口翻转、推送常量范围、内存类型（目标位于纯设备本地类型）。

修正测法后连续 3 次运行（毫秒，GPU 列为时间戳之差）：

| GPU | 后端 | 4096 次绘制：录制 / 提交至完成 / GPU | 实例化：录制 / 提交至完成 / GPU |
| --- | --- | --- | --- |
| RTX 4070 SUPER | haniya_gpu | 0.137–0.138 / 0.086–0.088 / 0.030 | 0.005–0.007 / 0.100–0.104 / 0.046–0.047 |
| RTX 4070 SUPER | NVRHI | 0.150–0.152 / 0.085–0.088 / 0.028 | 0.006 / 0.099–0.100 / 0.045 |
| UHD Graphics 770 | haniya_gpu | 0.175–0.176 / 0.467–0.476 / 0.383–0.386 | 0.009–0.013 / 0.761–0.763 / 0.651 |
| UHD Graphics 770 | NVRHI | 0.174–0.176 / 0.424–0.464 / 0.348–0.382 | 0.011–0.012 / 0.662–0.733 / 0.582–0.648 |

结论：0.2–0.3 ms 的差距已经消除。剩余差异为 GPU 时间 0.003–0.04 ms、提交到完成 0.01–0.05 ms，处在两次运行之间的波动范围内，G04 用基准场景复测。G02 的接口更多（时间线、无绑定集、衔接屏障），因此工作负载代码从 43 行变为 45 行（新增等待票据和计时）。

## 重新评估的触发条件

- 出现 Windows 独占能力，或 Xbox 成为目标，或实测某厂商 Vulkan 驱动有阻断问题 → 实现 D3D12 后端。
- Apple 成为发行目标，或 KosmicKrisp 在实测中有阻断缺口 → 实现原生 Metal 4 后端。
- `VK_KHR_descriptor_heap` 定稿（Khronos 目标为 2026 年底）→ 无绑定路径改用 KHR 版本。
- Slang 的某个目标输出出现阻断缺陷 → 该目标改走 DXC 或 glslang，源语言不变。
- 开始 Web 导出研究 → 单独评估 WebGPU，结论不反过来限制原生后端。

## 来源

- [Vulkan 1.4.340 引入 descriptor heap（Phoronix）](https://phoronix.com/news/vulkan-1.4.340-descriptor-heap)
- [VK_EXT_descriptor_heap 提案](https://docs.vulkan.org/features/latest/features/proposals/VK_EXT_descriptor_heap.html)
- [NVIDIA 对 descriptor heap 的端到端支持](https://developer.nvidia.com/blog/streamlining-resource-binding-with-end-to-end-support-for-vulkan-descriptor-heaps/)
- [Vulkan Roadmap 2026 与 descriptor heap（Khronos）](https://www.khronos.org/news/permalink/vulkan-introduces-roadmap-2026-and-new-descriptor-heap-extension)
- [Vulkan Roadmap 2026（Phoronix）](https://phoronix.com/news/vulkan-roadmap-2026)
- [KosmicKrisp 与 Apple 上的分层 Vulkan（Khronos）](https://khronos.org/blog/from-portability-to-conformance-a-new-chapter-for-layered-vulkan-on-apple)
- [KosmicKrisp 取代 MoltenVK（Phoronix）](https://phoronix.com/news/Vulkan-Macs-Go-KosmicKrisp)
- [Khronos Slang Initiative](https://www.khronos.org/news/permalink/khronos-group-launches-slang-initiative-hosting-open-source-compiler-contributed-by-nvidia)
- [DirectX 采用 SPIR-V 的计划](https://devblogs.microsoft.com/directx/directx-adopting-spir-v/)
- [Shader Model 6.9 正式版](https://devblogs.microsoft.com/directx/shader-model-6-9-retail-and-more/)
- [SDL3 GPU 文档](https://wiki.libsdl.org/SDL3/CategoryGPU)
- [Metal 4（WWDC25）](https://developer.apple.com/videos/play/wwdc2025/205/)
- [NVRHI 编程指南](https://github.com/NVIDIAGameWorks/nvrhi/blob/main/doc/ProgrammingGuide.md)
- 本机：`vulkaninfo` 显示 RTX 4070 SUPER 支持 Vulkan 1.4.351（驱动 617.42，含 descriptor heap、mesh shader 和光线追踪），Intel 核显支持 Vulkan 1.3.293。
