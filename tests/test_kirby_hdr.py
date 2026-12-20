"""Game-free test of HDR in this game: the presented picture's view in vk_replay.cpp's do_present, and the HDR row's hold in
gpu/vk/settings/kirby_settings.cpp (docs/design.md#2026-11-26-hdr-in-this-game).

This game presents RGBA8_SRGB over an RGBA8 image. do_present made the view the present's scale and HDR passes read in the
picture's format, sRGB, so the sampler decoded it to linear; the HDR pass's Expanded (hdr_encode.comp mode 0) then decoded
it again: mid grey came out at about 0.04 of the paper white instead of 0.21, a dark picture with far too much contrast.

This checks, with no game and no GPU:
- the view (present_view and do_present's direct view, cut out by their text, against a texture_view that makes the view
  in the picture's format unless one is asked for): an sRGB picture on an RGBA8 or BGRA8 image is read through the image's
  UNORM format and not called sRGB; a UNORM picture and Native's RGB10A2 one are read as they were;
- what the HDR pass makes of mid grey (sRGB 0.5) through that view: hdr_encode.comp's sRGB decode, once, about 0.214 of
  the paper white;
- the row (settings.cpp's ON_SETTINGS(core) take of the HDR setting through kirby_hdr, and kirby_option_set, which
  renderer_option_set asks first, cut out by their text): with this game a saved Native is held at Expanded for the run (the file keeps its value), whether
  the settings or the host's word comes first; with the other game all three are as they were. The menu's own HDR row,
  its help and the tone mapper's, are game/mods/graphics' since upstream's mod API (the fork's menu filter: M4).

    python -I -B tests/test_kirby_hdr.py --cxx clang++
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import block, between   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"

VIEW = r'''
#include <cstdint>
#include <cstdio>
enum VkFormat { VK_FORMAT_UNDEFINED, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM,
                VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_A8B8G8R8_SRGB_PACK32, VK_FORMAT_A2B10G10R10_UNORM_PACK32 };
enum VkImageViewType { VK_IMAGE_VIEW_TYPE_2D };
enum class ViewUse { Sample, Attachment, Storage };
using VkImageView = uint64_t;
struct Texture { VkFormat format; };
struct nvn_tex { VkFormat shown; };   // (the format the game presents in)
struct nvn_view;
// (vk_texture.cpp's rule for a sampled view: the picture's format, unless one is asked for)
VkImageView texture_view(Texture*, const nvn_tex* t, const nvn_view*, VkImageViewType, ViewUse, VkFormat* out = nullptr,
                         VkFormat force = VK_FORMAT_UNDEFINED) {
    const VkFormat f = force != VK_FORMAT_UNDEFINED ? force : t->shown;
    if (out) *out = f;
    return 1 + (VkImageView)f;
}
/* PRESENT_VIEW */
int main() {
    const VkFormat cases[][2] = {{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB}, {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB},
                                 {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM},
                                 {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2B10G10R10_UNORM_PACK32}};
    for (const auto& c : cases) {
        Texture image{c[0]};
        const nvn_tex picture{c[1]};
        Texture* tex = &image;
        const nvn_tex* t = &picture;
        VkImageView direct_view = 0;
        bool source_srgb = false;
        { /* DIRECT */ }
        std::printf("%d %d %d %d\n", (int)c[0], (int)c[1], (int)(direct_view - 1), source_srgb ? 1 : 0);
    }
    return 0;
}
'''

ROWS = r'''
#include <atomic>
#include <cstdio>
enum { HOS_OPT_OOT_GAME = 1000 };
struct { int hdr = 0; } opts;
std::atomic<int> other_game{-1};
template <class T> bool take_setting(T& v, const T& now) { const bool changed = v != now; v = now; return changed; }
struct Now { int hdr; };
/* HDR */
/* OPTION */
void take(const Now& now) {
/* TAKE */
}
void menu_option_set(int id, int value) {   // (renderer_option_set: this game's option first)
    if (kirby_option_set(id, value)) return;
}
#define CHECK(x) do { if (!(x)) { printf("FAIL:%d %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
    take({2});   // (before the host says which game runs: Native as the file has it)
    CHECK(opts.hdr == 2);
    menu_option_set(HOS_OPT_OOT_GAME, 0);   // (inhale: this game draws Native HDR directly)
    CHECK(opts.hdr == 2);
    take({2});
    CHECK(opts.hdr == 2);
    take({0});   // (Off and Expanded as chosen)
    CHECK(opts.hdr == 0);
    take({1});
    CHECK(opts.hdr == 1);
    other_game = -1, opts.hdr = 0;
    menu_option_set(HOS_OPT_OOT_GAME, 1);   // (the other game: all three as they were)
    take({2});
    CHECK(opts.hdr == 2);
    menu_option_set(HOS_OPT_OOT_GAME, 1);
    CHECK(opts.hdr == 2);
    return 0;
}
'''


def compile_run(cxx, source, tmp, name):
    src, exe = Path(tmp) / (name + ".cpp"), Path(tmp) / name
    src.write_text(source, encoding="utf-8")
    subprocess.run([cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", str(src), "-o", str(exe)],
                   check=True)
    r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
    if r.returncode != 0:
        sys.exit("FAIL: %s: %s%s" % (name, r.stdout, r.stderr))
    return r.stdout


def srgb_to_linear(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def check_view(cxx, tmp):
    replay = (VK / "vk_replay.cpp").read_text(encoding="utf-8")
    view = block(replay, "VkImageView present_view(Texture* tex, const nvn_tex* t")
    direct = between(replay, "VkFormat sampled_format = VK_FORMAT_UNDEFINED;", "tex->last_frame = texture_frame_no();")
    out = compile_run(cxx, VIEW.replace("/* PRESENT_VIEW */", view).replace("/* DIRECT */", direct), tmp, "view")
    names = ["UNDEFINED", "RGBA8", "RGBA8_SRGB", "BGRA8", "BGRA8_SRGB", "ABGR8_SRGB", "RGB10A2"]
    srgb = {2, 4, 5}
    # (the HDR pass's mode 0 decodes the sRGB it samples, once: the line this check models)
    shader = (VK / "shaders" / "hdr_encode.comp").read_text(encoding="utf-8")
    if "return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045)));" not in shader or \
            "const vec3 lin = srgb_to_linear(clamp(c, 0.0, 1.0));" not in shader:
        sys.exit("FAIL: hdr_encode.comp's Expanded no longer decodes sRGB as this check models it")
    want = {(1, 2): 1, (3, 4): 3, (1, 1): 1, (6, 6): 6}   # (image, picture): the view's format
    for row in out.strip().splitlines():
        image, shown, got, source_srgb = map(int, row.split())
        case = "a %s picture on a %s image" % (names[shown], names[image])
        sampled = srgb_to_linear(0.5) if got in srgb else 0.5   # (what the sampler gives the pass for sRGB 0.5)
        if shown in (2, 4):
            grey = srgb_to_linear(sampled)   # (mid grey under the knee: no highlight gain, light = lin x paper white)
            if abs(grey - 0.214) > 0.005:
                sys.exit("FAIL: %s: read as %s, Expanded shows mid grey at %.3f x paper white, not 0.214 (decoded twice)"
                         % (case, names[got], grey))
        if got != want[(image, shown)] or source_srgb != (got in srgb):
            sys.exit("FAIL: %s is read as %s (sRGB said: %d), not %s" % (case, names[got], source_srgb, names[want[(image, shown)]]))
    print("PASS: the presented picture's view: an sRGB picture read as its bytes, mid grey at 0.214 x paper white; "
          "UNORM and Native's RGB10A2 as before")


def check_rows(cxx, tmp):
    settings = (VK / "settings" / "settings.cpp").read_text(encoding="utf-8")
    kirby = (VK / "settings" / "kirby_settings.cpp").read_text(encoding="utf-8")
    actions = (VK / "settings" / "actions.cpp").read_text(encoding="utf-8")
    take = "take_setting(opts.hdr, kirby_hdr(now.hdr));"
    if take not in block(settings, "ON_SETTINGS(core,"):
        sys.exit("FAIL: settings.cpp's core applier no longer takes the HDR setting through kirby_hdr")
    if "if (kirby_option_set(id, value)) return;" not in block(actions, "void renderer_option_set(int id, int value) {"):
        sys.exit("FAIL: renderer_option_set no longer asks kirby_option_set first")
    rows = ROWS.replace("/* TAKE */", take).replace("/* HDR */", block(kirby, "int kirby_hdr(int hdr) {"))
    compile_run(cxx, rows.replace("/* OPTION */", block(kirby, "bool kirby_option_set(int id, int value) {")), tmp, "rows")
    print("PASS: the HDR row: a Native held at Expanded with this game, whichever comes first, the settings or the host's "
          "word; all three with the other")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="kirby-hdr-") as tmp:
        check_view(args.cxx, tmp)
        check_rows(args.cxx, tmp)


if __name__ == "__main__":
    main()
