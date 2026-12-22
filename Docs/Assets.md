# 资产支持范围与生产流程

> **2026-12-17 说明（[D-006](Decisions/D-006-OpenCoreAndTypeScript.md)）**：C02 `contentc` 与 `Engine/Import`、`Engine/Content` 为保留底座；下方旧 v1（`0.1 开发预览`）表**已冻结**。按“**程序化即普通模型**”原则，v2 导入的 `.glb` 与 TS 生成器产物在 `M2`/`M3` 实体化为完全同构的资产，共享同一套光影与风格化着色，并支持在 `M3-D` 将静态生成资产导出为标准 `.glb`。

> **2026-12-22 说明（[D-008](Decisions/D-008-AssetFormats.md)）**：主流图片、模型、音频、视频与字体格式须在 `M6` 代表项目开工前全部支持，格式清单与完成时间以 D-008 为准。本文只描述当前实现和生产流程。

## 阶段 4 · 无设备规范化导入

在开启 Tools 的非基础构建中执行以下命令。工具只读源目录，每次输出一个 JSON 文档，出错时返回非零退出码和结构化的 code、path、message。

```powershell
build-c4/Release/contentc.exe Samples Models/fox.glb scale=2 origin=bottom
build-c4/Release/contentc.exe Samples Art/pip.png usage=color strict=true
build-c4/Release/contentc.exe Samples Sounds/spark.wav
```

命令自动读取相邻的 `.meta`，参数优先于同名设置。scale 为正数，origin 为 source、center 或 bottom，usage 为 color、normal 或 data。strict=true 拒绝有损归一化。C++ 调用者通过 [importFile](../Engine/Import/include/haniya/import/Import.hpp) 传入已解析的设置。导入器与生成器都向 [content::Output](../Engine/Content/include/haniya/content/Content.hpp) 提交，Collector 检查重复键、层级、几何、纹理绑定与音频范围。upload 仅填充调用者的资源事务，节点层级仍由内容模型保存。

- PNG 以顶行优先 RGBA8 保存，颜色纹理按 sRGB 解释，法线和数据使用线性值。记录源通道、位深与实际透明度。16 位降为 8 位时报告损失。
- WAV 支持整数 PCM 8/16/24/32 和浮点 32，保留采样率、交错声道、帧数、时长与单个正向循环。样本须在 [-1,1]。
- 静态三角形 glTF 2.0 / GLB 复用 C01 子资源键与 URI 检查。支持 GLB 内嵌 BIN、外部本地缓冲区和 PNG 图片，拒绝 data URI、稀疏访问器、蒙皮与动画。按活动场景保留父子关系，共享网格按图元拆分。缩放与原点偏移只施加到根节点。记录轴向、镜像与模型空间边界。除基色和法线外的材质纹理通道保留绑定信息并报告当前渲染限制。

以上描述的是 C02 工具与库。旧工程的加载和发行路径仍沿用下述 v1 接口。

## 0.1 开发预览

先用 `haniya describe` 查看当前二进制公布的格式，再用 `haniya assets Samples/Valley.json` 检查实际引用。扩展名来自 [Formats.hpp](../Engine/Formats.hpp)。文件通过检查，只能证明当前导入路径接受它。依赖关系由[资产依赖契约](Contracts/Assets.md)统一给出：`haniya assets` 的 `dependencies` 项与基础构建中的 `haniya_assets list` 无需图形设备即可列出全部引用、引用方字段和错误，模板复制与打包使用同一结果。引用路径须与磁盘拼写逐字一致，大小写不同也会报错。

| 输入 | 已有实现及边界 | 核对位置 |
| --- | --- | --- |
| PNG、JPG/JPEG、BMP、TGA、GIF | 用于矩形精灵及等分图集。GIF 只取首帧。最大 64 MiB、单边 8192 像素、总计 16,777,216 像素，解码为 RGBA | [Textures.cpp](../Graphics/Textures.cpp) · [测试](../Tests/Textures.py) |
| GLB、glTF 2.0 | GLB 单内嵌 BIN。文本 glTF 可用数据 URI 或相对路径的 `.bin`。展开场景变换，提取静态三角形和不透明基色，重算法线。拒绝纹理、蒙皮、动画及扩展 | [Glb.cpp](../Engine/Glb.cpp) · [测试](../Tests/GlbTests.cpp) |
| OBJ | 静态几何，重新计算面法线。`mtllib` 和 `usemtl` 会报错。模型按盒体尺寸适配，不能保证原始比例 | [Obj.cpp](../Engine/Obj.cpp) · [测试](../Tests/ObjTests.cpp) |
| PCM WAV、MP3、Ogg Vorbis、FLAC | 事件短音效。单声道或立体声，8–192 kHz，最多 10 秒、8 MiB，混音为 48 kHz 立体声。未提供音乐流送和空间音频 | [Mixer.cpp](../Audio/Mixer.cpp) · [测试](../Tests/Audio.py) |

模型只能绑定到 `box`，原始尺寸可查 `sourceSize`。碰撞仍由简化形状决定。当前资产引用以场景目录为边界，使用正斜线相对路径。应用内缓存不能恢复被覆盖的源文件。文本 glTF 的嵌套外部缓冲区已做过一次 Windows 专项实验，详见历史回归记录。

## 目标流程

1. **登记输入**。保留原件、来源工具与版本、作者授权、稳定资产 ID、子资源映射、单位和导入预设。生成器输出也有类型与身份，记录规则、参数和依赖，避免人工维护两份网格。
2. **解析和诊断**。枚举直接与间接引用。缺文件、越界、循环引用、大小写冲突、损坏数据和不支持的语义分别报告。指出源文件、节点、属性和修复方式，禁止无提示地丢掉蒙皮、纹理或动画。
3. **规范化与预览**。记录轴向、单位、原点、负缩放及绕序转换，一致处理骨架、绑定姿势和动画。检查多 UV、法线、切线、材质槽、色彩空间、透明与纹理通道。预览沿用游戏渲染路径。
4. **重导入**。按稳定身份比对增删与更名，显示引用者、覆盖、冲突和待重建范围。输入有误时保留上一版，源文件与缓存分离。恢复有效输入后仅重建相关产物。
5. **构建和查询**。导入与生成走同一套[依赖与缓存规则](Build.md)。AI 可按类型、来源、支持特性和引用者查询，批量预览转换，获取差异、错误及影响范围。

## 扩展优先级与样本

必须支持的格式与时间见 [D-008](Decisions/D-008-AssetFormats.md)，下列为各方向的验收重点。每个格式按具体特性记录“读入、预览、重导入、构建、独立运行”五项证据，未测项留空。优先解决能影响整条生产链的问题。

| 方向 | 代表输入与验收重点 |
| --- | --- |
| 角色与场景 | 先用 Blender 输出的 glTF / GLB 验证层级、蒙皮、关键帧、变形、PBR、灯光与相机。再用 Maya、3ds Max 等工具导出的 FBX 与 DAE 验证同样内容，测试重定向与预制体 |
| 图像与材质 | 用 Substance 等工具输出多通道材质，比较法线方向、金属度、粗糙度、透明和自定义 Shader。验证 DDS、KTX2、HDR、EXR、WebP 的色域、精度、压缩与平台回退 |
| 2D 与文字 | 验证 Sprite、图集、TileMap、矢量资源、像素对齐、帧序、TTF / OTF、多语言排版和缺字回退。单独检查字体再分发许可 |
| 音视频 | 扩展长音频流送、定位、循环与混音。视频验证 Ogg Theora、WebM 与 MP4 的定位、循环与音画同步，以及系统缺少 MP4 解码器时的提示 |

保留可再分发的正常与损坏样本、导出设置、参考图和预期数值。比较层级、骨骼姿态、包围盒、材质与依赖集合，测试目录迁移、子资源重排、丢失外部文件、缓存损坏和大文件峰值内存。
