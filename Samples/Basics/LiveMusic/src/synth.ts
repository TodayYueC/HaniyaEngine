// A small band: only numbers in and out. Every beat it is told how wild the game is, and makes up what comes next.
import { SeededRng } from "@haniya/engine";

export const RATE = 48000;
const scale = [0, 3, 5, 7, 10];  // Minor pentatonic: whatever is played together sounds good.
const pitch = (step: number) => 110 * 2 ** ((scale[((step % 5) + 5) % 5]! + 12 * Math.floor(step / 5)) / 12);

interface Note { frequency: number; at: number; length: number; loud: number; pan: number; kind: "bass" | "pluck" | "drum" }

export class Band {
  /** Notes begun so far, for whoever wants to show them. */
  played = 0;
  #rng: SeededRng;
  #time = 0; #nextEighth = 0; #eighth = 0; #melody = 7;
  #notes: Note[] = [];
  constructor(seed: number) { this.#rng = new SeededRng(seed); }

  #compose(wild: number): void {
    const add = (note: Omit<Note, "at">) => { this.#notes.push({ ...note, at: this.#nextEighth }); this.played++; };
    const beat = this.#eighth % 8, bar = Math.floor(this.#eighth / 8) % 4;
    if (beat === 0 || (beat === 5 && wild > 0.4)) add({ frequency: pitch([0, -2, -4, -1][bar]!) / 2, length: 0.9, loud: 0.3, pan: 0, kind: "bass" });
    if (this.#rng.bool(0.35 + 0.6 * wild)) {
      this.#melody = Math.min(14, Math.max(4, this.#melody + this.#rng.int(-2, 2)));
      add({ frequency: pitch(this.#melody), length: 0.7, loud: 0.16, pan: this.#rng.float(-0.7, 0.7), kind: "pluck" });
    }
    if (wild > 0.25 && (beat % 4 === 0 || this.#rng.bool(wild * 0.4))) add({ frequency: 55, length: 0.25, loud: 0.35 * wild + 0.1, pan: 0, kind: "drum" });
    this.#eighth++;
    this.#nextEighth += 0.26 - 0.1 * wild;
  }

  /** The next samples, left and right in turn. */
  next(frames: number, wild: number): Float32Array {
    const out = new Float32Array(frames * 2);
    while (this.#nextEighth < this.#time + frames / RATE) this.#compose(wild);
    for (const note of this.#notes) {
      const left = Math.cos((note.pan + 1) * 0.7854), right = Math.sin((note.pan + 1) * 0.7854), turn = 2 * Math.PI * note.frequency;
      const first = Math.max(0, Math.ceil((note.at - this.#time) * RATE)), last = Math.min(frames, Math.floor((note.at + note.length - this.#time) * RATE));
      for (let i = first; i < last; i++) {
        const t = this.#time + i / RATE - note.at, fade = Math.min(1, t * 200) * (1 - t / note.length) ** 2;
        const wave = note.kind === "drum" ? Math.sin(turn * t + 9 * Math.exp(-t * 30))
          : note.kind === "bass" ? Math.sin(turn * t) + 0.4 * Math.sin(2 * turn * t)
          : Math.sin(turn * t + 1.5 * Math.exp(-t * 6) * Math.sin(2 * turn * t));
        const s = wave * fade * note.loud;
        out[i * 2]! += s * left;
        out[i * 2 + 1]! += s * right;
      }
    }
    this.#time += frames / RATE;
    this.#notes = this.#notes.filter((n) => n.at + n.length > this.#time);
    return out;
  }
}
