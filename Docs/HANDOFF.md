# HaniyaEngine 交接 · 2026-12-23

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：第 11 轮审查意见、`M2-H` 与 `M2-I` 已完成，正在做 `M2-F`

- **第 11 轮审查意见**（`697959a`、`9dc6e55`）：4 条全部处理；`Engine/Gpu/Device.cpp` 已按职责拆分。
- **`M2-H`**：MSAA、TAA、FXAA、渲染缩放、阴影与环境光设置、显示插值、可跨步使用的 `ctx.spawn()` id。
- **`M2-I`**：TS 与 C++ 互通的事件、动作映射与改键、系统文字输入、退出、剪贴板、语言与显示器、`haniya profile`、`haniya test`、调试画线。
- **`M2-F` 已完成的部分**：`haniya preview` 预览窗口；报错与拾取指向 TypeScript 源码；TS 可选用自定义天空与雾着色器。
- **`M2-F` 未完成**：`Samples/Games/StylizedBay`、AI 闭环记录、`Docs/Contracts/M2Report.md`。

## 已验证（2026-12-23）

- `build-c4` 与 `build-vk` 全部测试通过，数量见 [Progress.md](Progress.md)；`build-vk` 串行运行，校验层与同步校验 0 错误 0 警告。
- 抗锯齿与阴影各档在 RTX 4070 SUPER 和 UHD 770 上的耗时见 [Renderer.md](Contracts/Renderer.md)；全部关闭时画面与 `9dc6e55` 逐像素一致。
- 推送后的 GitHub CI 结果以仓库 Actions 页面中最新提交的记录为准。

## 未测

- 真实窗口中的中文输入法、改键后重开、高刷新率平滑移动与鼠标锁定（`M2-F` 期间补测）。
- 实体触摸屏、实体手柄；超过 2^31 个顶点的 OBJ；接近 2 GiB 的 Ogg；原生 Ubuntu 硬件 GPU。
- RTX 4070 SUPER 的垂直同步节奏：该机上 FIFO 呈现不限帧，原因未查明；需要稳定帧率时用 `maxFps`。

## 纠偏警报记录与工作区

- **A1**：`Device.cpp`、`Session.cpp`、`V2Command.cpp` 接近或超过 800 行 → 按职责拆分后再加功能。
- **已知风险**：
  - Intel UHD 770：持久化纹理在同一列表内先画后采时，只有布局转换会采到上一帧内容；`PassGraph::execute` 已加全局内存屏障规避，成因未确认。
  - 素材在 CPU 上保留两份（内容图与资源库），登记在 `M3-E`。
  - 打包后的 `player` 不能编译自定义着色器，也不能用 `renderTexture` 与扩展 GPU 算子，属于 `M3-D`。
- **本机选显卡**：`haniya` 的命令用 `--gpu`；测 `player` 时在它旁边放 `build-vvl` 的 `vulkan-1.dll`。
- **常用构建目录**：`build-c4`、`build-vk`，保持 31 个，不要新增；Windows 上不要同时跑两个 MSBuild `--parallel`；测试运行期间不要改 CMake 文件。

## 下一位 Agent 的第一条具体动作

按 [ImplementationPlan.md](ImplementationPlan.md) 的 `M2-F` 完成 `Samples/Games/StylizedBay`，再写 `M2Report.md`；通过第 12 轮审查之前不启动 `M3`。
