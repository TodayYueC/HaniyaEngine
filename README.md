# HaniyaEngine

**English** · [简体中文](README.zh-CN.md)

**A game engine where AI does the building.** Native C++20 and Vulkan, 2D and 3D, [MIT licensed](LICENSE).

HaniyaEngine is designed for AI agents to take a game from request to release: understand the project, write the code, run the game, look at the result, find what is wrong, fix it, prove the fix and package the build. People decide what to make, direct the work and step in wherever they want to.

> **Status: 0.1 developer preview.** The agent loop below already runs on a small complete game. The engine is not ready for commercial projects yet. See [where it stands](#where-it-stands).

## Why AI-native

Most engines were designed around a person sitting at an editor. An agent working in one has to deal with binary assets, settings hidden in panels, and a screenshot as its only evidence of what happened. It can write code, but it cannot tell which code produced the wrong pixel, so it guesses.

Adding a chat window or a command wrapper does not fix that. The engine itself has to be readable, controllable and checkable by an agent, in every system. That requirement drives the design of HaniyaEngine:

- **The agent can do the whole job.** Core development must work without opening an editor. The editor is for people who want to see, adjust and approve.
- **Everything on screen can be explained.** A pixel leads to an object, its mesh and material, and the line of code that created it.
- **Results are checked, not assumed.** Fixed-step simulation, scripted input and recorded replays let an agent test what it changed.
- **Mistakes are cheap.** Errors name a file and line. A failed hot reload leaves the running game as it was.
- **The engine supplies abilities, not content.** Agents define their own components, systems, geometry, shaders and rules. A new kind of game should not require changes to the engine source.
- **Context is a cost.** One scripting language, one generated type file and structured, batched output keep token use and round trips low.
- **No vendor lock-in.** The interface is a command line that reads and writes JSON. Any agent that can run a command can use it.

## The agent loop

These steps work today, most of them through `haniya v2`, with no window or editor:

| Step | What the agent uses |
| --- | --- |
| Understand | `haniya` alone prints every command, the layout of a project and the first steps. `describe` lists modules, components, systems and generators as JSON. `dts` returns the exact TypeScript API, or only what mentions a word. |
| Create | TypeScript for gameplay and content, Slang for shaders, C++20 extensions for heavy work |
| Run | `step` advances fixed ticks. `input` supplies keys, mouse and text. |
| See | `capture` renders a frame to PNG. `audio` reports the sounds that were triggered. |
| Trace | `query` maps a pixel to its entity, mesh, material, depth and source location |
| Fix | `reload` and `shader` swap code in the running game, or return a diagnostic and keep the old version |
| Verify | `recordStart`, `recordFinish` and `replay` re-run a session and report the first tick that differs. `haniya test` plays the tests of a game and names the step, object and values of a failure. |
| Speed up | `haniya profile` splits the time of a frame into systems, script parts, draw stages and GPU passes, and names the slowest |
| Ship | `haniya pack` makes a standalone folder and ZIP file, checks them and plays the game in an empty folder |

For example, an agent asks about one pixel of the sample game and gets this back (trimmed):

```json
{
  "op": "query",
  "pixel": [787, 360],
  "depth": 0.41402336955070496,
  "hit": {
    "mesh": "player_body",
    "material": "player_mat",
    "origin": {
      "member": "player",
      "system": "starter.bootstrap",
      "location": "src/main.ts:94:24"
    }
  }
}
```

That location is the `ctx.spawn` call that created the player. It names the TypeScript source through the source maps that `haniya scripts` writes next to the scripts. Packages leave the maps out, so there it names the JavaScript, such as `dist/main.js:117:24`.

## What supports it

An agent that leads development needs real creative range, and its output has to hold up as a real game. The rest of the engine exists for that.

- **Create freely in code.** Gameplay, worlds, geometry, textures, UI and rendering are all programmable, with the directness that makes Three.js so productive for AI. Rendering is one part of this: short shader hooks change the look of a scene while keeping shadows, culling and picking, and custom passes and compute are available when hooks are not enough.
- **Code is the modelling tool.** Models and maps that an agent builds in code are meant to become real models and real maps when the project is built. They can be selected, dragged and exported like an imported `.glb`, keep manual edits when the code runs again, and load directly for players. Models already work this way. Whole maps are the current focus (M3).
- **Optimize at build time.** Static geometry, textures, sky lighting and shaders are produced during the build, so players do not pay for the generation step. Geometry and textures generated on the CPU are done. The rest follows in M3.
- **The engine only fills the gaps.** It provides what an agent cannot write or cannot make fast enough, such as rendering, physics, network transport and background threads. Save systems, multiplayer logic, UI and gameplay are written by the agent.
- **Run natively.** C++20 and Vulkan 1.3 handle whatever must stay live: cameras, lighting, animation and gameplay. TypeScript runs directly during development and is compiled to machine code for release.

```text
┌───────────────────────────────────────────────────────────────┐
│ 4. Game project     gameplay, UI, levels, generators, shaders │
├───────────────────────────────────────────────────────────────┤
│ 3. Packages         physics, animation, navigation, 2D tools  │
├───────────────────────────────────────────────────────────────┤
│ 2. Open core        ECS, rendering, content graph, build,     │
│                     observation                               │
├───────────────────────────────────────────────────────────────┤
│ 1. Native runtime   C++20, Vulkan 1.3, SDL3, Slang            │
└───────────────────────────────────────────────────────────────┘
```

Agents and people normally work in layer 4. The core stays small, and larger systems are added as optional packages.

## Where it stands

| Area | State |
| --- | --- |
| TypeScript runtime, hot reload, C++ extensions, input, audio, text | Working (M1) |
| Agent loop without a window, standalone packaging | Working (M1) |
| Open geometry, materials, shader hooks, custom passes, compute, atmosphere | Working (M2) |
| Textures drawn from code, math and geometry library, gamepad, touch, window and full sound control | Working (M2) |
| Common asset formats, first set: PNG, JPEG, BMP, TGA, GIF, HDR, glTF, GLB, OBJ, WAV, OGG, MP3, FLAC, TTF, OTF | Working (M2) |
| Anti-aliasing, shadow settings, render scale, smooth motion between steps | Working (M2) |
| Typed events, key bindings the player can change, text input, per-frame performance queries, game tests | Working (M2) |
| Live preview window with reload on save, stylized 3D sample | Working (M2) |
| Incremental builds, stripping static generators, scene files | Working (M3) |
| Maps built in code become real maps, direct editing in the preview window | Working (M3) |
| Scripts compiled to machine code in release builds | Available (the packaging computer needs a C compiler) |
| Third-party code packages, file and network access | Working (M3) |
| Shader precompilation, baked materials, prebuilt development package | Working (M3) |
| Physics, skeletal animation, navigation and 2D packages, complete small games led by AI | Planned (M4, first half) |
| More asset formats: further image types, FBX and DAE models, streamed music, video | Planned (M3 to M4, [format list](Docs/Decisions/D-008-AssetFormats.md)) |
| Large worlds, more shadow types, occlusion culling, volumetric fog | Planned (M4, second half, [capability list](Docs/Decisions/D-009-CapabilityFirst.md)) |
| Unified desktop editor for people and AI | Planned (M5) |
| Finished 2D and 3D reference games, v1.0 | Planned (M6) |

Agents cannot yet query physics state. Development and hardware testing happen mainly on Windows. Linux is built and tested in CI with a software Vulkan driver.

The older v1 path (Lua scripts, raylib, the current desktop editor and the Harbor, Switchback, Glide, Orchard and Valley samples) is frozen and will be removed in M6. See the [roadmap](Docs/Roadmap.md) for the plan and the [progress log](Docs/Progress.md) for test evidence.

## Try it

You need CMake 3.24+, Python 3.9+, a C++20 compiler (Visual Studio 2022 on Windows) and a Vulkan 1.3 driver. The first configure downloads dependencies pinned by SHA-256.

**1. Build**

```powershell
cmake -S . -B build-vk -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=ON -DHANIYA_BUILD_PLAYER=ON -DHANIYA_GRAPHICS_TESTS=ON
cmake --build build-vk --config Release --parallel
```

**2. Package and play the sample game**

[Prism Drift](Samples/Games/Starter/src/main.ts) is a small arcade game written in TypeScript with one C++ extension.

```powershell
Copy-Item build-vk/extensions/Release/starter_ext.dll Samples/Games/Starter/Extensions
build-vk/Release/haniya.exe pack --out build-vk/pkg/Starter Samples/Games/Starter
& "build-vk/pkg/Starter/Prism Drift.exe"
```

**3. Play it the way an agent does**

Save this as `build-vk/request.json`. It starts the game, moves right for 20 ticks, takes a screenshot and asks what is at one pixel.

```json
{
  "viewport": [1280, 720],
  "ops": [
    { "op": "step", "count": 2 },
    { "op": "input", "keysDown": [44] },
    { "op": "step" },
    { "op": "input", "keysDown": [7] },
    { "op": "step", "count": 20 },
    { "op": "capture", "path": "build-vk/play.png" },
    { "op": "query", "x": 787, "y": 360 }
  ]
}
```

```powershell
build-vk/Release/haniya.exe v2 build-vk/pkg/Starter build-vk/request.json
```

`capture` does not overwrite files. To run the request again, delete `build-vk/play.png` or choose another path.

**4. Open the 3D sample with live reload**

[Lantern Bay](Samples/Games/StylizedBay/src/main.ts) is a stylized 3D game: buildings made by code, imported models, custom water, sky and light shaders, and 100,000 GPU particles. Save a `.ts` or `.slang` file and the window reloads it.

```powershell
build-vk/Release/haniya.exe preview Samples/Games/StylizedBay
```

![Lantern Bay](Docs/Images/StylizedBay/title.jpg)

**5. Change the game**

Edit the files in `Samples/Games/Starter/src`, then rebuild the scripts and repeat step 2.

```powershell
build-vk/Release/haniya.exe scripts Samples/Games/Starter
```

**6. Make your own game without this repository**

The development package is a folder that needs no compiler, Python or Node.js. Its [README](Docs/Kit.md) says how to use it.

```powershell
cmake --install build-vk --config Release --component Kit --prefix HaniyaKit
HaniyaKit/haniya.exe new MyGame
```

<details>
<summary>Run the tests, or build without graphics</summary>

```powershell
ctest --test-dir build-vk -C Release --output-on-failure
```

Without graphics, on Windows:

```powershell
cmake -S . -B build-c4 -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=OFF
cmake --build build-c4 --config Release --parallel
ctest --test-dir build-c4 -C Release --output-on-failure
```

Without graphics, on Ubuntu 24.04 (`build-essential cmake python3`):

```sh
cmake -S . -B build-c4 -DCMAKE_BUILD_TYPE=Release -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=OFF
cmake --build build-c4 --parallel 4
ctest --test-dir build-c4 --output-on-failure
```

The [CI workflow](.github/workflows/native.yml) lists the extra packages needed for a Linux graphics build. Other CMake options are in [Dependencies](Docs/Contracts/Dependencies.md).

</details>

## Documentation

The design documents are currently in Chinese.

| To | Read |
| --- | --- |
| Work on the engine as an AI agent | [AGENTS.md](AGENTS.md), then [HANDOFF](Docs/HANDOFF.md) and the [implementation plan](Docs/ImplementationPlan.md) |
| Make a game with the engine | [Game programming guide](Docs/GameDevelopment.md) (Chinese) |
| Understand the goals and architecture | [Product design](Docs/HaniyaEngine.md), [technical design](Docs/TechnicalDesign.md), [architecture](Docs/Architecture.md) |
| Look up the scripting and extension APIs | [Script](Docs/Contracts/Script.md), [Extensions](Docs/Contracts/Extensions.md), [Renderer](Docs/Contracts/Renderer.md) |
| Browse everything | [Documentation index](Docs/README.md) |

## Repository layout

| Path | Contents |
| --- | --- |
| `Engine/` | Core modules: ECS, scripting, rendering, GPU, content, text and runtime |
| `Authoring/` | Object identity, hierarchy, manual overrides and edit history |
| `Apps/` | Player, the `haniya` command line and the frozen v1 editor |
| `Samples/Games/Starter/` | The sample game for the new architecture |
| `Samples/Games/StylizedBay/` | The stylized 3D sample |
| `Tools/`, `Tests/`, `cmake/` | Build and packaging tools, tests and pinned dependencies |
| `Docs/` | Design, decisions, roadmap, contracts and progress |

## License

HaniyaEngine is released under the [MIT License](LICENSE). Third-party components and their licenses are listed in [ThirdParty.md](ThirdParty.md).
