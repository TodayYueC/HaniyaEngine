# 场景编辑、断开联系与 `.glb` 导出（M3-K）

`Engine/Operations` 的 `SceneEditor` 是修改场景的唯一入口。命令 `haniya edit`、预览窗口（`M3-L`）和以后的编辑器都调用它，所以人和 AI 做同一修改，得到的文件逐字节相同。它只写 `project.haniya`、`Scenes/*.json` 和断开联系产生的 `.glb`，不改代码与导入的模型。玩家程序不链接它。

## 命令

```powershell
haniya edit <工程> '{"op":"list"}'
haniya edit <工程> requests.json
haniya edit --dry-run <工程> -
```

请求是一个对象或一个数组，也可以从标准输入读取（`-`）。数组中任何一条失败，整批都不保存，文件保持原样。没有场景的工程在第一次修改时得到第一个场景文件。

`object` 写场景对象的名字或 id，或 `defineScene` 的键；`member` 是其中的成员，如 `village/house2`，省略时指对象本身。写错的字段名会报错并列出可用的字段。

| `op` | 字段 | 作用 |
| --- | --- | --- |
| `set` | `object` `member` `values` | 改一个或多个字段，见下节 |
| `delete` | `object` `member` | 删除，下面的物体一起删除 |
| `copy` | `object` `member` `name` `translation` `rotation` `scale` | 复制成独立的场景对象，带上已有的人工改动；不给位置就放在原处 |
| `detach` | `object` `member` `file` | 断开与代码的联系，写成工程内的 `.glb`，返回 `losses` |
| `revert` | `object` `member` `field` | 撤回人工改动；不写 `field` 时连同下面的物体全部撤回，也会重新接上已断开的物体 |
| `keep` | `object` `member` `field` `pin` | 代码的值变了，仍以人工的值为准，以后不再提示这次差异；`pin` 为真时永不再提示 |
| `add` | `shows` `name` `parent` `translation` `rotation` `scale` `components` | 新对象，显示脚本的内容键、工程中的文件，或什么都不显示 |
| `rename` | `object` `name` | 给场景对象改名 |
| `undo` `redo` | | 同一批请求内的撤销与重做 |
| `list` | | 全部人工改动与断开的物体 |
| `objects` | `object` `member` | 场景中的物体、位置、组件与源码行 |
| `export` | `object` `member` `file` | 导出 `.glb`，不改场景，返回 `losses` |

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

**未测**：导出的文件没有在 Blender 等其他软件中打开过；Linux。
