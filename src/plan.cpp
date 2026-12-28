#include "plan.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>

// Match the whole command, independent of the game's language and system locale.
bool Chest::auto_command() const {
    constexpr std::string_view command = "ecs auto";
    return std::equal(name.begin(), name.end(), command.begin(), command.end(), [](char input, char expected) {
        if (input >= 'A' && input <= 'Z') input = static_cast<char>(input + ('a' - 'A'));
        return input == expected;
    });
}

namespace {


bool has(const std::vector<uint32_t>& groups, uint32_t group) {
    return std::find(groups.begin(), groups.end(), group) != groups.end();
}

// How well a stack fits into a chest, less is better. Maces belong in the
// chest for maces, then in the chest for weapons, then in the one for equipment.
enum Fit { kItem, kExact, kGeneral, kCategory, kWrong };

Fit fit(const Chest& chest, const ChestStack& stack) {
    if (!chest.takes_part()) return kWrong;
    if (chest.only_item) return stack.item_id == chest.only_item && stack.instance_id == 0 ? kItem : kWrong;
    if (stack.subgroup != kNoGroup && has(chest.groups, stack.subgroup)) return kExact;
    if (stack.group != kNoGroup && has(chest.groups, stack.group)) {
        return stack.subgroup == kNoGroup ? kExact : kGeneral;
    }
    return stack.category != kNoGroup && has(chest.groups, stack.category) ? kCategory : kWrong;
}

bool can_merge(const ChestStack& a, const ChestStack& b) {
    return a.item_id == b.item_id && a.instance_id == 0 && b.instance_id == 0 && a.amount < a.max_amount;
}

// The move of a stack that was merged or divided on its way. It stays there.
constexpr size_t kMixed = SIZE_MAX - 1;

// Puts the whole stack into the chest or changes nothing.
bool put(Chest& chest, ChestStack stack) {
    uint32_t room = 0;
    for (const auto& s : chest.stacks) room += can_merge(s, stack) ? s.max_amount - s.amount : 0;
    if (room < stack.amount && chest.stacks.size() >= chest.slots) return false;
    for (auto& s : chest.stacks) {
        if (!can_merge(s, stack)) continue;
        const auto part = std::min(stack.amount, s.max_amount - s.amount);
        if (part == 0) continue;
        s.amount += part;
        stack.amount -= part;
        stack.move = kMixed;
        s.move = kMixed;  // its amount is no longer what the game has
        if (stack.amount == 0) return true;
    }
    chest.stacks.push_back(std::move(stack));
    return true;
}

// In the first pass every stack goes only to the chests that suit it best. In
// the second one a stack that found no room there may go to a general chest.
// If its best chest gets room later, it is sent there instead.
enum class Pass { Best, Fallback };

bool may_move(const std::vector<Chest>& chests, size_t from, size_t to, const ChestStack& stack, Pass pass) {
    if (stack.move == kMixed) return false;
    const auto now = fit(chests[from], stack), there = fit(chests[to], stack);
    if (there >= now) return false;
    if (pass == Pass::Fallback) return now == kWrong;
    return std::none_of(chests.begin(), chests.end(), [&](const Chest& c) { return fit(c, stack) < there; });
}

// The best fit first, then chests that already hold the item, then the most
// specific ones.
std::vector<size_t> targets_for(const std::vector<Chest>& chests, size_t from, const ChestStack& stack, Pass pass) {
    std::vector<std::tuple<Fit, bool, size_t, size_t>> ranked;
    for (size_t i = 0; i < chests.size(); ++i) {
        if (!may_move(chests, from, i, stack, pass)) continue;
        const auto& stacks = chests[i].stacks;
        const bool has_item = std::any_of(stacks.begin(), stacks.end(),
                                          [&](const ChestStack& s) { return s.item_id == stack.item_id; });
        ranked.emplace_back(fit(chests[i], stack), !has_item, chests[i].groups.size(), i);
    }
    std::sort(ranked.begin(), ranked.end());
    std::vector<size_t> result;
    for (const auto& entry : ranked) result.push_back(std::get<3>(entry));
    return result;
}

// How many slots every subgroup, and the rest of every group, fills in these
// chests once the stacks are merged.
std::vector<uint32_t> count_slots(const std::vector<const Chest*>& chests, size_t total) {
    struct Sum {
        uint64_t amount = 0;
        uint32_t max_amount = 1;
        size_t kind = 0;
    };
    std::map<uint32_t, Sum> mergeable;
    std::vector<uint32_t> slots(total);
    for (const auto* chest : chests) {
        for (const auto& s : chest->stacks) {
            const size_t kind = s.subgroup != kNoGroup ? s.subgroup : s.group;
            if (kind >= total) continue;
            if (s.instance_id) {
                ++slots[kind];
            } else {
                auto& sum = mergeable[s.item_id];
                sum = {sum.amount + s.amount, std::max(1u, s.max_amount), kind};
            }
        }
    }
    for (const auto& [id, sum] : mergeable) {
        slots[sum.kind] += static_cast<uint32_t>((sum.amount + sum.max_amount - 1) / sum.max_amount);
    }
    return slots;
}

// Full chests can still exchange stacks in a ring: each gives one and gets one.
bool find_ring(const std::vector<Chest>& chests, const std::vector<Move>& stuck, std::vector<size_t>& path,
               std::vector<char>& visited, size_t chest, Pass pass) {
    visited[chest] = 1;
    for (size_t i = 0; i < stuck.size(); ++i) {
        if (stuck[i].from != chest) continue;
        for (size_t to = 0; to < chests.size(); ++to) {
            if (visited[to] == 2 || !may_move(chests, chest, to, stuck[i].stack, pass)) continue;
            path.push_back(i);
            if (visited[to] == 1) {
                const auto start = std::find_if(path.begin(), path.end(), [&](size_t s) { return stuck[s].from == to; });
                path.erase(path.begin(), start);
                return true;
            }
            if (find_ring(chests, stuck, path, visited, to, pass)) return true;
            path.pop_back();
        }
    }
    visited[chest] = 2;
    return false;
}

// "Swords" for one kind, "Weapons" for several kinds of a group, the category for
// several groups, and nothing if the groups have nothing in common.
std::string name_for(const std::vector<uint32_t>& groups, const Rules& rules, const ChestNames& names) {
    if (groups.empty()) return {};
    const auto all = [&](auto level) {
        return std::all_of(groups.begin(), groups.end(), [&](uint32_t g) { return level(g) == level(groups[0]); });
    };
    if (groups.size() == 1) return names.display_name(groups[0]);
    if (all([&](uint32_t g) { return rules.parent(g); })) return names.display_name(rules.parent(groups[0]));
    const auto category = rules.category(groups[0]);
    return category != kNoGroup && all([&](uint32_t g) { return rules.category(g); }) ? names.display_name(category)
                                                                                    : std::string();
}

// Writes the move down. If the stack has moved before, it goes to the new chest
// at once: every stack moves only once. Returns the number of the move.
size_t record(Plan& plan, size_t from, size_t to, const ChestStack& stack) {
    if (stack.move < plan.moves.size()) {
        plan.moves[stack.move].to = to;
        return stack.move;
    }
    plan.moves.push_back({from, to, stack});
    return plan.moves.size() - 1;
}

bool exchange(std::vector<Chest>& chests, const std::vector<Move>& waiting, Pass pass, Plan& plan) {
    std::vector<char> visited(chests.size());
    std::vector<size_t> ring;
    for (size_t c = 0; c < chests.size() && ring.empty(); ++c) {
        if (!visited[c]) find_ring(chests, waiting, ring, visited, c, pass);
    }
    if (ring.empty()) return false;
    for (const auto i : ring) {
        const auto& move = waiting[i];
        auto& stacks = chests[move.from].stacks;
        stacks.erase(std::find_if(stacks.begin(), stacks.end(), [&](const ChestStack& s) {
            return s.item_id == move.stack.item_id && s.instance_id == move.stack.instance_id &&
                   s.amount == move.stack.amount && s.slot == move.stack.slot && s.move == move.stack.move;
        }));
    }
    for (size_t k = 0; k < ring.size(); ++k) {
        const auto& move = waiting[ring[k]];
        const auto to = waiting[ring[(k + 1) % ring.size()]].from;
        auto stack = move.stack;
        stack.move = record(plan, move.from, to, stack);
        put(chests[to], stack);
    }
    return true;
}

// Derive all short labels from the final stacks before expanding duplicates.
// An earlier split can make even an untouched chest's category unique.
void finalize_names(std::vector<Chest>& plan, const std::vector<Chest>& after, const Rules& rules, const ChestNames& names) {
    std::map<std::string, size_t> counts;
    for (size_t i = 0; i < plan.size(); ++i) {
        auto& c = plan[i];
        if (!c.assigned && !c.spare) continue;
        c.suggested_name.clear();
        const auto& stacks = after[i].stacks;
        if (!c.assigned || stacks.empty()) continue;
        if (c.only_item && !stacks.front().title.empty()) {
            c.suggested_name = stacks.front().title;
        } else {
            std::vector<uint32_t> groups;
            for (const auto& s : stacks) {
                if (s.group == kNoGroup) {
                    groups.clear();
                    break;
                }
                const auto g = s.subgroup != kNoGroup && has(c.groups, s.subgroup) ? s.subgroup : s.group;
                if (!has(groups, g)) groups.push_back(g);
            }
            c.suggested_name = name_for(groups, rules, names);
        }
        if (!c.suggested_name.empty()) ++counts[c.suggested_name];
    }
    for (size_t i = 0; i < plan.size(); ++i) {
        auto& c = plan[i];
        if (!c.assigned || c.only_item || c.suggested_name.empty() || counts[c.suggested_name] < 2) continue;
        std::set<uint32_t> groups;
        for (const auto& stack : after[i].stacks) groups.insert(stack.group);
        if (groups.empty() || groups.count(kNoGroup)) continue;
        const auto category = rules.category(*groups.begin());
        if (category == kNoGroup || !std::all_of(groups.begin(), groups.end(), [&](auto g) {
                return rules.category(g) == category;
            })) continue;
        if (groups.size() == 1) {
            // Distinguish two "Weapons" chests by the kinds actually inside.
            groups.clear();
            for (const auto& stack : after[i].stacks) {
                groups.insert(stack.subgroup == kNoGroup ? stack.group : stack.subgroup);
            }
        }
        std::string label;
        for (auto g : groups) {
            if (!label.empty()) label += ", ";
            label += names.display_name(g);
        }
        if (label.size() <= 256) c.suggested_name = label;
    }
}

}  // namespace

void assign_groups(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names,
                   const ChestOptions& options, const Balance& balance) {
    // Labels never select a group. Protected chests are filled by plan_base.
    for (auto& chest : chests) {
        chest.only_item = 0;
        chest.groups.clear();
        chest.assigned = chest.spare = false;
    }
    std::vector<const Chest*> taking_part;
    std::vector<size_t> open;  // chests that need groups
    std::vector<uint32_t> sizes;
    for (size_t i = 0; i < chests.size(); ++i) {
        if (!chests[i].accepts_deposits || chests[i].slots == 0) continue;
        if (chests[i].protected_name(options)) continue;
        open.push_back(i);
        sizes.push_back(chests[i].slots);
        taking_part.push_back(&chests[i]);
    }
    // The usual size: one small chest must not make the mod divide everything finer.
    std::sort(sizes.begin(), sizes.end());
    const uint32_t full_chest = sizes.empty() ? 1 : sizes[sizes.size() / 2];
    // Subgroups ask only for chests they fill, the rest goes with the group.
    auto demand = count_slots(taking_part, rules.total());

    // An item that fills a whole chest alone gets this chest for itself.
    std::vector<size_t> for_items;
    struct Supply {
        uint64_t amount = 0;
        uint32_t max_amount = 1, kind = kNoGroup;
        std::string title;
    };
    std::map<uint32_t, Supply> supplies;
    for (const auto* chest : taking_part) {
        for (const auto& s : chest->stacks) {
            const auto kind = s.subgroup != kNoGroup ? s.subgroup : s.group;
            if (s.instance_id || kind >= rules.total()) continue;
            auto& supply = supplies[s.item_id];
            supply.amount += s.amount;
            supply.max_amount = std::max(1u, s.max_amount);
            supply.kind = kind;
            supply.title = s.title;
        }
    }
    for (const auto& [item, supply] : supplies) {
        auto slots = static_cast<uint32_t>((supply.amount + supply.max_amount - 1) / supply.max_amount);
        for (;;) {
            // The chest that holds most of it already, then the largest one.
            const auto rank = [&, id = item](size_t c) {
                const auto& stacks = chests[c].stacks;
                return std::tuple(std::count_if(stacks.begin(), stacks.end(), [&](const ChestStack& s) { return s.item_id == id; }),
                                  chests[c].slots);
            };
            auto best = open.end();
            for (auto i = open.begin(); i != open.end(); ++i) {
                if (chests[*i].slots <= slots && (best == open.end() || rank(*i) > rank(*best))) best = i;
            }
            if (best == open.end()) break;
            auto& chest = chests[*best];
            chest.only_item = item;
            chest.groups = {supply.kind};
            chest.assigned = true;
            chest.spare = false;
            chest.suggested_name = supply.title.empty() ? names.display_name(supply.kind) : supply.title;
            slots -= chest.slots;
            demand[supply.kind] -= std::min(demand[supply.kind], chest.slots);
            for_items.push_back(*best);
            open.erase(best);
        }
    }

    std::vector<char> separate(rules.total(), 1);
    std::vector<uint32_t> rests(rules.total());
    for (auto s = static_cast<uint32_t>(rules.size()); s < rules.subgroups_end(); ++s) {
        const auto rest = demand[s] % full_chest;
        separate[s] = demand[s] >= full_chest;
        demand[rules.parent(s)] += rest;
        demand[s] -= rest;
        rests[s] = rest;
    }

    const auto has_item = [&](size_t i) { return std::find(for_items.begin(), for_items.end(), i) != for_items.end(); };

    std::vector<uint32_t> room(chests.size());
    std::vector<std::vector<uint32_t>> content(chests.size());
    std::vector<std::vector<uint32_t>> kinds;  // the same, but subgroups are never merged
    const auto give = [&](size_t chest, uint32_t group) {
        const auto part = std::min(room[chest], demand[group]);
        room[chest] -= part;
        demand[group] -= part;
    };
    for (size_t i = 0; i < chests.size(); ++i) {
        room[i] = chests[i].slots;
        content[i] = count_slots({&chests[i]}, rules.total());
        kinds.push_back(content[i]);
        for (auto s = static_cast<uint32_t>(rules.size()); s < rules.subgroups_end(); ++s) {
            if (!separate[s]) content[i][rules.parent(s)] += content[i][s];
        }
        if (has_item(i)) room[i] = 0;
    }

    // A group that needs several chests is divided by its subgroups, in the
    // order of the ini file: swords and axes here, bows and staves there.
    for (uint32_t g = 0; g < rules.size(); ++g) {
        if (demand[g] <= full_chest) continue;
        std::vector<std::pair<uint32_t, uint32_t>> parts;  // subgroup, slots
        uint32_t general = demand[g];
        for (auto s = static_cast<uint32_t>(rules.size()); s < rules.subgroups_end(); ++s) {
            if (rules.parent(s) != g || rests[s] == 0) continue;
            parts.emplace_back(s, rests[s]);
            general -= std::min(general, rests[s]);
        }
        if (parts.size() < 2) continue;
        if (general) parts.emplace_back(g, general);

        const auto is_free = [&](size_t i) { return chests[i].groups.empty() && room[i] >= full_chest; };
        const auto free = static_cast<uint32_t>(std::count_if(open.begin(), open.end(), is_free));
        const auto needed = (demand[g] + full_chest - 1) / full_chest;
        if (free < needed) continue;
        // Room that can stay empty so that a subgroup is not torn apart.
        auto slack = needed * full_chest - demand[g];
        for (size_t p = 0; p < parts.size();) {
            std::vector<std::pair<uint32_t, uint32_t>> bin;
            uint32_t left = full_chest;
            while (p < parts.size() && left) {
                auto& [kind, slots] = parts[p];
                if (slots > left && slots <= full_chest && left <= slack) {
                    slack -= left;
                    break;
                }
                const auto part = std::min(left, slots);
                bin.emplace_back(part, kind);
                left -= part;
                slots -= part;
                if (slots == 0) ++p;
            }
            const auto holds = [&](size_t i) {
                uint32_t sum = 0;
                for (const auto& [slots, kind] : bin) sum += kinds[i][kind];
                return sum;
            };
            size_t best = chests.size();
            for (const auto i : open) {
                if (is_free(i) && (best == chests.size() || holds(i) > holds(best))) best = i;
            }
            if (best == chests.size()) break;
            std::sort(bin.rbegin(), bin.rend());
            for (const auto& [slots, kind] : bin) {
                chests[best].groups.push_back(kind);
                room[best] -= slots;
                demand[g] -= std::min(demand[g], slots);
            }
        }
    }

    const auto related = [&](uint32_t a, uint32_t b) {
        return rules.parent(a) == rules.parent(b) ||
               (rules.category(a) != kNoGroup && rules.category(a) == rules.category(b));
    };
    const auto shared = [&](const std::vector<uint32_t>& groups) {
        return std::any_of(groups.begin(), groups.end(), [&](uint32_t g) {
            return g >= rules.subgroups_end() || rules.parent(g) != rules.parent(groups[0]);
        });
    };
    const auto take = [&](size_t chest, uint32_t group) {
        if (!has(chests[chest].groups, group)) chests[chest].groups.push_back(group);
        give(chest, group);
    };

    // Every free chest goes to the category that lacks room most, there to its
    // largest group, and to the chest that already holds most of that group.
    for (;;) {
        std::tuple<int64_t, uint32_t> best_group{0, kNoGroup};
        for (uint32_t g = 0; g < rules.subgroups_end(); ++g) {
            if (demand[g] == 0) continue;
            int64_t lack = 0;
            for (uint32_t other = 0; other < rules.subgroups_end(); ++other) {
                if (related(g, other)) lack += demand[other];
            }
            for (const auto& chest : chests) {
                const auto index = static_cast<size_t>(&chest - chests.data());
                const bool is_open = std::find(open.begin(), open.end(), index) != open.end();
                if (!is_open) continue;
                const bool same = !chest.groups.empty() &&
                                  std::all_of(chest.groups.begin(), chest.groups.end(),
                                              [&](uint32_t other) { return related(g, other); });
                if (same) lack -= room[index];
            }
            // First by category, then by group. Chests that nobody lacks go to
            // large groups and to categories with many groups for few chests.
            int64_t waiting = 0, places = 1;
            for (uint32_t other = 0; other < rules.size(); ++other) waiting += demand[other] && related(g, other);
            for (const auto& chest : chests) places += !chest.groups.empty() && related(g, chest.groups[0]);
            const auto score = std::max<int64_t>(lack, 0) * 100000 + demand[g] + balance.crowded * waiting / places;
            if (score > std::get<0>(best_group)) best_group = {score, g};
        }
        const auto group = std::get<1>(best_group);
        if (group == kNoGroup) break;
        size_t best = chests.size();
        for (const auto i : open) {
            if (!chests[i].groups.empty() || room[i] == 0) continue;
            // As much of the group as possible, then as few moves as possible,
            // then the smallest chest that will do.
            const auto rank = [&](size_t c) {
                return std::tuple(std::min(room[c], demand[group]), content[c][group], ~room[c]);
            };
            if (best == chests.size() || rank(i) > rank(best)) best = i;
        }
        if (best == chests.size()) break;
        take(best, group);
        // With fewer chests than groups, reserve space for the closest
        // partner before another empty chest separates the pair.
        if (group >= rules.size() || demand[group] || !room[best] ||
            !balance.pair_categories.contains(rules.category(group))) continue;
        const auto free = std::count_if(open.begin(), open.end(), [&](auto i) { return chests[i].groups.empty(); });
        if (std::count_if(demand.begin(), demand.end(), [](auto n) { return n > 0; }) <= free) continue;
        uint32_t partner = kNoGroup;
        int best_score = balance.same_category + std::max(0, balance.already_there);
        for (uint32_t other = 0; other < rules.size(); ++other) {
            if (!demand[other] || demand[other] > room[best] || !related(group, other)) continue;
            const auto score = balance.affinity(group, other, rules);
            if (score > best_score) {
                partner = other;
                best_score = score;
            }
        }
        if (partner != kNoGroup) take(best, partner);
    }

    // The other groups share, largest first.
    for (;;) {
        const auto largest = std::max_element(demand.begin(), demand.end());
        if (largest == demand.end() || *largest == 0) break;
        const auto group = static_cast<uint32_t>(largest - demand.begin());
        // Enough room comes first, then the score from the ini file.
        using Rank = std::tuple<bool, int, uint32_t, size_t>;
        std::optional<Rank> best;
        for (size_t i = 0; i < chests.size(); ++i) {
            const auto& groups = chests[i].groups;
            const bool is_open = std::find(open.begin(), open.end(), i) != open.end();
            if (!is_open || room[i] == 0) continue;
            // Keep the penalty for an unsuitable neighbour, but also reward
            // a close partner even if the chest contains unrelated materials.
            int score = groups.empty() ? balance.same_category : INT_MAX;
            const bool pair = balance.pair_categories.contains(rules.category(group));
            int bonus = 0;
            for (const auto g : groups) {
                const auto affinity = balance.affinity(g, group, rules);
                score = std::min(score, affinity);
                if (pair && related(g, group)) bonus = std::max(bonus, affinity - balance.same_category);
            }
            if (pair && score >= balance.same_category) {
                score = std::max(score, balance.same_category + bonus);
            }
            if (shared(groups)) score += balance.shared_chest;
            // Swords and axes are both weapons, so they count as one group.
            std::set<uint32_t> inside;
            for (const auto g : groups) inside.insert(rules.parent(g));
            if (!inside.empty()) score -= balance.crowded * static_cast<int>(inside.size() - 1);
            const auto held = std::min(content[i][group], *largest);
            score += balance.already_there * static_cast<int>(held) / static_cast<int>(*largest);
            const Rank rank{room[i] < *largest, -score, ~room[i], i};
            if (!best || rank < *best) best = rank;
        }
        if (!best) break;
        take(std::get<3>(*best), group);
    }
    // Chests of one size swap their roles if more stacks can stay where they are.
    const auto stay = [&](size_t chest, const std::vector<uint32_t>& groups) {
        Chest role;
        role.groups = groups;
        role.accepts_deposits = true;
        const auto& stacks = chests[chest].stacks;
        return std::count_if(stacks.begin(), stacks.end(), [&](const ChestStack& s) { return fit(role, s) != kWrong; });
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (size_t x = 0; x < open.size(); ++x) {
            for (size_t y = x + 1; y < open.size(); ++y) {
                const auto i = open[x], j = open[y];
                auto &a = chests[i].groups, &b = chests[j].groups;
                if (chests[i].slots != chests[j].slots || stay(i, a) + stay(j, b) >= stay(i, b) + stay(j, a)) continue;
                std::swap(a, b);
                changed = true;
            }
        }
    }

    for (size_t i = 0; i < chests.size(); ++i) {
        if (has_item(i)) continue;
        const bool is_open = std::find(open.begin(), open.end(), i) != open.end();
        if (!is_open) continue;
        chests[i].spare = chests[i].groups.empty();
        chests[i].assigned = !chests[i].spare;
        const auto label = name_for(chests[i].groups, rules, names);
        chests[i].suggested_name = label;
        if (label.empty() || chests[i].groups.size() < 2) continue;
        const auto category = rules.category(chests[i].groups[0]);
        if (category != kNoGroup && label == names.display_name(category)) {
            chests[i].groups.push_back(category);
        }
    }
}

namespace {

// Moves the stacks inside of chests and returns what was moved.
Plan carry_out(std::vector<Chest>& chests) {
    Plan plan;
    // Returns whether anything has moved.
    const auto run = [&](Pass pass) {
        bool any = false;
        std::vector<Move> waiting;
        // A move can free the slot another stack is waiting for, so repeat
        // until nothing changes. Every move improves the fit, so this ends.
        for (bool changed = true; changed;) {
            changed = false;
            waiting.clear();
            for (size_t from = 0; from < chests.size(); ++from) {
                if (!chests[from].gives()) continue;
                auto& stacks = chests[from].stacks;
                for (size_t i = 0; i < stacks.size();) {
                    const auto stack = stacks[i];
                    const auto targets = targets_for(chests, from, stack, pass);
                    const auto next = stack.move < plan.moves.size() ? stack.move : plan.moves.size();
                    auto moving = stack;
                    moving.move = next;
                    const auto to = std::find_if(targets.begin(), targets.end(),
                                                 [&](size_t target) { return put(chests[target], moving); });
                    if (to != targets.end()) {
                        record(plan, from, *to, stack);
                        stacks.erase(stacks.begin() + static_cast<ptrdiff_t>(i));
                        changed = true;
                        continue;
                    }
                    if (!targets.empty()) waiting.push_back({from, targets.front(), stack});
                    ++i;
                }
            }
            if (!changed) changed = exchange(chests, waiting, pass, plan);
            any |= changed;
        }
        plan.no_space = waiting;
        return any;
    };
    // A stack that found no room gets the slot of another one that suits a
    // different chest just as well: armor stays out of the chest for equipment
    // while weapons lie there and the chest for weapons has free slots.
    const auto make_room = [&](const Move& stuck) {
        const auto& home = chests[stuck.from].stacks;
        const auto same = [&](const ChestStack& s) {
            return s.item_id == stuck.stack.item_id && s.instance_id == stuck.stack.instance_id &&
                   s.amount == stuck.stack.amount && s.slot == stuck.stack.slot && s.move == stuck.stack.move;
        };
        if (std::none_of(home.begin(), home.end(), same)) return false;
        for (const auto to : targets_for(chests, stuck.from, stuck.stack, Pass::Fallback)) {
            for (size_t i = 0; i < chests[to].stacks.size(); ++i) {
                const auto other = chests[to].stacks[i];
                if (other.move == kMixed || fit(chests[to], other) == kWrong) continue;
                for (size_t place = 0; place < chests.size(); ++place) {
                    if (place == to || place == stuck.from || fit(chests[place], other) > fit(chests[to], other)) continue;
                    if (other.move < plan.moves.size() && plan.moves[other.move].from == place) continue;
                    auto trial = chests[place];
                    auto moving = other;
                    moving.move = other.move < plan.moves.size() ? other.move : plan.moves.size();
                    if (!put(trial, moving)) continue;
                    chests[place] = std::move(trial);
                    record(plan, to, place, other);
                    chests[to].stacks.erase(chests[to].stacks.begin() + static_cast<ptrdiff_t>(i));
                    // The freed slot is for this stack.
                    auto& from = chests[stuck.from].stacks;
                    moving = stuck.stack;
                    moving.move = stuck.stack.move < plan.moves.size() ? stuck.stack.move : plan.moves.size();
                    put(chests[to], moving);
                    record(plan, stuck.from, to, stuck.stack);
                    from.erase(std::find_if(from.begin(), from.end(), same));
                    return true;
                }
            }
        }
        return false;
    };
    for (bool changed = true; changed;) {
        do {
            run(Pass::Best);
        } while (run(Pass::Fallback));
        const auto stuck = plan.no_space;
        changed = std::any_of(stuck.begin(), stuck.end(), make_room);
    }
    return plan;
}

}  // namespace

void Layout::remember(const std::vector<Chest>& chests) {
    roles.clear();
    for (const auto& c : chests)
        if (c.accepts_deposits && c.slots) roles.emplace(c.id, Role{c.slots, c.only_item, c.groups});
}

Plan plan_distribution(std::vector<Chest> chests) { return carry_out(chests); }

static Plan fresh_plan(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names,
                       const ChestOptions& options, const Balance& balance, std::vector<Chest>& final_state) {
    constexpr int kAttempts = 12;
    const auto original = chests;
    auto candidate = original;
    assign_groups(candidate, rules, names, options, balance);
    Plan best;
    size_t least = SIZE_MAX;
    for (int attempt = 0; attempt < kAttempts && least; ++attempt) {
        auto after = candidate;
        auto plan = carry_out(after);
        // What would the next sort do with this result?
        for (size_t i = 0; i < after.size(); ++i) {
            after[i].groups = original[i].groups;
            after[i].suggested_name = original[i].suggested_name;
            after[i].assigned = after[i].spare = false;
        }
        assign_groups(after, rules, names, options, balance);
        const auto again = plan_distribution(after).moves.size();
        if (again < least) {
            least = again;
            chests = candidate;
            best = std::move(plan);
            if (!least) {
                final_state = std::move(after);
                break;
            }
            final_state = after;
        }
        // Try to go there at once.
        for (size_t i = 0; i < after.size(); ++i) after[i].stacks = original[i].stacks;
        candidate = std::move(after);
    }
    return best;
}

static Plan plan_roles(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names, const ChestOptions& options,
                       const Balance& balance, const Layout& previous, std::vector<Chest>& final_state) {
    if (balance.stability <= 0 || previous.roles.empty())
        return fresh_plan(chests, rules, names, options, balance, final_state);

    auto kept = chests;
    auto best = fresh_plan(chests, rules, names, options, balance, final_state);
    if (best.moves.empty()) return best;

    // Match by ID, never list order or name. Require explicit groups during
    // the trial: a category fallback could silently strand loot in the input chest.
    size_t matched = 0;
    for (auto& c : kept) {
        c.groups.clear();
        if (!c.accepts_deposits || !c.slots) continue;
        const auto it = previous.roles.find(c.id);
        if (it == previous.roles.end() || it->second.slots != c.slots) return best;
        ++matched;
        c.groups = it->second.groups;
        std::erase_if(c.groups, [&](auto g) { return g >= rules.subgroups_end(); });
        c.only_item = it->second.item;
        c.assigned = !c.groups.empty();
        c.spare = !c.assigned;
    }
    if (matched != previous.roles.size()) return best;

    // Use the fresh plan as a suggestion for groups seen for the first time.
    // Do not let those groups evict residents from a chest of another category.
    std::set<uint32_t> known;
    for (const auto& c : kept)
        for (const auto g : c.groups) known.insert(rules.parent(g));
    for (size_t i = 0; i < kept.size(); ++i) {
        auto& c = kept[i];
        if (!c.gives() || c.only_item) continue;
        for (const auto g : chests[i].groups) {
            if (g >= rules.subgroups_end() || known.contains(rules.parent(g))) continue;
            if (!c.spare && std::none_of(c.groups.begin(), c.groups.end(), [&](auto other) {
                    return rules.category(g) != kNoGroup && rules.category(g) == rules.category(other);
                })) continue;
            c.groups.push_back(g);
            c.spare = false;
            c.assigned = true;
        }
    }

    auto after = kept;
    auto plan = carry_out(after);
    // A protected chest has no saved groups. On release, try moving its
    // single group back from a shared chest instead of draining the fuller one.
    // Keep the original layout if that would cost more moves or strand items.
    for (size_t i = 0; i < kept.size(); ++i) {
        const auto& box = kept[i];
        if (!box.spare || !box.auto_command() || box.stacks.empty()) continue;
        const auto group = box.stacks.front().group;
        if (group == kNoGroup || !std::all_of(box.stacks.begin(), box.stacks.end(),
                [&](const auto& s) { return s.group == group; })) continue;

        auto trial = kept;
        bool shared = false;
        for (auto& source : trial) {
            if (source.groups.size() > 1 && !source.only_item && std::erase(source.groups, group))
                shared = true;
        }
        if (!shared) continue;
        trial[i].groups = {group};
        trial[i].spare = false;
        trial[i].assigned = true;
        auto result = trial;
        auto moves = carry_out(result);
        if (!moves.no_space.empty() || moves.moves.size() >= plan.moves.size()) continue;
        kept = std::move(trial);
        after = std::move(result);
        plan = std::move(moves);
    }

    // Release just enough space in a shared chest. If a group already
    // fills a chest alone, give only its overflow another destination.
    std::map<size_t, size_t> shortages;
    for (const auto& m : plan.no_space) ++shortages[m.to];
    std::vector<size_t> room;
    for (const auto& c : after) room.push_back(c.slots - std::min<size_t>(c.slots, c.stacks.size()));
    for (const auto& [from, needed] : shortages) {
        auto& source = kept[from];
        if (source.only_item || source.groups.empty()) return best;
        using Rank = std::tuple<bool, size_t, bool, int, size_t, size_t, uint32_t>;
        std::optional<Rank> choice;
        const auto consider = [&](uint32_t g, size_t cost, bool split) {
            if (cost < needed) return;
            for (size_t to = 0; to < kept.size(); ++to) {
                const auto& dest = kept[to];
                if (from == to || room[to] < cost || !dest.gives() || dest.only_item || has(dest.groups, g)) continue;
                int affinity = dest.spare ? balance.same_category : INT_MIN;
                bool mixed = false;
                for (const auto other : dest.groups) {
                    if (rules.category(g) != kNoGroup && rules.category(g) == rules.category(other))
                        affinity = std::max(affinity, balance.affinity(g, other, rules));
                    else mixed = true;
                }
                if (affinity == INT_MIN) continue;
                const Rank rank{split, cost, mixed, -affinity, ~room[to], to, g};
                if (!choice || rank < *choice) choice = rank;
            }
        };
        for (const auto g : source.groups) {
            const auto& stacks = after[from].stacks;
            if (source.groups.size() > 1) {
                const auto cost = std::count_if(stacks.begin(), stacks.end(),
                    [&](const auto& s) { return s.group == g || s.subgroup == g; });
                consider(g, static_cast<size_t>(cost), false);
            }
            // Prefer a whole group. If none fits, only the incoming group
            // may overflow, and only to a related chest or a spare one.
            if (std::all_of(plan.no_space.begin(), plan.no_space.end(), [&](const auto& m) {
                    return m.to != from || m.stack.group == g || m.stack.subgroup == g;
                })) consider(g, needed, true);
        }
        if (!choice) return best;
        const auto [split, cost, mixed, penalty, space, to, group] = *choice;
        if (!split) std::erase(source.groups, group);
        kept[to].groups.push_back(group);
        kept[to].assigned = true;
        kept[to].spare = false;
        room[to] -= cost;
    }
    if (!shortages.empty()) {
        after = kept;
        plan = carry_out(after);
    }
    if (!plan.no_space.empty() || plan.moves.size() >= best.moves.size()) return best;
    const auto saved = static_cast<int64_t>(best.moves.size() - plan.moves.size());
    if (!plan.moves.empty() && saved * balance.stability < balance.same_category) return best;

    // Check the simulated result before replacing the fresh plan.
    for (size_t i = 0; i < kept.size(); ++i) {
        auto& c = kept[i];
        if (!c.gives()) continue;
        const auto& stacks = after[i].stacks;
        for (const auto& s : stacks)
            if (fit(c, s) == kWrong) return best;
        // Roles can outlive their contents after a withdrawal or a merge.
        std::erase_if(c.groups, [&](auto g) {
            return std::none_of(stacks.begin(), stacks.end(), [&](const auto& s) {
                return s.group == g || s.subgroup == g;
            });
        });
        c.spare = c.groups.empty();
        c.assigned = !c.spare;
        if (c.only_item && (stacks.empty() || stacks.size() != c.slots)) return best;
    }
    final_state = std::move(after);
    chests = std::move(kept);
    return plan;
}

// A saved overflow role fits just as well as the original one. Once space
// reopens, prefer a dedicated chest without disturbing other residents.
static void reclaim_overflow(std::vector<Chest>& chests, std::vector<Chest>& after, Plan& plan) {
    if (!plan.no_space.empty()) return;
    std::map<uint32_t, std::vector<size_t>> homes;
    for (size_t i = 0; i < chests.size(); ++i) {
        const auto& c = chests[i];
        if (!c.takes_part() || c.only_item || c.groups.size() != 1) continue;
        const auto role = c.groups.front();
        const auto& stacks = after[i].stacks;
        if (!stacks.empty() && std::all_of(stacks.begin(), stacks.end(), [&](const auto& s) {
                return s.group == role || s.subgroup == role;
            })) homes[role].push_back(i);
    }
    if (homes.empty()) return;
    for (size_t from = 0; from < chests.size(); ++from) {
        auto& source = chests[from];
        if (!source.takes_part() || source.only_item || source.groups.size() < 2) continue;
        auto& stacks = after[from].stacks;
        if (std::any_of(stacks.begin(), stacks.end(),
                        [&](const auto& s) { return fit(source, s) >= kCategory; })) continue;
        const auto removed = std::erase_if(stacks, [&](const ChestStack& s) {
            // Only original slots are safe to move. Never undo a more specific fit.
            if (s.move != SIZE_MAX || s.group == kNoGroup) return false;
            const auto role = s.subgroup != kNoGroup && has(source.groups, s.subgroup) ? s.subgroup : s.group;
            const auto it = homes.find(role);
            if (it == homes.end()) return false;
            for (const auto to : it->second) {
                auto moving = s;
                moving.move = plan.moves.size();
                if (!put(after[to], moving)) continue;
                plan.moves.push_back({from, to, s});
                return true;
            }
            return false;
        });
        if (!removed) continue;
        std::erase_if(source.groups, [&](auto g) {
            return std::none_of(stacks.begin(), stacks.end(),
                                [&](const auto& s) { return s.group == g || s.subgroup == g; });
        });
        source.spare = source.groups.empty();
        source.assigned = !source.spare;
    }
}

// Split whole groups only after normal deposits and overflow have had first
// claim on space. Use the smallest spares first, leaving larger ones available.
static void split_mixed(std::vector<Chest>& chests, std::vector<Chest>& after, Plan& plan,
                        const Rules& rules, const Balance& balance) {
    if (!plan.no_space.empty()) return;
    std::vector<size_t> empty;
    for (size_t i = 0; i < chests.size(); ++i) {
        const auto& c = chests[i];
        if (c.spare && c.accepts_deposits && c.slots && c.stacks.empty()) empty.push_back(i);
    }
    if (empty.empty()) return;
    std::sort(empty.begin(), empty.end(), [&](size_t a, size_t b) {
        return std::tie(chests[a].slots, chests[a].id) < std::tie(chests[b].slots, chests[b].id);
    });

    // A group spread across several chests, in transit or already merged
    // cannot be moved as a unit from one set of original inventory slots.
    std::map<uint32_t, size_t> home;
    for (const auto& m : plan.moves) home[m.stack.group] = SIZE_MAX;
    for (size_t i = 0; i < after.size(); ++i) {
        if (!after[i].accepts_deposits) continue;
        for (const auto& s : after[i].stacks) {
            auto& owner = home.try_emplace(s.group, i).first->second;
            if (owner != i || s.move != SIZE_MAX) owner = SIZE_MAX;
        }
    }
    for (const auto to : empty) {
        // Prefer two single-group chests, then separate less compatible groups.
        // Break ties by the number of stacks moved, independent of list order.
        using Rank = std::tuple<bool, int, size_t, uint32_t, uint32_t, size_t>;
        std::optional<Rank> choice;
        for (size_t from = 0; from < chests.size(); ++from) {
            const auto& c = chests[from];
            if (!c.takes_part() || c.only_item || c.groups.size() < 2) continue;
            std::map<uint32_t, size_t> counts;
            for (const auto& s : after[from].stacks) ++counts[s.group];
            // Do not strip a category fallback if any resident relies on it.
            if (counts.size() < 2 || counts.contains(kNoGroup) ||
                std::any_of(after[from].stacks.begin(), after[from].stacks.end(),
                            [&](const auto& s) { return fit(c, s) >= kCategory; })) continue;
            for (const auto& [group, count] : counts) {
                if (count > chests[to].slots || home.at(group) != from) continue;
                int affinity = INT_MIN;
                for (const auto& [other, amount] : counts)
                    if (other != group) affinity = std::max(affinity, balance.affinity(group, other, rules));
                Rank rank{counts.size() != 2, affinity, count, group, c.id, from};
                if (!choice || rank < *choice) choice = rank;
            }
        }
        if (!choice) continue;
        const auto [mixed, affinity, count, group, id, from] = *choice;
        auto& source = chests[from];
        auto& dest = chests[to];
        auto& stacks = after[from].stacks;
        for (const auto& stack : stacks) {
            if (stack.group != group) continue;
            plan.moves.push_back({from, to, stack});
            after[to].stacks.push_back(stack);
        }
        std::erase_if(stacks, [&](const auto& s) { return s.group == group; });
        std::erase_if(source.groups, [&](auto g) {
            return g >= rules.subgroups_end() || rules.parent(g) == group;
        });
        dest.groups = {group};
        dest.assigned = true;
        dest.spare = false;
    }
}

static Plan plan_automatic(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names,
                           const ChestOptions& options, const Balance& balance, const Layout& previous) {
    std::vector<Chest> after;
    auto plan = plan_roles(chests, rules, names, options, balance, previous, after);
    reclaim_overflow(chests, after, plan);
    split_mixed(chests, after, plan, rules, balance);
    finalize_names(chests, after, rules, names);
    return plan;
}

// Give the automatic planner only the remaining inventory. Even its overflow,
// ring exchanges and space-making passes cannot take from a player's chest.
Plan plan_base(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names, const ChestOptions& options,
               const Balance& balance, const Layout& previous) {
    std::vector<size_t> locked, free;
    for (size_t i = 0; i < chests.size(); ++i) {
        if (chests[i].protected_name(options)) {
            locked.push_back(i);
            chests[i].assigned = chests[i].spare = false;
            chests[i].only_item = 0;
            chests[i].suggested_name = chests[i].name;
            chests[i].groups.clear();
        } else {
            free.push_back(i);
        }
    }
    if (locked.empty()) {
        if (!options.assign) return {};
        return plan_automatic(chests, rules, names, options, balance, previous);
    }

    Plan result;
    auto working = chests;
    Layout prior = previous;
    for (const auto i : locked) prior.roles.erase(chests[i].id);
    std::vector<Chest> automatic;
    for (const auto from : free) {
        auto& source = working[from];
        if (source.accepts_deposits) {
            for (auto& stack : source.stacks) {
                for (const auto to : locked) {
                    const auto& dest = chests[to];
                    if (!dest.accepts_deposits || !dest.slots) continue;
                    // Match original item IDs only, regardless of what the label says.
                    if (std::none_of(dest.stacks.begin(), dest.stacks.end(),
                                     [&](const auto& s) { return s.item_id == stack.item_id; })) continue;
                    auto& target = working[to];
                    auto part = stack;
                    if (target.stacks.size() >= target.slots) {
                        // A full chest may still have room in several partial stacks.
                        uint64_t room = 0;
                        for (const auto& s : target.stacks)
                            if (can_merge(s, stack)) room += s.max_amount - s.amount;
                        if (!room) continue;
                        if (room < part.amount) part.amount = static_cast<uint32_t>(room);
                    }
                    if (!put(target, part)) continue;
                    result.moves.push_back({from, to, part, stack.amount});
                    stack.amount -= part.amount;
                    if (!stack.amount) break;
                }
            }
            std::erase_if(source.stacks, [](const ChestStack& stack) { return !stack.amount; });
        }
        automatic.push_back(std::move(source));
    }
    if (!options.assign || automatic.empty()) return result;
    auto rest = plan_automatic(automatic, rules, names, options, balance, prior);
    for (size_t i = 0; i < free.size(); ++i) {
        // Reports and the transaction builder refer to the original slot numbers.
        automatic[i].stacks = std::move(chests[free[i]].stacks);
        chests[free[i]] = std::move(automatic[i]);
    }
    const auto append = [&](const std::vector<Move>& moves, std::vector<Move>& out) {
        for (const auto& m : moves) out.push_back({free[m.from], free[m.to], m.stack});
    };
    append(rest.moves, result.moves);
    append(rest.no_space, result.no_space);
    return result;
}
