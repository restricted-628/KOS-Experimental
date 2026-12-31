"""Small, media-free tests of the SFD authoring choices."""
import unittest

from sfdadapt import END, GROUP, PICTURE, SEQUENCE, feedback, groups, select


def gop(index, size, pictures=30, rate=5625):
    prefix = b'size' + ((rate << 6) | 32).to_bytes(3, 'big') + bytes(11)
    header = SEQUENCE + prefix + GROUP + bytes([0, 0, index, 64])
    return header + (PICTURE + b'\x00\x0f' + b'x' * size) * pictures


class Selection(unittest.TestCase):
    def test_selection(self):
        detail = gop(0, 8) + gop(1, 8) + gop(2, 4, 8)
        light = gop(0, 2) + gop(1, 2, rate=4975) + gop(2, 6, 8)
        log = 'SFD COST 0 3\nSFD COST 1 5\nSFD COST 2 2\nSFD PROFILE 68 10\nQUEUE PASS'
        self.assertEqual(select(detail + END, light, log, 3),
                         gop(0, 8) + gop(1, 2) + gop(2, 4, 8) + END)

    def test_fractional_bin(self):
        log = 'SFD COST 0 2\nSFD COST 1 8\nSFD PROFILE 60 10\nQUEUE PASS'
        a = gop(0, 8, 40) + gop(1, 8, 20)
        b = gop(0, 2, 40) + gop(1, 2, 20)
        self.assertEqual(select(a, b, log, 4), gop(0, 8, 40) + gop(1, 2, 20) + END)

    def test_reject(self):
        log = 'SFD COST 0 1\nSFD PROFILE 30 1\nQUEUE PASS'
        for bad in (log[:-1], log + '\n' + log, log.replace('0 1', '0 2', 1)):
            with self.assertRaises(ValueError):
                feedback(bad, 30)
        with self.assertRaises(ValueError):
            select(gop(0, 1), gop(1, 1), log, 1)
        with self.assertRaises(ValueError):
            select(gop(0, 1), gop(0, 1, rate=5800), log, 1)
        with self.assertRaises(ValueError):
            list(groups(gop(0, 1).replace(b'@', b'\0')))


if __name__ == '__main__':
    unittest.main()
