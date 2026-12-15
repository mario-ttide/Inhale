/* (inhale) The PC's RAM, for the sizes that grow with it (host/kirby_res.c: the render targets' pool's margin and the
   memory the game is told it has). Apart from kirby_res.c, whose test builds it as plain C11 on any system. */
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

/* The RAM in MB, 0 when not known */
uint64_t kirby_ram_mb(void) {
    static uint64_t mb = ~0ull;
    if (mb != ~0ull) return mb;
#ifdef _WIN32
    MEMORYSTATUSEX m;
    m.dwLength = sizeof m;
    mb = GlobalMemoryStatusEx(&m) ? m.ullTotalPhys >> 20 : 0;
#else
    const long pages = sysconf(_SC_PHYS_PAGES), page = sysconf(_SC_PAGE_SIZE);
    mb = pages > 0 && page > 0 ? ((uint64_t)pages * (uint64_t)page) >> 20 : 0;
#endif
    return mb;
}
