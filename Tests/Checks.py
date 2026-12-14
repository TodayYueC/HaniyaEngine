"""Check proposals on the real simulation before granting any disk write."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def check(*args, exit_code=0, graphics=False):
    env = None if graphics else dict(os.environ, DISPLAY="", WAYLAND_DISPLAY="")
    p = subprocess.run([sys.argv[1],"check",*args],capture_output=True,env=env,timeout=20)
    data = json.loads(p.stdout)
    if p.returncode != exit_code or data["ok"] != (exit_code == 0):
        raise RuntimeError((p.returncode,data,p.stderr))
    return data.get("result",data.get("error"))


samples = Path(__file__).resolve().parents[1] / "Samples"
suite = samples/"Switchback.check.json"
with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    scene = root / "Switchback.json"
    original = (samples/scene.name).read_bytes()
    scene.write_bytes(original)
    shutil.copytree(samples/"Sounds",root/"Sounds")
    result = check(scene,suite)
    assert result["checks"] == 13 and result["cases"] == 3 and result["readbacks"] == 0
    proposal = root/"plan.json"
    def propose(target, **changes):
        proposal.write_text(json.dumps(dict(revision=0,actions=[
            dict(op="select",id=target),dict(op="set",changes=changes)])))

    propose("gate1",position=[340,214,0])
    failed = check(scene,suite,"--proposal",proposal,"--save",exit_code=2)
    assert not failed["saved"] and scene.read_bytes() == original
    issue = next(f for f in failed["failures"] if f["check"]["property"]=="position")
    assert issue["index"] == 1 and issue["check"]["tick"] == 60
    assert issue["actual"] == [312,132,0] and issue["check"]["equals"] == [252,132,0]
    propose("gate1",color="#DFA072")
    preview = check(scene,suite,"--proposal",proposal)
    assert preview["passed"] and not preview["saved"] and scene.read_bytes() == original
    saved = check(scene,suite,"--proposal",proposal,"--save")
    assert saved["saved"] and saved["revision"]==1 and saved["proposal"]==preview["proposal"]
    assert json.loads(scene.read_bytes())["revision"] == 1
    assert "conflict" in check(scene,suite,"--proposal",proposal,"--save",exit_code=1)

    custom = root/"custom.json"
    def write(checks):
        custom.write_text(json.dumps(dict(version=1,cases=[dict(name="Example",
            replay=[dict(ticks=4,right=-1,forward=0)],checks=checks)])))
    write([dict(tick=3,property="flipped",id="player",equals=True),
           dict(tick=0,property="clip",id="player",equals="idle"),
           dict(tick=2,property="clip",id="player",equals="move"),
           dict(tick=4,property="exists",id="missing",equals=False)])
    assert check(samples/"Orchard.json",custom)["checks"] == 4
    write([dict(tick=4,property="metric",key="speed",min=79.9,max=80.1)])
    assert check(samples/"Glide.json",custom)["passed"]
    write([dict(tick=0,property="pixels",id="tower",min=1),dict(tick=8,property="state",equals="won")])
    assert "outside replay" in check(scene,custom,exit_code=1)
    for item in (dict(tick=0,property="collected",min=3,max=1),
                 dict(tick=0,property="position",id="player",equals=[0,1]),
                 dict(tick=0,property="exists",id="player",equals="false"),
                 dict(tick=1,property="state",equals="won",typo=True)):
        write([item])
        check(scene,custom,exit_code=1)
    if "--graphics" in sys.argv:
        harbor = root / "Harbor.json"
        original = (samples/harbor.name).read_bytes()
        harbor.write_bytes(original)
        visual = samples/"Harbor.check.json"
        good = check(harbor,visual,"--proposal",samples/"Harbor.review.json",graphics=True)
        assert good["passed"] and good["checks"]==7 and good["readbacks"]==2
        propose("meter",position=[-800,75,0])
        failed = check(harbor,visual,"--proposal",proposal,"--save",exit_code=2,graphics=True)
        assert failed["failures"][0]["check"]["id"] == "charge"
        assert failed["failures"][0]["actual"] == 0 and harbor.read_bytes() == original
