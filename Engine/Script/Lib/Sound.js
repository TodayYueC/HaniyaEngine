// ctx.createSound and ctx.createSoundStream: sounds made of samples. ctx.playSound knows them by __nodeKey, like content.
(native, lib) => {
  "use strict";
  const make = (kind, { rate = 48000, channels = 1, samples } = {}) => {
    const id = native.sound(kind, 0, samples, rate, channels);
    return { id, rate, channels };
  };
  class MadeSound {
    #id;
    constructor(desc) {
      const { id, rate, channels } = make("make", desc);
      this.#id = id;
      this.seconds = desc.samples.length / channels / rate;
      Object.defineProperty(this, "__nodeKey", { value: "made/" + id });
      Object.freeze(this);
    }
    release() { native.sound("release", this.#id); }
  }
  class SoundStream {
    #id; #rate; #channels; #queued = 0; #ended = false;
    constructor(desc) {
      const { id, rate, channels } = make("open", desc);
      this.#id = id;
      this.#rate = rate;
      this.#channels = channels;
      Object.defineProperty(this, "__nodeKey", { value: "made/" + id });
      native.waiting.set(id, (kind, code, text) => { this.#queued = Number(text) / rate; });
    }
    get queued() { return this.#queued; }
    write(samples) {
      if (this.#ended) throw new Error("SoundStream.write: it has ended");
      if (samples?.length % this.#channels) throw new RangeError("SoundStream.write: expected one number for each channel of every moment, in turn");
      native.sound("write", this.#id, samples);
      this.#queued += samples.length / this.#channels / this.#rate;
    }
    end() {
      this.#ended = true;
      native.sound("end", this.#id);
    }
    release() {
      this.#ended = true;
      native.waiting.delete(this.#id);
      native.sound("release", this.#id);
    }
  }
  native.context({ createSound: (desc) => new MadeSound(desc), createSoundStream: (desc) => new SoundStream(desc) });
}
