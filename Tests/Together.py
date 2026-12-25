"""M3-O: Samples/Basics/Together as three programs. A server without a window or GPU, and two players who reach it over a
connection that delays every packet by 50 ms each way and loses one in twenty. In the middle one of them is cut off and comes back."""
import json
from pathlib import Path
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

from BadNetwork import BadNetwork
from StylizedBay import REPO

GAME = REPO / "Samples/Basics/Together"


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def play(exe, flags, folder, port, ops):
    folder.mkdir()
    request = {"viewport": [640, 360], "launch": {"arguments": ["--join", f"127.0.0.1:{port}"]}, "ops": ops}
    (folder / "request.json").write_text(json.dumps(request), encoding="utf8")
    return subprocess.Popen([exe, "v2", *flags, str(GAME), str(folder / "request.json")], stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf8")


def walk(keys):
    ops = []
    for key, steps in keys:
        ops += [{"op": "input", "keysDown": [key]}, {"op": "step", "count": steps}]
    return ops


def main():
    exe, flags, pictures = str(Path(sys.argv[1]).resolve()), [a for a in sys.argv[2:] if a.startswith("--")], [a for a in sys.argv[2:] if not a.startswith("--")]
    port = free_port()
    relay = subprocess.Popen([exe, "relay", "--delay", "50", "--jitter", "15", "--loss", "5", str(port)], stdout=subprocess.PIPE, encoding="utf8",
                             creationflags=getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0))
    first = int(json.loads(relay.stdout.readline())["join"].split(":")[1])
    second = BadNetwork(port, seed=2, delay=0.05, jitter=0.015, loss=0.05)  # Which can be cut.
    threading.Thread(target=second.run, daemon=True).start()
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        server = subprocess.Popen([exe, "serve", "--data", str(d / "server"), str(GAME), "--", "--port", str(port)], stdout=subprocess.PIPE, encoding="utf8",
                                  creationflags=getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0))
        said = []
        reading = threading.Thread(target=lambda: said.extend(line for line in map(json.loads, server.stdout) if "event" in line), daemon=True)
        reading.start()
        path = [("KeyD", 100), ("KeyS", 40), ("KeyA", 200), ("KeyW", 80), ("KeyD", 200)]
        record = [{"op": "recordStart", "every": 1}, {"op": "step", "count": 90}]
        rest = [{"op": "input", "keysDown": []}, {"op": "step", "count": 120}, {"op": "capture", "path": str(d / "end.png")}]
        runs = [play(exe, flags, d / "a", first, record + walk(path) + rest + [{"op": "recordFinish", "path": str(d / "a.replay")}, {"op": "replay", "path": str(d / "a.replay")}]),
                play(exe, flags, d / "b", second.port, [{"op": "step", "count": 90}] + walk([("KeyA" if k == "KeyD" else "KeyD" if k == "KeyA" else k, n) for k, n in path])
                     + [{**r, "path": str(d / "b.png")} if r["op"] == "capture" else r for r in rest])]
        try:
            follow(server, runs, second, said, reading, d, pictures)
        finally:
            relay.send_signal(getattr(signal, "CTRL_BREAK_EVENT", signal.SIGTERM))
            for each in (server, *runs):
                if each.poll() is None:
                    each.kill()
        carried = json.loads(relay.communicate(timeout=20)[0])["result"]
        print(f"packets lost: {carried['lost']} of {carried['lost'] + carried['passed']}, and {second.lost}")
        assert 0.03 < carried["lost"] / (carried["lost"] + carried["passed"]) < 0.07


def follow(server, runs, second, said, reading, d, pictures):
    joined = time.monotonic() + 60
    while not any("Player 2" in s["text"] for s in said):
        assert time.monotonic() < joined and server.poll() is None, said
        time.sleep(0.1)
    time.sleep(4)
    second.loss = 1  # The host counts them as gone after 5 seconds, and so do they the host.
    time.sleep(6.5)
    second.loss = 0.05
    results = []
    for run in runs:
        out, errors = run.communicate(timeout=120)
        assert run.returncode == 0, out + errors
        results.append(json.loads(out)["result"]["results"])
    time.sleep(1)
    server.send_signal(getattr(signal, "CTRL_BREAK_EVENT", signal.SIGTERM))
    assert server.wait(timeout=20) == 0, "the server stops when it is told to"
    reading.join(timeout=10)
    lines = [s["text"] for s in said if s["event"] == "log"]
    print("\n".join(lines))
    assert said[0]["event"] == "started" and any(s["event"] == "stopped" for s in said), said[-3:]
    assert any("Player 2: " in line and "(away)" in line for line in lines), "somebody was away"
    assert not any("Player 3" in line for line in lines), "who comes back is the same player"
    totals = [sum(map(int, re.findall(r": (\d+)", line))) for line in lines]
    assert totals == sorted(totals) and totals[-1] >= 4, "apples are never lost"
    seen = [[r["metrics"]["apples"] for r in result if "metrics" in r][-1] for result in results]
    assert seen == [totals[-1]] * 2, f"players see {seen}, the server {totals[-1]}"
    assert results[0][-1]["matches"], results[0][-1]
    for name in pictures:
        for picture in ("end.png", "b.png"):
            (Path(name) / picture).write_bytes((d / picture).read_bytes())
    print(f"the same for all: {totals[-1]} apples")


if __name__ == "__main__":
    main()
