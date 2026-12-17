# D03 · 转换 v1 工程副本（已冻结）

> **已冻结（2026-12-17，见 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)）**：v2 不再主动围绕旧 v1 做双轨演进，本页保留作历史转换参考。

构建完整 Release 后，从根目录运行以下命令。示例将单场景转换到新的独立目录。源文件也可替换为 v1 的 project.haniya。目标父目录必须存在。

```powershell
python Tools/MigrateV1.py Samples/Glide.json build-doc-audit/GlideV2 --haniya build-doc-audit/Release/haniya.exe --document build-doc-audit/Authoring/Release/haniya_document.exe
build-doc-audit/Authoring/Release/haniya_document.exe build-doc-audit/GlideV2
```

Linux 单配置构建移除 Release 目录层和 .exe。再次迁移到另一个新目录时传入 `--mapping 旧输出目录/migration.json`，使同一场景、对象和资产沿用映射。仅用于相同来源。旧工程中若改名，先核对映射，不能凭同名认领。

迁移保留引用资产和原始场景，按原顺序写出变换、显示和 legacyV1。旧相机、脚本、音频和关卡规则通过兼容数据保留，暂未转换为新运行系统。v2 读取器验证两遍引用与类型，未知类型拒绝写入。转换结果供作者工具开发使用，暂不能直接交给原播放器。

输出目录仅在复核成功后发布。缺文件、非法映射、引用冲突或输出已存在会失败。恢复时继续打开原工程。运行 `ctest --test-dir build-doc-audit -C Release -R Migration --output-on-failure --no-tests=error` 验证五场景组合与故障路径。
