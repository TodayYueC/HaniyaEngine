# 物理包（M4-B）

两个可选运行时包（规则见 [Packages.md](Packages.md)）：

| 包 | 库 | 用途 |
| --- | --- | --- |
| `@haniya/physics-jolt` | Jolt 5.7.0（MIT）、V-HACD 4.1（BSD-3） | 3D：刚体、十种关节、角色、车辆、布料与软体、射线、构建期碰撞 |
| `@haniya/physics-box2d` | Box2D 3.2.0（MIT） | 2D：刚体、关节、单向平台、任意轮廓、连续地面线、角色移动、射线 |

用法见两个包的 `README.md`（英文，`haniya describe packages` 给出路径），全部字段的说明写在 `src/components.ts`。游戏只导入哪个，发行版就只带哪个的库与许可证。旧的 `Engine/Systems` 盒体碰撞只供冻结的 v1 使用。

## 结构

- **引擎内核不含物理**。包是普通扩展：只包含 `haniya/ext_table.hpp`、标准库与自己的物理库，`Dependencies` 测试检查这一点。引擎为此补的都是通用接口，见 [Extensions.md](Extensions.md) 第 3b 节。
- **`native/`**：`Tables` 描述组件的字段；`Bodies`、`Joints` 等把组件变成物理库的对象；`Queries` 是射线与重叠；`State` 是存取；`Functions` 是给脚本的函数。
- **`src/`**：组件、事件、`physics` 对象与 `definePackage`。

## 一步的顺序

1. `Begin` 阶段：上一步新加的物体进入物理世界，这一步的射线能看到它们。
2. `PreGame`：游戏写速度、位置、施力。
3. `Physics` 阶段：先接收游戏改过的字段（只处理改过的），再模拟，然后写回位置、速度与事件。
4. `PostGame`：读取 `Contact`、`JointBroke` 与结果。软体的网格在此更新。

物理只比较“这一步之后游戏改了什么”，因此没有动过的物体不产生开销，写回的结果也不会被当成游戏的改动。

## 碰撞形状的来源

- **贴合显示的模型**：`size` 为 0 时取实体及其子级显示的网格，代码生成、导入的 `.glb` 与运行中创建的网格走同一条路。`ctx.updateMesh` 改变网格后形状跟着改变。
- **构建时烘焙**：`gen.collision(模型, { kind })` 产出普通内容（种类 `data`），`mesh`、`hull` 或拆成多个凸块的 `parts`；发行版直接读取，不再计算。
- **运行中分块**：`physics.putMesh`、`putHull`、`putHeights`（2D 为 `putOutline`、`putLine`）给形状命名，同名替换，`drop` 忘掉；已经使用它的碰撞体保留原样。

## 状态的保存与恢复

`ctx.capture(…, { packages: true })` 保存整个模拟，包括休眠计时、接触缓存、关节受力与求解顺序；`ctx.restore` 后逐位相同，跨进程从文件恢复也一样。恢复从下一步起生效。

- 存档步内、存档之前由脚本改的速度等也会保留。
- `put…` 的形状与脚本创建的网格不在存档中（与 `ctx.capture` 的既有规则一致），换进程恢复前须重新创建，或给出明确的 `size`。
- 恢复到不相符的世界时，物体从各自组件的数值重新开始，并写一行日志。

## 确定性

同一构建的结果与线程数无关，跨进程逐位相同。两个库都用严格浮点选项编译；Windows 与 Linux 之间是否逐位相同**未测**。

## 观察

- `physics.draw(ctx)` 把碰撞线框画进 `capture` 与预览。
- `haniya v2` 的 `package` 操作：不带问题时给出数量、关节、接触与毫秒；`penetrations` 列出穿透；`entity` 列出接触；`ray` 查询射线。
- 性能指标 `physics.ms`、`physics.awake`、`physics.bodies`（2D 为 `physics2d.*`）随 `step` 返回。
- 报错写出实体的名字与创建它的源码行，例如 `car/wheel (src/main.ts:27:160): Joint.axis is [0, 0]; it needs a direction`。

## 布娃娃与骨骼

布娃娃是一组 `Body` 加 `swingTwist` 关节；`motor: "place"` 配合 `targetTurn` 让它尽力保持姿势。与骨架的对接由动画包的 `Drives` 组件完成，可以直接复制的源码是 `Packages/animation-gltf/examples/ragdoll.ts`，见 [Animation.md](Animation.md)。

## 实测（2026-12-25，Windows，本机处理器）

| 场景 | 每步 |
| --- | --- |
| 3D，5,000 个箱子下落堆叠，1 线程 | 7.2–12.7 ms |
| 同上，8 线程 | 2.8–4.4 ms |
| 2D，5,000 个箱子，1 线程 | 2.2–3.7 ms |
| 车辆、角色、布料、气球、布娃娃、索桥同场 | 约 0.5 ms |

三种线程数下 500 步的位置哈希完全相同。

- **已知特性**：默认每步模拟一次时，松散堆放的十层高塔会晃动较久才静止；`steps: 2` 以上明显改善。

## 测试

`V2Physics`（Vulkan 校验层与同步校验，RTX 4070 SUPER 与 UHD 770）：

- 3D：十层堆叠、粗糙与光滑斜坡、触发区进出、分层、凸分解的环、传送带、升降台、600 m/s 子弹、导入的 `.glb`、运行中改变形状的网格、射线与扫掠、穿透为 0、线框可见。
- 机械：索桥、拉断的绳、马达、活塞、上台阶的角色、推箱、车辆、布料、气球、布娃娃、增删地块；布料反复生成与销毁不残留网格。
- 2D：金字塔、跷跷板、起伏地面上的车、单向平台、角色、轮廓、触发区、拉断的绳。
- 存取：四个时刻各 91 步、跨进程 50 步，逐位相同。
- 发行版与工程结果相同；3D 发行版没有 Box2D，2D 发行版没有 Jolt，许可证齐全。

引擎侧另有 `ExtensionContent`（数据内容、带父级的世界位置）与 `World`（移动计数）。

Linux（WSL 的 Ubuntu 24.04，GCC 13，软件显卡）上 `V2Physics` 也通过。

**未测**：原生 Linux 显卡；分区加载与远离原点（`M4-N`）。
