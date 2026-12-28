"""Tests for the colour correction curve in rsx_colorfix.h."""

import math
import unittest


def colorfix_curve(c: float, brightness: float, contrast: float) -> float:
    """Apply brightness (B) and contrast (K) to a single channel c in [0, 1]."""
    c = (c ** (1.0 / brightness)) if c > 0.0 else 0.0
    if c < 0.5:
        c = 0.5 * ((2.0 * c) ** contrast) if c > 0.0 else 0.0
    else:
        c = (1.0 - 0.5 * ((2.0 * (1.0 - c)) ** contrast)) if c < 1.0 else 1.0
    return c


def colorfix_sat(rgb: tuple[float, float, float], sat: float) -> tuple[float, float, float]:
    """Apply saturation (S) using Rec.709 luma, clamped to [0, 1]."""
    g = 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2]
    return tuple(max(0.0, min(1.0, g + (v - g) * sat)) for v in rgb)


def ign_dither(x: int, y: int) -> float:
    """Deterministic position-based dither offset from rsx_colorfix.h."""
    dot = x * 0.06711056 + y * 0.00583715
    n = math.modf(52.9829189 * math.modf(dot)[0])[0]
    return (n - 0.5) / 255.0


class TestColorfixCurve(unittest.TestCase):
    VALUES = (0.5, 0.8, 1.0, 1.2, 1.5)

    def test_endpoints_and_monotonicity(self):
        for b in self.VALUES:
            for k in self.VALUES:
                with self.subTest(B=b, K=k):
                    self.assertEqual(colorfix_curve(0.0, b, k), 0.0)
                    self.assertEqual(colorfix_curve(1.0, b, k), 1.0)
                    prev = -1.0
                    prev_q = -1
                    for level in range(256):
                        val = colorfix_curve(level / 255.0, b, k)
                        self.assertGreaterEqual(val, 0.0)
                        self.assertLessEqual(val, 1.0)
                        self.assertGreater(val, prev)
                        q = int(round(val * 255.0))
                        self.assertGreaterEqual(q, prev_q)
                        prev = val
                        prev_q = q

    def test_identity_at_100_100(self):
        for level in range(256):
            val = colorfix_curve(level / 255.0, 1.0, 1.0)
            self.assertAlmostEqual(val, level / 255.0, places=12)
            self.assertEqual(int(round(val * 255.0)), level)

    def test_saturation_endpoints_and_identity(self):
        for s in self.VALUES:
            self.assertEqual(colorfix_sat((0.0, 0.0, 0.0), s), (0.0, 0.0, 0.0))
            self.assertEqual(colorfix_sat((1.0, 1.0, 1.0), s), (1.0, 1.0, 1.0))
        sample = (0.2, 0.5, 0.8)
        out = colorfix_sat(sample, 1.0)
        for a, b in zip(sample, out):
            self.assertAlmostEqual(a, b, places=12)

    def test_dither_bounds(self):
        limit = 1.0 / 510.0 + 1e-12
        for y in range(64):
            for x in range(64):
                d = ign_dither(x, y)
                self.assertLessEqual(abs(d), limit)


if __name__ == "__main__":
    unittest.main()
