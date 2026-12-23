"""M3-O: ctx.net against servers on this computer, and through a connection that delays and loses packets."""
import base64
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time

from BadNetwork import BadNetwork


class Server(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *_):
        pass

    def answer(self, status, body=b"", **headers):
        self.send_response(status)
        for name, value in headers.items():
            self.send_header(name.replace("_", "-"), value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def echo(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        said = {"method": self.command, "body": body.decode("latin1"), "type": self.headers.get("Content-Type"), "mine": self.headers.get("X-Mine")}
        self.answer(200, json.dumps(said).encode(), Content_Type="application/json", X_Two="a")

    do_PUT = do_POST = do_DELETE = echo

    def do_GET(self):
        if self.headers.get("Upgrade") == "websocket" and self.path == "/chat":
            return self.chat()
        if self.path == "/moved":
            return self.answer(302, Location="/hello")
        if self.path == "/hello":
            return self.answer(200, "你好".encode(), Content_Type="text/plain")
        if self.path == "/slow":
            time.sleep(3)  # Nobody waits that long.
            self.close_connection = True
            return
        if self.path == "/large":
            return self.answer(200, bytes(range(256)) * 20000)
        if self.path == "/echo":
            return self.echo()
        self.answer(404, b"nothing here")

    def frame(self, op, data, last=True):
        size = bytes([len(data)]) if len(data) < 126 else b"\x7e" + struct.pack(">H", len(data)) if len(data) < 65536 else b"\x7f" + struct.pack(">Q", len(data))
        self.wfile.write(bytes([op | (0x80 if last else 0)]) + size + data)

    def read_frame(self):
        head = self.rfile.read(2)
        size = head[1] & 127
        if size >= 126:
            size = struct.unpack(">H" if size == 126 else ">Q", self.rfile.read(2 if size == 126 else 8))[0]
        mask = self.rfile.read(4)
        data = self.rfile.read(size)
        return head[0] & 15, bytes(b ^ mask[i % 4] for i, b in enumerate(data))

    def chat(self):
        key = hashlib.sha1((self.headers["Sec-WebSocket-Key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()
        self.send_response(101)
        for name, value in (("Upgrade", "websocket"), ("Connection", "Upgrade"), ("Sec-WebSocket-Accept", base64.b64encode(key).decode())):
            self.send_header(name, value)
        self.end_headers()
        self.close_connection = True
        self.frame(1, "wel".encode(), last=False)  # One message in two frames, with a ping between.
        self.frame(9, b"are you there")
        self.frame(0, b"come")
        while True:
            op, data = self.read_frame()
            if op == 8:
                self.server.closed = data
                self.frame(8, data)
                return
            if op == 1 and data == b"bye":
                self.frame(8, struct.pack(">H", 4001) + "够了".encode())
                self.read_frame()
                return
            if op == 1 and data == b"drop":
                self.connection.shutdown(socket.SHUT_RDWR)
                return
            if op in (1, 2):
                self.frame(op, data)


class Servers(ThreadingHTTPServer):
    request_queue_size = 128  # The game asks for a dozen things at once; Windows refuses what does not fit.
    daemon_threads = True

    def get_request(self):
        try:
            return super().get_request()
        except ssl.SSLError as e:  # The game does not trust it.
            raise ConnectionError(str(e))

    def handle_error(self, request, client_address):
        if not isinstance(sys.exc_info()[1], ConnectionError):  # The game may leave whenever it likes.
            super().handle_error(request, client_address)


def free_port(kind):
    with socket.socket(socket.AF_INET, kind) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    sys.stdout.reconfigure(encoding="utf8")
    server = Servers(("127.0.0.1", 0), Server)
    with tempfile.TemporaryDirectory() as d:  # A certificate that nobody has vouched for.
        openssl = shutil.which("openssl")
        assert openssl, "openssl is needed to make a certificate"
        subprocess.run([openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=127.0.0.1", "-addext", "subjectAltName=IP:127.0.0.1",
                        "-keyout", f"{d}/key.pem", "-out", f"{d}/cert.pem"], check=True, capture_output=True)
        secure = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        secure.load_cert_chain(f"{d}/cert.pem", f"{d}/key.pem")
        pretending = Servers(("127.0.0.1", 0), Server)
        pretending.socket = secure.wrap_socket(pretending.socket, server_side=True)
        host = free_port(socket.SOCK_DGRAM)
        bad = BadNetwork(host, delay=0.05, jitter=0.02, loss=0.05, swell=0.06)
        for each in (server.serve_forever, pretending.serve_forever, bad.run):
            threading.Thread(target=each, daemon=True).start()
        ports = [server.server_address[1], free_port(socket.SOCK_STREAM), host, bad.port, pretending.server_address[1]]
        runs = [({}, "insecure insecure: ")]
        if sys.platform != "win32":  # Windows asks its own store.
            runs.append(({"SSL_CERT_FILE": f"{d}/cert.pem"}, "insecure 200 true"))
        for more, expected in runs:
            done = subprocess.run([str(Path(sys.argv[1]).resolve()), *map(str, ports), expected], env={**os.environ, **more},
                                  capture_output=True, encoding="utf8", errors="replace", timeout=200)
            print(done.stdout + done.stderr)
            assert done.returncode == 0, "NetTests failed"
    assert server.closed[:2] == struct.pack(">H", 3001) and server.closed[2:] == b"done", server.closed
    assert bad.lost > 5, "the connection was too good to test anything"
    print(f"relay: {bad.passed} packets passed, {bad.lost} lost")


if __name__ == "__main__":
    main()
