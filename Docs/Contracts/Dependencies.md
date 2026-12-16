# F02 依赖边界

在干净目录执行 `cmake -S . -B build-leaf -DHANIYA_BASE_ONLY=ON`、`cmake --build build-leaf --config Release`、`ctest --test-dir build-leaf -C Release --no-tests=error --output-on-failure`。仅构建 Base 与契约测试。测试需要 Python 3.9+，只编库可关闭 BUILD_TESTING。基础目标不获取 Lua、raylib、ImGui 或 JSON。

Base 仅可包含本模块文件和标准头，公开头只能引用公开头。R01 起 `haniya_world` 同样进入基础构建，只允许链接 `haniya_base`，可包含本模块与 Base 的公开头，不得引用 Schema、Authoring 或任何第三方库。R03 的 `haniya_systems` 只允许链接 `haniya_world`，可包含 Systems、World 与 Base 的公开头，World 不得反向包含 Systems。R06 的 `haniya_render` 同样只链接 `haniya_world`，不含第三方库。C01 的 `haniya_assets`（`Engine/Assets/`）属于基础构建，只链接 `haniya_base`，不得链接 World、raylib 或 nlohmann/json，JSON 由模块内私有的严格读取器解析。R08 的 `haniya_framerender`（`Graphics/FrameRenderer.*`）属于完整构建，公开链接 `haniya_render`、私有链接 raylib，公开头只前置声明 raylib 结构，不包含其头文件。R05 的 `haniya_gameapi` 属于完整构建，可链接 World、Render、Lua 与 nlohmann/json，第三方头只能出现在源文件中，公开头不得引用。G01 的 `haniya_platform`（`Engine/Platform/`）只链接 Base 与私有的 SDL3；`haniya_gpu`（`Engine/Gpu/`）可链接 Base、Platform、Vulkan-Headers、私有 SDL3，并编入 volk 与 VMA 源码；`haniya_shaders` 只链接 Base 与私有的 Slang。三者都不得链接 World 或 raylib，公开头不得包含 Vulkan、SDL 或 Slang 头文件，详见 [GPU 设备](Gpu.md)。G03 的 `haniya_renderer`（`Engine/Renderer/`）只链接 `haniya_render`、`haniya_gpu` 与 `haniya_shaders`，不得链接脚本或 raylib，详见 [渲染器](Renderer.md)。G03 的 `haniya_text`（`Engine/Text/`）链接 `haniya_render` 与私有的 FreeType、HarfBuzz，公开头不得包含这两个库的头文件，也不得链接 GPU 层，详见 [文字](Text.md)。测试检查根 CMake 及 `cmake/*.cmake` 中直接声明的链接、源码、公开路径和构建顺序，并注入反例。它不解释任意 CMake 宏，独立配置与实际编译是第二层检查。

| 旧依赖 | 现状与退出任务 |
| --- | --- |
| core → JSON / Lua | 公共头暴露与运行绑定，D02、R05 拆分 |
| graphics → 模型导入 | C01 分离，C08 查播放器闭包 |
| audio → Objectives | R04 移入示例模块 |
| operations → graphics / audio | T01、T02 用注入服务替换 |
| player → assetpack | 仅构建顺序，C08 后取消，不能算作链接依赖 |
