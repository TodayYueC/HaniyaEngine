const VERSION = 1, FILE = "glimmer.json";
const progress = { settings: { language: "", music: 0.7, effects: 0.8, fullscreen: false }, journey: null, ready: false };
const newJourney = () => ({ level: 0, crystals: [], seconds: 0, falls: 0, done: false });
let reading, writing, wanted = false;
const save = () => {
  wanted = true;
};
function files(ctx) {
  if (ctx.tick === 0n) reading = ctx.files.readText(FILE);
  if (reading && reading.state !== "waiting") {
    if (reading.state === "failed") {
      if (reading.error.code !== "missing") console.log(`${FILE}: ${reading.error.message}`);
    } else try {
      const kept = JSON.parse(reading.value);
      if (kept.version !== VERSION) throw new Error(`version ${kept.version}`);
      Object.assign(progress.settings, kept.settings);
      progress.journey = kept.journey;
    } catch (e) {
      console.log(`${FILE} cannot be used and is kept as ${FILE}.old: ${e.message}`);
      ctx.files.write(`${FILE}.old`, reading.value);
    }
    reading = void 0;
    progress.ready = true;
    applySettings(ctx);
  }
  if (writing && writing.state !== "waiting") {
    if (writing.state === "failed") console.log(`${FILE} was not saved: ${writing.error.message}`);
    writing = void 0;
  }
  if (wanted && !writing && progress.ready) {
    wanted = false;
    writing = ctx.files.write(FILE, JSON.stringify({ version: VERSION, settings: progress.settings, journey: progress.journey }));
  }
}
function applySettings(ctx) {
  ctx.setBus("music", { gain: progress.settings.music, fade: 0.1 });
  ctx.setBus("effects", { gain: progress.settings.effects });
  ctx.setWindow({ fullscreen: progress.settings.fullscreen });
}
export {
  applySettings,
  files,
  newJourney,
  progress,
  save
};
