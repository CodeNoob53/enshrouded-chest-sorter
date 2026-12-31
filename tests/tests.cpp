// Usage:
//   sorter_tests <chest-sorter.ini>                      unit tests
//   sorter_tests <chest-sorter.ini> <enshrouded.exe>     also hooks the real routine
//   sorter_tests <chest-sorter.ini> <enshrouded.exe> <texts> <language>
//                                                        also prints all chest names
//   sorter_tests <chest-sorter.ini> --catalog <csv>      TSV with all three mod levels
//   sorter_tests <chest-sorter.ini> --classify <csv>     prints the group of every item
#include <windows.h>

#include <algorithm>
#include <array>
#include <map>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base_chests.h"
#include "chest_names.h"
#include "fake_world.h"
#include "bench/metrics.h"
#include "game_text.h"
#include "hook.h"
#include "plan.h"
#include "layout_store.h"
#include "ini.h"
#include "rename.h"
#include "report.h"
#include "scan.h"
#include "transfer.h"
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
        std::memcpy(&info[item_info::kItemId], &id, sizeof id);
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
    // The same places as in the crafting menus of the game.
    CHECK(group("_Consumable_Potion_Health_T5_HoT", kConsumables) == "Potions");
    CHECK(group("Food_T1_Goat_Bait", 13) == "Animal husbandry");
    CHECK(group("Material_T1_Goat_Feeding", 13) == "Animal husbandry");
    CHECK(group("Animal_Farm_Feeder_Goat", 6) == "Animal husbandry");
    CHECK(group("Material_T2_Moth_FishingBait", 8) == "Animal husbandry");
    CHECK(group("Material_T1_Fire_Fly_FishingBait", kMaterials) == "Animal husbandry");
    CHECK(group("Animal_Pet_Feeder_Cat", 6) == "Animal husbandry");
    CHECK(group("Animal_Pet_Housing_Sleeping_Bed_Cat", 6) == "Animal husbandry");
    CHECK(group("Prop_Decoration_T0_Bowl_Wooden", 6) == "Furniture");
    CHECK(group("Prop_Decoration_TX_Pillow_Animal_01_TwitchDrop", 6) == "Furniture");
    CHECK(group("Material_T1_Token_WeaponUpgrade_Rune01", kMaterials) == "Runes");
    CHECK(group("Material_T3_Fognest_Ressource", kMaterials) == "Essences");
    CHECK(group("Material_T1_Resin", kMaterials) == "Crafting materials");
    CHECK(group("Tool_Torch01", kWeapons) == "Tools");
    CHECK(group("Tool_Water_Pouch_Refillable", 3) == "Potions");
    CHECK(group("Material_T1_CritterParts", kMaterials) == "Animal parts");
    CHECK(group("Material_T1_SpiderGland", kMaterials) == "Alchemy");
    CHECK(group("_Material_TX_Trophy_Fell_Critter_Queen_head", kMaterials) == "Trophies");
    CHECK(group("Material_T6_Poison_Sting", kMaterials) == "Animal parts");
    CHECK(group("Material_T7_Fish_Poison_Gland", kMaterials) == "Animal parts");
    CHECK(group("Material_T1_KryptCrystal", kMaterials) == "Essences");
    CHECK(group("Material_T7_Vorgoth_Blood", kMaterials) == "Essences");
    CHECK(group("Material_T6_PaperReed", kMaterials) == "Cloth");
    CHECK(group("ColorPalette_T1_ColorPalette_01", 16) == "Dyes");
    CHECK(group("Prop_Component_T2_Sawblades", kMaterials) == "Workshops");
    CHECK(group("Prop_NPC_barber_hairstyle_dummy_wigHead_00_empty", 6) == "Furniture");
    CHECK(group("Base_Door_Secret_Ancient", 6) == "Furniture");
    CHECK(group("Material_T5_SlurpBroth", kMaterials) == "Cooking");
    CHECK(group("NpcSummoner_Intro", 6) == "Tools");
    CHECK(group("Tool_Camera", 3) == "Tools");
    CHECK(group("_Prop_Decoration_WinterSeason01_Wallpaper_Recipe", kConsumables) == "Furniture");
    CHECK(group("Food_WheatProduct_Bread", kConsumables) == "Other food");
    CHECK(group("Surprise_Enemy_SkeletonSkull", kConsumables) == "Consumables");
    CHECK(group("Consumable_Toy_Grenade_Snowball_T5", kWeapons) == "Consumables");
    CHECK(group("Material_T1_Bones", kMaterials) == "Animal parts");
    CHECK(group("Build_TerrainMaterial_T6_Wetlands_Gold_Coins", kMaterials) == "Currency");
    CHECK(group("Build_TerrainMaterial_T1_Stone", kMaterials) == "Terrain");
    CHECK(group("Material_T1_Stone_Flint", kMaterials) == "Terrain");
    CHECK(group("Consumable_Necromancer_Grenade_T2", kWeapons) == "Throwables");
    CHECK(group("Prop_Decoration_Boss_Trophy_Fell_Heavy_02_bronze", 6) == "Furniture");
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

    // Kinds lie together inside of a group, whatever their tiers are.
    stacks = {items.add(11, "Weapon_T5_1H_Mace_01", kWeapons), items.add(12, "Weapon_T1_2H_Bow_01", kWeapons),
              items.add(13, "Weapon_T1_1H_Mace_01", kWeapons), items.add(14, "Weapon_T2_1H_Wand_01", kWeapons),
              items.add(15, "Weapon_T4_2H_Bow_01", kWeapons),  items.add(16, "Weapon_T3_1H_Mace_01", kWeapons)};
    CHECK(!is_sorted_by_rules(stacks, rules));
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules);
    CHECK(is_sorted_by_rules(stacks, rules));
    const uint32_t by_kind[] = {13, 16, 11, 12, 15, 14};
    for (size_t i = 0; i < stacks.size(); ++i) CHECK(stacks[i].item_id == by_kind[i]);
    // Group matching names across tiers, then compare rarity before level.
    // An unrelated ring must not split the family or get promoted by rarity.
    const auto variant = [&](uint32_t id, const char* name, uint8_t rarity, uint8_t tag, uint32_t amount = 1) {
        auto s = items.add(id, name, 1, amount, rarity);
        const_cast<uint8_t*>(s.info)[item_info::kNameTag] = tag;
        return s;
    };
    stacks = {variant(20, "Ring_T1_A", 0, 1, 4), variant(21, "Ring_T1_B", 4, 2),
              variant(22, "Ring_T1_C", 3, 1), variant(23, "Ring_T2_A", 4, 1),
              variant(20, "Ring_T1_A", 0, 1, 9), variant(24, "Ring_T1_D", 3, 1)};
    CHECK(!is_sorted_by_rules(stacks, rules));
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules);
    const uint32_t by_rarity[] = {23, 22, 24, 20, 20, 21};
    for (size_t i = 0; i < stacks.size(); ++i) CHECK(stacks[i].item_id == by_rarity[i]);
    CHECK(stacks[3].amount == 9 && stacks[4].amount == 4);
    CHECK(is_sorted_by_rules(stacks, rules));

    stacks = {variant(25, "Ammo_T3_Spell_Fire_lvl12", 1, 3), variant(26, "Ammo_T3_Spell_Fire_lvl17", 4, 3)};
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules);
    CHECK(stacks[0].item_id == 26 && stacks[1].item_id == 25);

    // Named variants can also match distinct patterns in the same group.
    stacks = {variant(30, "Shield_T2_Lore_ShieldEpic_Ministory_17", 2, 5),
              variant(31, "Craft_Shield_T2_Lore_ShieldEpic_Ministory_17", 4, 5)};
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules);
    CHECK(stacks[0].item_id == 31 && stacks[1].item_id == 30);
    sort_like_game(stacks.data(), stacks.data() + stacks.size());
    CHECK(stacks[0].item_id == 30 && stacks[1].item_id == 31);

    stacks = {variant(40, "Ring_T1_Mana", 1, 0), variant(41, "Ring_T1_Mana", 3, 0),
              variant(42, "Ring_T1_Stamina", 4, 0)};
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules);
    CHECK(stacks[0].item_id == 41 && stacks[1].item_id == 40 && stacks[2].item_id == 42);
    auto ring = variant(50, "Ring_T1_Mana", 1, 6);
    stacks.assign(4, ring);
    for (uint32_t i = 0; i < stacks.size(); ++i) stacks[i].instance_id = 100 + i;
    const InstanceQualities rolls{{100, {50, 1, 5}}, {101, {50, 4, 6}}, {102, {50, 3, 5}}, {103, {50, 4, 5}}};
    CHECK(!is_sorted_by_rules(stacks, rules, rolls));
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules, rolls);
    const uint32_t by_instance[] = {101, 103, 102, 100};
    for (size_t i = 0; i < stacks.size(); ++i) CHECK(stacks[i].instance_id == by_instance[i]);
    CHECK(is_sorted_by_rules(stacks, rules, rolls));
    // Different item levels inside one ID must not split the rarity order.
    auto staff = items.add(51, "Weapon_T1_2H_Staff", kWeapons);
    stacks.assign(3, staff);
    for (uint32_t i = 0; i < stacks.size(); ++i) stacks[i].instance_id = 200 + i;
    const InstanceQualities air{{200, {51, 2, 5}}, {201, {51, 4, 3}}, {202, {51, 1, 7}}};
    sort_by_rules(stacks.data(), stacks.data() + stacks.size(), rules, air);
    CHECK(stacks[0].instance_id == 201 && stacks[1].instance_id == 200 && stacks[2].instance_id == 202);
    CHECK(is_sorted_by_rules(stacks, rules, air));
    CHECK(is_sorted_by_rules({}, rules));
    stacks[0].info = nullptr;
    CHECK(is_sorted_by_rules(stacks, rules));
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

// Names as a player with the Ukrainian game sees them, without the game itself.
ChestNames ukrainian_names(const Rules& rules, const std::string& csv) {
    return ChestNames::build(csv, rules, "uk-UA", [](uint32_t id) {
        return id == 0x47FB9299 ? "Зброя" : id == 0x2BE4BAB5 ? "Дерево" : "";
    });
}

void test_csv() {
    const auto rows = parse_csv("\xEF\xBB\xBF" "a;b\r\n\"x;\"\"y\"\"\";2\r\n");
    CHECK(rows.size() == 3 && rows[0][0] == "a" && rows[1][0] == "x;\"y\"" && rows[1][1] == "2");
    CHECK(parse_csv("a,b;c\n")[0].size() == 2);
    CHECK(parse_csv("").size() == 1);
}

void test_chest_names(const Rules& rules, const std::string& ini, const std::string& csv) {
    const auto names = ukrainian_names(rules, csv);
    const auto groups = [&](const char* name) {
        std::string text;
        for (const auto g : names.groups_in(name)) text += std::string(rules.group_name(g)) + "|";
        return text;
    };
    CHECK(groups("Ore") == "Ore|");
    CHECK(groups("  РУДА ") == "Ore|");
    CHECK(groups("дерево, Руда") == "Ore|Wood|");
    CHECK(groups("Булави") == "Maces|");
    CHECK(groups("Руда, мій ящик 2") == "Ore|");
    CHECK(groups("Мій ящик").empty() && groups("").empty() && groups(",,").empty() && groups("\xFF\xFE").empty());

    const auto rows = parse_csv(csv);
    for (uint32_t g = 0; g < rules.total(); ++g) {
        // Every group is in the table once, and its name leads back to it.
        CHECK(std::count_if(rows.begin(), rows.end(), [&](const auto& r) { return r[0] == rules.group_name(g); }) == 1);
        CHECK(names.groups_in(names.display_name(g)) == std::vector<uint32_t>{g});
    }

    // Own column, then the game, then English.
    const auto small = Rules::parse("[groups]\nOre=*o*\nWood=*w*\nHerbs=*h*\nStone=*s*\n");
    const auto game = [](uint32_t id) { return id == 7 ? "Holz" : id == 8 ? "Holz" : id == 9 ? "Stein, Glas" : ""; };
    const std::string table = "group,game text,en,de,pt,pt-BR\nOre,7,Ore,Erz,Um,Dois\nWood,7,Wood,\nHerbs,8,Herbs\nStone,9,Rock\n";
    auto built = ChestNames::build(table, small, "de-DE", game);
    CHECK(built.display_name(0) == "Erz" && built.display_name(1) == "Holz");
    CHECK(built.display_name(2) == "Herbs");  // "Holz" is taken
    CHECK(built.display_name(3) == "Rock");   // a comma would make two names of it
    CHECK(built.groups_in("Dois") == std::vector<uint32_t>{0});
    CHECK(ChestNames::build(table, small, "pt-BR", game).display_name(0) == "Dois");
    CHECK(ChestNames::build(table, small, "pt-PT", game).display_name(0) == "Um");
    CHECK(ChestNames::build(table, small, "", [](uint32_t) { return ""; }).display_name(0) == "Ore");
    CHECK(ChestNames::build("", small, "de-DE", game).display_name(0) == "Ore");

    CHECK(read_chest_options(ini).log_plan && !read_chest_options("").log_plan);
    CHECK(!read_chest_options("[chests]\nlog_plan = 0 ; 1 - yes\n").log_plan);
    CHECK(read_chest_options("[chests]\nlog_plan = 1   ; 1 - yes, 0 - no\n").log_plan);
    CHECK(!read_chest_options("[groups]\nlog_plan = 1\n").log_plan);
}

ChestStack stack_of(uint32_t item, uint32_t group, uint32_t amount, uint32_t max = 100, uint32_t instance = 0) {
    return {item, instance, amount, max, group, "item" + std::to_string(item)};
}

void test_plan() {
    const auto make = [](uint32_t id, std::vector<uint32_t> groups, uint32_t slots, std::vector<ChestStack> stacks) {
        return Chest{id, "chest", std::move(groups), {}, true, slots, std::move(stacks)};
    };
    // Misplaced stacks go home, stacks at home and stacks without a home stay.
    auto plan = plan_distribution({make(1, {0}, 8, {stack_of(10, 0, 5), stack_of(20, 1, 6), stack_of(30, 7, 1)}),
                                   make(2, {1}, 8, {})});
    CHECK(plan.moves.size() == 1 && plan.moves[0].from == 0 && plan.moves[0].to == 1);
    CHECK(plan.moves[0].stack.item_id == 20 && plan.no_space.empty());

    // Unnamed chests and chests that refuse deposits neither give nor take.
    auto refuses = make(2, {1}, 8, {stack_of(11, 0, 1)});
    refuses.accepts_deposits = false;
    plan = plan_distribution({make(1, {0}, 8, {stack_of(20, 1, 6)}), refuses, make(3, {}, 8, {stack_of(12, 0, 1)})});
    CHECK(plan.moves.empty() && plan.no_space.empty());

    // The chest that already has the item wins, then the most specific one.
    plan = plan_distribution({make(1, {5}, 8, {stack_of(20, 1, 6), stack_of(21, 1, 6)}), make(2, {1, 2}, 8, {stack_of(20, 1, 1)}),
                              make(3, {1}, 8, {})});
    CHECK(plan.moves.size() == 2 && plan.moves[0].to == 1 && plan.moves[1].to == 2);

    // A full chest still takes what merges, but nothing else.
    plan = plan_distribution({make(1, {0}, 8, {stack_of(20, 1, 40), stack_of(20, 1, 40), stack_of(22, 1, 1, 1, 9)}),
                              make(2, {1}, 1, {stack_of(20, 1, 50)})});
    CHECK(plan.moves.size() == 1 && plan.moves[0].stack.amount == 40 && plan.no_space.size() == 2);

    // Two full chests swap as soon as one slot is free.
    plan = plan_distribution({make(1, {0}, 1, {stack_of(20, 1, 1, 1)}), make(2, {1}, 2, {stack_of(10, 0, 1, 1), stack_of(21, 1, 1, 1)}),
                              make(3, {0}, 1, {})});
    CHECK(plan.moves.size() == 2 && plan.no_space.empty());
    CHECK(plan_distribution({}).moves.empty());

    // Full chests exchange stacks in a ring.
    plan = plan_distribution({make(1, {0}, 1, {stack_of(20, 1, 1, 1)}), make(2, {1}, 1, {stack_of(30, 2, 1, 1)}),
                              make(3, {2}, 1, {stack_of(10, 0, 1, 1)})});
    CHECK(plan.moves.size() == 3 && plan.no_space.empty());
}

void test_assign_groups(const Rules& rules, const std::string& ini, const std::string& csv) {
    const auto names = ukrainian_names(rules, csv);
    const auto group = [&](const char* name) { return names.groups_in(name).at(0); };
    const auto ore = group("Ore"), wood = group("Wood"), metal = group("Metal");
    std::vector<Chest> chests = {
        {1, "", {}, {}, true, 8, {stack_of(1, ore, 9, 10), stack_of(2, ore, 9, 10), stack_of(3, wood, 1, 10)}},
        {2, "", {}, {}, true, 8, {stack_of(3, wood, 9, 10), stack_of(4, wood, 9, 10), stack_of(5, metal, 1, 10)}},
        {3, "Мій ящик", {}, {}, true, 8, {stack_of(1, ore, 1, 10)}},
        {4, "", {}, {}, false, 8, {stack_of(1, ore, 1, 10)}},
    };
    const auto manage_all = read_chest_options("[chests]\nrename_chests = 1\nassign = 0\n");
    CHECK(manage_all.assign && manage_all.rename_chests);
    assign_groups(chests, rules, names, manage_all);
    CHECK(!chests[0].groups.empty() && chests[0].groups.front() == ore);
    CHECK(!chests[1].groups.empty() && chests[1].groups.front() == wood);
    CHECK(chests[0].suggested_name.starts_with("Руда") && chests[1].suggested_name.starts_with("Дерево"));
    CHECK(!chests[2].groups.empty() && chests[2].groups.front() == metal && chests[3].groups.empty());
    const auto shipped = read_chest_options(ini), none = read_chest_options("");
    CHECK(shipped.snapshot && !none.snapshot);
    CHECK(shipped.assign && !shipped.rename_chests);
    CHECK(none.assign && !none.rename_chests);
    const auto off = read_chest_options("[chests]\nassign = 0\nrename_chests = 0;x\n");
    CHECK(!off.assign && !off.rename_chests);

    // Random crowded bases: nothing is lost, no chest overflows.
    const auto balance = Balance::parse(ini, rules);
    // Items 0..59 are of subgroups, the others of groups.
    const auto sub_of = [&](uint32_t item) {
        return item < 60 ? static_cast<uint32_t>(rules.size() + item % (rules.subgroups_end() - rules.size())) : kNoGroup;
    };
    const auto group_of = [&](uint32_t item) {
        return item < 60 ? rules.parent(sub_of(item)) : item % static_cast<uint32_t>(rules.size());
    };
    uint32_t seed = 1, stuck = 0, moves = 0;
    std::array<size_t, 4> later{}, later_unnamed{};
    size_t settled_moves = 0, restless = 0;
    const auto next = [&](uint32_t limit) { return (seed = seed * 1103515245u + 12345u) / 65536u % limit; };
    for (int round = 0; round < 300; ++round) {
        std::vector<Chest> base;
        for (uint32_t c = 0; c < 9; ++c) {
            base.push_back({c + 1, "", {}, {}, true, 24, {}});
            const uint32_t used = c == 0 ? 3 : 24 - next(2);
            for (uint32_t s = 0; s < used; ++s) {
                const uint32_t item = next(120);
                const bool unique = item % 6 == 0;
                base[c].stacks.push_back({item + 1, unique ? round * 1000 + c * 24 + s + 1 : 0, unique ? 1 : next(50) + 1, unique ? 1u : 50u,
                                          group_of(item), "x", sub_of(item), rules.category(group_of(item))});
            }
        }
        const auto apply = [](std::vector<Chest>& where, const Plan& plan) {
            for (const auto& m : plan.moves) {
                auto& from = where[m.from].stacks;
                const auto it = std::find_if(from.begin(), from.end(), [&](const ChestStack& s) {
                    return s.item_id == m.stack.item_id && s.instance_id == m.stack.instance_id && s.amount == m.stack.amount;
                });
                if (it == from.end()) return false;
                from.erase(it);
            }
            for (const auto& m : plan.moves) {
                auto left = m.stack;
                for (auto& s : where[m.to].stacks) {
                    if (s.item_id != left.item_id || s.instance_id || left.instance_id) continue;
                    const auto part = std::min(left.amount, s.max_amount - s.amount);
                    s.amount += part;
                    left.amount -= part;
                }
                if (left.amount) where[m.to].stacks.push_back(left);
            }
            return true;
        };
        const auto total = [](const std::vector<Chest>& where) {
            std::map<uint32_t, uint64_t> sum;
            for (const auto& c : where)
                for (const auto& s : c.stacks) sum[s.item_id] += s.amount;
            return sum;
        };
        assign_groups(base, rules, names, {}, balance);
        auto after = base;
        const auto plan = plan_distribution(base);
        CHECK(apply(after, plan));
        CHECK(total(after) == total(base));
        for (const auto& c : after) CHECK(c.stacks.size() <= c.slots);
        std::set<uint32_t> moved;
        for (const auto& m : plan.moves) {
            if (m.stack.instance_id) CHECK(moved.insert(m.stack.instance_id).second);
        }
        moves += static_cast<uint32_t>(plan.moves.size());
        stuck += static_cast<uint32_t>(plan.no_space.size());
        // Sort again and again while the chests have no names.
        auto unnamed = after;
        for (auto& turn : later_unnamed) {
            for (auto& c : unnamed) {
                c.suggested_name.clear();
                c.groups.clear();
                c.assigned = c.spare = false;
            }
            assign_groups(unnamed, rules, names, {}, balance);
            const auto next_plan = plan_distribution(unnamed);
            CHECK(apply(unnamed, next_plan));
            CHECK(total(unnamed) == total(base));
            turn += next_plan.moves.size();
        }
        // With plan_base the second time has nothing to do, unless there was no room.
        auto settled = base;
        for (auto& c : settled) c = {c.id, c.name, {}, {}, true, c.slots, c.stacks};
        const auto first = plan_base(settled, rules, names, {}, balance);
        CHECK(apply(settled, first) && total(settled) == total(base));
        for (auto& c : settled) c = {c.id, c.name, {}, {}, true, c.slots, c.stacks};
        const auto once_more = plan_base(settled, rules, names, {}, balance).moves.size();
        settled_moves += once_more;
        restless += once_more != 0;
        // The same with the chests renamed.
        for (size_t turn = 0; turn < later.size(); ++turn) {
            for (auto& c : after) {
                if (!c.suggested_name.empty()) {
                    c.name = c.suggested_name;
                }
                c.suggested_name.clear();
                c.groups = names.groups_in(c.name);
                c.assigned = c.spare = false;
            }
            assign_groups(after, rules, names, manage_all, balance);
            const auto next_plan = plan_distribution(after);
            CHECK(apply(after, next_plan));
            CHECK(total(after) == total(base));
            later[turn] += next_plan.moves.size();
        }
    }
    std::printf("300 crowded bases: %u moves, %u without space, then %zu, %zu, %zu, %zu moves\n", moves, stuck, later[0], later[1],
                later[2], later[3]);
    // Two results that take turns are possible, but must stay very rare.
    std::printf("planned to stay: %zu bases move %zu stacks again\n", restless, settled_moves);
    CHECK(restless <= 1 && settled_moves <= 3);
    std::printf("without names: %zu, %zu, %zu, %zu moves\n", later_unnamed[0], later_unnamed[1], later_unnamed[2], later_unnamed[3]);
}

void test_deferred_names() {
    FakeWorld world;
    WaitingNames queue;
    const auto now = WaitingNames::Clock::now();
    const auto tick = std::chrono::milliseconds(16);
    const std::vector<Rename> changes = {{0, 11, "Old", "New", 43}};
    queue.put(world.server_state(), changes, now, true);
    CHECK(queue.take(world.server(), now + tick).renames.empty());
    auto next = queue.take(world.server(), now + tick * 2);
    CHECK(next.problem.empty() && next.renames.size() == 1);
    if (!next.renames.empty()) CHECK(next.renames[0].expected_id == 43);
    CHECK(queue.take(world.server(), now + tick * 3).renames.empty());

    queue.put(world.server_state(), changes, now, true);
    CHECK(!queue.take(nullptr, now + tick).problem.empty());
    CHECK(queue.take(world.server(), now + tick * 2).renames.empty());
    queue.put(world.server_state(), changes, now, true);
    CHECK(!queue.take(world.server(), now + std::chrono::seconds(6)).problem.empty());

    // A later sort supersedes the previous batch.
    queue.put(world.server_state(), changes, now, true);
    queue.put(world.server_state(), {}, now + tick);
    CHECK(queue.take(world.server(), now + tick * 2).renames.empty());
    queue.put(world.server_state(), changes, now);
    CHECK(queue.take(world.server(), now + tick).renames.size() == 1);
}

void test_names_to_give() {
    const auto chest = [](uint32_t id, const char* name, const char* suggested, bool assigned, bool accepts = true) {
        Chest c{id, name, {}, suggested, accepts, 8, {}};
        c.assigned = assigned;
        c.spare = !assigned;
        return c;
    };
    const std::vector<Chest> chests = {chest(1, "", "Руда", true), chest(2, "Дерево", "Дерево", true),
                                       chest(3, "моє", "Метал", true), chest(4, "моє", "", false),
                                       chest(5, "моє", "Метал", true, false), chest(6, "", "", true)};
    const auto numbers = [&](const ChestOptions& options) {
        std::vector<uint32_t> ids;
        for (const auto& rename : names_to_give(chests, options)) ids.push_back(rename.chest);
        return ids;
    };
    ChestOptions options;
    options.rename_chests = true;
    CHECK((numbers(options) == std::vector<uint32_t>{1, 3, 4}));
    options.rename_chests = false;
    CHECK((numbers(options) == std::vector<uint32_t>{1}));
    auto previous = chests;
    previous[2].auto_named = previous[3].auto_named = true;
    const auto managed = names_to_give(previous, options);
    CHECK(managed.size() == 3 && managed[1].chest == 3 && managed[2].to.empty());
    options.assign = false;
    CHECK(names_to_give(previous, options).empty());
    options.assign = true;
    // A chest the plan leaves alone keeps its name.
    CHECK(names_to_give({{1, "моє", {}, {}, true, 8, {}}}, {}).empty());
    options.rename_chests = true;
    // Too long for the game: cut between two letters.
    std::string name = "x";
    while (name.size() < 400) name += "Ї";
    const auto cut = names_to_give({chest(1, "", name.c_str(), true)}, options);
    CHECK(cut.size() == 1 && cut[0].to.size() == 255 && name.starts_with(cut[0].to));
    CHECK(names_to_give({chest(1, cut[0].to.c_str(), name.c_str(), true)}, options).empty());
    CHECK(report_names({{0, 1, "", "Руда"}, {2, 3, "моє", ""}}, true) ==
          "ПЕРЕЙМЕНОВАНО:\n    Ящик 1, без назви → \"Руда\"\n    Ящик 3, \"моє\" → без назви");
}

void test_scan() {
    auto* const self = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    CHECK(find_pattern(self, "?? ??").empty());
    CHECK(find_pattern(self, "0F 0B 13 37 0F 0B 13 38 0F 0B 13 39").empty());
}

// The real lookups of the game read a world built by the test.
void test_real_lookups(uint8_t* module, uint8_t* sort_routine, const Rules& rules, const std::string& csv) {
    GameApi api;
    const auto missing = find_game_api(module, api);
    if (!missing.empty()) std::printf("not found: %s\n", missing.c_str());
    CHECK(missing.empty());
    if (!missing.empty()) return;
    std::printf("sortInventory call at +0x%llx\n", static_cast<unsigned long long>(api.sort_inventory_call - module));

    Items items;
    const auto ore = items.add(501, "Material_T2_Ore_Copper", kMaterials);
    const auto wood = items.add(502, "Material_T1_Wood_Logs", kMaterials);
    const_cast<uint8_t*>(ore.info)[0x14] = 250;

    FakeWorld world;
    world.add_item(501, ore.info);
    world.add_item(502, wood.info);
    world.add_chest(11, "Руда", {{501, 30, 0}, {0, 0, 0}, {502, 7, 0}});
    world.add_chest(12, "Дерево", {{502, 1, 0}, {502, 1, 0}, {502, 1, 0}, {502, 1, 0}, {502, 1, 0}, {502, 1, 0}, {502, 1, 0}, {502, 1, 0}, {501, 9, 77}}, 3);
    world.add_chest(13, "", {{501, 1, 0}});
    world.add_chest(14, "Ore", {}, 1, true, 0);
    world.add_chest(15, "Ore", {}, 1, false);
    world.add_chest(16, "Ore", {}, 1, true, 1);
    world.add_chest(17, "Ore", {}, 1, true, -1, false);       // near, but not a magic chest
    world.add_chest(18, "Ore", {}, 1, true, -1, true, 500);  // outside of the base area

    world.open(11);
    auto base = read_base(api, world.ecs(), world.action());
    CHECK(base.problem.empty() && base.opened_is_in_base);
    CHECK(base.chests.size() == 7);
    if (base.chests.size() == 7) {
        const auto& chest = base.chests;
        CHECK(chest[0].id == 11 && chest[0].name == "Руда" && chest[0].cells.size() == 8 && chest[0].accepts_deposits);
        CHECK(chest[0].cells[0].stack.item_id == 501 && chest[0].cells[0].stack.amount == 30);
        CHECK(chest[0].cells[1].stack.item_id == 0 && chest[0].cells[2].stack.item_id == 502);
        CHECK(debug_name(chest[0].cells[0].stack.info) == "Material_T2_Ore_Copper");
        CHECK(max_stack(chest[0].cells[0].stack.info) == 250 && max_stack(nullptr) == 1);
        CHECK(chest[1].cells.size() == 24 && chest[1].cells[8].stack.instance_id == 77);
        CHECK(chest[1].cells[8].inventory == 1201 && chest[1].cells[8].index == 0);
        CHECK(chest[2].name.empty() && !chest[2].name_id);
        CHECK(chest[0].name_id.value_or(0) != 0);
        CHECK(!chest[3].accepts_deposits && !chest[4].accepts_deposits && chest[5].accepts_deposits);
    }

    // The same steps as in the mod, to see the text of the log.
    const auto names = ukrainian_names(rules, csv);
    std::vector<Chest> chests;
    for (const auto& raw : base.chests) {
        Chest chest{raw.id, raw.name, names.groups_in(raw.name), {}, raw.accepts_deposits, static_cast<uint32_t>(raw.cells.size()), {}};
        for (const auto& cell : raw.cells) {
            const auto& s = cell.stack;
            if (s.item_id == 0) continue;
            const auto name = debug_name(s.info);
            chest.stacks.push_back({s.item_id, s.instance_id, s.amount, max_stack(s.info), rules.place(name, kMaterials).group, std::string(name)});
        }
        chests.push_back(chest);
    }
    const auto plan = plan_distribution(chests);
    CHECK(plan.moves.size() == 2);
    for (const bool ukrainian : {true, false}) std::printf("%s\n", report(chests, plan, names, ukrainian, ukrainian).c_str());

    world.open(17);
    const auto ordinary = read_base(api, world.ecs(), world.action());
    CHECK(!ordinary.opened_is_in_base && ordinary.chests.size() == 1 && ordinary.chests[0].name == "Ore");
    world.open(18);
    CHECK(!read_base(api, world.ecs(), world.action()).problem.empty());
    world.open(999);
    CHECK(!read_base(api, world.ecs(), world.action()).problem.empty());
    world.open(0);
    CHECK(!read_base(api, world.ecs(), world.action()).problem.empty());
    world.open(11);

    // Broken pointers end in a message, never in a crash.
    CHECK(!read_base(api, world.ecs(), nullptr).problem.empty());
    CHECK(!read_base(api, reinterpret_cast<void*>(0x10), world.action()).problem.empty());
    for (size_t offset = 0; offset < 0x1B8; offset += 8) {
        void* saved;
        const auto bad = reinterpret_cast<void*>(0xDEAD0000DEADull);
        std::memcpy(&saved, world.action() + offset, 8);
        std::memcpy(world.action() + offset, &bad, 8);
        read_base(api, world.ecs(), world.action());
        std::memcpy(world.action() + offset, &saved, 8);
    }
    // Names are refused if the server state is not laid out as expected.
    auto* const known = world.server_state() + 0x2B0;
    known[0] ^= 0xFF;
    CHECK(!read_base(api, world.ecs(), world.action()).problem.empty());
    known[0] ^= 0xFF;
    CHECK(read_base(api, world.ecs(), world.action()).problem.empty());
    // An unnamed chest is not a problem, a name without text is.
    CHECK(base.chests[0].name_problem.empty() && base.chests[2].name_problem.empty());
    const auto prior_id = base.chests[0].name_id;
    world.forget_names();
    base = read_base(api, world.ecs(), world.action());
    CHECK(base.chests[0].name_id == prior_id && prior_id.value_or(0) != 0);
    CHECK(base.chests[0].name.empty() && !base.chests[0].name_problem.empty() && base.chests[2].name_problem.empty());
    world.move_player_out();
    CHECK(!read_base(api, world.ecs(), world.action()).problem.empty());

    // The call now goes to the replacement, sortInventory itself is untouched.
    const std::vector<uint8_t> before(reinterpret_cast<uint8_t*>(api.sort_inventory),
                                      reinterpret_cast<uint8_t*>(api.sort_inventory) + 64);
    auto* const spare = spare_code(sort_routine, 0);
    CHECK(redirect_call(api.sort_inventory_call, spare, reinterpret_cast<const void*>(&test_scan)));
    int32_t offset;
    std::memcpy(&offset, api.sort_inventory_call + 1, sizeof offset);
    CHECK(api.sort_inventory_call[0] == 0xE8 && api.sort_inventory_call + 5 + offset == spare);
    void* target;
    std::memcpy(&target, spare + 6, sizeof target);
    CHECK(spare[0] == 0xFF && spare[1] == 0x25 && target == reinterpret_cast<const void*>(&test_scan));
    CHECK(std::memcmp(before.data(), reinterpret_cast<const void*>(api.sort_inventory), before.size()) == 0);
}

void test_subgroups(const Rules& rules, const std::string& csv) {
    const auto automated = read_chest_options("[chests]\nrename_chests=1\n");
    const auto names = ukrainian_names(rules, csv);
    const auto kind = [&](const char* name, uint8_t category) {
        return rules.group_name(rules.subgroup(name, category, rules.place(name, category).group));
    };
    CHECK(kind("Weapon_T4_1H_Mace_01", kWeapons) == "Maces");
    CHECK(kind("Weapon_T5_1H_SwordEpic_01", kWeapons) == "Swords");
    CHECK(kind("Weapon_T5_2H_GreatSword_01", kWeapons) == "Great swords");
    CHECK(kind("Weapon_T5_2H_GreatAxeEpic_01", kWeapons) == "Great axes");
    CHECK(kind("Prop_Component_T2_Sawblades", kMaterials) == "Station parts");
    CHECK(kind("Prop_Component_Athanor", 6) == "Station parts");
    CHECK(kind("Prop_Production_T2_Table_Saw", 6) == "Production stations");
    CHECK(kind("Prop_NPC_Loom", 6) == "Production stations");
    CHECK(kind("Craftingstation_Farmer_Kitchen", 6) == "Crafting stations");
    CHECK(kind("Base_Door_Secret_Ancient", 6) == "Secret doors");
    CHECK(kind("T1_Seedling_Greenhillzone_Tree_01", 6) == "Tree seedlings");
    CHECK(kind("Material_T5_SlurpBroth", kMaterials) == "Ectoplasm");
    CHECK(kind("Material_T2_Piglet_Feeding_CozyWinter_DLC", 13) == "Animal food");
    CHECK(kind("Food_T1_Bunny_Bait", 13) == "Animal bait");
    CHECK(kind("Material_T6_01COMMON_FishingBait_improved", 8) == "Fishing bait");
    CHECK(kind("Animal_Pet_Feeder_Cat", 6) == "Feeders");
    CHECK(kind("Animal_Farm_Feeder_Yak", 6) == "Feeders");
    CHECK(kind("Animal_Pet_Housing_Sleeping_Bed_Dog", 6) == "Animal beds");
    CHECK(kind("Animal_Farm_Housing_Sleeping_Bed", 6) == "Animal beds");
    CHECK(kind("Animal_Pet_Cat_01_Black", 6) == "Animals");
    CHECK(kind("Consumable_Toy_Grenade_Snowball_T5", kWeapons) == "(unmatched)");
    CHECK(kind("Consumable_Toy_Fireworks_01_Red_Mortar_T4", 6) == "Fireworks");
    CHECK(kind("Prop_Decoration_T2_StoneTotem_01A", 6) == "Statues");
    CHECK(kind("Prop_Decoration_T0_Cabinet_Roughwood", 6) == "Shelves");
    CHECK(kind("Prop_Decoration_Comfort5_T2_Throne", 6) == "Chairs");
    CHECK(kind("Prop_Decoration_Comfort5_T3_Throne_HollowHalls", 6) == "Chairs");
    CHECK(kind("Prop_Decoration_Comfort_T6_IlluminationWall_Throneroom", 6) == "Lighting");
    CHECK(kind("Prop_Decoration_T6_Throneroom_Banner_01", 6) == "Banners");
    CHECK(kind("Consumable_Potion_Antidote_Poison_T2", kConsumables) == "Antidotes");
    CHECK(kind("Ammo_T3_Spell_Acid_Cone_lvl17", 8) == "Poison spells");
    CHECK(kind("Ammo_T1_Spell_Root_lvl5", 8) == "Poison spells");
    CHECK(kind("Prop_Decoration_Comfort_T2_Illumination_Floor_HollowHalls_Standing_Torch", 6) == "Lighting");
    CHECK(kind("Prop_Decoration_Comfort_T1_Floor_Fur", 6) == "Rugs and cushions");
    CHECK(kind("Ammo_T6_Spell_MagicShield_lvl38", 8) == "Support spells");
    CHECK(kind("Ammo_T6_Spell_Ice_Totem_lvl38", 8) == "Ice spells");
    CHECK(kind("Material_T1_Twigs", kMaterials) == "Twigs");
    CHECK(kind("Material_T1_Charcoal", kMaterials) == "Coal");
    CHECK(kind("Material_T1_Wood_Logs_Dead", kMaterials) == "Logs");
    CHECK(kind("Material_T3_Ore_Tin", kMaterials) == "Tin ore");
    CHECK(kind("Material_T1_Fog_Oil", kMaterials) == "(unmatched)");
    CHECK(rules.group_name(rules.place("T2_Seedling_Deepforest_Tree_Maple_03", 6).group) == "Seedlings");

    uint32_t next_id = 0;
    const auto weapons = [&](const char* name, uint32_t count) {
        std::vector<ChestStack> stacks;
        const auto group = rules.place(name, kWeapons).group;
        for (uint32_t i = 0; i < count; ++i) {
            ++next_id;
            stacks.push_back({next_id, next_id, 1, 1, group, name, rules.subgroup(name, kWeapons, group), rules.category(group)});
        }
        return stacks;
    };
    const auto base = [&](uint32_t maces, uint32_t swords) {
        std::vector<Chest> chests;
        auto all = weapons("Weapon_T4_1H_Mace_01", maces);
        const auto more = weapons("Weapon_T1_1H_Sword_01", swords);
        all.insert(all.end(), more.begin(), more.end());
        for (uint32_t c = 0; c < 3; ++c) chests.push_back({c + 1, "", {}, {}, true, 24, {}});
        for (size_t i = 0; i < all.size(); ++i) chests[i % 3].stacks.push_back(all[i]);
        return chests;
    };
    const auto suggested = [](const std::vector<Chest>& chests) {
        std::multiset<std::string> result;
        for (const auto& c : chests)
            if (!c.suggested_name.empty()) result.insert(c.suggested_name);
        return result;
    };
    // Few maces: everything is one chest of weapons.
    auto chests = base(10, 10);
    assign_groups(chests, rules, names, automated);
    CHECK(suggested(chests) == std::multiset<std::string>{"Зброя"});
    // Enough maces for a whole chest: they get their own, the rest are weapons.
    chests = base(30, 10);
    assign_groups(chests, rules, names, automated);
    CHECK((suggested(chests) == std::multiset<std::string>{"Булави", "Зброя"}));
    const auto plan = plan_distribution(chests);
    CHECK(plan.no_space.empty());
    size_t in_own_chest = 0;
    for (const auto& c : chests) {
        if (c.suggested_name != "Булави") continue;
        for (const auto& s : c.stacks) in_own_chest += s.item_name.find("Mace") != std::string::npos;
        for (const auto& m : plan.moves) in_own_chest += chests[m.to].id == c.id;
    }
    CHECK(in_own_chest == 24);
    // Weapons for three chests are divided by kinds, and everything finds room.
    std::vector<Chest> arsenal;
    for (uint32_t c = 0; c < 4; ++c) arsenal.push_back({c + 1, "", {}, {}, true, 24, {}});
    size_t dealt = 0;
    for (const auto& [name, count] : std::initializer_list<std::pair<const char*, uint32_t>>{
             {"Weapon_T1_1H_Sword_01", 9}, {"Weapon_T1_2H_Daggers_01", 7}, {"Weapon_T1_1H_Axe_01", 8}, {"Weapon_T1_1H_Mace_01", 6},
             {"Weapon_T1_2H_Bow_01", 10}, {"Weapon_T1_2H_Staff_01", 9}, {"Weapon_T1_1H_Wand_01", 11}, {"Weapon_T1_Lore_01", 2}}) {
        for (const auto& s : weapons(name, count)) arsenal[dealt++ % 4].stacks.push_back(s);
    }
    assign_groups(arsenal, rules, names, automated);
    const auto divided = plan_distribution(arsenal);
    CHECK(divided.no_space.empty());
    std::map<uint32_t, std::set<size_t>> places;
    std::vector<size_t> used(4);
    for (size_t c = 0; c < 4; ++c) used[c] = arsenal[c].stacks.size();
    for (const auto& m : divided.moves) --used[m.from], ++used[m.to];
    CHECK(std::count_if(used.begin(), used.end(), [](size_t n) { return n > 0; }) == 3);
    for (size_t c = 0; c < 4; ++c) {
        CHECK(used[c] <= 24);
        if (arsenal[c].spare) continue;
        CHECK((arsenal[c].suggested_name == "Зброя") == (arsenal[c].groups.size() > 1) && !arsenal[c].groups.empty());
        for (const auto g : arsenal[c].groups) places[g].insert(c);
        std::printf("divided: %s\n", arsenal[c].suggested_name.c_str());
    }
    CHECK(places.size() == 8);

    CHECK(rules.group_name(rules.category(rules.place("Prop_Component_Athanor", 6).group)) == "Construction");
    CHECK(rules.group_name(rules.category(rules.place("ColorPalette_T1_ColorPalette_01", 16).group)) == "Resources");

    // Classify by use, including the Farmer's buildable pet equipment.
    {
        std::vector<Chest> boxes{{1, "", {}, {}, true, 24, {}}, {2, "", {}, {}, true, 24, {}}};
        const auto care = rules.place("Animal_Pet_Feeder_Cat", 6).group;
        CHECK(rules.group_name(rules.category(care)) == "Animal care");
        CHECK(rules.category(care) != rules.category(rules.place("Food_T3_dish_meat_ChickenSoup", 7).group));
        uint32_t item = 0;
        struct Sample { const char* name; uint8_t type; };
        for (const auto& [name, type] : std::vector<Sample>{
                 {"Animal_Pet_Feeder_Cat", 6}, {"Animal_Pet_Housing_Sleeping_Bed_Cat", 6},
                 {"Food_T1_Goat_Bait", 13}, {"Material_T1_Goat_Feeding", 13},
                 {"Material_T1_Fire_Fly_FishingBait", 9}, {"Food_T3_dish_meat_ChickenSoup", 7}}) {
            const auto g = rules.place(name, type).group;
            ++item;
            boxes[0].stacks.push_back({item, item, 1, 1, g, name, rules.subgroup(name, type, g), rules.category(g)});
        }
        const auto care_plan = plan_base(boxes, rules, names);
        CHECK(care_plan.no_space.empty() && care_plan.moves.size() == 1);
        CHECK(boxes[0].suggested_name == names.display_name(care));
        if (!care_plan.moves.empty()) CHECK(care_plan.moves.front().stack.item_id == item);
    }

    // An item that fills a whole chest gets it, the rest stays with the group.
    const auto husbandry = rules.place("Food_T1_Goat_Bait", 13).group;
    const auto food = [&](uint32_t id, const char* name, const char* title) {
        return ChestStack{id, 0, 50, 50, husbandry, name, rules.subgroup(name, 13, husbandry), rules.category(husbandry), UINT32_MAX, title};
    };
    for (const size_t count : {23, 27}) {
        std::vector<Chest> farm;
        for (uint32_t c = 0; c < 3; ++c) farm.push_back({c + 1, "", {}, {}, true, 24, {}});
        for (size_t i = 0; i < count; ++i) farm[i % 3].stacks.push_back(food(1, "Food_T1_Goat_Bait", "Goat bait"));
        farm[0].stacks.push_back(food(2, "Food_T2_Dog_Bait", "Dog bait"));
        const auto farm_plan = plan_base(farm, rules, names, automated);
        CHECK(farm_plan.no_space.empty());
        const auto own = std::count_if(farm.begin(), farm.end(), [](const Chest& c) { return c.suggested_name == "Goat bait"; });
        CHECK(own == (count >= 24 ? 1 : 0));
        std::vector<size_t> baits(3), others(3);
        for (size_t c = 0; c < 3; ++c) for (const auto& s : farm[c].stacks) ++(s.item_id == 1 ? baits : others)[c];
        for (const auto& m : farm_plan.moves) {
            auto& moved = m.stack.item_id == 1 ? baits : others;
            --moved[m.from], ++moved[m.to];
        }
        for (size_t c = 0; c < 3; ++c) CHECK(farm[c].only_item == 0 || (baits[c] == 24 && others[c] == 0));
    }

    // Two chests are enough, the third one is emptied.
    size_t spare = 0, left_in_spare = 0;
    for (size_t i = 0; i < chests.size(); ++i) {
        if (!chests[i].spare) continue;
        ++spare;
        left_in_spare = chests[i].stacks.size();
        for (const auto& m : plan.moves) left_in_spare -= m.from == i;
    }
    CHECK(spare == 1 && left_in_spare == 0);
}

void test_categories(const Rules& rules, const std::string& ini, const std::string& csv) {
    const auto balance = Balance::parse(ini, rules);
    const auto names = ChestNames::build(csv, rules, "en-US", [](uint32_t) { return ""; });
    uint32_t next_id = 0;
    const auto add = [&](Chest& chest, const char* group_name, uint32_t count) {
        const auto g = names.groups_in(group_name).at(0);
        for (uint32_t i = 0; i < count; ++i) {
            ++next_id;
            chest.stacks.push_back({next_id, next_id, 1, 1, rules.parent(g), group_name, g < rules.size() ? kNoGroup : g, rules.category(g)});
        }
    };
    const auto empty = [](uint32_t id) { return Chest{id, "", {}, {}, true, 24, {}}; };
    // Revisit saved subgroup placements without disturbing protected labels,
    // splitting a kind, or requiring the player to sort a second time.
    const auto check_neighbors = [&](const Balance& settings, const char* first, const char* middle,
                                     const char* last, uint32_t free, bool locked, bool move) {
        std::vector<Chest> base{empty(1), empty(2)};
        add(base[0], first, 13);
        add(base[0], middle, 5);
        add(base[1], last, 24 - free);
        base[0].groups = names.groups_in(std::string(first) + ", " + middle);
        base[1].groups = names.groups_in(last);
        if (locked) base[0].name = "Private";
        Layout previous;
        previous.remember(base);
        const auto plan = plan_base(base, rules, names, {}, settings, previous);
        CHECK(plan.no_space.empty() && plan.moves.size() == (move ? 5u : 0u));
        for (const auto& m : plan.moves) {
            CHECK(m.from == 0 && m.to == 1 && m.stack.item_name == middle);
            std::erase_if(base[0].stacks, [&](const auto& s) { return s.item_id == m.stack.item_id; });
            base[1].stacks.push_back(m.stack);
        }
        previous.remember(base);
        CHECK(plan_base(base, rules, names, {}, settings, previous).moves.empty());
    };
    check_neighbors(balance, "Swords", "Wands", "Staves", 5, false, true);
    check_neighbors(balance, "Swords", "Wands", "Staves", 4, false, false);
    check_neighbors(balance, "Swords", "Wands", "Staves", 7, true, false);
    check_neighbors(balance, "Bows", "Wands", "Staves", 7, false, true);
    check_neighbors(balance, "Swords", "Bows", "Staves", 7, false, true);
    check_neighbors(balance, "Tables", "Doors", "Windows", 7, false, true);
    const auto wood = Balance::parse("[subgroup_families]\nRaw=Twigs, Logs, Hardwood\nProcessed=Planks, Coal\n", rules);
    check_neighbors(wood, "Twigs", "Planks", "Coal", 7, false, true);
    check_neighbors(balance, "Twigs", "Planks", "Coal", 7, false, false);
    check_neighbors({}, "Swords", "Wands", "Staves", 7, false, false);
    const auto custom_families = Balance::parse("[subgroup_families]\nA=Swords, Wands\nB=Staves\n", rules);
    check_neighbors(custom_families, "Swords", "Wands", "Staves", 7, false, false);
    // Exercise both directions with the real planner and the last saved
    // layout. 500 units in one slot must count as one stack.
    CHECK(balance.split_percent == 25 && balance.merge_percent == 10 && balance.merge_stacks == 1);
    for (uint32_t slots : {8u, 16u, 24u, 32u, 40u}) {
        const auto up = (slots + 3) / 4;
        const auto down = std::max(1u, slots / 10);
        CHECK(!balance.can_split(up - 1, slots) && balance.can_split(up, slots));
        CHECK(balance.should_merge(down, slots) && !balance.should_merge(down + 1, slots));
        for (const bool separate : {false, true}) {
            for (const auto count : {1u, down, down + 1, up - 1, up, up + 1}) {
                std::vector<Chest> base{empty(1), empty(2)};
                for (auto& c : base) c.slots = slots;
                add(base[0], "Metal", slots / 2);
                add(base[separate], "Ore", count);
                auto& bulk = base[separate].stacks.back();
                bulk.instance_id = 0;
                bulk.amount = bulk.max_amount = 500;
                base[0].groups = names.groups_in(separate ? "Metal" : "Metal, Ore");
                if (separate) base[1].groups = names.groups_in("Ore");
                Layout previous;
                previous.remember(base);
                const bool change = separate ? count <= down : count >= up;
                const auto plan = plan_base(base, rules, names, {}, balance, previous);
                CHECK(plan.no_space.empty() && plan.moves.size() == (change ? count : 0));
                for (const auto& move : plan.moves) {
                    CHECK(move.from == static_cast<size_t>(separate) && move.to != move.from);
                    auto& src = base[move.from].stacks;
                    CHECK(std::erase_if(src, [&](const auto& s) { return s.item_id == move.stack.item_id; }) == 1);
                    base[move.to].stacks.push_back(move.stack);
                }
                previous.remember(base);
                CHECK(plan_base(base, rules, names, {}, balance, previous).moves.empty());
            }
        }
    }
    {
        const auto custom = Balance::parse("[balance]\nsplit_percent=50\nmerge_percent=25\nmerge_stacks=0\n", rules);
        CHECK(!custom.can_split(11, 24) && custom.can_split(12, 24));
        CHECK(custom.should_merge(6, 24) && !custom.should_merge(7, 24));
        const auto invalid = Balance::parse("[balance]\nsplit_percent=200\nmerge_percent=101\nmerge_stacks=-1\n", rules);
        CHECK(invalid.split_percent == 100 && invalid.merge_percent == 99 && invalid.merge_stacks == 0);
        std::vector<Chest> base{empty(1), empty(2), empty(3)};
        add(base[0], "Ore", 1);
        add(base[1], "Metal", 8);
        const auto plan = plan_base(base, rules, names, {}, balance);
        CHECK(plan.moves.size() == 1 && plan.moves.front().from == 0 && plan.moves.front().to == 1);
    }
    // A saved mixed layout must converge to the configured category pairs.
    // Stack quantity does not affect the size ranking of unmerged slots.
    {
        std::vector<Chest> boxes{empty(1), empty(2), empty(3)};
        for (auto& c : boxes) c.slots = 8;
        add(boxes[0], "Wood", 5);
        add(boxes[0], "Cloth", 2);
        add(boxes[1], "Building", 3);
        add(boxes[1], "Weapons", 3);
        add(boxes[2], "Arrows", 1);
        add(boxes[2], "Potions", 1);
        add(boxes[2], "Animal husbandry", 1);
        auto& bulk = boxes[2].stacks[1];
        bulk.instance_id = 0;
        bulk.amount = bulk.max_amount = 500;
        const auto apply = [&](std::vector<Chest>& base, Layout& prior, const Balance& settings) {
            const auto plan = plan_base(base, rules, names, {}, settings, prior);
            CHECK(plan.no_space.empty());
            for (const auto& m : plan.moves) {
                auto& src = base[m.from].stacks;
                CHECK(std::erase_if(src, [&](const auto& s) { return s.item_id == m.stack.item_id; }) == 1);
                base[m.to].stacks.push_back(m.stack);
            }
            for (const auto& c : base) CHECK(c.stacks.size() <= c.slots);
            prior.remember(base);
            return plan.moves.size();
        };
        const auto location = [&](const auto& base, const char* group) {
            const auto g = names.groups_in(group).at(0);
            for (size_t i = 0; i < base.size(); ++i)
                for (const auto& s : base[i].stacks)
                    if (s.group == g) return i;
            return SIZE_MAX;
        };
        Layout prior;
        for (auto& c : boxes)
            for (const auto& s : c.stacks) c.groups.push_back(s.group);
        prior.remember(boxes);
        CHECK(apply(boxes, prior, balance) > 0);
        CHECK(location(boxes, "Wood") == location(boxes, "Building"));
        CHECK(location(boxes, "Cloth") == location(boxes, "Weapons"));
        CHECK(location(boxes, "Arrows") == location(boxes, "Weapons"));
        CHECK(location(boxes, "Potions") == location(boxes, "Animal husbandry"));
        CHECK(apply(boxes, prior, balance) == 0);

        auto expanded = boxes;
        auto saved = prior;
        expanded[location(boxes, "Wood")].slots = 12;
        CHECK(apply(expanded, saved, balance) == 2);
        CHECK(location(expanded, "Wood") == location(expanded, "Cloth"));
        CHECK(apply(expanded, saved, balance) == 0);

        boxes.push_back(empty(4));
        boxes.back().slots = 8;
        CHECK(apply(boxes, prior, balance) > 0);
        CHECK(location(boxes, "Wood") == location(boxes, "Cloth"));
        CHECK(location(boxes, "Wood") != location(boxes, "Building"));
        CHECK(apply(boxes, prior, balance) == 0);
        // When pairs still outnumber chests, keep the smaller pair
        // together in one mixed chest until a larger base is available.
        auto small = std::vector<Chest>{empty(5), empty(6)};
        small[0].slots = 8;
        small[1].slots = 9;
        add(small[0], "Wood", 6);
        add(small[1], "Weapons", 4);
        add(small[1], "Arrows", 1);
        add(small[1], "Animal husbandry", 1);
        add(small[1], "Potions", 2);
        Layout small_prior;
        apply(small, small_prior, balance);
        CHECK(location(small, "Wood") == 1);
        CHECK(location(small, "Weapons") == location(small, "Arrows"));
        CHECK(location(small, "Animal husbandry") == location(small, "Potions"));
        CHECK(apply(small, small_prior, balance) == 0);
        small.push_back(empty(7));
        small.back().slots = 8;
        CHECK(apply(small, small_prior, balance) == 3);
        CHECK(location(small, "Weapons") != location(small, "Potions"));
        CHECK(apply(small, small_prior, balance) == 0);

        const auto custom = Balance::parse("[category_pairs]\nResources = Supplies\nEquipment = Construction\n", rules);
        CHECK(apply(boxes, prior, custom) > 0);
        CHECK(location(boxes, "Wood") == location(boxes, "Potions"));
        CHECK(location(boxes, "Weapons") == location(boxes, "Building"));
    }
    // While a potion chest is protected, a shared food chest takes its role.
    // Returning it should move one stack back, not drain eleven into food.
    {
        std::vector<Chest> boxes{empty(1), empty(2)};
        boxes[0].name = "ecs auto";
        boxes[1].groups = {names.groups_in("Cooked food").at(0), names.groups_in("Potions").at(0)};
        add(boxes[0], "Potions", 11);
        add(boxes[1], "Cooked food", 5);
        add(boxes[1], "Potions", 1);
        Layout previous;
        previous.remember(boxes);
        const auto restored = plan_base(boxes, rules, names, {}, balance, previous);
        CHECK(restored.no_space.empty() && restored.moves.size() == 1);
        if (!restored.moves.empty())
            CHECK(restored.moves[0].from == 1 && restored.moves[0].to == 0);
        CHECK(boxes[0].assigned && !boxes[0].spare && boxes[0].suggested_name == "Potions");
    }
    // All named chests are receive-only, even if their label matches a group.
    {
        std::vector<Chest> boxes{empty(1), empty(2), empty(3), empty(4)};
        boxes[0].name = "Weekend";
        boxes[2].name = "Ore";
        boxes[3].name = "Reserved";
        add(boxes[0], "Wood", 1);
        add(boxes[0], "Ore", 1);
        add(boxes[2], "Cloth", 1);
        auto& logs = boxes[0].stacks[0];
        logs.instance_id = 0;
        logs.max_amount = 10;
        boxes[1].stacks.push_back(logs);
        boxes[1].stacks[0].slot = 7;
        add(boxes[1], "Wood", 1);  // another type of wood
        add(boxes[1], "Ore", 1);
        // "Ore" contains only cloth. It must refuse ore and accept matching cloth.
        boxes[1].stacks.push_back(boxes[2].stacks.front());
        boxes[1].stacks.back().instance_id = ++next_id;
        boxes[0].slots = 2;  // full, but logs can merge
        const auto original = boxes;
        Layout prior;
        prior.remember(boxes);
        const auto plan = plan_base(boxes, rules, names, {}, balance, prior);
        CHECK(plan.moves.size() == 2);
        if (plan.moves.size() == 2) {
            CHECK(plan.moves[0].to == 0 && plan.moves[0].stack.slot == 7);
            CHECK(plan.moves[1].to == 2 && plan.moves[1].stack.item_id == boxes[2].stacks[0].item_id);
        }
        for (const auto& m : plan.moves) CHECK(m.from == 1);
        const auto log = report(boxes, plan, names, false, true);
        CHECK(log.find("receive only") != std::string::npos);
        CHECK(log.find("To chest 1 → Weekend") != std::string::npos);
        for (const auto& rename : names_to_give(boxes, {})) CHECK(rename.number == 1);
        auto closed = original;
        closed[0].stacks[0].amount = 10;
        closed[2].accepts_deposits = false;
        CHECK(plan_base(closed, rules, names).moves.empty());
        auto manual = original;
        ChestOptions mode;
        mode.assign = false;
        CHECK(plan_base(manual, rules, names, mode).moves.size() == 2);
        manual[1].name = "Also reserved";
        CHECK(plan_base(manual, rules, names).moves.empty());
    }
    {
        std::vector<Chest> boxes{empty(1), empty(2), empty(3), empty(4)};
        boxes[1].name = "My gear";
        add(boxes[1], "Ore", 1);
        for (const auto i : {0, 2, 3}) {
            add(boxes[i], "Cloth", 3);
            add(boxes[i], "Metal", 4);
            add(boxes[i], "Potions", 3);
        }
        const auto plan = plan_base(boxes, rules, names);
        CHECK(!plan.moves.empty());
        for (const auto& m : plan.moves) {
            CHECK(m.from != 1 && m.to != 1 && m.to < boxes.size());
            const auto& source = boxes.at(m.from).stacks;
            CHECK(std::any_of(source.begin(), source.end(), [&](const auto& a) { return a.item_id == m.stack.item_id; }));
        }
    }
    // One slot feeds two protected chests, then the automatic layout sees only the rest.
    {
        const auto ore = names.groups_in("Ore").at(0);
        const auto stack = [&](uint32_t amount) {
            ChestStack item{501, 0, amount, 100, ore, "Ore"};
            item.slot = 0;
            return item;
        };
        std::vector<Chest> boxes{empty(1), empty(2), empty(3), empty(4)};
        boxes[0].name = "Ore";
        boxes[0].slots = 1;
        boxes[0].stacks = {stack(90)};
        boxes[1].stacks = {stack(50)};
        boxes[2].name = "Ore";
        boxes[2].slots = 1;
        boxes[2].stacks = {stack(85)};
        // Give the destination a clear majority of the remaining stacks.
        boxes[3].stacks = {stack(60), stack(100)};
        boxes[3].stacks[1].slot = 1;
        Layout prior;
        prior.remember(boxes);
        prior.roles[4].groups = {ore};
        auto split = boxes;
        auto plan = plan_base(split, rules, names, {}, balance, prior);
        CHECK(plan.moves.size() == 3);
        if (plan.moves.size() == 3) {
            CHECK(plan.moves[0].from == 1 && plan.moves[0].to == 0 && plan.moves[0].stack.amount == 10);
            CHECK(plan.moves[1].from == 1 && plan.moves[1].to == 2 && plan.moves[1].stack.amount == 15);
            CHECK(plan.moves[2].from == 1 && plan.moves[2].to == 3 && plan.moves[2].stack.amount == 25);
        }
        boxes[2].stacks = {stack(100)};
        auto manual = read_chest_options("[chests]\nassign=0\n");
        auto partial = boxes;
        plan = plan_base(partial, rules, names, manual);
        CHECK(plan.moves.size() == 1 && plan.moves[0].stack.amount == 10 && plan.moves[0].source_amount == 50);
        boxes[0].name = "Weekend";
        plan = plan_base(boxes, rules, names, manual);
        CHECK(plan.moves.size() == 1 && plan.moves[0].stack.amount == 10);
    }
    const auto automated = read_chest_options("[chests]\nrename_chests=1\n");
    // Two resource chests need distinct labels until one of them splits.
    // The untouched chest must regain its short label in that same sort.
    {
        std::vector<Chest> boxes{empty(1), empty(2)};
        add(boxes[0], "Ore", 7);
        add(boxes[0], "Cloth", 2);
        add(boxes[1], "Wood", 10);
        add(boxes[1], "Metal", 6);
        boxes[0].groups = names.groups_in("Ore, Cloth");
        boxes[1].groups = names.groups_in("Wood, Metal");
        Layout prior;
        prior.remember(boxes);
        CHECK(plan_base(boxes, rules, names, {}, balance, prior).moves.empty());
        for (auto& c : boxes) {
            CHECK(c.suggested_name.find(", ") != std::string::npos);
            c.name = c.suggested_name;
            c.auto_named = true;
        }
        boxes.push_back(empty(3));
        prior.remember(boxes);
        const auto split = plan_base(boxes, rules, names, {}, balance, prior);
        CHECK(split.moves.size() == 6 && split.no_space.empty());
        CHECK(boxes[1].suggested_name == "Wood" && boxes[2].suggested_name == "Metal");
        CHECK(boxes[0].suggested_name == "Resources");
        CHECK(names_to_give(boxes, {}).size() == 3);
        prior.remember(boxes);
        boxes[2].stacks.assign(boxes[1].stacks.begin() + 10, boxes[1].stacks.end());
        boxes[1].stacks.resize(10);
        for (auto& c : boxes) {
            c.name = c.suggested_name;
            c.auto_named = true;
        }
        CHECK(plan_base(boxes, rules, names, {}, balance, prior).moves.empty());
        CHECK(names_to_give(boxes, {}).empty());
    }
    // A singleton and its large partner are both poor splits compared
    // with freeing space in a full chest and keeping a close pair together.
    {
        std::vector<Chest> boxes{empty(1), empty(2), empty(3)};
        add(boxes[0], "Ore", 1);
        add(boxes[0], "Metal", 17);
        add(boxes[1], "Shields", 6);
        add(boxes[1], "Armor", 10);
        add(boxes[1], "Tools", 8);
        boxes[0].groups = names.groups_in("Ore, Metal");
        boxes[1].groups = names.groups_in("Shields, Armor, Tools");
        Layout prior;
        prior.remember(boxes);
        const auto split = plan_base(boxes, rules, names, {}, balance, prior);
        CHECK(split.moves.size() == 8 && split.no_space.empty());
        CHECK(boxes[2].suggested_name == "Tools");
        for (const auto& m : split.moves)
            CHECK(m.from == 1 && m.to == 2 && m.stack.group == names.groups_in("Tools").front());
        prior.remember(boxes);
        boxes[2].stacks.assign(boxes[1].stacks.begin() + 16, boxes[1].stacks.end());
        boxes[1].stacks.resize(16);
        CHECK(plan_base(boxes, rules, names, {}, balance, prior).moves.empty());
    }
    // An automatic singleton can vacate a chest, but only for a useful
    // split and only if related items can receive it without being moved.
    {
        std::vector<Chest> boxes{empty(1), empty(2), empty(3)};
        add(boxes[0], "Ore", 1);
        add(boxes[1], "Metal", 4);
        add(boxes[2], "Shields", 6);
        add(boxes[2], "Armor", 10);
        add(boxes[2], "Tools", 8);
        boxes[0].name = "Ore";
        boxes[0].auto_named = true;
        boxes[0].groups = names.groups_in("Ore");
        boxes[1].groups = names.groups_in("Metal");
        boxes[2].groups = names.groups_in("Shields, Armor, Tools");
        Layout prior;
        prior.remember(boxes);
        auto full = boxes;
        full[1].slots = 4;
        CHECK(plan_base(full, rules, names, {}, balance, prior).moves.empty());
        for (const auto i : {0, 1}) {
            auto manual = boxes;
            manual[i].name = "Personal";
            manual[i].auto_named = false;
            CHECK(plan_base(manual, rules, names, {}, balance, prior).moves.empty());
        }
        auto unrelated = boxes;
        unrelated[1].stacks.clear();
        add(unrelated[1], "Potions", 4);
        unrelated[1].groups = names.groups_in("Potions");
        Layout other;
        other.remember(unrelated);
        CHECK(plan_base(unrelated, rules, names, {}, balance, other).moves.empty());
        auto tiny = boxes;
        tiny[2].stacks.resize(7);
        const auto folded = plan_base(tiny, rules, names, {}, balance, prior);
        CHECK(folded.moves.size() == 1 && folded.moves.front().from == 0 && folded.moves.front().to == 1);
        const auto split = plan_base(boxes, rules, names, {}, balance, prior);
        CHECK(split.moves.size() == 9 && split.no_space.empty());
        CHECK(!split.moves.empty() && split.moves.front().from == 0 && split.moves.front().to == 1);
        CHECK(boxes[0].suggested_name == "Tools");
        prior.remember(boxes);
        boxes[1].stacks.push_back(boxes[0].stacks.front());
        boxes[0].stacks.assign(boxes[2].stacks.begin() + 16, boxes[2].stacks.end());
        boxes[2].stacks.resize(16);
        CHECK(plan_base(boxes, rules, names, {}, balance, prior).moves.empty());
    }
    // The same chest can receive a singleton before giving up a group.
    // Count that incoming stack when comparing the two possible splits.
    {
        std::vector<Chest> boxes{empty(1), empty(2)};
        add(boxes[0], "Throwables", 1);
        boxes[0].auto_named = true;
        boxes[0].name = "Throwables";
        boxes[0].groups = names.groups_in("Throwables");
        add(boxes[1], "Arrows", 5);
        add(boxes[1], "Spells", 8);
        boxes[1].groups = names.groups_in("Arrows, Spells");
        Layout prior;
        prior.remember(boxes);
        const auto split = plan_base(boxes, rules, names, {}, balance, prior);
        CHECK(split.moves.size() == 9 && split.no_space.empty());
        CHECK(boxes[0].suggested_name == "Spells");
        CHECK(!split.moves.empty() && split.moves.front().from == 0 && split.moves.front().to == 1);
    }
    // An established layout with one spare: split the cheaper half of a
    // mixed chest, preserve a closer pair and leave player chests alone.
    {
        std::vector<Chest> boxes{empty(1), empty(2), empty(3), empty(4), empty(5)};
        add(boxes[0], "Potions", 12);
        add(boxes[0], "Cooked food", 6);
        add(boxes[1], "Ore", 10);
        add(boxes[1], "Metal", 3);
        boxes[0].groups = names.groups_in("Potions, Cooked food");
        boxes[1].groups = names.groups_in("Ore, Metal");
        boxes[3].name = "Personal";
        boxes[4].accepts_deposits = false;
        Layout previous;
        previous.remember(boxes);
        auto original = boxes;
        const auto split = plan_base(boxes, rules, names, {}, balance, previous);
        CHECK(split.no_space.empty() && split.moves.size() == 6);
        for (const auto& m : split.moves)
            CHECK(m.from == 0 && m.to == 2 && m.stack.group == names.groups_in("Cooked food").at(0));
        CHECK(boxes[0].suggested_name == "Potions" && boxes[2].suggested_name == "Cooked food");
        CHECK(boxes[1].groups == original[1].groups && !boxes[3].assigned && !boxes[4].assigned);
        previous.remember(boxes);
        boxes[2].stacks.assign(boxes[0].stacks.begin() + 12, boxes[0].stacks.end());
        boxes[0].stacks.resize(12);
        std::swap(boxes[0], boxes[2]);
        CHECK(plan_base(boxes, rules, names, {}, balance, previous).moves.empty());

        // Two spares, one small. Move a whole group into each, never a fraction.
        original[2].slots = 3;
        original.push_back(empty(6));
        auto small = original;
        small.back().slots = 2;
        small[2].slots = 2;
        previous.remember(small);
        CHECK(plan_base(small, rules, names, {}, balance, previous).moves.empty());
        previous.remember(original);
        const auto two = plan_base(original, rules, names, {}, balance, previous);
        CHECK(two.moves.size() == 9 && two.no_space.empty());
        for (const auto& m : two.moves)
            CHECK((m.from == 1 && m.to == 2) || (m.from == 0 && m.to == 5));
    }
    // A protected empty chest and a chest with deposits disabled must
    // never be chosen, even when both have enough room for a whole group.
    {
        std::vector<Chest> boxes{empty(1), empty(2), empty(3)};
        boxes[0].groups = names.groups_in("Potions, Cooked food");
        add(boxes[0], "Potions", 12);
        add(boxes[0], "Cooked food", 5);
        boxes[1].name = "Personal";
        boxes[2].accepts_deposits = false;
        Layout previous;
        previous.remember(boxes);
        CHECK(plan_base(boxes, rules, names, {}, balance, previous).moves.empty());
        CHECK(!boxes[1].assigned && !boxes[2].assigned);
    }
    // A deposit in a different chest must not reshuffle two established pairs.
    {
        auto ore = names.groups_in("Ore").at(0);
        std::vector<Chest> stocked = {empty(1), empty(2)};
        add(stocked[0], "Ore", 10);
        add(stocked[0], "Wood", 4);
        add(stocked[1], "Metal", 9);
        add(stocked[1], "Crafting materials", 3);
        for (auto& chest : stocked)
            for (const auto& s : chest.stacks)
                if (std::find(chest.groups.begin(), chest.groups.end(), s.group) == chest.groups.end())
                    chest.groups.push_back(s.group);
        Layout previous;
        previous.remember(stocked);
        add(stocked[1], "Ore", 1);
        std::swap(stocked[0], stocked[1]);
        stocked[0].name = "Ore";
        auto cold = stocked;
        auto off = balance;
        off.stability = 0;
        const auto reset = plan_base(cold, rules, names, automated, off, previous);
        CHECK(reset.moves.size() > 1);
        auto replaced = stocked;
        replaced[1].id = 99;
        CHECK(plan_base(replaced, rules, names, automated, balance, previous).moves.size() == reset.moves.size());
        const auto deposit = plan_base(stocked, rules, names, automated, balance, previous);
        CHECK(deposit.no_space.empty() && deposit.moves.size() == 1);
        if (deposit.moves.size() == 1) {
            CHECK(deposit.moves.front().stack.group == ore);
            CHECK(deposit.moves.front().from == 0 && deposit.moves.front().to == 1);
        }
    }
    // Withdrawal leaves enough room to bring overflow home, even though
    // the saved layout still accepts the group in both chests.
    for (const auto* label : {"Jewelry", "Ore"}) {
        std::vector<Chest> boxes{empty(1), empty(2)};
        add(boxes[0], label, 13);
        add(boxes[1], "Weapons", 11);
        add(boxes[1], "Weapon gems", 4);
        add(boxes[1], label, 4);
        boxes[0].groups = names.groups_in(label);
        boxes[1].groups = names.groups_in("Weapons, Weapon gems");
        const auto group = boxes[0].groups.front();
        boxes[1].groups.push_back(group);
        Layout prior;
        prior.remember(boxes);
        auto tight = boxes;
        add(tight[0], label, 9);
        const auto partial = plan_base(tight, rules, names, {}, balance, prior);
        CHECK(partial.moves.size() == 2 && partial.no_space.empty());
        for (const auto& m : partial.moves)
            CHECK(m.from == 1 && m.to == 0 && m.stack.group == group);
        CHECK(std::find(tight[1].groups.begin(), tight[1].groups.end(), group) != tight[1].groups.end());
        Layout filled;
        filled.remember(tight);
        tight[0].stacks.insert(tight[0].stacks.end(), tight[1].stacks.begin() + 15, tight[1].stacks.begin() + 17);
        tight[1].stacks.erase(tight[1].stacks.begin() + 15, tight[1].stacks.begin() + 17);
        const auto again = plan_base(tight, rules, names, {}, balance, filled);
        CHECK(again.moves.empty() && again.no_space.empty());

        const auto back = plan_base(boxes, rules, names, {}, balance, prior);
        CHECK(back.moves.size() == 4 && back.no_space.empty());
        for (const auto& m : back.moves)
            CHECK(m.from == 1 && m.to == 0 && m.stack.group == group);
        CHECK(std::find(boxes[1].groups.begin(), boxes[1].groups.end(), group) == boxes[1].groups.end());
        CHECK(boxes[1].suggested_name.find(label) == std::string::npos);
        prior.remember(boxes);
        boxes[0].stacks.insert(boxes[0].stacks.end(), boxes[1].stacks.begin() + 15, boxes[1].stacks.end());
        boxes[1].stacks.resize(15);
        CHECK(plan_base(boxes, rules, names, {}, balance, prior).moves.empty());
    }
    // When jewelry fills its chest, only armor needs to go. Prefer the
    // equipment chest over a mixed chest that also contains tools.
    {
        std::vector<Chest> full = {empty(1), empty(2), empty(3), empty(4)};
        const auto stock = [&](size_t i, const char* label, uint32_t count) {
            add(full[i], label, count);
            full[i].groups.push_back(names.groups_in(label).at(0));
        };
        stock(0, "Jewelry", 20);
        stock(0, "Armor", 4);
        stock(1, "Bows", 18);
        stock(1, "Weapon gems", 1);
        stock(2, "Staves", 19);
        stock(2, "Shields", 1);
        stock(2, "Runes", 2);
        stock(3, "Tools", 5);
        stock(3, "Wood", 10);
        Layout previous;
        previous.remember(full);
        add(full[1], "Jewelry", 1);
        const auto result = plan_base(full, rules, names, automated, balance, previous);
        CHECK(result.no_space.empty());
        CHECK(result.moves.size() == 5);
        for (const auto& m : result.moves)
            CHECK((m.from == 0 && m.to == 1) || (m.from == 1 && m.to == 0));
    }
    // Neither resident group fits in the remaining slots. Overflow must
    // use the related chest and leave the old stacks untouched.
    {
        std::vector<Chest> tight = {empty(1), empty(2), empty(3)};
        add(tight[0], "Jewelry", 20);
        add(tight[0], "Armor", 4);
        add(tight[1], "Shields", 23);
        add(tight[2], "Wood", 14);
        tight[0].groups = names.groups_in("Jewelry, Armor");
        tight[1].groups = names.groups_in("Shields");
        tight[2].groups = names.groups_in("Wood");
        Layout previous;
        previous.remember(tight);
        add(tight[2], "Jewelry", 1);
        const auto overflow = plan_base(tight, rules, names, automated, balance, previous);
        CHECK(overflow.no_space.empty() && overflow.moves.size() == 1);
        if (overflow.moves.size() == 1) CHECK(overflow.moves.front().from == 2 && overflow.moves.front().to == 1);
    }
    // All four groups fit, but the two largest should share a chest.
    std::vector<Chest> pairs = {empty(1), empty(2)};
    add(pairs[0], "Ore", 10);
    add(pairs[0], "Wood", 4);
    add(pairs[1], "Metal", 9);
    add(pairs[1], "Crafting materials", 3);
    const auto paired = plan_base(pairs, rules, names, automated, balance);
    CHECK(paired.no_space.empty());
    const std::set<std::string> labels{pairs[0].suggested_name, pairs[1].suggested_name};
    CHECK((labels == std::set<std::string>{"Ore, Metal", "Wood, Crafting materials"}));
    for (const auto& chest : pairs) CHECK(names.groups_in(chest.suggested_name).size() == 2);

    auto separate = pairs;
    for (auto& chest : separate) {
        chest.groups.clear();
        chest.assigned = false;
        chest.suggested_name.clear();
        chest.slots = 14;
    }
    const auto constrained = plan_base(separate, rules, names, automated, balance);
    CHECK(constrained.no_space.empty());
    CHECK(separate[0].suggested_name != "Ore, Metal" && separate[1].suggested_name != "Ore, Metal");
    CHECK(balance.pair_categories.contains(rules.category(names.groups_in("Ore").at(0))));
    CHECK(Balance::parse("[balance]\npair_categories = Missing\n", rules).pair_categories.empty());

    // One chest: a common category gives the name, otherwise there is none.
    std::vector<Chest> one = {empty(1)};
    add(one[0], "Cloth", 5);
    add(one[0], "Leather", 3);
    assign_groups(one, rules, names, automated);
    CHECK(one[0].suggested_name == "Resources");
    CHECK(names.groups_in("Resources") == std::vector<uint32_t>{rules.category(names.groups_in("Cloth")[0])});
    one = {empty(1)};
    add(one[0], "Cloth", 5);
    add(one[0], "Potions", 3);
    assign_groups(one, rules, names, automated);
    CHECK(one[0].assigned && one[0].suggested_name.empty() && one[0].groups.size() == 2);
    one = {empty(1)};
    add(one[0], "Potions", 3);
    assign_groups(one, rules, names, automated);
    CHECK(one[0].suggested_name == "Potions");

    // Three chests, three categories: each gets its own chest.
    std::vector<Chest> base = {empty(1), empty(2), empty(3)};
    for (auto& chest : base) {
        for (const char* group : {"Cloth", "Leather", "Potions", "Raw food", "Arrows", "Spells"}) add(chest, group, 2);
    }
    assign_groups(base, rules, names, automated);
    std::multiset<std::string> suggested;
    for (const auto& chest : base) suggested.insert(chest.suggested_name);
    CHECK((suggested == std::multiset<std::string>{"Ammunition", "Resources", "Supplies"}));
    CHECK(plan_distribution(base).no_space.empty());

    // One gem joins the chest that is shared anyway, the swords keep their name.
    base = {empty(1), empty(2)};
    add(base[0], "Swords", 20);
    add(base[0], "Weapon gems", 1);
    add(base[1], "Jewelry", 8);
    add(base[1], "Armor", 4);
    assign_groups(base, rules, names, automated);
    CHECK(base[0].suggested_name == "Swords" || base[0].suggested_name == "Weapons");
    CHECK(base[1].suggested_name == "Equipment");

    // The mod chooses a name for "Ore" as for any other chest.
    base = {empty(1)};
    base[0].name = "Ore";
    base[0].groups = names.groups_in("Ore");
    add(base[0], "Ore", 3);
    auto alone = base;
    ChestOptions overwrite;
    overwrite.rename_chests = true;
    assign_groups(alone, rules, names, overwrite);
    CHECK(alone[0].assigned && alone[0].suggested_name == "Ore");
    add(base[0], "Cloth", 3);
    assign_groups(base, rules, names, overwrite);
    CHECK(base[0].suggested_name == "Resources");

    // With renaming enabled even a matching player label has no influence.
    std::vector<Chest> plain = {empty(1), empty(2), empty(3)};
    add(plain[0], "Cloth", 9);
    add(plain[0], "Ore", 2);
    add(plain[1], "Potions", 7);
    add(plain[1], "Weapons", 3);
    add(plain[2], "Armor", 12);
    add(plain[2], "Wood", 4);
    auto with_names = plain;
    const char* const given[] = {"Wood", "empty box", "Potions"};
    for (size_t i = 0; i < 3; ++i) {
        with_names[i].name = given[i];
        with_names[i].groups = names.groups_in(given[i]);
    }
    // Return one player chest to automatic sorting without entering a blank label.
    auto released = plain;
    released[0].name = "ecs auto";
    const auto returned = plan_base(released, rules, names);
    const auto updates = names_to_give(released, {});
    CHECK(std::any_of(updates.begin(), updates.end(), [](const auto& r) {
        return r.number == 0 && r.to != "ecs auto";
    }));
    for (const auto* label : {"ECS AUTO", "ecs auto", "Ecs Auto", "ecS AuTo"}) {
        auto command = plain[0];
        command.name = label;
        CHECK(!command.protected_name({}));
    }
    for (const auto* label : {"AUTO", "ECS AUTO 2", "ecsauto", "My ECS AUTO", "ecs  auto", "ecs aut"}) {
        auto player = plain[0];
        player.name = label;
        CHECK(player.protected_name({}));
    }
    auto without_labels = plain;
    const auto keep_blank = plan_base(without_labels, rules, names);
    CHECK(returned.moves.size() == keep_blank.moves.size());
    for (size_t i = 0; i < released.size(); ++i) {
        CHECK(released[i].groups == without_labels[i].groups);
        CHECK(released[i].suggested_name == without_labels[i].suggested_name);
    }
    const auto a = plan_base(plain, rules, names, automated);
    const auto b = plan_base(with_names, rules, names, automated);
    CHECK(keep_blank.moves.size() == a.moves.size() && !names_to_give(without_labels, {}).empty());
    for (size_t i = 0; i < plain.size(); ++i) CHECK(plain[i].groups == without_labels[i].groups);
    CHECK(a.moves.size() == b.moves.size() && !a.moves.empty());
    for (size_t i = 0; i < 3; ++i) CHECK(plain[i].groups == with_names[i].groups && plain[i].suggested_name == with_names[i].suggested_name);

    CHECK(!names_to_give(with_names, overwrite).empty());
    for (size_t i = 0; i < a.moves.size() && i < b.moves.size(); ++i) {
        CHECK(a.moves[i].from == b.moves[i].from && a.moves[i].to == b.moves[i].to);
        CHECK(a.moves[i].stack.item_id == b.moves[i].stack.item_id);
    }

    // With protection enabled, confirmed mod labels must behave like empty labels.
    auto ours = with_names;
    for (auto& c : ours) {
        c.auto_named = true;
        c.assigned = c.spare = false;
        c.groups = names.groups_in(c.name);
        c.suggested_name.clear();
    }
    const auto managed = plan_base(ours, rules, names);
    CHECK(managed.moves.size() == a.moves.size());
    CHECK(!names_to_give(ours, {}).empty());
    for (size_t i = 0; i < ours.size(); ++i)
        CHECK(ours[i].groups == plain[i].groups && ours[i].suggested_name == plain[i].suggested_name);

    // The same chest with the switches off.
    base[0].suggested_name.clear();
    base[0].assigned = false;
    base[0].groups = names.groups_in("Ore");
    base.push_back(empty(2));
    base.push_back(empty(3));
    base[1].name = "My box";
    add(base[1], "Cloth", 2);
    auto kept = base;
    CHECK(plan_base(kept, rules, names).moves.empty());
    CHECK(!kept[0].assigned && !kept[1].assigned);
    CHECK(names_to_give(kept, {}).empty());

    // A protected "Ore" has room, but not for other resources: these must get
    // the second chest instead of being mixed with equipment.
    base = {empty(1), empty(2), empty(3), empty(4)};
    base[0].name = "Ore";
    base[0].groups = names.groups_in("Ore");
    add(base[0], "Ore", 2);
    for (const auto& [group, count] : std::initializer_list<std::pair<const char*, uint32_t>>{
             {"Cloth", 9}, {"Leather", 7}, {"Metal", 6}, {"Plants", 5}, {"Trophies", 3}, {"Jewelry", 12}, {"Tools", 8}, {"Armor", 1}}) {
        for (uint32_t i = 0; i < count; ++i) add(base[1 + i % 3], group, 1);
    }
    const auto protected_plan = plan_base(base, rules, names);
    CHECK(!base[0].assigned && protected_plan.no_space.empty());
    for (const auto& m : protected_plan.moves) CHECK(m.from != 0 && m.to != 0);

    // Weapons need two chests, so staves have their own. Tools lie among the
    // staves, but there is more room next to the rings and they go there.
    base = {empty(1), empty(2), empty(3)};
    add(base[0], "Swords", 22);
    add(base[1], "Staves", 17);
    add(base[1], "Tools", 5);
    add(base[1], "Armor", 1);
    add(base[2], "Jewelry", 13);
    assign_groups(base, rules, names, automated, balance);
    CHECK(base[0].suggested_name == "Swords");
    CHECK(base[1].suggested_name == "Staves");
    CHECK(base[2].suggested_name == "Equipment");
    CHECK(plan_distribution(base).no_space.empty());

    // Kinds of one group do not make a chest crowded: tools go to the swords and
    // axes, not to the rings, although there is more room.
    base = {empty(1), empty(2), empty(3)};
    for (const char* kind : {"Swords", "Daggers", "Axes", "Maces", "Hammers"}) add(base[0], kind, 4);
    add(base[1], "Staves", 22);
    add(base[2], "Jewelry", 13);
    add(base[2], "Tools", 3);
    assign_groups(base, rules, names, automated, balance);
    const auto with_tools = plan_distribution(base);
    CHECK(with_tools.moves.size() == 3 && with_tools.no_space.empty());
    for (const auto& m : with_tools.moves) CHECK(m.from == 2 && m.to == 0);

    // Even a recognized category on an empty chest must not attract items.
    base = {empty(1), empty(2)};
    base[0].name = "Resources";
    base[0].groups = names.groups_in(base[0].name);
    add(base[1], "Cloth", 2);
    add(base[1], "Potions", 6);
    CHECK(plan_base(base, rules, names).moves.empty());
    for (const auto& rename : names_to_give(base, {})) CHECK(rename.number != 0);

    // A ring finds no room among the armor. A sword that lies there as well as
    // in the chest for weapons gives it its slot.
    base = {empty(1), empty(2), empty(3)};
    add(base[0], "Weapons", 20);
    add(base[1], "Armor", 23);
    add(base[1], "Weapons", 1);
    add(base[2], "Jewelry", 1);
    base[0].groups = names.groups_in("Weapons");
    base[1].groups = names.groups_in("Equipment");
    for (const char* name : {"Armor", "Jewelry", "Weapons"}) base[1].groups.push_back(names.groups_in(name)[0]);
    base[2].groups = names.groups_in("Ore");
    const auto room = plan_distribution(base);
    CHECK(room.no_space.empty() && room.moves.size() == 2);
}

void test_layout_store(const Rules& rules) {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / ("sorter-layout-" + std::to_string(GetCurrentProcessId()) +
                                                  "-" + std::to_string(GetTickCount64()));
    if (!fs::create_directory(dir)) {
        CHECK(false);
        return;
    }
    std::vector<RawChest> raw(3);
    for (uint32_t i = 0; i < raw.size(); ++i) {
        raw[i].id = i + 1;
        raw[i].position = ChestPosition{-9000000000LL, 42, i};
        raw[i].accepts_deposits = i < 2;
        raw[i].cells.resize(24);
    }
    // A restart, different inventory ID, new settings and another chest
    // must not invalidate a label. A player edit must revoke it permanently.
    {
        auto sample = raw;
        auto& box = sample[0];
        box.name = "Мідна руда";
        auto folder = dir / "names";
        LayoutStore store;
        store.configure(folder, "rename_chests=1");
        CHECK(!store.automatic_name(box));
        CHECK(store.record_name(*box.position, box.cells.size(), box.name));
        LayoutStore restart;
        restart.configure(folder, "rename_chests=0");
        box.id = 999;
        CHECK(restart.automatic_name(box));
        sample[1].name = box.name;
        CHECK(!restart.automatic_name(sample[1]));
        CHECK(LayoutStore::unique_position(sample, 0) == box.position);
        sample[1].position = box.position;
        CHECK(!LayoutStore::unique_position(sample, 0));
        sample[1].position.reset();
        CHECK(!LayoutStore::unique_position(sample, 1));
        CHECK(!restart.automatic_name(sample[1]));
        box.name_problem = "unreadable";
        CHECK(!restart.automatic_name(box));
        box.name_problem.clear();
        CHECK(restart.automatic_name(box));
        const auto saved = box.name;
        box.name = "Запас";
        CHECK(!restart.automatic_name(box));
        box.name = saved;
        CHECK(!restart.automatic_name(box));
        CHECK(store.record_name(*box.position, box.cells.size(), saved));
        box.name.clear();
        CHECK(!restart.automatic_name(box));
        CHECK(!store.automatic_name(box));  // revoked, not a mod-issued clear
        box.name = saved;
        CHECK(!restart.automatic_name(box));
        CHECK(store.record_name(*box.position, box.cells.size(), saved));
        box.cells.resize(32);
        CHECK(restart.automatic_name(box));
        CHECK(store.automatic_name(box));
        box.cells.resize(24);
        CHECK(!restart.automatic_name(box));  // new capacity was persisted
        CHECK(store.record_name(*box.position, box.cells.size(), saved));
        box.cells.resize(32);
        box.name = "Mine";
        CHECK(!restart.automatic_name(box));
        box.name = saved;
        CHECK(!restart.automatic_name(box));
        CHECK(store.record_name(*box.position, box.cells.size(), saved));
        box.cells.resize(16);
        CHECK(!restart.automatic_name(box));
        box.cells.resize(24);
        CHECK(!restart.automatic_name(box));
        CHECK(store.record_name(*box.position, box.cells.size(), saved));
        // Replay the observed sequence: the sorter labels a chest, clears
        // the label for mixed groups, then assigns another after a restart.
        CHECK(restart.automatic_name(box));
        CHECK(store.record_name(*box.position, box.cells.size(), ""));
        box.name.clear();
        box.name_id = 0;
        LayoutStore reloaded;
        reloaded.configure(folder, "stability=0");
        CHECK(reloaded.automatic_name(box));
        CHECK(reloaded.automatic_name(box));
        CHECK(reloaded.record_name(*box.position, box.cells.size(), "Трофеї"));
        box.name = "Трофеї";
        box.name_id = 1632125781010566474ULL;
        CHECK(restart.automatic_name(box));
        CHECK(reloaded.record_name(*box.position, box.cells.size(), ""));
        box.name = "Запас";
        CHECK(!restart.automatic_name(box));
        box.name.clear();
        CHECK(!restart.automatic_name(box));
        box.name = saved;
        CHECK(!restart.automatic_name(box));
        for (const auto& entry : fs::directory_iterator(folder)) {
            CHECK(entry.path().extension() == ".name");
            std::ofstream(entry.path(), std::ios::trunc) << "truncated";
            CHECK(!restart.automatic_name(box));
            fs::remove(entry.path());
        }
        fs::remove(folder);
    }
    Layout roles;
    roles.roles[1] = {24, 0, {0, 1}};
    roles.roles[2] = {24, 123, {2}};
    {
        LayoutStore first;
        first.configure(dir, "settings");
        CHECK(first.restore(raw, rules).roles.empty());
        CHECK(first.save(raw, roles));
        roles.roles[2].item = 456;
        CHECK(first.save(raw, roles));
    }
    LayoutStore next;
    next.configure(dir, "settings");
    std::swap(raw[0], raw[1]);
    raw[0].id = 1;
    raw[1].id = 2;
    raw[1].name = "New name";
    const auto restored = next.restore(raw, rules);
    CHECK(restored.roles.size() == 2);
    if (restored.roles.size() == 2) {
        CHECK(restored.roles.at(1).item == 456);
        CHECK(restored.roles.at(2).groups == roles.roles.at(1).groups);
    }
    // An import only matches unique item sets, regardless of order or quantities.
    LayoutStore seed;
    seed.configure(dir / "legacy", "settings");
    CHECK(!seed.export_seed(raw, roles));
    raw[0].cells[0].stack.item_id = 100;
    raw[1].cells[3].stack.item_id = 200;
    {
        auto expanded = raw;
        expanded[2].accepts_deposits = true;
        const auto previous = next.restore(expanded, rules);
        CHECK(previous.roles.size() == 3);
        if (previous.roles.size() == 3) {
            CHECK(previous.roles.at(1).item == 456);
            CHECK(previous.roles.at(3).groups.empty() && previous.roles.at(3).slots == 24);
        }
        auto larger = expanded;
        larger[0].cells.resize(32);
        auto combined = restored;
        combined.roles.at(1).slots = 32;
        combined.roles[3] = {24, 0, {}};
        CHECK(next.restore(larger, rules).roles == combined.roles);
        expanded[2].cells[0].stack.item_id = 300;
        CHECK(next.restore(expanded, rules).roles.empty());
    }
    CHECK(seed.export_seed(raw, roles));
    raw[1].cells[3].stack.amount = 12;
    std::swap(raw[1].cells[3], raw[1].cells[5]);
    CHECK(seed.restore(raw, rules).roles.size() == 2);
    raw[1].cells[5].stack.item_id = 201;
    CHECK(seed.restore(raw, rules).roles.empty());
    fs::remove(dir / "legacy" / "import.layout");
    fs::remove(dir / "legacy");
    auto other = raw;
    other[0].position = other[1].position;
    CHECK(!next.save(other, roles) && next.restore(other, rules).roles.empty());
    other[0].position.reset();
    CHECK(!next.save(other, roles));
    other[0].position = ChestPosition{0, 0, 0};
    CHECK(next.restore(other, rules).roles.empty());
    CHECK(next.save(other, roles));
    CHECK(next.restore(other, rules).roles.at(2).item == 456);
    CHECK(next.restore(raw, rules).roles.at(1).item == 456);
    other[0].cells.resize(32);
    other[0].id = 42;
    auto upgraded = next.restore(other, rules);
    auto expected = roles;
    expected.roles.erase(1);
    expected.roles[42] = {32, 0, {0, 1}};
    CHECK(upgraded.roles == expected.roles);
    other[1].cells.resize(40);
    expected.roles[2].slots = 40;
    CHECK(next.restore(other, rules).roles == expected.roles);
    LayoutStore changed;
    changed.configure(dir, "different");
    CHECK(changed.restore(other, rules).roles.empty());
    other[1].cells.resize(16);
    CHECK(next.restore(other, rules).roles.empty());  // growth plus shrink
    other[1].cells.resize(24);
    other[1].position = other[0].position;
    CHECK(next.restore(other, rules).roles.empty());  // duplicate position, different sizes
    other[1].position = raw[1].position;
    upgraded.roles.at(42).groups = {3};
    CHECK(next.save(other, upgraded));
    CHECK(next.restore(other, rules).roles == upgraded.roles);  // exact match wins
    // A damaged predecessor cannot authorize a larger layout.
    LayoutStore damaged;
    const auto broken = dir / "broken";
    damaged.configure(broken, "settings");
    CHECK(damaged.save(other, upgraded));
    for (const auto& file : fs::directory_iterator(broken))
        std::ofstream(file.path(), std::ios::app) << "bad checksum";
    auto larger = other;
    larger[0].cells.resize(40);
    CHECK(damaged.restore(larger, rules).roles.empty());
    for (const auto& file : fs::directory_iterator(broken)) fs::remove(file.path());
    fs::remove(broken);
    auto moved = other;
    moved[1].position = ChestPosition{123, 456, 789};
    CHECK(next.restore(moved, rules).roles.empty());
    other = raw;
    other[1].cells.resize(8);
    CHECK(next.restore(other, rules).roles.empty());
    next.configure(dir, "changed settings");
    CHECK(next.restore(raw, rules).roles.empty());
    next.configure(dir, "settings");
    roles.roles[1].groups = {kNoGroup};
    CHECK(next.save(raw, roles));
    CHECK(next.restore(raw, rules).roles.empty());
    for (const auto& entry : fs::directory_iterator(dir)) {
        CHECK(entry.path().extension() == ".layout");
        std::ofstream(entry.path(), std::ios::trunc) << "chest-layout-v1\ntruncated";
        CHECK(next.restore(raw, rules).roles.empty());
        fs::remove(entry.path());
    }
    fs::remove(dir);
}

void test_balance(const Rules& rules, const std::string& ini, const std::string& csv) {
    const auto names = ChestNames::build(csv, rules, "en-US", [](uint32_t) { return ""; });
    const auto group = [&](const char* name) { return names.groups_in(name).at(0); };
    const auto shipped = Balance::parse(ini, rules);
    CHECK(shipped.stability == 50 && Balance::parse("[balance]\nstability=0\n", rules).stability == 0);
    CHECK(shipped.affinity(group("Tools"), group("Weapons"), rules) == 100);
    CHECK(shipped.affinity(group("Staves"), group("Tools"), rules) == 20);  // both ways, and for kinds
    CHECK(shipped.affinity(group("Cloth"), group("Wood"), rules) == shipped.same_category);
    CHECK(shipped.affinity(group("Cloth"), group("Potions"), rules) == shipped.other_category);
    // Every pair in the shipped file is understood.
    for_each_entry(ini, "[affinity]", [&](std::string_view key, std::string_view value) {
        for_each_part(value, ",", [&](std::string_view part) {
            const auto space = part.rfind(' ');
            const auto a = names.groups_in(key), b = names.groups_in(part.substr(0, space));
            CHECK(a.size() == 1 && b.size() == 1);
            if (a.size() == 1 && b.size() == 1) CHECK(std::to_string(shipped.affinity(a[0], b[0], rules)) == part.substr(space + 1));
        });
    });
    const auto odd = Balance::parse("[balance]\nsame_category = x\nshared_chest = 7 ; note\nalready_there=99999\n[affinity]\nTools = Nothing 5, Armor, Weapons -10\n", rules);
    CHECK(odd.same_category == 50 && odd.shared_chest == 7 && odd.already_there == 1000);
    CHECK(odd.affinity(group("Tools"), group("Armor"), rules) == 50 && odd.affinity(group("Tools"), group("Weapons"), rules) == -10);

    // The file decides who joins whom.
    const auto place_of_plants = [&](const char* text) {
        std::vector<Chest> base;
        uint32_t id = 0;
        for (const auto& [name, count] : std::initializer_list<std::pair<const char*, uint32_t>>{{"Cloth", 12}, {"Potions", 12}, {"Plants", 4}}) {
            if (base.size() < 2) base.push_back({static_cast<uint32_t>(base.size() + 1), "", {}, {}, true, 24, {}});
            const auto g = group(name);
            for (uint32_t i = 0; i < count; ++i) base[i % base.size()].stacks.push_back({++id, id, 1, 1, g, name, kNoGroup, rules.category(g)});
        }
        assign_groups(base, rules, names, {}, Balance::parse(text, rules));
        for (const auto& chest : base) {
            const auto& g = chest.groups;
            if (std::find(g.begin(), g.end(), group("Plants")) != g.end()) return std::find(g.begin(), g.end(), group("Potions")) != g.end() ? "Potions" : "Cloth";
        }
        return "";
    };
    CHECK(std::string(place_of_plants("")) == "Cloth");
    CHECK(std::string(place_of_plants("[affinity]\nPlants = Potions 90\n")) == "Potions");
}

int g_hook_calls = 0;
const InstanceQualities* test_qualities = nullptr;
void counting_hook(ItemStack* begin, ItemStack* end, bool) {
    ++g_hook_calls;
    if (test_qualities) {
        static const auto rules = Rules::parse("[groups]\nWeapons = @Weapons\n");
        sort_by_rules(begin, end, rules, *test_qualities);
    } else sort_like_game(begin, end);
}

// Maps the executable without running it. The untouched routine must agree
// with sort_like_game, which proves the reverse-engineered layout and order.
// What the wrapper around the game's discard saw before it took the steps back.
struct {
    TransferApi api;
    GameApi game;
    FakeWorld* world;
    BaseSnapshot moved;
} g_rehearsal;

std::map<uint32_t, uint32_t> count_items(const std::vector<RawChest>& chests, uint32_t id = 0) {
    std::map<uint32_t, uint32_t> count;
    for (const auto& chest : chests)
        for (const auto& cell : chest.cells)
            if (cell.stack.item_id && (id == 0 || id == chest.id)) count[cell.stack.item_id] += cell.stack.amount;
    return count;
}

// The real transaction of the game moves stacks in the world of the test and
// takes them back.
void test_real_transfer(uint8_t* module) {
    auto& r = g_rehearsal;
    CHECK(find_game_api(module, r.game).empty());
    const auto missing = find_transfer_api(module, r.api);
    if (!missing.empty()) std::printf("not found: %s\n", missing.c_str());
    CHECK(missing.empty());
    if (!missing.empty()) return;

    constexpr uint32_t kOre = 501, kWood = 502, kMace = 503;
    constexpr size_t kFlags = 0x5DC;
    Items items;
    const auto ore = items.add(kOre, "Ore", kMaterials), wood = items.add(kWood, "Wood", kMaterials),
               mace = items.add(kMace, "Mace", kWeapons);
    const_cast<uint8_t*>(ore.info)[0x14] = 100;
    const_cast<uint8_t*>(wood.info)[0x14] = 50;
    const_cast<uint8_t*>(mace.info)[0x14] = 1;
    const_cast<uint8_t*>(mace.info)[kFlags] = 2;  // has its own state
    {
        FakeWorld loot;
        loot.add_item(kMace, mace.info);
        loot.add_instance(900);
        loot.add_instance(901);
        loot.add_chest(11, "", {{kMace, 1, 900}, {kMace, 1, 901}});
        loot.open(11);
        auto base = read_base(r.game, loot.ecs(), loot.action());
        CHECK(base.problem.empty() && base.chests.size() == 1);
        CHECK(read_item_qualities(r.game, loot.ecs(), loot.action(), base.chests).empty());
        for (uint32_t i = 0; i < 2; ++i) {
            auto* state = const_cast<uint8_t*>(loot.instance_component(900 + i, 0x168));
            const uint32_t fields[] = {1100, i, kMace};
            std::memcpy(state, fields, sizeof fields);
            state[16] = static_cast<uint8_t>(3 + i);
            state[17] = 5;
        }
        auto* state = const_cast<uint8_t*>(loot.instance_component(900, 0x168));
        auto* range = const_cast<uint8_t*>(mace.info) + item_info::kLevelRange;
        state[17] = 0;
        const auto unlevelled = read_item_qualities(r.game, loot.ecs(), loot.action(), base.chests);
        CHECK(unlevelled.contains(900) && unlevelled.at(900).level == 0 && unlevelled.at(900).rarity == 3);
        state[17] = 5;
        range[4] = 5;
        for (const auto offset : {4, 8, 16, 17}) {
            const auto saved = state[offset];
            state[offset] = offset == 17 ? 0 : 255;
            CHECK(read_item_qualities(r.game, loot.ecs(), loot.action(), base.chests).size() == 1);
            state[offset] = saved;
        }
        auto values = read_item_qualities(r.game, loot.ecs(), loot.action(), base.chests);
        CHECK(values.size() == 2);
        const auto rules = Rules::parse("[groups]\nWeapons = @Weapons\n");
        test_qualities = &values;
        CHECK(tidy_chests(r.game, loot.ecs(), loot.action(), base.chests, rules, values).empty());
        CHECK(base.chests[0].cells[0].stack.instance_id == 901);
        CHECK(base.chests[0].cells[1].stack.instance_id == 900);
        CHECK(report_rarity(base.chests, values).find("1:5/4 2:5/3") != std::string::npos);
        const int calls = g_hook_calls;
        CHECK(tidy_chests(r.game, loot.ecs(), loot.action(), base.chests, rules, values).empty());
        CHECK(g_hook_calls == calls);
        CHECK(finish_order(r.game, loot.ecs(), loot.action(), base.chests, rules, values).retried.empty());
        CHECK(g_hook_calls == calls);
        // Simulate the game leaving two instances in the wrong order.
        std::swap(values.at(900).rarity, values.at(901).rarity);
        auto skipped = r.game;
        skipped.sort_inventory = [](void*, void*) {};
        const auto failed = finish_order(skipped, loot.ecs(), loot.action(), base.chests, rules, values);
        CHECK(failed.retried == std::vector<uint32_t>{11} && failed.unresolved == failed.retried);
        const auto fixed = finish_order(r.game, loot.ecs(), loot.action(), base.chests, rules, values);
        CHECK(fixed.problem.empty() && fixed.retried == failed.retried && fixed.unresolved.empty());
        CHECK(base.chests[0].cells[0].stack.instance_id == 900);
        CHECK(base.chests[0].cells[1].stack.instance_id == 901);
        CHECK(g_hook_calls == calls + 1);
        test_qualities = nullptr;
    }
    FakeWorld world;
    r.world = &world;
    for (const auto& item : {ore, wood, mace}) world.add_item(item.item_id, item.info);
    world.add_instance(900);
    world.add_instance(901);
    // 11 keeps ore, 12 wood, 13 maces. 11 and 12 are full.
    world.add_chest(11, "A", {{kOre, 30, 0}, {kWood, 50, 0}, {kWood, 30, 0}, {kMace, 1, 900}, {kOre, 100, 0}, {kOre, 100, 0}, {kOre, 100, 0}, {kOre, 100, 0}});
    world.add_chest(12, "B", {{kWood, 40, 0}, {kOre, 70, 0}, {kWood, 50, 0}, {kWood, 50, 0}, {kWood, 50, 0}, {kWood, 50, 0}, {kWood, 50, 0}, {kMace, 1, 901}});
    world.add_chest(13, "C", {});
    world.open(11);
    const auto before = read_base(r.game, world.ecs(), world.action());
    CHECK(before.problem.empty() && before.chests.size() == 3);

    std::vector<Chest> chests;
    for (uint32_t c = 0; c < 3; ++c) {
        Chest chest{before.chests[c].id, "", {c}, {}, true, 8, {}};
        for (uint32_t slot = 0; slot < 8; ++slot) {
            const auto& s = before.chests[c].cells[slot].stack;
            if (s.item_id == 0) continue;
            ChestStack stack{s.item_id, s.instance_id, s.amount, max_stack(s.info), s.item_id - kOre, "x"};
            stack.slot = slot;
            chest.stacks.push_back(stack);
        }
        chests.push_back(chest);
    }
    const auto plan = plan_distribution(chests);
    CHECK(plan.moves.size() == 5 && plan.no_space.empty());
    const auto steps = make_steps(before.chests, plan);
    CHECK(steps.problem.empty() && steps.takes.size() == 5 && steps.puts.size() >= 6);

    auto watched = r.api;
    watched.discard = [](void* transaction) {
        g_rehearsal.moved = read_base(g_rehearsal.game, g_rehearsal.world->ecs(), g_rehearsal.world->action());
        g_rehearsal.api.discard(transaction);
    };
    const auto now = [&] { return read_base(r.game, world.ecs(), world.action()).chests; };
    auto result = transfer(watched, world.ecs(), world.action(), steps, Finish::kTakeBack);
    if (!result.problem.empty()) std::printf("rehearsal: %s\n", result.problem.c_str());
    CHECK(result.problem.empty() && !result.must_stop);
    // In between everything really was where the plan wants it.
    CHECK((count_items(r.moved.chests, 11) == std::map<uint32_t, uint32_t>{{kOre, 500}}));
    CHECK((count_items(r.moved.chests, 12) == std::map<uint32_t, uint32_t>{{kWood, 370}}));
    CHECK((count_items(r.moved.chests, 13) == std::map<uint32_t, uint32_t>{{kMace, 2}}));
    CHECK(count_items(r.moved.chests) == count_items(before.chests));
    CHECK(!find_difference(before.chests, r.moved.chests).empty());
    // And now it is back, slot by slot.
    CHECK(find_difference(before.chests, now()).empty());

    // A whole-slot take feeds a nearly full player chest. Restore the
    // remainder to the source, or route it to another chest in the same batch.
    {
        auto wood_part = chests[0].stacks[1];
        CHECK(wood_part.item_id == kWood && wood_part.amount == 50);
        wood_part.amount = 10;
        Plan split;
        split.moves.push_back({0, 1, wood_part, 50});
        auto partial = make_steps(before.chests, split);
        CHECK(partial.problem.empty() && partial.takes.size() == 1 && partial.puts.size() == 2);
        const auto expected = after_steps(before.chests, partial);
        CHECK(expected[0].cells[1].stack.amount == 40 && expected[1].cells[0].stack.amount == 50);
        CHECK(transfer(watched, world.ecs(), world.action(), partial, Finish::kTakeBack).problem.empty());
        CHECK(find_difference(expected, r.moved.chests).empty() && find_difference(before.chests, now()).empty());
        wood_part.amount = 40;
        split.moves.push_back({0, 2, wood_part});
        const auto second_batch = make_steps(expected, Plan{{split.moves.back()}, {}});
        CHECK(second_batch.problem.empty() && second_batch.takes.size() == 1);
        partial = make_steps(before.chests, split);
        CHECK(partial.problem.empty() && partial.takes.size() == 1 && partial.puts.size() == 2);
        CHECK(transfer(watched, world.ecs(), world.action(), partial, Finish::kTakeBack).problem.empty());
        CHECK(find_difference(after_steps(before.chests, partial), r.moved.chests).empty());
        CHECK(find_difference(after_steps(expected, second_batch), r.moved.chests).empty());
        CHECK(count_items(before.chests) == count_items(r.moved.chests));
        CHECK(find_difference(before.chests, now()).empty());
        split.moves[0].source_amount = 49;
        CHECK(!make_steps(before.chests, split).problem.empty());
    }
    // A step that cannot work: all steps before it are taken back.
    auto broken = steps;
    broken.puts.back() = broken.puts.front();
    broken.puts.back().item_id = kOre;
    broken.puts.back().info = ore.info;
    broken.puts.back().instance_id = 0;  // ore into the slot of a mace
    result = transfer(r.api, world.ecs(), world.action(), broken, Finish::kTakeBack);
    CHECK(!result.problem.empty() && !result.must_stop && find_difference(before.chests, now()).empty());
    broken = steps;
    broken.takes.back().amount += 1;
    result = transfer(r.api, world.ecs(), world.action(), broken, Finish::kTakeBack);
    CHECK(!result.problem.empty() && !result.must_stop && find_difference(before.chests, now()).empty());

    // An error inside the game: taken back too, but moving has to stop.
    auto crashing = r.api;
    crashing.put = [](void*, void*, uint64_t, const uint8_t*, uint32_t, uint32_t) -> void* {
        return reinterpret_cast<void*>(static_cast<uintptr_t>(*reinterpret_cast<volatile int*>(0x10)));
    };
    result = transfer(crashing, world.ecs(), world.action(), steps, Finish::kTakeBack);
    CHECK(result.must_stop && find_difference(before.chests, now()).empty());
    CHECK(!transfer(r.api, world.ecs(), nullptr, steps, Finish::kTakeBack).problem.empty());

    // The description of another item is refused.
    auto mixed_up = before.chests;
    mixed_up[0].cells[3].stack.info = ore.info;
    CHECK(!make_steps(mixed_up, plan).problem.empty());

    // Now for real: the whole plan, also the maces.
    auto finished = distribute(r.game, r.api, world.ecs(), world.action(), before.chests, plan);
    if (!finished.problem.empty()) std::printf("distribute: %s\n", finished.problem.c_str());
    CHECK(finished.problem.empty() && !finished.must_stop && finished.moved.size() == 5 && finished.left.empty());
    const auto kept = now();
    CHECK(find_difference(kept, finished.after).empty());
    CHECK((count_items(kept, 11) == std::map<uint32_t, uint32_t>{{kOre, 500}}));
    CHECK((count_items(kept, 12) == std::map<uint32_t, uint32_t>{{kWood, 370}}));
    CHECK((count_items(kept, 13) == std::map<uint32_t, uint32_t>{{kMace, 2}}));
    CHECK(find_missing(after_steps(before.chests, steps), kept).empty() && !find_missing(before.chests, kept).empty());
    for (const auto& chest : kept) {
        bool gap = false;  // sorted chests have none
        for (const auto& cell : chest.cells) {
            if (cell.stack.item_id == 0) gap = true;
            else CHECK(!gap);
        }
    }
    // Every mace knows the slot (168h) and the inventory (178h) it lies in now.
    for (const auto& cell : kept[2].cells) {
        if (cell.stack.item_id == 0) continue;
        uint32_t slot[2], owner;
        std::memcpy(slot, world.instance_component(cell.stack.instance_id, 0x168), sizeof slot);
        std::memcpy(&owner, world.instance_component(cell.stack.instance_id, 0x178), sizeof owner);
        CHECK(slot[0] == cell.inventory && slot[1] == cell.index && owner == cell.inventory);
    }
    CHECK(distribute(r.game, r.api, world.ecs(), world.action(), kept, {}).problem.empty());

    // An error while a chest is sorted: nothing is lost, but moving has to stop.
    auto crashing_sort = r.game;
    crashing_sort.sort_inventory = [](void*, void*) { *reinterpret_cast<volatile int*>(0x10) = 1; };
    Plan back;
    for (const auto& cell : kept[2].cells) {
        if (cell.stack.item_id) back.moves.push_back({2, 0, {cell.stack.item_id, cell.stack.instance_id, 1, 1, 0, "x", kNoGroup, kNoGroup, cell.index}});
    }
    finished = distribute(crashing_sort, r.api, world.ecs(), world.action(), kept, back);
    CHECK(finished.must_stop && finished.moved.size() == 2 && count_items(now()) == count_items(kept));

    // A long plan takes several transactions, a plan without room stops.
    FakeWorld large;
    for (const auto& item : {ore, wood}) large.add_item(item.item_id, item.info);
    large.add_chest(21, "", std::vector<std::vector<uint32_t>>(320, {kWood, 50, 0}), 16);
    large.add_chest(22, "", std::vector<std::vector<uint32_t>>(320, {kWood, 50, 0}), 16);
    large.add_chest(23, "", std::vector<std::vector<uint32_t>>(128, {kOre, 100, 0}), 16);
    large.add_chest(24, "", std::vector<std::vector<uint32_t>>(128, {kOre, 100, 0}), 16);
    large.add_chest(25, "", {}, 16);
    large.add_chest(26, "", {}, 16);
    large.add_chest(27, "", {}, 16);
    large.open(21);
    const auto many = read_base(r.game, large.ecs(), large.action()).chests;
    Plan long_plan;
    for (const auto& [from, to] : {std::pair<size_t, size_t>{0, 4}, {1, 5}, {2, 6}}) {
        for (uint32_t slot = 0; slot < 128; ++slot) {
            const auto& s = many[from].cells[slot].stack;
            long_plan.moves.push_back({from, to, {s.item_id, 0, s.amount, max_stack(s.info), 0, "x", kNoGroup, kNoGroup, slot}});
        }
    }
    CHECK(make_steps(many, long_plan).problem == "the plan is too long");
    finished = distribute(r.game, r.api, large.ecs(), large.action(), many, long_plan);
    if (!finished.problem.empty()) std::printf("long plan: %s\n", finished.problem.c_str());
    CHECK(finished.problem.empty() && finished.moved.size() == 384);
    const auto many_after = read_base(r.game, large.ecs(), large.action()).chests;
    CHECK(count_items(many_after) == count_items(many) && count_items(many_after, 21).empty());
    Plan no_room;
    no_room.moves.push_back({5, 4, {kWood, 0, 50, 50, 0, "x", kNoGroup, kNoGroup, 0}});
    finished = distribute(r.game, r.api, large.ecs(), large.action(), many_after, no_room);
    CHECK(!finished.problem.empty() && !finished.must_stop && finished.moved.empty() && finished.left.size() == 1);

    // Three full chests in a ring, too much for one transaction.
    FakeWorld ring;
    ring.add_item(kWood, wood.info);
    ring.add_item(kOre, ore.info);
    for (uint32_t c = 0; c < 3; ++c) {
        ring.add_chest(41 + c, "", std::vector<std::vector<uint32_t>>(128, {c == 0 ? kOre : kWood, c == 0 ? 100u : 50u, 0}), 16);
    }
    ring.open(41);
    const auto full = read_base(r.game, ring.ecs(), ring.action()).chests;
    Plan around;
    for (size_t c = 0; c < 3; ++c) {
        for (uint32_t slot = 0; slot < 128; ++slot) {
            const auto& s = full[c].cells[slot].stack;
            around.moves.push_back({c, (c + 1) % 3, {s.item_id, 0, s.amount, max_stack(s.info), 0, "x", kNoGroup, kNoGroup, slot}});
        }
    }
    finished = distribute(r.game, r.api, ring.ecs(), ring.action(), full, around);
    CHECK(finished.problem.empty() && finished.moved.size() == 384);
    CHECK(count_items(read_base(r.game, ring.ecs(), ring.action()).chests) == count_items(full));

    // Incomplete stacks are merged first, only where the player allows it.
    FakeWorld untidy;
    untidy.add_item(kOre, ore.info);
    untidy.add_chest(31, "", {{kOre, 30, 0}, {kOre, 100, 0}, {kOre, 40, 0}});
    untidy.add_chest(32, "", {{kOre, 30, 0}, {kOre, 40, 0}}, 1, false);
    untidy.open(31);
    auto merged = read_base(r.game, untidy.ecs(), untidy.action()).chests;
    const auto unmerged = merged;
    CHECK(tidy_chests(r.game, untidy.ecs(), untidy.action(), merged, {}).empty());
    CHECK(merged[0].cells[1].stack.amount == 70 && merged[0].cells[2].stack.item_id == 0);
    CHECK(find_missing(unmerged, merged).empty() && merged[1].cells[1].stack.amount == 40);
    CHECK(!tidy_chests(crashing_sort, untidy.ecs(), untidy.action(), merged = unmerged, {}).empty());

    // A plan for other chests is refused.
    auto wrong = plan;
    wrong.moves[0].stack.amount += 1;
    CHECK(!make_steps(before.chests, wrong).problem.empty());
    wrong = plan;
    wrong.moves[0].stack.slot = 99;
    CHECK(!make_steps(before.chests, wrong).problem.empty());
    // The tag of a real item and the id of its name in the files of the game.
    constexpr uint8_t tag[] = {0xD5, 0xDB, 0x7C, 0x73, 0x5F, 0x72, 0x20, 0x46, 0x83, 0x8E, 0xBD, 0xF2, 0xBB, 0xDD, 0x27, 0x87};
    std::memcpy(const_cast<uint8_t*>(ore.info) + 0x48, tag, sizeof tag);
    CHECK(name_text_id(ore.info) == 0x83B0F1C7 && name_text_id(nullptr) == 0);
    CHECK(without_markup("<keyitem>Tools</keyitem> I") == "Tools I");
    CHECK(find_difference(before.chests, {}) == "the number of chests has changed");
}

// The real lookup of the game reads texts. With a dump of the real texts of one
// language it also prints every name in that language.
FakeWorld* g_named_world = nullptr;

bool add_name(void*, uint32_t entity, uint32_t, const RenameApi::Text* value) {
    if (entity == 99) return false;  // this chest is gone
    uint64_t id;
    std::memcpy(&id, value->data, sizeof id);
    g_named_world->add_name(entity, id);
    return true;
}

// The table of names of the real game takes the names, only the change of memory
// layout for a chest that never had a name is replaced.
void test_real_rename(uint8_t* module, uint8_t* sort_routine) {
    GameApi game;
    RenameApi api;
    CHECK(find_game_api(module, game).empty());
    const auto missing = find_rename_api(module, game, api);
    if (!missing.empty()) std::printf("not found: %s\n", missing.c_str());
    CHECK(missing.empty());
    if (!missing.empty()) return;
    std::printf("messages of players call at +0x%llx\n", static_cast<unsigned long long>(api.receive_call - module));

    FakeWorld world;
    g_named_world = &world;
    api.add_component = &add_name;
    world.set_name_type(api.name_type);
    world.add_chest(11, "Руда", {});
    world.add_chest(12, "мій ящик", {});
    world.add_chest(13, "", {});
    world.add_chest(14, "", {});
    world.open(11);
    const auto name_of = [&](size_t i) {
        const auto base = read_base(game, world.ecs(), world.action());
        CHECK(base.problem.empty() && base.state == world.server_state() && base.chests.size() == 4);
        return base.chests.at(i).name;
    };
    CHECK(name_of(0) == "Руда" && name_of(1) == "мій ящик" && name_of(2).empty());

    const std::vector<Rename> first = {{0, 11, "Руда", "Дерево"}, {1, 12, "мій ящик", ""}, {4, 99, "", "Зброя"},
                                       {2, 13, "", "Дерево"}, {3, 14, "", std::string(256, 'x')}};
    // From the end of sorting to the server, as in the mod.
    WaitingNames waiting;
    const auto now = WaitingNames::Clock::now();
    const auto* const state = read_base(game, world.ecs(), world.action()).state;
    CHECK(waiting.take(world.server(), now).problem.empty() && waiting.take(nullptr, now).problem.empty());
    waiting.put(state, first, now);
    auto taken = waiting.take(world.server(), now + std::chrono::milliseconds(50));
    CHECK(taken.problem.empty() && taken.renames.size() == first.size());
    CHECK(waiting.take(world.server(), now).renames.empty());  // only once
    for (void* const wrong : {static_cast<void*>(world.server_state()), static_cast<void*>(nullptr)}) {
        waiting.put(state, first, now);
        const auto refused = waiting.take(wrong, now);
        CHECK(!refused.problem.empty() && refused.renames.empty());
    }
    waiting.put(state, first, now);
    CHECK(!waiting.take(world.server(), now + std::chrono::minutes(1)).problem.empty());

    const auto old = read_base(game, world.ecs(), world.action()).chests;
    taken.renames.front().expected_id = old[0].name_id;
    const std::vector<Rename> stale = {{0, 11, "", "Stale", 0}, {1, 12, "Old", "", old[0].name_id}};
    const auto skipped = rename_chests(api, world.server(), stale);
    CHECK(skipped.done.empty() && skipped.superseded == 2 && skipped.problem.empty());
    CHECK(name_of(0) == "Руда" && name_of(1) == "мій ящик");
    auto result = rename_chests(api, world.server(), taken.renames);
    CHECK(result.gone.size() == 1 && result.gone[0].chest == 99);
    CHECK(result.problem.empty() && !result.must_stop && result.done.size() == 4);
    CHECK(name_of(0) == "Дерево" && name_of(1).empty() && name_of(2) == "Дерево" && name_of(3) == std::string(256, 'x'));
    const auto cleared = read_base(game, world.ecs(), world.action()).chests;
    CHECK(cleared[1].name_id == 0 && cleared[1].name_problem.empty());
    CHECK(cleared[0].name_id == cleared[2].name_id && cleared[0].name_id != old[0].name_id);
    // Two chests share one text, and a text nobody needs leaves the table.
    CHECK(world.name_uses("Дерево") == 2 && world.name_uses("Руда") == 0 && world.name_uses("мій ящик") == 0);
    const auto count = world.name_count();

    // The same names again and there and back a thousand times: the table does not grow.
    rename_chests(api, world.server(), first);
    for (int i = 0; i < 1500; ++i) {
        const std::vector<Rename> next = {{0, 11, "", "Назва " + std::to_string(i)}, {1, 12, "", i % 2 ? "Сіль" : ""}};
        CHECK(rename_chests(api, world.server(), next).problem.empty());
    }
    CHECK(name_of(0) == "Назва 1499" && name_of(1) == "Сіль" && world.name_uses("Дерево") <= 2);
    CHECK(world.name_count() <= count + 2);

    // A full table is noticed before the game has let go of the old name.
    const auto texts = world.name_count();
    world.set_name_count(1020);
    result = rename_chests(api, world.server(), first);
    CHECK(!result.problem.empty() && !result.must_stop && result.done.empty() && name_of(0) == "Назва 1499");
    world.set_name_count(texts);
    result = rename_chests(api, reinterpret_cast<void*>(0xDEAD0000DEADull), first);
    CHECK(!result.problem.empty() && result.must_stop && result.done.empty());

    auto* const spare = spare_code(sort_routine, 2);
    CHECK(redirect_call(api.receive_call, spare, reinterpret_cast<const void*>(&add_name)));
    int32_t offset;
    std::memcpy(&offset, api.receive_call + 1, sizeof offset);
    CHECK(api.receive_call[0] == 0xE8 && api.receive_call + 5 + offset == spare);
}

void test_real_texts(uint8_t* module, uint8_t* sort_routine, const Rules& rules, const std::string& csv,
                     const char* texts_path, uint32_t language) {
    GameText game_text;
    CHECK(game_text.find(1).empty() && game_text.language().empty());
    const auto missing = game_text.install(module, spare_code(sort_routine, 1));
    if (!missing.empty()) std::printf("not found: %s\n", missing.c_str());
    CHECK(missing.empty());

    struct {
        uint32_t offset = 8, count = 2;
        struct {
            uint32_t id, text_offset, length, zero[3];
        } tags[2] = {{0x2BE4BAB5, 44, 12, {}}, {0x47FB9299, 32, 2, {}}};
        char text[16] = "Дерево";
    } data;
    std::string dump = texts_path ? read_file(texts_path) : std::string(reinterpret_cast<char*>(&data), sizeof data);
    uint8_t pool[0x128]{};
    const uint32_t magic = 0x69691905;
    const char* const content = dump.data();
    std::memcpy(pool + 0x18, &magic, 4);
    std::memcpy(pool + 0xD8, &language, 4);
    game_text.use_pool(pool);
    CHECK(game_text.find(0x2BE4BAB5).empty());  // still loading
    // Drafts of the developers, they must not win over the real text.
    const std::string draft = std::string(reinterpret_cast<char*>(&data), sizeof data - 16) + "DraftDraftDr";
    const char* const draft_content = draft.data();
    std::memcpy(pool + 0x60, &draft_content, 8);
    CHECK(game_text.find(0x2BE4BAB5) == "DraftDraftDr");
    std::memcpy(pool + 0x100, &content, 8);
    CHECK(!game_text.find(0x2BE4BAB5).empty() && game_text.find(0x12345).empty());
    if (!texts_path) CHECK(game_text.find(0x2BE4BAB5) == "Дерево" && game_text.language() == "uk-UA");
    const auto names = ChestNames::build(csv, rules, game_text.language(), [&](uint32_t id) { return game_text.find(id); });
    for (uint32_t g = 0; g < rules.total(); ++g) {
        CHECK(names.groups_in(names.display_name(g)) == std::vector<uint32_t>{g});
        if (texts_path) std::printf("NAME %s\t%s\n", std::string(rules.group_name(g)).c_str(), names.display_name(g).c_str());
    }
    pool[0x18] ^= 1;
    CHECK(game_text.find(0x2BE4BAB5).empty() && game_text.language().empty());
    game_text.use_pool(reinterpret_cast<void*>(0xDEAD0000DEADull));
    CHECK(game_text.find(0x2BE4BAB5).empty() && game_text.language().empty());
    game_text.use_pool(nullptr);
}

void test_real_game(const char* path, const Rules& rules, const std::string& csv, const char* texts, uint32_t language) {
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
    test_real_transfer(module);
    CHECK(g_hook_calls > 1);  // the game sorted the chests with the routine of the mod
    test_real_rename(module, target);
    test_real_lookups(module, target, rules, csv);
    test_real_texts(module, target, rules, csv, texts, language);
    // The jump placed inside the dead routine must not break its replacement.
    g_hook_calls = 0;
    routine(by_hook.data(), by_hook.data() + by_hook.size(), false);
    CHECK(g_hook_calls == 1);
}

// CSV from tools/dump_items.py: item_id,category,name
void classify(const Rules& rules, const char* path, bool catalog) {
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);
    while (std::getline(file, line)) {
        const auto a = line.find(','), b = line.find(',', a + 1);
        if (b == line.npos) continue;
        const auto name = line.substr(b + 1);
        const auto type = static_cast<uint8_t>(std::stoi(line.substr(a + 1)));
        const auto place = rules.place(name, type);
        if (catalog) {
            const auto label = [&](uint32_t id) { return id == kNoGroup ? std::string{} : std::string(rules.group_name(id)); };
            std::printf("%s\t%s\t%s\t%s\n", name.c_str(), label(rules.category(place.group)).c_str(),
                        label(place.group).c_str(), label(rules.subgroup(name, type, place.group)).c_str());
            continue;
        }
        std::printf("%s\t%s\n", std::string(rules.group_name(place.group)).c_str(), name.c_str());
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const auto ini = read_file(argv[1]);
    const auto rules = Rules::parse(ini);
    const auto csv = read_file((std::filesystem::path(argv[1]).parent_path() / "chest-names.csv").string().c_str());
    if (argc == 4 && (std::string(argv[2]) == "--classify" || std::string(argv[2]) == "--catalog")) {
        classify(rules, argv[3], std::string(argv[2]) == "--catalog");
        return 0;
    }
    RawChest saved;
    saved.id = 42;
    saved.name = "Box \"1\"";
    saved.cells.resize(8);
    saved.cells[2].stack = {501, 0, 12, 0, nullptr};
    saved.cells[6].stack = {502, 91, 1, 0, nullptr};
    CHECK(bench_snapshot({saved}) == "chest-sorter-v1 1\n42 8 0 \"Box \\\"1\\\"\"\n2 501 12 0\n6 502 1 1\nend\n");
    CHECK(extra_chests({40, 24, 8}, 40, 2) == 1);
    CHECK(extra_chests({40, 24, 8}, 41, 2) == 0);
    CHECK(extra_chests({8, 8, 8}, 17, 3) == 0);
    CHECK(extra_chests({24, 24}, 24, 2) == 1);
    test_wildcards();
    test_tier();
    test_parse();
    test_default_config(rules);
    test_order(rules);
    test_unreadable_names(rules);
    test_csv();
    test_chest_names(rules, ini, csv);
    test_plan();
    test_assign_groups(rules, ini, csv);
    test_subgroups(rules, csv);
    test_categories(rules, ini, csv);
    test_layout_store(rules);
    test_balance(rules, ini, csv);
    test_deferred_names();
    test_names_to_give();
    test_scan();
    if (argc == 3) test_real_game(argv[2], rules, csv, nullptr, 34);
    if (argc == 5) test_real_game(argv[2], rules, csv, argv[3], static_cast<uint32_t>(std::stoi(argv[4])));
    std::printf(g_failures ? "%d checks failed\n" : "all tests passed\n", g_failures);
    return g_failures != 0;
}
