# 项目级 C++ 原生扩展契约（`Engine/Extensions`）

**状态**：已实现（`M1-D` · 2026-12-17）· 依据 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md) 与 [D-007](../Decisions/D-007-JsRuntime.md) 落地。

## 1. 模块边界与零泄漏

- **纯 C11 ABI 公开头**：`Engine/Extensions/include/haniya/ext_abi.h`（仅包含 `<stddef.h>` 与 `<stdint.h>`，`HANIYA_EXT_ABI_VERSION = 1u`，全部结构体带 `struct_size` 与错误缓冲 `HaniyaExtError`，不跨 DLL 边界传递 STL 或堆分配所有权）。
- **C++20 头文件包装**：`Engine/Extensions/include/haniya/ext.hpp`（header-only，仅依赖 `ext_abi.h` 与 C++20 标准库，零引擎库链接依赖，项目扩展只需 `haniya_ext_headers` 接口目标即可独立编译）。
- **加载器目标**：`haniya_extensions`（`cmake/Extensions.cmake`），公开头 `Engine/Extensions/include/haniya/extensions/Loader.hpp` 零 OS/第三方头泄漏，受 `Tests/Contracts/Dependencies.py` 负向用例守卫。

## 2. 扩展可注册的三类能力

扩展动态库必须导出 `haniya_extension_register(host, out_desc, err)`（返回 `0` 成功），可选导出 `haniya_extension_unregister(state)`：

1. **TS 批量原生函数（`register_ts_function`）**：支持 `f64`/`bool`/`string`/`u64` 与 `Float32Array`/`Float64Array`/`Int32Array`/`Uint32Array`/`Uint8Array`/`BigUint64Array` 原地缓冲切片（`HaniyaMutBufferView`），附 `dts_sig` 自动并入 `@haniya/engine` 的 `export const ext` 与 `Host::describe()`。
2. **内容图原生算子（`register_operator`）**：通过强类型 `HaniyaOperatorDesc` 与主机回调 `HaniyaMeshOutput::emit_mesh` 生成规范化网格资产，接入 `content::Registry` 与 `gen.<name>`。
3. **ECS 原生系统（`register_system`）**：声明 `phase`、`reads`/`writes`/`after`/`before`，在步进中可通过 `HaniyaSystemCtx::query_column` 按读写声明直接访问脚本定义的 `TypedPool` 组件列缓冲或记录 `set_metric`（当前 `core.Transform` 等内置组件返回 `HANIYA_EXT_UNSUPPORTED` / `Unsupported`，规划在 `M2-E` 支持）。

## 3. 安全边界、原子性与生命周期

- **路径校验**：`project.haniya` 中 `extensions` 列表项必须为干净的工程根相对路径（无 `..`、无反斜杠/盘符），解析后不得越出工程根目录；省略后缀时自动按平台解析（Windows `.dll`、Linux `.so`/`lib*.so`）。
- **原子提交**：扩展注册期间所有函数/算子/系统先暂存，仅当 `haniya_extension_register` 返回 `0` 且通过 `abi_version`、`struct_size` 与非空名校验后才提交到 `Simulation`/`Registry`/`Services`；任何失败均调用 `unregister`（若有）并立即卸载库，零残留。
- **析构顺序**：`runtime::Session` 中 `extensions_` 声明于 `resources_`/`world_`/`simulation_`/`host_` 之前，确保先销毁所有持有扩展回调的脚本与模拟对象，再调用 `unregister(state)` 并卸载动态库；已加载扩展二进制摘要写入 `world::Binding`（`kind = "extension"`）参与回放校验。
