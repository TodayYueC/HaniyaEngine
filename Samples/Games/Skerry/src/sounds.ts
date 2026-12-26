// Sounds and music, made of numbers when the game is built.
import { defineAsset, gen, SeededRng, type StepContext } from "@haniya/engine";

const RATE = 24000, TAU = Math.PI * 2;
const made = (key: string, seconds: number, wave: (t: number, r: () => number) => number, soft = 1) => defineAsset(`sound.${key}`, () => {
  const rng = new SeededRng(BigInt(key.length * 977 + key.charCodeAt(0))), r = () => rng.next() * 2 - 1; let kept = 0;
  return gen.sound({ rate: RATE, samples: Float32Array.from({ length: Math.round(seconds * RATE) }, (_, i) => { const v = wave(i / RATE, r); kept += (v - kept) * soft; return Math.max(-1, Math.min(1, kept)); }) });
});
const ring = (t: number, f: number, fade: number) => (t < 0 ? 0 : (Math.sin(TAU * f * t) + 0.45 * Math.sin(TAU * f * 2.74 * t) + 0.22 * Math.sin(TAU * f * 5.4 * t)) * Math.exp(-t * fade) * Math.min(1, t * 500));
const thud = (t: number, f: number, fade: number) => Math.sin(TAU * (f * t + f * 0.04 * (1 - Math.exp(-t * 40)))) * Math.exp(-t * fade);
const arch = (t: number, long: number) => Math.sin(Math.PI * Math.min(1, t / long));
const reed = (t: number, f: number) => { let s = 0; for (let n = 1; n < 8; n++) s += Math.sin(TAU * f * n * t) / n; return s; };
const sounds = {
  swing: made("swing", 0.24, (t, r) => r() * arch(t, 0.22) ** 2 * 0.8, 0.2), hit: made("hit", 0.3, (t, r) => thud(t, 150, 22) * 0.7 + r() * Math.exp(-t * 40) * 0.4), crack: made("crack", 0.45, (t, r) => thud(t, 190, 18) * 0.6 + r() * (Math.exp(-t * 50) + (t > 0.06 ? 0.7 * Math.exp(-(t - 0.06) * 40) : 0)) * 0.5),
  clank: made("clank", 0.5, (t, r) => ring(t, 460, 12) * 0.35 + r() * Math.exp(-t * 70) * 0.4), hurt: made("hurt", 0.4, (t, r) => thud(t, 110, 12) * 0.8 + r() * Math.exp(-t * 25) * 0.25, 0.6), chill: made("chill", 1.3, (t, r) => (r() * 0.3 + Math.sin(TAU * (700 - 260 * t) * t) * 0.25 + Math.sin(TAU * (712 - 250 * t) * t) * 0.25) * arch(t, 1.3), 0.5),
  slam: made("slam", 1, (t, r) => thud(t, 46, 5) + r() * Math.exp(-t * 9) * 0.55, 0.35), take: made("take", 0.2, (t, r) => thud(t, 240, 30) * 0.4 + r() * Math.exp(-t * 60) * 0.2), drop: made("drop", 0.3, (t, r) => thud(t, 130, 22) * 0.6 + r() * Math.exp(-t * 45) * 0.3, 0.6), step: made("step", 0.1, (t, r) => thud(t, 100, 60) * 0.4 + r() * Math.exp(-t * 60) * 0.3, 0.3),
  feed: made("feed", 1.1, (t, r) => r() * arch(t, 1.1) * 0.5 + (ring(t, 330, 5) + ring(t - 0.09, 495, 5)) * 0.14, 0.4), gift: made("gift", 1.6, (t) => [392, 494, 587, 784].reduce((s, f, n) => s + ring(t - n * 0.1, f, 4) * 0.13, 0)), choose: made("choose", 0.09, (t) => ring(t, 640, 40) * 0.2),
  bell: made("bell", 3, (t) => (ring(t, 415, 1.6) + ring(t, 418, 1.7)) * 0.28), warn: made("warn", 2.4, (t) => [0, 0.42, 0.84, 1.26].reduce((s, at) => s + ring(t - at, 523, 5) * 0.32, 0)),
  wave: made("wave", 3, (t, r) => r() * (Math.min(1, t * 2.5) * Math.exp(-Math.max(0, t - 0.6) * 1.6)) * 1.6, 0.14), splash: made("splash", 0.9, (t, r) => r() * Math.exp(-t * 6) * 0.9, 0.35), far: made("far", 2.2, (t) => reed(t, 98) * arch(t, 2.2) * 0.14, 0.12),
  horn: made("horn", 2.6, (t) => (reed(t, 110) + reed(t, 164.8)) * Math.min(1, t * 6) * Math.min(1, Math.max(0, 2.6 - t) * 2.5) * 0.16, 0.25), wreck: made("wreck", 2.4, (t, r) => r() * Math.exp(-t * 2) * 0.7 * (0.6 + 0.4 * Math.sin(t * 40)) + thud(t, 55, 3) * 0.6 + reed(t, 73 - t * 8) * 0.1 * arch(t, 2.4), 0.25),
  roar: made("roar", 1.8, (t, r) => (Math.sin(TAU * 58 * t + 6 * Math.sin(TAU * 7 * t)) + 0.6 * Math.sin(TAU * 87 * t + 8 * Math.sin(TAU * 11 * t)) + r() * 0.5) * 0.42 * arch(t, 1.8), 0.4), night: made("night", 3.5, (t) => [146.8, 220, 293.7].reduce((s, f, n) => s + ring(t - n * 0.35, f, 1.6) * 0.2, 0)),
  won: made("won", 5, (t) => [196, 247, 294, 392, 494, 587, 784].reduce((s, f, n) => s + ring(t - n * 0.22, f, 1.2) * 0.12, 0)),
} as const;
export type SoundName = keyof typeof sounds;
export const play = (ctx: StepContext, name: SoundName, gain = 1): void => { ctx.playSound(sounds[name], { bus: "effects", gain, rate: 0.95 + ctx.random("sound") * 0.1 }); };

const storm = defineAsset("sound.storm", () => {
  // Wind and surf that begin where they end.
  const long = 12 * RATE, rng = new SeededRng(77), out = new Float32Array(long); let a = 0, b = 0;
  for (let i = 0; i < long * 2; i++) { const t = (i % long) / long * TAU, r = rng.next() * 2 - 1; a += (r - a) * (0.03 + 0.02 * Math.sin(t * 3)); b += (r - b) * 0.25; const v = a * (1.6 + 0.8 * Math.sin(t * 2 + 1)) + b * 0.12 * (1 + Math.sin(t * 5)); if (i >= long) out[i - long] = v; else if (i > long - RATE) void 0; }
  for (let i = 0; i < RATE; i++) { const k = i / RATE; out[long - RATE + i] = out[long - RATE + i]! * (1 - k) + out[0]! * k; }
  return gen.sound({ rate: RATE, samples: out });
});
interface Piece { root: number; bars: number; beat: number; chords: readonly (readonly number[])[]; tune: readonly number[]; drum: number; bow: number }
const pieces: Record<"shore" | "night" | "old", Piece> = {
  // A shanty in slow three, and the same tune in a hurry.
  shore: { root: 146.8, bars: 16, beat: 0.52, chords: [[0, 7, 16], [-3, 4, 12], [-7, 5, 9], [-5, 2, 11]], tune: [0, 4, 7, 9, 7, 4, 2, 4, 0, -3, 0, 2, 4, 2, 0, -5], drum: 0.15, bow: 0.9 },
  night: { root: 146.8, bars: 16, beat: 0.36, chords: [[0, 7, 15], [-4, 3, 12], [-2, 5, 10], [-5, 2, 7]], tune: [0, 3, 7, 10, 7, 3, 2, 3, 0, -2, 0, 3, 5, 3, 2, -5], drum: 0.8, bow: 0.7 },
  old: { root: 110, bars: 16, beat: 0.31, chords: [[0, 7, 12], [1, 8, 13], [0, 7, 15], [-2, 5, 10]], tune: [0, 1, 3, 7, 8, 7, 3, 1, 0, -2, 0, 1, 3, 1, 0, -5], drum: 1, bow: 0.9 },
};
const compose = (p: Piece) => {
  const bar = 3 * p.beat, length = Math.round(p.bars * bar * RATE), out = new Float32Array(length), dice = new SeededRng(p.bars * 31 + Math.round(p.root)), note = (half: number) => p.root * 2 ** (half / 12);
  const add = (at: number, seconds: number, wave: (t: number) => number) => { const from = Math.round(at * RATE); for (let i = 0; i < seconds * RATE; i++) out[(from + i) % length]! += wave(i / RATE); };
  for (let b = 0; b < p.bars; b++) {
    const chord = p.chords[Math.floor(b / 2) % p.chords.length]!;
    // Squeezed chords on the second and third beat, a bass on the first.
    add(b * bar, bar, (t) => (Math.sin(TAU * note(chord[0]! - 12) * t) + 0.3 * Math.sin(TAU * note(chord[0]! - 12) * 2 * t)) * Math.exp(-t * 2) * 0.16);
    for (const beat of [1, 2]) for (const n of chord) add((b * 3 + beat) * p.beat, p.beat * 0.8, (t) => reed(t, note(n)) * arch(t, p.beat * 0.8) * 0.022);
    if (p.drum) for (const [k, at] of [0, 1.5, 2].entries()) if (k === 0 || p.drum > 0.5) add((b * 3 + at) * p.beat, 0.4, (t) => thud(t, k ? 90 : 62, 10) * 0.3 * p.drum * (k ? 0.5 : 1));
    for (let e = 0; e < 3; e++) {
      if (b % 4 === 3 && e > 0) continue;
      const half = p.tune[(b * 3 + e) % p.tune.length]! + (b >= p.bars / 2 && dice.next() < 0.4 ? 12 : 0) + 12, long = p.beat * (b % 4 === 3 ? 2.6 : 0.95), f = note(half);
      add((b * 3 + e) * p.beat, long + 0.1, (t) => reed(t * (1 + 0.0004 * Math.sin(TAU * 5.5 * t)), f) * Math.min(1, t * 14) * Math.min(1, Math.max(0, long + 0.1 - t) * 10) * 0.05 * p.bow);
    }
  }
  let kept = 0; for (let i = 0; i < length; i++) { kept += (out[i]! - kept) * 0.42; out[i] = Math.max(-1, Math.min(1, kept)); }
  return gen.sound({ rate: RATE, samples: out });
};
const music = { shore: defineAsset("music.shore", () => compose(pieces.shore)), night: defineAsset("music.night", () => compose(pieces.night)), old: defineAsset("music.old", () => compose(pieces.old)) };
let song: ReturnType<StepContext["playSound"]> | undefined, playing = "", wind: typeof song;
export function sing(ctx: StepContext, name: keyof typeof music, rough: number): void {
  wind ??= ctx.playSound(storm, { bus: "effects", loop: true, gain: 0.5, priority: 9 }); ctx.setSound(wind, { gain: rough });
  if (name === playing) return;
  if (song) ctx.stopSound(song, { fadeOut: 1.2 });
  song = ctx.playSound(music[name], { bus: "music", loop: true, fadeIn: 1.2, priority: 10 }); playing = name;
}
