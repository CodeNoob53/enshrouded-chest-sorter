#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "balance.h"
#include "chest_names.h"
#include "rules.h"

struct ChestStack {
    uint32_t item_id;
    uint32_t instance_id;  // not 0 for items with their own state, these never merge
    uint32_t amount;
    uint32_t max_amount;
    uint32_t group;
    std::string item_name;
    uint32_t subgroup = kNoGroup;
    uint32_t category = kNoGroup;
    uint32_t slot = UINT32_MAX;  // where it lies now
    std::string title;           // the name the player sees
    size_t move = SIZE_MAX;      // used while planning: the move that brought it here
};

struct Chest {
    uint32_t id = 0;
    std::string name;
    std::vector<uint32_t> groups;  // empty: the mod leaves this chest alone
    std::string suggested_name;    // empty if the groups have nothing in common
    bool accepts_deposits = false;
    uint32_t slots = 0;
    std::vector<ChestStack> stacks;
    bool assigned = false;  // the groups were chosen by assign_groups
    bool spare = false;     // no group was left for it, so it only gives

    bool takes_part() const { return accepts_deposits && !groups.empty(); }
    bool gives() const { return takes_part() || spare; }
};

struct Move {
    size_t from, to;  // indices of chests
    ChestStack stack;
};

struct Plan {
    std::vector<Move> moves;
    std::vector<Move> no_space;  // "to" is the preferred chest
};

// Looks at all chests together, gathers every group in one chest and names the
// chest after it. A subgroup that fills a whole chest gets a chest of its own,
// what is left of it stays with the group. A group that needs several chests is
// divided by subgroups. If there are more groups than chests, small groups share
// one, if possible with groups of the same category. Such a chest is named after
// the category, and a chest without a common category gets no name. Chests already
// named after a group keep the name as long as nothing else has to share them.
// With rename_my_names off, a chest with any name keeps it and takes nothing else.
// While the mod cannot rename (can_rename), a chest named after a group takes
// nothing else either. One named after a category takes all of that category.
void assign_groups(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names,
                   const ChestOptions& options = {}, const Balance& balance = {});

// Works out where the stacks belong. Nothing is moved.
Plan plan_distribution(std::vector<Chest> chests);

// Both together, and such that sorting once more moves nothing or as little as
// possible: what lies where has an influence on what a chest is chosen for.
// Without options.assign the chests keep the groups they have.
Plan plan_base(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names, const ChestOptions& options = {},
               const Balance& balance = {});
