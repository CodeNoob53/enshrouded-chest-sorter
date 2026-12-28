#include "sorter.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

namespace {

// keen::BlobString: an offset relative to the field itself, then a length.
// Separate function because __try cannot live next to C++ objects.
bool read_blob_string(const uint8_t* field, const char*& data, uint32_t& length) {
    constexpr uint32_t kMaxLength = 256;
    constexpr uint32_t kMaxOffset = 1 << 20;
    __try {
        uint32_t offset;
        std::memcpy(&offset, field, sizeof offset);
        std::memcpy(&length, field + 4, sizeof length);
        if (offset == 0 || offset > kMaxOffset || length == 0 || length > kMaxLength) return false;
        data = reinterpret_cast<const char*>(field + offset);
        for (uint32_t i = 0; i < length; ++i) {
            if (data[i] < 0x20 || data[i] > 0x7E) return false;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct Entry {
    Placement place;
    uint32_t kind;
    uint32_t tier;
    std::string_view name;
    ItemStack stack;
    size_t family = 0;
    uint8_t rarity = 0;
    uint32_t level = 0;
};

// Anchor each family at its first position in the normal order. Ranking
// whole families first keeps the comparison transitive across unrelated items.
void order_variants(std::vector<Entry>& entries, const InstanceQualities& qualities) {
    using Tag = std::array<uint8_t, 16>;
    using Key = std::tuple<uint32_t, uint32_t, Tag, std::string_view>;
    std::map<Key, size_t> first;
    for (size_t i = 0; i < entries.size(); ++i) {
        auto& entry = entries[i];
        const auto& stack = entry.stack;
        // Only a fixed catalog level is meaningful without a live item roll.
        uint32_t range[2];
        std::memcpy(range, stack.info + item_info::kLevelRange, sizeof range);
        if (range[0] == range[1]) entry.level = range[0];
        entry.rarity = stack.info[item_info::kRarity];
        if (stack.instance_id) {
            const auto it = qualities.find(stack.instance_id);
            if (it != qualities.end() && it->second.item_id == stack.item_id) {
                entry.level = it->second.level;
                entry.rarity = it->second.rarity;
            }
        }
        Tag tag{};
        std::memcpy(tag.data(), stack.info + item_info::kNameTag, tag.size());
        // Crafted and looted versions can have different internal names.
        const auto fallback = tag == Tag{} ? entry.name : std::string_view{};
        entry.family = i;
        if (tag != Tag{} || !fallback.empty()) {
            const Key key{entry.place.group, entry.kind, tag, fallback};
            entry.family = first.try_emplace(key, i).first->second;
        }
    }
    // Ties retain the ID and amount ordering needed for merging.
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        if (a.family != b.family) return a.family < b.family;
        return std::tie(a.rarity, a.level) > std::tie(b.rarity, b.level);
    });
}

}  // namespace

std::string_view debug_name(const uint8_t* info) {
    const char* data = nullptr;
    uint32_t length = 0;
    if (!info || !read_blob_string(info + item_info::kDebugName, data, length)) return {};
    return {data, length};
}

void sort_by_rules(ItemStack* begin, ItemStack* end, const Rules& rules,
                   const InstanceQualities& qualities) {
    std::vector<Entry> entries;
    entries.reserve(static_cast<size_t>(end - begin));
    for (auto* it = begin; it != end; ++it) {
        const auto name = debug_name(it->info);
        const auto category = it->info[item_info::kCategory];
        const auto place = rules.place(name, category);
        entries.push_back({place, rules.subgroup(name, category, place.group), tier_of(name), name, *it});
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return std::tie(a.place.group, a.kind, a.place.pattern, a.tier, a.name, a.stack.item_id, b.stack.amount) <
               std::tie(b.place.group, b.kind, b.place.pattern, b.tier, b.name, b.stack.item_id, a.stack.amount);
    });
    order_variants(entries, qualities);
    for (const auto& entry : entries) *begin++ = entry.stack;
}

bool is_sorted_by_rules(std::span<const ItemStack> stacks, const Rules& rules,
                        const InstanceQualities& qualities) {
    if (std::any_of(stacks.begin(), stacks.end(), [](const ItemStack& s) { return !s.info; })) return true;
    std::vector<ItemStack> sorted(stacks.begin(), stacks.end());
    sort_by_rules(sorted.data(), sorted.data() + sorted.size(), rules, qualities);
    return std::equal(stacks.begin(), stacks.end(), sorted.begin(), [](const ItemStack& a, const ItemStack& b) {
        return a.item_id == b.item_id && a.instance_id == b.instance_id && a.amount == b.amount;
    });
}

void sort_like_game(ItemStack* begin, ItemStack* end) noexcept {
    std::sort(begin, end, [](const ItemStack& a, const ItemStack& b) {
        const auto key = [](const ItemStack& s) {
            return std::make_tuple(s.info[item_info::kCategory], s.info[item_info::kAmmunitionType],
                                   s.info[item_info::kRarity], s.item_id);
        };
        const auto ka = key(a), kb = key(b);
        return ka != kb ? ka < kb : a.amount > b.amount;
    });
}
