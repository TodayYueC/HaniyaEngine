# HaniyaEngine 交接 · 2026-12-22

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：`M2` 第 3 波进行中：`M2-G`、`M2-D` 代码已提交，`M2-E` 尚未动代码

- **第 3 波停点（优先看这里；下面的旧条目是第 9 轮之前的状态）**：
  - 本地提交、**未推送**、CI 未跑：`8d42794`（第 0 步）、`45667d9`（`M2-G`）、`f252258`（`M2-D`）。
  - 已实测：`build-c4` 64/64（`M2-D` 最后一次轮廓报错修改之前）；`build-vk` 串行 93/94，唯一失败的 `ModuleCommand`（自交与接触同时出现时报错不准）修复后，只重跑了 ModuleCommand/Shape/ContentGraph/V2Textures，4/4 通过。
  - 未测：上述修复后的两套全量测试、UHD 770 复测、打包端到端、性能前后对比、`PackV2.py --verify`、WSL GCC `-Werror`、真实手柄与触摸屏、垂直同步节奏。
  - 未做：`M2-E` 全部；Progress、D-008/D-009、Contracts、ThirdParty、中英文 README 的第 3 波同步。待登记缺口：`ctx.spawn()` 返回的 id 只在当步有效。
- **`M2-E` 设计（已读完代码，未写）**：
  - 渲染：`Wrap::Mirror` 与可选 `wrapV`；`MeshData.topology`（三角、线、点，点大小经 `pc.encode` 高位传入，顶点着色器写 `SV_PointSize`）；`uvs2` 用 `vertexBase` 第 8 位标记，两套 UV 合进同一个 `float4` 插值；UV 变换、clearcoat、specular、ior 放进材质缓冲尾部的扩展记录，由 `MaterialGpu.pad0` 指向；默认值须保持现有画面逐位不变。
  - 导入：`assets::Importers` 仍是唯一的表，增加按内容识别与解码；内容图 `Operator` 增加依赖发现，使 glTF/MTL 的外部文件自动进入配方哈希；损失记录在产物上。
  - 扩展：ABI 升到 2，增加返回缓冲区、注册 GPU 算子与导入器。

- **分支与提交链（`main`）**：
  - `08e92b3` · `M1` 门禁收敛修复（`M1` 门禁已正式通过，见 [M1Report.md](Contracts/M1Report.md)）
  - `ca8fc1e`..`038bdc3` · `M2` 第 1 波（前置 VVL + `M2-A` 开放几何/纹理/缓冲 + `M2-B` 双层着色 + 第 4 轮审查修复；其中 `038bdc3` 含 `ShaderCommon.hpp` 156 行去重、先完整解析再提交 `jsUpdateMesh` 与 `ShaderDataTests.cpp`）
  - `6b430b1` · `M2-C1`：`haniya_gpu` `binding 3` 存储图像无绑定槽、`storageBindless(tex, mip, layer)` 延迟销毁 2D 视图、显式 `useStorage()`、主深度 `gpu::Sampled`、升级版 `PassGraph.{hpp,cpp}`（环检测/同 Pass 读写冲突/死 Pass 裁剪保持久化副作用/`TexturePool` 别名复用）与 `DeviceCache::ensureTexture`/`ensureBuffer`
  - `e791f95` · `M2-C2`：声明式 `GraphicsPass`/`ComputePass`/命名离屏 RT（`Pipeline.hpp`/`PassCompiler`/`PassBinding`/`CustomPasses`）与默认氛围底座 `std::optional<Atmosphere>`（默认 `std::nullopt` 兼容旧路径；HDR `RGBA16F`、`AgX`/`ACESFilmic`/`Neutral`/`None`、半分辨率 Bloom、距离/高度雾跳过 `canvas`、脏键缓存 IBL 金字塔、1D `N×1` / 3D `N²×N` strip LUT、`ibl`/`atmosphere` 烘焙进 `BakedShaders.inc`）
  - `96625ee` · `M2-C3`：TS `setAtmosphere`/`setRenderPipeline` 与 `compileShader` `compute`/`pass`/`storageTextures`（`PipelineTypes.hpp`/`AtmosphereParse.cpp`/`PipelineParse.cpp`/`PipelineDts.cpp`，零 `\bany\b`）、`Session`/`VulkanObservation`/`V2Command`/`V2VulkanPlayer` 接入、`RenderGraph`/`Atmosphere`/`BakedDraw`/`ScriptM2CTests` 验收、第 5 轮轻微清理（`Resources.hpp` 去重 `bytesPerTexel`、`ShaderDataTests` 非规格化 `0x0200`）与文档同步
  - `3e49f4e` · 第 6 轮 6 项 `[警告]`：AgX 补 2.2 EOTF、缩放目标的 `source(uv)`（含旧 `EffectSource`）、后段 Pass 存在时 `canvas` 最后绘制、同 Pass 采样 + 存储读取冲突、氛围参数校验前移并补齐、线性目标 `AfterPost` 用 `RGBA16F`；回归测试见 `PassCompositionTests.cpp`/`AtmosphereTests.cpp`/`RenderGraphTests.cpp`，均确认在旧代码上失败
  - `dfb6b09` · 8 项 `[建议]`：代码、测试去重与文档校准（明细见 [Progress.md](Progress.md)）
  - `fdadac4`..`44a1651` · 自主审视 11 个提交（明细与实测数据见 [Progress.md](Progress.md)）：
    - 缺陷：首帧悬空 `mainView`、`viewport` 丢失渲染状态、Pass 颜色/清除/阴影/半透明排序约定、IBL 缓存键
    - 性能：相机移动时沿用绘制计划，`PassGraph` 近似线性编译（2 万实例 + 氛围 `draw()`：2.19 → 0.17 ms）
    - 画质：过滤式 IBL、平滑 PCF 与级联混合、各向异性采样
    - 结构：`Renderer.cpp` 1,027 → 77 行，按阶段拆为 `FrameRecorder`/`SceneUpload`/`ViewPlan`/`FrameUpload`/`SceneDraw`；`PipelineGraph` 从 `CustomPasses.cpp` 拆出
  - `b8bde60` · 自主审视的文档（CI run 50972123492 在 llvmpipe 上失败，由下一条修复）
  - 第 8 轮审查修复：`1c5380e` 奇数宽度 mip 测试足迹（B1）、`86e9e50` 重排过的计划不再误沿用（W1）、`d9acf5c` 采样场景的 Pass 保留未覆盖画面（W2）、`105f92d` 显式太阳的圆盘保留在 IBL（W3），`1321161` 含 S1–S4 与文档
- **最新已验证结果（2026-12-22，第 8 轮修复后）**：
  - Windows MSVC 2022 Release：`build-c4` **59/59**（0 跳过）；`build-vk` 串行 **17/17**（48.77 s，RTX 4070 SUPER + Intel UHD 770，VVL + `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1` 下 **0 错误 0 警告**）。
  - `Tools/PackV2.py --verify`：`Starter.zip` 4,052,204 B，`player.exe` 7,972,864 B，28 文件，`firstPresentMs = 716.78 ms`，零 `*slang*` 文件。
  - WSL Debian 12 GCC 12.2.0：`HANIYA_BASE_ONLY=ON` **14/14**、49 个公开头与渲染器源文件（除 `Baked.cpp`）`-Werror -fsyntax-only` 通过。
  - GitHub CI run [50976303230](https://github.com/TodayYueC/HaniyaEngine/actions/runs/50976303230)（`1321161`）：12 个作业全部通过，含 llvmpipe 上的 `vulkan` 87/87 与 `dual` 83/83。
- **未测项**：原生 Ubuntu 24.04 硬件 GPU（CI 为 llvmpipe 软件渲染）、人工可见桌面窗口长时手测、UHD 770 上阴影采样与各向异性的 GPU 帧时。

## 下一位 Agent 的第一条具体动作

0. **先做**：按上面的设计实现 `M2-E`，从渲染端（镜像环绕、点线图元、第二套 UV）开始，再做导入器表与格式；之后跑全量验收、同步文档并推送。完成后停在 `M2-H` 之前。

> **第 9 轮审查通过**（`b8bde60..8590360`，0 阻断、0 警告）。下一个审查停点在 `M2-H` 之前。

按 [ImplementationPlan.md](ImplementationPlan.md) 第 3 节连续完成 **`M2-G`**、**`M2-D`** 与 **`M2-E`**，严禁抢跑 `M2-H` 与 `M2-F`：

- 开工先处理审查建议：`CustomPasses.cpp` 的 `mayDiscard` 每帧扫描 SPIR-V，改为着色器编译或加载时算一次。
- `M2-E` 含第一批主流格式。维护者已确认主流格式须在 `M6` 代表项目开工前全部支持，清单、时间与验收见 [D-008](Decisions/D-008-AssetFormats.md)；第二批在 `M3-G`，骨骼动画、流式音乐与视频在 `M4-C`/`M4-E`/`M4-G`。
- `M2-G` 放开运行时上限并补齐输入与声音控制。维护者已确认引擎不得有无依据的限制，全部上限、缺口与任务编号见 [D-009](Decisions/D-009-CapabilityFirst.md)。先做资源释放与脚本预算，后续任务依赖它们。
- 已知边界：打包后的 `player` 没有接入 `compileShader`，自定义着色器预编译属于 `M3`；`Shader-to-Texture` 本波只要求开发期可用。

## 纠偏警报记录与工作区

- **`M2-C` 触发警报**：`A1`（文件膨胀）→ 拆分 `CustomPasses.cpp` → `PassBinding.cpp`（373 行）+ `CustomPasses.cpp`（394 行）、`PipelineParse.cpp` → `AtmosphereParse.cpp`（149 行）+ `PipelineParse.cpp`（346 行）、`AtmosphereTests.cpp` → `AtmosphereIblLutTests.cpp`（227 行）+ `AtmosphereTests.cpp`（297 行）；本轮 26 个新文件最大 394 行（均 ≤ 400 行）。
- **第 6 轮触发警报**：`A1` → `Renderer.cpp` 在 `M2-C` 中由 1,102 增至 1,253 行（当时漏记），本轮原样外提 `Materials.cpp`（82 行）与 `ViewMath.{hpp,cpp}`（13 + 164 行）后为 1,025 行，仍高于 800 行警戒线，主体是 `record()`。
- **自主审视触发警报**：`A1` → `Renderer.cpp` 1,027 行、`CustomPasses.cpp` 接近 400 行 → 按阶段拆分，两次拆分前后画面哈希一致；`PassGraph.cpp` 现 418 行，低于 600 行建议值。
- **已知风险与未改项**：
  - Intel UHD 770：持久化纹理在同一列表内先画后采时，只有布局转换会采到上一帧内容。`PassGraph::execute` 已追加全局内存屏障规避，校验层无报告，成因未确认；绕开 `PassGraph` 自行录制同类依赖时须留意。
  - 半透明条目的深度顺序一变，全部计划（含阴影级联）重建，不透明部分尚不能单独沿用。
  - 离屏 `renderScene` Pass 中 `linearizeDepth()` 与 `EnvContext` 仍用主视图参数；`Offscreen`/`BeforeShadow` 插槽没有阴影。
- **第 8 轮触发警报**：无。
- **后续备忘（本轮不做）**：`M2-F` 真实场景须记录 UHD 770 的 GPU 帧时，不新增跑分目录；`Graph` 与 `PassGraph` 两套图并存，后续里程碑有实际需要时再收敛。
- **常用构建目录**：`build-c4`、`build-vk`（勿新增 `build-*` 目录；Windows 严禁并发跑两个 MSBuild `--parallel`，须顺序执行）；`Tools/ts/node_modules/` 已入 `.gitignore`。
