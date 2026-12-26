// Usage:
//   sorter_tests <chest-sorter.ini>                      unit tests
//   sorter_tests <chest-sorter.ini> <enshrouded.exe>     also hooks the real routine
//   sorter_tests <chest-sorter.ini> --classify <csv>     prints the group of every item
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "hook.h"
#include "sorter.h"

namespace {

int g_failures = 0;

#define CHECK(condition)                                             \
    do {                                                             \
        if (!(condition)) {                                          \
            ++g_failures;                                            \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition); \
        }                                                            \
    } while (false)

std::string read_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Builds keen::ItemInfo records with only the fields the mod reads.
class Items {
public:
    ItemStack add(uint32_t id, const std::string& name, uint8_t category, uint32_t amount = 1, uint8_t rarity = 0) {
        auto info = std::make_unique<uint8_t[]>(0x1000);
        info[item_info::kCategory] = category;
        info[item_info::kRarity] = rarity;
        const uint32_t blob[2] = {0x40, static_cast<uint32_t>(name.size())};
        std::memcpy(&info[item_info::kDebugName], blob, sizeof blob);
        std::memcpy(&info[item_info::kDebugName + 0x40], name.data(), name.size());
        storage_.push_back(std::move(info));
        return {id, 0, amount, 0, storage_.back().get()};
    }

private:
    std::vector<std::unique_ptr<uint8_t[]>> storage_;
};

constexpr uint8_t kWeapons = 2, kConsumables = 7, kMaterials = 9;

void test_wildcards() {
    CHECK(wildcard_match("*", ""));
    CHECK(wildcard_match("Material_*_Ore*", "Material_T2_Ore_Copper"));
    CHECK(wildcard_match("material_*_BAR", "Material_T4_Iron_Bar"));
    CHECK(!wildcard_match("Material_*_Bar", "Material_T4_Iron_Bars"));
    CHECK(!wildcard_match("Material_*_Ore*", "Material_T1_Fog_Core01"));
    CHECK(wildcard_match("a?c", "abc"));
    CHECK(!wildcard_match("a?c", "ac"));
    CHECK(wildcard_match("*ab*ab", "abxabab"));
}

void test_tier() {
    CHECK(tier_of("Material_T4_Iron_Bar") == 4);
    CHECK(tier_of("T7_Gem_GemOfDestiny") == 7);
    CHECK(tier_of("Key_Gold01") == 0);
    CHECK(tier_of("") == 0);
}

void test_parse() {
    const auto rules = Rules::parse("\xEF\xBB\xBF[other]\nx = *\n[groups]\r\n; note\r\nOre = *_Ore* , *_Rock\r\nbroken\r\nArms=@Weapons\r\nEmpty =\r\n");
    CHECK(rules.size() == 2);
    CHECK(rules.group_name(0) == "Ore");
    CHECK(rules.place("T1_Rock", kMaterials).pattern == 1);
    CHECK(rules.place("Anything", kWeapons).group == 1);
    CHECK(rules.place("Anything", 255).group == kNoGroup);
    CHECK(Rules::parse("").size() == 0);
}

void test_default_config(const Rules& rules) {
    const auto group = [&](const char* name, uint8_t category) {
        return rules.group_name(rules.place(name, category).group);
    };
    CHECK(group("Material_T2_Ore_Copper", kMaterials) == "Ore");
    CHECK(group("Material_T6_Gold_Ore", kMaterials) == "Ore");
    CHECK(group("Material_T1_Fog_Core01_ShroudCore", kMaterials) == "Shroud");
    CHECK(group("Material_T4_Iron_Bar", kMaterials) == "Metal");
    CHECK(group("Material_T1_Wood_Logs", kMaterials) == "Wood");
    CHECK(group("Material_T4_Sulfur", kMaterials) == "Alchemy");
    CHECK(group("Material_T1_Animal_Fur", kMaterials) == "Leather");
    CHECK(group("Material_TX_Trophy_Fell_Dragon_head", kMaterials) == "Trophies");
    CHECK(group("Material_T1_Overgrowth_Ivy", kMaterials) == "Terrain");
    CHECK(group("_Food_raw_bad_T1_fish_common_01", kConsumables) == "Raw food");
    CHECK(group("Food_T3_dish_meat_ChickenSoup", kConsumables) == "Cooked food");
    CHECK(group("Food_T1_raw_fruit_Red_Berries", kConsumables) == "Raw food");
    CHECK(group("Consumable_Potion_Health_T1", kConsumables) == "Potions");
    CHECK(group("Craft_Weapon_T6_2H_Bow", kWeapons) == "Weapons");
}

void test_order(const Rules& rules) {
    Items items;
    std::vector<ItemStack> stacks = {
        items.add(1, "Material_T4_Iron_Bar", kMaterials, 5),   items.add(9, "Material_T1_Wood_Logs", kMaterials, 3),
        items.add(2, "Material_T4_Ore_Iron", kMaterials, 7),   items.add(8, "Material_T2_Copper_Bar", kMaterials, 5),
        items.add(9, "Material_T1_Wood_Logs", kMaterials, 50), items.add(5, "Weapon_T1_Sword", kWeapons, 1, 4),
    };
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules);
    const uint32_t ids[] = {5, 2, 8, 1, 9, 9};
    for (size_t i = 0; i < stacks.size(); ++i) CHECK(stacks[i].item_id == ids[i]);
    CHECK(stacks[4].amount == 50 && stacks[5].amount == 3);
    sort_by_rules(stacks.data(), stacks.data(), rules);
}

void test_unreadable_names(const Rules& rules) {
    Items items;
    auto stack = items.add(1, "x", kWeapons);
    auto* info = const_cast<uint8_t*>(stack.info);
    std::memset(info + item_info::kDebugName, 0xFF, 8);
    CHECK(debug_name(info).empty());
    std::memset(info + item_info::kDebugName, 0, 8);
    CHECK(debug_name(info).empty());
    sort_by_rules(&stack, &stack + 1, rules);
    CHECK(stack.item_id == 1);
}

int g_hook_calls = 0;
void counting_hook(ItemStack* begin, ItemStack* end, bool) {
    ++g_hook_calls;
    sort_like_game(begin, end);
}

// Maps the executable without running it. The untouched routine must agree
// with sort_like_game, which proves the reverse-engineered layout and order.
void test_real_game(const char* path) {
    auto* const module =
        reinterpret_cast<uint8_t*>(LoadLibraryExA(path, nullptr, DONT_RESOLVE_DLL_REFERENCES));
    CHECK(module != nullptr);
    if (!module) return;
    uint8_t* target = nullptr;
    CHECK(find_sort_routine(module, target) == FindResult::Found);
    if (!target) return;
    std::printf("routine at +0x%llx\n", static_cast<unsigned long long>(target - module));

    Items items;
    std::vector<ItemStack> stacks;
    uint32_t seed = 7;
    const auto next = [&](uint32_t limit) { return (seed = seed * 1103515245u + 12345u) / 65536u % limit; };
    for (uint32_t i = 0; i < 200; ++i) {
        const uint32_t id = next(60);
        stacks.push_back(items.add(id, "x", static_cast<uint8_t>(id % 7), i + 1, static_cast<uint8_t>(id % 5)));
    }
    const auto routine = reinterpret_cast<void (*)(ItemStack*, ItemStack*, bool)>(target);
    const size_t bytes = stacks.size() * sizeof(ItemStack);
    auto by_game = stacks, by_us = stacks, by_hook = stacks;
    routine(by_game.data(), by_game.data() + by_game.size(), false);
    sort_like_game(by_us.data(), by_us.data() + by_us.size());
    CHECK(std::memcmp(by_game.data(), by_us.data(), bytes) == 0);
    CHECK(std::memcmp(by_game.data(), stacks.data(), bytes) != 0);

    CHECK(redirect(target, reinterpret_cast<const void*>(&counting_hook)));
    routine(by_hook.data(), by_hook.data() + by_hook.size(), false);
    CHECK(g_hook_calls == 1);
    CHECK(std::memcmp(by_game.data(), by_hook.data(), bytes) == 0);
}

// CSV from tools/dump_items.py: item_id,category,name
void classify(const Rules& rules, const char* path) {
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    while (std::getline(file, line)) {
        const auto a = line.find(','), b = line.find(',', a + 1);
        if (b == line.npos) continue;
        const auto name = line.substr(b + 1);
        const auto place = rules.place(name, static_cast<uint8_t>(std::stoi(line.substr(a + 1))));
        std::printf("%s\t%s\n", std::string(rules.group_name(place.group)).c_str(), name.c_str());
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const auto rules = Rules::parse(read_file(argv[1]));
    if (argc == 4 && std::string(argv[2]) == "--classify") {
        classify(rules, argv[3]);
        return 0;
    }
    test_wildcards();
    test_tier();
    test_parse();
    test_default_config(rules);
    test_order(rules);
    test_unreadable_names(rules);
    if (argc == 3) test_real_game(argv[2]);
    std::printf(g_failures ? "%d checks failed\n" : "all tests passed\n", g_failures);
    return g_failures != 0;
}
