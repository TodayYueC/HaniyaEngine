// Pixels made by scripts: DataTexture holds raw values, CanvasTexture is drawn on like an HTML
// canvas. Both can be given to createTexture, replaceTexture and gen.image as they are.
(native, lib) => {
  "use strict";
  // Numbers for each texel, the array that holds them, and how a value is stored: 8 or 16 bits stand for 0..1,
  // half floats, or as it is. Packed formats have a word for each texel.
  const formats = {
    rgba8: [4, Uint8Array, 255], r8: [1, Uint8Array, 255], rg8: [2, Uint8Array, 255],
    r16: [1, Uint16Array, 65535], rg16: [2, Uint16Array, 65535], rgba16: [4, Uint16Array, 65535],
    rgba16f: [4, Uint16Array, "half"], r16f: [1, Uint16Array, "half"], rg16f: [2, Uint16Array, "half"],
    rgba32f: [4, Float32Array], r32f: [1, Float32Array], rg32f: [2, Float32Array], rg11b10f: [1, Uint32Array, "packed"], rgb10a2: [1, Uint32Array, "packed"],
  };
  for (const [bits, unsigned, signed] of [[8, Uint8Array, Int8Array], [16, Uint16Array, Int16Array], [32, Uint32Array, Int32Array]])
    for (const [channels, names] of [[1, "r"], [2, "rg"], [4, "rgba"]]) {
      formats[`${names}${bits}ui`] = [channels, unsigned];
      formats[`${names}${bits}i`] = [channels, signed];
    }
  const size = (value, name) => {
    if (!Number.isInteger(value) || value < 1) throw new RangeError(`${name}: width and height must be positive integers`);
    return value;
  };
  const single = new Float32Array(1), bits = new Uint32Array(single.buffer);
  const half = (value) => {
    single[0] = value;
    const b = bits[0], sign = (b >>> 16) & 0x8000, magnitude = b & 0x7fffffff;
    if (magnitude > 0x7f800000) return sign | 0x7e00;
    if (magnitude >= 0x477ff000) return sign | 0x7c00;
    if (magnitude >= 0x38800000) return sign | ((magnitude - 0x38000000 + 0xfff + ((magnitude >>> 13) & 1)) >>> 13);
    return sign | Math.round(Math.abs(single[0]) * 16777216);
  };
  const unhalf = (h) => {
    const sign = h & 0x8000 ? -1 : 1, exponent = (h >>> 10) & 31, fraction = h & 1023;
    if (exponent === 31) return fraction ? NaN : sign * Infinity;
    return sign * (exponent ? (1 + fraction / 1024) * 2 ** (exponent - 15) : fraction * 2 ** -24);
  };

  const unit = (v, whole) => Math.floor(Math.min(Math.max(v, 0), 1) * whole + 0.5);
  const packing = {
    rgb10a2: [([r, g, b, a = 1]) => (unit(r, 1023) | (unit(g, 1023) << 10) | (unit(b, 1023) << 20) | (unit(a, 3) << 30)) >>> 0,
      (w) => [(w & 1023) / 1023, ((w >>> 10) & 1023) / 1023, ((w >>> 20) & 1023) / 1023, (w >>> 30) / 3]],
    // Half floats without a sign and with a shorter fraction.
    rg11b10f: [([r, g, b]) => ((half(Math.max(r, 0)) >>> 4) | ((half(Math.max(g, 0)) >>> 4) << 11) | ((half(Math.max(b, 0)) >>> 5) << 22)) >>> 0,
      (w) => [unhalf((w & 2047) << 4), unhalf(((w >>> 11) & 2047) << 4), unhalf((w >>> 22) << 5)]],
  };

  lib.DataTexture = class DataTexture {
    constructor({ width, height, format = "rgba8", srgb = false, dimension = "2d", layers, depth, pixels }) {
      const layout = formats[format];
      if (!layout) throw new TypeError(`DataTexture: unknown format ${format}; expected ${Object.keys(formats).join(", ")}`);
      this.width = size(width, "DataTexture");
      this.height = size(height, "DataTexture");
      this.format = format;
      this.srgb = srgb;
      this.dimension = dimension;
      this.layers = dimension === "3d" ? depth ?? layers ?? 1 : layers ?? (dimension === "cube" ? 6 : 1);
      if (!Number.isInteger(this.layers) || this.layers < 1) throw new RangeError("DataTexture: layers and depth must be positive integers");
      const length = width * height * this.layers * layout[0];
      if (pixels && (!(pixels instanceof layout[1]) || pixels.length !== length))
        throw new TypeError(`DataTexture: ${format} pixels must be a ${layout[1].name} of length ${length}`);
      this.pixels = pixels ?? new layout[1](length);
    }
    get(x, y, z = 0) {
      const [channels, , stored] = formats[this.format], i = this.#index(x, y, z) * channels, out = [];
      if (stored === "packed") return packing[this.format][1](this.pixels[i]);
      for (let k = 0; k < channels; k++) {
        const v = this.pixels[i + k];
        out.push(stored === "half" ? unhalf(v) : stored ? v / stored : v);
      }
      return out;
    }
    set(x, y, value, z = 0) { this.#write(this.#index(x, y, z), value); }
    fill(value) {
      const [channels] = formats[this.format];
      if (typeof value !== "function") {
        this.#write(0, value);
        for (let done = channels; done < this.pixels.length; done *= 2) this.pixels.copyWithin(done, 0, Math.min(done, this.pixels.length - done));
        return this;
      }
      for (let z = 0, i = 0; z < this.layers; z++) for (let y = 0; y < this.height; y++) for (let x = 0; x < this.width; x++, i++) this.#write(i, value(x, y, z));
      return this;
    }
    #index(x, y, z) {
      if (!(x >= 0 && x < this.width && y >= 0 && y < this.height && z >= 0 && z < this.layers))
        throw new RangeError(`DataTexture: pixel ${x}, ${y}${this.layers > 1 ? `, ${z}` : ""} is outside of ${this.width} x ${this.height}${this.layers > 1 ? ` x ${this.layers}` : ""}`);
      return (Math.floor(z) * this.height + Math.floor(y)) * this.width + Math.floor(x);
    }
    #write(index, value) {
      const [channels, , stored] = formats[this.format], one = typeof value === "number";
      if (stored === "packed") {
        this.pixels[index] = packing[this.format][0](one ? [value, value, value, value] : value);
        return;
      }
      for (let k = 0; k < channels; k++) {
        const v = one ? value : value[k] ?? (k === 3 ? 1 : 0);
        this.pixels[index * channels + k] = stored === "half" ? half(v) : stored ? unit(v, stored) : v;
      }
    }
  };

  const names = {
    transparent: [0, 0, 0, 0], black: [0, 0, 0, 1], white: [1, 1, 1, 1], gray: [128 / 255, 128 / 255, 128 / 255, 1], red: [1, 0, 0, 1],
    green: [0, 128 / 255, 0, 1], blue: [0, 0, 1, 1], yellow: [1, 1, 0, 1], cyan: [0, 1, 1, 1], magenta: [1, 0, 1, 1], orange: [1, 165 / 255, 0, 1],
  };
  // Colours of parts are those of a canvas.
  const spans = (text) => Array.isArray(text)
    ? { text: text.map((s) => (s && typeof s === "object" ? { ...s, color: undefined } : s)), colors: text.map((s) => s?.color) }
    : { text: String(text), colors: [] };
  const color = (value) => {
    if (Array.isArray(value) && (value.length === 3 || value.length === 4) && value.every(Number.isFinite)) return [value[0], value[1], value[2], value[3] ?? 1];
    if (typeof value === "string") {
      const text = value.trim().toLowerCase();
      if (names[text]) return names[text];
      if (/^#([0-9a-f]{3,4}|[0-9a-f]{6}|[0-9a-f]{8})$/.test(text)) {
        const digits = text.length < 6 ? [...text.slice(1)].map((c) => c + c) : text.slice(1).match(/../g);
        const [r, g, b, a = 1] = digits.map((d) => parseInt(d, 16) / 255);
        return [r, g, b, a];
      }
      const call = /^(rgb|hsl)a?\(([^)]*)\)$/.exec(text);
      if (call) {
        const parts = call[2].split(/[\s,/]+/).filter(Boolean);
        const number = (part, whole) => (part.endsWith("%") ? parseFloat(part) / 100 : parseFloat(part) / whole);
        const alpha = parts.length > 3 ? number(parts[3], 1) : 1;
        let rgb;
        if (call[1] === "rgb") rgb = parts.slice(0, 3).map((p) => number(p, 255));
        else {
          const h = parseFloat(parts[0]) / 30, s = number(parts[1] ?? "", 100), l = number(parts[2] ?? "", 100), a = s * Math.min(l, 1 - l);
          rgb = [0, 8, 4].map((n) => {
            const k = (((n + h) % 12) + 12) % 12;
            return l - a * Math.max(-1, Math.min(k - 3, 9 - k, 1));
          });
        }
        if (parts.length >= 3 && parts.length <= 4 && [...rgb, alpha].every(Number.isFinite)) return [...rgb, alpha];
      }
    }
    throw new TypeError(`unknown colour ${JSON.stringify(value)}; use "#rrggbb", "#rrggbbaa", "rgb(...)", "hsl(...)", [r, g, b, a] with 0..1, or ${Object.keys(names).join(", ")}`);
  };

  class CanvasGradient {
    #geometry; #stops = [];
    constructor(geometry) {
      if (!geometry.every(Number.isFinite)) throw new TypeError("gradient: coordinates must be finite numbers");
      this.#geometry = geometry;
    }
    addColorStop(offset, value) {
      if (!(offset >= 0 && offset <= 1)) throw new RangeError("addColorStop: offset must be within 0..1");
      const at = this.#stops.findIndex((s) => s[0] > offset);
      this.#stops.splice(at < 0 ? this.#stops.length : at, 0, [offset, ...color(value)]);
      return this;
    }
    static paint(g, matrix) { return { kind: g.#geometry.length === 4 ? "linear" : "radial", geometry: g.#geometry, stops: g.#stops.flat(), matrix }; }
  }

  const multiply = (m, n) => [
    m[0] * n[0] + m[2] * n[1], m[1] * n[0] + m[3] * n[1], m[0] * n[2] + m[2] * n[3], m[1] * n[2] + m[3] * n[3],
    m[0] * n[4] + m[2] * n[5] + m[4], m[1] * n[4] + m[3] * n[5] + m[5],
  ];
  const settings = ["fillStyle", "strokeStyle", "globalAlpha", "lineWidth", "lineCap", "lineJoin", "miterLimit", "font", "fontSize", "lineHeight", "textAlign", "textBaseline"];

  lib.CanvasTexture = class CanvasTexture {
    #matrix = [1, 0, 0, 1, 0, 0]; #clip = null; #stack = [];
    #path = []; #pen = null; #start = null;  // In canvas pixels, already transformed.
    #state = { fillStyle: "black", strokeStyle: "black", globalAlpha: 1, lineWidth: 1, lineCap: "butt", lineJoin: "miter", miterLimit: 10,
      font: "", fontSize: 16, lineHeight: 1.25, textAlign: "left", textBaseline: "alphabetic" };

    constructor(width, height) {
      this.width = size(width, "CanvasTexture");
      this.height = size(height, "CanvasTexture");
      this.pixels = new Uint8Array(width * height * 4);
      Object.freeze(this);  // A misspelt setting fails instead of being ignored.
    }

    save() { this.#stack.push([this.#matrix, this.#clip, { ...this.#state }]); }
    restore() { if (this.#stack.length) [this.#matrix, this.#clip, this.#state] = this.#stack.pop(); }
    translate(x, y) { this.transform(1, 0, 0, 1, x, y); }
    scale(x, y = x) { this.transform(x, 0, 0, y, 0, 0); }
    rotate(angle) {
      const c = Math.cos(angle), s = Math.sin(angle);
      this.transform(c, s, -s, c, 0, 0);
    }
    transform(...m) {
      if (m.length !== 6 || !m.every(Number.isFinite)) throw new TypeError("transform: expected finite numbers");
      this.#matrix = multiply(this.#matrix, m);
    }
    resetTransform() { this.#matrix = [1, 0, 0, 1, 0, 0]; }

    beginPath() { this.#path = []; this.#pen = this.#start = null; }
    moveTo(x, y) { this.#add(0, x, y); this.#start = this.#pen = [x, y]; }
    lineTo(x, y) { this.#from(x, y); this.#add(1, x, y); this.#pen = [x, y]; }
    quadraticCurveTo(cx, cy, x, y) { this.#from(cx, cy); this.#add(2, cx, cy, x, y); this.#pen = [x, y]; }
    bezierCurveTo(ax, ay, bx, by, x, y) { this.#from(ax, ay); this.#add(3, ax, ay, bx, by, x, y); this.#pen = [x, y]; }
    closePath() { if (this.#pen) { this.#path.push(4); this.#pen = this.#start; } }
    rect(x, y, w, h) { this.moveTo(x, y); this.lineTo(x + w, y); this.lineTo(x + w, y + h); this.lineTo(x, y + h); this.closePath(); }
    roundRect(x, y, w, h, radius = 0) {
      const all = Array.isArray(radius) ? radius : [radius];
      let [tl, tr = tl, br = tl, bl = tr] = all;
      if (![tl, tr, br, bl].every((r) => r >= 0)) throw new RangeError("roundRect: radii must not be negative");
      const fit = Math.min(1, w / (tl + tr), w / (bl + br), h / (tl + bl), h / (tr + br));
      if (fit < 1) [tl, tr, br, bl] = [tl * fit, tr * fit, br * fit, bl * fit];
      const k = 0.4477152501692064;  // 1 minus the length of a quarter circle's control arm.
      this.moveTo(x + tl, y);
      this.lineTo(x + w - tr, y);
      if (tr) this.bezierCurveTo(x + w - tr * k, y, x + w, y + tr * k, x + w, y + tr);
      this.lineTo(x + w, y + h - br);
      if (br) this.bezierCurveTo(x + w, y + h - br * k, x + w - br * k, y + h, x + w - br, y + h);
      this.lineTo(x + bl, y + h);
      if (bl) this.bezierCurveTo(x + bl * k, y + h, x, y + h - bl * k, x, y + h - bl);
      this.lineTo(x, y + tl);
      if (tl) this.bezierCurveTo(x, y + tl * k, x + tl * k, y, x + tl, y);
      this.closePath();
    }
    arc(x, y, radius, from, to, counterclockwise = false) { this.ellipse(x, y, radius, radius, 0, from, to, counterclockwise); }
    ellipse(x, y, rx, ry, rotation, from, to, counterclockwise = false) {
      if (!(rx >= 0 && ry >= 0)) throw new RangeError("arc: radii must not be negative");
      const turn = 2 * Math.PI;
      let sweep = counterclockwise ? from - to : to - from;
      sweep = sweep >= turn ? turn : ((sweep % turn) + turn) % turn;
      if (counterclockwise) sweep = -sweep;
      const c = Math.cos(rotation), s = Math.sin(rotation);
      const at = (u, v) => [x + u * rx * c - v * ry * s, y + u * rx * s + v * ry * c];
      const pieces = Math.max(1, Math.ceil(Math.abs(sweep) / (Math.PI / 2))), step = sweep / pieces, k = (4 / 3) * Math.tan(step / 4);
      const first = at(Math.cos(from), Math.sin(from));
      if (this.#pen) this.lineTo(...first);
      else this.moveTo(...first);
      for (let i = 0; i < pieces; i++) {
        const a = from + step * i, b = a + step, ca = Math.cos(a), sa = Math.sin(a), cb = Math.cos(b), sb = Math.sin(b);
        this.bezierCurveTo(...at(ca - k * sa, sa + k * ca), ...at(cb + k * sb, sb - k * cb), ...at(cb, sb));
      }
    }

    fill(rule = "nonzero") { this.#draw(this.#path, this.#paint(this.#state.fillStyle), rule === "evenodd"); }
    stroke() { this.#stroke(this.#path, [1, 0, 0, 1, 0, 0]); }
    clip(rule = "nonzero") { this.#clip = native.mask(this.width, this.height, this.#path, rule === "evenodd", this.#clip); }
    fillRect(x, y, w, h) { this.#draw(this.#box(x, y, w, h), this.#paint(this.#state.fillStyle), false); }
    strokeRect(x, y, w, h) { this.#stroke(this.#box(x, y, w, h), [1, 0, 0, 1, 0, 0]); }
    clearRect(x, y, w, h) { native.fill(this.pixels, this.width, this.height, this.#clip, 1, this.#box(x, y, w, h), false, { kind: "erase" }); }
    clear(value = "transparent") {
      const pixel = color(value).map((v) => Math.min(Math.max(v, 0), 1) * 255 + 0.5);
      new Uint32Array(this.pixels.buffer).fill(new Uint32Array(new Uint8Array(pixel).buffer)[0]);
    }

    createLinearGradient(x0, y0, x1, y1) { return new CanvasGradient([x0, y0, x1, y1]); }
    createRadialGradient(x0, y0, r0, x1, y1, r1) { return new CanvasGradient([x0, y0, r0, x1, y1, r1]); }

    fillText(text, x, y, options) {
      const line = this.#text(text, x, y, options);
      for (const { span, path } of line.parts)
        native.fill(this.pixels, this.width, this.height, this.#clip, this.#state.globalAlpha, path, false, this.#paint(line.colors[span] ?? this.#state.fillStyle), line.matrix);
      for (const { left, top, right, bottom, width, height, pixels } of line.pictures) {
        const matrix = multiply(line.matrix, [right - left, 0, 0, bottom - top, left, top]);
        native.fill(this.pixels, this.width, this.height, this.#clip, this.#state.globalAlpha, [0, 0, 0, 1, 1, 0, 1, 1, 1, 1, 0, 1, 4], false,
          { kind: "picture", pixels, width, height, matrix }, matrix);
      }
    }
    strokeText(text, x, y, options) {
      const line = this.#text(text, x, y, options);
      for (const { span, path } of line.parts) this.#stroke(path, line.matrix, line.colors[span]);
    }
    measureText(text, options) {
      const { width, height, lines, missing, top, bottom } = native.text(spans(text).text, this.#style(options));
      return { width, height, lines, missing, ascent: top, descent: -bottom };
    }

    drawImage(image, ...at) {
      if (!(image?.pixels instanceof Uint8Array) || (image.format ?? "rgba8") !== "rgba8" || image.pixels.length !== image.width * image.height * 4)
        throw new TypeError("drawImage: expected a CanvasTexture or an object with width, height and rgba8 pixels");
      if (at.length === 2) at = [...at, image.width, image.height];
      if (at.length === 4) at = [0, 0, image.width, image.height, ...at];
      if (at.length !== 8 || !at.every(Number.isFinite)) throw new TypeError("drawImage: expected x, y, then optionally width, height; or a source and a destination rectangle");
      const [sx, sy, sw, sh, x, y, w, h] = at;
      if (!sw || !sh || !w || !h) return;
      const kx = w / sw, ky = h / sh;
      const matrix = multiply(this.#matrix, [kx * image.width, 0, 0, ky * image.height, x - sx * kx, y - sy * ky]);
      const pixels = image === this ? this.pixels.slice() : image.pixels;
      this.#draw(this.#box(x, y, w, h), { kind: "picture", pixels, width: image.width, height: image.height, matrix }, false);
    }

    static {
      for (const name of settings)
        Object.defineProperty(this.prototype, name, {
          get() { return this.#state[name]; },
          set(value) { this.#state[name] = checked(name, value); },
        });
    }

    #from(x, y) { if (!this.#pen) this.moveTo(x, y); }
    #add(op, ...numbers) {
      const [a, b, c, d, e, f] = this.#matrix;
      // Closing goes back to the start, so a line after it needs a new beginning.
      if (op && this.#path.at(-1) === 4) { this.#path.push(0, a * this.#pen[0] + c * this.#pen[1] + e, b * this.#pen[0] + d * this.#pen[1] + f); }
      this.#path.push(op);
      for (let i = 0; i < numbers.length; i += 2) this.#path.push(a * numbers[i] + c * numbers[i + 1] + e, b * numbers[i] + d * numbers[i + 1] + f);
    }
    #box(x, y, w, h) {
      const [a, b, c, d, e, f] = this.#matrix, at = (px, py) => [a * px + c * py + e, b * px + d * py + f];
      return [0, ...at(x, y), 1, ...at(x + w, y), 1, ...at(x + w, y + h), 1, ...at(x, y + h), 4];
    }
    #paint(style) {
      if (style instanceof CanvasGradient) return CanvasGradient.paint(style, this.#matrix);
      return { kind: "solid", color: color(style) };
    }
    #draw(path, paint, evenOdd) { native.fill(this.pixels, this.width, this.height, this.#clip, this.#state.globalAlpha, path, evenOdd, paint); }
    #stroke(path, matrix, color) {
      const s = this.#state;
      native.stroke(this.pixels, this.width, this.height, this.#clip, s.globalAlpha, path, this.#paint(color ?? s.strokeStyle), matrix, this.#matrix,
        s.lineWidth, s.lineCap, s.lineJoin, s.miterLimit);
    }
    #style(options = {}) {
      const s = this.#state;
      return { size: s.fontSize, font: s.font, align: s.textAlign, lineHeight: options.lineHeight ?? s.lineHeight, maxWidth: options.maxWidth ?? 0,
        letterSpacing: options.letterSpacing, features: options.features, direction: options.direction, language: options.language, breakWords: options.breakWords };
    }
    #text(text, x, y, options) {
      const [a, b, c, d] = this.#matrix, parts = spans(text);
      const t = native.text(parts.text, { ...this.#style(options), pixels: Math.sqrt(Math.abs(a * d - b * c)) }), base = this.#state.textBaseline;
      const shift = base === "top" ? t.top : base === "bottom" ? t.bottom : base === "middle" ? (t.top + t.bottom) / 2 : 0;
      return { parts: t.parts, pictures: t.pictures, colors: parts.colors, matrix: multiply(this.#matrix, [1, 0, 0, -1, x, y + shift]) };
    }
  };

  const choices = { lineCap: ["butt", "round", "square"], lineJoin: ["miter", "round", "bevel"], textAlign: ["left", "center", "right", "start", "end"], textBaseline: ["alphabetic", "top", "middle", "bottom"] };
  const checked = (name, value) => {
    if (name === "fillStyle" || name === "strokeStyle") {
      if (!(value instanceof CanvasGradient)) color(value);
    } else if (choices[name]) {
      if (!choices[name].includes(value)) throw new TypeError(`${name}: expected ${choices[name].join(", ")}`);
    } else if (name === "font") {
      if (typeof value !== "string") throw new TypeError("font: expected the name of a font in project.haniya");
    } else if (name === "globalAlpha") {
      if (!(value >= 0 && value <= 1)) throw new RangeError("globalAlpha: expected 0..1");
    } else if (!(value > 0 && Number.isFinite(value))) throw new RangeError(`${name}: expected a positive number`);
    return value;
  };
}
