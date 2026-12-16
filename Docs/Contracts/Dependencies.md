# F02 依赖边界

在干净目录执行 `cmake -S . -B build-leaf -DHANIYA_BASE_ONLY=ON`、`cmake --build build-leaf --config Release`、`ctest --test-dir build-leaf -C Release --no-tests=error --output-on-failure`。仅构建 Base 与契约测试。测试需要 Python 3.9+，只编库可关闭 BUILD_TESTING。基础目标不获取 Lua、raylib、ImGui 或 JSON。

Base 仅可包含本模块文件和标准头，公开头只能引用公开头。R01 起 `haniya_world` 同样进入基础构建，只允许链接 `haniya_base`，可包含本模块与 Base 的公开头，不得引用 Schema、Authoring 或任何第三方库。R03 的 `haniya_systems` 只允许链接 `haniya_world`，可包含 Systems、World 与 Base 的公开头，World 不得反向包含 Systems。R06 的 `haniya_render` 同样只链接 `haniya_world`，不含第三方库。C01 的 `haniya_assets`（`Engine/Assets/`）属于基础构建，只链接 `haniya_base`，不得链接 World、raylib 或 nlohmann/json，JSON 由模块内私有的严格读取器解析。R08 的 `haniya_framerender`（`Graphics/FrameRenderer.*`）属于完整构建，公开链接 `haniya_render`、私有链接 raylib，公开头只前置声明 raylib 结构，不包含其头文件。R05 的 `haniya_gameapi` 属于完整构建，可链接 World、Render、Lua 与 nlohmann/json，第三方头只能出现在源文件中，公开头不得引用。G01 的 `haniya_platform`（`Engine/Platform/`）只链接 Base 与私有的 SDL3；`haniya_gpu`（`Engine/Gpu/`）可链接 Base、Platform、Vulkan-Headers、私有 SDL3，并编入 volk 与 VMA 源码；`haniya_shaders` 只链接 Base 与私有的 Slang。三者都不得链接 World 或 raylib，公开头不得包含 Vulkan、SDL 或 Slang 头文件，详见 [GPU 设备](Gpu.md)。G03 的 `haniya_renderer`（`Engine/Renderer/`）只链接 `haniya_render`、`haniya_gpu` 与 `haniya_shaders`，不得链接脚本或 raylib，详见 [渲染器](Renderer.md)。G03 的 `haniya_text`（`Engine/Text/`）链接 `haniya_render` 与私有的 FreeType、HarfBuzz，公开头不得包含这两个库的头文件，也不得链接 GPU 层，详见 [文字](Text.md)。测试检查根 CMake 及 `cmake/*.cmake` 中直接声明的链接、源码、公开路径和构建顺序，并注入反例。它不解释任意 CMake 宏，独立配置与实际编译是第二层检查。

| 旧依赖 | 现状与退出任务 |
| --- | --- |
| core → JSON / Lua | 公共头暴露与运行绑定，D02、R05 拆分 |
| graphics → 模型导入 | D2 模型导入使用 haniya_decode；C08 查播放器闭包 |
| audio → Objectives | R04 移入示例模块 |
| operations → graphics / audio | D4 移除，像素读取由桌面入口注入 |
| player → assetpack | D3 取消构建顺序依赖；game_package 依赖二者 |

## G04-D6 产品选择

工具开关 `HANIYA_BUILD_TOOLS` 默认开启。迁移期 `HANIYA_BUILD_PLAYER` 和 `HANIYA_BUILD_EDITOR` 在新目录默认跟随 `HANIYA_RENDER_OPENGL`。不要在不同组合间共用缓存。`HANIYA_BASE_ONLY` 仍优先返回，不下载依赖。

- 离线工具：关闭两个后端，构建 `haniya` 和 `assetpack`，安装 `--component Tools`。`describe` 的 `display.graphicsAvailable` 为假。无窗口命令、混音、回放、提案和工程检查共用一套实现，像素和编辑器请求返回错误。
- 独立兼容 Player：关 Vulkan、工具、编辑器和测试，开 GL 和 Player，构建 `player`。`--component Player` 只有程序和许可，不能称作可玩包。需要完整游戏时启用工具，构建 `game_package` 再安装 `--component Game`。
- 独立兼容编辑器：关 Vulkan、工具、Player 和测试，开 GL 和编辑器，构建 `HaniyaEngineDesktop`，安装 `--component Editor`。桌面 `haniya` 自带命令入口，不生成打包器。
- SDL3 / glad 兼容候选：`cmake -S . -B build-gl33 -DHANIYA_RENDER_VULKAN=OFF -DHANIYA_RENDER_OPENGL=ON -DHANIYA_BUILD_GL_COMPAT=ON -DHANIYA_BUILD_PLAYER=OFF -DHANIYA_BUILD_EDITOR=OFF -DHANIYA_BUILD_RENDER_TRIAL=OFF -DHANIYA_GRAPHICS_TESTS=ON`。构建 `player_gl`，安装 `--component GlPlayer`，用 `player_gl --capabilities` 查看边界。该组合不获取 raylib、GLFW 或 Vulkan。使用桌面 GL 3.3、最多 4 灯，无自定义 Slang、PBR、阴影或法线贴图；不支持的要求显式报错。
- Vulkan 候选：`cmake -S . -B build-candidate -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=ON -DHANIYA_BUILD_TOOLS=ON -DHANIYA_BUILD_PLAYER=ON -DHANIYA_BUILD_EDITOR=ON -DHANIYA_GRAPHICS_TESTS=ON`。完整构建后测试 `ctest --test-dir build-candidate -C Release --output-on-failure`。独立安装游戏 `cmake --install build-candidate --config Release --component Game --prefix build-candidate/game`，复核 `python Tests/NoOpenGL.py build-candidate build-candidate/game`。不构建编辑器时仍可以 `haniya observe` 和 `pick` 使用无窗口 Vulkan。Player 的着色器由 `BakeShaders` 在构建机生成，运行时不需要开发编译器。
- 基准：`HANIYA_BUILD_RENDER_TRIAL` 默认跟随 `BUILD_TESTING`。任一后端启用时可单独构建 `RenderTrial`。选择未编入的后端会报错，绝不回退。

Vulkan 开发工具支持 `haniya module Samples/Games/Street request.json`，请求如 `{"seed":2024,"ops":[{"op":"step","count":60},{"op":"query","mesh":"signal"}]}`。`query` 也接受像素 `x`、`y`；`reload` 指定 `name` 和可选 `code`，省略源码则重读文件。失败保留上次成功编译的版本，返回错误文件、行号、画面变化数及 ID、深度对照。`Tests/ModuleCommand.py` 覆盖热替换、恢复、来源和 Transit 查询。Slang 动态库随开发工具安装，不随 Player 安装。

## G04-D1 构建快照

每组使用新目录，`BUILD_TESTING=ON`。基础组用 `HANIYA_BASE_ONLY=ON`，其余组分别将 `HANIYA_RENDER_VULKAN`、`HANIYA_RENDER_OPENGL` 设为 ON/ON、ON/OFF、OFF/ON、OFF/OFF。桌面覆盖需额外打开 `HANIYA_GRAPHICS_TESTS`。示例：

```powershell
cmake -S . -B build-gd1-vk -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_GRAPHICS_TESTS=ON
python Tests/Contracts/BuildInventory.py build-gd1-vk Release
cmake --build build-gd1-vk --config Release --parallel 4
ctest --test-dir build-gd1-vk -C Release --output-on-failure --output-junit results.xml
```

配置结束时 `targets.tsv` 记录项目目标的源码、直接链接、导出接口、公开包含路径和显式构建顺序。`BuildInventory` 生成 `inventory.json`，列出项目内链接闭包（第三方目标为终点）、受检查模块的公开头、顶层安装组件、可用测试、缺失应用和 25 项迁移映射。`migration` 以原名为键，`registeredAs` 为空表示未注册；按名称与同目录 `results.xml` 对照执行结果，跳过不算通过。CI 按平台和后端归档。组件存在不代表有对应应用，例如 Vulkan 的 Editor 组件可能只有字体和许可。

`Dependencies` 检查源码与公开头边界。`BuildInventory` 对离线入口只放行明确列出的旧链接边；删除旧边时同步删除例外。新增错误链接、遗漏必需目标、私有头泄漏及 GL 符号都有负例。关 GL 时 `NoOpenGL` 检查目标、源码、静态映射（Windows MSVC、Linux）、PE/ELF 导入和下载目录；仅工具配置另禁 UI 与设备，Vulkan 配置允许 ImGui 核心。解包后可执行 `python Tests/NoOpenGL.py build-gd1-vk <解包目录>`；没有候选包时不作发行结论。
