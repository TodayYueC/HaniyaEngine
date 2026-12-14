"""Exercise the same GPU selection and local feedback files as the editor."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def call(*args, ok=True):
    run = subprocess.run([sys.argv[1], *args], capture_output=True, timeout=25)
    response = json.loads(run.stdout)
    if response["ok"] != ok or run.returncode != int(not ok):
        raise RuntimeError((args, response, run.stderr))
    return response["result" if ok else "error"]


samples = Path(__file__).resolve().parents[1] / "Samples"
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    scene = root/"Harbor.json"
    original = (samples/scene.name).read_bytes()
    scene.write_bytes(original)
    report = call("feedback",scene,samples/"Harbor.feedback.json")
    folder = Path(report.pop("requestFile")).parent
    assert folder.parent == root/".haniya"/"feedback"/scene.name
    assert json.loads((folder/"request.json").read_bytes()) == report
    assert not (folder/"proposal.json").exists()
    task = call("inbox",scene)["tasks"][0]
    assert task["status"] == "waiting" and Path(task["reply"]) == folder/"proposal.json"
    assert report["bounds"] == [393,88,92,49]
    assert [e["id"] for e in report["objects"]] == ["roof","lamp","finial"]
    assert report["objects"][0]["entity"]["parent"] == "gallery"
    assert report["objects"][0]["pixels"] > 1300
    assert report["objects"][1]["pixels"] < report["objects"][1]["totalPixels"]
    for image in report["images"].values():
        data = (folder/image).read_bytes()
        assert data.startswith(b"\x89PNG\r\n\x1a\n")
        assert struct.unpack(">II",data[16:24]) == ((92,49) if image=="crop.png" else (960,540))
    call("capture",scene,root/"original.png")
    assert (folder/"view.png").read_bytes() == (root/"original.png").read_bytes()
    assert (folder/"annotated.png").read_bytes() != (root/"original.png").read_bytes()
    call("feedback",scene,samples/"Harbor.feedback.json",folder,ok=False)

    # Simulate an external editor writing only a response, never the source.
    response = report["reply"]["example"]
    response["actions"][1]["changes"] = {"color":"#428CCE"}
    reply = folder/"proposal.json"
    reply.write_text(json.dumps(response))
    assert call("inbox",scene)["tasks"][0]["status"] == "replied"
    result = call("check",scene,samples/"Harbor.check.json","--proposal",reply)
    assert result["passed"] and not result["saved"]
    assert result["proposal"]["changes"] == [
        {"field":"color","from":"#F85545","id":"roof","to":"#428CCE"}]
    call("editor-shot",scene,root/"compare.png","--review",reply)
    assert scene.read_bytes() == original
    # An ordinary text editor may not know about revision numbers.
    direct = json.loads(original)
    next(e for e in direct["entities"] if e["id"]=="roof")["color"] = "#428CCE"
    scene.write_text(json.dumps(direct))
    previous = folder/"before.scene.json"
    assert call("diff",scene,previous)["changes"] == result["proposal"]["changes"]
    disk = scene.read_bytes()
    call("editor-shot",scene,root/"disk.png","--before",previous)
    assert scene.read_bytes() == disk

    note = root/"note.json"
    note.write_text(json.dumps({"text":"Check the bridge","replay":"Valley.replay.json","tick":135}))
    moment = call("feedback",samples/"Valley.json",note,root/"moment")
    assert moment["context"]["tick"]==135
    player = next(e for e in moment["objects"] if e["id"]=="player")
    assert abs(player["worldPosition"][0]) < .001 and player["entity"]["position"][0]==-6
    for name in ("Valley","Orchard"):
        note.write_text(json.dumps({"text":"Focus on the main character"}))
        level = samples/f"{name}.json"
        snapshot = call("observe",level)
        feedback = call("feedback",level,note,root/name)
        assert {e["id"]:e["pixels"] for e in snapshot["objects"] if e["pixels"]} == {
            e["id"]:e["pixels"] for e in feedback["objects"]}
    for polygon in ([[0,0]], [[10,10],[20,20],[30,30]], [[-1,0],[100,0],[100,100]]):
        note.write_text(json.dumps({"text":"invalid mask","polygon":polygon}))
        call("feedback",scene,note,root/"broken",ok=False)
        assert not (root/"broken").exists()
