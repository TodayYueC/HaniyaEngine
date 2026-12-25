# D-008 · 主流资产格式支持

**状态**：已批准生效 · 2026-12-22 · 由维护者确认。修订 [D-006](D-006-OpenCoreAndTypeScript.md) 中“FBX/USD 属于 Post-1.0”的安排，其余决定不变。

## 1. 决定

1. **制作代表项目（`M6-A`）之前必须支持游戏引擎常用的图片、模型、音频、视频与字体格式。** 范围以 Godot 官方文档列出的格式为基准。第 3 节列为“必须”的格式全部在 `M4` 结束前通过验收，否则不得开始 `M6-A`；`M6-E` 发布前在 Windows 与 Linux 上复验。
2. **不直接支持 `.blend`。** Blender 用户导出 glTF / GLB 使用。
3. **导入支持多种格式，引擎内部只有一套数据。** 所有来源统一转换为 `ImageAsset`、`ModelAsset`、`SoundAsset` 等内部数据。渲染、玩法、编辑器和 AI 接口不区分来源格式，换格式不需要改代码。
4. **源格式解码器属于开发与构建端。** 构建期转换为少数运行时格式，发行 `player` 默认不携带 FBX、DAE、EXR、SVG 等源格式解码器。需要在运行时加载玩家文件（如模组、自定义图片）的游戏，可在工程中按格式启用。`M3` 构建管线完成前，`player` 可以暂时直接解码，但要记录体积影响。

## 2. 现状（2026-12-22，`M2-E` 完成后）

| 类型 | v2 已实现 | 仍缺 |
| --- | --- | --- |
| 图片 | PNG、JPEG、BMP、TGA、GIF、HDR、WebP、EXR、DDS、KTX、KTX2、SVG、PSD；GIF 与 WebP 动画；16 位与 HDR 保持浮点精度（`M3-G`） | 无 |
| 模型 | glTF、GLB、OBJ + MTL，静态网格、层级与材质 | FBX、DAE；骨骼与动画按静态导入并报告损失 |
| 音频 | WAV、Ogg Vorbis、Opus、MP3、FLAC；长音乐用 `@haniya/audio-streaming` 边播边解码（`M4-E`） | 无 |
| 视频 | 无 | `M4-G` |
| 字体 | TTF、TTC、OTF、OTC、WOFF、WOFF2、BMFont，可选集合中的某一个字体（`M3-G`） | 无 |

- 依赖扫描与解码共用 `assets::Importers` 一张表，C++ 扩展可以登记自己的格式，`describe` 的 `assetFormats` 列出实际支持的格式。
- 每种格式都有正常、截断与扩展名不符三类用例（`Formats`、`ModelFormats`、`V2Assets`）。扩展名与内容不符时报错并指出实际格式。
- TS 可以省略扩展名：`asset.texture("Art/wall")` 会找到唯一的 `wall.*`，换格式不需要改代码；同名多个格式并存时要求写明扩展名。
- 第 6 节的五项证据尚缺两类：除 `Samples/Models` 与音频样本外，格式测试的文件由测试程序生成，还不是常见工具导出的文件；“重新导入”只在开发期热重载中验证。两项随 `M3-G` 的构建期转换补齐。

## 3. 格式清单与完成时间

“必须”表示 `M6-A` 开工门禁。

| 类型 | 格式 | Godot | 要求 | 任务 |
| --- | --- | :---: | :---: | :---: |
| 图片 | PNG、JPEG、BMP、TGA、HDR | 有 | 必须 | `M2-E` 已实现 |
| 图片 | WebP、EXR、DDS、KTX / KTX2、SVG（导入时栅格化） | 有 | 必须 | `M3-G` 已实现 |
| 图片 | GIF 首帧 | 无 | 必须（v1 已有，不倒退） | `M2-E` 已实现 |
| 图片 | GIF、WebP 动画帧，PSD（合成后的图像） | 无 | 必须 | `M3-G` 已实现 |
| 模型 | glTF、GLB、OBJ + MTL | 有 | 必须 | `M2-E` 已实现 |
| 模型 | FBX、DAE：静态网格、层级、材质 | 有 | 必须 | `M3-G` 已实现 |
| 模型 | glTF / GLB、FBX、DAE：骨骼、蒙皮与动画 | 有 | 必须 | `M4-C` ✅ |
| 音频 | WAV、Ogg Vorbis、MP3 | 有 | 必须 | `M2-E` 已实现 |
| 音频 | FLAC | 无 | 必须（v1 已有，不倒退） | `M2-E` 已实现 |
| 音频 | 以上压缩格式的长音乐流式播放 | 有 | 必须 | `M4-E` 已实现 |
| 音频 | Opus | 无 | 必须 | `M4-E` 已实现 |
| 视频 | Ogg Theora（`.ogv`，可带 Vorbis 音轨） | 有 | 必须 | `M4-G` |
| 视频 | WebM（VP9、AV1，可带 Opus / Vorbis 音轨）：包内解码 | 无 | 必须 | `M4-G` |
| 视频 | MP4、MOV（H.264、H.265、AAC）：调用系统解码器直接播放 | 无 | 必须 | `M4-G` |
| 字体 | TTF、TTC、OTF、OTC | 有 | 必须 | `M2-E` 已实现 |
| 字体 | WOFF、WOFF2、BMFont（`.fnt`） | 有 | 必须 | `M3-G` 已实现 |
| 模型 | `.blend` | 有 | 不做 | — |
| 其他 | USD、Alembic | 无 | `v1.0` 之后按需评估 | — |

Godot 一栏依据其官方文档（2026-12-22 查阅）：[图片](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_images.html)、[3D](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_3d_scenes/available_formats.html)、[音频](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_audio_samples.html)、[视频](https://docs.godotengine.org/en/stable/tutorials/animation/playing_videos.html)、[字体](https://docs.godotengine.org/en/stable/tutorials/ui/gui_using_fonts.html)。

**关于视频。** H.264 / H.265 涉及软件专利，所以引擎不自带这两种解码器，改为调用系统已有的：Windows 使用 Media Foundation，Linux 动态加载系统安装的 FFmpeg 或 GStreamer。系统缺少对应解码器时报告具体缺哪一种。Ogg Theora 与 WebM 由视频包自带的免授权解码器播放，在所有平台表现一致，也是跨平台发行的推荐格式。构建工具可调用本机 FFmpeg 把 MP4 转为 WebM，这一步是可选的。优先使用硬件解码，软件解码作为后备。

## 4. 导入框架

- **一张注册表。** 依赖扫描与解码共用同一份导入器注册信息，新增格式只需登记一个导入器，`Packages/` 可选包也能登记自己的格式。
- **按内容识别。** 用文件内容确认格式，扩展名与内容不符时报错并指出实际格式。
- **不静默丢失。** 源文件中无法表示的内容记入 `Loss`，`strict` 模式下拒绝。损坏、截断和超限文件返回带文件与字段的错误。
- **保留精度。** HDR、EXR 和 16 位图片写入浮点纹理，不降为 8 位。DDS、KTX2 自带的压缩数据与 mip 直接保留，设备不支持时给出明确错误或在构建期转换。
- **坐标与单位统一。** 每种模型格式的轴向、单位、镜像与绕序都转换到引擎约定（右手系、`+Y` 向上、`-Z` 向前、米），并写入 `ModelFacts`。
- **AI 可查询。** `describe` 列出当前二进制实际支持的格式，不由文档手工维护。

## 5. 候选开源库

实际接入时须按 [AGENTS.md](../../AGENTS.md) 固定版本与 SHA-256、复核许可、登记 [ThirdParty.md](../../ThirdParty.md)，并比较体积和安全更新记录。下表只是起点，有更好的选择可以替换。

| 用途 | 候选 | 许可 |
| --- | --- | --- |
| PNG、BMP、TGA、GIF | Wuffs | Apache-2.0 / MIT |
| JPEG | `stb_image`（已在依赖中），超过 2 GiB 时用 Wuffs | MIT / 公有领域 |
| HDR | 自写 | — |
| MP3、FLAC、Ogg Vorbis | `dr_mp3`、`dr_flac`、`libvorbis`（`stb_vorbis` 只剩 v1 使用） | MIT / 公有领域 / BSD-3-Clause |
| FBX | `ufbx`（Godot 同款，单文件，不需要 Autodesk SDK） | MIT / 公有领域 |
| DAE | 比较自写精简读取与 Assimp 单格式构建后决定 | 待定 |
| WebP | `libwebp` | BSD-3-Clause |
| EXR | `tinyexr` | BSD-3-Clause |
| KTX / KTX2 | KTX-Software、Basis Universal | Apache-2.0 为主，逐文件复核 |
| SVG | ThorVG（Godot 同款） | MIT |
| WOFF2 | Brotli（供 FreeType 使用） | MIT |
| Ogg Theora | `libogg`、`libtheora` | BSD |
| WebM：容器、VP9、AV1 | `libwebm`、`libvpx`、`dav1d` | BSD |
| Opus | `libopus` | BSD，接入时复核 |
| PSD（合成后的图像） | `stb_image`（已在依赖中） | MIT / 公有领域 |

## 6. 每种格式的验收

1. **五项证据**：读入、预览或播放、重新导入、构建、在干净目录的 `player` 中运行。缺少任何一项都不能写成“已支持”。
2. **等价对照**：同一内容存成不同格式后导入，结果在合理误差内一致，误差来自有损压缩时写明依据。
3. **真实来源**：除脚本生成的样本外，至少使用一份由常见工具实际导出的文件，并确认许可允许入库。FBX 至少覆盖 Blender 与 Maya 或 3ds Max 其中之一。
4. **异常用例**：损坏、截断、尺寸过大、扩展名不符、缺少外部贴图，不崩溃、不静默回退。
5. **发行检查**：`M3-G` 起，发行包不含工程未启用的导入解码器，许可证自动收集完整。
