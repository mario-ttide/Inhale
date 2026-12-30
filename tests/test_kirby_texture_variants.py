"""Replay a recorded texture variant when the texture questions overflow StateRec2.

Synthetic direct c2 bindings. Run with python -I -B tests/test_kirby_texture_variants.py [--cxx clang++].
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import srccut

VK = Path(__file__).resolve().parents[1] / "gpu" / "vk"

FIXTURE = r'''#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <utility>
#include <vector>
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "failed: %s\n", #test); return 1; } } while (0)
struct Texture {
    uint32_t cbuf_index = 2, cbuf_offset = 32, count = 1, handle_program = ~0u;
    bool has_secondary = false, shift_single_word = false, type_fixed = true, handle_is_pointer_word = false, is_depth = false;
};
struct Stage {
    int nvn_stage;
    struct { std::vector<Texture> texture_descriptors; } info;
};
struct Program {
    struct Answer { uint16_t stage, desc; uint8_t type; bool image; };
    std::vector<Answer> answers;
    std::vector<Stage> stages;
    std::vector<uint8_t> questions;
};
HASH_FUNCTIONS
FORCED_STRUCT
#include "kirby_texture_variants.h"

int main() {
    Program p;
    p.stages = {{0, {}}, {1, {}}};
    p.questions.resize(53);
    for (uint16_t i = 0; i < 23; ++i) {
        p.stages[1].info.texture_descriptors.push_back({2, 32u + 8u * i});
        p.answers.push_back({1, i, 2, false});
    }
    const auto original = answers_hash(p);
    for (int length : {1, 2, 4}) {
        auto typed = p.answers;
        for (int i = 6; i < 6 + length; ++i) typed[i].type |= 0x80;
        Forced f;
        CHECK(kirby_integer_textures(p, answers_hash_of(typed), f));
        CHECK(answers_hash(p) == original);
        for (unsigned i = 0; i < 23; ++i) {
            const auto token = kirby_texture_token(1, 32 + 8 * i);
            CHECK(f.answer(token, 1, 0) == (i >= 6 && i < 6u + length));
            CHECK(f.answer(kirby_texture_token(0, 32 + 8 * i), 1, 0) == 0);
        }
    }
    auto typed = p.answers;
    typed[0].type |= 0x80;
    const auto wanted = answers_hash_of(typed);
    Forced f;
    CHECK(wanted != original);
    CHECK(!kirby_integer_textures(p, original, f));
    CHECK(!kirby_integer_textures(p, 0, f));
    CHECK(!kirby_texture_token(1, 31) && !kirby_texture_token(2, 32));
    CHECK(!kirby_texture_token(1, 33) && !kirby_texture_token(0, 32 + 32 * 8));
    auto bad = p;
    bad.questions.resize(32);
    CHECK(!kirby_integer_textures(bad, wanted, f));
    bad = p;
    bad.answers[0].stage = 3;
    CHECK(!kirby_integer_textures(bad, answers_hash(bad) ^ 1, f));
    bad = p;
    bad.stages[1].info.texture_descriptors[0].has_secondary = true;
    CHECK(!kirby_integer_textures(bad, wanted, f));
    bad = p;
    bad.stages[1].info.texture_descriptors[0].handle_program = 0;
    CHECK(!kirby_integer_textures(bad, wanted, f));
    bad = p;
    bad.stages[1].info.texture_descriptors[0].cbuf_index = 0;
    CHECK(!kirby_integer_textures(bad, wanted, f));
    bad = p;
    bad.stages[1].info.texture_descriptors[0].type_fixed = false;
    CHECK(!kirby_integer_textures(bad, wanted, f));
    bad = p;
    bad.stages[1].info.texture_descriptors[0].handle_is_pointer_word = true;
    CHECK(!kirby_integer_textures(bad, wanted, f));
    bad = p;
    bad.stages[1].info.texture_descriptors[0].is_depth = true;
    CHECK(!kirby_integer_textures(bad, wanted, f));
    bad = p;
    bad.stages[1].info.texture_descriptors[0].count = 2;
    CHECK(!kirby_integer_textures(bad, wanted, f));
    typed[4].type |= 0x80;
    CHECK(!kirby_integer_textures(p, answers_hash_of(typed), f));
    CHECK(f.want.empty());
    std::puts("Kirby overflowing texture variants: ok");
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX") or "clang++")
    args = parser.parse_args()
    shader = (VK / "vk_shader.cpp").read_text(encoding="utf-8")
    hashes = "\n".join(srccut.block(shader, "uint64_t " + name + "(const ") for name in ("answers_hash", "answers_hash_of"))
    fixture = FIXTURE.replace("HASH_FUNCTIONS", hashes).replace("FORCED_STRUCT", srccut.block(shader, "struct Forced {") + ";")
    with tempfile.TemporaryDirectory(prefix="kirby-textures-") as tmp:
        cpp = Path(tmp) / "textures.cpp"
        exe = Path(tmp) / ("textures.exe" if os.name == "nt" else "textures")
        cpp.write_text(fixture, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I" + str(VK),
                        str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
