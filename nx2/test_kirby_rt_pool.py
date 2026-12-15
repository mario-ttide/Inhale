"""Game-free test of nx2/kirby_rt_pool.py: the six words it hooks (the render targets' pool's size, the heap's, the
pool size's 32-bit store and load, the root allocator's most and its address space), the C
after them, the checks that leave another build or code alone, and lift.py's call.

    python -I nx2/test_kirby_rt_pool.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # (python -I leaves the script folder off)
import kirby_rt_pool

BASE = 0x80100000   # (main's base in a lifter image: any 4-aligned address)


class Image:
    """The lifter's image as EdenImage keeps it: words read from mem, from _base"""
    _base = 0x80000000

    def __init__(self, words=None):
        self.mem = bytearray(0x900000 + (BASE - self._base))
        for off, old, _ in kirby_rt_pool.SITES:
            self.put(BASE + off, old if words is None else words[off])

    def put(self, a, w):
        self.mem[a - self._base:a - self._base + 4] = w.to_bytes(4, "little")

    def word(self, a):
        return int.from_bytes(self.mem[a - self._base:a - self._base + 4], "little")


class Lifter:
    def __init__(self):
        self.after = {}


class InstallTests(unittest.TestCase):
    def test_the_hooks_and_the_image_unchanged(self):
        img, lifter = Image(), Lifter()
        before = bytes(img.mem)
        self.assertEqual(kirby_rt_pool.install(lifter, img, BASE, kirby_rt_pool.BUILD_ID), 6)
        self.assertEqual(bytes(img.mem), before)
        pool, heap = lifter.after[BASE + 0x66dce8], lifter.after[BASE + 0x661c34]
        self.assertIn("c->x[8] = kirby_rt_pool_bytes(c->x[8]);", pool)
        self.assertIn("c->x[1] = c->x[20] = kirby_rt_heap_bytes(c->x[20]);", heap)
        self.assertIn("kirby_pool_size_note(c->x[31] + 4, c->x[22]);", lifter.after[BASE + 0x844438])
        self.assertIn("c->x[2] = kirby_pool_size_wide(c->x[19] + 4, c->x[2]);", lifter.after[BASE + 0x63e834])
        self.assertIn("c->x[8] = kirby_rt_root_bytes(c->x[8]);", lifter.after[BASE + 0x664200])
        self.assertIn("c->x[3] = kirby_rt_root_bytes(c->x[3]);", lifter.after[BASE + 0x6642a8])

    def test_a_hook_already_there_is_kept(self):
        img, lifter = Image(), Lifter()
        lifter.after[BASE + 0x66dce8] = "/* another */"
        kirby_rt_pool.install(lifter, img, BASE, kirby_rt_pool.BUILD_ID)
        self.assertTrue(lifter.after[BASE + 0x66dce8].startswith("/* another */\n"))

    def test_the_words_are_the_moves(self):
        # mov w8, #0x60000000: movz (32-bit) hw 1, imm16 0x6000, rd 8
        pool = dict((o, w) for o, w, _ in kirby_rt_pool.SITES)[0x66dce8]
        self.assertEqual(pool & 0xffe00000, 0x52a00000)
        self.assertEqual(((pool >> 5) & 0xffff, pool & 31), (0x6000, 8))
        # movk w20, #0xa8f2, lsl #16: movk (32-bit) hw 1, imm16 0xa8f2, rd 20
        heap = dict((o, w) for o, w, _ in kirby_rt_pool.SITES)[0x661c34]
        self.assertEqual(heap & 0xffe00000, 0x72a00000)
        self.assertEqual(((heap >> 5) & 0xffff, heap & 31), (0xa8f2, 20))
        words = dict((o, w) for o, w, _ in kirby_rt_pool.SITES)
        # str w22, [sp, #4]: str (32-bit, unsigned offset) imm12 1 (x4), rn 31, rt 22
        self.assertEqual(words[0x844438] & 0xffc00000, 0xb9000000)
        self.assertEqual(((words[0x844438] >> 10) & 0xfff, (words[0x844438] >> 5) & 31, words[0x844438] & 31), (1, 31, 22))
        # ldr w2, [x19, #4]: ldr (32-bit, unsigned offset) imm12 1, rn 19, rt 2
        self.assertEqual(words[0x63e834] & 0xffc00000, 0xb9400000)
        self.assertEqual(((words[0x63e834] >> 10) & 0xfff, (words[0x63e834] >> 5) & 31, words[0x63e834] & 31), (1, 19, 2))
        # movk x8, #2, lsl #32: movk (64-bit) hw 2, imm16 2, rd 8
        self.assertEqual(words[0x664200] & 0xffe00000, 0xf2c00000)
        self.assertEqual(((words[0x664200] >> 5) & 0xffff, words[0x664200] & 31), (2, 8))
        # mov x3, #0x500000000: movz (64-bit) hw 2, imm16 5, rd 3
        self.assertEqual(words[0x6642a8] & 0xffe00000, 0xd2c00000)
        self.assertEqual(((words[0x6642a8] >> 5) & 0xffff, words[0x6642a8] & 31), (5, 3))

    def test_another_build_is_left_alone(self):
        img, lifter = Image(), Lifter()
        self.assertEqual(kirby_rt_pool.install(lifter, img, BASE, "another build"), 0)
        self.assertEqual(lifter.after, {})

    def test_each_word_checked(self):
        for off, old, _ in kirby_rt_pool.SITES:
            words = {o: w for o, w, _ in kirby_rt_pool.SITES}
            words[off] = old ^ 0x20
            lifter = Lifter()
            self.assertEqual(kirby_rt_pool.install(lifter, Image(words), BASE, kirby_rt_pool.BUILD_ID), 0)
            self.assertEqual(lifter.after, {}, "no hook when one word does not match")

    def test_lift_calls_it_for_the_standalone_build(self):
        lift = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "lift.py"), encoding="utf-8").read()
        self.assertLess(lift.index("kirby_rt_pool.install("), lift.index("discover.discover(L, "))

    def test_the_host_defines_them(self):
        res = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "host", "kirby_res.c"),
                   encoding="utf-8").read()
        self.assertIn("uint64_t kirby_rt_pool_bytes(uint64_t game) {", res)
        self.assertIn("uint64_t kirby_rt_heap_bytes(uint64_t game) {", res)
        self.assertIn("uint64_t kirby_rt_root_bytes(uint64_t game) {", res)
        self.assertIn("void kirby_pool_size_note(uint64_t at, uint64_t size) {", res)
        self.assertIn("uint64_t kirby_pool_size_wide(uint64_t at, uint64_t word) {", res)


if __name__ == "__main__":
    unittest.main()
