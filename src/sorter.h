#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "rules.h"

// One stack as the game's sortInventory passes it to its sort routine.
struct ItemStack {
    uint32_t item_id;
    uint32_t instance_id;
    uint32_t amount;
    uint32_t padding;
    const uint8_t* info;  // keen::ItemInfo
};
static_assert(sizeof(ItemStack) == 24);

// Offsets inside keen::ItemInfo.
namespace item_info {
inline constexpr size_t kItemId = 0x00;
inline constexpr size_t kRarity = 0x17;
inline constexpr size_t kNameTag = 0x48;  // GUID of the localized item name
inline constexpr size_t kCategory = 0xCC;
inline constexpr size_t kAmmunitionType = 0xCD;
inline constexpr size_t kDebugName = 0x820;
}  // namespace item_info

// Internal item name, or an empty view if the memory does not look like one.
std::string_view debug_name(const uint8_t* info);

// Sorts by the rules. Stacks of one item always stay adjacent, largest first:
// the game merges neighbouring stacks right after sorting.
void sort_by_rules(ItemStack* begin, ItemStack* end, const Rules& rules);

// False if sorting would change something. Stacks nobody can describe are left alone.
bool is_sorted_by_rules(std::span<const ItemStack> stacks, const Rules& rules);

// The order the game itself uses. Does not allocate.
void sort_like_game(ItemStack* begin, ItemStack* end) noexcept;
