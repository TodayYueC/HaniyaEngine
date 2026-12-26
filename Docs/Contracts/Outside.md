# 文件、网络、世界状态、后台任务、按需加载与代码生成的声音（M3-O、M3-E）

游戏向外界提出的请求都用同一种写法：脚本在某一步提出，拿到一个 `Pending`，以后每步看它的 `state`。实现在 `Engine/Script/{Outside,NetApi,Tasks,Demand,AssetsApi,Parcel,StateApi}.cpp`、`Engine/Net/`、`Engine/Runtime/{UserFiles,ArrivalCodec}.cpp`；公开头为 `haniya/script/Outside.hpp` 与 `haniya/runtime/UserFiles.hpp`。小样例在 `Samples/Basics`。

```ts
if (!save) save = ctx.files.readText("save.json");
else if (save.state === "done") start(JSON.parse(save.value));
else if (save.state === "failed" && save.error.code === "missing") startNew();
```

- `state` 为 `waiting`、`done`（有 `value`）或 `failed`（有 `error.code` 与 `error.message`），由 TypeScript 按状态收窄类型。`cancel()` 立即变为 `failed`、`cancelled`。
- **失败不会中断游戏**：磁盘满、没有文件、任务抛错都是 `failed`。只有用法错误（如路径越界）当场抛出。
- **结果只在两步之间到达**，写入录制。回放时文件取自录制，不读写磁盘；后台任务重新执行，结果的校验值与录制不同时，回放报告 `arrived@<步>`。
- `haniya v2` 与 `haniya test` 没有真实时钟，每步开始前等所有请求完成，因此结果每次相同。只有与其他电脑保持连接时例外：对方按真实时间运行，所以每步也用真实的时长。`player --ticks <步数>` 相同；不带它的 `player` 与 `preview` 不等待。
- 脚本重载后，旧模块提出的请求作废，已经提出的写入仍会完成。

## 玩家的文件 `ctx.files`

`read`、`readText`、`write`、`list`、`remove`，按提出的先后执行，不占用游戏的线程；游戏退出前写完已提出的写入。

| 规则 | 说明 |
| --- | --- |
| 位置 | `player` 与 `preview` 用系统的用户目录，每个工程按 `id` 分开。`v2` 与 `test` 用临时目录，结束后删除；`v2` 请求中写 `"data": "目录"` 则保留 |
| 路径 | 相对路径，用 `/` 分隔，各系统规则相同：不接受 `..`、盘符、反斜杠、Windows 设备名等。指向目录外的符号链接报 `denied` |
| 写入 | 先写到旁边的临时文件并落盘，再整体替换。中断或磁盘满时旧文件不变 |
| 错误码 | `missing`、`full`、`denied`、`unavailable`、`failed` |

## 网络 `ctx.net`

| 写法 | 用途 |
| --- | --- |
| `ctx.net.fetch(url, { method, headers, body, timeout })` | HTTP 与 HTTPS 请求，得到 `Pending<HttpResponse>` |
| `ctx.net.socket(url)` | WebSocket 连接 |
| `ctx.net.host({ port, address, peers, timeout })` | 让其他电脑加入，走 UDP；`address: "127.0.0.1"` 只让本机的程序加入，适合测试 |
| `ctx.net.join("192.168.1.5:7777")` | 加入一台主机 |

- **连接的用法相同**：保存返回的对象，每步看 `state`（`opening`、`open`、`closed`），用 `receive()` 取走收到的全部消息。消息在取走之前一直保留，先后不变。
- **可靠与不可靠**：`send(数据)` 重发到对方收到为止，并保持先后。`send(数据, { reliable: false })` 只发一次，可能丢失（引擎自己不会因为网络拥挤而少发），晚到的旧消息自动丢弃，适合位置这类很快会被新值代替的数据。大块数据用另一个 `channel` 发送，不耽误其他消息。
- **失败有明确原因**，游戏继续运行：

| 对象 | `error.code` |
| --- | --- |
| `fetch`、`socket` | `unreachable` 找不到或没有应答，`timeout` 太久没有数据，`insecure` 证书不可信，`failed` 其他；`socket` 另有 `refused` 与 `lost` |
| `join` | `unreachable`，`full` 主机已满，`lost` 超过 `timeout` 秒没有音讯 |
| `host` | `denied` 端口被占用，或 `address` 不是本机的地址 |

- 服务器返回的 404 等是应答，不是失败，看 `ok` 与 `status`。对方正常关闭时 `error` 为 `null`。
- **主机的事件**：`receive()` 依次给出 `joined`、`message`、`left`。同一个人断线后再加入，得到新的 `peer`，由游戏用自己发的钥匙认出，做法见 `Samples/Basics/Together/src/room.ts`。
- **回放不联网**：收到的内容取自录制。退出游戏时，已经发出的消息会先送达，最多等一秒。
- **加入时会换端口重试**：没有应答时，从新的端口再连，间隔逐次加长，直到 `timeout`。原因是 VPN 与游戏加速器会把部分端口的回应送错地方；开发机上约五分之一的本机 UDP 连接因此失败，与引擎无关。
- **安全**：HTTPS 与 `wss` 校验证书，Windows 用系统的加密，其他系统用 Mbed TLS 与系统证书。主机与加入者之间**不加密**，不要传密码。脚本只能访问 `http`、`https`、`ws`、`wss` 与自己打开的端口。
- **互联网直连**需要主机的路由器转发 UDP 端口；引擎不提供打洞与中继。
- **试坏线路**：`haniya relay <主机端口> --delay 50 --jitter 10 --loss 2` 先打印加入地址，然后转发本机的数据包，每个方向各延迟、打乱和丢弃一部分，按 `Ctrl+C` 或到 `--seconds` 时结束并报告数量。
- **一台电脑上测试两个玩家**：主机与加入者各开一个程序，中间接 `haniya relay`。打包后的游戏用 `--hidden --data <各自的文件夹> --record <文件> -- <给游戏的参数>`，全部选项见 `haniya describe player`；开发时用 `haniya v2`，请求中写 `"launch": { "arguments": […] }`，并在加入之前先绘制一步（`"render": true`），因为首次绘制要准备着色器。`"data": X` 直接是 `ctx.files` 的目录，发行版的 `--data X` 则把它放在 `X/files`。可参考 `Samples/Basics/Together`。
- 底层用 libcurl 与 ENet，都在同一个网络线程上，第一次使用时才启动。

## 服务端：不开窗口、不用显卡

- 开发时 `haniya serve <工程> -- <给游戏的参数>`，发行版 `player --server -- <参数>`。按真实时间运行，不创建窗口、声音与显卡设备。
- `ctx.input.launch.server` 为真；`ctx.input.launch.arguments` 是 `--` 之后的参数，`preview` 与 `player` 也能传。两者写入录制。
- `console` 的内容直接输出。绘制相关的调用照常接受，不产生画面；`ctx.renderTexture` 得到空白贴图。
- 文件存在用户目录中工程文件夹的 `server` 下，与同一台电脑上的玩家分开；`--data` 可以另选。
- **结束**：Ctrl+C、关闭控制台或系统要求退出时，游戏再运行一步，其中 `ctx.input.closing` 为真，此时要求写入的文件会写完。关闭游戏窗口也是如此。

## 世界状态 `ctx.capture` 与 `ctx.restore`

- `ctx.capture(范围, 组件, { random })` 得到普通对象，可以直接 `JSON.stringify`。范围是一组组件或一组实体；`random` 带上 `ctx.random` 各序列的位置。
- 实体之间的引用存为序号，地图中的物体存为名字，网格与材质存为 `defineAsset`、`defineMaterial` 的键。没有稳定名字的内容记入 `lost`，不会悄悄丢掉。
- 父子关系也一并保存：地图中的物体挂到了运行中创建的物体下，恢复后仍在它下面；保存时没有父级的，恢复后也没有。数组一律存成普通数组。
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
- 随机数用 `new SeededRng(种子)` 或 `Math.random`，两者在回放中都一致；时钟读数在任务中不一致。

## 问显卡：`ctx.pick` 与读回

| 写法 | 得到 |
| --- | --- |
| `ctx.pick(x, y)` | 窗口这个像素上画着哪个实体，以及它在世界中的位置；没有时为 `null` |
| `ctx.readTarget("picture")` | 玩家看到的整幅画面，可做存档缩略图；也可以是 `"sceneColor"`（线性、后处理之前）、`"sceneDepth"` 或管线中的命名目标 |
| `ctx.readTexture(纹理, 区域?)` | 纹理的像素 |
| `ctx.readBuffer(缓冲, { offset, bytes }?)` | Compute 着色器写进缓冲的内容 |

- 都返回 `Pending`，随下一幅画面回答，通常晚一到三步，不会让画面停下来等。没有人问时不增加任何开销。
- **像素**：`{ width, height, channels, data }`，行从上到下。8 位与 16 位通道是整数（255 即 1.0），浮点、压缩格式与深度是 `Float32Array`。`{ x, y, width, height, mip, layer }` 只读一部分；3D 纹理的 `layer` 是切片。
- **`readTexture`**：载入的或游戏自己生成的纹理当场就有结果，在服务端也能用；着色器画出来的才需要等。
- **`pick`** 与玩家看到的完全一致：包括顶点着色器移动过的表面与画布上的图形，只认 `pickable` 的实体。每次多画一遍物体编号。
- 不同显卡的结果会有细微差别，因此答案写入录制，回放取录制的值。联机中需要各端一致的判断用 `ctx.raycast`。
- 不画画面的运行（`--server`）中失败为 `unavailable`；目标不存在、区域越界等为 `failed`，并写明原因，不影响画面。
- 窗口最小化时没有画面，问题等到下一幅画面再回答。
- `haniya v2` 与 `haniya test` 没有时钟，下一步开始前必定回答；这一步没有截图时会为此画一幅。

## 按需加载的资源 `ctx.assets`

默认情况下，资源在开局时全部载入。关卡、后面才出现的角色、音乐这类内容可以声明为 `onDemand`，用到之前再载入，用完归还内存。

```ts
const boss = defineAsset("boss", asset.model("Art/boss.glb"), { onDemand: true });
const cave = defineAsset("cave", (g) => makeCave(g.sessionSeed), { onDemand: true, lifetime: "load" });
// 在某一步中：
if (!loading) loading = ctx.assets.load([boss, cave]);
else if (loading.state === "done") ctx.spawnModel(boss);
```

- **在后台进行**：读文件、解码、检查，以及 `load` 生成器，都在其他 CPU 核心上执行，游戏照常运行。`static` 的内容由构建做好，发行版中只读取。
- **`done` 时已在显卡上**：有窗口时，贴图与网格先传到显卡，材质的渲染管线也先建好，然后才报告 `done`，所以显示它的那一帧不会停顿。
- `load` 接受一个或多个资源：名字、`defineAsset` / `defineMaterial` / `asset.*` 的返回值，或 `defineSky` 的天空。返回值有 `state`、`progress`（0 到 1）、`error` 与 `cancel()`。已经载入的当场为 `done`。
- **组成部分自动处理**：材质用到的贴图、按需资源之间共用的贴图只载入一次，最后一个使用者卸载后才释放。
- `unload` 在这一步结束时归还内存；仍在场景中的物体继续正常显示，销毁后才释放。正在进行的载入变为 `failed`、`cancelled`。没有声明 `onDemand` 的资源不能卸载，会当场报错。字体会一直留在内存中。
- `loaded(资源)` 说明现在能不能用。没有载入就使用时，报错写明要先调用 `ctx.assets.load`。
- 起始场景中的物体用到的资源总是在开局载入。其他场景用 `ctx.scenes.open` 打开时自动载入，也可以先用 `ctx.assets.load(场景)` 载入（[Scenes.md](Scenes.md)）。
- **脚本重载**后，已经载入的仍在。**回放**重新载入，内容与录制时不同就报告 `arrived@<步>`。
- C++ 扩展的算子、有扩展的工程中的 `asset.*`，以及 `bake.*`，只能在游戏的线程上执行：结果相同，但开发时会占用一步的时间；发行版读取做好的结果，不受影响。
- `haniya v2` 的 `describe` 在 `onDemand` 中列出每个按需资源以及是否已载入。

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
- `OnDemand`（`OnDemandTests.cpp`）：载入、共用的贴图、卸载后内存回到原值、取消、失败、重载、回放、中途退出、200 个请求同时进行，开发版与发行版逐行相同；内容文件的 200 处损坏与四种长度错误。
- `Net`（`Tests/Net.py`、`NetTests.cpp`）：对本机的 HTTP、HTTPS 与 WebSocket 服务器，以及一条单程延迟 50 毫秒、抖动 20 毫秒、丢包 5% 的 UDP 线路：300 条可靠消息双向按序到齐，40 万字节完整，人满、端口占用、无人应答、证书不可信、连接中断各有结果，回放一致。
- `Together`（`Tests/Together.py`）：服务端与两名玩家共三个进程，线路同上；中途一人断线后回来，三方得分相同。其中一条线路用 `haniya relay`。
- `MixerTests`：声音流与一次给全的声音逐样本相同，断流后继续、停止后接着放、结束与移除。
- `Basics`（`Tests/Basics.py`）：`Samples/Basics` 中的小样例通过自己的测试，且录制回放一致。
