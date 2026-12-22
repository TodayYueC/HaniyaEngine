# v2 TypeScript 宿主契约（`Engine/Script`）

**状态**：已实现 `M1`、`M2-A/B/C` 与 `M2-G/D/E`（2026-12-22，新增内容见第 7–9 节）· 取代已冻结的 Lua `Engine/GameAPI`（见 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)、[D-007](../Decisions/D-007-JsRuntime.md)）。

## 1. 模块边界与依赖

- 目标：`haniya_script`（`cmake/Script.cmake`），公开头位于 `Engine/Script/include/haniya/script/{Types.hpp,PipelineTypes.hpp,Host.hpp}`。
- 公开依赖：`haniya_world`、`haniya_render`、`haniya_content`。
- 私有依赖：`haniya_quickjs`（`QuickJS-ng v0.18.0`，仅 4 核心 C 文件，无 `quickjs-libc.c`）、`nlohmann_json`。
- **零泄漏守卫**：`Tests/Contracts/Dependencies.py` 强制禁止公开头包含 `quickjs.h`、`nlohmann/json.hpp`、`lua.h` 或链接 `raylib`、`haniya_lua`、`haniya_gpu`。

## 2. `@haniya/engine` 单一来源契约

- `Engine/Script/Schema.cpp` 从同一份元数据与 `content::Registry` 生成：
  - `Host::builtinDts()` / `Host::generateDts()` / `Host::generateDtsFor(registry, services)`：`declare module "@haniya/engine"` 严格类型声明（零 `any` 索引签名，5 个核心组件各自具精确 `CoreComponentRef` 与 `ctx.add`/`ctx.set`/`ctx.remove` 重载，并自动并入扩展 `ext.*` 与 `gen.*`）；
  - `Host::describe()`：机器可读 JSON（模块、组件、系统、生成器、算子、扩展原生函数、预算、重载计数）。
- 无头 `.d.ts` 导出：`runtime::Session::dumpDts(projectPath)` 仅加载 `project.haniya` 声明的扩展到临时 `Registry` + `Services` 并生成完整 `.d.ts`，不调用 `simulation.start()`、不依赖 Vulkan，`Tools/BuildTs.py` 据此在 `build-c4`/`build-vk` 下完成无 `skipLibCheck` 的 `tsc --noEmit --strict` 与 `esbuild` 转译。
- **64 位句柄与种子**：`EntityId` 为 branded `bigint`（`(generation << 32) | slot`，`0n` 为 `NULL_ENTITY`，负 `bigint` 为当步 `Pending` 临时令牌）；`Seed64` 为无符号 64 位 `bigint`。C++ 边界严格拒绝原始 JS `number` 与超界值。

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

- 支持 ES 模块相对 `import`（允许菱形依赖），加载器构建有向依赖图并在 `normalize` 阶段检测**循环 `import`**（返回 `graph.cycle` 与完整环路）。
- `Host::reload` 在隔离候选 `QuickJS` 运行时内完成编译、内容图求值、调度检查与资源暂存；任何失败（语法错含 `file:line:col`、循环导入、运行异常、超出 `Budget::memory`/`interrupts`/`maxStack` 或调度冲突）均回滚并**保留旧版 VM 与世界数据不变**；成功后按字段 `(name, kind)` 迁移保留组件数据，并复用 `render::Resources::Transaction::replace` 对网格/纹理/材质原地替换以保持已 `spawn` 实体的资源句柄稳定，随后释放不再使用的旧资源句柄（`Phase::Publish` 阶段禁止创建新资源）。
- `ctx.spawn({ member })` 自动填充 `core.Origin`（含模块、系统、`file:line` 调用点、tick 与 `member`）。

## 5. 交互原语与运行时接入（`M1-C`）

- **2D 裁剪矩形**：`core.Canvas` 新增可选 `scissor?: [x, y, width, height]`（归一化视口坐标，左上原点）；Vulkan 渲染器在颜色与 GPU ID 拾取通道同步应用动态 `setScissor` 并打断不同裁剪矩形的合批，CPU `Frame::pickAll` 同步裁剪。
- **输入、窗口与文字/音频原语**：`ctx.input` 暴露 `keyDown`/`keyPressed`/`keyReleased`、鼠标坐标/增量/按键/滚轮、`width`/`height`/`logicalWidth`/`logicalHeight`/`dpiScale` 与 `focused`；窗口失焦或最小化时 `clearOnFocusLost()` 清空所有按住与瞬态输入，防止粘滞键。`ctx.measureText`/`ctx.setLabel` 复用 `haniya_text`；`ctx.playSound` 经 `systems::AudioQueue` 触发短音效，无音频设备时 `V2SdlAudio` 静音降级不崩溃。
- **运行时会话、确定性键鼠回放与观察**：无设备模块 `haniya_runtime`（`Engine/Runtime/`，`Project` + `Session`）负责校验 `project.haniya`（`format == 2`）、管理会话与隔离回调回放（通过 `Recorder::change("input", "state", ...)` 逐位记录每步 `script::InputState` 变化并在 `verifyReplay` 中精确重放，同时经 `world::replay` 的 `afterStep` 同步标签），分别接入 Vulkan `player`（`Apps/V2VulkanPlayer.cpp`）与无窗口 `haniya v2` 观察命令（`Apps/V2Command.cpp`）。

## 6. 开放渲染资源与双层着色绑定（`M2-A / M2-B`）

- **TypedArray 几何、纹理与缓冲（`ResourceMeshes.cpp` / `ResourceBuffers.cpp`）**：`StepContext` 暴露 `createMesh`（支持显式 `VertexLayout` + 多字节流或快捷 `attributes`）、`updateMesh`（顶点/索引局部脏区间更新）、`createTexture` / `replaceTexture`（8 种 `PixelFormat`、`2d`/`cube`/`2dArray`、`usage` 位掩码与 `ArrayBufferView`）、`createBuffer` / `updateBuffer`（branded `BufferHandle` `bigint`，C++ 边界严格拒绝裸 `number`）。
- **开放材质与双层着色编译（`MaterialParse.cpp` / `ShaderParse.cpp`）**：`createMaterial` 与 `replaceMaterial` 支持全部 PBR 贴图槽、`blend`/`depthTest`/`depthWrite`/`cull`/`polygonOffset`、`displacementBounds`、命名 `uniforms`（13 种类型与标量/数组简写）、命名 `textures`（支持采样过滤/寻址覆盖）与 `buffers`（branded `BufferHandle`）；`compileShader(desc)` 经无后端依赖的 `Services::compileShader` / `HostCallbacks::compileShader`（`ShaderCompileRequest`）转发至宿主编译器，`Phase::Publish` 禁止调用。
- **`haniya v2` 着色器与 VVL 观察（`Apps/V2Command.cpp` / `Apps/V2Shaders.hpp` / `Apps/V2Pipeline*.hpp`）**：支持 `--validation` / `--require-validation` 退出前校验 VVL 零错误；启动时按序加载 `shadersDir` 内 `.slang` 及可选 `<stem>.shader.json` 伴生元数据；新增 `op: "shader"`（内联 `code` 或根内相对 `path`，支持 `mode: "compute"|"pass"` 与 `storageTextures`，编译失败返回含 `line <N>:<C>:` 的诊断并保留旧管线）、`op: "env"`（`skyShader`/`fogShader`/`time`）、`op: "viewport"`（改变尺寸，保留已设置的 `env`、`atmosphere` 与 `pipeline`）、`op: "atmosphere"` 与 `op: "pipeline"`（当前仅支持 `RenderPassDesc` 子集：`name`/`kind`/`slot`/`shader`/`after`/`before`/`dispatch`/`outputTarget`/`outputTexture`/`renderScene`/`renderSky`/`textures` 的 `target` 或 `texture`；`targets` 不支持 `usage`；`uniforms`、`buffers`、`storageTextures`、`camera`、`draw` 与管线状态请用 TS `setRenderPipeline`）。句柄为 `uint64` 或纯十进制字符串，负号、尾随字符与溢出均报错。
- **声明式 RenderPipeline 与默认氛围（`M2-C`：`PipelineTypes.hpp` / `AtmosphereParse.cpp` / `PipelineParse.cpp` / `PipelineDts.cpp`）**：`StepContext` 新增 `setAtmosphere(desc | null)` 与 `setRenderPipeline(desc | null)`，并扩展 `compileShader` 支持 `mode: "compute" | "pass"` 与 `storageTextures`；经无后端依赖 DTO 与 `Services` / `HostCallbacks` 转发至 `VulkanObservation`、`V2Command` 与 `V2VulkanPlayer`（`player` 零 Slang 依赖，`V2VulkanPlayer` 不引入 `V2PipelineJson.hpp`；其传递链接闭包仍含既有的 `nlohmann_json` 与 `haniya_lua`）；内联 `camera.lens` 支持 `orthographic`/`fovY`/`height`/`near`/`far`/`layers`。`Phase::Publish` 禁止修改，全部 `TextureHandle`/`BufferHandle` 字段严格要求 branded `bigint`（拒绝裸 JS `number`），`@haniya/engine` `.d.ts` 由 `ScriptTypecheck.py` 强制校验零 `\bany\b`。

## 7. 运行时上限、资源释放与输入（`M2-G`）

- **预算**在 `project.haniya` 的 `limits` 中设置，超出时报错写明当前值、需要的值与设置项：

  | 设置项 | 默认值 | 约束 |
  | --- | --- | --- |
  | `scriptMemoryMiB` | 2048 | 脚本堆，含当步尚未提交的命令 |
  | `scriptStackKiB` | 32768 | 调用栈 |
  | `scriptLoadMegaOps` / `scriptStepMegaOps` | 20000 / 2000 | 加载全部模块 / 一次系统运行的循环与调用次数（百万） |
  | `resourceMemoryMiB` | 按显存与系统内存确定 | 网格、纹理、材质与缓冲，以及单个素材解码 |
  | `voices` | 256 | 同时发声数 |

- **释放**：`releaseMesh`、`releaseTexture`、`releaseMaterial`、`releaseBuffer`。释放后不能再被新对象引用；仍在使用它的实体、材质与 Pass 继续正常绘制，最后一处引用消失且 GPU 用完后才回收。`resourceStats()` 给出数量、字节数与等待回收的数量。
- **组件**：`query`、`get`、`has` 可读全部内置组件；`set` 只修改给出的字段，也支持自定义组件。
- **输入**：`ctx.input.gamepads`（热插拔、摇杆、扳机、按键）、`touches`、`mouseLocked` 与 `fullscreen`；`ctx.rumble` 震动；`ctx.setWindow` 设置鼠标锁定、光标、全屏、垂直同步、`maxFps`、标题与大小。这些输入全部进入录制与回放。
- **声音**：`playSound` 返回句柄，可停止、暂停、继续、变调、变声像与淡入淡出；`setBus` 控制音量总线，主总线限幅，增益可大于 1。

## 8. 纹理、数学与几何（`M2-D`）

- `DataTexture` 按数值读写像素；`CanvasTexture` 在 CPU 上绘制矩形、圆角、路径、描边、渐变与文字，文字取字体轮廓，因此任意字号都清晰。二者交给 `createTexture`、`replaceTexture` 或 `gen.image`。
- `ctx.renderTexture` 用 Pass 着色器画一次纹理并生成 mip。当前只在开发期可用，打包后的预编译属于 `M3-D`。
- `Vec2/3/4`、`Quat`、`Mat4`、`Ray`、`Box3`、`SeededRng`、`Curve` 与 `Scalar` 都是普通数组上的函数，结果可以直接写进组件、uniform 与网格。
- `geometry.*` 与 `gen.*` 使用同一批生成器和参数；另有 `merge`、`transform`、`normals`、`tangents` 与 `raycast`。轮廓校验近似线性：200,000 点 0.10 s，400,000 点 0.23 s。

## 9. 素材（`M2-E`）

`asset.texture/model/sound/font`、`ctx.model` 与 `ctx.spawnModel` 见 [Import.md](Import.md)。扩展的 GPU 算子以 `gpu.<名称>` 出现，见 [Extensions.md](Extensions.md)。

**限制**：`ctx.spawn()` 与 `spawnModel` 返回的 id 只在当步有效，之后用 `query` 取得正式 id（登记为 `M2-H`）。
