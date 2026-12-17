"""Game-free test: with native HDR, the HUD's blended draws store their colour clamped to 0..1, as the game's 8-bit window
texture does (docs/design.md, "The stage banner's box").

Native HDR draws the HUD into an RGBA16F image instead of the game's RGBA8 window texture. A fixed-point target clamps
what a fragment program writes to 0..1 before blending; a float target does not. The world map's stage banner draws a
quad that multiplies the picture under it by its colour (blend ZERO, SRC_COLOR) and writes more than 1 there: on the
console the clamp makes it 1, nothing changes; in the float image the picture under the banner came out 2.4 times as
bright, a box around it.

This cuts the real code and runs it:
- gpu/vk/kirby_native.cpp fixed_point_outputs: a blended draw into the RGBA16F image gets FloatClamped; an unblended
  one (Copy, which draws the scene's light above 1) keeps Float, as do draws into other formats and integer outputs;
- gpu/vk/eden/.../emit_spirv_context_get_set.cpp EmitSetFragColor, against a stand-in context whose SPIR-V ops compute
  numbers: FloatClamped stores 2.4 as 1, -1 as 0, NaN as 0 and 0.5 as 0.5, with the NaN guard on and off; Float stores
  2.4 as it is.

    python -I -B tests/test_kirby_hdr_hud_clamp.py [--cxx c++]
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # (python -I leaves the check's own folder off the path)
from srccut import block   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

ROOT = Path(__file__).resolve().parent.parent
VK = ROOT / "gpu" / "vk"
EDEN = VK / "eden" / "shader_recompiler"

HARNESS = r'''
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <vector>
namespace Shader {
/* ENUM */
}
enum VkFormat { VK_FORMAT_R8G8B8A8_UNORM = 37, VK_FORMAT_R8G8B8A8_SRGB = 43, VK_FORMAT_R16G16B16A16_SFLOAT = 97 };
constexpr VkFormat kLinear = VK_FORMAT_R16G16B16A16_SFLOAT;
/* FIXED_POINT */

// (a stand-in for the SPIR-V emitter: an Id is the value the op computes; a pointer is an output's place)
namespace spv { enum class StorageClass { Output }; }
using u32 = uint32_t;
struct Id { double v = 0; int place = -1; };
using Shader::AttributeType;
bool frag_nan_guard = false;
std::map<int, double> stored;
struct Ctx {
    struct { AttributeType color_output_types[8]{}; } runtime_info;
    Id output_f32{}, output_u32{}, F32[2]{}, U32[2]{}, S32[2]{};
    std::vector<Id> frag_color = std::vector<Id>(8);
    Id Const(u32 x) { return Id{(double)x}; }
    Id Const(float x) { return Id{x}; }
    Id OpAccessChain(Id, Id, Id component) { return Id{0, (int)component.v}; }
    Id OpNMin(Id, Id a, Id b) { return Id{std::isnan(a.v) ? b.v : std::isnan(b.v) ? a.v : std::fmin(a.v, b.v)}; }
    Id OpNMax(Id, Id a, Id b) { return Id{std::isnan(a.v) ? b.v : std::isnan(b.v) ? a.v : std::fmax(a.v, b.v)}; }
    Id OpSelect(Id, Id c, Id a, Id b) { return c.v != 0 ? a : b; }
    Id OpBitcast(Id, Id a) { return a; }
    Id TypePointer(spv::StorageClass, Id) { return Id{}; }
    void OpStore(Id pointer, Id value) { stored[pointer.place] = value.v; }
};
using EmitContext = Ctx;
Id IsNan(EmitContext&, Id v, int) { return Id{std::isnan(v.v) ? 1.0 : 0.0}; }
/* EMIT */

int fails = 0;
#define CHECK(name, cond) do { if (!(cond)) { std::printf("FAIL: %s (line %d)\n", name, __LINE__); fails++; } } while (0)
double store(AttributeType type, double v) {
    Ctx ctx;
    ctx.runtime_info.color_output_types[0] = type;
    stored.clear();
    EmitSetFragColor(ctx, 0, 0, Id{v});
    return stored.count(0) ? stored[0] : -99;
}
int main() {
    const uint8_t F = (uint8_t)AttributeType::Float, C = (uint8_t)AttributeType::FloatClamped,
                  U = (uint8_t)AttributeType::UnsignedInt;
    {
        uint8_t t[8] = {F, F, F, F, F, F, F, F};
        fixed_point_outputs(kLinear, 1, t);
        CHECK("a blended draw into the RGBA16F image: clamped", t[0] == C && t[1] == F);
    }
    {
        uint8_t t[8] = {F, F, F, F, F, F, F, F};
        fixed_point_outputs(kLinear, 0, t);
        CHECK("an unblended draw (Copy, the scene's light above 1): not clamped", t[0] == F);
    }
    {
        uint8_t t[8] = {F, F, F, F, F, F, F, F};
        fixed_point_outputs(VK_FORMAT_R8G8B8A8_UNORM, 1, t);
        CHECK("the RGBA8 image (HDR off): left to the target's own clamp", t[0] == F);
    }
    {
        uint8_t t[8] = {U, F, F, F, F, F, F, F};
        fixed_point_outputs(kLinear, 1, t);
        CHECK("an integer output: left as it is", t[0] == U);
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (int guard = 0; guard < 2; guard++) {
        frag_nan_guard = guard != 0;
        CHECK("FloatClamped: the banner's 2.4 stored as 1", store(AttributeType::FloatClamped, 2.4) == 1.0);
        CHECK("FloatClamped: -1 stored as 0", store(AttributeType::FloatClamped, -1.0) == 0.0);
        CHECK("FloatClamped: NaN stored as 0", store(AttributeType::FloatClamped, nan) == 0.0);
        CHECK("FloatClamped: 0.5 stored as it is", store(AttributeType::FloatClamped, 0.5) == 0.5);
        CHECK("Float: 2.4 stored as it is (Copy's light)", store(AttributeType::Float, 2.4) == 2.4);
    }
    if (fails) return 1;
    std::printf("ok: blended draws into the RGBA16F image clamp 2.4 to 1, -1 and NaN to 0; Copy and HDR off left alone\n");
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="c++")
    args = parser.parse_args()
    enum = block((EDEN / "runtime_info.h").read_text(encoding="utf-8"), "enum class AttributeType : u8 {") + ";"
    native = (VK / "kirby_native.cpp").read_text(encoding="utf-8")
    fixed = block(native, "void fixed_point_outputs(VkFormat format, uint32_t blend_en, uint8_t types[8]) {")
    get_set = (EDEN / "backend" / "spirv" / "emit_spirv_context_get_set.cpp").read_text(encoding="utf-8")
    emit = block(get_set, "void EmitSetFragColor(EmitContext& ctx, u32 index, u32 component, Id value) {")
    source = HARNESS.replace("/* ENUM */", enum.replace("u8", "uint8_t")).replace("/* FIXED_POINT */", fixed) \
        .replace("/* EMIT */", emit)
    with tempfile.TemporaryDirectory(prefix="hud-clamp-") as tmp:
        src, exe = Path(tmp) / "clamp.cpp", Path(tmp) / "clamp"
        src.write_text(source, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", str(src), "-o",
                        str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        sys.stdout.write(r.stdout + r.stderr)
        if r.returncode:
            sys.exit("FAIL: the HUD's clamp with native HDR")
    print("PASS: the HUD's colour clamped to 0..1 in the RGBA16F image, as in the game's RGBA8 texture")


if __name__ == "__main__":
    main()
