# HaniyaEngine 当前进度

更新于 2026-12-26。下方旧版能力表以 [73d3782](https://github.com/TodayYueC/HaniyaEngine/commit/73d3782) 为基线。新框架的验收记录按任务倒序排列。

## 重构起点与本地验证

- **`M4-K` 第一部分：灯光阴影（2026-12-26，[Renderer.md](Contracts/Renderer.md)）**。`M4-K` 尚未完成，环境光遮蔽、反射与遮挡剔除还没做。
  - **内容**：点光与聚光投射阴影，放在一张常驻图集里，只重画变了的；每盏平行光各有级联；`Light.radius` 给出柔和的边缘；`vertex` 钩子移动的物体影子同步。
  - **修复**：只重画一部分阴影图时没有清空旧内容，物体移走后影子还在（正式测试发现，未发布过）。
  - **测试**：`Shadows` 在 RTX 4070 SUPER 与 UHD 770 上通过，校验层与同步校验没有信息；渲染、内容与脚本相关的 50 项通过。WSL 与完整打包留到 `M4-F`。
- **`M4-M`：三个能玩完的小游戏（2026-12-26，[Games.md](Contracts/Games.md)）**。
  - **`Cairn`（3D 动作）、`Glimmer`（2D 平台）、`Skerry`（双人联机）**：都由自动试玩只用玩家的按键从标题玩到结局，打包后在空目录中逐步一致。
  - **联机**：两个打包好的进程在单程延迟 50 毫秒、丢包 2%、断线 6 秒的条件下玩完三夜，结果相同。跨电脑与跨互联网未测。
  - **性能**：UHD 770 上三个游戏都有一档画质在 1080p 输出时 P95 不低于 60 帧（14.4、8.0、10.6 毫秒）；RTX 4070 SUPER 最高画质 P95 不超过 4.7 毫秒。
  - **引擎补充**：录像在出现不同之后继续播放；修复分级网格的视图重建时提前销毁缓冲；`player --ticks` 联机时按真实时间推进；打包的游戏可以用 `--gpu` 指定显卡。
- **`M4-I`：2D 包（2026-12-26，[2D.md](Contracts/2D.md)）**。
  - **画面**：图集在构建时打包；精灵与序列帧动画、九宫格、自定义外观；瓦片地图的帧时间与瓦片数无关，支持自动拼接、动画瓦片、等距与六边形；2D 灯光、软阴影与法线；像素风在任何缩放与移动中都不闪烁、不串色。
  - **数据**：读取 Aseprite 与 Tiled 的文件；地图给出寻路、碰撞轮廓与任意位置的瓦片，已和 Box2D 联动试过。
  - **通用能力**：`ctx.updateTexture`、分部分的渲染管线、扩展接口 ABI 8（成批读写实例）、多核提取画面。10 万个静止精灵的 CPU 时间由 11 毫秒降到 5.7 毫秒，全部播放动画由 53 毫秒降到 23 毫秒。
  - **实测**：512×512 两层地图在 RTX 4070 SUPER 上 GPU 0.15–0.41 毫秒，UHD 770 上 4.8–20 毫秒；10 万个精灵在 UHD 770 上 22–52 毫秒，数据见契约第 4 节。
  - **修复**：静态生成器的辅助函数在参数里还调用了别的函数时，改参数后仍用旧结果，而且没有提示；对可选包按实体提问会报错。
  - **补充**：灯光可以只照指定图层，界面不再随夜晚变暗；脚本文件可以互相 `import`，与标准一致。两项都在用它写游戏时发现。
  - **测试**：Windows 上非图形 44 项、图形 37 项通过（RTX 4070 SUPER，带校验层）；最后两处改动之后重跑了受影响的 26 项，包括用安装的开发包从头编译（`Kit`）。Linux（WSL，软件渲染）25 项通过 24 项，未过的 `V2Kit2D` 是一处严格相等的比较差 1/255，改为同文件统一的允许差 2 之后，Linux 上尚未重跑，随 `M4-M` 一起验证。
- **`M4-E` 之三：文字（2026-12-26，[Text.md](Contracts/Text.md)）**。
  - **排版**：阿拉伯文等从右往左的文字、与外文和数字混排、Unicode 断行、按语言选字形；11 万字的中文约 40 毫秒排完。
  - **分段**：一段文字里可以有不同的颜色、字号、字体、描边、阴影与图标的位置；`ctx.layoutText` 给出每个字母的位置。
  - **彩色字形**：COLR、sbix、CBDT 与带颜色的 BMFont，标签与画布都能用；图集页数不限。
  - **富文本包**：标记、行内图标、链接、逐字显示、省略号、文本框的光标与选区；自带 Noto Color Emoji，用到才进发行版。
  - **通用能力**：可选包可以自带素材；脚本的标准库声明提高到 ES2023。
  - **修复**：单独的 `\r` 会让双向排版读到数组之外而崩溃（新代码，发布前由随机测试发现）；函数用传入的图片定义素材时发行构建失败；排不了的标签没有提示；`player.exe` 含有构建目录的路径。
  - **测试**：相关的 43 项通过（Windows，RTX 4070 SUPER，校验层与同步校验 0 错误）；Linux 软件显卡上 `Text`、`TextLines`、`V2Text`、`FontFormats`、`Release`、`Script` 等 8 项通过。**未测**：UHD 770，留到 `M4-F`。
- **`M4-E` 之二：声音包（2026-12-26，[Audio.md](Contracts/Audio.md)）**。
  - **长音乐**：WAV、Ogg Vorbis、Opus、MP3、FLAC 边播边解码，10 分钟的音乐只占文件大小的内存；循环、衔接与定时开始精确到一个样本。
  - **空间**：距离、方向、多普勒、遮挡、房间混响与耳机模式；12 种总线效果，可让音乐给人声让位。
  - **一致**：播放位置按固定步计算，回放、存档与各台电脑相同；声卡拔出后自动重连。
  - **通用能力**：Opus 导入；`asset.data`、`ctx.readText` 与 `{ input: true }`；文件自带的循环区间；扩展可参与混音（ABI 7）。
  - **修复**：由对象里的函数制作静态内容时，`haniya build` 会误报并失败。
  - **实测**：64 个声音同时混音约占一个核心的 3%，耳机模式 5%；`player` 实时播放 200 个声源加长音乐没有断流。
  - **测试**：相关的 123 项通过（Windows，RTX 4070 SUPER，校验层）；Linux 软件显卡上 `V2Audio`、`Mixer`、`Opus`、`AudioOutput`、`Release`、`Dependencies` 通过。**未测**：真实声卡的拔插、UHD 770。
- **`M4-E` 之一：寻路包（2026-12-26，[Navigation.md](Contracts/Navigation.md)）**。
  - **网格**：由场景、脚本生成的地形或构建时烘焙的数据得到；门、桥与地形变化时只重建相关的块，结果与电脑快慢和线程数无关。
  - **行走**：避让、排队到达、梯子与跳跃，也可以只给物理角色提供速度；旧路失效时自动重找。
  - **存取**：恢复后逐位相同，跨进程也一样。
  - **实测**：1,000 个角色每步 1–3 ms；300 × 300 米、10,000 个箱子的网格 0.2 秒建好。
  - **接口**：系统的 `after` 与 `before` 可写 `"名字?"`，那个系统存在时才排序。
  - **测试**：`V2Navigation`、`Schedule`、`Dependencies`、`Extensions`、`V2Packages`、`V2Guide`、`Kit` 等 10 项通过（Windows，RTX 4070 SUPER，校验层）。**未测**：UHD 770，留到 `M4-F`。
- **`M4-C` 骨骼动画（2026-12-26，[Animation.md](Contracts/Animation.md)）**。
  - **导入**：glTF、FBX 与 COLLADA 的骨架、蒙皮、形变与动作变成同一套数据；也能用代码创建，能写回 `.glb`。
  - **绘制**：所有通道共用同一段弯曲代码，自定义着色器、阴影、拾取与运动向量自动同步。
  - **播放**（`@haniya/animation-gltf`）：混合、分层、叠加、根运动、IK、贴地、重定向、事件、布娃娃；附状态机与布娃娃源码。
  - **实测**（RTX 4070 SUPER）：1,000 个角色同场，动画每步 3.1 ms，整帧 CPU 平均 7.9 ms。
  - **修复**：读档时挂在临时物体上的地图物体会被一起删掉；存档中的定型数组不能经过 JSON；新出现的物体偶尔残留旧画面。
  - **测试**：全部 123 项非图形测试与 30 项图形测试通过（Windows，RTX 4070 SUPER，校验层）；`Bend` 在 UHD 770 上也通过；Linux 软件显卡上 8 项相关测试通过。**未测**：Mixamo、Maya 与 3ds Max 实际导出的角色。
- **`M4-B` 物理包（2026-12-25，[Physics.md](Contracts/Physics.md)）**。
  - **3D**（Jolt）：刚体、十种关节、角色、车辆、布料与软体、射线、分层、触发区；碰撞可在构建时烘焙，也可在运行中分块增删。
  - **2D**（Box2D）：刚体、关节、单向平台、任意轮廓、角色移动。
  - **存取**：整个模拟可以保存与恢复，之后逐位相同，跨进程也一样；线程数不影响结果。
  - **扩展接口**升到 ABI 5：原生系统可读写世界位置、网格、文字与数据；新增内容种类 `data`。
  - **实测**：5,000 个箱子每步 3D 7.2–12.7 ms、2D 2.2–3.7 ms（单线程）。
  - **修复**：`V2Scenes` 的内存基线取得太早，在 CI 的软件驱动上误报；改为预热后起计，并把允许的增长从 24 MiB 收紧到 8 MiB。
  - **测试**：全部 125 项非图形测试、`V2Physics`（RTX 4070 SUPER、UHD 770 与 Linux 软件显卡）、`Kit` 等 11 项图形测试通过。
- **`M4-J` 预制体与场景切换（2026-12-25，[Scenes.md](Contracts/Scenes.md)）**。
  - **预制体**：任何场景都能显示在另一个场景里，也能用 `ctx.spawnModel` 大量生成；改一处处处更新，人工改过的字段保留。
  - **切换**：`ctx.scenes.open` 在后台载入，与旧场景在同一步交替；失败时旧场景不变。
  - **发行版**：带上全部场景，构建时逐个检查。
  - **实测**（RTX 4070 SUPER）：在三个场景间往返 12 轮，显存每轮都是 17.69 MiB，进程内存 519–520 MiB；工程与发行版画面逐字节相同。
  - **测试**：`OpenScenes`、`V2Scenes`（Vulkan 校验层）、全部 125 项非图形测试与 `V2Release`、`V2Preview`、`V2PreviewEdit`、`V2Guide`、`V2Develop`、`V2Starter`、`V2Edit`、`V2Packages` 通过（Windows，RTX 4070 SUPER）。**未测**：Linux 与 UHD 770，留到 `M4-F`。
- **`M4-A` 可选扩展包（2026-12-25，[Packages.md](Contracts/Packages.md)）**。
  - **包**：`package.haniya` 描述脚本、C++ 库、依赖、许可证与用途；工程写一行 `packages` 即可导入，也可以自带或改写包。
  - **裁剪**：没有用到的包不进入发行版；构建包只留下它做出的内容，游戏运行时仍用到它就构建失败并指出源码行。
  - **AI 可见**：运行时包必须用 `definePackage` 说明当前状态，`haniya v2` 可以提问；`ctx.capture` 能连同包的状态一起保存。
  - **测试**：`PackageRules`、`V2Packages` 与 14 项相关测试通过（Windows，RTX 4070 SUPER）。**未测**：Linux，留到 `M4-F`。
- **`M3-F` 退出验收（2026-12-25，[M3Report.md](Contracts/M3Report.md)）**。`M3` 全部完成。
  - **退出样例**：`StylizedBay` 打包后回放标题到终幕，55 处状态核对一致；全新的 Agent 只凭开发包做出双人合作游戏 THAW；`E01`、`E02` 的数据在 `Tests/Benchmarks/Results`。
  - **录制与回放**：随机数由种子决定，时钟写进录像；THAW 整局 39,198 步、655 处核对一致。
  - **收尾时修复**：缺少纹理坐标的部件不再使整个模型被拒绝；`beforeOpaque` 等阶段画进场景的颜色成为背景；TypeScript 编译器自身崩溃时重试一次；`capture` 可以覆盖；不发射线的游戏内存不再随移动次数增长；写错的字段名与声音名会报错。
  - **测试**：见报告第 13 节。
- **`M3-E` 第四步：免编译开发包与打包（2026-12-24，[Package.md](Contracts/Package.md)）**。`M3-E` 全部完成。
  - **开发包**：一个文件夹（170 MB），不需要编译器、Python、Node.js 或网络，由 `cmake --install --component Kit` 得到，CI 上传为产物。`haniya new` 有 3D 与 2D 两种模板，附给 AI 的 `AGENTS.md`。
  - **脚本**：`haniya scripts` 使用 TypeScript 7 的原生程序与 esbuild，新工程首次 0.45 秒，无改动 0.17 秒。其他命令发现 `dist/` 过期时自动转译，不会再悄悄运行旧脚本。
  - **打包**：`haniya pack` 一次完成转译、构建、许可证收集、ZIP 与解压试运行，失败时旧包不变；`haniya verify` 不依赖工程检查一个包。
  - **发现并修复**：替换发行目录时若来源表所在位置是文件夹，会被整个换掉；打包后的程序带参数启动时不认识自己旁边的工程。
  - **测试**：`TypeScript`、`Package`、`Kit`（移除搜索路径中的全部工具、在含空格与中文的目录中完成新建到打包）与 `V2Release` 等 17 项相关测试通过。Linux（WSL 的 Ubuntu 24.04，软件显卡，没有显示器）上 `Kit`、`Package`、`V2Release`、`V2Starter`、`V2Models` 也通过；没有显示器时试运行画到屏幕之外。
- **`M3-E` 第三步：加载时窗口保持响应（2026-12-24，[Runtime.md](Contracts/Runtime.md) 的“打开游戏与加载画面”）**。
  - **做法**：工程在另一个线程上打开；窗口线程处理事件并显示 `window.loading` 的图片与进度条；开局的贴图与网格并行上传；加载途中可以关闭。`haniya preview` 启动时编译着色器也不再卡住窗口。
  - **实测**（RTX 4070 SUPER）：开局生成约 10 秒的工程，窗口应答最慢 16 毫秒，关闭用时 0.25 秒。创建显卡设备的约 0.4 秒仍会停顿。
  - **测试**：`Loading`（真实窗口、发行版与开发版、损坏图片、校验层）、`OnDemand`（中止、进度与换线程）通过；全部 121 项非图形测试与 `V2Release`、`V2Preview` 等 13 项通过。**未测**：Linux 上的窗口应答。
- **`M3-E` 第二步：渲染管线与上传不停顿（2026-12-24，[Renderer.md](Contracts/Renderer.md) 的“不停顿的管线与上传”）**。
  - **管线**：在其他 CPU 核心上创建；换画风、雾、天空与抗锯齿时，新的一套建好之前继续用旧的；从未画过的材质先不画，建好即出现。
  - **按需加载**：贴图与网格在报告 `done` 之前已经传到显卡，归还显存分摊到多帧。
  - **实测**（RTX 4070 SUPER，60 帧，让驱动缓存失效）：反复载入并显示 200 MB 贴图时最长一帧 312 → 26 ms；连续切换五种画面设置并加入新材质时最长 20 ms。`StylizedBay` 开局两帧由约 2.2 秒降到约 0.7 秒，仍需等待，由下一步的加载画面处理。
  - **发现并修复**：被略过的物体补上时，时间抗锯齿残留它出现之前的画面；热重载期间游戏线程等待加载时可能互相等待。
  - **测试**：`Background`（两块显卡，校验层 0 错误）、`OnDemand` 与全部相关图形测试通过。**未测**：Linux；UHD 770 上的停顿时间。
- **`M3-E` 第一步：内容文件与按需加载（2026-12-24，[Cook.md](Contracts/Cook.md)、[Outside.md](Contracts/Outside.md)）**。
  - **内容文件**：分块、对齐、逐块核对，全部 CPU 核心并行读取；写出时不在内存中拼成整份。SHA-256 使用处理器的专用指令，约 2 GB/s。
  - **按需加载**：`onDemand` 与 `ctx.assets`；读取、解码与 `load` 生成器在其他核心上执行。真实试用：12 张 2048² 的生成贴图加两个模型，反复载入卸载三轮，画面正确，资源内存每次回到原值。
  - **内存**：资源库与内容图共用数据；开局用的像素与顶点在算完后释放。12 张 2048² 贴图的工程，提交内存峰值 1233 → 1070 MB；`StylizedBay` 平时 490 → 463 MB。
  - **发现并修复**：用 `defineAsset` 给导入的模型另取名字的工程无法打包；把普通对象当作异常抛出时只显示 `[object Object]`；重复载入同一个字体会越占越多。
  - **测试**：Windows 上全部非图形测试与 `V2Release`、`V2Preview` 等图形测试通过，另在 WSL 的 Ubuntu 24.04 上编译并运行相关测试。
- **`M3-G` 第二批素材格式（2026-12-24，[Import.md](Contracts/Import.md)）**。
  - **图片**：WebP、OpenEXR、SVG、PSD、DDS、KTX、KTX2 与 GIF、WebP 动画；JPEG 按 EXIF 方向转正。用 Blender、Photoshop、GIMP、Pillow 与 Khronos 工具导出的真实文件核对。
  - **字体**：WOFF、WOFF2 与 BMFont；位图字体描成轮廓，标签与画布都能用。
  - **块压缩**：BC1 到 BC7，用于图片文件、模型贴图、生成与烘焙的图片；`bc7` 约 49 dB，4096² 约 1.1 秒。
  - **格式库**：九个库共 7.3 MB，只在用到时加载；发行包只带游戏运行时需要的，附各自的许可证。
  - **验证**：`build-vk` 143 项（开启校验层）、`build-c4` 86 项通过；Linux（WSL，GCC 12）完整编译离线部分并通过测试。
  - **发现并修复**：不透明材质把贴图的透明度写进画面，截图出现半透明的洞；断在帧中间的 GIF 被当成完整文件；没有名字的内容在运行时报错看不出原因。
  - **模型**：FBX（`ufbx`）与 COLLADA（自写），统一换算成米与 +Y 朝上，各软件的材质换算到 PBR，贴图自动在模型旁边查找。用 ufbx 的数百个 FBX 与对应 OBJ 比较位置、朝向与单位，差别只来自尚不支持的蒙皮、形变与细分；同一 Blender 场景的 FBX 与 GLB 画面一致。OBJ 的灰度高度贴图转成法线。
  - **glTF 扩展**：Draco、Meshopt、Basis、WebP 与 DDS 贴图，灯光与相机，光泽度材质，任意两套 UV，`crisp` 过滤（在 Intel、软件显卡上与各向异性冲突，因此不开后者）；用 Khronos 官方样例看过画面。灯光新增真实的平方反比衰减 `natural`。
  - **CI**：`HardwareRays` 样例在软件显卡上崩溃，原因是样例在光线没有命中时读取命中编号，规范没有定义；已改正，并在 WSL 的 Ubuntu 24.04（与 CI 相同的 Mesa 25.2.8）中确认。
  - **织物光泽、拉丝与薄膜**：渲染、三种模型格式、烘焙与代码接口一并支持，用 Khronos 官方样例看过画面；普通材质的着色器裁掉这些代码，在 UHD 770 上比改动前略快。网格的切线进入着色器。
  - **Ogg**：改用 `libvorbis`，支持超过 2 GiB 的文件、64 与 128 样本的块、多条音轨、格式不同的拼接。
  - **图片**：PNG、BMP、TGA、GIF 换成 Wuffs（4096² 的 PNG 由 415 降到 323 毫秒），文件与解码结果都可以超过 2 GiB；PNG 的校验和不符时报错；HDR 支持全部八种存储方向与旧式重复编码。
  - **C++ 扩展**：内容算子可以接收其他模型、图片、声音与字体，扩展可以生成与导入字体（ABI 4，[Extensions.md](Contracts/Extensions.md) 第 3 节）。
  - **纠正**：上一次提交的薄膜测试没有重跑就推送，在 CI 上失败；着色器正确，测试对 400 纳米薄膜的颜色判断错误，已按干涉公式重写。
- **`M3-D` 程序化渲染固化（2026-12-24，[Cook.md](Contracts/Cook.md)）**。
  - **着色器**：发行版带上编译好的全部组合，不含编译器与源码，运行时编译 0 次；确实要在游戏中写着色器的工程可以自带编译器。
  - **烘焙**：贴图、材质、天空与环境光、调色表。1080p 下场景 Pass 在 RTX 4070 SUPER 上 3.42 → 0.54 ms，在 UHD 770 上 114.5 → 14.0 ms；与实时计算的平均误差不到 0.3 级。
  - **`.glb`**：导出的模型带有烘焙的贴图，重新导入后画面逐像素相同。
  - **发现并修复**：法线贴图的绿色通道方向与 glTF 相反，导入模型的凹凸此前上下颠倒；`haniya edit` 打不开用了 `defineShader` 的工程。
  - **未测**：在没有显卡、只有软件 Vulkan 的机器上烘焙；Linux；其他软件打开导出的 `.glb`。
- **`M3-C` 几何与批次优化（2026-12-24，[Renderer.md](Contracts/Renderer.md) 的“几何优化”）**。相同网格与贴图共享、不同小网格合并绘制、静态模型自动的多级细节、大网格的分块剔除，各有开关；接入 `meshoptimizer` 1.3。
  - **收益**：4000 种网格的绘制调用 16000 → 40，CPU 4.1 → 1.3 ms；209 万面地形在 UHD 770 上 39.8 → 14.8 ms；400 个 13 万面的模型 294 → 11 ms。`StylizedBay` 没有变化，它的耗时在像素与运动向量。
  - **一致性**：共享与合并的画面、拾取逐像素相同；级别造成的差异不到 1% 的像素；自动级别不改变内容摘要，开发版与发行版一致。
  - **着色器与材质**：材质每个只占 128 字节，不去重；着色器变体按内容去重随 `M3-D` 的预编译一起做。
  - **测试**：`build-vk` 全部 138 项在 RTX 4070 SUPER 上开启校验层运行，3 项因这次改动失败，修复后与相关项一起复跑通过；`Optimize` 另在 UHD 770 上通过。**未测**：Linux。
- **`M3-H` 开放渲染能力（2026-12-24，[Renderer.md](Contracts/Renderer.md)、[Extensions.md](Contracts/Extensions.md)、[Outside.md](Contracts/Outside.md)）**。环境光钩子、更多像素格式与 3D 纹理、多渲染目标、模板与混合、`output` 钩子与延迟着色、天空与雾的输入、自定义投影、灯光图层、粗线、运动向量、Pass 的多重采样、射线与拾取、GPU 读回、扩展的原生 Vulkan 出口、`haniya describe shaders`。
  - **样例**：`InkCartoon`（纯色卡通）、`LanternHall`（延迟着色）、`NoiseVolume`（3D 噪声体积）、`MirrorPond`（倒影）、`WindyMeadow`（射线与读回）、`HardwareRays`（扩展用引擎网格建立加速结构并追踪光线）。
  - **不支持光线追踪的显卡**：扩展没有备用办法时，启动即报错并写出缺少的每个扩展与功能；有备用办法时照常运行。扩展没有声明时，设备与缓冲用途不变，`StylizedBay` 等三张画面逐字节相同。
  - **测试**：相关的 34 项在开启校验层的 RTX 4070 SUPER 上通过；`NativeExtension` 另在 UHD 770 上通过。
  - **未测**：Linux 真实显卡、RTX 以外的光线追踪显卡、关闭这些能力时的帧时间对照（留到 `M3-F`）。

- **`M3-O` 玩家文件、网络、世界状态、后台任务与声音（2026-12-24，[Outside.md](Contracts/Outside.md)）**。
  - **网络**：`Samples/Basics/Together` 以三个进程运行（`haniya serve` 与两名玩家），线路单程延迟 50 毫秒、丢包 5%；一名玩家断线 6.5 秒后回来，得分保留，三方结果相同，录制回放一致。单项测试中 300 条可靠消息双向按序到齐。HTTPS 在 Windows 上取得真实网站，在 Linux 上用自签名证书验证“不受信任则拒绝、受信任则连上”。
  - **服务端**：`haniya serve` 空转时约占一个核心的 1%，内存 152 MB。
  - **发现并修复**：`console.log` 的内容此前在所有工具中都看不到，类型声明中也没有 `console`；现在 `v2`、`test`、`preview` 与服务端都给出。Linux 版 libcurl 的默认证书路径写错，所有 HTTPS 都失败，由证书测试发现。开发机的 VPN 与加速器驱动会改写约五分之一的本机 UDP 源端口（纯 Python 可复现），加入主机时因此增加换端口重试。
  - **测试的教训**：`6d0a68a` 的 CI 全部失败，原因是改了报错文字，而本机的 `ControlTests` 没有重新编译，旧程序照样通过。运行相关测试之前先完整构建。
  - **后台任务**：`Samples/Basics/EndlessMap` 在 RTX 4070 SUPER 的预览窗口中连续行走 16 秒，每 2 秒最慢的一帧为 3.5–6.5 毫秒。生成一块地形约 0.2 秒（解释执行），放在游戏线程会明显停顿。生成最初 81 块并运行 3 步，2、4、8、16 个线程分别用 8.8、5.1、3.5、2.9 秒；编译后的发行版 1.3 秒。
  - **存档**：`Samples/Basics/SavedGame` 重开后恢复花朵、位置与随机数，并能读第一版的存档。
  - **声音**：`Samples/Basics/LiveMusic` 在每步中合成双声道音乐，提前量 0.08 秒，在真实声卡上播放 12 秒断流 0 次；每步逻辑约 0.05 毫秒。`haniya v2` 可以量出响度并写出 WAV。
  - **`ctx.get` 与 `ctx.set`** 变快约三成，见 [D-009](Decisions/D-009-CapabilityFirst.md)。
  - **顺带改进**：预览窗口的 `state` 给出帧时间；手柄按键名写错时列出全部名称；`BuildTs.py` 显示第一个错误，不再显示旧测试程序的错误。
  - **测试**：`build-vk` 中 `Net`、`Together`、`Outside`、`Basics`、`V2Release`、`Export` 等 31 项通过；WSL（GCC 12）中 `Net`、`Outside`、`Controls`、`ScriptHost` 通过。磁盘写满只能由 CI 的 Linux 测到。
  - **未测**：Windows 上写满的磁盘；跨互联网的真人联机；无显示器的 Linux 主机上的 `player --server`；`wss` 连接真实服务器。
- **`M3-N` AI 入口、npm 包与更快的重载（2026-12-23，[Script.md](Contracts/Script.md) 第 13、14 节）**。`Apps/V2Guide`、`Apps/Guide`、`Tools/TsPackages.py`、`Engine/Cook/Reuse.cpp`。
  - **入口**：直接运行 `haniya` 得到 v2 的命令、工程结构与起步步骤，`describe <命令>` 给出全部操作与例子，`haniya new` 写出能运行的小游戏，`haniya dts --find` 只取相关的接口。写错命令或参数时提示正确的用法。旧 v1 的说明移到 `describe v1`。测试按说明书原文执行全部 22 个操作与 13 种场景请求，并核对说明书与代码中的操作一一对应。
  - **npm 包**：真实的 `simplex-noise`（ES 模块）与 `pathfinding`（CommonJS，带依赖 `heap`）完成类型检查、运行、构建与发行，三份许可证进入发行版。自动测试改用临时写出的小包，不联网。
  - **从保存到新画面**（`StylizedBay`，RTX 4070 SUPER）：改一行普通脚本 2.1 → 0.6 秒；改动整张地图的生成代码 2.1 → 0.92–1.02 秒。类型检查转到后台，没有变化的静态生成器取构建缓存的结果。缓存为空时第一次打开 0.8 → 1.4–1.6 秒，之后 0.5–0.6 秒。
  - **顺带修复**：Windows 上路径含系统代码页以外的字符时，命令行参数出错，系统错误信息是乱码（程序改用 UTF-8 清单）；语法错误在预览中显示为 esbuild 的原始输出，现在与类型错误一样是“文件:行:列”；操作 `shader` 只给路径时忽略旁边的 `.shader.json`。
  - **测试**：`build-vk` 中脚本、构建、发行、预览、旧 v1 命令等 35 项通过，新增 `Reuse`、`V2Guide`、`NpmPackages`。CI 的 Vulkan 任务开始安装 TypeScript 工具，此前 `V2Preview` 在 CI 上一直被跳过。
  - **未解决**：`306e323` 的 CI 中 Ubuntu 的 `V2PreviewEdit` 不再卡住，但拖动导入模型的部件后位置不对；本机不复现，断言已改为输出实际数值，等下一次 CI。
  - **未测**：Linux 上的重载耗时；`pnpm` 与 `yarn` 的目录布局。

- **`M3-M` 发行构建把脚本编译成机器码（2026-12-23，[D-011](Decisions/D-011-CompiledScripts.md)、[Cook.md](Contracts/Cook.md)）**。`Engine/Script/Native` 把 QuickJS 的字节码翻译成 C，`Engine/Cook/NativeScripts` 找到本机的 C 编译器并编译，发行版加载得到的库。
  - **目标达到**：两段基准代码为 V8 的约 2.4 倍与 2.0 倍（目标 3 倍以内），比原来的解释执行快约 8 倍与 45 倍。真实工程中，数值循环 9.6 → 0.99 毫秒，`ctx.query` 更新 5,000 个实体 2.25 → 1.05 毫秒，`StylizedBay` 全部系统 0.65 → 0.53 毫秒。
  - **结果一致**：200 个随机脚本与 QuickJS 自带的语言测试、同一录制在工程与发行版中的回放、错误堆栈都相同。
  - **接入后才发现的问题**：引擎加载模块时会临时替换 `Math.random`，编译后的函数因此全部退回解释执行，游戏毫无提速，而测试照样通过。已修复；`describe` 的 `compiled` 与测试现在都检查这一点。
  - **顺带修复**：`haniya build` 在主线程没有编译过着色器时，退出会崩溃（产物不受影响，但留下崩溃记录并多等约 10 秒），`StylizedBay` 首次构建 17.6 → 2.7–4.2 秒；全部路径按 UTF-8 读写，中文与系统代码页之外的文件名可用（`0423707`）。
  - **测试**：`build-vk` 中脚本、构建、发行、预览、`StylizedBay` 等 32 项通过；拆分头文件后重跑 `Compiled`、`V2PreviewEdit`、`Dependencies` 通过。WSL（Debian 12、GCC 12）上脚本、构建与发行 9 项通过。
  - **未解决**：`ctx.get` 与 `ctx.set` 几乎没有变快，登记到 [D-009](Decisions/D-009-CapabilityFirst.md)，归 `M3-O`。CI 上 Ubuntu 的 `V2PreviewEdit` 在结束预览窗口时卡住，推测是新版 C 库退出时等待标准输入的锁，已改为直接读取；本机不复现，以下一次 CI 为准。
  - **未测**：Linux 上编译后的速度、ARM、clang。

- **`M3-L` 预览窗口直接编辑（2026-12-23，[Editing.md](Contracts/Editing.md)）**。`haniya preview` 按 `F6` 编辑，`Apps/SceneEditing`、`Apps/Gizmo`、`Apps/PreviewControl`。
  - **真实窗口、真实鼠标**（Windows 11，RTX 4070 SUPER，`StylizedBay` 副本）：拖动生成的房子、导入的木桶与正在漂浮的船，复制并拖开一栋房子，删一棵树，拖动中切到别的窗口，保存、改代码重载、重开，改动都在；有未保存的改动时第一次关闭窗口被拦下。
  - **自动测试**：人在窗口中的操作与同样的命令得到逐字节相同的文件；一万个重复物体中只有选中的那个变化；发行版画面与工程逐字节相同，`player` 中没有编辑代码。
  - **耗时**：一万个物体时点选 18 毫秒、修改 42 毫秒、撤销 26 毫秒；`StylizedBay` 分别为 6、5、2 毫秒。
  - **顺带修复**：文件名不是 32 位编号的场景（如 `Scenes/main.json`）游戏能打开却无法保存；另一个程序正在写入时保存立即失败，现在会等待最多 2 秒。
  - **测试**：`V2PreviewEdit`、`V2Preview`、`V2Edit`、`V2VulkanCommand`、`SceneEditor`、`SceneFiles`、`Journal`、`Session`、`Migration` 通过，其余留到 `M3-F`。
  - **未测**：显示缩放不是 200% 的真实窗口、触摸屏、Linux 真实窗口。

- **`M3-K` 用代码写的静态地图成为真实地图（2026-12-23，[Editing.md](Contracts/Editing.md)）**。`defineScene` 与 `defineMaterial`、场景编辑库 `Engine/Operations`、命令 `haniya edit`、`.glb` 写出。
  - **`StylizedBay`**（RTX 4070 SUPER）：村庄、码头与灯塔改为静态地图，画面除海鸥外与改动前逐像素一致，发行版生成器运行 0 次。移动一栋房子、给另一栋换材质、删一棵树、复制一栋、断开一栋房子与灯塔码头，再改代码重新生成：改动都在，其余随代码更新；构建报告写明那栋房子的代码值与人工值；发行版与工程的三张对比截图颜色摘要相同。
  - **一万个相同物体**：1 次绘制调用；启动到截图，代码生成的工程 1.35–1.37 秒，断开为 `.glb` 后 1.41–1.47 秒；发行版分别为 1.19–1.23 与 1.15–1.25 秒，画面摘要相同。
  - **顺带修复**：引擎自己写的 `.glb` 中网格的附加数据读不出来；代码删掉一张地图后，带有人工改动的工程打不开。
  - **测试**：`build-vk` 中除窗口、编辑器与图形类以外的 104 项，103 项通过；`ModelFormats` 因相机与灯光的损失漏报失败，修好后单独重跑通过。`81cf44b` 的 CI 在 Ubuntu 上失败一项（`V2Release`）：测试只认带 source map 的来源，而仓库不含 `.map`；已改正，并在去掉 `.map` 的情况下复测通过。图形类测试、双显卡、Linux 与完整打包留到 `M3-F`。
  - **未测**：导出的 `.glb` 没有在其他软件中打开过。

- **真实资产、脚本编译与新的验证节奏（文档，2026-12-23）**。按维护者要求新增 [D-010](Decisions/D-010-RealAssetsAndNativeScripts.md)，并同步红线、执行手册、路线图、能力清单、产品总纲、技术方案、编辑器设计、游戏编程指南与两份 README。没有改动代码。
  - **实测依据**：同一段玩法代码，引擎内的 QuickJS-ng 比 V8 慢约 20 倍，密集数值循环慢约 85 倍；工程导入 npm 包报 `module not found`；`StylizedBay` 的物体仍由脚本在启动时摆放。测量时机器有其他任务，只用于判断量级。
  - **编程指南的示例**在 RTX 4070 SUPER 上实际构建、运行、截图与拾取通过，未在其他显卡上运行。
  - **新增任务**：`M3-K`–`M3-O`、`M4-J`–`M4-O`；原 `M3-I`、`M3-J` 与 `M3-H` 的一部分移到 `M4`，对照见执行手册第 8 节。

- **`M3-B` 场景编译与 `static` 生成器剥离（2026-12-23，[Cook.md](Contracts/Cook.md)、[Runtime.md](Contracts/Runtime.md)）**。`haniya build --out` 输出玩家运行的工程，`haniya trace` 从发行内容查回 TypeScript，`Tools/PackV2.py` 改用这份输出。
  - **剥离**：发行输出不含静态生成器的源码或字节码，只被它们使用的模块一并去掉；加载时 `static` 生成器执行 0 次，`load` 与 `dynamic` 分别计数。StylizedBay 的 `buildings.js` 从 12,468 字节变为 219 字节。
  - **一致性**：只有场景、场景与脚本混用、Starter、StylizedBay 四种工程，在 RTX 4070 SUPER 与 UHD 770 上剥离前后的截图逐字节相同、拾取相同，开发时的录制可在发行输出中播放。
  - **静态审计**：时间、随机数、未声明文件与运行时状态各有行列测试；顶层读取后隔着变量传给静态资产也会被发现。
  - **场景文件**：作者工具与游戏共用一份 `project.haniya`，人工修改在重新生成后保留；以前的作者格式仍能打开；`haniya preview` 监视场景文件。
  - **体积**：`player.exe` 9,369,088 → 9,578,496 B，Starter ZIP 4,659,291 → 4,756,080 B。增加的部分是场景文件与静态产物的读取；`player` 不含构建器。
  - **预览**：与 `1008d45` 交替各测三次，改着色器约 200 毫秒，改脚本约 1.0 秒，没有变慢。
  - **第 14 轮审查修复**：发行输出整体替换，失败或被杀死后旧版仍完整，结尾斜杠不再误删；修改全局对象、内建原型或引擎导出后，旧缓存与空缓存的产物一致，静态生成器的这类修改会明确报出；系统错误信息为 UTF-8，`--out` 与 `--map` 支持中文路径。只跑了 `Cook`、`CookProject`、`Release` 三项并手动复现，其余留到阶段验收。
  - **修复 `M3-A` 的两处缺陷**：Windows 上多个进程共用缓存时，读取偶尔撞上另一个进程的改名而失败（`9b8006e`）；工程的顶层变量名为 `n` 时，生成器对它的改动没有被发现。
  - **当时未达到**：工程自己的着色器不能打包（`M3-D` 已解决），`PackV2.py` 会指明文件与任务；只输出起始场景（`M4-J`）；来源只到 `defineAsset` 一级（`M5-D`）。
  - **未测**：macOS；Linux 上带 Slang 的 `haniya build --out`（只在 CI 中编译与运行）。
  - **测试**：`build-c4` 75/75，`build-vk` 114/114（串行，校验层与同步校验 0 错误 0 警告）；WSL（Debian 12、GCC 12）上 `-Werror` 编译通过，`Cook`、`CookProject`、`Release`、`SceneFiles` 运行通过，前三项在 ThreadSanitizer 下无告警。

- **`M3-A` 统一构建图与不可变磁盘缓存（2026-12-23，[Cook.md](Contracts/Cook.md)）**。新模块 `Engine/Cook` 与命令 `haniya build`。
  - **逐条验收**：改一个生成参数只重算 4 个节点（模块、脚本声明、该生成器及其内容）；无改动时重算 0 个；循环依赖给出完整的环；取消、写入中断、进程被杀与缓存损坏后旧结果仍可用或自动重算；1 线程与 16 线程、另一个目录中的同一工程，键与产物逐字节相同；三种构建耗时见 `Cook.md`。
  - **并发**：6 个进程同时构建同一工程并随机杀死的测试通过；WSL（Debian 12、GCC 12）上 ThreadSanitizer 运行 `CookTests` 与 `CookProjectTests` 无告警，`-Werror` 编译通过。
  - **顺带完成**：工程着色器可以 `#include` 自己的文件，出错位置指向包含文件。
  - **未测**：缓存放在网络盘；macOS；Linux 上带 Slang 的 `haniya build`（只在 CI 中编译与运行）。
  - **测试**：`build-c4` 73/73，`build-vk` 111/111（串行，校验层与同步校验 0 错误 0 警告）。

- **窗口与截图颜色一致（2026-12-23，`3cab4aa`，[Renderer.md](Contracts/Renderer.md)）**。同一帧写入 UNORM 与 sRGB 目标时，看到的颜色一致；截图与修改前逐像素相同，双 GPU 通过。

- **第 12 轮审查修复（2026-12-23，`c50eb88`、`3380e5b`、`7d60737`，[Script.md](Contracts/Script.md)、[M2Report.md](Contracts/M2Report.md)）**。只处理 5 条审查意见，未新增特性。
  - **改键存盘失败**：不再退出游戏。新键位照常生效，标准错误写明路径与原因，脚本从 `ctx.input.bindingsError` 得知；绑定写错仍然报错。单元测试覆盖恢复与回放，`V2VulkanCommand` 用真实 `player` 覆盖用户目录被同名文件占用的情况。
  - **大量物体同时瞬移**：逐个线性查找改为按实体槽位标记，父级的结果只算一次。640×360、RTX 4070 SUPER、每步全部移动时，每帧 CPU 中位数（ms）：

    | 物体数 | 不调用 | 全部调用（修改前） | 全部调用（修改后） |
    | ---: | ---: | ---: | ---: |
    | 5,000 | 1.5 | 5.7 | 1.9 |
    | 10,000 | 3.1 | 18.9 | 4.1 |
    | 20,000 | 7.0 | 67.2 | 9.4 |
    | 40,000 | 14.3 | 251.4 | 18.6 |

    修改后多出的时间几乎都是脚本逐个调用 `skipInterpolation` 的开销；引擎自身的部分在 2 万个物体时从 58.5 ms 降到 0.5 ms。
  - **文档**：README 的拾取示例重新运行，位置为 `src/main.ts:94:24`；`M2Report.md` 的结论与正文一致。
  - **真实窗口测试**：微软拼音的组字、候选框跟随、选字、退格、取消与中英文混输，以及鼠标锁定、切换窗口与打开菜单，全部通过。过程中发现 `setTextInput` 的说明会让候选框停在错误的位置，已改正说明并重测。逐项结果见 `M2Report.md` 第 8 节。
  - **测试**：`build-c4` 71/71，`build-vk` 108/108（串行，校验层与同步校验 0 错误 0 警告）。

- **`M2-F` 与 M2 收盘（2026-12-23，[M2Report.md](Contracts/M2Report.md)）**。
  - **预览窗口** `haniya preview`：保存 TS 或 Slang 后自动重载，出错时保留上一个可用版本并在画面上显示文件与行列；自由相机与帧时间。
  - **`Samples/Games/StylizedBay`**：可玩的风格化 3D 场景，包含手册列出的全部内容，素材全部原创。`bay.test.ts` 从标题玩到终幕再重开。
  - **AI 闭环** `Tests/StylizedBay.py`：截图、拾取到源码行、改着色器、验证只有海面变化，随 CTest 运行。
  - **样例推动的修复**：同一步内多次替换资源；材质的 `from`；一个列表画多帧时绘制计划的缓冲区过早销毁。
  - **未达到**：UHD 770 在 1080p 默认画质下约 19 帧（50% 分辨率时约 46 帧）；与 Three.js 相比仍缺点光与聚光阴影、骨骼与形变、多渲染目标、3D 纹理、模板、像素读回与场景射线，由 `M3-H` 与 `M4-C` 补齐。
  - **未测**：高刷新率显示器、实体手柄与触摸屏。当时因锁屏未测的中文输入法与鼠标锁定，已在第 12 轮审查修复中补测通过。
  - **测试**：`build-c4` 71/71，`build-vk` 108/108（串行，校验层与同步校验 0 错误 0 警告）。

- **`M2-H` 与 `M2-I`（2026-12-23，[Script.md](Contracts/Script.md) 第 10–12 节、[Renderer.md](Contracts/Renderer.md)、[Extensions.md](Contracts/Extensions.md)）**。逐条完成情况见 [D-009](Decisions/D-009-CapabilityFirst.md)。
  - **`M2-H`**：MSAA、TAA、FXAA 与渲染分辨率缩放；阴影距离、级联、分辨率、偏移和环境光可设置；固定步之间的显示插值与 `ctx.skipInterpolation`；`ctx.spawn()` 的 id 可跨步使用。全部关闭时，三个场景的画面与 `9dc6e55` 逐像素一致。双 GPU 各档耗时与误差见 [Renderer.md](Contracts/Renderer.md)。
  - **`M2-I`**：强类型事件，TS、引擎 C++ 与扩展互通（扩展 ABI 3）；动作映射与玩家改键；系统文字输入与候选框位置；退出、剪贴板、语言与显示器；`haniya profile`、`haniya test` 与调试画线。
  - **慢系统验收**：在测试工程中放入一个每步 15 ms 的系统，`haniya profile` 的第二句话直接给出系统名、源码行列和其中最慢的部分。
  - GPU 阶段标记原来每个列表最多 64 个，改为不限。

- **第 11 轮审查修复（2026-12-23，`697959a`、`9dc6e55`，[Import.md](Contracts/Import.md)）**。
  - 缺页、重复页与页序错乱的 Ogg 返回 `input.corrupt` 与位置；首尾相接的文件完整读出，各段格式不同时明确报错；Ogg FLAC 同样处理。
  - 3 到 8 声道的 Ogg 导入后与 WAV 顺序一致，逐声道测试。冻结的 v1 `Audio/Mixer.cpp` 未改，仍拒绝部分文件。
  - `Engine/Gpu/Device.cpp` 的提交、传输、资源与管线部分拆成单独的文件，现在每个文件都不到 700 行。

- **第 10 轮审查修复（2026-12-22，基线 `20a86a6`，[Script.md](Contracts/Script.md)、[Import.md](Contracts/Import.md)）**。只修审查意见，未新增特性。
  - **损坏的 Ogg**（`a22ae1b`）：旧版 `contentc.exe` 对两个样本都以 `0xC0000374` 退出，现在返回 `input.corrupt` 与字节位置。`stb_vorbis` 从 stb 归档中的 1.22 换为上游提交 `142a31d`（1.25，文件未修改，单独固定 SHA-256），并在解码前核对每一页的校验和。注释区长度与数量改坏的 8 种样本进入 `Formats`；AddressSanitizer + UBSan 下 6,000 个随机损坏文件（原样与改对校验和各一次）0 个内存错误。77 个正常文件中 71 个逐位相同，其余 6 个（44.1 与 48 kHz 的 5.1 声道）旧库解出噪声，新库正确。v1 `Audio/Mixer.cpp` 共用该库，原先同样受影响，随库修复，v1 代码未改。
  - **查询写回**（`c980a06`）：只写回回调改过的值，新测试 `ScriptQuery` 覆盖全部字段类型、部分字段、嵌套查询、内置组件与整批校验失败；旧代码上该测试失败。10,000 个实体批量写入的整步耗时（ms，多轮中位数，括号内为最快一次）：

    | 场景 | 修复前 | 修复后 |
    | --- | --- | --- |
    | 一个数字 | 0.73–0.83（0.57） | 0.80–0.90（0.71–0.77） |
    | 除文字外的全部类型 | 2.27–2.48（2.17–2.35） | 2.49–2.57（2.31–2.36） |
    | 文字 | 1.32–1.41（1.00–1.30） | 1.41–1.51（1.03–1.15） |
    | 不修改 | 0.30–0.50（0.23） | 0.42–0.61（0.24） |

    单独计时写回阶段的最快一次，四行依次为 71 → 86、78 → 117、189 → 203、119 → 125 µs，即每 10,000 个实体多 6–39 µs，用于与原值比较。整步差值比这更大，多出的部分来自两份程序编译布局不同：把旧的写回代码放进新程序后，“一个数字”最快一次为 0.74 ms。
  - **资源释放**：`ResourceStore::sweep` 的重复登记确实会发生：脚本释放文字标签的网格后，引擎因文字改变直接回收它，槽位复用后再次释放，仍在使用的网格会被提前释放。已修复，新测试在旧逻辑上失败。
  - **其余建议**：`.d.ts` 与契约写清 `ctx.set(Transform)` 与 `ctx.setTransform` 的区别；OBJ 的 v、vt、vn 等计入预算，索引由 `int32` 改为 `uint32`，与上限检查一致；Ogg 2 GiB 与图集边长 16384 登记到 [D-009](Decisions/D-009-CapabilityFirst.md)；图集写满时说明办法；删除 `dataUri()` 中的 `+ 0`。
  - **验证。** `build-c4` **67/67**；`build-vk` 串行 **98/98**（VVL + 同步校验 0 错误 0 警告）；WSL GCC 12.2.0 `-Werror` 检查与 `HANIYA_BASE_ONLY=ON` 15/15 通过；`PackV2.py --verify` 打包 Starter 通过，`player.exe` 8,892,928 → 8,902,656 B，ZIP 4,460,863 → 4,466,401 B。
  - **未测**：超过 2^31 个顶点的 OBJ；接近 2 GiB 的 Ogg；其余未测项与第 3 波相同。

- **对照完整引擎补齐路线（文档，2026-12-22）**。按维护者要求通读设计文档并对照源码与 TS 接口，把缺口登记到 [D-009](Decisions/D-009-CapabilityFirst.md)，新增任务 `M2-I`、`M3-I`、`M3-J`、`M4-I`、`M5-F`，扩充 `M3-B`、`M3-E`、`M4-A`、`M4-B`、`M4-C`、`M4-E`、`M4-H`、`M5-D`、`M6-C`、`M6-E`；里程碑顺序不变。新增一条原则：每个系统交付时就要能被 AI 查询。读源码发现三处问题，未实际运行验证，均归入 `M2-I`：`player` 没有开启系统文字输入，`input.text` 收不到内容；`ctx.action` 在 `player` 中没有触发来源；TS 不能退出游戏。未改代码，以上能力均未实现。

- **`M2` 第 3 波：`M2-G`、`M2-D`、`M2-E`（2026-12-22，`8d42794` 起，[Script.md](Contracts/Script.md)、[Import.md](Contracts/Import.md)、[Extensions.md](Contracts/Extensions.md)）**。上限与缺口的逐条完成情况见 [D-009](Decisions/D-009-CapabilityFirst.md)，格式状态见 [D-008](Decisions/D-008-AssetFormats.md)。
  - **第 0 步（`8d42794`）**：着色器是否含 `discard` 在编译或加载时算一次，不再每帧扫描 SPIR-V。
  - **`M2-G`（`45667d9`）**：单步生成 100,000 个实体约 0.21–0.25 s；TS 创建 4096×4096 RGBA8 贴图；创建并释放 1,000 张 2048×2048 贴图后，进程内存 554 → 564 MiB，显存 18 → 18 MiB；40 个材质槽渲染与拾取一致；手柄、触摸、鼠标锁定、窗口与声音控制进入录制回放，结果一致。
  - **`M2-D`（`f252258`）**：`DataTexture`、`CanvasTexture`（含中文文字）、`renderTexture`、数学库与几何原语。轮廓校验 200,000 点 0.10 s、400,000 点 0.23 s、2,000 个孔 0.26 s。
  - **`M2-E`**：D-008 第一批的全部格式进入同一张导入器表；同一模型由 TS 生成与由 `.glb` 导入，包围盒一致，画面逐像素相差不超过 1/255；257 MiB、2,250 万顶点、70,000 节点的 GLB 与 8192×8192 JPEG 可导入；扩展 ABI 2。
  - **端到端**：仓库外工程打包后（`player.exe` 8.9 MB，ZIP 11.6 MB，含 8.3 MB 中文字体），`player` 实际显示 JPEG、8K JPEG、OBJ、`.glb` 与中文招牌，两块显卡截图核对；OGG 循环录音 5.46 s 无断点；2 GiB 预算下先后创建释放共 3.2 GiB 贴图，内存稳定。
  - **验证。** `build-c4` **66/66**；`build-vk` 串行 **97/97**（RTX 4070 SUPER + UHD 770，VVL + 同步校验 0 错误 0 警告），应用级测试另外只用 UHD 770 重跑通过；WSL GCC 12.2.0 `-Werror` 检查 181 个文件通过，`HANIYA_BASE_ONLY=ON` **15/15**；`PackV2.py --verify` 通过。GitHub CI run [51042144602](https://github.com/TodayYueC/HaniyaEngine/actions/runs/51042144602)（`eeffeb3`）12 个作业全部通过，llvmpipe 上 `vulkan` **97/97**、`dual` **90/90**；此前两轮失败分别是测试函数名与 glibc 冲突，以及虚拟桌面缺少窗口管理器导致全屏断言失败，后者在 CI 中启动窗口管理器解决，断言未改。
  - **性能（`RenderTrial`，`d22763e` → 本波，每场景 3 轮交替取中位数，ms）**：

    | 场景 | RTX CPU | RTX GPU | UHD CPU | UHD GPU |
    | --- | --- | --- | --- | --- |
    | S1 | 1.105 → 1.153 | 0.303 → 0.303 | 1.586 → 1.567 | 10.036 → 10.052 |
    | S2 | 1.233 → 1.250 | 0.406 → 0.407 | 2.171 → 1.538 | 14.724 → 14.726 |
    | S3 | 12.560 → 11.923 | 0.146 → 0.146 | 9.004 → 9.539 | 8.166 → 8.157 |
    | S4 | 2.068 → 2.078 | 0.407 → 0.407 | 2.743 → 2.557 | 14.696 → 14.696 |

    UHD 上 S3 的 CPU 差异全部来自提取阶段。加测 8 轮，提取耗时的第 5 百分位各轮中位数为 7.38 → 7.40 ms，不到 1%，低于各轮之间的波动；GPU 无差异。
  - **包体（Starter）**：`player.exe` 7,972,864 → 8,892,928 B（增加图片、模型与音频解码器），ZIP 4,052,204 → 4,460,863 B，仍为 28 个文件；首帧呈现 10 次交替取中位数 749 → 751 ms，无差异。
  - **未测**：实体触摸屏与实体手柄；RTX 4070 SUPER 的垂直同步节奏（该机 FIFO 不限帧）；原生 Ubuntu 硬件 GPU；由 Blender 等工具导出的素材。

- **能力优先原则与能力排期（文档，2026-12-22）**。按维护者要求新增 [D-009](Decisions/D-009-CapabilityFirst.md)：能力上限只能来自硬件、驱动、格式规范或可用内存。登记 13 项待放开的上限与各项能力缺口，新增任务 `M2-G`、`M2-H`、`M3-H`、`M4-H`，全部列为 `M6-A` 开工门禁；[D-008](Decisions/D-008-AssetFormats.md) 放宽为直接播放 MP4/WebM，并加入 PSD 与 Opus。用仓库外的临时工程实测三项：脚本内存 32 MiB 下 4096×4096 RGBA8 像素无法分配；TS 没有释放接口，第 65 张 2048×2048 贴图触发 1 GiB 上限；单步生成 30,000 个实体超出命令预算。更正 [Renderer.md](Contracts/Renderer.md)：单簇超过 31 盏灯时回退为遍历全部光源，并非丢弃。未改代码，以上能力均未实现。

- **主流资产格式列入路线（文档，2026-12-22）**。按维护者要求新增 [D-008](Decisions/D-008-AssetFormats.md)：以 Godot 官方格式清单为基准（不含 `.blend`），图片、模型、音频、视频与字体格式须在 `M6` 代表项目开工前全部通过验收。新增任务 `M3-G` 与 `M4-G`，扩充 `M2-E`、`M4-C`、`M4-E` 以及 `M6-A`、`M6-E` 门禁。未改代码，v2 目前仍只支持 PNG、静态 glTF/GLB（导入库）与 WAV。

- **北极星调整（文档，2026-12-22）**。按用户确认，[AGENTS.md](../AGENTS.md) 与 [HaniyaEngine.md](HaniyaEngine.md) 的北极星改为由 AI 主导游戏开发；原北极星一字未改，保留为“场景与渲染准则”并继续有效。里程碑顺序与红线不变，未改代码。

- **README 重写（文档，2026-12-22）**。`README.md` 改为英文，新增中文版 `README.zh-CN.md`；核心理念改为由 AI 主导开发，渲染自由只作为支撑能力之一。打包、`player --smoke`/`--hidden`/`--startup` 与 `haniya v2` 示例请求已在 Windows（RTX 4070 SUPER）实跑；`npm install` 与从零配置构建未重跑。未改代码。

- **第 8 轮审查修复（2026-12-22，`1c5380e` → `1321161`，[Renderer.md](Contracts/Renderer.md)）**。只修审查单列出的问题，未新增特性。
  - **B1（`1c5380e`）**：`44a1651` 开启各向异性后，奇数宽度 mip 测试的像素足迹约 80:1，结果取决于驱动实现，CI run 50972123492 的 `ubuntu-24.04` `vulkan`/`dual` 在 llvmpipe 上失败。测试改为两个方向都是 5 纹素/像素，断言与各向异性设置不变。
  - **W1（`86e9e50`）**：为其他相机重排过半透明顺序的绘制计划不再被首个视图沿用。`viewIndex` 0 → 1、自带相机 → 视图 0 两种切换与全新 `Renderer` 逐像素一致。
  - **W2（`d9acf5c`）**：Pass 采样 `sceneColor` 又写回场景时，凡不保证替换全部像素的 Pass 都先铺入原画面；审查单之外还覆盖了着色器 `discard`。全屏不透明 Pass 没有额外绘制。
  - **W3（`105f92d`）**：只有太阳方向与颜色都取自平行光时，太阳圆盘才不进入 IBL；缓存键与着色器共用同一个判断。
  - **建议项**：S1 的 Compute 写入后采样在双 GPU 上没有复现旧内容，屏障不扩大，用例保留；S2 写明随时间变化的自定义天空要递增 `ibl.version`；S3 补 `envMipMain` 缺失负例；S4 校准文档。
  - **验证。** W1–W3 的新用例均先在旧引擎代码上确认失败。`build-c4` **59/59**（0 跳过）；`build-vk` 串行 **17/17**（48.77 s，含 16 项回归与 `BakedVariants`；RTX 4070 SUPER + UHD 770，VVL + 同步校验 0 错误 0 警告）；`PackV2.py --verify`：`Starter.zip` 4,052,204 B，`player.exe` 7,972,864 B，28 文件，`firstPresentMs = 716.78 ms`，零 `*slang*`；WSL GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**，49 个公开头与渲染器源文件（除 `Baked.cpp`）`-Werror -fsyntax-only` 通过；`RendererTests.cpp` 有一处早于本轮的 `-Wmissing-field-initializers` 警告，关闭该项后通过。GitHub CI run [50976303230](https://github.com/TodayYueC/HaniyaEngine/actions/runs/50976303230)（`1321161`）12 个作业全部通过，`ubuntu-24.04` 的 `vulkan` **87/87**、`dual` **83/83**（llvmpipe），修好 B1 后没有露出新的失败。

- **`M2-A/B/C` 核心自主审视：缺陷修复、性能、画质与拆分（2026-12-22，`fdadac4` → `44a1651`，[Renderer.md](Contracts/Renderer.md)）**。11 个独立提交，未扩展 `M2-D` 内容。
  - **缺陷。** ① `fdadac4`：规划阴影级联时容器扩容，`mainView` 悬空，首帧读到已释放内存，曾表现为间歇性崩溃和 `linearizeDepth()` 错误；② `598ab9f`：`haniya v2` 的 `viewport` 操作丢失 `atmosphere`/`pipeline`；③ `d39258a`：Pass 直写 `UNORM` 场景时颜色不编码、`hdr: false` 暗部断层、瞬时目标首次写入残留旧内容、`renderScene` Pass 缺阴影且半透明排序错误；同提交规避 Intel UHD 770 上离屏纹理滞后一帧（追加全局内存屏障后消失，校验层对原写法无报告，**成因未确认**）；④ `0e3189a`：自定义天空的 IBL 缓存键忽略它不读的参数，并跟踪它真正读取的平行光。
  - **性能。** `f00803f`：此前只要有一个半透明物体，相机移动就令全部视图与级联计划重建，开启氛围或自定义 Pass 时则从不沿用；现在只在顺序真的改变时重建。`f237a75`：`PassGraph` 编译由平方级降为近似线性。同一探针（2 万实例、1 个半透明物体、相机逐帧移动、Release、32 帧中位数）的 `draw()` CPU 耗时：

    | 场景 | RTX 4070 SUPER | UHD 770 |
    | --- | --- | --- |
    | 20 材质 + 氛围 | 2.19 → 0.17 ms | 2.40 → 0.32 ms |
    | 1000 材质 + 氛围 | 3.26 → 0.69 ms | 3.65 → 0.99 ms |

    半透明物体的顺序每帧都变时没有这项收益，计划仍会整体重建。
  - **画质。** `0e3189a`：IBL 改为按概率密度选 mip 的过滤采样，小光源在粗糙表面上的相邻像素反跳由 214 降为 0（8 位）；`6b6c9d3`：阴影边缘最大单步由 56 降为 11、阴影尽头由 129 降为 25，并加级联混合；`44a1651`：线性采样器启用 8 倍各向异性，斜视条纹的亮度范围由 158–211 恢复为 0–255。
  - **结构。** `a33e31f` 从 `CustomPasses.cpp` 拆出 `PipelineGraph`；`26ed44b` 把 `Renderer.cpp`（1,027 行）拆为 `FrameRecorder`/`SceneUpload`/`ViewPlan`/`FrameUpload`/`SceneDraw`，自身剩 77 行，新文件最大 252 行。两次拆分前后双 GPU 各 12 种画面哈希一致。
  - **验证。** 新增 `RenderPlanTests`/`PassContractTests`/`IblTests`/`FilterTests` 并扩充 `IncrementalFrameTests` 与 `V2VulkanCommand.py`，修复与画质用例均先在旧代码上确认失败。`build-c4` **59/59**（0 跳过）；`build-vk` 串行 **16/16**（61.00 s，双 GPU，VVL + 同步校验 0 错误 0 警告）；`BuildTs.py --check` **4/4**；`PackV2.py --verify`：`Starter.zip` 4,051,143 B，`player.exe` 7,972,352 B，28 文件，`firstPresentMs = 715.69 ms`，零 `*slang*`；WSL GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**、headless 核心 **5/5**、49 个公开头与渲染器源文件（除 `Baked.cpp`）`-Werror -fsyntax-only` 通过。未测项：`GlCompat`、Linux 上链接与运行 Vulkan、原生 Ubuntu 24.04 硬件、人工可见窗口长时手测。触发警报：`A1`。停在 `M2-D` 前等待复审。

- **`M2-C` 第 6 轮审查修复与收敛（2026-12-22，`96625ee` → `3e49f4e` → `dfb6b09`）**。① `3e49f4e` 修复 6 项 `[警告]`：`tonemapAgX` 补 2.2 EOTF（线性 `0.18` 由约 186 回到约 127，消除双重编码）；`source(uv)` 仅在输入输出同尺寸时 `.Load`（旧 `EffectSource` 的同一缺陷一并修复）；存在 `AfterOpaque` 及之后插槽的 Pass 时 2D `canvas` 统一最后绘制；`PassGraph` 拒绝同 Pass 内对同一纹理既采样又存储读取；`AtmosphereState::validate` 前移到录制开始并补齐 `ibl.intensity`/`sky.sunDirection`/`sky.sunColor`/`fog.sunScatter` 校验；线性目标的 `AfterPost` 中间纹理改用 `RGBA16F`。对应回归测试已在旧引擎代码上确认会失败（RTX 4070 SUPER 与 Intel UHD 770 均复现）。② 收敛提交完成 8 项 `[建议]`：`Renderer.cpp` 1,253 → 1,025 行（外提 `Materials.cpp`、`ViewMath.{hpp,cpp}`）、内联 `camera.lens.layers`、清理 `PassBinding.cpp` 死代码、拒绝读取无人写入的瞬时纹理、`parseJsonHandle` 严格解析、6 组枚举 `static_assert`、测试辅助去重（`RendererTestSupport.hpp`）、10 万粒子末位索引独立断言与 `op: "pipeline"` 往返用例。验证：Windows MSVC 2022 Release `build-c4` **59/59**（12.39 s，`-j4`，0 跳过）；`build-vk` 16 项串行回归 **16/16**（63.97 s，GPU 测试在 VVL + `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1` 下 0 错误 0 警告）；`Tools/BuildTs.py --check` **4/4**；`Tools/PackV2.py --verify` 打包 `Starter.zip`（4,041,843 B，`player.exe` 7,953,408 B，28 文件，`firstPresentMs = 737.06 ms`，零 `*slang*` 文件）；WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（1.73 s，零 `_deps`）、headless 核心 5 项 **5/5**（1.24 s）、50 个公开头及 V2 桥接头 `-Wall -Wextra -Wpedantic -Werror -fsyntax-only` 全过；`Engine/Renderer` 源文件（除需烘焙产物的 `Baked.cpp`）与本轮 GPU 测试源仅做语法检查，未在 Linux 链接或运行 Vulkan 测试。未测项：`GlCompat`（交由 CI）、原生 Ubuntu 24.04 硬件、人工可见窗口长时手测。触发警报：`A1`（`Renderer.cpp`）。停在 `M2-D` 前等待复审。

- **`M2-C` · 轻量声明式 `GraphicsPass`/`ComputePass`、升级版 `PassGraph` 与默认氛围底座（2026-12-18，`6b430b1` → `e791f95` → `96625ee`，[Gpu.md](Contracts/Gpu.md)、[Renderer.md](Contracts/Renderer.md)、[Script.md](Contracts/Script.md)）**。分 3 个独立提交完成：① `6b430b1`（`M2-C1`）在 `Engine/Gpu` 新增 `binding 3` 存储图像无绑定槽、`storageBindless(tex, mip, layer)` 延迟销毁 2D 子资源视图与显式 `useStorage()` 解决 `Sampled | StorageImage` 布局冲突，主深度补充 `gpu::Sampled`，落地 `PassGraph.{hpp,cpp}`（纹理/缓冲双依赖、环检测 `ErrorCode::Cycle`、图形同资源读写冲突拒绝与计算 `BufferReadWrite` 放行、死 Pass 裁剪保留持久化副作用、`TexturePool` 别名复用）与 `DeviceCache::ensureTexture`/`ensureBuffer`；② `e791f95`（`M2-C2`）新增 `Pipeline.hpp`、声明式 `ComputePass`/`GraphicsPass`/命名离屏 RT（支持 `Offscreen` 离屏场景、`draw(vertices, instances)`、`drawIndirect`、`ShaderMode::{Compute,Pass}` 与 `TextureCube`/`Texture2DArray` 别名声明）及高颜值默认氛围底座 `std::optional<Atmosphere>`（默认 `std::nullopt` 100% 兼容旧路径；启用后走线性 `RGBA16F` HDR → 默认/自定义天空 → 距离/高度雾 + 脏键缓存 IBL 金字塔 → 可控半分辨率 Bloom → `AgX`/`ACESFilmic`/`Neutral`/`None` + 曝光 + 1D `N×1` / 3D `N²×N` strip LUT → 后置 `canvas`，全部 `ibl`/`atmosphere` 内置着色器烘焙进 `BakedShaders.inc`，`player` 零 Slang）；③ `96625ee`（`M2-C3`）通过无后端 DTO（`PipelineTypes.hpp`）与 `AtmosphereParse.cpp`/`PipelineParse.cpp`/`PipelineDts.cpp` 向 TS 开放 `setAtmosphere`/`setRenderPipeline` 与 `compileShader` `compute`/`pass`/`storageTextures`（零 `\bany\b` `.d.ts`、`Publish` 拒绝、branded `bigint` 句柄），经 `Session` 转发至 `VulkanObservation`/`V2Command`（新增 `op: "atmosphere"`/`op: "pipeline"`）与 `V2VulkanPlayer`（零 JSON/Slang），补齐 `RenderGraph`/`Atmosphere`/`ScriptM2CTests`/`BakedDraw`（无 Slang 启用 `Atmosphere{}`）与第 5 轮轻微清理（`Resources.hpp` 去重 `bytesPerTexel`、`ShaderDataTests` 非规格化半精度 `0x0200`）。Windows MSVC 2022 Release：`build-c4` **59/59**（27.39 s，0 跳过，`ScriptTypecheck` 通过）；`build-vk` 16 项串行回归（`Dependencies`/`BuildInventory`/`Gpu`/`Rhi`/`Renderer`/`InFlight`/`BakedVariants`/`BakedDraw`/`Observation`/`OpenRenderer`/`DualLayerShader`/`RenderGraph`/`Atmosphere`/`V2VulkanCommand`/`V2Starter`/`Export`）**16/16**（67.31 s，`RenderGraph`/`Atmosphere`/`OpenRenderer`/`DualLayerShader`/`BakedDraw` 覆盖 RTX 4070 SUPER + Intel UHD 770 双适配器，且全部 GPU 测试在 VVL + `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1` 下 0 错误 0 警告）；`Tools/BuildTs.py --check` **4/4**；`Tools/PackV2.py --verify` 打包 `Starter.zip`（4,041,351 B，`player.exe` 7,952,384 B，28 文件，`firstPresentMs = 690.70 ms`，包内零 `*slang*` 文件）；WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（1.08 s）、headless 核心 **5/5**（0.78 s）。未测项：`GlCompat`（无本机构建，交由 CI）、原生 Ubuntu 24.04 硬件与人工可见窗口长时手测。触发警报：`A1`（拆分 `CustomPasses.cpp` → `PassBinding.cpp`、`PipelineParse.cpp` → `AtmosphereParse.cpp`、`AtmosphereTests.cpp` → `AtmosphereIblLutTests.cpp`，26 个新文件最大 394 行 ≤ 400 行）。停在 `M2-D` 前等待审查。

- **`M2` 第 1 波第 4 轮审查修复与收敛（2026-12-18，`807e080` → `038bdc3`）**。分 2 个独立提交完成 4 项 `[警告]` 修复与高价值 `[建议]` 优化：① `807e080` 修复带顶点色且省略法线的传统 SoA 网格 `updateMesh` 回退完整上传保平滑法线、抽取 `expandsR8`/`supportsSrgb` 统一收紧 `srgb` 校验与 TS 默认值并跳过 `Storage`/`RenderTarget` 自动 mipmap、禁止 `Cube`/`Tex2DArray` 直绑 2D 材质槽（`InvalidValue`）、修复 `ResourceMeshes.cpp` `components` 截断回绕（`1..4` 校验）；② `038bdc3` 拒绝 `Sky` 钩子声明资源绑定、增加自定义属性 FNV-1a 32 位哈希碰撞查重、抽取 `Engine/Renderer/ShaderCommon.hpp`（156 行）去重 Slang 公共片段（消除 266 行重复）、统一空 `pixels` `TextureData::bytes()` 逻辑 GPU 预算口径、令 `jsUpdateMesh` 先完整解析再提交、在 `BuildInventory.py` 登记 `OpenRender`/`OpenRenderer`/`DualLayerShader`，并补齐 4 项警告/拒绝与 `F16`/`U16`/`U32` + `Mat3`/`Mat4`/`Int`/`IVec2`/`Uint`/`UVec2` GPU 解码实测（`ShaderDataTests.cpp`）。Windows MSVC 2022 Release：`build-c4` **59/59**（25.97 s，0 跳过）；`build-vk` 14 项串行回归（`Dependencies`/`BuildInventory`/`Gpu`/`Rhi`/`Renderer`/`InFlight`/`BakedVariants`/`BakedDraw`/`Observation`/`OpenRenderer`/`DualLayerShader`/`V2VulkanCommand`/`V2Starter`/`Export`）**14/14**（47.85 s，`OpenRenderer`/`DualLayerShader` 双 GPU 与 `BakedDraw` 均确认 VVL + 同步校验 0 错误 0 警告）；`Tools/BuildTs.py --check` **4/4**；`Tools/PackV2.py --verify` 打包 `Starter.zip`（3,906,435 B，`player.exe` 7,608,320 B，28 文件，`firstPresentMs = 1058.98 ms`，零 `*slang*` 文件）；WSL GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（零 `_deps`）、headless 核心 **5/5**（0.36 s）。未测项：`GlCompat` 仅静态核查交由 CI 验证、原生 Ubuntu 24.04 硬件与人工可见窗口长时手测。触发警报：`A5`（抽取 `ShaderCommon.hpp` 去重着色器片段）。停在 `M2-C` 前等待复审。

- **`M2` 第 1 波 · 前置 VVL 守卫 + `M2-A` 开放几何/纹理/缓冲 + `M2-B` 双层着色契约（2026-12-18，`ca8fc1e` → `da94689` → `f7ec752`，[Render.md](Contracts/Render.md)、[Renderer.md](Contracts/Renderer.md)、[Script.md](Contracts/Script.md)）**。分 3 个独立提交完成：① `ca8fc1e` 为 `haniya v2` 增加 `--validation`/`--require-validation` 并在 `cmake/VulkanHost.cmake` 为 `V2VulkanCommand`/`V2Starter` 挂载 `validation_env`，同时清掉 `08e92b3` 审查 3 条小建议；② `da94689`（`M2-A`）在 `Engine/Render` 打开灵活 `VertexLayout` + 局部脏区间更新、8 种 `PixelFormat` + `Cube`/`Tex2DArray` + `TextureUsage`、通用 `BufferHandle`/`GpuBuffer` 与原地 `replace(TextureHandle/MaterialHandle)`，在 `Engine/Gpu`/`Engine/Renderer` 落地顶点拉取、增量上传与 `uploadBuffer` 同批 WAW 屏障修复，在 `Engine/Script` 落地 TypedArray 绑定与严格零 `any` `.d.ts`；③ `f7ec752`（`M2-B`）打开 `MaterialData` 完整 PBR 贴图槽、命名 Uniform Block（13 种类型，取消 `float[4]` 上限）、任意命名纹理/采样器与只读 SSBO、完整管线状态（含 `Multiply` 混合、`CullMode`、`depthTest`/`depthWrite`、`polygonOffset`）与 `displacementBounds` 保守包围盒扩张，落地双层 Slang 编译（`vertex`/`surface`/`light`/`sky`/`fog` 风格化钩子 + `vsMain`/`fsMain` 底层逃生舱、`line N:C:` 诊断与失败回滚、`player` 保持零 Slang），并补齐 `createMaterial`/`replaceMaterial`/`compileShader` 与 `haniya v2` `op: "shader"`/`op: "env"`。Windows MSVC 2022 Release：`build-c4` **59/59**（8.38 s）；`build-vk` **85/85**（119.77 s，其中 `Gpu`/`Rhi`/`Renderer`/`InFlight`/`BakedDraw`/`OpenRenderer`/`DualLayerShader`/`Window`/`Observation`/`V2VulkanCommand`/`V2Starter` 启用真实 VVL + 同步校验且 0 错误 0 警告，`DualLayerShader` 覆盖 RTX 4070 SUPER 与 Intel UHD 770 双适配器）；`Tools/BuildTs.py --check` 4/4（`V2Smoke`/`Starter` × `build-c4`/`build-vk`）；`Tools/PackV2.py --verify` 打包 `Starter.zip`（3,903,478 B，`player.exe` 7,604,736 B，28 文件，`firstPresentMs = 799.85 ms`，包内零 `*slang*` 文件）；WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**（0.98 s，零 `_deps`），headless 核心 5 项（`OpenRender`/`Dependencies`/`ScriptHost`/`Extensions`/`V2Runtime`）**5/5**（0.34 s）。未测项：`GlCompat` 仅静态核查交由 CI 验证、原生 Ubuntu 24.04 硬件与人工可见窗口长时手测。触发警报：`A1`（从 `Renderer.cpp` 1,607 → 1,102 行拆出 `DeviceObjects.hpp`/`DeviceUpload.cpp`/`TextureUpload.cpp`/`MaterialPipelines.cpp`/`RendererInternal.hpp`，并拆分 `Validation.cpp`/`ShaderHooks.hpp`/`ShaderHookEntries.hpp`/`MaterialParse.cpp`/`ShaderParse.cpp`/`DualLayerShaderTests.cpp`/`MaterialContractTests.cpp`，所有新文件均 ≤ 400 行）。停在 `M2-C` 前等待审查。

- **`M1` 门禁收敛修复（2026-12-17，[M1Report.md](Contracts/M1Report.md)）**。修复 `b04df56` 门禁审查阻断项与 GitHub Actions `native (ubuntu-24.04, vulkan)` 失败（`V2Starter.py` 需同时检测 `tsc` 与 `esbuild`）：① 新增原子 `Simulation::addSystems` 与 `ExtensionManager::load` 启动前/提交前校验，杜绝扩展失败卸载后残留悬空回调；② `Player`/`Game` 安装组件与 `Tools/Export.py`、`Tools/PackV2.py`、`ThirdParty.md` 补齐 `licenses/earcut.txt`；③ 新增无头无 Vulkan 的 `Host::generateDtsFor` + `Session::dumpDts` + `RuntimeTests --dump-dts`，让 `Tools/BuildTs.py` 支持读写 TS 自定义组件的扩展且在 `build-c4`/`build-vk` 均可用；④ 补齐 `Bridge.cpp` 失败清理门控、`errBuf` NUL 终止、`dts_sig`/名称校验与 `Schema.cpp` JSON 转义、`V2Starter.py` 重开与失败分支、`Starter` 棋盘材质与 `hudRev` 修复、`Tools/V2Common.py` 去重及 `Script.md`/`Extensions.md`/`M1Report.md`（含 VVL 诚实口径与 `Roadmap.md §6` 未测项）同步。Windows Release：`build-c4` **58/58**（9.45 s）、`build-vk` 9 项必测回归（含 `Export`/`V2Starter`/`V2VulkanCommand`/`ScriptTypecheck`/`Extensions`）**9/9**（38.27 s）、`Starter.zip` **3,805,100 B**（`player.exe` 7,364,096 B，28 文件，含 `licenses/earcut.txt`，`firstPresentMs=637.60 ms`）；WSL GCC 12.2.0 `ext_abi.h` 严格 C11 零警告、`HANIYA_BASE_ONLY=ON` **13/13**、headless 4 项核心单测通过。触发 `A5`（抽取 `Tools/V2Common.py`）。停在 `M2-A` 前等待门禁复审。

- **`M1-E` · 首个可玩 v2 迷你游戏、最小独立打包与 `M1` 门禁复盘（2026-12-17，`b04df56`，[M1Report.md](Contracts/M1Report.md)）**。新增自动化 TS 检查与转译脚本 `Tools/BuildTs.py`（209 行，支持 `--check` 校验入库 `dist/` 与 `src/` 一致）、最小 v2 独立打包器 `Tools/PackV2.py`（239 行，含 `--verify` 干净目录解压验证）及首个真实可玩 v2 迷你游戏 `Samples/Games/Starter/`（Prism Drift：`src/main.ts` 318 行、`src/rules.ts` 29 行、`Extensions/starter_ext.cpp` 116 行零改 `Engine/` 源码、3 份 WAV 短音效）；在 `Engine/Extensions/Bridge.cpp` 补齐单扩展内重复算子/系统名校验，并在 `Apps/V2Command.cpp` 合并扩展系统指标。Windows MSVC 2022 Release（RTX 4070 SUPER）：`build-c4` **58/58**（5.97 s）、`build-vk`（含 VVL 与 `V2Starter`）**82/82**（81.39 s）；`Starter.zip` 3,803,127 B（`player.exe` 7,358,976 B，`starter_ext.dll` 130,560 B，27 文件），仓库外干净目录 `NoOpenGL.py`、`--smoke`、`--hidden` 与 3 次 `--startup`（`firstPresentMs` 644.4/644.1/673.2 ms）全通过；WSL Debian 12 GCC 12.2.0 `HANIYA_BASE_ONLY=ON` **13/13**（零 `_deps`）且 `starter_ext.so`（16,152 B）及 `Extensions`/`V2Runtime`/`ScriptHost`/`Dependencies` **4/4** 通过。未测原生 Ubuntu 24.04 与人工可见窗口手玩。未触发 `A1–A7` 警报。`M1` 全部完成，停在 `M2-A` 前等待门禁复审。

- **`M1-D` · 项目级 C++ 原生扩展入口（2026-12-17，`f4de296`，[Extensions.md](Contracts/Extensions.md)）**。新增纯 C11 版本化 ABI 公开头 `Engine/Extensions/include/haniya/ext_abi.h`（210 行）、C++20 头文件包装 `haniya/ext.hpp`（127 行）、跨平台动态库加载/卸载器（`Loader.cpp` 167 行、`Bridge.cpp` 373 行，支持 TS TypedArray 批量函数、强类型内容图算子与 ECS 原生系统，公开头零第三方类型泄漏）、`Engine/Script/ExtBindings.cpp`（120 行）并接入 `Engine/Runtime/Session` 与 `Dependencies.py`/`BuildInventory.py`；同步修订 [D-007 §5](Decisions/D-007-JsRuntime.md)。Windows Release `build-c4` **58/58**、`build-vk`（含 VVL）**81/81**；WSL GCC 12.2.0 `HANIYA_BASE_ONLY=ON` **13/13** 且 4 项核心单测通过。未触发 `A1–A7` 警报。

- **阶段 1 · `3ee12d8` 代码审查问题修复（2026-12-17，`06e7c7c`）**。收紧 `Engine/Script/Schema.cpp` `.d.ts`（消除 `any` 索引签名与核心组件宽联合，5 类负例由无 `skipLibCheck` 的 `tsc --noEmit --strict` 拦截）；修复 `Content.cpp`/`Host.cpp` 热重载资源泄漏与非原子回滚，并增补 `alive` 守卫与 `Phase::Publish` 资源创建禁令；在 `Handles.cpp` 统一 `jsOpt*` 外部边界校验（消除 `CoreComponents`/`Commands`/`Resources`/`Project`/`V2Command`/`V2Text`/`V2SdlAudio` 静默兜底与 C++ UB）；补齐 `Session` 键鼠 `InputState` 确定性回放与核心组件 `ctx.set`/`ctx.remove`；修正 `D-007` 基准对比口径。Windows Release `build-c4` **57/57**、`build-vk`（含 VVL）**80/80**；WSL GCC 12.2.0 `RuntimeTests`/`ScriptTests` 通过。触发 `A1`（拆出 `HostCalls.cpp` 118 行）、`A5`（统一 `jsOpt*` 辅助）。

- **`M1-C` · v2 接入 Vulkan `player`、离屏观察与交互原语（2026-12-17，[Script.md](Contracts/Script.md)）**。新增无设备 `haniya_runtime`（`cmake/Runtime.cmake`、`Engine/Runtime/{Project,Session}`，最大 186 行，公开头零第三方类型泄漏并入 `Dependencies.py` 负向守卫）；在 `Engine/Render`/`Engine/Renderer`/`Engine/Script/CoreComponents.cpp` 补齐 2D `Canvas.scissor`（颜色、GPU ID 拾取、CPU 拾取与增量刷新同步）；在 `Engine/Platform/Window` 补齐 `logicalWidth`/`logicalHeight`/`displayScale`/`setSize`；新增 `Apps/V2Input.hpp`（失焦/最小化清空防粘滞）、`Apps/V2Text.hpp`（每会话独立状态复用 `haniya_text`）、`Audio/V2SdlAudio.{hpp,cpp}`（无音频设备静音降级不崩溃），并将 v2 接入 Vulkan `player`（`Apps/V2VulkanPlayer.cpp`，201 行）与无窗口 `haniya v2`（`Apps/V2Command.cpp`，298 行；新文件最大 298 行）；`world::replay` 补齐可选 `afterStep` 钩子以在回放期同步标签；`cmake/VulkanHost.cmake` 与 `Tools/Export.py` 补齐 `licenses/quickjs-ng.txt`；修复 `Engine/Script/Schema.cpp` 中多余 `declare`（TS1038）。Windows MSVC 2022 Release（RTX 4070 SUPER）：`build-vk`（含 VVL）**80/80** 全通过（含 `V2VulkanCommand`、`Export`、`V2Runtime`）、`build-c4` **57/57** 全通过；staged `Player` 安装后 `Tests/NoOpenGL.py` 通过（1 binary, 65 maps，含 `quickjs-ng.txt` 与 `NotoSans-Regular.ttf`）；`Tests/Fixtures/V2Smoke/src/main.ts` 通过无 `--skipLibCheck` 的 `tsc --noEmit --strict`；WSL Debian 12 GCC 12.2.0 通过 `RuntimeTests`、`ScriptTests`、`ReplayTests`。未测原生 Ubuntu 24.04（由 CI 覆盖）与人工可见窗口长时交互。未触发 `A1–A7` 警报（既有 `Engine/Renderer/Renderer.cpp` 1,603 行仅增量 +19 行）。

- **`M1-B` · v2 TypeScript 宿主模块 `Engine/Script/`（2026-12-17，[Script.md](Contracts/Script.md)）**。在 `Engine/World/` 增加极简动态池挂接（`registerPool`/`unregisterPool`/`mutablePool`/`addPayload`/`removePayload`/`readPool`/`writePool`），不改动冻结的 Lua `Engine/GameAPI`。新建 `cmake/Script.cmake`（`haniya_quickjs` + `haniya_script`）及模块化 `Engine/Script/`（12 个 `.cpp` + 2 个公开头，单文件最大 `Commands.cpp` 367 行、`ScriptTests.cpp` 393 行，公开头零 JS/JSON 类型泄漏）。支持 9 种组件字段（`f32/f64/i32/bool/vec2/vec3/vec4/entity/string`）、TypedArray 1 万实体批查询与回调后立即 `JS_DetachArrayBuffer`、64 位 `EntityId`（$>2^{53}$）与 `Seed64`、单调 `Pending` 令牌防跨步混叠、ES 模块 `import` 与循环导入检测（`graph.cycle`）、只读越权写拦截（`access.undeclared`）、语法错行列定位、热重载状态迁移与失败保留旧态（语法/中断/内存预算）、内容图捕获，以及单一来源生成 `@haniya/engine` `.d.ts` 与 `describe()`。Windows MSVC 2022 Release `build-c4` **56/56** 全通过（含 `ScriptHost` 与真实 `tsc --noEmit --strict` 的 `ScriptTypecheck`、`Dependencies`、`BuildInventory`、`NoOpenGL`）；WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **13/13**（零 `_deps`）且 `ScriptTests` `-Wall -Wextra -Wpedantic` 零警告通过。未测原生 Ubuntu 24.04（由 CI 覆盖）。触发警报：`A1`（初版 `Commands.cpp` 794 行、`Query.cpp` 440 行超 400 行 → 拆分为 `Register.cpp`/`CoreComponents.cpp`/`Commands.cpp`/`Query.cpp`/`QueryCommit.cpp`）、`A5`（提取公共 JS 读取辅助至 `Handles.cpp`）。

- **`M1-A` · JS 运行时选型与 v2 项目契约（2026-12-17，[D-007](Decisions/D-007-JsRuntime.md)）**。新增默认关闭的 `cmake/JsTrial.cmake`（`HANIYA_JS_TRIAL=OFF`）与 `Tests/Trials/JsTrial.cpp`（388 行），锁定 `QuickJS-ng v0.18.0`（MIT，SHA-256 `28bcd89aa3683fd2a946537e5ce3f11cc46b5cbf3383c7561aaef3df5ff9f1dd`，仅编 4 核心 C 文件，无 `quickjs-libc`），并登记 `ThirdParty.md`。Windows MSVC 2022 Release：体积增量 +1,047,040 B（1.00 MiB）、空 VM 97,424 B、冷启动 159.0 µs、1 万实体 TypedArray 批更新 1.07 ms（f64）/ 1.16 ms（f32）；WSL Debian 12 GCC 12.2.0 `-O2`：体积增量 +1,256,560 B（1.20 MiB）、空 VM 106,952 B、冷启动 88.3 µs、1 万实体批更新 0.70 ms（f64）/ 0.63 ms（f32），两端 `checksum=127808` 一致。实测覆盖 64 位 `EntityId`（$>2^{53}$）与 `Seed64` `bigint` 精确往返、裸 `number` 拒绝、语法错定位 `broken.js:3:11`、中断/内存/栈预算与旧 VM 保留。定稿 TS 开发/构建期转译链（`tsc --noEmit` + `esbuild`，发行包零编译器）、`@haniya/engine` `.d.ts` 单一来源策略、最小 v2 `project.haniya` 清单及 C++20 扩展 C ABI 草案。`HANIYA_JS_TRIAL=OFF` 回归 `build-c4` Release `54/54` 通过；未测原生 Ubuntu 24.04（交由 CI）。未触发 `A1–A7` 警报。

- **全仓库文档重构与防跑偏机制落地（文档，2026-12-17）**。按用户确认的 [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) 与“Three.js 式 AI 创作 + 构建期几何/渲染双烘焙 + `.glb` 零割裂融合”北极星，完成文档全面重组：新建 [Docs/README.md](README.md)（权威层级）、[TechnicalDesign.md](TechnicalDesign.md)（六大核心方案深度分析）；删除 3 份过期/易致跑偏文档（`Need.md`、`StageG.md`、`Development.md`，保留于 Git 历史）；重写 [AGENTS.md](../AGENTS.md)（11 条硬红线（含禁止过度防御性编程）+ 四阶段自我纠偏协议 `A1`–`A7`）、[HaniyaEngine.md](HaniyaEngine.md)、[Roadmap.md](Roadmap.md)（`M0 → M6/v1.0 → Post-1.0`）、[ImplementationPlan.md](ImplementationPlan.md)、[HANDOFF.md](HANDOFF.md) 与 [README.md](../README.md)；为冻结与待升级契约补齐状态头。仅改文档，未改代码、未重跑构建。

### 当前诚实成熟度台账（`M3` 收盘，按 [HaniyaEngine.md §06](HaniyaEngine.md) 评级）

| 能力域 | 实际等级 | 真实证据与缺口 |
| --- | :---: | --- |
| `Engine/{Base,Schema,World,Platform,Gpu,Text,Assets,Import,Content}` | **可用实现** | 零 Lua 依赖底座（含 `binding 3` 存储图像与 `useStorage`），已端到端接进 v2 独立迷你游戏 `Starter` 并通过 `build-c4` 与 `build-vk` 全部测试（数量见本页第一条） |
| `Engine/{Render,Renderer}` | **可用实现（`M3` 收盘）** | 多渲染目标、模板与混合、延迟着色、自定义投影、射线与读回、LOD、分块剔除与合并绘制（`M3-H`、`M3-C`）；开放 `VertexLayout` + 局部更新、8 种像素格式/`Cube`/`2DArray`/RT/Storage、通用 `GpuBuffer`、完整 PBR 槽、管线状态、`displacementBounds`、双层 Slang、升级版 `PassGraph` + 声明式 `GraphicsPass`/`ComputePass`/离屏命名 RT 与默认 HDR/AgX/Bloom/IBL/雾/LUT 氛围底座，双 GPU VVL + 同步校验零错误；程序纹理、点线图元、镜像环绕、第二套 UV 与常用 glTF 材质扩展已接入；抗锯齿、阴影设置与渲染缩放，并在 `StylizedBay` 中端到端使用。点光与聚光阴影、环境光遮蔽、多渲染目标与遮挡剔除待 `M3-H` |
| v2 TypeScript 运行时与 `.d.ts` | **可用实现** | `Engine/Script/` + QuickJS-ng v0.18.0 + 单一来源严格 `.d.ts` + `haniya scripts`（原生 `tsc` + `esbuild`）+ 热重载零泄漏/回滚；数学与几何库、`CanvasTexture`、素材加载、资源释放、手柄/触摸/窗口/声音控制与可调预算；事件、改键、文字输入、`haniya profile`、`haniya test` 与 `haniya preview` |
| 项目级 C++ 原生扩展与 `Packages/` | **基础实现** | `M1-D` 纯 C11 ABI + C++20 薄包装 + 动态库加载/卸载已在 `ExtensionTests` 与 `Starter/Extensions/starter_ext` 落地；ABI 2 可返回缓冲区并注册 GPU 算子与导入器，ABI 3 可收发事件，ABI 4 的内容算子可以接收其他内容，ABI 5 的系统可以读写世界位置、网格与数据，ABI 6 可以读写骨架与姿势；可选包已有物理（`M4-B`）与骨骼动画（`M4-C`），其余在 `M4` 继续 |
| v2 `player` 运行、键鼠/音频/2D 原语与独立打包 | **可用实现** | 开发包无需编译器即可新建、打包与校验，录制可在发行版中回放（`M3-E`、`M3-F`）；Vulkan `player`、`haniya v2` 无窗口观察、`haniya pack` 与 `Samples/Games/Starter` 全流程实测通过（见 [M1Report.md](Contracts/M1Report.md)）；原生 Ubuntu 硬件与人工可见窗口长时手测仍未测；自定义着色器在打包后不可用（`M3-D`） |
| 构建期双烘焙（几何 + Shader-to-Texture/IBL/LUT）与零开销发行包 | **可用实现（`M3` 收盘）** | 静态生成器从发行版剥离，运行 0 次；着色器全部预编译，运行时编译 0 次；贴图、材质、天空与调色可以烘焙；`StylizedBay` 与 THAW 的发行包实测（[M3Report.md](Contracts/M3Report.md)）。缺口：静态光照烘焙归 `M4-O` |
| 统一桌面编辑器（含与 `.glb` 同构拖动） | **未开始（`M5` 后置）** | 旧 v1 编辑器已冻结 |
| 旧 v1 单场景路径（5 样例 + `Export.py`） | **🔒 已冻结参考** | 仅作历史回归对照，**不得计入 v2 可用进度**，待 `M6-D` 清理 |

- **方向纠偏（文档，2026-12-17，[D-006](Decisions/D-006-OpenCoreAndTypeScript.md)）**。基于 `b893365` 源码审计（`Engine/` 共 24,475 行；`Engine/GameAPI` Lua 绑定 3,914 行且仅接入 `Apps/ModuleCommand.cpp`，未接入 `player` 或编辑器；`Samples/Games/*.lua` 共 247 行；`Render`/`Renderer` 契约封闭；本地 26 个 `build-g6/g7*` 跑分目录但尚无 v2 可玩游戏），正式确认四项纠偏决定：
  1. v2 唯一主力语言改为 **TypeScript**（构建期执行 + 轻量嵌入式 JS 运行时）+ **C++20 项目级原生扩展** + **Slang**，取代 [D-001](Decisions/D-001-GameLanguage.md) 并冻结 Lua；不维护多套正式脚本 API。
  2. 架构收束为**精简开放内核 + `Packages/` 可选扩展包**，修订 [D-004](Decisions/D-004-ProceduralAuthoring.md)。
  3. **暂停 P02 批量内置几何算子，冻结旧 v1**，执行手册重排为 **`M1`–`M6` + `Post-1.0`**。
  4. 完整人工桌面编辑器后置至 **`M5`**；`M1`–`M4` 聚焦 AI 无窗口闭环与轻量实时预览。

- **4.2 · P01 Milestone 1（`b893365`，已沉淀内容图底座，Lua 绑定随后冻结）**。补齐 `render::MeshData::tangents`、`ContourSet`、`FileReader` 文件审计、`Request` 时钟/运行态/tick 审计、按槽位与 recipe 缓存去重、`deriveAssetId`、`Services::registerOperators`/`readFile`、Lua `api.operator`/`api.gen` 链式构造与 64 位种子（`ContentBindings.cpp` 新增 1,499 行）。`Engine/Content` 与 `Engine/Render` 改动保留；`Engine/GameAPI` 的 Lua 绑定自 D-006 起冻结，不再继续扩展或补充 Lua 版 P02。此前交接记录 `build-c4` 54/54、`build-vk` 76/76，本次文档修订未重跑构建。

- **P02 · 带孔轮廓和直线拉伸**。采用固定哈希的 earcut.hpp 2.2.4，ISC 许可随 Tools、Editor 安装。原生验证凹面、孔洞、绕序、面积、体积、法线、UV 和几何边闭合。Cutout 的 Vulkan 拾取命中徽章和外壳，两个孔均为空；自交输入被拒绝，旧图和选取保持不变。用法及输入限制见 [GameAPI](Contracts/GameAPI.md)。

- **4.2 · P02 首批**。Street 的手写顶点表改为 7 个生成节点。新增三次贝塞尔带状网格、双输入网格合并、按同位置面积加权平滑法线。Windows RTX 固定种子 2024，第 31、91 步迁移前后颜色哈希分别保持 `1babac3df2418a87`、`57d9b9983a0d6791`，信号、道路、导引线拾取 ID 为 5、1、16。Stage3Demo 120 步回放通过。Windows Release 双关 54/54、仅 Vulkan 76/76、双后端含 SDL GL 80/80。P02 的其它算子和性能对照仍在计划内。

- **4.2 · P01 首批**。[内容图与 Lua 示例](Contracts/GameAPI.md)支持静态及加载时声明、种子、来源、派生身份、输入校验、增量求值和活实例重绑。Foundry 的 3D 箱体与 2D 标牌在同一进程完成无效参数 → 修复 → 还原，旧画面、未编辑物体、实例颜色与拾取验证通过。原生 dynamic 已测试按 tick 求值，运行时调度与 Lua 动态发布留给 P05。尚无 C03 磁盘缓存或 C08 静态剥离。

- **阶段 4 · C02**。按计划独立推进无设备导入，保留 G05-F 异机验收。统一内容输出、PNG、静态层级 glTF/GLB、WAV 和 [contentc](Assets.md) 已落地。Windows Release 双关 build-c4 53/53，安装后 NoOpenGL 检查 3 个程序、44 个映射。测试覆盖 21 个仓库样例、外部依赖与错误定位、严格模式、共享网格与镜像层级、导入和程序化构造逐字段比较。

- **阶段 G · 仍待异机验收**。截至 `11d003c`，Windows UHD 770 和 RTX 4070 SUPER 共 130,734 帧、24 轮全功能预算通过。分离法线流后 UHD 的 S2 全功能 GPU P50 从 18.34 降至 15.26 ms。RTX 共同画质 12 个采样点颜色、ID、来源零错配。见[最终测量和硬件复现](Contracts/RenderBenchmark.md)。
- **退出与回退**。阶段 G 固定巡游（原 `StageG.md` 已归档至 Git 历史）完成改灯、站名修改、Slang 第 2 行错误定位、保留最后有效画面、修复、保存、重开与独立包回放。Windows 两套独立 Valley 包按 GL → Vulkan → GL 均在第 293 tick 获胜。Windows 77/77、73/73，[Native 12/12](https://github.com/TodayYueC/HaniyaEngine/actions/runs/49787922795)，其中 Ubuntu llvmpipe 已运行独立包。Intel GL、AMD S2 复选和原生 Linux 硬件仍未证实，保留现有默认值。

- **P6 · Windows UHD 770**。按需读取阴影级联，缩小默认上传环，四场景 17,430 帧、12 轮全部通过预算。S1 GPU P99 从约 30.7 降到 11.6 ms，S2 设备本地峰值从 460.05 降到 444.05 MiB。修正 GL 的透明混合、不透明写入及背景量化，RTX 共同子集 S2 起点仍有 91 个拾取 ID 不同。详见[数据和复现](Contracts/RenderBenchmark.md)。Intel GL、AMD 的 S2 同画质复选、原生 Linux 硬件与完整退出演示仍缺证据，G05-F 暂不切换。

- **本轮 S2 优化收尾**：紧凑顶点、16/32 位索引、内置无光照变体和配对附件诊断已实现。[实测与复现命令](Contracts/RenderBenchmark.md)。优化前后 Vulkan 起点一致；跨后端颜色、ID 仍有差异，最新六轮 AMD GPU P50 中位数 Vulkan 9.83 ms、GL 8.40 ms。阶段 G 仍在进行，未切默认，未恢复 C02。

- **P6 跨后端诊断**：`Tools/RenderPairs.py ... --adapter 0 --scenes 2 --attachments` 在正式计时外采集 GL/Vulkan 的颜色和 ID。`build-gp6-cross` 第 0/8/60/119 帧分别有 65/62/65/214 个 ID 不同，起点 8765 个 RGB 差异中仅 41 个同时存在 ID 差异。后续分别定位遮挡深度与同一物体的采样、混合，不将同后端全量/增量一致误报成跨后端等价。

- **P6 S2 追加实验**：无顶点色时每顶点 48 → 32 字节，保留全部位置、法线和 UV 精度。`build-gp6-compact` 全功能交替测量，两设备起点图与优化前一致，本地堆各减少 27,812,192 字节。`build-gp6-compact-repeat` 用 `Tools/RenderPairs.py ... --adapter 0 --scenes 2 --repeats 6` 追加两组轮换。AMD 的 GL / Vulkan 增量 CPU 中位数 3.23 / 1.23 ms，GPU 8.40 / 9.91 ms。跨后端起点仍不完全相同，GPU 仍落后，不通过 G05-F。下一步分离顶点与片元成本并复查深度、纹理采样和混合差异。

按旧架构 A1 与执行手册 P1 推进的历史记录：阶段 1、阶段 2、阶段 3 已完成。2026-12-16 起按 [D-003](Decisions/D-003-ModernRendering.md) 插入阶段 G（原 `StageG.md` 已于 2026-12-17 归档至 Git 历史）。G05 为非默认候选，暂不切换默认。阶段 4 的 C01 已完成，C02 暂停，半成品存在 git stash 中，在 G05 之后恢复。

- **G05 候选进行中，默认切换未通过**。Windows Release，`build-ga-vk` Vulkan Player + 工具 70/70，`build-gc-vk` 另开 Vulkan 编辑器和模块命令 73/73，`build-gd6-dual` 旧桌面双后端 71/71。测试名不同，详见各目录 inventory.json 及 results.xml，不能按总数宣称功能相同。Vulkan 两组已启用 1.4.370 校验和同步校验。共享 v1 模拟、输入带、CPU 适配、独立游戏 HUD；Vulkan 离屏按 FrameKey 异步取颜色、ID、深度，过期拒绝。编辑器用 SDL3 + ImGui Vulkan，游戏拾取不含 UI；支持会话、试玩、截图和反馈。变换手柄、父子层级拖动和撤销复用原 Studio 测试。仍需同画质复选、完整交互及退出演练。
  - [模块观察与兼容构建](Contracts/Dependencies.md)。`ModuleCommand` 在同一进程定位 Street 信号和 Transit 车站/列车，错误 Slang 保留旧图，修复只影响目标像素，ID 和深度不变。`build-gd-sdlgl` 不用 Vulkan、raylib、GLFW，59/59，两个 SDL Player 共用输入、HUD、回放和音频。GL 兼容能力不含 Slang 转译、阴影或 PBR；不可据此替代同画质对照。`build-gd2-tools` 双关 51/51。回退点 `a5a78d7`。
  - `Tools/RenderPackages.py build-ga-vk build-ga-vk/metrics`：Vulkan Player 5,622,784 字节，空场景 ZIP 2,882,503，Valley ZIP 3,021,369；三个新进程烟测（含退出）分别 1326/762/745、1209/833/893 ms。Valley 独立 ZIP 烟测且第 293 步获胜，Orchard、Valley、Glide 三个 `Win*` 通过，旧 ZIP 仍能校验。发现 MSVC 的 SDL 断言路径后通过 SDL_ASSERT_FILE 去除，`Tests/NoOpenGL.py build-ga-vk build-ga-vk/clean-game` 通过。运行程序不链接 Slang，构建期烘焙并校验必需变体。回退点 `a90e0c2`。
  - `3b1cb75` 发行复测，`build-gc-vk` 与 `build-gd6-dual` 的 `ship-metrics/sizes.json`：Vulkan / 旧 GL 的 Player 为 5,626,880 / 1,846,272 字节，空包 ZIP 2,884,656 / 845,577，Valley ZIP 3,023,524 / 984,424。`--startup` 从进入程序到首次呈现返回（不是显示器扫描输出），空场景三次 Vulkan 986/557/559 ms、GL 333/200/196 ms，Valley 分别 618/617/614 和 239/207/207 ms。候选包更大且启动更慢；不能用稳定帧性能代替这项对照。
- **G04-P5/P6**：法线贴图、镜像 UV、线性光 mip 和缩小采样、跨帧目标、管线热替换、设备重建与取消测试已落地。`build-gp5-validation/SOURCES.txt` 记录本地隔离 loader 和校验层的来源摘要。早期双后端 Rhi 上传 P95 有一次 8.26 ms 超限，未改阈值，隔离复测连续三轮及后续完整回归通过。
  - [36 组、56,241 帧及 24 组 GPU 阶段测量](Contracts/RenderBenchmark.md)。Vulkan 24 轮总 P99 达标，AMD S1 一轮 CPU 和两设备 S4 各一轮卡顿超标。同画质、Linux、原 UHD 770、重载后全过程图像证据不全，仍不满足 G05-F。
  - [P6 定位回测](Contracts/RenderBenchmark.md)：共享未变化绘制数组，后台过滤 mip 并回收旧像素，按积压和剩余帧数调度上传。S1 六次 60 秒、S4 六次 120 帧各项预算通过。34 个采样点增量与全量精确匹配。配对诊断中 AMD 的 S2 GPU 仍比 GL 慢，跨后端起点图有差异。`Tools/ProbeSlangGL.py` 以 Slang 2026.24.1、`glsl_330` 请求编译 Street 的 glow 和渲染器包装，实际顶点/片元输出 460/450，依赖存储缓冲和非一致索引，不能在 GL 3.3 直接复用。
- **G04-P4** 新增有界后台队列与事务式纹理替换，等上传票据完成后在帧边界切换。`TextureQueue` 覆盖损坏、背压、分帧预算、过期、取消、退出及不同内容重绑。回退点 `f18f050`。
  - `build-gd1-base` Release 13/13。初版流读取 S4 最后一批到第 1320 帧才可见，改只读映射后 RTX 单轮仍卡 5 帧。再将普通帧上传拆为 8 MiB 后，`Tools/RenderTrials.py ... --scenes 4 --backends 1 0` 在 `build-gp4-split` 测三轮，六轮均在第 119 帧（从 0 起）完成第 40 批，批次摘要一致。RTX P99 6.25/5.83/5.95 ms，卡顿 0/0/0；AMD 18.80/19.51/20.39 ms，卡顿 0/1/0。该轮已包含 P5 法线与 mip 工作区代码，不替代最终干净构建复测。
- **G04-P3** 第 32 盏局部灯触发全灯回退并统计溢出簇，0/31/32/64 灯与全灯参考逐像素相同，`build-gd2-vk` Renderer 两设备通过。回退点 `a0127e5`。
  - `build-gp3-lights`：S1 固定 120 帧，`RenderTrial 0 1 . <文件> 120` 分别用 `--stages`、`--no-shadows`、`--unlit`、`--all-lights` 诊断。AMD 首 30 帧 GPU 中位数 10.68、6.08、1.75、61.48 ms。全功能与全灯起点两设备均逐字节相同，正常负载无溢出。逐帧批内近到远排序虽将 AMD GPU 中位数从约 9.6 降至 6 ms，CPU 约增加 3 ms，RTX 总中位数从 3.45 增至 6.48 ms，未合入。UHD 770 和 Linux 硬件未复测；深度预通道等额外实验尚无结论。
- **G04-P2** 按唯一资源版本准备，缓存绑定资源库；常驻槽区分世界、实体代次和子网格范围。仅对连续快照应用变化集，跳帧和旧帧重新核对。次视口独立排序透明项，保留拾取 ID。回退点 `94c1dc6`。
  - Vulkan 复用视图批次、剔除和间接参数缓冲，标准字形共享四边形；只追加的图集在旧帧完成时允许局部上传，否则保留独立版本。放弃录制会使常驻状态失效。`build-gd2-vk` Release 58/58，含 2000 标签、重复材质槽、丢弃列表、纹理矩形边界测试。`build-gp2-batch` S3 绘制 2002 → 3，RTX / AMD 单轮 P99 9.29 / 13.03 ms；两设备四场景起点与 P0 均零差异，非全程画质验收。S4 AMD 75.65 ms 仍超标。
  - `build-gd1-base` 12/12，Vulkan Renderer、Stage3DemoVulkan 和 GL FrameRender、Stage3Demo 通过。`build-gp2-slots` 两设备四场景固定序列各一轮，8 张起点图与 P0 逐字节一致。S3 总 P99 为 RTX 13.41 / AMD 19.66 ms，RTX 常驻更新中位数 0.042 ms。S4 两设备仍有卡顿，不能据单轮切换默认。
- **G04-P1** 新增 `FrameExtractor`，静态记录按身份复用，增量刷新变换、样式、材质引用及顺序。资源发布、网格拓扑或成员变化保守回全量，旧帧保留。回退点 `0fec771`。
  - `build-gd1-base` Release 12/12，`IncrementalFrame` 对照静止、只移相机、500 移动、全变、写指针、重排、换父、销毁复用、资源回滚、跨世界与旧帧拾取。两设备四场景 `build-gp1-probe` 起点颜色与 `build-gp0-fixed` 逐字节相同。RTX 单轮 S3 同一程序 `Tools/RenderTrials.py ... --fixed --scenes 3 --backends 1 --repeats 1` 有无 `--full-extraction` 对照，`build-gp1-{full,fast}` 提取中位数 29.06 → 8.24 ms，中位重建 104756 → 500，总帧中位数 56.80 → 38.72 ms，仍超标。
- **G04-P0** 新增[分项测量、采集与重算](Contracts/RenderBenchmark.md)。`build-gp0-probe` 固定 120 帧单轮诊断，RTX 4070 SUPER 的 S3 总 P99 62.57 ms，GPU 1.29 ms，提取 35.80 ms（排序 17.74 ms），常驻更新 14.99 ms。每帧 104756 条实例，测量线程最多 109047 次 C++ 分配。`build-gp0-fixed` 另存三轮共 36 组固定相位和 timings.json，不替代墙钟验收。回退点 `dc98515`。
- **G04-D6** 新增[产品开关与构建入口](Contracts/Dependencies.md)，保留旧默认。Vulkan Player、编辑器、像素观察和发行闭包尚未接入；配置明确拒绝不支持的组合。回退点 `06b29f8`。
  - 双后端 `build-gd6-dual` Release 图形测试 64/64；两个已知 AMD 失败均已修复。
  - Windows Release：`build-gd6-player` 和 `build-gd6-editor` 关闭工具、测试、Vulkan 及另一产品，分别构建安装 `Player`、`Editor`；双关请求 Player 配置失败。`build-gd2-{tools,vk,gl}` 49/49、57/57、58/58。单后端 `RenderTrial` 运行 S3 三帧，含五帧预热，GL 和 Vulkan 相位一致，缺失后端请求均被拒绝。此处不作性能结论。
- **G04-D4/D5** `haniya_operations` 和 CLI 共用无设备检查、提案、回放，桌面入口注入像素服务。SDL 视频事件、窗口用途和 Vulkan loader 分开。回退点 `42ff1d8`。
  - Windows Release，`ctest --test-dir build-gd2-tools -C Release -j 4 --output-on-failure` 49/49，`build-gd2-vk` 57/57。`python Tests/OfflineCommand.py build-gd2-tools/Release/haniya.exe build-gd2-gl/Release/haniya.exe` 比较状态、提案和错误；五个示例的 `assets` JSON 与 D1 旧工具逐项一致。双关闭安装目录两个程序均通过 NoOpenGL。Platform 覆盖无 loader、多窗、中文输入、焦点和 DPI 事件；Window 验证真实呈现及普通窗口拒绝交换链。
- **G04-D2/D3** 资产检查与打包已脱离 raylib。`cmake/Decoders.cmake` 固定 stb、cgltf、dr_libs 及校验和，兼容实现共享编解码器。`game_package` 同时构建 `player` 和 `assetpack`，单独构建 Player 不再构建工具。回退点 `e0f9a90`。
  - 双关新目录 `build-gd2-tools` Release 34/34，安装 `--component Tools` 后 `Tests/NoOpenGL.py` 检查通过；请求 Game 明确失败。`python Tests/AssetPack.py build-gd2-tools/install/assetpack.exe build-gd1-gl/Release/assetpack.exe` 比较 Valley、空场景引用和摘要，覆盖失败回滚；原工具生成的 `legacy-valley.zip` 经 `Tools/Export.py verify` 通过。GL 单独构建 `game_package` 并安装 Game 通过；图形 Export 测试还需完整桌面构建。
  - 整数 PCM WAV 已从 raylib 移到现有 RIFF 检查路径。新旧实现均通过 `Tests/Audio.py` 的 8/16/24/32 位样本与截断对照。
- **G04-D1 构建与测试基线**：[复测命令与快照格式](Contracts/Dependencies.md)。Windows MSVC Release，独立目录 `build-gd1-{base,tools,gl,vk,dual}`，桌面组开启图形测试。基础 11/11、双关 31/31、GL 55/55、Vulkan 36/38、双后端 60/62。关 GL 时缺 `assetpack`、`haniya`、`player`、`HaniyaEngineDesktop` 和原 25 项测试，双关不等于已交付工具。快照与执行记录见各目录 `inventory.json`、`results.xml`。Linux 与无 GL 安装包未验证。
  - AMD Radeon(TM) Graphics 32.0.12033.1030 上 `Rhi` 的 `dispatch(0xFFFFFFFFu)` 预期越界却提交成功；`Renderer` 的非拾取蓝色实例在 (50,89) 读到 RGB (1,0,0)。未改动的 `8fe6f96` 单独构建复现两项失败，日志 `build-gd1-control/Testing/Temporary/LastTest.log`。未因此改变默认后端或恢复 C02。
  - `Rhi` 已修复：AMD 的 X 上限为 4294967295，RTX 4070 SUPER 为 2147483647，Y/Z 均为 65535。改用每轴真实上限加一，无法表示的溢出由合成限值覆盖，不向 GPU 提交巨大负载。`ctest --test-dir build-gd2-vk -C Release -R "^Rhi$" -V` 两设备通过，校验层不可用。
  - `Renderer` 已修复：空阴影图不再向着色器传越界的描述符索引。独立存在标记保留零号槽语义。`ctest --test-dir build-gd2-vk -C Release -R "^Renderer$" -V` 两设备均读回 (43,43,255)，原像素、拾取、阴影和文字断言通过。
- **G04 已完成测量，暂不切换默认后端。** [完整数据、误差和复测命令](Contracts/RenderBenchmark.md)。Windows S1–S4 共 36 组、21,846 个正式帧，另有 24 组 GPU 分阶段采样。S3 两块 GPU 都超出预算，UHD 770 的 S1、S4 也超标。保留 OpenGL 默认路径。网格版本缓存局部包围盒，GL 支持距离场文字和相邻画布合批。双后端回归 61/61，关闭 OpenGL 37/37。Linux 性能和无 GL 发行包未测。
- **G03 已通过 Windows 本地验证** [渲染器](Contracts/Renderer.md)、[文字](Contracts/Text.md)：
  - **新模块。** `haniya_renderer` 用 `haniya_gpu` 绘制 `Frame`，包括：
    - 顶点拉取，一个管线可画任何网格；
    - 实例化合批；
    - PBR 标准材质，帧内全部光源参与计算；
    - Slang 自定义材质，编译失败保留旧版本，未编译时回退并报告；
    - 画布、多视口、半透明；
    - `R32Uint` 的 ID 通道。
  - **测试。** R08 的 FrameRender 用例已移植到 `Renderer` 测试，并新增负缩放、双面、缺 UV 与法线、alpha 遮罩、包装错误和目标检查。两块 GPU 全部通过，校验层与同步校验均为零。
  - **示例游戏。** Street 与 Transit 不改项目文件，在新渲染器上通过 `Stage3DemoVulkan`。Street 的 `glow` 材质增加了 Slang 版本。
  - **常驻场景与剔除。** 实例数据常驻 GPU，只复制变化的槽位。剔除在 GPU 上进行：视锥测试加确定性前缀和压缩，每批一次间接绘制。1 万实例在 Release 中从录制到完成为 1.5 ms（RTX 4070 SUPER）和 2.6 ms（UHD 770）。
  - **RHI 补充。** 新增 `clearRect`、`describe`、`CommandList::release`，开启 `shaderDemoteToHelperInvocation`。此前已为 G03 补充间接绘制、整数目标、视口、正面朝向和混合模式。
  - **渲染图与后处理。** 通道声明读写；无人读取的通道会被裁掉；临时纹理跨帧入池，生存期不重叠的共用一张。用户效果（Slang `effect(uv)`）在线性 3D 图像上依次运行，画布在效果之后绘制。R08 的效果用例已移植。
  - **级联阴影。** 第一盏投射阴影的平行光使用三级联深度图集：纹素对齐，沿光线延伸到所有投射者，3×3 PCF 加法线偏移。走同一套 GPU 剔除；遮罩纹素不投射阴影。
  - **分簇光照。** 每台相机 16×9×24 个簇，由计算着色器分配点光与聚光，每簇最多 31 盏。两种相机下都与遍历全部光源的参照逐像素一致，每个通道最多相差 1。
  - **2D 合批。** 材质随实例记录，同一网格区间、同一管线的相邻条目合成一次有序的实例化绘制；画布精灵和半透明物体也能合批。
  - **文字（D-005）。** 新模块 `haniya_text`：FreeType 生成距离场字形，HarfBuzz 整形，Noto Sans 回退到 Noto Sans SC。`core.Label` 由 `Labels` 转成普通网格，使用距离场图集材质（新增材质标志 `unlit`、`distanceField`），所以剔除、画布层序、合批与拾取都直接复用。
  - **文字回归。** Windows Release 双后端 61/61 通过。RTX 4070 SUPER 和 UHD 770 各 4440 个采样点的 GPU ID 与 CPU 拾取一致。已验证回退链失效、资源配额恢复后重试与 Editor 字体及许可安装。
  - **G03 完成。** 点光与聚光阴影、内置色调映射与辉光、细粒度屏障列为后续步骤。
- **G02 已通过 Windows 本地验证** [RHI](Contracts/Gpu.md#g02--rhi)：
  - **异步提交与多队列。** `submit` 立即返回时间线票据。适配器有独立的计算族、传输族时分别使用，否则共用图形队列。跨队列的读写依赖，由每个对象记下的“最后使用”和“最后上传”自动等待。
  - **自动屏障。** 列表只记录自己对纹理的首次和最终布局，提交时由衔接命令缓冲补上布局转换和全局屏障，因此多线程录制无需协调：4 个线程录制 4096 个相互重叠的绘制，与单线程结果逐字节相同。
  - **上传环。** 常驻映射，按先进先出方式重用。初始数据、缓冲区和纹理的逐级上传都经过它。任何提交之前都会先提交待上传批次。环满时等待最早的区段。3 MiB 数据可以经过 1 MiB 的环。
  - **延迟释放。** 句柄立即失效，对象和无绑定槽位等到相关提交都已完成、并且销毁前打开的列表都已关闭后才释放。
  - **新增能力。** 采样器、多级纹理、无绑定资源表（纹理、采样器、存储缓冲区）、计算管线、`copyBuffer`、带适配器头和校验的管线缓存、显存预算、GPU 计时。源码拆成 4 个文件。
  - **验收。** 越界、重复释放、在途释放、上传与绘制竞态（8 帧不等待交替改写同一缓冲区）都有用例。每帧上传 4 MiB 时，P95 帧时间不超过中位数的 2 倍：NVIDIA 0.24/0.37 ms，Intel 0.48/0.64 ms。
  - **校验层终于实际运行。** 本机连资源管理器都是提权的，因此没有改注册表，而是从源码构建 Khronos 加载器，打开其官方选项 `LOADER_USE_UNSAFE_FILE_SEARCH`，只供测试使用（`HANIYA_VULKAN_LOADER`）。所有 GPU 测试在两块 GPU 上校验层与同步校验都是 0 个错误、0 个警告。临时去掉衔接屏障时，同步校验立即报告冲突。校验层还发现缺少 `shaderDrawParameters`，已修正。“有加载器、无驱动”的情况也首次测到。
  - **Intel 差距。** G01 时 Intel 上比 NVRHI 慢 0.2–0.3 ms，原因是自写 RHI 总在核显冷频率下先跑。预热并交替顺序后，GPU 时间相差 0.003–0.04 ms，提交到完成相差 0.01–0.05 ms，结果写入 D-003。
  - **检查结果。**
    - 完整构建（开启图形测试，要求校验层生效）58/58；只开 Vulkan 的构建 34/34；基础构建 10/10。
    - WSL GCC 12：基础构建 10/10，GameAPI 通过，新源码编译无警告。
  - **未完成。** 尚未实现 `VK_EXT_descriptor_heap` 后端；列表间的全局屏障留待 G03 渲染图细化；Linux 仍只做了编译检查。
- **G01 已通过 Windows 本地验证** [平台层、GPU 设备与着色器编译](Contracts/Gpu.md)：
  - **新模块。** 新增 `haniya_platform`（SDL3 窗口与输入）、`haniya_gpu`（Vulkan 1.3 薄 RHI，基于 volk 与 VMA）和 `haniya_shaders`（Slang 编译为 SPIR-V）。所有版本都按 SHA-256 固定，不需要安装 Vulkan SDK。
  - **CMake 拆分。** 构建分为核心、`cmake/Vulkan.cmake` 和 `cmake/Legacy.cmake` 三部分。`HANIYA_RENDER_OPENGL=OFF` 时整套 raylib、ImGui 编辑器和旧工具都不获取、不构建；`NoOpenGL` 检查了 38 个二进制的导入表，都没有链接 GL。
  - **两块 GPU。** RTX 4070 SUPER 和 UHD 770 都完成了离屏实例化绘制、深度测试和读回。各类失败都返回可读错误且不崩溃：版本或特性不满足时，逐台列出原因；找不到加载器时，返回 `gpu.unavailable`；Slang 错误定位到源码的行和列。
  - **交换链。** 能呈现、缩放、最小化后恢复，输入事件翻译正确。
  - **RHI 选型。** 与 NVRHI 对照后继续使用自写 RHI，结果写入 [D-003](Decisions/D-003-ModernRendering.md)：两者出图逐像素一致；工作负载代码 43 行对 82 行；CPU 录制持平或更快；NVRHI 不支持 descriptor heap。Intel 上提交到完成慢约 0.2–0.3 ms，列入 G02。
  - **检查结果。** WSL GCC 12 编译新模块无警告；依赖守卫已覆盖新模块。
  - **未完成（G02 已补上前两项）。**
    - 本机会话以管理员权限运行，Vulkan 加载器会忽略层路径环境变量，所以校验层没有实际运行。
    - “装了加载器、但没有驱动”的情况同样无法模拟。
    - Linux 只做了编译检查。
- **程序化创作与构建优化复核（文档，2026-12-16）** 新增 [D-004](Decisions/D-004-ProceduralAuthoring.md)：
  - **内容模型。** 创作调用返回不可变的内容描述，由本机代码批量求值并按摘要缓存。生成器有 `static`、`load`、`dynamic` 三种生命周期，默认 `static`，构建期审计输入。
  - **统一通路。** 生成内容、导入资产与手工编辑共用身份、覆盖、来源、依赖、渲染、物理与编辑器。
  - **创作标准库。** 2D 与 3D 同等覆盖：曲线、轮廓、参数化建模、CSG、散布、地形、材质、矢量绘制、粒子、动画、后处理。
  - **构建优化。** 去重、保留成员映射的合批、LOD 与 meshlet、分区、纹理压缩、Shader 预编译、碰撞、可选烘焙、剔除，每项都可开关对照。
  - **计划。** 执行手册阶段 4 重排为 C、P、O、E 四条线：P01–P05 程序化，O01–O02 优化（取代原 C07），E01 三种做法的效率一致性与真实场景对比，E02 独立 Agent 对比 Three.js 的创作效率。阶段 5 编辑器、阶段 6 工作包与阶段 7 发行同步加入对应验收。
  - **尚未做。** 本条只改了文档，还没有实现。
- **渲染方向修正（文档，2026-12-16）** [D-003](Decisions/D-003-ModernRendering.md) 取代 D-002 的“保留 raylib”结论：
  - **架构。** 自有薄 RHI `haniya_gpu`，Vulkan 1.3+ 为主力后端，平台层改用 SDL3，着色器统一用 Slang。OpenGL 退为构建期可剔除、需要显式开启的兼容渲染器。
  - **raylib 拆解。** 窗口与输入改用 SDL3；图像、音频和字体改为直接使用 stb、miniaudio 等；模型改用 fastgltf。
  - **计划。** 执行手册插入阶段 G（G01–G05），C02 移到 G05 之后，并改用成熟库。A01、A11、Roadmap、Development 和 Pipeline 契约已同步修改。
  - **实测设备。** 本机 RTX 4070 SUPER 支持 Vulkan 1.4.351，同机 Intel 核显支持 Vulkan 1.3.293，作为高低两档实测设备。
  - **尚未做。** 本条只改了文档，还没有代码和性能数据。Vulkan 主力地位的最终确认取决于 G04 的实测。
- **C01 已通过 Windows 本地验证** [导入器接口与依赖读取](Contracts/Assets.md)新增基础构建模块 `haniya_assets`，不含窗口、设备或第三方库。所有输入经带根目录的读取器访问：越界、链接、只差大小写的拼写都会被拒绝，并记录实际读取与查找过的路径。导入器只接收字节并列出引用和子资源。内置 v1 场景、glTF、GLB、OBJ、MTL、图像与音频签名、Lua、GLSL 和缓冲区。`<文件>.meta` 保存稳定资产 ID、导入设置和子资源 ID，重新扫描时保留已有 ID 并报告增删。依赖读取器一次给出全部错误，每条都指向引用方的文件与字段，并提供正向、反向索引及传递闭包。资产检查、模板复制和 `assetpack` 现在共用同一结果，导出清单升为格式 2 并记录依赖表，由独立的 Python 读取器复核。`haniya_assets` 命令行工具无设备列出引用。Windows 上大小写不符原本会被静默接受，Audio 测试据此修正。完整构建（开启图形测试）54/54，基础构建 10/10；WSL GCC 12 基础构建 10/10、GameAPI 通过，且无警告。F03 用例全部通过。
- **阶段 3 退出演示 已通过 Windows 本地验证** 两个游戏只由工程文件组成，由不含游戏代码的宿主运行。`Samples/Games/Street` 有一个 Lua 模块和一个 GLSL 着色器：生成带车道线的路面，四个信号灯循环变色，十二段导引线每步摆动，`glow` 动作把信号灯切到自定义着色器。`Samples/Games/Transit` 是纯 2D 线路：全部实例都在画布上，由正交相机观看。运行中修改线路并热重载，列车保留所在段和进度，改走新线路。两者都完成以下验证：
  - 录制，暂停，在帧上拾取对象，经 `core.Origin` 查到生成它的模块、系统和脚本行；
  - 在独立的无窗口会话中从文本回放，结果一致；
  - 改脚本的候选版本报告模块失配和首个差异 tick，只改着色器则只报告着色器绑定；
  - 开启图形测试时，GPU 拾取与 CPU 一致，发光着色器明显更亮；未编译时回退为标准光照并被报告；纯 2D 帧开关 3D 逐字节相同。

  玩法没有新增任何引擎命令。为让回放重做运行中的线路修改，`Recording` 增加了宿主变更（`Recorder::change` 与回放回调），未修改游戏接口。完整构建（开启图形测试）53/53，基础构建 9/9；WSL GCC 12 基础构建 9/9、GameAPI 通过，演示与后端在 `-Wall -Wextra -Wshadow` 下无警告。

- **R09 已通过 Windows 本地验证** [回放、状态摘要与来源查询](Contracts/Replay.md)在基础构建中新增按系统独立的种子随机流和状态摘要。摘要按槽位顺序覆盖实体层级、组件、随机流和排队事件；缺少 `hashValue` 的组件只比较数量，并明确标出。`Recorder` 记录种子、步长、系统顺序、输入、各 tick 摘要，以及模块源码和导入资产的绑定，以纯文本保存。`replay` 回放时定位首个差异 tick 和不同的部分，契约版本、步长、系统增删与顺序、模块和资产绑定的变化逐项列为失配，并标明是重新绑定。`compareRuns` 在每个系统后比较两次运行，指出首个分歧的系统、实体和记录字段。`core.Origin` 记录实体来自哪个源对象或哪段代码，Lua 生成与 v1 场景装载都会写入，`originOf` 和 `instancesOf` 可双向查询。Lua 新增 `ctx:random`。DigestTests 覆盖随机流、摘要、录制解析错误、回放失配、运行对照与来源查询；GameAPI 测试中，改过的 Lua 脚本在第 50 步分歧，并定位到 `walk.move` 的 `walk.Walker.x`。完整构建 52/52，基础构建 9/9；WSL GCC 12 基础构建 9/9、GameAPI 通过，且无警告。

- **R08 已通过 Windows 本地验证** [渲染后端与可编程管线](Contracts/Pipeline.md)新增 `haniya_framerender`，以 raylib 实现 `Device`，公开头不含 raylib 类型。材质可指定自定义着色器与 4 个参数，实例带 4 个参数，`core.Canvas` 把实例放入 2D 画布通道，`core.Lens` 增加视口与绘制顺序，Lua 均可读写。着色器编译失败时报告用户代码行号并保留旧程序，未编译的着色器回退为标准光照，缺失的后处理被跳过，名称都记入统计。矩阵、色调、参数和拾取编号作为逐实例属性，1 万个参数各异的实例一次调用约 0.5 ms，原先按参数分段需 1 万次调用、约 50 ms。FrameRender 在隐藏窗口中验证：GPU 拾取与 CPU 拾取在非边缘像素上一致；遮挡、透明、不可拾取项可解释；移动实例后像素随之移动；后处理可开关且不影响拾取；纯 2D 帧开关 3D 逐字节相同；两个镜头画入各自视口。后端选型见 [D-002](Decisions/D-002-RenderBackend.md)，保留 raylib。完整构建 51/51，基础构建 8/8；WSL GCC 12 基础构建 8/8、GameAPI 通过，新后端在 `-Wall -Wextra -Wshadow` 下无警告。

- **R07 已通过 Windows 本地验证** [渲染快照与命中表](Contracts/Frame.md)从世界和资源提取不可变帧，绘制项按材质、网格和范围合批，同时保留各自的实体与矩阵，混合项从远到近排列。CPU 拾取与绘制共用同一份数据，`resolve` 对删除、槽位复用、换网格、换材质和网格改版本的旧命中返回 `frame.expired`。资源改为共享的不可变数据并支持暂存替换，`DeviceCache` 按句柄和版本缓存设备对象，旧版本等进行中的帧画完才销毁，关闭窗口前全部释放。FrameTests 在 100 扇窗合批后点中原窗，基础构建 8/8，WSL GCC 12 同样通过。真实后端适配在 R08 接入。

- **R06 已通过 Windows 本地验证** [网格、材质、灯光与实例](Contracts/Render.md)新建只链接 World 的 `haniya_render` 并进入基础构建。网格、纹理、材质的校验路径指向具体元素，资源以代次句柄管理，在事务中创建，提交前不可见，回滚后不留字节和句柄。`core.MeshInstance`、`core.Light`、`core.Lens` 由组件描述绘制、灯光和视图。旧 glTF / OBJ 读取经 `importModel` 转成同一描述。Lua 新增 `ctx:mesh`、`ctx:texture`、`ctx:material`、`ctx:model` 和三个引擎组件的读写，资源随该步命令提交生效，失败整体回滚。Street 测试由单个脚本生成道路并放置外部模型，在资源建好后注入十六种错误，世界和资源都恢复为空。

- **R05 已通过 Windows 本地验证** [游戏模块](Contracts/GameAPI.md)新建 `haniya_gameapi`，项目用 Lua 文件声明组件和系统，不改 C++。组件以定长记录存入世界，系统按 [R02](Contracts/Schedule.md) 的规则排序，批量查询以列数组读写，整批校验后才写回，未声明写入的修改会报错。每个模块一个沙箱 VM，带内存、指令和命令预算。热重载在提交前完成编译、注册、调度校验与状态迁移，任何失败都保留旧版。GameAPITests 覆盖 1 万实例批量写入（约 2.1 ms/tick）、坏字段带文件行号与实体槽位的诊断、模块循环、预算超限和七种重载失败。Lua 改为按 C++ 编译以异常展开。语言对照试验结论为沿用 Lua 5.4，见 [D-001](Decisions/D-001-GameLanguage.md)。WSL GCC 12 同样通过 GameAPI 测试。

- **R04 已通过 Windows 本地验证** [v1 示例模块](Contracts/V1Game.md)把默认玩家、收集、胜负、固定 HUD 文本和触发音效写成新世界上的普通系统，引擎核心不再需要这些名字。新的 `haniya_v1next` 与旧参考程序逐字段比较五个场景和五条回放，场景、tick、事件、接触、姿态与脚本指标全部相同。纯 2D 运输游戏只链接 Systems，无 player、无 v1 组件，运行中改线并动态生成包裹，两次运行一致。物理新增一步位移以保持旧舍入顺序。播放器与编辑器仍用旧 Simulation，Glide 脚本仍经旧 Lua 接口，R05 接管。

- **R03 已通过 Windows 本地验证** [物理、相机、精灵与音效](Contracts/Systems.md)新建只链接 World 的 `haniya_systems`。旧版扫掠与分离轴算法移植为按句柄的静态代理和运动学滑动，静态集合按世界矩阵自动重建。相机跟随句柄并在目标失效时报告一次，精灵姿态在物理之后计算，音效请求经 `AudioQueue` 去重。调度器新增层级读取。SystemsTests 覆盖运行中增删碰撞体、删除相机目标、碰撞后动画、父节点销毁和同 tick 双墙只播一次。基础构建 5/5，WSL GCC 12 同样通过。旧玩法尚未改接，R04 处理。

- **R02 已通过 Windows 本地验证** [固定步与调度](Contracts/Schedule.md)加入整数累积的固定步时钟、按 tick 采样的动作、隔步交付的事件、带临时令牌的命令缓冲和按声明排序的系统。整组命令在叠加视图上校验后才应用，任何失败都不改世界并停止模拟。ScheduleTests 验证两次运行和按动作记录重放逐 tick 一致、改一个输入后首个差异落在第 7 tick，以及循环、写冲突、越权、跨步令牌、子树销毁后引用、成环父子和事件过期的诊断。基础构建 4/4，WSL GCC 12 同样通过。

- **R01 已通过 Windows 本地验证** [运行时世界](Contracts/World.md)新建 `haniya_world`，只依赖 Base 并进入基础构建。槽表代次、稠密组件池、最小池驱动的查询与批量片段、按需变换缓存和子树销毁均已实现。WorldTests 覆盖首中尾删除、同槽复用、跨世界、查询中结构修改被拒及异常解锁、限额、剪切拒绝、两万层链条与十万实体写入。基础构建 3/3。旧 Scene 与玩法尚未迁移到新世界，R03、R04 接入。

- **主线复核** F01 至阶段二联合验收的“Windows 工作区验证”均在含未提交编辑器改动的工作区进行。这批改动后已放弃，未进入主线，新编辑器在 T 阶段重做。主线 c0ba315 本地 Windows Release 开启图形测试 40/40，GitHub 双平台四项 CI 均通过。

- **CI 修复** 74a0b91 已通过 Ubuntu 编译，Panels 拖动预览断言失败。将只读来源区移到原有字段之后，避免改变位置输入框的布局。保留全部断言，本地 Windows Panels 已通过。c0ba315 双平台四项 CI 均通过。

- **阶段二联合验收 已通过 Windows 工作区验证** AuthorWorkflow 从新进程重开 2D 和 3D 覆盖，验证逆序重建、同字段冲突、确认后重建、删除和提取记录往返。Windows 39/39。D08 旧提交 Linux 编译报错已改为显式字符串比较，c0ba315 双平台复验通过。未接管旧编辑器保存。

- **D08 已通过 Windows 工作区验证** [文件恢复与来源](Contracts/Journal.md)覆盖四个子进程中断点、外部第三版保护、竞争写入、v2 来源查询及现有检查器的只读来源。专项 4/4，完整 38/38。未做断电或人工界面验收。D06、D07 双平台四项 CI 均通过。

- **D07 已通过 Windows 工作区验证** [作者会话](Contracts/Session.md)已验证隔离预演、原子接收、撤销重做、过期拒绝与模拟竞争发布。完整 37/37。发布器仍为受控测试实现，文件恢复和设备接入另验。

- **D06 已通过 Windows 工作区验证** [字段覆盖](Contracts/Overrides.md)已验证 2D 与 3D 三方冲突、显式保留、重绑、删除、提取与引用替换。完整 36/36，当前仅内存候选快照。

- **D05 已通过 Windows 工作区验证** [生成集合](Contracts/Generation.md)已验证 100 扇窗和 100 块地块的逆序生成、跨生成器隔离、重复键及失败回滚。完整回归 35/35。D03 双平台四项 CI 均通过。

- **D04 已通过 Windows 工作区验证** [层级](Contracts/Hierarchy.md)支持两万层迭代解析、保持世界变换重挂、子树实例与引用重映射。完整 34/34，恢复工作区后专项 2/2。

- **D03 已通过 Windows 工作区验证** [v1 副本迁移](Contracts/Migration.md)与 v2 读取器已接入。五场景重复迁移、双遍引用、未知组件、非法映射与失败不发布通过。完整 33/33，补充映射检查后重跑 Migration 和单场景 Glide 通过。旧行为暂存 legacyV1。D01、D02 的双平台四项 CI 均通过。

- **D02 已通过 Windows 工作区验证** [组件注册表](Contracts/Schema.md)提供变换、显示和项目自定义字段描述，含默认值、数值范围、覆盖限制和未知负载保留。Identity 与 Schema 2/2，完整 32/32。F06 双平台四项 CI 均通过。

- **D01 已通过 Windows 工作区验证** [身份索引](Contracts/Identity.md)支持场景与资产、成员键、别名、移动与强弱反向引用。独立 Identity 及完整 31/31 通过。F05 双平台及 F06 双平台基础库 CI 已通过。

- **F06 本地 Windows 已验收** 基础与完整 CI 已分开。空场景播放器三次进程耗时 1084、494、561 ms，峰值 70.6–70.9 MB，无改动构建 3.05 秒，基础 2/2。F04 的 GitHub 双平台作业通过。新版 CI 待远端验证，未批准切换默认实现。

- **F05 已通过 Windows 工作区验证** [v1 兼容入口](Contracts/V1.md)与 CLI 对照通过，五场景、五回放、脚本摘要和错误字段均已检查。完整回归 30/30。两条命令路径目前仍共享 v1 核心。

- **F04 已通过 Windows 工作区验证** [公共值类型](Contracts/Base.md)支持四种独立 ID、带代次句柄、Tick、错误字段输出和只读字节切片。非法字符、零 ID、跨类型比较、溢出与越界已测。独立 2/2，完整 29/29。

- **F03 已通过 Windows 工作区验证** [导出测试](../Tests/Export.py)现生成嵌套、重复引用的 glTF 缓冲区，对照颜色及 ID、解包回放、缺失、截断、越界、损坏与原包保护。纯归档和图形两种路径通过，完整回归 29/29。

- **F02 已通过 Windows 工作区验证** [基础目标和依赖规则](Contracts/Dependencies.md)已建立。全新 build-leaf 无第三方获取，独立测试 2/2，完整构建 29/29。统一静态运行库设置后两种配置均重新构建并复测 Base 与 Dependencies。

- **F01 已通过 Windows 工作区验证** [基线脚本](../Tests/Baseline.py)与[复测契约](Contracts/Baseline.md)已交付。图形 ON 连跑两次，五个样例行为一致，两次完整 CTest 和 Valley 解包通关通过。将预期速度改为 221 时准确报告 Glide.speed61 实际为 220 并返回失败。报告位于本地 build-doc-audit/base1.json、base2.json。Linux 待复测。

在 `8ca878c` 加本地编辑器等在制修改（后已放弃）的工作区，Windows x64 Release 开启图形测试后 CTest 27/27 通过。另用 Valley 副本验证嵌套外部缓冲区、画面与对象 ID、解包启动、通关回放和缺文件失败保护。详见历史 P1 基线记录（保留于 Git 历史，编号映射见 [执行手册](ImplementationPlan.md#mapping)）。本次没有复测 Linux、独立目标机或编辑器人工操作。测试集合与下方历史记录不同。

## 完成度复核

| 能力 | 当前判断 | 仍需的证据 |
| --- | --- | --- |
| 工程、层级、编辑与历史 | 基础实现。旧界面仍有两套入口 | 统一工作区、复杂场景编辑、跨 DPI 和实际用户任务 |
| Lua、模拟与回放 | 基础实现。单场景脚本和预设规则 | 自定义组件、创建销毁、非预设玩法、模块重载与迁移 |
| 图形、动画、碰撞与音效 | 基础实现。基础明暗、图集、简化碰撞和短音效 | 复杂材质、骨骼角色、动态物理、流送和真实项目性能 |
| 资产与发行 | 基础实现。导入子集、单场景打包、清单校验 | 语义完整的重导入、增量编译、独立设备与渠道验证 |
| AI 感知及事务 | 基础实现。像素、实体、回放和提案 | 合批实例、资产与源码追踪、冲突恢复、完整无人值守任务 |
| 特定 CLI 派发 | 原型。仅模拟进程验证 | 经授权的真实请求、失败恢复、回复与保存 |
| 混合创作、场景编译、开放渲染、完整商业生产 | 目标设计，未评级 | [代表项目和分级条件](Roadmap.md) |

## 代码基线 73d3782 的操作

- **项目管理**：启动 `HaniyaEngine.exe`，从空白 2D、空白 3D 或四个示例创建独立工程。支持打开 `project.haniya`、最近项目、添加场景和设置入口。编辑器左上角可返回项目管理。
- **场景编辑**：默认简洁模式支持点选、移动、缩放、旋转、改色、撤销和重做。3D 直接拖动保持高度，移动跟随目标时固定编辑视角。F9 切换专业停靠布局。
- **玩法与运行**：支持场景层级、相机跟随、60 Hz 模拟、基础碰撞、触发器、关卡目标、Lua 脚本、事件音效、输入录制和回放。播放器独立于编辑器，可导出原生游戏包。
- **协作与审查**：圈选提交会保存意见、场景快照、截图、局部裁图和可见对象。简单改色、缩放等由本机规则生成提案；其他请求默认留在本地队列，用户授权后可交给 Codex CLI。提案可对比、保留或拒绝，保留后仍需保存。
- **不打开编辑器的接入**：外部工具可用 `haniya describe` 查询命令，用 `haniya inbox <场景路径>` 读取任务，也可校验场景、预演修改和执行回放。截图、拾取等图形命令仍需要图形环境。

## 资源支持与边界

- 2D：PNG、JPEG、BMP、TGA、GIF；GIF 只读取首帧。
- 3D：GLB、glTF、OBJ 静态几何。glTF 可读取内嵌或相对路径的二进制缓冲区；OBJ 不支持外部 MTL。不能据此推断已支持完整材质、骨骼或动画。
- 音频：WAV、MP3、Ogg Vorbis、FLAC。当前面向短音效，单文件上限 8 MiB、10 秒，输入为 8–192 kHz 单声道或立体声，混音输出为 48 kHz 立体声。

## 历史验收记录 · 73d3782

- Windows Release 构建成功，CTest **28/28 通过**。已安装独立编辑器预览包并检查项目管理界面。此结果对应上方代码基线，不代表后续提交自动通过。
- Codex 派发使用本地模拟进程测试。验收机器未检测到真实 CLI，尚未验证登录后的实际请求与回复。排队不等于已发送。
- 本轮未完成 Linux 实机复测、glTF 外置缓冲区从导入到解包运行的完整验收，也没有与其他引擎同场景的性能对比结论。

复测命令（仓库根目录，Windows）：

```powershell
cmake -S . -B build -DHANIYA_GRAPHICS_TESTS=ON
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --output-on-failure -j 3
```

## 下一轮验证重点

1. 固定旧工程、事务、回放、GPU 对象 ID 和包体结果。补齐外部缓冲区解包运行、错误输入与双平台验证。
2. 在 2D 地块与 3D 街区验证重排、重导入和人工覆盖，要求可从命中对象反查来源。对照冷构建和局部重建。
3. 实测统一工作区里导入、拖动、审查、保存、重开和冲突恢复。将平台无关的提案协议与具体服务商适配器分开验证。

## 维护约定

每轮交付时更新本页的日期、已验证代码基线、可用功能、限制、验收结果和下一步。区分已实现、模拟验证和真实环境验证，不用估算百分比代替验收。历史变更通过 Git 追溯。

相关文档见[总体设计](HaniyaEngine.md)、[路线图](Roadmap.md)、[编辑器规范](EditorDesign.md)、[外部协作协议](AgentFeedback.md)和[构建与命令](../README.md)。
