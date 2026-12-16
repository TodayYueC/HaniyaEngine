# HaniyaEngine 交接 · 2026-12-16

main 从 12fc895 接手。G03 的 D-005 文字模块及测试已补齐，资源事务成功才发布标签缓存。Windows Release 61/61 通过，双 GPU 拾取验证和 Editor 临时安装通过。build-doc-audit 启用双后端和 Vulkan 同步校验。Docs/Need.md 为接手时已有的未跟踪需求，单独保留。

复测用 cmake --build build-doc-audit --config Release 和 ctest --test-dir build-doc-audit -C Release -j 4 --output-on-failure。文字仍限单页图集，新增字形整图重传。

GitHub Native #49734630445 在 Ubuntu 的 Window 初始化缺少 VK_KHR_surface，另四个 Vulkan 测试跳过。工作流增加 mesa-vulkan-drivers，保留窗口和呈现断言。#49736929069 的 Window 已通过，llvmpipe 双反色逐字节比较失败。后处理改用片元坐标直接读取同像素，保留偏移时的线性采样及原断言，新增半像素测试。

G04 已开始。见 Docs/Contracts/RenderBenchmark.md，原始数据在 build-doc-audit/g04-01，复测使用新目录。下一步从 Street 构建 S1，记录 OpenGL 可比范围与基线，分离帧提取和渲染录制。G05 后恢复 C02，stash 中有未跟踪的 Engine/Import 文件，检查时使用 git stash show -u。不要提前应用。
