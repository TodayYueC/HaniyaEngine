"""Reads the PNG files that the engine writes, without a dependency."""
from pathlib import Path
import struct
import zlib


class Picture:
    def __init__(self, path):
        data = Path(path).read_bytes()
        at, packed = 8, b""
        while at < len(data):
            size, tag = struct.unpack(">I4s", data[at:at + 8])
            body = data[at + 8:at + 8 + size]
            if tag == b"IHDR":
                self.width, self.height, depth, kind = struct.unpack(">IIBB", body[:10])
                assert depth == 8 and kind in (2, 6), "expected 8-bit RGB or RGBA"
                self.channels = 3 if kind == 2 else 4
            elif tag == b"IDAT":
                packed += body
            at += size + 12
        raw, n, row = zlib.decompress(packed), self.channels, self.width * self.channels
        self.rows, last = [], bytearray(row)
        for y in range(self.height):
            start = y * (row + 1)
            kind, line = raw[start], bytearray(raw[start + 1:start + 1 + row])
            for i in range(row if kind else 0):
                left, up, corner = line[i - n] if i >= n else 0, last[i], last[i - n] if i >= n else 0
                if kind == 1:
                    guess = left
                elif kind == 2:
                    guess = up
                elif kind == 3:
                    guess = (left + up) // 2
                else:
                    p = left + up - corner
                    a, b, c = abs(p - left), abs(p - up), abs(p - corner)
                    guess = left if a <= b and a <= c else up if b <= c else corner
                line[i] = (line[i] + guess) & 255
            self.rows.append(line)
            last = line

    def rgb(self, x, y):
        return tuple(self.rows[y][x * self.channels:x * self.channels + 3])


def write_png(path, width, height, rgba):
    """`rgba` holds four bytes a pixel, rows from the top."""
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    rows = b"".join(b"\0" + rgba[y * width * 4:(y + 1) * width * 4] for y in range(height))
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def close(a, b, tolerance=3):
    return all(abs(x - y) <= tolerance for x, y in zip(a, b))
