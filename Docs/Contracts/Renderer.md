# G03 / M2-A·B·C · Vulkan 渲染器、双层着色、声明式 Pass 与默认氛围契约

> **2026-12-18 说明**：`M2-A`（`da94689`）、`M2-B`（`f7ec752`..`038bdc3`）与 `M2-C` 已在 `haniya_renderer` / `haniya_material_compiler` 落地开放几何/纹理/缓冲、128 字节完整 PBR、双层 Slang 着色、升级版 `PassGraph` + 声明式 `GraphicsPass`/`ComputePass`/命名离屏 RT 与默认 HDR `RGBA16F` + `AgX` + Bloom + IBL + 雾 + 1D/3D LUT 氛围底座。`M2-D..F`（程序纹理/TS 数学几何/glTF 完整材质/预览器）尚未启动。

依据 [D-003](../Decisions/D-003-ModernRendering.md)。`haniya_renderer` 用 `haniya_gpu` 绘制 `render::Frame`（[Frame 契约](Frame.md)），取代 R08 的 raylib `FrameRenderer`。[R08 契约](Pipeline.md)规定的内容都由它继承：

- `Frame` 与 `render::Device`、`DeviceCache` 的对象管理；
- 拾取与 CPU 一致；
- 自定义材质编译失败时保留旧版本，并报告回退。

G03 分步交付，本页记录已完成的部分，以及仍未完成的部分。

## 模块

| 模块 | 位置 | 可链接 | 公开头可包含 |
| --- | --- | --- | --- |
| `haniya_renderer` | `Engine/Renderer/` | `haniya_render`、`haniya_gpu`、`haniya_shaders` | Renderer、Render、World、Base、Gpu、Platform 的公开头 |

它看不到脚本，也看不到 raylib。公开头不含 Vulkan、Slang 或 SDL 类型。`Tests/Contracts/Dependencies.py` 会检查这些边界。

## 接口

- **`GpuDevice`。** 实现 `render::Device`，供 `DeviceCache` 使用。
  - **网格。** 每个网格是一个缓冲区：先是 32 位索引，16 字节对齐后接顶点。每个顶点 48 字节，依次为位置、法线、UV、颜色。
    - 着色器经无绑定表读取顶点（vertex pulling），因此一个管线可以画任何网格。
    - 缺法线时用 `render::computeNormals` 补齐。缺 UV 补 (0, 0)，缺颜色补白色。
  - **纹理。** 一律存成 RGBA8：sRGB 纹理用 `RGBA8Srgb`，由硬件解码；R8 扩展为不透明灰色。
  - **采样器。** 按过滤与环绕方式共享四个。
  - **释放。** 销毁走 RHI 的延迟释放，正在绘制中的帧不受影响。
- **`Materials`。** 按名称保存编译好的材质和后处理效果，两者的名称互不冲突。
  - `create(compiler)` 编译标准材质和剔除着色器。
  - `compile(ShaderSource{name, code, params})` 编译自定义材质，`compile(EffectSource{name, code})` 编译效果。失败时都保留同名的上一个可用版本。
  - 另有 `has(name)`、`hasEffect(name)` 与 `compilations()`。
- **`Renderer`。** 把一帧录制进调用方的命令列表，由调用方决定何时提交，也可以录进交换链的列表。
  - `draw(frame, list, target, options)` 输出颜色，目标须为 8 位、16 位或 32 位浮点 RGBA 渲染目标。
  - `drawIds(frame, list, ids, options)` 输出拾取 ID，目标须为 `R32Uint`。
  - 帧必须已在缓存中 `prepare`，并在列表提交前保持有效。
  - `Options` 为 `threeD`、`canvas`、`effects`、`clear`、`ambient`，以及阴影相关的 `shadows`（默认开）、`shadowDistance`（默认 60）、`shadowSize`（默认 1024），以及 `clusteredLights`（默认开，关闭后逐像素遍历全部光源，作为对照）。
  - `Stats` 包含：
    - `drawCalls`：间接绘制数；
    - `instances`：按图层过滤后送去 GPU 剔除的实例数；
    - `uploadedInstances`：本次复制进常驻场景的实例记录数；
    - `fallbacks`：回退的材质和被略过的效果；
    - `passes`：实际运行的渲染图通道。
  - **提交顺序。** 同一个渲染器录制的列表必须按录制顺序提交，因为每个列表携带的是相对上一个列表的场景改动。

## 绘制规则

1. **清屏。** 先用 `clear` 清除整个目标，深度清为 1。ID 通道清为 0。
2. **3D 通道。** 视图按 `Lens::order` 依次绘制：
   - 视口取 `Lens::viewport`，原点在左上，四舍五入到像素，与 CPU 拾取使用同一宽高比。
   - 每个视图先清除自己矩形内的颜色和深度，再绘制 `[0, canvasBegin)` 中图层匹配的条目。
   - 投影为 Vulkan 深度 0..1，+y 向上。
3. **合批。**
   - 材质随实例记录，不再需要逐次绘制切换，所以同一区段（不透明、半透明、画布）内相邻、并且网格、版本、索引区间、管线（解析后的材质着色器和双面属性）、镜像性都相同的条目，合成一次实例化绘制。
   - 实例化绘制按实例顺序光栅化，所以半透明条目仍按从后到前、画布条目仍按层的顺序叠加。
   - 半透明条目（`blendedBegin` 之后）做深度测试但不写深度，按 alpha 混合。
4. **画布。** 3D 之后绘制 `[canvasBegin, end)`：不测深度、按 alpha 混合，顺序由 `Frame` 决定（层、次序、槽位）。关闭 3D 不影响画布。不同颜色或纹理的精灵共用一个网格时只需一次绘制。
5. **ID 通道。** 只画 `pick != 0` 的条目，混合关闭，画布叠在最上面。像素值等于 `Frame::pick` 返回的 `Hit::pick`。alpha 遮罩被剔掉的像素不产生 ID。
6. **镜像。** 世界矩阵行列式为负时，正面切换为顺时针（`setFrontFace`），所以负缩放的单面物体不会被误剔。法线使用逆转置矩阵，光照与未镜像的物体一致。
7. **双面。** `doubleSided` 关闭背面剔除。背面的法线取反，所以背面同样受光。
8. **伽马。** 目标为 8 位 UNORM 时，着色器输出伽马 2.2 编码后的颜色，与 R08 一致。目标为 sRGB 或浮点格式时，输出线性颜色。

## 渲染图与后处理

渲染图（`Engine/Renderer/Graph.*`，私有）把一次录制分成若干通道：

- **声明。** 每个通道声明它采样读取的纹理和作为渲染目标写入的纹理。纹理分两种：导入的（调用方的目标、常驻深度）和临时的。
- **裁剪通道。** 执行时从导入的纹理往回推，只保留写入结果有人读的通道，再按声明顺序运行。
- **临时纹理池。** 临时纹理来自跨帧保留的纹理池。生存期不重叠的临时纹理共用同一张。连续 8 帧没用到的纹理会被销毁。
- **采样声明。** 每个通道采样读取的纹理，在通道开始前向列表声明（`use`）。布局转换和读写依赖交给 RHI 处理。

没有效果时只有一个通道：ID 通道叫 `ids`，颜色叫 `frame`。有效果时分成这些通道：

1. **`scene`。** 3D 先画进 16 位浮点目标，保存线性颜色。
2. **`effect <名称>`。** 每个效果一个通道，依次在两张临时纹理之间交替。最后一个效果直接写入最终目标，8 位 UNORM 目标在这一步做伽马编码。
3. **`canvas`。** 画布画在效果之后的最终目标上，所以效果不影响画布。

`clear` 是 8 位 UNORM 目标上看到的颜色，在浮点目标中先解码为线性。所以不改变图像的效果前后，背景颜色一致。

**效果。** 效果是 Slang 函数，需定义 `float4 effect(float2 uv)`：

- `source(uv)` 读取当前线性图像，`uv` (0, 0) 在左上角。原坐标直接读取当前像素，偏移坐标使用双线性采样和边缘夹取；
- `texel()` 是一个像素在 uv 空间中的大小。

R08 的效果在伽马编码后的颜色上运算；这里在线性颜色上运算，适合辉光、色调映射这类基于物理量的效果。ID 通道从不应用效果。缺失的效果被略过，并报告为 `effect.<名称>`。

## 分簇光照

- **网格。** 每台相机的视图划分为 16×9×24 个簇：屏幕方向按视口等分；深度方向在近、远平面之间，透视相机取对数分层，正交相机取线性分层。
- **排序。** 上传光源时把平行光排在最前。
- **分配。** 一个计算调度为每个簇建立光源列表：把点光和聚光当作半径为 `range` 的球（聚光取外接球），与簇在视图空间中的包围盒求交，按光源顺序最多保留 31 盏。超出部分丢弃，这是已知的上限。
- **着色。** 像素按视口位置和视图深度找到自己的簇，计算全部平行光，再加簇列表里的光源。
- **结果。** 距离衰减在 `range` 处正好为零，所以只要每簇不超过 31 盏，结果与遍历全部光源一致。
- **适用范围。** 每台相机一份簇列表，画布与 3D 共用。ID 通道和阴影通道不计算光照。

## 级联阴影

- **光源与通道。** 帧中第一盏开启 `castShadows` 的平行光投射阴影。条件是 `Options::shadows` 开启，并且有 3D 视图；ID 通道不画阴影。阴影通道 `shadows` 在渲染图中排在场景通道之前，场景通道把阴影图声明为采样读取。
- **级联划分。** 三个级联并排放在一张深度图集里，每个 `shadowSize` × `shadowSize`。级联按第一个 3D 视图从近平面到 `min(远平面, shadowDistance)` 划分，75% 对数、25% 均匀。
- **级联拟合。**
  - 每个级联取视锥切片的包围球，按纹素对齐，相机移动时阴影不闪烁；
  - 沿光线方向向光源延伸，把所有投射者都包括进来；
  - 投射者是不透明和遮罩条目中 `castShadows` 为真的，半透明条目不投射。
- **阴影绘制。** 与主视图走同一套 GPU 剔除和间接绘制，只写深度：不剔背面，带常量和斜率深度偏移。alpha 遮罩剔掉的纹素不投射阴影。
- **采样。** 标准光照对阴影光源做 3×3 PCF：取第一个包含该点的级联，并沿法线偏移 1.5 个纹素以避免阴影粉刺，级联之外视为受光。调用 `standard(s)` 的自定义材质同样得到阴影。

## 常驻场景与 GPU 剔除

- **常驻场景。** 实例数据常驻 GPU，每条 176 字节：世界矩阵、逆转置、色调、实例参数、世界包围盒。
  - **槽位。** 每个 `(实体, 材质槽)` 占一个稳定的槽位：条目消失时归还，新条目优先复用空槽。
  - **增量复制。** 每帧只把内容变化的槽位暂存到主机可见缓冲区，相隔不超过 8 个槽位的改动合成一段，由列表里的 `copyBuffer` 写入。静止的场景、同一帧的第二遍（例如先画颜色再画 ID）都不复制任何数据。
  - **扩容。** 容量不够时换一块更大的缓冲区并整体重写，旧缓冲区交给列表释放。
  - **拾取号。** 拾取号随条目位置变化，所以不放在常驻数据里，而放在每帧的视图记录中。删掉一个实体不会让其他实例重新上传。
- **视图记录。** CPU 为每个视图、每个通道（3D、画布）生成记录 `(槽位, 拾取号, 材质, 0)`，并按上面的合批规则分成批次。图层过滤和 ID 通道的拾取过滤都在这一步完成。
- **GPU 剔除。** 每个视图依次运行三个计算调度，之间用屏障分隔：
  1. 用世界包围盒对视锥六个平面做 p 顶点测试，再在每个 256 条记录的块内做前缀和；
  2. 单线程把块合计转换成块偏移；
  3. 按记录顺序写出可见记录，并为每个批次写一条 `VkDrawIndexedIndirectCommand`。

  可见实例的顺序与线程调度无关，所以同一帧的画面是确定的。
- **间接绘制。** 每个批次一次 `drawIndexedIndirect`。批次的 `firstInstance` 指向可见列表，顶点着色器用 Vulkan 实例号（`SV_VulkanInstanceID`）直接定位记录。
- **每帧缓冲区。** 材质、光源、视锥平面、记录、批次、剔除暂存、可见列表和间接参数都交给命令列表持有（`CommandList::release`），GPU 用完后释放。

## 材质

自定义材质用 Slang 编写，需定义 `float4 shade(Surface s)`。`Surface` 包含：

| 字段 | 含义 |
| --- | --- |
| `position` | 世界坐标 |
| `normal` | 世界法线，已按正反面调整 |
| `uv` | 纹理坐标 |
| `albedo` | 基础色 × 实例色调 × 顶点色 × 纹理 |
| `emissive` | 自发光 |
| `material` | 材质的 `params` |
| `instance` | 实例的 `params` |
| `metallic`、`roughness` | 金属度、粗糙度 |

- `standard(s)` 返回标准光照，可以在自定义材质里调用。
- 每个参数名会定义成同名宏，指向 `s.material.x/y/z/w`。参数最多 4 个，否则返回 `OutOfRange`。参数名必须是标识符，否则返回 `InvalidValue`。
- 材质名不能为空，也不能含引号、反斜杠或控制字符。
- 编译失败返回 `Script` 错误，路径为 `shader.<名称>`：
  - 错误在用户代码中时，消息以 `line N:` 开头，行号从用户代码第一行算起；
  - 错误出现在引擎包装代码中（例如 `shade` 签名不对）时，消息以 `engine wrapper failed:` 开头。
- 绘制时，未编译的材质名改用标准材质，并在 `Stats::fallbacks` 中报告一次 `shader.<名称>`。这种情况不算错误。

**标准材质**是金属度–粗糙度 PBR：Lambert 漫反射，加上 GGX 法线分布、Smith 可见性和 Schlick 菲涅耳的镜面反射。

- 光源颜色乘强度视为到达表面的辐射。
- 平行光对每个像素都计算。点光与聚光按分簇光照只计算像素所在簇的列表，见下节。
- 点光与聚光的距离衰减为 (1 − d/range)²。聚光在外角与内角之间平滑过渡。
- 环境光为 `ambient × (漫反射色 + F0)`。
- 光源数量不再有 R08 的 4 盏上限。

## 与 R08 的差异

- **镜面高光。** 标准材质带白色的介质镜面高光，所以纯蓝表面的红、绿分量不为零。
- **光照公式。** R08 是纯 Lambert 加线性距离衰减，与上面的标准材质不同，同一场景的亮度会略有变化。
- **着色语言。** 自定义材质从 GLSL 改为 Slang。项目在 `Shaders/` 中可同时放 `.glsl`（旧渲染器）和 `.slang`（新渲染器），两者的首行都可以写 `// params: a, b`。Street 的 `glow` 已有两种版本。
- **后处理效果。** 尚未移植，`EffectSource` 与 `Options::effects` 在后处理步骤中重新提供。

## 测试

`Renderer`（`Tests/Contracts/RendererTests.cpp`）在每块可用 GPU 上离屏运行，160×120，开启校验层与同步校验。

**移植自 R08 的用例**

| 用例 | 内容 |
| --- | --- |
| `pickAgreement` | 5×5 网格内部像素的 GPU ID 与 CPU 拾取逐一一致，包括前方遮挡和不可拾取的“幽灵” |
| `animation` | 移动实例后像素随之移动，旧帧仍画旧位置 |
| `customMaterials` | 错误报告 `line 2` 并保留旧版本；参数个数与名称检查；材质参数与实例参数送达着色器；未知材质回退并报告；5 个实例 3 次绘制；标准光照为灰色 |
| `effects` | 反相效果正确且不上下翻转，两次反相还原原图；错误的效果报告 `line 2` 并保留旧版本；效果与材质名称互不冲突；缺失的效果被略过并报告；效果不作用于之后绘制的画布；非黑背景经过不改变图像的效果后保持不变；ID 通道不受效果影响。通道依次为 `scene`、`effect invert`、`canvas` |
| `canvas` | 高层覆盖低层而与深度无关；只有画布的帧在 3D 开关下逐字节相同；开关 3D 或画布互不影响 |
| `viewports` | 两台相机按次序画进左右两个视口，各用自己的图层，拾取坐标按各自视口计算 |
| `transparencyAndTextures` | 半透明约 50/50 混合；位于不透明物体之后的半透明物体被遮挡；2×2 最近邻纹理保持 glTF 方向；ID 通道命中玻璃且与 CPU 一致 |
| `release` | 中途替换网格时新旧两版并存，`complete` 后旧版释放，`shutdown` 后 `live() == 0` |
| `throughput` | 不断言，只打印 1 万实例的帧耗时 |

**新增用例**

| 用例 | 内容 |
| --- | --- |
| `mirrored` | x 轴负缩放的单面面片可见，光照与未镜像的一致；两轴同时取负不算镜像；镜像性不同的条目拆成不同的绘制；GPU ID 与 CPU 拾取一致 |
| `doubleSided` | 背向相机的单面面片被剔除且没有 ID；双面面片显示，背面受光与正面相同 |
| `missingAttributesAndMask` | 无 UV 网格处处取纹素 (0, 0)；无法线网格用计算出的法线受光；alpha 遮罩剔除的像素既不显示也不产生 ID |
| `residentScene` | 第一次绘制复制 6 条；再画一次、画 ID 都复制 0 条；移动一个实例复制 1 条，画面随之移动；删除实例不复制；新增实例复用空槽、复制 1 条；ID 正确 |
| `culling` | 25×33 的面片网格大半超出视野，另有一个在相机后方：826 个候选；红绿两种材质共用管线，合成 1 次绘制。视野内部像素逐一与 CPU 拾取一致（2655 个命中）。边框上 GPU 覆盖的像素数与 CPU 相差不超过 12，跨越视锥边缘的面片因此没有被误剔；四个角也与 CPU 一致 |
| `renderGraph` | 直接测试渲染图：无人读取的通道被裁掉；生存期不重叠的两个临时纹理共用一张纹理，重叠的用两张；空闲超过 8 帧的池条目被销毁 |
| `shadows` | 斜向 45° 的阳光下，地面上投射者的阴影亮度不到受光处的 60%；`castShadows = false` 的实例不投射；遮罩透明的一半透光、不透明的一半投影；受光地面多处亮度一致（无粉刺）；关闭 `Options::shadows` 或光源的 `castShadows` 后只剩 `frame` 一个通道，原阴影处恢复受光；ID 通道没有阴影通道 |
| `clusteredLights` | 地面上方 96 盏彩色点光加 1 盏聚光，部分位于视野之外。透视相机与正交相机下，分簇结果与遍历全部光源的参照逐像素一致：每个通道最多相差 1，被点光照亮的像素超过 1/6 |
| `batching2D` | 8 个材质各不相同、逐个错开叠放的画布精灵只用 1 次绘制，每个精灵露出的部分颜色正确，层高者在上；ID 通道同样 1 次绘制且 ID 正确。两块颜色不同的半透明玻璃合成 1 次绘制，重叠处较近的一块占主导 |
| `labels` | `core.Label` 作为普通网格画在画布上，详见 [文字](Text.md) |
| `rejections` | 未 `prepare` 的帧返回 `StaleHandle`；颜色画进 ID 目标、ID 画进颜色目标、非渲染目标都返回 `InvalidValue`；空句柄返回 `StaleHandle` |
| 编译失败 | `shade` 签名错误报告 `engine wrapper failed`；带引号的名称返回 `InvalidValue` |

**示例游戏**

`Stage3DemoVulkan` 与 `Stage3Demo` 使用同一份源码（`Tests/Stage3DemoTests.cpp`），通过编译开关选择后端。Vulkan 版不依赖 `HANIYA_GRAPHICS_TESTS`，总是离屏绘制；机器上没有 Vulkan 1.3 GPU 时跳过。项目文件与脚本都不改，Street 与 Transit 在新渲染器上同样满足 R08 的断言：

- Street 的信号灯换用 `glow` 后明显更亮；
- 只有标准材质时报告 `shader.glow` 回退；
- GPU ID 与 CPU 拾取一致；
- Transit 是纯画布场景，开关 3D 得到逐字节相同的图像，列车的橙色画在车站之上。

## 验收记录（G03 第一步）

两块 GPU 全部用例通过，校验层与同步校验均为零错误、零警告。`Stage3DemoVulkan` 在 RTX 4070 SUPER 上通过，校验同样为零。

- **拾取一致性。** 235 个命中像素与 4045 个空像素和 CPU 结果一致。
- **1 万实例。** 只合成 1 次绘制。Debug 构建、开启校验时，从录制到 GPU 完成的最好成绩为：

  | GPU | 耗时 |
  | --- | --- |
  | RTX 4070 SUPER | 13.0 ms |
  | UHD 770 | 14.3 ms |

  这包括 CPU 组装 1.4 MB 实例数据并上传。正式测量放在 G04。

**常驻场景与 GPU 剔除之后**

- 1 万实例在 Release 构建中，从录制到 GPU 完成为 RTX 4070 SUPER 1.5 ms、UHD 770 2.6 ms。开不开校验层，结果相近。
- Debug 构建约 35 ms，主要是调试版 STL 的槽位表开销。

## M2-A / M2-B 开放契约扩展

- **开放几何与局部上传（`DeviceUpload.cpp` / `ShaderLayout.hpp`）**：支持任意 `VertexLayout` 自定义命名属性（经 GPU 布局头 + FNV-1a 哈希按需顶点拉取，`attr_<name>(vid)` / `attrUint_<name>(vid)`，纯 uint 解码 F16 避免可选 Float16 SPIR-V 能力）；`updateMesh` / `updateBuffer` 仅经上传环上传改动脏区间，`GpuDevice::{uploadedBytes,partialUploads}` 暴露可验证统计。
- **多格式纹理与通用缓冲（`TextureUpload.cpp` / `DeviceUpload.cpp`）**：支持 `RGBA8`/`R8`/`RG8`/`RGBA16F`/`RGBA32F`/`R16F`/`R32F`/`D32F`、`Tex2D`/`Cube`/`Tex2DArray` 及空 GPU 分配 `RenderTarget`/`Storage`/`D32F`；含 `Storage`/`RenderTarget` 用途的纹理跳过自动 mipmap 生成（`prepareMipmaps` 与 `wantMips`）；在 `M2-C` 开放 `TextureCube`/`Texture2DArray` 着色器绑定前，将 `Cube`/`Tex2DArray` 绑定到当前 2D 材质纹理槽返回 `ErrorCode::InvalidValue`；`BufferHandle` 声明 `BufferUsage::Storage` 时分配无绑定槽供只读 SSBO 采样。
- **128 字节完整 PBR 材质与管线状态（`MaterialPipelines.cpp`）**：`MaterialGpu` 扩展至 128 字节，接入 `normalTexture` + `normalScale`、`metallicRoughnessTexture`、`occlusionTexture` + `occlusionStrength`、`emissiveTexture` + `emissive` 及额外绑定缓冲槽/偏移；管线键覆盖 `BlendMode`（含 `Multiply`）、`CullMode`、`depthTest`、`depthWrite` 与 `polygonOffset`。
- **双层 Slang 着色（`MaterialCompiler.cpp` / `ShaderCommon.hpp` / `ShaderHooks.hpp` / `ShaderHookEntries.hpp`）**：
  - `ShaderMode::Legacy`：兼容既有 `float4 shade(Surface s)` 与至多 4 个 `params`；
  - `ShaderMode::Hooks`：通过 `ShaderHook` 位掩码显式启用 `vertex`、`surface`、`light`、`sky`、`fog` 中任意组合（`sky` 不可与几何钩子混用，且禁止声明 `uniforms`/`textures`/`buffers`/`attributes`）；
    - `vertex(inout VertexInput v, DrawContext ctx)` 自动复用于主颜色、级联阴影与 GPU ID 拾取通道，配合 `displacementBounds` 扩张 AABB 防止误剔除且无阴影/拾取漂移；
    - `surface(inout Surface s, SurfaceContext ctx)` 与 `light(Surface s, LightSample l, LightContext ctx)` 自动继承完整 PBR 槽、级联阴影、分簇光照（`light` 不提前跳过 `nl <= 0`，便于暖冷包裹着色）并预留 `sampleEnvironment`（`M2-C` 接入预过滤 IBL）；
    - `Options::{skyShader,fogShader,time}` 接入场景级天空（支持纯天穹无物体 3D 视图）与雾；场景级 `fogShader` 自动跳过 2D `canvas`、非标准 `Legacy` 与 `Raw` 材质并要求 `extraBytes == 0`，材质自身启用 `ShaderHook::Fog` 时覆盖场景雾且支持自定义绑定；
  - `ShaderMode::Raw`：完整自定义 `vsMain` + `fsMain` 逃生舱，支持任意命名 `uniforms`（无 `float[4]` 上限，`Mat3`/`Mat4` 按行主序打包）、命名 `textures`（`sample_<name>`/`sampleLevel_<name>` + 独立采样器覆盖）、只读 SSBO `buffers`（`buffer_<name>`）与自定义顶点属性（`attr_<name>`）；ID/阴影通道走标准路径提供稳定拾取输出（需位移拾取/阴影时请使用 `ShaderHook::Vertex`）；
  - **诊断与回滚**：编译失败保留上一版已编译管线并在 `shader.<name>` 报错中给出精确 `line <N>:<C>:` 定位；缺失/类型不匹配的 uniform、非 `Sampled` 纹理或非 `Storage` 缓冲在 `packMaterials` 阶段 fail-fast；`player` 仍仅链接 `haniya_baked_materials`（零 Slang 编译器依赖）；`GlCompat` 对新增字段明确返回 `ErrorCode::Unsupported`。
  - **验收测试**：`OpenRenderer`（`M2-A`）与 `DualLayerShader`（`DualLayerShaderTests.cpp` + `MaterialContractTests.cpp` + `ShaderDataTests.cpp`，`M2-B`）在 RTX 4070 SUPER 与 Intel UHD 770 双适配器上通过真实 VVL + 同步校验（0 错误、0 警告）。

## M2-C 声明式 Pass、RenderGraph 与默认氛围底座

- **主深度可采样与 `PassGraph`（`Engine/Renderer/PassGraph.{hpp,cpp}`）**：
  - 主深度纹理补充 `gpu::Sampled`（`DepthTarget | Sampled | CopySource`），供深度描边与自定义 Pass 直接采样（`linearizeDepth(sceneDepth(uv))`），不破坏 `Options::depthReadback`；
  - `PassGraph` 同时跟踪纹理与缓冲读写依赖（支持导入持久化 `TextureHandle`/`BufferHandle` 与命名瞬时 RT），按主视口固定尺寸或比例 `scale`（钳位 ≥ 1）解析目标尺寸；执行显式依赖环检测（返回含环路名的 `ErrorCode::Cycle`）、同 Pass 读写冲突检测（拒绝图形 Pass 对同一 RT 同时读写，允许计算 Pass 显式声明 `BufferReadWrite` / `StorageReadWrite`；同一纹理不能在同 Pass 内既作存储图像又被采样，否则返回 `ErrorCode::Conflict`）、存活 Pass 读取无人写入的瞬时纹理时返回 `ErrorCode::MissingInput`、确定性 Kahn 拓扑排序、死 Pass 裁剪（保留写入持久化缓冲/纹理或带外部副作用的 Pass）、非重叠瞬时 RT 的 `TexturePool` 别名复用，以及自动布局转换与 `list.barrier()`。
- **声明式 `GraphicsPass` / `ComputePass` 与命名 RT（`Pipeline.hpp` / `PassCompiler.{hpp,cpp}` / `PassBinding.cpp` / `CustomPasses.{hpp,cpp}`）**：
  - `Options::pipeline`（`RenderPipelineDesc`）开放命名瞬时 `targets` 与多插槽 `passes`（`Offscreen`/`BeforeShadow`/`BeforeOpaque`/`AfterOpaque`/`AfterTransparent`/`BeforePost`/`AfterPost`）；
  - `ShaderMode::Compute`（`[shader("compute")] csMain`、`RWByteAddressBuffer` + `binding 3` `RWTexture2D<float4>`）与 `ShaderMode::Pass`（全屏三角形 + `float4 effect(float2 uv)` + `ByteAddressBuffer` 只读缓冲 + `sceneColor`/`sceneDepth`/`linearizeDepth`）经 `PassCompiler` 编译并复用 `#line` 诊断与回滚；全屏 `effect(uv)` 使用 `ShaderMode::Pass`，自定义顶点数/实例数绘制（如 `draw(6, 100000)`）使用 `ShaderMode::Raw`，并在 `vsMain`/`fsMain` 读取命名绑定前调用 `bindMaterial(0u)`；`source(uv)` 仅在输入与输出同尺寸时对当前像素逐像素精确读取，输出到缩放 RT 时按 `uv` 采样整幅图像；
  - `GraphicsPass` 支持默认全屏 `draw(3)`、实例化 `draw(vertices, instances)`（如 10 万级 GPGPU 粒子直接消费 `ComputePass` 的 `Storage` 缓冲）、可选 `drawIndirect`、`Offscreen` 场景离屏渲染（`renderScene` + `viewIndex` 或自定义 `PassCamera` 到持久化 `RenderTarget | Sampled` 纹理供 3D 监视器采样）及基础混合/剔除/深度状态；`Offscreen` `renderScene` 不会自动排除采样其输出纹理的网格，须用相机 `lens.layers` 或视锥把监视器网格自身隔离在外，避免同一纹理边写边采的反馈环；`binding 0` 同时提供 `TextureCube cubeTextures[]` 与 `Texture2DArray arrayTextures[]` 别名声明。
- **高颜值默认氛围底座（`Atmosphere.{hpp,cpp}` / `Ibl.{hpp,cpp}` / `AtmosphereShaders.hpp` / `IblShaders.hpp`）**：
  - `Options::atmosphere` 为 `std::optional<Atmosphere>`（默认 `std::nullopt`，保持与既有渲染路径及 85 项基线测试 100% 兼容）；启用后走线性 `RGBA16F` HDR → 可选默认程序天空（`Gradient`/`RayleighMie`）或自定义 `skyShader` → 主场景（IBL + 距离/高度雾）→ `AfterTransparent`/`BeforePost` 自定义 Pass → 半分辨率起步降/升采样 Bloom 金字塔（关闭或 `intensity <= 0` 时零 Pass 开销）→ 色调映射（`AgX`/`ACESFilmic`/`Neutral`/`None`）+ 曝光 + 可选 1D（`N×1`）/3D 横向 strip（`N²×N`，如 `1024×32`）线性 LUT（非法尺寸或 sRGB 格式 fail-fast 报错）+ sRGB/gamma 编码 → `AfterPost` → `canvas`（UI 始终在色调映射后渲染，不受雾与 Bloom 影响）；四种色调映射均输出线性值，编码只做一次；`AfterPost` 采样 `sceneColor` 时，线性目标（sRGB/浮点格式）的中间纹理为 `RGBA16F`，仅 `UNORM` 目标为 `RGBA8`；未启用氛围时，只要存在 `AfterOpaque` 及之后任一插槽的 Pass，`canvas` 同样移到所有 Pass 之后单独绘制；氛围参数在录制开始时统一校验（非有限值、负的 `ibl.intensity`/`fog.sunScatter` 等返回 `ErrorCode::InvalidValue`，`ibl.intensity == 0` 合法并关闭 IBL）；
  - IBL（Cubemap → 漫反射 Irradiance → 多级粗糙度 Prefilter GGX + 首次缓存 `128×128` BRDF LUT）支持默认程序天空与自定义 `ShaderHook::Sky`，按完整脏键缓存（仅当天空模式/自定义 sky 代次/参数/分辨率或 `ibl.version` 变化时重算，由 `Stats::iblRebuilds` 报告），自动接入 `standardLighting` 与 `sampleEnvironment` / `_haniyaHookLighting`；
  - 全部 `M2-C` 内置着色器（`ibl` 4 入口、`atmosphere` 5 入口）经 `Tools/BakeShaders.cpp` 烘焙进 `BakedShaders.inc`，`player` 保持零 Slang 编译器依赖。
  - **验收测试**：`RenderGraph`（单测 + 深度描边 + 离屏监视器 + 10 万 GPGPU 粒子 + 缩放 `source(uv)`/画布次序/线性 `AfterPost` 组合 + 负例）、`Atmosphere`（基线/HDR 色调映射/Bloom/距离高度雾+画布/IBL 缓存/1D&3D LUT）与 `BakedDraw`（无 Slang 启用 `Atmosphere{}`）均在 RTX 4070 SUPER 与 Intel UHD 770 双适配器上通过真实 VVL + 同步校验（0 错误、0 警告）。

## 尚未完成（`M2-D` 起）

- `DataTexture` / `CanvasTexture` / `Shader-to-Texture`、TS 数学与几何原语（`M2-D`）、glTF 完整材质与 C++ 扩展渲染算子（`M2-E`）、轻量实时预览器与 `StylizedBay` 退出样例（`M2-F`）。
- 点光与聚光的阴影。

## 已知限制

- 非线性滤波或非 `RGBA8` 2D 纹理暂不自动生成 mipmap。
- **每帧缓冲区。** 每次绘制都会新建若干每帧缓冲区。
- **剔除覆盖面。** 剔除只用视锥，还没有遮挡剔除。
- **合批。** 每个网格一个缓冲区，所以不同网格不能合批。每个批次各发一次间接绘制，还没有合并成多重间接绘制。
- **深度目标。** 目标尺寸变化时，深度纹理立即重建。若尚有未提交的列表引用旧深度纹理，提交会失败。
- 每簇最多 31 盏点光或聚光，超出的不参与着色。
