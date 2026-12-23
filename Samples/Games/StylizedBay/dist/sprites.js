import { Canvas, CanvasTexture, Lens, MeshInstance, Transform, defineAsset, defineComponent, gen, str } from "@haniya/engine";
import { Layer } from "./world";
const HEIGHT = 720;
const INK = "#2b2233", PAPER = "rgba(255,244,222,0.94)", GOLD = "#e8923a", FADED = "rgba(43,34,51,0.55)";
const SpriteName = defineComponent("bay.SpriteName", { name: str() });
const quad = defineAsset("interface.quad", () => gen.panel({ width: 1, height: 1 }));
function spawnInterfaceCamera(ctx) {
  const camera = ctx.spawn({ member: "interface camera" });
  ctx.setTransform(camera, { position: [0, 0, 10] });
  ctx.add(camera, Lens, { orthographic: true, height: HEIGHT, near: 0.1, far: 20, order: 1, layers: Layer.Interface });
}
const halfWidth = (ctx) => HEIGHT / 2 * (ctx.input.width / Math.max(1, ctx.input.height) || 16 / 9);
class Sprite {
  constructor(name, width, height, order, draw, detail = 2) {
    this.name = name;
    this.width = width;
    this.height = height;
    this.order = order;
    this.draw = draw;
    this.detail = detail;
    this.canvas = new CanvasTexture(width * detail, height * detail);
  }
  texture;
  drawn = "";
  canvas;
  show(ctx, state, position = [0, 0, 0], opts = {}) {
    const id = this.find(ctx), scale = state === null ? 0 : opts.scale ?? 1;
    if (state !== null && (this.drawn !== state || !this.texture)) {
      this.canvas.clear();
      this.canvas.save();
      this.canvas.scale(this.detail);
      this.draw(this.canvas, state);
      this.canvas.restore();
      this.drawn = state;
      if (this.texture) ctx.replaceTexture(this.texture, this.canvas);
      else {
        this.texture = ctx.createTexture(this.canvas);
        const material = ctx.createMaterial({ name: this.name, baseTexture: this.texture, unlit: true, alpha: "blend" });
        const mesh = { mesh: ctx.mesh(quad), material, layers: Layer.Interface, castShadows: false, pickable: true };
        if (id === void 0) return this.spawn(ctx, mesh);
        ctx.set(id, MeshInstance, mesh);
      }
    }
    if (id === void 0) return;
    const a = (opts.angle ?? 0) / 2;
    ctx.set(id, Transform, { position, rotation: [0, 0, Math.sin(a), Math.cos(a)], scale: [this.width * scale, this.height * scale, scale ? 1 : 0] });
    ctx.set(id, MeshInstance, { tint: [1, 1, 1, opts.alpha ?? 1] });
  }
  spawn(ctx, mesh) {
    const id = ctx.spawn({ member: `interface.${this.name}` });
    ctx.setTransform(id, { scale: [0, 0, 0] });
    ctx.add(id, MeshInstance, mesh);
    ctx.add(id, Canvas, { layer: 1, order: this.order });
    ctx.add(id, SpriteName, { name: this.name });
  }
  find(ctx) {
    let found;
    ctx.query([SpriteName], (batch) => {
      const at = batch.SpriteName.name.indexOf(this.name);
      if (at >= 0) found = batch.entities[at];
    });
    return found;
  }
}
export {
  FADED,
  GOLD,
  HEIGHT,
  INK,
  PAPER,
  Sprite,
  SpriteName,
  halfWidth,
  spawnInterfaceCamera
};
