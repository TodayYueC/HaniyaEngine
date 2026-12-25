# 预制体与场景切换（M4-J）

一个工程可以有许多场景。场景可以显示在别的场景里（其他引擎所说的预制体），也可以由脚本在游戏中打开、切换、叠加与关闭。实现在 `Engine/Content`（`scene.file`）、`Engine/Runtime`（`PlacedScenes`、`OpenScenes`、`SessionScenes`）与 `Engine/Script`（`ScenesApi`、`SpawnApi`、`Lib/Scenes.js`）。

## 两种场景，同一套规则

| | 场景文件 | `defineScene` |
| --- | --- | --- |
| 从哪来 | `haniya edit`、预览窗口或 AI 直接写 `Scenes/*.json` | 脚本 |
| 名字 | `project.haniya` 中该场景的 `name`，不写时是文件名（不含扩展名） | 键 |
| 何时进入世界 | 起始场景在开局，其余由脚本打开 | 默认在开局；`{ place: false }` 或 `{ onDemand: true }` 时由脚本打开 |

场景的名字与 `defineAsset` 等内容的键在同一个名字空间，重名会报错并写出两处位置。下面所有接受场景的地方，两种场景都可以用。

## 预制体：场景里的场景

```ts
const lantern = defineScene("lantern", (s) => {
  s.add("post", { mesh: post }).add("bulb", { light: { kind: "point" }, position: [0, 1.2, 0] });
}, { place: false });
defineScene("street", (s) => {
  for (let i = 0; i < 8; i++) s.add(`lantern${i}`, { model: lantern, position: [i * 4, 0, 0] });
  s.add("shop", { model: "shop" });   // Scenes/shop.json
});
```

场景文件的对象用 `haniya edit … '{"op":"add","shows":"lantern"}'` 显示另一个场景，工程的资产表中是 `{ "id": …, "content": "lantern" }`。

- **可以任意嵌套**。场景直接或间接显示自己时报错，并写出整条路径，例如 `house -> street -> house`。
- **成员名**是对象名连成的路径：`left/post/bulb`。同一层重名时，第二个起加 `#2`、`#3`。
- **改一处，处处更新**：场景改变后，所有显示它的地方跟着变；只有人工改过的字段保留改后的值，两边都改了时给出一条警告，写明用的是哪个值。人工改动由内到外叠加：里层场景自己的先算，外层的在其上。规则与导入模型、代码生成的地图完全相同，见 [Editing.md](Editing.md)。
- **在游戏中大量生成**：`ctx.spawnModel(场景, { position, parent, member })` 把它变成普通实体，返回 `root`、`nodes` 与按成员名查找的 `named`，例如敌人、房间与道具。

## 打开、切换、叠加与关闭

```ts
if (atTheDoor) this.next = ctx.scenes.open("dungeon", { replace: "all" });   // 在后台载入，旧场景照常运行
if (this.next?.state === "loading") showProgress(this.next.progress);
if (this.next?.state === "failed") console.error(this.next.error!.message);   // 旧场景还在
const shop = ctx.scenes.open("shop", { position: [40, 0, 0] });               // 叠加
shop.object("counter/keeper");                                               // 其中的实体
shop.close();
```

- **后台载入**：场景的每一部分各自在其他 CPU 核心上载入；有窗口时贴图、网格与渲染管线先准备好，出现的那一步不停顿。`progress` 是已就绪部分的比例。
- **同一时刻替换**：`replace` 中的旧场景在新场景出现的同一步离开，画面不会空一帧。`"all"` 还会取消仍在载入的场景。
- **失败不影响现状**：文件损坏、资源缺失时状态为 `failed`，`error` 写明原因，旧场景与内存都不变。
- **位置**：`position`、`rotation`、`scale` 与 `parent` 决定场景放在哪里。物体挂在 `root` 下；自己生成的实体以 `root` 为父时，会随场景一起离开。`root` 被销毁时场景随之关闭。
- **关闭**只销毁仍在场景中的物体：游戏改挂到别处的保留。只有它用到的内容随即释放；仍被别的场景、实体或 `ctx.assets.load` 使用的保留。
- **同一场景可以打开多份**。第二份起，`Origin.object` 末尾带 `#2`、`#3`，`ctx.sceneObject("id#2")` 可以找到，`ctx.capture` 与 `ctx.restore` 也据此分辨。恢复存档时先打开当时的场景，再 `restore`。
- **开局的场景**也在 `ctx.scenes.all` 中，它没有 `root`，可以同样替换。开发时它的内容留在内存中供工具修改；发行版会释放。
- **热重载**：打开着的场景跟随代码与文件变化；代码删掉了的场景会关闭并给出警告。**回放**在录制时的同一步打开场景。
- `ctx.worldMatrix(实体)` 给出连同所有父级的世界矩阵，用于在嵌套场景的标记点上放东西。

## 工具

- `haniya edit <工程> '{"op":"addScene","name":"cave"}'` 新建空场景，`{"op":"scenes"}` 列出全部。
- `haniya edit --scene cave …`、`haniya preview --scene cave` 编辑并观看起始场景以外的场景；`haniya v2` 的请求写 `"scene": "cave"`。
- 预览窗口跟随所有场景文件的变化。点到属于其他打开场景的物体时，会说明它是哪个场景、怎样编辑。
- `haniya v2` 的 `describe` 在 `scenes` 中给出全部场景文件与打开着的场景。

## 发行版

`project.haniya` 登记的全部场景都进入内容文件，不再带 `Scenes/*.json`；构建时逐个打开检查，任何一个损坏都会使构建失败，旧的发行版不变。静态生成器运行 0 次。报告的 `released.scenes` 列出场景名。

## 验证

- `OpenScenes`：三层嵌套与逐层人工改动；改预制体后只更新没改过的；循环、重名与错误的参数；切换、叠加、父级、关闭与多份；失败后保留旧场景；切换 40 轮后实体、资源与脚本内存不变；`spawnModel`；热重载；回放一致。
- `V2Scenes`（Vulkan 校验层与同步校验）：全部由命令建立工程，工程与发行版的 5 张画面逐字节相同；12 轮切换后显存与进程内存回到起点；预览跟随预制体；损坏的场景使构建失败且旧发行版不变。
