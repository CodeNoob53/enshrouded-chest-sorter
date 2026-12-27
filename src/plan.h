#pragma once
#include <cstdint>
#include <map>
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
    uint32_t only_item = 0;        // this one item fills the whole chest
    bool assigned = false;  // the groups were chosen by assign_groups
    bool spare = false;     // no group was left for it, so it only gives

    bool auto_named = false;  // last successful mod write still matches this chest

    bool protected_name(const ChestOptions& options) const {
        // The game rejects blank input. Only the exact command releases a protected chest.
        return !options.rename_chests && !auto_named && !name.empty() && name != "ECS AUTO";
    }

    bool takes_part() const { return accepts_deposits && !groups.empty(); }
    bool gives() const { return takes_part() || spare; }
};

struct Move {
    size_t from, to;  // indices of chests
    ChestStack stack;
    // For priority deposits, validate the amount left before this part.
    // Zero means an ordinary whole-stack move.
    uint32_t source_amount = 0;
};

struct Plan {
    std::vector<Move> moves;
    std::vector<Move> no_space;  // "to" is the preferred chest
};

// Looks at all chests together, gathers every group in one chest and names the
// chest after it. An item that fills a whole chest alone gets that chest, named
// after the item. A subgroup that fills a whole chest gets a chest of its own,
// what is left of it stays with the group. A group that needs several chests is
// divided by subgroups. If there are more groups than chests, small groups share
// one, if possible with groups of the same category. Such a chest is named after
// the category, and a chest without a common category gets no name.
// Protected chests are handled separately by plan_base, before assignment.
void assign_groups(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names,
                   const ChestOptions& options = {}, const Balance& balance = {});

// Works out where the stacks belong. Nothing is moved.
Plan plan_distribution(std::vector<Chest> chests);

// Roles from the last successful sort. Never retain stacks or game pointers.
struct Layout {
    struct Role {
        uint32_t slots, item;
        std::vector<uint32_t> groups;
        bool operator==(const Role&) const = default;
    };
    std::map<uint32_t, Role> roles;
    void remember(const std::vector<Chest>& chests);
};

// Both together, and such that sorting once more moves nothing or as little as
// possible: what lies where has an influence on what a chest is chosen for.
// Player chests receive matching stacks first, never give, and are excluded
// from automatic planning. Without assign only this first step is performed.
Plan plan_base(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names, const ChestOptions& options = {},
               const Balance& balance = {}, const Layout& previous = {});
