# 构建图、磁盘缓存与发行输出（M3-A、M3-B、M3-M）

`Engine/Cook/`（`haniya_cook`）把一个工程里能在运行前做完的工作变成一张构建图，结果放进磁盘缓存，没有变化的部分不再计算。它是开发工具，建在 `haniya_runtime` 之上；`player` 不链接它（`BuildInventory` 检查），也没有任何引擎模块依赖它（`Dependencies` 检查）。

## 命令

```powershell
haniya build <工程> [--cache <目录>] [--cache-size <MiB>] [--jobs <线程数>] [--quality <名字>] [--show all|changed|<类型>|<节点>] [--last] [--out <目录> [--map <文件>] [--scripts auto|compiled|interpreted]]
haniya trace <发行来源表> <dist/main.js:行:列 | 资产[/部件] | 对象 id[/成员]>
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
| `content`（`levels:<键>`） | 要绘制的静态模型的粗级别与分簇，只在有网格需要时产生内容；`optimize.levels: false` 时没有 | 模型的产物 |
| `strip` | 从脚本中取出静态内容，见“发行输出”；只在给出 `--out` 时出现 | 与 `script` 相同，外加 `script` 的产物 |
| `scripts` | 把剥离后的脚本编译成机器码：每个 C 文件一个节点 `scripts/<编号>`，最后由 `scripts` 链接 | C 源码、它包含的头文件、编译命令；链接节点是链接命令与各目标文件 |
| `shader` | `Shaders/` 顶层的一个 `.slang` | 源码、`.shader.json`、`#include` 与 `import` 到的文件、Slang 版本、渲染器源码摘要 |
| `bake` | 留给后续任务的入口：`Hosting::bakes` 里的函数可加入以其他产物为输入的节点。本任务不含具体烘焙 | 由节点给出 |

`defineScene` 的地图与 `defineMaterial` 的材质也是 `static` 内容，人工改动在加载时叠加，见 [Editing.md](Editing.md)。

只有 `static` 内容进入构建，场景文件引用的模型与图片也在内；`load` 与 `dynamic` 在运行时求值。规则与运行时的内容图共用 `content::prepare` / `readFiles` / `evaluate`，没有第二套实现。

**生成器的键。** 键由通向它的顶层调用的文本、该调用用到的全部顶层声明（跨模块，逐条取文本摘要）、这些声明里变量当时的值、种子、资产键与声明的文件组成。改动没有被它用到的代码不影响它。以下情况无法判断结果是否相同，生成器每次都执行，`reason` 写明是哪个变量：值里有类实例（如模块顶层的 `SeededRng`）或加载时产生的闭包；生成器改动了模块变量；使用 `globalThis`、`eval`、`Function`；用到的函数或类在声明后被加了属性或改了成员；没有名字的 `export default`。执行得到相同内容时，后面的 `content` 节点仍会命中。

**所有模块共用的对象**（全局对象、内建对象与原型、`@haniya/engine` 的导出）在第一个模块执行前全部记下，每个生成器执行前后逐项比较，与代码用什么写法修改无关。改成的值是普通数据时计入键；是函数、访问器或类实例时，此后的生成器每次都执行。生成器自己修改它们时也每次执行。`reason` 写明是哪一项，例如 `Math.extra`。没有修改时缓存照常复用。

地图的产物记有源码位置，所以它的键还包括上述声明在 TypeScript 中的位置；同一文件里其他地方的改动只要不移动这些行，就不会重做地图。

**预览复用同一套规则**（`M3-N`）：`cook::reuseGenerators` 让正在运行的游戏在重载时从同一缓存取静态生成器的结果，构建与预览互相受益；测试是 `Tests/Contracts/ReuseTests.cpp`。

**查找过但不存在的文件**以 `absent` 记入键，之后出现同名文件会重算。一个节点读哪些文件必须由它的参数、输入和先读到的文件决定；写新节点时，文件路径要作为参数。

**引擎自身的改动**通过 `engineDigest`（相关源码、`cmake/*.cmake`、编译器与配置的摘要）进入键，旧引擎留下的结果不会被新引擎误用。

## 静态内容不能依赖什么

`static` 内容只在构建时算一次，所以构建会拒绝依赖每次运行都不同的东西，错误码 `access.undeclared`，位置是读取处的行列（有 source map 时是 TypeScript 的行列）：

| 读取 | 在生成器函数里 | 在模块顶层，结果被静态资产用到 |
| --- | --- | --- |
| `Date.now()`、`new Date()`、`Date()`、`performance.now()`、`Math.random()` | 拒绝 | 拒绝，可以隔着其他变量和函数 |
| 没写进 `files` 的文件、`g.tick`、`g.sessionSeed` | 拒绝 | 顶层没有这些接口 |

模块顶层为游戏自己读取时间或随机数不受影响，`load` 与 `dynamic` 也不受影响。判断依据是语句引用了哪些名字，所以同一条语句里无关的读取也会被当作依赖，分成两条语句即可。

## 发行输出

`haniya build --out <目录>` 写出玩家运行的工程：

- `project.haniya`：去掉只有开发用的字段（`source`、`build` 等），只留起始场景和它用到的资产，`built` 段记录静态产物的摘要与各模块剥离前后的摘要。
- `dist/`：剥离后的脚本，没有 source map 和测试。
- `built/content.bin`：全部静态产物。内容与模块的摘要在加载时核对，损坏时明确报错。
- `built/scripts.dll`（Linux 为 `.so`）：脚本的机器码，`built.scripts` 记录它的摘要与平台。见下文“脚本编译”。
- `load` 内容和扩展实际读到的文件、`sounds`、`fonts`、原生扩展、`Shaders/`，以及 `build.include` 列出的文件或目录（代码在运行中才会用到、构建看不出来的文件写在这里）。

写完后按游戏的方式加载一次，通过才替换旧目录与旧来源表；任何失败之后，两者都保持原样。旧目录中有文件被其他程序占用时，报错写明原因，关闭后重新构建即可。构建过程中旁边会短暂出现 `<目录>.haniya-*`，替换途中被杀死时，下一次构建先恢复旧目录。目录结尾有没有斜杠结果相同；`--map` 不能指向发行目录之内。目标目录非空且不是以前的发行输出时拒绝写入。没有改动时全部复用，结果逐字节相同。报告的 `released.onLoad` 是这次加载中各生命周期的生成器执行次数与求值次数。`haniya v2 <目录>` 可直接运行它。

**脚本编译**（[D-011](../Decisions/D-011-CompiledScripts.md)）。`--out` 默认用本机的 C 编译器把脚本编译成机器码，结果与解释执行相同，写法没有限制。

- 编译器依次查找环境变量 `HANIYA_CC`（`clang`、`gcc` 或兼容的命令）、Visual Studio 的 C++ 工具（仅 Windows）、`clang`、`gcc`（Linux 另有 `cc`）。
- `--scripts auto`（默认）找不到编译器时照常输出，脚本解释执行，并写进 `released.notes`；`compiled` 改为报错；`interpreted` 不编译，适合只想快速看发行效果时使用。
- 报告的 `released.scripts`：编译器、编译的函数数、字节数，以及仍然解释执行的函数和原因（生成器与异步函数）。不编译时为 `"interpreted"`。
- 加载时核对摘要，不符就报错。发行版中的某个 `.js` 被改过时，那个模块解释执行，日志写明。放到其他平台时整体解释执行并提示。
- 运行中 `haniya v2` 的 `describe` 给出 `compiled`：`functions` 是有机器码的函数数，`returns` 是把少见情况交回解释器的次数，`stopped` 是因脚本改写内置函数（如 `Math.sin`）而改为解释执行的函数数。`stopped` 大于 0 时 `haniya profile` 的结论会指出。改写 `Math.random` 没有影响。

**剥离怎样进行。** 构建执行模块时，记下每个产生静态内容的调用返回了什么、改动了哪些变量，然后：

1. 用记下的结果替换调用，优先选最外层的那个；它若改动了游戏还要用的变量，就换成里面更小的调用。
2. 删除不再被任何保留语句用到的声明、导入和模块。组件、系统、事件、`load` 与 `dynamic` 内容、日志以及其他有作用的语句保留。
3. 重新执行剩下的脚本，核对它声明的组件、系统和非静态内容与原来一致、模块变量的值与原来一致，并确认没有静态生成器。不一致时构建失败，不会输出。

保留的代码行列不变，错误位置和拾取结果因此与原工程对应；替换用的函数加在文件末尾。模块的执行顺序不变。

**必须改写的情况**，构建会报错并写明变量或原因：静态生成器改动了游戏也用的变量；产生静态内容的调用改动了游戏也用的变量，且没有更小的调用可换。把它们放进一个返回普通值的函数，或改用 `lifetime: "load"`。

**静态生成器修改共用对象**时，发行版里不会有这次修改：剩下的脚本可能用到它就报错，给出资产的 TS 行列和对象名；没有提到它就写进 `released.notes`。把修改移到模块顶层即可，顶层的修改会保留在发行版中，开发与发行结果相同。**无法比较的变量**（闭包里的变量、`#` 私有字段）只能提示：静态生成器用到、游戏也用到时写进 `released.notes`。加载时读取过时间或随机数的工程，每次执行的值本来就不同，第 3 步只核对声明，不比较数值。

**发行包里的脚本热重载**仍然可用，静态内容继续来自 `built/content.bin`。开发时录制的回放可以在发行输出中播放，反过来也可以。

**来源表**写在发行目录旁边（默认 `<目录>.map.json`，`--map` 可改），只给开发者，不进发行包。`haniya trace` 用它查询：

- 脚本位置（`haniya v2` 的 `query` 给出的 `origin.location`、报错位置）→ TypeScript 行列。
- 网格名或资产名（`query` 给出的 `mesh`）→ 声明它的 TypeScript 行列、生成器函数的位置、算子与参数、`memberRef`。
- 场景对象（`origin.object`，可加 `/成员`）→ 场景文件、对象名和它显示的资产。

静态生成器内部各个 `gen.*` 都归到 `defineAsset` 所在的行，不细分到函数里的每一行。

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
- 发行输出带着着色器源码，只有含 Slang 的 `haniya` 能运行；`Tools/PackV2.py` 遇到工程自己的着色器会报错并指向 `M3-D`。
- 只输出起始场景，切换场景属于 `M4-J`。
- 着色器产物的字节布局（`renderer::compileToBytes`）目前只用于缓存，发行包读取它属于 `M3-D`。
- 关闭 Vulkan 的工具不含 `haniya build`：它没有字体与 Slang。构建库本身不需要两者，`CookProjectTests <工程> <缓存目录> [线程数] [显示]` 可在任何平台构建不使用文字的工程。
- 模块顶层读取 `Date.now()`、`Math.random()`、`performance.now()` 的工程，`script` 节点每次都执行，`reason` 写明位置。

## 耗时

本机（Windows，RTX 4070 SUPER 主机，全部线程）`haniya build` 的毫秒数，三次的中位数：

| 工程 | 节点 | 首次 | 改一个生成参数 | 无改动 |
| --- | ---: | ---: | ---: | ---: |
| Starter | 16 | 140 | 112（重算 4 个） | 22（重算 0 个） |
| StylizedBay（含 8 个着色器） | 142 | 1968 | 652（重算 4 个） | 212（重算 0 个） |

带 `--out` 时，首次 Starter 448、StylizedBay 4234，无改动时 119 与 683；多出的时间用于剥离与核对脚本、写出文件，并按游戏的方式加载一次。以上不含脚本编译：StylizedBay 首次另需 23–30 秒，改一个模块只重编对应的文件，无改动时不编译。

重算的 4 个是改动的模块、脚本声明、那一个生成器及其内容。无改动时的耗时是核对全部输入文件与产物的 SHA-256。

## 测试

`CookTests`：SHA-256、内容编码、复用、失败、损坏、取消、多线程、回收、6 个进程同时构建并随机杀死。`ReleaseTests`：剥离、混合写法、每类禁止读取的行列、来源查询、只有场景与混用工程、修改共用对象、目录保护与失败后保留旧版、`build.include`。`Tests/V2Release.py`：场景、混用、Starter 与 StylizedBay 在每块显卡上比较剥离前后的截图与拾取，互相播放回放，查询来源并打包。`CookProjectTests`：改单个参数、改被引用的函数、改声明的文件、恢复原样、换目录与线程数、不可缓存的生成器、错误位置、烘焙入口。`Tests/V2Build.py`：包含文件、报告、StylizedBay 单线程与 16 线程逐字节一致。
