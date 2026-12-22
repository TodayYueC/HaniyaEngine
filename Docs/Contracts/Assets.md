# C01 · 导入器接口、源文件元数据与依赖读取

位于 `haniya_assets`（`Engine/Assets/`），属于基础构建，只链接 `haniya_base`，不含窗口、图形设备、音频设备或第三方库。公开头为 `Sources.hpp`、`Importer.hpp`、`Meta.hpp` 和 `Dependencies.hpp`。约定来自 [A09](../Architecture.md#a09) 与[资产规范](../Assets.md)。本页只覆盖探测和列出输入两步。规范化导入在 C02，构建键与缓存在 C03、C04。

## 带根目录的读取

`SourceRoot::open(根目录, 上限)` 是资产层读取输入的唯一途径。路径一律为 UTF-8、以 `/` 分隔、相对于根目录：
- `resolve(所在文件, 引用)` 以所在文件的目录为基准，按词法处理 `.` 和 `..`。越过根目录返回 `path.outside`。反斜杠、冒号、控制字符、空分量、以空格或点结尾的分量返回 `value.invalid`，因为它们在不同系统上指向不同文件。
- 逐级比对目录项。拼写只差大小写时返回 `path.case`，并给出实际拼写。在不区分大小写的文件系统上也会报错，所以 Windows 上通过的工程在 Linux 上同样能找到文件。
- 不跟随符号链接或目录联接，返回 `path.outside`。只有普通文件可作输入，缺失时返回 `input.missing`。
- 文件超过读取上限（默认 256 MiB）时返回 `range.invalid`，不读取任何内容。
- `reads()` 记录读过内容的路径，`probes()` 记录所有查找过的路径，包括失败的查找和不存在的元数据。C03 用它们判断哪些文件出现或消失会使结果失效。

## 导入器

`Importer` 提供名称、版本、产出种类（`Kind`）、扩展名、`head()` 和 `scan(字节)`：
- 调用方通过 `SourceRoot` 读好字节再交给导入器，导入器自己不访问文件系统、窗口或设备。`head()` 不为零时只读取开头这么多字节。
- `scan` 返回引用（`Reference`：文件内位置 `field`、解码后的 `uri`、期望种类，以及可选的最少字节数）和子资源（`Subresource`）。错误码为 `input.corrupt` 或 `format.unsupported`，`path` 为文件内位置。
- 每个导入器还能判断内容是否属于自己的格式（`matches`）。解码在 [Import.md](Import.md) 的同一张表上完成，C++ 扩展可以增加条目。
- `Importers` 按扩展名选择导入器，不区分 ASCII 大小写。名称或扩展名重复注册时返回 `schedule.conflict`。

`Importers::standard()` 内置以下导入器，版本均为 1：

| 名称 | 扩展名 | 种类 | 列出的引用与子资源 |
| --- | --- | --- | --- |
| `scene-v1` | `.json` | scene | `entities/<id>/model`、`entities/<id>/texture`、`script`、`audio/<提示>/path`；每个实体一个子资源 |
| `gltf`、`glb` | `.gltf`、`.glb` | model | `buffers/<i>/uri`（带 byteLength）和 `images/<i>/uri`，URI 先做百分号解码，跳过 `data:`，远程 URL 不支持；子资源为场景、节点、网格、材质、图像、蒙皮、动画、相机。GLB 校验文件头、总长度和分块，以及首个缓冲区与 BIN 块的长度 |
| `obj` | `.obj` | model | `mtllib`（按行定位）；子资源为对象和组 |
| `mtl` | `.mtl` | material-library | `map_Kd` 等贴图，选项在前，取最后一项为文件名；每个材质一个子资源 |
| `png` `jpeg` `bmp` `gif` `tga` | 图像扩展名 | image | 只检查文件签名（TGA 没有签名，只检查 18 字节文件头） |
| `wav` `mp3` `ogg` `flac` | 音频扩展名 | sound | 只检查文件签名 |
| `lua`、`glsl`、`buffer` | `.lua`、`.glsl`、`.bin` | script、shader、buffer | 叶子节点 |

子资源键为 `<种类>/<名称>`；没有名称时用 `<种类>/#<序号>`；同名的后出现者再加 `#<序号>`，保证一个文件内唯一。
- 列出引用不代表能够解码。例如旧版 glTF 解码器仍拒绝纹理，资产检查会在解码时失败。
- v2 模块中 `ctx:model(路径)` 这样的动态导入不在此列出，由 C03 的显式动态集合处理。

## 源文件元数据

源文件旁的 `<文件>.meta` 保存源文件本身无法表达的信息：稳定的资产 ID、负责的导入器及版本、导入设置（单位、轴向、预设、来源工具、授权等），以及每个子资源的稳定 ID。格式为纯文本：

```text
haniya-meta 1
id 0123456789abcdef0123456789abcdef
importer gltf 1
set units 0.01
sub mesh/Body 00000000000000000000000000000002
```

- 设置键限于 `[a-z0-9._-]+`。键值中的空白、`%` 和控制字节按百分号转义，空值写作单独的 `%`。
- `encodeMeta` 输出规范文本，设置和子资源分别排序。
- `decodeMeta` 拒绝未知行、重复项、非法或全零 ID、子资源与资产重复使用同一 ID，以及缺少末尾换行，错误中给出行号。
- `reconcile(旧元数据, 导入器, 扫描结果, ID 来源)`：
  - 仍存在的键保留原 ID，新键取新 ID；
  - 消失的键列为 `removed`，不会悄悄复用；
  - 没有旧元数据时签发新的资产 ID；
  - 导入器名称与版本取当前导入器。
- `randomIds()` 用系统随机源生成 ID。测试可以注入确定的序列。写回元数据和按身份重新导入在 C02。

## 依赖读取与反向索引

`collect(根目录, 导入器集, 入口)` 从入口出发遍历全部可达文件，每个文件只扫描一次：
- **入口。** `Entry` 由来源 `from`、位置 `field`、`uri` 和可选的期望种类组成。`from` 为空表示直接从根目录列出一个文件。`from` 不为空时，可以是尚未保存的内存文档的名称，未保存的场景因此与已保存文件得到相同的边。
- **种类不符。** 目标的导入器种类与引用方期望不符时，在引用方位置报告 `value.invalid`，例如“is model, expected image”。
- **长度不足。** 缓冲区短于引用方要求的 byteLength 时报告 `range.invalid`。没有导入器的扩展名报告 `format.unsupported`。
- **错误收集。** 出错不会中断遍历，每个出错的引用位置各报告一次。错误的 `path` 为 `<文件>#<位置>`，按路径排序。目标缺失时边仍然保留，反向索引因此能列出受影响的引用方。
- **元数据。** 遇到 `<文件>.meta` 时读取并解码。导入器与元数据不一致时报告 `schedule.conflict`。`unmapped` 列出没有 ID 的子资源，`stale` 列出元数据中已经消失的子资源，二者都不算错误。

`Graph` 提供以下查询：
- `files()`、`files(种类)`、`metadata()`；
- `references(文件)` 与 `referrers(文件)`，即正向与反向索引；
- `closure(文件)`（传递依赖）与 `dependents(文件)`（传递引用方）。

结果全部排序，与遍历顺序无关。

## 共用同一结果

C01 之前，资产检查、模板复制和打包各自重新推算依赖。现在都从 `Tools/AssetManifest.hpp` 的 `sceneDependencies` 取得同一个 `Graph`：
- **资产检查。** `haniya assets`、`apply`、`check` 和审阅先用 `Graph` 列出并校验输入，再逐类解码。输出新增 `dependencies`，包括文件、引用和元数据。模型的 `buffers` 也取自 `Graph`。错误信息逐条给出 `<文件>#<位置>: <原因>`。
- **模板复制。** `projects::create` 复制 `dependencies.files`、元数据旁注文件、场景本身和回放文件，不复制未引用的文件。元数据与导入器不一致时整体失败，不创建目录。
- **打包。** `assetpack` 复制 `dependencies.files`，不打包元数据。`Tools/Export.py` 的清单升为格式 2，增加 `dependencies` 项，内容是本机读取器给出的引用表，场景改名为 `scene.json`。`verify` 用独立的 Python 读取器重新推算，两者不一致或引用了未列出的来源时拒绝。格式 1 的旧包仍可校验。

`haniya_assets list 根目录 文件...` 与 `haniya_assets referrers 根目录 路径 文件...` 在无窗口、无设备、无第三方库的环境中输出同一结果的 JSON。没有错误时退出码为 0，有错误时为 1，用法错误时为 2。

## 错误码

Base 新增 `input.missing`、`path.outside`、`path.case`、`format.unsupported` 和 `input.corrupt`。已有名称不变。

## 测试

**AssetsTests**（基础构建）。在带空格的临时目录中搭一个小工程，然后验证：
- 路径解析；
- 导入器注册冲突；
- 全部可达文件、正向与反向索引、传递闭包；
- 重复引用同一缓冲区，以及缓冲区位于带空格的子目录；
- 子资源去重；
- 元数据读取与对账；
- 内存入口与文件入口的结果相同。

它还逐项注入以下错误：
- 缺失、大小写不符、越界、种类不符、扩展名不支持；
- 缓冲区过短、URI 越界或为远程地址、百分号转义错误、反斜杠；
- 负的 byteLength、glTF 版本不对、重复成员、JSON 语法错、非法 UTF-8、孤立代理项、嵌套过深；
- GLB 长度不符、BIN 块不足、文件头损坏；
- PNG 和 WAV 签名不对、MTL 缺少贴图文件名、非 v1 场景；
- 元数据与导入器不一致、元数据版本不对；
- 超过读取上限、符号链接。

样例场景全部能正常列出依赖，命令行工具的成功、失败和用法错误三种情况也都覆盖。

**其他测试。**
- **ProjectsTests** 验证模板复制的文件集合正好等于依赖结果加元数据，不复制未引用的模型；元数据不一致时失败，且不留下任何文件。
- **Models.py** 验证 `assetpack` 输出的目录内容与 `dependencies.files` 完全一致。
- **Export.py** 验证清单格式 2 带有依赖表，删除一项、多余字段、来源未列出、格式 1 却带依赖表都会失败，去掉依赖表的格式 1 旧包仍可通过。
- **F03** 的嵌套相对路径、重复引用、缺失、长度错误、越界、带空格目录、损坏归档和旧包不变等用例全部通过。
