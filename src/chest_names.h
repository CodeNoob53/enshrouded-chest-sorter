#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rules.h"

// Names of chests: which name the mod gives to a group, and which groups the
// name of a chest stands for.
class ChestNames {
public:
    // Returns a text of the game in the language of the player, or nothing.
    using GameText = std::function<std::string(uint32_t id)>;

    // csv is chest-names.csv. A name is taken from the column of the language,
    // then from the game, then from the column "en". language is like "pt-BR".
    static ChestNames build(std::string_view csv, const Rules& rules, std::string_view language,
                            const GameText& game_text);

    // "Ore, Metal" -> both groups, in any language of the table. Unknown parts
    // are ignored. Case-insensitive.
    std::vector<uint32_t> groups_in(std::string_view chest_name) const;

    const std::string& display_name(uint32_t group) const { return display_[group]; }

private:
    std::vector<std::pair<std::wstring, uint32_t>> aliases_;
    std::vector<std::string> display_;
};

// The switches of [chests], 1 or 0.
struct ChestOptions {
    bool log_plan = false;       // write to the log what goes where
    bool move_items = false;     // really move the items
    bool assign = true;          // choose what each chest is for
    bool rename_chests = true;   // give names at all
    bool rename_my_names = true; // also replace names given by the player
    // Not in the file: the mod cannot change the name the player sees in the game
    // yet. Until it can, a chest called "Wood" must hold nothing but wood.
    bool can_rename = false;
};
ChestOptions read_chest_options(std::string_view ini);

// Splits CSV text. The separator, ',' or ';' or a tab, is taken from the first line.
std::vector<std::vector<std::string>> parse_csv(std::string_view text);
