"""Ampere BRA.U has the same displacement and predicate as BRA.

Exercise capture and lowering on synthetic words, including signed displacements and invalid targets.
python -I -B tests/test_kirby_bra_uniform.py [--cxx clang++]
"""
import argparse
import os
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
VK = Path(__file__).resolve().parents[1] / "gpu" / "vk"

FIXTURE = r'''#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "shader_recompiler/frontend/ampere/program_capture.h"

using namespace Shader::Ampere;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "failed: %s\n", #test); return 1; } } while (0)

static Instruction branch(u32 op, s64 displacement, u32 flags) {
    const u64 rel = static_cast<u64>(displacement);
    return {{op | (8u << 12), static_cast<u32>(rel) | flags,
             0x03800000u | static_cast<u32>((rel >> 32) & 0x3ffff), 0x000fea00}};
}

int main() {
    using Result = ProgramCaptureState::Result;
    const Instruction done{{0x794d, 0, 0x03800000, 0x000fea00}};
    const Instruction nop{{0x7918, 0, 0, 0x000fc000}};
    ProgramCaptureState capture;
    CHECK(capture.Observe(branch(0x947, 16, 1), 0) == Result::Continue);
    CHECK(capture.Observe(done, 1) == Result::Continue);
    CHECK(capture.Observe(done, 2) == Result::Complete);
    CHECK(ProgramCaptureState{}.Observe(branch(0x947, -32, 1), 1) == Result::Continue);
    for (u32 mode : {0u, 1u}) {
        ProgramCaptureState indirect;
        CHECK(indirect.Observe({{0x7949, 0, 0, 0}}, 0) == Result::Continue);
        auto loop = branch(0x947, -16, mode);
        loop.words[0] = 0x7947;
        auto conditional = loop;
        conditional.words[2] &= ~(15u << 23);
        CHECK(indirect.Observe(conditional, 1) == Result::Continue);
        CHECK(indirect.Observe(loop, 2) == Result::Complete);
    }
    for (s64 offset : {16, -32}) {
        const auto plain = LowerToMaxwell(std::vector{nop, branch(0x947, offset, 0), nop, done});
        CHECK(plain);
        for (u32 mode : {1u, 2u, 3u}) {
            const auto jump = branch(0x947, offset, mode);
            CHECK(ProgramCaptureState{}.Observe(jump, 1) == Result::Continue);
            const auto flagged = LowerToMaxwell(std::vector{nop, jump, nop, done});
            CHECK(flagged);
            CHECK(plain.instructions == flagged.instructions);
            CHECK(plain.source_size == flagged.source_size);
        }
    }
    for (auto invalid : {branch(0x947, 4, 1), branch(0x947, 8, 1), branch(0x947, -32, 1),
                         branch(0x947, 1 << 24, 1),
                         branch(0x944, 16, 1), branch(0x945, 16, 1)})
        CHECK(ProgramCaptureState{}.Observe(invalid, 0) == Result::InvalidTarget);
    CHECK(!LowerToMaxwell(std::vector{branch(0x947, 8, 1), done}));
    CHECK(!LowerToMaxwell(std::vector{branch(0x947, 64, 1), done}));
    std::puts("BRA.U: capture, signed targets, relocation and bounds ok");
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX") or "clang++")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="bra-uniform-") as tmp:
        cpp = Path(tmp) / "bra.cpp"
        exe = Path(tmp) / ("bra.exe" if os.name == "nt" else "bra")
        cpp.write_text(FIXTURE, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-O1", "-I" + str(VK / "eden"), "-I" + str(VK / "compat"),
                        str(cpp), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
