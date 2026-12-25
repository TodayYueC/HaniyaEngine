// Sounds for Tests/V2Audio.py. The recorded keys say what happens; what is heard is kept by the operation audio.
import { Transform, asset, defineAsset, defineScene, defineSystem, gen, type KeyName, type StepContext, type Vec3, type WorldState } from "@haniya/engine";
import { Ears, Ended, Room, Speaker, audio, type SoundId } from "@haniya/audio-streaming";

for (const file of ["steps.wav", "steps.flac", "tone.opus", "spark.mp3", "spark.ogg", "spark.flac", "long.opus", "rounds.opus", "marked.wav"]) audio.track(`Music/${file}`);
audio.track("Music/steps.wav", { key: "loop", loop: [0.25, 0.75] });
audio.track("Music/marked.wav", { key: "unmarked", loop: false });
audio.track("Music/steps.wav", { key: "tail", loop: [0.5, 1] });
audio.track("Music/steps.wav", { key: "even", loudness: -20 });
asset.sound("Music/steps.wav", { key: "whole" });
asset.sound("Music/tone.opus", { key: "whole tone" });
asset.sound("Music/spark.mp3", { key: "whole mp3" });
asset.sound("Music/spark.ogg", { key: "whole ogg" });
asset.sound("Music/rounds.opus", { key: "whole rounds" });
asset.data("words.txt", { key: "words" });
// A tone in two halves, to hear whether they fit.
const wave = (from: number, count: number, hz: number, gain = 0.4) => Float32Array.from({ length: count }, (_, i) => Math.sin((2 * Math.PI * hz * (from + i)) / 48000) * gain);
defineAsset("beep", gen.sound({ samples: wave(0, 24000, 1000), rate: 48000, channels: 1 }));
audio.put("half one", wave(0, 24111, 300));
audio.put("half two", wave(24111, 24000, 300));
audio.put("hum", wave(0, 48000, 500));
audio.put("click", Float32Array.from({ length: 480 }, (_, i) => (i < 48 ? 0.8 : 0)));
audio.put("noise", Float32Array.from({ length: 48000 }, (_, i) => Math.sin(i * i * 12.9898) * 0.3));

defineScene("main", (s) => {
  s.add("eye", { lens: { fovY: 1 }, position: [0, 0, 0] });
  s.add("mover", { position: [0, 0, -60] });
  s.add("ears", { position: [100, 0, 0] });
  s.add("radio", { position: [3, 0, 0] }).with(Speaker, { sound: "hum", playing: false });
  s.add("bell", { position: [2, 0, 0] }).with(Speaker, { sound: "beep", playing: false, loop: false });
  s.add("cave", { position: [200, 0, 0] }).with(Room, { size: [20, 10, 20], decay: 2, level: 1 });
});

let playing: SoundId = 0 as SoundId, clock = 0, then = 0, kept: WorldState | undefined, mode = "", speed = 0, written = 0;
const say = (what: unknown) => console.log(JSON.stringify(what));
const at = (ctx: StepContext, name: string) => ctx.sceneObject("main", name)!;
const cases: Record<string, (ctx: StepContext) => void> = {
  Digit1: (ctx) => (playing = audio.play(ctx, mode)),
  Digit2: (ctx) => (playing = audio.play(ctx, mode, { startAt: 0.4 })),
  Digit3: (ctx) => (playing = audio.play(ctx, mode, { loop: true })),
  Digit4: () => say({ kept: audio.set(playing, { loop: false }) }),
  Digit5: (ctx) => audio.play(ctx, "half two", { after: audio.play(ctx, "half one") }),
  Digit6: (ctx) => audio.play(ctx, "click", { after: { sound: (playing = audio.play(ctx, "loop")), at: 0.6 } }),
  Digit7: (ctx) => { audio.play(ctx, "click", { wait: 0.123 }), audio.play(ctx, "click", { wait: 0.2 }); },
  Digit8: () => audio.seek(playing, 0.1),
  Digit9: () => audio.stop(playing, { fadeOut: 0.2 }),
  Digit0: (ctx) => { for (let i = 0; i < 40; ++i) audio.play(ctx, "hum", { at: [0, 0, -1 - i], loop: true, reverb: 0 }); },
  KeyA: (ctx) => (playing = audio.play(ctx, "noise", { at: [4, 0, 0], near: 4, loop: true })),
  KeyB: (ctx) => (playing = audio.play(ctx, "noise", { at: [0, 0, -8], near: 4, loop: true })),
  KeyC: (ctx) => (playing = audio.play(ctx, "noise", { at: [0, 0, -4], near: 4, muffled: 1, loop: true })),
  KeyD: (ctx) => (playing = audio.play(ctx, "noise", { at: [0, 0, 70], loop: true })),
  KeyE: (ctx) => { (speed = 40), (playing = audio.play(ctx, "hum", { on: at(ctx, "mover"), near: 100, far: 1000, loop: true, air: 0 })); },
  KeyF: () => audio.configure({ headphones: true }),
  KeyG: (ctx) => ctx.set(at(ctx, "radio"), Speaker, { playing: true }),
  KeyH: (ctx) => ctx.set(at(ctx, "bell"), Speaker, { playing: true }),
  KeyI: (ctx) => { ctx.setTransform(at(ctx, "eye"), { position: [200, 0, 0] }), (playing = audio.play(ctx, "click", { at: [201, 0, 0] })); },
  KeyJ: (ctx) => ctx.add(at(ctx, "ears"), Ears, {}),
  KeyK: () => audio.effects("music", [{ kind: "lowpass", hz: 200 }]),
  KeyL: () => audio.effects("music", [{ kind: "delay", seconds: 0.25, feedback: 0.5, wet: 0.5, damping: 0 }]),
  KeyM: (ctx) => { audio.effects("music", [{ kind: "compressor", threshold: -30, ratio: 10, attack: 0.001, release: 0.05, by: "voice" }]), audio.play(ctx, "hum", { bus: "voice", gain: 0.5, wait: 0.25 }); },
  KeyN: (ctx) => (playing = audio.play(ctx, mode, { bus: "music", loop: true })),
  KeyO: (ctx) => audio.bus(ctx, "music", { paused: true }),
  KeyP: (ctx) => audio.bus(ctx, "music", { paused: false }),
  KeyQ: (ctx) => { then = clock - 1, kept = ctx.capture([Transform], [Transform, Speaker, Ears, Room], { packages: true }), ctx.files.write("kept.json", JSON.stringify(kept)); },
  KeyR: (ctx) => { ctx.restore(kept!), (clock = then); },
  KeyS: (ctx) => { reading = ctx.files.readText("kept.json"); },
  KeyT: (ctx) => say({ info: audio.info(ctx, "loop"), even: audio.info(ctx, "even"), long: audio.info(ctx, "Music/long.opus").seconds, words: ctx.readText("words"), marked: audio.info(ctx, "Music/marked.wav").loop, whole: audio.info(ctx, "unmarked").loop }),
  KeyU: (ctx) => { audio.open("live"), (written = 0), (playing = audio.play(ctx, "live")); },
  KeyV: () => audio.end("live"),
  KeyW: () => audio.effects("music", [{ kind: "highpass", hz: 3000 }, { kind: "reverb", wet: 0.2 }, { kind: "chorus" }, { kind: "drive", times: 4 }, { kind: "peak", hz: 1000, gain: 6 }]),
  KeyX: () => { audio.effects("music", [{ kind: "compressor", threshold: -200 } as never, { kind: "wobble" } as never]); },
  KeyY: (ctx) => (playing = audio.play(ctx, "Music/nothing.ogg")),
  Backquote: (ctx) => { audio.play(ctx, "click", { after: (playing = audio.play(ctx, "half one")) }); },
  Minus: (ctx) => say(ctx.readText("loop")),
  Numpad7: (ctx) => void ctx.playSound("whole rounds", { loop: true }),
  Numpad8: (ctx) => (playing = audio.play(ctx, mode)),
  KeyZ: () => audio.configure({ voices: 8 }),
};
let reading: ReturnType<StepContext["files"]["readText"]> | undefined;
const modes: Record<string, string> = { F1: "Music/steps.wav", F2: "Music/steps.flac", F3: "Music/tone.opus", F4: "Music/spark.mp3", F5: "Music/spark.ogg", F6: "Music/spark.flac", F7: "loop", F8: "tail", F9: "Music/long.opus", F10: "half one", F11: "hum", F12: "beep", Numpad6: "Music/rounds.opus" };
const plain: Record<string, string> = { Numpad1: "whole", Numpad3: "whole tone", Numpad4: "whole mp3", Numpad5: "whole ogg" };

defineSystem({ name: "stage", reads: [Ended, Speaker, Ears, Room, "core.Transform"], writes: [Speaker, Ears, "core.Transform"], run(ctx) {
  ++clock;
  for (const e of ctx.events(Ended)) say({ ended: e.sound, by: e.entity === 0n ? 0 : 1, tick: clock });
  for (const [key, name] of Object.entries(modes)) if (ctx.input.keyPressed(key as KeyName)) mode = name;
  for (const [key, name] of Object.entries(plain)) if (ctx.input.keyPressed(key as KeyName)) ctx.playSound(name);
  for (const [key, run] of Object.entries(cases)) if (ctx.input.keyPressed(key as KeyName)) run(ctx);
  if (reading?.state === "done") kept = JSON.parse(reading.value!) as WorldState, (reading = undefined), say("read");
  if (speed) {
    const p = ctx.get(at(ctx, "mover"), Transform)!.position;
    ctx.setTransform(at(ctx, "mover"), { position: [p[0], p[1], p[2] + speed * ctx.dt] as Vec3 });
  }
} });
defineSystem({ name: "live", reads: [], writes: [], after: ["stage"], run(ctx) {
  if (ctx.input.keyDown("Tab")) audio.write("live", wave(written, 800, 400)), (written += 800);
} });
defineSystem({ name: "tell", reads: [], writes: [], after: ["stage"], run(ctx) {
  if (ctx.input.keyDown("Enter") && playing) say({ tick: clock, time: audio.time(playing) });
} });
