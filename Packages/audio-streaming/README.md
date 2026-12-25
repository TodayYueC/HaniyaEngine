# @haniya/audio-streaming

Music of any length, sounds that come from somewhere in the world, echoes of rooms, and effects on everything that plays.

```ts
import { SeededRng, defineScene, defineSystem } from "@haniya/engine";
import { Room, Speaker, audio } from "@haniya/audio-streaming";

const theme = audio.track("Music/theme.ogg", { loop: [12.5, 92.5], loudness: -16 });   // At the top level of a file.
const steps = audio.track("Sounds/step.wav");

defineScene("main", (s) => {
  s.add("eye", { lens: { fovY: 1 }, position: [0, 2, 8] });                             // The first camera with depth hears.
  s.add("fire", { position: [3, 0, 0] }).with(Speaker, { sound: "Sounds/fire.ogg", near: 2, far: 30 });
  s.add("cave", { position: [0, 0, -40] }).with(Room, { size: [20, 8, 30], decay: 3 });
});
audio.track("Sounds/fire.ogg");
const luck = new SeededRng(1);

defineSystem({ name: "sounds", reads: [], writes: [], run(ctx) {
  if (ctx.tick === 0n) audio.play(ctx, theme, { bus: "music", fadeIn: 2 });
  if (ctx.input.keyPressed("Space")) audio.play(ctx, steps, { at: [1, 0, 2], rate: 0.95 + luck.next() * 0.1 });
} });
```

`audio.track` decodes while it plays, so ten minutes need no more memory than the file has. `asset.sound` and `gen.sound` hold all samples, which is fine for short sounds; both kinds can be given to everything here. `ctx.playSound` goes on to work beside it, and shares the buses.

## Playing

- `audio.play` returns a number for `audio.set`, `stop`, `seek` and `time`. They do nothing when the sound has ended, and `set` tells so.
- **Exact times**: sounds that begin in the same step begin together, sample by sample. `wait: 0.25` begins later, `after: other` when another one ends, `after: { sound: other, at: 8 }` when that one comes to second 8. So an intro, loops, layers and stingers fit without a gap.
- **Layers**: start all with `loop: true`, some with `gain: 0`, and let `audio.set(layer, { gain: 1, fade: 2 })` bring them in.
- `audio.time(sound)` counts in steps of the game and is the same on every computer: rhythm games and scenes can go by it.
- `Ended` comes when a sound has ended by itself.
- A track loops by itself when it has a part to repeat, from `loop` or from its file.

## In the world

- A `Speaker` belongs to an entity and plays while `playing` is true. `audio.play(ctx, sound, { on: entity })` follows one, `{ at: [x, y, z] }` stays. When the entity is gone, such a sound plays to its end where it was.
- `near` is how far away it is as loud as it was recorded, `far` where nobody hears it any more. Give a whisper 0.5 and 10, an explosion 20 and 500.
- Walls: ask your physics package whether something is between the sound and the ears, and set `muffled`.
- `Ears` on an entity moves the ears there, such as to the hero in a game seen from above. With an orthographic camera only what is left and right counts.
- `audio.configure({ headphones: true })` gives each ear what a head in between leaves of the sound. Let the player choose: with speakers it sounds worse.
- `Room` is a box with an echo. It fades over `edge` when one walks out; where two overlap, both are heard.

## Buses and effects

```ts
audio.effects("music", [{ kind: "compressor", by: "voice", threshold: -30, ratio: 6 }]);   // Makes room for what is said.
audio.effects("master", [{ kind: "lowpass", hz: 500 }]);                                   // Under water. [] takes it away.
audio.bus(ctx, "world", { paused: true });                                                 // A menu.
```

A list replaces the one before without a click. The same kinds in the same order glide to their new settings, so a filter can follow the game in every step. `lowpass`, `highpass`, `bandpass`, `notch`, `peak`, `lowshelf`, `highshelf`, `reverb`, `delay`, `chorus`, `drive` and `compressor` are there. What the rooms answer plays on the bus `rooms`.

Pause buses with `audio.bus`, not with `ctx.setBus`: that one the package does not hear of, and the time of its sounds would go on.

## Sounds that a script makes

`audio.put(name, samples, { rate, channels })` keeps one. `audio.open(name)`, `audio.write(name, samples)` in every step and `audio.end(name)` play what is made or received at this moment; keep `audio.waiting(name)` around 0.1 seconds.

## Good to know

- `audio.configure({ voices })` says how many sounds are heard at the same time, 64 at first. The others go on in silence, and are where they would be when they come back. `priority` goes before loudness. 64 at once take about 3 % of one core, with headphones 5 %.
- `ctx.capture(…, { packages: true })` keeps what plays, where it is, the effects, and the buses that `audio.bus` changed; name `Speaker`, `Room` and `Ears` among the components. What came from `audio.put` has to be put again in another run, and what came from `audio.open` ends.
- `{ "op": "package", "name": "@haniya/audio-streaming" }` in `haniya v2` lists all sounds: where in their track, how loud, how far, and whether they are heard. `late` counts how often something was not decoded in time. `{ "op": "audio", "path": "heard.wav" }` writes what was heard.
- `audio.info(ctx, track)` tells length, loop, loudness and peak.
- The file is read once while the game is built. Damage is an error of the build, not a silence in the game.
