# HaniyaEngine 交接 · 2026-12-17

main，阶段 4 从 `b00caf3` 开始。按本轮计划将无设备 C02 的前置改为 C01、G04-D6。G05-F 未切默认，异机验收独立保留。

4.1 `4f366ef` 复用 stash 中的统一输出和校验，拆出 Engine/Content 与 Engine/Import。复用固定版本 cgltf、stb_image、dr_wav。独立命令 [contentc](Assets.md) 在 build-c4/Release。双后端关闭，Windows Release 首轮 53/53，Native 49856972096 全部通过。旧 v1 路径暂未改动。

4.2 P01 首批 `3a76f02` 见 [GameAPI](Contracts/GameAPI.md)。Graph 和 Registry 在 Engine/Content，Lua 注册及资源重绑在 Engine/GameAPI。Foundry 示例与 Tests/ModuleCommand.py 覆盖 Vulkan 实际选取与热改。原生动态求值已有 tick 输入，Lua 只开放 static/load。当前摘要仅供诊断，不作为发行校验。

P02 已接入 ribbon、combine、smooth。Street 使用 7 个生成节点，保留 road、signal、guide 名称。build-vk/street-before.json 与 street-after.json 的两帧颜色哈希一致，采样请求在 build-vk/street-check.json。最终 Windows Release 日志 build-c4/smooth-test.log 54/54、build-vk/smooth-test.log 76/76、build-doc-audit/p02-test.log 80/80。下一步补 P02 轮廓、三角化、拉伸、网格算子基准，再接 C03 构建键。

本机 Windows，Vulkan 0 为 RTX 4070 SUPER，1 为 Intel UHD 770。GL 实测 RTX，不能替代 Intel GL。Debian 是 WSL 1。双后端 Release 在 build-doc-audit，Bistro 用其 scene 目录，Python 设置 PYTHONPATH=build-doc-audit/g04-py。保留 g04-full、g04-pack、niagara、g04-measurements.zip。不要用 bistro 的 AVIF 试验数据。其他机器的 build-gp6 等只见于报告。

最新数据在 build-g7-final、build-g7-evidence 和 build-g7-pairs。Windows Intel + RTX 共 130,734 帧，24 轮全功能预算通过。34 个增量与全量采样点一致。RTX 共同子集 12 个采样点跨 GL/Vulkan 颜色、ID 和来源零错配。保留 build-vk/Release/G7Before.exe 为拆分法线流前的对照。build-g6-check 是修复前失败记录。见 [RenderBenchmark](Contracts/RenderBenchmark.md)。

build-g7b-exit/exit.json 记录灯光、文字、Slang 故障及恢复、保存重开、独立烘焙 ZIP 回放和 Valley 双向回退。命令见 [阶段 G](StageG.md)。Windows Release 双后端含 SDL GL 77/77，build-vk 仅 Vulkan 73/73，日志各自 g7b-ct.log。两者均开启图形测试及 Vulkan 校验。NoOpenGL 验证 detached 和 vulkan 目录通过。Native [49787922795](https://github.com/TodayYueC/HaniyaEngine/actions/runs/49787922795) 12/12，含 Ubuntu llvmpipe 独立回放。修复 TrialAllocations.cpp 的 POSIX 最小对齐后，上一轮 LLVM 内存分配错误未再出现。

续接 `7c39980`，前一条所列轮廓、三角化和直线拉伸已实现。Engine/Content/Polygon.cpp 负责轮廓校验、朝向、盖面和侧壁。Cutout 的观察结果见 build-vk/cutout.json。下一步做 P02 算子基准、轮廓布尔与偏移，保留自交错误与孔洞拾取测试。尚未完成全部 P02 或进入 C03 磁盘构建缓存。

G05-F 下一步核对硬件。Windows 为临时副本指定低功耗 GPU 仍返回 NVIDIA GL，已清除临时项。仓库自托管运行器数为 0，Native Ubuntu 用 Mesa 软件驱动。待补 Intel GL、AMD S2 同画质对照和原生 Linux 硬件。不能把 RTX 或 CI 软件驱动记作通过这些门槛。

异机运行 Tools/StageGHardware.py 串行测量。先确认活动桌面 GL 与 Vulkan 适配器一致。每台保留 hardware.json 和原始目录。达标后按 G05-F 单独提交默认值与迁移说明。离线反例测试见 Tests/StageGHardwareTests.py 和 Tests/RenderPairEvidence.py。

接手时 AGENTS.md 已修改，保留用户改动。stash@{0} 保留作 C02 历史对照，已选择性迁入，不再整体 apply。未采用其中的自写 PNG、glTF、WAV 解码器和私有 JSON 接口搬迁。
