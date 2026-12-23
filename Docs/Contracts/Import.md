# 素材导入契约（`Engine/Import`）

**状态**：已实现（`M2-E` · 2026-12-22）· 依据 [D-008](../Decisions/D-008-AssetFormats.md) 与 [D-009](../Decisions/D-009-CapabilityFirst.md)。依赖扫描的基础见 [Assets.md](Assets.md)。

## 1. 一张导入器表

`importers::standard()` 返回 `assets::Importers`。表中每一项既能列出引用的文件（`scan`），又能解码（`Decoder::decode`），扫描与解码不会对不上。C++ 扩展用 `Importers::add` 登记自己的格式，见 [Extensions.md](Extensions.md)。

| 种类 | 格式 | 结果 |
| --- | --- | --- |
| 图片 | PNG、JPEG、BMP、TGA、GIF 首帧、HDR | `ImageAsset`。8 位为 `RGBA8`；16 位颜色与 HDR 为 `RGBA16F`；16 位数据为 `RGBA32F`，每个值都精确 |
| 模型 | glTF、GLB、OBJ + MTL | `ModelAsset`：层级、按材质拆分的网格、材质、图片与包围盒 |
| 声音 | WAV、Ogg Vorbis、MP3、FLAC | `SoundAsset`：浮点样本，保留采样率与声道数 |
| 字体 | TTF、OTF、TTC、OTC | `FontAsset`，`face` 选择集合中的字体 |

- **内容决定格式**。扩展名属于另一种已知格式时返回 `value.invalid`，写明真实格式与应改的扩展名；没有已知扩展名的文件按内容识别。模型引用的贴图遵守同一规则。glTF 内嵌图片没有文件名，只看内容。
- **不静默丢失**。无法表示的内容记入 `Loss`（`<文件>#<位置>` 与说明），`strict` 时改为报错。损坏与截断返回 `input.corrupt`，同样带位置。
- **损坏的 Ogg**（Vorbis 与 FLAC 相同）。先核对每一页的校验和、页序号与流编号，位翻转、缺页、重复页、页序错乱、断在页内的截断都返回 `input.corrupt` 并写明字节位置；校验和正确但内容非法的文件由解码器拒绝，解码中途停下时报错写明已解出的样本数，不返回变短的声音。最后一页之后附加的标签照常忽略。
- **正好断在两页之间的 Ogg**。剩下的每一页都完整，文件本身只能看出缺少结束标记，不能确定少了多少。因此照常读出，记一条损失（“没有结束标记，结尾可能缺失”），`strict` 时报错。
- **拼接与交错的 Ogg**。首尾相接的多段声音按顺序完整读成一段；各段的声道数或采样率不同时返回 `unsupported`，写明两段的格式。同时播放的多个流只读第一个声音，其余记为损失。
- **声道顺序**。3 到 8 声道一律按 WAV 的顺序：左、右、中置、低音、后左右（或后中）、侧左右。混成立体声时低音不参与，中置与后中两边都有。
- **预算**。单个文件解码后的总字节数不超过 `limits.resourceMemoryMiB`，报错写明当前值、需要的值与设置项。没有像素数、顶点数或节点数上限。

## 2. glTF 与 GLB

- 支持外部文件、data URI 与 GLB 内嵌缓冲区；全部分量类型、归一化与稀疏访问器；七种图元模式（条带、扇形和环展开为列表）；两套 UV；`KHR_texture_transform`；镜像环绕，横纵可以不同；`EXT_mesh_gpu_instancing`（展开为节点）。
- 材质：全部 PBR 贴图槽、`KHR_materials_unlit`、`emissive_strength`、`ior`、`specular`、`clearcoat`，以及 `KHR_mesh_quantization`。
- 蒙皮、动画与形变按静态导入并报告（`M4-C`）；相机、灯光与其他可选扩展报告后略过（引擎自己写出的 `.glb` 除外）；必需但不支持的扩展直接报错。

- **写出**：`importers::writeGlb` 把任一 `ModelAsset` 写成标准 `.glb`，引擎独有的数据放在 `extras.haniya`，再次导入时恢复；其他软件看不到的部分逐条列出。用法见 [Editing.md](Editing.md)。

## 3. OBJ 与 MTL

- 多边形经 `earcut` 三角化，凹多边形正确；支持负索引、续行、平滑组、顶点色、`l` 与 `p` 图元。每个对象或组按材质与图元类型拆成网格。
- 错误精确到行，例如 `Models/a.obj#line 4`。
- 顶点、UV、法线、顶点色、面与平滑法线都计入导入预算，读到超出的那一行就停止。索引为 32 位无符号，单个文件最多 4,294,967,294 个顶点、UV、法线或三角形角。
- MTL 支持 `Kd`、`Ks`、`Ke`、`Ns`、`Ni`、`d`/`Tr`、`illum` 与 PBR 扩展 `Pr`、`Pm`、`Pc`、`Pcr`、`norm` 及对应贴图；颜色按 sRGB 解释。灰度高度贴图不转换为法线，记为损失。
- 解析器自写。曾评估 `tinyobjloader`：它会丢掉线与点的材质，对错误索引只给文字警告，无法满足逐行报错。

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

`Tools/PackV2.py` 用 `haniya build --out` 生成发行内容（[Cook.md](Cook.md)）。静态导入的文件只以转换后的结果进包，`load` 与 `dynamic` 读取的原文件照原样进包，都不要求位于 `assetsDir`；代码在运行中才需要的其他文件写进 `build.include`。脚本或场景中有中日韩文字时自动带上 8.3 MB 的 Noto Sans SC，用 `--cjk-font always|never` 改变。

## 6. 验证

- `Formats`：图片、声音与字体的每种格式各有正常、截断与扩展名不符用例；16 位逐值精确；8192×8192 JPEG 与预算报错；3 到 8 声道的 Ogg 逐个声道核对位置与混音方向；Ogg 逐页缺失、重复、对调，两段相接与两流交错，带 200 KB 封面注释；Ogg 注释区的长度与数量改坏 8 种，另有 500 个随机损坏的文件，各测原样与校验和改对两种。
  - 第三个参数指定随机损坏的数量，用于 AddressSanitizer：`FormatTests Tests/Fixtures Samples 6000`。
- `ModelFormats`：完整材质、稀疏访问器、七种图元、镜像实例、损失与 `strict`、OBJ/MTL、逐行错误与预算；257 MiB、2,250 万顶点、70,000 节点的 GLB。
- `V2Assets`：在真实渲染器中显示全部图片格式、8K 贴图、OBJ 与集合字体；同一模型由脚本生成与由 `.glb` 导入，包围盒一致，画面逐像素相差不超过 1/255；省略扩展名换格式；错误指向脚本。

已知缺口登记在 [D-009](../Decisions/D-009-CapabilityFirst.md) 第 3 节。
