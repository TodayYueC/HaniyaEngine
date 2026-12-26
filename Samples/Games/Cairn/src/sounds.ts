// Sounds and music, made of numbers when the game is built.
import { defineAsset, gen, SeededRng, type StepContext, type Vec3 } from "@haniya/engine";
import type { Place } from "./land";

const RATE = 24000, TAU = Math.PI * 2;
const made = (key: string, seconds: number, wave: (t: number, r: () => number) => number, soft = 1) => defineAsset(`sound.${key}`, () => {
  const rng = new SeededRng(BigInt(key.length * 977 + key.charCodeAt(0))), r = () => rng.next() * 2 - 1; let kept = 0;
  return gen.sound({ rate: RATE, samples: Float32Array.from({ length: Math.round(seconds * RATE) }, (_, i) => { const v = wave(i / RATE, r); kept += (v - kept) * soft; return Math.max(-1, Math.min(1, kept)); }) });
});
const bell = (t: number, f: number, fade: number) => (Math.sin(TAU * f * t) + 0.4 * Math.sin(TAU * f * 2.76 * t) + 0.2 * Math.sin(TAU * f * 5.4 * t)) * Math.exp(-t * fade) * Math.min(1, t * 400);
const hit = (t: number, f: number, fade: number) => Math.sin(TAU * (f * t + f * 0.03 * (1 - Math.exp(-t * 40)))) * Math.exp(-t * fade);
const sounds = {
  swing: made("swing", 0.26, (t, r) => r() * Math.sin(Math.PI * Math.min(1, t / 0.24)) ** 2 * 0.7, 0.22), heavy: made("heavy", 0.42, (t, r) => r() * Math.sin(Math.PI * Math.min(1, t / 0.4)) ** 2, 0.13),
  cut: made("cut", 0.32, (t, r) => r() * Math.exp(-t * 30) * 0.7 + bell(t, 1180, 16) * 0.22 + hit(t, 120, 22) * 0.6), clang: made("clang", 0.8, (t, r) => r() * Math.exp(-t * 60) * 0.5 + bell(t, 640, 7) * 0.3 + bell(t, 987, 9) * 0.18),
  hurt: made("hurt", 0.35, (t, r) => hit(t, 95, 14) * 0.9 + r() * Math.exp(-t * 26) * 0.4, 0.6), gone: made("gone", 0.9, (t, r) => (r() * 0.5 + bell(t, 1500 - 700 * t, 5) * 0.3) * Math.exp(-t * 4.5), 0.6),
  roll: made("roll", 0.34, (t, r) => r() * Math.sin(Math.PI * Math.min(1, t / 0.33)) * 0.5, 0.1), step: made("step", 0.12, (t, r) => (hit(t, 85, 50) * 0.5 + r() * Math.exp(-t * 55) * 0.35), 0.3), snow: made("snowstep", 0.16, (t, r) => r() * Math.exp(-t * 28) * (0.5 + 0.5 * Math.sin(t * 900)) * 0.4, 0.5),
  drink: made("drink", 0.9, (t) => bell(t, 392 + 200 * t, 3) * 0.2 + (t > 0.3 ? bell(t - 0.3, 784, 4) * 0.2 : 0)), soul: made("soul", 0.8, (t) => bell(t, 1046, 5) * 0.12 + (t > 0.09 ? bell(t - 0.09, 1568, 5) * 0.12 : 0)),
  fire: made("fire", 2.2, (t, r) => r() * Math.exp(-t * 1.5) * 0.4 + [220, 330, 440, 554].reduce((s, f, n) => s + (t > n * 0.12 ? bell(t - n * 0.12, f, 1.8) * 0.12 : 0), 0), 0.5), stone: made("stone", 2.6, (t) => [147, 220, 294, 440, 587].reduce((s, f, n) => s + (t > n * 0.2 ? bell(t - n * 0.2, f, 1.3) * 0.15 : 0), 0)),
  grind: made("grind", 2.4, (t, r) => r() * (0.6 + 0.4 * Math.sin(t * 31)) * Math.sin(Math.PI * Math.min(1, t / 2.4)) * 0.8, 0.05), slam: made("slam", 1.1, (t, r) => hit(t, 48, 5) * 0.95 + r() * Math.exp(-t * 9) * 0.6, 0.35), wood: made("wood", 0.5, (t, r) => hit(t, 170, 20) * 0.6 + r() * Math.exp(-t * 24) * 0.5, 0.5),
  roar: made("roar", 2, (t, r) => (Math.sin(TAU * 52 * t + 7 * Math.sin(TAU * 6 * t)) + 0.7 * Math.sin(TAU * 79 * t + 9 * Math.sin(TAU * 9.3 * t)) + r() * 0.4) * 0.42 * Math.sin(Math.PI * Math.min(1, t / 2)), 0.5), cast: made("cast", 0.8, (t) => Math.sin(TAU * (300 * t + 420 * t * t)) * Math.sin(Math.PI * Math.min(1, t / 0.8)) * 0.2 + bell(t, 1900, 9) * 0.06),
  shatter: made("shatter", 0.7, (t, r) => r() * Math.exp(-t * 18) * 0.4 + [2100, 2750, 3300].reduce((s, f, n) => s + bell(Math.max(0, t - n * 0.03), f, 12) * 0.1, 0)), choose: made("choose", 0.1, (t) => bell(t, 720, 34) * 0.18), beacon: made("beacon", 5, (t, r) => [110, 165, 220, 277, 330, 440, 554].reduce((s, f, n) => s + (t > n * 0.25 ? bell(t - n * 0.25, f, 0.7) * 0.13 : 0), 0) + r() * 0.1 * Math.exp(-t)),
} as const;
export type SoundName = keyof typeof sounds;
let ear: Vec3 = [0, 0, 0];
export const listen = (at: Vec3): void => { ear = at; };
/** Quieter with the distance from the hero; without a place as loud as it is. */
export function play(ctx: StepContext, name: SoundName, at?: Vec3, gain = 1): void {
  const loud = at ? gain / (1 + (Math.hypot(at[0] - ear[0], at[1] - ear[1], at[2] - ear[2]) / 9) ** 2) : gain;
  if (loud > 0.02) ctx.playSound(sounds[name], { bus: "effects", gain: loud, rate: 0.94 + ctx.random("sound") * 0.12 });
}

interface Piece { root: number; chords: readonly (readonly number[])[]; scale: readonly number[]; beat: number; seed: number; bars: number; drum: number; pluck: number }
const pieces: Record<Place["name"] | "warden", Piece> = {
  vale: { root: 98, chords: [[0, 7, 16], [5, 12, 21], [9, 16, 24], [7, 14, 19]], scale: [0, 2, 4, 7, 9], beat: 0.62, seed: 5, bars: 16, drum: 0, pluck: 1 },
  barrow: { root: 73.4, chords: [[0, 7, 15], [1, 8, 13], [0, 7, 12], [-2, 5, 10]], scale: [0, 1, 3, 7, 8], beat: 0.9, seed: 12, bars: 12, drum: 0.25, pluck: 0.45 },
  summit: { root: 82.4, chords: [[0, 7, 14], [-4, 3, 15], [3, 10, 19], [-2, 5, 14]], scale: [0, 2, 3, 7, 10], beat: 0.75, seed: 31, bars: 16, drum: 0.2, pluck: 0.7 },
  warden: { root: 73.4, chords: [[0, 7, 12], [0, 8, 15], [-2, 5, 13], [1, 8, 13]], scale: [0, 1, 3, 5, 7], beat: 0.36, seed: 44, bars: 24, drum: 1, pluck: 0.6 },
};
const compose = (p: Piece) => {
  const bar = 4 * p.beat, length = Math.round(p.bars * bar * RATE), out = new Float32Array(length), dice = new SeededRng(BigInt(p.seed)), mix = (at: number, seconds: number, wave: (t: number) => number) => { const from = Math.round(at * RATE); for (let i = 0; i < seconds * RATE; i++) out[(from + i) % length]! += wave(i / RATE); };
  let step = 6;
  for (let b = 0; b < p.bars; b++) {
    const chord = p.chords[b % p.chords.length]!;
    for (const [n, half] of chord.entries()) { const f = p.root * 2 ** (half / 12); mix(b * bar, bar + 1.4, (t) => { const swell = Math.min(1, t / 0.9) * Math.min(1, Math.max(0, bar + 1.4 - t)), w = TAU * f * t; return (Math.sin(w) + 0.5 * Math.sin(w * 1.003 + n) + 0.28 * Math.sin(w * 2.002) + 0.12 * Math.sin(w * 3.001)) * 0.036 * swell; }); }
    if (p.drum) for (const [k, at] of [0, 1.5, 2, 3, 3.5].entries()) if (p.drum > 0.5 || k === 0) mix((b * 4 + at) * p.beat, 0.7, (t) => (Math.sin(TAU * (52 * t + 1.4 * (1 - Math.exp(-t * 30)))) * Math.exp(-t * 7)) * 0.34 * p.drum * (k % 2 ? 0.6 : 1));
    for (let e = 0; e < 8; e++) {
      if (dice.next() > (b % 8 < 6 ? 0.5 : 0.28) * p.pluck + 0.08) continue;
      step = Math.max(3, Math.min(14, step + Math.round((dice.next() - 0.5) * 4.6)));
      const f = p.root * 2 * 2 ** ((p.scale[step % 5]! + 12 * Math.floor(step / 5)) / 12), at = (b * 4 + e / 2) * p.beat;
      for (const [late, loud] of [[0, 0.062], [p.beat * 0.75, 0.026], [p.beat * 1.5, 0.012]] as const) mix(at + late, 2.2, (t) => (Math.sin(TAU * f * t) + 0.5 * Math.sin(TAU * f * 2 * t) * Math.exp(-t * 4) + 0.25 * Math.sin(TAU * f * 3 * t) * Math.exp(-t * 8)) * Math.exp(-t * 2.6) * Math.min(1, t * 150) * loud);
    }
  }
  return gen.sound({ rate: RATE, samples: out });
};
const music = { vale: defineAsset("music.vale", () => compose(pieces.vale)), barrow: defineAsset("music.barrow", () => compose(pieces.barrow)), summit: defineAsset("music.summit", () => compose(pieces.summit)), warden: defineAsset("music.warden", () => compose(pieces.warden)) };
let song: ReturnType<StepContext["playSound"]> | undefined, playing = "";
export function sing(ctx: StepContext, name: keyof typeof music): void {
  if (name === playing) return;
  if (song) ctx.stopSound(song, { fadeOut: 1.6 });
  song = ctx.playSound(music[name], { bus: "music", loop: true, fadeIn: name === "warden" ? 0.3 : 2.5, priority: 10 }); playing = name;
}
