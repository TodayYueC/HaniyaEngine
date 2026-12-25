// A long piece of music and 200 sounds around the player, for the player program and its sound output.
import { defineScene, defineSystem } from "@haniya/engine";
import { Speaker, audio } from "@haniya/audio-streaming";

const music = audio.track("Music/long.opus");
audio.track("Music/steps.wav", { key: "loop", loop: [0.25, 0.75] });
defineScene("main", (s) => {
  s.add("eye", { lens: { fovY: 1 } });
  for (let i = 0; i < 200; ++i) s.add(`source ${i}`, { position: [Math.cos(i) * (8 + i / 8), 0, Math.sin(i) * (8 + i / 8)] }).with(Speaker, { sound: "loop", gain: 0.001 });
});
defineSystem({ name: "start", reads: [], writes: [], run(ctx) {
  if (ctx.tick === 0n) audio.play(ctx, music, { startAt: 100 });
  if (ctx.tick === 480n) ctx.quit();
} });
