# R06 · 网格、材质、纹理、缓冲与组件（`M2-A/B` 开放契约）

> **2026-12-18 说明**：`M2-A`（`da94689`）与 `M2-B` 已在 `haniya_render` 打开灵活 `VertexLayout` + 局部动态更新、多格式/维度/用途纹理、通用 `GpuBuffer`、原地 `replace(TextureHandle/MaterialHandle)`、完整 PBR 贴图槽、管线状态、`displacementBounds` 与命名 `uniforms`/`textures`/`buffers` 绑定，保持 `HANIYA_BASE_ONLY=ON` 零第三方与零后端头依赖。

> **2026-12-22 说明（`M2-G`、`M2-E`）**：取消 8 个材质槽与网格顶点数上限，纹理尺寸与层数取自适配器；`release` 不再因仍被引用而失败；新增点与线、第二套 UV、逐贴图 UV 变换、镜像环绕与 clearcoat、specular、ior。

位于 `haniya_render`，头文件为 `Resources.hpp` 和 `Components.hpp`，只链接 [World](World.md)，属于基础构建，不含图形后端。生成网格、导入模型和脚本创建的资源都使用同一套描述和校验。约定来自 [A11](../Architecture.md#a11)。

## 描述

**网格**。`MeshData` 是带索引的图元，`topology` 为三角形（默认）、线或点，支持两条同构路径：
- 默认紧凑 SoA 路径：位置必填；法线、UV、第二套 UV（`uvs1`）、线性颜色与切线可选，给出时数量必须与位置相同；
- 开放 `VertexLayout` 路径：通过 `layout.streams`（stride）与 `layout.attributes`（命名属性如 `position`/`normal`/`uv`/`color`/`aPhase`/`aCustom0..3`、`AttributeFormat::{F32,F16,U8Norm,U16,U32}`、1–4 分量、offset/stream）配原始字节流 `vertexStreams`；`validate` 对空布局、越界、对齐与长度不匹配快速失败，`bounds()` 与 CPU/GPU 拾取准确复用；
- 索引为 32 位，数量是每个图元索引数（3、2 或 1）的倍数；子网格是一段索引范围加材质槽，槽数不限，不给子网格时全部索引使用槽 0；约定 +Y 向上、-Z 向前，逆时针为正面；
- `clusters` 与 `levels` 是大网格的空间分簇与远处用的粗级别，引用同一份顶点，见 [Renderer.md](Renderer.md) 的“几何优化”。

`validate` 的错误路径指向具体元素，例如 `mesh.indices[7]: index 9 is outside 4 vertices`、`mesh.uvs: has 3 entries for 4 positions`。另有两个工具函数：`computeNormals`（仅支持默认 SoA 网格）按面积加权生成平滑法线，退化顶点取 +Y；`bounds` 计算包围盒。

`Resources::rangeBounds(handle)` 为每个已提交网格版本缓存按索引范围计算的局部包围盒，顺序与子网格一致。没有子网格时只返回一个。未被索引引用的顶点不参与。缓存计入网格字节预算，提交替换前仍读取旧版本。替换或释放后原视图失效，旧 Frame 内的世界包围盒不变。

**纹理**。`TextureData` 支持 33 种 `PixelFormat`：8 与 16 位归一化、16 与 32 位浮点（各 1、2、4 通道）、`RG11B10F`、`RGB10A2`、8/16/32 位有符号与无符号整数、`D32F`；每种格式的通道、字节与取值类型由 `traits(format)` 给出。4 种 `TextureDimension`：`Tex2D`、`Cube`（须 6 层正方形）、`Tex2DArray`、`Tex3D`（`layers` 为深度，不能作渲染目标，可由 Compute 写入）。`mipmaps` 默认只为仅供采样的 2D `RGBA8` 生成，写 `true` 后数组、立方体、3D 与所有非整数、非打包格式也会生成；由 GPU 写入且不给像素时，写 `true` 只分配各级，内容由 Pass 填。枚举在 TS、JSON 与文件中的名称集中在 `render/Names.hpp`。用途为 `TextureUsage` 位掩码（`Sampled`、`RenderTarget`、`Storage`、`TransferSrc`、`TransferDst`），可设 `srgb`、过滤与环绕方式（重复、夹取、镜像，`wrapV` 可让纵向不同）。最大尺寸与层数取自显卡；`supportsSrgb` / `expandsR8` 统一约束仅允许不含 `Storage` 的 `RGBA8` 与 2D 非空纯采样 `R8` 开启 `srgb = true`（`RG8`、浮点/深度、非展开 `R8` 与 `RGBA8 + Storage` 均拒绝 `srgb = true`，TS 侧未显式传 `srgb` 时默认设为 `false`）；仅作 `RenderTarget`/`Storage`/`D32F` 时允许 `pixels` 为空按 GPU 分配（`D32F` 禁止传入 CPU 像素且禁止 `Storage`），空 `pixels` 时 `TextureData::bytes()` 按逻辑 GPU 大小 `width × height × layers × bytesPerTexel(format) + mipPixels.size()` 计入预算。

**通用 GPU 缓冲**。`BufferData` 携带 `size`（`> 0`）、`BufferUsage` 位掩码（`Uniform`/`Storage`/`Indirect`/`Vertex`/`Index`/`TransferSrc`/`TransferDst`）与可选初始 `data`（非空时须等于 `size`），由 `BufferHandle` 管理生命周期。

**材质**。`MaterialData` 为开放金属度–粗糙度 PBR + 双层着色绑定：
- 完整 PBR 贴图槽：`baseColor`/`baseTexture`、`normalTexture` + `normalScale`、`metallic`/`roughness`/`metallicRoughnessTexture`、`occlusionTexture` + `occlusionStrength`（0..1）、`emissive`/`emissiveTexture`；
- `uv`：按贴图槽选择 UV 套、偏移、缩放与旋转；`ior`、`specular`/`specularColor`、`clearcoat`/`clearcoatRoughness`、`sheenColor`/`sheenRoughness`（织物边缘的光泽）、`anisotropy`/`anisotropyRotation`（拉丝金属被拉长的高光）、`iridescence`/`iridescenceIor`/`iridescenceThickness`（肥皂泡、珠光一类薄膜，厚度以纳米计，一个数或 `[最薄, 最厚]`）及对应贴图，通道与 glTF 相同；`pointSize`、`lineWidth` 为点与线图元的像素大小；取默认值时不占用额外的材质数据，画面与旧版一致；
- 管线状态：兼容既有 `alpha`/`doubleSided`，并开放可选 `blend`（`Opaque`/`Mask`/`AlphaBlend`/`Additive`/`Multiply`/`Premultiplied`）、`depthTest`、可选 `depthWrite`、可选 `cull`（`Back`/`Front`/`None`）、`polygonOffset`（`factor`, `units`）、`pixels`（自定义混合、写入通道、深度比较与模板，见 [Renderer.md](Renderer.md)）以及 `cutoff`/`unlit`/`distanceField`；
- 保守位移包围盒扩张：`displacementBounds`（`Vec3`，有限且非负），提取帧与增量刷新时按局部 `±displacementBounds` 扩张 AABB，供视锥剔除与阴影拟合；
- 命名绑定：兼容既有 `shader`/`params`（`float[4]`），并开放 `uniforms`（任意数量命名 `UniformValue`，支持 `Float`/`Vec2`/`Vec3`/`Vec4`/`Int`/`IVec2`/`IVec4`/`Uint`/`UVec2`/`UVec4`/`Bool`/`Mat3`/`Mat4`，矩阵按行主序打包）、`textures`（命名 `TextureBinding`，支持独立 `filter`/`wrap` 覆盖）与 `buffers`（命名只读 SSBO `BufferHandle`）。

数值越界、非有限值、非法枚举或非 ASCII 标识符均在 `validate` 阶段快速失败。OpenGL 兼容后端（`Graphics/GlCompat.cpp`）对不支持的新格式与新字段明确返回 `ErrorCode::Unsupported`。

## 资源

`Resources` 用槽位代次句柄（`MeshHandle`、`TextureHandle`、`MaterialHandle`、`BufferHandle`）管理资源。

**事务与局部更新**。资源只能通过 `begin()` 得到的事务创建或修改：
- 事务内创建的资源可在同一事务内引用，例如材质引用刚建的纹理或缓冲；
- 提交前，其他地方查询这些资源会返回“not committed yet”；`commit()` 后全部生效；`rollback()` 或事务析构按逆序撤销全部新增、替换与脏区间；
- 支持原地替换：`replace(MeshHandle, ...)`、`replace(TextureHandle, ...)`、`replace(MaterialHandle, ...)` 保持句柄稳定并递增 `version`；
- 支持局部动态更新：`updateVertices(MeshHandle, byteOffset, bytes, stream)`、`updateIndices(MeshHandle, byteOffset, bytes)` 与 `updateBuffer(BufferHandle, byteOffset, bytes)` 记录脏区间（`offset`, `size`），越界、未提交或已释放立即报错，回滚时完全撤销。

**限额**。`Limits::bytes` 是总字节预算，来自 `limits.resourceMemoryMiB`；纹理尺寸与层数是显卡上限。超出返回 `counter.exhausted` 或 `range.invalid`，并写明设置项。

**不复制**。`mesh`、`texture` 与 `replace` 可以接收 `checked(shared_ptr<const MeshData>)` 的结果：资源库与内容图共用同一份数据，检查可以在任何线程提前做完。只有局部更新会先复制出自己的一份。

**共享**。`Limits::shareEqual`（默认开）时，新建的网格与贴图内容若与现有的相同，就共用一份数据；句柄、版本与预算仍各算各的，改动其中一个不影响其他。

**释放**。`release` 在提交时放弃一个资源：之后不能建立新引用，但仍在使用它的实体、材质与 Pass 照常绘制，`sweep()` 发现没有引用后才回收内存，GPU 副本等到在途帧完成后销毁。`stats().releasing` 是等待回收的数量。网格/缓冲的 `version` 与脏区间队列供设备缓存按需做增量上传，渲染快照见 [Frame](Frame.md)。

## 组件

`install(world)` 注册以下六个组件。灯光和镜头的朝向取自 `core.Transform`：局部 -Z 为前、+Y 为上。

- **`core.MeshInstance`**：网格句柄、每个材质槽的材质、色调（实例唯一的颜色差异）、层掩码、是否投射阴影、是否可拾取，以及 4 个每实例着色器参数。
- **`core.Canvas`**：把同实体的实例放入 2D 画布通道，带画布层和层内顺序（R08）。
- **`core.Light`**：平行光、点光或聚光；线性颜色、强度、范围、聚光的内外半角，以及照哪些图层（`layers`，默认全部）。
- **`core.Lens`**：透视、正交或自定义矩阵投影（`projection`，见 [Renderer.md](Renderer.md)）；垂直视角、正交高度、近远平面、可见层掩码、目标内的视口和绘制顺序。
- **`core.Pose`** 与 **`core.Bone`**：骨架的姿势，以及跟着关节移动的物体，见 [Animation.md](Animation.md)。

`validate(instance, resources)` 要求网格存活，且网格用到的每个材质槽都有存活材质，错误路径如 `core.MeshInstance.materials[2]`。灯光要求非负颜色和强度、点光与聚光范围大于 0、`0 <= inner <= outer < pi/2`。镜头要求 `0 < near < far`、至少看见一层，并且视口是 0–1 内的非空矩形。实例和材质参数必须有限。

## 导入

完整构建中的 `importModel(根目录, 相对路径)`（`Graphics/ModelImport`）把现有 glTF / OBJ 读取结果转成 `ModelData`：
- 恢复源单位尺寸并以包围盒中心为原点；
- 合并相同顶点；
- 把 sRGB 顶点色转为线性颜色，并给一个白色材质。

路径越出根目录或文件不存在时返回错误，不抛异常。正式的规范化导入器在阶段 4 的 C02 重写。

## 验证

运行 `ctest --test-dir build-leaf -C Release -R "^Render$" --output-on-failure`。RenderTests 覆盖：
- 各类非法网格、纹理和材质；
- 法线和包围盒；
- 事务提交、回滚与跨事务引用；
- 代次复用、使用中的纹理、字节和顶点限额；
- 组件校验，以及每步提交通知。

完整构建另有 `Street` 测试：同一个 Lua 模块生成带车道线子网格的道路，导入并三次放置 `Models/lodge.glb`，添加平行光和镜头，下一步再读回实例。在资源已经建好之后，再注入以下任一错误，世界和资源都必须恢复为空：
- 非法索引、位置长度、UV 长度、子网格越界；
- 缺失或越界的模型路径；
- 把材质当网格传入、缺少材质槽；
- 非法材质、纹理、灯光或镜头；
- 整组命令提交失败。
