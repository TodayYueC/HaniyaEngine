import json
from pathlib import Path
import subprocess
import sys
import tempfile

runner,reader=sys.argv[1:]
for dimension in ("2d","3d"):
    with tempfile.TemporaryDirectory() as tmp:
        root=Path(tmp)
        file="Scenes/"+("1"*32)+".json"
        (root/"Scenes").mkdir()
        project={"version":2,"projectId":"a"*32,"entry":"1"*32,"assets":[],
                 "scenes":[{"id":"1"*32,"path":file}]}
        (root/"project.haniya").write_text(json.dumps(project),encoding="utf8")
        key="engine.Transform"+dimension.upper()
        doc={"sceneId":"1"*32,"revision":0,"version":2,"objects":[
            {"id":"2"*32,"parent":None,"name":"block","components":{key:{"version":1,"data":{}}}}]}
        (root/file).write_text(json.dumps(doc),encoding="utf8")
        subprocess.run([runner,root,dimension,"save"],check=True,timeout=20)
        result=json.loads(subprocess.check_output([reader,root],timeout=20))["result"]
        assert result["scenes"][0]["overrides"]["edits"][0]["edited"]["value"]=="blue"
        subprocess.run([runner,root,dimension,"reload"],check=True,timeout=20)
        duplicate=result["scenes"][0]
        duplicate["overrides"]["edits"]*=2
        (root/file).write_text(json.dumps(duplicate),encoding="utf8")
        assert subprocess.run([reader,root],capture_output=True,timeout=20).returncode==1
