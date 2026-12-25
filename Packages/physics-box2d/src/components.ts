import { bool, defineComponent, defineEvent, entity, f32, str, vec2 } from "@haniya/engine";

/** What others bump into. Alone it never moves, though a script may move it; at or below an entity with a Body it is a part of that body. */
export const Collider = defineComponent("physics2d.Collider", {
  /** "box", "circle", "capsule", "hull" (the convex hull of what the entity shows) or "mesh" (all of what it shows, hollows included). */
  shape: str("box"),
  /** A name given to physics.putOutline or putLine; instead of a shape. */
  baked: str(),
  /** One of the layers of physics.configure. */
  layer: str("default"),
  /** Width and height, times the scale of the entity; [0, 0] fits the shape to what the entity shows. */
  size: vec2(),
  /** Of the shape, from the origin of the entity. */
  center: vec2(),
  /** Radians. */
  turn: f32(),
  friction: f32(0.5),
  /** 0 stays down, 1 bounces back up all the way. */
  bounce: f32(),
  /** Kilograms in a square metre. */
  density: f32(1),
  /** Only notices what enters: Contact events, and nothing is stopped. */
  sensor: bool(),
  /** A conveyor belt: units in a second along its top. */
  surface: f32(),
  /** Slows down what rolls: 0.05 is a ball on grass. */
  rolling: f32(),
  /** Holds only what comes from above, along the y axis of the body: a platform to jump through. */
  oneWay: bool(),
});

/** Moves by the laws of physics, with the Colliders at its entity and below. */
export const Body = defineComponent("physics2d.Body", {
  /** "dynamic", or "kinematic": moved only by the script, by its Transform or its velocity, and nothing pushes it back. */
  kind: str("dynamic"),
  /** Kilograms; 0 weighs the colliders by their density. */
  mass: f32(),
  /** Units in a second; written after every step, and setting it changes how the body moves. */
  velocity: vec2(),
  /** Radians in a second. */
  spin: f32(),
  /** Times the gravity of the world. */
  gravity: f32(1),
  /** How much of the speed is lost in a second. */
  damping: f32(),
  spinDamping: f32(),
  /** So small and fast that it could pass through other moving bodies between two steps. What stands still stops it anyway. */
  bullet: bool(),
  sleeps: bool(true),
  /** Whether it rests; true puts it to sleep, false wakes it. */
  asleep: bool(),
  /** False stays upright. */
  turns: bool(true),
});

/** Holds the body at or above its entity to another, or to the world. A body with several joints has them at entities below it. */
export const Joint = defineComponent("physics2d.Joint", {
  /** "hinge", "slider", "distance" (a rope or a spring), "fixed", "wheel" (at the wheel, with `to` the car: turns, and gives way along the
      axis) or "pull" (towards `toAnchor` like the hand of the player, with no more than `strength`). */
  kind: str("hinge"),
  /** "speed" keeps `target` as speed of a hinge, slider or wheel, "place" goes to `target` as angle or distance. */
  motor: str(),
  /** Any entity of the other body; none for the world. */
  to: entity(),
  /** Where it holds, from the origin of the entity; */
  anchor: vec2(),
  /** for distance and pull, where it holds the other one, or a point of the world. */
  toAnchor: vec2(),
  /** What a slider slides along and a wheel gives way along, in the space of the entity. */
  axis: vec2([0, 1]),
  /** How far it goes, from how things stand when it is made: radians of a hinge, units of a slider or wheel. For distance the length itself.
      Both 0: a hinge and a slider are free, a distance stays as it is. */
  min: f32(),
  max: f32(),
  /** How often it swings in a second when it gives way; 0 is stiff. */
  spring: f32(),
  springDamping: f32(1),
  target: f32(),
  /** The most that the motor or the pull can do; 0 for as much as it takes. */
  strength: f32(),
  /** Whether both bodies still bump into each other. */
  collide: bool(),
  /** The force that tears it apart, with a JointBroke event; 0 never does. */
  breaks: f32(),
  /** Set when it broke; false again mends it, as things are then. */
  broken: bool(),
  /** What it held in the last step, */
  force: f32(),
  /** and the angle of a hinge, the place of a slider or the length of a distance. */
  at: f32(),
});

/** Two things began to touch, or stopped. `a` and `b` are entities with a Body or a lone Collider; `aPart` and `bPart` those of the Colliders
    that touch. For `begins` there is a point, the direction from a to b, and how fast they met. */
export const Contact = defineEvent("physics2d.Contact", {
  a: entity(), b: entity(), aPart: entity(), bPart: entity(), begins: bool(), sensor: bool(), point: vec2(), normal: vec2(), speed: f32(),
});
export const JointBroke = defineEvent("physics2d.JointBroke", { joint: entity(), a: entity(), b: entity(), force: f32() });
