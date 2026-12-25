// What stays when the game is closed: how far one got, and the settings. A file that cannot be read is kept under another name.
import type { FileProblem, Pending, StepContext } from "@haniya/engine";

export interface Settings { language: "" | "en" | "zh"; music: number; effects: number; fullscreen: boolean }
export interface Journey { level: number; /** Crystals found, "level/number". */ crystals: string[]; seconds: number; falls: number; done: boolean }
const VERSION = 1, FILE = "glimmer.json";
export const progress: { settings: Settings; journey: Journey | null; ready: boolean } = { settings: { language: "", music: 0.7, effects: 0.8, fullscreen: false }, journey: null, ready: false };
export const newJourney = (): Journey => ({ level: 0, crystals: [], seconds: 0, falls: 0, done: false });

let reading: Pending<string, FileProblem> | undefined, writing: Pending<void, FileProblem> | undefined, wanted = false;
export const save = (): void => { wanted = true; };

export function files(ctx: StepContext): void {
  if (ctx.tick === 0n) reading = ctx.files.readText(FILE);
  if (reading && reading.state !== "waiting") {
    if (reading.state === "failed") { if (reading.error.code !== "missing") console.log(`${FILE}: ${reading.error.message}`); }
    else try {
      const kept = JSON.parse(reading.value) as { version: number; settings: Settings; journey: Journey | null };
      if (kept.version !== VERSION) throw new Error(`version ${kept.version}`);
      Object.assign(progress.settings, kept.settings);
      progress.journey = kept.journey;
    } catch (e) {
      console.log(`${FILE} cannot be used and is kept as ${FILE}.old: ${(e as Error).message}`);
      ctx.files.write(`${FILE}.old`, reading.value);
    }
    reading = undefined;
    progress.ready = true;
    applySettings(ctx);
  }
  if (writing && writing.state !== "waiting") {
    if (writing.state === "failed") console.log(`${FILE} was not saved: ${writing.error.message}`);
    writing = undefined;
  }
  if (wanted && !writing && progress.ready) {
    wanted = false;
    writing = ctx.files.write(FILE, JSON.stringify({ version: VERSION, settings: progress.settings, journey: progress.journey }));
  }
}
export function applySettings(ctx: StepContext): void {
  ctx.setBus("music", { gain: progress.settings.music, fade: 0.1 });
  ctx.setBus("effects", { gain: progress.settings.effects });
  ctx.setWindow({ fullscreen: progress.settings.fullscreen });
}
