// gpu/vk/program_cache_name.h: two shader stores on one game folder each keep a program cache, and neither empties the other's.
// tests/test_program_cache_name.py builds and runs it in a folder of its own (argv[1]).
#include "../gpu/vk/program_cache_name.h"

#include <cstdint>
#include <cstdio>
#include <string>

static int failed = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        failed++;
        printf("FAIL: %s\n", what);
    }
}

constexpr uint32_t kMagic = 0x31505348;   // (vk_progcache.cpp kDiskMagic)

// What disk_init does with the file it picked, cut down: a file naming this store (or none) is kept, any other is started over,
// with this store in its head. Returns whether the file's records were kept
static bool open_cache(const std::string& path, uint32_t store) {
    const uint32_t named = program_cache_name::file_store(path, kMagic);
    const bool kept = program_cache_name::exists(path) && (named == 0 || named == store);
    if (!kept) {
        FILE* f = fopen(path.c_str(), "wb");
        const uint32_t h[2] = {kMagic, store};
        fwrite(h, 4, 2, f);
        fclose(f);
    }
    return kept;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string dir = argv[1];
    const std::string shared = dir + "/inhale_programs.bin";

    check(program_cache_name::of_store(shared, 0x9ebdcc65) == dir + "/inhale_programs_9ebdcc65.bin", "of_store's name");
    check(program_cache_name::of_store("a.b/inhale_programs", 1) == "a.b/inhale_programs_00000001", "of_store without an extension");

    // (no store: always the shared file)
    check(program_cache_name::pick(shared, 0, kMagic) == shared, "no store: the shared file");

    // (the player's store A starts on a folder with no cache: the shared file, made for A)
    const uint32_t A = 0xcd30b81d, B = 0x9ebdcc65;
    std::string a = program_cache_name::pick(shared, A, kMagic);
    check(a == shared, "the first store on a folder takes the shared file");
    check(!open_cache(a, A), "a new cache starts empty");

    // (a run of another store B, e.g. one started from a packaged app: its own file, A's left alone)
    std::string b = program_cache_name::pick(shared, B, kMagic);
    check(b == program_cache_name::of_store(shared, B), "another store gets a file of its own");
    check(!open_cache(b, B), "its own file starts empty");
    check(program_cache_name::file_store(shared, kMagic) == A, "the shared file still names the first store");

    // (they take turns, as the player's sessions and the app's runs did: each one's records are kept every time)
    for (int round = 0; round < 3; round++) {
        a = program_cache_name::pick(shared, A, kMagic);
        check(a == shared && open_cache(a, A), "the first store keeps its records after the other's run");
        b = program_cache_name::pick(shared, B, kMagic);
        check(b == program_cache_name::of_store(shared, B) && open_cache(b, B), "the other store keeps its records after the first's run");
    }

    // (the shared file deleted, the cache folder cleared in part: B stays in its own file, A makes the shared one again)
    remove(shared.c_str());
    check(program_cache_name::pick(shared, B, kMagic) == program_cache_name::of_store(shared, B), "a store with its own file stays there");
    check(program_cache_name::pick(shared, A, kMagic) == shared, "the shared file gone: the first store makes it again");

    // (a file that is no cache file names no store: the shared file, which disk_init starts over as before)
    FILE* f = fopen(shared.c_str(), "wb");
    fputs("not a cache", f);
    fclose(f);
    check(program_cache_name::pick(shared, 0x1234, kMagic) == shared, "a file that is not a cache is the shared file's to start over");

    if (!failed) printf("ok: two shader stores keep a program cache each\n");
    return failed ? 1 : 0;
}
