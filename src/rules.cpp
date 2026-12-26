#include "rules.h"

#include <algorithm>
#include <array>

#include "ini.h"

namespace {

// keen::ItemCategory, in the order used by the game.
constexpr std::array<std::string_view, 17> kCategories = {
    "Customization", "Equipment",  "Weapons",      "Tools",      "Instrument", "FishingRod",
    "BuildTools",    "Consumables", "Ammunition",  "Materials",  "Blueprints", "Currency",
    "Collectibles",  "AnimalFood", "PetFood",      "WeaponGem",  "ColorPalette",
};

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool matches(std::string_view pattern, std::string_view name, uint8_t category) {
    if (pattern.starts_with('@')) {
        return category < kCategories.size() && wildcard_match(pattern.substr(1), kCategories[category]);
    }
    return wildcard_match(pattern, name);
}

}  // namespace

bool wildcard_match(std::string_view pattern, std::string_view text) {
    size_t p = 0, t = 0, star = std::string_view::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        } else if (p < pattern.size() && (pattern[p] == '?' || lower(pattern[p]) == lower(text[t]))) {
            ++p;
            ++t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

uint32_t tier_of(std::string_view name) {
    for (size_t i = 0; i + 1 < name.size(); ++i) {
        const bool starts_word = i == 0 || name[i - 1] == '_';
        if (starts_word && name[i] == 'T' && is_digit(name[i + 1])) {
            return static_cast<uint32_t>(name[i + 1] - '0');
        }
    }
    return 0;
}

Rules Rules::parse(std::string_view ini) {
    Rules rules;
    for_each_entry(ini, "[groups]", [&](std::string_view name, std::string_view patterns) {
        Group group{std::string(name), {}};
        for_each_part(patterns, ",", [&](std::string_view pattern) { group.patterns.emplace_back(pattern); });
        if (!group.patterns.empty()) rules.groups_.push_back(std::move(group));
    });
    // Maces = Weapons: *_Mace*
    for_each_entry(ini, "[subgroups]", [&](std::string_view name, std::string_view value) {
        const auto colon = value.find(':');
        if (colon == value.npos) return;
        for (uint32_t g = 0; g < rules.groups_.size(); ++g) {
            if (rules.groups_[g].name != trim(value.substr(0, colon))) continue;
            Subgroup subgroup{{std::string(name), {}}, g};
            for_each_part(value.substr(colon + 1), ",",
                          [&](std::string_view pattern) { subgroup.patterns.emplace_back(pattern); });
            rules.subgroups_.push_back(std::move(subgroup));
        }
    });
    for_each_entry(ini, "[categories]", [&](std::string_view name, std::string_view groups) {
        Category category{std::string(name), {}};
        for_each_part(groups, ",", [&](std::string_view group) {
            for (uint32_t g = 0; g < rules.groups_.size(); ++g) {
                if (rules.groups_[g].name == group) category.groups.push_back(g);
            }
        });
        rules.categories_.push_back(std::move(category));
    });
    return rules;
}

Placement Rules::place(std::string_view name, uint8_t category) const {
    for (uint32_t g = 0; g < groups_.size(); ++g) {
        const auto& patterns = groups_[g].patterns;
        for (uint32_t p = 0; p < patterns.size(); ++p) {
            const std::string_view pattern = patterns[p];
            if (pattern.starts_with('!')) {
                if (matches(trim(pattern.substr(1)), name, category)) break;  // not for this group
            } else if (matches(pattern, name, category)) {
                return {g, p};
            }
        }
    }
    return {kNoGroup, 0};
}

uint32_t Rules::subgroup(std::string_view name, uint8_t category, uint32_t group) const {
    for (size_t s = 0; s < subgroups_.size(); ++s) {
        if (subgroups_[s].parent != group) continue;
        for (const auto& pattern : subgroups_[s].patterns) {
            if (matches(pattern, name, category)) return static_cast<uint32_t>(groups_.size() + s);
        }
    }
    return kNoGroup;
}

std::string_view Rules::group_name(uint32_t index) const {
    if (index < groups_.size()) return groups_[index].name;
    if (index < subgroups_end()) return subgroups_[index - groups_.size()].name;
    return index < total() ? std::string_view(categories_[index - subgroups_end()].name) : "(unmatched)";
}

uint32_t Rules::parent(uint32_t index) const {
    return index < groups_.size() || index >= subgroups_end() ? index : subgroups_[index - groups_.size()].parent;
}

uint32_t Rules::category(uint32_t index) const {
    if (index >= subgroups_end()) return index < total() ? index : kNoGroup;
    const auto group = parent(index);
    for (size_t c = 0; c < categories_.size(); ++c) {
        const auto& groups = categories_[c].groups;
        if (std::find(groups.begin(), groups.end(), group) != groups.end()) {
            return static_cast<uint32_t>(subgroups_end() + c);
        }
    }
    return kNoGroup;
}
