"""Generate two original Chunk panels and sector-aligned resource banks."""
from pathlib import Path
import os
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(os.environ["KOS_BASE"]) / "utils/kos-overlay"))
from bank import build, verify_files

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    # 16-entry compact book followed by the index map, crossing two sectors.
    (root / "shared").write_bytes(struct.pack("<64H", *([0xffe0] * 64)) + bytes([240]) * 4096)
    headers = []
    for name, color in (("a", 0xf800), ("b", 0x07ff)):
        rgb = (color if ((x // 8) ^ (y // 8)) & 1 else 0xffff
               for y in range(64) for x in range(64))
        (root / "private").write_bytes(struct.pack("<4096H", *rgb))
        # One literal-only LZ4 block containing two material identifiers.
        (root / "recipe").write_bytes(struct.pack("<BHH", 0x40, 7, 8))
        obj = ["vn 0 0 1", "vt 0 0", "vt 1 0", "vt 0 1", "vt 1 1"]
        for i, (left, right) in enumerate(((64, 416), (432, 576))):
            for y in (96, 384):
                for x in (left, right):
                    obj.append(f"v {x} {y} 0")
            obj.append(f"usemtl panel{i}")
            for tri in ((1, 2, 3), (3, 2, 4)):
                obj.append("f " + " ".join(f"{v + i * 4}/{v}/1" for v in tri))
        (root / "panel.obj").write_text("\n".join(obj) + "\n")
        subprocess.run([sys.argv[1], "--join-strips", "--material", "panel0=7",
                        "--material", "panel1=8", "--emit-asset", root / "panel.obj",
                        root / "panel.chk"], check=True)
        rows = [dict(id=7, kind="texture", layout=1, file="private"),
                dict(id=8, kind="texture", layout=2, file="shared"),
                dict(id=10, kind="data", file="recipe", requires=[7, 8], lz4_bytes=4),
                dict(id=11, kind="data", file="panel.chk", requires=[10])]
        output = build(rows, root, "bank_" + name)
        headers.append(output[f"bank_{name}.h"])
        image = output[f"bank_{name}.bin"]
        Path(name + ".bin").write_bytes(image)
        verify_files(Path("."), {name + ".bin": image})
    # Two different palettes targeting the same hardware bank. The first
    # texture is a literal LZ4 block of linear PAL4 pixels to twiddle.
    (root / "pal1").write_bytes(struct.pack("<16I", *([0xff00ffff] * 16)))
    (root / "pal2").write_bytes(struct.pack("<16I", *([0xffff0000] * 16)))
    pixels = bytes(range(32))
    (root / "packed").write_bytes(bytes([0xf0, 17]) + pixels)
    (root / "raw").write_bytes(pixels)
    output = build([dict(id=1, kind="palette", file="pal1"),
                    dict(id=2, kind="palette", file="pal2"),
                    dict(id=3, kind="texture", layout=3, file="packed", lz4_bytes=32, requires=[1]),
                    dict(id=4, kind="texture", layout=4, file="raw", requires=[2])],
                   root, "indexed")
    headers.append(output["indexed.h"])
    Path("indexed.bin").write_bytes(output["indexed.bin"])
    Path("assets.h").write_bytes(b"".join(headers))
    verify_files(Path("."), {"indexed.bin": output["indexed.bin"], "assets.h": b"".join(headers)})

# Duration in frames for the scene service, stored as one direct DMA sector.
Path("timing.bin").write_bytes(bytes([4]) + bytes(2047))
