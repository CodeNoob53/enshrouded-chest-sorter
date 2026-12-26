#include "base_plan.h"

#include "report.h"

std::vector<Chest> make_chests(const std::vector<RawChest>& raw_chests, const Rules& rules, const ChestNames& names,
                               const ChestNames::GameText& game_text) {
    std::vector<Chest> chests;
    for (const auto& raw : raw_chests) {
        Chest chest{raw.id, raw.name, names.groups_in(raw.name), {}, raw.accepts_deposits,
                    static_cast<uint32_t>(raw.cells.size()), {}};
        for (uint32_t slot = 0; slot < raw.cells.size(); ++slot) {
            const auto& stack = raw.cells[slot].stack;
            if (stack.item_id == 0) continue;
            const auto name = debug_name(stack.info);
            const auto category = stack.info ? stack.info[item_info::kCategory] : uint8_t{0xFF};
            // An item without a readable name must not land in "Everything else".
            const auto group = name.empty() ? kNoGroup : rules.place(name, category).group;
            chest.stacks.push_back({stack.item_id, stack.instance_id, stack.amount, max_stack(stack.info), group,
                                    std::string(name), rules.subgroup(name, category, group), rules.category(group), slot,
                                    without_markup(game_text(name_text_id(stack.info)))});
        }
        chests.push_back(std::move(chest));
    }
    return chests;
}
