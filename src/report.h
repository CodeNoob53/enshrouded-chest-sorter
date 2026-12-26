#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "chest_names.h"
#include "plan.h"

// What the player reads in chest-sorter.log, in Ukrainian or in English.

// Which chests there are, what each one is for now and what goes where. chests
// are as they were before moving, really_moved tells if the plan was carried out.
std::string report(const std::vector<Chest>& chests, const Plan& plan, const ChestNames& names, bool ukrainian,
                   bool really_moved);

// The texts of the game may hold markup like <keyitem>, the log does not need it.
std::string without_markup(std::string_view text);
