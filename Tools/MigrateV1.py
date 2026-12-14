"""Create a new v2 authoring project from trusted v1 inputs. Never overwrite."""
import argparse
import hashlib
import json
import math
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import uuid


def write(path, doc):
    path.parent.mkdir(exist_ok=True,parents=True)
    with path.open("x",encoding="utf8",newline="\n") as out:
        json.dump(doc,out,ensure_ascii=False,allow_nan=False,indent=2)
        out.write("\n")


def invoke(*args):
    p = subprocess.run(args,capture_output=True,timeout=60)
    doc = json.loads(p.stdout)
    if p.returncode or not doc["ok"]:
        raise ValueError(doc.get("error","command failed"))
    return doc["result"]


def transform(e):
    x,y,z = (math.radians(v) for v in e.get("rotation",[0,0,0]))
    if e["kind"] in ("rect","disc"):
        return "engine.Transform2D",{"translation":e["position"][:2],"rotation":z}
    a,b,c = (math.sin(v/2) for v in (x,y,z))
    i,j,k = (math.cos(v/2) for v in (x,y,z))
    return "engine.Transform3D",{"translation":e["position"],
            "rotation":[a*j*k-i*b*c,i*b*k+a*j*c,i*j*c-a*b*k,i*j*k+a*b*c]}


def migrate(args,stage):
    source = args.source.resolve(strict=True)
    root = source.parent
    manifest = source.read_bytes() if source.name=="project.haniya" else None
    if manifest is not None:
        old = json.loads(manifest)
        if old["version"]!=1 or not isinstance(old["scenes"],list):
            raise ValueError("expected v1 project")
    else:
        old = {"name":source.stem,"scenes":[source.name],"entry":source.name}
    if not old["scenes"] or old["entry"] not in old["scenes"] or len(set(old["scenes"]))!=len(old["scenes"]):
        raise ValueError("missing entry or duplicate scene")
    previous = json.loads(args.mapping.read_bytes())["ids"] if args.mapping else {}
    ids = {}
    hashes = {}

    def identity(*parts):
        key = json.dumps(parts,separators=(",",":"),ensure_ascii=False)
        if key not in ids:
            value = previous[key] if key in previous else uuid.uuid4().hex
            if not isinstance(value,str) or not re.fullmatch("[0-9a-f]{32}",value) or not int(value,16):
                raise ValueError("invalid migration identity: "+key)
            ids[key] = value
        return ids[key]

    def read(name):
        p = (root/name).resolve(strict=True)
        if not p.is_relative_to(root) or Path(name).is_absolute() or ".." in Path(name).parts:
            raise ValueError("outside project: "+name)
        data = p.read_bytes()
        sha = hashlib.sha256(data).hexdigest()
        if hashes.setdefault(name,sha)!=sha:
            raise ValueError("changed input: "+name)
        return data

    if manifest is not None:
        hashes[source.name] = hashlib.sha256(manifest).hexdigest()
    project = {"version":2,"projectId":identity("project"),"name":old["name"],
               "entry":identity("scene",old["entry"]),"scenes":[],"assets":[]}
    copied = set()
    docs = []
    for name in old["scenes"]:
        if not name or Path(name).name!=name or Path(name).suffix!=".json":
            raise ValueError("expected v1 scene filename")
        raw = read(name)
        scene = invoke(args.haniya,"inspect",root/name)
        assets = invoke(args.haniya,"assets",root/name)
        for group in ("textures","models","buffers","scripts","sounds"):
            for item in assets[group]:
                rel = item["path"]
                if rel in copied:
                    continue
                data = read(rel)
                dest = stage/"Assets"/rel
                dest.parent.mkdir(exist_ok=True,parents=True)
                with dest.open("xb") as out:
                    out.write(data)
                copied.add(rel)
                project["assets"].append({"id":identity("asset",rel),"path":"Assets/"+rel})
        sid = identity("scene",name)
        dest = "Scenes/"+sid+".json"
        project["scenes"].append({"id":sid,"path":dest})
        doc = {"version":2,"sceneId":sid,"revision":scene["revision"],"objects":[],
               "legacyV1":{k:v for k,v in scene.items() if k!="entities"}}
        for e in scene["entities"]:
            kind,pose = transform(e)
            visual = {"visible":True}
            asset = e.get("model") or e.get("texture")
            if asset:
                visual["asset"] = identity("asset",asset)
            doc["objects"].append({"id":identity("object",name,e["id"]),"name":e["id"],
                "parent":identity("object",name,e["parent"]) if e.get("parent") else None,
                "components":{kind:{"version":1,"data":pose},
                              "engine.Visual":{"version":1,"data":visual}},
                "legacyV1":e})
        write(stage/dest,doc)
        docs.append(doc)
        (stage/"Original").mkdir(exist_ok=True)
        (stage/"Original"/name).write_bytes(raw)
    write(stage/"project.haniya",project)
    loaded = invoke(args.document,stage)
    if loaded!={"project":project,"scenes":docs}:
        raise ValueError("v2 round trip changed author data")
    for name in list(hashes):
        read(name)
    write(stage/"migration.json",{"version":1,"ids":ids,"inputs":hashes,
        "retained":["legacyV1 stores v1 behavior, graph references and presentation defaults"]})
    return len(docs)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source",type=Path)
    parser.add_argument("destination",type=Path)
    parser.add_argument("--haniya",required=True,type=Path)
    parser.add_argument("--document",required=True,type=Path)
    parser.add_argument("--mapping",type=Path)
    args = parser.parse_args()
    dest = args.destination.absolute()
    if dest.exists() or dest.is_symlink():
        raise ValueError("destination already exists")
    with tempfile.TemporaryDirectory(dir=dest.parent) as temporary:
        stage = Path(temporary)/"candidate"
        stage.mkdir()
        count = migrate(args,stage)
        if dest.exists() or dest.is_symlink():
            raise ValueError("destination already exists")
        stage.rename(dest)
    print(json.dumps({"ok":True,"scenes":count}))


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,ValueError,TypeError,subprocess.SubprocessError) as exc:
        print(json.dumps({"ok":False,"error":str(exc)}))
        sys.exit(1)
