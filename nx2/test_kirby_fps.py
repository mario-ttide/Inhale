"""Game-free test of nx2/kirby_fps.py: the twelve frame-period constants and the step's scvtf it hooks, the words it
expects there (decoded back to the instructions the game has), and the checks that leave another build or code alone.

    python -I nx2/test_kirby_fps.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # (python -I leaves the script folder off)
import kirby_fps

BASE = 0x80100000


class Image:
    def __init__(self, words=None):
        self.words = dict(words if words is not None else {off: old for off, old, _ in kirby_fps.sites()})

    def word(self, a):
        return self.words.get(a - BASE, 0)


class Lifter:
    def __init__(self, after=None):
        self.after = dict(after or {})


def movk(word):
    """(64-bit, register, imm16, shift) of a movk word"""
    assert word & 0x7f800000 == 0x72800000, hex(word)
    return word >> 31, word & 31, (word >> 5) & 0xffff, ((word >> 21) & 3) * 16


class KirbyFps(unittest.TestCase):
    def test_words(self):
        # (each pair's movk completes 0xfe502a, the period in ns, in a w register, or its negative in an x register)
        for off, reg, word in kirby_fps.PERIODS:
            x, rd, imm, shift = movk(word)
            self.assertEqual((rd, shift), (reg, 16))
            self.assertEqual(imm, 0xff01 if x else 0xfe)
        # (mov w, #0x502a then movk #0xfe, lsl 16: the period; mov x, #-0x502a then movk #0xff01, lsl 16: its negative)
        self.assertEqual((0xfe << 16) | 0x502a, 16666666)
        self.assertEqual(((0xffff << 48) | (0xffff << 32) | (0xff01 << 16) | (~0x502a + 1 & 0xffff)) - (1 << 64), -16666666)
        self.assertEqual(sum(1 for _, _, w in kirby_fps.PERIODS if w >> 31), 4)
        self.assertEqual(kirby_fps.STEP, (0x659374, 0x1e220100))   # (scvtf s0, w8)

    def test_hooks(self):
        L = Lifter({BASE + 0x659288: "/* other */"})
        self.assertEqual(kirby_fps.install(L, Image(), BASE, kirby_fps.BUILD_ID), 13)
        self.assertTrue(L.after[BASE + 0x659288].startswith("/* other */\n"))   # (another hook kept, this one after it)
        for off, reg, _ in kirby_fps.PERIODS:
            self.assertIn("c->x[%d] = kirby_fps_period(c->x[19], c->x[%d]);" % (reg, reg), L.after[BASE + off])
        self.assertIn("kirby_fps_step(c->x[19], c->vreg[0]);", L.after[BASE + 0x659374])

    def test_other_build(self):
        L = Lifter()
        self.assertEqual(kirby_fps.install(L, Image(), BASE, "0" * 40), 0)
        self.assertEqual(L.after, {})

    def test_other_code(self):
        for off, _, _ in kirby_fps.sites():
            words = {o: w for o, w, _ in kirby_fps.sites()}
            words[off] ^= 1
            L = Lifter()
            self.assertEqual(kirby_fps.install(L, Image(words), BASE, kirby_fps.BUILD_ID), 0)
            self.assertEqual(L.after, {})


if __name__ == "__main__":
    unittest.main()
