"""Game-free test of the pipeline guesser (gpu/vk/kirby_guesser.h, docs/design.md "2026-12-16: a guesser that guesses less").

Compiled from the header, with notes and program variants made up here:

  - the type rule (types_fit, as vk_predict.cpp's);
  - a vertex layout as a pipeline bakes it in: strides, inputs the program does not read, an input that reads zeros whatever
    its word says and an unused stream's divisor make no other layout; a used input's format, offset or stream, a used
    stream's rate and the topology's class do;
  - the guesses for a variant no note names: each layout and target set of its modules weighed by its share, a pair kept
    from kMinScore up; a module in no note takes its signature's most common class that fits; a layout whose types the
    program was not made for is none of its;
  - depth as the device has it: on one with 24-bit depth a noted 32-bit twin of a 24-bit target set is the other GPU's and
    is left out; on one without, the 24-bit sets are drawn as their twins;
  - a noted variant gets the target sets that variants with its own were also drawn into (kRuleConf, kRuleSupport);
  - the same guesses in the same order every run;
  - baked_key: one key for two draws of one pipeline, another for another pipeline, and the blend in it where the device
    has no dynamic blend.

And the source around it: predict_pipelines hands its variants to kirby_guess_pipelines before upstream's own prediction,
the glue takes the device's depth from image_format_of, play looks its new pipelines up by baked_key, predict_run lists
what it made by baked_key, and the predicted keys' stamp holds the guesser's.

    python -I tests/test_kirby_guesser.py --cxx clang++
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import block

TEST = r'''
#include <cassert>
#include <cstdio>
#include "gpu/vk/kirby_guesser.h"
using namespace kirby_guess;

// (VkFormat numbers: R8G8B8A8_UNORM 37, R16G16B16A16_SFLOAT 97, D24_UNORM_S8_UINT 129, D32_SFLOAT_S8_UINT 130, D16 124;
// NVN vertex formats: RGB32F 0x22 (float), RGBA8UI 0x27 (unsigned int))
uint32_t attr(uint32_t fmt, uint32_t offset, uint32_t stream) { return fmt | offset << 8 | stream << 27; }
Note note(uint64_t prog, uint32_t layout, uint32_t color, uint32_t depth) {
    Note n;
    n.prog = prog, n.variant = 1;
    n.topo = 3, n.samples = 1, n.n = 1, n.cf[0] = color, n.depth = depth, n.has_depth = depth != 0;
    n.nvattr = 2;
    n.vattr[0] = attr(0x22, 0, 0), n.vattr[1] = attr(0x22, layout, 0);   // (input 1's offset tells the layouts apart)
    return n;
}
Face face(uint64_t prog, uint64_t vs, uint64_t fs) {
    Face f;
    f.prog = prog, f.variant = 1, f.vs = vs, f.fs = fs, f.vmask = 3, f.fmask = 1;
    return f;
}
uint32_t same(uint32_t d) { return d; }
uint32_t no24(uint32_t d) { return d == 129 ? 130 : d == 125 ? 126 : d; }
size_t count_for(const std::vector<Guess>& g, const std::vector<Face>& faces, uint64_t prog) {
    size_t n = 0;
    for (const Guess& x : g) n += faces[x.face].prog == prog;
    return n;
}
bool has(const std::vector<Guess>& g, const std::vector<Face>& faces, const std::vector<Note>& notes, uint64_t prog, uint32_t layout,
         uint32_t color, uint32_t depth) {
    for (const Guess& x : g)
        if (faces[x.face].prog == prog && ((notes[x.vdonor].vattr[1] >> 8) & 0x3FFF) == layout && notes[x.odonor].cf[0] == color &&
            x.depth == depth)
            return true;
    return false;
}
struct K {   // (draw_key.h KeyInputs' fields)
    uint64_t prog = 1, variant = 2, topo_class = 2, samples = 1;
    bool vertex_input = true;
    uint32_t loads = 3;
    uint64_t vattr[16]{}, divisor[16]{};
    int nvattr = 2, n = 1;
    uint64_t color_format[8]{37}, depth_format = 129, blend[8]{}, blend_en = 0, write_masks = 0, poly_mode = 0, depth_clamp = 0, a2c = 0;
    bool eds3_blend = true, eds3_polygon = true, eds3_clamp = true, eds3_a2c = true;
};

int main() {
    // ---- types ----
    const uint8_t floats[2] = {0, 0}, uints[2] = {2, 0};
    assert(types_fit(3, 0, 0, floats, 2));
    assert(!types_fit(3, 1, 0, floats, 2));    // (input 0 is an integer, drawn as a float)
    assert(types_fit(3, 1, 0, uints, 2));
    assert(!types_fit(3, 1, 1, uints, 2));     // (a signed input, an unsigned attribute)
    assert(types_fit(2, 1, 1, uints, 2));      // (input 0 not read)

    // ---- the layout a pipeline bakes in ----
    {
        Note a = note(1, 16, 37, 129), b = a;
        b.vattr[5] = attr(0x22, 99, 3);            // (an input the program does not read)
        b.div[7] = 4;                              // (a stream no read input uses)
        b.topo = 4;                                // (a strip: the same class as a list)
        assert(vertex_class(a, 3, false) == vertex_class(b, 3, false));
        Note z1 = a, z2 = a;
        z1.nvattr = z2.nvattr = 1;                 // (input 1 past the count: zeros, whatever its word)
        z2.vattr[1] = attr(0x22, 40, 2);
        assert(vertex_class(z1, 3, false) == vertex_class(z2, 3, false));
        Note s = a;
        s.vattr[1] = attr(0x22, 16, 1);            // (another stream)
        assert(vertex_class(a, 3, false) != vertex_class(s, 3, false));
        Note r = a;
        r.div[0] = 1;                              // (per instance)
        assert(vertex_class(a, 3, false) != vertex_class(r, 3, false));
        Note r2 = r;
        r2.div[0] = 2;
        assert(vertex_class(r, 3, false) != vertex_class(r2, 3, false));
        Note p = a;
        p.topo = 0;                                // (points)
        assert(vertex_class(a, 3, false) != vertex_class(p, 3, false));
        assert(vertex_class(a, 3, true) == vertex_class(s, 3, true));   // (a mesh program takes no vertex input)
        assert(output_class(a, same).back() == 129 && output_class(a, no24).back() == 130);
    }

    // ---- variants no note names ----
    {
        // ten noted variants of modules vs 10, fs 20: layout 16 on nine, 32 on one; colour 37 on nine, 97 on one
        std::vector<Face> faces;
        std::vector<Note> notes;
        for (uint64_t i = 0; i < 10; i++) {
            faces.push_back(face(100 + i, 10, 20));
            notes.push_back(note(100 + i, i == 9 ? 32 : 16, i == 8 ? 97 : 37, 129));
        }
        faces.push_back(face(200, 10, 20));              // (both modules noted)
        faces.push_back(face(201, 11, 20));              // (a vertex module in no note: its signature's)
        Face ints = face(202, 10, 20);
        ints.vints = 1;                                  // (made for an integer input 0: no noted layout fits)
        faces.push_back(ints);
        Counts c;
        const std::vector<Guess> g = guess(notes, faces, same, &c);
        // 200: 16x37 0.81, 16x97 0.09, 32x37 0.09 kept; 32x97 0.01 not
        assert(count_for(g, faces, 200) == 3);
        assert(has(g, faces, notes, 200, 16, 37, 129) && has(g, faces, notes, 200, 16, 97, 129) && has(g, faces, notes, 200, 32, 37, 129));
        assert(!has(g, faces, notes, 200, 32, 97, 129));
        // 201: the signature's most common layout alone (16, share 0.9), with both colours
        assert(count_for(g, faces, 201) == 2 && has(g, faces, notes, 201, 16, 37, 129) && has(g, faces, notes, 201, 16, 97, 129));
        assert(count_for(g, faces, 202) == 0);
        for (uint64_t i = 0; i < 10; i++) assert(count_for(g, faces, 100 + i) == 0);   // (no rule: one colour each)
        assert(c.kept == 5 && c.variants == 2 && c.candidates == 6 && c.notes_unfit == 0);
        // the same every run
        const std::vector<Guess> again = guess(notes, faces, same, nullptr);
        assert(again.size() == g.size());
        for (size_t i = 0; i < g.size(); i++)
            assert(again[i].face == g[i].face && again[i].vdonor == g[i].vdonor && again[i].odonor == g[i].odonor);
    }

    // ---- depth as the device has it ----
    {
        // three variants noted on a GPU with 24-bit depth, then two of them again on one without (their 32-bit twins)
        std::vector<Face> faces;
        std::vector<Note> notes;
        for (uint64_t i = 0; i < 3; i++) faces.push_back(face(300 + i, 30, 40)), notes.push_back(note(300 + i, 16, 37, 129));
        for (uint64_t i = 0; i < 2; i++) notes.push_back(note(300 + i, 16, 37, 130));
        faces.push_back(face(310, 30, 40));
        Counts c;
        std::vector<Guess> g = guess(notes, faces, same, &c);
        assert(c.twins == 1);
        assert(count_for(g, faces, 310) == 1 && has(g, faces, notes, 310, 16, 37, 129));   // (the twin is the other GPU's)
        assert(count_for(g, faces, 302) == 0);                                             // (no rule from the twin)
        g = guess(notes, faces, no24, &c);   // (on the GPU without 24-bit depth both are one set, of its depth)
        assert(c.twins == 0);
        assert(count_for(g, faces, 310) == 1 && has(g, faces, notes, 310, 16, 37, 130));
        // a set of 32-bit depth with no 24-bit twin noted is the game's own: kept
        std::vector<Note> own = {note(300, 16, 37, 130), note(301, 16, 37, 130)};
        g = guess(own, faces, same, &c);
        assert(c.twins == 0 && has(g, faces, own, 310, 16, 37, 130));
    }

    // ---- a noted variant's new target sets ----
    {
        // five variants drawn into 37 and 97 (D24); one into 37 alone; one into 37 and D16 depth only
        std::vector<Face> faces;
        std::vector<Note> notes;
        for (uint64_t i = 0; i < 7; i++) faces.push_back(face(400 + i, 50 + i, 60 + i));   // (modules of their own)
        for (uint64_t i = 0; i < 5; i++) notes.push_back(note(400 + i, 16, 37, 129)), notes.push_back(note(400 + i, 16, 97, 129));
        notes.push_back(note(405, 24, 37, 129));
        notes.push_back(note(406, 16, 37, 129)), notes.push_back(note(406, 16, 37, 124));
        Counts c;
        const std::vector<Guess> g = guess(notes, faces, same, &c);
        // 37 -> 97: 5 of the 7 with 37 (0.71); 97 -> 37: 5 of 5; 37 -> D16: 1 variant, under kRuleSupport
        assert(count_for(g, faces, 405) == 1 && has(g, faces, notes, 405, 24, 97, 129));   // (its own layout, the rule's targets)
        assert(count_for(g, faces, 406) == 1 && has(g, faces, notes, 406, 16, 97, 129));
        for (uint64_t i = 0; i < 5; i++) assert(count_for(g, faces, 400 + i) == 0);
        assert(c.known == 2 && c.known_variants == 2 && c.rules == 2);
    }

    // ---- baked_key ----
    {
        K a;
        a.vattr[0] = attr(0x22, 0, 0), a.vattr[1] = attr(0x22, 16, 0);
        K b = a;
        b.divisor[5] = 3;                          // (a stream no read input uses)
        b.vattr[4] = attr(0x22, 8, 2);             // (an input not read)
        assert(baked_key(a) == baked_key(b));
        K z1 = a, z2 = a;
        z1.nvattr = z2.nvattr = 1;
        z2.vattr[1] = attr(0x27, 4, 6);            // (past the count: zeros)
        assert(baked_key(z1) == baked_key(z2));
        K c = a;
        c.vattr[1] = attr(0x22, 20, 0);
        assert(baked_key(a) != baked_key(c));
        K d = a;
        d.divisor[0] = 1;
        assert(baked_key(a) != baked_key(d));
        K e = a;
        e.depth_format = 130;
        assert(baked_key(a) != baked_key(e));
        K f = a, h = a;                            // (the blend: dynamic here, baked in without EDS3)
        h.blend[0] = 0x1234, h.blend_en = 1;
        assert(baked_key(f) == baked_key(h) || !f.eds3_blend);
        f.eds3_blend = h.eds3_blend = false;
        assert(baked_key(f) != baked_key(h));
        K m = a, m2 = c;                           // (a mesh program: no vertex input in it)
        m.vertex_input = m2.vertex_input = false;
        assert(baked_key(m) == baked_key(m2));
    }
    std::printf("ok\n");
}
'''


def check_source():
    predict = (ROOT / "gpu/vk/vk_predict.cpp").read_text(encoding="utf-8")
    fn = block(predict, "std::vector<std::unique_ptr<PipeNote>> predict_pipelines(")
    call = "if (kirby_guess::kOn) return kirby_guess_pipelines(notes, kept, programs, left_out);"
    assert call in fn, "predict_pipelines no longer hands its variants to this fork's guesser"
    assert fn.index(call) < fn.index("std::unordered_map<uint64_t, Seen> vh, vsig, fh, fsig;"), \
        "the fork's guesser must answer before upstream's prediction"
    assert "f.mesh = k.mesh;" in fn, "a mesh program's variant must say so (it takes no vertex input)"
    glue = (ROOT / "gpu/vk/kirby_guesser.cpp").read_text(encoding="utf-8")
    assert "image_format_of((VkFormat)f, false)" in glue, "the device's depth is image_format_of's"
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    assert "fresh && predicted_key(kirby_guess::baked_key(key_inputs(p, s, at, topo)))" in draw, \
        "play must look its new pipelines up by what they bake in"
    run = block(draw, "void predict_run(")
    assert "made_keys.push_back(kirby_guess::baked_key(key_inputs(p, n->s, at, topo)))" in run, \
        "predict_run must list what it made by what it bakes in"
    write = block(draw, "void predicted_keys_write(std::vector<uint64_t> keys) {")
    read = block(draw, "bool predicted_keys_read(std::vector<uint64_t>& keys) {")
    assert "program_cache_stamp() ^ kirby_guess::kStamp" in write and "pipelines_stamp_ok(head[0] ^ kirby_guess::kStamp)" in read, \
        "the predicted keys' stamp must hold the guesser's: a guess of other rules is made again"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    check_source()
    with tempfile.TemporaryDirectory() as tmp:
        test = Path(tmp) / "guesser.cpp"
        test.write_text(TEST, encoding="utf-8")
        exe = Path(tmp) / "guesser"
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Werror", "-I", str(ROOT), str(test), "-o", str(exe)], check=True)
        out = subprocess.run([str(exe)], capture_output=True, text=True)
        assert out.returncode == 0 and out.stdout.strip() == "ok", ("guesser", out.returncode, out.stdout, out.stderr)
    print("test_kirby_guesser: ok")


if __name__ == "__main__":
    main()
