# M3-A 构建图与磁盘缓存

`Engine/Cook/`（`haniya_cook`）把一个工程里能在运行前做完的工作变成一张构建图，结果放进磁盘缓存，没有变化的部分不再计算。它是开发工具，建在 `haniya_runtime` 之上；`player` 不链接它（`BuildInventory` 检查），也没有任何引擎模块依赖它（`Dependencies` 检查）。

## 命令

```powershell
haniya build <工程> [--cache <目录>] [--cache-size <MiB>] [--jobs <线程数>] [--quality <名字>] [--show all|changed|<类型>|<节点>] [--last]
```

不需要窗口，也不需要显卡。输出 JSON：`count` 是各状态的节点数，`kinds` 按类型统计，`error` 是第一个错误，`nodes` 默认只列出没有直接复用的节点。`--show all` 列出全部，`--show content` 只列一类，`--show content:tower` 只看一个。`--last` 不构建，读取上次构建的报告。失败时退出码为 2，与失败无关的节点照常完成。`Ctrl+C` 取消，已经完成的结果保留。

每个节点给出：`id`、`kind`、`tool` 与 `version`、`place`（工程里声明它的 TypeScript 或文件）、`state`（`reused`、`built`、`failed`、`blocked`、`cancelled`）、`key`、`product`（产物字节的 SHA-256）、`bytes`、`milliseconds`、`inputs`（构建键由哪些名字和值组成）、`reason`（没有复用的具体原因，如 `param height changed from 1 to 4`、`file Shaders/lib/tint.slang changed`）、`note`（导入时放弃了什么）、`error`。

## 节点

| `kind` | 内容 | 键里有什么（除工具、版本、平台、`quality`、种子外） |
| --- | --- | --- |
| `module` | 用 acorn 读出一个转译后模块的顶层语句、名字与调用 | 文件 |
| `script` | 在 QuickJS 中执行全部模块，得到内容节点、组件、事件与系统的声明 | 全部模块与 source map、入口、原生扩展的二进制、字体、生成器读到的文件 |
| `generator` | 一个 `defineAsset(key, 函数)` 的静态生成器，随 `script` 执行 | 见下节 |
| `content` | 一个内容算子 | 规范化后的全部参数、输入产物；扩展算子再加扩展的二进制 |
| `import` | `asset.*` 与 `sounds` 的导入 | 参数、文件及其引用的文件、扩展的二进制 |
| `shader` | `Shaders/` 顶层的一个 `.slang` | 源码、`.shader.json`、`#include` 与 `import` 到的文件、Slang 版本、渲染器源码摘要 |
| `bake` | 留给后续任务的入口：`Hosting::bakes` 里的函数可加入以其他产物为输入的节点。本任务不含具体烘焙 | 由节点给出 |

只有 `static` 内容进入构建；`load` 与 `dynamic` 在运行时求值。规则与运行时的内容图共用 `content::prepare` / `readFiles` / `evaluate`，没有第二套实现。

**生成器的键。** 键由通向它的顶层调用的文本、该调用用到的全部顶层声明（跨模块，逐条取文本摘要）、这些声明里变量当时的值、种子、资产键与声明的文件组成。改动没有被它用到的代码不影响它。以下情况无法判断结果是否相同，生成器每次都执行，`reason` 写明是哪个变量：值里有类实例（如模块顶层的 `SeededRng`）或加载时产生的闭包；生成器改动了模块变量；使用 `globalThis`、`eval`、`Function`；没有名字的 `export default`。执行得到相同内容时，后面的 `content` 节点仍会命中。

**查找过但不存在的文件**以 `absent` 记入键，之后出现同名文件会重算。一个节点读哪些文件必须由它的参数、输入和先读到的文件决定；写新节点时，文件路径要作为参数。

**引擎自身的改动**通过 `engineDigest`（相关源码、`cmake/*.cmake`、编译器与配置的摘要）进入键，旧引擎留下的结果不会被新引擎误用。

## 缓存

- 位置依次取 `--cache`、`project.haniya` 的 `build.cache`（绝对路径或相对工程根）、环境变量 `HANIYA_CACHE`、当前用户的共享目录（Windows `%LOCALAPPDATA%\HaniyaEngine\Cache`，Linux `$XDG_CACHE_HOME/haniya` 或 `~/.cache/haniya`）。目录里自带内容为 `*` 的 `.gitignore`。
- 大小上限依次取 `--cache-size`、`build.cacheMiB`、默认 32768 MiB。构建结束后从最久没用的开始删，本次用到的绝不删除；另有进程打开着同一缓存时本次不回收，报告里 `inUseElsewhere` 为真。上限小于本次用量时以用量为准。
- 布局：`v1/products/`（按内容的 SHA-256 命名）、`v1/results/`（按构建键）、`v1/inputs/`（某个配方读过哪些文件）、`v1/last/`（各工程上次的报告）。前三类写入后不再改动。
- 先写临时文件再改名，产物在前、索引在后，进程随时被杀也不会留下看似有效的坏结果。每次读取都核对 SHA-256，损坏的文件删除后重算。
- 多个进程可以同时构建同一工程；读写持共享锁，回收持独占锁。网络盘上的文件锁未测。
- 键里没有绝对路径。同一工程放在别的目录，键和产物都相同；线程数不影响产物。不同平台的键不同。

## 着色器的包含文件

`gpu::ShaderCompiler::setFiles` 接管 Slang 的全部文件读取。工程着色器可以 `#include "lib/noise.slang"`，路径相对于所在文件，最外层是着色器目录；此前没有入口时它会从进程当前目录查找。包含文件里的错误报在包含文件的行列上。`haniya preview` 在包含文件改动时重编全部工程着色器。

## 已知边界

- `ctx.compileShader` 在运行中提交的 Slang 构建时看不到，随 `M3-D` 的变体预编译处理。
- 着色器产物的字节布局（`renderer::compileToBytes`）目前只用于缓存，发行包读取它属于 `M3-D`。
- 关闭 Vulkan 的工具不含 `haniya build`：它没有字体与 Slang。构建库本身不需要两者，`CookProjectTests <工程> <缓存目录> [线程数] [显示]` 可在任何平台构建不使用文字的工程。
- 模块顶层读取 `Date.now()`、`Math.random()`、`performance.now()` 的工程，`script` 节点每次都执行，`reason` 写明位置。

## 耗时

本机（Windows，RTX 4070 SUPER 主机，全部线程）`haniya build` 的毫秒数，三次的中位数：

| 工程 | 节点 | 首次 | 改一个生成参数 | 无改动 |
| --- | ---: | ---: | ---: | ---: |
| Starter | 16 | 126 | 107（重算 4 个） | 21（重算 0 个） |
| StylizedBay（含 8 个着色器） | 142 | 2060 | 871（重算 4 个） | 444（重算 0 个） |

重算的 4 个是改动的模块、脚本声明、那一个生成器及其内容。无改动时的耗时是核对全部输入文件与产物的 SHA-256。

## 测试

`CookTests`：SHA-256、内容编码、复用、失败、损坏、取消、多线程、回收、6 个进程同时构建并随机杀死。`CookProjectTests`：改单个参数、改被引用的函数、改声明的文件、恢复原样、换目录与线程数、不可缓存的生成器、错误位置、烘焙入口。`Tests/V2Build.py`：包含文件、报告、StylizedBay 单线程与 16 线程逐字节一致。
