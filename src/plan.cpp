#include "plan.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <map>
#include <optional>
#include <tuple>

namespace {

constexpr size_t kMaxNameLength = 50;  // characters

bool has(const std::vector<uint32_t>& groups, uint32_t group) {
    return std::find(groups.begin(), groups.end(), group) != groups.end();
}

// How well a stack fits into a chest, less is better. Maces belong in the
// chest for maces, then in the chest for weapons, then in the one for equipment.
enum Fit { kExact, kGeneral, kCategory, kWrong };

Fit fit(const Chest& chest, const ChestStack& stack) {
    if (!chest.takes_part()) return kWrong;
    if (stack.subgroup != kNoGroup && has(chest.groups, stack.subgroup)) return kExact;
    if (stack.group != kNoGroup && has(chest.groups, stack.group)) {
        return stack.subgroup == kNoGroup ? kExact : kGeneral;
    }
    return stack.category != kNoGroup && has(chest.groups, stack.category) ? kCategory : kWrong;
}

bool can_merge(const ChestStack& a, const ChestStack& b) {
    return a.item_id == b.item_id && a.instance_id == 0 && b.instance_id == 0 && a.amount < a.max_amount;
}

// Puts the whole stack into the chest or changes nothing.
bool put(Chest& chest, ChestStack stack) {
    uint32_t room = 0;
    for (const auto& s : chest.stacks) room += can_merge(s, stack) ? s.max_amount - s.amount : 0;
    if (room < stack.amount && chest.stacks.size() >= chest.slots) return false;
    for (auto& s : chest.stacks) {
        if (!can_merge(s, stack)) continue;
        const auto part = std::min(stack.amount, s.max_amount - s.amount);
        s.amount += part;
        stack.amount -= part;
        if (stack.amount == 0) return true;
    }
    chest.stacks.push_back(std::move(stack));
    return true;
}

// In the first pass every stack goes only to the chests that suit it best. In
// the second one a stack that found no room there may go to a general chest.
// This way no stack moves twice.
enum class Pass { Best, Fallback };

bool may_move(const std::vector<Chest>& chests, size_t from, size_t to, const ChestStack& stack, Pass pass) {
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

// "Swords, Axes" for kinds of one group, the category for several groups, and
// nothing if the groups have nothing in common.
std::string name_for(const std::vector<uint32_t>& groups, const Rules& rules, const ChestNames& names) {
    if (groups.empty()) return {};
    const auto all = [&](auto level) {
        return std::all_of(groups.begin(), groups.end(), [&](uint32_t g) { return level(g) == level(groups[0]); });
    };
    if (all([&](uint32_t g) { return rules.parent(g); })) {
        std::string name;
        for (const auto g : groups) name += (name.empty() ? "" : ", ") + names.display_name(g);
        const auto length = std::count_if(name.begin(), name.end(), [](char c) { return (c & 0xC0) != 0x80; });
        return groups.size() == 1 || static_cast<size_t>(length) <= kMaxNameLength
                   ? name
                   : names.display_name(rules.parent(groups[0]));
    }
    const auto category = rules.category(groups[0]);
    return category != kNoGroup && all([&](uint32_t g) { return rules.category(g); }) ? names.display_name(category)
                                                                                    : std::string();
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
                   s.amount == move.stack.amount && s.slot == move.stack.slot;
        }));
    }
    for (size_t k = 0; k < ring.size(); ++k) {
        auto move = waiting[ring[k]];
        move.to = waiting[ring[(k + 1) % ring.size()]].from;
        put(chests[move.to], move.stack);
        plan.moves.push_back(move);
    }
    return true;
}

std::string label(const Chest& chest) {
    const auto& name = chest.suggested_name.empty() ? chest.name : chest.suggested_name;
    return "#" + std::to_string(chest.id) + (name.empty() ? "" : " \"" + name + "\"");
}

std::string line(const std::vector<Chest>& chests, const Move& move) {
    const auto& item = move.stack.item_name;
    return "    " + std::to_string(move.stack.amount) + " x " +
           (item.empty() ? "item " + std::to_string(move.stack.item_id) : item) + ": " + label(chests[move.from]) +
           " -> " + label(chests[move.to]) + "\n";
}

}  // namespace

void assign_groups(std::vector<Chest>& chests, const Rules& rules, const ChestNames& names,
                   const ChestOptions& options, const Balance& balance) {
    std::vector<const Chest*> taking_part;
    std::vector<size_t> open;  // chests that need groups
    std::vector<char> named(rules.total());
    uint32_t full_chest = UINT32_MAX;
    for (size_t i = 0; i < chests.size(); ++i) {
        if (!chests[i].accepts_deposits || chests[i].slots == 0) continue;
        if (chests[i].groups.empty()) {
            if (!options.rename_my_names && !chests[i].name.empty()) continue;
            open.push_back(i);
        }
        for (const auto group : chests[i].groups) named[group] = 1;
        full_chest = std::min(full_chest, chests[i].slots);
        taking_part.push_back(&chests[i]);
    }
    // Subgroups ask only for chests they fill, the rest goes with the group.
    auto demand = count_slots(taking_part, rules.total());
    std::vector<char> separate(rules.total(), 1);
    std::vector<uint32_t> rests(rules.total());
    for (auto s = static_cast<uint32_t>(rules.size()); s < rules.subgroups_end(); ++s) {
        if (named[s]) continue;
        const auto rest = demand[s] % full_chest;
        separate[s] = demand[s] >= full_chest;
        demand[rules.parent(s)] += rest;
        demand[s] -= rest;
        rests[s] = rest;
    }

    // A name must stay true: "Ore" that also has to take cloth is "Resources".
    std::vector<size_t> groups_by_name;
    for (const auto& chest : chests) groups_by_name.push_back(chest.groups.size());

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
        if (!chests[i].takes_part()) continue;
        for (const auto group : chests[i].groups) give(i, group);
    }
    // What does not fit into the chests named after a subgroup.
    for (auto s = static_cast<uint32_t>(rules.size()); s < rules.subgroups_end(); ++s) {
        if (!named[s]) continue;
        demand[rules.parent(s)] += demand[s];
        demand[s] = 0;
    }

    // A group that needs several chests is divided by its subgroups, in the
    // order of the ini file: swords and axes here, bows and staves there.
    for (uint32_t g = 0; g < rules.size(); ++g) {
        if (named[g] || demand[g] <= full_chest) continue;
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
                if (!is_open && !options.rename_my_names) continue;  // takes nothing but its own groups
                const bool same = !chest.groups.empty() &&
                                  std::all_of(chest.groups.begin(), chest.groups.end(),
                                              [&](uint32_t other) { return related(g, other); });
                if (same) lack -= room[index];
            }
            // First by category, then by group. Chests that nobody lacks still
            // give the largest groups a place of their own.
            const auto score = std::max<int64_t>(lack, 0) * 100000 + demand[g];
            if (score > std::get<0>(best_group)) best_group = {score, g};
        }
        const auto group = std::get<1>(best_group);
        if (group == kNoGroup) break;
        size_t best = chests.size();
        for (const auto i : open) {
            if (!chests[i].groups.empty() || room[i] == 0) continue;
            if (best == chests.size() || content[i][group] > content[best][group]) best = i;
        }
        if (best == chests.size()) break;
        take(best, group);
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
            if (room[i] == 0 || !(is_open || (options.rename_my_names && chests[i].takes_part()))) continue;
            // The least willing neighbour decides.
            int score = groups.empty() ? balance.same_category : INT_MAX;
            for (const auto g : groups) score = std::min(score, balance.affinity(g, group, rules));
            if (shared(groups)) score += balance.shared_chest;
            if (!is_open) score += balance.named_chest;
            const auto held = std::min(content[i][group], *largest);
            score += balance.already_there * static_cast<int>(held) / static_cast<int>(*largest);
            const Rank rank{room[i] < *largest, -score, ~room[i], i};
            if (!best || rank < *best) best = rank;
        }
        if (!best) break;
        take(std::get<3>(*best), group);
    }
    for (size_t i = 0; i < chests.size(); ++i) {
        const bool is_open = std::find(open.begin(), open.end(), i) != open.end();
        if (!is_open && chests[i].groups.size() == groups_by_name[i]) continue;
        chests[i].spare = chests[i].groups.empty();
        chests[i].assigned = !chests[i].spare;
        chests[i].suggested_name = name_for(chests[i].groups, rules, names);
        if (!options.rename_chests) chests[i].suggested_name = chests[i].name;
        if (chests[i].suggested_name.empty() || chests[i].groups.size() < 2) continue;
        // The name of a category is a promise for all its groups.
        const auto category = rules.category(chests[i].groups[0]);
        if (category != kNoGroup && chests[i].suggested_name == names.display_name(category)) {
            chests[i].groups.push_back(category);
        }
    }
}

Plan plan_distribution(std::vector<Chest> chests) {
    Plan plan;
    for (const auto pass : {Pass::Best, Pass::Fallback}) {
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
                    const auto to = std::find_if(targets.begin(), targets.end(),
                                                 [&](size_t target) { return put(chests[target], stack); });
                    if (to != targets.end()) {
                        plan.moves.push_back({from, *to, stack});
                        stacks.erase(stacks.begin() + static_cast<ptrdiff_t>(i));
                        changed = true;
                        continue;
                    }
                    if (!targets.empty()) waiting.push_back({from, targets.front(), stack});
                    ++i;
                }
            }
            if (!changed) changed = exchange(chests, waiting, pass, plan);
        }
        plan.no_space = waiting;
    }
    return plan;
}

std::string describe(const std::vector<Chest>& chests, const Plan& plan, const Rules& rules) {
    std::string text = "Chests of this base: " + std::to_string(chests.size()) + "\n";
    for (const auto& chest : chests) {
        text += "    " + label(chest) + ": " + std::to_string(chest.stacks.size()) + " of " +
                std::to_string(chest.slots) + " slots used, ";
        if (chest.assigned) {
            text += (chest.suggested_name.empty()        ? "no new name"
                     : chest.suggested_name == chest.name ? "same name"
                                                          : "new name") +
                    std::string(", now ") +
                    (chest.name.empty() ? "none" : "\"" + chest.name + "\"") + ", groups:";
            for (const auto group : chest.groups) text += " [" + std::string(rules.group_name(group)) + "]";
        } else if (chest.spare) {
            text += "spare, would be emptied";
        } else if (chest.name.empty()) {
            text += "no name, left alone";
        } else if (chest.groups.empty()) {
            text += "name is not a group, left alone";
        } else {
            text += "groups:";
            for (const auto group : chest.groups) text += " [" + std::string(rules.group_name(group)) + "]";
        }
        if (!chest.accepts_deposits) text += ", deposits are switched off, left alone";
        text += "\n";
    }
    text += "Would move: " + std::to_string(plan.moves.size()) + " stacks\n";
    for (const auto& move : plan.moves) text += line(chests, move);
    if (!plan.no_space.empty()) {
        text += "Would stay, no space: " + std::to_string(plan.no_space.size()) + " stacks\n";
        for (const auto& move : plan.no_space) text += line(chests, move);
    }
    return text + "Nothing was moved, this version only writes the log";
}
