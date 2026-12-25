import { bool, defineComponent, defineEvent, entity, f32, f64, i32, str, vec3 } from "@haniya/engine";

/** A sound that comes from this entity: a fire, an engine, a radio. It plays from the start of the game on, or when `playing` becomes true. */
export const Speaker = defineComponent("audio.Speaker", {
  /** The key of what audio.track, asset.sound or gen.sound returned, or the name given to audio.put or audio.open. */
  sound: str(),
  /** False again when a sound that does not loop has ended; true plays it from the start. */
  playing: bool(true),
  loop: bool(true),
  gain: f32(1),
  /** Speed and pitch together. */
  rate: f32(1),
  /** Of ctx.setBus and audio.effects; "master" when empty. */
  bus: str(),
  /** Up to here it is as loud as it was recorded; from there on it is half as loud at twice the distance. */
  near: f32(1),
  /** Nobody hears it from here on. */
  far: f32(60),
  /** "natural", "linear" from near to far, or "none": as loud everywhere. */
  curve: str("natural"),
  /** 0 is a point; 1 is all around, with left and right as recorded. */
  spread: f32(0),
  /** For one that points along its -z: all of it inside this angle, in radians, */
  inner: f32(6.2831855),
  /** `outside` of it beyond this one. */
  outer: f32(6.2831855),
  outside: f32(0),
  /** How much its pitch changes when it comes and goes; 1 as in nature. */
  doppler: f32(1),
  /** How much of the high tones the air takes on the way; 1 as in nature. */
  air: f32(1),
  /** How much of it the rooms answer. */
  reverb: f32(1),
  /** 0 is in the open, 1 behind a thick wall. */
  muffled: f32(0),
  /** Before louder ones with less when more play than audio.configure has voices. */
  priority: i32(0),
});

/** Where the player hears from. Without one it is the first camera that is not orthographic. */
export const Ears = defineComponent("audio.Ears", {});

/** A box with an echo of its own, for those who hear from inside of it: a cave, a hall, a bathroom. */
export const Room = defineComponent("audio.Room", {
  /** Along x, y and z of the entity, which is in its middle. */
  size: vec3([10, 4, 10]),
  /** Seconds until the echo is gone: 0.4 in a living room, 1.5 in a hall, 6 in a cathedral. */
  decay: f32(1.5),
  /** How much sooner the high tones are gone: 0 for tiles, 0.8 for carpets and people. */
  damping: f32(0.4),
  /** How far apart the walls sound: 0.2 a closet, 1 a hall, 4 a cathedral. */
  scale: f32(1),
  /** Seconds until the echo begins. */
  before: f32(0.01),
  level: f32(0.5),
  /** Metres outside of the box over which it fades. */
  edge: f32(1),
});

/** A sound has ended by itself: `sound` is what audio.play returned, `entity` has the Speaker, or is 0. */
export const Ended = defineEvent("audio.Ended", { sound: f64(), entity: entity() });
