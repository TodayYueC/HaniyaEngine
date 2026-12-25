import type { TextOutline, TextShadow, TextSpan, Vec4 } from "@haniya/engine";

/** How a part looks. All sizes are multiples of the size of the text. */
export interface Look {
  /** "#rgb", "#rrggbb", "#rrggbbaa" or a basic name, as in an image editor; or linear numbers. */
  color?: string | Vec4;
  size?: number;
  /** A name from "fonts" in project.haniya, or the key of an asset.font. */
  font?: string;
  rise?: number;
  letterSpacing?: number;
  /** Of OpenType, such as "tnum". */
  features?: string;
  outline?: { width: number; color?: string | Vec4 } | null;
  shadow?: { x?: number; y?: number; blur?: number; color?: string | Vec4 } | null;
}
/** Room for an icon, in multiples of the size of the text. */
export interface Room { width: number; height: number; depth: number }

/** Text without its markup. `from` and `to` count characters, and an icon is one. */
export interface Parsed {
  spans: TextSpan[];
  links: { name: string; from: number; to: number }[];
  icons: { name: string; span: number; at: number }[];
  /** What is read aloud or searched; an icon is "\uFFFC". */
  plain: string;
}

const names: Record<string, string> = {
  black: "#000", white: "#fff", gray: "#808080", grey: "#808080", silver: "#c0c0c0", red: "#f00", green: "#008000", lime: "#0f0", blue: "#00f",
  yellow: "#ff0", orange: "#ffa500", purple: "#800080", pink: "#ffc0cb", cyan: "#0ff", magenta: "#f0f", brown: "#a52a2a", gold: "#ffd700",
};
const linear = (v: number) => (v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4);

/** The linear numbers of a colour, as labels and materials take them. */
export function colorOf(color: string | Vec4): Vec4 {
  if (typeof color !== "string") return color;
  const hex = names[color.toLowerCase()] ?? color;
  if (!/^#([0-9a-f]{3,4}|[0-9a-f]{6}|[0-9a-f]{8})$/i.test(hex)) throw new RangeError(`"${color}" is not a colour; use "#rrggbb", "#rrggbbaa", "#rgb" or one of ${Object.keys(names).join(", ")}`);
  const digits = hex.length < 6 ? [...hex.slice(1)].map((c) => c + c) : hex.slice(1).match(/../g)!;
  const [r, g, b, a = 1] = digits.map((d) => parseInt(d, 16) / 255) as [number, number, number, number?];
  return [linear(r), linear(g), linear(b), a];
}

const edgeOf = (e: NonNullable<Look["outline"]>, size: number): TextOutline => ({ width: e.width * size, color: colorOf(e.color ?? "black") });
const shadowOf = (s: NonNullable<Look["shadow"]>, size: number): TextShadow =>
  ({ x: (s.x ?? 0) * size, y: (s.y ?? 0) * size, blur: (s.blur ?? 0) * size, color: colorOf(s.color ?? "black") });

export function spanOf(look: Look, size: number): TextSpan {
  const span: TextSpan = {};
  if (look.color !== undefined) span.color = colorOf(look.color);
  if (look.size !== undefined) span.size = look.size * size;
  if (look.font !== undefined) span.font = look.font;
  if (look.rise !== undefined) span.rise = look.rise * size;
  if (look.letterSpacing !== undefined) span.letterSpacing = look.letterSpacing * size;
  if (look.features !== undefined) span.features = look.features;
  if (look.outline !== undefined) span.outline = look.outline && edgeOf(look.outline, size);
  if (look.shadow !== undefined) span.shadow = look.shadow && shadowOf(look.shadow, size);
  return span;
}

// What a tag does to what is inside of it.
const built: Record<string, (value: string, outer: Look, number: () => number) => Look> = {
  color: (value) => ({ color: value }),
  size: (_value, outer, number) => ({ size: (outer.size ?? 1) * number() }),
  font: (value) => ({ font: value }),
  spacing: (_value, _outer, number) => ({ letterSpacing: number() }),
  outline: (value) => ({ outline: { width: 0.08, color: value || "black" } }),
  sup: (_value, outer) => ({ size: (outer.size ?? 1) * 0.6, rise: (outer.rise ?? 0) + (outer.size ?? 1) * 0.38 }),
  sub: (_value, outer) => ({ size: (outer.size ?? 1) * 0.6, rise: (outer.rise ?? 0) - (outer.size ?? 1) * 0.14 }),
};

export function parse(markup: string, size: number, looks: ReadonlyMap<string, Look>, rooms: ReadonlyMap<string, Room>, all: Look = {}): Parsed {
  const out: Parsed = { spans: [], links: [], icons: [], plain: "" };
  const open: { tag: string; look: Look; link?: { name: string; from: number } }[] = [{ tag: "", look: all }];
  const wrong = (at: number, what: string): never => { throw new SyntaxError(`${what}, at character ${at} of the text "${markup}"`); };
  let text = "";
  const flush = () => {
    if (text) out.spans.push({ ...spanOf(open.at(-1)!.look, size), text }), out.plain += text;
    text = "";
  };
  const close = () => {
    const { link } = open.pop()!;
    if (link) out.links.push({ ...link, to: out.plain.length });
  };
  for (let at = 0; at < markup.length;) {
    const next = markup.indexOf("[", at);
    if (next < 0) { text += markup.slice(at); break; }
    text += markup.slice(at, next);
    if (markup[next + 1] === "[") { text += "["; at = next + 2; continue; }
    const end = markup.indexOf("]", next);
    if (end < 0) wrong(next, 'a "[" without "]"; write "[[" for one that is seen');
    const inside = markup.slice(next + 1, end), equals = inside.indexOf("=");
    const tag = (equals < 0 ? inside : inside.slice(0, equals)).trim(), value = equals < 0 ? "" : inside.slice(equals + 1).trim();
    at = end + 1;
    flush();
    if (tag.startsWith("/")) {
      const last = open.at(-1)!.tag, asked = tag.slice(1);
      if (open.length === 1) wrong(next, `[${tag}] ends nothing`);
      if (asked && asked !== last) wrong(next, `[${tag}] where [${last}] has to end first`);
      close();
      continue;
    }
    if (tag === "icon") {
      const room = rooms.get(value) ?? wrong(next, `no icon "${value}"; text.icon made ${[...rooms.keys()].join(", ") || "none"}`);
      const scale = size * (open.at(-1)!.look.size ?? 1), rise = (open.at(-1)!.look.rise ?? 0) * size;
      out.icons.push({ name: value, span: out.spans.length, at: out.plain.length });
      out.spans.push({ width: room.width * scale, height: room.height * scale, depth: room.depth * scale, rise });
      out.plain += "\uFFFC";
      continue;
    }
    const outer = open.at(-1)!.look;
    const number = () => { const n = Number(value); return value && Number.isFinite(n) ? n : wrong(next, `[${inside}] needs a number, such as [${tag}=1.5]`); };
    if (tag === "link") { open.push({ tag, look: { ...outer, ...looks.get("link") }, link: { name: value, from: out.plain.length } }); continue; }
    const look = looks.get(tag) ?? built[tag]?.(value, outer, number);
    if (!look) return wrong(next, `no tag "${tag}"; there are ${[...Object.keys(built), "link", "icon", ...looks.keys()].join(", ")}, and "[[" is a bracket that is seen`);
    if (typeof look.color === "string") try { colorOf(look.color); } catch (e) { wrong(next, (e as Error).message); }
    open.push({ tag, look: { ...outer, ...look } });
  }
  flush();
  if (open.length > 1) wrong(markup.length, `[${open.at(-1)!.tag}] has no end; [/] ends the last one`);
  return out;
}

/** The characters from `from` to `to`, by spans. */
export function cut(spans: readonly TextSpan[], from: number, to: number): TextSpan[] {
  const out: TextSpan[] = [];
  let at = 0;
  for (const span of spans) {
    const length = span.width === undefined ? span.text!.length : 1;
    const a = Math.max(from - at, 0), b = Math.min(to - at, length);
    if (a < b) out.push(span.width === undefined ? { ...span, text: span.text!.slice(a, b) } : span);
    at += length;
  }
  return out;
}
