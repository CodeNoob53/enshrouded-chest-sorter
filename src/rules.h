#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Position of an item in the configured order: group first, then the pattern
// inside the group that matched it.
struct Placement {
    uint32_t group;
    uint32_t pattern;
};

class Rules {
public:
    // Parses the [groups] section. The order of groups is the sort order.
    static Rules parse(std::string_view ini);

    // The first matching pattern wins. Unmatched items go last.
    Placement place(std::string_view name, uint8_t category) const;

    size_t size() const { return groups_.size(); }
    std::string_view group_name(uint32_t index) const;

private:
    struct Group {
        std::string name;
        std::vector<std::string> patterns;
    };
    std::vector<Group> groups_;
};

// Case-insensitive match, '*' is any text and '?' is any character.
bool wildcard_match(std::string_view pattern, std::string_view text);

// "Material_T4_Iron_Bar" -> 4. Items without a tier return 0.
uint32_t tier_of(std::string_view name);
