"""A UDP relay that behaves like a bad connection: every packet comes later, some never come, some overtake others.
As a program: python Tests/BadNetwork.py <port to listen on> <port of the host> [--delay 0.05] [--jitter 0.01] [--loss 0.02]"""
import argparse
import heapq
import random
import select
import socket
import time


class BadNetwork:
    """delay is in seconds for one way; loss is the share of packets that vanish, each way."""

    def __init__(self, target, port=0, delay=0.05, jitter=0.01, loss=0.02, seed=1):
        self.target, self.delay, self.jitter, self.loss = target, delay, jitter, loss
        self.random = random.Random(seed)
        self.front = self.open(port)
        self.port = self.front.getsockname()[1]
        self.back = {}  # address of a player -> the socket that speaks for them
        self.waiting, self.count = [], 0
        self.passed = self.lost = 0
        self.running = True

    @staticmethod
    def open(port):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", port))
        s.setblocking(False)
        return s

    def carry(self, sock, to, data):
        if self.random.random() < self.loss:
            self.lost += 1
            return
        self.passed += 1
        self.count += 1
        due = time.perf_counter() + self.delay + self.random.uniform(-self.jitter, self.jitter)
        heapq.heappush(self.waiting, (due, self.count, sock, to, data))

    def run(self):
        while self.running:
            pause = max(0, min(0.05, self.waiting[0][0] - time.perf_counter())) if self.waiting else 0.05
            for s in select.select([self.front, *self.back.values()], [], [], pause)[0]:
                while True:
                    try:
                        data, sender = s.recvfrom(65536)
                    except BlockingIOError:
                        break
                    except ConnectionResetError:  # Windows says so when the other side is gone.
                        continue
                    if s is self.front:
                        out = self.back.get(sender) or self.back.setdefault(sender, self.open(0))
                        self.carry(out, ("127.0.0.1", self.target), data)
                    else:
                        self.carry(self.front, next(a for a, b in self.back.items() if b is s), data)
            while self.waiting and self.waiting[0][0] <= time.perf_counter():
                _, _, sock, to, data = heapq.heappop(self.waiting)
                sock.sendto(data, to)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("listen", type=int)
    p.add_argument("host", type=int)
    p.add_argument("--delay", type=float, default=0.05)
    p.add_argument("--jitter", type=float, default=0.01)
    p.add_argument("--loss", type=float, default=0.02)
    a = p.parse_args()
    BadNetwork(a.host, a.listen, a.delay, a.jitter, a.loss).run()
