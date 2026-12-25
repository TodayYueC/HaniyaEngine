"""M4-E: @haniya/audio-streaming. What is played is kept as samples and measured: joints, places, rooms, effects, going back."""
import array
import json
import math
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

from V2Scenes import haniya

HERE = pathlib.Path(__file__).parent
RATE = 48000


def write(path, samples, rate=RATE, channels=2):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(channels), w.setsampwidth(2), w.setframerate(rate)
        w.writeframes(array.array("h", [round(max(-1, min(1, s)) * 32767) for s in samples]).tobytes())


def read(path):
    with wave.open(str(path), "rb") as w:
        assert (w.getnchannels(), w.getframerate()) == (2, RATE)
        data = array.array("h", w.readframes(w.getnframes()))
    return [s / 32767 for s in data[0::2]], [s / 32767 for s in data[1::2]]


def rms(x):
    return math.sqrt(sum(s * s for s in x) / max(len(x), 1))


def tone(x, hz, rate=RATE):
    a = sum(s * math.sin(2 * math.pi * hz * i / rate) for i, s in enumerate(x))
    b = sum(s * math.cos(2 * math.pi * hz * i / rate) for i, s in enumerate(x))
    return math.hypot(a, b) * 2 / len(x)


def pitch(x):
    ups = [i + x[i - 1] / (x[i - 1] - x[i]) for i in range(1, len(x)) if x[i - 1] < 0 <= x[i]]
    return (len(ups) - 1) * RATE / (ups[-1] - ups[0])


def off(a, b):
    return max(abs(p - q) for p, q in zip(a, b))


def key(name, steps=1):
    return [{"op": "input", "keysDown": [name]}, {"op": "step"}, {"op": "input", "keysDown": []}, *([{"op": "step", "count": steps - 1}] if steps > 1 else [])]


def write_flac(path, samples, rate):
    """Stereo in 16 bits, without making it smaller."""
    def crc(data, top, poly):
        mask, value = (top << 1) - 1, 0
        for byte in data:
            value ^= byte << (top.bit_length() - 8)
            for _ in range(8):
                value = (value << 1 ^ (poly if value & top else 0)) & mask
        return value
    count, block = len(samples) // 2, 4096
    ints = [round(s * 32767) for s in samples]
    info = struct.pack(">HH", block, block) + bytes(6) + ((rate << 44) | (1 << 41) | (15 << 36) | count).to_bytes(8, "big") + bytes(16)
    out = b"fLaC" + b"\x80" + len(info).to_bytes(3, "big") + info
    for n, at in enumerate(range(0, count, block)):
        size = min(block, count - at)
        head = b"\xff\xf8" + bytes([0x70, 0x18]) + chr(n).encode("utf8") + struct.pack(">H", size - 1)
        frame = head + bytes([crc(head, 0x80, 0x07)])
        for c in (0, 1):
            frame += b"\x02" + struct.pack(f">{size}h", *ints[(at * 2 + c):((at + size) * 2):2])
        out += frame + struct.pack(">H", crc(frame, 0x8000, 0x8005))
    path.write_bytes(out)


def make(exe, d, opus):
    project = d / "stage"
    haniya(exe, "new", project, "--name", "Stage")
    (project / "src/main.test.ts").unlink()
    shutil.copy(HERE / "Fixtures/Audio/stage.ts", project / "src/main.ts")
    music = project / "Music"
    music.mkdir()
    # Eight tones of an eighth of a second in one second at 44.1 kHz, louder at the left.
    steps, phase = [], 0.0
    for i in range(44100):
        phase += 2 * math.pi * (400 + 100 * (i * 8 // 44100)) / 44100
        steps += [math.sin(phase) * 0.5, math.sin(phase) * 0.25]
    write(music / "steps.wav", steps, 44100)
    data = (music / "steps.wav").read_bytes()  # With a loop from frame 4410 up to and with frame 13229.
    data += b"smpl" + struct.pack("<15I", 60, 0, 0, 0, 60, 0, 0, 0, 1, 0, 0, 0, 4410, 13229, 0) + struct.pack("<I", 0)
    (music / "marked.wav").write_bytes(data[:4] + struct.pack("<I", len(data) - 8) + data[8:])
    write_flac(music / "steps.flac", steps, 44100)
    subprocess.run([opus, "write", music / "tone.opus", "1"], check=True)
    subprocess.run([opus, "write", music / "long.opus", "600"], check=True)
    subprocess.run([opus, "write", music / "rounds.opus", "1", "LoopStart=12000", "LOOPLENGTH=2000"], check=True)
    for ending in ("mp3", "ogg", "flac"):
        shutil.copy(HERE / f"Fixtures/spark.{ending}", music)
    (project / "words.txt").write_bytes("﻿一二三\nabc".encode("utf8"))
    manifest = json.loads((project / "project.haniya").read_text(encoding="utf8"))
    manifest["packages"] = {"@haniya/audio-streaming": "^1.0"}
    (project / "project.haniya").write_text(json.dumps(manifest, indent=2), encoding="utf8")
    haniya(exe, "scripts", project)
    return project


class Stage:
    def __init__(self, exe, flags, project, d):
        self.exe, self.flags, self.project, self.d = exe, flags, project, d
        self.data = d / "data"

    def hear(self, *ops, code=0, count=[0]):
        """Runs operations; gives what was heard, left and right, and what the game said."""
        count[0] += 1
        out, request = self.d / f"heard{count[0]}.wav", self.d / "request.json"
        request.write_text(json.dumps({"viewport": [64, 64], "data": str(self.data), "ops": [{"op": "audio", "keep": True}, *ops, {"op": "audio", "path": str(out)}]}), encoding="utf8")
        r = haniya(self.exe, "v2", *self.flags, self.project, request, code=code)
        if code:
            return r
        self.results = r["results"]
        said = [json.loads(line) for x in self.results for line in x.get("log", "").splitlines()]
        return *read(out), said


STEP = RATE // 60


def formats(stage):
    """A stream sounds as the same file does when all of it is in memory, from the start and from the middle."""
    for name, whole in (("F1", "Numpad1"), ("F3", "Numpad3"), ("F4", "Numpad4"), ("F5", "Numpad5")):
        streamed = stage.hear(*key(name), *key("Digit1", 60))[0]
        loaded = stage.hear(*key(name), *key(whole, 60))[0]
        assert rms(loaded) > 0.03 and off(streamed[STEP + 200:], loaded[STEP + 200:]) < 0.02, (name, rms(streamed), rms(loaded), off(streamed, loaded))
        late = stage.hear(*key(name), *key("Digit2", 30))[0]  # From 0.4 s on.
        assert off(late[STEP + 1500:STEP + 9600], loaded[STEP + 1500 + 19200:]) < 0.03, (name, off(late[STEP + 1500:STEP + 9600], loaded[STEP + 1500 + 19200:]))
    wav, flac = (stage.hear(*key(n), *key("Digit1", 40))[0] for n in ("F1", "F2"))
    assert off(wav, flac) < 1e-3, off(wav, flac)
    far = stage.hear(*key("F9"), *key("Digit1", 2), *key("Digit8", 30))[0]
    assert abs(pitch(far[-9600:]) - 440) < 0.5


def joints(stage):
    """Loops, sounds one after the other and sounds in the future, exact to the sample."""
    left, _, said = stage.hear(*key("F7"), *key("Digit1", 120), {"op": "input", "keysDown": ["Enter"]}, {"op": "step"})
    beats = [pitch(left[STEP + int((t + 0.02) * RATE):STEP + int((t + 0.1) * RATE)]) for t in (0, 0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875, 1.0, 1.125, 1.25)]
    assert [round(b / 100) for b in beats] == [4, 5, 6, 7, 8, 9, 6, 7, 8, 9, 6], beats
    assert abs(said[-1]["time"] - (0.25 + (120 / 60 - 0.25) % 0.5)) < 0.02, said
    for how in ("Numpad8", "Numpad7"):  # As the file says, by the package and by the engine: it never comes to the quiet half.
        left = stage.hear(*key("Numpad6"), *key(how, 120))[0]
        assert rms(left[-24000:]) > 0.9 * rms(left[4800:14400]), how
    left = stage.hear(*key("Digit5", 70))[0][:48111]
    ideal = [math.sin(2 * math.pi * 300 * i / RATE) * 0.4 * math.sqrt(0.5) for i in range(48111)]
    assert off(left, ideal) < 2e-3, off(left, ideal)
    left = stage.hear(*key("Digit7", 30))[0]
    clicks = [i for i in range(1, len(left)) if left[i] > 0.4 and left[i - 1] <= 0.4]
    assert clicks == [round(0.123 * RATE), round(0.2 * RATE)], clicks
    left = stage.hear(*key("Digit6", 60))[0]
    assert abs(max(range(len(left)), key=lambda i: left[i]) - 0.6 * RATE) < 60
    left = stage.hear(*key("Backquote", 6), *key("Digit8", 60))[0]  # Goes to another place after 0.1 s, and what waits for its end still does.
    assert abs(max(range(len(left)), key=lambda i: left[i]) - 6 * STEP - (24111 - 4800)) < 60
    # Not looping any more, it goes on to its end.
    said = stage.hear(*key("F7"), *key("Digit1", 60), *key("Digit4", 70))[2]
    assert said[0] == {"kept": True} and "ended" in said[1], said


def places(stage):
    left, right, _ = stage.hear(*key("KeyA", 30))
    assert rms(right) > rms(left) * 4, (rms(left), rms(right))
    whole = 0.3 / math.sqrt(2) * math.sqrt(0.5)
    left, right, _ = stage.hear(*key("KeyB", 60))
    assert off(left, right) < 1e-3 and abs(rms(left[9600:]) / whole - 0.5) < 0.05, rms(left[9600:]) / whole  # Twice as far, half as loud.
    left = stage.hear(*key("KeyC", 60))[0]
    assert rms(left[9600:]) < whole * 0.25, "a wall in between"
    left = stage.hear(*key("KeyD", 30))[0]
    assert rms(left) == 0, "beyond far"
    left = stage.hear(*key("KeyE", 180))[0]
    comes, goes = pitch(left[14400:33600]), pitch(left[-33600:-14400])
    assert abs(comes - 500 * 343 / (343 - 40)) < 2 and abs(goes - 500 * 343 / (343 + 40)) < 2, (comes, goes)
    left, right, _ = stage.hear(*key("KeyF"), *key("KeyA", 60))
    part, best = 4800, {}
    for lag in range(-60, 61):
        best[lag] = sum(left[20000 + lag + i] * right[20000 + i] for i in range(part))
    lag = max(best, key=best.get)
    assert 20 <= lag <= 45, f"the far ear hears it {lag} samples later"
    # A Speaker plays, ends, and plays again; the ears go elsewhere.
    left, right, said = stage.hear(*key("KeyH", 60), *key("KeyH", 60))
    assert rms(right) > rms(left) * 2 and [s["by"] for s in said if "ended" in s] == [1, 1], said
    right = stage.hear(*key("KeyG", 30), *key("KeyJ", 60))[1]
    assert rms(right[4800:14400]) > 0.05 and rms(right[-14400:]) == 0
    # In the cave the echo stays when the sound has gone.
    left = stage.hear(*key("KeyI", 90))[0]
    assert rms(left[4800:9600]) > 1e-3 and rms(left[4800:9600]) > 2 * rms(left[-9600:]) > 0, "no echo"


def buses(stage):
    plain = stage.hear(*key("F11"), *key("KeyN", 60))[0]
    dull = stage.hear(*key("F11"), *key("KeyK"), *key("KeyN", 60))[0]
    fall = rms(dull[-24000:]) / rms(plain[-24000:])
    assert abs(fall - 1 / math.sqrt(1 + (500 / 200) ** 4)) < 0.01, fall
    left = stage.hear(*key("F10"), *key("KeyL"), *key("KeyN", 6), *key("Digit9", 90))[0]
    echoes = [rms(left[int((0.03 + 0.25 * k) * RATE) + 2 * STEP:int((0.09 + 0.25 * k) * RATE) + 2 * STEP]) for k in range(1, 5)]
    assert all(abs(b / a - 0.5) < 0.05 for a, b in zip(echoes, echoes[1:])), echoes
    left = stage.hear(*key("F10"), *key("KeyN", 1), *key("KeyM", 60))[0]
    assert tone(left[4800:9600], 300) > 3 * tone(left[-24000:-19200], 300), "the voice makes room"
    left = stage.hear(*key("F11"), *key("KeyN", 30), *key("KeyO", 30), *key("KeyP", 30), *key("KeyW", 30))[0]
    assert rms(left[STEP * 40:STEP * 58]) == 0 and rms(left[STEP * 66:STEP * 86]) > 0.1 and rms(left[-9600:]) > 0.01
    # 40 sounds at once, and the nearest 8 of them.
    ask = {"op": "package", "name": "@haniya/audio-streaming"}
    stage.hear(*key("KeyZ"), *key("Digit0", 30), ask)
    state = next(r for r in stage.results if r.get("op") == "package")["answer"]
    assert state["voices"] == 8 and [s["heard"] for s in state["sounds"]] == [True] * 8 + [False] * 32, state


def again(stage):
    """Going back, in this process and in the next, sounds as it did."""
    ops = [*key("F7"), *key("KeyN", 40), *key("KeyG", 5), *key("KeyQ"), {"op": "step", "count": 60}]
    before = stage.hear(*ops)[0]
    twice = stage.hear(*ops, *key("KeyR", 1), {"op": "step", "count": 61})[0]
    n = len(before)
    first, second = twice[n - 40 * STEP:n - 2 * STEP], twice[n - 40 * STEP + 62 * STEP:]
    shift = min(range(-900, 901, 1), key=lambda k: sum(abs(first[i] - second[i + k]) for i in range(1000, 1400)))
    assert abs(shift) <= STEP, shift
    other = stage.hear(*key("KeyS", 10), *key("KeyR", 60))[0]
    assert rms(other[-24000:]) > 0.05
    assert abs(rms(other[-24000:]) / rms(before[-24000:]) - 1) < 0.05, (rms(other[-24000:]), rms(before[-24000:]))
    # A bus that stood still does so again, and one that was stopped since goes on.
    left = stage.hear(*key("F11"), *key("KeyN", 20), *key("KeyQ"), *key("KeyO", 20), *key("KeyR", 40))[0]
    assert rms(left[-24000:]) > 0.1 and rms(left[STEP * 30:STEP * 40]) == 0


def scripts(stage):
    said = stage.hear(*key("KeyT", 2))[2][0]
    info, even = said["info"], said["even"]
    assert info["loop"] == [0.25, 0.75] and abs(info["seconds"] - 1) < 1e-6 and info["rate"] == 44100 and abs(info["peak"] - 0.5) < 1e-3, info
    assert max(abs(a - b) for a, b in zip(said["marked"], (0.1, 0.3))) < 1e-9 and said["whole"] is None, said
    assert abs(even["gain"] - 10 ** ((-20 - even["loudness"]) / 20)) < 1e-3 and abs(said["long"] - 600) < 0.05 and said["words"] == "一二三\nabc", said
    left, _, said = stage.hear({"op": "input", "keysDown": ["Tab", "KeyU"]}, {"op": "step"}, {"op": "input", "keysDown": ["Tab"]}, {"op": "step", "count": 60}, *key("KeyV", 10))
    assert abs(pitch(left[9600:38400]) - 400) < 0.5 and len([s for s in said if "ended" in s]) == 1, said
    for name, about in (("KeyX", "wobble"), ("KeyY", "asset not found"), ("Minus", "UTF-8")):
        r = stage.hear(*key(name, 2), code=1)
        assert about in json.dumps(r), r


def released(stage):
    """The release sounds the same and brings the licences; its player keeps up with the sound output."""
    ops = [*key("F9"), *key("Digit1", 30), *key("KeyA", 30), *key("KeyI", 30)]
    before = stage.hear(*ops)[:2]
    d, project = stage.d, stage.project
    build = lambda out: haniya(stage.exe, "build", "--cache", d / "cache", "--out", out, project)
    build(d / "Release")
    after = Stage(stage.exe, stage.flags, d / "Release", d).hear(*ops)[:2]
    assert before == after, "the release sounds differently"
    files = [p for p in (d / "Release").rglob("*") if p.is_file()]
    licences = "".join(p.read_text(encoding="utf8") for p in files if "licenses/packages" in p.as_posix())
    assert any("audio_streaming" in p.name for p in files) and all(a in licences for a in ("David Reid", "Xiph")), licences[:2000]
    assert not (d / "Release/Music/long.opus").exists() and (d / "Release/built/content.bin").stat().st_size < 1.1 * (project / "Music/long.opus").stat().st_size + 2**20, files

    shutil.copy(HERE / "Fixtures/Audio/player.ts", project / "src/main.ts")
    build(d / "Player")
    player = stage.exe.with_stem("player")
    raw = d / "played.raw"
    env = {**os.environ, "SDL_AUDIO_DRIVER": "disk", "SDL_AUDIO_DISK_OUTPUT_FILE": str(raw)}
    r = subprocess.run([str(player), "--hidden", "--data", str(d / "player"), str(d / "Player/project.haniya")], env=env, capture_output=True, text=True, encoding="utf8", timeout=300)
    assert r.returncode == 0, r.stderr[-3000:]
    data = raw.read_bytes()
    floats = struct.unpack(f"<{len(data) // 4}f", data[:len(data) // 4 * 4])[0::2]
    first = next(i for i, s in enumerate(floats) if abs(s) > 0.01)
    heard = floats[first:first + 2 * RATE]
    parts = [tone(heard[i:i + 4800], 440) for i in range(4800, len(heard) - 4800, 4800)]
    assert len(parts) > 15 and max(parts) < 1.03 * min(parts), parts  # No gap, and no jump from one part to the next.


def main():
    exe, opus, *flags = sys.argv[1:]
    with tempfile.TemporaryDirectory(prefix="haniya-audio-") as name:
        d = pathlib.Path(name)
        stage = Stage(pathlib.Path(exe).resolve(), flags, make(exe, d, opus), d)
        for check in (formats, joints, places, buses, again, scripts):
            check(stage)
            print("PASS", check.__name__)
        released(stage)
        print("PASS released")


if __name__ == "__main__":
    main()
