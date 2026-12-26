const kept = {
  settings: { language: "", music: 0.7, effects: 0.8, quality: 2, fullscreen: false },
  journey: null,
  /** Most ships that came home in three nights. */
  best: 0,
  address: "",
  /** Who this is, for hosts. */
  key: "",
  ready: false
};
const VERSION = 1, FILE = "skerry.json";
let reading, writing, wanted = false;
const save = () => {
  wanted = true;
};
function files(ctx, changed) {
  if (ctx.tick === 0n) reading = ctx.files.readText(FILE);
  if (reading && reading.state !== "waiting") {
    if (reading.state === "failed") {
      if (reading.error.code !== "missing") console.log(`${FILE}: ${reading.error.message}`);
    } else try {
      const { version, ...file } = JSON.parse(reading.value);
      if (version !== VERSION) throw new Error(`version ${version}`);
      Object.assign(kept, file, { settings: { ...kept.settings, ...file.settings } });
    } catch (e) {
      console.log(`${FILE} cannot be used and is kept as ${FILE}.old: ${e.message}`);
      ctx.files.write(`${FILE}.old`, reading.value);
    }
    if (!kept.key) {
      kept.key = Array.from({ length: 4 }, () => Math.floor(ctx.random("key") * 2 ** 24).toString(36)).join("") + Date.now().toString(36);
      save();
    }
    reading = void 0;
    kept.ready = true;
    changed();
  }
  if (writing && writing.state !== "waiting") {
    if (writing.state === "failed") console.log(`${FILE} was not saved: ${writing.error.message}`);
    writing = void 0;
  }
  if (wanted && !writing && kept.ready) {
    wanted = false;
    const { settings, journey, best, address, key } = kept;
    writing = ctx.files.write(FILE, JSON.stringify({ version: VERSION, settings, journey, best, address, key }));
  }
}
export {
  files,
  kept,
  save
};
