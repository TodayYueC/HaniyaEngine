# 开发包、脚本转译、打包与校验（`M3-E`）

代码：`Engine/Cook/` 的 `TypeScript`、`Packages`、`Package`、`PackageCheck`、`Zip`、`Process`；命令在 `Apps/V2Scripts.cpp` 与 `Apps/V2Build.cpp`；开发包的内容由 `cmake/Kit.cmake` 决定。它们都是开发工具，`player` 不链接。

## 1. 免编译开发包

```powershell
cmake --install build-vk --config Release --component Kit --prefix <目录>
```

得到的文件夹可以放在任何位置，里面有 `haniya`、玩家程序（`players/`）、类型检查与转译程序（`typescript/`）、格式库、字体、文档、不带 `dist/` 的样例、C++ 扩展的头文件，以及全部许可证。使用它不需要编译器、Python、Node.js 或网络。CI 的 Windows 与 Linux Vulkan 构建把它作为产物上传。

- 说明写在 `README.md`（来源 `Docs/Kit.md`），给 AI 的入口是直接运行 `haniya`。
- `haniya new [--template 3d|2d]` 写出能运行的工程，含测试、供编辑器使用的 `tsconfig.json`，以及告诉 AI 怎样工作的 `AGENTS.md`。模板在 `Apps/Guide/New`，编入程序。

## 2. 脚本转译：`haniya scripts [--check] <工程>`

`tsc`（TypeScript 7.1.2 的原生程序）检查类型，`esbuild` 写出 `dist/*.js` 与源码映射，两者同时进行。类型不对或语法有误时不写 `dist/`，报错每行一处，格式为 `src/main.ts:12:5: TS2322: …`。没有来源的旧模块会被删除。

- `.haniya/engine.d.ts` 是引擎与本工程扩展的全部声明；同一目录还保存类型检查的中间结果，使下一次更快。新建的工程已让 Git 忽略它。
- 源码映射中的 `x_haniya_source` 记录模块由什么得到（源码与 npm 安装清单的 SHA-256，忽略换行差异）。**其他命令据此判断 `dist/` 是否过期**：
  - `v2`、`profile`、`serve`、`edit`：过期或缺失时先转译，不等类型检查；`test`、`build`、`pack`：总是转译并检查类型。做过的事写在结果的 `typescript` 中。
  - `dist/` 没有这些映射时（从仓库取得，或由别的工具生成），只比较内容：与 `src/` 不一致时不改动它，在 `typescript.outOfDate` 中说明；一致时，`test`、`build` 与 `pack` 补上映射。
- `--check` 不写文件，`dist/` 与 `src/` 不一致时失败，供持续集成使用。
- 导入 npm 包的规则见 [Script.md](Script.md) 第 13 节。

耗时（本机）：新工程首次约 0.45 秒，没有改动时约 0.17 秒；`StylizedBay` 的类型检查从 3.1 秒（TypeScript 5.8）降到 1.1 秒。

## 3. 打包：`haniya pack --out <目录> <工程>`

依次执行：转译与类型检查 → 按 [Cook.md](Cook.md) 输出发行内容 → 加入玩家程序 → 收集许可证 → 写出 ZIP → 把 ZIP 解压到空目录检查并试运行 → 替换旧的发行目录、ZIP 与来源表。

- **任何一步失败，旧的目录、ZIP 与来源表都保持原样**；替换途中被杀死时，下一次先恢复。同名的 ZIP 不是以前的包时拒绝覆盖。
- 程序以游戏名命名（去掉文件名不允许的字符）。`build.shaderCompiler` 的工程使用带着色器编译器的玩家程序。
- **许可证**：引擎、格式库、npm 包的自动带上；工程 `licenses/` 中的文件原样带上。C++ 扩展没有对应的 `licenses/<扩展名>.txt` 时提示。
- 脚本或场景中有中日韩文字时自动带上 8.3 MB 的 Noto Sans SC，用 `--cjk-font always|never` 改变。文字只来自网络或文件时，构建看不出来，请用 `always`。
- 包内 `manifest.json` 列出每个文件的大小与 SHA-256。同样的内容得到逐字节相同的 ZIP；在 Linux 上解压后程序可直接运行。
- `<目录>.map.json` 是离线调试映射，只留给开发者，用 `haniya trace` 查询。
- `--no-run` 跳过试运行，用于没有显卡的机器。

## 4. 独立校验：`haniya verify <游戏.zip>`

只看 ZIP，不需要工程。以下情况拒绝并写明文件：

- 不是 ZIP、数据损坏、文件名指向目录之外、大小写不同的重名；
- 文件与清单的摘要不符，多出或缺少文件；
- 缺少游戏需要的内容、脚本、声音、字体、扩展或格式库；
- 缺少任何一份必需的许可证；
- 含有源码、映射、调试库、`node_modules` 或开发工具；
- 任何文件含有本机的用户目录（打包时还检查工程目录）。C++ 扩展中的这类路径通常来自调试信息，只提示。

然后在解压目录中运行游戏：程序搜索路径只留系统目录，存档写到临时目录，不出声。先画出第一帧，再运行 60 步（Linux 上没有显示器时画到屏幕之外，仍需要 Vulkan 驱动）；静态生成器或静态内容被重新计算时拒绝。

## 5. 测试

- `TypeScriptTests`：错误位置、不写半成品、清理旧模块、过期判断、停止、700 个文件、扩展的声明，以及 `StylizedBay` 的 `dist/`。
- `PackageTests`：ZIP 的往返、损坏与危险文件名，每一类拒绝与提示。
- `Tests/Kit.py`：把开发包安装到仓库外含空格与中文的目录，去掉搜索路径中的一切工具，完成两种模板的新建、测试、截图与打包；移走开发包后运行游戏；失败的打包不影响旧包。
- `Tests/V2Release.py`、`V2Starter.py`、`V2Models.py`、`V2Formats.py`、`V2Shaders.py`：各类工程打包并试运行。
