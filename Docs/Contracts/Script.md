# v2 TypeScript 宿主契约（`Engine/Script`）

**状态**：已实现 `M1` 与 `M2-A/B/C/D/E/G/H/I`（最近更新 2026-12-23，新增内容见第 7–12 节）· 取代已冻结的 Lua `Engine/GameAPI`（见 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)、[D-007](../Decisions/D-007-JsRuntime.md)）。

## 1. 模块边界与依赖

- 目标：`haniya_script`（`cmake/Script.cmake`），公开头位于 `Engine/Script/include/haniya/script/{Types.hpp,Input.hpp,Events.hpp,PipelineTypes.hpp,Host.hpp}`。
- 公开依赖：`haniya_world`、`haniya_render`、`haniya_content`。
- 私有依赖：`haniya_quickjs`（`QuickJS-ng v0.18.0`，仅 4 核心 C 文件，无 `quickjs-libc.c`；`cmake/QuickJs.cmake` 在构建目录中修改其中的 `quickjs.c`）、`nlohmann_json`。
- `haniya_script_native`（`Engine/Script/Native/`，`cmake/ScriptNative.cmake`）把脚本翻译成 C，只由 `haniya_cook` 使用，`player` 不链接。`Services::compiled` 把编译好的库交给宿主，`Host::compiled()` 与 `describe` 的 `compiled` 给出使用情况。设计见 [D-011](../Decisions/D-011-CompiledScripts.md)，用法见 [Cook.md](Cook.md)。
- **零泄漏守卫**：`Tests/Contracts/Dependencies.py` 强制禁止公开头包含 `quickjs.h`、`nlohmann/json.hpp`、`lua.h` 或链接 `raylib`、`haniya_lua`、`haniya_gpu`。

## 2. `@haniya/engine` 单一来源契约

- `Engine/Script/Schema.cpp` 从同一份元数据与 `content::Registry` 生成：
  - `Host::builtinDts()` / `Host::generateDts()` / `Host::generateDtsFor(registry, services)`：`declare module "@haniya/engine"` 严格类型声明（零 `any` 索引签名，5 个核心组件各自具精确 `CoreComponentRef` 与 `ctx.add`/`ctx.set`/`ctx.remove` 重载，并自动并入扩展 `ext.*` 与 `gen.*`）；
  - `Host::describe()`：机器可读 JSON（模块、组件、系统、生成器、算子、扩展原生函数、预算、重载计数）。
- 无头 `.d.ts` 导出：`runtime::Session::dumpDts(projectPath)` 仅加载 `project.haniya` 声明的扩展到临时 `Registry` + `Services` 并生成完整 `.d.ts`，不调用 `simulation.start()`、不依赖 Vulkan，`Tools/BuildTs.py` 据此在 `build-c4`/`build-vk` 下完成无 `skipLibCheck` 的 `tsc --noEmit --strict` 与 `esbuild` 转译。
- **64 位句柄与种子**：`EntityId` 为 branded `bigint`（`(generation << 32) | slot`，`0n` 为 `NULL_ENTITY`）；`Seed64` 为无符号 64 位 `bigint`。C++ 边界严格拒绝原始 JS `number` 与超界值。

## 3. 组件与 TypedArray 批查询

- 支持 9 种字段类型：`f32`（`Float32Array`）、`f64`（`Float64Array`）、`i32`（`Int32Array`）、`bool`（`Uint8Array` `0/1`）、`vec2/vec3/vec4`（打包 `Float32Array`）、`entity`（`BigUint64Array`）、`string`（`string[]`）。
- 底层通过 `TypedPool`（SoA）注册到 `world::World::registerPool`，完整参与 `World::join`、`World::destroy` 与 `world::digest`。
- `ctx.query([CompA, ...], (q) => { ... })` 返回后通过 RAII 立即调用 `JS_DetachArrayBuffer` 分离所有临时视图；对只读列的任何篡改立即报 `access.undeclared` 且不修改世界；对可写列的 `NaN`/`Inf` 报 `value.invalid`。
- **批查询的写回**：列是副本。回调返回后先校验全部列，任何一个值不合法就整批不写入；然后只写回批数据中真正改过的值。
  - 逐个数字比较，`vec3` 只改了 `y` 就只写 `y`；旋转四元数、文字与句柄各算一个值。写入与原来相同的值等于没有改。
  - 回调内的 `ctx.set` 与内层查询当时就写入，不会被没改过的批数据覆盖。同一个值两边都改时，**以批数据为准**，与先后顺序无关。
  - 嵌套查询按结束的先后写回：内层先写，外层后写，同一个值以外层为准。内层看不到外层尚未写回的修改。
  - 自定义组件、内置组件与 C++ 扩展的 `query` 规则相同。扩展的 `query_column` 直接指向组件存储，没有副本，也没有写回。
- **`ctx.set(实体, Transform, …)` 与 `ctx.setTransform`** 的区别：

  | | `ctx.set(e, Transform, {…})` | `ctx.setTransform(e, {…})` |
  | --- | --- | --- |
  | 生效时间 | 立即，同一步的 `ctx.get` 与后面的系统都能看到 | 步末统一提交（`Publish` 系统之前），覆盖本步的 `set` 与查询 |
  | 没给出的字段 | 保持不变 | 恢复默认值 |
  | 当步 `spawn` 的实体 | 不可用，报 `handle.stale` | 可用 |
- 核心组件修改与原生列访问：`ctx.set` / `ctx.remove` 覆盖全部 5 个核心组件（`Transform`、`MeshInstance`、`Canvas`、`Light`、`Lens`）；`Host::columnOf` 供项目级 C++ 扩展系统按读写声明访问脚本定义 `TypedPool` 列（见 [Extensions.md](Extensions.md)），TS 侧通过 `ext.*` 调用扩展批量原生函数。

## 4. 模块加载、热重载与预算

- 支持 ES 模块相对 `import`，菱形依赖与**互相引用**都可以（`M4-M` 起），规则与标准相同：在对方执行之前就使用它的常量会报错，写明名字与位置；函数里用到则没有问题。
- `Host::reload` 在隔离候选 `QuickJS` 运行时内完成编译、内容图求值、调度检查与资源暂存；任何失败（语法错含 `file:line:col`、运行异常、超出 `Budget::memory`/`interrupts`/`maxStack` 或调度冲突）均回滚并**保留旧版 VM 与世界数据不变**；成功后按字段 `(name, kind)` 迁移保留组件数据，并复用 `render::Resources::Transaction::replace` 对网格/纹理/材质原地替换以保持已 `spawn` 实体的资源句柄稳定，随后释放不再使用的旧资源句柄（`Phase::Publish` 阶段禁止创建新资源）。
- **`ctx.spawn()` 返回的就是最终 id**，可以存进变量或组件跨步使用。实体在步末出现，当步只能对它用命令（`add`、`setTransform`、`setParent`、`setLabel`、`destroy` 等）；对应步失败时 id 作废。实体销毁后，槽位换代，再用旧 id 报 `handle.stale`。
- `ctx.spawn({ member })` 自动填充 `core.Origin`（含模块、系统、`file:line` 调用点、tick 与 `member`）。

- **内容的生命周期**：`defineAsset` 的 `lifetime` 为 `static`（默认，由 `haniya build` 提前算好）、`load`（开局时执行）或 `dynamic`（随游戏变化）。生成器函数收到一个参数 `g`：`g.seed`、`g.readText(路径)`、`g.readBytes(路径)`（文件须写在 `files` 中）、`g.sessionSeed`（`static` 不可用）、`g.tick`（只有 `dynamic` 可用），以及 `g.readModel(路径, { scale, origin })`：读出 `.glb`、`.gltf`、`.obj`、`.fbx` 等模型的节点与每个网格的几何，可以改造后交给 `gen.mesh`；主文件写在 `files` 中，它引用的 `.bin` 等自动登记，任一个变化都会重新构建，`load` 生成器用到的文件随发行版带走。`static` 生成器读取时间、`Math.random`、未声明的文件或运行时状态时报 `access.undeclared`，路径为 TS 行列：构建中全部 `static` 都检查；直接运行时只检查明写 `lifetime: "static"` 的，原有工程不受影响。发行输出不含 `static` 的代码，`load` 与 `dynamic` 保留，规则见 [Cook.md](Cook.md)。`onDemand: true` 的资源不在开局载入，由 `ctx.assets` 在后台载入与卸载，见 [Outside.md](Outside.md)。`Host::contentWork()` 与 `describe` 的 `content` 按生命周期分别给出生成器执行次数、求值次数，以及直接取自构建的产物数。
- **场景文件与脚本混用**：`ctx.sceneObject(对象名或 id, 成员?)` 返回打开着的场景中对象的实体，没有时为 `undefined`；场景里的资产可以引用脚本用 `defineAsset` 声明的键。格式与规则见 [Runtime.md](Runtime.md)；预制体、打开与切换场景见 [Scenes.md](Scenes.md)。
- **静态地图与材质（`M3-K`）**：`defineScene(键, (scene, g) => …)` 用 `scene.add(名字, {…})` 与 `.with(组件, 值)` 声明固定的地图，`defineMaterial(键, {…})` 声明固定的材质；两者与 `defineAsset` 的静态内容规则相同，读取时间、随机数或运行状态会报错到行列。放好的物体是普通实体，`ctx.sceneObject(地图, "village/house0")` 可以找到，之后随意移动、换材质或销毁；`ctx.material(键)` 取得材质。人工修改见 [Editing.md](Editing.md)。

## 5. 交互原语与运行时接入（`M1-C`）

- **2D 裁剪矩形**：`core.Canvas` 新增可选 `scissor?: [x, y, width, height]`（归一化视口坐标，左上原点）；Vulkan 渲染器在颜色与 GPU ID 拾取通道同步应用动态 `setScissor` 并打断不同裁剪矩形的合批，CPU `Frame::pickAll` 同步裁剪。
- **输入、窗口与文字/音频原语**：`ctx.input` 暴露 `keyDown`/`keyPressed`/`keyReleased`、鼠标坐标/增量/按键/滚轮、`width`/`height`/`logicalWidth`/`logicalHeight`/`dpiScale` 与 `focused`；窗口失焦或最小化时 `clearOnFocusLost()` 清空所有按住与瞬态输入，防止粘滞键。`ctx.measureText`/`ctx.layoutText`/`ctx.setLabel` 复用 `haniya_text`（分段样式、双向文字与表情见 [Text.md](Text.md)）；`ctx.playSound` 经 `systems::AudioQueue` 触发短音效，无音频设备时 `V2SdlAudio` 静音降级不崩溃。
- **鼠标按键**：`mouseDown` 等接受名字 `"left"`、`"middle"`、`"right"`、`"x1"`、`"x2"`，或从 1 开始的编号；其他值报错并列出对应关系，`haniya v2` 的 `mouseDown` 相同。
- **`ctx.setUniforms({ snow: 0.5 })`**：给所有着色器的同名参数一个共同的值，材质、Pass、天空与雾自己没有设置时使用；步末生效，保持到再次设置，`null` 取消。适合积雪、风、玩家位置这类全局变化，不必逐个改材质。
- **`haniya test` 检查材质**：第一步与结束时，画面里用到的材质若缺少着色器要的参数、贴图或缓冲，测试失败并写明是哪一项，与真正绘制时的错误相同。
- **运行时会话、确定性键鼠回放与观察**：无设备模块 `haniya_runtime`（`Engine/Runtime/`，`Project` + `Session`）负责校验 `project.haniya`（`format == 2`）、管理会话与隔离回调回放（通过 `Recorder::change("input", "state", ...)` 逐位记录每步 `script::InputState` 变化并在 `verifyReplay` 中精确重放，同时经 `world::replay` 的 `afterStep` 同步标签），分别接入 Vulkan `player`（`Apps/V2VulkanPlayer.cpp`）与无窗口 `haniya v2` 观察命令（`Apps/V2Command.cpp`）。

## 6. 开放渲染资源与双层着色绑定（`M2-A / M2-B`）

- **TypedArray 几何、纹理与缓冲（`ResourceMeshes.cpp` / `ResourceBuffers.cpp`）**：`StepContext` 暴露 `createMesh`（支持显式 `VertexLayout` + 多字节流或快捷 `attributes`）、`updateMesh`（顶点/索引局部脏区间更新）、`readMesh`（读出任何网格的几何，包括导入的模型与构建做好的网格；返回副本，格式与 `createMesh` 相同，改过后可直接再建一个；本步新建的下一步才能读）、`readData`（读出 `gen.data` 在构建时存下的字节，或 `asset.data` 载入的任意文件）、`readText`（同上，读成文字；不是 UTF-8 时报错并写明第几个字节）、`createTexture` / `replaceTexture`（33 种 `PixelFormat`、`2d`/`cube`/`2dArray`/`3d`、`usage` 位掩码与 `ArrayBufferView`）、`createBuffer` / `updateBuffer`（branded `BufferHandle` `bigint`，C++ 边界严格拒绝裸 `number`）。
- **开放材质与双层着色编译（`MaterialParse.cpp` / `ShaderParse.cpp`）**：`createMaterial` 与 `replaceMaterial` 可用 `from` 从任一材质（包括导入模型的材质）的全部取值开始，只改写出的字段，贴图写 `null` 表示去掉；同一步内多次替换同一材质或贴图时以最后一次为准，也可以替换本步刚创建的；二者支持全部 PBR 贴图槽、`blend`/`depthTest`/`depthWrite`/`cull`/`polygonOffset`、`displacementBounds`、命名 `uniforms`（13 种类型与标量/数组简写）、命名 `textures`（支持采样过滤/寻址覆盖）与 `buffers`（branded `BufferHandle`）；`compileShader(desc)` 经无后端依赖的 `Services::compileShader` / `HostCallbacks::compileShader`（`ShaderCompileRequest`）转发至宿主编译器，`Phase::Publish` 禁止调用。
- **`haniya v2` 着色器与 VVL 观察（`Apps/V2Command.cpp` / `Apps/V2Shaders.hpp` / `Apps/V2Pipeline*.hpp`）**：支持 `--validation` / `--require-validation` 退出前校验 VVL 零错误；启动时按序加载 `shadersDir` 内 `.slang` 及可选 `<stem>.shader.json` 伴生元数据；新增 `op: "shader"`（内联 `code` 或根内相对 `path`，支持 `mode: "compute"|"pass"` 与 `storageTextures`，编译失败返回含 `line <N>:<C>:` 的诊断并保留旧管线）、`op: "env"`（`skyShader`/`fogShader`/`time`）、`op: "viewport"`（改变尺寸，保留已设置的 `env`、`atmosphere` 与 `pipeline`）、`op: "atmosphere"` 与 `op: "pipeline"`（当前仅支持 `RenderPassDesc` 子集：`name`/`kind`/`slot`/`shader`/`after`/`before`/`dispatch`/`outputTarget`/`outputTexture`/`renderScene`/`renderSky`/`textures` 的 `target` 或 `texture`；`targets` 不支持 `usage`；`uniforms`、`buffers`、`storageTextures`、`camera`、`draw` 与管线状态请用 TS `setRenderPipeline`）。句柄为 `uint64` 或纯十进制字符串，负号、尾随字符与溢出均报错。
- **声明式 RenderPipeline 与默认氛围（`M2-C`：`PipelineTypes.hpp` / `AtmosphereParse.cpp` / `PipelineParse.cpp` / `PipelineDts.cpp`）**：`StepContext` 新增 `setAtmosphere(desc | null)` 与 `setRenderPipeline(desc | null)`，并扩展 `compileShader` 支持 `mode: "compute" | "pass"` 与 `storageTextures`；经无后端依赖 DTO 与 `Services` / `HostCallbacks` 转发至 `VulkanObservation`、`V2Command` 与 `V2VulkanPlayer`（`player` 零 Slang 依赖，`V2VulkanPlayer` 不引入 `V2PipelineJson.hpp`；其传递链接闭包仍含既有的 `nlohmann_json` 与 `haniya_lua`）；内联 `camera.lens` 支持 `orthographic`/`fovY`/`height`/`near`/`far`/`layers`。`Phase::Publish` 禁止修改，全部 `TextureHandle`/`BufferHandle` 字段严格要求 branded `bigint`（拒绝裸 JS `number`），`@haniya/engine` `.d.ts` 由 `ScriptTypecheck.py` 强制校验零 `\bany\b`。
- **管线可以分成几部分（`M4-I`）**：`ctx.setRenderPipeline(desc, { part: "名字" })` 只设定或（`null` 时）去掉这一部分，其余不动；不写 `part` 的是游戏自己的部分。可选包因此能加入自己的 Pass，不会覆盖游戏的管线。各部分的 Pass 可以用 `after` 互相引用；目标或 Pass 重名时报错。

## 7. 运行时上限、资源释放与输入（`M2-G`）

- **预算**在 `project.haniya` 的 `limits` 中设置，超出时报错写明当前值、需要的值与设置项：

  | 设置项 | 默认值 | 约束 |
  | --- | --- | --- |
  | `scriptMemoryMiB` | 2048 | 脚本堆，含当步尚未提交的命令 |
  | `scriptStackKiB` | 32768 | 调用栈 |
  | `scriptLoadMegaOps` / `scriptStepMegaOps` | 20000 / 2000 | 加载全部模块 / 一次系统运行的循环与调用次数（百万） |
  | `resourceMemoryMiB` | 按显存与系统内存确定 | 网格、纹理、材质与缓冲，以及单个素材解码 |
  | `voices` | 256 | 同时发声数 |
  | `taskThreads` | 核心数减一 | 同时执行的后台任务数，见 [Outside.md](Outside.md) |

- **释放**：`releaseMesh`、`releaseTexture`、`releaseMaterial`、`releaseBuffer`。释放后不能再被新对象引用；仍在使用它的实体、材质与 Pass 继续正常绘制，最后一处引用消失且 GPU 用完后才回收。`resourceStats()` 给出数量、字节数与等待回收的数量。
- **组件**：`query`、`get`、`has` 可读全部内置组件；`set` 只修改给出的字段，也支持自定义组件。
- **输入**：`ctx.input.gamepads`（热插拔、摇杆、扳机、按键）、`touches`、`mouseLocked` 与 `fullscreen`；`ctx.rumble` 震动；`ctx.setWindow` 设置鼠标锁定、光标、全屏、垂直同步、`maxFps`、标题与大小。这些输入全部进入录制与回放。
- **声音**：`playSound` 返回句柄，名字不存在时报错并列出已有的声音，可停止、暂停、继续、变调、变声像与淡入淡出；`setBus` 控制音量总线，主总线限幅，增益可大于 1。

## 8. 纹理、数学与几何（`M2-D`）

- `DataTexture` 按数值读写像素；`CanvasTexture` 在 CPU 上绘制矩形、圆角、路径、描边、渐变与文字，文字取字体轮廓，因此任意字号都清晰。二者交给 `createTexture`、`replaceTexture` 或 `gen.image`。
- `ctx.updateTexture(贴图, { x, y, width, height, layer?, pixels })` 只换掉一小块（`M4-I`）：同一步可以调用多次，只上传这些矩形，贴图与材质的句柄不变。左上角是 `0, 0`；像素格式与创建时相同，超出贴图或字节数不对时在调用处报错。带 mip 的贴图会重新生成 mip。
- `ctx.renderTexture` 用 Pass 着色器画一次纹理并生成 mip，发行版中同样可用。
- `defineShader(desc)` 在模块顶层声明着色器并返回它的名字，第一步之前编译好；字段与 `ctx.compileShader` 相同。热重载只重编改动过的。发行版收进哪些着色器见 [Cook.md](Cook.md)。
- `Vec2/3/4`、`Quat`、`Mat4`、`Ray`、`Box3`、`SeededRng`、`Curve` 与 `Scalar` 都是普通数组上的函数，结果可以直接写进组件、uniform 与网格。
- `geometry.*` 与 `gen.*` 使用同一批生成器和参数；另有 `merge`、`transform`、`normals`、`tangents` 与 `raycast`。轮廓校验近似线性：200,000 点 0.10 s，400,000 点 0.23 s。
- **场景射线（`M3-H`，`Engine/Render/Rays.cpp`，测试 `Rays`、`ScriptLibrary`，样例 `Samples/Basics/WindyMeadow`）**：
  - `ctx.raycast(射线, 选项?)` 返回最近的一个三角形，`ctx.raycastAll` 返回沿途每个实体最近的一处，由近到远。结果含实体、网格、距离、位置、法线、UV、三角形、重心坐标与材质槽；
  - 选项：`maxDistance`、`layers`、`backFaces`、`pickable`、`ignore`（实体或列表，连同它们的下级）；
  - 在 CPU 上按真实三角形精确计算，各平台结果相同，服务端也能用。系统的 `reads` 要包含 `MeshInstance` 与 `Transform`；
  - 本步用 `set` 或 `query` 做的改动立即生效，`spawn` 的实体从下一步起算。不知道顶点着色器移动了什么（用 `ctx.pick`），不含画布上的图形、点与线；
  - 实测（RTX 4070 SUPER 所在的电脑）：10001 个实体中第一条射线 3.5 ms，之后每个系统的第一条约 0.6 ms，1000 条约 0.7 ms，每条之前都移动一个物体时 1000 条约 1.2 ms。网格的三角形在第一条射线靠近时排序，一百万个三角形约 0.2 秒，应在载入时先发一条。

**烘焙（`M3-D`）**：`bake.texture`、`bake.material`、`bake.grade` 与 `defineSky` 把不变的着色器画成普通图片，只在模块顶层声明，规则与报错见 [Cook.md](Cook.md) 的“贴图、天空与调色的烘焙”，例子见 `Samples/Basics/BakedLook`。实现为内容算子 `bake.image`（`Engine/Content/Bake.cpp`），绘制由宿主提供（`Apps/BakePainter.cpp`），脚本层只描述要画什么（`Lib/Bake.js`、`BakeApi.cpp`）。

## 9. 素材（`M2-E`）

`asset.texture/model/sound/font`、`ctx.model` 与 `ctx.spawnModel` 见 [Import.md](Import.md)。扩展的 GPU 算子以 `gpu.<名称>` 出现，见 [Extensions.md](Extensions.md)。

## 10. 画面设置（`M2-H`）

- `ctx.setRenderSettings({ antialias: { msaa, taa, fxaa }, renderScale, levelOfDetail, shadows, ambient, interpolate })`，或在 `project.haniya` 写 `render`。每次调用替换全部设置，没写的取默认值。
  - `msaa` 可用的档位在 `ctx.input.msaa`，阴影贴图的上限是适配器的纹理边长；超出时报错写明本机的值。
  - `shadows` 除级联的设置外还有 `lampResolution`、`lampAtlas`（点光与聚光）和 `samples`（柔和阴影，由 `Light.radius` 开启）。
  - 抗锯齿、`renderScale` 与阴影只作用于 3D 画面，画布与文字始终按窗口原始像素绘制。各档的用途见 [Renderer.md](Renderer.md)。
  - `levelOfDetail` 是模型的形状在屏幕上最多可以差多少像素，默认 1；越大越快，0 永远画完整模型。
- **显示插值**默认开启：画面取最近两步之间的位置，最多晚一步，不改变模拟、回放与摘要。物体瞬移或镜头切换时调用 `ctx.skipInterpolation(实体)`，这一步直接出现在新位置，TAA 也不留残影。`interpolate: false` 关闭。
- **有状态的 Compute 粒子**：画面帧数与逻辑步数不同，每帧推进固定的量会让速度随刷新率变化。应在缓冲中保存上次的时间，用 `passTime()` 的差值推进。

## 11. 事件、动作与系统功能（`M2-I`）

- **事件**：`const Hit = defineEvent("game.Hit", { power: f32(1), who: entity() })`，字段类型与组件相同。系统在 `writes` 或 `reads` 中写上事件，用 `ctx.emit(Hit, {...})` 发送、`ctx.events(Hit)` 接收。
  - 第 N 步发出的事件在第 N+1 步可读，顺序是系统执行顺序，再是发出的先后，因此录制与回放一致。
  - 引擎的 C++ 系统用 `script::registerEvent<E>`，扩展用 `registerEvent`。同名事件共用一个通道，字段不一致时报错并列出两边的字段。
- **动作**：`project.haniya` 的 `"actions": { "jump": ["key:Space", "pad:south"], "right": ["key:KeyD", { "input": "key:KeyA", "scale": -1 }, "pad:leftX"] }`。
  - 可绑定键盘（按位置命名，如 `KeyW`）、鼠标、滚轮、手柄与触摸（分区域、虚拟摇杆）。
  - `ctx.action(名称)` 是当前值，另有 `actionPressed` 与 `actionReleased`。
  - 改键：`ctx.input.lastInput` 是玩家刚按下的输入，`ctx.rebind(名称, 绑定)` 立即生效，`null` 恢复默认。`player` 把改动写进用户目录的 `controls.json`，重开后仍有效；`--data <目录>` 指定别处。
  - 存盘失败（磁盘已满、目录只读等）时，新键位照常生效，游戏继续。标准错误输出一行 `controls are not saved: 路径: 原因`；从下一步起 `ctx.input.bindingsError` 是同样的路径与原因，游戏可据此提示玩家，之后某次改键存盘成功时变回 `null`。它随输入录制，回放一致。绑定写错或动作名不存在仍然抛出错误。
- **文字输入**：`ctx.setTextInput({ x, y, width, height, cursor })` 开启系统文字输入并告诉输入法候选框的位置，`null` 关闭。`cursor` 是新文字将要插入的位置（从 `x` 算起）；组字期间请保持在这段拼音的开头，不要跟着 `composition.cursor` 移动，否则候选框会停在中间的某个位置。Windows 自带的文本框也是把候选框固定在拼音开头。确定的文字在 `ctx.input.text`，未确定的在 `ctx.input.composition`，由游戏画在输入框里。
- **系统**：`ctx.quit()`、`ctx.setClipboard(文字)`、`ctx.requestClipboard()`（下一步在 `ctx.input.clipboard`）、`ctx.input.language`、`ctx.input.displays`。
- 以上输入全部进入录制与回放，包括剪贴板的内容与改键。

## 12. 观察、调试与自动测试（`M2-I`）

- **性能**：`haniya profile <工程> [--size 1280x720] [--warmup 60] [--steps 120] [--request 前置操作.json] [--gpu 序号或名称]`。
  - 先看 `findings`：几句话写明 CPU 与 GPU 是否超出每步的时间，以及最慢的系统、它在源码的位置和其中最慢的部分。
  - 其后是 `systems`、`parts`、`stages`、`passes`（平均、中位、P95、最差，由慢到快），以及逐帧的 `frames`（CPU、GPU、绘制与计算次数、三角形、进程、显存与脚本内存）和 `detail`。
  - 每帧画完才开始下一帧，所以 CPU 与 GPU 时间互不重叠；它不等于窗口中的帧率。
  - `ctx.measure("名称", () => …)` 在系统内部划出一段，出现在 `parts`。平时直接运行函数，不计时。
- **调试画线**：`ctx.debug.line/arrow/path/box/sphere/axes`，画在第一个相机的画面上，默认只在当步显示，`seconds` 可延长。只在 `haniya` 的截图与预览中出现，操作 `{ "op": "debug", "visible": false }` 可隐藏。`player` 不含这段绘制代码；其中 `ctx.debug.enabled` 为 `false`，调用在检查参数之前就返回。
- **自动测试**：`*.test.ts` 中用 `defineTest(名称, function* (t) { … })`，运行 `haniya test <工程> [名称的一部分] [--max-steps 36000]`。
  - 需要更久或启动参数时，由测试自己写明：`defineTest(名称, { maxSteps: 90000, arguments: ["--easy"] }, function* (t) { … })`。
  - 每个测试从新的一局开始。`yield n` 运行 n 步，`yield { op: … }` 执行一个 `haniya v2` 操作（截图、拾取等）并得到结果。
  - 通过输入操作游戏（`t.hold`、`t.press`、`t.mouse`、`t.type` …），只能查看世界，不能修改。
  - `t.check`、`t.equal`、`t.near`、`t.ok`、`t.until` 失败时给出所在步、对象（含生成它的系统与源码位置）、期望值、实际值与断言的位置；有失败时退出码不为 0。
  - 这些文件平时不加载，也不会被打包。
- **`haniya v2` 新增操作**：`settings`、`debug`、`profile`；`capture` 可带 `alpha`（两步之间的位置）与 `overwrite: true`（覆盖已有的图片；不写时目标已存在就报错。新图片完整写好后才替换，写入失败时原图不变），`step` 可带 `render: true`（逐步绘制，用于 TAA）；请求可带 `bindings`；三条命令都可用 `--gpu` 选择显卡。
- **录像**（实现在 `Engine/World/Replay`、`Engine/Runtime/SessionReplay.cpp`）：
  - `haniya test --record <目录>` 把每个测试存成 `<测试名>.replay`；打包后的程序用 `--replay <录像>` 重放，结束时输出一行 JSON：状态是否一致、哪一步开始不同。加 `--times <文件>` 同时记录每一帧的耗时。录像中的窗口大小取自 `--size`，应与游戏的窗口相同。
  - 种子、`Math.random` 与时钟（`Date`、`performance.now`）的读数都随录像重现，见 [Replay.md](Replay.md)。
  - 打包后的程序用 `--record <录像>` 记录玩家的操作，游戏出错退出时也会保存。`haniya v2` 的请求写上 `"play": "<录像>"`，就能走到其中任何一步截图、拾取和查询；改过代码或画面后仍按录下的操作走到底，`replay.divergedAt` 写明从哪一步起与录像不同；此时不接受 `input` 等改变这一局的操作。
- **源码位置**：`haniya scripts` 在 `dist/` 旁写出 `*.js.map`（不入库、不打包）。工程里有它时，报错、拾取、性能查询和测试失败都给出 TypeScript 的文件与行列；没有时给出 `dist/*.js` 的位置。损坏的映射文件会报错。实体的 `Origin` 本身仍记录 JS 位置，不影响摘要。

## 13. npm 包（`M3-N`）

- 工程自己的 `node_modules/` 中只做计算的包可以导入。`haniya scripts` 用 esbuild 把用到的名字打包成 `dist/npm/<包名>.js`，几个包共用的部分单独成块，只有一份；工程模块中的导入改写为相对路径，行号不变。引擎仍只认识工程内的模块。
- ES 模块与 CommonJS 都支持，`import * as x` 得到整个包。`export * from` 一个 CommonJS 包会报错，因为它的名字运行时才知道，要写出名字。
- `dist/npm/licenses.txt` 收集进入打包的每个包（含间接依赖）的名称、版本、作者与许可证全文，`haniya build --out` 复制为 `licenses/npm.txt`，缺少时拒绝输出。包没有写许可证时转译照常完成并给出提示。
- 找不到包、需要 Node.js 模块时，转译失败并说明哪个包需要什么。运行时使用浏览器或 Node.js 才有的全局名字，`ReferenceError` 后面附上原因和替代做法。

## 14. 预览窗口（`M2-F`、`M3-N`）

`haniya preview <工程> [--size 1280x720] [--gpu 序号或名称] [--camera x,y,z,yaw,pitch]` 在窗口中运行游戏，与 `player` 用同一段主循环（`Apps/V2Play`）。

- **自动重载**：保存 `src/**/*.ts` 后在后台转译，完成就重载脚本，世界保持不变；类型检查继续在后台进行，通过时发出 `checked` 事件，不通过时发出来源为 `types` 的 `error` 事件并显示在画面上，游戏照常运行新脚本。命令行运行 `haniya scripts` 时，类型不对就不写 `dist/`（[Package.md](Package.md) 第 2 节）。
- **编译器自己崩溃**：`tsc` 或 `esbuild` 以非 0 退出，又没有报告代码错误或打印了 Go 运行时的崩溃信息时，视为它自身崩溃（`Engine/Cook/Compilers.cpp`）。引擎删去可能写了一半的增量信息，重新启动一次，并在 `notes` 中注明；再次崩溃就返回一句话的错误。两次的完整输出写在 `.haniya/tsc.log` 或 `.haniya/esbuild.log`。代码中的错误不重试。曾出现一次 `runtime.minit: duplicatehandle failed; errno=6`，根因**未查到，也未复现**：10 个工程并发、连续 1,200 次启动（类型检查与转译同时进行）都没有再出现。检查启动代码时发现并发启动的程序会互相继承对方的输出管道，现已限定只继承自己的两个句柄；没有证据说明它与那次崩溃有关。
- **只重跑有变化的生成器**：代码、所用的值、声明的文件与全局对象都没有变的静态生成器，直接取构建缓存中的结果，规则与 `haniya build` 相同（`Engine/Cook/Reuse.cpp`，`Services::loading`）。没有写 `lifetime` 而读取了时钟的生成器每次都执行。`StylizedBay`（RTX 4070 SUPER）从保存到新画面：改一行普通脚本约 0.6 秒，改动整张地图的生成代码约 0.9–1.0 秒，此前都是 2.1 秒。缓存为空时，第一次打开要多花约 0.7 秒。
- 保存 `Shaders/*.slang` 或 `*.shader.json` 后只编译改过的那个着色器。只在第一步搭建场景的代码要按 `F5` 重新开局才会再次执行。
- **出错**：保留上一个可用版本，画面左下角显示文件、行列与原因。游戏运行中抛错时停在最后一帧，下一次改对后自动重新开局。
- **按键**：`F1` 自由相机（`WASD`、`QE`、鼠标、滚轮调速、`Shift` 加速），`F2` 隐藏数据，`F3` 调试画线，`F4` 暂停，`F5` 重新开局，`F6` 直接修改场景（见 [Editing.md](Editing.md)）。这六个键不会传给游戏。
- **左上角数据**：帧率、平均与最慢帧时间、逻辑、绘制与 GPU 耗时、绘制次数、步数。
- **供 AI 使用**：每次开局、重载或出错都向标准输出写一行 JSON；`--record <目录>` 为每个事件保存窗口画面，`--events <n>` 在 n 个事件后退出，`--hidden` 不显示窗口。
- **需要**：`haniya` 旁边有 `typescript/`，构建时自动放好。缺少时窗口照常打开，画面上说明原因。
