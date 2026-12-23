import { defineTest } from "@haniya/engine";
import { Band } from "./synth.js";

type Heard = { heard: { seconds: number; peak: number; rms: number; ranOut: number; playing: number } };

defineTest("the music plays without gaps and follows the game", function* (t) {
  yield 60;
  yield { op: "audio" };
  yield 300;
  const calm = (yield { op: "audio" }) as unknown as Heard;
  t.near(calm.heard.seconds, 5, 0.01);
  t.equal(calm.heard.ranOut, 0, "there is always something to play");
  t.ok(calm.heard.rms > 0.01 && calm.heard.peak < 1, JSON.stringify(calm.heard));
  t.hold("wilder"); yield 60; t.release("wilder");
  yield { op: "audio" };
  yield 300;
  const wild = (yield { op: "audio" }) as unknown as Heard;
  t.ok(wild.heard.rms > calm.heard.rms * 1.2, `louder when wild: ${calm.heard.rms} and ${wild.heard.rms}`);
  t.press("bell"); yield 2;
  t.equal(((yield { op: "audio" }) as unknown as Heard).heard.playing, 2, "the music and the bell");
  yield 61;
  t.equal(((yield { op: "audio" }) as unknown as Heard).heard.playing, 1, "the bell has ended");
});

defineTest("the same seed gives the same music, in pieces of any size", function* (t) {
  const one = new Band(3).next(24000, 0.5), pieces = new Band(3), two = new Float32Array(48000);
  for (let i = 0; i < 30; i++) two.set(pieces.next(800, 0.5), i * 1600);
  t.near(two, one, 1e-6);
  yield;
});
