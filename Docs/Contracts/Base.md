# Base 契约 v1

通过 `haniya_base` 引用 `<haniya/base/Id.hpp>`、`Bytes.hpp`、`Math.hpp` 和 `Result.hpp`。可独立构建，见[边界](Dependencies.md)。

- `parseId<ObjectId>(text, path)` 返回拥有值或错误的 variant。持久 ID 为非零 16 字节，规范文本是 32 位小写十六进制。类型间不隐式转换或比较。空引用使用 optional。生成和工程内查重在 D01。
- `EntityHandle` 的 world 与 generation 必须非零，slot 从零开始。valid 只检查表示，真正存活性由 R01 槽表检查。recycled 只供槽表使用，返回空时永久退役。Tick 从 0 开始，next 溢出时返回空。
- `slice` 返回只读借用，不延长源字节生命周期。调用方必须保持存储稳定，禁止跨异步边界借用。允许尾部空片段。越界或整数溢出返回 range.invalid。
- `writeError` 将 code、path、message 交给同步接收者。需要保存时复制字符串。上层选择 JSON 或日志编码。
- `Math.hpp` 提供运行时使用的单精度 `Vec3`、`Quat`（x、y、z、w，a*b 先施加 b）与 `Affine`（三个列向量加原点）。`inverse` 在奇异或结果非有限时返回空。作者层继续用双精度的 schema 值。
- R01 起新增错误码 `handle.foreign`、`component.missing`、`component.duplicate`、`world.locked`、`graph.cycle`、`value.invalid`，R02 起新增 `schedule.conflict`、`access.undeclared`，C01 起新增 `input.missing`、`path.outside`、`path.case`、`format.unsupported`、`input.corrupt`（见[资产依赖](Assets.md)），G01 起新增 `gpu.unavailable`、`gpu.feature`、`gpu.failure`、`shader.compile`（见[GPU 设备](Gpu.md)）。只增加名称，不改已有名称，契约版本仍为 1。
