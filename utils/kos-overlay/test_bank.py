"""Directory ordering, padding and resource rejection."""
from pathlib import Path
import tempfile
import unittest

from bank import build, verify_files, write_new
from dco_pack import pack
from test_package import member
from test_plan import BASE


class BankTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        (self.root / "pixels").write_bytes(b"x" * 2050)
        self.image = dict(id=7, kind="texture", file="pixels", layout=1)
        self.recipe = dict(id=1, kind="data", file="pixels", requires=[7])

    def test_order(self):
        output = build([self.recipe, self.image], self.root, "demo")
        self.assertEqual(output["demo.bin"], (b"x" * 2050 + bytes(2046)) * 2)
        self.assertIn(b"OVL_BANK_TEXTURE, 0, 4096, 2050", output["demo.h"])
        self.assertIn(b"OVL_BANK_DATA, 4096, 4096, 2050", output["demo.h"])
        self.assertEqual(output, build([self.image, self.recipe], self.root, "demo"))

    def test_staged_bank(self):
        outputs = build([self.image], self.root, "demo")
        stage = self.root / "stage"
        write_new(stage, outputs)
        for name, offset in (("demo.bin", 0), ("demo.bin", 4095), ("demo.h", 12)):
            bad = bytearray(outputs[name])
            bad[offset] ^= 1
            (stage / name).write_bytes(bad)
            with self.assertRaisesRegex(ValueError, name):
                verify_files(stage, outputs)
            (stage / name).write_bytes(outputs[name])

    def test_block(self):
        row = dict(self.image, lz4_bytes=4)
        for data in (b"\x40abcd", b"\x40abc", b"\x30abc", b"\x50abcde"):
            (self.root / "pixels").write_bytes(data)
            if data == b"\x40abcd":
                self.assertTrue(build([row], self.root, "demo")["demo.bin"].startswith(data))
            else:
                with self.subTest(data=data), self.assertRaisesRegex(ValueError, "LZ4"):
                    build([row], self.root, "demo")

        # One literal, a seven-byte overlapping match, then five literals.
        (self.root / "pixels").write_bytes(b"\x13A\x01\x00\x50BCDEF")
        build([dict(self.image, lz4_bytes=13)], self.root, "demo")

    def test_banked_elf(self):
        package, _ = pack(member(), BASE, 8192)
        row = dict(id=1, kind="package", file="overlay")
        (self.root / "overlay").write_bytes(package)
        build([row], self.root, "demo")
        for at in (84, 128):
            bad = bytearray(package)
            bad[at] ^= 1
            (self.root / "overlay").write_bytes(bad)
            with self.subTest(at=at), self.assertRaises(ValueError):
                build([row], self.root, "demo")

    def test_banked_package(self):
        package, _ = pack(member(), BASE, 8192, compact=True)
        for compressed in (False, True):
            row = dict(id=1, kind="package", file="overlay")
            prefix = b""
            if compressed:
                row["lz4_bytes"] = len(package)
                prefix = bytes((0xf0, len(package) - 15))
            for at in (None, 0, 12, 24, 48, 84, 88, 108):
                data = bytearray(package)
                if at is not None:
                    data[at] ^= 1
                (self.root / "overlay").write_bytes(prefix + data)
                if at is None:
                    build([row], self.root, "demo")
                else:
                    with self.subTest(compressed=compressed, at=at), self.assertRaises(ValueError):
                        build([row], self.root, "demo")

    def test_reject(self):
        for rows in ([], [self.recipe], [self.image, self.image],
                     [self.recipe, dict(self.image, requires=[1])],
                     [self.image, dict(self.recipe, requires=[7, "0x7"])],
                     [dict(self.image, layout=0)], [dict(self.image, id=2**32)],
                     [dict(self.image, lz4_bytes=2**31)], [dict(self.image, file="../x")]):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                build(rows, self.root, "demo")
