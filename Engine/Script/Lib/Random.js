// Repeatable random numbers (sfc32 seeded through splitmix32) and curve sampling.
(native, lib) => {
  "use strict";
  const { Vec3 } = lib;

  const mixer = (state) => () => {
    state = (state + 0x9e3779b9) | 0;
    let z = state;
    z = Math.imul(z ^ (z >>> 16), 0x21f0aaad);
    z = Math.imul(z ^ (z >>> 15), 0x735a2d97);
    return (z ^ (z >>> 15)) >>> 0;
  };
  const textHash = (text, seed) => {
    let h = seed ^ 0x811c9dc5;
    for (let i = 0; i < text.length; i++) h = Math.imul(h ^ text.charCodeAt(i), 0x01000193);
    return h >>> 0;
  };

  lib.SeededRng = class SeededRng {
    #a; #b; #c; #d;
    constructor(seed = 1) {
      let low, high;
      if (typeof seed === "bigint") {
        low = Number(BigInt.asUintN(32, seed));
        high = Number(BigInt.asUintN(32, seed >> 32n));
      } else if (typeof seed === "string") {
        low = textHash(seed, 0);
        high = textHash(seed, 0x5bd1e995);
      } else if (Number.isFinite(seed)) {
        low = seed >>> 0;
        high = textHash(String(seed), 0);
      } else throw new TypeError("SeededRng: expected a finite number, bigint or string as seed");
      const a = mixer(low), b = mixer(high);
      [this.#a, this.#b, this.#c, this.#d] = [a(), b(), a() ^ b(), 1];
      for (let i = 0; i < 12; i++) this.uint32();
    }
    uint32() {
      const t = (((this.#a + this.#b) | 0) + this.#d) | 0;
      this.#d = (this.#d + 1) | 0;
      this.#a = this.#b ^ (this.#b >>> 9);
      this.#b = (this.#c + (this.#c << 3)) | 0;
      this.#c = (((this.#c << 21) | (this.#c >>> 11)) + t) | 0;
      return t >>> 0;
    }
    next() { return this.uint32() / 4294967296; }
    float(min, max) { return min + (max - min) * this.next(); }
    int(min, max) {
      if (!Number.isInteger(min) || !Number.isInteger(max) || max < min) throw new RangeError("SeededRng.int: expected integers with min <= max");
      return min + Math.floor(this.next() * (max - min + 1));
    }
    bool(chance = 0.5) { return this.next() < chance; }
    pick(items) {
      if (!items.length) throw new RangeError("SeededRng.pick: the list is empty");
      return items[Math.floor(this.next() * items.length)];
    }
    shuffle(items) {
      const out = Array.from(items);
      for (let i = out.length - 1; i > 0; i--) {
        const j = Math.floor(this.next() * (i + 1));
        [out[i], out[j]] = [out[j], out[i]];
      }
      return out;
    }
    gaussian(mean = 0, deviation = 1) {
      return mean + deviation * Math.sqrt(-2 * Math.log(1 - this.next())) * Math.cos(2 * Math.PI * this.next());
    }
    inCircle(radius = 1) {
      const r = radius * Math.sqrt(this.next()), a = 2 * Math.PI * this.next();
      return [r * Math.cos(a), r * Math.sin(a)];
    }
    onSphere(radius = 1) {
      const y = 1 - 2 * this.next(), a = 2 * Math.PI * this.next(), r = Math.sqrt(1 - y * y);
      return [radius * r * Math.cos(a), radius * y, radius * r * Math.sin(a)];
    }
    inSphere(radius = 1) { return Vec3.scale(this.onSphere(), radius * Math.cbrt(this.next())); }
    fork(name) {
      const child = new SeededRng(0);
      const mix = mixer(textHash(String(name), this.#a ^ this.#d));
      child.state = [this.#a ^ mix(), this.#b ^ mix(), this.#c ^ mix(), 1].map((v) => v >>> 0);
      for (let i = 0; i < 12; i++) child.uint32();
      return child;
    }
    get state() { return [this.#a >>> 0, this.#b >>> 0, this.#c >>> 0, this.#d >>> 0]; }
    set state(s) {
      if (s.length !== 4 || !s.every(Number.isFinite)) throw new TypeError("SeededRng.state: expected the four numbers that state returned");
      [this.#a, this.#b, this.#c, this.#d] = s.map((v) => v | 0);
    }
  };

  const mix = (points, weights) => points[0].map((_, k) => points.reduce((sum, p, i) => sum + p[k] * weights[i], 0));
  const count = (value, least, name) => {
    if (!Number.isInteger(value) || value < least) throw new RangeError(`${name}: expected an integer of at least ${least}`);
    return value;
  };
  const distance = (a, b) => Math.sqrt(a.reduce((sum, v, k) => sum + (v - b[k]) * (v - b[k]), 0));

  const Curve = {
    bezier: (points, segments = 16) => {
      count(segments, 1, "Curve.bezier");
      if (points.length < 4 || points.length % 3 !== 1) throw new RangeError("Curve.bezier: expected 4 points, or 3 more for every further piece");
      const out = [[...points[0]]];
      for (let i = 0; i + 3 < points.length; i += 3)
        for (let s = 1; s <= segments; s++) {
          const t = s / segments, u = 1 - t;
          out.push(s === segments ? [...points[i + 3]] : mix(points.slice(i, i + 4), [u * u * u, 3 * u * u * t, 3 * u * t * t, t * t * t]));
        }
      return out;
    },
    catmullRom: (points, { segments = 16, closed = false } = {}) => {
      count(segments, 1, "Curve.catmullRom");
      const n = points.length;
      if (n < 2 || (closed && n < 3)) throw new RangeError("Curve.catmullRom: expected at least 2 points, or 3 when closed");
      const at = (i) => {
        if (closed) return points[(i + n) % n];
        if (i < 0) return points[0].map((v, k) => 2 * v - points[1][k]);
        if (i >= n) return points[n - 1].map((v, k) => 2 * v - points[n - 2][k]);
        return points[i];
      };
      const out = [];
      const pieces = closed ? n : n - 1;
      for (let i = 0; i < pieces; i++) {
        const [p0, p1, p2, p3] = [at(i - 1), at(i), at(i + 1), at(i + 2)];
        // Centripetal spacing: no loops or cusps between uneven points.
        const step = (a, b) => Math.sqrt(distance(a, b)) || 1e-6;
        const t1 = step(p0, p1), t2 = t1 + step(p1, p2), t3 = t2 + step(p2, p3);
        for (let s = 0; s < segments; s++) {
          const t = t1 + ((t2 - t1) * s) / segments;
          out.push(p1.map((_, k) => {
            const a1 = ((t1 - t) * p0[k] + t * p1[k]) / t1;
            const a2 = ((t2 - t) * p1[k] + (t - t1) * p2[k]) / (t2 - t1);
            const a3 = ((t3 - t) * p2[k] + (t - t2) * p3[k]) / (t3 - t2);
            const b1 = ((t2 - t) * a1 + t * a2) / t2, b2 = ((t3 - t) * a2 + (t - t1) * a3) / (t3 - t1);
            return ((t2 - t) * b1 + (t - t1) * b2) / (t2 - t1);
          }));
        }
      }
      if (!closed) out.push([...points[n - 1]]);
      return out;
    },
    length: (points, closed = false) => {
      let sum = 0;
      for (let i = 1; i < points.length; i++) sum += distance(points[i - 1], points[i]);
      return closed && points.length > 1 ? sum + distance(points[points.length - 1], points[0]) : sum;
    },
    resample: (points, amount, closed = false) => {
      count(amount, closed ? 1 : 2, "Curve.resample");
      if (points.length < 2) throw new RangeError("Curve.resample: expected at least 2 points");
      const line = closed ? [...points, points[0]] : points;
      const step = Curve.length(line) / (closed ? amount : amount - 1);
      const out = [];
      let index = 1, passed = 0, piece = distance(line[0], line[1]);
      for (let i = 0; i < amount; i++) {
        const target = step * i;
        while (passed + piece < target && index + 1 < line.length) {
          passed += piece;
          piece = distance(line[index], line[++index]);
        }
        const t = piece ? Math.min((target - passed) / piece, 1) : 0;
        out.push(line[index - 1].map((v, k) => v + (line[index][k] - v) * t));
      }
      if (!closed) out[amount - 1] = [...points[points.length - 1]];
      return out;
    },
  };
  lib.Curve = Object.freeze(Curve);
}
