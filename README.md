<p align="center">
  <img alt="HANIYA, open-source 2D and 3D game engine" src="Docs/Images/Showcase/banner.jpg" width="100%">
</p>

<h1 align="center">HaniyaEngine</h1>

<p align="center">
  <strong>An open-source 2D and 3D game engine built for AI development</strong><br>
  Create in TypeScript, run natively on C++20 and Vulkan
</p>

<p align="center">
  <a href="LICENSE"><img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-blue.svg"></a>
  <img alt="Platform: Windows and Linux" src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-lightgrey.svg">
  <img alt="Graphics: Vulkan 1.3" src="https://img.shields.io/badge/graphics-Vulkan%201.3-red.svg">
  <img alt="Status: 0.1 preview" src="https://img.shields.io/badge/status-0.1%20preview-orange.svg">
</p>

<p align="center">
  <strong>English</strong> · <a href="README.zh-CN.md">简体中文</a>
</p>

<table>
  <tr>
    <td width="50%"><img alt="A pixel-art 2D scene with a fox, a shadow creature and a lantern tree by moonlight" src="Docs/Images/Showcase/moon-fox.png"></td>
    <td width="50%"><img alt="A realistic 3D scene of a brook in a forest" src="Docs/Images/Showcase/forest-brook.jpg"></td>
  </tr>
</table>

<p align="center"><sub>Scenes rendered by HaniyaEngine: 2D pixel art with dynamic lighting on the left, realistic 3D on the right.</sub></p>

## Introduction

HaniyaEngine is a lightweight native game engine that lets AI agents carry out the whole of game development: writing code, running the game, inspecting the picture, finding problems, testing and packaging. Engine features are available from the command line and work with any AI tool that can run commands.

Developers can also use the preview window to see changes live and adjust scenes directly.

## Contents

- [Highlights](#highlights)
- [Features](#features)
- [Quick start](#quick-start)
- [Code example](#code-example)
- [Samples](#samples)
- [Roadmap](#roadmap)
- [Building from source](#building-from-source)
- [Documentation](#documentation)
- [Contributing](#contributing)
- [License](#license)

## Highlights

- **A complete workflow for AI**: commands take and return JSON. Agents can advance the game, simulate input, take screenshots, test and package without opening a window.
- **Traceable pictures**: any pixel on screen leads to its object, material and line of source code.
- **Free procedural creation**: geometry, textures, materials, skies, lighting and post-processing can all be written in code, in a style close to Three.js.
- **One content pipeline**: the build turns models and maps made in code into ordinary assets that can be selected, moved, given new materials and exported as `.glb`. Manual edits are kept when the code runs again.
- **Native performance**: models, textures and shaders are prepared at build time, and TypeScript is compiled to machine code for release.
- **Open rendering**: change the look with a few lines of shader code, or write custom passes, compute shaders and native Vulkan extensions.
- **Lightweight**: the development kit is about 170 MB and needs no compiler, Python or Node.js. A packaged template game is about 7 MB.

## Features

| Category | Features |
| --- | --- |
| **Gameplay** | TypeScript, entity component system, fixed-step simulation, events, computational npm packages, C++20 extensions |
| **Rendering** | PBR materials, instancing, GPU culling, automatic LOD, directional shadows, image-based lighting, fog, bloom, colour grading, TAA, MSAA, render scaling |
| **Shaders** | Slang, shader hooks, full shaders, custom passes, compute, multiple render targets, 3D textures, stencil, pixel readback |
| **Procedural content** | Geometry generation, 2D canvas, SDF, extrusion, lathe, seeded random numbers, build-time baking, runtime generation |
| **Scene editing** | Select, move, rotate, scale, copy, delete and undo, in a window or by command |
| **Networking** | Reliable and unreliable messages, WebSocket, HTTP, headless server, poor network simulation |
| **Input** | Keyboard, mouse, gamepad, touch, key bindings, Chinese input methods |
| **Audio** | Sound and music playback, 3D spatial audio, procedural sound |
| **Text** | Chinese, Arabic and other scripts, right-to-left text, colour emoji, outlines and shadows, markup with icons and links |
| **Optional packages** | 3D and 2D physics, skeletal animation, navigation, streamed music with effects, rich text, sprites, tile maps and 2D lights |
| **System** | Save files, background threads, on-demand asset loading, window and quality settings |
| **Debugging and testing** | Hot reload, automated tests, recording and replay, CPU and GPU profiling |
| **Release** | One-command packaging, license collection, integrity checks, automatic test run |

### Supported asset formats

| Type | Formats |
| --- | --- |
| **Models** | glTF, GLB, FBX, OBJ, COLLADA |
| **Images** | PNG, JPEG, WebP, BMP, TGA, GIF, SVG, PSD, HDR, OpenEXR, DDS, KTX, KTX2 |
| **Audio** | WAV, Ogg Vorbis, Opus, MP3, FLAC |
| **2D** | Aseprite, Tiled |
| **Fonts** | TTF, OTF, TTC, WOFF, WOFF2, BMFont |

## Quick start

### Requirements

- 64-bit Windows or Linux
- A graphics card and driver with Vulkan 1.3 support

### 1. Get the development kit

Open a successful build in [GitHub Actions](https://github.com/TodayYueC/HaniyaEngine/actions/workflows/native.yml), sign in and download from Artifacts:

- Windows: `HaniyaEngine-windows-2022`
- Linux: `HaniyaEngine-ubuntu-24.04` (restore the executable permissions after unpacking)

You can also [build it from source](#building-from-source).

### 2. Create a project

Run this command in the folder of the kit. Add `--template 2d` for a 2D project.

```powershell
./haniya new MyGame
```

### 3. Open the preview

The preview window updates when you save code, shaders or scenes. Press `F6` to edit the scene.

```powershell
./haniya preview MyGame
```

### 4. Test and package

```powershell
./haniya test MyGame
```

```powershell
./haniya pack --out Out/MyGame MyGame
```

The result is a folder that runs on its own and a ZIP file. With a C compiler installed, packaging compiles the scripts to machine code.

### Developing with AI

Have your AI agent run `haniya` to get the command reference, the project layout and the location of the samples. New projects include an `AGENTS.md` for the agent to read.

## Code example

This code creates a model and a map, and keeps the tower in the middle turning:

```ts
import { Quat, Transform, defineAsset, defineMaterial, defineScene, defineSystem, gen, geometry } from "@haniya/engine";

const tower = defineAsset("tower", () => gen.mesh(geometry.merge([
  geometry.box({ width: 2, height: 4, depth: 2 }),
  geometry.transform(geometry.cylinder({ radiusBottom: 1.6, radiusTop: 0, height: 1.8 }), { position: [0, 2.9, 0] }),
])));

const stone = defineMaterial("stone", { baseColor: [0.55, 0.6, 0.7, 1], roughness: 0.8 });

defineScene("yard", (scene) => {
  for (let i = 0; i < 5; i++) {
    scene.add(`tower${i}`, { mesh: tower, material: stone, position: [(i - 2) * 5, 0, -8] });
  }
  scene.add("camera", { lens: {}, position: [0, 5, 12] });
  scene.add("sun", {
    light: { kind: "directional", intensity: 1 },
    rotation: Quat.fromAxisAngle([1, 0.4, 0], -0.9),
  });
});

defineSystem({
  name: "game.spin",
  writes: [Transform],
  run(ctx) {
    const tower = ctx.sceneObject("yard", "tower2")!;
    const angle = Number(ctx.tick) * ctx.dt;
    ctx.set(tower, Transform, { rotation: Quat.fromAxisAngle([0, 1, 0], angle) });
  },
});
```

An AI agent can run the game, take a screenshot and query a pixel with a JSON request:

```json
{
  "viewport": [1280, 720],
  "ops": [
    { "op": "step", "count": 30 },
    { "op": "capture", "path": "shot.png", "overwrite": true },
    { "op": "query", "x": 640, "y": 480 }
  ]
}
```

```powershell
./haniya v2 MyGame request.json
```

The answer names the object, its material and its place in the source (excerpt):

```json
{
  "mesh": "tower",
  "material": "stone",
  "origin": {
    "member": "tower2",
    "location": "src/main.ts:12:81"
  }
}
```

## Samples

| Project | Description |
| --- | --- |
| [StylizedBay](Samples/Games/StylizedBay) | Lantern Bay, a complete stylized 3D game with custom water, sky, lighting and GPU particles |
| [Glimmer](Samples/Games/Glimmer) | A complete 2D platform game with three caves, a boss, light that matters, saves and two languages; a test plays it from the title to the end |
| [Cairn](Samples/Games/Cairn) | A complete 3D action game: an autumn valley, a barrow and a frozen summit, with physics, skeletons, foes that find their way, and a boss |
| [Skerry](Samples/Games/Skerry) | A complete game for two over the network, or for one with the computer: keep the light burning for three nights |
| [Starter](Samples/Games/Starter) | A small 2D arcade game with a C++ extension |
| [Together](Samples/Basics/Together) | A multiplayer game that supports reconnecting |
| [EndlessMap](Samples/Basics/EndlessMap) | An endless map generated on background threads |
| [LanternHall](Samples/Basics/LanternHall) | A scene with many lights, drawn by a custom render pipeline |
| [InkCartoon](Samples/Basics/InkCartoon) | Cartoon rendering with outlines and flat colours |

See [Samples/Basics](Samples/Basics) for more.

## Roadmap

The current version is a **0.1 developer preview**. Interfaces may change, and it is not yet recommended for commercial projects.

| Milestone | Scope | Status |
| --- | --- | --- |
| **M1** | TypeScript runtime, hot reload, C++ extensions, standalone packaging | Complete |
| **M2** | Open rendering, procedural creation, input, audio, preview window | Complete |
| **M3** | Content builds, scene editing, script compilation, networking, save files, development kit | Complete |
| **M4** | Physics, skeletal animation, navigation, 2D tools, prefabs, large worlds, advanced lighting, video | In progress |
| **M5** | Desktop editor | Planned |
| **M6** | Showcase games, stability, platform releases, v1.0 | Planned |

**Known limitations**

- Point and spot lights do not cast shadows yet. That is planned for M4.
- Windows is the main development platform. Linux is currently tested with software rendering only.
- Performance on integrated graphics at high resolutions is still being improved.

See the [roadmap](Docs/Roadmap.md) for the full plan and the [progress log](Docs/Progress.md) for test records. Most documents are in Chinese.

## Building from source

### Prerequisites

- CMake 3.24 or later
- Python 3.9 or later
- A C++20 compiler (Visual Studio 2022 on Windows)

The first configuration downloads pinned versions of the third-party dependencies.

### Build

```powershell
cmake -S . -B build-vk -G "Visual Studio 17 2022" -A x64 -DHANIYA_RENDER_OPENGL=OFF -DHANIYA_RENDER_VULKAN=ON -DHANIYA_BUILD_PLAYER=ON -DHANIYA_GRAPHICS_TESTS=ON
```

```powershell
cmake --build build-vk --config Release --parallel
```

### Create the development kit

```powershell
cmake --install build-vk --config Release --component Kit --prefix HaniyaKit
```

### Run the tests

```powershell
ctest --test-dir build-vk -C Release --output-on-failure
```

See the [CI configuration](.github/workflows/native.yml) for the packages and build options used on Linux.

## Documentation

| Document | Content |
| --- | --- |
| [Game development guide](Docs/GameDevelopment.md) | From creating a project to packaging it |
| [Scripting](Docs/Contracts/Script.md) | TypeScript runtime and interfaces |
| [System interfaces](Docs/Contracts/Outside.md) | Files, networking, background tasks and sound |
| [Renderer](Docs/Contracts/Renderer.md) | Materials, shaders and render pipelines |
| [Scene editing](Docs/Contracts/Editing.md) | Preview window and editing commands |
| [Asset import](Docs/Contracts/Import.md) | Supported formats and import rules |
| [C++ extensions](Docs/Contracts/Extensions.md) | Native extension interface |
| [Architecture](Docs/Architecture.md) | Modules and their dependencies |

See the [documentation index](Docs/README.md) for everything else.

## Contributing

Bug reports and suggestions are welcome in [Issues](https://github.com/TodayYueC/HaniyaEngine/issues).

## License

HaniyaEngine is released under the [MIT License](LICENSE). See [ThirdParty.md](ThirdParty.md) for the licenses of third-party components.
