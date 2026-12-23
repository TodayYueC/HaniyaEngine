# M2 里程碑门禁复盘报告（`M2Report`）

**日期**：2026-12-23
**状态**：`M2-A`–`M2-I` 全部完成，停在 `M3` 之前，等待第 12 轮审查。
**结论**：退出样例在真实环境中跑通，[Roadmap](../Roadmap.md) 中 `M2` 的退出门槛全部满足。有三处没有完全达到或没有测到，写在第 3 节与第 8 节：与 Three.js 相比仍有核心缺口；UHD 770 在 1080p 默认画质下不到 30 帧；桌面锁屏，中文输入法与鼠标锁定未能在真实窗口中验证。

---

## 1. 任务与提交

| 任务 | 主要提交 | 内容 |
| --- | --- | --- |
| `M2-A` | `da94689` | 开放顶点布局、纹理格式与通用 GPU 缓冲 |
| `M2-B` | `f7ec752`、`807e080`、`038bdc3` | 双层着色与完整 PBR 材质 |
| `M2-C` | `6b430b1` … `96625ee`，审查修复至 `1321161` | 声明式 Pass、Compute 与默认氛围 |
| `M2-G` | `45667d9` | 放开运行时上限，手柄、触摸、窗口与声音控制 |
| `M2-D` | `f252258` | `CanvasTexture`、数学库、几何原语 |
| `M2-E` | `485b0f6` | 第一批主流格式与完整 glTF |
| 第 10、11 轮审查修复 | `a22ae1b`、`c980a06`、`edaf0a7`；`697959a`、`9dc6e55` | Ogg、查询写回、资源释放；页序与声道、`Device.cpp` 拆分 |
| `M2-H` | `f66b18f` | 抗锯齿、阴影设置、渲染缩放、显示插值 |
| `M2-I` | `044c16e` | 事件、改键、文字输入、性能查询、自动测试、调试画线 |
| `M2-F` | `37b9338`（预览窗口）、`e75cd68` 与 `dc4b7c3`（引擎修复）、`07e3665`（拆分）、`8dd8a91`（样例与 AI 闭环测试） | 预览窗口、`StylizedBay` 与本报告 |

## 2. 退出门槛逐条核对

样例是 `Samples/Games/StylizedBay`（海湾灯节）：驾船在海湾里收回 7 盏漂走的灯笼，躲开礁石，送到灯塔码头，点亮灯塔后天色转为黄昏。有标题、计时与最佳成绩、暂停菜单、画质设置和改键。撞上礁石会丢掉最后一盏灯笼，可以再去取回。

![标题画面](../Images/StylizedBay/title.jpg)
![航行](../Images/StylizedBay/sailing.jpg)
![送达、终幕、黄昏与暂停菜单](../Images/StylizedBay/evening.jpg)

| [Roadmap](../Roadmap.md) 与手册要求 | 结果 | 证据 |
| --- | :---: | --- |
| 程序化建筑 | 达到 | `buildings.ts`、`places.ts`：房屋、码头、灯塔、彩旗全部由代码生成 |
| 导入 `.glb`，共享同一风格光影 | 达到 | 船、灯笼、木桶、木箱；导入材质与程序化物体使用同一个 `toon` 着色器、IBL、阴影与雾 |
| `CanvasTexture` 招牌 | 达到 | `signs.ts`：中英文招牌、横幅与图标 |
| 自定义 `sky` 与 IBL | 达到 | `sky.slang`，环境光由它生成，随天色变化 |
| `vertex` 水面与风吹草 | 达到 | `water.slang`、`toon.slang`；影子与拾取同步变形 |
| `light` 风格化着色 | 达到 | `toon.slang`：分层明暗与冷暖阴影，支持多盏灯 |
| 深度描边 | 达到 | `outline.slang`，`beforePost`，由 TAA 平滑 |
| 10 万 Compute 粒子 | 达到 | 100,000 个空中微粒，另有 9,000 个水花 |
| TS 自绘界面 | 达到 | `hud.ts`、`menu.ts`；中英文按系统语言切换 |
| 抗锯齿、手柄与鼠标锁定 | 达到 | TAA 默认开启，菜单可换。手柄映射由模拟输入验证，**实体手柄与真实窗口中的鼠标锁定未测** |
| 热重载 | 达到 | 见第 4 节 |
| 校验层零错误 | 达到 | 样例与全部 Vulkan 测试，开启同步校验 |
| 能玩且有明确目标 | 达到 | `bay.test.ts` 只用动作按键从标题玩到终幕再重开，共 3 个测试 |
| 只用公开接口 | 达到 | 只有 TS 与 Slang。途中发现的引擎问题都在引擎中修复，见第 6 节 |
| 与 Three.js 无核心自由度缺口 | **部分达到** | 见第 3 节 |

## 3. 与 Three.js 核心能力对照

「有」表示已实现并有测试；「没有」的项目都已在 [D-009](../Decisions/D-009-CapabilityFirst.md) 或执行手册中登记。

| Three.js 能力 | HaniyaEngine | 说明 |
| --- | :---: | --- |
| `BufferGeometry`、自定义属性、局部更新 | 有 | 任意顶点布局；点、线、三角形 |
| 基本体、曲线、轮廓拉伸 | 有 | 倒角、细分、CSG 按计划放在 `M4` 的扩展包 |
| 层级、透视与正交相机、多相机与视口 | 有 | `setParent`、`Lens` |
| `InstancedMesh` | 有 | 相同网格自动合批并在 GPU 上剔除，不需要专门的类 |
| `BatchedMesh`（不同网格合批） | 没有 | `M3-H` |
| Standard 材质与 Physical 的清漆、折射率、高光 | 有 | sheen、anisotropy、iridescence 在 `M3-G`，透射在 `M4-H` |
| `MeshToonMaterial` 等风格材质 | 有 | 用 `light` 钩子自由编写 |
| `onBeforeCompile`、`ShaderMaterial` | 有 | `vertex`、`surface`、`light` 钩子自动带上阴影、实例化、拾取、雾与 TAA 运动向量 |
| `RawShaderMaterial` | 有 | `Raw` 着色器；自写顶点变换没有运动向量（`M3-H`） |
| `CanvasTexture`、`DataTexture`、立方体与数组纹理 | 有 | 另有 `renderTexture` 把着色器画成贴图 |
| 3D 纹理 | 没有 | `M3-H` |
| 视频纹理、压缩纹理 | 没有 | `M4-G`、`M3-G` |
| 平行光、点光、聚光、环境光、IBL | 有 | 光照贴图与探针在 `M3-J`，矩形面光源在 `M4-H` |
| 平行光阴影 | 有 | 级联，参数可调 |
| 点光与聚光阴影 | 没有 | `M3-H` |
| 雾与自定义雾 | 有 | `fog` 钩子 |
| `EffectComposer`、泛光、色调映射、LUT、FXAA、TAA、MSAA | 有 | `setRenderPipeline`、`setAtmosphere`、`setRenderSettings`；关闭的效果不占 GPU |
| SSAO、景深 | 没有 | `M3-H`、`M4-H` |
| `WebGLRenderTarget` | 有 | 命名离屏目标，可按比例缩放 |
| 多渲染目标、模板、像素读回 | 没有 | `M3-H` |
| Compute（WebGPU 后端） | 有 | 存储缓冲、存储纹理、间接绘制 |
| `Raycaster` | 部分 | TS 可对网格求射线；对整个场景求射线在 `M3-H`。命令行可按像素拾取到源码行 |
| 骨骼、蒙皮、形变与 `AnimationMixer` | 没有 | `M4-C` |
| `GLTFLoader`、`OBJLoader`、`RGBELoader` 与常用图片 | 有 | FBX、KTX2、Draco 在 `M3-G` |
| `GLTFExporter` | 没有 | `M3-D` |
| `Audio` | 有 | 总线、淡入淡出、变调、左右声像 |
| `PositionalAudio` | 没有 | `M4-E` |
| `LOD` | 部分 | 可用代码切换；自动生成在 `M3-C` |
| WebXR | 没有 | 不在 `v1.0` 计划内 |

**结论**：几何、材质、着色、程序纹理与后处理上，TS 与 Slang 的创作自由度与 Three.js 相当。**仍算核心缺口的有**：点光与聚光阴影、骨骼与形变动画、多渲染目标、3D 纹理、模板、像素读回、整个场景的射线查询。因此手册中「无核心自由度缺口」一条**部分达到**，剩余部分由 `M3-H` 与 `M4-C` 补齐。

## 4. 预览窗口

`haniya preview Samples/Games/StylizedBay`，用法见 [Script.md](Script.md) 第 13 节。

| 实测（1280×720） | RTX 4070 SUPER | UHD 770 |
| --- | ---: | ---: |
| 着色器重载（引擎内） | 353 ms | 355 ms |
| 脚本重载（含 `tsc` 与 `esbuild`） | 1,374 ms | 1,417 ms |
| 从保存到新画面 | 着色器 1.6–2.6 s，脚本 2.6–3.3 s | 同左 |

写错着色器时保留上一个可用版本，画面上显示文件、行列与原因：

![着色器写错时的画面](../Images/StylizedBay/preview-error.jpg)

## 5. AI 闭环实录

由 `Tests/StylizedBay.py` 自动执行，已加入 CTest（`StylizedBay`），全程没有窗口，只用 `haniya v2` 命令：

1. **截图**：运行 60 步，保存画面。
2. **拾取与追溯**：每隔 16 像素拾取一次。点在海面上，得到成员 `sea`、材质 `water`、系统 `bay.build` 与源码 `src/places.ts:36`。
3. **修改**：把 `water.slang` 的水色改成红色并重新编译。
4. **验证改动**：海面上 168 个取样点全部变色。
5. **验证没有影响别处**：陆地、船、房屋与天空的 300 个取样点只有 1 个变化超过容差，来自泛光带出的少量红光；录制回放一致。
6. **异常情况**：写错的着色器返回 `water.slang` 的行号，画面保持上一个可用版本；换回原着色器后，画面与最初逐像素一致。

## 6. 样例推动的引擎修复

- 同一步内可以多次替换同一个网格、材质或贴图，也可以替换本步刚创建的。原来会报错。
- `createMaterial` 与 `replaceMaterial` 可用 `from` 从已有材质（包括导入模型的材质）开始，只改几个字段。
- 一个列表里画多帧、第二个相机又有半透明物体时，绘制计划的缓冲区过早销毁。修复前样例第一帧就会报错；回归测试在两张显卡上通过。
- `sky` 与 `fog` 着色器可以从 TS 选用。

## 7. 性能

**`StylizedBay` 标题画面，1920×1080，GPU 中位数（ms）**：

| 设置 | RTX 4070 SUPER | UHD 770 |
| --- | ---: | ---: |
| 抗锯齿关闭 | 0.99 | 32.9 |
| `fxaa` | 1.13 | 37.2 |
| `msaa` 2 / 4 / 8 | 1.32 / 1.39 / 1.70 | 43.5 / 48.3 / 63.8 |
| `taa`（默认） | 1.34 | 53.1 |
| `taa` + `msaa: 4` | 1.70 | 63.4 |
| `taa` + `renderScale: 0.5` | 0.59 | 21.6 |
| `renderScale: 2` | 3.10 | 120.7 |
| 阴影关闭 | 0.83 | 30.4 |
| 阴影 4 级 × 2048 | 1.14 | 42.1 |

- 每帧 CPU 约 1.9 ms 与 2.5 ms。
- UHD 770 上 1280×720 开 TAA 约 33 ms，刚好 30 帧。
- **未达到**：UHD 770 在 1080p 默认画质下只有约 19 帧，需要在菜单中把渲染分辨率降到 50%。最贵的是不透明与半透明绘制，其次是运动向量（9.7 ms）与 TAA 合成（5 ms）。
- 通用测试场景的各档耗时与误差见 [Renderer.md](Renderer.md)。

UHD 770 的画面与独显一致：[截图](../Images/StylizedBay/title-uhd770.jpg)。

## 8. 真实窗口验证与未测项

| 项目 | 结果 |
| --- | --- |
| 改键后关闭重开仍生效 | 通过：真实 `player` 窗口，以窗口消息按键，重开后新键有效、旧键无效 |
| 热重载与报错叠层 | 通过，两张显卡 |
| 中文输入法与候选框位置 | **未测**：测试时桌面处于锁屏，窗口得不到键盘焦点。文字与候选事件由自动测试覆盖 |
| 鼠标锁定 | **未测**：原因同上 |
| 高刷新率显示器上的平滑移动 | **未测**：两台显示器都是 60 Hz。插值由不限帧率的截帧序列验证 |
| 实体手柄与触摸屏 | **未测**：没有设备 |
| 原生 Ubuntu 硬件 GPU | **未测**：CI 使用软件驱动 |
| 打包后的 `player` 运行 `StylizedBay` | **不支持**：`player` 不含着色器编译器，启动时报 `missing player shader`。构建期预编译属于 `M3-D`，本次没有提前做；样例目前用 `haniya preview` 运行 |

## 9. 架构债与下一步建议

1. **UHD 770 的开销**：运动向量把可见几何再画一遍。`M3-C` 的 LOD 与 `M3-H` 的遮挡剔除会直接减少这部分；建议 `M3-F` 用本样例的 1080p 数据做前后对比。
2. **着色器之间不能共用代码**：雾的函数在 `sky` 与 `fog` 中各写一份，波浪在 Slang 与 TS 中各写一份。已登记到 `M3-H`。
3. **脚本不知道显卡与帧时间**，不能自动选择画质。已登记到 `M4-H`。
4. **每帧缓冲区与半透明重排**：见 [Renderer.md](Renderer.md) 的已知限制。
5. **素材在 CPU 上保留两份**：`M3-E`。
6. **Intel 上的全局内存屏障**：`PassGraph::execute` 的规避办法有效，但成因未确认。

## 10. 素材来源与许可

- `Props/*.glb` 由 `Art/make_props.py` 在 Blender 中生成，`Sounds/*.wav` 由 `Art/make_sounds.py` 合成。两者都是本项目原创，随仓库以 MIT 协议发布，可以再分发。
- 样例没有使用任何外部模型、贴图或录音。文字使用引擎已登记的 Noto 字体，见 [ThirdParty.md](../../ThirdParty.md)。

## 11. 纠偏警报

- **A1 · 文件膨胀**：`Device.cpp`（1,287 行）、`Session.cpp`、`V2Command.cpp`、`V2Host.cpp`、`SmoothingTests.cpp` → 按职责拆分。
- A2–A7 未触发。

## 12. 最终验证

| 检查 | 结果 |
| --- | --- |
| `build-c4` 全部测试 | 71/71 |
| `build-vk` 全部测试，`-j1`，校验层与同步校验 | 108/108，0 错误 0 警告，309 s |
| `StylizedBay` 测试在 UHD 770 上单独运行，开启校验层 | 通过 |
| `BuildTs.py --check`：`Starter`、`StylizedBay` | 通过；`StylizedBay` 已加入 `ScriptTypecheck` |
| WSL GCC 12 `-Wall -Wextra -Wpedantic -Werror` 语法检查 | 通过；`TextTests` 与 `ScriptLimitsTests` 因单独编译时缺少 CMake 定义与选项而无法用此脚本检查，由 CI 覆盖 |
| `PackV2.py --verify` 打包 `Starter` | 通过：`player.exe` 9,364,992 B，ZIP 4,657,721 B，28 个文件 |
| 发行 `player` 中的调试画线 | 没有 |
| `build-*` 目录 | 31 个，没有新增 |

`Starter` 与第 11 轮基线（8,902,656 B、4,466,401 B）相比，`player.exe` 增加 5%，ZIP 增加 4%，来自抗锯齿、事件、改键与文字输入。GitHub CI 结果以 Actions 页面为准。
