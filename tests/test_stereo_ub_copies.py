"""Stereoscopic 3D's second eye makes a recording's patched copy of a camera uniform range once (gpu/vk/vk_draw.cpp).

In Downtown Grassland with stereo 3D on the frame rate fell to 30 with the CPU and GPU mostly idle: the second eye's replay
spent 22 ms a frame building descriptors. Every binding of a range that holds the camera was read again and searched for the
camera where it had been copied, in the upload stream's mapping, which may be write-combined: a read across the bus for every
word, 175 us for a block of 0x250 bytes. This cuts the second eye's branch of the uniform binding out of vk_draw.cpp and its
table of copies (stereo_ub_slot), compiles them with stand-ins and checks that:
  - a range bound again in the same recording, with the same captures in view, is given the first copy: read and patched once;
  - another recording, or other captures in view, make a copy of their own;
  - a range an update of the stream overlays is copied and patched at every binding, as before (its bytes may differ);
  - the camera is searched and patched outside the stream's mapping, and the stream gets the patched bytes.
python -I -B tests/test_stereo_ub_copies.py [--cxx c++] [--source gpu/vk/vk_draw.cpp]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (tests/srccut.py: python -I leaves this folder off the path)
from srccut import between, block   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]

HARNESS = r"""
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
typedef struct VkBuffer_T* VkBuffer;
#define VK_NULL_HANDLE nullptr
#define TLS_OBJECT(name, T) T& name() { static thread_local T v; return v; }
struct Rec { uint8_t* mapped; VkBuffer stream; uint64_t used = 0, ub_snap_epoch = 1; };
Rec* cur;
struct BI { VkBuffer buffer; uint64_t offset, range; };
struct Ubo { uint64_t addr; };
int reads, patches, patched_in_mapping;
uint64_t view_now = 7, overlay_at = UINT64_MAX;
const uint8_t kMark = 0xC5;
namespace kirby_stereo {
bool second_eye() { return true; }
bool wants_patch(uint64_t, uint64_t) { return true; }
bool patch_ubo(uint8_t* data, uint64_t n) {
    patches++;
    if (data >= cur->mapped && data < cur->mapped + (1 << 20)) patched_in_mapping++;
    std::memset(data, kMark, n);
    return true;
}
}
bool stream_reserve(uint64_t, uint64_t) { return true; }
uint64_t stream_alloc(uint64_t n, uint64_t align) {
    const uint64_t at = (cur->used + align - 1) & ~(align - 1);
    cur->used = at + n;
    return at;
}
uint64_t ub_overlay(uint64_t, uint64_t n, uint8_t*, uint64_t (*)(uint64_t, uint64_t), uint64_t align) {
    return overlay_at == UINT64_MAX ? UINT64_MAX : stream_alloc(n, align);
}
uint64_t memory_capture_view() { return view_now; }
bool memory_read_as_submitted(uint64_t, void* dst, uint64_t n) { reads++; std::memset(dst, 1, n); return true; }

@TABLE@

BI bind(uint64_t addr, uint64_t n) {
    const Ubo u{addr};
    const uint64_t align = 256;
    const BI bi{nullptr, 0, 0};
    @BRANCH@
    return bi;
}

int fails;
#define CHECK(c, what) do { if (!(c)) { std::printf("  wrong: %s\n", what); fails++; } } while (0)
int main() {
    static uint8_t mapped[1 << 20];
    Rec r{mapped, (VkBuffer)(uintptr_t)0x1000};
    cur = &r;
    BI first = bind(0x5000, 0x250);
    for (int i = 0; i < 4; i++) {
        BI again = bind(0x5000, 0x250);
        CHECK(again.buffer == first.buffer && again.offset == first.offset, "a binding again in the recording is not given its first copy");
    }
    std::printf("same range bound 5 times in a recording: %d reads, %d patches, %d of them in the stream's mapping\n", reads,
                patches, patched_in_mapping);
    CHECK(reads == 1 && patches == 1, "the range was read and patched at every binding of it");
    CHECK(patched_in_mapping == 0, "the camera was searched and patched in the stream's mapping (write-combined: slow to read)");
    CHECK(mapped[first.offset] == kMark && mapped[first.offset + 0x24f] == kMark, "the stream did not get the patched bytes");
    bind(0x6000, 0x100);
    CHECK(reads == 2, "another range was not read");
    BI other_size = bind(0x5000, 0x100);
    CHECK(reads == 3 && other_size.offset != first.offset, "the range at another size was given the first size's copy");
    view_now = 8;
    BI other_view = bind(0x5000, 0x250);
    CHECK(reads == 4 && other_view.offset != first.offset, "other captures in view were given the copy made from the first");
    r.ub_snap_epoch = 2;
    BI next = bind(0x5000, 0x250);
    CHECK(reads == 5 && next.offset != other_view.offset, "the next recording was given the last recording's copy");
    const int before = patches;
    overlay_at = 0;
    bind(0x7000, 0x80), bind(0x7000, 0x80);
    CHECK(patches == before + 2, "a range the stream's updates overlay was not copied and patched at every binding");
    std::printf(fails ? "FAIL\n" : "ok\n");
    return fails ? 1 : 0;
}
"""


def cut(source):
    text = source.read_text(encoding="utf-8")
    table = between(text, "struct StereoUb {", "void ub_snap_count(") if "struct StereoUb {" in text else ""
    branch = block(text, "if (kirby_stereo::second_eye() && kirby_stereo::wants_patch(u.addr, n)")
    return HARNESS.replace("@TABLE@", table).replace("@BRANCH@", branch)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "c++"))
    parser.add_argument("--source", default=str(ROOT / "gpu" / "vk" / "vk_draw.cpp"))
    args = parser.parse_args()
    cxx = shutil.which(args.cxx)
    if not cxx:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    with tempfile.TemporaryDirectory(prefix="inhale-stereo-ub-") as folder:
        src = Path(folder) / "t.cpp"
        src.write_text(cut(Path(args.source)), encoding="utf-8")
        exe = Path(folder) / "t.exe"
        r = subprocess.run([cxx, "-std=c++17", "-O1", "-Wall", "-Werror", "-Wno-unused-variable", "-Wno-unused-function",
                            str(src), "-o", str(exe)], capture_output=True, text=True, timeout=120)
        if r.returncode:
            raise SystemExit("FAIL: the cut branch does not compile\n" + r.stdout + r.stderr)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        print(r.stdout, end="")
        if r.returncode:
            raise SystemExit("FAIL: the second eye's camera uniform copies are made again at every binding")
    print("PASS: the second eye's camera uniform copies are made once a recording, outside the stream's mapping")


if __name__ == "__main__":
    main()
