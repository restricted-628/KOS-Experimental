"""Authoring boundary checks with silent synthetic Layer II frames."""
from pathlib import Path
import subprocess
import sys
import tempfile

tool = Path(sys.argv[1]).resolve()
frame = bytes.fromhex("ff fd e0 40") + bytes(1249)
tail = b"VITEC St" + bytes([13, 12, 2, 0]) + (2).to_bytes(4, 'little') + bytes(264)
with tempfile.TemporaryDirectory() as tmp:
    src, dst = (Path(tmp) / name for name in ("src", "out"))
    def run(data, success):
        src.write_bytes(data)
        result = subprocess.run([tool, src, dst], capture_output=True)
        assert (result.returncode == 0) == success
    for extra in [b'', tail]:
        run(frame * 2 + extra, True)
        assert dst.read_bytes() == frame * 2
        run(frame, False)
        assert dst.read_bytes() == frame * 2
        dst.unlink()
    for invalid in [b'', tail, frame + tail, frame[:-1], frame * 2 + tail[:-1],
                    frame * 2 + tail + b'x', frame + bytes(280), frame + b'VITE']:
        run(invalid, False)
        assert not dst.exists()
print("MP2 import passed")
