/** The XML of Tiled, as what its JSON would be. */
type Json = Record<string, any>;  // As the file has it.
const kList: Record<string, string> = { tileset: "tilesets", tile: "tiles", layer: "layers", objectgroup: "layers", imagelayer: "layers", group: "layers", object: "objects", property: "properties", frame: "animation", wangset: "wangsets", wangtile: "wangtiles", wangcolor: "colors", chunk: "chunks" };

export function fromXml(text: string, path: string): Json {
  const root: Json = {}, stack: { tag: string; o: Json; text: string }[] = [{ tag: "", o: root, text: "" }];
  const plain = (s: string) => s.replace(/&(?:#(\d+)|#x([\da-f]+)|(\w+));/gi, (_, d: string, h: string, n: string) => (d ? String.fromCodePoint(+d) : h ? String.fromCodePoint(parseInt(h, 16)) : ({ lt: "<", gt: ">", amp: "&", quot: '"', apos: "'" } as Record<string, string>)[n] ?? ""));
  const value = (s: string) => (/^-?\d+(\.\d+)?(e-?\d+)?$/i.test(s) ? Number(s) : s);
  const close = () => {
    const { tag, o, text: inner } = stack.pop()!, up = stack.at(-1)!.o, within = up.tagged as string | undefined;
    delete o.tagged;
    if (tag === "data" || tag === "chunk") { if (inner.trim()) o.data = inner.trim(); }
    if (tag === "property") o.value = o.type === "bool" ? o.value === "true" : o.type === undefined || o.type === "string" ? String(o.value ?? inner) : o.value;
    if (tag === "polygon" || tag === "polyline") up[tag] = String(o.points).trim().split(/\s+/).map((p) => { const [x, y] = p.split(",").map(Number); return { x, y }; });
    else if (tag === "ellipse" || tag === "point") up[tag] = true;
    else if (tag === "text") up.text = { ...o, text: plain(inner) };
    else if (tag === "properties" || tag === "animation" || tag === "wangsets") Object.assign(up, o);
    else if (tag === "data") Object.assign(up, o, { data: o.data ?? up.data, ...(o.chunks && { chunks: o.chunks }) });
    else if (tag === "image" && within !== "imagelayer") up.image = o.source, up.imagewidth = o.width, up.imageheight = o.height;
    else if (kList[tag] && !(tag === "objectgroup" && within === "tile")) (up[kList[tag]!] ??= []).push(o);
    else up[tag] = o;
    if (tag === "layer") o.type = "tilelayer";
    else if (tag === "objectgroup" || tag === "imagelayer" || tag === "group") o.type = tag;
  };
  for (const m of text.matchAll(/<!--[\s\S]*?-->|<\?[\s\S]*?\?>|<!\[CDATA\[([\s\S]*?)\]\]>|<(\/?)([\w:.-]+)((?:\s+[\w:.-]+\s*=\s*(?:"[^"]*"|'[^']*'))*)\s*(\/?)>|([^<]+)/g)) {
    if (m[1] !== undefined || m[6] !== undefined) stack.at(-1)!.text += m[1] ?? m[6];
    else if (m[2]) {
      if (stack.length < 2 || stack.at(-1)!.tag !== m[3]) throw new SyntaxError(`${path}: </${m[3]}> closes nothing`);
      close();
    } else if (m[3]) {
      const o: Json = { tagged: m[3] };
      for (const a of m[4]!.matchAll(/([\w:.-]+)\s*=\s*(?:"([^"]*)"|'([^']*)')/g)) {
        const text2 = plain(a[2] ?? a[3] ?? "");
        o[a[1]!] = ["name", "class", "value", "points", "source", "color", "wangid"].includes(a[1]!) && !(a[1] === "value" && /type\s*=\s*["'](int|float|object)/.test(m[4]!)) ? text2 : value(text2);
      }
      stack.push({ tag: m[3], o, text: "" });
      if (m[5]) close();
    }
  }
  if (stack.length !== 1) throw new SyntaxError(`${path}: <${stack.at(-1)!.tag}> is not closed`);
  return (root.map ?? root.tilesets?.[0] ?? root) as Json;
}
