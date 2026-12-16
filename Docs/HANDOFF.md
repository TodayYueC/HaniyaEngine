# HaniyaEngine 交接 · 2026-12-16

main，起点 `08a9dea`。G04-D1–D6、P1–P5 和 G05-A–E 已有实现，覆盖范围见 [Progress](Progress.md)。[G05-F](StageG.md) 仍受 P6 性能、画质、拾取和退出演示约束。保留旧默认，不能用单后端测试数替代功能验收。

本机 Windows，Vulkan 0 为 RTX 4070 SUPER，1 为 Intel UHD 770。GL 实测 RTX，不能替代 Intel GL。Debian 是 WSL 1。双后端 Release 在 build-doc-audit，Bistro 用其 scene 目录，Python 设置 PYTHONPATH=build-doc-audit/g04-py。保留 g04-full、g04-pack、niagara、g04-measurements.zip。不要用 bistro 的 AVIF 试验数据。其他机器的 build-gp6 等只见于报告。

本轮 build-g6-uhd 使用改动前 G6Baseline.exe。build-g6-intel 为新版本，Intel 12 轮预算全部通过，16 个采样点新旧 Vulkan 的 RGBA、ID 和来源一致。单实例和提前深度实验已撤销。保留按需读取阴影级联、16 MiB 上传环、GL 混合和背景修正。命令、数据与失败像素见 [RenderBenchmark](Contracts/RenderBenchmark.md)。

下一步先用 `python Tools/RenderPairs.py build-doc-audit/Release/RenderTrial.exe build-doc-audit/scene build-next --adapter 0 --require-exact` 重现。build-g6-check/S*-picks.json 已记录首个错位。先查 S3 水平边界与像素中心，再查 S2 深度与遮罩、S1 第 60 帧。保留原版对照，不能把同 ID 来源一致视为拾取通过。待补 Intel GL、AMD S2 同画质对照、原生 Linux 硬件、完整退出演示和回退演练。G05-F 单独决策。

最终 Windows Release 回归 build-doc-audit（含 SDL GL）77/77，build-vk（关 GL，开 Player 和 Editor）73/73，日志各自 g6-release-test.log。两者均开启图形测试及 Vulkan 校验。python Tests/RenderPairEvidence.py 3/3。build-g6-strict 按预期报告 S1 第 60 帧拾取不一致。测试覆盖发行包和回放，尚未串联完整退出演示。

接手时 AGENTS.md 已修改，保留用户改动。C02 在 stash@{0}，含未跟踪 Engine/Import，阶段 G 验收后用 git stash show -u 核对再迁入。不得把构建产物、外部资产或这两项带入 G 提交。
