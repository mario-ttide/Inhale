"""A pipeline is drawn only with the program object it was built for (gpu/vk/vk_draw.cpp graphics_pipeline; HeyListen
1ae91a2d, after Hookshot 65e2cb91, GPL-3.0).

A pipeline's key names its program by code and variant hash, and two program objects can share both: one the precompile
built a noted pipeline for, and one a later draw picks. The draw then ran one program's shaders under the other's layout,
descriptors and constants (HeyListen: a light loop read garbage for its count, the device lost). The actual
graphics_pipeline is compiled with stand-ins for what it calls (RX_VK_SYNC_PIPELINES=1, so a new entry is built at once)
and checked:

- the first object gets an entry, noted under the key, built for it;
- a second object of the same key gets an entry of its own, built for it, not noted;
- each object asked again gets its own entry back, and no more builds;
- an entry the precompile made for an object (PipeEntry::prog, set in precompile_run) is given to that object, and a
  second object of its key gets its own.

python -I -B tests/test_pipe_by_program.py --headers <folder holding vulkan/vulkan.h> [--cxx clang++]
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parent))   # (tests/srccut.py: python -I leaves this folder off the path)
from srccut import block, find   # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}", "--headers", "{vulkan_headers}"]
ROOT = Path(__file__).resolve().parents[1]

FIXTURE = r"""
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
#include "draw_key.h"
#include "kirby_ready.h"
#include "flat_map.h"
#include "pipe_fast.h"
#include "compat/inhale_env.h"
namespace mkwvk {
namespace {   // (as vk_draw.cpp has it: its thread's pipe_fast slots hide the namespace pipe_fast.h names so)
// (a stage as pipe_fast.h's masks read it: one input read, no target written)
struct Stage {
    VkShaderStageFlagBits vk_stage = VK_SHADER_STAGE_VERTEX_BIT;
    struct {
        struct { bool Generic(size_t i) const { return i == 0; } } loads;
        bool stores_frag_color[8]{};
        uint32_t frag_color_components[8]{};
    } info;
};
struct Program { uint64_t key = 0, variant = 0; bool fallback = false, mesh = false, rt_gi = false, rt_refl = false;
                 std::vector<Stage> stages{Stage{}}; };   // (rt_gi, rt_refl: upstream's lit variants, none here)
struct NvnState {
    uint32_t vattr[16]{};
    struct { uint32_t divisor = 0; } vstream[16];
    uint64_t blend[8]{};
    struct { uint32_t blend_en = 0; } color;
    struct { uint32_t mask = 0; } chmask;
    struct { uint32_t mode = 0; } poly;
    struct { bool a2c = false; } ms;
    bool depth_clamp = false;
    int nvattr = 0;
};
struct Targets { int n = 0, samples = 1; VkFormat color_format[8]{}; VkFormat depth_format{}; };
static void logf(const char*, ...) {}
#define FINE_X(c, n) ((void)0)
#define FINE_N(c, n) ((void)0)
#define PROF_EXACT() ((void)0)
struct ParLock {};
static void pcache_init() {}
@ENTRY@
std::unordered_map<uint64_t, std::unique_ptr<PipeEntry>> pipelines;
kirby::ReadyPipelines<Program> kept_ready;
std::unordered_map<uint64_t, uint64_t> kirby_taken;
struct { std::atomic<int> pipes_taken{0}, load_pipes_cold{0}, play_pipes_new{0}; } census;
struct { std::atomic<int> pipes_new{0}; int made_how = 0; } use_counters;
static struct {
    VkDevice device{};
    struct { bool pipelineCreationCacheControl = false; } vk13;
    bool eds3_blend = false, eds3_polygon = false, eds3_clamp = false, eds3_a2c = false;
} dev;
static bool ask_start_first;
namespace quick_pipe { struct Raise { explicit Raise(bool&) {} }; }
static bool slow_full_build;
static int builds;
static const Program* built_for[64];
static VkPipeline build_graphics(const Program& p, const NvnState&, const Targets&, VkPrimitiveTopology, int = -1, bool* = nullptr) {
    built_for[builds] = &p;
    return (VkPipeline)(uintptr_t)(0x1000 + ++builds);
}
// (inhale) Real disk keys with one attribute read, when present.
static KeyInputs key_inputs(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo) {
    KeyInputs k{};
    k.prog = p.key, k.variant = p.variant, k.samples = at.samples, k.topo_class = topology_class(topo);
    k.vertex_input = !p.mesh && !p.fallback;
    k.nvattr = s.nvattr;
    k.loads = 1;
    k.vattr[0] = s.vattr[0];
    for (int i = 0; i < 16; ++i) k.divisor[i] = s.vstream[i].divisor;
    return k;
}
static uint64_t pipeline_key(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo) {
    return mkwvk::pipeline_key(key_inputs(p, s, at, topo));
}
struct PipeNote { NvnState s; Targets at; VkPrimitiveTopology topo; };
[[maybe_unused]] static Targets note_targets(const PipeNote& n) { return n.at; }
static int disposed;
static VkPipeline destroyed;
#define vkDestroyPipeline(device, handle, alloc) (destroyed = (handle), ++disposed)
@KEEP@
static int notes;
static uint64_t noted_key;
static bool pipeline_note(uint64_t key, const Program&, const NvnState&, const Targets&, VkPrimitiveTopology, const uint8_t*) {
    notes++, noted_key = key;
    return true;
}
static bool predicted_key(uint64_t) { return false; }
static void predicted_use(int) {}
static bool program_cache_complete_graphics(const Program&) { return true; }
static bool gpl_wanted() { return false; }
static VkPipeline gpl_link(const Program&, const NvnState&, const Targets&, VkPrimitiveTopology, uint64_t*) { return VK_NULL_HANDLE; }
static void gpl_build_cold(const Program&, const NvnState&, const Targets&, VkPrimitiveTopology, int, uint64_t) {}
static std::atomic<long long> st_link_us{0}, st_links{0};
static void jobs_push(std::function<void()> fn, bool = false, const std::atomic<bool>* = nullptr, std::function<void()> = {}) { fn(); }
static void jobs_push_late(std::function<void()> fn, const std::atomic<bool>* = nullptr, std::function<void()> = {}) { fn(); }
@FAST@
@PIPE@
}  // namespace
}  // namespace mkwvk
using namespace mkwvk;

static int bad;
static void check(bool ok, const char* what) { if (!ok) { std::printf("FAIL: %s\n", what); bad = 1; } }
int main(int argc, char** argv) {
    if (argc == 2) mkwvk::pipe_fast_mode = std::atoi(argv[1]);
    NvnState s;
    Targets at;
    const uint8_t ct[8]{};
    const VkPrimitiveTopology tri = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    Program a, b, c, d, x, y, k1, k2;
    a.key = b.key = 0xA, a.variant = b.variant = 1;
    c.key = d.key = 0xC, c.variant = d.variant = 2;
    x.key = 0x10, y.key = 0x11, k1.key = k2.key = 0x20;
    // (each thread's two-slot fast path, by object, is filled with other draws before an object is asked again: the
    // lookups below reach the thread's map and the shared one)
    const auto evict = [&] { graphics_pipeline(x, s, at, tri, ct), graphics_pipeline(y, s, at, tri, ct); };
    PipeEntry* ea = graphics_pipeline(a, s, at, tri, ct);
    check(ea && builds == 1 && built_for[0] == &a, "the first object: an entry built for it");
    check(notes == 1 && noted_key == pipeline_key(a, s, at, tri), "the first object's pipeline noted under the key");
    evict();
    check(graphics_pipeline(a, s, at, tri, ct) == ea, "the first object asked again through the thread's map: its entry");
    evict();
    const int builds_a = builds;
    PipeEntry* eb = graphics_pipeline(b, s, at, tri, ct);
    check(eb && eb != ea, "a second object of the same key: an entry of its own");
    check(builds == builds_a + 1 && built_for[builds_a] == &b, "the second object's pipeline built for it");
    check(notes == 3, "the second object's own key is not noted (it holds an address)");
    evict();
    const int builds_ab = builds;
    PipeEntry* ea2 = graphics_pipeline(a, s, at, tri, ct);
    evict();
    PipeEntry* eb2 = graphics_pipeline(b, s, at, tri, ct);
    check(ea2 == ea && eb2 == eb && builds == builds_ab, "each object asked again: its own entry, no more builds");

    // (a pipeline made ahead at its program's create call, for k1: the first draw of k2, the same key, does not take it)
    const VkPipeline made_ahead = (VkPipeline)(uintptr_t)0x7000;
    PipeNote ahead{s, at, tri};
    check(pipeline_keep_ready(pipeline_key(k1, s, at, tri), made_ahead, k1, ahead), "keep the first object's handle");
    PipeEntry* ek2 = graphics_pipeline(k2, s, at, tri, ct);
    check(ek2 && ek2->pipeline.load() != made_ahead && built_for[builds - 1] == &k2,
          "a pipeline made ahead for another object: not given to this one, its own built");
    PipeEntry* ek1 = graphics_pipeline(k1, s, at, tri, ct);
    check(ek1 && ek1 != ek2 && ek1->pipeline.load() == made_ahead, "the pipeline made ahead given to its own object");
    const int builds_k = builds;

#ifdef ENTRY_HAS_PROG   // (an entry that keeps no object, the source before this fix: the part above shows it)
    auto pre = std::make_unique<PipeEntry>();   // (as precompile_run makes one for the object program_find gave it)
    PipeEntry* ec = pre.get();
    ec->pipeline = (VkPipeline)(uintptr_t)0x9000;
    ec->prog.store(&c);
    ec->ready.store(true);
    pipelines.emplace(pipeline_key(c, s, at, tri), std::move(pre));
    PipeEntry* ed = graphics_pipeline(d, s, at, tri, ct);
    check(ed && ed != ec && builds == builds_k + 1 && built_for[builds_k] == &d, "a precompiled entry of another object: this one gets its own");
    check(graphics_pipeline(c, s, at, tri, ct) == ec && builds == builds_k + 1, "the precompiled entry given to its own object");
#endif
    // A previous draw left an instance divisor on stream 10. Only stream 3 is read.
    Program v, other;
    v.key = other.key = 0x1234;
    NvnState base{};
    base.nvattr = 1;
    base.vattr[0] = (3u << 27) | 46;
    base.vstream[3].divisor = 2;
    PipeNote recorded{base, at, tri};
    recorded.s.vstream[10].divisor = 1;
    const auto disk = pipeline_key(v, recorded.s, at, tri);
    check(disk != pipeline_key(v, base, at, tri), "disk keys retain unused divisors");
    const auto ready = (VkPipeline)(uintptr_t)0xf002;
    const int initial = builds;
    check(pipeline_keep_ready(disk, ready, v, recorded), "keep the recorded pipeline");
    PipeNote same_inputs{base, at, tri};
    const auto clean = pipeline_key(v, base, at, tri);
    check(pipeline_ready_for(clean, v, same_inputs), "already held for this object's active streams");
    check(!pipeline_ready_for(clean, other, same_inputs), "another object must still ask the driver");
    auto changed = base;
    changed.vstream[3].divisor = 1;
    PipeNote distinct{changed, at, tri};
    check(!pipeline_ready_for(pipeline_key(v, changed, at, tri), v, distinct), "a used divisor needs a new handle");
    check(graphics_pipeline(v, changed, at, tri, ct)->pipeline.load() != ready, "a used divisor still matters");
    check(graphics_pipeline(other, base, at, tri, ct)->pipeline.load() != ready, "no cross-object reuse");
    auto stale = base;
    stale.vstream[9].divisor = 1;
    const auto deferred = pipeline_key(v, stale, at, tri);
    pipeline_defer(deferred);
    pipeline_defer(deferred);
    auto* used = graphics_pipeline(v, stale, at, tri, ct);
    check(kept_ready.size() == 0, "consumed stale deferred marker");
    check(used->pipeline.load() == ready && builds == initial + 2, "ignore a stale unused divisor at first use");
    evict();
    auto third = base;
    third.vstream[2].divisor = 4;
    check(graphics_pipeline(v, recorded.s, at, tri, ct) == used, "the original note has the same owner");
    evict();
    pipeline_defer(pipeline_key(v, third, at, tri));
    check(graphics_pipeline(v, third, at, tri, ct) == used && builds == initial + 2, "another unused stream");
    check(kept_ready.size() == 0, "a hit in the thread map clears its deferred marker");
    check(!disposed, "a live pipeline was not destroyed");
    check(!pipeline_ready_for(clean, v, same_inputs), "a transferred handle is no longer kept");
    pipeline_defer(clean);
    check(!pipeline_ready_for(clean, v, same_inputs), "a deferred marker is not a built pipeline");
    kept_ready.clear_deferred(clean);
    // When the second object draws a stale state first, the first must still get its ready pipeline.
    Program owner, peer;
    owner.key = peer.key = 0x4312;
    const auto second = (VkPipeline)(uintptr_t)0xf003;
    check(pipeline_keep_ready(pipeline_key(owner, recorded.s, at, tri), second, owner, recorded), "another pipeline kept");
    check(graphics_pipeline(peer, recorded.s, at, tri, ct)->pipeline.load() != second, "peer has its own pipeline");
    check(graphics_pipeline(owner, recorded.s, at, tri, ct)->pipeline.load() == second, "original owner keeps the alias");
    check(!disposed && kept_ready.size() == 0, "each handle was transferred once");
    // A replay on a fresh thread has empty L1 and per-thread maps. Serial use of the shared map.
    const int earlier = builds;
    PipeEntry* again = nullptr;
    const auto replay_mode = mkwvk::pipe_fast_mode;
    std::thread([&] {
        mkwvk::pipe_fast_mode = replay_mode;
        again = graphics_pipeline(v, base, at, tri, ct);
    }).join();
    check(again == used && builds == earlier, "reuse across serial replays");
    // The same code and variant can belong to distinct objects with incompatible layouts.
    // Two notes can have distinct raw keys yet describe the same set of active streams.
    Program left, right;
    left.key = right.key = 0x4545;
    PipeNote separate{third, at, tri};
    const auto l = (VkPipeline)(uintptr_t)0xf004, r = (VkPipeline)(uintptr_t)0xf005;
    check(pipeline_keep_ready(pipeline_key(left, recorded.s, at, tri), l, left, recorded), "keep left");
    check(pipeline_keep_ready(pipeline_key(right, third, at, tri), r, right, separate), "keep right");
    check(kept_ready.size() == 2 && !disposed, "a ready handle for each program object");
    pipeline_defer(pipeline_key(left, base, at, tri));
    check(graphics_pipeline(right, base, at, tri, ct)->pipeline.load() == r, "right claims its own handle");
    check(graphics_pipeline(left, base, at, tri, ct)->pipeline.load() == l, "left claims its own handle");
    check(!kept_ready.size() && !disposed && builds == earlier, "two owners, two transfers, no rebuild");
    Program dup;
    dup.key = 0x11223;
    const auto first = (VkPipeline)(uintptr_t)0xf010;
    const auto redundant = (VkPipeline)(uintptr_t)0xf011;
    check(pipeline_keep_ready(pipeline_key(dup, recorded.s, at, tri), first, dup, recorded), "keep first");
    PipeNote repeat{third, at, tri};
    check(!pipeline_keep_ready(pipeline_key(dup, third, at, tri), redundant, dup, repeat), "discard duplicate");
    check(disposed == 1 && destroyed == redundant && kept_ready.size() == 1, "only the redundant copy destroyed");
    check(graphics_pipeline(dup, base, at, tri, ct)->pipeline.load() == first, "first handle survives deduplication");
    if (!bad) std::puts("ok");
    return bad;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--headers", required=True, help="folder holding vulkan/vulkan.h")
    args = parser.parse_args()
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    entry = block(draw, "struct PipeEntry {") + ";"
    fast = block(draw, "struct PipeFast {") + ";\nthread_local PipeFast pipe_fast[2];"
    # The same ownership checks run in all three RX_VK_PIPE_FAST modes.
    fast += ("\nthread_local int pipe_fast_mode = 0;\n"
             "static void pipe_fast_check_record(mkwvk::pipe_fast::StateT<PipeEntry>&, const Program&, const Targets&,"
             " uint8_t, uint64_t, uint64_t, PipeEntry*, PipeEntry*, bool) {}\n"
             "static mkwvk::pipe_fast::StateT<PipeEntry>& pipe_fast_tls() {\n"
             "    static thread_local mkwvk::pipe_fast::StateT<PipeEntry> st;\n"
             "    return st;\n"
             "}")
    pipe = block(draw, "PipeEntry* graphics_pipeline(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo, const uint8_t color_types[8]) {")
    precompile = block(draw, "void precompile_run(")
    has_prog = "std::atomic<const Program*> prog{nullptr};" in entry
    if has_prog:
        find(precompile, "e->prog.store(p, std::memory_order_release);")
    if has_prog and precompile.index("e->prog.store(p,") > precompile.index("pipelines.emplace(n.key, std::move(e));"):
        raise SystemExit("precompile_run: the entry's program object is stored after it is published")
    fixture = ("#define ENTRY_HAS_PROG\n" if has_prog else "") + FIXTURE.replace("@ENTRY@", entry).replace("@FAST@", fast).replace("@PIPE@", pipe)
    keep = "\n".join(block(draw, marker) for marker in ("uint64_t kirby_ready_key(", "PipeEntry* kirby_taken_entry(",
                                                        "void pipeline_defer(", "bool pipeline_ready_for(", "bool pipeline_keep_ready("))
    fixture = fixture.replace("@KEEP@", keep)
    compiler = shutil.which(args.cxx)
    if not compiler:
        raise SystemExit("C++ compiler not found: " + args.cxx)
    with tempfile.TemporaryDirectory(prefix="pipe-by-program-") as temporary:
        folder = Path(temporary)
        (folder / "fixture.cpp").write_text(fixture, encoding="utf-8")
        exe = folder / ("fixture.exe" if os.name == "nt" else "fixture")
        subprocess.run([compiler, "-std=c++20", "-O1", "-w", "-pthread", "-I", str(ROOT / "gpu/vk"), "-I", str(ROOT / "gpu"), "-I", args.headers,
                        str(folder / "fixture.cpp"), "-o", str(exe)], check=True, timeout=120)
        env = dict(os.environ, RX_VK_SYNC_PIPELINES="1")
        failed = []
        for mode in ("0", "1", "2"):
            result = subprocess.run([str(exe), mode], capture_output=True, text=True, timeout=30, env=env)
            print("mode", mode, result.stdout, end="")
            if result.returncode or "ok" not in result.stdout:
                failed.append(mode)
        if failed:
            raise SystemExit("pipeline ownership failed in mode " + ", ".join(failed))
    print("PASS: a pipeline belongs to the program object it was built for")


if __name__ == "__main__":
    main()
