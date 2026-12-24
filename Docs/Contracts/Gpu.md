# G01–G02 · 平台层、GPU 设备、着色器编译与 RHI

依据 [D-003](../Decisions/D-003-ModernRendering.md)。本任务建立三个完整构建模块，都不接触世界、脚本或旧渲染器：

| 模块 | 位置 | 可链接 | 职责 |
| --- | --- | --- | --- |
| `haniya_platform` | `Engine/Platform/` | Base、SDL3（私有） | 窗口、输入事件、Vulkan 表面扩展 |
| `haniya_gpu` | `Engine/Gpu/` | Base、Platform、Vulkan-Headers、SDL3（私有）、volk 与 VMA 源码 | 薄 RHI：实例、适配器、设备、资源、无绑定资源表、管线、命令、多队列同步、上传、读回、交换链 |
| `haniya_shaders` | `Engine/Gpu/Shaders.*` | Base、Slang（私有） | Slang 编译为 SPIR-V，诊断带源码行号 |

公开头不出现 Vulkan、VMA、SDL 或 Slang 的类型。`Tests/Contracts/Dependencies.py` 会检查这一点，并注入反例。`haniya_shaders` 只用于开发构建、编辑器和构建步骤，发行播放器加载预编译的 SPIR-V。

## 构建选项

| 选项 | 默认 | 作用 |
| --- | --- | --- |
| `HANIYA_RENDER_VULKAN` | ON | 获取并构建上述模块（SDL3 3.4.22、volk 与 Vulkan-Headers 1.4.370、VMA 3.5.0、Slang 2026.24.1，均按 SHA-256 固定） |
| `HANIYA_RENDER_OPENGL` | ON（G05 起改为 OFF） | 旧的 raylib/OpenGL 渲染器、ImGui 编辑器、播放器和资产工具，全部位于 `cmake/Legacy.cmake`。关闭后不获取、不构建、不链接任何 GL 代码 |
| `HANIYA_VULKAN_LAYER_PATH` | 空 | 指向含 `VkLayer_khronos_validation.json` 的目录。测试经 `VK_ADD_LAYER_PATH` 加载该层，并开启同步校验（`VK_KHRONOS_VALIDATION_VALIDATE_SYNC`） |
| `HANIYA_VULKAN_LOADER` | 空 | 测试专用的 Vulkan 加载器。系统加载器在提权进程中忽略层路径和驱动路径环境变量；用 `LOADER_USE_UNSAFE_FILE_SEARCH=ON` 构建的加载器会照常读取，见下文“本机校验环境” |
| `HANIYA_VULKAN_REQUIRE_VALIDATION` | OFF | 开启后，校验层未生效时 GPU 测试失败，而不是不经校验运行 |
| `HANIYA_PROFILE` | OFF | 开发构建接入 Tracy 0.15.0。关闭时 `HANIYA_ZONE` 编译为空，发行包不含分析器 |
| `HANIYA_RHI_TRIAL` | OFF | 构建 `RhiTrial`，在同一工作负载上对比 `haniya_gpu` 与 NVRHI |

SDL3 关闭了 OpenGL、OpenGL ES、SDL 渲染器、SDL GPU、摄像头和音频子系统。

## 接口要点

- **实例与适配器。** `Instance::create` 列出所有物理设备，并为每台写出不可用的具体原因：版本低于要求、缺少 dynamicRendering、synchronization2、timeline semaphore、buffer device address 或 descriptor indexing、缺少所要求的可选特性、缺少交换链扩展、没有图形加计算队列。可选特性只报告不强制：mesh shader、光线追踪、`VK_EXT_descriptor_heap`、`VK_EXT_device_generated_commands`。
- **选择设备。** `createDevice()` 依次挑选可用的独显、集显、虚拟设备、其他设备、CPU 设备，也可以用下标指定。每个设备持有自己的 volk 函数表，每个实例持有自己的实例函数表，所以多实例、多设备可以并存。
- **句柄。** 缓冲区、纹理和管线句柄都带代数。销毁后再用旧句柄，或者重复销毁，都返回 `handle.stale`，槽位重用后代数改变。交换链图像归交换链所有，不能单独销毁。
- **命令列表。**
  - 错误先锁存，由 `Device::submit` 返回。之后的调用被忽略。设备在任何失败后都继续可用。
  - 会锁存的错误包括：在通道外绘制、管线格式与通道不符、推送常量越界或未按 4 字节对齐、句柄失效、提交时通道未结束。
- **约定。** 视口做了 y 翻转，因此裁剪空间 +y 朝上，逆时针为正面，与 Street 样例的网格约定一致。`read` 按行从上到下返回 RGBA8，BGRA 格式会转换成 RGBA。
- **同步。** G01 中 `submit` 等到 GPU 完成才返回。G02 起改为异步提交，见下文。
- **交换链。**
  - 默认优先选 8 位 sRGB 格式；`SwapchainColour::Shown` 改为优先选 UNORM，写入的值就是看到的颜色。窗口不提供想要的一类时用另一类，以 `format()` 为准。默认开启垂直同步；关闭时优先 mailbox，其次 immediate。
  - 窗口尺寸变化、`VK_SUBOPTIMAL_KHR` 和 `OUT_OF_DATE` 都会触发重建。窗口最小化时 `acquire` 返回空句柄，不报错。
  - 未 `present` 就再次 `acquire` 会被拒绝。
  - 提交失败时用一次空提交消耗获取信号量，保证下一帧不会死锁。
- **着色器。**
  - `ShaderCompiler::compile` 返回各入口的 SPIR-V，入口名从 SPIR-V 中读出，Slang 设置为保留源码入口名。
  - 失败返回 `shader.compile`，路径为 `<文件>:<行>:<列>`。`diagnostics()` 保存全部消息。
  - 同时解析 Slang 的新格式（`error[E30015]` 加 `--> 文件:行:列`）和旧格式（`文件(行[,列]): error N:`）。
  - 缺少入口点时，消息会写明入口名。
  - `setFiles` 指定 `#include` 与 `import` 从哪里读取；没有设置时不能包含文件，不再从进程的当前目录查找。每次读取（含不存在的）都经过它，构建缓存据此得知依赖。包含文件里的错误报在包含文件的行列上。
- **加载器。** `InstanceOptions::loader` 可以指定 Vulkan 加载器的路径。加载失败返回 `gpu.unavailable`，并附可读说明。指定加载器时，`platform::initialize` 要传入同一路径，因为窗口表面经由该加载器创建。

新增错误码 `gpu.unavailable`、`gpu.feature`、`gpu.failure`、`shader.compile`。

## G02 · RHI

源码分为 `Instance.cpp`（实例与适配器）、`Device.cpp`（资源、无绑定表、管线、缓存、延迟释放、预算）、`Commands.cpp`（录制、提交、上传环、读回）和 `Swapchain.cpp`，共用私有头 `Internal.hpp`。

### 接口要点

- **队列。**
  - 三个逻辑队列：`Graphics`、`Compute`、`Transfer`。适配器有独立的计算族或传输族时，分别使用独立队列，否则共用图形队列。`Adapter::dedicatedCompute`、`dedicatedTransfer` 报告实际情况。
  - 传输族的图像复制粒度必须是 1×1×1，否则不使用。
  - 用了多个队列族时，缓冲区和带 `CopyDestination` 的纹理以并发共享方式创建，免去所有权转移。AMD 上并发共享可能关闭渲染目标压缩，G04 实测时复核。
- **时间线。**
  - 每个物理队列有一个时间线信号量。`submit` 立即返回 `Ticket`（队列加时间线值）。
  - `wait`、`done`、`waitIdle` 查询或等待。等待从未提交的值时报错，不会挂起。
  - 一次 `submit` 可以提交同一队列的多个列表，按顺序执行。
- **自动屏障。**
  - 列表只记录自己对纹理的首次布局需求和最终布局，不需要知道之前执行过什么。
  - 提交时，每个列表前插入一个小的衔接命令缓冲：先做一次全局内存屏障，再把纹理从设备记录的布局转换到该列表的首次需求。
  - 因此多个线程可以各自录制列表。列表内部的着色器写后读，由 `barrier()` 显式排序。
- **资源跟踪。**
  - 列表记录引用过的每个句柄（缓冲区、纹理、管线、采样器）。提交时逐一核对：录制期间被销毁的对象让提交返回 `handle.stale`。
  - 每个对象记下各队列最后一次使用它的时间线值，以及最后一次上传它的批次。提交时据此等待其他队列：跨队列的读后写、写后读都自动处理。
- **经无绑定索引访问的资源。** 列表调用 `use(handle)` 声明（须在通道外）。声明后同样被跟踪、保活、等待上传；`Sampled` 纹理会被转换为着色器只读布局（`VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL`）。对带 `StorageImage` 用途的纹理，列表提供显式 `useStorage(TextureHandle)` 将其转换为 `VK_IMAGE_LAYOUT_GENERAL`，避免与 `Sampled` 绑定布局冲突；同列表内 `Compute ↔ Graphics` 与 `Storage ↔ Sampled` 切换均自动插入屏障。
- **延迟释放。**
  - `destroy` 立即使句柄失效，对象进入待释放队列。
  - 释放条件有两个：引用过它的所有提交都已完成；销毁之前打开的列表都已提交或丢弃。
  - 无绑定槽位随对象一起延后回收，所以 GPU 仍可能读取的槽位不会被改写。
- **上传环。**
  - 一块常驻映射的主机可见缓冲区（默认 16 MiB，`DeviceOptions::uploadRing`，允许 1 MiB–4 GiB），先进先出使用。
  - `upload(buffer)` 和 `upload(texture, mip)` 把数据拷入环中，把复制命令记入待提交批次，并返回批次完成时的 `Ticket`。
  - 批次在以下时机提交：任何提交之前（因此后续提交都能看到数据）、`flush`、`wait`，或环满时。环满时提交当前批次并等待最早的区段。
  - 大块数据按环的四分之一切分，纹理按行切分。局部更新必须一次写入，最多占环的一半，默认仍支持 8 MiB。
  - 设备内存缓冲区的初始数据也走上传环。主机可见缓冲区不经上传环，直接 `write`；`write` 会先等 GPU 用完该缓冲区。
- **纹理。**
  - 新增 `mips`。渲染目标和深度目标只能有一级。
  - 用途先按格式特性检查，不支持时返回 `gpu.feature`。
  - 上传要求 `CopyDestination` 用途，数据为紧密排列的行，大小必须与该级相符。
  - 新增 `R8Unorm` 格式和 `bytesPerPixel`。
- **采样器。** 支持过滤、mip 过滤、寻址方式和各向异性。各向异性截断到适配器上限，小于 1 或非有限值被拒绝。
- **无绑定资源表。**
  - 所有管线共用一个描述符集 0，采用 update-after-bind 与 partially bound。四个绑定（`binding 0/1/2` 索引保持向后兼容）：
    - 绑定 0：所有 `Sampled` 纹理（支持 2D / `Cube` / `Tex2DArray` 别名声明）；
    - 绑定 1：所有采样器；
    - 绑定 2：所有 `Storage` 缓冲区。单个描述符覆盖整个缓冲区，超过设备 `maxStorageBufferRange` 时创建返回 `out-of-range`，避免着色器读取到截断的长度；
    - 绑定 3（`M2-C`）：所有 `StorageImage` 视图（`VK_DESCRIPTOR_TYPE_STORAGE_IMAGE`，容量由 `BindlessLimits::storageImages` 报告）。通过 `Device::storageBindless(TextureHandle, mip = 0, layer = 0)` 按需创建并缓存单 mip/单层 `VK_IMAGE_VIEW_TYPE_2D` 子资源存储视图（`levelCount = 1, layerCount = 1`，供 Compute 写 `Cube` 6 面与粗糙度 mip 链，随纹理延迟释放自动回收）；`Cube` / `Tex2DArray` 与 `mips > 1` 纹理允许同时携带 `Sampled | StorageImage`。
  - 对象创建时取得稳定槽位，`Device::bindless(handle)` 返回该槽位。
  - 容量为驱动上限与 65536 纹理、2048 采样器（并且不超过采样器分配上限的一半）、65536 缓冲区、16384 存储图像四者的较小值。表满时返回 `out-of-range`。
  - Slang 写法是 `[[vk::binding(0, 0)]] Texture2D textures[]`，配合 `NonUniformResourceIndex`。
  - `VK_EXT_descriptor_heap` 后端尚未实现。公开接口只暴露槽位，换后端不影响调用方。
- **管线。**
  - 新增计算管线与 `dispatch`，组数超过适配器上限时返回 `out-of-range`。
  - 所有管线共用一个布局：无绑定集，加上顶点、片元和计算阶段共享的 128 字节推送常量。
  - 设备启用了 `shaderDrawParameters`，因为 Slang 的 `SV_VertexID` 需要它。
- **复制。** `copyBuffer` 检查源和目标的用途、越界和同一缓冲区内的区间重叠。
- **后台填充（`Fill.cpp`）。** `fill(buffer | texture, …)` 写入新资源的第一份内容，可在任何线程调用。它使用自己的暂存缓冲（每次 16 MiB），不占上传环，只在提交时短暂持有设备锁，返回时内容已在显存中。已有内容的资源、超出范围的层级与长度不符都会报错。
- **分帧释放。** 归还大块显存约每 10 MiB 需要 1 毫秒，因此每次回收最多用 1 毫秒，其余留到之后。`wait`、`waitIdle` 与关闭时全部回收；显存或无绑定槽位不够时，也先全部回收再重试。
- **管线缓存。**
  - `pipelineCache()` 返回带头部的数据：魔数、版本、厂商、设备、驱动版本、`pipelineCacheUUID`、长度和 FNV-1a 校验。
  - `DeviceOptions::pipelineCache` 只接受头部和校验都匹配的数据，否则忽略；驱动仍拒绝时以空缓存创建。
  - `stats().pipelineCacheLoaded` 报告是否采用了传入的缓存。
- **阶段计时（G04）。** `DeviceOptions::stageTiming` 同时打开提交计时。命令列表在通道外调用 `timestamp(name)`，第一处为起点，之后每处给刚结束的区间命名。每列表的标记数不限，查询池按 64 个一组增长。未开计时时不分配阶段查询池。提交后 `stageTimes(ticket)` 等待完成并返回列表序号、区间名称与 GPU 毫秒，按提交顺序排列。与提交计时共用最近 256 次计时提交的保留窗口。没有可用区间或票据已过期时返回错误。记录器重用前已读取上一次的结果。
- **显存预算。** 设备在可用时启用 `VK_EXT_memory_budget`。`memory()` 按堆返回总量、预算、进程用量和本 RHI 的分配量。
- **GPU 计时。** 开启 `DeviceOptions::timing` 后，每次图形或计算提交前后各写一个时间戳。`gpuTime(ticket)` 返回毫秒，保留最近 256 次。
- **统计。** `stats()` 返回存活对象数、待释放数、环的大小与占用，以及累计上传量。
- **交换链。** 改为用时间线等待帧槽。呈现失败时，用一次空提交消耗获取信号量，并推进时间线。

### 本机校验环境

本机会话以管理员权限运行（资源管理器本身也是提权的）。系统加载器会忽略 `VK_ADD_LAYER_PATH` 和 `VK_DRIVER_FILES`。G02 不修改注册表，改为从源码构建 Khronos 加载器 1.4.370，打开其官方选项 `LOADER_USE_UNSAFE_FILE_SEARCH`，只供测试使用：

```powershell
cmake -S build-vvl/loader-src -B build-vvl/loader-build -DCMAKE_PREFIX_PATH=<Vulkan-Headers 安装目录> -DLOADER_USE_UNSAFE_FILE_SEARCH=ON -DBUILD_TESTS=OFF
cmake --build build-vvl/loader-build --config Release
cmake -S . -B build -DHANIYA_VULKAN_LOADER=<loader-build>/loader/Release/vulkan-1.dll -DHANIYA_VULKAN_LAYER_PATH=<校验层目录> -DHANIYA_VULKAN_REQUIRE_VALIDATION=ON
```

测试把这个加载器同时交给 `InstanceOptions::loader` 和 `platform::initialize`。发行程序仍使用系统加载器。

`Diagnostics` 把仅属“通用”类型的消息（加载器读不到其他软件层清单之类）计为 `notes`，不算校验错误。

### G03 前置扩展

为新渲染器补充的接口，验收在 `Rhi` 的 draw state 用例中：

- **格式。** `R32Uint`（ID 通道）、`R32Float`、`RGBA32Float`。`read` 支持所有 4 字节非深度格式，`R32Uint` 按原值返回。
- **管线状态。**
  - `Blend` 取代布尔值，取值为 `Opaque`、`Alpha`、`Premultiplied`、`Additive`。
  - 新增 `depthWrite`（透明物体测试深度但不写入）、`depthCompare`，以及深度偏移 `depthBias`、`depthBiasSlope`（阴影贴图）。
- **通道内命令。**
  - `setViewport` 与 `setScissor` 以左上角为原点，视口同样做 y 翻转。
  - `clearRect` 清除通道内一个像素矩形的所有颜色附件和/或深度附件。整数目标按颜色值的位模式清除。
  - `setFrontFace(true)` 把顺时针当作正面，用于负缩放实例。`setPipeline` 会恢复为逆时针。
- **间接绘制。**
  - `drawIndirect`、`drawIndexedIndirect` 和 `drawIndexedIndirectCount` 读取 `Indirect` 用途缓冲区中的 Vulkan 原生记录。
  - 越界、未对齐、缺少用途都会被拒绝。多条记录需要 `multiDrawIndirect`；计数形式需要 `drawIndirectCount`，由 `Adapter::drawIndirectCount` 报告。
- **列表持有的缓冲区。** `CommandList::release(buffer)` 把每帧数据的缓冲区交给列表：列表录制期间句柄有效，提交时销毁（GPU 用完后释放），列表未提交就丢弃时同样销毁。同一缓冲区交两次时，提交返回 `InvalidValue`。
- **纹理描述。** `Device::describe(texture)` 返回创建时的描述，交换链图像返回当前尺寸。
- **验收。**
  - R32Uint 目标上的实例化 ID 逐列正确。
  - 两条间接记录都被执行；GPU 端计数为 1 时，第二条记录不执行。
  - 左右两个视口中，翻转正面后的一侧被剔除；叠加混合两次得到 0.5。
  - 越界和通道外调用都有失败用例。
  - 局部清除只改动矩形内的像素。
  - 列表持有的缓冲区在提交时失效，丢弃列表时同样失效，最后对象数回到原值。
  - 两块 GPU 上校验均为零。
- **特性。** 设备开启 Vulkan 1.3 必备的 `shaderDemoteToHelperInvocation`：Slang 会把 `discard` 编译成 demote 指令。

## G02 验收记录（2026-12-16，Windows 11，MSVC）

校验层 1.4.370 与同步校验在以下全部测试中都实际运行，两块 GPU 均为 0 个错误、0 个警告。

- **`Rhi`**，在 RTX 4070 SUPER（独立传输与计算队列）和 UHD 770（全部共用图形队列）上分别运行：
  - **时间线。** 连续 8 次提交的票据值递增；后面的票据完成即说明前面的也完成了。等待从未提交的值返回 `invalid-value`。
  - **上传与绘制竞态。** 8 帧不等待地交替执行两步：经上传环改写同一个设备内存实例缓冲区，然后绘制。每帧都只看到自己的颜色，覆盖写后读和读后写两个方向。
  - **上传与复制越界。** 越界上传、写入主机可见缓冲区、缺少用途、越界复制、区间重叠都返回对应错误。
  - **在途释放。** 提交后立即销毁管线：句柄当场失效，对象等 GPU 完成后才释放，绘制结果正确。
  - **未提交列表。** 销毁一个仍被未提交列表引用的缓冲区：对象保留到该列表被丢弃。该列表的提交返回 `handle.stale`。
  - **重复释放。** 管线、采样器、纹理重复销毁都返回 `handle.stale`；槽位重用后代数改变。
  - **无绑定纹理。** 4×4 三级 mip 纹理（棋盘格、蓝、白）经无绑定纹理与最近邻采样器，在 lod 0、1、2 下逐点采样都正确。槽位在对象释放前不被重用。另有以下失败用例：级数过多、渲染目标多级、尺寸不符、缺少用途、在通道内调用 `use`。
  - **计算。**
    - 在图形队列上写入主机可见存储缓冲区。
    - 在计算队列上写入设备缓冲区后，由图形列表复制出来，不需要显式等待。
    - 传输列表复制后显式等待。
    - 组数越界、传输列表绑定管线、计算列表开通道、不同队列的列表一起提交，都被拒绝。
  - **四线程录制。** 4096 个相互重叠的绘制，由 1 个列表录制，与由 4 个线程分 4 个列表并一次提交，结果逐字节相同。
  - **上传期间的帧时间。** 1024² 纹理每帧上传 4 MiB，两帧在途，共 90 帧：

    | GPU | 无上传 中位/P95 | 有上传 中位/P95/最大 |
    | --- | --- | --- |
    | RTX 4070 SUPER | 0.05 / 0.06 ms | 0.24 / 0.37 / 1.18 ms |
    | UHD 770 | 0.11 / 0.17 ms | 0.48 / 0.64 / 0.78 ms |

    增加的部分主要是拷贝 4 MiB 的 CPU 时间。P95 不超过上传中位数的 2 倍（或中位数加 2 ms），没有尖峰。
  - **小环。** 3 MiB 数据经过 1 MiB 的上传环，内容完整。
  - **管线缓存。** 写出的缓存在新设备上被采用。改坏一个字节后，以及换到另一块 GPU 上，缓存都被忽略，管线照常创建。
  - **其他。** 64 MiB 设备缓冲区出现在设备本地堆的分配量中；`gpuTime` 返回正值。上传环大小越界时被拒绝。
- **校验的有效性。** 临时去掉列表间的全局屏障后，同步校验立即报告写后读冲突，说明同步校验确实在起作用；随后已恢复。
- **G01 的测试**在新接口上照常通过。其中 `GpuUnavailable` 的“有加载器、无驱动”一半首次真正运行，返回 `gpu.unavailable`。
- **Intel 提交差距。**
  - G01 对照中自写 RHI 总是先跑，Intel 核显的频率还没升上来，所以显得慢 0.2–0.3 ms。
  - `RhiTrial` 两边都加了 GPU 时间戳，改为先预热两边，再交替先后顺序跑 6 轮取中位数，见 [D-003](../Decisions/D-003-ModernRendering.md)。修正后 UHD 770 上两者的 GPU 时间相差 0.003–0.04 ms，提交到完成相差 0.01–0.05 ms。
  - 曾逐项排查以下因素，单独去掉时都没有明显变化：清屏方式、存储操作、衔接屏障、描述符绑定、视口翻转、推送常量范围、内存类型。
- **WSL GCC 12**：新源码与测试按 `-Wall -Wextra -Wpedantic` 编译，无警告。

## G01 验收记录（2026-12-16，Windows 11，MSVC）

- **`Gpu`**：在 RTX 4070 SUPER（Vulkan 1.4.351，mesh shader、光线追踪、descriptor heap、设备端生成命令均可用）和 UHD Graphics 770（Vulkan 1.3.293）上分别完成以下检查。
  - **正常路径**：
    - 离屏实例化绘制与读回，检查四个象限的颜色、朝向和背面剔除；
    - 索引绘制配合 D32 深度，交换绘制顺序后近处仍然胜出；
    - 不清屏的通道保留上一帧内容；
    - 上传缓冲写入后生效。
  - **失败路径**（之后设备仍可正常绘制）：零尺寸、用途冲突、初始数据超长、推送常量越界、未声明的绑定、越界写入、写入设备内存、通道外绘制、格式不符、通道未结束、句柄失效、重复销毁、读取无 CopySource 用途的纹理。
  - **Slang 诊断**：未定义标识符报告为 `Materials/broken.slang:3:12`，第 2 行的语法错误报告到第 2 行，缺少入口点的消息写明入口名；新旧两种诊断格式都有解析用例。
  - **版本要求**：要求 Vulkan 9.0 时，错误消息逐台写出两块 GPU 的原因。
- **`GpuUnavailable`**：加载器路径不存在时，返回带路径的 `gpu.unavailable`。
- **`Window`**（开启图形测试时运行）：
  - 合成的键盘、鼠标和退出事件被翻译为对应窗口的引擎事件；
  - 320×240 交换链（bgra8-srgb）连续呈现 30 帧；
  - 二次 `acquire` 被拒绝，交换链图像不能单独销毁；
  - 改为 400×300 后，交换链跟随重建；
  - 最小化期间不报错，恢复后继续呈现；
  - 未开启呈现的实例拒绝创建交换链。
- **`NoOpenGL`**：在 `HANIYA_RENDER_OPENGL=OFF` 的构建中检查 38 个可执行文件和 DLL 的导入表（含延迟加载），均未链接 `opengl32.dll` 或 GL 库，也未获取 raylib、ImGui 或 GLFW。
- **WSL GCC 12**：上述源码与测试按 `-Wall -Wextra -Wpedantic` 编译，无警告。Vulkan 结构体按 `{sType}` 初始化，因此关闭了 `-Wmissing-field-initializers`。

## 已知限制

- **descriptor heap。** `VK_EXT_descriptor_heap` 后端尚未实现，目前只有描述符索引后端。
- **屏障偏保守。** 列表之间是全局屏障。G03 的渲染图会给出更精确的屏障，并去掉多余的部分。
- **并发共享。** 有独立队列族时，资源以并发共享方式创建，见上文“队列”。
- **经索引访问的资源。** 只通过无绑定索引访问、又没有用 `use` 声明的资源不会被跟踪。正在被这类读取使用时上传，属于调用方的竞态。
- **Linux 只做了编译检查。** 未在 Linux 上运行窗口与 GPU 测试，也未链接 SDL3 与 Slang。
