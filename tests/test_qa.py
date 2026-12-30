"""Self-checks for the QA generator and the isolated threshold experiment."""
import itertools
import unittest

from bench.qa import PROFILES, matrix
from bench.thresholds import dedicated


class MatrixTests(unittest.TestCase):
    def test_factorial(self):
        cases = list(matrix())
        expected = {"-".join(p) for p in itertools.product(
            ("2", "3", "5", "9", "16"), ("small", "standard", "mixed"),
            ("light", "half", "last", "full"), PROFILES)}
        self.assertEqual(len(cases), 315)
        self.assertEqual({name for name, _, _ in cases if not name.startswith("edge")}, expected)
        for name, slots, counts in cases:
            with self.subTest(name=name):
                self.assertGreater(min(counts.values()), 0)
                self.assertLessEqual(sum(counts.values()), sum(slots))
                if "-full-" in name:
                    self.assertEqual(sum(counts.values()), sum(slots))
                if "-last-" in name:
                    self.assertEqual(sum(counts.values()), sum(slots) - 1)
                if name.startswith("edge"):
                    self.assertEqual(counts["Weapons"], slots[0] + int(name.split("-", 2)[2]))

    def test_threshold_boundaries(self):
        for cap, (start, stop) in itertools.product((8, 16, 24, 32, 40), ((25, 10), (50, 25))):
            up, down = (cap * start + 99) // 100, cap * stop // 100
            for n in (up - 1, up, up + 1):
                self.assertEqual(dedicated(False, n, cap, 1, start, stop), n >= up)
            for n in (max(0, down - 1), down, down + 1):
                self.assertEqual(dedicated(True, n, cap, 1, start, stop), n > down)
            self.assertTrue(dedicated(False, 1, cap, cap, start, stop))
            self.assertFalse(dedicated(True, 0, cap, cap, start, stop))
