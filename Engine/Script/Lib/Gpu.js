// ctx.pick, ctx.readTexture, ctx.readTarget and ctx.readBuffer: what the graphics card says about the next picture.
(native, lib) => {
  "use strict";
  const { Pending } = native;
  const arrays = { Uint8: Uint8Array, Uint16: Uint16Array, Uint32: Uint32Array, Int8: Int8Array, Int16: Int16Array, Int32: Int32Array, Float32: Float32Array };
  const pixels = ({ width, height, channels, numbers }, data) => ({ width, height, channels, data: new arrays[numbers](data) });
  const image = (kind) => (what, region) => {
    const answer = native.askGpu(kind, what, region);
    return typeof answer === "object" ? Pending.settled(pixels(answer, answer.data)) : new Pending(answer, (text, data) => pixels(JSON.parse(text), data));
  };
  native.context({
    pick: (x, y) => new Pending(native.askGpu("pick", x, y), (text) => {
      const seen = JSON.parse(text);
      return seen && { ...seen, entity: BigInt(seen.entity) };
    }),
    readTexture: image("readTexture"),
    readTarget: image("readTarget"),
    readBuffer: (buffer, range) => new Pending(native.askGpu("readBuffer", buffer, range), (text, data) => data),
  });
}
