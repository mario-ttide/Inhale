"""nn::movie's TLS slot is a slot of its own, and a TLS slot handed out again starts at 0 in every thread (issue #43).

The crash: a stage's hint movie started again (after a retry, or the title and back) read 0x7fbfffff7fbfffff as a
pointer in NuCachedSource2 or MoviePlayerMain. nn::movie::Initialize, IsInitialized and Finalize were stubbed by the
lift (free functions of the OS-facing namespace nn::movie), so the SDK's Initialize never ran and never allocated the
movie's TLS slot: its slot number stayed 0, the game's allocator-context slot (issue #42). Every movie thread wrote its
own data in the game's slot, and at its end the game's context destructor took that data back into the game's pool of
56 allocator contexts; the game handed it out again later and wrote a context over the next movie's memory.

Run as the SDK has it, Initialize allocates its slot with nn::os::SdkAllocateTlsSlot (slots 31 down to 17) and Finalize
frees it with nn::os::FreeTlsSlot, so each movie after a Finalize takes the slot again. That needs:
- the lift to leave the three nn::movie functions lifted (nx2/standalone.py, hle_set), checked here on fake modules;
- SdkAllocateTlsSlot on the runtime's slot table (host/hos_thread.c), as FreeTlsSlot, GetTlsValue and SetTlsValue
  are: lifted, it took slots from the lifted TlsManager's table, which the runtime's FreeTlsSlot never cleared, so the
  15 SDK slots ran out after 13 movies;
- a slot handed out with every thread's value for it at 0, as nn::os::AllocateTlsSlot does
  (ThreadManager::SetZeroToAllThreadsTlsSafe): a value a thread kept from the slot's last owner is not the new owner's,
  and since issue #42 it would reach the new owner's destructor at the thread's end.

The TLS slot section of host/hos_thread.c is cut out (tests/srccut.py) and compiled with stand-ins for a guest thread.

    python -I -B tests/test_tls_slot_reuse.py --cc cc
"""
import argparse
import contextlib
import importlib.util
import io
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT / 'nx2'))   # (python -I leaves it off the path: standalone.py imports kit and toolchain)
from srccut import between

RUN_ALL_ARGS = ["--cc", "{cc}"]

MOVIE = ["_ZN2nn5movie10InitializeEv", "_ZN2nn5movie13IsInitializedEv", "_ZN2nn5movie8FinalizeEv"]
SDK_ALLOC = "_ZN2nn2os18SdkAllocateTlsSlotEPNS0_7TlsSlotEPFvmE"
OTHER = "_ZN2nn5movie9OtherCallEv"   # (a free function of nn::movie that is not one of the three: still stubbed)

HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define HOS_TLS_SLOTS 32
typedef long LONG;
typedef struct { int unused; } SRWLOCK;
#define SRWLOCK_INIT {0}
static void AcquireSRWLockExclusive(SRWLOCK *l) { (void)l; }
static void ReleaseSRWLockExclusive(SRWLOCK *l) { (void)l; }
static void AcquireSRWLockShared(SRWLOCK *l) { (void)l; }
static void ReleaseSRWLockShared(SRWLOCK *l) { (void)l; }
static LONG InterlockedCompareExchange(volatile LONG *p, LONG v, LONG cmp) { LONG o = *p; if (o == cmp) *p = v; return o; }
typedef struct { uint64_t x[32]; } Ctx;
typedef struct HosThread { Ctx ctx; uint64_t tls_slots[HOS_TLS_SLOTS]; } HosThread;
/* the runtime's list of guest threads: a live thread that set values, and the one calling */
static HosThread th_a, th_boot;
static SRWLOCK threads_lock = SRWLOCK_INIT;
static HosThread *threads[1024] = {&th_a, &th_boot};
static int nthreads = 2;
static HosThread *cur = &th_boot;
static uint8_t guest[64];
#define G32(a) (*(uint32_t *)(guest + (a)))
#define ARG(n) (c->x[n])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define HLE(sym) void imp_##sym(Ctx *c)
static void *hos_guest_range(uint64_t a, uint64_t n) { (void)a; (void)n; return 0; }
static int game_dtor, stale_dtor;   /* the destructor calls seen: the game's with its value, the new owner's */
static void a64_icall(Ctx *c, uint64_t fn) {
    game_dtor += fn == 0x8091d020 && c->x[0] == 0x1100890;
    stale_dtor += fn == 0x80990000;
}
@TLS@
#if !HAVE_SDK_ALLOC   /* (a tree without it fails the check, not the build) */
static void imp__ZN2nn2os18SdkAllocateTlsSlotEPNS0_7TlsSlotEPFvmE(Ctx *c) { (void)c; }
#endif
static int fails;
static void check(const char *what, int ok) { printf("%s: %s\n", ok ? "ok" : "FAIL", what); fails += !ok; }
static uint32_t alloc(int sdk, uint64_t dtor, uint32_t *res) {
    Ctx *c = &th_boot.ctx;
    G32(0x10) = 0xffffffff;
    c->x[0] = 0x10, c->x[1] = dtor;
    if (sdk) imp__ZN2nn2os18SdkAllocateTlsSlotEPNS0_7TlsSlotEPFvmE(c);
    else imp__ZN2nn2os15AllocateTlsSlotEPNS0_7TlsSlotEPFvmE(c);
    *res = (uint32_t)c->x[0];
    return G32(0x10);
}
static void free_slot(uint32_t s) { th_boot.ctx.x[0] = s; imp__ZN2nn2os11FreeTlsSlotENS0_7TlsSlotE(&th_boot.ctx); }
static void set_in_a(uint32_t s, uint64_t v) {
    cur = &th_a, th_a.ctx.x[0] = s, th_a.ctx.x[1] = v;
    imp__ZN2nn2os11SetTlsValueENS0_7TlsSlotEm(&th_a.ctx);
    cur = &th_boot;
}
static uint64_t get_in_a(uint32_t s) {
    cur = &th_a, th_a.ctx.x[0] = s;
    imp__ZN2nn2os11GetTlsValueENS0_7TlsSlotE(&th_a.ctx);
    cur = &th_boot;
    return th_a.ctx.x[0];
}
int main(void) {
    uint32_t r;
    /* the game's allocator-context slot (issue #42), with its destructor */
    const uint32_t game = alloc(0, 0x8091d020, &r);
    set_in_a(game, 0x1100890);
    /* a slot a thread wrote and that was freed, handed out again with a destructor: the thread's old value is gone */
    const uint32_t s1 = alloc(0, 0, &r);
    set_in_a(s1, 0x7ad2a74008);
    free_slot(s1);
    const uint32_t s2 = alloc(0, 0x80990000, &r);
    check("a freed slot is handed out again", r == 0 && s2 == s1);
    check("a thread's value from the slot's last owner reads 0 for the new one", get_in_a(s2) == 0);
    tls_destructors(&th_a);
    check("and the new owner's destructor is not called with it at the thread's end", !stale_dtor);
    check("the game's slot keeps the thread's value", game_dtor == 1);
    free_slot(s2);
    if (!HAVE_SDK_ALLOC) {
        check("nn::os::SdkAllocateTlsSlot is the runtime's, on the runtime's slot table", 0);
        return 1;
    }
    /* nn::movie::Initialize, Finalize, Initialize */
    set_in_a(game, 0x1100890);
    const uint32_t m1 = alloc(1, 0, &r);
    check("SdkAllocateTlsSlot gives a slot of the SDK's range (31 down to 17)", r == 0 && m1 >= 17 && m1 <= 31);
    check("not the game's slot", m1 != game);
    set_in_a(m1, 0x7af0cdf008);
    check("the movie's value does not reach the game's slot", get_in_a(game) == 0x1100890);
    free_slot(m1);
    const uint32_t m2 = alloc(1, 0, &r);
    check("FreeTlsSlot frees an SDK slot: the next movie takes it again", r == 0 && m2 == m1);
    check("and reads 0 there in a thread that kept the last movie's value", get_in_a(m2) == 0);
    free_slot(m2);
    /* 15 SDK slots, then a refusal; never a slot the runtime's AllocateTlsSlot gave */
    int n = 0, bad = 0;
    for (; n < 20; n++) {
        const uint32_t s = alloc(1, 0, &r);
        if (r) break;
        bad += s == game || s < 17 || s > 31;
    }
    check("15 SDK slots, all in 31..17, then ResultOutOfResource", n == 15 && !bad && r == 0x1203);
    return fails != 0;
}
"""


def lift_check():
    spec = importlib.util.spec_from_file_location("standalone_under_test", ROOT / "nx2" / "standalone.py")
    assert spec and spec.loader
    standalone = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(standalone)
    names = MOVIE + [OTHER, SDK_ALLOC]
    sym = lambda name, defined: {"name": name, "defined": defined, "type": "func"}
    modules = [SimpleNamespace(name="main", symbols=[sym(n, False) for n in MOVIE + [OTHER]]),
               SimpleNamespace(name="sdk", symbols=[sym(n, True) for n in names])]
    real = standalone.implemented()   # (the runtime's HLE functions, from host/*.c as the lift reads them)
    with mock.patch.object(standalone, "implemented", lambda host=None: real), \
            contextlib.redirect_stdout(io.StringIO()):
        hle, stubbed = standalone.hle_set(modules)
    fails = 0
    for what, ok in [
            ("nn::movie::Initialize, IsInitialized and Finalize stay lifted (not stubbed)",
             not any(n in stubbed for n in MOVIE)),
            ("and are not hooked", not any(n in hle for n in MOVIE)),
            ("another free function of nn::movie is still stubbed", OTHER in stubbed),
            ("nn::os::SdkAllocateTlsSlot is hooked to the runtime's", SDK_ALLOC in hle)]:
        print("%s: %s" % ("ok" if ok else "FAIL", what))
        fails += not ok
    return fails


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    fails = lift_check()
    source = (ROOT / 'host/hos_thread.c').read_text()
    tls = between(source, '/* ---- TLS slots', '/* ---- ticks')
    with tempfile.TemporaryDirectory() as folder:
        c = Path(folder) / 'tls.c'
        exe = Path(folder) / 'tls.exe'
        have = int("HLE(%s)" % SDK_ALLOC in tls)
        c.write_text("#define HAVE_SDK_ALLOC %d\n" % have + HARNESS.replace('@TLS@', tls))
        subprocess.run([args.cc, '-std=c11', '-O1', '-Wall', '-Wextra', '-Wno-unused-function',
                        '-Wno-unused-variable', '-Werror', c, '-o', exe], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        sys.stderr.write(r.stderr)
        fails += r.returncode != 0
    if fails:
        sys.exit("FAIL: nn::movie's TLS slot is the game's, or a TLS slot is handed out again with its old values")
    print("PASS")


if __name__ == '__main__':
    main()
