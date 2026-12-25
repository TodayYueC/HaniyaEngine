// Everybody and everything that is not ground.
import { defineAsset } from "@haniya/engine";
import { sprites } from "@haniya/2d-kit";
import { drawn, lit, lumps, mix, noise, paint, rgb } from "./pixels";

const head = `
  ................
  .....KKKKKK.....
  ....KHHHHHHK....
  ...KHhhHHHHHK...
  ..KKHhHHHHHHK...
  ..KHHHHSSSSSK...
  ..KHHHSSESSEK...
  ..KKHHSSESSEK...
  ...KHHSSSSSsK...`;
const body = `
  ....KCCCCCCKKK..
  ...KCCcCCCCKLLK.
  ...KCCcCCCSSLlLK
  ...KCCCCCCCKLLK.`;
const legs = [
  `....KCCCCCCKKK..\n....KBBKKBBK....\n....KBBKKBBK....`,
  `....KCCCCCCKKK..\n...KBBKKKBBK....\n...KBK...KBBK...`,
  `....KCCCCCCKKK..\n....KKBBBBK.....\n.....KBBKBBK....`,
  `....KCCCCCCKKK..\n....KBBKKBBK....\n.....KK..KBK....`,
  `...KCCCCCCCKKK..\n..KBBKKKKBBK....\n..KKK....KKK....`,
];
const pip = (leg: number, bob = 0) => {
  const top = `${head}${body}`.split("\n").map((l) => l.trim()).filter(Boolean);
  const rows = [...(bob ? ["................", ...top.slice(0, -1)] : top), ...legs[leg]!.split("\n")];
  return rows.join("\n");
};
const hurt = pip(4).replace(/E/g, "K").replace(/L/g, "s");

const shade = (feet: string) => `
  ................
  .....KKKKKK.....
  ...KKPPPPPPKK...
  ..KPPpPPPPPPPK..
  ..KPpPPPPPPPPK..
  .KPPPPYYPPYYPPK.
  .KPPPPYWPPYWPPK.
  .KPPPPPPPPPPPPK.
  .KPPPPPKKPPPPPK.
  .KPPPPKYYKPPPPK.
  .KPPPPPPPPPPPPK.
  ${feet}`;
const bat = (up: boolean) => up ? `
  KK............KK
  KPK..........KPK
  KPPK..K..K..KPPK
  KPPPKKPKKPKKPPPK
  .KPPPPPPPPPPPPK.
  ..KPPPYPPYPPPK..
  ...KKPPPPPPKK...
  .....KPKKPK.....
  ......K..K......
  ................` : `
  ................
  ................
  ......K..K......
  .....KPKKPK.....
  ..KKKPPPPPPKKK..
  .KPPPPYPPYPPPPK.
  KPPPKPPPPPPKPPPK
  KPPK.KPKKPK.KPPK
  KPK...K..K...KPK
  KK............KK`;
const crawler = (step: boolean) => `
  .......K........
  ...K..KgK..K....
  ..KgKKgGgKKgK...
  ..KGgGGgGGgGKK..
  .KGGGGGGGGGGKrK.
  KGGgGGGgGGGGKrrK
  KGGGGGGGGGGGKrYK
  .KKKKKKKKKKKKrrK
  ${step ? "..KRK.KRK.KRKKK.\n..KK...KK..KK..." : ".KRK.KRK.KRK.KK.\n.KK..KK...KK...."}`;
const crystal = [0, 1, 2, 3].map((n) => paintless(n));
function paintless(n: number): string {
  const half = [4, 3, 1.6, 3][n]!, rows: string[] = [];
  for (let y = 0; y < 12; y++) {
    const w = Math.max(0, Math.round(half * (y < 4 ? (y + 1) / 4 : (12 - y) / 8)));
    rows.push(Array.from({ length: 12 }, (_, x) => { const d = Math.abs(x - 5.5); return d < w - 0.5 ? (x < 6 ? "t" : "T") : d < w + 0.6 ? "K" : "."; }).join(""));
  }
  return rows.join("\n");
}

const crate = paint(16, 16, (x, y) => {
  const rim = Math.min(x, y, 15 - x, 15 - y);
  if (rim === 0) return rgb("2b1a14");
  if (rim < 3) return lit(rgb("b57a45"), x === 1 || y === 1 ? 1.2 : 0.95 + 0.1 * noise(x, y, 1));
  return Math.abs(x - y) < 2 ? rgb("a86f3e") : lit(rgb("7a4b2c"), 0.85 + 0.25 * noise(x >> 1, y, 2));
});
const lantern = (on: boolean) => paint(16, 32, (x, y) => {
  if (x === 7 || x === 8) if (y > 13) return x === 7 ? rgb("6e6480") : rgb("453d57");
  if (y > 28 && Math.abs(x - 7.5) < 4.6) return y === 29 ? rgb("a39bb5") : rgb("453d57");
  const dx = Math.abs(x - 7.5), dy = Math.abs(y - 8);
  if (y === 2 && dx < 4 || y === 1 && dx < 2.6 || y === 14 && dx < 4) return rgb("6e6480");
  if (dx < 4.6 && dy < 5.6) {
    if (dx > 3.4) return rgb("453d57");
    const flame = Math.hypot(dx, (y - 9) * 0.7);
    return on ? (flame < 1.6 ? rgb("fffbe0") : flame < 3 ? rgb("ffd566") : rgb("d98a34")) : rgb("241f33");
  }
  return null;
});
const gate = (open: boolean) => paint(32, 48, (x, y) => {
  const dx = Math.abs(x - 15.5), arch = y < 16 ? Math.hypot(dx, y - 16) : dx;
  if (arch > 15.6) return null;
  if (arch > 11) return arch > 14.4 ? rgb("2c2740") : lit(rgb("8b84a3"), 0.75 + 0.3 * noise(Math.floor(Math.atan2(y - 16, x - 15.5) * 4), y < 16 ? 0 : y >> 3, 3));
  if (open) return mix(rgb("fff3c0"), rgb("f09a4a"), Math.min(1, arch / 11 + 0.15 * noise(x, y, 5)));
  return x % 4 === 0 || y % 12 === 4 ? rgb("4f4763") : rgb("15111f");
});
const door = paint(16, 16, (x, y) => (x < 2 || x > 13 ? null : x === 2 || x === 13 ? rgb("2b2436") : y % 8 === 0 ? rgb("3a3249") : lit(rgb("8a7f9e"), (x < 6 ? 1.15 : 0.9) + 0.1 * noise(x, y, 6))));
const plate = (down: boolean) => paint(16, 4, (x, y) => (y < (down ? 2 : 0) ? null : y === (down ? 2 : 0) ? rgb("ffb35a") : x === 0 || x === 15 ? rgb("4a2d1c") : rgb("b8672f")));
const lift = paint(16, 8, (x, y) => (y === 0 ? rgb("cfe9df") : y < 5 ? (x % 8 === 0 ? rgb("35504f") : rgb("6d9b94")) : y === 5 ? rgb("35504f") : x % 8 > 5 ? rgb("4a6d69") : null));
const mushroom = paint(16, 16, (x, y) => {
  const cap = Math.hypot((x - 7.5) / 6.5, (y - 9) / 6);
  if (y < 10 && cap < 1) return cap > 0.86 ? rgb("1c5a6b") : noise(x >> 1, y >> 1, 4) > 0.72 ? rgb("d8fff4") : lit(rgb("3fc6c0"), y < 6 ? 1.2 : 0.9);
  return Math.abs(x - 7.5) < 2 && y >= 10 ? (x < 8 ? rgb("e8e0cf") : rgb("b3a893")) : null;
});
const sign = paint(16, 16, (x, y) => (y < 10 ? (x === 0 || x === 15 || y === 0 || y === 9 ? rgb("4a2d1c") : (y === 3 || y === 6) && x > 2 && x < 12 + (y === 3 ? 1 : -2) ? rgb("5d3a22") : rgb("b9824c")) : x === 7 || x === 8 ? rgb("6b4326") : null));
// The Hush: a dark cloud around one eye.
const hush = (open: number) => paint(48, 40, (x, y) => {
  const dx = x - 23.5, dy = y - 19, angle = Math.atan2(dy, dx), edge = 17 + 3.2 * Math.sin(angle * 5 + open) + 2.4 * Math.sin(angle * 9 - open * 2), r = Math.hypot(dx * 0.9, dy * 1.08);
  if (r > edge) return null;
  const eye = Math.hypot(dx / 10, dy / Math.max(0.8, 7 * open));
  if (eye < 1) return Math.hypot(dx - 1, dy) < 2.2 ? rgb("180a1c") : Math.hypot(dx - 1, dy) < 4.6 ? rgb("ff3d6a") : eye > 0.84 ? rgb("5c1838") : rgb("ffe9ef");
  return r > edge - 1.6 ? rgb("120a1e") : mix(rgb("4a2a70"), rgb("1f1236"), Math.min(1, r / 16 + 0.3 * (lumps(x, y, 5, 10, 8) - 0.5)));
});
const great = (on: boolean) => paint(48, 64, (x, y) => {
  const dx = Math.abs(x - 23.5);
  if (y < 6 ? dx < 2 : y < 12 ? dx < 5 + (y - 6) * 2.4 : y > 54 && dx < 20) return lit(rgb(y > 54 ? "7d7596" : "b58a4a"), y % 6 === 0 ? 0.6 : 1.05 - dx / 40);
  if (y >= 12 && dx < 17) {
    if (dx > 14.5 || dx < 1 && !on || y === 12) return rgb("8a6536");
    const flame = Math.hypot(dx * 1.1, (y - 36) * 0.62);
    return on ? (flame < 5 ? rgb("ffffff") : flame < 10 ? rgb("ffe48a") : rgb("f2a03c")) : lit(rgb("2a2438"), 1 + (x - y > -14 && x - y < -9 ? 0.5 : 0));
  }
  return null;
});
const heart = paint(16, 16, (x, y) => {
  const at = (i: number, j: number) => { const u = (i - 7.5) / 6.2, v = -(j - 8.4) / 6.2, a = u * u + v * v - 0.55; return a * a * a - u * u * v * v * v < 0; };
  return at(x, y) ? (at(x - 1, y) && at(x + 1, y) && at(x, y + 1) && at(x, y - 1) ? (x < 7 && y < 7 ? rgb("ff9aa5") : rgb("e8384f")) : rgb("3a0d1d")) : null;
});
const dot = paint(4, 4, (x, y) => ((x === 0 || x === 3) && (y === 0 || y === 3) ? null : rgb("ffffff")));
const panel = paint(16, 16, (x, y) => {
  const rim = Math.min(x, y, 15 - x, 15 - y);
  return x + y < 2 || 15 - x + y < 2 || x + 15 - y < 2 || 30 - x - y < 2 ? null : rim === 0 ? rgb("120e1c") : rim === 1 ? rgb("c99a4e") : rim === 2 ? rgb("5b4327") : [...rgb("1e1930").slice(0, 3), 236] as never;
});
const white = paint(2, 2, () => [255, 255, 255]);

const picture = (name: string, node: () => ReturnType<typeof drawn>) => defineAsset(`art.${name}`, node);
sprites.atlas("figures", {
  pictures: {
    pip: { picture: picture("pip", () => drawn([pip(0), pip(0, 1), pip(1), pip(3), pip(2), pip(3), pip(4), pip(1), hurt])), grid: [16, 16] },
    shade: { picture: picture("shade", () => drawn([shade(".KPPKPPPPKPPPK..\n..KK.KKKK.KKK..."), shade("..KPPPKPPPPKPPK.\n...KKK.KKKK.KK..")])), grid: [16, 13] },
    bat: { picture: picture("bat", () => drawn([bat(true), bat(false)])), grid: [16, 10] },
    crawler: { picture: picture("crawler", () => drawn([crawler(true), crawler(false)])), grid: [16, 10] },
    crystal: { picture: picture("crystal", () => drawn(crystal)), grid: [12, 12] },
    crate: picture("crate", () => crate), "lantern-off": picture("lantern off", () => lantern(false)), "lantern-on": picture("lantern on", () => lantern(true)),
    "gate-shut": picture("gate shut", () => gate(false)), "gate-open": picture("gate open", () => gate(true)), door: picture("door", () => door),
    "plate-up": picture("plate up", () => plate(false)), "plate-down": picture("plate down", () => plate(true)), lift: { picture: picture("lift", () => lift), border: [4, 0, 4, 0] },
    mushroom: picture("mushroom", () => mushroom), sign: picture("sign", () => sign),
    "hush-0": picture("hush0", () => hush(1)), "hush-1": picture("hush1", () => hush(0.75)), "hush-2": picture("hush2", () => hush(0.12)),
    "great-off": picture("great off", () => great(false)), "great-on": picture("great on", () => great(true)),
    dot: picture("dot", () => dot),
  },
  clips: {
    "pip/stand": { images: "pip", cells: [0, 1], fps: 2 }, "pip/run": { images: "pip", cells: [2, 3, 4, 5], fps: 11, cues: { 0: "step", 2: "step" } }, "pip/jump": { images: "pip", cells: [6], loop: true }, "pip/fall": { images: "pip", cells: [7] }, "pip/hurt": { images: "pip", cells: [8] },
    "shade/walk": { images: "shade", cells: [0, 1], fps: 4 }, "bat/fly": { images: "bat", cells: [0, 1], fps: 9 }, "crawler/walk": { images: "crawler", cells: [0, 1], fps: 5 }, "crystal/turn": { images: "crystal", cells: [0, 1, 2, 3], fps: 7 },
    "hush/look": { images: ["hush-0", "hush-1"], fps: 3 }, "hush/stunned": { images: ["hush-2"] },
  },
});
// The interface has 720 units from bottom to top; one pixel of these takes three of them.
sprites.atlas("signs", {
  pixels: 1 / 3,
  pictures: { heart: picture("heart", () => heart), panel: { picture: picture("panel", () => panel), border: 4 }, white: picture("white", () => white), "sign.crystal": picture("sign crystal", () => drawn([crystal[0]!])), "sign.lantern": picture("sign lantern", () => lantern(true)) },
});
