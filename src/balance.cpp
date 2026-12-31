#include "balance.h"

#include <algorithm>
#include <charconv>

#include "ini.h"

namespace {

bool read_number(std::string_view text, int& value) {
    text = trim(text);
    int number = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), number);
    if (result.ec != std::errc() || result.ptr != text.data() + text.size()) return false;
    value = std::clamp(number, -1000, 1000);
    return true;
}

uint32_t find_group(std::string_view name, const Rules& rules) {
    for (uint32_t g = 0; g < rules.subgroups_end(); ++g) {
        if (rules.group_name(g) == name) return g;
    }
    return kNoGroup;
}

}  // namespace

Balance Balance::parse(std::string_view ini, const Rules& rules) {
    Balance balance;
    const auto category = [&](std::string_view name) {
        for (auto c = static_cast<uint32_t>(rules.subgroups_end()); c < rules.total(); ++c)
            if (rules.group_name(c) == name) return c;
        return kNoGroup;
    };
    for_each_entry(ini, "[balance]", [&](std::string_view key, std::string_view value) {
        if (key == "pair_categories") {
            for_each_part(value, ",", [&](std::string_view name) {
                if (const auto c = category(name); c != kNoGroup) balance.pair_categories.insert(c);
            });
        }
        if (key == "split_percent") read_number(value, balance.split_percent);
        if (key == "merge_percent") read_number(value, balance.merge_percent);
        if (key == "merge_stacks") read_number(value, balance.merge_stacks);
        if (key == "same_category") read_number(value, balance.same_category);
        if (key == "other_category") read_number(value, balance.other_category);
        if (key == "shared_chest") read_number(value, balance.shared_chest);
        if (key == "crowded") read_number(value, balance.crowded);
        if (key == "stability") read_number(value, balance.stability);
        if (key == "already_there") read_number(value, balance.already_there);
    });
    for_each_entry(ini, "[category_pairs]", [&](auto key, auto value) {
        const auto a = category(key), b = category(value);
        if (a != kNoGroup && b != kNoGroup && a != b) balance.category_pairs.emplace_back(a, b);
    });
    for_each_entry(ini, "[overflow]", [&](auto key, auto value) {
        const auto target = category(key);
        if (target == kNoGroup) return;
        for_each_part(value, ",", [&](auto name) {
            const auto group = find_group(name, rules);
            if (group < rules.size()) balance.overflow.emplace_back(group, target);
        });
    });
    // Tools = Armor 80, Weapons 20
    uint32_t family = 0;
    for_each_entry(ini, "[subgroup_families]", [&](auto key, auto value) {
        if (key.empty()) return;
        ++family;
        for_each_part(value, ",", [&](auto name) {
            const auto g = find_group(name, rules);
            if (g != kNoGroup && g >= rules.size()) balance.families.try_emplace(g, family);
        });
    });
    for_each_entry(ini, "[affinity]", [&](std::string_view key, std::string_view value) {
        const auto group = find_group(key, rules);
        for_each_part(value, ",", [&](std::string_view part) {
            const auto space = part.find_last_of(" \t");
            if (space == part.npos) return;
            const auto other = find_group(trim(part.substr(0, space)), rules);
            int number = 0;
            if (group == kNoGroup || other == kNoGroup || !read_number(part.substr(space), number)) return;
            balance.pairs_[std::minmax(group, other)] = number;
        });
    });
    balance.split_percent = std::clamp(balance.split_percent, 1, 100);
    balance.merge_percent = std::clamp(balance.merge_percent, 0, balance.split_percent - 1);
    balance.merge_stacks = std::max(0, balance.merge_stacks);
    return balance;
}

bool Balance::should_merge(size_t stacks, uint32_t slots) const {
    return stacks <= static_cast<size_t>(merge_stacks) || stacks * 100 <= uint64_t{slots} * merge_percent;
}

bool Balance::can_split(size_t stacks, uint32_t slots) const {
    return !should_merge(stacks, slots) && stacks * 100 >= uint64_t{slots} * split_percent;
}

int Balance::affinity(uint32_t a, uint32_t b, const Rules& rules) const {
    // The most precise pair wins: maces, then weapons.
    for (const auto x : {a, rules.parent(a)}) {
        for (const auto y : {b, rules.parent(b)}) {
            const auto found = pairs_.find(std::minmax(x, y));
            if (found != pairs_.end()) return found->second;
        }
    }
    const bool same = rules.parent(a) == rules.parent(b) ||
                      (rules.category(a) != kNoGroup && rules.category(a) == rules.category(b));
    return same ? same_category : other_category;
}
