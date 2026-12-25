# 素材导入契约（`Engine/Import`）

**状态**：已实现（`M2-E`、`M3-G` · 2026-12-24）· 依据 [D-008](../Decisions/D-008-AssetFormats.md) 与 [D-009](../Decisions/D-009-CapabilityFirst.md)。依赖扫描的基础见 [Assets.md](Assets.md)。

## 1. 一张导入器表

`importers::standard()` 返回 `assets::Importers`。表中每一项既能列出引用的文件（`scan`），又能解码（`Decoder::decode`），扫描与解码不会对不上。C++ 扩展用 `Importers::add` 登记自己的格式，见 [Extensions.md](Extensions.md)。

| 种类 | 格式 | 结果 |
| --- | --- | --- |
| 图片 | PNG、JPEG、BMP、TGA、GIF、HDR | `ImageAsset`。8 位为 `RGBA8`；16 位颜色与 HDR 为 `RGBA16F`；16 位数据为 `RGBA32F`，每个值都精确 |
| 图片（格式库） | WebP、OpenEXR、SVG、PSD 与 PSB、DDS、KTX、KTX2 | 同上；EXR 按文件的 16 或 32 位浮点保留。DDS、KTX 与 KTX2 中的 BC 块原样使用，其他压缩格式转换成显卡支持的格式 |
| 模型 | glTF、GLB、OBJ + MTL | `ModelAsset`：层级、按材质拆分的网格、材质、图片与包围盒 |
| 模型（格式库） | FBX（二进制与文本，6100 到 7700）、COLLADA（`.dae`） | 同上，见第 3a、3b 节 |
| 声音 | WAV、Ogg Vorbis、Opus、MP3、FLAC | `SoundAsset`：浮点样本，保留采样率与声道数；循环区间取自 WAV 的 `smpl` 或 Ogg 注释的 `LOOPSTART`、`LOOPLENGTH`、`LOOPEND`，`loop: true` 播放时生效 |
| 任意文件 | 全部 | `asset.data`：原样的字节，用 `ctx.readData` 或 `ctx.readText` 读取 |
| 字体 | TTF、OTF、TTC、OTC | `FontAsset`，`face` 选择集合中的字体 |
| 字体（格式库） | WOFF、WOFF2、BMFont（`.fnt` 文本、XML 与二进制） | 同上，见第 1d 节 |

- **内容决定格式**。扩展名属于另一种已知格式时返回 `value.invalid`，写明真实格式与应改的扩展名；没有已知扩展名的文件按内容识别。模型引用的贴图遵守同一规则。glTF 内嵌图片没有文件名，只看内容。
- **不静默丢失**。无法表示的内容记入 `Loss`（`<文件>#<位置>` 与说明），`strict` 时改为报错。损坏与截断返回 `input.corrupt`，同样带位置。
- **缺少纹理坐标的部件**（`Unmapped.cpp`，所有模型格式共用）。材质的贴图所用的那组坐标（`TEXCOORD_0` 或 `TEXCOORD_1`）在某个部件上不存在时，只有这个部件改用去掉这些贴图的同名材质（键加 `/withoutUv`、`/withoutUv1` 或 `/withoutUvs`），颜色、粗糙度等其他参数保留；共用原材质且有坐标的部件不受影响。`Loss` 写明部件、材质与贴图用途，同一材质的多个部件合成一条。使用自定义着色器的材质可能自己计算坐标，不作改动。
- **警告**。`Loss` 不只在 `describe` 中：素材每次新载入时进入 `haniya v2`、`test`、`preview` 的 `warnings`，`haniya build` 与 `pack` 的结果也有 `warnings`，取自缓存时同样给出。
- **图片大小**只受可用内存与显卡的贴图边长限制，文件与解码结果都可以超过 2 GiB（`FormatTests huge` 实测 PNG、JPEG、TGA）。PNG 的校验和不符视为损坏。
- **包里的文件**。`asset.*("@me/kit/Art/rock.glb")` 读可选包自带的文件，见 [Packages.md](Packages.md)。
- **只作原料的文件**。`asset.*(路径, { input: true })` 只供 `gen.*` 加工：没有名字，不进发行版，也不留在内存中。
- **损坏的 Ogg**（Vorbis、Opus 与 FLAC 相同）。先核对每一页的校验和、页序号与流编号，位翻转、缺页、重复页、页序错乱、断在页内的截断都返回 `input.corrupt` 并写明字节位置；校验和正确但内容非法的文件由解码器拒绝，解码中途停下时报错写明已解出的样本数，不返回变短的声音。最后一页之后附加的标签照常忽略。
- **正好断在两页之间的 Ogg**。剩下的每一页都完整，文件本身只能看出缺少结束标记，不能确定少了多少。因此照常读出，记一条损失（“没有结束标记，结尾可能缺失”），`strict` 时报错。
- **拼接与交错的 Ogg**。首尾相接的多段声音按顺序完整读成一段；各段格式不同时统一为较高的采样率与较多的声道，本来就是该格式的一段不变。同时播放的多个声音用 `asset.sound(path, { track: 1 })` 选择，不写时读第一个并报告还有几个；不是 Vorbis 或 FLAC 的流记为损失。Vorbis 由 `libvorbis` 逐包解码，文件大小与块大小没有另外的限制。
- **声道顺序**。3 到 8 声道一律按 WAV 的顺序：左、右、中置、低音、后左右（或后中）、侧左右。混成立体声时低音不参与，中置与后中两边都有。
- **预算**。单个文件解码后的总字节数不超过 `limits.resourceMemoryMiB`，报错写明当前值、需要的值与设置项。没有像素数、顶点数或节点数上限。

### 1a. 格式库

不太常用的格式由程序旁边 `formats/<名称>.dll`（Linux 为 `.so`）中的库读取，第一次用到时才加载。工具与 `player` 是同一套代码：

- 工具安装包带全部格式库。发行包只带游戏**运行时**还要读取的：构建试运行游戏时实际用到的、随包原文件需要的，以及工程用 `build.formats: ["webp"]` 点名的。静态素材已经转换好，不需要任何格式库。
- 每个库旁边的 `<名称>.txt` 是其中全部第三方代码的许可证，两者总是一起复制。
- 缺少格式库时报错，写明文件名与 `build.formats` 的写法。
- 库与主程序各有自己的运行时堆，只通过 `Engine/Import/FormatModule.hpp` 的 C 接口交换字节。

| 库 | 格式 | 大小（Windows） |
| --- | --- | --- |
| `webp` | WebP，含动画 | 0.5 MB |
| `svg` | SVG，按 `size` 栅格化 | 0.7 MB |
| `exr` | OpenEXR | 1.1 MB |
| `psd` | PSD、PSB 的合成图像 | 0.3 MB |
| `fonts` | WOFF、WOFF2、BMFont | 0.7 MB |
| `fbx` | FBX | 0.9 MB |
| `dae` | COLLADA | 0.7 MB |
| `draco` | glTF 中用 Draco 压缩的网格 | 0.5 MB |
| `textures` | DDS、KTX、KTX2，以及块压缩与解压 | 1.9 MB |

### 1b. 图片细节

- **方向**：JPEG 的 EXIF 方向在读取时转正。
- **动画**（GIF、WebP）：默认只取首帧并记一条损失；`frames: "sheet"` 把各帧从左上角起排成多行，`"array"` 放进贴图数组。`ctx.image(node).frames` 给出每帧秒数、列数与一帧的大小。
- **SVG**：`size` 是长边像素数，默认用图中写的大小。引用的图片经引擎读取，不能离开工程目录；文字不画，记为损失。
- **OpenEXR**：全部压缩方式、分块与多部分文件；`layer` 选择某一层或某一部分；有颜色空间信息时换算到引擎的线性颜色；预乘的透明度还原。
- **PSD、PSB**：1、8、16、32 位，灰度、索引、RGB、CMYK、Lab、双色调。CMYK 没有套用颜色配置文件，记为损失。
- **DDS、KTX、KTX2**：普通贴图、数组、立方体与体积，连同各级缩小图；Basis Universal（ETC1S、UASTC）转为 BC7、BC5 或 BC6H；ASTC、ETC 与 EAC 解压。桌面显卡（Windows 与 Linux 上的 NVIDIA、AMD、Intel）不支持 ASTC，因此不提供 ASTC 输出，需要压缩时写 `compress`。

### 1c. 块压缩

`asset.texture` 与 `asset.model` 的 `compress`、`gen.compress(图片)`，以及 `bake.texture`、`bake.material`、`defineSky` 的 `compress` 把图片转成显卡直接读取的块：显存降到四分之一或更低，绘制也更快。

| 值 | 用途 | 每个像素 |
| --- | --- | --- |
| `"auto"` | 颜色用 `bc7`，法线用 `bc5`，单通道用 `bc4`，不透明的 HDR 用 `bc6h`；没有合适格式时保持原样 | |
| `bc7` | 颜色与透明度，质量最好（实拍照片约 49 dB） | 1 字节 |
| `bc1` | 颜色与“有或没有”的透明度，较粗糙（约 40 dB） | 0.5 字节 |
| `bc3`、`bc4`、`bc5`、`bc6h` | 颜色加透明度、单通道、双通道、HDR | 1、0.5、1、1 字节 |

默认不压缩，因为结果有细微差别。缩小图先从原图计算，再逐级压缩。4096×4096 的颜色贴图连同缩小图压缩一次约 1.1 秒，结果进入构建缓存。`ctx.readTexture` 与 `.glb` 导出会先解压。

### 1d. 字体

- **WOFF 与 WOFF2** 解压为原来的 TrueType 或 OpenType 字体，集合字体同样用 `face` 选择。
- **BMFont** 的字符图片描成轮廓，成为一个普通字体，因此标签、画布、描边、字距与任意字号都能用：只有黑白的像素字体沿像素边缘描，边角准确；有灰度或距离场（单通道与 MSDF）的在半值处描出平滑曲线。支持多页、四通道打包与字距表。
- BMFont 图片有颜色时，字符连同颜色与外框原样保留为彩色字形，不随标签的颜色变化；没有颜色的图片，其外框不保留（标签有 `outline`），记为损失。彩色字体见 [Text.md](Text.md)。

## 2. glTF 与 GLB

- 支持外部文件、data URI 与 GLB 内嵌缓冲区；全部分量类型、归一化与稀疏访问器；七种图元模式（条带、扇形和环展开为列表）；两套 UV；`KHR_texture_transform`；镜像环绕，横纵可以不同；`EXT_mesh_gpu_instancing`（展开为节点）。
- 材质：全部 PBR 贴图槽、`KHR_materials_unlit`、`emissive_strength`、`ior`、`specular`、`clearcoat`、`sheen`、`anisotropy`、`iridescence`，以及旧文件常用的 `pbrSpecularGlossiness`（换算后画面与金属度写法一致）。
- **压缩**：`KHR_draco_mesh_compression`（格式库 `draco`）、`EXT_meshopt_compression` 与 `KHR_meshopt_compression`、`KHR_mesh_quantization`；贴图 `KHR_texture_basisu`、`EXT_texture_webp`、`MSFT_texture_dds` 优先于给其他程序准备的 PNG、JPEG。
- **切线**：文件自带的保留；拉丝材质的网格没有切线时，导入时按贴图坐标算出。
- 材质中每张图片可以各自是任一图片格式。
- **UV**：文件可以有任意多套，每个材质读取其中任意两套；同一材质用到第三套时略过那张贴图并报告。
- **过滤**：放大清晰、缩小平滑的贴图对应 `filter: "crisp"`。
- **灯光与相机**见第 3c 节。
- **骨骼、蒙皮、形变与动作**：全部导入，见 [Animation.md](Animation.md)。
- 其他可选扩展报告后略过；必需但不支持的扩展直接报错。

- **写出**：`importers::writeGlb` 把任一 `ModelAsset` 写成标准 `.glb`，引擎独有的数据放在 `extras.haniya`，再次导入时恢复；其他软件看不到的部分逐条列出。用法见 [Editing.md](Editing.md)。

## 3. OBJ 与 MTL

- 多边形经 `earcut` 三角化，凹多边形正确；支持负索引、续行、平滑组、顶点色、`l` 与 `p` 图元。每个对象或组按材质与图元类型拆成网格。
- 错误精确到行，例如 `Models/a.obj#line 4`。
- 顶点、UV、法线、顶点色、面与平滑法线都计入导入预算，读到超出的那一行就停止。索引为 32 位无符号，单个文件最多 4,294,967,294 个顶点、UV、法线或三角形角。
- MTL 支持 `Kd`、`Ks`、`Ke`、`Ns`、`Ni`、`d`/`Tr`、`illum` 与 PBR 扩展 `Pr`、`Pm`、`Pc`、`Pcr`、`norm` 及对应贴图，另有 `Ps`（织物光泽）、`aniso` 与 `anisor`（拉丝强度与方向，一整圈为 1）；颜色按 sRGB 解释。多张贴图合成一张时大小与位数可以不同。
- `bump` 与 `map_bump` 为灰度时按高度转成法线贴图（`-bm` 是强度，白色比黑色高出图片宽度的 `强度 / 200`）；彩色的按法线贴图使用。
- 解析器自写。曾评估 `tinyobjloader`：它会丢掉线与点的材质，对错误索引只给文字警告，无法满足逐行报错。

## 3a. FBX

- 由 `ufbx` 读取。网格、层级、实例、NURBS（按文件要求的细分转成网格）、线、顶点色、两套 UV、分材质的面；几何体与轴心的偏移保留在正确位置。
- **单位与方向**：一律换算成米、+Y 朝上，根节点不带 0.01 或 100 之类的缩放，也不带 90 度的旋转。
- **材质**：3ds Max（标准、物理、Arnold）、Maya（Lambert、Phong、Stingray、Arnold）、Blender 与其他常见材质换算到引擎的 PBR 参数。金属度、粗糙度、光泽度与透明度各自的贴图合成引擎需要的一张；文件内嵌的贴图直接使用。
- **LOD 组**只取最精细的一级；引擎自己生成 LOD。
- **骨骼、蒙皮、形变与动作**：全部导入，见 [Animation.md](Animation.md)。隐藏的物体与顶点缓存略过并报告。

## 3b. COLLADA

- 自写读取器，XML 用 `pugixml`。1.4 与 1.5；三角形、凹多边形、条带、扇形与线；矩阵、平移、旋转、缩放、`lookat`、`skew`；共享节点；UTF-8 与 UTF-16；一些旧导出器写成 `0,01` 的小数。
- 材质：四种经典着色、透明度的全部写法、采样方式，以及 3ds Max、Maya、FCollada 扩展中的双面与凹凸贴图。
- **骨骼、蒙皮、形变与动作**：全部导入，见 [Animation.md](Animation.md)。
- 多边形的洞会被填上并报告。引用其他 `.dae` 文件时报错。
- 错误精确到行，例如 `Art/a.dae#line 10`。

## 3c. 贴图、灯光与相机

- **贴图的位置**（FBX、COLLADA）：文件里常写着另一台电脑的路径，因此依次查找原路径、模型旁边的同名文件、`textures/`、`Textures/` 与上一级的 `textures/`，都没有时报错并列出找过的位置。
- **缺少贴图**：默认报错；全部模型格式都可以用 `missing: "skip"` 改为略过并报告，此时用材质自己的数值。
- **灯光与相机**默认略过并报告；`lights: true`、`cameras: true` 把它们变成 `spawnModel` 实体上的 `Light` 与 `Lens`。点光与聚光按真实的平方反比衰减（`natural`）。
- **亮度单位**：glTF 用坎德拉与勒克斯，除以 π 得到引擎的 `intensity`；Blender 的 FBX 按瓦特换算；其他 FBX 与 COLLADA 的 1 就是 1。Blender 导出 glTF 时默认把每瓦写成 683，引擎不猜测，只在灯光异常亮时提示写 `lightScale: 1 / 683`。

## 4. 从 TypeScript 使用

```ts
const wall = asset.texture("Art/wall", { wrap: "mirror" });  // wall.png 或 wall.jpg，代码相同
const hut = asset.model("Models/hut.obj", { origin: "bottom" });
const song = asset.sound("Music/town.ogg");
asset.font("Fonts/noto.ttc", { key: "body", face: 1 });

// 系统中
const placed = ctx.spawnModel(hut, { position: [2, 0, 0] });  // placed.root、placed.nodes、placed.named
ctx.createMaterial({ baseTexture: ctx.texture(wall) });
ctx.playSound(song, { loop: true, bus: "music" });
```

- 素材是内容图节点，随模块加载；同一路径加同一选项得到同一节点。文件内容进入构建键，热重载只重新导入改过的素材。
- 路径可以省略扩展名，引擎在表中查找唯一存在的文件；找到多个时报错。
- `ctx.model(node)` 给出节点、网格、材质、贴图与包围盒；`ctx.spawnModel` 按层级生成实体。带剪切的节点拆成两层实体，画面不变。
- `describe` 的 `assetFormats` 列出当前程序实际支持的格式，每个素材的 `losses` 列出丢失的内容。

## 5. 打包

`haniya pack` 输出发行内容并加上玩家程序（[Package.md](Package.md)）。静态导入的文件只以转换后的结果进包，`load` 与 `dynamic` 读取的原文件照原样进包，都不要求位于 `assetsDir`；代码在运行中才需要的其他文件写进 `build.include`。

## 6. 验证

- `SoundFormats`：Ogg 的声道、页、损坏、小块、多条音轨与格式不同的拼接；`SoundFormatTests <fixtures> huge` 另测 2.68 GB 的文件。
- `Formats`：图片、声音与字体的每种格式各有正常、截断与扩展名不符用例；16 位逐值精确；8192×8192 JPEG 与预算报错；3 到 8 声道的 Ogg 逐个声道核对位置与混音方向；Ogg 逐页缺失、重复、对调，两段相接与两流交错，带 200 KB 封面注释；Ogg 注释区的长度与数量改坏 8 种，另有 500 个随机损坏的文件，各测原样与校验和改对两种。
  - 第三个参数指定随机损坏的数量，用于 AddressSanitizer：`FormatTests Tests/Fixtures Samples 6000`。
- `ModuleFormats`：格式库读取的每种图片，用 Blender、Photoshop、GIMP、Pillow、KTX-Software 等工具导出的真实文件核对像素值；各种截断、损坏、扩展名不符；各压缩格式的误差。来源与许可见 `Tests/Fixtures/Formats/README.md`。
- `FontFormats`：WOFF、WOFF2 与原字体逐表相同；BMFont 三种写法得到同一个字体，轮廓面积与像素数一致。
- `ModelFiles`：3ds Max、Blender 与 Lightwave 导出的真实 FBX 与 COLLADA 核对位置、朝向、层级、材质、贴图像素、灯光与相机；与同一场景的 OBJ 比较；各种几何写法、截断、随机损坏与错误的行号。
- `GltfExtensions`：Draco 与 Meshopt 解出的网格与未压缩的一致；三种贴图扩展；同一 Blender 场景的灯光与相机在 GLB 与 FBX 中相同；多套 UV、过滤、光泽度与缺少贴图。
- `V2Models`：同一场景分别存成 FBX 与 GLB，画面一致；改一张贴图只重新导入用到它的模型；发行版逐字节相同，不带原文件与格式库。
- `V2Formats`：同一工程在真实渲染器中显示、改一张图只重新导入它、构建后画面逐字节相同、打包后在干净目录运行，缺少格式库时报错写明办法。
- `ShaderTexture`：每种块压缩格式在显卡上取到手写数据块中的值。
- `ModelFormats`：完整材质、稀疏访问器、七种图元、镜像实例、损失与 `strict`、OBJ/MTL、逐行错误与预算；257 MiB、2,250 万顶点、70,000 节点的 GLB。
- `V2Assets`：在真实渲染器中显示全部图片格式、8K 贴图、OBJ 与集合字体；同一模型由脚本生成与由 `.glb` 导入，包围盒一致，画面逐像素相差不超过 1/255；省略扩展名换格式；错误指向脚本。

已知缺口登记在 [D-009](../Decisions/D-009-CapabilityFirst.md) 第 3 节。
