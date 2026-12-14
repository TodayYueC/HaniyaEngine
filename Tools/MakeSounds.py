"""Synthesize original Switchback cues as 48 kHz mono PCM16."""
from math import exp, pi, sin
from pathlib import Path
import struct
import wave

rate = 48000
folder = Path(__file__).resolve().parents[1] / "Samples" / "Sounds"


def chime(name, notes):
    data = [0.] * round(rate * max(start + duration for start, duration, _ in notes))
    for start, duration, note in notes:
        offset = round(start * rate)
        frequency = 440 * 2**((note-69)/12)
        for i in range(round(duration*rate)):
            t = i / rate
            phase = 2*pi*frequency*t
            envelope = min(t*250, 1, (duration-t)*60) * exp(-4*t/duration)
            data[offset+i] += envelope * (sin(phase) + .18*sin(phase*2.01))
    with wave.open(str(folder / (name + ".wav")), "wb") as output:
        output.setparams((1,2,rate,0,"NONE","not compressed"))
        output.writeframes(b"".join(struct.pack("<h", round(v*14000)) for v in data))


if __name__ == "__main__":
    folder.mkdir(exist_ok=True)
    chime("spark", [(0,.15,76),(.06,.18,83)])
    chime("clear", [(0,.28,72),(.08,.28,76),(.16,.28,79),(.24,.42,84)])
    chime("retry", [(0,.20,63),(.11,.32,56)])
