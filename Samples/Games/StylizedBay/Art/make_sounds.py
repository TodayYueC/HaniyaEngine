"""Writes the sounds of Stylized Bay with nothing but arithmetic: python make_sounds.py

Original work of this repository, under its MIT license."""
from array import array
from math import exp, pi, sin
from pathlib import Path
import random
import wave

RATE, OUT = 32000, Path(__file__).resolve().parents[1] / "Sounds"


def write(name, samples):
    top = max(max(samples), -min(samples), 1e-6)
    scale = 26000 / top
    with wave.open(str(OUT / f"{name}.wav"), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes(array("h", (int(s * scale) for s in samples)).tobytes())


def bells(notes, seconds):
    """(start, frequency, loudness) struck like small bells."""
    out = [0.0] * int(seconds * RATE)
    for start, frequency, loud in notes:
        for i in range(int(start * RATE), len(out)):
            t = i / RATE - start
            if t > 2.2:
                break
            out[i] += loud * exp(-3.2 * t) * (sin(2 * pi * frequency * t) + 0.45 * exp(-3 * t) * sin(2 * pi * frequency * 2.76 * t)
                                              + 0.2 * exp(-7 * t) * sin(2 * pi * frequency * 5.4 * t)) * min(1, t * 400)
    return out


def rumble(seconds, seed):
    rng, out, low = random.Random(seed), [], 0.0
    for i in range(int(seconds * RATE)):
        t = i / RATE
        low += (rng.uniform(-1, 1) - low) * 0.06
        out.append(low * exp(-7 * t) * 3 + sin(2 * pi * (95 - 60 * min(t, 0.5)) * t) * exp(-9 * t))
    return out


def sea(seconds):
    """Slow breakers. The end fades into the beginning, so that it loops."""
    rng, n, extra = random.Random(5), int(seconds * RATE), RATE * 2
    raw, a, b = [], 0.0, 0.0
    for i in range(n + extra):
        t = i / RATE
        a += (rng.uniform(-1, 1) - a) * 0.10
        b += (a - b) * 0.25
        swell = 0.30 + 0.45 * max(0, sin(2 * pi * t / 6)) ** 2 + 0.25 * max(0, sin(2 * pi * t / 4 + 1.7)) ** 3
        raw.append((0.35 * a + b) * swell)
    return [raw[i] * min(1, i / extra) + (raw[n + i] * (1 - i / extra) if i < extra else 0) for i in range(n)]


OUT.mkdir(exist_ok=True)
write("catch", bells([(0, 659.3, 1), (0.09, 987.8, 0.8)], 1.3))
write("deliver", bells([(0, 523.3, 1), (0.08, 784.0, 0.9), (0.16, 1046.5, 0.8)], 1.6))
write("finale", bells([(i * 0.16, f, 0.8) for i, f in enumerate((392.0, 523.3, 659.3, 784.0, 1046.5, 1318.5))]
                      + [(1.1, f, 0.6) for f in (261.6, 523.3, 659.3, 1046.5)], 3.4))
write("bump", rumble(0.6, 3))
write("sea", sea(12))
