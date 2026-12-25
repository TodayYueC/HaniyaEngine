/** Sheets that Aseprite exports (File > Export Sprite Sheet, or aseprite -b --data). */
interface Rect { x: number; y: number; w: number; h: number }
interface AseFrame { filename?: string; frame: Rect; rotated?: boolean; trimmed?: boolean; spriteSourceSize?: Rect; sourceSize?: { w: number; h: number }; duration?: number }
interface AseTag { name: string; from: number; to: number; direction?: string; repeat?: string; data?: string }
interface AseSlice { name: string; keys: { frame: number; bounds: Rect; center?: Rect; pivot?: { x: number; y: number } }[] }
interface AseFile { frames: AseFrame[] | Record<string, AseFrame>; meta?: { image?: string; frameTags?: AseTag[]; slices?: AseSlice[] } }

const fileOf = (text: string, path: string): AseFile => {
  let file: AseFile;
  try { file = JSON.parse(text) as AseFile; } catch (e) { throw new SyntaxError(`${path}: ${(e as Error).message}`); }
  if (!file.frames) throw new TypeError(`${path} has no "frames"; export it from Aseprite with "JSON Data"`);
  return file;
};
/** The picture beside it that the file names. */
export function asepriteImage(text: string, path: string): string {
  const image = fileOf(text, path).meta?.image;
  if (!image) throw new TypeError(`${path} names no picture; give it as "picture"`);
  return path.replace(/[^/]*$/, "") + image.replace(/^.*[\\/]/, "");
}

/** Frames are name/0, name/1 ...; each tag is the clip name/tag, and without tags all of it is the clip `name`. A slice named "pivot" gives the pivot, one with a centre the border. */
export function asepriteSheet(text: string, name: string, path: string) {
  const file = fileOf(text, path), all = Array.isArray(file.frames) ? file.frames : Object.values(file.frames);
  const slices = file.meta?.slices ?? [], at = (s: AseSlice | undefined, i: number) => s?.keys.findLast((k) => k.frame <= i) ?? s?.keys[0];
  const turning = slices.find((s) => s.keys.some((k) => k.pivot)) ?? slices.find((s) => s.name === "pivot"), stretched = slices.find((s) => s.keys.some((k) => k.center));
  const frames = all.map((f, i) => {
    if (f.rotated) throw new TypeError(`${path}: frame ${i} is turned; export it without rotation`);
    const whole = f.sourceSize ?? { w: f.frame.w, h: f.frame.h }, off = f.spriteSourceSize ?? { x: 0, y: 0, w: f.frame.w, h: f.frame.h }, key = at(turning, i);
    const x = key && key.bounds.x + (key.pivot?.x ?? key.bounds.w / 2), y = key && key.bounds.y + (key.pivot?.y ?? key.bounds.h / 2);
    return {
      name: `${name}/${i}`, x: f.frame.x, y: f.frame.y, w: f.frame.w, h: f.frame.h, ox: off.x, oy: off.y, fw: whole.w, fh: whole.h,
      ...(key && { pivot: [x! / whole.w, 1 - y! / whole.h] }),
    };
  });
  const clip = (called: string, from: number, to: number, direction: string, repeat: string | undefined, data: string | undefined) => {
    let order = Array.from({ length: to - from + 1 }, (_, i) => from + i);
    if (direction.endsWith("reverse")) order.reverse();
    if (direction.startsWith("pingpong") && order.length > 2) order = [...order, ...order.slice(1, -1).reverse()];
    const times = Number(repeat ?? 0);
    if (times > 1) order = Array.from({ length: times }, () => order).flat();
    // The user data of a tag may be cues: { "3": "step" }.
    let cues: Record<string, string> | undefined;
    if (data?.trim().startsWith("{")) cues = JSON.parse(data) as Record<string, string>;
    return { name: called, images: order.map((i) => `${name}/${i}`), seconds: order.map((i) => (all[i]!.duration ?? 100) / 1000), loop: times === 0, ...(cues && { cues }) };
  };
  const tags = file.meta?.frameTags ?? [];
  const clips = tags.length ? tags.map((t) => clip(`${name}/${t.name}`, t.from, t.to, t.direction ?? "forward", t.repeat, t.data)) : all.length > 1 ? [clip(name, 0, all.length - 1, "forward", undefined, undefined)] : [];
  const center = stretched?.keys[0], whole = all[0]?.sourceSize ?? all[0]?.frame;
  const border = center?.center && whole && [
    center.bounds.x + center.center.x, center.bounds.y + center.center.y, whole.w - center.bounds.x - center.center.x - center.center.w, whole.h - center.bounds.y - center.center.y - center.center.h];
  return { frames, clips, border };
}
