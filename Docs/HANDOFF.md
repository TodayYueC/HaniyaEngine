# HaniyaEngine 交接 · 2026-12-17

main，阶段 4 从 `b00caf3` 开始。按本轮计划将无设备 C02 的前置改为 C01、G04-D6。G05-F 未切默认，异机验收独立保留。

4.1 `4f366ef` 复用 stash 中的统一输出和校验，拆出 Engine/Content 与 Engine/Import。复用固定版本 cgltf、stb_image、dr_wav。独立命令 [contentc](Assets.md) 在 build-c4/Release。双后端关闭，Windows Release 首轮 53/53，Native 49856972096 全部通过。旧 v1 路径暂未改动。

## 当前任务 · 完整交付 P01 和 P02

功能代码已推至 main 的 `aa32452`。本轮在用户要求交接时停止研发。**两项都尚未完整验收**。下一位先读 [执行手册阶段 4](ImplementationPlan.md)、[D-004](Decisions/D-004-ProceduralAuthoring.md)、[GameAPI](Contracts/GameAPI.md) 和 [进度](Progress.md)。用户要求完整实现、实测、写报告、提交推送。先完成 P01/P02，不提前转入 C03。

### P01

- `3a76f02` 已有 Engine/Content 下的 Graph、Registry、原生算子、稳定 AssetId、recipe 与内容 digest、依赖增量求值、失败保留旧图。Engine/GameAPI/Modules.cpp 提供 Lua 声明，Generated.cpp 更新活实例。Foundry、Tests/Contracts/ContentGraphTests.cpp 和 Tests/ModuleCommand.py 覆盖选取、重载与还原。摘要用于诊断，不能用作发行校验。
- **Milestone 1 已完成**：补齐 `render::MeshData::tangents` 与校验；`Engine/Content/Graph` 新增 `ContourSet`、`FileReader` 声明文件审计、`Request` 时钟/运行态/tick 审计、按输入槽位与 recipe 缓存去重、`evaluatedByLifetime`、`deriveAssetId` 与原始 `mesh`/`image`/`profile` 算子；拆分 `Engine/GameAPI/Internal.hpp` 与 `ContentBindings.cpp`，补齐 C++ (`Services::registerOperators`/`readFile`) 与 Lua (`api.operator`) 同级算子注册、严格输入审计与 upvalue 快照、`api.gen` 不可变链式构造、`ctx:generatedData`、64 位种子及 `describe` 算子元数据；Lua `dynamic` 明确返回 `Unsupported` 并指向 P05。`ContentGraphTests` 覆盖完整审计、重排、多槽人工材质覆盖保留、`core.Origin` 与 `authoring::Collection`/`Overrides` 衔接。本机 `build-c4` 54/54、`build-vk` 76/76（`Migration` 单测复跑通过）。

### P02

- 已有 panel、box、checker、paint。`7c39980` 增加 ribbon、combine、smooth。Street 以 7 个节点代替手写顶点表。build-vk/street-check.json 可复测，第 31、91 步颜色哈希迁移前后一致。smooth 只跨同位置平均法线，尚未提供通用顶点焊接。
- `aa32452` 增加 polygon、extrude。Engine/Content/Polygon.cpp 校验带孔轮廓，用 earcut.hpp 2.2.4 三角化并生成盖面和侧壁。Cutout 的 2D、3D 孔心拾取均为 0，自交输入被拒绝且原图保留。原生测试核对面积、体积、UV、法线与闭合性。
- 建议先建立同输入、同输出的手写数组对照基准，区分首次求值、重算与缓存命中。再做轮廓布尔和偏移，补齐种子随机、噪声与场、样条与基本体、车削、扫掠、放样、阵列、位移、焊接、切线、UV、细分、倒角、实体 CSG 和简化。每项补规格与退化测试、Lua 定位、可查询签名和样例。核查非流形输入、闭合性及性能，不能用缓存命中代替原生计算成绩。

只在本机忽略目录 build-c4 下载并解压了三个候选源码包。**未接入、未编译、未选定**，未改动仓库依赖。下一步审查上游 CMake、传递依赖和许可证，用实测决定是否采用，固定版本与哈希，保持公开头无第三方类型。下载地址为 codeload.github.com 下的相应仓库归档。

| 仓库与标签 | 本机文件 | SHA-256 |
| --- | --- | --- |
| elalish/manifold v3.0.1 | manifold.tar.gz | 5E84FDAAB7933A00FB4279A9BBE2885E94DB3ADFC45A2EF56AE35ABFE5E6EA43 |
| AngusJohnson/Clipper2 Clipper2_1.5.4 | clipper.tar.gz | 9D8A35A29D04CD1B7B45F542C0BA48015FEECE1210036EA9E4EFAAD3140AF4B0 |
| zeux/meshoptimizer v0.23 | meshopt.tar.gz | AC574107DD7E532ECFBEA208FFF9CD18FBCD1687F1D540FF8A798624ADA453E0 |

### 复测与交付

Windows Release，build-c4 双关、build-vk 仅 Vulkan、build-doc-audit 双后端含 SDL GL。逐目录运行 `cmake --build <目录> --config Release --parallel 9` 和 `ctest --test-dir <目录> -C Release -j 4 --output-on-failure`。轮廓版本本机双关 54/54，Vulkan 首轮 Migration 临时目录 WinError 5，单测及整套复跑 76/76，日志 build-vk/poly-repeat.log。双后端 80/80 是上一版 `7c39980` 的结果。交接时 [aa32452 的 Native CI](https://github.com/TodayYueC/HaniyaEngine/actions/runs/49990647929) 仍在运行，接手先查最终结果。

完成后在 Docs/Contracts 下写 P01/P02 专项报告，逐项列实现入口、实际执行结果、性能原始数据位置、已知限制与复现命令，更新 Progress 和本文件。遵循 AGENTS.md 的身份与推送要求。

## 阶段 G · 独立跟进

本机 Windows，Vulkan 0 为 RTX 4070 SUPER，1 为 Intel UHD 770。GL 实测 RTX，不能替代 Intel GL。Debian 是 WSL 1。双后端 Release 在 build-doc-audit，Bistro 用其 scene 目录，Python 设置 PYTHONPATH=build-doc-audit/g04-py。保留 g04-full、g04-pack、niagara、g04-measurements.zip。不要用 bistro 的 AVIF 试验数据。其他机器的 build-gp6 等只见于报告。

最新数据在 build-g7-final、build-g7-evidence 和 build-g7-pairs。Windows Intel + RTX 共 130,734 帧，24 轮全功能预算通过。34 个增量与全量采样点一致。RTX 共同子集 12 个采样点跨 GL/Vulkan 颜色、ID 和来源零错配。保留 build-vk/Release/G7Before.exe 为拆分法线流前的对照。build-g6-check 是修复前失败记录。见 [RenderBenchmark](Contracts/RenderBenchmark.md)。

build-g7b-exit/exit.json 记录灯光、文字、Slang 故障及恢复、保存重开、独立烘焙 ZIP 回放和 Valley 双向回退。命令见 [阶段 G](StageG.md)。Windows Release 双后端含 SDL GL 77/77，build-vk 仅 Vulkan 73/73，日志各自 g7b-ct.log。两者均开启图形测试及 Vulkan 校验。NoOpenGL 验证 detached 和 vulkan 目录通过。Native [49787922795](https://github.com/TodayYueC/HaniyaEngine/actions/runs/49787922795) 12/12，含 Ubuntu llvmpipe 独立回放。修复 TrialAllocations.cpp 的 POSIX 最小对齐后，上一轮 LLVM 内存分配错误未再出现。

G05-F 下一步核对硬件。Windows 为临时副本指定低功耗 GPU 仍返回 NVIDIA GL，已清除临时项。仓库自托管运行器数为 0，Native Ubuntu 用 Mesa 软件驱动。待补 Intel GL、AMD S2 同画质对照和原生 Linux 硬件。不能把 RTX 或 CI 软件驱动记作通过这些门槛。

异机运行 Tools/StageGHardware.py 串行测量。先确认活动桌面 GL 与 Vulkan 适配器一致。每台保留 hardware.json 和原始目录。达标后按 G05-F 单独提交默认值与迁移说明。离线反例测试见 Tests/StageGHardwareTests.py 和 Tests/RenderPairEvidence.py。

接手时 AGENTS.md 已修改，保留用户改动。stash@{0} 保留作 C02 历史对照，已选择性迁入，不再整体 apply。未采用其中的自写 PNG、glTF、WAV 解码器和私有 JSON 接口搬迁。
