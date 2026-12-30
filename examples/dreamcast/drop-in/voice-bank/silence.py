"""Generate two silent mono frames with some end padding."""
from pathlib import Path
from struct import pack

header = pack(">HH4BIIHH", 0x8000, 22, 0x10, 0, 0, 1, 22050, 2000, 0, 0x0600)
frame = bytes.fromhex("ff f5 e1 c0") + bytes(10)
end = bytes.fromhex("80 01 00 0c") + b"AHXE(c)CRI" + bytes(2)
Path("silence.ahx").write_bytes(header + b"(c)CRI" + frame * 2 + end)
