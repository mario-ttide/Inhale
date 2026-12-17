"""Game-free test of nx2/kirby_far.py: the hooks after the four distance compares and the level store, what clearing N
means for the branch after each compare, and the checks that leave another build or code alone.

    python -I nx2/test_kirby_far.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # (python -I leaves the script folder off)
import kirby_far

BASE = 0x80100000   # (main's base in a lifter image: any 4-aligned address)
# The game's branch after each compare (main+off+4): b.pl 0x8e2168, b.pl 0x8e21e0, b.mi 0x8e20ec, b.pl 0x8e2228
BRANCHES = {0x8e215c: (0x54000065, 0x8e2168), 0x8e2180: (0x54000305, 0x8e21e0),
            0x8e21a0: (0x54fffa64, 0x8e20ec), 0x8e21f4: (0x540001a5, 0x8e2228)}
PL, MI = 5, 4


class Image:
    def __init__(self, words=None):
        self.words = dict(words if words is not None else {off: old for off, old, _ in kirby_far.sites()})

    def word(self, a):
        return self.words.get(a - BASE, 0)


class Lifter:
    def __init__(self, after=None):
        self.after = dict(after or {})


def branch(word, off):
    imm = (word >> 5) & 0x7ffff
    imm -= (imm & 0x40000) << 1
    return word & 0xf, off + 4 * imm


def taken(cond, n):
    """b.pl / b.mi with only N known (the compares' C sets all four flags; these branches read N alone)"""
    return (not n) if cond == PL else bool(n)


class InstallTests(unittest.TestCase):
    def test_hooks_at_the_compares_and_the_level_store(self):
        L = Lifter()
        self.assertEqual(kirby_far.install(L, Image(), BASE, kirby_far.BUILD_ID), 5)
        self.assertEqual(sorted(L.after), sorted(BASE + off for off in (0x8e2158, 0x8e217c, 0x8e219c, 0x8e21f0, 0x8e2314)))
        reach = {off: r for off, _, r in kirby_far.COMPARES}
        self.assertEqual(reach, {0x8e2158: 2, 0x8e217c: 1, 0x8e219c: 1, 0x8e21f0: 1})
        for off, r in reach.items():
            text = L.after[BASE + off]
            self.assertIn("if (kirby_far_reach >= %d) c->n = 0;" % r, text)
            self.assertNotIn("c->x[", text)
        self.assertIn("if (kirby_far_log_on) kirby_far_level((uint32_t)c->x[24]);", L.after[BASE + 0x8e2314])

    def test_clearing_n_takes_the_near_answer(self):
        # Each compare's next instruction is the branch, and with N clear it goes the "not past this step" way: to the
        # next step's test or the near path, never to a level of its own
        near = {0x8e215c: True, 0x8e2180: True, 0x8e21a0: False, 0x8e21f4: True}   # (taken means near for b.pl)
        for off, (word, target) in BRANCHES.items():
            self.assertEqual(word >> 24, 0x54)
            cond, to = branch(word, off)
            self.assertEqual(to, target)
            self.assertIn(off - 4, {o for o, _, _ in kirby_far.COMPARES})
            self.assertEqual(taken(cond, 0), near[off], hex(off))
            self.assertEqual(taken(cond, 1), not near[off], hex(off))

    def test_spliced_after_what_is_there(self):
        pc = BASE + 0x8e2158
        L = Lifter({pc: "/* before */"})
        kirby_far.install(L, Image(), BASE, kirby_far.BUILD_ID)
        self.assertTrue(L.after[pc].startswith("/* before */\n"))

    def test_another_build_is_left_alone(self):
        L = Lifter()
        self.assertEqual(kirby_far.install(L, Image(), BASE, "another build"), 0)
        self.assertEqual(L.after, {})

    def test_each_changed_word_is_left_alone(self):
        for off, old, _ in kirby_far.sites():
            words = {o: w for o, w, _ in kirby_far.sites()}
            words[off] = old ^ 0x20
            L = Lifter()
            self.assertEqual(kirby_far.install(L, Image(words), BASE, kirby_far.BUILD_ID), 0)
            self.assertEqual(L.after, {}, "no site changes when one does not match")

    def test_lift_calls_it_for_the_standalone_build(self):
        lift = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "lift.py"), encoding="utf-8").read()
        self.assertIn("kirby_far.install(L, img, ", lift)
        self.assertLess(lift.index("kirby_far.install("), lift.index("discover.discover(L, "))


if __name__ == "__main__":
    unittest.main()
