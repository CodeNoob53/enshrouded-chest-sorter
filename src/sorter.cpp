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
};

// Start from the usual order. Only exchange positions belonging to the
// same named item and tier. Move all stacks of an ID as one run so that
// the game can still merge them, even if variants have different counts.
void order_variants(std::span<const Entry> entries, ItemStack* out) {
    using Run = std::span<const Entry>;
    using Tag = std::array<uint8_t, 16>;
    using Key = std::tuple<uint32_t, uint32_t, uint32_t, Tag, std::string_view>;
    std::map<Key, std::vector<size_t>> positions;
    std::vector<Run> runs;
    while (!entries.empty()) {
        const auto& first = entries.front();
        size_t count = 1;
        while (count < entries.size() && entries[count].stack.item_id == first.stack.item_id) ++count;
        Tag tag{};
        std::memcpy(tag.data(), first.stack.info + item_info::kNameTag, tag.size());
        // Crafted and looted versions can have different internal names.
        // Explicit level suffixes can differ even at the same tier.
        const auto level = first.name.find("_lvl");
        std::string_view qualifier;
        if (tag == Tag{}) qualifier = first.name;
        else if (level != std::string_view::npos) qualifier = first.name.substr(level);
        if (tag != Tag{} || !qualifier.empty())
            positions[{first.place.group, first.kind, first.tier, tag, qualifier}].push_back(runs.size());
        runs.push_back(entries.first(count));
        entries = entries.subspan(count);
    }
    const auto rarer = [](Run a, Run b) {
        return a.front().stack.info[item_info::kRarity] > b.front().stack.info[item_info::kRarity];
    };
    std::vector<Run> variants;
    for (const auto& [key, slots] : positions) {
        if (slots.size() < 2) continue;
        variants.clear();
        for (const auto i : slots) variants.push_back(runs[i]);
        std::stable_sort(variants.begin(), variants.end(), rarer);
        for (size_t i = 0; i < slots.size(); ++i) runs[slots[i]] = variants[i];
    }
    for (const auto run : runs)
        for (const auto& entry : run) *out++ = entry.stack;
}

}  // namespace

std::string_view debug_name(const uint8_t* info) {
    const char* data = nullptr;
    uint32_t length = 0;
    if (!info || !read_blob_string(info + item_info::kDebugName, data, length)) return {};
    return {data, length};
}

void sort_by_rules(ItemStack* begin, ItemStack* end, const Rules& rules) {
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
    order_variants(entries, begin);
}

bool is_sorted_by_rules(std::span<const ItemStack> stacks, const Rules& rules) {
    if (std::any_of(stacks.begin(), stacks.end(), [](const ItemStack& s) { return !s.info; })) return true;
    std::vector<ItemStack> sorted(stacks.begin(), stacks.end());
    sort_by_rules(sorted.data(), sorted.data() + sorted.size(), rules);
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
