# HaniyaEngine 与外部 Agent 协作

默认模型是**人提出意图，外部 Agent 交付提案，编辑器负责解释与验证**。
编辑器不登录 AI 服务，不读取聊天记录、不启动 Agent，也不会自动联网发送意见。

## 给使用者

1. 打开场景，点「圈选写意见」。在画面里按住鼠标左键画一圈，松开自动闭合。可以重画，也可以只写整幅画面的意见。Esc 取消。演示或试玩时进入批注会暂停画面。
2. 输入目标，例如「把圈内的屋顶换成蓝色，不要动灯和顶饰」，点「复制意见」。这一步先生成本地文件，再复制一段包含路径的任务说明。把它粘贴给能访问这个项目目录的 Codex 或其他外部 Agent。
3. Agent 在任务目录新建 `proposal.json`。回到编辑状态（试玩或演示中需先结束），停止拖动或输入，等待编辑器识别完整文件。可拖动中线比较原图和候选结果，F9 查看字段级差异，也可试玩。
4. 「保留修改」把提案作为一步可撤销的编辑操作，**还需点击保存**；「还原」退回提案前的状态。操作结束后，任务目录中的 `decision.json` 记录这次界面决定，不表示用户已将修改保存到磁盘。

任务默认在**当前场景旁**的 `.haniya/feedback/<场景文件名>/<任务编号>/`。双击桌面程序打开的是安装目录 `Examples` 中的可编辑副本，不一定是源码仓库的 `Samples`。以 `request.json` 的 `scenePath` 为准。若 Agent 在另一台计算机、沙箱或远程工作区，单独粘贴本地路径不能赋予访问权限。请确认允许分享后传递任务文件，并把返回的提案放回原任务目录。

任务含本机绝对路径、场景快照、物件属性及画面，可能含未公开游戏内容。仓库忽略此类目录，示例安装和游戏导出也不应携带任务包。无需留存时可自行删除任务目录。

## 给外部 Agent

读取 `request.json`，使用 `text` 理解意图，用 `annotated.png` 确认区域，`crop.png` 和 `view.png` 检查细节及周边。不要把文件名或屏幕坐标当作资产或实体 ID。

- `polygon` 使用左上原点的 960×540 逻辑像素坐标，`[]` 表示全图。`bounds` 为 `[左,上,宽,高]`。`crop.png` 是外接矩形的原始颜色，`mask.png` 白色部分才是选区。图像不含编辑器面板、手柄或玩法 HUD。
- `objects.png` 是完整的 GPU 对象 ID 图，按 `objects[].rgb` 对应到实体。`pixels` 是选区内可见像素，`totalPixels` 是整个画面内该对象可见像素，`overlapBounds` 是交集包围框。结果按 `pixels` 降序，最大面积不一定代表用户意图。被完全遮挡的物体不在此列表中。
- `entity` 是作者数据（含父级和相对资源路径）；`worldPosition`、`worldRotation`、`worldVelocity`、`renderColor` 是当前画面的实际状态。`context` 标明编辑、试玩或演示模式、时间步和可用动画、脚本指标。`selected` 是用户之前选中的对象，可能与圈选不同。
- `before.scene.json` 是当时的作者场景，不是游戏存档，也不复制外部资产。`unsaved:true` 表示其中可能有尚未写入场景文件的修改。不要用当前磁盘版本覆盖它。

默认只需在同目录写一个 UTF-8 `proposal.json`。按 `request.json` 中的 revision 和实际 ID 构造；`reply.example` 只是格式示例，不能照搬颜色。推荐先写临时文件再重命名。不要直接改原场景。示例：

```json
{
  "revision": 0,
  "actions": [
    {"op": "select", "id": "roof"},
    {"op": "set", "changes": {"color": "#428CCE"}}
  ]
}
```

多步编辑支持 `session` 的所有动作。错误字段、无效引用、资源缺失、版本或快照冲突都会阻止自动套用。已发生变化时，重新获取用户当前场景的任务包，不要只改 revision 来绕过冲突。

## 后台命令与直接改盘

```sh
haniya feedback Samples/Harbor.json Samples/Harbor.feedback.json
haniya inbox Samples/Harbor.json
haniya session Samples/Harbor.json <任务目录>/proposal.json
haniya check Samples/Harbor.json Samples/Harbor.check.json --proposal <任务目录>/proposal.json
```

`feedback` 使用隐藏图形上下文，可在最后指定一个尚不存在的目录。**自定义输出目录不在自动收件箱中**。意见 JSON 可附 `replay`（相对场景文件的回放路径）与 `tick` 复现指定画面。`inbox` 只读列出本地任务与回复路径，无需窗口。`session` 预演和 `check` 检查不会默认写盘，已绑定的录制仍要求场景版本一致。

如果 Agent 直接改了当前打开的场景 JSON，编辑器会在空闲时检测磁盘修改。两次轮询看到相同的文件时间与大小后再加载。左侧是编辑器原先的版本（可含未保存修改），右侧是已写盘的新版本。选「用本地版继续」只恢复内存内容，确认保存才覆盖外部结果。「采用磁盘版」后仍可在当前会话撤销。编辑器保存时会在写锁内再次核对原场景的规范化内容和 revision。外部工具不遵守文件锁时，仍应避免同时写入。

已经关闭编辑器且外部修改发生在启动之前，不能凭空还原旧画面。若有之前的快照可显式执行：

```sh
haniya diff scene.json before.scene.json
haniya edit scene.json --before before.scene.json
haniya editor-shot scene.json comparison.png --before before.scene.json
```

对照快照时将按当前场景目录解析资源，不能重建已被覆盖的模型、贴图或脚本字节。打开期间单独更改引用的 PNG / GLB 可利用缓存比较，不能据此还原资源文件。任意 C++ 源码、引擎二进制、Lua、音频或外部工程目录不属于场景文件自动对照范围。未改变文件时间和大小的特殊写入可能无法触发轮询。
