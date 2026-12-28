#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "base_chests.h"
#include "chest_names.h"
#include "plan.h"
#include "rename.h"

// What the player reads in chest-sorter.log, in Ukrainian or in English.

// Actual order after transfers and the final in-chest order check.
std::string report_rarity(const std::vector<RawChest>& chests, const InstanceQualities& qualities);

// Input for sorter_bench before the mod moves stacks.
std::string bench_snapshot(const std::vector<RawChest>& chests);

// Which chests there are, what each one is for now and what goes where. chests
// are as they were before moving, really_moved tells if the plan was carried out.
std::string report(const std::vector<Chest>& chests, const Plan& plan, const ChestNames& names, bool ukrainian,
                   bool really_moved);

// Which chests have got another name.
std::string report_names(const std::vector<Rename>& renames, bool ukrainian);

// The texts of the game may hold markup like <keyitem>, the log does not need it.
std::string without_markup(std::string_view text);
