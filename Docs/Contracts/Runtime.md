# 工程文件与场景加载（M3-B）

作者工具与游戏共用一份 `project.haniya`。游戏可以只有 TypeScript 入口、只有场景文件，或两者都有。实现在 `Engine/Runtime`（`Project`、`Scene`、`Session`）。

## 工程文件

```json
{
  "format": 2,
  "id": "32 位小写十六进制",
  "name": "游戏名",
  "entry": "dist/main.js",
  "scenes": [{ "id": "场景 id", "path": "Scenes/场景 id.json", "name": "town" }],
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

- 不认识的字段会报错并列出可用的名字，不会被悄悄忽略。画面设置不写在这里，由脚本用 `ctx.setRenderSettings` 决定。
- `entry` 与 `scenes` 至少有一个。`startScene` 省略时取第一个场景。`name` 是脚本与其他场景使用的名字，省略时为文件名，见 [Scenes.md](Scenes.md)。
- 资产要么是工程里的文件（`path`），要么是脚本用 `defineAsset` 声明的键（`content`）或另一个场景的名字；`member` 只取模型的一个部件。
- 作者工具以前写的 `{ "version": 2, "projectId", "entry": <场景 id> }` 仍能打开，`MigrateV1.py` 也继续写这种形式。
- `optimize` 默认全开，只为对照或特殊情形关闭，含义见 [Renderer.md](Renderer.md) 的“几何优化”。
- 其余字段见 [Script.md](Script.md) 与 [D-007](../Decisions/D-007-JsRuntime.md)。

## 打开游戏与加载画面（`M3-E`）

有窗口的程序（`player`、`haniya preview`）在另一个线程上打开工程：执行脚本、读取与生成内容、把开局的贴图与网格传到显卡、创建第一幅画面的管线。窗口线程一直处理事件并显示加载画面，因此系统不会把它当作“无响应”，加载途中也可以随时关闭。

```json
"window": { "loading": { "image": "Art/title.png", "fit": "cover", "background": "#102030", "bar": "#ffcc00" } }
```

- `image` 可用引擎支持的任何图片；`fit` 为 `cover`（铺满，裁掉边缘，默认）或 `contain`（完整显示）。`bar` 为 `false` 时不显示进度条。全部可以省略。
- 等待超过 0.4 秒才显示进度条。脚本仍在执行、总量未知时，亮条来回移动；总量已知后显示实际比例。
- `haniya build --out` 把图片复制进发行版，并确认能够解码；缺失或损坏时构建失败。
- 开局内容按显存余量提前上传：余量不足 256 MB 时停止，其余的在第一次绘制时上传。
- 加载期间按下的键不会传给游戏。
- **接口**：`HostCallbacks::opening` 报告进度并可以中止；`Session::open` 可以在任何线程执行，之后由使用它的线程先调用 `host().moveHere()`。C++ 扩展因此可能在另一个线程上载入与启动，但同一时刻只有一个线程使用它。
- **没有放到其他线程的**：创建显卡设备（约 0.4 秒，在第一幅加载画面之前）、游戏的第一步，以及开发时在游戏进行中首次编译新的着色器组合。

实测（RTX 4070 SUPER）：开局要生成约 10 秒的工程，窗口对系统询问的应答最慢 16 毫秒，加载途中关闭用时 0.25 秒。

## 场景文件

场景文件就是作者工具保存的文件，格式见 [Schema.md](Schema.md) 与 [Overrides.md](Overrides.md)。运行时只读，由 [Editing.md](Editing.md) 的接口修改。

- 对象成为实体，`core.Origin` 记录场景 id、对象 id 与成员；`haniya v2` 的 `query` 在 `origin.scene`、`origin.object`、`origin.member` 中给出。
- 运行时认识 `engine.Transform3D`、`engine.Transform2D`、`engine.Visual`、`engine.Camera`、`engine.Light`。其他组件报错；脚本用 `defineComponent` 声明的组件以人工改动 `component:<名字>` 保存。
- 导入模型、脚本生成的内容和图片都经同一套内容图与 `spawnModel` 的同一段代码成为实体，没有另外的渲染路径。图片是一张不受光照的矩形；在 3D 对象上 100 像素为 1 米。
- 2D 对象使用像素坐标，x 向右、y 向下、角度顺时针，画在画布上。
- 只有场景的工程缺少相机或光源时补一个默认的；有脚本时由脚本决定。
- `defineScene` 的地图不必写进场景文件就会放进世界，`place: false` 与 `onDemand: true` 除外；有了人工改动后，由同名的场景对象代表它。热重载只更新代码变动的物体。
- 人工修改（位置、旋转、缩放、染色、显隐、材质、组件、删除）总是优先于生成器的新结果。生成器改了同一个值，或成员已不存在时，记一条警告，文件里的修改保留。已提取的成员不再重复显示。
- 起始场景在第 0 步之前放好，脚本的第一步就能看到。其他场景由脚本打开，见 [Scenes.md](Scenes.md)。
- `haniya preview` 会监视场景文件，保存后只更新变动的物体，游戏继续运行；也可以在窗口中直接修改，见 [Editing.md](Editing.md)。

## 验证

`SceneFileTests`：只有场景、2D、混用、作者工具保存后重开、重新生成后保留人工修改、旧格式、错误位置。截图、拾取与打包由 `Tests/V2Release.py` 覆盖。
