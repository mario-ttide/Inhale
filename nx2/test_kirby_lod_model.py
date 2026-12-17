"""Game-free test of nx2/kirby_lod_model.py: the hooks after the two mesh choices, that they set the register the next
instruction reads, and the checks that leave another build or code alone.

    python -I nx2/test_kirby_lod_model.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # (python -I leaves the script folder off)
import kirby_lod_model

BASE = 0x80100000   # (main's base in a lifter image: any 4-aligned address)
# The instruction after each choice and the register it reads the mesh from:
#   main+0x5ae818 mov w11, #0x38 then main+0x5ae820 smaddl x0, w10, w11, x9 (0x9b2b2540: Rn 10)
#   main+0x82e858 cmp w21, #2, then main+0x82e86c sxtw x20, w8 and main+0x82e89c smaddl x0, w20, w9, x8
READS = {0x5ae814: 0x9b2b2540}


def csel(word):
    """(Rd, Rn, Rm) of a 32-bit csel"""
    assert word & 0xffe00c00 == 0x1a800000, hex(word)
    return word & 0x1f, (word >> 5) & 0x1f, (word >> 16) & 0x1f


class Image:
    def __init__(self, words=None):
        self.words = dict(words if words is not None else {off: old for off, old, _ in kirby_lod_model.sites()})

    def word(self, a):
        return self.words.get(a - BASE, 0)


class Lifter:
    def __init__(self, after=None):
        self.after = dict(after or {})


class InstallTests(unittest.TestCase):
    def test_hooks_after_the_two_choices(self):
        L = Lifter()
        self.assertEqual(kirby_lod_model.install(L, Image(), BASE, kirby_lod_model.BUILD_ID), 2)
        self.assertEqual(sorted(L.after), [BASE + 0x5ae814, BASE + 0x82e854])
        for off, old, reg, site in kirby_lod_model.SITES:
            text = L.after[BASE + off]
            self.assertIn("if (kirby_lod_model_full) c->x[%d] = 0;" % reg, text)
            self.assertIn("kirby_lod_model_level(%d, (uint32_t)c->x[%d])" % (site, reg), text)
            self.assertLess(text.index("kirby_lod_model_level("), text.index("= 0;"), "counted before it is cleared")

    def test_the_register_is_the_one_each_csel_writes(self):
        for off, old, reg, _ in kirby_lod_model.SITES:
            self.assertEqual(csel(old)[0], reg, hex(off))
        # and the shape's draw reads that register next, as the mesh index of smaddl
        self.assertEqual((READS[0x5ae814] >> 16) & 0x1f, 11)
        self.assertEqual((READS[0x5ae814] >> 5) & 0x1f, 10)

    def test_spliced_after_what_is_there(self):
        pc = BASE + 0x5ae814
        L = Lifter({pc: "/* before */"})
        kirby_lod_model.install(L, Image(), BASE, kirby_lod_model.BUILD_ID)
        self.assertTrue(L.after[pc].startswith("/* before */\n"))

    def test_another_build_is_left_alone(self):
        L = Lifter()
        self.assertEqual(kirby_lod_model.install(L, Image(), BASE, "another build"), 0)
        self.assertEqual(L.after, {})

    def test_each_changed_word_is_left_alone(self):
        for off, old, _ in kirby_lod_model.sites():
            words = {o: w for o, w, _ in kirby_lod_model.sites()}
            words[off] = old ^ 0x20
            L = Lifter()
            self.assertEqual(kirby_lod_model.install(L, Image(words), BASE, kirby_lod_model.BUILD_ID), 0)
            self.assertEqual(L.after, {}, "no site changes when one does not match")

    def test_lift_calls_it_for_the_standalone_build(self):
        lift = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "lift.py"), encoding="utf-8").read()
        self.assertIn("kirby_lod_model.install(L, img, ", lift)
        self.assertLess(lift.index("kirby_lod_model.install("), lift.index("discover.discover(L, "))


if __name__ == "__main__":
    unittest.main()
