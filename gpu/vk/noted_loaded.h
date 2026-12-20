// (inhale) The graphics programs a start has in memory already when precompile_at_create (vk_draw.cpp) builds the noted
// pipelines of the programs it holds, before the title. tests/test_noted_loaded.py
//
// Under RX_VK_LOAD=create a program's noted pipelines are made when the game makes the program (vk_programs.cpp
// load_at_create), found by its records in the program cache's list. The start that prepared the shaders (a first start, a new
// build, the cache dropped) has read or translated the state lists' programs already, and those have no record left in that
// list: their create calls queued nothing, and every one of their pipelines was made at its first draw, 984 of them in a
// 60-second walk, 200-400 ms stops at each new area. Those in memory are given to the same pass now, as upstream gives it the
// mesh fallback's (fallback_loaded.h).
#pragma once
#include <cstddef>

namespace noted_loaded {

/// fn(program) for every translated graphics program in `programs` (key -> its variants) whose key is in `noted` (a note names
/// it) and not in `given` (the keys the caller holds already: all of their variants went to it). Returns how many
template <class Programs, class Given, class Noted, class Fn>
size_t each(const Programs& programs, const Given& given, const Noted& noted, Fn&& fn) {
    size_t n = 0;
    if (noted.empty()) return 0;
    for (const auto& kv : programs) {
        if (given.count(kv.first) || !noted.count(kv.first)) continue;
        for (const auto& p : kv.second)
            if (p && !p->compute && !p->failed && p->ready.load()) n++, fn(*p);
    }
    return n;
}

}   // namespace noted_loaded
