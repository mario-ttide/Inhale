"""nn::os TLS slot destructors (issue #42): a slot allocated with a destructor (nn::os::AllocateTlsSlot's second
argument) has it called with the thread's value when a thread that set one ends, as the console does. The game hands each
thread one of 56 allocator contexts the first time it allocates and gets it back only from that destructor: with the
destructor never called, threads that come and go (a movie's) empty the pool, the next pop reads in front of it, and the
game's allocator is overwritten (the crash: an indirect jump to a heap address from 0x806831d0).

host/hos_thread.c's thread_main and its TLS slot section are cut out of the source (tests/srccut.py) and compiled with
stand-ins for the guest: a thread whose function sets values in three slots (one with a destructor, one without, one
with a destructor and a value of 0) ends, and the check reads which guest calls were made, in which order against the
SDK's exit hook and whether on a virtual core; then the same thread ends
again after the first slot was freed, and calls nothing. Run with --cc clang or gcc."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from srccut import block, between

RUN_ALL_ARGS = ["--cc", "{cc}"]

HARNESS = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define HOS_TLS_SLOTS 32
#define WINAPI
typedef uint32_t DWORD;
typedef long LONG;
typedef struct { int unused; } SRWLOCK;
#define SRWLOCK_INIT {0}
static void AcquireSRWLockExclusive(SRWLOCK *l) { (void)l; }
static void ReleaseSRWLockExclusive(SRWLOCK *l) { (void)l; }
static LONG InterlockedCompareExchange(volatile LONG *p, LONG v, LONG cmp) { LONG o = *p; if (o == cmp) *p = v; return o; }
typedef struct { uint64_t x[32]; uint64_t tpidr_el0; } Ctx;
typedef void (*A64Fn)(Ctx *c);
typedef struct HosThread {
    Ctx ctx;
    uint64_t guest_tt, entry, arg, stack, stack_size, id, tls_block, tlr;
    int priority, ideal_core;
    uint64_t core_mask;
    uint64_t tls_slots[HOS_TLS_SLOTS];
    char name[48];
} HosThread;
static _Thread_local HosThread *cur;
static SRWLOCK threads_lock = SRWLOCK_INIT;   /* (the runtime's list of threads: a slot handed out is zeroed in each) */
static HosThread *threads[1];
static int nthreads;
static int hos_trace;
static uint8_t guest[256];
/* the SDK's exit hook: a guest word at 0x40 holding the hook's address */
static const uint64_t hos_thread_start_hook = 0, hos_thread_exit_hook = 0x40;
#define EXIT_HOOK 0x80990100
#define GP(a) ((void *)(guest + (a)))
#define G32(a) (*(uint32_t *)GP(a))
#define G64(a) (*(uint64_t *)GP(a))
#define ARG(n) (c->x[n])
#define RET(v) (c->x[0] = (uint64_t)(v))
#define HLE(sym) void imp_##sym(Ctx *c)
static void *hos_guest_range(uint64_t a, uint64_t n) { (void)a; (void)n; return 0; }
static int env_on(const char *n) { (void)n; return 0; }
static void hos_log(const char *f, ...) { (void)f; }
static void hos_fatal(Ctx *c, const char *f, ...) { (void)c; (void)f; assert(!"fatal"); }
static int core_held;
static void hos_vcore_back(void) { core_held = 1; }
static void hos_vcore_away(void) { core_held = 0; }
/* the guest calls made: a destructor is a guest function */
static uint64_t called_fn[8], called_x0[8], value_seen[8];
static int held_seen[8];
static int ncalled;
static int dtor_slot;
static void a64_icall(Ctx *c, uint64_t fn) {
    assert(ncalled < 8);
    called_fn[ncalled] = fn, called_x0[ncalled] = c->x[0];
    value_seen[ncalled] = cur->tls_slots[dtor_slot];
    held_seen[ncalled] = core_held;
    ncalled++;
}
@TLS@
void imp__ZN2nn2os11SetTlsValueENS0_7TlsSlotEm(Ctx *c);
static uint32_t slot_with, slot_without, slot_zero;
static void entry(Ctx *c) {   /* the thread's function: a value in each slot */
    c->x[0] = slot_with, c->x[1] = 0x7800001230; imp__ZN2nn2os11SetTlsValueENS0_7TlsSlotEm(c);
    c->x[0] = slot_without, c->x[1] = 0x7800004560; imp__ZN2nn2os11SetTlsValueENS0_7TlsSlotEm(c);
    c->x[0] = slot_zero, c->x[1] = 0; imp__ZN2nn2os11SetTlsValueENS0_7TlsSlotEm(c);
}
static A64Fn a64_lookup(uint64_t a) { return a == 0x80001000 ? entry : 0; }
@MAIN@
static uint32_t alloc_slot(uint64_t key, uint64_t dtor) {
    HosThread boot = {0};
    cur = &boot;
    Ctx *c = &boot.ctx;
    c->x[0] = key, c->x[1] = dtor;
    imp__ZN2nn2os15AllocateTlsSlotEPNS0_7TlsSlotEPFvmE(c);
    assert(c->x[0] == 0);
    return G32(key);
}
static int run_thread(void) {   /* the guest calls made at the thread's end */
    static HosThread t;
    memset(&t, 0, sizeof t);
    t.entry = 0x80001000, t.stack = 0x1000, t.stack_size = 0x1000;
    ncalled = 0;
    thread_main(&t);
    return ncalled;
}
int main(void) {
    G64(0x40) = EXIT_HOOK;
    slot_with = alloc_slot(0x10, 0x8091d020);
    slot_without = alloc_slot(0x14, 0);
    slot_zero = alloc_slot(0x18, 0x80990000);
    dtor_slot = (int)slot_with;
    int n = run_thread();
    printf("guest calls at the thread's end: %d\n", n);
    for (int i = 0; i < n; i++) printf("  %#llx(%#llx)\n", (unsigned long long)called_fn[i], (unsigned long long)called_x0[i]);
    fflush(stdout);
    assert(n == 2 && called_fn[1] == EXIT_HOOK && "one destructor call, then the SDK's exit hook");
    assert(called_fn[0] == 0x8091d020 && called_x0[0] == 0x7800001230);
    assert(value_seen[0] == 0 && "the slot reads 0 while its destructor runs");
    assert(held_seen[0] && "the destructor runs on a virtual core");
    /* a freed slot calls no destructor: the thread's value stays, its slot is no longer the game's */
    {
        HosThread boot = {0};
        cur = &boot;
        boot.ctx.x[0] = slot_with;
        imp__ZN2nn2os11FreeTlsSlotENS0_7TlsSlotE(&boot.ctx);
    }
    n = run_thread();
    assert(n == 1 && called_fn[0] == EXIT_HOOK && "a freed slot's destructor is not called");
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    source = (ROOT / 'host/hos_thread.c').read_text()
    tls = between(source, '/* ---- TLS slots', '/* ---- ticks')
    thread_main = block(source, 'static DWORD WINAPI thread_main(')
    with tempfile.TemporaryDirectory() as folder:
        c = Path(folder) / 'tls.c'
        exe = Path(folder) / 'tls.exe'
        c.write_text(HARNESS.replace('@TLS@', tls).replace('@MAIN@', thread_main))
        subprocess.run([args.cc, '-std=c11', '-O1', '-Wall', '-Wextra', '-Wno-unused-function',
                        '-Werror', c, '-o', exe], check=True)
        r = subprocess.run([exe], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        sys.stderr.write(r.stderr)
        if r.returncode:
            sys.exit("FAIL: a thread's end does not call its TLS slots' destructors as nn::os does")
    print("PASS")


if __name__ == '__main__':
    main()
