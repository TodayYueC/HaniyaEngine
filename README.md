# HaniyaEngine

原生 2D / 3D 引擎，MIT。当前是 **0.1 开发基线**，不适合商业发行。
产品目标见 [设计草案](Docs/HaniyaEngine.md)，依赖与授权见 [ThirdParty.md](ThirdParty.md)。

## 构建与运行

需要 CMake ≥ 3.24、Python ≥ 3.9、C++20 编译器及 OpenGL 3.3 桌面。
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
编辑器单击选中，方向键移动 X/Y，PageUp/Down 移动 Z，Ctrl+Z/Y 撤销重做，Ctrl+S 保存。
选中子对象后 Shift+单击新父对象进行挂接，U 解除挂接，P 选中父对象。
挂接与解除时保持当前世界位置，底栏显示父对象、当前对象及局部坐标。
Space 进入或退出独立预览副本，WASD 控制 `player`。Esc 直接退出，不自动保存。
保存使用磁盘 revision 检查；外部文本工具修改时也应递增 revision。
遇到冲突不会覆盖文件，目前需手工合并并重新打开。

## Agent 接口

运行 `haniya describe` 查看命令、类型和 JSON 示例。每次调用输出一行 JSON，
成功返回 `ok:true,result`，错误返回 `ok:false,error,help` 与非零退出码。
以下用 `haniya` 代表对应平台的可执行文件：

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

## 场景层级

`parent` 是同维度实体的 ID，缺省或 `null` 表示根节点。`position` 为相对父级的
局部平移；目前不继承缩放和旋转。父节点可在子节点之后声明，不改变 2D 绘制顺序。
`haniya inspect Samples/Harbor.json` 查看原始层级；`haniya world Samples/Harbor.json`
返回无父引用的世界坐标快照，`simulate` 也返回世界坐标。不要用快照覆盖原场景。

用 `set` 同时设置 `parent` 和 `position` 来保持世界位置：新局部位置等于原世界位置
减去新父级的世界位置。只改 `parent` 则保留局部坐标。同一批操作结束后统一检查
悬空引用、循环和维度，因此允许在一笔事务中删除父节点并重新挂接子节点。
动态父级的装饰子节点在碰撞解算后跟随，速度相对父级；运动中的祖先下暂不支持
挂接碰撞体或 `player`。静止层级允许挂接碰撞体。

## 运动与阻挡

实体的可选 `body` 字段支持 `none`（默认）、`static`（固定障碍）和 `kinematic`
（输入或速度驱动）。静态对象不能是 `player` 或有非零速度。2D 与 3D 分别建立静态
BVH；2D 只比较 X/Y。碰撞体均为轴对齐包围盒，圆和球使用外接方框或立方体。
每步合并输入与速度，连续扫掠至最早碰撞面，沿切线继续剩余位移。
运动体之间互不阻挡；不含重力、质量、旋转或反弹。起始穿插会拒绝运行，仍可编辑。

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

## 独立包与基准

```sh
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

## 模块约束与后续验收

- `Engine`：版本化场景、事务、持久化与 60 Hz 模拟。无窗口依赖；回放直接逐步执行，
  实时模式限制每帧最多追赶 8 步。当前支持运动体与静态障碍，未实现动态刚体。
- `Graphics`：raylib 是首个桌面后端。3D 使用 Y 向上、全尺寸 box 与按 X 直径的 sphere；
  rect / disc 使用 960×540 左上原点像素坐标、中心定位、按列表顺序覆盖 3D。
  颜色为 `#RRGGBB`。当前为基础明暗，非 PBR。
- `Apps`：编辑器和命令共享场景操作，播放器不链接编辑器。`Tests` 覆盖并发保存、
  回放、命令及视口拾取。跨平台验收使用 `.github/workflows/native.yml`。
- 接下来以可玩的 2D / 3D 工程推进碰撞与空间查询、层级与预制体、资产导入、
  游戏行为、动画、音频、UI、可编辑相机及灯光。仍需实现渲染批处理与诊断、
  网络、导航、权限、完整构建发行，并按设计草案第 13 节做双平台实机验收。
