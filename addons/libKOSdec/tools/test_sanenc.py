"""Host authoring checks using generated pixels only."""
import pathlib
import struct
import subprocess
import sys
import tempfile
import zlib

encoder = pathlib.Path(sys.argv[1]).resolve()


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind+data))


def png(path, w, h, rgba):
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    raw = b"".join(b"\0" + b"".join(bytes(rgba(x, y)) for x in range(w)) for y in range(h))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) +
                     chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def run(mode, out, *frames, valid=True):
    result = subprocess.run([encoder, mode, out, *frames], capture_output=True)
    assert (result.returncode == 0) == valid, result.stderr


with tempfile.TemporaryDirectory() as directory:
    root = pathlib.Path(directory)
    image, second, out = root/"1.png", root/"2.png", root/"x.san"
    png(image, 32, 16, lambda x, y: (255, 255, 255, (16*x+y) % 256))
    png(second, 32, 16, lambda x, y: (255, 0, 0, 255))
    run("alpha", out, image, second)
    data = out.read_bytes()
    assert data[:12] == b"SAN 8\0\0\0YU0M"
    assert struct.unpack_from("<7I", data, 12) == (2, 32, 16, 1280, 768, 512, 0x70001)
    assert data[56:64] == b"DATA\0\x0a\0\0" and len(data) == 2624
    body = data[64:]
    assert body[:128] == bytes([128])*128
    assert [body[128+i*64] for i in range(4)] == [0, 128, 8, 136]
    assert body[768:776] == bytes([0, 1, 16, 17, 2, 3, 18, 19])
    assert body[768:1024] == body[1024:1280]
    assert body[1280] == 85 and body[1344] == 255 and body[1408] == 77
    assert body[-512:] == bytes([255])*512
    run("opaque", out, image, valid=False)
    assert out.read_bytes() == data
    out.unlink()
    png(second, 320, 240, lambda x, y: (1, 2, 3, 4))
    run("alpha", out, image, second, valid=False)
    assert not out.exists()
    for mode, expected in [("opaque", 0), ("translucent", 1), ("add", 2), ("alpha", 7)]:
        run(mode, out, second)
        assert len(out.read_bytes()) == 64 + 115200 + (131072 if expected == 7 else 0)
        assert out.read_bytes()[38] == expected
        out.unlink()
    png(second, 48, 16, lambda x, y: (0, 0, 0, 0))
    run("opaque", out, second, valid=False)
    assert not out.exists()
print("SAN authoring PASS")
