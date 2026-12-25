# HaniyaEngine

Make 2D and 3D games in TypeScript and Slang, run by native code. This folder is all you need: no compiler, Python or Node.js. Put it anywhere, and add it to `PATH` or call `haniya` by its path.

```text
haniya new MyGame                      a small 3D game that runs; --template 2d for a 2D one
haniya test MyGame                     runs its tests
haniya preview MyGame                  a window that follows every saved file
haniya pack --out Out/MyGame MyGame    the folder and the ZIP file that players get
```

**If you are an AI:** run `haniya` first. It lists every command, how a project is laid out, and where the examples are, as JSON. `haniya describe <command>` explains one with examples, `haniya describe shaders` is about Slang, and `haniya dts <project> --find <text>` shows declarations. A new project has an `AGENTS.md` with the way of working. What you see in a picture counts, not what the code says: `haniya v2` takes pictures without a window.

| Folder | What is in it |
| --- | --- |
| `Docs/GameDevelopment.md` | The guide to making games, in Chinese; `Docs/Contracts` has the details |
| `Samples/Basics` | One small game for each subject: saved games, multiplayer, endless maps, live music, looks |
| `Samples/Games` | `StylizedBay`, a 3D game from title to ending, and `Starter`, a 2D game with a C++ extension |
| `packages` | Optional parts for games, such as physics; `haniya describe packages` lists them |
| `Engine/Extensions/include` | Headers for C++ extensions, which are optional and the only thing that takes a compiler |
| `players` | What `haniya pack` adds to a game |
| `licenses` | Licenses of what is in this folder |

A C compiler makes the scripts of a finished game several times faster (Visual Studio with C++, clang or gcc). `haniya pack` uses one when there is one, and says so when there is none; the results of the game are the same.

---

# 中文说明

用 TypeScript 与 Slang 制作 2D / 3D 游戏，由原生代码运行。只需要这个文件夹，不需要编译器、Python 或 Node.js。放在任意位置，加入 `PATH` 或用完整路径运行 `haniya`。

- 新建：`haniya new MyGame`（3D），`haniya new --template 2d MyGame`（2D）。
- 测试：`haniya test MyGame`。
- 边改边看：`haniya preview MyGame`。
- 打包给玩家：`haniya pack --out Out/MyGame MyGame`，得到文件夹和 ZIP，并自动检查、试运行一次。
- 全部命令、工程结构和示例位置：直接运行 `haniya`。
- 开发指南：[Docs/GameDevelopment.md](Docs/GameDevelopment.md)。

电脑上装有 C 编译器时，打包会把脚本编译成机器码，密集计算快数倍；没有时照常打包，结果相同。
