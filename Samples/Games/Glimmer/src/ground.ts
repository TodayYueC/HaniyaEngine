// The ground of the caves: 47 forms of rock for every neighbourhood, in the colours of each place, all from one function.
import { defineAsset } from "@haniya/engine";
import { tiles } from "@haniya/2d-kit";
import { lit, lumps, mix, noise, paint, rgb, type Rgb } from "./pixels";

export type Place = "moss" | "works" | "heart";
interface Look { rock: Rgb; deep: Rgb; edge: Rgb; top: Rgb; topLight: Rgb; wall: Rgb; wallDark: Rgb; bricks: boolean }
const looks: Record<Place, Look> = {
  moss: { rock: rgb("5b5670"), deep: rgb("322d45"), edge: rgb("837d99"), top: rgb("3f8f4f"), topLight: rgb("8fd46a"), wall: rgb("3a3750"), wallDark: rgb("2a2740"), bricks: false },
  works: { rock: rgb("77543f"), deep: rgb("40302f"), edge: rgb("a57a58"), top: rgb("5f8a86"), topLight: rgb("9cc9bd"), wall: rgb("4a3c40"), wallDark: rgb("352b33"), bricks: true },
  heart: { rock: rgb("553a6e"), deep: rgb("2c1d42"), edge: rgb("8358a0"), top: rgb("b4487e"), topLight: rgb("ff8fae"), wall: rgb("35244b"), wallDark: rgb("251936"), bricks: false },
};

// Which neighbours are ground: N 1, NE 2, E 4, SE 8, S 16, SW 32, W 64, NW 128. A corner counts only between two sides.
const around = [[0, -1, 1], [1, -1, 2], [1, 0, 4], [1, 1, 8], [0, 1, 16], [-1, 1, 32], [-1, 0, 64], [-1, -1, 128]] as const;
const forms = Array.from({ length: 256 }, (_, mask) => mask).filter((m) =>
  !(m & 2 && (m & 5) !== 5) && !(m & 8 && (m & 20) !== 20) && !(m & 32 && (m & 80) !== 80) && !(m & 128 && (m & 65) !== 65));
const VARIANTS = 3, COLUMNS = 16, SPECIAL = forms.length * VARIANTS;
/** Tiles after the forms of the ground, by name. */
export const tile = Object.fromEntries(["up", "down", "plank", "spikes", "water0", "water1", "water2", "water3", "deep0", "deep1", "wall0", "wall1", "wall2", "wall3", "wall4", "wall5", "grass0", "grass1", "grass2", "root0", "root1"].map((n, i) => [n, SPECIAL + i])) as Record<string, number>;
const names = Object.keys(tile);

const inside = (look: Look, x: number, y: number, deep: number): Rgb => {
  let c = mix(look.rock, look.deep, Math.min(1, deep / 9) * (0.75 + 0.25 * lumps(x, y, 4, 12, 3)));
  if (look.bricks) {
    const row = Math.floor(y / 5), seam = y % 5 === 0 || (x + (row % 2) * 4) % 8 === 0;
    return seam ? lit(c, 0.68) : lit(c, 0.94 + 0.16 * noise(Math.floor((x + (row % 2) * 4) / 8), row, 9) + 0.05 * noise(x, y, 4));
  }
  const l = lumps(x, y, 5, 48 / 5 | 0, 7);
  c = lit(c, l > 0.68 ? 1.16 : l < 0.3 ? 0.84 : 1);
  return noise(x, y, 2) > 0.94 ? lit(c, 1.18) : c;
};
/** `away` is how far the open air is, `above` how far it is upwards. */
function rock(look: Look, x: number, y: number, away: number, above: number): Rgb {
  const fringe = 2.2 + 3 * noise(x, 5, 1);
  if (above < 1) return look.topLight;
  if (above < fringe) return noise(x, y, 6) > 0.7 ? look.topLight : look.top;
  if (above < fringe + 1) return lit(look.top, 0.55);
  if (away < 1) return lit(look.edge, 0.5);
  if (away < 2.4) return lit(look.edge, 0.9 + 0.2 * noise(x, y, 8));
  return inside(look, x, y, away - 2);
}
function form(look: Look, mask: number, variant: number, x: number, y: number): Rgb {
  let away = 99, above = 99;
  for (const [dx, dy, bit] of around) {
    if (mask & bit || (dx && dy && !(((dy < 0 ? 1 : 16) & mask) && ((dx > 0 ? 4 : 64) & mask)))) continue;
    const gx = dx < 0 ? x + 0.5 : dx > 0 ? 15.5 - x : 0, gy = dy < 0 ? y + 0.5 : dy > 0 ? 15.5 - y : 0;
    away = Math.min(away, Math.hypot(gx, gy));
    if (dy < 0 && !dx) above = Math.min(above, y + 0.5);
  }
  return rock(look, x + variant * 16, y, away, above);
}
function special(look: Look, name: string, x: number, y: number): Rgb | null {
  const kind = name.replace(/\d$/, ""), n = Number(name.slice(kind.length) || 0);
  switch (kind) {
    case "up": case "down": {
      const surface = kind === "up" ? 15 - x : x, below = y - surface;
      return below < 0 ? null : rock(look, x, y, below * 0.7 + 0.5, below + 0.5);
    }
    case "plank": {
      if (y > 4) return (x === 2 || x === 13) && y < 8 ? rgb("4d3021") : null;
      const c = y === 0 ? rgb("d9a263") : y === 4 ? rgb("4d3021") : rgb("9c6a3d");
      return x % 8 === 7 && y ? lit(c, 0.7) : lit(c, 0.92 + 0.16 * noise(x >> 2, y, 3));
    }
    case "spikes": {
      const part = Math.abs((x % 5) - 2), height = 14 - part * 5 - (x > 4 && x < 10 ? 0 : 2);
      if (15 - y > height) return null;
      return x % 5 < 2 ? rgb("d8d2e8") : x % 5 === 2 ? rgb("ffffff") : rgb("7d7596");
    }
    case "water": {
      const wave = 3 + Math.round(1.4 * Math.sin((x / 16 + n / 4) * 2 * Math.PI));
      if (y < wave) return null;
      if (y === wave) return [190, 245, 255, 235];
      return [...mix(rgb("2f8fb8"), rgb("1f5a8c"), (y - wave) / 13), 190] as unknown as Rgb;
    }
    case "deep": return [...mix(rgb("1f5a8c"), rgb("173f6b"), lumps(x, y + n * 5, 6, 3, n)), 200] as unknown as Rgb;
    case "wall": {
      const c = mix(look.wall, look.wallDark, lumps(x + n * 16, y, 7, 16, 5));
      if (look.bricks) return y % 8 === 0 || (x + (y >> 3) * 8) % 16 === 0 ? lit(look.wallDark, 0.8) : c;
      return noise(x + n * 16, y, 12) > 0.95 ? lit(c, 1.25) : n === 5 && Math.hypot(x - 8, y - 8) < 5 ? lit(look.wallDark, 0.82) : c;
    }
    case "grass": {
      const height = Math.floor(noise(x, n, 21) * (n === 2 ? 9 : 6)) - (x % 2 ? 0 : 2);
      return 15 - y < height ? (15 - y > height - 2 ? look.topLight : look.top) : null;
    }
    default: {
      const length = 4 + Math.floor(noise(x >> 1, n, 31) * 11);
      return x % 4 < 2 && noise(x >> 2, n, 30) > 0.35 && y < length ? lit(look.edge, x % 4 ? 0.7 : 0.5) : null;
    }
  }
}

const picture = (look: Look) => {
  const count = SPECIAL + names.length, rows = Math.ceil(count / COLUMNS);
  return paint(COLUMNS * 16, rows * 16, (x, y) => {
    const n = Math.floor(y / 16) * COLUMNS + Math.floor(x / 16), i = x % 16, j = y % 16;
    if (n >= count) return null;
    return n < SPECIAL ? form(look, forms[Math.floor(n / VARIANTS)]!, n % VARIANTS, i, j) : special(look, names[n - SPECIAL]!, i, j);
  });
};
const waves = [0, 1, 2, 3].map((i) => ({ tile: tile[`water${i}`]!, seconds: 0.16 }));
for (const place of ["moss", "works", "heart"] as const) tiles.set(place, {
  picture: defineAsset(`${place} tiles`, () => picture(looks[place])), grid: [16, 16],
  tiles: {
    [`0-${SPECIAL - 1}`]: { solid: true, kind: "ground" },
    [tile["up"]!]: { solid: true, kind: "slope", shape: [[0, 0], [1, 0], [1, 1]] }, [tile["down"]!]: { solid: true, kind: "slope", shape: [[0, 0], [1, 0], [0, 1]] },
    [tile["plank"]!]: { kind: "plank" }, [tile["spikes"]!]: { kind: "hurts" }, [tile["water0"]!]: { kind: "hurts", animation: waves }, [tile["deep0"]!]: { kind: "hurts" }, [tile["deep1"]!]: { kind: "hurts" },
  },
  terrains: { slope: { tiles: { 0: [tile["up"]!], 1: [tile["down"]!] } }, ground: { joins: ["slope"], tiles: Object.fromEntries(forms.map((mask, i) => [mask, Array.from({ length: VARIANTS }, (_, v) => i * VARIANTS + v)])) } },
});
