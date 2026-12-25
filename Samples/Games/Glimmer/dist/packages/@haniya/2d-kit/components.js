import { bool, defineComponent, defineEvent, entity, f32, i32, str, vec2, vec3, vec4 } from "@haniya/engine";
const Sprite = defineComponent("kit2d.Sprite", {
  /** Its name in sprites.atlas; nothing is shown when empty. A SpriteAnimation goes before it. */
  image: str(),
  /** The name of a sprites.look. */
  look: str(),
  flipX: bool(),
  flipY: bool(),
  /** Width and height in the world instead of its own; 0 leaves it. Pictures with a border keep that at its size: panels, buttons and speech bubbles. */
  size: vec2(),
  /** "stretch", or "tile" for its middle again and again. */
  fill: str("stretch"),
  /** Multiplies its colours; the last number makes it transparent. */
  color: vec4([1, 1, 1, 1]),
  /** Which cameras see it, as in MeshInstance. */
  layers: i32(1),
  /** How bright it is by itself where lights are used: 1 is as if there was no night, more shines. */
  glow: f32()
});
const SpriteAnimation = defineComponent("kit2d.SpriteAnimation", {
  /** Another one begins at its start. */
  clip: str(),
  /** Seconds since its start. */
  time: f32(),
  /** Below 0 plays backwards. */
  speed: f32(1),
  /** False again when a clip that does not loop has ended. */
  playing: bool(true),
  /** The clip that comes after one that does not loop. */
  then: str()
});
const TileMap = defineComponent("kit2d.TileMap", {
  map: str(),
  /** The name of a sprites.look. */
  look: str(),
  layers: i32(1),
  color: vec4([1, 1, 1, 1]),
  glow: f32()
});
const Ordered = defineComponent("kit2d.Ordered", {
  /** Where it stands on the ground, above or below its own place. */
  foot: f32(),
  /** The z where y is 0. */
  z: f32(),
  /** How much z one unit of y makes. */
  scale: f32(1e-3)
});
const Light2D = defineComponent("kit2d.Light2D", {
  color: vec3([1, 1, 1]),
  intensity: f32(1),
  /** How far it reaches. */
  radius: f32(5),
  /** 1 fades evenly; more is brighter near its middle. */
  falloff: f32(1.5),
  /** Radians of a cone around its x; a whole circle by default. */
  angle: f32(Math.PI * 2),
  /** Radians over which the edge of the cone fades. */
  soft: f32(0.2),
  /** How large the lamp itself is: shadows are softer behind larger ones. */
  size: f32(0.15),
  /** How high above the ground it hangs, for pictures with normals. */
  height: f32(1),
  /** How far it shines into what ends it, so that walls are seen. */
  into: f32(0.4),
  shadows: bool(true),
  on: bool(true)
});
const Occluder2D = defineComponent("kit2d.Occluder2D", {
  /** "box", "circle" or a name given to lights.shape. */
  shape: str("box"),
  size: vec2([1, 1]),
  center: vec2()
});
const Camera2D = defineComponent("kit2d.Camera2D", {
  follow: entity(),
  /** Seen from what it follows. */
  offset: vec2(),
  /** How quickly it follows; 0 is at once. */
  smooth: f32(8),
  /** Width and height around its middle in which something moves without it. */
  dead: vec2(),
  /** Left, bottom, right and top of what may be seen. All 0 is no limit. */
  limits: vec4(),
  /** Pixels of the screen that one pixel of the art takes, as a whole number: the height of the Lens follows from it. 0 leaves the Lens alone. */
  zoom: i32(),
  /** Pixels of the art in one unit of the world, for zoom. */
  pixels: f32(16),
  /** How strongly it shakes now, in units; fades by itself. */
  shake: f32()
});
const Cue = defineEvent("kit2d.Cue", { entity: entity(), clip: str(), cue: str() });
const Ended = defineEvent("kit2d.Ended", { entity: entity(), clip: str() });
const TilePiece = defineComponent("kit2d.TilePiece", { map: entity(), layer: i32(), x: i32(), y: i32(), atlas: i32() });
export {
  Camera2D,
  Cue,
  Ended,
  Light2D,
  Occluder2D,
  Ordered,
  Sprite,
  SpriteAnimation,
  TileMap,
  TilePiece
};
