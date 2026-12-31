#include "report.h"

#include <algorithm>
#include <iomanip>
#include <map>
#include <sstream>
#include <utility>

namespace {

constexpr size_t kItemsInLabel = 3;

struct Words {
    const char *chests, *chest, *no_name, *empty, *spare, *left_alone, *closed, *moved, *would_move, *nothing, *to,
        *from, *no_space, *stays_in;
};
constexpr Words kUkrainian{"Ящики бази",
                           "Ящик ",
                           "без назви",
                           "порожній",
                           "звільняється",
                           "не чіпаємо",
                           "не чіпаємо, бо поповнення вимкнене",
                           "ПЕРЕНЕСЕНО",
                           "БУЛО Б ПЕРЕНЕСЕНО",
                           "Усе вже на своїх місцях, переносити нічого.",
                           "До ящика ",
                           "з ящика ",
                           "НЕ ВМІСТИЛОСЯ, лишилося на місці",
                           "у ящику "};
constexpr Words kEnglish{"Chests of the base",
                         "Chest ",
                         "no name",
                         "empty",
                         "is being emptied",
                         "left alone",
                         "left alone, its deposits are switched off",
                         "MOVED",
                         "WOULD MOVE",
                         "Everything is in its place, there is nothing to move.",
                         "To chest ",
                         "from chest ",
                         "NO SPACE, stays where it is",
                         "in chest "};

std::string title(const ChestStack& stack) {
    if (!stack.title.empty()) return stack.title;
    return stack.item_name.empty() ? "? " + std::to_string(stack.item_id) : stack.item_name;
}

// "Tomato, Torn cloth, Wood logs...": what fills most slots.
std::string contents(const Chest& chest, const Words& words) {
    std::map<std::string, std::pair<size_t, uint64_t>> sums;
    for (const auto& stack : chest.stacks) {
        auto& [slots, amount] = sums[title(stack)];
        ++slots;
        amount += stack.amount;
    }
    std::vector<std::pair<std::string, std::pair<size_t, uint64_t>>> most(sums.begin(), sums.end());
    std::stable_sort(most.begin(), most.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string text;
    for (size_t i = 0; i < std::min(kItemsInLabel, most.size()); ++i) {
        text += (i ? ", " : "") + most[i].first;
    }
    return most.empty() ? words.empty : most.size() > kItemsInLabel ? text + "…" : text;
}

std::string group_list(const Chest& chest, const ChestNames& names) {
    if (!chest.assigned && !chest.spare && !chest.name.empty()) return chest.name;
    if (chest.only_item && !chest.suggested_name.empty()) return chest.suggested_name;
    std::string text;
    for (const auto group : chest.groups) text += (text.empty() ? "" : ", ") + names.display_name(group);
    return text;
}

// "    from chest 2 (...): Copper ore × 84, Stone × 50" for every source.
std::string by_source(const std::vector<Chest>& chests, const std::vector<const Move*>& moves, const Words& words,
                      const char* place) {
    std::map<size_t, std::map<std::string, uint64_t>> sources;
    for (const auto* move : moves) sources[move->from][title(move->stack)] += move->stack.amount;
    std::string text;
    for (const auto& [from, items] : sources) {
        text += "    " + std::string(place) + std::to_string(from + 1) + " (" + contents(chests[from], words) + "):\n";
        for (const auto& [name, amount] : items) text += "        " + name + " × " + std::to_string(amount) + "\n";
    }
    return text;
}

}  // namespace

std::string report_rarity(const std::vector<RawChest>& chests, const InstanceQualities& qualities) {
    std::ostringstream details;
    size_t instances = 0;
    for (const auto& chest : chests) {
        if (!chest.accepts_deposits) continue;
        std::map<uint32_t, std::vector<size_t>> slots;
        for (size_t i = 0; i < chest.cells.size(); ++i) {
            const auto& s = chest.cells[i].stack;
            if (!s.instance_id) continue;
            ++instances;
            slots[s.item_id].push_back(i);
        }
        for (const auto& [item, indices] : slots) {
            if (indices.size() < 2 && qualities.contains(chest.cells[indices.front()].stack.instance_id)) continue;
            details << "\nChest #" << chest.id << " item " << item << " (slot:level/rarity)";
            for (const auto i : indices) {
                const auto it = qualities.find(chest.cells[i].stack.instance_id);
                details << ' ' << i + 1 << ':';
                if (it == qualities.end()) details << '?';
                else details << int(it->second.level) << '/' << int(it->second.rarity);
            }
        }
    }
    return "Instance quality after sorting: " + std::to_string(qualities.size()) + "/" +
           std::to_string(instances) + details.str();
}

std::string bench_snapshot(const std::vector<RawChest>& chests) {
    std::ostringstream out;
    out << "chest-sorter-v1 " << chests.size() << '\n';
    for (const auto& chest : chests) {
        out << chest.id << ' ' << chest.cells.size() << ' ' << chest.accepts_deposits << ' '
            << std::quoted(chest.name) << '\n';
        for (size_t i = 0; i < chest.cells.size(); ++i) {
            const auto& s = chest.cells[i].stack;
            if (s.item_id) out << i << ' ' << s.item_id << ' ' << s.amount << ' ' << (s.instance_id != 0) << '\n';
        }
        out << "end\n";
    }
    return out.str();
}

std::string report(const std::vector<Chest>& chests, const Plan& plan, const ChestNames& names, bool ukrainian,
                   bool really_moved) {
    const auto& words = ukrainian ? kUkrainian : kEnglish;
    std::string text = std::string(words.chests) + ": " + std::to_string(chests.size()) + "\n";
    for (size_t i = 0; i < chests.size(); ++i) {
        const auto& chest = chests[i];
        text += "    " + std::string(words.chest) + std::to_string(i + 1) +
                " [ID " + std::to_string(chest.id) + ", " + std::to_string(chest.stacks.size()) + "/" +
                std::to_string(chest.slots) + "], " +
                (chest.name.empty() ? words.no_name : "\"" + chest.name + "\"") + " (" + contents(chest, words) + ") → " +
                (!chest.accepts_deposits ? words.closed
                 : !chest.assigned && !chest.spare && !chest.name.empty()
                     ? (ukrainian ? "лише поповнення" : "receive only")
                 : chest.spare           ? words.spare
                 : chest.groups.empty()  ? words.left_alone
                                         : group_list(chest, names)) +
                "\n";
    }
    if (plan.moves.empty()) {
        text += std::string(words.nothing) + "\n";
    } else {
        std::map<size_t, std::vector<const Move*>> targets;
        for (const auto& move : plan.moves) targets[move.to].push_back(&move);
        text += std::string(really_moved ? words.moved : words.would_move) + ":\n";
        for (const auto& [to, moves] : targets) {
            text += "  " + std::string(words.to) + std::to_string(to + 1) + " → " + group_list(chests[to], names) + "\n" +
                    by_source(chests, moves, words, words.from);
        }
    }
    if (!plan.no_space.empty()) {
        std::vector<const Move*> stuck;
        for (const auto& move : plan.no_space) stuck.push_back(&move);
        text += std::string(words.no_space) + ":\n" + by_source(chests, stuck, words, words.stays_in);
    }
    text.pop_back();  // the last line break
    return text;
}

std::string report_names(const std::vector<Rename>& renames, bool ukrainian) {
    const auto& words = ukrainian ? kUkrainian : kEnglish;
    const auto quoted = [&](const std::string& name) { return name.empty() ? words.no_name : "\"" + name + "\""; };
    std::string text = ukrainian ? "ПЕРЕЙМЕНОВАНО:" : "RENAMED:";
    for (const auto& rename : renames) {
        text += "\n    " + std::string(words.chest) + std::to_string(rename.number + 1) + ", " + quoted(rename.from) + " → " +
                quoted(rename.to);
    }
    return text;
}

std::string without_markup(std::string_view text) {
    std::string result;
    bool inside = false;
    for (const char c : text) {
        if (c == '<') inside = true;
        if (!inside) result += static_cast<uint8_t>(c) < 0x20 ? ' ' : c;
        if (c == '>') inside = false;
    }
    return result;
}
