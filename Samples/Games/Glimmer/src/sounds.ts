// All sounds are made of numbers when the game is built: short ones for what happens, and a piece of music for each cave.
import { defineAsset, gen, SeededRng, type StepContext } from "@haniya/engine";
import type { Place } from "./ground";

const RATE = 24000, TAU = Math.PI * 2;
const made = (key: string, seconds: number, wave: (t: number, i: number) => number) => defineAsset(`sound.${key}`, () => gen.sound({ rate: RATE, samples: Float32Array.from({ length: Math.round(seconds * RATE) }, (_, i) => wave(i / RATE, i)) }));
const rough = (seed: number) => { const rng = new SeededRng(BigInt(seed)); return () => rng.next() * 2 - 1; };
const bell = (t: number, f: number, fade: number) => (Math.sin(TAU * f * t) + 0.4 * Math.sin(TAU * f * 2.01 * t) + 0.15 * Math.sin(TAU * f * 3.9 * t)) * Math.exp(-t * fade) * Math.min(1, t * 300);
/** Glides from one pitch to another. */
const glide = (t: number, from: number, to: number, seconds: number) => Math.sin(TAU * (from * t + ((to - from) * t * t) / (2 * seconds)));

const sounds = {
  jump: made("jump", 0.16, (t) => glide(t, 260, 620, 0.16) * 0.25 * Math.exp(-t * 9)),
  land: (() => { return made("land", 0.12, (t) => Math.sin(TAU * 70 * t) * Math.exp(-t * 34) * 0.6); })(),
  step: made("step", 0.05, (t, i) => ((i * 7919) % 13 / 6.5 - 1) * Math.exp(-t * 110) * 0.09),
  throw: made("throw", 0.2, (t) => glide(t, 900, 420, 0.2) * 0.16 * Math.exp(-t * 12)),
  crystal: made("crystal", 0.7, (t) => bell(t, 1175, 7) * 0.16 + (t > 0.07 ? bell(t - 0.07, 1760, 6) * 0.16 : 0)),
  lantern: made("lantern", 1.6, (t) => [392, 494, 587, 784].reduce((sum, f, n) => sum + (t > n * 0.09 ? bell(t - n * 0.09, f, 2.6) * 0.13 : 0), 0)),
  hurt: made("hurt", 0.3, (t) => glide(t, 330, 90, 0.3) * 0.4 * Math.exp(-t * 6)),
  gone: made("gone", 0.35, (t) => (glide(t, 520, 60, 0.35) + 0.5 * glide(t, 800, 90, 0.35)) * 0.25 * Math.exp(-t * 7)),
  door: made("door", 0.5, (t) => Math.sin(TAU * 58 * t) * Math.sin(TAU * 9 * t) * 0.5 * Math.exp(-t * 3)),
  gate: made("gate", 2.4, (t) => [262, 330, 392, 523, 659].reduce((sum, f, n) => sum + (t > n * 0.13 ? bell(t - n * 0.13, f, 1.5) * 0.12 : 0), 0)),
  roar: made("roar", 1.2, (t) => (Math.sin(TAU * 62 * t + 6 * Math.sin(TAU * 7 * t)) + 0.6 * Math.sin(TAU * 41 * t + 9 * Math.sin(TAU * 11 * t))) * 0.4 * Math.sin(Math.PI * Math.min(1, t / 1.2))),
  choose: made("choose", 0.08, (t) => bell(t, 880, 40) * 0.16),
} as const;
export type SoundName = keyof typeof sounds;
export const play = (ctx: StepContext, name: SoundName, gain = 1): void => void ctx.playSound(sounds[name], { bus: "effects", gain, rate: 0.96 + ctx.random("sound") * 0.08 });

// 16 bars of slow chords with a melody over them that wanders over the notes of a scale, the same at every build.
interface Piece { root: number; scale: readonly number[]; chords: readonly number[]; beat: number; seed: number; low: number }
const pieces: Record<Place, Piece> = {
  moss: { root: 146.8, scale: [0, 2, 3, 7, 9], chords: [0, 5, 3, 7], beat: 0.5, seed: 4, low: 0.5 },
  works: { root: 130.8, scale: [0, 2, 4, 7, 9], chords: [0, 9, 5, 7], beat: 0.42, seed: 9, low: 0.8 },
  heart: { root: 110, scale: [0, 1, 5, 7, 8], chords: [0, 1, 8, 7], beat: 0.4, seed: 21, low: 1.2 },
};
const compose = (p: Piece) => {
  const bars = 16, length = Math.round(bars * 4 * p.beat * RATE), out = new Float32Array(length), dice = rough(p.seed);
  const add = (at: number, seconds: number, wave: (t: number) => number) => {
    const from = Math.round(at * RATE);
    for (let i = 0; i < seconds * RATE; i++) out[(from + i) % length]! += wave(i / RATE);  // What rings over the end is heard at the beginning, so that it goes round.
  };
  let step = 5;
  for (let bar = 0; bar < bars; bar++) {
    const at = bar * 4 * p.beat, chord = p.root * 2 ** (p.chords[bar % 4]! / 12);
    for (const [n, half] of [0, 7, 12].entries()) add(at, 4 * p.beat + 1, (t) => {
      const f = (chord / 2) * 2 ** (half / 12), swell = Math.min(1, t * 1.6) * Math.min(1, Math.max(0, 4 * p.beat + 1 - t));
      return (Math.sin(TAU * f * t) + 0.35 * Math.sin(TAU * f * 2.004 * t + n)) * 0.055 * swell;
    });
    for (let beat = 0; beat < 4; beat++) if (beat % 2 === 0 || p.low > 0.7) add(at + beat * p.beat, 0.7, (t) => Math.sin(TAU * (chord / 4) * t) * Math.exp(-t * 5) * 0.16 * p.low * Math.min(1, t * 200));
    for (let eighth = 0; eighth < 8; eighth++) {
      if (dice() > (bar % 8 < 4 ? -0.1 : 0.25)) continue;
      step = Math.max(2, Math.min(12, step + Math.round(dice() * 2.4)));
      const f = p.root * 2 ** ((p.scale[step % 5]! + 12 * Math.floor(step / 5)) / 12);
      add(at + eighth * p.beat / 2, 1.8, (t) => bell(t, f, 3.2) * 0.075);
      add(at + eighth * p.beat / 2 + p.beat * 0.75, 1.5, (t) => bell(t, f, 3.6) * 0.022);
    }
  }
  return gen.sound({ rate: RATE, samples: out });
};
export const music: Record<Place, ReturnType<typeof defineAsset>> = { moss: defineAsset("music.moss", () => compose(pieces.moss)), works: defineAsset("music.works", () => compose(pieces.works)), heart: defineAsset("music.heart", () => compose(pieces.heart)) };
