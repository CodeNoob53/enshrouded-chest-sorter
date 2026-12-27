#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "rules.h"

// Decides which groups like to share a chest. All numbers come from the ini
// file: [balance] has the general ones, [affinity] the pairs of groups.
class Balance {
public:
    static Balance parse(std::string_view ini, const Rules& rules);

    // How willingly two groups share a chest, usually 0..100.
    int affinity(uint32_t a, uint32_t b, const Rules& rules) const;

    std::set<uint32_t> pair_categories;  // reserve room for close partners in these categories
    int same_category = 50;   // for pairs that [affinity] does not mention
    int other_category = 0;   // the same, if the categories differ
    int shared_chest = 30;    // the chest is shared by several groups anyway
    int crowded = 15;         // taken away for every group the chest already holds
    int stability = 50;       // extra points for keeping a group together in its current chest
    int already_there = 10;   // all of the group already lies in the chest

private:
    std::map<std::pair<uint32_t, uint32_t>, int> pairs_;
};
