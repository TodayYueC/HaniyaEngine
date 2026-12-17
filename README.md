# HaniyaEngine

HaniyaEngine 是面向人和 AI 协作的原生 2D / 3D 游戏引擎，项目源码采用 [MIT](LICENSE)。
**当前为 0.1 开发预览，处于 v1 冻结 → v2 重构期，尚未达到商业发行标准。**

- **当前实际可运行（v1，已冻结作参考）**：可编辑单个旧格式场景、用受限 Lua 编写行为、通过回放和 GPU 对象 ID 检查画面，并导出旧版独立播放器与场景包（见下文命令）。
- **当前活跃主线（v2，依据 [D-006](Docs/Decisions/D-006-OpenCoreAndTypeScript.md)）**：**精简开放内核（C++20 / Vulkan 1.3 / SDL3 / Slang）+ TypeScript 主力创作语言 + C++ 项目级原生扩展 + 可选扩展包**。按 **M1（最小可玩闭环）→ M2（Three.js 级开放渲染）→ M3（构建期前移与零开销发行）→ M4（扩展包与统一编辑器）** 垂直切片推进。v2 尚未接入 `player` 与编辑器。

**参与开发 / Agent 接手**请先读 [交接文档](Docs/HANDOFF.md) 与 [D-006](Docs/Decisions/D-006-OpenCoreAndTypeScript.md)，再看 [执行手册](Docs/ImplementationPlan.md)。

| 想做什么 | 从哪里开始 |
| --- | --- |
| 核对已经实现和验证的范围 | [当前进度](Docs/Progress.md) · [资产支持范围](Docs/Assets.md) |
| 编辑、试玩或接入 Agent | 下方构建步骤 · [协作协议](Docs/AgentFeedback.md) · [游戏编程](Docs/GameDevelopment.md) |
| 理解设计与取舍 | [总体设计](Docs/HaniyaEngine.md) · [引擎架构](Docs/Architecture.md) · [编辑器设计](Docs/EditorDesign.md) |
| 构建和分发 | [场景编译与发行](Docs/Build.md) · [依赖与授权](ThirdParty.md) |
| 参与开发 | [路线图与验收](Docs/Roadmap.md) · [贡献与技术选型](Docs/Development.md) |

## 构建与运行

需要 CMake ≥ 3.24、Python ≥ 3.9、C++20 编译器。默认桌面应用使用 OpenGL 3.3；离线工具不需要图形或音频设备。
首次配置联网下载 SHA-256 固定的依赖。Windows 使用 VS 2022 的 C++ 桌面开发工具：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHANIYA_GRAPHICS_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
build\Release\haniya.exe edit Samples/Harbor.json
build\Release\player.exe Samples/Harbor.json
```

Ubuntu 24.04：

```sh
sudo apt install build-essential cmake python3 libasound2-dev libx11-dev libxrandr-dev libxi-dev libgl1-mesa-dev libxinerama-dev libxcursor-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DHANIYA_GRAPHICS_TESTS=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/haniya edit Samples/Harbor.json
./build/player Samples/Harbor.json
```

无图形环境时关闭 `HANIYA_GRAPHICS_TESTS`，或使用 Xvfb + Mesa 运行。

渲染正在迁移到 Vulkan（[D-003](Docs/Decisions/D-003-ModernRendering.md)）。GPU 测试需要支持 Vulkan 1.3 的驱动，没有合适的 GPU 时自动跳过。常用选项如下，详见 [GPU 设备](Docs/Contracts/Gpu.md)：
- `-DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=OFF`：仅工具，支持 `haniya inspect`、`simulate`、`assets`、检查、回放和 `assetpack`，不生成可玩包；
- `-DHANIYA_RENDER_OPENGL=OFF -DHANIYA_BUILD_PLAYER=ON -DHANIYA_BUILD_EDITOR=ON`：Vulkan 候选 Player 和编辑器。使用 SDL3、ImGui Vulkan 和预编译着色器，不需要 raylib 或 GL。省略两个产品开关时只提供工具、离屏观察和测试；
- `-DHANIYA_BUILD_GL_COMPAT=ON`：额外构建 SDL3/glad 的 `player_gl`。独立配置、能力限制和模块观察语法见[产品构建契约](Docs/Contracts/Dependencies.md)；
- `-DHANIYA_VULKAN_LAYER_PATH=<目录>`：让测试加载 Khronos 校验层，并开启同步校验；
- `-DHANIYA_VULKAN_LOADER=<vulkan-1.dll>`：测试专用的加载器，在管理员会话中也能加载校验层；
- `-DHANIYA_PROFILE=ON`：开启 Tracy 性能分析；
- `-DHANIYA_RHI_TRIAL=ON`：构建与 NVRHI 的对照程序。

## HaniyaEngine 编辑器

Windows 双击 `build\Release\HaniyaEngine.exe`，Linux 运行 `./build/HaniyaEngine`，
进入项目管理，可从空白 2D、3D 或示例新建，打开 project.haniya，管理最近项目、场景和入口。左上角可返回项目管理。示例副本在 `Examples` 目录，第一次
创建后不会在重新编译时覆盖。`cmake --install build --config Release --component Editor --prefix out/Editor`
可生成包含启动程序、命令行工具、可编辑示例和许可证的独立编辑器目录。

以下操作对应代码基线 `73d3782`。该版本仍有两套界面，首次打开进入简洁模式。
[新版交互规范](Docs/EditorDesign.md)已取消模式分级，下面的 F9 和启动参数仅供使用旧版时查阅。

- 在画面中点选物体并拖动。底栏可改大小、旋转、换色、复制或删除；完成表示取消选择，
  不会自动写盘。未选中时点“添加”创建物件。改动后左上可撤销或重做，右上保存。
- 同目录存在同名 `.replay.json` 时可点“看演示”，拖动进度条到任意时刻，再点“接着玩”接管。
  “试玩”从头开始，WASD 移动。无演示文件时仍可编辑和试玩。
- “圈选写意见”支持在编辑、演示或试玩画面中画圈。提交后，简单改色、缩放可在本机生成提案。
  其他任务默认排队，显式开启 Codex 后可直接派发。写回 `proposal.json`
  后，编辑器空闲时自动进入左右对照，保留后仍需保存。详见[外部协作协议](Docs/AgentFeedback.md)。
- F9 或右上角按钮切换简洁 / 专业模式，保持选择之外的编辑历史。默认记住上次模式。
  可用 `haniya edit Samples/Valley.json --simple` 或 `--pro` 指定模式。

**专业模式**下，拖动面板标签停靠、合并标签页或在
主窗口内浮动，拉动边界分配空间。Window 菜单可开关面板和重置布局。退出时记住布局，
个人设置与项目分离。Ctrl+Space 放大或恢复视口；Ctrl+1、Ctrl+2 显示 Assets 和 Console。
2D 场景用滚轮以指针为中心缩放，中键平移，Home 复位。游戏逻辑尺寸仍为 960×540。
`haniya editor-shot Samples/Valley.json editor.png` 默认截图简洁模式。可追加 `--simple player`、
`--pro player` 或 `--demo 135` 查看选中态、专业模式、演示指定时刻。截图尺寸 1440×900，
不修改个人布局或场景。详见[编辑器设计规范](Docs/EditorDesign.md)。

- 左侧层级树可搜索、折叠、右键操作。拖动节点或 Shift+单击新父对象挂接，
  U 解除挂接，P 选中父对象。挂接和解除时保持世界位置和朝向。
- R 切换旋转环，3D 下用 X/Y/Z 选择世界轴，2D 固定 Z。沿屏幕顺时针拖动增加角度，
  Ctrl 吸附到 15°。`haniya editor-shot Samples/Harbor.json rotate.png tower rotate`
  可直接检查当前对象的旋转工具。预览游戏时 R 仍用于重开。
- G 切换移动手柄，T 切换尺寸手柄。拖动彩色轴沿单轴调整，拖动中心可在屏幕平面
  自由移动，或向右上方等比放大。圆和球的轴手柄调整直径。按住 Ctrl 时增量吸附
  到 8 像素或 0.25 世界单位。拖动中底栏显示预览值，Esc 或失去窗口焦点取消，
  松开鼠标后整次操作只记一步撤销。平移预览包含子树，尺寸仅应用到当前对象。
  跟随相机在拖动时固定，提交后恢复。与视线近乎平行的轴隐藏，可用属性面板调整。
- 右侧检查器中拖动数值，Shift 精调，Ctrl+单击直接输入，右键复制、粘贴或复位。
  可编辑颜色、碰撞体和触发区。指针在视口内时方向键移动 X/Y，PageUp/Down 移动 Z。
  Create 菜单或工具栏加号创建基础物体，Ctrl+D 复制当前实体（不含子树），
  Delete 删除。删除仍有子节点的父对象会报错，需要先解除依赖。
- Assets 面板可浏览当前场景目录，拖动兼容的图像或静态模型到检查器对应字段，或选中
  `rect` / `box` 后双击兼容资产。替换图集会清除旧动画定义。F5 重新载入渲染资产。
- Ctrl+Z/Y 撤销重做，Ctrl+S 保存。关闭窗口时如有未保存修改，
  可选择保存后关闭、放弃或取消。编辑历史最多保留 64 步，不写入磁盘。
- Space 或 Play 进入或退出预览副本，WASD 控制 `player`，R 重开，F6 暂停，F7 单步。
  预览期间属性面板显示编辑数据，停止预览后才可修改。

编辑器空闲时检查当前场景文件和直接引用的贴图、模型变化。直接写盘的改动会标明来源，
可选择采用磁盘版或回到本地场景继续编辑。保存同时检查 revision 与原始场景内容；
外部文本工具仍应递增 revision。资源缓存对照不等于源文件备份。

## Agent 接口

运行 `haniya describe` 查看命令、类型和 JSON 示例。每次调用输出一行 JSON，
成功返回 `ok:true,result`，命令错误返回 `ok:false,error,help` 与退出码 1。
场景断言不通过返回 `ok:false,error,result` 与退出码 2，具体差异见 `result.failures`。
以下用 `haniya` 代表对应平台的可执行文件：

`session` 直接调用原生编辑会话，**不需要窗口、显示器或人工打开编辑器**。例如：

```sh
haniya session Samples/Harbor.json Samples/Harbor.review.json
haniya editor-shot Samples/Harbor.json proposal.png --review Samples/Harbor.review.json
haniya edit Samples/Harbor.json --review Samples/Harbor.review.json
```

第一条是后台预演，后两条可选，分别用于生成审查截图和人工接管。
操作文件格式为 `{"revision":0,"actions":[...]}`，支持 `select`（id）、`create`（kind）、
`set`（changes）、`duplicate`、`delete`、`reparent`（parent 或 null）、`camera`
（changes）、`inspect`、`undo` 和 `redo`。最多 512 个动作，独立会话起初无选中对象。
输出 `changes` 描述字段差异，`queries` 包含查询点的局部数据、世界位置与朝向。
只在显式追加 `--save` 且有变更时写盘一次。截图和 GPU 拾取需要图形设备，但不要求打开交互编辑器。
`describe` 的 `display` 字段列出图形、编辑器和模块观察能力。Vulkan 候选支持无窗口读回。

### 让提案先通过验收再写入

```sh
haniya check Samples/Switchback.json Samples/Switchback.check.json
haniya check Samples/Harbor.json Samples/Harbor.check.json --proposal Samples/Harbor.review.json
```

第一条在无窗口环境中验证三条路线。第二条只在内存中修改场景，检查灯塔、灯光、
玩家和状态条实际占用的像素，同时验证移动与阻挡。要将提案落盘，显式追加
`--save`；只有所有检查通过、存在实际改动且磁盘版本仍匹配时，才保存一次。
不带 `--proposal` 不能使用 `--save`。验证不会修改回放、脚本或资产。

每个用例从独立的场景副本和脚本状态开始。同一条路线按时间顺序执行到最后一个
检查点，结果保留检查在文件中的原始索引。未写断言的后续行为不会自动验收。
每份文件需指定 `version:1` 和 `cases`（1–64 个唯一名称，合计最多 4096 条检查）。
`replay` 可用内联动作数组或相对验收文件目录的 JSON 文件。省略时只允许第 0 步。
若使用绑定了旧版本的录制，检查候选版本会拒绝它；跨版本回归应使用普通动作数组。

```json
{
  "version": 1,
  "cases": [{
    "name": "stop at first wall",
    "replay": [{"ticks":60,"right":1,"forward":0}],
    "checks": [
      {"tick":60,"property":"position","id":"player","equals":[252,132,0],"tolerance":0.001},
      {"tick":60,"property":"contact","id":"player","other":"gate1","equals":true}
    ]
  }]
}
```

`equals` 检查相等，数字或三元组可指定逐分量绝对误差 `tolerance`。数值也可改用
含端点的 `min` 或 `max`。缺失对象、脚本指标、动画不能当成零值蒙混过关。

- 全局：`state`、`collected`、`metric`（附 `key`）。
- 对象：`id` 配合 `exists`、世界空间 `position`、`velocity`、`rotation`、
  `color`、`clip`、`frame`、`flipped`、`eventTick`（截至当前未触发为 `null`）。
- 双对象：`id` 和 `other` 配合 `distance`（同维度中心距离）或 `contact`
  （当前步 `id` 被 `other` 阻挡）。
- `pixels` 为场景实体的可见像素数，不含 HUD。只有这类检查需要图形读回服务；
  同一用例同一步的所有对象共用一次 GPU 回读，次数见 `readbacks`。

### 基础场景操作

```sh
haniya init scene.json
haniya inspect scene.json
haniya preview scene.json patch.json
haniya apply scene.json patch.json
haniya simulate scene.json replay.json
haniya capture scene.json after.png replay.json
haniya pick scene.json 410 80 replay.json
```

`patch.json` 示例：

```json
{"revision":0,"ops":[{"op":"set","id":"player","changes":{"velocity":[50,0,0]}}]}
```

`replay.json` 示例：

```json
[{"ticks":60,"right":1,"forward":0}]
```

从初始位置 (120,80) 出发，1 秒后应在 (410,80) 拾取到 `player`。
`preview` 仅返回候选场景；`apply` 按顺序执行整批操作，成功时只增加一次 revision。
`add` 提供 `entity`，`remove` 提供 `id`，`set` 提供 `id` 和 `changes`。
保存通过同目录 `.lock` 和临时文件替换协调写入者。不要在写入期间删除锁文件。
`capture` 和 `observe` 仅创建新的 PNG，不覆盖已有文件。

## GPU 场景感知

```sh
haniya observe Samples/Harbor.json harbor-ids.png
haniya observe Samples/Switchback.json - Samples/Switchback.replay.json
haniya pick Samples/Harbor.json 501 266
```

`observe scene [mask.png|-] [replay]` 在隐藏窗口中按实际网格、深度和 2D 绘制顺序
渲染单采样对象 ID 图。省略输出路径或使用 `-` 仅返回 JSON。`objects` 中每项含
`id`、世界坐标 `position`、图中 `rgb`、可见像素数 `pixels`、紧包围框
`bounds=[左,上,宽,高]` 与保证落在对象上的 `sample=[x,y]`。完全遮挡或视口外
均为零像素，后两项为 `null`。颜色按本帧列表分配，不是跨版本的对象标识。
黑色代表背景；网格、投影、编辑器标记及玩法 HUD 不属于场景实体，不参与 ID 绘制。
`capture` 则包含玩法 HUD。命令行 `pick` 使用相同的 ID 图，编辑器交互仍使用几何拾取，
避免每次单击回读 GPU。ID 图最多支持 16,777,215 个对象，不作为运行时每帧开销。

## 3D 相机

`camera` 是场景顶层配置。默认透视相机 `position=[9,10,13]`，`target=[0,0,0]`，
Y 轴向上，垂直俯视时用负 Z 为屏幕上方。`projection` 取 `perspective`（垂直
`fov` 1–175 度）或 `orthographic`（垂直 `span` 0.001–1000000 世界单位）。
`follow` 为 3D 实体 ID 时，位置和目标都相对该实体，碰撞和层级更新后再跟随。
`follow:null` 表示绝对坐标。`inspect` 查看配置，`world`、`simulate` 和 `observe`
返回求解后的相机。2D 物体仍用屏幕像素坐标，不随 3D 相机移动。

编辑器中 Q/E 水平环绕，滚轮缩放，O 切换投影，F 跟随选中的 3D 对象，Home 恢复
默认相机。这些操作会进入撤销历史，Ctrl+S 后写入场景。Agent 可用 `camera` 操作
一次更新多个字段，见 `Samples/Harbor.camera.json`。在 Harbor 的副本上试用：

```sh
haniya preview harbor-copy.json Samples/Harbor.camera.json
haniya apply harbor-copy.json Samples/Harbor.camera.json
haniya capture harbor-copy.json tracking.png
haniya pick harbor-copy.json 480 270
```

## 场景层级

`parent` 是同维度实体的 ID，缺省或 `null` 表示根节点。`position` 为相对父级的
局部平移，`rotation` 是局部欧拉角 `[X,Y,Z]`，单位度，按 X、Y、Z 顺序应用。
2D 仅支持 `[0,0,Z]`，正角度为屏幕顺时针。继承父级旋转和平移，不继承尺寸。
父节点可在子节点之后声明，不改变 2D 绘制顺序。示例补丁：`Samples/Harbor.turn.json`。
`haniya inspect Samples/Harbor.json` 查看原始层级；`haniya world Samples/Harbor.json`
返回无父引用的世界坐标快照，`simulate` 也返回世界坐标。不要用快照覆盖原场景。

用 `set` 重挂接时，如需保留世界位置，将原世界位置减去新父级位置，再乘新父级的
逆旋转；局部朝向为新父级逆旋转乘原世界朝向。只改 `parent` 则保留局部坐标。
场景内的初始速度也在父级坐标系下表达；脚本写入的是展开后的世界轴速度。
同一批操作结束后统一检查
悬空引用、循环和维度，因此允许在一笔事务中删除父节点并重新挂接子节点。
动态父级的装饰子节点在碰撞解算后跟随，速度相对父级；运动中的祖先下暂不支持
挂接碰撞体或 `player`。静止层级允许挂接碰撞体。

## 运动与阻挡

实体的可选 `body` 字段支持 `none`（默认）、`static`（固定障碍）和 `kinematic`
（输入或速度驱动）。静态对象不能是 `player` 或有非零速度。2D 与 3D 分别建立静态
BVH；2D 只比较 X/Y。矩形和盒体使用有向包围盒，圆和球仍用轴对齐外接方框或立方体。
旋转盒体的平移扫掠采用连续分离轴检测，未旋转时走轴对齐路径。
每步合并输入与速度，连续扫掠至最早碰撞面，沿切线继续剩余位移。
运动体之间互不阻挡；不含重力、质量、角速度或反弹。起始穿插会拒绝运行，仍可编辑。

```sh
haniya overlaps Samples/Switchback.json
haniya simulate Samples/Switchback.json Samples/Switchback.replay.json
haniya pick Samples/Switchback.json 800 132 Samples/Switchback.replay.json
```

`overlaps` 返回起始穿插的运动体与障碍 ID，贴面不算穿插。`simulate` 的 `contacts`
仅报告最后一步阻挡的双方 ID 和法线，不是历史事件。示例按 WASD 绕过三道墙；
436 步后应在橙色圆环中心拾取到 `player`。直接向右则在 X=252 被 `gate1` 挡住。
3D 的 `Harbor.json` 直接向右在 X≈1.94 被 `post` 挡住。

## 关卡与游戏事件

运行 `player Samples/Switchback.json`。WASD 移动，收集三个浅蓝圆点，避开红条，
进入金色圆环。R 重新开始。编辑器预览、独立播放器和 `capture` 共用同一状态显示。

`trigger` 可设为 `collect`（一次性收集）、`hazard`（失败）、`finish`（集齐后胜利）
或 `none`。触发区必须静止、无碰撞体且与 `player` 同维度。触发依据是玩家中心
沿实际滑动路径经过的矩形、圆、盒或球，非玩家外接框。按路径先后处理，同一时刻
按场景顺序处理。终局后允许继续移动，但判定、事件和成绩锁定到重开。

`simulate` 和 `capture` 返回 `game.state`、`collected`、`required` 和 `events`，
事件含 `id`、`type` 与从 1 开始的 `tick`。两条 436 步回放最终位置相同：
`Switchback.replay.json` 在第 429 步通关，`Switchback.loss.json` 在第 276 步触发 `red3`。
两者可用于检查 Agent 是否真正验证关卡结果，而不只是验证最终位置。

## 事件音效与离线混音

Switchback 的 `audio` 顶层配置将 `collect`、`finish` 和 `hazard` 分别绑定到
收集、通关与失败音效。资产路径相对场景，支持 PCM WAV、MP3、Ogg Vorbis 和 FLAC。
单声道或立体声，8–192 kHz，每个文件最多 10 秒、8 MiB，混音输出 48 kHz 立体声。
`gain` 为 0–1（默认 1），`pan` 为 -1 左到 +1 右
（默认 0，等功率声像）。使用 `audio` 补丁替换指定事件的整个音效配置，`null` 解除绑定：

```json
{"revision":0,"ops":[{"op":"audio","changes":{"collect":{"path":"Sounds/spark.wav","gain":0.6,"pan":-0.2},"hazard":null}}]}
```

同一路径只解码一次，最多同时混合 32 个声音，超出的新声音丢弃。
播放器和编辑器预览按模拟步推送立体声，设备初始化失败时继续静音运行。
下面的命令无需窗口或声卡，输出新文件，已有路径不会覆盖：

```sh
haniya mix Samples/Switchback.json win.wav Samples/Switchback.replay.json
haniya mix Samples/Switchback.json loss.wav Samples/Switchback.loss.json
```

离线输出和模拟一样长，支持 `--tick N` 截断；结束后的余音不写入文件。
第 N 步事件从第 `(N-1)*800` 个采样帧开始（从 0 计数）。JSON 返回 `peak`
（PCM 绝对峰值）、`clippedSamples`（越界通道采样数）和 `droppedVoices`。
`python Tools/MakeSounds.py` 可重新生成示例音效。目前不支持流式音乐与 3D 空间音频。

## Lua 玩法脚本

运行 `player Samples/Glide.json`。冰面滑行示例通过 [Glide.lua](Samples/Scripts/Glide.lua)
实现加速、惯性、终点脉冲和速度反馈。修改脚本后重新打开游戏，或在编辑器中停止并
重新进入预览，无需重编 C++。场景顶层 `script` 引用场景目录内一个 `.lua` 文件。
补丁操作 `{"op":"script","path":"Scripts/Glide.lua"}` 更换脚本，`path:null` 解除绑定。

脚本返回一个函数，每个 60 Hz 模拟步在运动和碰撞前调用。`tick` 从 1 开始，`dt`
单位为秒，`right` 和 `forward` 为输入轴，`collected` 是上一步结束时已收集的数量。
函数可返回替换后的两个输入轴（各在 `[-1,1]`），不返回则沿用默认控制器。
使用 `velocity` 接管玩家时返回 `0,0`，避免叠加默认位移。每局有独立 Lua 状态。

- `position(id)` 返回步开始时的世界坐标 x、y、z。
- `velocity(id,x,y,z)` 设置运动体速度，单位/秒，单轴绝对值不超过 1,000,000。
- `tint(id,r,g,b)` 设置乘色，通道为 0–255 整数。速度和颜色在回调成功后按顺序提交。
- `metric(name,number)` 写入数值指标，名称为 1–48 个非空格可打印 ASCII 字符，最多
  64 项。`simulate`、`observe` 和 `capture` 的 `metrics` 字段可查询。

```sh
haniya assets Samples/Glide.json
haniya simulate Samples/Glide.json Samples/Glide.replay.json --tick 61
haniya simulate Samples/Glide.json Samples/Glide.replay.json
```

第 61 步 `speed` 为 220，第 239 步胜利，第 256 步速度归零。
`assets`、补丁验证和打包编译检查脚本，不运行玩法；启动模拟会执行脚本顶层。
只开放上述接口和去掉随机数的 Lua `math` 库。仅接受文本源码（最多 256 KiB），
VM 分配上限 4 MiB，初始化和每次更新分别限约十万条 Lua 指令，每步最多 1024 次
速度或颜色写入。超限会停止本局。限制不能替代进程隔离，只运行可信项目。
发行包保留 Lua 源文件，当前不支持多脚本模块和脚本状态存档。

## 实时输入录制和逐步复现

```sh
player --record session.json Samples/Switchback.json --ticks 1800
player --replay session.json Samples/Switchback.json
haniya simulate Samples/Switchback.json session.json --tick 60
haniya bind Samples/Switchback.json Samples/Switchback.replay.json route.json
haniya capture Samples/Switchback.json finish.png route.json --tick 429
```

`--record 文件 [场景] [--ticks N]` 从开局录制，按实际模拟步采集 WASD 双轴输入，
最长 36,000 步（10 分钟）；按 R 丢弃本局并重录，Esc 或关窗提前保存。到达上限
自动保存并退出。请选择新的可写文件，已有文件不会被覆盖。省略场景时使用播放器
旁的 `scene.json`。`--replay 文件 [场景]` 按 60 Hz 回放，Space 暂停，暂停时按右方向键
单步，R 从头开始，播完退出。`--verify-win` 仍可直接验证录制结果。

录制文件合并连续相同输入，包含版本、场景 revision 及规范化场景 JSON 和 Lua 源码的
FNV-1a 校验值。它只用于检测场景变化，不校验贴图、模型字节或程序版本。原有动作数组仍
可使用，不绑定场景；`bind` 可把它保存为绑定记录。`simulate`、`capture`、`pick`、
`observe` 和 `profile` 在指定回放时都可追加 `--tick N`，从头模拟至第 N 步，
0 为初始状态，超过录制长度会报错。这里记录的是模拟输入，不是视频或完整存档。

## 2D 精灵和资产

运行 `player Samples/Orchard.json`。用 WASD 收集五个苹果，穿过木桥，到达右上角
果摊。`Samples/Art` 内为原创 PNG；可用 Python 3.10+ 执行 `Tools/MakeOrchard.py`
重新生成贴图、场景和回放（会覆盖示例文件）。正常构建不需要重新生成。

`rect` 可以设置 `texture:"Art/citrus.png"`，`null` 移除。路径相对场景目录，使用正斜线，
不允许 `..`、绝对路径或指向目录外的链接。支持 PNG、JPEG、BMP、TGA、GIF（首帧）。
单张图像上限 64 MiB，每边最多 8192 像素，
总计最多 16,777,216 像素。按场景内相同路径复用纹理，最近邻采样，`size` 指定
显示尺寸，`color` 乘以贴图颜色（白色保留原色）。透明度为零的像素可点穿，
部分透明像素在 ID 图中归最上层对象。物理及触发器仍以整个矩形为准。

有贴图的矩形可选用等分图集。以下是 Orchard 角色的实体字段片段：

```json
{
  "texture": "Art/pip.png",
  "animation": {
    "columns": 8, "rows": 2, "faceMotion": true,
    "idle": {"first": 0, "count": 8, "ticks": 12},
    "move": {"first": 8, "count": 8, "ticks": 5}
  }
}
```

列数和行数必须整除图片宽高。帧编号从左上角 0 开始，先向右再向下。
`first` 为首帧，`count` 为循环帧数，`ticks` 为每帧持续的模拟步数（1–36000）。
`idle` 必填。提供 `move` 时，根据碰撞及父级跟随后的实际 XY 位移切换片段；
切换时从首帧开始。`faceMotion` 假定原图向右，向左移动时镜像，纵向移动或
停步时保持朝向。未启用动画时显示完整图片。移除图集配置时设 `animation:null`。
`simulate`、`capture`、`observe` 的 `poses` 返回当前片段、帧号及翻转状态。
编辑模式预览待机首帧，按 Space 播放。图集只影响显示和拾取，不改变碰撞体。

```sh
haniya assets Samples/Orchard.json
cmake -S . -B build -DHANIYA_SCENE:FILEPATH=Samples/Orchard.json
cmake --build build --config Release --parallel
cmake --install build --config Release --component Game --prefix out/Orchard
out/Orchard/player --verify-win Samples/Orchard.replay.json
```

`assets` 不需要图形窗口，返回唯一贴图路径、引用对象、尺寸及未压缩 RGBA 字节数。
`preview` 和 `apply` 会先解码验证引用。安装阶段只复制场景引用的贴图，保留相对路径；
请安装到新目录，以免混入旧文件。场景选项保存在 CMake 缓存中，换场景需重新指定。

## 3D 静态模型

运行 `player Samples/Valley.json`，用 WASD 控制小狐狸，过桥集齐五颗星后进入木屋。
模型、场景与回放可由 `python Tools/MakeValley.py` 重新生成（Python 3.10+，覆盖示例）。

```sh
haniya assets Samples/Valley.json
haniya observe Samples/Valley.json valley-ids.png
cmake -S . -B build -DHANIYA_SCENE:FILEPATH=Samples/Valley.json
cmake --build build --config Release --parallel
cmake --install build --config Release --component Game --prefix out/Valley
out/Valley/player --verify-win Samples/Valley.replay.json
```

给 `box` 设置 `model:"Models/fox.glb"` 以替换可见几何，设置 `null` 恢复方盒。
导入器展开默认场景节点变换，居中后逐轴适配 `size`；`assets` 报告的 `sourceSize`
可用于保持原比例。相同路径复用 GPU 网格，仍按实体绘制。编辑器按三角形拾取，
`observe` 和 `pick` 按实际光栅化结果返回 ID。物理与触发区为随模型旋转的方盒。

glTF 2.0 支持单 BIN 自包含 GLB 和文本 glTF（内嵌缓冲区或相对路径的 `.bin`），
读取索引或非索引三角形及不透明材质基色。GLB 文件上限 64 MiB，JSON 块上限 2 MiB。
glTF / GLB 最多 4096 个节点，展开后最多 100 万个三角形。暂不支持贴图、顶点色、
骨骼、动画、扩展或稀疏访问器。另可读取静态 OBJ，拒绝 MTL 材质指令。
使用重算面法线与固定方向光，`color` 为额外乘色。详见[导入与验证边界](Docs/Assets.md)。

## 一条命令导出原生游戏

在目标系统上使用 Python 3.9+、CMake 和 C++20 工具链执行：

```sh
python Tools/Export.py build Samples/Valley.json out/Valley.zip --replay Samples/Valley.replay.json
python Tools/Export.py verify out/Valley.zip
```

`build` 默认使用 `build-export` 目录，增量构建 Release 播放器和资源工具。可传
`--config Debug|RelWithDebInfo|Release|MinSizeRel` 和 `--build-dir build`。
`--reuse-build` 完全跳过编译，只适合已确认该配置和源码一致的本机构建。
场景只在本次安装时指定，不会改写 CMake 缓存中的默认场景。

导出器在空目录中收集场景、原生播放器、引用的图像、静态模型、事件音效、Lua 及许可证。
清单校验包含 glTF 的外部 `.bin`。一次 Windows 解包运行的范围见[专项记录](Docs/ImplementationPlan.md#baseline)。导出器
按固定路径顺序、时间戳和权限写 ZIP，生成包含文件大小和 SHA-256 的 `manifest.json`。
相同输入字节和压缩器版本应产生相同 ZIP；不保证不同编译器或重新链接后的程序字节相同。
导出会逐项校验压缩包，再解压到单独临时目录，从游戏目录以外启动包内播放器，
隐藏窗口绘制一帧。提供 `--replay` 时还必须通关。使用 `--package-only` 可在无图形
环境中只打包和检查文件，不能同时要求通关。只有所有要求的检查通过才创建最终 ZIP，
不覆盖同名文件；输出文件系统需要支持硬链接。

`verify` 只读检查归档内容，不解压也不启动程序。清单用于检测文件不一致，
不等同于发行签名或来源认证。两条命令向 stdout 输出 JSON，构建日志走 stderr。
`runtime: "not run"` 仅表示文件检查通过。发布前还需在目标设备解压测试。

## 独立目录与基准

```sh
cmake -S . -B build -DHANIYA_SCENE:FILEPATH=Samples/Harbor.json
cmake --install build --config Release --component Game --prefix out/Harbor
```

运行 `out/Harbor/player`（Windows 为 `player.exe`），`--smoke` 隐藏窗口运行一帧后退出。
换场景时重新配置 `-DHANIYA_SCENE=场景绝对路径`，重新构建并安装到新目录。
安装 Switchback 后，执行 `out/Switchback/player --verify-win Samples/Switchback.replay.json`
可在隐藏窗口回放并渲染最终帧；胜利返回 0，未胜利返回 2，输入或加载错误返回 1。
整个目录一起分发，包括 `scene.json` 与 `licenses`；不需要编辑器、Python 或 AI 服务。
目前只打包单场景，不做资产烘焙、签名、商店集成或跨平台交叉编译。

`python Tools/Benchmark.py build/Release/haniya.exe` 测量 1k/10k/50k 移动对象各 1200 次
固定步更新的中位数与 P95，Linux 改用 `build/haniya`。不含加载、渲染、碰撞或 GPU 时间，
不能据此推算游戏帧率。

## 渲染剔除与诊断

默认启用 2D 视口和 3D 视锥包围盒剔除。地面接触阴影单独判断，以保留离屏投影。
这不是遮挡剔除：在视锥内但被挡住的物体仍会提交。`observe.render` 为 ID 通道的
提交统计，`objects[].pixels` 才是深度测试和 2D 覆盖后的可见像素数。

```sh
haniya profile Samples/Valley.json 120 Samples/Valley.replay.json
python Tools/RenderBenchmark.py build/Release/haniya.exe
```

`profile scene frames [replay]` 固定在回放结束时的同一帧，先预热，每组测量
1–1000 次，交替执行不剔除和剔除的 960×540 离屏场景绘制。`cpuSubmitUs`
为 CPU 提交耗时，`gpuElapsedUs` 为 OpenGL `GL_TIME_ELAPSED`，单位微秒，
不支持查询时为 `null`。两者可能重叠，不能相加。计时不含加载、模拟、HUD、
回读和呈现；每次等待 GPU 完成，不能换算为游戏帧率。`triangles3D` 仅统计物体，
不含阴影和网格线。另行比较两种模式的 RGBA 和 ID 图，任一有差异时基准脚本失败。

Windows Release，AMD Radeon(TM) Graphics，120 次/组的本地参考结果：
Valley 起点模型绘制数从 46 降至 37，CPU 提交中位数 74.7 → 62.0 µs；
4096 方盒网格提交 1570 个，CPU 中位数 6532.7 → 2804.9 µs；
4096 矩形网格提交 273 个，CPU 中位数 236.8 → 46.5 µs。
这三组及 Valley 终点均为零差异像素。性能数据仅作该设备参考，测试不设跨设备耗时门槛。

## 模块约束与后续验收

- `Engine`：版本化场景、事务、持久化与 60 Hz 模拟。无窗口依赖；回放直接逐步执行，
  实时模式限制每帧最多追赶 8 步。当前支持运动体与静态障碍，未实现动态刚体。
- `Graphics`：raylib 是首个桌面后端。3D 使用 Y 向上、全尺寸 box 与按 X 直径的 sphere；
  rect / disc 使用 960×540 左上原点像素坐标、中心定位、按列表顺序覆盖 3D。
  颜色为 `#RRGGBB`。当前为基础明暗，非 PBR。
- `Apps`：编辑器和命令共享场景操作，播放器不链接编辑器。`Tests` 覆盖并发保存、
  回放、命令及视口拾取。跨平台验收使用 `.github/workflows/native.yml`。
- 下一步先验证生成对象、导入资产和人工覆盖共用的身份与来源规则，再验证增量编译、
  动态玩法和跨平台发行。验收用例和证据要求见[路线图](Docs/Roadmap.md)。
