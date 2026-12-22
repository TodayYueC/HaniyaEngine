# R03 · 物理、相机、精灵与音效

`haniya_systems` 只链接 `haniya_world`，进入基础构建。`Common.hpp` 用逐个 using 声明引入 World 的类型，不使用 using 指令，避免与旧核心的同名类型冲突。三个安装函数在 `start` 之前调用，注册组件、流和内置系统，全部只保存句柄。v1 的 `Engine/Collision`、`Hierarchy` 跟随和 `SpriteAnimator` 仍服务旧路径，[v1 示例模块](V1Game.md)已在新路径上复现它们。

| 安装 | 组件与流 | 系统 |
| --- | --- | --- |
| `Physics::install` | `core.Collider`、`core.Motion`，流 `core.Contact` | `core.physics`（physics 阶段） |
| `installPresentation` | `core.Sprite`、`core.Camera`，流 `core.CameraTargetLost` | `core.sprite.prime`（begin）、`core.sprite` 与 `core.camera`（postgame） |
| `installAudio` | 流 `core.Audio` | 无，宿主用 `AudioQueue` 过滤 |

**物理**。`Collider` 为局部单位的盒体，`round` 用 `half.x` 作轴对齐半径，`flat` 只在 XY 平面求解，与旧版语义一致。每步先按槽位收集静态碰撞体及其世界矩阵，与上一步完全相同时复用 BVH，否则重建。运行中添加、移除、移动或销毁静态体都在下一次物理步生效，`stats()` 报告静态数和重建次数。`Motion` 是父空间速度，`displacement` 是只作用一步的位移（例如玩家操控），物理系统用后清零。没有碰撞体时先积分速度再加位移，运动学体的位移量为位移加上速度乘步长，两者的舍入顺序都与 v1 相同。运动学碰撞体必须是根节点，按旧版连续分离轴与 AABB 扫掠滑动，同一步最多六次接触，结果写回 `core.Transform`，接触按移动者槽位和发生顺序写入 `core.Contact`。静态体带 `Motion`、运动学体有父节点、缺少变换、尺寸为负或退化时，系统返回 `value.invalid`，模拟停止，路径指向 `systems.core.physics.slot N` 或 `core.Collider`。`overlaps(world, h)` 在模拟之外列出与当前姿态重叠的静态体，可用于出生点检查。

**精灵**。`Sprite` 持有共享的 `SpriteSheet` 和姿态字段。begin 阶段校验图集并记录初始世界位置。postgame 阶段在物理之后比较实际位移，所以撞墙停住后立即回到待机帧，`faceMotion` 按水平方向翻转。图集非法时路径为 `systems.core.sprite.prime.slot N`。

**相机**。`Camera::follow` 是句柄。跟随时相机变换位置等于目标世界原点加 `offset`，`look` 等于目标加 `target`，相机必须是根节点并已有变换。目标失效时清空 `follow`，保留最后的位置，并在当步向 `core.CameraTargetLost` 写一次。旧槽位被复用也不会继续跟随。不跟随时 `look` 等于 `target`。视角或距离非法返回 `value.invalid`。相机朝向由渲染端根据位置与 `look` 计算。

**音效**。游戏系统向 `core.Audio` 写 `AudioRequest{cue, source, gain, pan}`。宿主在每步之后调用 `AudioQueue::collect(tick, simulation.read<AudioRequest>())`：同一 tick 同一来源同一音效只保留最响的一条（`merged`），`retriggerTicks` 内的重复触发被抑制（`suppressed`），空名、非有限值、负增益或声像超出 [-1, 1] 被拒绝（`rejected`）。输出按首次出现顺序排列，供混音器消费。

**混音器（`M2-G`）**。`Mixer.hpp` 不依赖设备。每个声音有句柄，可停止、暂停、继续、循环，并平滑改变增益、声像与速度；声音先进入命名总线，再进入 `master`，由限幅器压住峰值而不是截断。声部用完时先淘汰优先级最低的，再淘汰最轻的。播放中替换同名素材是安全的，正在播放的声音用完旧数据。`Mixer` 与 `SdlPlayback` 测试覆盖以上行为。

运行 `ctest --test-dir build-leaf -C Release -R "^Systems$" --output-on-failure`。SystemsTests 覆盖撞墙与接触、运行中删除、移动、销毁及用命令新增静态体、旋转菱形滑动且不穿透、重叠查询、父空间运动与父节点销毁、四种非法配置、相机目标被删和槽位复用、碰撞后的精灵帧与翻转、非法图集，以及同一 tick 两面墙只播放一次撞击声。
