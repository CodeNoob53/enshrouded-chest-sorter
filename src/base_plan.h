#pragma once
#include <vector>

#include "base_chests.h"
#include "chest_names.h"
#include "plan.h"
#include "rules.h"

// Turns what was read from the game into chests for the plan: the group,
// subgroup, category and name of every stack.
std::vector<Chest> make_chests(const std::vector<RawChest>& raw_chests, const Rules& rules, const ChestNames& names,
                               const ChestNames::GameText& game_text);
