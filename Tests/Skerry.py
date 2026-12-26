"""M4-M: Samples/Games/Skerry packed and played by two programs. The guest reaches the host over a connection that delays every packet
by 50 ms each way and loses one in fifty; in the middle it is cut off, and comes back. Both have to tell the same story.
--full plays all three nights, which takes five minutes; otherwise it ends with the first morning. Where a graphics card made of
software draws, both run without a window."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time

from BadNetwork import BadNetwork
from StylizedBay import haniya, REPO
from Together import free_port
from V2Release import adapters


def main():
    exe, full, gpu = Path(sys.argv[1]), "--full" in sys.argv, ["--gpu", sys.argv[sys.argv.index("--gpu") + 1]] if "--gpu" in sys.argv else []
    port = free_port()
    network = BadNetwork(port, seed=4, delay=0.05, jitter=0.01, loss=0.02)
    threading.Thread(target=network.run, daemon=True).start()
    with tempfile.TemporaryDirectory(prefix="haniya-Skerry-") as d:
        d = Path(d)
        packed = haniya(exe, "pack", "--out", d / "game", REPO / "Samples/Games/Skerry")["released"]["package"]
        quiet = ["--server"] if "llvmpipe" in adapters(exe, [], REPO / "Samples/Games/Skerry", d)[0] else ["--hidden", *gpu]
        ticks = 18000 if full else 6600
        start = lambda name, *arguments: subprocess.Popen([str(d / "game" / packed["program"]), *quiet, "--data", str(d / name), "--ticks", str(ticks), "--", *arguments, "--watch"],
                                                          cwd=d, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf8")
        host = start("host", "--host", str(port))
        time.sleep(1.5)
        guest = start("guest", "--join", f"127.0.0.1:{network.port}")
        said = {"host": [], "guest": []}
        for name, run in (("host", host), ("guest", guest)):
            threading.Thread(target=lambda name=name, run=run: said[name].extend(line.strip() for line in run.stdout), daemon=True).start()
        try:
            time.sleep(30)
            assert host.poll() is None and guest.poll() is None, (said, host.poll(), guest.poll())
            network.loss = 1  # Longer than both wait before they count the other as lost.
            time.sleep(6)
            network.loss = 0.02
            for run in (host, guest):
                assert run.wait(timeout=400) == 0, run.stderr.read()[-2000:]
            time.sleep(0.5)
        finally:
            for run in (host, guest):
                if run.poll() is None:
                    run.kill()
    print(json.dumps(said, indent=1))
    ends = {name: [line for line in lines if line.split()[0] in ("dawn", "dark", "won")] for name, lines in said.items()}
    # The program that began later stops later: it may see no more than the other.
    count = min(map(len, ends.values()))
    assert count >= (3 if full else 1) and ends["host"][:count] == ends["guest"][:count], ends
    assert said["guest"].count("waiting") >= 2, "was away, and came back"
    assert not any(line.startswith("left:") for line in said["host"]), said["host"]
    print(f"Skerry: the same {count} mornings for both, {network.lost} packets lost")


if __name__ == "__main__":
    main()
