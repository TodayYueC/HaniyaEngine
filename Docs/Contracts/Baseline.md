# v1 行为基线（已冻结）

> **已冻结（2026-12-17，见 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)）**：本页为旧 v1 回归基线说明，仅作历史参考，将在 `M6-D` 清理。

## 分层验证与成本

CI 的 foundation 作业在 Windows 与 Linux 只配置 Base，禁止出现第三方构建目录。native 作业记录依赖声明、测试清单、无修改重建时间与进程成本。Windows CI 无图形，Linux CI 使用虚拟显示器，Windows 实机另跑图形检查。

在已经构建的目录上运行 `python Tests/Footprint.py build-foundation --config Release --graphics`。空场景检查与隐藏播放器启动各采集三次进程总耗时及峰值驻留字节，包括启动与退出开销，不等价于首帧。缺图形时省略 --graphics，内存不可读时报告 null。首个样本未清系统缓存，不能当作严格冷启动。固定硬件、驱动和电源条件后使用 `cmake -E time cmake --build build-foundation --config Release --parallel 4` 测无改动重建。单文件增量另在副本仅更改一个实现文件并记录重编目标。

## 完整回归

按[手册 B0](../ImplementationPlan.md#commands)先构建当前源码。以下命令在仓库根目录运行，输出留在构建目录。每条都应返回 0。

```sh
python Tests/Baseline.py build-foundation --config Release > build-foundation/base1.json
python Tests/Baseline.py build-foundation --config Release --expect build-foundation/base1.json > build-foundation/base2.json
```

脚本读取 CMakeCache，拒绝不匹配的源码根和单配置类型。它不重新编译。保留原始报告、构建日志和工作区状态一起复核。`behavior` 是可以在相同图形开关下重复对照的语义结果。性能、构建尺寸和执行耗时只记录，不作逐字节对照。跨版本比较时先核对 inputs、tests、commands 的差异。不要将新增的缺测项算作通过。

默认核对五个样例的结果。传入 `--expect` 时使用指定报告的 behavior。复制预期报告，把 `behavior["Glide.speed61"]` 改为 221 后重跑，应返回 1，输出 `behavior.Glide.speed61` 的预期和实际。不要改样例原件。

脚本运行完整 CTest，并在临时目录导出 Valley 和校验清单。图形 ON 时还检查 Harbor 像素、Valley 剔除差异并实际解包启动和通关。OFF 时报告 skipped、只打包。两种配置分开建档。历史回归保护仅针对 v1 入口，v2 迁移时通过比较器复用它。报告可能含本机路径，不放入玩家包。
