const game = {
  stage: "title",
  since: 0,
  paused: false,
  /** 0 is seen, 1 is dark. */
  dark: 1,
  said: "",
  saying: 0,
  shake: 0,
  /** Seconds that everything stands still after a hit. */
  still: 0,
  go(stage) {
    this.stage = stage;
    this.since = 0;
  },
  say(what, seconds = 4) {
    this.said = what;
    this.saying = seconds;
  }
};
const newJourney = () => ({ place: "vale", hearth: -1, embers: 0, vigor: 0, might: 0, flasks: 3, done: [], lit: [], seconds: 0, falls: 0, felled: 0, over: false });
const kept = { settings: { language: "", music: 0.7, effects: 0.8, quality: 2, fullscreen: false, speed: 1 }, journey: null, ready: false };
const journey = () => kept.journey;
const did = (what) => journey().done.includes(what);
const doFor = (what) => {
  if (!did(what)) journey().done.push(what);
  save();
};
const VERSION = 1, FILE = "cairn.json";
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
      const file = JSON.parse(reading.value);
      if (file.version !== VERSION) throw new Error(`version ${file.version}`);
      Object.assign(kept.settings, file.settings);
      kept.journey = file.journey;
    } catch (e) {
      console.log(`${FILE} cannot be used and is kept as ${FILE}.old: ${e.message}`);
      ctx.files.write(`${FILE}.old`, reading.value);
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
    writing = ctx.files.write(FILE, JSON.stringify({ version: VERSION, settings: kept.settings, journey: kept.journey }));
  }
}
const flat = (a, b) => Math.hypot(a[0] - b[0], a[2] - b[2]);
const turnTo = (from, to) => Math.atan2(Math.sin(to - from), Math.cos(to - from));
const ahead = (yaw) => [Math.sin(yaw), 0, Math.cos(yaw)];
export {
  ahead,
  did,
  doFor,
  files,
  flat,
  game,
  journey,
  kept,
  newJourney,
  save,
  turnTo
};
