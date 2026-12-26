// How far the journey is, and what is kept of it on disk. A file that cannot be read is kept under another name.
import type { FileProblem, Pending, StepContext, Vec3 } from "@haniya/engine";

export type Stage = "title" | "playing" | "resting" | "fallen" | "moving" | "ending" | "end";
export type Said = "" | "hearth" | "stone" | "door" | "bridge" | "shut" | "open" | "flask" | "warden" | "spared";
export const game = {
  stage: "title" as Stage, since: 0, paused: false, /** 0 is seen, 1 is dark. */ dark: 1,
  said: "" as Said, saying: 0, shake: 0, /** Seconds that everything stands still after a hit. */ still: 0,
  go(stage: Stage): void { this.stage = stage; this.since = 0; },
  say(what: Said, seconds = 4): void { this.said = what; this.saying = seconds; },
};
export type PlaceName = "vale" | "barrow" | "summit";
export interface Settings { language: "" | "en" | "zh"; music: number; effects: number; quality: 0 | 1 | 2 | 3; fullscreen: boolean; speed: number }
export interface Journey {
  place: PlaceName; /** The fire where one wakes; -1 is where one came in. */ hearth: number; embers: number; vigor: number; might: number; flasks: number;
  /** What was done for good: "bridge", "stone0", "hall", "chest" ... */ done: string[]; lit: string[]; seconds: number; falls: number; felled: number; over: boolean;
}
export const newJourney = (): Journey => ({ place: "vale", hearth: -1, embers: 0, vigor: 0, might: 0, flasks: 3, done: [], lit: [], seconds: 0, falls: 0, felled: 0, over: false });
export const kept: { settings: Settings; journey: Journey | null; ready: boolean } = { settings: { language: "", music: 0.7, effects: 0.8, quality: 2, fullscreen: false, speed: 1 }, journey: null, ready: false };
export const journey = (): Journey => kept.journey!;
export const did = (what: string): boolean => journey().done.includes(what);
export const doFor = (what: string): void => { if (!did(what)) journey().done.push(what); save(); };

const VERSION = 1, FILE = "cairn.json";
let reading: Pending<string, FileProblem> | undefined, writing: Pending<void, FileProblem> | undefined, wanted = false;
export const save = (): void => { wanted = true; };
export function files(ctx: StepContext, changed: () => void): void {
  if (ctx.tick === 0n) reading = ctx.files.readText(FILE);
  if (reading && reading.state !== "waiting") {
    if (reading.state === "failed") { if (reading.error.code !== "missing") console.log(`${FILE}: ${reading.error.message}`); }
    else try {
      const file = JSON.parse(reading.value) as { version: number; settings: Settings; journey: Journey | null };
      if (file.version !== VERSION) throw new Error(`version ${file.version}`);
      Object.assign(kept.settings, file.settings); kept.journey = file.journey;
    } catch (e) { console.log(`${FILE} cannot be used and is kept as ${FILE}.old: ${(e as Error).message}`); ctx.files.write(`${FILE}.old`, reading.value); }
    reading = undefined; kept.ready = true; changed();
  }
  if (writing && writing.state !== "waiting") { if (writing.state === "failed") console.log(`${FILE} was not saved: ${writing.error.message}`); writing = undefined; }
  if (wanted && !writing && kept.ready) { wanted = false; writing = ctx.files.write(FILE, JSON.stringify({ version: VERSION, settings: kept.settings, journey: kept.journey })); }
}
export const flat = (a: Vec3, b: Vec3): number => Math.hypot(a[0] - b[0], a[2] - b[2]);
/** The shortest turn from one angle to another. */
export const turnTo = (from: number, to: number): number => Math.atan2(Math.sin(to - from), Math.cos(to - from));
/** Where somebody looks who is turned by this angle. */
export const ahead = (yaw: number): Vec3 => [Math.sin(yaw), 0, Math.cos(yaw)];
