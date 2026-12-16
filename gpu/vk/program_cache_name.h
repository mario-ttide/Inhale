// (inhale) Which file a run's program cache is: inhale_programs.bin, or a file of its shader store's own.
//
// The cache's records name places in the player's shader store (spirv_pack.h, in %LOCALAPPDATA%), and its head names that
// store: a run whose store is another one starts the whole file over (vk_progcache.cpp disk_init). Two stores on one game
// folder then took turns emptying it. A program started from a packaged app (the Claude desktop app, MSIX) sees a
// %LOCALAPPDATA% of that app's own, so every run started there made another store and emptied the player's cache, and their
// next session translated and built about a thousand programs and pipelines in play: 200-400 ms stops at each new area
// (2026-12-16). Now the file of another store is left as it is, and this store's records go to inhale_programs_<store>.bin.
// tests/test_program_cache_name.py.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <sys/stat.h>

namespace program_cache_name {

/// path's file name with _<store, 8 hex digits> before its extension: cache/inhale_programs.bin -> cache/inhale_programs_9ebdcc65.bin
inline std::string of_store(const std::string& path, uint32_t store) {
    const size_t slash = path.find_last_of("/\\");
    size_t dot = path.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) dot = path.size();
    char tag[16];
    snprintf(tag, sizeof tag, "_%08x", (unsigned)store);
    return path.substr(0, dot) + tag + path.substr(dot);
}

/// The store the cache file at path names (its second word), when its first is magic; 0 when it names none, or there is no such
/// file, or it is not a cache file
inline uint32_t file_store(const std::string& path, uint32_t magic) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 0;
    uint32_t head[2]{};
    const bool ok = fread(head, 4, 2, f) == 2 && head[0] == magic;
    fclose(f);
    return ok ? head[1] : 0;
}

inline bool exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

/// The file this run's program cache is. Without a store (0): the shared path. With one: the store's own file when it has one
/// already (a store that was once sent there stays there), or when the shared file names another store; else the shared path
inline std::string pick(const std::string& shared, uint32_t store, uint32_t magic) {
    if (!store) return shared;
    const std::string own = of_store(shared, store);
    if (exists(own)) return own;
    const uint32_t named = file_store(shared, magic);
    return named && named != store ? own : shared;
}

}  // namespace program_cache_name
