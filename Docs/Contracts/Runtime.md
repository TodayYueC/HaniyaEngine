# 工程文件与场景加载（M3-B）

作者工具与游戏共用一份 `project.haniya`。游戏可以只有 TypeScript 入口、只有场景文件，或两者都有。实现在 `Engine/Runtime`（`Project`、`Scene`、`Session`）。

## 工程文件

```json
{
  "format": 2,
  "id": "32 位小写十六进制",
  "name": "游戏名",
  "entry": "dist/main.js",
  "scenes": [{ "id": "场景 id", "path": "Scenes/场景 id.json" }],
  "startScene": "场景 id",
  "assets": [
    { "id": "资产 id", "path": "Models/crate.glb" },
    { "id": "资产 id", "content": "tower" },
    { "id": "资产 id", "content": "house", "member": "parts/window" }
  ],
  "build": { "cache": "目录", "cacheMiB": 32768, "include": ["Data"], "formats": ["webp"] },
  "optimize": { "levels": true, "shareEqual": true, "mergeDraws": true }
}
```

- `entry` 与 `scenes` 至少有一个。`startScene` 省略时取第一个场景。
- 资产要么是工程里的文件（`path`），要么是脚本用 `defineAsset` 声明的键（`content`）；`member` 只取模型的一个部件。
- 作者工具以前写的 `{ "version": 2, "projectId", "entry": <场景 id> }` 仍能打开，`MigrateV1.py` 也继续写这种形式。
- `optimize` 默认全开，只为对照或特殊情形关闭，含义见 [Renderer.md](Renderer.md) 的“几何优化”。
- 其余字段见 [Script.md](Script.md) 与 [D-007](../Decisions/D-007-JsRuntime.md)。

## 场景文件

场景文件就是作者工具保存的文件，格式见 [Schema.md](Schema.md) 与 [Overrides.md](Overrides.md)。运行时只读，由 [Editing.md](Editing.md) 的接口修改。

- 对象成为实体，`core.Origin` 记录场景 id、对象 id 与成员；`haniya v2` 的 `query` 在 `origin.scene`、`origin.object`、`origin.member` 中给出。
- 运行时认识 `engine.Transform3D`、`engine.Transform2D`、`engine.Visual`、`engine.Camera`、`engine.Light`。其他组件报错；脚本用 `defineComponent` 声明的组件以人工改动 `component:<名字>` 保存。
- 导入模型、脚本生成的内容和图片都经同一套内容图与 `spawnModel` 的同一段代码成为实体，没有另外的渲染路径。图片是一张不受光照的矩形；在 3D 对象上 100 像素为 1 米。
- 2D 对象使用像素坐标，x 向右、y 向下、角度顺时针，画在画布上。
- 只有场景的工程缺少相机或光源时补一个默认的；有脚本时由脚本决定。
- `defineScene` 的地图不必写进场景文件就会放进世界，`place: false` 除外；有了人工改动后，由同名的场景对象代表它。热重载只更新代码变动的物体。
- 人工修改（位置、旋转、缩放、染色、显隐、材质、组件、删除）总是优先于生成器的新结果。生成器改了同一个值，或成员已不存在时，记一条警告，文件里的修改保留。已提取的成员不再重复显示。
- 起始场景在第 0 步之前放好，脚本的第一步就能看到。
- `haniya preview` 会监视场景文件，保存后只更新变动的物体，游戏继续运行；也可以在窗口中直接修改，见 [Editing.md](Editing.md)。

## 验证

`SceneFileTests`：只有场景、2D、混用、作者工具保存后重开、重新生成后保留人工修改、旧格式、错误位置。截图、拾取与打包由 `Tests/V2Release.py` 覆盖。
