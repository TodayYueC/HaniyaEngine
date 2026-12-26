import { bool, defineComponent, defineEvent, entity, f32, str, vec3 } from "@haniya/engine";
const Ground = defineComponent("navigation.Ground", {
  /** A name for this kind of ground, such as "water", which nav.filter gives a price. */
  area: str(),
  /** Nobody stands on it. */
  solid: bool()
});
const Block = defineComponent("navigation.Block", {
  /** "box" or "cylinder". */
  kind: str("box"),
  /** Along x, y and z of the entity. */
  size: vec3([1, 1, 1]),
  /** Where its middle is, seen from the entity. */
  center: vec3([0, 0, 0]),
  /** Empty: in the way. */
  area: str()
});
const Link = defineComponent("navigation.Link", {
  /** Both ends as the entity sees them; each has to be near ground. */
  from: vec3(),
  to: vec3(),
  /** It can be gone back. */
  both: bool(),
  /** How far from its ends ground is looked for. */
  radius: f32(0.6),
  area: str()
});
const Agent = defineComponent("navigation.Agent", {
  /** The name of its nav.mesh; the first one when empty. */
  mesh: str(),
  /** The name of its nav.filter. */
  filter: str(),
  target: vec3(),
  /** On its way; false again when it arrived. */
  going: bool(),
  /** Metres in a second. */
  speed: f32(3.5),
  /** Metres in a second, in every second; 0 is at once. */
  acceleration: f32(12),
  /** For the others; that of its mesh when 0. */
  radius: f32(),
  /** So close to the target is there. */
  near: f32(0.15),
  /** How fast it turns its +z to where it goes, in radians in a second; 0 leaves its rotation alone. */
  turns: f32(10),
  /** How much it keeps away from the others, in metres in a second. */
  apart: f32(0.5),
  /** It walks around the others. */
  avoids: bool(true),
  /** It moves the entity. Without, something else does, such as the Character of a physics package, and `velocity` says how. */
  moves: bool(true),
  /** How it moves, or, without `moves`, should be moved. */
  velocity: vec3()
});
const Arrived = defineEvent("navigation.Arrived", { entity: entity(), reached: bool() });
const Crossing = defineEvent("navigation.Crossing", { entity: entity(), link: entity(), from: vec3(), to: vec3(), seconds: f32() });
export {
  Agent,
  Arrived,
  Block,
  Crossing,
  Ground,
  Link
};
