"""Exercise the legacy VQF writer via the normal pvrtex front end."""

import math
import pathlib
import re
import struct
import subprocess
import sys
import tempfile


def check_full_chain(tool, root):
    # Distinct red and opacity values make an image/mask ordering error visible.
    args = []
    for level in range(11):
        side = 1024 >> level
        rgb, mask = root / f"{level}.ppm", root / f"{level}.pgm"
        size = f"{side} {side}\n255\n".encode()
        rgb.write_bytes(b"P6\n" + size + bytes([17 * level, 0, 0]) * (side * side))
        mask.write_bytes(b"P5\n" + size + bytes([255 - 17 * level]) * (side * side))
        args.extend(["-i", str(rgb), "--alpha-plane", str(mask)])
    output = root / "chain.vqf"
    subprocess.run([tool, *args, "--vq-space", "rgb", "-m", "legacy", "-f",
                    "argb4444", "-c", "16", "-o", str(output)], check=True,
                   capture_output=True)
    blob = output.read_bytes()
    start = 12 + 16 * 8
    for level in reversed(range(11)):
        count = max(1, (1024 >> level) ** 2 // 4)
        index = blob[start]
        assert index >= 240 and blob[start:start + count] == bytes([index]) * count
        word = ((15 - level) << 12) | (level << 8)
        assert struct.unpack_from("<4H", blob, 12 + (index - 240) * 8) == (word,) * 4
        start += count
    assert start == len(blob)


def check(tool, root):
    source = root / "red.ppm"
    source.write_bytes(b"P6\n8 8\n255\n" + bytes((253, 0, 0)) * 64)
    output = root / "sample.vqf"

    def encode(*args):
        return subprocess.run(
            [tool, "-i", str(source), "-o", str(output), *args],
            capture_output=True, text=True,
        )

    result = encode("-f", "rgb565", "-c", "5", "--vq-rms")
    assert result.returncode == 0, result.stderr
    blob = output.read_bytes()
    assert blob[:12] == b"PV\x07\x04" + bytes(8)
    assert len(blob) == 12 + 64 + 16
    for value in blob[76:]:
        assert 248 <= value <= 255
        record = 12 + (value - 248) * 8
        assert blob[record:record + 8] == b"\x00\xf8" * 4
    rms = re.search(r"VQ RMS: ([\d.]+)", result.stderr)
    assert rms and abs(float(rms[1]) - math.sqrt(4 / 3)) < 1e-6

    alpha = root / "mask.pgm"
    alpha.write_bytes(b"P5\n8 8\n255\n" + bytes([0]) * 64)
    fit = ["-f", "argb4444", "-c", "8", "--alpha-plane", str(alpha),
           "--vq-space", "yiq", "--vq-color-weights", "1,.8,.7",
           "--vq-band-weights", "1,.9,.9,.75", "--vq-iterations", "5",
           "--vq-convergence", "0.1", "--vq-rms"]
    for invert in (False, True):
        result = encode(*fit, *(["--invert-alpha"] if invert else []))
        assert result.returncode == 0 and "Weighted RMS:" in result.stderr, result.stderr
        blob = output.read_bytes()
        assert blob[12:20] == struct.pack("<H", 0xff00 if invert else 0x0f00) * 4
    for extra in (["--vq-iterations", "0"], ["--vq-color-weights", "1,2"],
                  ["--vq-band-weights", "1,1,nan,1"], ["--vq-legacy-train"],
                  ["--alpha-plane", str(alpha)]):
        assert encode(*fit, *extra).returncode != 0 and output.read_bytes() == blob

    result = encode("-f", "yuv", "-c", "5", "-m", "box2")
    assert result.returncode == 0, result.stderr
    blob = output.read_bytes()
    assert blob[:12] == b"PV\x4a\x04" + bytes(8)
    assert len(blob) == 12 + 64 + 22
    assert blob[76] == 255
    assert blob[68:76] == b"\x00\xf8" * 4

    for args in [("-f", "pal4bpp"), ("-c", "small"), ("-s",)]:
        result = encode(*args)
        assert result.returncode != 0 and output.read_bytes() == blob, result.stderr


    for fmt, code in (("rgb565", 3), ("argb4444", 4), ("argb1555", 5)):
        for mips in (False, True):
            args = ["-f", fmt] + (["-m", "box2"] if mips else [])
            output = root / "sample.rawvq"
            result = encode(*args)
            assert result.returncode == 0, result.stderr
            payload = output.read_bytes()
            assert len(payload) == 2048 + (22 if mips else 16)
            output = root / "sample.kmg"
            result = encode(*args)
            assert result.returncode == 0, result.stderr
            header = struct.pack("<7I36x", 0x474D4B, 1, 1,
                                 code | 0x300 | (0x400 if mips else 0),
                                 8, 8, len(payload))
            assert output.read_bytes() == header + payload
    for args in [("-f", "pal4bpp"), ("-c", "small"), ("-s",)]:
        assert encode(*args).returncode != 0
        assert output.read_bytes() == header + payload


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        tool = str(pathlib.Path(sys.argv[1]).resolve())
        check(tool, pathlib.Path(directory))
        check_full_chain(tool, pathlib.Path(directory))
    print(f"{sys.argv[1]}: raw VQ, KMG, VQF headers, decoded RGB565, YUV tail, RMS and 11-level alpha chain passed")
