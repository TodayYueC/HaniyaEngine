# HaniyaEngine 交接 · 2026-12-22

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M2` 第 3 波（`M2-G`、`M2-D`、`M2-E`）完成，停在 `M2-H` 之前，等待第 10 轮审查

- **提交链（`main`，基线 `d22763e`）**：
  - `8d42794` · 第 0 步：着色器是否含 `discard` 在编译或加载时算一次。
  - `45667d9` · `M2-G`：预算可调、资源释放、组件读写、手柄、触摸、窗口与声音控制，新输入可回放。
  - `f252258` · `M2-D`：`DataTexture`、`CanvasTexture`、`renderTexture`、TS 数学库、几何原语、近似线性的轮廓校验。
  - `a6eae3c` · 中途停点记录。
  - `485b0f6` · `M2-E` 与文档。
  - `a5de3bd`、`eeffeb3` · 修复 Linux CI：测试函数名与系统库冲突；全屏测试需要窗口管理器。
- **`M2-E` 要点**（契约见 [Import.md](Contracts/Import.md)、[Extensions.md](Contracts/Extensions.md)、[Render.md](Contracts/Render.md)）：
  - 依赖扫描与解码共用一张导入器表。内容决定格式，扩展名不符时报错；TS 路径可省略扩展名，换格式不改代码。
  - 渲染端新增点与线、镜像环绕、第二套 UV、逐贴图 UV 变换、clearcoat、specular、ior；默认材质的数据与画面不变。
  - 扩展 ABI 升到 2：可返回缓冲区，可注册 GPU 算子、几何算子与导入器。旧 ABI 的扩展须重新编译，报错会写明两边的版本。
  - 打包器收集脚本实际读取的全部文件；脚本中有中日韩文字时自动带上中文字体。

## 已验证（2026-12-22，Windows MSVC 2022 Release）

- `build-c4` **66/66**；`build-vk` 串行 **97/97**，校验层与同步校验 0 错误 0 警告。渲染器类测试在 RTX 4070 SUPER 与 UHD 770 上各跑一遍；`Window`、`V2Assets`、`V2Textures`、`V2Limits`、`V2Starter`、`V2VulkanCommand` 另外只用 UHD 770 重跑，全部通过。
- WSL GCC 12.2.0：公开头与源文件共 181 个 `-Werror -fsyntax-only` 通过（`Engine/Gpu` 的 Vulkan 结构体关闭了早已存在的 `-Wmissing-field-initializers`）；`HANIYA_BASE_ONLY=ON` 15/15。
- 端到端：仓库外工程打包后，`player` 中的 JPEG、8K JPEG、OBJ、`.glb`、OGG 循环、中文招牌与资源释放均核对过，两块显卡都截图。
- 真实窗口：鼠标锁定、光标与 3840×2160 全屏通过；触摸为注入事件。垂直同步在 UHD 770 上为 59.6–62 fps。
- GitHub CI run [51042144602](https://github.com/TodayYueC/HaniyaEngine/actions/runs/51042144602)（`eeffeb3`）：12 个作业全部通过，llvmpipe 上 `vulkan` 97/97、`dual` 90/90。
- 性能与包体数据见 [Progress.md](Progress.md)。

## 未测

- 实体触摸屏、实体手柄（只测了 SDL 虚拟手柄，含热插拔与震动）。
- RTX 4070 SUPER 的垂直同步节奏：该机上 FIFO 呈现不限帧，原因未查明；需要稳定帧率时用 `maxFps`。
- 原生 Ubuntu 硬件 GPU（CI 用 llvmpipe）；Blender 等工具导出的素材（测试素材均由测试生成）。

## 纠偏警报记录与工作区

- **第 3 波触发警报**：
  - `A1`（文件膨胀）→ 导入、脚本、着色器与测试按职责拆分，新文件均不超过 400 行。`Engine/Gpu/Device.cpp` 早已超过 800 行，本波净增 10 行，未拆分，留给审查决定。
  - 其余警报未触发。
- **已知风险**：
  - Intel UHD 770：持久化纹理在同一列表内先画后采时，只有布局转换会采到上一帧内容；`PassGraph::execute` 已加全局内存屏障规避，成因未确认。
  - 素材在 CPU 上保留两份（内容图与资源库），8K 贴图占用明显，登记在 `M3-E`。
  - `ctx.spawn()` 返回的 id 只在当步有效，登记在 `M2-H`。
  - 打包后的 `player` 不能编译自定义着色器，也不能用 `renderTexture` 与扩展 GPU 算子，属于 `M3-D`。
- **工作区里别人的改动**：审核会话在 8 份路线文档（D-009、执行手册、Roadmap、HaniyaEngine、TechnicalDesign、Architecture、EditorDesign、Progress）中补充了缺口清单，按维护者要求留到第 10 轮审查时由该会话提交。本波提交不含这些内容，不要回滚，也不要顺手提交。
- **Linux 调用栈**：脚本栈默认 32 MiB，运行时会自行提高主线程的软上限；硬上限低于此值的环境（例如 WSL 1 固定 8 MiB）会报错并给出 `limits.scriptStackKiB`。
- **本机选显卡**：管理员权限下系统加载器会忽略 `VK_LOADER_DRIVERS_SELECT`，须用 `HANIYA_VULKAN_LOADER` 指向 `build-vvl` 的加载器；测 `player` 时在它旁边放同一个 `vulkan-1.dll`。
- **常用构建目录**：`build-c4`、`build-vk`，保持 31 个，不要新增；Windows 上不要同时跑两个 MSBuild `--parallel`；测试运行期间不要改 CMake 文件。

## 下一位 Agent 的第一条具体动作

等第 10 轮审查结论，先处理审查意见。通过后重读 [ImplementationPlan.md](ImplementationPlan.md) 第 3 节的 `M2-H`（届时执行手册可能已由审核会话补入新任务），再开始实现；`M2-F` 之前不启动 `M3`。
