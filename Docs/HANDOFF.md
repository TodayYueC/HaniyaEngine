# HaniyaEngine 交接 · 2026-12-22

> **强制启动顺序**：[AGENTS.md](../AGENTS.md) → 本文件 → [ImplementationPlan.md](ImplementationPlan.md) → [D-006](Decisions/D-006-OpenCoreAndTypeScript.md) → [D-007](Decisions/D-007-JsRuntime.md)。完整文档索引见 [Docs/README.md](README.md)。
> **立刻停止旧任务**：**严禁**重启 P02 内置几何算子、向 `Engine/GameAPI`（Lua）新增绑定、给旧 v1 加功能、抢跑桌面编辑器或新增 `build-*` 跑分目录。

## 当前状态：第 10 轮审查意见已全部处理，停在 `M2-H` 之前，等待第 11 轮审查

- **基线**：`20a86a6`。`M2` 第 3 波（`M2-G`、`M2-D`、`M2-E`）已完成，逐项结果见 [Progress.md](Progress.md)。
- **本轮修复**（只修审查意见，没有新功能）：
  - **损坏的 Ogg**（`a22ae1b`）：`stb_vorbis` 换成上游 2026-12-07 的提交，单独固定哈希；`Sound.cpp` 先核对每一页的校验和，解码中途停下时报错。冻结的 v1 音频路径共用同一个解码库，原先同样受影响，随库一起修复，v1 代码未改。
  - **查询写回**（`c980a06`）：只写回批数据中改过的值。同一个值既改批数据又调用 `ctx.set` 时以批数据为准，规则见 [Script.md](Contracts/Script.md) 第 3 节。内置组件同时改不同字段时也有这个问题，一并修好；扩展的 `query` 共用同一段代码。
  - **资源释放**：槽位在 `releasing` 列表中重复确实会发生，后果是仍在使用的资源被释放。已修复并加测试。
  - **其余**：`set` 与 `setTransform` 的区别写进 `.d.ts` 与契约；OBJ 顶点数据计入预算，索引改为 32 位无符号；两处上限登记到 [D-009](Decisions/D-009-CapabilityFirst.md)；图集写满时说明办法。
- **本轮发现、没有修的问题**（登记在 D-009）：三声道以上的 Ogg 混成立体声时声道顺序不对（`M3-G`）；64 与 128 样本块的 Ogg 报错（`M3-G`）。

## 已验证（2026-12-22）

- `build-c4` **67/67**；`build-vk` 串行 **98/98**，校验层与同步校验 0 错误 0 警告。
- AddressSanitizer + UBSan（WSL GCC，构建在仓库外）：6,000 个随机截断或改字节的 Ogg，每个再测一次改对校验和的版本，0 个内存错误。旧解码库在同类测试中 6 个种子全部崩溃。
- 正常 Ogg 新旧解码对比 77 个文件：71 个逐位相同；其余 6 个是 44.1 与 48 kHz 的 5.1 声道，旧库解出的是噪声，新库与 libvorbis 的误差约 6e-08。
- WSL GCC 12.2.0：`-Werror -fsyntax-only` 检查通过，`HANIYA_BASE_ONLY=ON` 15/15，离线完整配置 67 项中 66 项通过、`ScriptTypecheck` 跳过（该环境没有 TypeScript）；`PackV2.py --verify` 打包 Starter 通过。
- 正式版 `contentc.exe` 与 `haniya.exe` 读取审查给出的两个样本，都返回 `input.corrupt` 与字节位置；正常文件照常播放。
- 推送后的 GitHub CI 结果以仓库 Actions 页面中最新提交的记录为准。
- 性能数据见 [Progress.md](Progress.md)。

## 未测

- 超过 2^31 个顶点的 OBJ（文件至少 16 GiB）；接近 2 GiB 的 Ogg。
- 实体触摸屏、实体手柄（只测了 SDL 虚拟手柄，含热插拔与震动）。
- RTX 4070 SUPER 的垂直同步节奏：该机上 FIFO 呈现不限帧，原因未查明；需要稳定帧率时用 `maxFps`。
- 原生 Ubuntu 硬件 GPU（CI 用 llvmpipe）；Blender 等工具导出的素材（测试素材均由测试生成）。

## 纠偏警报记录与工作区

- **本轮警报**：未触发。修复中发现的声道顺序问题不在审查单内，只登记，没有顺手修。
- **留待以后**：`Engine/Gpu/Device.cpp` 超过 800 行，第 10 轮审查同意等下次大改该文件时再拆。
- **已知风险**：
  - Intel UHD 770：持久化纹理在同一列表内先画后采时，只有布局转换会采到上一帧内容；`PassGraph::execute` 已加全局内存屏障规避，成因未确认。
  - 素材在 CPU 上保留两份（内容图与资源库），8K 贴图占用明显，登记在 `M3-E`。
  - `ctx.spawn()` 返回的 id 只在当步有效，登记在 `M2-H`。
  - 打包后的 `player` 不能编译自定义着色器，也不能用 `renderTexture` 与扩展 GPU 算子，属于 `M3-D`。
- **Linux 调用栈**：脚本栈默认 32 MiB，运行时会自行提高主线程的软上限；硬上限低于此值的环境（例如 WSL 1 固定 8 MiB）会报错并给出 `limits.scriptStackKiB`。
- **本机选显卡**：管理员权限下系统加载器会忽略 `VK_LOADER_DRIVERS_SELECT`，须用 `HANIYA_VULKAN_LOADER` 指向 `build-vvl` 的加载器；测 `player` 时在它旁边放同一个 `vulkan-1.dll`。
- **常用构建目录**：`build-c4`、`build-vk`，保持 31 个，不要新增；Windows 上不要同时跑两个 MSBuild `--parallel`；测试运行期间不要改 CMake 文件。

## 下一位 Agent 的第一条具体动作

等第 11 轮审查结论，先处理审查意见。通过后重读 [ImplementationPlan.md](ImplementationPlan.md) 第 3 节的 `M2-H` 与 `M2-I`，再开始实现；`M2-F` 之前不启动 `M3`。
