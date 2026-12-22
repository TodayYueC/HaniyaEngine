# v2 TypeScript 宿主契约（`Engine/Script`）

**状态**：已实现 `M1` 并扩展至 `M2-A/B/C` 开放渲染资源、双层着色、声明式 Pass 与默认氛围绑定（2026-12-18）· 取代已冻结的 Lua `Engine/GameAPI`（见 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)、[D-007](../Decisions/D-007-JsRuntime.md)）。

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
