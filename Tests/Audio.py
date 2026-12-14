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
