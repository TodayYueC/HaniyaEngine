"""Validate cue timing, clipping, package isolation and malformed assets without a device."""
import json
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import wave


def call(*args, ok=True):
    result = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=15)
    data = json.loads(result.stdout)
    if data["ok"] != ok or result.returncode != int(not ok):
        raise RuntimeError((args, data))
    return data["result" if ok else "error"]


samples = Path(__file__).resolve().parents[1] / "Samples"
level = samples / "Switchback.json"
route = samples / "Switchback.replay.json"
with TemporaryDirectory() as folder:
    root = Path(folder)
    subprocess.run([sys.argv[2],level,root],check=True)
    installed = root / "scene.json"
    installed.write_bytes(level.read_bytes())
    metadata = call("assets",installed)["sounds"]
    assert len(metadata) == 3
    for clip in metadata:
        assert (root / clip["path"]).read_bytes() == (samples / clip["path"]).read_bytes()
    destination = root / "full.wav"
    report = call("mix",installed,destination,route)
    assert report["frames"] == 436*800 and report["peak"] > 0
    assert report["clippedSamples"] == report["droppedVoices"] == 0
    wave_bytes = destination.read_bytes()
    call("mix",installed,destination,route,ok=False)
    assert destination.read_bytes() == wave_bytes
    with wave.open(str(destination)) as stream:
        assert (stream.getnchannels(),stream.getframerate(),stream.getsampwidth()) == (2,48000,2)
        assert stream.getnframes() == 436*800
        assert not any(stream.readframes(93*800))
        stereo = list(struct.iter_unpack("<hh",stream.readframes(800)))
        assert sum(abs(l) for l,r in stereo) > sum(abs(r) for l,r in stereo) > 0
    assert call("mix",installed,root/"before.wav",route,"--tick","93")["peak"] == 0
    failed = call("mix",installed,root/"loss.wav",samples/"Switchback.loss.json")
    assert failed["game"]["state"] == "lost"
    assert (root/"loss.wav").read_bytes() != wave_bytes

    # Multiple simultaneous hits share one decoded clip, but independent voices.
    hit = dict(kind="rect",position=[120,80,0],size=[6,6,1],color="#FFFFFF")
    overlap = dict(version=1,revision=0,entities=[dict(hit,id="player")]+[
        dict(hit,id=str(i),trigger="collect") for i in range(34)],
        audio={"collect":{"path":"tone.wav","pan":1}})
    installed.write_text(json.dumps(overlap))
    with wave.open(str(root/"tone.wav"),"wb") as stream:
        stream.setparams((1,2,48000,0,"NONE",""))
        stream.writeframes(struct.pack("<hhh",2000,-2000,0))
    peak = call("mix",installed,root/"peak.wav",route,"--tick","1")
    assert peak["droppedVoices"] == 2 and peak["clippedSamples"] == 2
    with wave.open(str(root/"peak.wav")) as stream:
        assert struct.unpack("<hhhh",stream.readframes(2)) == (0,32767,0,-32768)
    (root/"tone.wav").write_bytes(b"broken")
    call("assets",installed,ok=False)
    patch = root / "patch.json"
    patch.write_text(json.dumps(dict(revision=0,ops=[dict(op="audio",changes={"collect":None})])))
    assert "audio" not in call("apply",installed,patch)
    patch.write_text(json.dumps(dict(revision=1,ops=[dict(op="audio",changes={"finish":{"path":"tone.wav","pan":2}})])))
    assert "pan" in call("apply",installed,patch,ok=False)

    overlap["entities"] = overlap["entities"][:2]
    def select(name):
        overlap["audio"]["collect"] = {"path": name}
        installed.write_text(json.dumps(overlap))

    select("tone.wav")
    # PCM conversion must match the original dr_wav path, including discarded
    # low bits. Hard pan avoids rounding through the centre gain.
    overlap["audio"]["collect"]["pan"] = 1
    installed.write_text(json.dumps(overlap))
    for width in (1, 2, 3, 4):
        expected = (-32768, -256, 0, 32512)
        raw = bytes([0, 127, 128, 255]) if width == 1 else b"".join(
            b"\xff" * (width - 2) + struct.pack("<h", value) for value in expected)
        with wave.open(str(root/"tone.wav"), "wb") as stream:
            stream.setparams((1, width, 48000, 0, "NONE", ""))
            stream.writeframes(raw)
        output = root/f"pcm{width}.wav"
        call("mix", installed, output, route, "--tick", "1")
        with wave.open(str(output)) as stream:
            assert struct.unpack("<8h", stream.readframes(4))[1::2] == expected
        tone = root/"tone.wav"
        tone.write_bytes(tone.read_bytes()[:-1])
        call("assets", installed, ok=False)
    select("tone.wav")
    with wave.open(str(root/"tone.wav"),"wb") as stream:
        stream.setparams((2,2,24000,0,"NONE",""))
        stream.writeframes(struct.pack("<hhhh",2000,0,0,-2000))
    assert call("assets",installed)["sounds"][0]["frames"] == 4
    call("mix",installed,root/"stereo.wav",route,"--tick","1")
    with wave.open(str(root/"stereo.wav")) as stream:
        left, right = list(struct.iter_unpack("<hh",stream.readframes(3)))[::2]
        assert left[0] > 0 == left[1] and right[0] == 0 > right[1]
    for channels, rate, frames in [(3,44100,10),(1,8000,80001),(1,7999,10)]:
        with wave.open(str(root/"tone.wav"),"wb") as stream:
            stream.setparams((channels,2,rate,0,"NONE",""))
            stream.writeframes(bytes(frames*channels*2))
        call("assets",installed,ok=False)
    for ext, magic in [("ogg",b"OggS"),("flac",b"fLaC"),("mp3",b"ID3")]:
        select("tone."+ext)
        (root/("tone."+ext)).write_bytes(magic+bytes(100))
        call("assets",installed,ok=False)

    for ext in ("mp3","ogg","flac"):
        name = "spark."+ext
        (root/name).write_bytes((Path(__file__).parent/"Fixtures"/name).read_bytes())
        select(name)
        assert call("assets",installed)["sounds"][0]["sampleRate"] == 48000
        assert call("mix",installed,root/(ext+"-fixture.wav"),route,"--tick","10")["peak"] > 0

    # Optional fixture encoder, never a runtime or build dependency.
    try:
        import soundfile as sf
        import numpy as np
    except ImportError:
        pass
    else:
        tone = np.sin(np.arange(4410)*0.1)*0.25
        for fmt in ("OGG","FLAC","MP3"):
            if fmt not in sf.available_formats():
                continue
            name = "tone."+fmt
            select(name)
            # Drop "tone.ogg" first: a case-insensitive file system would keep its spelling and
            # the scene would name a file that only exists with different case (path.case).
            for old in root.glob("tone.*"):
                if old.suffix.lower() == "." + fmt.lower():
                    old.unlink()
            sf.write(root/name,np.column_stack((tone,-tone)),44100,format=fmt)
            clip = call("assets",installed)["sounds"][0]
            assert clip["sampleRate"] == 48000 and 4500 <= clip["frames"] <= 8000
            assert call("mix",installed,root/(fmt+".wav"),route,"--tick","10")["peak"] > 0
