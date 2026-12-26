// What this computer keeps: settings, how far the nights were won, and where one played together last. A file that cannot be read is kept under another name.
import type { FileProblem, Pending, StepContext } from "@haniya/engine";
import type { State } from "./state";

export interface Settings { language: "" | "en" | "zh"; music: number; effects: number; quality: 0 | 1 | 2; fullscreen: boolean }
export interface Journey { night: number; gifts: State["gifts"]; home: number }
export const kept = { settings: { language: "", music: 0.7, effects: 0.8, quality: 2, fullscreen: false } as Settings, journey: null as Journey | null, /** Most ships that came home in three nights. */ best: 0, address: "", /** Who this is, for hosts. */ key: "", ready: false };
const VERSION = 1, FILE = "skerry.json";
let reading: Pending<string, FileProblem> | undefined, writing: Pending<void, FileProblem> | undefined, wanted = false;
export const save = (): void => { wanted = true; };
export function files(ctx: StepContext, changed: () => void): void {
  if (ctx.tick === 0n) reading = ctx.files.readText(FILE);
  if (reading && reading.state !== "waiting") {
    if (reading.state === "failed") { if (reading.error.code !== "missing") console.log(`${FILE}: ${reading.error.message}`); }
    else try {
      const { version, ...file } = JSON.parse(reading.value) as { version: number } & Omit<typeof kept, "ready">;
      if (version !== VERSION) throw new Error(`version ${version}`);
      Object.assign(kept, file, { settings: { ...kept.settings, ...file.settings } });
    } catch (e) { console.log(`${FILE} cannot be used and is kept as ${FILE}.old: ${(e as Error).message}`); ctx.files.write(`${FILE}.old`, reading.value); }
    if (!kept.key) { kept.key = Array.from({ length: 4 }, () => Math.floor(ctx.random("key") * 2 ** 24).toString(36)).join("") + Date.now().toString(36); save(); }
    reading = undefined; kept.ready = true; changed();
  }
  if (writing && writing.state !== "waiting") { if (writing.state === "failed") console.log(`${FILE} was not saved: ${writing.error.message}`); writing = undefined; }
  if (wanted && !writing && kept.ready) { wanted = false; const { settings, journey, best, address, key } = kept; writing = ctx.files.write(FILE, JSON.stringify({ version: VERSION, settings, journey, best, address, key })); }
}
