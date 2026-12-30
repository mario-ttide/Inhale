// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <mutex>
#include <unordered_map>
#include "draw_key.h"

namespace mkwvk::kirby {

// Only streams used by a loaded attribute have a binding in build_graphics. A preceding
// effect can leave instance divisors on the others. Ignore them in the in-memory lookup of
// ready pipelines only. Disk keys, notes and the draw's fast path stay as they are.
inline uint64_t active_stream_key(KeyInputs k) {
    uint32_t used = 0;
    for (int i = 0; i < 16 && i < k.nvattr; ++i)
        if ((k.loads >> i) & 1) used |= 1u << (uint32_t(k.vattr[i]) >> 27);  // nvn_va_st::stream
    for (int i = 0; i < 16; ++i)
        if (!(used & (1u << i))) k.divisor[i] = 0;
    return mkwvk::pipeline_key(k);
}

// The loader and the replay can run on different threads. Two program objects with the same
// code and variant can require different layouts. Each keeps its own handle, even when two
// notes with different raw keys describe the same active streams. A null owner marks a
// deferred raw key, with no handle.
template <class Program>
class ReadyPipelines {
    struct Entry {
        const Program* owner;
        VkPipeline handle;
    };
    std::mutex mu;
    std::unordered_multimap<uint64_t, Entry> entries;
    std::atomic<size_t> count{0};

    // With mu held. The common case has one match.
    auto find(uint64_t key, const Program* owner) {
        auto [first, last] = entries.equal_range(key);
        for (; first != last; ++first)
            if (first->second.owner == owner) return first;
        return entries.end();
    }
    bool erase_deferred(uint64_t raw) {
        const auto it = find(raw, nullptr);
        if (it == entries.end()) return false;
        entries.erase(it);
        return true;
    }
    void publish() { count.store(entries.size(), std::memory_order_release); }

public:
    size_t size() const { return count.load(std::memory_order_acquire); }
    void defer(uint64_t raw) {
        std::lock_guard lk(mu);
        if (find(raw, nullptr) == entries.end()) {
            entries.emplace(raw, Entry{nullptr, VK_NULL_HANDLE});
            publish();
        }
    }
    bool keep(uint64_t active, uint64_t raw, const Program& owner, VkPipeline handle) {
        std::lock_guard lk(mu);
        erase_deferred(raw);
        const bool insert = find(active, &owner) == entries.end();
        if (insert) entries.emplace(active, Entry{&owner, handle});
        publish();
        return insert;
    }
    // A loader can see multiple raw keys for the same object. Skip a driver call only after
    // the first one succeeded. A deferred marker or another owner's handle cannot satisfy it.
    bool already_kept(uint64_t active, uint64_t raw, const Program& owner) {
        std::lock_guard lk(mu);
        if (find(active, &owner) == entries.end()) return false;
        if (erase_deferred(raw)) publish();
        return true;
    }
    bool foreign(uint64_t active, const Program& owner) {
        std::lock_guard lk(mu);
        auto [first, last] = entries.equal_range(active);
        for (; first != last; ++first)
            if (first->second.owner && first->second.owner != &owner) return true;
        return false;
    }
    void clear_deferred(uint64_t raw) {
        if (!size()) return;
        std::lock_guard lk(mu);
        if (erase_deferred(raw)) publish();
    }
    // A loader can finish a job between the draw's first lookup and this one. Check the
    // owner under the same lock as the transfer, even when the draw needs its own map key.
    VkPipeline take(uint64_t active, uint64_t raw, const Program& owner, bool& deferred) {
        std::lock_guard lk(mu);
        deferred = erase_deferred(raw);
        const auto k = find(active, &owner);
        if (k == entries.end()) {
            if (deferred) publish();
            return VK_NULL_HANDLE;
        }
        const VkPipeline kept = k->second.handle;
        entries.erase(k);
        publish();
        return kept;
    }
};

} // namespace mkwvk::kirby
