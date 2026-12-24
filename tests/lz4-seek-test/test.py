"""Round-trip the real host packer through both target reader paths."""
import pathlib
import random
import subprocess
import tempfile
import sys

packer = "../../utils/lz4pack/lz4pack"
rng = random.Random(12345)
with tempfile.TemporaryDirectory() as tmp:
    src = pathlib.Path(tmp, "input")
    packed = pathlib.Path(tmp, "output")
    for kib in (4, 8, 16, 32, 64):
        n = kib * 1024
        for data in (b"", b"x", b"a" * n, b"ab" * (n // 2) + rng.randbytes(n)
                     + b"c" * (3 * n) + rng.randbytes(n + 31)):
            src.write_bytes(data)
            subprocess.run([packer, src, packed, str(kib)], check=True)
            subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "./seek-test", src, packed], check=True)
    for args in ([src, src], [src, packed, "3"]):
        assert subprocess.run([packer, *args], stderr=subprocess.PIPE).returncode
    assert src.read_bytes() == data
