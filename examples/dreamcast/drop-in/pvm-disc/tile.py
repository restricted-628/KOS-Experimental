"""One 16x16 twiddled RGB565 tile. Each quadrant occupies 64 consecutive texels."""
from pathlib import Path
from struct import pack

pixels = b"".join(pack("<H", rgb) * 64 for rgb in (0xfbe0, 0x141f, 0x05fb, 0xf819))
Path("tile.pvr").write_bytes(pack("<4sIBB2xHH", b"PVRT", 8 + len(pixels), 1, 1, 16, 16) + pixels)
