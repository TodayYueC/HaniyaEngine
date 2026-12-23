# 游戏编程指南

用 HaniyaEngine 做游戏时，AI 或开发者写什么、怎么运行、哪些由引擎提供。接口以引擎生成的 `.d.ts` 为准，细则见 [Script.md](Contracts/Script.md)、[Runtime.md](Contracts/Runtime.md) 与 [Extensions.md](Contracts/Extensions.md)。

> 旧 v1 的 Lua 脚本与 `Engine/GameAPI` 已冻结，新游戏不要使用。`haniya describe` 目前仍输出 v1 的内容，将由 `M3-N` 改正；在此之前，用 `haniya v2` 的 `{ "op": "describe" }` 与 `{ "op": "dts" }` 取得当前工程的能力清单与接口。

## 1. 三种语言

| 语言 | 用来写什么 |
| --- | --- |
| **TypeScript** | 玩法、场景、模型与贴图的生成、界面、关卡 |
| **Slang** | 着色器、后处理与 GPU 计算 |
| **C++20 扩展**（可选） | 接入第三方库，或极重的计算；不需要改 `Engine/` 源码 |

开发时脚本由轻量运行时直接执行，保存即重载。`haniya build --out` 用本机的 C 编译器把同一份脚本编译成机器码，结果不变，密集计算快约 5–45 倍（实测与边界见 [D-011](Decisions/D-011-CompiledScripts.md)）。所以密集计算的速度要在发行输出上测量：`haniya profile <发行目录>`。

## 2. 工程结构

```text
MyGame/
├── project.haniya     # 工程清单
├── src/               # TypeScript 源码，main.ts 为入口；*.test.ts 是自动测试
├── Shaders/           # Slang 着色器
├── Scenes/            # 场景文件，可选
├── Extensions/        # C++ 扩展，可选
└── dist/              # 由 src/ 转译得到
```

模型、贴图与声音可以放在工程内任何目录。

## 3. 一个能运行的例子

用代码生成五座塔，再用左右键移动一个金色的球。2026-12-23 实际运行通过。

`project.haniya`：

```json
{
  "format": 2,
  "id": "3f0c1d2e4b5a69788796a5b4c3d2e1f0",
  "name": "Towers",
  "version": "0.1.0",
  "entry": "dist/main.js",
  "source": "src/main.ts",
  "modulesDir": "dist",
  "tickHz": 60,
  "window": { "title": "Towers", "width": 1280, "height": 720, "resizable": true },
  "actions": {
    "left": ["key:KeyA", "key:ArrowLeft"],
    "right": ["key:KeyD", "key:ArrowRight", "pad:leftX"]
  }
}
```

`src/main.ts`：

```ts
import { Quat, Transform, defineAsset, defineComponent, defineMaterial, defineScene, defineSystem, f32, gen, geometry } from "@haniya/engine";

// 模型：默认 static，haniya build 提前算好，不进入玩家的运行过程。
const tower = defineAsset("tower", () => gen.mesh(geometry.merge([
  geometry.box({ width: 2, height: 4, depth: 2 }),
  geometry.transform(geometry.cylinder({ radiusBottom: 1.6, radiusTop: 0, height: 1.8 }), { position: [0, 2.9, 0] }),
])));
const ground = defineAsset("ground", () => gen.box({ width: 40, height: 0.2, depth: 40 }));
const ball = defineAsset("ball", () => gen.sphere({ radius: 0.6 }));

const Player = defineComponent("game.Player", { speed: f32(6) });

// 材质与地图：构建时执行一次，玩家直接加载。每个物体都能单独移动、换材质、删除，重跑代码后改动还在。
const stone = defineMaterial("stone", { baseColor: [0.55, 0.6, 0.7, 1], roughness: 0.8 });
const grass = defineMaterial("grass", { baseColor: [0.3, 0.5, 0.25, 1], roughness: 1 });
const gold = defineMaterial("gold", { baseColor: [1, 0.7, 0.2, 1], metallic: 1, roughness: 0.3 });

defineScene("yard", (scene) => {
  scene.add("ground", { mesh: ground, material: grass });
  const towers = scene.add("towers", { position: [0, 2, -8] });
  for (let i = 0; i < 5; i++) towers.add(`tower${i}`, { mesh: tower, material: stone, position: [(i - 2) * 5, 0, 0] });
  scene.add("player", { mesh: ball, material: gold, position: [0, 0.7, 0] }).with(Player);
  scene.add("camera", { lens: {}, position: [0, 7, 14], rotation: Quat.fromAxisAngle([1, 0, 0], -0.4) });
  scene.add("sun", { light: { kind: "directional", intensity: 1, castShadows: true }, rotation: Quat.fromAxisAngle([1, 0.4, 0], -0.9) });
});

defineSystem({
  name: "game.start", phase: "Begin",
  run(ctx) { if (ctx.tick === 0n) ctx.setAtmosphere({}); },
});

// 玩法：每个固定步执行一次。
defineSystem({
  name: "game.move", reads: [Player], writes: [Transform], after: ["game.start"],
  run(ctx) {
    const turn = ctx.action("right") - ctx.action("left");
    ctx.query([Player, Transform], q => {
      for (let i = 0; i < q.count; i++) q.Transform.position[i * 3] += turn * q.Player.speed[i] * ctx.dt;
    });
  },
});
```

更完整的例子是 [Starter](../Samples/Games/Starter/src/main.ts)（2D 街机小游戏，带 C++ 扩展）和 [StylizedBay](../Samples/Games/StylizedBay/src/main.ts)（风格化 3D 游戏，带自定义着色器、导入模型、界面与自动测试）。

## 4. 常用命令

先按 [README](../README.zh-CN.md#快速体验) 构建引擎，并执行 `npm install --prefix Tools/ts`。

| 目的 | 命令 |
| --- | --- |
| 类型检查并转译 | `python Tools/BuildTs.py <工程> --build-dir build-vk` |
| 打开窗口，保存后自动重载；按 `F6` 用鼠标修改场景 | `haniya preview <工程>` |
| 不开窗口运行、截图、拾取、录制与回放 | `haniya v2 <工程> <请求.json>` |
| 运行游戏自带的测试 | `haniya test <工程>` |
| 查出一帧中最慢的部分 | `haniya profile <工程>` |
| 固化静态内容，输出玩家运行的工程 | `haniya build <工程> --out <目录>` |
| 不开窗口修改场景，列出或撤回人工改动，导出 `.glb` | `haniya edit <工程> <请求>`，见 [Editing.md](Contracts/Editing.md) |
| 从发行内容查回源码 | `haniya trace <来源表> <位置或资产>` |
| 打包成独立游戏 | `python Tools/PackV2.py <工程> --build-dir build-vk --out <目录> --verify` |

`haniya` 位于 `build-vk/Release/`。使用自定义着色器的工程暂时不能打包，由 `M3-D` 解决。

## 5. 代码写出来的东西，最后是真正的模型和地图

| 内容 | 写法 | 玩家运行时 |
| --- | --- | --- |
| 模型、贴图、声音等固定内容 | `defineAsset`，默认 `static` | 直接加载，不运行生成代码 |
| 固定的地图 | `defineScene`，用循环、函数与分组摆放；也可以写场景文件，两者可混用 | 直接加载，不运行摆放代码；每个物体都能单独编辑，脚本仍能用 `ctx.sceneObject` 找到并修改 |
| 每局不同的内容 | `defineAsset` 的 `lifetime: "load"` | 开局时生成一次 |
| 敌人、子弹等临时出现的物体 | 系统中的 `ctx.spawn` | 运行时创建，模型仍是提前做好的 |

- `static` 内容不能读取时间、随机数或未声明的文件，否则构建时报错并指向源码行；需要随机时用带种子的 `SeededRng`。
- 给物体起稳定的名字（`member`），重新生成后才能对上人工改动，拾取时也能查到来源。

## 6. 哪些自己写

引擎只提供 AI 写不出来或写了跑不快的部分，其余都由游戏自己决定，分工见 [D-010](Decisions/D-010-RealAssetsAndNativeScripts.md) 第 2 节。

- **自己写**：玩法规则、存档系统、联机同步、界面控件、多语言、动作状态机、过场、粒子、破碎、天气与画风。
- **引擎提供**：渲染、输入、声音、文字与自动合批；物理、骨骼动画与寻路在 `M4`。
- **还没有的接口**：文件读写、网络、后台任务与代码生成声音在 `M3-O`。全部缺口与任务编号见 [D-009](Decisions/D-009-CapabilityFirst.md)。

## 7. 写法要点

- **实体 id 是 `bigint`**，不要转成 `number`。`ctx.spawn` 返回的 id 可以保存并跨步使用；当步只能对它用命令（`add`、`setTransform` 等）。
- **一次处理很多物体时用 `ctx.query` 的数组列**，不要逐个 `get` 与 `set`：后者的耗时在引擎一侧，编译也不会变快。
- **不要改写内置函数**（如 `Math.sin`、数组的迭代器），否则发行版的脚本退回解释执行。改写 `Math.random` 没有影响。
- **改画风先用着色器钩子**（`vertex`、`surface`、`light`、`sky`、`fog`、`effect`），阴影、实例化、剔除与拾取自动保留；不够用时再写完整着色器、自定义 Pass 或 Compute。
- **热重载失败时旧版本继续运行**，报错给出 TypeScript 的文件与行列。
