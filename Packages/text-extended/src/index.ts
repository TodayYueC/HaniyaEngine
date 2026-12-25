/** Text with markup, icons and links, and what text fields need. README.md beside this package shows how to use it. */
import {
  asset, Canvas, defineAsset, defineMaterial, definePackage, defineSystem, gen, Mat4, MeshInstance, Transform,
  type ComponentRef, type ComponentState, type ContentNode, type EntityId, type StepContext, type TextLayout, type TextSpan, type TextStyle, type Vec4,
} from "@haniya/engine";
import { RichText, TextIcon } from "./components";
import { cut, parse, spanOf, type Look, type Parsed, type Room } from "./markup";
import { boxesOf, type Box } from "./places";

export { RichText, TextIcon } from "./components";
export { colorOf, type Look, type Parsed } from "./markup";
export { boxesOf, caretAt, indexAt, moved, type Box, type Caret, type Move } from "./places";

type State = typeof RichText extends ComponentRef<string, infer S> ? ComponentState<S> : never;
interface Shown { key: string; letters: number; layout: TextLayout; parsed: Parsed }

const looks = new Map<string, Look>(), rooms = new Map<string, Room>(), pictures = new Map<string, ContentNode>();
const shown = new Map<EntityId, Shown>();  // Only what can be made again.
let emojiFont: ContentNode | undefined;

const quad = () => pictures.get("") ?? pictures.set("", defineAsset("text-extended/icon", () => gen.mesh({
  positions: [-0.5, -0.5, 0, 0.5, -0.5, 0, 0.5, 0.5, 0, -0.5, 0.5, 0], normals: [0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1], uvs: [0, 1, 1, 1, 1, 0, 0, 0], indices: [0, 1, 2, 0, 2, 3],
}))).get("")!;

const styleOf = (s: State, size = s.size): TextStyle & { color: Vec4 } => ({
  size, font: s.font, align: s.align as never, baseline: s.baseline as never, direction: s.direction as never, language: s.language, lineHeight: s.lineHeight, maxWidth: s.maxWidth, color: s.color,
});
const lookOf = (name: string): Look => {
  if (!name) return {};
  const look = looks.get(name);
  if (!look) throw new RangeError(`RichText.look: no look "${name}"; text.look made ${[...looks.keys()].join(", ") || "none"}`);
  return look;
};
const only = (parsed: Parsed, spans: TextSpan[], to: number): Parsed => ({
  spans, plain: parsed.plain.slice(0, to), icons: parsed.icons.filter((i) => i.at < to), links: parsed.links.filter((l) => l.from < to).map((l) => ({ ...l, to: Math.min(l.to, to) })),
});

// The longest beginning that fits with dots behind it.
function shortened(ctx: StepContext, parsed: Parsed, style: TextStyle, lines: number, whole: TextLayout, all: Look): [Parsed, TextLayout] {
  const last = whole.lines[lines - 1]!, stops = whole.letters.filter((l) => l.at <= last.to).map((l) => l.at);
  for (let i = stops.length - 1; i >= 0; --i) {
    let to = stops[i]!;
    while (to > 0 && /\s/.test(parsed.plain[to - 1]!)) --to;
    const kept = cut(parsed.spans, 0, to), end = kept.findLast((s) => s.width === undefined);
    const next = [...kept, { ...(end ?? spanOf(all, style.size!)), text: "…" }], layout = ctx.layoutText(next, style);
    if (layout.lines.length <= lines) return [only(parsed, next, to), layout];
  }
  return [only(parsed, [], 0), ctx.layoutText([], style)];
}

function icons(ctx: StepContext, owner: EntityId, state: State, parsed: Parsed, layout: TextLayout, visible: number): void {
  const old = new Map<number, EntityId>();
  for (const child of ctx.children(owner)) {
    const icon = ctx.get(child, TextIcon);
    if (icon && icon.of === owner) old.set(icon.number, child);
  }
  const canvas = ctx.get(owner, Canvas);
  for (const [number, { name, span, at }] of parsed.icons.entries()) {
    const place = layout.objects.find((o) => o.span === span);
    if (at >= visible || !place) continue;
    const own = old.get(number), child = own ?? ctx.spawn();
    const look = { mesh: ctx.mesh(quad()), material: ctx.material(pictures.get(name)!), tint: [1, 1, 1, state.color[3]] as Vec4, layers: state.layers, castShadows: false };
    ctx.setTransform(child, { position: [(place.left + place.right) / 2, (place.top + place.bottom) / 2, 0], scale: [place.right - place.left, place.top - place.bottom, 1] });
    if (own !== undefined) ctx.set(own, TextIcon, { name }), ctx.set(own, MeshInstance, look), old.delete(number);
    else ctx.setParent(child, owner), ctx.add(child, TextIcon, { of: owner, number, name }), ctx.add(child, MeshInstance, look);
    if (canvas && own !== undefined && ctx.has(own, Canvas)) ctx.set(own, Canvas, canvas);
    else if (canvas) ctx.add(child, Canvas, canvas);
    else if (own !== undefined && ctx.has(own, Canvas)) ctx.remove(own, Canvas);
  }
  for (const child of old.values()) ctx.destroy(child);
}

function make(ctx: StepContext, entity: EntityId, state: State, key: string): Shown {
  const all = lookOf(state.look), style = styleOf(state);
  let before = shown.get(entity), parsed: Parsed, layout: TextLayout;
  if (before?.key === key) ({ parsed, layout } = before);
  else {
    parsed = parse(state.text, state.size, looks, rooms, all), layout = ctx.layoutText(parsed.spans, style);
    if (state.maxLines > 0 && layout.lines.length > state.maxLines) [parsed, layout] = shortened(ctx, parsed, style, state.maxLines, layout, all);
  }
  const letters = state.shown < 0 ? layout.letters.length : Math.min(Math.floor(state.shown), layout.letters.length);
  const visible = layout.letters[letters]?.at ?? Infinity;
  const hidden = cut(parsed.spans, visible, Infinity).map((s): TextSpan => ({ ...s, color: [0, 0, 0, 0], outline: null, shadow: null }));
  ctx.setLabel(entity, { ...style, layers: state.layers, text: [...cut(parsed.spans, 0, visible), ...hidden] });
  icons(ctx, entity, state, parsed, layout, visible);
  before = { key, letters, layout, parsed };
  shown.set(entity, before);
  return before;
}

defineSystem({
  name: "text-extended.show", phase: "PostGame", reads: [], writes: [RichText, TextIcon, Transform, MeshInstance, Canvas],
  run(ctx) {
    const gone = new Set(shown.keys()), entities: EntityId[] = [];
    ctx.query([RichText], (q) => { for (const e of q.entities) entities.push(e as EntityId); });
    for (const entity of entities) {
      gone.delete(entity);
      const state = ctx.get(entity, RichText)!, { shown: count, speed, ...rest } = state;
      const key = JSON.stringify([rest, ctx.get(entity, Canvas)]);
      let now = shown.get(entity);
      if (now?.key !== key || now.letters !== (count < 0 ? now.layout.letters.length : Math.min(Math.floor(count), now.layout.letters.length))) now = make(ctx, entity, state, key);
      if (speed > 0 && count >= 0) ctx.set(entity, RichText, { shown: count + speed * ctx.dt >= now.layout.letters.length ? -1 : count + speed * ctx.dt });
    }
    for (const entity of gone) {
      shown.delete(entity);
      if (!ctx.alive(entity)) continue;
      ctx.setLabel(entity, { text: "" });
      for (const child of ctx.children(entity)) if (ctx.get(child, TextIcon)?.of === entity) ctx.destroy(child);
    }
  },
});

export const text = {
  /** A tag of your own: after text.look("gold", { color: "#fc3" }) there is [gold]…[/]. "link" is how links look. At the top level of a file. */
  look(name: string, look: Look): void {
    if (!/^[\p{L}\p{N}_-]+$/u.test(name) || name === "icon") throw new RangeError(`text.look: "${name}" cannot be a tag; use letters, digits, - and _`);
    spanOf(look, 1);  // Says what is wrong with it.
    looks.set(name, look);
    shown.clear();
  },
  /** A picture for [icon=name]. Sizes are multiples of the size of the text around it. At the top level of a file. */
  icon(name: string, picture: ContentNode, room: Partial<Room> = {}): void {
    rooms.set(name, { width: 1, height: 0.85, depth: 0.15, ...room });
    pictures.set(name, defineMaterial(`text-extended/icon/${name}`, { baseTexture: picture as never, unlit: true, alpha: "blend" }));
    quad();
    shown.clear();
  },
  /** Loads Noto Color Emoji, 5 MB, for all text of the game: labels, CanvasTexture and this. At the top level of a file. */
  emoji(): void { emojiFont ??= asset.font("@haniya/text-extended/fonts/NotoColorEmoji.ttf", { key: "emoji" }); },
  /** Spans for ctx.setLabel, ctx.measureText or ctx.layoutText, and where links and icons are. */
  parse(markup: string, size: number, look = ""): Parsed { return parse(markup, size, looks, rooms, lookOf(look)); },
  /** How many letters it has, to know when all are shown. */
  length(ctx: StepContext, markup: string): number { return ctx.layoutText(parse(markup, 1, looks, rooms).spans, { size: 1 }).letters.length; },
  /** Lines and letters of a RichText as it was last shown, in the space of its entity. */
  layout(entity: EntityId): TextLayout | undefined { return shown.get(entity)?.layout; },
  /** The boxes of its links, in the space of its entity. */
  links(entity: EntityId): { name: string; boxes: Box[] }[] {
    const of = shown.get(entity);
    return of ? of.parsed.links.map(({ name, from, to }) => ({ name, boxes: boxesOf(of.layout, from, to) })) : [];
  },
  /** The link at a place in the world, such as where the mouse is on the canvas, and whose text it is in. */
  linkAt(ctx: StepContext, x: number, y: number, z = 0): { name: string; entity: EntityId } | undefined {
    for (const entity of shown.keys()) {
      const links = ctx.alive(entity) ? text.links(entity) : [];
      if (!links.length) continue;
      const [a, b] = Mat4.transformPoint(Mat4.invert(ctx.worldMatrix(entity))!, [x, y, z]);
      const found = links.find(({ boxes }) => boxes.some((r) => a >= r.left && a <= r.right && b >= r.bottom && b <= r.top));
      if (found) return { name: found.name, entity };
    }
    return undefined;
  },
  /** The largest size up to style.size for which it fits a box. */
  fit(ctx: StepContext, markup: string, style: TextStyle & { size: number; look?: string }, box: { width: number; height: number }): number {
    const fits = (size: number) => {
      const m = ctx.measureText(parse(markup, size, looks, rooms, lookOf(style.look ?? "")).spans, { ...style, size, maxWidth: box.width });
      return m.width <= box.width * 1.0001 && m.height <= box.height * 1.0001;
    };
    if (fits(style.size)) return style.size;
    let low = 0, high = style.size;
    while (high - low > style.size / 256) { const size = (low + high) / 2; if (fits(size)) low = size; else high = size; }
    return low;
  },
};

definePackage("@haniya/text-extended", {
  /** All rich texts: what they say, how many letters are seen, and where their links are. */
  state() {
    return {
      looks: [...looks.keys()], icons: [...rooms.keys()], emoji: emojiFont !== undefined,
      texts: Array.from(shown, ([entity, { letters, layout, parsed }]) =>
        ({ entity, text: parsed.plain, lines: layout.lines.length, letters: layout.letters.length, shown: letters, missing: layout.missing, links: text.links(entity) })),
    };
  },
  // Labels and icons are made anew from the components.
  capture: () => ({}),
  restore() { shown.clear(); },
});
