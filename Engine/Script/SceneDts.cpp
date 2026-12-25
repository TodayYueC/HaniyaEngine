// TypeScript declarations of Lib/Scene.js.
#include "Internal.hpp"
#include <ostream>

namespace haniya::script {
void emitSceneDts(std::ostream& out) {
    out << R"(  /** An image as content, or how to read one. */
  export type StaticTexture = ContentNode | (Omit<MaterialTextureDesc, "texture"> & { texture: ContentNode });
  type StaticTextureSlots = "baseTexture" | "normalTexture" | "metallicRoughnessTexture" | "occlusionTexture" | "emissiveTexture" | "specularTexture" | "specularColorTexture"
    | "clearcoatTexture" | "clearcoatRoughnessTexture" | "clearcoatNormalTexture" | "sheenColorTexture" | "sheenRoughnessTexture" | "anisotropyTexture"
    | "iridescenceTexture" | "iridescenceThicknessTexture";
  /** What ctx.createMaterial takes, with images as content: asset.texture(path), gen.image(canvas) or defineAsset. Buffers are given in a step. */
  export type StaticMaterialDesc = Omit<MaterialDesc, StaticTextureSlots | "from" | "buffers" | "textures" | "name">
    & { [K in StaticTextureSlots]?: StaticTexture }
    & { textures?: Record<string, ContentNode | (Omit<Extract<TextureBindingInput, { texture: unknown }>, "texture"> & { texture: ContentNode })> };
  /** A material that the build makes once. In a step it is ctx.material(it), which scripts may replace and share like those of ctx.createMaterial. */
  export function defineMaterial(key: string, desc: StaticMaterialDesc | ((generator: GeneratorContext) => StaticMaterialDesc), opts?: AssetOptions): ContentNode;

  /** Values for a component of a static object. Fields that hold an entity take another object of the scene. */
  export type StaticComponent<S extends ComponentSchema> = {
    [K in keyof S]?: S[K] extends FieldToken<string, infer V, unknown> ? (V extends EntityId ? StaticObject | EntityId : V) : never;
  };
  export interface StaticObjectDesc {
    position?: ReadonlyVec3; rotation?: ReadonlyVec4; scale?: ReadonlyVec3 | number;
    /** One mesh on the object itself: content, or arrays as geometry.* returns them. */
    mesh?: ContentNode | string | StandardMeshDesc;
    /** Everything in a model as children, or in another scene: what defineScene returned, or the name of a scene file. Changing that scene changes
        it everywhere, except for what was changed by hand on this object. */
    model?: ContentNode | string;
    /** Worn instead of its own: by the mesh, or by everything in the model or scene. */
    material?: ContentNode | string | StaticMaterialDesc;
    /** By slot of the mesh. */
    materials?: readonly (ContentNode | string | StaticMaterialDesc)[];
    tint?: Vec4Tuple; params?: Vec4Tuple; layers?: number; castShadows?: boolean; pickable?: boolean;
    /** False hides it with everything below; scripts show it again with layers. */
    visible?: boolean;
    light?: LightData; lens?: LensData; canvas?: CanvasData;
  }
  export interface StaticObject extends StaticObjectDesc {
    /** Its name behind those of the groups it is in: "village/house0". */
    readonly key: string;
    readonly parent: StaticObject | null;
    /** An object below this one; without a description, a group. Repeated names become "tree", "tree#2" and so on. Changes made by hand follow
        the name, so give things that matter a name of their own. */
    add(name: string, desc?: StaticObjectDesc): StaticObject;
    /** Gives it a component of the game, or Light, Lens or Canvas. */
    with<S extends ComponentSchema>(component: ComponentRef<string, S>, data?: StaticComponent<S>): this;
    with(component: LightRef, data?: LightData): this;
    with(component: LensRef, data?: LensData): this;
    with(component: CanvasRef, data?: CanvasData): this;
  }
  export interface SceneOptions extends AssetOptions {
    /** False keeps it out of the world until something shows it: ctx.scenes.open, ctx.spawnModel, or an object of another scene with it as model.
        That is also what onDemand means, which keeps it out of memory as well. */
    place?: boolean;
  }
  /**
   * A place built with code, as with Three.js: loops, functions and groups. The build runs the function once and keeps the objects; the game loads
   * them without running it. Every object can be moved, replaced, copied and deleted by hand, and stays so when the code changes.
   *
   * They are ordinary entities from the first step on: ctx.sceneObject(scene, "village/house0") finds one, and queries see their components.
   */
  export function defineScene(key: string, build: (scene: StaticObject, generator: GeneratorContext) => void, opts?: SceneOptions): ContentNode;
)";
}
}  // namespace haniya::script
