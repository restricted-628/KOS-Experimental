"""Generate two loopable PCM16 stems and embed a native sound pack."""
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import wave

utils = Path(os.environ["KOS_BASE"]) / "utils"
with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    for name, freq in [("low.wav", 220), ("high.wav", 330)]:
        with wave.open(str(work / name), "wb") as out:
            out.setparams((1, 2, 22050, 0, "NONE", ""))
            out.writeframes(b"".join(struct.pack("<h", int(3800 * math.sin(math.tau * freq * i / 22050)))
                                     for i in range(22050)))
    spec = {"assets": [{"id": 1, "name": "CHORD", "type": "stems",
                         "tracks": ["low.wav", "high.wav"]},
                       {"id": 2, "name": "HIT", "type": "wave", "source": "low.wav",
                        "markers": [{"frame": 0, "text": "start"},
                                    {"frame": 3307, "text": "midpoint"}]}]}
    (work / "pack.json").write_text(json.dumps(spec))
    subprocess.run([sys.executable, utils / "aica/aica.py", "pack",
                    work / "pack.json", work / "out"], check=True)
    subprocess.run([utils / "bin2c/bin2c", work / "out/sounds.ksp", "sounds.h", "sounds"], check=True)
    for header in ("cues.h", "markers.h"):
        shutil.copyfile(work / "out" / header, header)
