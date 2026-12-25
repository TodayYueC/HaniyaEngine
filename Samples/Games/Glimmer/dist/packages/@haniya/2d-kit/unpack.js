function bytesOf(base64) {
  const letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", out = [];
  let bits = 0, held = 0;
  for (const c of base64) {
    const v = letters.indexOf(c);
    if (v < 0) continue;
    held = (held << 6 | v) & 65535, bits += 6;
    if (bits >= 8) bits -= 8, out.push(held >> bits & 255);
  }
  return Uint8Array.from(out);
}
function treeOf(lengths) {
  const count = new Uint16Array(16), first = new Uint16Array(16), symbol = new Uint16Array(lengths.length);
  for (let i = 0; i < lengths.length; ++i) count[lengths[i]]++;
  count[0] = 0;
  for (let i = 1; i < 16; ++i) first[i] = first[i - 1] + count[i - 1];
  for (let i = 0; i < lengths.length; ++i) if (lengths[i]) symbol[first[lengths[i]]++] = i;
  return { count, symbol };
}
const steps = (extra, start) => {
  let at = start;
  return extra.map((e) => {
    const v = at;
    at += 1 << e;
    return v;
  });
};
const kLengthBits = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0], kLengths = [...steps(kLengthBits.slice(0, 28), 3), 258];
const kFarBits = Array.from({ length: 30 }, (_, i) => Math.max(0, (i >> 1) - 1)), kFars = steps(kFarBits, 1);
const kOrder = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15];
function inflate(from) {
  let at = 0, bit = 0, out = new Uint8Array(Math.max(1024, from.length * 4)), size = 0;
  const bad = () => {
    throw new RangeError("the packed data is damaged");
  };
  if (from[0] === 31 && from[1] === 139) {
    const flags = from[3];
    at = 10;
    if (flags & 4) at += 2 + from[at] + from[at + 1] * 256;
    for (const f of [8, 16]) if (flags & f) {
      while (from[at]) ++at;
      ++at;
    }
    if (flags & 2) at += 2;
  } else at = 2;
  const take = (n) => {
    let v = 0;
    for (let i = 0; i < n; ++i) {
      if (at >= from.length) bad();
      v |= (from[at] >> bit & 1) << i;
      if (++bit === 8) bit = 0, ++at;
    }
    return v;
  };
  const next = (t) => {
    let code = 0, first = 0, index = 0;
    for (let n = 1; n < 16; ++n) {
      code |= take(1);
      const c = t.count[n];
      if (code - c < first) return t.symbol[index + (code - first)];
      index += c, first = first + c << 1, code <<= 1;
    }
    return bad();
  };
  const put = (v) => {
    if (size === out.length) {
      const more = new Uint8Array(size * 2);
      more.set(out);
      out = more;
    }
    out[size++] = v;
  };
  for (let last = 0; !last; ) {
    last = take(1);
    const kind = take(2);
    if (kind === 0) {
      if (bit) bit = 0, ++at;
      const n = from[at] | from[at + 1] << 8;
      at += 4;
      if (at + n > from.length) bad();
      for (let i = 0; i < n; ++i) put(from[at++]);
      continue;
    }
    if (kind === 3) bad();
    let long, far;
    if (kind === 1) long = treeOf(Array.from({ length: 288 }, (_, i) => i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8)), far = treeOf(new Uint8Array(30).fill(5));
    else {
      const a = take(5) + 257, b = take(5) + 1, c = take(4) + 4, small = new Uint8Array(19), lengths = [];
      for (let i = 0; i < c; ++i) small[kOrder[i]] = take(3);
      const code = treeOf(small);
      while (lengths.length < a + b) {
        const s = next(code);
        if (s < 16) lengths.push(s);
        else {
          const [v, n] = s === 16 ? [lengths.at(-1) ?? bad(), 3 + take(2)] : [0, s === 17 ? 3 + take(3) : 11 + take(7)];
          for (let i = 0; i < n; ++i) lengths.push(v);
        }
      }
      long = treeOf(lengths.slice(0, a)), far = treeOf(lengths.slice(a, a + b));
    }
    for (let s = next(long); s !== 256; s = next(long)) {
      if (s < 256) {
        put(s);
        continue;
      }
      const n = kLengths[s - 257] + take(kLengthBits[s - 257]), f = next(far), back = kFars[f] + take(kFarBits[f]);
      if (back > size) bad();
      for (let i = 0; i < n; ++i) put(out[size - back]);
    }
  }
  return out.slice(0, size);
}
export {
  bytesOf,
  inflate
};
