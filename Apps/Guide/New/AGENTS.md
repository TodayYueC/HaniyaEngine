# %NAME%

A game for HaniyaEngine, written in TypeScript and Slang. The program `haniya` does everything; it needs no compiler, Python or Node.js.

- `haniya` alone lists its commands, and `haniya describe <command>` explains one. `haniya describe shaders` is about Slang.
- `haniya describe packages` lists optional packages, such as physics.
- `haniya dts . --find <text>` shows declarations of `@haniya/engine`. All of them are in `.haniya/engine.d.ts`. Look there before you guess a name.
- `haniya scripts .` checks `src/*.ts` and writes `dist/`. Never edit `dist/`.
- `haniya test .` runs `src/*.test.ts`. Add a test for every rule of the game.
- `haniya v2 . request.json` plays without a window and takes pictures. Look at the pictures after every visible change.
- `haniya preview .` is a window that follows every saved file.
- `haniya pack --out <folder> .` makes the folder and the ZIP file that players get, and starts the game out of it.

Static content belongs in `defineAsset`, `defineMaterial` and `defineScene`: it is made once by the build. What moves belongs in `defineSystem`. Levels, menus and things that come many times are scenes of their own: `ctx.scenes.open` changes levels, `ctx.spawnModel` spawns copies, and a scene can show others. Random numbers differ with every start of the game (`--seed` fixes them); tests and recordings repeat them, and what the clock said.
