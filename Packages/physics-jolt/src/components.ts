import { bool, defineComponent, defineEvent, entity, f32, str, vec2, vec3, vec4 } from "@haniya/engine";

/** What others bump into. Alone it never moves, though a script may move it; at or below an entity with a Body it is a part of that body. */
export const Collider = defineComponent("physics.Collider", {
  /** "box", "sphere", "capsule", "cylinder", "hull" (the convex hull of the meshes that the entity shows) or "mesh" (their triangles, for what does not move). */
  shape: str("box"),
  /** The key of what gen.collision made, or a name given to physics.putMesh, putHull or putHeights; instead of a shape. */
  baked: str(),
  /** One of the layers of physics.configure. */
  layer: str("default"),
  /** Width, height and depth, times the scale of the entity; [0, 0, 0] fits the shape to what the entity shows. Spheres, capsules and cylinders stand along y. */
  size: vec3(),
  /** Of the shape, from the origin of the entity. */
  center: vec3(),
  turn: vec4([0, 0, 0, 1]),
  friction: f32(0.5),
  /** 0 stays down, 1 bounces back up all the way. */
  bounce: f32(),
  /** Kilograms in a cubic metre: water 1000, wood 600, steel 7800. */
  density: f32(1000),
  /** Only notices what enters: physics.Contact events, and nothing is stopped. */
  sensor: bool(),
  /** A conveyor belt: metres in a second along the axes of the entity. */
  surface: vec3(),
});

/** Moves by the laws of physics, with the Colliders at its entity and below. */
export const Body = defineComponent("physics.Body", {
  /** "dynamic", or "kinematic": moved only by the script, by its Transform or its velocity, and nothing pushes it back. */
  kind: str("dynamic"),
  /** Kilograms; 0 weighs the colliders by their density. */
  mass: f32(),
  /** Metres in a second; written after every step, and setting it changes how the body moves. */
  velocity: vec3(),
  /** Radians in a second around the axes of the world. */
  spin: vec3(),
  /** Times the gravity of the world. */
  gravity: f32(1),
  /** How much of the speed is lost in a second. */
  damping: f32(0.05),
  spinDamping: f32(0.05),
  /** So small and fast that it could pass through walls between two steps: checks its whole way. */
  bullet: bool(),
  sleeps: bool(true),
  /** Whether it rests; true puts it to sleep, false wakes it. */
  asleep: bool(),
  /** 0 keeps the body from moving along an axis of the world, */
  moves: vec3([1, 1, 1]),
  /** or turning around one: [0, 1, 0] stays upright. */
  turns: vec3([1, 1, 1]),
});

/** Holds the body at or above its entity to another, or to the world. A body with several joints has them at entities below it. */
export const Joint = defineComponent("physics.Joint", {
  /** "fixed", "point" (turns freely around a point), "distance" (a rope or a spring), "hinge", "slider", "cone", "swingTwist" (a shoulder),
      "sixDof" (every direction by itself), "gear" (two hinged bodies turn together) or "pulley". */
  kind: str("point"),
  /** Drives a hinge or a slider: "speed" keeps `target` as speed, "place" goes to `target` as angle or distance; a swingTwist and a sixDof go to `targetTurn` with "place". */
  motor: str(),
  /** Any entity of the other body; none for the world. */
  to: entity(),
  /** Where it holds, from the origin of the entity; */
  anchor: vec3(),
  /** for distance and pulley, where it holds the other one. */
  toAnchor: vec3(),
  /** What a hinge or gear turns around, a slider slides along, and a cone or swingTwist points along. In the space of the entity. */
  axis: vec3([0, 1, 0]),
  /** For gear, the axis of the other body, in its space. */
  toAxis: vec3([0, 1, 0]),
  /** Across the axis: where the second angle of `swing` leans, and the y of a sixDof. */
  side: vec3(),
  /** For pulley, the points in the world that the rope runs over. */
  over: vec3(),
  toOver: vec3(),
  /** How far it goes, from how things stand when it is made: radians of a hinge or a twist, metres of a slider. For distance and pulley the length itself. Both 0: a
      hinge and a slider are free, a distance stays as it is. */
  min: f32(),
  max: f32(),
  /** Half the opening of a cone in radians, and of a swingTwist in both directions. */
  swing: vec2([0.5, 0.5]),
  /** For sixDof, along and around x, y and z: both 0 holds, a minimum above the maximum is free. */
  moveMin: vec3(),
  moveMax: vec3(),
  turnMin: vec3(),
  turnMax: vec3(),
  /** How often its limits swing in a second when they give way like a spring; 0 is hard. */
  spring: f32(),
  springDamping: f32(1),
  target: f32(),
  targetTurn: vec4([0, 0, 0, 1]),
  /** The most that the motor can do, in newtons or newton metres; 0 for as much as it takes. */
  strength: f32(),
  motorHz: f32(2),
  motorDamping: f32(1),
  friction: f32(),
  /** Turns of the other gear for one of this; for pulley, how much further its side moves. */
  ratio: f32(1),
  /** Whether both bodies still bump into each other. */
  collide: bool(),
  /** Newtons that tear it apart, with a physics.JointBroke event; 0 never does. */
  breaks: f32(),
  /** Set when it broke; false again mends it, as things are then. */
  broken: bool(),
  /** What it held in the last step, in newtons, */
  force: f32(),
  /** and the angle of a hinge or the place of a slider. */
  at: f32(),
});

/** Walks: a capsule that stands on the origin of its entity, or the shape of a Collider at the same entity. Set `velocity` every step. */
export const Character = defineComponent("physics.Character", {
  layer: str("default"),
  height: f32(1.8),
  radius: f32(0.3),
  /** Over the ground, in metres a second. Set where it wants to go, and above 0 upwards to jump; keep its y to fall. After the step it is how it really moved. */
  velocity: vec3(),
  up: vec3([0, 1, 0]),
  /** Times the gravity of the world; 0 flies, swims and climbs. */
  gravity: f32(1),
  /** The steepest ground that it stands on, in radians. */
  slope: f32(0.87),
  /** The highest step that it walks up, */
  step: f32(0.4),
  /** and the deepest that it walks down without falling. */
  stick: f32(0.5),
  mass: f32(70),
  /** Newtons that it pushes bodies with. */
  push: f32(100),
  grounded: bool(),
  /** On ground that is too steep to stand on. */
  steep: bool(),
  /** Of the ground, or [0, 0, 0] in the air. */
  normal: vec3(),
  /** What it stands on. */
  ground: entity(),
  /** How that moves; the character goes with it. */
  groundVelocity: vec3(),
  /** The height that it has now: after `height` was raised, the old one until there is room to stand up. */
  tall: f32(),
});

/** Drives a Body on the entities with Wheel below it. */
export const Vehicle = defineComponent("physics.Vehicle", {
  /** "wheels", "bike", which leans and does not fall over, or "tracks". */
  kind: str("wheels"),
  forward: vec3([0, 0, -1]),
  /** -1 backwards to 1, */
  throttle: f32(),
  /** -1 left to 1 right, */
  steer: f32(),
  /** and 0 to 1. */
  brake: f32(),
  handBrake: f32(),
  /** Of the engine, in newton metres. */
  torque: f32(500),
  minRpm: f32(1000),
  maxRpm: f32(6000),
  /** Turns of the engine for one of the gear box, first gear first. */
  gears: str("2.66 1.78 1.3 1 0.74"),
  reverse: f32(2.9),
  shiftUp: f32(4000),
  shiftDown: f32(2000),
  /** Newtons a metre that keep left and right wheels level in curves. */
  antiRoll: f32(),
  rpm: f32(),
  /** -1 backwards, 0 none, 1 and more. */
  gear: f32(),
  /** Metres a second ahead. */
  speed: f32(),
});

/** A wheel, whose centre is at its entity when nothing weighs on it. The entity follows the road, turns and steers. */
export const Wheel = defineComponent("physics.Wheel", {
  radius: f32(0.3),
  width: f32(0.2),
  /** How far the suspension gives way upwards, and hangs down. */
  up: f32(0.2),
  down: f32(0.1),
  /** How often it would swing in a second, and how much of that is damped. */
  spring: f32(1.5),
  damping: f32(0.5),
  /** The most that it steers, in radians; 0 does not. */
  steers: f32(),
  /** Its share of the engine; 0 rolls along. */
  drive: f32(),
  /** Newton metres. */
  brake: f32(1500),
  handBrake: f32(),
  /** Times the usual grip ahead and sideways: less drifts. */
  grip: f32(1),
  sideGrip: f32(1),
  grounded: bool(),
  /** How much it slides over the ground; above about 0.2 it leaves traces. */
  slip: f32(),
  /** Radians a second. */
  turning: f32(),
});

/** Cloth, or a soft body when `pressure` blows it up: the mesh that the entity shows, bent every step. */
export const Soft = defineComponent("physics.Soft", {
  layer: str("default"),
  /** Of the gas inside a closed mesh; a ball of a metre and a kilogram needs some thousands. */
  pressure: f32(),
  /** How much it gives when it is pulled: 0 not at all, 0.0001 like rubber. */
  stretch: f32(),
  /** How much it resists folds: 0 like a board, more is softer, below 0 not at all. */
  bend: f32(0.001),
  /** Higher is stiffer and costs more. */
  iterations: f32(5),
  damping: f32(0.1),
  friction: f32(0.2),
  bounce: f32(),
  /** Of the whole, in kilograms. */
  mass: f32(1),
  gravity: f32(1),
  /** Keeps it this far from what it lies on. */
  thickness: f32(0.02),
  /** The points of the mesh inside this box stay where the entity is, and move with it; in the space of the mesh. Both the same for none. */
  pinMin: vec3(),
  pinMax: vec3(),
});

/** Two things began to touch, or stopped. `a` and `b` are entities with a Body, a Character, a Soft or a Collider of their own; `aPart` and `bPart` those of the
    Colliders that touch. For `begins` there is a point, the direction from a to b, and how fast they met. */
export const Contact = defineEvent("physics.Contact", {
  a: entity(), b: entity(), aPart: entity(), bPart: entity(), begins: bool(), sensor: bool(), point: vec3(), normal: vec3(), speed: f32(),
});
export const JointBroke = defineEvent("physics.JointBroke", { joint: entity(), a: entity(), b: entity(), force: f32() });
