import { Canvas, CanvasTexture, Lens, MeshInstance, Transform, defineAsset, defineComponent, gen, str, type EntityId, type MeshInstanceData, type StepContext, type TextureHandle, type Vec3 } from "@haniya/engine";
import { Layer } from "./world";

/** The interface is laid out on a picture 720 units high, whatever the window is. */
export const HEIGHT = 720;
export const INK = "#2b2233", PAPER = "rgba(255,244,222,0.94)", GOLD = "#e8923a", FADED = "rgba(43,34,51,0.55)";
/** Finds the entity of a sprite again after the scripts were loaded anew. */
export const SpriteName = defineComponent("bay.SpriteName", { name: str() });
const quad = defineAsset("interface.quad", () => gen.panel({ width: 1, height: 1 }));

export function spawnInterfaceCamera(ctx: StepContext): void {
  const camera = ctx.spawn({ member: "interface camera" });
  ctx.setTransform(camera, { position: [0, 0, 10] });
  ctx.add(camera, Lens, { orthographic: true, height: HEIGHT, near: 0.1, far: 20, order: 1, layers: Layer.Interface });
}
/** Half the width of the picture: positions count from its centre, y up. */
export const halfWidth = (ctx: StepContext) => (HEIGHT / 2) * (ctx.input.width / Math.max(1, ctx.input.height) || 16 / 9);

/** A picture that the scripts draw. It is only drawn again when what it depends on changes. */
export class Sprite {
  private texture: TextureHandle | undefined;
  private drawn = "";
  private readonly canvas: CanvasTexture;
  constructor(readonly name: string, readonly width: number, readonly height: number, private readonly order: number, private readonly draw: (c: CanvasTexture, state: string) => void, private readonly detail = 2) {
    this.canvas = new CanvasTexture(width * detail, height * detail);
  }
  show(ctx: StepContext, state: string | null, position: Vec3 = [0, 0, 0], opts: { scale?: number; angle?: number; alpha?: number } = {}): void {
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
        const mesh: MeshInstanceData = { mesh: ctx.mesh(quad), material, layers: Layer.Interface, castShadows: false, pickable: true };
        if (id === undefined) return this.spawn(ctx, mesh);
        ctx.set(id, MeshInstance, mesh);
      }
    }
    if (id === undefined) return;
    const a = (opts.angle ?? 0) / 2;
    ctx.set(id, Transform, { position, rotation: [0, 0, Math.sin(a), Math.cos(a)], scale: [this.width * scale, this.height * scale, scale ? 1 : 0] });
    ctx.set(id, MeshInstance, { tint: [1, 1, 1, opts.alpha ?? 1] });
  }
  private spawn(ctx: StepContext, mesh: MeshInstanceData): void {
    const id = ctx.spawn({ member: `interface.${this.name}` });
    ctx.setTransform(id, { scale: [0, 0, 0] });
    ctx.add(id, MeshInstance, mesh);
    ctx.add(id, Canvas, { layer: 1, order: this.order });
    ctx.add(id, SpriteName, { name: this.name });
  }
  private find(ctx: StepContext): EntityId | undefined {
    let found: EntityId | undefined;
    ctx.query([SpriteName], batch => { const at = batch.SpriteName.name.indexOf(this.name); if (at >= 0) found = batch.entities[at] as EntityId; });
    return found;
  }
}
