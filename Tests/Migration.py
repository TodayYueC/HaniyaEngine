import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
tool,document = sys.argv[1:]
names = ["Harbor","Glide","Valley","Switchback","Orchard"]


def run(*args,ok=True):
    p = subprocess.run(args,capture_output=True,timeout=60)
    result = json.loads(p.stdout)
    if result["ok"]!=ok or p.returncode!=int(not ok):
        raise RuntimeError((args,result,p.stderr))
    return result


def digest(folder):
    return {f.relative_to(folder):hashlib.sha256(f.read_bytes()).digest()
            for f in folder.rglob("*") if f.is_file()}


with tempfile.TemporaryDirectory() as temp:
    base = Path(temp)
    src = base/"old"
    shutil.copytree(root/"Samples",src,ignore=shutil.ignore_patterns(".haniya","*.lock"))
    source = src/"project.haniya"
    source.write_text(json.dumps({"version":1,"name":"fixture","entry":"Glide.json",
                                  "scenes":[n+".json" for n in names]}),encoding="utf8")
    before = digest(src)
    first,second = base/"new project",base/"again"
    command = [sys.executable,root/"Tools/MigrateV1.py","--haniya",tool,"--document",document]
    assert run(*command,source,first)["scenes"]==len(names)
    run(*command,source,second,"--mapping",first/"migration.json")
    assert digest(first)==digest(second)
    mapping = json.loads((first/"migration.json").read_bytes())
    key = next(k for k in mapping["ids"] if json.loads(k)[0]=="scene")
    mapping["ids"][key]="../../invalid"
    bad = base/"invalid-map.json"
    bad.write_text(json.dumps(mapping),encoding="utf8")
    run(*command,source,base/"invalid", "--mapping",bad,ok=False)
    assert not (base/"invalid").exists()
    run(*command,source,first,ok=False)
    result = run(document,first)["result"]
    valley = result["scenes"][2]
    fox = next(o for o in valley["objects"] if o["name"]=="player")
    source_info = run(document,first,"--source",fox["id"])["result"]
    assert source_info["sceneId"]==valley["sceneId"]
    assert source_info["assets"][0]["path"]=="Assets/Models/fox.glb"
    run(document,first,"--source","absent",ok=False)
    for name,scene in zip(names,result["scenes"]):
        original = run(tool,"inspect",src/(name+".json"))["result"]
        assert [obj["legacyV1"] for obj in scene["objects"]]==original["entities"]
        ids = {obj["name"]:obj["id"] for obj in scene["objects"]}
        for item in scene["objects"]:
            assert item["parent"]==ids.get(item["legacyV1"].get("parent"))
    file = first/result["project"]["scenes"][0]["path"]
    changed = result["scenes"][0]
    obj = changed["objects"][0]
    obj["parent"]="1"*32
    file.write_text(json.dumps(changed),encoding="utf8")
    assert "parent" in run(document,first,ok=False)["error"]
    obj["parent"]=None
    obj["components"]["foreign.Unknown"]={"version":1,"data":{}}
    file.write_text(json.dumps(changed),encoding="utf8")
    saved = file.read_bytes()
    assert "unknown component" in run(document,first,ok=False)["error"]
    assert saved==file.read_bytes()
    assert digest(src)==before
    source.write_text(json.dumps({"version":1,"name":"bad","entry":"Glide.json",
                                  "scenes":["Glide.json","missing.json"]}),encoding="utf8")
    run(*command,source,base/"failed",ok=False)
    assert not (base/"failed").exists()
