#include "rules.h"

#include <array>

namespace {

// keen::ItemCategory, in the order used by the game.
constexpr std::array<std::string_view, 17> kCategories = {
    "Customization", "Equipment",  "Weapons",      "Tools",      "Instrument", "FishingRod",
    "BuildTools",    "Consumables", "Ammunition",  "Materials",  "Blueprints", "Currency",
    "Collectibles",  "AnimalFood", "PetFood",      "WeaponGem",  "ColorPalette",
};

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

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
    bool in_groups = false;
    if (ini.starts_with("\xEF\xBB\xBF")) ini.remove_prefix(3);
    while (!ini.empty()) {
        const auto eol = ini.find('\n');
        const auto line = trim(ini.substr(0, eol));
        ini.remove_prefix(eol == ini.npos ? ini.size() : eol + 1);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            in_groups = line == "[groups]";
            continue;
        }
        const auto eq = line.find('=');
        if (!in_groups || eq == line.npos) continue;

        Group group{std::string(trim(line.substr(0, eq))), {}};
        auto rest = line.substr(eq + 1);
        while (!rest.empty()) {
            const auto comma = rest.find(',');
            const auto pattern = trim(rest.substr(0, comma));
            if (!pattern.empty()) group.patterns.emplace_back(pattern);
            rest.remove_prefix(comma == rest.npos ? rest.size() : comma + 1);
        }
        if (!group.patterns.empty()) rules.groups_.push_back(std::move(group));
    }
    return rules;
}

Placement Rules::place(std::string_view name, uint8_t category) const {
    for (uint32_t g = 0; g < groups_.size(); ++g) {
        const auto& patterns = groups_[g].patterns;
        for (uint32_t p = 0; p < patterns.size(); ++p) {
            if (matches(patterns[p], name, category)) return {g, p};
        }
    }
    return {static_cast<uint32_t>(groups_.size()), 0};
}

std::string_view Rules::group_name(uint32_t index) const {
    return index < groups_.size() ? std::string_view(groups_[index].name) : "(unmatched)";
}
