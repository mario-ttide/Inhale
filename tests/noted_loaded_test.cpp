// tests/test_noted_loaded.py: the graphics programs a note names that are in memory already (the preparation read or translated
// them in this start) are given to the step that builds their noted pipelines before the title (gpu/vk/noted_loaded.h), as
// precompile_at_create uses it.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../gpu/vk/noted_loaded.h"

static int failures = 0;
#define CHECK(x) do { if (!(x)) std::printf("failed: %s (line %d)\n", #x, __LINE__), failures++; } while (0)

struct Program {
    uint64_t key = 0, variant = 0;
    bool fallback = false, failed = false, compute = false;
    std::atomic<bool> ready{false};
};
using Programs = std::unordered_map<uint64_t, std::vector<std::unique_ptr<Program>>>;

static void add(Programs& programs, uint64_t key, uint64_t variant, bool ready = true, bool failed = false, bool compute = false,
                bool fallback = false) {
    auto p = std::make_unique<Program>();
    p->key = key, p->variant = variant, p->ready = ready, p->failed = failed, p->compute = compute, p->fallback = fallback;
    programs[key].push_back(std::move(p));
}

int main() {
    Programs programs;
    add(programs, 1, 0);                       // a noted program the preparation translated: no record left to find it by
    add(programs, 1, 7);                       // (its other variant: the note says which, the caller matches it)
    add(programs, 2, 0);                       // in memory, but no note names it: nothing to build
    add(programs, 3, 0);                       // noted, and given already (read in by the caller now)
    add(programs, 4, 0, false);                // noted, still translating
    add(programs, 5, 0, true, true);           // noted, its translation failed
    add(programs, 6, 0, true, false, true);    // noted key, but a compute program: no graphics pipeline
    add(programs, 8, 2, true, false, false, true);   // a noted mesh fallback program not given: its notes are built too
    add(programs, 9, 3);
    programs[10].push_back(nullptr);
    const std::unordered_set<uint64_t> noted{1, 3, 4, 5, 6, 8, 9, 10};
    const std::unordered_set<uint64_t> given{3};
    std::set<std::pair<uint64_t, uint64_t>> got;
    const size_t n = noted_loaded::each(programs, given, noted, [&](Program& p) { got.insert({p.key, p.variant}); });
    CHECK(n == 4 && got.size() == 4);
    CHECK(got.count({1, 0}) && got.count({1, 7}) && got.count({8, 2}) && got.count({9, 3}));
    CHECK(!got.count({2, 0}) && !got.count({3, 0}) && !got.count({4, 0}) && !got.count({5, 0}) && !got.count({6, 0}));
    // nothing in memory, nothing noted, or every key given: none
    CHECK(noted_loaded::each(Programs{}, given, noted, [](Program&) { failures++; }) == 0);
    CHECK(noted_loaded::each(programs, given, std::unordered_set<uint64_t>{}, [](Program&) { failures++; }) == 0);
    const std::unordered_set<uint64_t> all{1, 2, 3, 4, 5, 6, 8, 9, 10};
    CHECK(noted_loaded::each(programs, all, noted, [](Program&) { failures++; }) == 0);
    if (failures) return std::printf("%d checks failed\n", failures), 1;
    std::printf("noted_loaded: ok\n");
    return 0;
}
