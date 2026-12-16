# G01 · 平台层、GPU 设备与着色器编译

依据 [D-003](../Decisions/D-003-ModernRendering.md)。本任务建立三个完整构建模块，都不接触世界、脚本或旧渲染器：

| 模块 | 位置 | 可链接 | 职责 |
| --- | --- | --- | --- |
| `haniya_platform` | `Engine/Platform/` | Base、SDL3（私有） | 窗口、输入事件、Vulkan 表面扩展 |
| `haniya_gpu` | `Engine/Gpu/` | Base、Platform、Vulkan-Headers、SDL3（私有）、volk 与 VMA 源码 | 薄 RHI：实例、适配器、设备、资源、管线、命令、读回、交换链 |
| `haniya_shaders` | `Engine/Gpu/Shaders.*` | Base、Slang（私有） | Slang 编译为 SPIR-V，诊断带源码行号 |

公开头不出现 Vulkan、VMA、SDL 或 Slang 的类型。`Tests/Contracts/Dependencies.py` 会检查这一点，并注入反例。`haniya_shaders` 只用于开发构建、编辑器和构建步骤，发行播放器加载预编译的 SPIR-V。

## 构建选项

| 选项 | 默认 | 作用 |
| --- | --- | --- |
| `HANIYA_RENDER_VULKAN` | ON | 获取并构建上述模块（SDL3 3.4.22、volk 与 Vulkan-Headers 1.4.370、VMA 3.5.0、Slang 2026.24.1，均按 SHA-256 固定） |
| `HANIYA_RENDER_OPENGL` | ON（G05 起改为 OFF） | 旧的 raylib/OpenGL 渲染器、ImGui 编辑器、播放器和资产工具，全部位于 `cmake/Legacy.cmake`。关闭后不获取、不构建、不链接任何 GL 代码 |
| `HANIYA_VULKAN_LAYER_PATH` | 空 | 指向含 `VkLayer_khronos_validation.json` 的目录。测试经 `VK_ADD_LAYER_PATH` 加载该层 |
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
- **同步。** G01 中 `submit` 和 `read` 都等到 GPU 完成才返回，图像布局在成功提交后才写回设备状态。命令池在列表释放后回收复用，交换链列表在其帧栅栏触发后才回收。异步提交、多队列和延迟释放在 G02 实现。
- **交换链。**
  - 优先选 8 位 sRGB 格式。默认开启垂直同步；关闭时优先 mailbox，其次 immediate。
  - 窗口尺寸变化、`VK_SUBOPTIMAL_KHR` 和 `OUT_OF_DATE` 都会触发重建。窗口最小化时 `acquire` 返回空句柄，不报错。
  - 未 `present` 就再次 `acquire` 会被拒绝。
  - 提交失败时用一次空提交消耗获取信号量，保证下一帧不会死锁。
- **着色器。**
  - `ShaderCompiler::compile` 返回各入口的 SPIR-V，入口名从 SPIR-V 中读出，Slang 设置为保留源码入口名。
  - 失败返回 `shader.compile`，路径为 `<文件>:<行>:<列>`。`diagnostics()` 保存全部消息。
  - 同时解析 Slang 的新格式（`error[E30015]` 加 `--> 文件:行:列`）和旧格式（`文件(行[,列]): error N:`）。
  - 缺少入口点时，消息会写明入口名。
- **加载器。** `InstanceOptions::loader` 可以指定 Vulkan 加载器的路径。加载失败返回 `gpu.unavailable`，并附可读说明。

新增错误码 `gpu.unavailable`、`gpu.feature`、`gpu.failure`、`shader.compile`。

## 验收记录（2026-12-16，Windows 11，MSVC）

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

- **校验层未实际运行。**
  - 本机会话以管理员权限运行。Vulkan 加载器在提权进程中会忽略 `VK_ADD_LAYER_PATH` 和 `VK_DRIVER_FILES`，用 `runas /trustlevel` 降权也无效。
  - 因此本次 `Gpu` 与 `Window` 测试是在没有校验层的情况下通过的，输出中写有 “validation unavailable”。已从源码构建了 Khronos 校验层 1.4.370。
  - 要在提权环境中启用它，需要把它登记到 `HKLM\SOFTWARE\Khronos\Vulkan\ExplicitLayers`。这属于系统设置，需要用户决定。启用后，测试会要求校验消息为零。
- **“装了加载器、但没有驱动”的情况未测。** 原因同上：环境变量被忽略。该半项测试会输出 NOTE 并跳过，“找不到加载器”的情况已测。
- **Linux 只做了编译检查。** 未在 Linux 上运行窗口与 GPU 测试，也未链接 SDL3 与 Slang。
