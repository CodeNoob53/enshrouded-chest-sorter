// The test bench: fills chests with real items of the game, presses Sort without
// the game and shows how good the result is. See docs/BENCH.md.
//
//   sorter_bench <enshrouded.exe> <game-data> <config> <bases.ini> [options]
//     --language 34           language of the item names, 1 English, 34 Ukrainian
//     --try "shared_chest=0" the same with another setting of [balance] or
//                             [affinity]; "Tools=Armor 90, Weapons 5; same_category=60"
//                             changes several. Can be repeated.
//     --show "First days"     prints this base before and after
//     --deposit 3 12345       add one item with ID 12345 to chest 3 of a snapshot after settling
//     --export-layout <path>  export a migration seed from an already sorted snapshot
//     --layout-dir <path>     persist the first snapshot sort across runs (positions by row)
//     --save                  keeps the results as the new baseline
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "base_chests.h"
#include "base_plan.h"
#include "fake_world.h"
#include "game_text.h"
#include "hook.h"
#include "ini.h"
#include "plan.h"
#include "layout_store.h"
#include "metrics.h"
#include "report.h"
#include "scan.h"
#include "sorter.h"
#include "transfer.h"

namespace {

namespace fs = std::filesystem;

constexpr uint32_t kSlots = 24;
constexpr size_t kInfoFlags = 0x5DC;
constexpr uint8_t kHasOwnState = 2;  // every weapon is an entity of its own
constexpr uint32_t kUkrainian = 34;
constexpr uint32_t kVariants = 10;  // of every base that is made by chance

[[noreturn]] void fail(const std::string& why) {
    std::printf("%s\n", why.c_str());
    std::exit(2);
}

std::string read_file(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) fail("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(file), {}};
}

struct Item {
    uint32_t id;
    const uint8_t* info;
    std::string name;
    uint32_t group;
};

// The items a player can have, as described in the files of the game.
std::vector<Item> read_items(const std::string& data, const Rules& rules, const ChestNames::GameText& text, bool include_all) {
    std::vector<Item> items;
    uint32_t count = 0;
    std::memcpy(&count, data.data(), 4);
    size_t position = 4;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t size = 0, id = 0;
        std::memcpy(&size, data.data() + position, 4);
        const auto* const info = reinterpret_cast<const uint8_t*>(data.data() + position + 4);
        position += 4 + size;
        std::memcpy(&id, info, 4);
        const std::string name(debug_name(info));
        const auto category = info[item_info::kCategory];
        // Leftovers of the developers have no name in the game or no category.
        if (!include_all && (name.empty() || category == 0 || text(name_text_id(info)).empty())) continue;
        items.push_back({id, info, name, rules.place(name, category).group});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.name < b.name; });
    return items;
}

struct Stack {
    const Item* item;
    uint32_t amount;
    uint32_t slot = UINT32_MAX;
    bool instance = false;
};
struct Base {
    std::string title, title_uk;
    struct Box {
        std::string name;
        uint32_t slots;
        std::vector<Stack> stacks;
        bool accepts = true;
    };
    std::vector<Box> chests;
};

Base read_snapshot(const std::string& data, const std::vector<Item>& items) {
    std::istringstream input(data);
    std::string magic;
    size_t count;
    if (!(input >> magic >> count) || magic != "chest-sorter-v1" || !count || count > 1024) fail("bad snapshot header");
    std::map<uint32_t, const Item*> catalog;
    for (const auto& item : items) catalog.emplace(item.id, &item);
    Base base{"Snapshot", "Snapshot", {}};
    size_t entities = 0;
    std::set<uint32_t> ids;
    for (size_t i = 0; i < count; ++i) {
        auto& box = base.chests.emplace_back();
        uint32_t id;
        if (!(input >> id >> box.slots >> box.accepts >> std::quoted(box.name)) ||
            !ids.insert(id).second || !box.slots || box.slots > 128 || box.slots % 8 || box.name.size() > 256) fail("bad snapshot chest");
        entities += 1 + box.slots / 8;
        while (true) {
            input >> std::ws;
            if (input.peek() == 'e') {
                std::string end;
                if (!(input >> end) || end != "end") fail("bad chest terminator");
                break;
            }
            uint32_t slot, item, amount;
            bool alone;
            if (!(input >> slot >> item >> amount >> alone) || slot >= box.slots || !amount ||
                (!box.stacks.empty() && box.stacks.back().slot >= slot)) fail("bad snapshot stack");
            if (!catalog.contains(item)) fail("missing item " + std::to_string(item) + " in game data");
            const auto* info = catalog.at(item)->info;
            if (amount > max_stack(info)) fail("snapshot stack exceeds its limit");
            if (alone != ((info[kInfoFlags] & kHasOwnState) != 0))
                fail("snapshot item state differs from game data: " + std::to_string(item));
            if (alone) ++entities;
            box.stacks.push_back({catalog.at(item), amount, slot, alone});
        }
    }
    if (entities > 4000 || !(input >> std::ws).eof()) fail("snapshot too large or trailing data");
    return base;
}

class Random {
public:
    explicit Random(uint32_t seed) : state_(seed) {}
    uint32_t next(size_t limit) {
        state_ = state_ * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>((state_ >> 33) % limit);
    }

private:
    uint64_t state_;
};

uint32_t find_group(const Rules& rules, std::string_view name) {
    for (uint32_t g = 0; g < rules.size(); ++g) {
        if (rules.group_name(g) == name) return g;
    }
    return kNoGroup;
}

void read_reference(Base& base, const fs::path& path, const std::vector<Item>& items) {
    std::map<std::string_view, const Item*> by_name;
    for (const auto& item : items) by_name[item.name] = &item;
    const auto text = read_file(path);
    for_each_part(text, "\n", [&](std::string_view line) {
        if (line[0] == ';') return;
        if (line.starts_with("chest =")) {
            base.chests.push_back({std::string(trim(line.substr(7))), kSlots, {}});
            return;
        }
        const auto space = line.find(' ');
        const auto found = by_name.find(line.substr(space + 1));
        if (found == by_name.end()) fail("unknown item " + std::string(line));
        base.chests.back().stacks.push_back({found->second, static_cast<uint32_t>(std::stoul(std::string(line)))});
        if (base.chests.back().stacks.size() > kSlots) fail("a chest of " + path.string() + " holds more than fits");
    });
}

Base make_base(const std::string& ini, const std::string& title, const fs::path& directory, const Rules& rules,
               const ChestNames& names, const std::vector<Item>& items, uint32_t variant) {
    Base base{title, title, {}};
    uint32_t low = 0, high = 9, fill = 80, seed = 1;
    bool each = false, exact = false;
    std::vector<std::string> chest_names;
    std::vector<std::pair<uint32_t, uint32_t>> shares;
    for_each_entry(ini, "[" + title + "]", [&](std::string_view key, std::string_view value) {
        const std::string text(value);
        if (key == "uk") {
            base.title_uk = text;
        } else if (key == "file") {
            read_reference(base, directory / text, items);
        } else if (key == "chests") {
            for_each_part(value, ",", [&](std::string_view part) {
                const std::string one(part);
                const auto x = one.find('x');
                const auto slots = x == one.npos ? kSlots : static_cast<uint32_t>(std::stoul(one.substr(x + 1)));
                for (auto n = std::stoul(one); n; --n) base.chests.push_back({"", slots, {}});
            });
        } else if (key == "tiers") {
            low = static_cast<uint32_t>(std::stoul(text));
            high = static_cast<uint32_t>(std::stoul(text.substr(text.find('-') + 1)));
        } else if (key == "fill") {
            fill = static_cast<uint32_t>(std::stoul(text));
        } else if (key == "seed") {
            seed = static_cast<uint32_t>(std::stoul(text));
        } else if (key == "exact") {
            exact = value == "1";
        } else if (key == "each") {
            each = value == "1";
        } else if (key == "names") {
            for_each_part(value, ",", [&](std::string_view part) { chest_names.push_back(names.display_name(find_group(rules, part))); });
        } else if (const auto group = find_group(rules, key); group != kNoGroup) {
            shares.emplace_back(group, static_cast<uint32_t>(std::stoul(text)));
        } else {
            fail("[" + title + "] has no group " + std::string(key));
        }
    });
    if (shares.empty()) return base;

    Random random(seed * 1000 + variant);
    std::map<uint32_t, std::vector<const Item*>> choice;
    for (const auto& item : items) {
        const auto tier = tier_of(item.name);
        if (tier == 0 || (tier >= low && tier <= high)) choice[item.group].push_back(&item);
    }
    std::vector<Stack> stacks;
    const auto add = [&](const Item* item) {
        const auto most = max_stack(item->info);
        const bool alone = item->info[kInfoFlags] & kHasOwnState;
        stacks.push_back({item, alone ? 1 : random.next(4) == 0 ? most : 1 + random.next(most)});
    };
    uint32_t slots = 0, sum = 0;
    for (const auto& chest : base.chests) slots += chest.slots;
    for (const auto& [group, share] : shares) sum += share;
    for (const auto& [group, share] : shares) {
        const auto& possible = choice[group];
        if (possible.empty() && exact) fail("no items for requested group in " + title);
        if (possible.empty()) continue;
        if (each) {
            for (const auto* item : possible) add(item);
        } else {
            const auto count = exact ? share : std::max(1u, (slots * fill * share + sum * 50) / (sum * 100));
            for (uint32_t i = 0; i < count; ++i) add(possible[random.next(possible.size())]);
        }
    }
    for (size_t i = stacks.size(); i > 1; --i) std::swap(stacks[i - 1], stacks[random.next(i)]);
    size_t skipped = 0;
    for (const auto& stack : stacks) {
        // Any chest with room, like a player who puts things wherever they fit.
        std::vector<Base::Box*> open;
        for (auto& chest : base.chests) if (chest.stacks.size() < chest.slots) open.push_back(&chest);
        if (open.empty()) {
            ++skipped;
        } else {
            open[random.next(open.size())]->stacks.push_back(stack);
        }
    }
    if (skipped) fail("[" + title + "] needs room for " + std::to_string(skipped) + " more stacks");
    for (size_t i = 0; i < std::min(chest_names.size(), base.chests.size()); ++i) base.chests[i].name = chest_names[i];
    return base;
}

struct Setup {
    std::string title;
    Rules rules;
    Balance balance;
    ChestOptions options;
};

// "shared_chest=0; Tools=Armor 90" as lines of the ini file. Later lines win.
std::string with_changes(std::string ini, const std::string& changes) {
    for_each_part(changes, ";", [&](std::string_view part) {
        const auto key = trim(part.substr(0, part.find('=')));
        bool known = false;
        for_each_entry(ini, "[balance]", [&](std::string_view name, std::string_view) { known |= name == key; });
        ini += std::string("\n") + (known ? "[balance]" : "[affinity]") + "\n" + std::string(part) + "\n";
    });
    return ini;
}

const Rules* g_rules = nullptr;
void sort_replacement(ItemStack* begin, ItemStack* end, bool) { sort_by_rules(begin, end, *g_rules); }

struct Metric {
    const char *key, *title, *title_uk;
};
// Less is better everywhere. Only "moved" is neither good nor bad.
constexpr Metric kMetrics[] = {
    {"old", "old moved", "старих"},          {"blocked", "loot blocked", "застрягло"},
    {"moved", "moved", "перенесено"},           {"stuck", "no space", "не влізло"},
    {"foreign", "foreign", "чужих"},            {"again", "again", "вдруге"},
    {"nameless", "nameless", "без назви"},      {"scattered", "scattered", "розкидано"},
    {"kinds", "groups/chest", "груп/ящик"},     {"most", "most groups", "найбільше груп"},
};
using Result = std::map<std::string, double>;

struct Bench {
    GameApi game{};
    TransferApi api{};
    const std::string& csv;
    std::string language;
    ChestNames::GameText text;
    bool ukrainian;
    int broken = 0;
    bool settle = false;
    LayoutStore* store = nullptr;
    bool export_layout = false;
    uint32_t deposit_chest = 0, deposit_item = 0;

    using Sums = std::map<std::pair<uint32_t, uint32_t>, uint64_t>;
    static Sums sums(const std::vector<RawChest>& chests) {
        Sums result;
        for (const auto& chest : chests) {
            for (const auto& cell : chest.cells) {
                if (cell.stack.item_id) result[{cell.stack.item_id, cell.stack.instance_id}] += cell.stack.amount;
            }
        }
        return result;
    }

    void print_chests(const std::vector<Chest>& chests, const ChestNames& names) const {
        for (size_t i = 0; i < chests.size(); ++i) {
            std::string groups;
            for (const auto g : chests[i].groups) groups += (groups.empty() ? "" : ", ") + names.display_name(g);
            std::printf("  %s %zu: %s%s%s (%zu/%u)\n", ukrainian ? "Ящик" : "Chest", i + 1,
                        chests[i].suggested_name.empty() ? (ukrainian ? "без назви" : "no name") : chests[i].suggested_name.c_str(),
                        groups.empty() ? "" : " | ", groups.c_str(), chests[i].stacks.size(), chests[i].slots);
            std::map<std::string, std::pair<uint32_t, uint64_t>> items;
            for (const auto& s : chests[i].stacks) {
                auto& [count, amount] = items[s.title.empty() ? s.item_name : s.title];
                ++count;
                amount += s.amount;
            }
            std::string line;
            for (const auto& [name, sum] : items) line += (line.empty() ? "" : ", ") + name + " ×" + std::to_string(sum.second);
            std::printf("      %s\n", line.empty() ? "-" : line.c_str());
        }
    }

    // Three presses without changes, then a deposit and two more presses.
    Result run(const Base& base, const Setup& setup, bool show, const std::vector<Item>& items) {
        g_rules = &setup.rules;
        const auto names = ChestNames::build(csv, setup.rules, language, text);
        FakeWorld world;
        std::set<uint32_t> known;
        uint32_t instance = 5'000'000, id = 1000;
        for (const auto& chest : base.chests) {
            std::vector<std::vector<uint32_t>> stacks;
            for (const auto& [item, amount, slot, saved_instance] : chest.stacks) {
                if (slot != UINT32_MAX) stacks.resize(slot, {0, 0, 0});
                if (known.insert(item->id).second) world.add_item(item->id, item->info);
                const bool alone = slot == UINT32_MAX ? (item->info[kInfoFlags] & kHasOwnState) != 0 : saved_instance;
                if (alone) world.add_instance(++instance);
                stacks.push_back({item->id, amount, alone ? instance : 0});
            }
            ++id;
            // Older snapshots have no coordinates. Simulate one position per row.
            const auto x = store ? 50.0f + static_cast<float>(id - 1000) / 256.0f : 50.0f;
            world.add_chest(id, chest.name, stacks, (chest.slots + 7) / 8, chest.accepts, -1, true, x);
        }
        world.open(1001);

        Result result;
        const auto problem = [&](const std::string& what) {
            std::printf("BROKEN [%s] %s: %s\n", base.title.c_str(), setup.title.c_str(), what.c_str());
            ++broken;
        };
        Sums at_start;
        // Compare per-chest multisets, ignoring vanilla slot order.
        using Contents = std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>>;
        std::map<Contents, int> history;
        Layout previous;
        std::set<std::pair<uint32_t, uint32_t>> loot;
        // In settle mode run up to twelve sorts without any deposits.
        for (int press = 0; press < (settle ? 12 : 5); ++press) {
            auto before = read_base(game, world.ecs(), world.action());
            if (!before.problem.empty() || !before.opened_is_in_base) {
                problem("cannot read the base " + before.problem);
                return result;
            }
            if (press == 0) at_start = sums(before.chests);
            if (!settle && press == 3) {
                // Use new item IDs or unique instances to tell loot apart from old stacks.
                std::set<uint32_t> wanted;
                for (const auto& item : items)
                    if (known.contains(item.id) && item.group != kNoGroup) wanted.insert(item.group);
                auto next = items.begin();
                for (const auto& chest : before.chests) {
                    if (!chest.accepts_deposits || (deposit_chest && chest.id - 1000 != deposit_chest)) continue;
                    for (const auto& cell : chest.cells) {
                        if (loot.size() == (deposit_item ? 1u : 3u)) break;
                        if (cell.stack.item_id) continue;
                        next = std::find_if(next, items.end(), [&](const Item& item) {
                            if (deposit_item) return item.id == deposit_item;
                            return !known.contains(item.id) && !item.name.empty() && wanted.contains(item.group) &&
                                   !text(name_text_id(item.info)).empty();
                        });
                        if (next == items.end()) break;
                        const auto& item = *next++;
                        wanted.erase(item.group);
                        const bool alone = (item.info[kInfoFlags] & kHasOwnState) != 0;
                        if (known.insert(item.id).second) world.add_item(item.id, item.info);
                        else if (!alone) fail("cannot distinguish identical mergeable loot");
                        if (alone) world.add_instance(++instance);
                        loot.emplace(item.id, alone ? instance : 0);
                        world.deposit(cell.inventory, cell.index, item.id, alone ? instance : 0);
                        ++at_start[{item.id, alone ? instance : 0}];
                    }
                    if (!loot.empty()) break;
                }
                if (loot.empty() && deposit_item) fail("cannot deposit item");
                result["deposited"] = static_cast<double>(loot.size());
                if (loot.empty()) break;
                before = read_base(game, world.ecs(), world.action());
                if (!before.problem.empty() || sums(before.chests) != at_start) {
                    problem("deposit failed");
                    return result;
                }
            }
            if (const auto wrong = tidy_chests(game, world.ecs(), world.action(), before.chests, setup.rules); !wrong.empty()) problem(wrong);
            auto chests = make_chests(before.chests, setup.rules, names, text);
            if (press == 0 && store && export_layout) {
                // Explicit migration of the player's existing arrangement. A
                // fresh automatic plan might already move the groups we want.
                std::map<uint32_t, std::set<uint32_t>> locations;
                for (const auto& c : chests)
                    if (c.accepts_deposits)
                        for (const auto& s : c.stacks) locations[s.group].insert(c.id);
                for (auto& c : chests) {
                    c.groups.clear();
                    if (!c.accepts_deposits) continue;
                    for (const auto& s : c.stacks) {
                        if (s.group == kNoGroup) fail("cannot import an unclassified item");
                        const auto g = locations[s.group].size() > 1 && s.subgroup != kNoGroup ? s.subgroup : s.group;
                        if (std::find(c.groups.begin(), c.groups.end(), g) == c.groups.end()) c.groups.push_back(g);
                    }
                }
                previous.remember(chests);
            } else if (press == 0 && store) {
                previous = store->restore(before.chests, setup.rules);
                std::printf("Restored %zu chest roles from disk\n", previous.roles.size());
            }
            const auto plan = plan_base(chests, setup.rules, names, setup.options, setup.balance, previous);
            if (settle && show && press && !previous.roles.empty() && !plan.moves.empty()) {
                std::set<size_t> involved;
                for (const auto& m : plan.moves) {
                    involved.insert(m.from);
                    involved.insert(m.to);
                }
                for (const auto i : involved) {
                    const auto& c = chests[i];
                    if (!previous.roles.contains(c.id)) continue;
                    const auto& prev = previous.roles.at(c.id);
                    std::printf("Role %zu (%zu/%u) %u", i + 1, c.stacks.size(), c.slots, prev.item);
                    for (auto g : prev.groups) std::printf(" %s", names.display_name(g).c_str());
                    std::printf(" => %u", c.only_item);
                    for (auto g : c.groups) std::printf(" %s", names.display_name(g).c_str());
                    std::printf("\n");
                }
            }
            for (const auto& m : plan.moves) {
                if (!chests[m.from].accepts_deposits || !chests[m.to].accepts_deposits ||
                    chests[m.from].protected_name(setup.options)) problem("invalid transfer route");
            }
            const auto done = distribute(game, api, world.ecs(), world.action(), before.chests, plan);
            const auto after = read_base(game, world.ecs(), world.action());
            if (!done.problem.empty() || done.must_stop) problem(done.problem);
            if (sums(after.chests) != at_start) problem("items were lost or doubled");
            for (const auto& chest : after.chests) {
                if (!chest.accepts_deposits) continue;
                std::vector<ItemStack> stacks;
                for (const auto& cell : chest.cells)
                    if (cell.stack.item_id) stacks.push_back(cell.stack);
                if (!is_sorted_by_rules(stacks, setup.rules)) problem("a chest is not in order");
            }
            if (done.problem.empty() && !done.must_stop) {
                previous.remember(chests);
                if (press == 0 && store && export_layout) {
                    if (!plan.moves.empty() || !plan.no_space.empty() || !store->export_seed(before.chests, previous))
                        fail("export requires an already sorted snapshot with distinct chest contents");
                } else if (press == 0 && store && !store->save(before.chests, previous)) problem("cannot save layout");
            }
            result["press" + std::to_string(press)] = static_cast<double>(done.moved.size());
            if (settle) {
                result["last_stuck"] = static_cast<double>(plan.no_space.size());
                Contents contents;
                for (const auto& chest : after.chests)
                    for (const auto& cell : chest.cells) {
                        const auto& s = cell.stack;
                        if (s.item_id) contents.emplace_back(chest.id, s.item_id, s.instance_id, s.amount);
                    }
                std::sort(contents.begin(), contents.end());
                const auto [prior, inserted] = history.emplace(std::move(contents), press);
                if (!inserted && !done.moved.empty() && !result.contains("period"))
                    result["period"] = press - prior->second;
                if (show && press) {
                    std::printf("Sort %d, %zu moves, %zu blocked\n", press + 1, done.moved.size(), plan.no_space.size());
                    for (const auto& m : done.moved)
                        std::printf("  %zu -> %zu: %s x %u\n", m.from + 1, m.to + 1, m.stack.title.c_str(), m.stack.amount);
                }
            }
            if (settle && press > 0) {
                result["again"] += static_cast<double>(done.moved.size());
                if (done.moved.empty()) break;
                continue;
            }
            if (press >= 3) {
                if (show) std::printf("After deposit #%d: %s\n", press - 2,
                                      report(chests, {done.moved, plan.no_space}, names, ukrainian, true).c_str());
                for (const auto& move : done.moved)
                    if (!loot.contains({move.stack.item_id, move.stack.instance_id})) ++result["old"];
                if (press == 3) result["blocked"] = static_cast<double>(plan.no_space.size());
                if (press == 4) result["again"] += static_cast<double>(done.moved.size());
                continue;
            }
            if (press) {
                result["again"] += static_cast<double>(done.moved.size());
                continue;
            }
            result["moved"] = static_cast<double>(done.moved.size());
            result["stuck"] = static_cast<double>(plan.no_space.size());
            auto now = make_chests(after.chests, setup.rules, names, text);
            for (size_t i = 0; i < now.size(); ++i) {
                now[i].groups = chests[i].groups;
                now[i].suggested_name = chests[i].suggested_name;
                now[i].assigned = chests[i].assigned;
            }
            measure(now, setup.rules, setup.options, result);
            if (show) {
                std::printf("%s\n", report(chests, {done.moved, plan.no_space}, names, ukrainian, true).c_str());
                std::printf("\n%s\n", ukrainian ? "СТАЛО:" : "NOW:");
                print_chests(now, names);
                std::printf("\n");
            }
        }
        return result;
    }

    static void measure(const std::vector<Chest>& chests, const Rules& rules, const ChestOptions& options, Result& result) {
        std::vector<size_t> capacities;
        std::map<uint32_t, std::set<size_t>> where;
        std::map<uint32_t, size_t> size;
        size_t used = 0, kinds = 0;
        for (size_t i = 0; i < chests.size(); ++i) {
            const auto& chest = chests[i];
            if (!chest.accepts_deposits || chest.protected_name(options)) continue;
            capacities.push_back(chest.slots);
            std::set<uint32_t> inside;
            const auto has = [&](uint32_t g) {
                return g != kNoGroup && std::find(chest.groups.begin(), chest.groups.end(), g) != chest.groups.end();
            };
            for (const auto& s : chest.stacks) {
                inside.insert(s.group);
                where[s.group].insert(i);
                ++size[s.group];
                if (!has(s.group) && !has(s.subgroup) && !has(s.category)) ++result["foreign"];
            }
            if (inside.empty()) continue;
            ++used;
            if (chest.stacks.size() == 1) ++result["single"];
            kinds += inside.size();
            result["most"] = std::max(result["most"], static_cast<double>(inside.size()));
            std::set<uint32_t> categories;
            for (const auto g : inside) categories.insert(rules.category(g));
            if (categories.size() > 1) ++result["nameless"];
        }
        result["used"] = static_cast<double>(used);
        // Lower bound for this group alone, ignoring competing groups.
        std::sort(capacities.rbegin(), capacities.rend());
        for (const auto& [group, places] : where) {
            if (group == kNoGroup) continue;
            result["scattered"] += static_cast<double>(extra_chests(capacities, size[group], places.size()));
        }
        result["kinds"] = used ? static_cast<double>(kinds) / static_cast<double>(used) : 0;
    }
};

size_t width(const std::string& text) {
    return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char c) { return (c & 0xC0) != 0x80; }));
}
std::string pad(const std::string& text, size_t size, bool right = false) {
    const std::string space(size > width(text) ? size - width(text) : 1, ' ');
    return right ? space + text : text + space;
}
std::string number(double value) {
    char text[32];
    std::snprintf(text, sizeof text, value == static_cast<int>(value) ? "%.0f" : "%.1f", value);
    return text;
}

using Results = std::map<std::string, Result>;  // by base

Results read_baseline(const fs::path& path) {
    Results results;
    std::ifstream file(path);
    std::string base, key, value;
    while (std::getline(file, base, '\t') && std::getline(file, key, '\t') && std::getline(file, value)) results[base][key] = std::stod(value);
    return results;
}

void print_table(const std::vector<Base>& bases, const Results& results, const Results& baseline, bool ukrainian) {
    size_t first = 0;
    for (const auto& base : bases) first = std::max(first, width(ukrainian ? base.title_uk : base.title));
    std::printf("%s", pad("", first).c_str());
    for (const auto& m : kMetrics) std::printf("%s", pad(ukrainian ? m.title_uk : m.title, 15, true).c_str());
    std::printf("\n");
    std::map<std::string, std::pair<int, int>> changes;
    Result total;
    const auto row = [&](const std::string& title, const Result& now, const Result* old, bool count) {
        std::printf("%s", pad(title, first).c_str());
        for (const auto& m : kMetrics) {
            const auto value = now.contains(m.key) ? now.at(m.key) : 0;
            auto text = number(value);
            if (old && old->contains(m.key)) {
                const auto was = old->contains(m.key) ? old->at(m.key) : 0;
                if (std::abs(value - was) > 0.04) {
                    const bool neutral = std::string_view(m.key) == "moved";
                    text += " (" + number(was) + (neutral ? ")" : value < was ? ")+" : ")-");
                    if (count && !neutral) ++(value < was ? changes[m.key].first : changes[m.key].second);
                }
            }
            std::printf("%s", pad(text, 15, true).c_str());
        }
        std::printf("\n");
    };
    Result old_total;
    for (const auto& base : bases) {
        const auto& now = results.at(base.title);
        const auto old = baseline.find(base.title);
        row(ukrainian ? base.title_uk : base.title, now, old == baseline.end() ? nullptr : &old->second, true);
        for (const auto& [key, value] : now) total[key] += key == "kinds" || key == "most" ? value / static_cast<double>(bases.size()) : value;
        if (old == baseline.end()) continue;
        for (const auto& [key, value] : old->second) old_total[key] += key == "kinds" || key == "most" ? value / static_cast<double>(bases.size()) : value;
    }
    row(ukrainian ? "РАЗОМ" : "TOTAL", total, old_total.empty() ? nullptr : &old_total, false);
    if (baseline.empty()) return;
    std::string better, worse;
    for (const auto& m : kMetrics) {
        const std::string title = ukrainian ? m.title_uk : m.title;
        if (const auto n = changes[m.key].first) better += "  " + title + ": " + std::to_string(n);
        if (const auto n = changes[m.key].second) worse += "  " + title + ": " + std::to_string(n);
    }
    const std::string none = ukrainian ? "  ніде" : "  nowhere";
    std::printf(ukrainian ? "Краще, на скількох базах:%s\nГірше, на скількох базах:%s\n" : "Better, on how many bases:%s\nWorse, on how many bases:%s\n",
                (better.empty() ? none : better).c_str(), (worse.empty() ? none : worse).c_str());
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc < 5) fail("sorter_bench <enshrouded.exe> <game-data> <config> <bases.ini> [--language 34] [--try ...] [--show ...] [--variant 0..9] [--details] [--settle] [--save]");
    const fs::path data = argv[2], config = argv[3], bases_path = argv[4];
    uint32_t language = kUkrainian;
    std::vector<std::string> tries, shows;
    uint32_t deposit_chest = 0, deposit_item = 0;
    fs::path layout_dir;
    bool export_layout = false;
    bool save = false, details = false, settle = false;
    uint32_t variant = 0;
    for (int i = 5; i < argc; ++i) {
        const std::string option = argv[i];
        if (option == "--settle") {
            settle = true;
        } else if (option == "--variant" && i + 1 < argc) {
            variant = static_cast<uint32_t>(std::stoul(argv[++i]));
            if (variant >= kVariants) fail("variant out of range");
        } else if (option == "--details") {
            details = true;
        } else if (option == "--save") {
            save = true;
        } else if (i + 1 < argc && (option == "--layout-dir" || option == "--export-layout")) {
            if (!layout_dir.empty()) fail("choose one layout option");
            layout_dir = argv[++i];
            export_layout = option == "--export-layout";
        } else if (i + 2 < argc && option == "--deposit") {
            deposit_chest = static_cast<uint32_t>(std::stoul(argv[++i]));
            deposit_item = static_cast<uint32_t>(std::stoul(argv[++i]));
            if (!deposit_chest || !deposit_item) fail("expected --deposit <chest number> <item ID>");
        } else if (i + 1 < argc && option == "--language") {
            language = static_cast<uint32_t>(std::stoul(argv[++i]));
        } else if (i + 1 < argc && option == "--try") {
            tries.push_back(argv[++i]);
        } else if (i + 1 < argc && option == "--show") {
            shows.push_back(argv[++i]);
        } else {
            fail("unknown option " + option);
        }
    }

    // The executable is only mapped, the game does not start.
    auto* const module = reinterpret_cast<uint8_t*>(LoadLibraryExA(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES));
    uint8_t* routine = nullptr;
    if (!module || find_sort_routine(module, routine) != FindResult::Found) fail("this is not a supported enshrouded.exe");
    GameText game_text;
    const auto csv = read_file(config / "chest-names.csv");
    Bench bench{{}, {}, csv, {}, [&](uint32_t id) { return game_text.find(id); }, language == kUkrainian};
    bench.settle = settle;
    const auto missing = find_game_api(module, bench.game) + find_transfer_api(module, bench.api) + game_text.install(module, spare_code(routine, 1));
    if (!missing.empty()) fail("not recognised in this game version: " + missing);
    if (!redirect(routine, reinterpret_cast<const void*>(&sort_replacement))) fail("cannot patch memory");
    const auto texts = read_file(data / ("texts-" + std::to_string(language) + ".bin"));
    uint8_t pool[0x128]{};
    const uint32_t magic = 0x69691905;
    const char* const content = texts.data();
    std::memcpy(pool + 0x18, &magic, 4);
    std::memcpy(pool + 0xD8, &language, 4);
    std::memcpy(pool + 0x100, &content, 8);
    game_text.use_pool(pool);
    bench.language = game_text.language();

    const auto ini = read_file(config / "chest-sorter.ini");
    std::vector<Setup> setups;
    for (const auto& changes : tries.empty() ? std::vector<std::string>{""} : tries) {
        const auto text = with_changes(ini, changes);
        auto rules = Rules::parse(text);
        auto balance = Balance::parse(text, rules);
        setups.push_back({changes, std::move(rules), std::move(balance), read_chest_options(text)});
    }

    const auto items_data = read_file(data / "items.bin");
    const auto bases_ini = read_file(bases_path);
    const bool replay = bases_path.extension() == ".snapshot" || bases_ini.starts_with("chest-sorter-");
    LayoutStore store;
    if (!layout_dir.empty()) {
        if (!replay || !tries.empty() || !setups.front().options.assign ||
            setups.front().balance.stability <= 0) fail("--layout-dir needs a snapshot and automatic layout reuse without --try");
        store.configure(layout_dir / "bench-layouts", ini);
        bench.store = &store;
        bench.export_layout = export_layout;
    }
    if (deposit_item && !replay) fail("--deposit needs a snapshot");
    bench.deposit_chest = deposit_chest;
    bench.deposit_item = deposit_item;
    if (replay && save) fail("cannot replace a baseline with a snapshot");
    const auto items = read_items(items_data, setups[0].rules, bench.text, replay);
    const auto names = ChestNames::build(csv, setups[0].rules, bench.language, bench.text);
    std::vector<Base> bases;  // the first variant of each
    std::vector<std::vector<Base>> variants;
    if (replay) {
        bases.push_back(read_snapshot(bases_ini, items));
        variants.push_back(bases);
    }
    if (!replay) for_each_part(bases_ini, "\n", [&](std::string_view line) {
        if (line[0] != '[') return;
        const std::string title(line.substr(1, line.find(']') - 1));
        auto& all = variants.emplace_back();
        for (uint32_t v = 0; v < kVariants; ++v) {
            all.push_back(make_base(bases_ini, title, bases_path.parent_path(), setups[0].rules, names, items, v));
            const auto section = bases_ini.substr(bases_ini.find("[" + title + "]"));
            if (trim(section.substr(0, section.find("\n[", 1))).find("\nfile") != std::string_view::npos) break;  // always the same
        }
        bases.push_back(all.front());
    });
    size_t stacks = 0;
    for (const auto& all : variants) for (const auto& base : all) for (const auto& chest : base.chests) stacks += chest.stacks.size();
    std::printf(bench.ukrainian ? "Предметів у грі: %zu, баз: %zu, стосів у них: %zu\n" : "Items of the game: %zu, bases: %zu, stacks in them: %zu\n",
                items.size(), bases.size(), stacks);

    const auto baseline_path = bases_path.parent_path() / "baseline.tsv";
    const auto baseline = (save || replay) ? Results{} : read_baseline(baseline_path);
    for (const auto& setup : setups) {
        Results results;
        for (const auto& all : variants) {
            const auto& base = all.front();
            const bool show = std::find(shows.begin(), shows.end(), base.title) != shows.end();
            if (show) std::printf("\n=== %s %s\n", (bench.ukrainian ? base.title_uk : base.title).c_str(), setup.title.c_str());
            auto& average = results[base.title];
            for (size_t i = 0; i < all.size(); ++i) {
                auto sample = bench.run(all[i], setup, show && i == variant, items);
                if (details) {
                    std::printf("QA\t%s\t%zu", base.title.c_str(), i);
                    for (auto key : {"used", "single", "scattered", "nameless", "foreign", "stuck", "press0",
                                     "press1", "press2", "deposited", "blocked", "old", "press3", "press4"})
                        std::printf("\t%s=%.0f", key, sample[key]);
                    if (settle) {
                        std::printf("\tperiod=%.0f\tlast_stuck=%.0f", sample["period"], sample["last_stuck"]);
                        for (int n = 5; n < 12; ++n)
                            std::printf("\tpress%d=%.0f", n, sample["press" + std::to_string(n)]);
                    }
                    std::printf("\n");
                }
                for (const auto& [key, value] : sample) average[key] += value / static_cast<double>(all.size());
            }
        }
        std::printf("\n%s\n", setup.title.empty() ? (bench.ukrainian ? "Налаштування з файлу" : "Settings of the file") : setup.title.c_str());
        print_table(bases, results, baseline, bench.ukrainian);
        if (save && setups.size() == 1) {
            std::ofstream file(baseline_path, std::ios::binary);
            for (const auto& [base, result] : results) {
                for (const auto& m : kMetrics) file << base << '\t' << m.key << '\t' << (result.contains(m.key) ? result.at(m.key) : 0) << '\n';
            }
        }
    }
    std::printf(bench.broken ? "\n%d PROBLEMS\n" : bench.ukrainian ? "\nНічого не зникло й не подвоїлося\n" : "\nNothing was lost or doubled\n", bench.broken);
    return bench.broken != 0;
}
