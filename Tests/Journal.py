"""Crash the writer in a child process. Validate recovery through the real reader."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

writer,reader = sys.argv[1:]
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root/"Scenes").mkdir()
    ids = ["1"*32,"2"*32]
    names = ["Scenes/"+key+".json" for key in ids]
    manifest = {"version":2,"projectId":"a"*32,"entry":ids[0],"assets":[],
                "scenes":[{"id":key,"path":name} for key,name in zip(ids,names)]}
    (root/"project.haniya").write_bytes(json.dumps(manifest).encode())
    def docs(revision):
        return {name:json.dumps({"version":2,"sceneId":key,"revision":revision,"objects":[]})
                for key,name in zip(ids,names)}
    before,after = docs(12),docs(13)
    payload = json.dumps(dict(before=before,after=after)).encode()

    def reset():
        for name,text in before.items():
            (root/name).write_bytes(text.encode())

    def read():
        return {name:(root/name).read_bytes().decode() for name in names}

    def write(stop):
        return subprocess.run([writer,root,str(stop)],input=payload,capture_output=True,timeout=20)

    def inspect(*args):
        return json.loads(subprocess.check_output([reader,root,*args],timeout=20))["result"]

    for stop in range(1,5):
        reset()
        assert write(stop).returncode==77
        assert subprocess.run([reader,root],capture_output=True,timeout=20).returncode==1
        inspect("--recover")
        assert read()==(after if stop==4 else before)
        assert inspect()==inspect("--recover")
    reset()
    assert write(2).returncode==77
    (root/names[1]).write_bytes(docs(14)[names[1]].encode())
    conflict=read()
    p=subprocess.run([reader,root,"--recover"],capture_output=True,timeout=20)
    assert p.returncode==1 and b"external edit" in p.stdout
    assert read()==conflict and (root/".haniya-author.pending").exists()
    (root/names[1]).write_bytes(before[names[1]].encode())
    inspect("--recover")
    assert read()==before
    racers=[subprocess.Popen([writer,root,"0"],stdin=subprocess.PIPE,stderr=subprocess.PIPE)
            for _ in range(2)]
    for p in racers:
        p.stdin.write(payload)
        p.stdin.close()
    assert sorted(p.wait(timeout=20) for p in racers)==[0,1]
    assert read()==after
    assert write(0).returncode==1 and read()==after
