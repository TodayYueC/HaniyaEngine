# G03 · 渲染器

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
- **`Materials`。** 按名称保存编译好的材质。
  - `create(compiler)` 编译标准材质。
  - `compile(ShaderSource{name, code, params})` 编译自定义材质。失败时保留同名的上一个可用版本。
  - 另有 `has(name)` 与 `compilations()`。
- **`Renderer`。** 把一帧录制进调用方的命令列表，由调用方决定何时提交，也可以录进交换链的列表。
  - `draw(frame, list, target, options)` 输出颜色，目标须为 8 位、16 位或 32 位浮点 RGBA 渲染目标。
  - `drawIds(frame, list, ids, options)` 输出拾取 ID，目标须为 `R32Uint`。
  - 帧必须已在缓存中 `prepare`，并在列表提交前保持有效。
  - `Options` 为 `threeD`、`canvas`、`clear`、`ambient`。
  - `Stats` 包含：
    - `drawCalls`：间接绘制数；
    - `instances`：按图层过滤后送去 GPU 剔除的实例数；
    - `uploadedInstances`：本次复制进常驻场景的实例记录数；
    - `fallbacks`：回退的材质。
  - **提交顺序。** 同一个渲染器录制的列表必须按录制顺序提交，因为每个列表携带的是相对上一个列表的场景改动。

## 绘制规则

1. **清屏。** 先用 `clear` 清除整个目标，深度清为 1。ID 通道清为 0。
2. **3D 通道。** 视图按 `Lens::order` 依次绘制：
   - 视口取 `Lens::viewport`，原点在左上，四舍五入到像素，与 CPU 拾取使用同一宽高比。
   - 每个视图先清除自己矩形内的颜色和深度，再绘制 `[0, canvasBegin)` 中图层匹配的条目。
   - 投影为 Vulkan 深度 0..1，+y 向上。
3. **合批。** 不透明条目中，相邻且网格、版本、索引区间、材质、镜像性都相同的一段合成一次实例化绘制。半透明条目（`blendedBegin` 之后）逐个按从后到前的顺序绘制：做深度测试但不写深度，按 alpha 混合。
4. **画布。** 3D 之后绘制 `[canvasBegin, end)`：不测深度、按 alpha 混合，顺序由 `Frame` 决定（层、次序、槽位）。关闭 3D 不影响画布。
5. **ID 通道。** 只画 `pick != 0` 的条目，混合关闭，画布叠在最上面。像素值等于 `Frame::pick` 返回的 `Hit::pick`。alpha 遮罩被剔掉的像素不产生 ID。
6. **镜像。** 世界矩阵行列式为负时，正面切换为顺时针（`setFrontFace`），所以负缩放的单面物体不会被误剔。法线使用逆转置矩阵，光照与未镜像的物体一致。
7. **双面。** `doubleSided` 关闭背面剔除。背面的法线取反，所以背面同样受光。
8. **伽马。** 目标为 8 位 UNORM 时，着色器输出伽马 2.2 编码后的颜色，与 R08 一致。目标为 sRGB 或浮点格式时，输出线性颜色。

## 常驻场景与 GPU 剔除

- **常驻场景。** 实例数据常驻 GPU，每条 176 字节：世界矩阵、逆转置、色调、实例参数、世界包围盒。
  - **槽位。** 每个 `(实体, 材质槽)` 占一个稳定的槽位：条目消失时归还，新条目优先复用空槽。
  - **增量复制。** 每帧只把内容变化的槽位暂存到主机可见缓冲区，相隔不超过 8 个槽位的改动合成一段，由列表里的 `copyBuffer` 写入。静止的场景、同一帧的第二遍（例如先画颜色再画 ID）都不复制任何数据。
  - **扩容。** 容量不够时换一块更大的缓冲区并整体重写，旧缓冲区交给列表释放。
  - **拾取号。** 拾取号随条目位置变化，所以不放在常驻数据里，而放在每帧的视图记录中。删掉一个实体不会让其他实例重新上传。
- **视图记录。** CPU 为每个视图、每个通道（3D、画布）生成记录 `(槽位, 拾取号)`，并按上面的合批规则分成批次。图层过滤和 ID 通道的拾取过滤都在这一步完成。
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
- 点光与聚光的距离衰减为 (1 − d/range)²。聚光在外角与内角之间平滑过渡。
- 环境光为 `ambient × (漫反射色 + F0)`。
- 帧中所有光源都参与计算，不再有 R08 的 4 盏上限。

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
| `culling` | 25×33 的面片网格大半超出视野，另有一个在相机后方：826 个候选，2 个批次。视野内部像素逐一与 CPU 拾取一致（2655 个命中）。边框上 GPU 覆盖的像素数与 CPU 相差不超过 12，跨越视锥边缘的面片因此没有被误剔；四个角也与 CPU 一致 |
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

## 尚未完成（G03 后续步骤）

- 渲染图，按资源用途生成更细的屏障。
- 分簇光照与级联阴影。
- 后处理与效果。
- 2D 批处理与文字。

## 已知限制

- 纹理没有 mipmap。
- **每帧缓冲区。** 每次绘制都会新建若干每帧缓冲区。
- **剔除覆盖面。** 剔除只用视锥，还没有遮挡剔除。
- **合批。** 每个网格一个缓冲区，每个批次各发一次间接绘制，还没有合并成多重间接绘制。
- **深度目标。** 目标尺寸变化时，深度纹理立即重建。若尚有未提交的列表引用旧深度纹理，提交会失败。
- 帧内光源逐像素全部遍历。
- 材质的法线贴图（`normalTexture`）还没有使用。
