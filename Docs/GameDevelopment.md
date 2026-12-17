# 游戏编程与扩展边界

> **2026-12-17 更新（[D-006](Decisions/D-006-OpenCoreAndTypeScript.md)）**：v2 新框架的唯一主力游戏与创作语言已定为 **TypeScript**（构建期执行 + 轻量嵌入式 JS 运行时），配合 **C++20 项目级原生扩展**与 **Slang** 着色器。原有 Lua 接口（v1 `Script.cpp` 与 R05 `Engine/GameAPI`）**已冻结，不再新增功能**。

## 1. 当前仓库里实际可运行的路径（诚实口径）

TypeScript 运行时处于 **M1 待实现阶段**。当前仓库里实际能跑通的仅有两条历史/过渡路径：

1. **旧 v1 单场景脚本（已冻结）**：如 [Glide 场景](../Samples/Glide.json) 与 [Glide.lua](../Samples/Scripts/Glide.lua)，每场景限单文件 Lua 回调，可由旧 `haniya` 与 `player` 运行、回放与导出。
2. **R05 Lua 模块过渡路径（已冻结，仅离线命令）**：位于 `Engine/GameAPI/`（见[历史契约](Contracts/GameAPI.md)），目前**仅接入了 `Apps/ModuleCommand.cpp`**，尚未接入 `player` 或编辑器，将在 M1 TS 运行时落地后淘汰。

## 2. v2 目标编程栈（M1–M3 落地，当前尚未实现）

| 层次 | 语言 | 典型用途 |
| --- | --- | --- |
| 主力创作与玩法 | **TypeScript** | 场景与实体编排、组件与系统、静态/加载/动态生成器、游戏专属 UI、关卡与状态机 |
| 高性能原生扩展 | **C++20**（`Extensions/<Name>/`） | 重几何算法、大规模模拟、第三方库封装（如物理/导航/特殊格式），不改 `Engine/` 源码 |
| GPU 渲染与计算 | **Slang** | 顶点与片元着色器、材质函数、后处理、Compute Shader |

### 典型项目结构（目标）

```text
MyGame/
├── project.haniya          # 工程清单（入口、依赖包、扩展、构建配置）
├── tsconfig.json           # 指向引擎生成的 @haniya/engine 类型声明
├── Assets/                 # glTF/GLB、纹理、音频等原始资产
├── src/                    # TypeScript 源码（ES 模块，支持 import）
│   ├── main.ts             # 组件、系统与入口注册
│   └── world.ts            # static / load / dynamic 生成器
├── Shaders/                # Slang 着色器（.slang）
└── Extensions/             # 可选：项目级 C++ 原生扩展
    └── FastSim/
```

### 概念示例（Three.js 式直观手感，具体签名以 M1 生成的 `.d.ts` 为准）

```ts
import {
  CanvasTexture,
  Mesh,
  defineAsset,
  defineComponent,
  defineSystem,
  geometry,
  material,
} from "@haniya/engine";

const Signal = defineComponent("street.Signal", {
  period: { type: "f32", default: 4, min: 0.5 },
  phase: { type: "f32", default: 0 },
});

// 默认 static：M3 起在构建期实体化为与 .glb 同构的静态资产，发行包调用数为 0
// 在 M5 编辑器中可直接像普通 .glb 一样拖动、改色、保留覆盖或一键导出 .glb
export const streetBlock = defineAsset("street.block", { length: 30, width: 6 }, (ctx, p) => {
  const signTex = new CanvasTexture(256, 64);
  signTex.fillRect(0, 0, 256, 64, "#1b263b").fillText("STATION", 24, 42, "#ffd166");

  // 高层风格化钩子：自动继承实例化、阴影、GPU 剔除、IBL 与 GPU ID 拾取
  const stylizedRoad = material.standard({
    color: "#22262e",
    roughness: 0.85,
    hooks: { file: "Shaders/stylized.slang", light: "toonLight" },
  });

  ctx.add(new Mesh(geometry.box(p.width, 0.2, p.length), stylizedRoad), { key: "road" });
  ctx.add(new Mesh(geometry.plane(2, 0.5), material.unlit({ map: signTex })), {
    key: "sign",
    position: [0, 3.2, -10],
  });
});

export const tickSignals = defineSystem({
  name: "street.tickSignals",
  phase: "pregame",
  run(ctx) {
    // TypedArray 批量读写、自定义材质参数、键鼠输入、2D 绘制与文字测量
  },
});
```

## 3. 核心设计约束

- **单一正式脚本 API**：只维护 TypeScript 一套正式绑定，以 `.d.ts` 作为 AI 与 IDE 的唯一类型契约；不并存 Lua/TS 双套新 API。
- **64 位句柄安全**：`EntityHandle` 与 64 位种子禁止以原始 JS `number`（精度仅 2^53 − 1）暴露，避免高代次或大种子失真。
- **开放而不封闭**：M2 起提供双层着色——高层风格化钩子（`vertex`/`surface`/`light`/`sky`/`fog`/`effect`，自动继承实例化、阴影、GPU 剔除、IBL、雾与 GPU ID 拾取），以及底层逃生舱（自定义顶点属性、缓冲局部更新、完整顶点+片元 Shader、离屏 RenderTarget、深度采样与 Compute Pass）。详见 [TechnicalDesign.md §4](TechnicalDesign.md)。
- **性能原则**：TS 负责编排与声明；静态生成在构建期执行并剥离；高频重计算通过批量原生接口、项目级 C++ 扩展或 GPU Compute 执行，避免在 JS 里每帧逐元素处理十万级对象。
- **安全与热重载**：热重载在候选宿主编译校验通过后于 tick 边界切换，失败保留旧模块并返回源码行列。纯数据检查不执行游戏代码；语言沙箱不能替代进程隔离。
