"""Game-free test of host/kirby_lod.c (the Graphics tab's Draw distance) and its row.

kirby_lod_rewrite and what it calls are cut from the source and compiled alone. Stage files are made here as the game's
are (a u32, the size unpacked, then an LZ4 frame of a YAML XBIN map, docs/design.md "Draw distance"), packed by a small
LZ4 encoder of this test's own, with matches that reach across the four floats and overlap themselves, and then:

  - at x2, x4 and x8 the four distances (and the far cull's three where the map has them) are multiplied and every other byte is the same; the frame's header is the
    file's own and its blocks are stored (the high bit of each size), the size before it unchanged;
  - a file of two blocks (past the frame's 64 KB block size) is read and written as two;
  - a frame with a block checksum or a content checksum, a dictionary, not an LZ4 frame, a block cut short, a match
    reaching before the start, a map without one of the keys or with one not a float: nothing written;

and the source around it: nn_fs.c's OpenFile calls kirby_lod_redirect for reads after the overlay, the renderer answers
option 1006 from the row, the row is this game's (kirby_row), four choices from the game's, 0 by default, applies at the
next area, locked by HOS_KIRBY_LOD at 0 to 3 alone (locked_by, cut and compiled), and the ini key is known.

    python -I tests/test_kirby_lod.py --cxx clang++
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import between, block

KEYS = ("ActorFadeStartDistance", "ActorCullingStartDistance", "DecorFadeStartDistance", "DecorCullingStartDistance")
FAR = ("FarDistCullingDist", "FarDistFadeRangeMin", "FarDistFadeRangeMax")   # (some stages only)

FIXTURE = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SOURCE */

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb");
    static uint8_t in[1 << 21];
    const size_t n = fread(in, 1, sizeof in, f);
    fclose(f);
    uint8_t *out;
    const char *why;
    float v[7];
    const size_t len = kirby_lod_rewrite(in, n, atoi(argv[3]), &out, &why, v);
    if (!len) { printf("left: %s\n", why); return 0; }
    for (int k = 0; k < 7; k++) printf("%g ", v[k]);
    f = fopen(argv[2], "wb");
    fwrite(out, 1, len, f);
    fclose(f);
    free(out);
    printf("written\n");
    return 0;
}
'''

LOCK_FIXTURE = r'''
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "gpu/vk/compat/inhale_env.h"
namespace {
/* SOURCE */
}
int main(int, char **argv) { const char *s = locked_by(argv[1]); std::printf("%s\n", s ? "locked" : "free"); }
'''


def yaml_map(entries, pad=0):
    """A YAML XBIN as the stage files hold one: entries (key, type, u32 value), keys sorted, pad bytes of filler after"""
    entries = sorted(entries)
    n = len(entries)
    table = 0x2c
    values = table + 8 * n
    keys = values + 16 * n
    key_at, k = [], keys
    for key, _, _ in entries:
        key_at.append(k)
        k += (4 + len(key) + 1 + 3) & ~3
    size = k + pad
    d = bytearray(size)
    d[0:4] = b"XBIN"
    struct.pack_into("<HHI", d, 4, 0x1234, 5, size)
    d[0x18:0x1c] = b"YAML"
    struct.pack_into("<I", d, 0x28, n)
    for i, (key, typ, value) in enumerate(entries):
        p = table + 8 * i
        v = values + 16 * i
        struct.pack_into("<II", d, p, key_at[i] - p, v - (p + 4))
        struct.pack_into("<IIII", d, v, typ, 0, value, 0)
        struct.pack_into("<I", d, key_at[i], len(key))
        d[key_at[i] + 4:key_at[i] + 4 + len(key)] = key.encode()
    for i in range(pad):
        d[k + i] = (i * 7 // 13) & 0xff   # (runs and repeats: matches, overlapping ones too)
    return bytes(d)


def f32(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def lz4_block(data):
    """A greedy LZ4 block encoder: matches of 4 or more from a table of the last place of each 4 bytes"""
    out, i, lit, last = bytearray(), 0, 0, {}
    end = len(data) - 12   # (the format's last 12 bytes are literals: the last match ends 5 before the end)

    def length(n):
        while n >= 255:
            out.append(255)
            n -= 255
        out.append(n)

    while i < end:
        key = data[i:i + 4]
        at = last.get(key)
        last[key] = i
        if at is None or i - at > 65535:
            i += 1
            continue
        m = 4
        while i + m < len(data) - 5 and data[at + m] == data[i + m]:
            m += 1
        literals = data[lit:i]
        out.append(min(len(literals), 15) << 4 | min(m - 4, 15))
        if len(literals) >= 15:
            length(len(literals) - 15)
        out += literals
        out += struct.pack("<H", i - at)
        if m - 4 >= 15:
            length(m - 4 - 15)
        i += m
        lit = i
    literals = data[lit:]
    out.append(min(len(literals), 15) << 4)
    if len(literals) >= 15:
        length(len(literals) - 15)
    out += literals
    return bytes(out)


HEADER_64K = bytes([0x04, 0x22, 0x4D, 0x18, 0x60, 0x40, 0x82])   # (the stage files' own: independent blocks, no checksums)


def stage_file(data, header=HEADER_64K, block=65536):
    frame = bytearray(header)
    for at in range(0, len(data), block):
        b = lz4_block(data[at:at + block])
        frame += struct.pack("<I", len(b)) + b
    frame += struct.pack("<I", 0)
    return struct.pack("<I", len(data)) + bytes(frame)


def unpack(blob):
    """The file's bytes unpacked by this test's own reading of the format (stored and packed blocks)"""
    i = 4 + 7
    out = bytearray()
    while True:
        b = struct.unpack_from("<I", blob, i)[0]
        i += 4
        if not b:
            break
        n = b & 0x7fffffff
        chunk = blob[i:i + n]
        i += n
        if b & 0x80000000:
            out += chunk
            continue
        base, j = len(out), 0
        while j < n:
            t = chunk[j]; j += 1
            lit = t >> 4
            if lit == 15:
                while True:
                    lit += chunk[j]; j += 1
                    if chunk[j - 1] != 255:
                        break
            out += chunk[j:j + lit]; j += lit
            if j >= n:
                break
            back = chunk[j] | chunk[j + 1] << 8; j += 2
            m = t & 15
            if m == 15:
                while True:
                    m += chunk[j]; j += 1
                    if chunk[j - 1] != 255:
                        break
            for _ in range(m + 4):
                out.append(out[-back])
    return bytes(out), i


def check_source():
    fs = (ROOT / "host/nn_fs.c").read_text(encoding="utf-8")
    opn = block(fs, "HLE(_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci) {")
    ov = opn.index("if (!want_write) fs_overlay_path(g, path, sizeof path);")
    assert opn.index("if (!want_write) kirby_lod_redirect(g, path, sizeof path);") > ov, \
        "OpenFile: the Draw distance's copy is served for reads, after the overlay (which a test run sets)"
    api = (ROOT / "gpu/vk/vk_api.h").read_text(encoding="utf-8")
    assert "enum { HOS_OPT_KIRBY_LOD = 1006 };" in api
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    assert "if (id == HOS_OPT_KIRBY_LOD) return opts.kirby_lod;" in replay, "the renderer no longer answers the option"
    rows = (ROOT / "gpu/vk/menu/kirby_env_rows.cpp").read_text(encoding="utf-8")
    row = between(rows, '.key = "kirby_draw_distance",', 'menu::after("kirby_keep_speed")')
    assert ".value = &opts.kirby_lod," in row and ".lo = 0, .hi = 3," in row, row
    assert '.choices = {"The game\'s", "2x", "4x", "8x"},' in row, row
    assert ".restart" not in row and ".preset_exempt = true," in row and "Applies \"\n" in row and "\"when the next area loads." in row, row
    assert 'locked_by("HOS_KIRBY_LOD")' in row, row
    assert "int kirby_lod = 0;" in (ROOT / "gpu/vk/vk_menu.h").read_text(encoding="utf-8"), "the game's by default"
    menu = (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    assert "r.value == &opts.kirby_lod" in block(menu, "bool kirby_row(const Row& r) {"), \
        "kirby_row: the Draw distance row must hide while the other game runs"
    keys = (ROOT / "tests/test_menu_ini_keys.py").read_text(encoding="utf-8")
    assert '"kirby_draw_distance": "&opts.kirby_lod",' in keys
    return (ROOT / "host/kirby_lod.c").read_text(encoding="utf-8"), rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    lod, rows = check_source()
    cut = "\n".join([
        between(lod, "static const char *const lod_keys[7]", ";\n") + ";",
        between(lod, "#define LOD_MAX_FILE", "\n"),
        between(lod, "static uint32_t rd32(", "\n"),
        between(lod, "static void wr32(", "\n"),
        block(lod, "static int64_t lz4_block("),
        block(lod, "static int64_t yaml_float("),
        block(lod, "size_t kirby_lod_rewrite("),
    ])
    game = [(KEYS[0], 3, f32(80)), (KEYS[1], 3, f32(90)), (KEYS[2], 3, f32(165)), (KEYS[3], 3, f32(175)),
            ("Dist", 3, f32(12.5)), ("IsUseLodCulling", 4, 0), ("DecorPartsObjCountMax", 1, 4096)]
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        src = tmp / "lod.c"
        src.write_text(FIXTURE.replace("/* SOURCE */", cut), encoding="utf-8")
        exe = tmp / "lod"
        subprocess.run([args.cxx, "-std=c11", "-Wall", "-Werror", "-x", "c", str(src), "-o", str(exe)], check=True)

        def run(blob, scale):
            (tmp / "in.cmp").write_bytes(blob)
            out = subprocess.run([str(exe), str(tmp / "in.cmp"), str(tmp / "out.cmp"), str(scale)], capture_output=True,
                                 text=True, check=True).stdout.strip()
            return ((tmp / "out.cmp").read_bytes(), out[:-len("written")]) if out.endswith("written") else out

        far = game + [(FAR[0], 3, f32(250)), (FAR[1], 3, f32(245)), (FAR[2], 3, f32(250)), ("IsEnableFarDistCulling", 4, 1)]
        for entries, pad, blocks in ((game, 600, 1), (game, 70000, 2), (far, 600, 1)):
            data = yaml_map(entries, pad)
            blob = stage_file(data)
            assert unpack(blob)[0] == data, "the test's own encoder"
            for scale in (2, 4, 8):
                out = run(blob, scale)
                assert isinstance(out, tuple), out
                out, shipped = out
                has_far = entries is far
                assert shipped.split() == ["80", "90", "165", "175"] + (["250", "245", "250"] if has_far else ["-1"] * 3), \
                    shipped
                assert out[:4] == blob[:4] and out[4:11] == HEADER_64K, "the size and the frame's header are the game's"
                got, end = unpack(out)
                assert end == len(out), "the end mark ends the file"
                assert len(got) == len(data)
                sizes, i = [], 11
                while struct.unpack_from("<I", out, i)[0]:
                    b = struct.unpack_from("<I", out, i)[0]
                    sizes.append(b)
                    i += 4 + (b & 0x7fffffff)
                assert len(sizes) == blocks and all(b & 0x80000000 for b in sizes), sizes
                want = bytearray(data)
                scaled = list(zip(KEYS, (80, 90, 165, 175))) + (list(zip(FAR, (250, 245, 250))) if has_far else [])
                for k, v in scaled:
                    key = data.index(k.encode() + b"\0")   # (its value: the map's 16 bytes for it, 8 in)
                    entry = [i for i, e in enumerate(sorted(entries)) if e[0] == k][0]
                    at = 0x2c + 8 * len(entries) + 16 * entry + 8
                    assert struct.unpack_from("<f", data, at)[0] == v and key > at
                    struct.pack_into("<f", want, at, v * scale)
                assert got == bytes(want), "the distances times the scale, and nothing else"
        data = yaml_map(game, 600)
        blob = stage_file(data)
        bad = {
            "a block checksum": stage_file(data, bytes([0x04, 0x22, 0x4D, 0x18, 0x70, 0x40, 0x00])),
            "a content checksum": stage_file(data, bytes([0x04, 0x22, 0x4D, 0x18, 0x64, 0x40, 0x00])),
            "a dictionary": stage_file(data, bytes([0x04, 0x22, 0x4D, 0x18, 0x61, 0x40, 0, 0, 0, 0, 0x00])),
            "not a frame": b"\x00" * 64,
            "cut short": blob[:len(blob) // 2],
            "a match before the start": struct.pack("<I", 8) + HEADER_64K + struct.pack("<I", 4) +
                                         bytes([0x10, 0x41, 0x05, 0x00]) + struct.pack("<I", 0),
            "no key": stage_file(yaml_map([e for e in game if e[0] != KEYS[2]], 600)),
            "a key not a float": stage_file(yaml_map([(KEYS[1], 1, 90) if e[0] == KEYS[1] else e for e in game], 600)),
            "another magic": stage_file(b"XBIM" + data[4:]),
        }
        for what, b in bad.items():
            out = run(b, 4)
            assert isinstance(out, str) and out.startswith("left: "), (what, out)
        out = run(stage_file(yaml_map([(FAR[0], 1, 250) if e[0] == FAR[0] else e for e in far], 600)), 2)
        assert isinstance(out, tuple) and out[1].split()[4] == "-1", "a far key not a float is left, the rest scaled"
        src = tmp / "lock.cpp"
        caps = between(rows, "constexpr int kFpsCaps[]", "\n") + "\n" if "constexpr int kFpsCaps[]" in rows else ""   # (frame rates' table, where locked_by reads it)
        src.write_text(LOCK_FIXTURE.replace("/* SOURCE */", caps + block(rows, "const char* locked_by(const char* name) {")),
                       encoding="utf-8")
        exe = tmp / "lock"
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Werror", "-I", str(ROOT), str(src), "-o", str(exe)], check=True)
        clean = {k: v for k, v in os.environ.items() if k != "HOS_KIRBY_LOD"}
        for value, state in ((None, "free"), ("0", "locked"), ("3", "locked"), ("4", "free"), ("x", "free")):
            env = dict(clean) if value is None else dict(clean, HOS_KIRBY_LOD=value)
            out = subprocess.run([str(exe), "HOS_KIRBY_LOD"], capture_output=True, text=True, env=env)
            assert out.stdout.strip() == state, (value, out.stdout, out.stderr)
    print("test_kirby_lod: ok")


if __name__ == "__main__":
    main()
