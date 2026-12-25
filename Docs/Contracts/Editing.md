# 场景编辑、断开联系与 `.glb` 导出（M3-K、M3-L）

`Engine/Operations` 的 `SceneEditor` 是修改场景的唯一入口。命令 `haniya edit`、预览窗口和以后的编辑器都调用它，所以人和 AI 做同一修改，得到的文件逐字节相同。它只写 `project.haniya`、`Scenes/*.json` 和断开联系产生的 `.glb`，不改代码与导入的模型。玩家程序不链接它。

## 命令

```powershell
haniya edit <工程> '{"op":"list"}'
haniya edit <工程> requests.json
haniya edit --dry-run <工程> -
haniya edit --scene cave <工程> requests.json
```

请求是一个对象或一个数组，也可以从标准输入读取（`-`）。数组中任何一条失败，整批都不保存，文件保持原样。没有场景的工程在第一次修改时得到第一个场景文件。`--scene` 编辑起始场景以外的场景，见 [Scenes.md](Scenes.md)。

`object` 写场景对象的名字或 id，或 `defineScene` 的键；`member` 是其中的成员，如 `village/house2`，省略时指对象本身。写错的字段名会报错并列出可用的字段。

| `op` | 字段 | 作用 |
| --- | --- | --- |
| `set` | `object` `member` `values` | 改一个或多个字段，见下节 |
| `delete` | `object` `member` | 删除，下面的物体一起删除 |
| `copy` | `object` `member` `name` `translation` `rotation` `scale` | 复制成独立的场景对象，带上已有的人工改动；不给位置就放在原处 |
| `detach` | `object` `member` `file` | 断开与代码的联系，写成工程内的 `.glb`，返回 `losses` |
| `revert` | `object` `member` `field` | 撤回人工改动；不写 `field` 时连同下面的物体全部撤回，也会重新接上已断开的物体 |
| `keep` | `object` `member` `field` `pin` | 代码的值变了，仍以人工的值为准，以后不再提示这次差异；`pin` 为真时永不再提示 |
| `add` | `shows` `name` `parent` `translation` `rotation` `scale` `components` | 新对象，显示脚本的内容键、另一个场景的名字、工程中的文件，或什么都不显示 |
| `rename` | `object` `name` | 给场景对象改名 |
| `addScene` | `name` | 新建空场景 `Scenes/<name>.json` |
| `scenes` | | 全部场景文件，标出起始的与正在编辑的 |
| `undo` `redo` | | 同一批请求内的撤销与重做 |
| `list` | | 全部人工改动与断开的物体 |
| `objects` | `object` `member` | 场景中的物体、位置、组件与源码行 |
| `export` | `object` `member` `file` | 导出 `.glb`，不改场景，返回 `losses`；`file` 从工程目录算起，也可以写完整路径 |

## 在预览窗口中修改（M3-L）

`haniya preview <工程>` 打开后按 `F6` 进入编辑：游戏暂停，镜头从当前画面开始自由移动，3D 画面上的二维界面暂时隐藏。再按一次回到游戏。

| 操作 | 做法 |
| --- | --- |
| 选中 | 点击。先选中整栋房子或整个模型，再次点击选中点到的部件；按住 `Ctrl` 点击直接选中部件 |
| 移动 | 拖动物体沿地面移动；拖动箭头沿一个方向移动 |
| 旋转、缩放 | `E` 或 `R` 换成旋转环或缩放柄，`W` 换回移动 |
| 复制、删除 | `Ctrl+D`、`Delete` |
| 撤销、重做、保存 | `Ctrl+Z`、`Ctrl+Y`、`Ctrl+S`；拖动中按 `Esc` 取消这次拖动 |
| 镜头 | 按住右键转动视角，同时用 `WASD`、`QE` 飞行；滚轮靠近，`F` 对准选中的物体。二维场景中右键平移，滚轮缩放 |

- 生成的物体、导入的模型和模型中的部件操作相同。脚本在运行中创建的物体不属于场景，点击时会说明它来自哪一行代码。
- 每个操作先变成上面表格中的一条请求再执行，并以 `edited` 事件写到标准输出，AI 可以看到人刚才改了什么，照样重做会得到同一个文件。
- **不丢改动**：拖动中窗口失去焦点，已拖到的位置算数；`F5` 重开、脚本重载都保留未保存的改动；其他程序改了场景文件时，未保存的改动叠加在新内容上；文件被写坏时保留现状并报错；有未保存的改动时，关闭窗口需要关两次。
- 场景文件变化后游戏继续运行，只更新变动的物体；`project.haniya` 中除场景与资产之外的内容变化时重新开始。

**由其他程序操作窗口**：加 `--control`，从标准输入每行读一个 JSON。可以是上表的任何请求，或 `save`、`state`（选中的物体与操作柄的屏幕位置，以及 `frames`：上次询问以来的帧数、平均与最慢帧时间、逻辑、绘制与 GPU 耗时；`sound`：有无声音输出、正在播放几个、声音流断过几次）、`close`，以及 `{"op":"input","events":[{"move":[x,y]},{"press":"left"},{"release":"left"},{"keyDown":"KeyE"},{"keyUp":"KeyE"},{"wheel":1},{"focus":false}]}`。每行得到一个 `answer` 事件。

## 可以改的字段

| 字段 | 值 |
| --- | --- |
| `translation` `scale` | 3 个数，相对父物体 |
| `rotation` | 四元数 `[x, y, z, w]` |
| `visible` | 真或假，连同下面的物体 |
| `tint` | 4 个数 |
| `material`、`material/<槽>` | 材质的内容键，如 `look.cloth` |
| `component:<组件>` | 真为加上，假为去掉 |
| `component:<组件>/<字段>` | 该字段的值，如 `component:Health/points`、`component:core.Light/intensity`；物体字段写成员名 |

加上组件和设置它的字段可以写在同一个请求里，与先后顺序无关。

## 代码变了以后

人工改动保存当时代码的值（`was`）与改成的值（`value`）。重新生成后始终使用人工的值，`list` 的 `state` 写明情况，`source` 给出 TypeScript 行列：

- `applied`：代码的值没有变。
- `codeChanged`：代码给出了新值（`code`），画面仍用人工的值。用 `keep` 或 `revert` 处理。
- `gone`：成员或字段已不存在，`why` 写明原因。改动留在文件里，成员回来时重新生效。

改了代码却因人工改动而看不到变化时，运行结果会直接说明：`haniya v2`、`test`、`profile` 的 `warnings` 与预览窗口的 `warning` 事件写明物体、字段、人工的值、代码的值与源码行，例如 `yard/crate: its translation was changed by hand and by its generator; the change by hand is used: [1, 0, 3], not [0.5, 0, 2.6] as in src/yard.ts:35:3`。

`haniya build` 的报告在 `released.byHand` 中列出同样的差异。成员按名字对应，重名物体依次得到 `tree`、`tree#2`，代码在中间插入一个会让后面的编号移动，所以值得手工调整的物体要有自己的名字。

代码不再定义某张地图时，工程仍能打开，记一条警告，改动保留。

## 断开联系

- 物体与它下面的一切写成 `<assetsDir>/<名字>.glb`，由新的场景对象显示，位置与外观不变；代码此后移动、改形或删除它都没有影响。
- `ctx.sceneObject(地图, 原来的成员)` 仍能找到它，脚本不用改。
- 再次导入时保留工程自己的着色器、参数、组件、自定义顶点数据与二维画布设置，这些写在 glTF 的 `extras.haniya` 中。
- 组件字段指向没有一起带走的物体时，该字段变为空，并写进 `losses`。

`losses` 列出**其他软件**看不到的内容：自定义着色器、每个物体的染色与参数、组件、隐藏状态、超过 8 位的贴图精度、部分混合与深度设置。用其他软件重新保存过的文件仍能导入；其中按编号引用的引擎数据不再可信，会略去并报告。

## 保存与冲突

- `save()` 先写新的 `.glb`，再经 `authoring::DocumentLock` 一次替换场景与工程文件；失败时旧文件不变。
- 文件在打开之后被别人改过时拒绝保存。`rebase()` 从磁盘上的新内容开始，重做尚未保存的操作；有一步做不到时维持原状并指出是哪一步。`reload()` 放弃未保存的改动。
- 撤销步数没有上限，保存之后仍可撤销。

## 验证

- `SceneEditor`：每个操作、写错的请求、撤销到底再重做、改代码后的三种状态、断开单个物体与整张地图、两个程序同时修改、相同操作得到相同文件。
- `GltfWrite`：引擎数据完整往返、其他软件重存、损坏的 `extras`、只有灯光的文件。
- `V2Edit`：用 `StylizedBay` 走完整命令。
- `V2PreviewEdit`：在窗口中用鼠标与键盘事件完成全部操作，与命令得到的文件逐字节比较；失焦、取消、撤销到底、外部修改、文件损坏、重开与关闭；导入的模型及其部件；二维场景；发行版画面与工程相同。

**已知边界**：重名物体按出现次序编号（`pine#128`），代码增减前面的同名物体后，改动会落到另一个上；需要手工调整的物体请给单独的名字。一次只能选中一个物体，多选与对齐属于 `M5`。

**未测**：导出的文件没有在 Blender 等其他软件中打开过；Linux。
