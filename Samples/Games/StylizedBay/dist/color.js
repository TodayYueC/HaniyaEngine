import { geometry } from "@haniya/engine";
function linear(hex) {
  const channel = (at) => {
    const c = parseInt(hex.slice(at, at + 2), 16) / 255;
    return c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4;
  };
  return [channel(1), channel(3), channel(5)];
}
const paint = {
  cream: "#f3e4c5",
  peach: "#f0bd8f",
  mint: "#b9d9bd",
  sky: "#a9cfdc",
  rose: "#e4a596",
  straw: "#ecd08a",
  coral: "#d9603f",
  brick: "#b8492f",
  slate: "#4c6b84",
  teal: "#2f7f86",
  plum: "#77506f",
  timber: "#6d4630",
  dark: "#4a3226",
  plank: "#a87850",
  stone: "#9a968f",
  rock: "#77757e",
  iron: "#3f3e4a",
  white: "#f7f1e3",
  leaf: "#5f9a4b",
  pine: "#2f6b55",
  moss: "#7fae52",
  blossom: "#eb9aa8",
  lamp: "#ffd58a"
};
class Builder {
  parts = [];
  add(mesh, color, at = {}) {
    const placed = geometry.transform(mesh, at), [r, g, b] = linear(color);
    const colors = new Float32Array(placed.positions.length / 3 * 4);
    for (let i = 0; i < colors.length; i += 4) colors.set([r, g, b, 1], i);
    this.parts.push({ ...placed, colors });
    return this;
  }
  box(size, color, position, rotation) {
    return this.add(geometry.box({ width: size[0], height: size[1], depth: size[2] }), color, { position, ...rotation ? { rotation } : {} });
  }
  rod(radius, height, color, position, radiusTop = radius, segments = 10) {
    return this.add(geometry.cylinder({ radiusBottom: radius, radiusTop, height, segments }), color, { position });
  }
  get empty() {
    return this.parts.length === 0;
  }
  build() {
    return geometry.merge(this.parts);
  }
}
export {
  Builder,
  linear,
  paint
};
