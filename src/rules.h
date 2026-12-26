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

// "No group" for items that no rule matches.
inline constexpr uint32_t kNoGroup = UINT32_MAX;

class Rules {
public:
    // Parses [groups], [subgroups] and [categories]. The order of groups is the sort order.
    static Rules parse(std::string_view ini);

    // The first matching pattern wins, "!pattern" keeps items out of the group.
    // Unmatched items go last.
    Placement place(std::string_view name, uint8_t category) const;

    // A narrower kind inside the group, like maces among weapons, or kNoGroup.
    uint32_t subgroup(std::string_view name, uint8_t category, uint32_t group) const;

    size_t size() const { return groups_.size(); }

    // All levels share one numbering: groups, then subgroups, then categories.
    size_t subgroups_end() const { return groups_.size() + subgroups_.size(); }
    size_t total() const { return subgroups_end() + categories_.size(); }
    std::string_view group_name(uint32_t index) const;
    // The group of a subgroup. A group is its own parent.
    uint32_t parent(uint32_t index) const;
    // The category of a group or subgroup, like equipment for weapons and
    // armor, or kNoGroup. A category is its own category.
    uint32_t category(uint32_t index) const;

private:
    struct Group {
        std::string name;
        std::vector<std::string> patterns;
    };
    struct Subgroup : Group {
        uint32_t parent;
    };
    std::vector<Group> groups_;
    std::vector<Subgroup> subgroups_;
    struct Category {
        std::string name;
        std::vector<uint32_t> groups;
    };
    std::vector<Category> categories_;
};

// Case-insensitive match, '*' is any text and '?' is any character.
bool wildcard_match(std::string_view pattern, std::string_view text);

// "Material_T4_Iron_Bar" -> 4. Items without a tier return 0.
uint32_t tier_of(std::string_view name);
