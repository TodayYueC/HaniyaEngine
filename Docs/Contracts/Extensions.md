# 项目级 C++ 原生扩展契约（`Engine/Extensions`）

**状态**：已实现，ABI 版本 3（`M1-D` 建立，`M2-E` 与 `M2-I` 扩充，2026-12-23）· 依据 [D-006](../Decisions/D-006-OpenCoreAndTypeScript.md)、[D-007](../Decisions/D-007-JsRuntime.md) 与 [D-009](../Decisions/D-009-CapabilityFirst.md)。

## 1. 模块边界

- **C11 ABI**：`haniya/ext_abi.h` 只包含 `<stddef.h>` 与 `<stdint.h>`。所有结构体带 `struct_size`，错误写入 `HaniyaExtError`，不跨 DLL 传递 STL 对象或堆所有权。
- **C++20 包装**：`haniya/ext.hpp` 只依赖上面的头与标准库。扩展只需链接接口目标 `haniya_ext_headers`，不链接任何引擎库。
- **加载器**：`haniya_extensions`，公开头 `haniya/extensions/Loader.hpp` 不含系统或第三方头，由 `Tests/Contracts/Dependencies.py` 检查。

## 2. 版本检查

扩展必须导出 `haniya_extension_abi()`，返回编译时的 `HANIYA_EXT_ABI_VERSION`；包含 `ext.hpp` 会自动导出。加载器先读它，再调用其他入口：

- 没有这个符号，说明扩展按 ABI 1 编译，报错要求用当前头文件重新编译；
- 版本不同时，报错写明扩展的版本和引擎的版本。

另一个必需入口是 `haniya_extension_register(host, out_desc, err)`，返回 0 表示成功；可选入口是 `haniya_extension_unregister(state)`。

## 3. 可以注册的六类能力

| 能力 | 注册函数（`ext.hpp`） | 从 TS 使用 |
| --- | --- | --- |
| 批量函数 | `registerFunction` | `ext.<名称>(...)` |
| 内容算子：网格、图像、材质、层级、声音 | `registerOperator` | `gen.<名称>(...)` |
| 导入器 | `registerImporter` | `asset.texture` / `asset.model` / `asset.sound`，按内容识别 |
| GPU 算子（Slang） | `registerGpuOperator` | `gpu.<名称>`，交给 `ctx.compileShader` |
| ECS 系统 | `registerSystem` | 按声明的阶段与读写自动调度 |
| 事件 | `registerEvent` | `defineEvent` 同名同字段，双向收发 |

- **函数**。参数支持数字、布尔、字符串、`u64` 与六种 TypedArray 原地切片；返回值除标量外还可以是缓冲区，TS 侧得到自己的 TypedArray，类型由 `dts_sig` 写进 `.d.ts`。
- **内容算子与导入器**。二者写入同一个 `HaniyaContentOutput`，可多次调用 `image`（像素）、`encoded_image`（交给引擎已有解码器）、`material`、`node`、`mesh`、`sound` 与 `loss`。产物与 `.glb` 导入的数据结构相同，没有扩展专用的渲染路径。
- **导入器**给出扩展名和“内容是否匹配”的判断，可通过回调读取同一工程内的相邻文件；读过的文件进入构建键，修改后会重新导入。`strict` 模式下报告了 `loss` 的导入会被拒绝。
- **GPU 算子**以 Slang 源码注册，可以是材质、Pass 或 Compute。打包后的 `player` 不带着色器编译器，扩展着色器的预编译属于 `M3-D`。
- **系统**用 `query(ctx, 组件...)` 一次取得多个组件匹配的实体与列，内置组件（如 `core.Transform`）与 TS 定义的组件用法相同。写入在回调返回后校验，只写回改过的值，规则见 [Script.md](Script.md) 第 3 节；没有声明的读写会报错。
- **事件**在系统中用 `emit(ctx, 名称, 字段…)` 发送，用 `events` 逐个读取。顺序与时机和 TS 相同，见 [Script.md](Script.md) 第 11 节。扩展之间也可以只靠事件名互通。

## 4. 安全边界与生命周期

- `project.haniya` 的 `extensions` 必须是工程内的干净相对路径，省略后缀时按平台补全。
- 注册先暂存。只有入口返回 0，且全部描述通过校验后才一次性提交；失败时调用 `unregister` 并卸载，不留下任何注册项。名称或扩展名与已有项重复时报错。
- 会话先销毁脚本、资源与模拟，再调用 `unregister` 并卸载动态库。扩展文件的摘要写入回放绑定。

## 5. 尚未支持

- 内容算子不能以其他内容节点为输入；不能注册字体导入器。
- 原生 Vulkan 句柄（`M3-H`）。

登记见 [D-009](../Decisions/D-009-CapabilityFirst.md)。

## 6. 验证

`ctest -R Extensions` 覆盖：缓冲区返回、`ext_stripes` 图像算子、读取相邻文件的 `.tri` 导入器、`ext_fill` GPU 算子、对 `core.Transform` 的原生查询，以及 ABI 过新、没有 ABI 符号、注册失败、重复名称与越界路径。`Samples/Games/Starter/Extensions` 是随样例打包的真实用法。
