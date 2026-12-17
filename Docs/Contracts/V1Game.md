# R04 · v1 示例模块（已冻结）

> **已冻结（2026-12-17，见 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)）**：本模块仅作历史兼容对照，不再新增功能，将在 `M6-D` 清理。

`Compatibility/V1/Game.cpp` 编为 `haniya_v1game`，链接旧核心（只用于读取 v1 场景、展平层级和运行旧 Lua 脚本）和 `haniya_systems`。默认玩家、收集目标、胜负判定、固定 HUD 和触发音效全部以普通游戏系统的形式写在这里，引擎的 World、调度器和 Systems 不认识其中任何一个名字。旧 `Simulation`、`Objectives` 与播放器、编辑器仍是独立可跑的基线，切换默认实现留到阶段 7。

**装配**。`v1::Game(scene)` 用 `worldSpace` 展平场景，按实体顺序建立句柄：变换、`v1.Entity`（场景下标）、静态与运动学的 `core.Collider`、玩家与运动学体以及未被跟随的匀速体的 `core.Motion`、图集的 `core.Sprite`、触发区的 `v1.Zone`、继承运动的子对象的 `v1.Follow`，跟随镜头另建一个 `core.Camera`。`v1.State` 单例保存玩家句柄、收集数、需求数、胜负和本步起点。运动学体出生即重叠时报出与旧版一致的 `X starts inside Y`。

| 系统 | 阶段 | 职责 |
| --- | --- | --- |
| `v1.script` | pregame | 仅在有脚本时运行。把世界位置同步给旧脚本接口，回写速度、颜色和覆盖后的输入 |
| `v1.control` | pregame | 记录起点，按旧规则（2D 240、3D 4 单位每秒，对角归一）把动作 `right`、`forward` 换成玩家的一步位移 |
| `v1.follow` | postgame，先于相机和精灵 | 继承运动的子对象按父对象位置加累计偏移放置 |
| `v1.objectives` | postgame，后于跟随 | 沿本步接触点分段扫掠触发区，记录事件，变色，写入 `core.Audio` 请求 |

物理步、相机、精灵和音效过滤都由 R03 的通用系统完成。玩家位移通过 `Motion::displacement` 交给物理，舍入顺序与旧版相同。

**HUD 与音效**。`hud()` 返回旧版顶栏与底栏的文字：状态（IN PLAY、COMPLETE、TRY AGAIN）、`COLLECTED   n / m`、`%07.2f s` 计时（结束后停在最后事件）和提示。绘制仍由宿主负责。`sounds()` 是上一步经 `AudioQueue` 去重后的触发音，名称为 collect、finish 或 hazard，增益与声像取自场景的 audio 配置，未配置路径的触发不出声。

**对照**。`haniya_v1next` 提供与 `haniya_v1` 相同的 inspect、world、simulate 命令，simulate 改用本模块。`V1Game` 测试用 [CompareV1.py](../../Tests/CompareV1.py) 逐字段比较五个场景的 inspect 与 world，以及四条胜利回放和一条失败回放的场景、tick、事件、最后一步接触、精灵姿态和脚本指标，全部相同。Glide 的脚本仍经旧 Lua 接口运行，R05 的模块加载接管后改为项目模块。旋转碰撞体的基向量来自四元数，与旧版欧拉矩阵可能有末位差异，五个样例不含此情况。

**无玩家的新游戏**。[TransportTests](../../Tests/Contracts/TransportTests.cpp) 只链接 Systems，没有任何 v1 代码：卡车沿仓库循环、绕墙行驶、运行中改线、送达时动态生成包裹并请求音效，两次运行逐 tick 一致，世界中不存在任何 v1 组件。`V1GameTests` 另验证没有 player 的 v1 场景不移动、不计目标、不出声，以及失败回放的 HUD 和音效。

运行 `ctest --test-dir build-doc-audit -C Release -R "^(V1Compatibility|V1Game|V1GameModule|Transport)$" --output-on-failure`。
