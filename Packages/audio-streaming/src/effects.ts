/** `hz` is where a filter works, `q` how sharp it is (0.7 is plain), `gain` in dB. */
interface Plain { kind: "lowpass" | "highpass" | "bandpass" | "notch"; hz: number; q?: number }
interface Raising { kind: "peak" | "lowshelf" | "highshelf"; hz: number; q?: number; gain: number }
interface Reverb {
  kind: "reverb";
  /** Seconds until it is gone, */ decay?: number;
  /** how much sooner the high tones are, 0 to 1, */ damping?: number;
  /** how large the room sounds, 0.1 to 4, */ size?: number;
  /** and seconds until it begins. */ before?: number;
  /** How much of it, */ wet?: number;
  /** and of the sound itself. */ dry?: number;
}
interface Delay {
  kind: "delay";
  seconds: number;
  /** How much of each echo is in the next, up to 0.98. */ feedback?: number;
  wet?: number;
  /** How much duller each echo is, 0 to 1. */ damping?: number;
  /** Echoes go from side to side. */ crosses?: boolean;
}
interface Chorus { kind: "chorus"; hz?: number; /** Seconds. */ depth?: number; wet?: number }
interface Drive { kind: "drive"; /** How many times too loud it is: 1 is clean, 20 is broken. */ times: number; wet?: number }
interface Compressor {
  kind: "compressor";
  /** In dB; what is louder is turned down, */ threshold?: number;
  /** so that `ratio` dB more become one. */ ratio?: number;
  /** Seconds until it does, */ attack?: number;
  /** and until it stops. */ release?: number;
  /** dB for all of it. */ makeup?: number;
  /** Listens to another bus: { by: "voice" } on "music" makes room for what is said. */ by?: string;
}
export type Effect = Plain | Raising | Reverb | Delay | Chorus | Drive | Compressor;

const kinds = ["lowpass", "highpass", "bandpass", "notch", "peak", "lowshelf", "highshelf", "reverb", "delay", "chorus", "drive", "compressor"] as const;

function settings(e: Effect): number[] {
  switch (e.kind) {
    case "reverb": return [e.decay ?? 1.5, e.damping ?? 0.4, e.size ?? 1, e.before ?? 0.01, e.wet ?? 0.3, e.dry ?? 1];
    case "delay": return [e.seconds, e.feedback ?? 0.4, e.wet ?? 0.4, e.damping ?? 0.3, e.crosses ? 1 : 0];
    case "chorus": return [e.hz ?? 0.8, e.depth ?? 0.003, e.wet ?? 0.5];
    case "drive": return [e.times, e.wet ?? 1];
    case "compressor": return [e.threshold ?? -20, e.ratio ?? 4, e.attack ?? 0.01, e.release ?? 0.2, e.makeup ?? 0];
    default: return [e.hz, e.q ?? 0.7071, "gain" in e ? e.gain : 0];
  }
}
/** Its kind and eight numbers, as the library takes them. */
export function effectNumbers(e: Effect): number[] {
  const kind = kinds.indexOf(e.kind), values = kind < 0 ? [] : settings(e);
  if (kind < 0) throw new RangeError(`effect "${(e as { kind: string }).kind}" is not one of ${kinds.join(", ")}`);
  if (!values.every(Number.isFinite)) throw new RangeError(`a setting of the effect "${e.kind}" is missing or is not a number`);
  return [kind, ...values, ...new Array<number>(8 - values.length).fill(0)];
}
