#pragma once
#include <cstddef>
#include <vector>

// Capacity must be sorted largest first. This is a fragmentation
// indicator, not proof that a better global layout exists.
inline size_t extra_chests(const std::vector<size_t>& capacity, size_t slots, size_t used) {
    size_t needed = 0;
    for (const auto n : capacity) {
        if (!slots) break;
        ++needed;
        slots = slots > n ? slots - n : 0;
    }
    return used > needed ? used - needed : 0;
}
