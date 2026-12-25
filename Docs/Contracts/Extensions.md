# 项目级 C++ 原生扩展契约（`Engine/Extensions`）

**状态**：已实现，ABI 版本 8（`M1-D` 建立，`M2-E`、`M2-I`、`M3-G`、`M4-B`、`M4-C`、`M4-E` 与 `M4-I` 扩充，2026-12-26）· 依据 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)、[D-007](../Decisions/D-007-JsRuntime.md) 与 [D-009](../Decisions/D-009-CapabilityFirst.md)。

## 1. 模块边界

- **C11 ABI**：`haniya/ext_abi.h` 只包含 `<stddef.h>` 与 `<stdint.h>`。所有结构体带 `struct_size`，错误写入 `HaniyaExtError`，不跨 DLL 传递 STL 对象或堆所有权。
- **C++20 包装**：`haniya/ext.hpp` 只依赖上面的头与标准库。扩展只需链接接口目标 `haniya_ext_headers`，不链接任何引擎库。
- **加载器**：`haniya_extensions`，公开头 `haniya/extensions/Loader.hpp` 不含系统或第三方头，由 `Tests/Contracts/Dependencies.py` 检查。

## 2. 版本检查

扩展必须导出 `haniya_extension_abi()`，返回编译时的 `HANIYA_EXT_ABI_VERSION`；包含 `ext.hpp` 会自动导出。加载器先读它，再调用其他入口：

- 没有这个符号，说明扩展按 ABI 1 编译，报错要求用当前头文件重新编译；
- 版本不同时，报错写明扩展的版本和引擎的版本。

另一个必需入口是 `haniya_extension_register(host, out_desc, err)`，返回 0 表示成功；可选入口是 `haniya_extension_unregister(state)`。

## 3. 可以注册的七类能力

| 能力 | 注册函数（`ext.hpp`） | 从 TS 使用 |
| --- | --- | --- |
| 批量函数 | `registerFunction` | `ext.<名称>(...)` |
| 内容算子：网格、图像、材质、层级、声音、字体 | `registerOperator` | `gen.<名称>(输入…, { 参数 })` |
| 导入器 | `registerImporter` | `asset.texture` / `asset.model` / `asset.sound` / `asset.font`，按内容识别 |
| GPU 算子（Slang） | `registerGpuOperator` | `gpu.<名称>`，交给 `ctx.compileShader` |
| ECS 系统 | `registerSystem` | 按声明的阶段与读写自动调度 |
| 事件 | `registerEvent` | `defineEvent` 同名同字段，双向收发 |
| 原生 Vulkan | 导出 `haniya_extension_vulkan` | `ctx.setRenderPipeline` 中 `{ native: "名称" }` 的 Pass |

- **函数**。参数支持数字、布尔、字符串、`u64` 与六种 TypedArray 原地切片；返回值除标量外还可以是缓冲区，TS 侧得到自己的 TypedArray，类型由 `dts_sig` 写进 `.d.ts`。
- **内容算子与导入器**。二者写入同一个 `HaniyaContentOutput`，可多次调用 `image`（像素，任何格式、图层、立方体、体积与动画）、`encoded_image`（交给引擎已有解码器）、`material`、`node`、`mesh`（可分多种材质，可带着色器自用的顶点数据）、`sound`、`font`、`encoded_font` 与 `loss`。多个节点可以显示同一个网格。产物与 `.glb` 导入的数据结构相同，没有扩展专用的渲染路径。
- **输入其他内容**。算子用 `inputs` 写明每个输入的名称、种类、能否省略，`more_inputs` 表示后面还可以跟任意多个。每个输入是一个 `HaniyaContentView`，里面的描述与输出用的相同，指针直接指向引擎的数据，压缩贴图已经解开；`texelsOf(input)` 把任何格式的图片读成浮点数。种类或数量不对时，在算子运行前报错。
  - `keep` 原样交出输入中的一张图片、一种材质或一个网格，`keep_model` 把整个模型（含灯光、相机）放在新节点下，放多次时共用网格。描述中没有写到的东西都保留。
  - 修改材质时，把 `like` 设为 `keep` 得到的序号加一，清漆、自定义着色器等没有写到的属性照旧。
- **字体**。`font` 收轮廓（可用 TrueType 的二次曲线）或像素、距离场图片，单位任意，另有字距；`encoded_font` 收内存中的字体文件。做出的字体与 `asset.font` 一样用于标签与画布。
- **导入器**给出扩展名和“内容是否匹配”的判断，请求里有工程写下的 `usage`、`frames`、`layer`、`face`、`track` 等选项，可通过回调读取同一工程内的相邻文件；读过的文件进入构建键，修改后会重新导入。`strict` 模式下报告了 `loss` 的导入会被拒绝。
- **GPU 算子**以 Slang 源码注册，可以是材质、Pass 或 Compute。在模块顶层写 `defineShader(gpu.<名称>)`，或在第一秒内交给 `ctx.compileShader`，构建就会把它编进发行版。
- **系统**用 `query(ctx, 组件...)` 一次取得多个组件匹配的实体与列，内置组件（如 `core.Transform`）与 TS 定义的组件用法相同。写入在回调返回后校验，只写回改过的值，规则见 [Script.md](Script.md) 第 3 节；没有声明的读写会报错。
- **事件**在系统中用 `emit(ctx, 名称, 字段…)` 发送，用 `events` 逐个读取。顺序与时机和 TS 相同，见 [Script.md](Script.md) 第 11 节。扩展之间也可以只靠事件名互通。

## 3a. 原生 Vulkan（`M3-H`，`haniya/ext_vulkan.h`）

用于引擎没有封装的能力：硬件光线追踪、Mesh Shader、厂商库等。样例是 `Samples/Extensions/HardwareRays`，测试是 `NativeExtension`。

- **可选**：只有包含 `haniya/ext_vulkan.h` 的扩展需要 Vulkan 头文件，工程内构建时链接 `haniya_ext_vulkan`。其他扩展与公开头不接触 Vulkan 类型，ABI 版本不变。
- **先声明**：`haniya_extension_vulkan` 返回若干 `HaniyaVulkanDesc`，写明名称、需要的设备扩展、功能（用 `HANIYA_VULKAN_FEATURE` 逐项写）以及网格缓冲、`ctx.createBuffer` 缓冲额外需要的用途。引擎在创建设备之前读取，并在创建时开启。没有扩展声明时，设备与缓冲和以前完全相同。
- **显卡缺少时**：游戏不启动，报错写出显卡缺少的每个扩展与功能。提供了 `unavailable` 的部分改为停用，游戏照常运行。脚本用 `ctx.input.nativeProblem("名称")` 询问，能用时为 `null`，否则是原因；结果写入录制，回放走同一条路。服务端不画画面，一律不可用。
- **`start` / `stop`**：拿到设备、队列、取函数的入口与绑定表；`stop` 之前引擎已等显卡做完。自己提交命令时用 `lock_queues` / `unlock_queues` 包住。
- **`record`**：在 Pass 所在的位置，向引擎的命令缓冲录制。`kind: "graphics"` 时已开始向 `outputs` 与 `depthTarget` 绘制，视口与多重采样由引擎设好；`kind: "compute"` 时可录制任何命令。Pass 中写的纹理、缓冲、参数按名字取得，图像已处于头文件写明的布局，前后各有一道完整屏障。
- **`scene`**：给出这一帧全部网格的顶点缓冲、索引缓冲与偏移（小网格共用一个索引缓冲）、地址、顶点格式、版本号，以及每个实体的矩阵、图层与 `params`，可直接用来建立加速结构。
- **`later`**：显卡用完这次录制的内容后再执行，用来销毁被替换的对象。
- **引擎着色器也能追踪光线**：扩展把场景加速结构的地址写进缓冲，工程中的 Slang 着色器用 `RaytracingAccelerationStructure(buffer_x.Load2(0))` 与 `RayQuery` 读取，材质的 `light`、`ambient` 钩子同样可以。
- **检查**：`haniya v2 --validation` 也检查扩展录制的命令；没有安装校验层时会在标准错误中说明。
- **实测**（1920×1080，RTX 4070 SUPER，11 个实体、其中 1 个网格每步重写）：建立加速结构 0.21 ms，带 8 条阴影光线与 1 条反射光线的场景 0.73 ms。UHD 770 不支持光线追踪，同一个游戏改用阴影贴图运行。两块显卡的校验层与同步校验均为 0 错误。
- **未测**：Linux 上运行；RTX 之外的光追显卡；扩展自己向队列提交命令。

## 3b. 系统读写世界（ABI 5–8，`M4-B`、`M4-C`、`M4-E`、`M4-I`）

除 `query` 外，`HaniyaSystemCtx` 还提供下面的函数，物理、导航等库靠它们工作。给出的指针到系统返回为止有效；读写仍须事先声明。

| 函数 | 作用 |
| --- | --- |
| `entities`、`texts` | `defineComponent` 组件的全部实体，以及文字字段 |
| `text_version` | 某个文字字段可能变化后给出另一个数，没有变化时不必再读；`ext_table.hpp` 已按此处理 |
| `instances`、`set_instances` | 实体的 `Instance`：网格、材质、颜色、4 个参数、图层与两个开关，成批读写 |
| `poses`、`set_poses`、`parents` | 世界中的位置与朝向，含全部父级；写入时自动换算到父级之下，缩放不变 |
| `moves`、`changes` | 某一时刻之后哪些实体被移动、哪些增减了组件或子级，用来跳过没有变化的 |
| `shown`、`meshes`、`geometry` | 实体及其子级显示的网格、变换与顶点；网格被修改后版本号不同 |
| `data` | 已载入的 `data` 内容，例如构建时算好的碰撞形状 |
| `rig` | 已载入模型的骨架、形状与动作；重新生成后版本号不同 |
| `pose`、`set_pose` | 实体的 `core.Pose`：每个关节 12 个数与各形状的权重 |
| `transforms`、`set_transforms` | 实体相对父级的变换，含缩放 |
| `name` | 实体的名字与创建它的源码行，用于报错 |
| `sound` | 已载入声音的样本、采样率、声道数与循环区间；重新生成后版本号不同 |
| `hold` | 让 `data` 或 `sound` 给出的指针在步结束后仍有效，可交给其他线程，用完调用 `release` |

- **参与混音**：`Host::registerMixer(名称, 函数)` 的函数由声音线程对每块声音调用三次：`SOUNDS` 时加入自己的声音，`BUSES` 时处理各总线，`MASTER` 时处理总和。`block->bus(名字)` 给出该总线的样本（左右交替）与音量、是否暂停。`patient` 为真时是离线试听，应等待尚未解码的内容，而不是跳过。声音线程不能等待游戏线程，两者之间用消息传递；`audio-streaming` 是完整用法。
- **数据内容**：输出种类 `HANIYA_CONTENT_DATA` 保存任意字节与一个说明它是什么的 `type`。脚本用 `gen.data({ bytes, type })` 制作，用 `ctx.readData` 读取。
- **`haniya/ext_table.hpp`**（可选，只依赖 `ext.hpp`）：把组件的列读成表，指出新增、改变与消失的行；提供按实体查找的 `ByEntity`、带位置的报错 `wrong`、存档用的 `save` / `load` 与 `toText` / `fromText`。两个物理包是完整用法。
- **`haniya/ext_save.hpp`**（可选）：`Writer` 与 `Reader` 用同一段代码写出和读回库中的全部状态，实体会换成能长期保存的名字。动画包与 2D 物理包使用它。
- 注册结束后仍可以用 `Host::log` 写日志。
- **Linux 上能否卸载**：带析构函数的 `thread_local` 变量和对外可见的模板会让系统一直保留动态库，重载扩展时仍运行旧代码。临时结果请放进扩展自己的状态，并隐藏内部符号；`cmake/Packages.cmake` 的 `haniya_package` 已按此设置。

## 4. 安全边界与生命周期

- `project.haniya` 的 `extensions` 必须是工程内的干净相对路径，省略后缀时按平台补全。
- 注册先暂存。只有入口返回 0，且全部描述通过校验后才一次性提交；失败时调用 `unregister` 并卸载，不留下任何注册项。名称或扩展名与已有项重复时报错。
- 会话先销毁脚本、资源与模拟，再调用 `unregister` 并卸载动态库。扩展文件的摘要写入回放绑定。

## 5. 验证

`ctest -R Extensions` 覆盖：缓冲区返回、`ext_stripes` 图像算子、读取相邻文件的 `.tri` 导入器、`ext_fill` GPU 算子、对 `core.Transform` 的原生查询，以及 ABI 过新、没有 ABI 符号、注册失败、重复名称与越界路径。`ctest -R ExtensionContent` 覆盖：散布模型时共用网格并保留灯光与清漆、改写网格与材质、改写角色的动作与骨架并原样保留蒙皮、同一角色放两份、16 位浮点与压缩贴图作输入、声音、三种方式做字体与字体导入器、七种用错的写法、数据内容作输入与输出、在旋转并缩放过的父级下按世界位置摆放。`Samples/Games/Starter/Extensions` 是随样例打包的真实用法。
