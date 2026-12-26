# G03 / M2-A·B·C · Vulkan 渲染器、双层着色、声明式 Pass 与默认氛围契约

> **2026-12-18 说明**：`M2-A`（`da94689`）、`M2-B`（`f7ec752`..`038bdc3`）与 `M2-C` 已在 `haniya_renderer` / `haniya_material_compiler` 落地开放几何/纹理/缓冲、128 字节完整 PBR、双层 Slang 着色、升级版 `PassGraph` + 声明式 `GraphicsPass`/`ComputePass`/命名离屏 RT 与默认 HDR `RGBA16F` + `AgX` + Bloom + IBL + 雾 + 1D/3D LUT 氛围底座。`M2-G/D/E` 已于 2026-12-22 完成（见下文同名小节），`M2-H` 已于 2026-12-23 完成。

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
  - **采样器。** 按过滤与环绕方式共享四个。线性过滤的采样器使用最高 8 倍各向异性过滤（受适配器上限约束），斜视角的地面与墙面不会糊成一片。
  - **释放。** 销毁走 RHI 的延迟释放，正在绘制中的帧不受影响。
- **`Materials`。** 按名称保存编译好的材质和后处理效果，两者的名称互不冲突。
  - `create(compiler)` 编译标准材质和剔除着色器。
  - `compile(ShaderSource{name, code, params})` 编译自定义材质，`compile(EffectSource{name, code})` 编译效果。失败时都保留同名的上一个可用版本。
  - 另有 `has(name)`、`hasEffect(name)` 与 `compilations()`。
- **`Renderer`。** 把一帧录制进调用方的命令列表，由调用方决定何时提交，也可以录进交换链的列表。
  - `draw(frame, list, target, options)` 输出颜色，目标须为 8 位、16 位或 32 位浮点 RGBA 渲染目标。
  - `drawIds(frame, list, ids, options)` 输出拾取 ID，目标须为 `R32Uint`。
  - 帧必须已在缓存中 `prepare`，并在列表提交前保持有效。
  - `Options` 为 `threeD`、`canvas`、`effects`、`clear`、`ambient`，以及阴影相关的 `shadows`（默认开）、`shadowDistance`（默认 60）、`shadowSize`（默认 1024）、`shadowCascades`（默认 3）与两种偏移、`antialias`、`renderScale`，以及 `clusteredLights`（默认开，关闭后逐像素遍历全部光源，作为对照）。
  - `Stats` 包含：
    - `drawCalls`：间接绘制数；
    - `instances`：按图层过滤后送去 GPU 剔除的实例数；
    - `uploadedInstances`：本次复制进常驻场景的实例记录数；
    - `fallbacks`：回退的材质和被略过的效果；
    - `passes`：实际运行的渲染图通道；
    - `rebuiltPlans`：本次重建绘制计划的视图与级联数，沿用上一帧计划的不计。
  - **提交顺序。** 同一个渲染器录制的列表必须按录制顺序提交，因为每个列表携带的是相对上一个列表的场景改动。

## 绘制规则

1. **清屏。** 先用 `clear` 清除整个目标，深度清为 1。ID 通道清为 0。
2. **3D 通道。** 视图按 `Lens::order` 依次绘制：
   - 视口取 `Lens::viewport`，原点在左上，四舍五入到像素，与 CPU 拾取使用同一宽高比。
   - 每个视图先清除自己矩形内的颜色和深度，再绘制 `[0, canvasBegin)` 中图层匹配的条目。
   - 后一台相机的矩形盖住前一台、自己却什么也看不见时（隐藏的界面），它不清除画面，也不改变拾取结果。
   - 投影为 Vulkan 深度 0..1，+y 向上。
3. **合批。**
   - 材质随实例记录，不再需要逐次绘制切换，所以同一区段（不透明、半透明、画布）内相邻、并且网格、版本、索引区间、管线（解析后的材质着色器和双面属性）、镜像性都相同的条目，合成一次实例化绘制。
   - 不同的小网格也合成一次调用（`mergeDraws`）：索引不超过 256 KiB 的网格共用索引页，每条绘制从实例数据中查自己的顶点位置，一次多重间接绘制画完相邻的、除网格与材质参数外都相同的批次。顺序、剔除粒度与拾取不变。线、点、`Raw` 着色器与文字不参与。
   - 实例化绘制按实例顺序光栅化，所以半透明条目仍按从后到前、画布条目仍按层的顺序叠加。
   - 半透明条目（`blendedBegin` 之后）做深度测试但不写深度，按 alpha 混合。远近沿相机的视线方向计算，不是到相机的直线距离；2D 游戏用 `z` 分层时，物体在画面任何位置都不会叠错。
4. **画布。** 3D 之后绘制 `[canvasBegin, end)`：不测深度、按 alpha 混合，顺序由 `Frame` 决定（层、次序、槽位）。关闭 3D 不影响画布。不同颜色或纹理的精灵共用一个网格时只需一次绘制。
5. **ID 通道。** 只画 `pick != 0` 的条目，混合关闭，画布叠在最上面。像素值等于 `Frame::pick` 返回的 `Hit::pick`。alpha 遮罩被剔掉的像素不产生 ID。
6. **镜像。** 世界矩阵行列式为负时，正面切换为顺时针（`setFrontFace`），所以负缩放的单面物体不会被误剔。法线使用逆转置矩阵，光照与未镜像的物体一致。
7. **双面。** `doubleSided` 关闭背面剔除。背面的法线取反，所以背面同样受光。
8. **弯曲。** 带蒙皮或形变的网格在顶点着色器取出顶点后弯曲，所有通道共用同一段代码（`ShaderBend.hpp`）。GPU 数据由 `Bend.cpp` 准备，见 [Animation.md](Animation.md)。
9. **伽马。** 目标为 8 位 UNORM 时，着色器输出伽马 2.2 编码后的颜色，与 R08 一致。目标为 sRGB 或浮点格式时，输出线性颜色。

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

**颜色的含义。** 同一帧画到 8 位 UNORM 与 sRGB 目标上，看到的背景相同（`TargetColourTests.cpp`，相差不超过 1/255）：

| 颜色 | 含义 |
| --- | --- |
| `Options::clear` | 最终看到的颜色。写线性颜色的通道先把它解码：最终目标是 sRGB 时用标准 sRGB 曲线，其余用伽马 2.2，正好与最后一步编码相反 |
| `afterPost` 之前的 Pass：输出与 `clearColor` | 线性场景颜色，与目标格式无关 |
| 有氛围时 `afterPost` 的 Pass：读到的场景颜色、输出、混合与 `clearColor` | 8 位目标上看到的颜色。sRGB 目标经过一张浮点中间图，最后再解码交给硬件；浮点目标保持线性 |
| 没有氛围时 `afterPost` 的 Pass | 线性颜色，最后一步统一编码 |
| 输出到自己纹理的 Pass 的 `clearColor` | 与着色器输出含义相同：sRGB 与浮点纹理为线性颜色，UNORM 纹理为原样写入的值 |

着色后的颜色在两类目标上各用自己的曲线（第 8 条），暗部会差几级。游戏窗口（`player` 与 `haniya preview`）因此优先用 UNORM 交换链，画面与截图逐位相同；显示器只提供 sRGB 交换链时，背景与 `afterPost` 仍然一致。

**效果。** 效果是 Slang 函数，需定义 `float4 effect(float2 uv)`：

- `source(uv)` 读取当前线性图像，`uv` (0, 0) 在左上角。原坐标直接读取当前像素，偏移坐标使用双线性采样和边缘夹取；
- `texel()` 是一个像素在 uv 空间中的大小。

R08 的效果在伽马编码后的颜色上运算；这里在线性颜色上运算，适合辉光、色调映射这类基于物理量的效果。ID 通道从不应用效果。缺失的效果被略过，并报告为 `effect.<名称>`。

## 分簇光照

- **网格。** 每台相机的视图划分为 16×9×24 个簇：屏幕方向按视口等分；深度方向在近、远平面之间，透视相机取对数分层，正交相机取线性分层。
- **排序。** 上传光源时把平行光排在最前。
- **分配。** 一个计算调度为每个簇建立光源列表：把点光和聚光当作半径为 `range` 的球（聚光取外接球），与簇在视图空间中的包围盒求交，列表最多存 31 盏。超过时该簇标记为溢出，着色时改为遍历全部光源，不丢失光照。
- **着色。** 像素按视口位置和视图深度找到自己的簇，计算全部平行光，再加簇列表里的光源。
- **结果。** 距离衰减在 `range` 处正好为零，所以结果与遍历全部光源一致。
- **适用范围。** 每台相机一份簇列表，画布与 3D 共用。ID 通道和阴影通道不计算光照。

## 级联阴影

- **光源与通道。** 每一盏开启 `castShadows` 且不是全黑的平行光都投射阴影，各占图集的一行级联。条件是 `Options::shadows` 开启，并且有 3D 视图；ID 通道不画阴影。阴影通道 `shadows` 在渲染图中排在场景通道之前，场景通道把阴影图声明为采样读取。点光与聚光见下一节。
- **级联划分。** 各级联（默认三个）并排放在一张深度图集里，每个 `shadowSize` × `shadowSize`。级联按第一个 3D 视图从近平面到 `min(远平面, shadowDistance)` 划分，75% 对数、25% 均匀。
- **级联拟合。**
  - 每个级联取视锥切片的包围球，按纹素对齐，相机移动时阴影不闪烁；
  - 沿光线方向向光源延伸，把所有投射者都包括进来；
  - 投射者是不透明和遮罩条目中 `castShadows` 为真的，半透明条目不投射。
- **阴影绘制。** 与主视图走同一套 GPU 剔除和间接绘制，只写深度：不剔背面，带常量和斜率深度偏移。alpha 遮罩剔掉的纹素不投射阴影。
- **采样。** 标准光照对阴影光源做三个纹素宽的盒式 PCF，沿法线偏移 1.5 个纹素以避免阴影粉刺。调用 `standard(s)` 的自定义材质同样得到阴影。
  - 每个纹素按被盒子覆盖的面积加权，所以阴影边缘随位置连续变化，不出现阶梯；
  - 每个级联最外侧约十分之一与下一级联混合，最后一个级联则淡出到完全受光，级联接缝和 `shadowDistance` 处没有硬边。

## 点光与聚光阴影、柔和阴影（`M4-K` 第一部分）

- **用法**：点光与聚光写 `castShadows: true` 就投射阴影，盏数没有写死的上限。点光用六张图、聚光用一张，放在同一张常驻的深度图集里。
- **设置**：`render.shadows` 的 `lampResolution`（一张图最大的边长，默认 1024）、`lampAtlas`（图集边长，默认 4096）、`samples`（柔和阴影的采样数，默认 16）。
- **大小**：每盏灯按它在画面里的大小取图的边长，并留有余量，避免相机轻微移动时来回换档。放不下时全部减半再试；减到 32 像素仍放不下的灯没有阴影，`Stats::limits` 写明几盏、图集多大。
- **只画变了的**：灯与范围内的投射者都没变时沿用上一帧的图，`Stats::lampMaps` 是本帧重画的张数。带 `vertex` 钩子或骨骼姿态的物体按“每帧都在变”处理。
- **柔和阴影**：`Light.radius` 是光源的大小，默认 0（边缘清晰）。点光与聚光以米计，平行光是半角（弧度，太阳约 0.0047）。离投射者越远，边缘越宽。开启时间抗锯齿时采样图样逐帧转动，否则保持不动。
- **`vertex` 钩子**：灯的阴影通道与级联用同一套着色器，物体怎么变形，影子就怎么变。`light` 钩子里的 `l.shadow` 同样包含这些阴影。
- **代价**：没有投射阴影的灯时不建图集，也没有这个通道。

**实测**（UHD 770，1280×720，场景通道，ms）：无阴影 5.96；5 盏清晰阴影的灯 9.38；5 盏柔和阴影的灯 23.7；两个太阳 8.17，其中一个柔和 9.0。有物体移动时灯的阴影图 1.95。柔和阴影在核显上较贵，适合只给少数主要的灯。

**测试** `Shadows`（两块显卡，校验层与同步校验）：逐像素与 CPU 求交的结果对照；移动、增删、换图集之后与全新的渲染器逐像素相同；钩子移动的物体与直接移动的物体影子相同；半径越大边缘越宽；两个太阳互不影响。

尚未完成（`M4-K` 其余部分）：环境光遮蔽、屏幕空间反射、反射探针、层级深度遮挡剔除。

## 常驻场景与 GPU 剔除

- **常驻场景。** 实例数据常驻 GPU，每条 176 字节：世界矩阵、逆转置、色调、实例参数、网格顶点所在的缓冲与偏移、世界包围盒。
  - **槽位。** 每个 `(实体, 材质槽)` 占一个稳定的槽位：条目消失时归还，新条目优先复用空槽。
  - **增量复制。** 每帧只把内容变化的槽位暂存到主机可见缓冲区，相隔不超过 8 个槽位的改动合成一段，由列表里的 `copyBuffer` 写入。静止的场景、同一帧的第二遍（例如先画颜色再画 ID）都不复制任何数据。
  - **提取帧用多个处理器核心**（`M4-I`，`base::parallel`）：没有变化的实体沿用上一帧的结果；10 万个精灵都没有变化时，收集绘制内容约 2 毫秒，全部在动约 7 毫秒。结果与核心数无关。
  - **扩容。** 容量不够时换一块更大的缓冲区并整体重写，旧缓冲区交给列表释放。
  - **拾取号。** 拾取号随条目位置变化，所以不放在常驻数据里，而放在每帧的视图记录中。删掉一个实体不会让其他实例重新上传。
- **视图记录。** CPU 为每个视图、每个通道（3D、画布）生成记录 `(槽位, 拾取号, 材质, 级别误差或字形)`，并按上面的合批规则分成批次。图层过滤和 ID 通道的拾取过滤都在这一步完成。
- **绘制计划的沿用。** 记录与批次（含其 GPU 缓冲区）按视图、级联和 `renderScene` Pass 跨帧保留，氛围、自定义着色器和自定义 Pass 开启时同样适用。
  - 绘制顺序、可见性、材质绑定、槽位、图层和着色器代次都不变时直接沿用，移动物体或相机只改变像素；
  - 任何着色器重新编译都会重建，因为着色器决定哪些条目可以合批；
  - 物体移动时只复制它所在的那一块条目（每块 256 个），其余各帧共用；顺序改变时按置换搬动槽位。1.7 万个精灵、其中 3000 个在动的 2D 场景（`Tests/Benchmarks/Board`），CPU 每帧由 9.3 毫秒降到 2.6 毫秒；
  - 半透明条目的深度顺序真的改变时，全部计划重建。仅仅移动相机而顺序不变时不重建（`IncrementalFrame` 与 `RenderGraph` 有回归测试）；
  - 需要自己的半透明顺序的视图（非首个视图且半透明条目多于一个）每帧重建。
- **GPU 剔除。** 每个视图依次运行三个计算调度，之间用屏障分隔：
  1. 用世界包围盒对视锥六个平面做 p 顶点测试，再在每个 256 条记录的块内做前缀和；
  2. 单线程把块合计转换成块偏移；
  3. 按记录顺序写出可见记录，并为每个批次写一条 `VkDrawIndexedIndirectCommand`。

  可见实例的顺序与线程调度无关，所以同一帧的画面是确定的。
- **间接绘制。** 每个批次一条绘制参数，状态相同的相邻批次合成一次 `drawIndexedIndirect`（显卡没有 `multiDrawIndirect` 时逐条发出）。批次的 `firstInstance` 指向可见列表，顶点着色器用 Vulkan 实例号（`SV_VulkanInstanceID`）直接定位记录。
- **每帧缓冲区。** 材质、光源和视锥平面交给命令列表持有（`CommandList::release`），GPU 用完后释放。记录、批次、剔除暂存、可见列表和间接参数属于绘制计划，随计划保留或重建。

## 几何优化（`M3-C`）

四项优化默认全开，各有开关，关掉只为对照。它们不改变实体、`MemberRef`、人工改动与拾取：合并只发生在绘制时，每个物体仍可单独移动、换材质、改形状与删除。

| 优化 | 做什么 | 开关 |
| --- | --- | --- |
| 共享 | 内容相同的网格与贴图在内存和显存中只留一份，并合成同一批实例。游戏改其中一个时，它得到自己的一份 | `project.haniya` 的 `optimize.shareEqual` |
| 合并绘制 | 见“绘制规则”第 3 条 | `optimize.mergeDraws` |
| 级别 | 静态模型自动得到越来越粗的替身，形状误差在屏幕上小于 1 像素时才换用 | `optimize.levels`；像素数用画质设置 `levelOfDetail`，0 关闭 |
| 分簇 | 三角形超过 32768 的部件按空间切成每块至多 16384 个，各自剔除、各自选级别；整体很远时改画整个部件的粗级别 | 随级别开关；`gen.levels` 的 `clusterTriangles: 0` |

- **怎么选级别**：剔除着色器按每个实例的包围盒到镜头的距离、缩放与视角，换算出误差占多少像素。阴影用主视图的标准，影子与物体一致。
- **树叶不会消失**：精简会整片丢掉小零件，例如叶子。单片小于一个像素看不出，几千片合起来就是整棵树，所以丢掉的零件超过总面积的一成时，误差按它们的总面积算。
- **没有裂缝**：外轮廓、部件之间与簇之间的边界顶点保持原位，所以相邻的地块、簇用不同级别时仍然相接。只丢弃顶点，不移动顶点，也不新增顶点。
- **哪些网格有**：`static` 内容中不少于 128 个三角形、没有自定义 `layout` 的网格。`gen.levels(模型, { count, ratio, leastTriangles, clusterTriangles })` 自己决定，`count: 0` 永远画原样；运行时的网格写 `ctx.createMesh({ ..., levels: true })`。`load` 与 `dynamic` 内容不自动生成，需要时在生成器里写 `gen.levels`。自动生成的级别不计入内容摘要，所以开发版与发行版的内容身份一致。
- **`vertex` 钩子与 `Raw` 着色器**默认不用级别，因为少了顶点，变形结果会不同；看不出差别时在 `.shader.json` 或 `ctx.createShader` 写 `"levels": true`。
- 游戏用 `ctx.updateMesh` 改过的网格丢掉级别与簇，按原样绘制。
- **数据**：`MeshData::clusters`（部件、包围盒）与 `MeshData::levels`（部件、簇、索引范围、误差）引用同一份顶点；原来的索引不动，`hit.triangle` 与半透明的绘制顺序因此不变。代价是大网格的索引多约两份。每个簇自成一块，`M4-N` 可以按簇加载与继续细分。

**实测**（1920×1080，关闭抗锯齿，三级阴影，`haniya profile` 中位数，ms）：

| 场景 | 优化 | RTX 4070 SUPER（GPU / CPU） | UHD 770（GPU / CPU） |
| --- | --- | --- | --- |
| 4000 个物体，网格内容相同但各自创建 | 共享（合并已开） | 绘制调用 40 → 4，显存 68.6 → 40.5 MB；0.36 / 1.3 → 0.31 / 0.9 | 19.4 / 2.2 → 19.2 / 1.2 |
| 4000 个物体，4000 种网格 | 合并绘制 | 绘制调用 16000 → 40，显存不变；0.57 / 4.1 → 0.36 / 1.3 | 20.6 / 5.2 → 19.9 / 2.2 |
| 4000 个 4608 面的球 | 级别 | 3.18 → 0.39 | 71.3 → 26.4 |
| 209 万面的一整块地形 | 分簇与级别 | 显存 95 → 144 MB；0.70 → 0.31 | 39.8 → 14.8 |
| 400 个 13 万面的模型 | 分簇与级别 | 9.27 → 0.23 | 294 → 11.0 |
| `EndlessMap` | 级别 | 0.40 → 0.39 | 15.9 → 14.4 |
| `StylizedBay` | 全部 | 1.5，无变化 | 51，无变化（耗时在像素与运动向量） |

- 生成级别的耗时：209 万面约 1.5 秒（24 线程），`StylizedBay` 约 0.2 秒。预览与命令行在打开工程时算，发行版直接读取构建时算好的。
- **没有采用的做法**：给完整网格重排三角形以减少顶点重复计算与重叠绘制。实测 `StylizedBay` 的顶点变换次数少 30%，但独显没有变快，核显只快 2%，却会改变 `hit.triangle` 与半透明的绘制顺序。只有各级别与簇按此排序。Mesh Shader 式的 64–124 面小簇没有做：两块显卡上 1.6 万面一簇已得到大部分收益，更细的划分留给 `M4-N` 评估。
- **没有上限时的表示**：最粗一级的“下一级误差”是半精度的无穷大，着色器只按整数判断它；用浮点无穷大比较在 NVIDIA 上会让物体消失。
- **测试**：`Levels`（误差、边界、簇覆盖每个三角形一次、结果与线程无关、编解码、非法数据）、`Optimize`（逐项开关比较颜色与拾取：共享与合并逐像素相同，级别的差异不到 1% 的像素；移动、换材质、改形状、删除之后再比）。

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
- 点光与聚光的距离衰减默认为 (1 − d/range)²：灯处最亮，到 `range` 正好为零，便于布光。`natural: true` 时按真实的平方反比，`intensity` 是一米处的亮度，接近 `range` 时平滑归零；导入的灯光都用这一种。聚光在外角与内角之间平滑过渡。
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

`BackgroundTests`（两块显卡）：后台填充与上传、提前上传的画面与直接上传逐字节相同、排练不改变时间累积、略过与补上、提前创建材质管线、`standsIn` 的各种情况。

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
  - `ShaderMode::Hooks`：通过 `ShaderHook` 位掩码显式启用 `vertex`、`surface`、`light`、`ambient`、`sky`、`fog` 中任意组合（`sky` 与 `output` 单独使用，也没有顶点属性）；
    - `vertex(inout VertexInput v, DrawContext ctx)` 自动复用于主颜色、级联阴影与 GPU ID 拾取通道，配合 `displacementBounds` 扩张 AABB 防止误剔除且无阴影/拾取漂移；
    - `surface(inout Surface s, SurfaceContext ctx)` 与 `light(Surface s, LightSample l, LightContext ctx)` 自动继承完整 PBR 槽、级联阴影、分簇光照（`light` 不提前跳过 `nl <= 0`，便于暖冷包裹着色）并预留 `sampleEnvironment`（`M2-C` 接入预过滤 IBL）；
    - `ambient(Surface s, AmbientContext ctx) -> float3`（`M3-H`）代替引擎加上的全部环境光与反射光：返回 0 或固定颜色时，画面不受天空与 IBL 影响。`standardAmbient(s, ctx)` 是引擎原来的结果，`sampleIrradiance(dir, ctx)` 与 `sampleEnvironment(dir, roughness, ctx)` 读取漫反射与反射。自己返回的颜色需要环境遮蔽时乘 `s.occlusion`。不写这个钩子时画面逐字节不变（`OpenShading`）；
    - `Options::{skyShader,fogShader,time}` 或 `Atmosphere` 的 `sky.shader`、`fog.shader`（TS 的 `setAtmosphere({ sky: { shader: "名称" } })`，前者优先）接入场景级天空（支持纯天穹无物体 3D 视图）与雾；场景级 `fogShader` 自动跳过 2D `canvas`、非标准 `Legacy` 与 `Raw` 材质，材质自身启用 `ShaderHook::Fog` 时覆盖场景雾且支持自定义绑定；
  - `ShaderMode::Raw`：完整自定义 `vsMain` + `fsMain` 逃生舱，支持任意命名 `uniforms`（无 `float[4]` 上限，`Mat3`/`Mat4` 按行主序打包）、命名 `textures`（`sample_<name>`/`sampleLevel_<name>` + 独立采样器覆盖）、只读 SSBO `buffers`（`buffer_<name>`）与自定义顶点属性（`attr_<name>`）；ID/阴影通道走标准路径提供稳定拾取输出（需位移拾取/阴影时请使用 `ShaderHook::Vertex`）；
  - **着色器声明的纹理种类**（`M3-H`）：`textures` 与 `storageTextures` 写成名称列表时都是普通 2D 纹理；写成 `{ sky: "cube", noise: "3d", ids: "uint2d" }` 时可用 `2d`、`2dArray`、`cube`、`3d`、`uint2d`、`int2d`、`uint2dArray`、`int2dArray`、`uint3d`、`int3d`。每个纹理得到 `sample_<名称>(坐标)`、`sampleLevel_`、`sampleGrad_`、`load_<名称>(整数坐标, mip)`、`extent_<名称>(mip)`，以及原始对象 `texture_<名称>` 与 `sampler_<名称>`；整数纹理不能过滤，只有 `load_` 与 `extent_`。`storageTextures` 只用 `2d` 与 `3d` 的种类，数组与立方体在绑定处选 `layer`。需要原子操作时，可以自己声明 `[[vk::binding(3, 0)]] [[vk::image_format("r32ui")]] RWTexture2D<uint> 名称[];` 并以 `storageSlot_<名称>()` 取下标。绑定的纹理与声明不符时报错并写出应声明的种类。材质与 Pass 共用 `ShaderBindings.cpp` 生成的代码（`ShaderTexture`，两块显卡上逐一核对全部颜色格式）；样例为 `Samples/Basics/NoiseVolume`；
  - `vertex` 与 `surface` 钩子漏写 `inout` 或返回类型写错时，以前会编译通过却没有效果，现在报错并给出行号与正确写法；
  - **诊断与回滚**：编译失败保留上一版已编译管线并在 `shader.<name>` 报错中给出精确 `line <N>:<C>:` 定位；缺失/类型不匹配的 uniform、非 `Sampled` 纹理或非 `Storage` 缓冲在 `packMaterials` 阶段 fail-fast；`player` 仍仅链接 `haniya_baked_materials`（零 Slang 编译器依赖）；`GlCompat` 对新增字段明确返回 `ErrorCode::Unsupported`。
  - **验收测试**：`OpenRenderer`（`M2-A`）与 `DualLayerShader`（`DualLayerShaderTests.cpp` + `MaterialContractTests.cpp` + `ShaderDataTests.cpp`，`M2-B`）在 RTX 4070 SUPER 与 Intel UHD 770 双适配器上通过真实 VVL + 同步校验（0 错误、0 警告）。

## M2-C 声明式 Pass、RenderGraph 与默认氛围底座

- **主深度可采样与 `PassGraph`（`Engine/Renderer/PassGraph.{hpp,cpp}`）**：
  - 主深度纹理补充 `gpu::Sampled`（`DepthTarget | Sampled | CopySource`），供深度描边与自定义 Pass 直接采样（`linearizeDepth(sceneDepth(uv))`），不破坏 `Options::depthReadback`；
  - `PassGraph` 同时跟踪纹理与缓冲读写依赖（支持导入持久化 `TextureHandle`/`BufferHandle` 与命名瞬时 RT），按固定尺寸或主视口的比例 `scale`（没有引擎上限，结果不小于 1 像素）解析目标尺寸；执行显式依赖环检测（返回含环路名的 `ErrorCode::Cycle`）、同 Pass 读写冲突检测（拒绝图形 Pass 对同一 RT 同时读写，允许计算 Pass 显式声明 `BufferReadWrite` / `StorageReadWrite`；同一纹理不能在同 Pass 内既作存储图像又被采样，否则返回 `ErrorCode::Conflict`）、存活 Pass 读取无人写入的瞬时纹理时返回 `ErrorCode::MissingInput`、确定性 Kahn 拓扑排序、死 Pass 裁剪（保留写入持久化缓冲/纹理或带外部副作用的 Pass）、非重叠瞬时 RT 的 `TexturePool` 别名复用，以及自动布局转换与 `list.barrier()`。
  - 依赖推导与冲突检查的开销与声明的访问总数近似成线性，与材质纹理数量不成平方关系；
  - 持久化纹理在同一列表内先被绘制、后被采样时，图在两者之间追加一次全局内存屏障。Intel UHD 770 上只有布局转换时，材质会采到该纹理上一帧的内容；加屏障后双 GPU 一致。校验层对原写法没有报告，成因未能确认是驱动还是同步范围。临时纹理互相复用同一张图像时有同样的问题（4 个以上的效果串联时画面错误），两种渲染图都按“采样过、又画过、还要再采样”加屏障。先由 `Compute` 写入、后被材质采样的同类情形在两张显卡上都没有复现旧内容，因此不追加屏障（`computeTextureIsCurrent` 持续验证）。
- **Pass 的颜色与初值约定（`PassContractTests.cpp`）**：
  - `sceneColor` 对 Pass 是线性颜色，有氛围时的 `afterPost` 除外（见“颜色的含义”）。Pass 写入场景颜色且目标为 `UNORM` 时，同样经过中间纹理，由最后一步统一编码，结果不取决于是否恰好采样了场景；启用氛围且 `hdr: false` 时，中间纹理用 `RGBA8Srgb`，保住暗部精度；
  - Pass 采样 `sceneColor` 又写回场景时，结果落在一张新纹理上。Pass 没有给 `clearColor` 且不保证替换全部像素（`Raw`、混合、剔除、开启深度测试、着色器含 `discard`、绘制参数不是完整全屏三角形）时，引擎先把当前画面铺进新纹理，未覆盖的像素保留原场景、混合叠加在原场景上；全屏不透明 Pass 没有这次复制（`Stats::drawCalls` 可见差别）；
  - `offscreen`、`beforeShadow`、`beforeOpaque` 的 Pass 画进场景颜色时，结果是背景的一部分：引擎先清屏并画好天空，再执行这些 Pass，然后把不透明物体画在上面（测试 `BeforeSceneTests.cpp`，覆盖多重采样、时间抗锯齿与 `scene` 的各种取值）。Pass 没有盖住的地方仍是天空，`source(uv)` 读到的也是天空。这时背景由名为 `scene.background` 的步骤画，没有这类 Pass 时没有这一步，画面与以前相同。`renderScene` 且没有 `shader` 的 Pass 不写 `clearColor` 就自带天空；与主画面同一相机时默认只画不透明部分，半透明部分随后由引擎画，不会重复。叠在另一相机画面上的小窗口从自己的背景开始，不显示这些 Pass 的颜色。只想换天空时用天空着色器更合适：它还会参与环境光；
  - 场景颜色是光，不小于 0。材质输出（`unlitMain`、`fragmentMain` 与钩子材质共用的 `_haniyaShaded`）在写入前把负数变成 0，因为半透明混合、多重采样求平均和时间抗锯齿都按光来计算：去掉截断后实测，标记物体前面的半透明物体会变暗，标记的值也会被它改掉。需要传递标记、负数或其他数据时，写到自己的目标里：声明 `rgba16f` 等浮点 `targets`，用带 `output` 钩子的 `renderScene` Pass 返回 `s.emissive` 或别的字段（表面钩子写的负数原样保留），后面的 Pass 用 `load_名字` 读取；不带抗锯齿，值就是写入的值；
  - 图形 Pass 首次写入命名瞬时目标且没有给 `clearColor` 时清为透明黑，不会读到纹理池里其他目标的旧内容；计算 Pass 首次写入的瞬时目标不自动清除，须写满；
  - `renderScene` Pass 与主场景采样同样的阴影、IBL、材质纹理和缓冲，半透明按自己的相机排序。`Offscreen` 与 `BeforeShadow` 早于阴影通道，因此没有阴影；需要阴影时用 `BeforeOpaque` 或更晚的插槽。
- **声明式 `GraphicsPass` / `ComputePass` 与命名 RT（`Pipeline.hpp` / `PassCompiler.{hpp,cpp}` / `PassBinding.cpp` / `CustomPasses.{hpp,cpp}`）**：
  - `Options::pipeline`（`RenderPipelineDesc`）开放命名瞬时 `targets` 与多插槽 `passes`（`Offscreen`/`BeforeShadow`/`BeforeOpaque`/`AfterOpaque`/`AfterTransparent`/`BeforePost`/`AfterPost`）；
  - `ShaderMode::Compute`（`[shader("compute")] csMain`、`RWByteAddressBuffer` + `binding 3` `RWTexture2D<float4>`）与 `ShaderMode::Pass`（全屏三角形 + `float4 effect(float2 uv)` + `ByteAddressBuffer` 只读缓冲 + `sceneColor`/`sceneDepth`/`linearizeDepth`）经 `PassCompiler` 编译并复用 `#line` 诊断与回滚；全屏 `effect(uv)` 使用 `ShaderMode::Pass`，自定义顶点数/实例数绘制（如 `draw(6, 100000)`）使用 `ShaderMode::Raw`，并在 `vsMain`/`fsMain` 读取命名绑定前调用 `bindMaterial(0u)`，漏写时编译报错并指出是哪个阶段（`RawShaderCheck`）；`source(uv)` 仅在输入与输出同尺寸时对当前像素逐像素精确读取，输出到缩放 RT 时按 `uv` 采样整幅图像；
  - `GraphicsPass` 支持默认全屏 `draw(3)`、实例化 `draw(vertices, instances)`（如 10 万级 GPGPU 粒子直接消费 `ComputePass` 的 `Storage` 缓冲）、可选 `drawIndirect`、`Offscreen` 场景离屏渲染（`renderScene` + `viewIndex` 或自定义 `PassCamera` 到持久化 `RenderTarget | Sampled` 纹理供 3D 监视器采样）；`Offscreen` `renderScene` 不会自动排除采样其输出纹理的网格，须用相机 `lens.layers` 或视锥把监视器网格自身隔离在外，避免同一纹理边写边采的反馈环；`binding 0` 同时提供 `TextureCube cubeTextures[]` 与 `Texture2DArray arrayTextures[]` 别名声明。
- **多个输出、混合、颜色通道、深度比较与模板（`M3-H`，`render/DrawState.hpp`，测试 `DrawState`）**：
  - `pass` 与 `raw` 着色器可以声明 `outputs: { albedo: "vec4", id: "uint" }`，此时写 `Outputs effect(float2 uv)`（`raw` 为 `fsMain` 返回 `Outputs`）；没有写满的通道补 `0, 0, 0, 1`（只对 `pass`）。Pass 用同名的 `outputs` 说明每个输出去哪里：命名目标、`sceneColor`，或纹理的某一级 `mip` 与某一层 `layer`，各自有 `clearColor`、`blend` 与 `channels`。数量上限来自显卡的 `maxColorAttachments`。尺寸不一致、着色器写整数而目标是浮点等情形会报错并指明输出名；
  - 单个输出用 `outputMip`、`outputLayer` 选择级别与层，`renderScene` 也可以，因此能用 6 个相机画出立方体贴图。`mipmaps: true` 且不给像素、由 GPU 写入的纹理带全部级别，内容由 Pass 填；一次计算可以同时写同一纹理的多个级别或层；
  - `blend` 除名称外可以写 `{ color: { src, dst, op }, alpha }`；`channels: "rg"` 只写这些通道，`""` 只写深度与模板；`depthCompare` 默认 `lessEqual`；
  - `stencil` 是每像素一个 0–255 的数，每帧开始为 0。材质与 Pass 都能写和比较；有任何一处使用时，场景深度与命名 `d32f` 目标改用 `D32FloatS8`，否则不占内存。拾取、阴影、画布与运动向量不受它影响。多重采样时，透明物体之前的 Pass 对场景模板的修改不会带回采样图像；
  - Pass 用 `depthTarget` 指定深度（`sceneDepth` 或 `d32f` 目标，`attachSceneDepth` 是前者的简写），`clearDepth` 决定是否清除。`renderScene` 写 `clearDepth: false` 时接着已有深度画，这样的 Pass 不做多重采样。
- **场景级着色器的输入与 `output` 钩子（`M3-H`，测试 `SceneShader`，样例 `LanternHall`）**：
  - 天空与雾的着色器可以声明 `uniforms`、`textures`、`buffers`，值写在 `setAtmosphere` 的 `sky`、`fog` 里，写法与 Pass 相同。它们与材质合编时各在自己的命名空间，同名的参数和函数互不影响。雾的贴图可以是前面的 Pass 画出的目标；天空在所有 Pass 之前就要照亮场景，只接受纹理句柄。天空的参数或贴图换了，IBL 自动重算；内容由 GPU 写入的贴图与缓冲看不出变化，需要时递增 `ibl.version`；
  - `output` 钩子：`Outputs output(Surface s, SurfaceContext ctx)`（不声明 `outputs` 时返回 `float4`），用于带 `renderScene` 与 `shader` 的 Pass，决定每个表面留下什么，例如延迟着色需要的颜色、法线与粗糙度。它与场景中每个材质合编，材质自己的 `vertex`、`surface` 钩子照常生效；`shadedColor(s)` 是引擎正常画出的线性颜色（含雾）。`Raw` 与 `Legacy` 材质没有可以询问的表面，按标准材质处理并记入 `fallbacks`。这类 Pass 不做多重采样，不画天空，默认只画不透明部分；`queue` 可选 `all`、`opaque`、`transparent`，半透明物体也使用 Pass 自己的混合方式；
  - `setRenderPipeline({ scene: "transparent" })` 让引擎只画背景与半透明部分，不透明部分由 Pass 画：先在 `beforeOpaque` 写好 `sceneDepth`，再在 `afterOpaque` 上色。还可取 `opaque` 与 `none`；
  - 全屏与计算着色器写 `#include "haniya/scene.slang"` 后，可以用 `worldPosition(uv, depth)`、`screenPosition(world)`、`cameraPosition()`、`surfaceAt(位置, 法线, 颜色, 金属度, 粗糙度)`、`standardLighting(s)`、`standardAmbient(s)`、`lightCount(s)`、`lightAt(s, i)`、`standardLight(s, l)`、`sampleEnvironment`、`sampleIrradiance` 与 `applyFog(颜色, 位置)`，阴影、分簇光源与 IBL 都包含在内。相机默认是主相机，也可由 `camera` 或 `viewIndex` 指定；阴影从 `beforeOpaque` 起可用。钩子与 `raw` 着色器自带这些光照函数，引入该文件没有影响，因此同一份 `.slang` 可以共用。用这些函数做的延迟着色与引擎直接画出的画面逐通道相差不超过 1；
  - 与主画面同尺寸、同相机的 `renderScene` Pass 在时间抗锯齿下使用同样的抖动。
- **自定义投影、灯光图层与粗线（`M3-H`，测试 `LensLight`、`OpenRenderer`，样例 `MirrorPond`）**：
  - `Lens.projection` 是从视图空间到裁剪空间的 4×4 矩阵，按列存放，与 `Mat4.perspective` 的结果相同（x 向右、y 向上、深度 0..1），代替 `fovY`、`height` 与画面宽高比；`near`、`far` 仍说明它覆盖的距离，供分簇与阴影使用。写 `null` 恢复原来的方式。主相机与 Pass 的相机都可以用；
  - 可以做偏向一侧的视锥（大屏拼接、分块截图）、贴着镜面或水面的倾斜近平面等。拾取、剔除、天空方向、阴影级联、运动向量与 `Ray.fromCamera` 都按矩阵计算。矩阵必须是有限数且可逆，否则报错；
  - 画面不是视图空间中正放的矩形时（例如带剪切），光源不走分簇，逐盏计算，结果相同但较慢；
  - 正交相机的视线方向处处相同，高光与反射按这个方向计算；
  - `Light.layers`：灯只照与它有共同图层的物体，也只有这些物体投下它的影子。默认全部。`Surface.layers` 是当前物体的图层；`lightAt` 对照不到的灯给出 0 辐射；
  - 材质的 `lineWidth` 以像素为单位，用于线图元，最大值由显卡决定（`Adapter::maxLineWidth`）。超过时按最大值画，并写进截图结果的 `limits`（点的 `pointSize` 也一样）。
- **运动向量与参与多重采样的 Pass（`M3-H`，测试 `PassSmooth`）**：
  - 时间抗锯齿需要知道每个表面上一帧在哪里。重写或修改过的网格由引擎记住上一帧的顶点位置，不用做任何事；顶点数改变时按新网格处理；
  - `vertex` 钩子会为上一帧再运行一次，这时 `ctx.past` 为真。时间、镜头、变换、参数与网格位置都已换成上一帧的；缓冲仍是现在的内容，所以顶点来自 Compute 缓冲时，要自己留着上一步的那份，在 `ctx.past` 为真时读它；
  - `Raw` 着色器写一个 `float3 motion(uint vertex, uint instance)`，返回 `vsMain` 把顶点放到的世界位置。引擎调用两次，第二次 `instanceAt`、`vertexAt`、`makeEnvContext` 与参数给出上一帧的值。不写时只按镜头运动追踪。它不知道 `fsMain` 丢弃了哪些像素；
  - Pass 写 `multisample: true` 后画进场景的采样图像，边缘与场景中的物体一样平滑，与场景的交线也一样。画进别的目标时用自己的采样图像，因此要写 `clearColor`（深度目标写 `clearDepth`）。场景没有多重采样时没有区别。它不能读取自己正在画的画面；不写深度时可以读取 `sceneDepth`；
  - `afterPost` 的 Pass 在时间抗锯齿之后运行，这时画面已经稳定，而 `sceneDepth` 还带着当前帧的抖动，逐像素比较深度的描边会轻微闪动，应放在 `beforePost`。
- **读回（`M3-H`，`Reads.cpp`，测试 `WindowReads`、`Rhi`，样例 `WindyMeadow`）**：`Options::reads` 列出这次绘制后要复制到 CPU 的目标、纹理或缓冲，结果按相同顺序放在 `Stats::reads`，提交完成后读取并由调用者销毁。命名目标在渲染图中复制，其余在绘制结束后复制；一个读取失败只记在它自己的 `error` 中。`CommandList::copyTextureToBuffer` 支持全部格式、任意 mip、层与区域。宿主端由 `Apps/GpuReads.cpp` 统一回答脚本的问题。
- **着色器接口说明（`M3-H`，`ShaderReference.cpp`，测试 `V2Guide`）**：`haniya describe shaders` 列出着色器种类、每个钩子的写法与例子、输入的读法，以及可用的全部类型和函数。类型与函数直接摘自编译用的着色器代码，例子由测试逐个编译。`<name>.shader.json` 中不认识的字段会报错。共用代码放在 `Shaders` 的子目录中，用 `#include "lib/x.slang"` 引入；`Shaders` 目录下的文件各自是一个着色器。
- **扩展录制的 Pass（`M3-H`，`NativePasses.cpp`，测试 `NativeExtension`）**：`RenderPassDesc::native` 代替 `shader`，由 `Options::native` 录制，契约见 [Extensions.md](Extensions.md) 第 3a 节。它与其他 Pass 一样声明输入输出并参与排序，但不会因为没有人读它的结果而被省略。
- **高颜值默认氛围底座（`Atmosphere.{hpp,cpp}` / `Ibl.{hpp,cpp}` / `AtmosphereShaders.hpp` / `IblShaders.hpp`）**：
  - `Options::atmosphere` 为 `std::optional<Atmosphere>`（默认 `std::nullopt`，保持与既有渲染路径及 85 项基线测试 100% 兼容）；启用后走线性 `RGBA16F` HDR → 可选默认程序天空（`Gradient`/`RayleighMie`）或自定义 `skyShader` → 主场景（IBL + 距离/高度雾）→ `AfterTransparent`/`BeforePost` 自定义 Pass → 半分辨率起步降/升采样 Bloom 金字塔（关闭或 `intensity <= 0` 时零 Pass 开销）→ 色调映射（`AgX`/`ACESFilmic`/`Neutral`/`None`）+ 曝光 + 可选 1D（`N×1`）/3D 横向 strip（`N²×N`，如 `1024×32`）线性 LUT（非法尺寸或 sRGB 格式 fail-fast 报错）+ sRGB/gamma 编码 → `AfterPost` → `canvas`（UI 始终在色调映射后渲染，不受雾与 Bloom 影响）；四种色调映射均输出线性值，编码只做一次；`AfterPost` 采样 `sceneColor` 时，线性目标（sRGB/浮点格式）的中间纹理为 `RGBA16F`，仅 `UNORM` 目标为 `RGBA8`；未启用氛围时，只要存在 `AfterOpaque` 及之后任一插槽的 Pass，`canvas` 同样移到所有 Pass 之后单独绘制；氛围参数在录制开始时统一校验（非有限值、负的 `ibl.intensity`/`fog.sunScatter` 等返回 `ErrorCode::InvalidValue`，`ibl.intensity == 0` 合法并关闭 IBL）；
  - IBL（Cubemap → 漫反射 Irradiance → 多级粗糙度 Prefilter GGX + 首次缓存 `128×128` BRDF LUT）支持默认程序天空与自定义 `ShaderHook::Sky`，按天空真正读取的内容缓存，由 `Stats::iblRebuilds` 报告重算：内置天空取解析后的天空参数；自定义 `sky` 取着色器代次、环境光与第一盏平行光的方向和颜色×强度，忽略它读不到的 `Atmosphere::sky`。自定义 `sky` 读取 `env.time` 时 IBL 不会自动重算，需要反射跟上时递增 `ibl.version`；两者都含分辨率与 `ibl.version`，自动接入 `standardLighting` 与 `sampleEnvironment` / `_haniyaHookLighting`；环境 Cubemap 带完整 mip 链，卷积按每个样本的概率密度选 mip，小而亮的光源得到平滑高光而不是散落亮点；内置天空的太阳方向与颜色都取自场景平行光（`sunDirection`、`sunColor` 均未设置）时，太阳圆盘不进入 IBL，避免同一个太阳计两次；显式设置了任何一项，圆盘就保留在反射里；
  - 全部 `M2-C` 内置着色器（`ibl` 5 入口、`atmosphere` 5 入口）经 `Tools/BakeShaders.cpp` 烘焙进 `BakedShaders.inc`，`player` 保持零 Slang 编译器依赖。
  - **源码分工**：`Renderer.cpp`（生命周期与公开入口）→ `FrameRecorder.{hpp,cpp}`（一帧的阶段与通道次序）→ `SceneUpload.cpp`（常驻场景）、`ViewPlan.cpp`（视图与级联计划）、`FrameUpload.cpp`（帧数据、剔除、分簇）、`SceneDraw.cpp`（绘制调用）；M2-C 的图由 `PipelineGraph.{hpp,cpp}` 按插槽组装，`CustomPasses.cpp` 只含用户 Pass 节点。
  - **验收测试**：`RenderGraph`（单测 + Pass 颜色/清除/光照/排序约定 + 计划沿用 + 深度描边 + 离屏监视器 + 10 万 GPGPU 粒子 + 缩放 `source(uv)`/画布次序/线性 `AfterPost` 组合 + 负例）、`Atmosphere`（基线/HDR 色调映射/Bloom/距离高度雾+画布/IBL 缓存键/IBL 与阴影过滤的平滑度/各向异性采样/1D&3D LUT）与 `BakedDraw`（无 Slang 启用 `Atmosphere{}`）均在 RTX 4070 SUPER 与 Intel UHD 770 双适配器上通过真实 VVL + 同步校验（0 错误、0 警告），并在 GitHub CI run 50976303230 的 llvmpipe 上通过。

## M2-G / M2-D / M2-E 扩展

- **discard 只查一次**：着色器是否含 `discard` 在编译或加载时记录，不再每帧扫描 SPIR-V。
- **图元**：线与点走同一套实例化、剔除、阴影与 GPU ID 拾取；点大小取材质的 `pointSize`，线宽取 `lineWidth`，默认都是 1 像素。
- **材质扩展记录**：UV 变换、第二套 UV、ior、specular、clearcoat、sheen、anisotropy 与 iridescence 放在材质缓冲末尾，只有用到的材质才有这份记录；默认材质的数据与画面不变。
- **多层材质的光照**（`ShaderLayers.hpp`）：织物光泽用 Estevez 与 Kulla 的模型，拉丝高光用各向异性 GGX，薄膜用 Belcour 与 Barla 的模型。`surface` 钩子可以读写 `s.sheen`、`s.sheenRoughness`、`s.anisotropy`、`s.anisotropyDirection`、`s.iridescence`、`s.iridescenceIor`、`s.iridescenceThickness`，不要求材质本身设了这些字段。
- **普通材质不承担这些计算**：特化常量 `_haniyaFeatures` 决定管线里有没有扩展记录与多层光照的代码，取值来自材质用到的字段，以及着色器（含它包含的文件）是否写出这些字段的名字。UHD 770 上 `StylizedBay` 的不透明阶段：不裁剪时 19.5 → 31.8 毫秒，裁剪后 18.4 毫秒。
- **网格的切线**：有切线的网格每个顶点多 4 字节，法线贴图、拉丝方向、`bentNormal` 与钩子中的 `v.tangent`、`s.tangent` 用它；没有切线时按像素由贴图坐标的变化推算，在每个三角形内方向不变。自定义布局的网格用名为 `tangent` 的四分量属性。
- **采样**：横纵环绕可以不同，支持镜像；`RGBA16F` 与 `RGBA32F` 等浮点纹理同样生成 mip。
- **Shader-to-Texture**：`ctx.renderTexture` 在步末用 Pass 着色器绘制一次并读回为普通纹理。
- **材质槽不限**：40 个槽的模型渲染与拾取一致。
- **验收测试**：`OpenRenderer`（含 `MaterialFeatureTests.cpp`）、`V2Textures`、`V2Limits`、`V2Assets`。

## M2-H 抗锯齿、阴影设置与渲染分辨率

三种抗锯齿可以单独或同时使用，默认全部关闭；关闭时画面与之前的版本逐像素一致，也不增加任何通道。

| 方式 | 能平滑 | 不能平滑 |
| --- | --- | --- |
| `msaa`（2、4、8 倍，以适配器为准） | 几何轮廓、`alphaMode: mask` 的边缘 | 高光、着色器内的硬边、之后的 Pass 画出的描边 |
| `taa` | 以上全部，包括细线、高光与 `beforePost` 的描边 | `afterPost` 的 Pass |
| `fxaa` | 最终画面中看得见的边缘，最便宜 | 断断续续的细线 |

- **TAA** 用 16 个抖动位置累积，历史按方差裁剪。运动向量由单独的通道写出，覆盖移动的物体、实例化与 `vertex` 钩子的变形（钩子用上一帧的时间与参数再算一次）。镜头切换、`skipInterpolation`、改变尺寸或设置时丢弃历史。
- **只作用于 3D 画面**：画布与文字在平滑之后按窗口原始像素绘制，ID 通道不抖动，因此拾取不受影响。
- **`renderScale`** 改变 3D 画面的分辨率，再缩放到窗口；可以大于 1。
- **阴影**：`distance`、`cascades`、`resolution`、`bias`、`normalBias` 可调，级联并排在一张贴图里，因此 `cascades × resolution` 不能超过适配器的纹理边长。

**GPU 耗时**（`Tests/V2Display.py` 的场景：网格地面、栅栏、风吹草、粒子与描边，1920×1080，60 帧中位数，ms，用 `haniya profile` 测得）：

| 设置 | RTX 4070 SUPER | UHD 770 |
| --- | --- | --- |
| 全部关闭 | 0.37 | 11.2 |
| `fxaa` | 0.42 | 12.3 |
| `msaa: 2` / `4` / `8` | 0.43 / 0.47 / 0.58 | 12.8 / 13.7 / 17.3 |
| `taa` | 0.48 | 16.3 |
| `taa` + `msaa: 4` | 0.57 | 18.9 |
| `taa` + `renderScale: 0.5` | 0.23 | 6.0 |
| `renderScale: 2` | 1.12 | 41.9 |
| 阴影关闭 | 0.28 | 8.1 |
| 阴影 4 级 × 2048，100 米 | 0.38 | 15.8 |

**画面误差**（与 8×8 超采样参考图的均方根差，0–255）：关闭 14.2，`msaa` 2/4/8 为 11.2/5.3/3.8，`fxaa` 12.7，`taa` 7.6，`renderScale: 2` 8.1。`taa` 的数值含历史重采样带来的轻微柔化。

## 烘焙的天空、环境光与调色（`M3-D`）

- **`sky.texture`**：用一张立方体纹理作天空，`exposure` 照常生效；也可以是计算着色器写出的纹理。没有另给环境光时，环境光从它算出。
- **`ibl.irradiance` 与 `ibl.reflections`**：直接使用现成的环境光，不再每次启动计算；两者必须一起给。反射第 `m` 级对应粗糙度 `m / 4`，与实时生成的一致。
- **`lut.encoded`**：表的输入与输出是屏幕上看到的颜色，与 `afterPost` 的 Pass 一致，也是修图软件导出的调色表的含义；暗部因此有足够的精度。默认仍是线性。
- **`bentNormal(s, n)`**：`surface` 钩子中把一个切线空间的法线（`x` 沿 `u`，`y` 朝向 `v` 变小，`z` 朝外）加到表面上，实时与烘焙结果相同。
- **法线贴图的绿色通道**：按 glTF 的规定指向图片上方。2026-12-24 之前引擎把它当成向下，导入模型的凹凸上下相反。
- **现成的缩小图层**：`TextureData::mipPixels` 支持除 `R8` 外能生成 mipmap 的全部格式，以及数组、立方体与 3D 纹理。

## 着色器产物（`M3-A`、`M3-D`）

`haniya/renderer/Library.hpp`：`usesOf` 列出一组着色器绘制时可能用到的全部组合，`compileToBytes` 把一个组合编成一段字节，`joinLibraries` 合并并去重，`Materials::add` 读入。`Materials::compile` 先查库，查不到才用编译器；`attachCompiler` 给烘焙的或从库读入的材质接上编译器，传空指针则去掉。规则见 [Cook.md](Cook.md) 的“着色器预编译”。`haniya` 的全部命令也从烘焙的内置着色器启动，不再每次重新编译它们。

## 不停顿的管线与上传（`M3-E`）

驱动编译一个材质管线最多要 0.25 秒。`PipelineStore` 在其他 CPU 核心上创建管线，同样内容只建一次；上传可以在其他线程完成。默认行为不变：`draw` 缺什么就等什么，所以截图、烘焙与测试的画面总是完整的。有窗口的程序（`Apps/V2Play`）另外使用下面的接口。

- **`ready(frame, 格式, options)`**：这样的一帧所需的管线是否齐备，缺的在后台开始创建。判断方法是“排练”：用一个独立的渲染器把整帧录制到 256×256 的目标上，记下需要的管线，然后丢弃命令列表。因此新增通道时不必另写一份清单。只有着色器、通道和图像格式变化才重新排练；换数值不会。
- **换画风、雾、天空、抗锯齿时**：新管线建好之前继续使用上一套设置，通常为几帧到几十帧。`standsIn(旧, 新)` 说明能否这样做。有内容会留到以后的通道（计算、写存储贴图、按步执行）发生增减，或者正在读回画面时不能，此时等待。
- **`Options::leaveUnready`**：从未画过的材质，其物体在管线建好之前不画，数量记在 `Stats::leftOut`。以前画过的物体不会消失：换设置时等待。物体补上的第一帧，时间抗锯齿不沿用它出现之前的画面。
- **`expect(materials)`**：提前创建这些材质在现有各通道中的管线，返回一个查询是否完成的函数。
- **`GpuDevice::load` 与 `take`**：上传分两步，耗时的 `load` 可在任何线程执行，`take` 在绘制线程登记结果。`Apps/GpuLoader` 用它们把 `ctx.assets` 的内容提前送上显卡。
- **`player --times <文件>`**：把每一帧的间隔、逻辑与绘制耗时写成 JSON，用来查找停顿。

实测（RTX 4070 SUPER，60 帧，让驱动缓存失效）：

| 场景 | 之前 | 现在 |
| --- | --- | --- |
| `StylizedBay` 第 1、2 帧 | 911 ms、1255–1370 ms | 354 ms、344 ms |
| `LanternHall` 第 1 帧 | 847–873 ms | 292 ms |
| 载入并显示 200 MB 贴图与两个模型，再卸载 | 312 ms（只有上传在后台时；最初未测） | 最长一帧 26 ms（含 16.7 ms 的帧间隔） |
| 依次切换雾与天空、描边通道、MSAA、TAA，加入两种新材质 | 未测 | 最长一帧 20 ms |

`StylizedBay` 第 2 帧仍要等待，因为它在那一步加入了会留下内容的计算通道，不能用旧画面代替。开局的等待由加载画面处理，见 [Runtime.md](Runtime.md)。

## 尚未完成

- 环境光遮蔽、屏幕空间反射、反射探针与遮挡剔除（`M4-K` 其余部分）。

## 已知限制

- **TAA 不知道的运动**：没有 `motion` 函数的 `Raw` 着色器自写的顶点变换，以及没有用 `ctx.past` 区分的缓冲顶点，只按镜头运动追踪，移动时有短拖影。
- 自定义 Pass 画进场景颜色时已经合并了多重采样，边缘不受 `msaa` 影响；`afterPost` 的 Pass 在 TAA 下读到带抖动的深度，描边应放在 `beforePost`。
- `ambient` 只用于没有 IBL 的材质光照。
- ID 与阴影通道不运行 `surface` 钩子，钩子改出的透明孔洞不影响拾取与影子。
- 深度纹理不生成 mipmap。
- **每帧缓冲区。** 每次绘制都会新建若干每帧缓冲区。
- **半透明重排。** 半透明条目的深度顺序一变，全部视图与级联的计划都会重建，不透明部分也不例外。
- **离屏视图的镜头参数。** `linearizeDepth()` 与 `EnvContext` 的视口、近远平面取自主视图，离屏 Pass 的相机参数不同时不准确。
- **剔除覆盖面。** 剔除只用视锥，还没有遮挡剔除。
- **合批。** 着色器、混合、双面等管线状态不同的物体，以及大网格之间，仍各发一次间接绘制。
- **深度目标。** 目标尺寸变化时，深度纹理立即重建。若尚有未提交的列表引用旧深度纹理，提交会失败。
- 单簇超过 31 盏点光或聚光时改为遍历全部光源，画面正确但着色变慢。
