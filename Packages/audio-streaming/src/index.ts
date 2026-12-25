/** Music, sounds in space and effects. README.md beside this package shows how to use it. */
import { asset, defineAsset, definePackage, ext, gen, type ContentNode, type EntityId, type ReadonlyVec3, type SavedPointer, type StepContext, type Vec3 } from "@haniya/engine";
import { effectNumbers, type Effect } from "./effects";

export { Ears, Ended, Room, Speaker } from "./components";
export type { Effect } from "./effects";

/** A sound that plays, or has played. */
export type SoundId = number & { readonly sound: unique symbol };
/** What audio.track, asset.sound or gen.sound returned, its key, or a name given to audio.put or audio.open. */
export type SoundSource = string | ContentNode;

export interface TrackSettings {
  key?: string;
  /** The part that repeats when it loops, in seconds: [12.5, 92.5], or true for all of it. What is before is played once. Without it, it is what the
      file says: the loop of a WAV file, or LOOPSTART and LOOPLENGTH in the comments of Ogg. */
  loop?: boolean | readonly [from: number, to: number];
  /** Makes all tracks equally loud, in LUFS: -16 is a good level for music. Without it a track is as loud as it was recorded. */
  loudness?: number;
  /** Loaded by ctx.assets.load instead of at the start. */
  onDemand?: boolean;
}
export interface TrackInfo {
  seconds: number;
  /** What repeats; null for all of it. */ loop: [from: number, to: number] | null;
  /** In LUFS, as it was recorded. */ loudness: number;
  /** What it is multiplied with to be as loud as asked for. */ gain: number;
  /** The loudest sample; 1 is full scale. */ peak: number;
  /** Samples per second. */ rate: number;
}

/** How a sound is heard. Those from `near` on are for sounds in the world; their defaults are those of a Speaker. */
export interface Manner {
  gain?: number;
  /** Speed and pitch together. */ rate?: number;
  /** -1 left to 1 right; for sounds without a place. */ pan?: number;
  /** 0 is in the open, 1 behind a thick wall. */ muffled?: number;
  loop?: boolean;
  paused?: boolean;
  priority?: number;
  near?: number;
  far?: number;
  spread?: number;
  inner?: number;
  outer?: number;
  outside?: number;
  doppler?: number;
  air?: number;
  reverb?: number;
  curve?: "natural" | "linear" | "none";
  /** Where it is in the world. */ at?: ReadonlyVec3;
}
export interface PlaySettings extends Manner {
  /** It moves with this entity. For one that ctx.spawn made in the same step, add a Speaker to it. */ on?: EntityId;
  bus?: string;
  /** Seconds. */ fadeIn?: number;
  /** Seconds. */ startAt?: number;
  /** Begins so many seconds later, exact to the sample. */ wait?: number;
  /** Begins exactly when another sound ends or, with `at`, when it comes to that second of its track. */ after?: SoundId | { sound: SoundId; at: number };
}

const num = (v: number | undefined): number => v ?? NaN;
const bit = (v: boolean | undefined): number => (v === undefined ? NaN : Number(v));
const curves = ["natural", "linear", "none"] as const;
const keyOf = (sound: SoundSource): string => (typeof sound === "string" ? sound : sound.key);
function numbers(m: Manner, fade = 0): Float64Array {
  const curve = m.curve === undefined ? NaN : curves.indexOf(m.curve);
  if (curve < 0) throw new RangeError(`curve "${m.curve}" is not one of ${curves.join(", ")}`);
  if (m.rate !== undefined && !(m.rate > 0)) throw new RangeError("rate must be above 0; paused holds a sound");
  if (m.gain !== undefined && !(m.gain >= 0)) throw new RangeError("gain must be at least 0");
  return Float64Array.of(fade, num(m.gain), num(m.rate), num(m.pan), num(m.muffled), bit(m.loop), bit(m.paused), num(m.priority), num(m.near), num(m.far), num(m.spread), num(m.inner),
    num(m.outer), num(m.outside), num(m.doppler), num(m.air), num(m.reverb), curve, ...(m.at ?? [NaN, NaN, NaN]));
}

/** What audio.bus was told. */
const buses = new Map<string, { gain: number; paused: boolean }>();

export const audio = {
  /** A music or sound file that is decoded while it plays: WAV, Ogg Vorbis, Opus, MP3 or FLAC of any length. */
  track(path: string, settings: TrackSettings = {}): ContentNode {
    const { loop, loudness, onDemand } = settings, key = settings.key ?? path;
    const [from, to] = loop === true ? [0, 0] : loop ? loop : [loop === false ? -2 : -1, 0];
    return defineAsset(key, gen.track(asset.data(path, { input: true }), { from, to, ...(loudness !== undefined && { loudness }) }), { onDemand });
  },
  /** What was found out about a track. */
  info(ctx: StepContext, track: SoundSource): TrackInfo {
    const n = ext.audio_about(ctx.readData(track));
    return { seconds: n[0]!, loop: n[1]! < 0 ? null : [n[1]!, n[2]!], loudness: n[3]!, gain: n[4]!, peak: n[5]!, rate: n[6]! };
  },

  /** Plays a sound: everywhere, `at` a place, or `on` an entity. Those that begin in the same step begin together, exact to the sample. */
  play(ctx: StepContext, sound: SoundSource, settings: PlaySettings = {}): SoundId {
    const key = keyOf(sound), { after } = settings;
    if (!ext.audio_has(key) && !ctx.assets.loaded(sound)) throw new Error(`audio.play: "${key}" is not loaded; wait for ctx.assets.load`);
    const when = Float64Array.of(settings.fadeIn ?? 0, settings.startAt ?? 0, settings.wait ?? 0, typeof after === "object" ? after.sound : (after ?? 0), typeof after === "object" ? after.at : 0);
    return ext.audio_play(key, settings.bus ?? "", settings.on ?? (0n as EntityId), numbers(settings), when) as SoundId;
  },
  /** Changes a sound that plays; `fade` is how many seconds gain, rate, pan and muffled take. False when it has ended. */
  set: (sound: SoundId, change: Manner & { fade?: number }): boolean => ext.audio_change(sound, numbers(change, change.fade)),
  stop: (sound: SoundId, { fadeOut = 0 }: { fadeOut?: number } = {}): void => ext.audio_stop(sound, fadeOut),
  /** Goes on somewhere else in the track. */
  seek: (sound: SoundId, seconds: number): void => ext.audio_seek(sound, seconds),
  /** Where it is in its track, in seconds; null when it has ended. The same on every computer, so the game can go by it. */
  time(sound: SoundId): number | null {
    const at = ext.audio_time(sound);
    return at < 0 ? null : at;
  },

  /** What is done with all that plays on a bus, one after the other; ctx.playSound included. The same kinds in the same order glide to their new settings. */
  effects(bus: string, effects: readonly Effect[]): void {
    ext.audio_effects(bus, Float64Array.from(effects.flatMap(effectNumbers)), effects.map((e) => (("by" in e && e.by) || "") + "\n").join(""));
  },
  /** Gain and pause of a bus, as ctx.setBus. Pause it with this one, so that the sounds of this package stand still as well. */
  bus(ctx: StepContext, bus: string, change: { gain?: number; paused?: boolean; fade?: number }): void {
    ctx.setBus(bus, change);
    const now = buses.get(bus);
    buses.set(bus, { gain: change.gain ?? now?.gain ?? 1, paused: change.paused ?? now?.paused ?? false });
    if (change.paused !== undefined) ext.audio_pause(bus, change.paused);
  },

  /** A sound of samples between -1 and 1, one after the other for left and right with two channels. The same name again replaces it. */
  put: (name: string, samples: Float32Array, { rate = 48000, channels = 1 }: { rate?: number; channels?: 1 | 2 } = {}): void => ext.audio_put(name, samples, rate, channels),
  /** A sound whose samples come while it plays, such as a voice from the network. */
  open: (name: string, { rate = 48000 }: { rate?: number } = {}): void => ext.audio_open(name, rate),
  write: (name: string, samples: Float32Array, { channels = 1 }: { channels?: 1 | 2 } = {}): void => ext.audio_write(name, samples, channels),
  /** Seconds that were written and not played yet. */
  waiting: (name: string): number => ext.audio_waiting(name),
  /** Nothing more comes; it ends when all has been played. */
  end: (name: string): void => ext.audio_end(name),
  /** Forgets what was put or opened. What plays goes on. */
  drop: (name: string): boolean => ext.audio_drop(name),

  /** `voices` sounds are heard at the same time, the loudest first; the others go on in silence. With `headphones` one hears what is behind and beside.
      `fast` is the speed of sound, in metres in a second. */
  configure: (o: { voices?: number; headphones?: boolean; fast?: number }): void => ext.audio_configure(Float64Array.of(num(o.voices), bit(o.headphones), num(o.fast))),
};

definePackage("@haniya/audio-streaming", {
  state() {
    const n = ext.audio_list(), keys = ext.audio_keys().split("\n");
    const round = (v: number) => Math.round(v * 1000) / 1000;
    const sounds = [];
    for (let i = 6, k = 0; i < n.length; i += 6, ++k)
      sounds.push({ id: n[i], sound: keys[k], seconds: round(n[i + 1]!), loud: round(n[i + 2]!), away: round(n[i + 3]!), heard: n[i + 4] === 1, ...(n[i + 5] === 1 && { paused: true }) });
    return { voices: n[0], late: n[1], ears: n[2] ? ([round(n[3]!), round(n[4]!), round(n[5]!)] as Vec3) : null, sounds };
  },
  capture(_ctx, keep) {
    const state = ext.audio_save();
    return { state, buses: [...buses], entities: Array.from(ext.audio_saved(), (e) => keep(e as EntityId)) };
  },
  restore(ctx, kept: { state: string; buses: [string, { gain: number; paused: boolean }][]; entities: readonly SavedPointer[] }, find) {
    const then = new Map(kept.buses);
    for (const bus of new Set([...buses.keys(), ...then.keys()])) ctx.setBus(bus, then.get(bus) ?? { gain: 1, paused: false });
    buses.clear();
    for (const [bus, state] of then) buses.set(bus, state);
    ext.audio_restore(kept.state, BigUint64Array.from(kept.entities, (e) => find(e) ?? 0n));
  },
});
