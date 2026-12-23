"""haniya edit: changes to a real game without a window, all of a request or nothing."""
import json, pathlib, shutil, subprocess, sys, tempfile

haniya = pathlib.Path(sys.argv[1]).resolve()
root = pathlib.Path(__file__).resolve().parents[1]


def edit(project, request, *flags, code=0):
    run = subprocess.run([haniya, "edit", *flags, project, "-"], input=json.dumps(request), capture_output=True, text=True, encoding="utf8", timeout=120)
    assert run.returncode == code, run.stdout + run.stderr
    answer = json.loads(run.stdout)
    return answer["result"] if code == 0 else answer


with tempfile.TemporaryDirectory(prefix="haniya-edit-") as folder:
    bay = pathlib.Path(folder)/"bay"
    shutil.copytree(root/"Samples/Games/StylizedBay", bay)
    manifest = (bay/"project.haniya").read_bytes()
    # A clone has no source maps until the TypeScript is built.
    code = "src/places.ts:" if (bay/"dist/places.js.map").is_file() else "dist/places.js:"
    move = {"op": "set", "object": "bay", "member": "village/house2", "values": {"translation": [9, 2.6, -27]}}
    assert edit(bay, move, "--dry-run")["saved"] is False and (bay/"project.haniya").read_bytes() == manifest
    failed = edit(bay, [move, {"op": "delete", "object": "bay", "member": "village/house99"}], code=1)
    assert "house99" in json.dumps(failed) and (bay/"project.haniya").read_bytes() == manifest, failed
    made = edit(bay, [move, {"op": "detach", "object": "bay", "member": "dock"}, {"op": "list"}])
    assert made["saved"] and (bay/made["results"][1]["file"]).is_file(), made
    change = made["results"][2]["changes"][0]
    assert change["value"] == [9, 2.6, -27] and change["source"].startswith(code), change
    assert edit(bay, {"op": "list"})["results"][0] == {**made["results"][2]}, "the same list after opening it again"
    edit(bay, {"op": "revert", "object": "bay", "member": "village/house2"})
    assert not edit(bay, {"op": "list"})["results"][0]["changes"]
print("v2 edit ok")
