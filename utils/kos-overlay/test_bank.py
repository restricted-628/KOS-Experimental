"""Directory ordering, padding and resource rejection."""
from pathlib import Path
import tempfile
import unittest

from bank import build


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

    def test_reject(self):
        for rows in ([], [self.recipe], [self.image, self.image],
                     [self.recipe, dict(self.image, requires=[1])],
                     [self.image, dict(self.recipe, requires=[7, "0x7"])],
                     [dict(self.image, layout=0)], [dict(self.image, id=2**32)],
                     [dict(self.image, lz4_bytes=2**31)], [dict(self.image, file="../x")]):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                build(rows, self.root, "demo")
