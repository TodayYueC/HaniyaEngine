# HaniyaEngine 交接 · 2026-12-16

main。G03 文字与兼容性修复已交付。GitHub Native #49737916336 四项通过，Ubuntu 61/61。Linux CI 使用 mesa-vulkan-drivers；后处理同像素直接读取，偏移保持线性过滤。

**G04 已完成测量，暂缓 G05。** [完整报告与复测命令](Contracts/RenderBenchmark.md)。Windows Release 主采样 36 组、21,846 帧，另有两块 GPU 各 4 个场景 × 3 轮阶段时间戳。引擎改动包括网格版本范围缓存、GL 相邻画布合批及距离场文字、可选 GPU 阶段计时和绘制统计。双后端 build-doc-audit 61/61，关闭 OpenGL 的 build-vk 37/37。复测使用 cmake --build <目录> --config Release 和 ctest --test-dir <目录> -C Release -j 4 --output-on-failure。

本机 build-doc-audit 下 niagara 是 Bistro 数据源，scene 是预处理结果，g04-full 与 g04-pack 是原始数据，g04-measurements.zip 为数值归档。g04-py 为 FLIP 库，复测设置 PYTHONPATH 指向它。bistro 是试验过的 AVIF 转换，几何偏移不匹配，勿用于正式测量。资产和生成文件不提交。Docs/Need.md 为接手时已有未跟踪需求，保留原状。C02 在 stash 中，含 Engine/Import 未跟踪文件，使用 git stash show -u 检查，G05 后恢复。

下一步执行[阶段 G 计划](StageG.md) G04-D1。先拆产品与后端依赖，首个独立交付是两后端关闭仍可检查并打包资产。双后端 61 项与关 GL 37 项仅共有 36 项。D6 后再解决 S3、S1、S4。规划已更新，代码尚未实施。回到 D-003 比较候选与同画质基线，保持原预算和 3 轮测法。未测原生 Linux 性能、Intel GL、动态 2D 光照和无 GL 发行包。G05 仍未获性能数据支持。
