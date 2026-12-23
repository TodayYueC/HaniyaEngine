# 文件、世界状态、后台任务与代码生成的声音（M3-O）

游戏向外界提出的请求都用同一种写法：脚本在某一步提出，拿到一个 `Pending`，以后每步看它的 `state`。实现在 `Engine/Script/{Outside,Tasks,Parcel,StateApi}.cpp`、`Engine/Runtime/{UserFiles,ArrivalCodec}.cpp`；公开头为 `haniya/script/Outside.hpp` 与 `haniya/runtime/UserFiles.hpp`。小样例在 `Samples/Basics`。

```ts
if (!save) save = ctx.files.readText("save.json");
else if (save.state === "done") start(JSON.parse(save.value));
else if (save.state === "failed" && save.error.code === "missing") startNew();
```

- `state` 为 `waiting`、`done`（有 `value`）或 `failed`（有 `error.code` 与 `error.message`），由 TypeScript 按状态收窄类型。`cancel()` 立即变为 `failed`、`cancelled`。
- **失败不会中断游戏**：磁盘满、没有文件、任务抛错都是 `failed`。只有用法错误（如路径越界）当场抛出。
- **结果只在两步之间到达**，写入录制。回放时文件取自录制，不读写磁盘；后台任务重新执行，结果的校验值与录制不同时，回放报告 `arrived@<步>`。
- `haniya v2` 与 `haniya test` 没有真实时钟，每步开始前等所有请求完成，因此结果每次相同。`preview` 与 `player` 不等待。
- 脚本重载后，旧模块提出的请求作废，已经提出的写入仍会完成。

## 玩家的文件 `ctx.files`

`read`、`readText`、`write`、`list`、`remove`，按提出的先后执行，不占用游戏的线程；游戏退出前写完已提出的写入。

| 规则 | 说明 |
| --- | --- |
| 位置 | `player` 与 `preview` 用系统的用户目录，每个工程按 `id` 分开。`v2` 与 `test` 用临时目录，结束后删除；`v2` 请求中写 `"data": "目录"` 则保留 |
| 路径 | 相对路径，用 `/` 分隔，各系统规则相同：不接受 `..`、盘符、反斜杠、Windows 设备名等。指向目录外的符号链接报 `denied` |
| 写入 | 先写到旁边的临时文件并落盘，再整体替换。中断或磁盘满时旧文件不变 |
| 错误码 | `missing`、`full`、`denied`、`unavailable`、`failed` |

## 世界状态 `ctx.capture` 与 `ctx.restore`

- `ctx.capture(范围, 组件, { random })` 得到普通对象，可以直接 `JSON.stringify`。范围是一组组件或一组实体；`random` 带上 `ctx.random` 各序列的位置。
- 实体之间的引用存为序号，地图中的物体存为名字，网格与材质存为 `defineAsset`、`defineMaterial` 的键。没有稳定名字的内容记入 `lost`，不会悄悄丢掉。
- `ctx.restore(状态, { replace })` 在步末恢复，`replace` 指明先删除哪些旧实体。组件或字段已不存在时整体拒绝并指明位置，世界不变。
- 存档文件的结构、版本号与升级由游戏自己写，做法见 `Samples/Basics/SavedGame/src/save.ts`。

## 后台任务 `defineTask` 与 `ctx.tasks`

- `defineTask(名字, 函数)` 写在模块最外层，`ctx.tasks.run(任务, 输入)` 在另一个处理器核心上执行。任务可以使用工程内的模块与 npm 包，没有 `ctx`，看不到也改不了世界。
- 每个线程有自己的脚本运行时，第一次用到时创建，并只执行任务所在的模块。模块变量各线程独立，不要用它们在任务之间传递数据。
- **输入与输出**：数字、`bigint`（64 位内）、文字、列表、对象、`Map`、`Set`、TypedArray 与 `ArrayBuffer`，可以循环引用。函数与带方法的对象当场报错，并给出它在数据中的位置。
- **移交**：`transfer(值, [数组])` 把大块内存移交给对方而不复制，移交后原数组长度为 0。小于 512 字节的仍复制。
- **线程数**：默认为处理器核心数减一，由 `limits.taskThreads` 调整；多出的任务排队。每个任务沿用工程的脚本内存与调用栈上限，执行时间没有上限。
- 取消、重载与退出会停止正在执行的任务并等线程结束。
- 发行版中任务同样使用编译后的机器码。C++ 扩展的函数不能在任务中调用，因为扩展按单线程编写；报错会说明。
- 需要回放一致时，随机数用 `new SeededRng(种子)`，种子放在输入里。

## 代码生成的声音

| 写法 | 用途 |
| --- | --- |
| `defineAsset("名字", () => gen.sound({ rate, channels, samples }))` | 每次相同的声音，由 `haniya build` 提前算好 |
| `ctx.createSound({ samples, rate, channels })` | 每次不同的声音，在一步中算出 |
| `ctx.createSoundStream({ rate, channels })` | 边播放边送入样本：实时合成的音乐、引擎声、语音 |

- 三者都交给 `ctx.playSound`，音量、声像、速度、淡入淡出与总线的用法和声音文件相同。样本为 -1 到 1 的 `Float32Array`，双声道时左右交替。
- **声音流**：`queued` 是已送入、还没播放的秒数，用 `while (stream.queued < 0.1) stream.write(…)` 保持少量提前。送得太晚只会短暂无声，补上后继续。同一个流同时只由一个声音播放。
- `queued` 由声卡的实际进度决定，因此每步写入录制，回放时取录制的值。
- `release()` 归还内存，正在播放的 `createSound` 声音会放完；脚本重载时，旧模块的声音自动释放。
- **没有声音输出的电脑**上，时间照样流逝，声音流不会卡住。
- **不用耳朵也能检查**：`haniya v2` 的 `audio` 给出峰值、均方根、正在播放的数量与断流次数，`"keep": true` 之后可用 `"path"` 写出 WAV。预览窗口的 `state` 在 `sound` 中给出真实声卡上的断流次数。

## 验证

- `Outside`（`OutsideTests.cpp`、`TaskTests.cpp`）：读写、越界路径、写入失败保留旧文件、磁盘满（只在有 `/dev/full` 的 Linux 上，即 CI；Windows 上未测）、状态的读出与升级、任务的数据往返、各种错误、取消、退出、重载与回放，以及声音的次序、错误与录制。
- `MixerTests`：声音流与一次给全的声音逐样本相同，断流后继续、停止后接着放、结束与移除。
- `Basics`（`Tests/Basics.py`）：`Samples/Basics` 中的小样例通过自己的测试，且录制回放一致。
