#include "base_chests.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "scan.h"

namespace {

// Parameters of the game system inventory_actions, which calls sortInventory.
namespace param {
constexpr size_t kInput = 0x10;
constexpr size_t kPlayerInfos = 0xB0;
constexpr size_t kBases = 0xC8;
constexpr size_t kItemRegistry = 0xD8;
constexpr size_t kCraftingStock = 0x100;
constexpr size_t kTransform = 0x110;
constexpr size_t kPlayerString = 0x130;
constexpr size_t kInventory = 0x148;
constexpr size_t kDynamicStock = 0x150;
constexpr size_t kInventorySetup = 0x160;
constexpr size_t kItemState = 0x168;
}  // namespace param

constexpr size_t kInputTargetInventory = 0x74;

// The server state owns all these objects. The system does not receive the
// table of player strings, so it is reached through the player infos.
namespace server {
constexpr size_t kPlayerStrings = 0x58;
constexpr size_t kItemRegistry = 0x1D8;
constexpr size_t kBases = 0x2B0;
constexpr size_t kPlayerInfos = 0x498;
}  // namespace server

constexpr size_t kInfoMaxStack = 0x14;
constexpr uint8_t kGenericSlots = 4;  // InventoryCategory of ordinary slots
constexpr float kWorldUnit = 1.0f / 4294967296.0f;
constexpr uint64_t kMaxInventories = 4096;
constexpr uint64_t kMaxNameLength = 256;

struct InventorySetup {
    uint32_t links[16];
    uint8_t categories[16];
    uint8_t flags;
    uint8_t generic_slots;
    uint8_t available_slots;
    uint8_t is_initialized;
};
static_assert(sizeof(InventorySetup) == 0x54);

struct InventoryPage {
    struct Slot {
        uint32_t item_id, amount, instance_id;
    } slots[8];
};
static_assert(sizeof(InventoryPage) == 0x60);

// __try cannot live next to C++ objects, so every access that may meet a bad
// pointer has its own small function.
bool read_bytes(const void* from, void* to, size_t size) noexcept {
    __try {
        std::memcpy(to, from, size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <class Result, class Function, class... Args>
bool call(Result& result, Function function, Args... args) noexcept {
    __try {
        result = function(args...);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <class T>
bool read(const void* base, size_t offset, T& value) noexcept {
    return base && read_bytes(static_cast<const uint8_t*>(base) + offset, &value, sizeof value);
}

class Reader {
public:
    Reader(const GameApi& api, void* ecs, const uint8_t* action) : api_(api), ecs_(ecs), action_(action) {}

    void* parameter(size_t offset) const {
        return read_parameter(action_, offset);
    }

    void* entity(uint32_t id) const {
        void* found = nullptr;
        return id && call(found, api_.find_entity, ecs_, id) ? found : nullptr;
    }

    // False if the entity does not have the component.
    template <class T>
    bool component(void* entity, size_t type, T& value) const {
        Component found{};
        Component* result = nullptr;
        const void* const handle = parameter(type);
        return entity && handle && call(result, api_.component, &found, entity, handle) && found.data &&
               found.size >= sizeof value && read(found.data, 0, value);
    }

    template <class T>
    bool shared_component(void* entity, size_t type, T& value) const {
        void* found = nullptr;
        const void* const handle = parameter(type);
        return entity && handle && call(found, api_.shared_component, entity, handle) && read(found, 0, value);
    }

    // The state is trusted only if it leads back to two known objects.
    void* server_state() const {
        auto* const infos = static_cast<uint8_t*>(parameter(param::kPlayerInfos));
        if (!infos) return nullptr;
        auto* const state = infos - server::kPlayerInfos;
        void *bases = nullptr, *items = nullptr;
        const bool trusted = read(state, server::kBases, bases) && bases && bases == parameter(param::kBases) &&
                             read(state, server::kItemRegistry, items) && items &&
                             items == parameter(param::kItemRegistry);
        return trusted ? state : nullptr;
    }

    std::string name(void* entity, void* strings, RawChest& chest) const {
        auto& problem = chest.name_problem;
        struct {
            uint8_t error;
            uint8_t padding[7];
            const char* text;
            uint64_t length;
        } found{};
        Component field{};
        Component* lookup = nullptr;
        const auto* handle = parameter(param::kPlayerString);
        if (!entity || !handle || !call(lookup, api_.component, &field, entity, handle) || !lookup) {
            problem = "name component lookup failed";
            return {};
        }
        if (!field.data) return {};
        uint64_t id = 0;
        if (field.size < sizeof id || !read(field.data, 0, id)) {
            problem = "unreadable name component";
            return {};
        }
        chest.name_id = id;
        if (!id) return {};
        void* result = nullptr;
        problem = "the text of name " + std::to_string(id) + " was not found";
        if (!call(result, api_.player_string, &found, strings, id)) return {};
        if (found.error || !found.text || found.length > kMaxNameLength) return {};
        std::string text(static_cast<size_t>(found.length), '\0');
        if (!read_bytes(found.text, text.data(), text.size())) return {};
        problem.clear();
        // The name goes into the log, keep it on one line.
        std::replace_if(text.begin(), text.end(), [](char c) { return static_cast<uint8_t>(c) < 0x20; }, ' ');
        return text;
    }

    // The same two switches the Quick Stack Station respects.
    bool accepts_deposits(void* entity) const {
        uint8_t by_default = 0;
        if (!shared_component(entity, param::kCraftingStock, by_default) || !by_default) return false;
        struct {
            uint8_t is_set, value;
        } player_choice{};
        return !component(entity, param::kDynamicStock, player_choice) || !player_choice.is_set ||
               player_choice.value;
    }

    std::string base_of(void* entity, std::vector<uint32_t>& inventories) const {
        int64_t fixed[3];
        if (!component(entity, param::kTransform, fixed)) return "the inventory has no position";
        const float position[3] = {static_cast<float>(fixed[0]) * kWorldUnit, static_cast<float>(fixed[1]) * kWorldUnit,
                                   static_cast<float>(fixed[2]) * kWorldUnit};
        void* const bases = parameter(param::kBases);
        uint32_t player = 0;
        uint32_t* player_result = nullptr;
        if (!bases || !call(player_result, api_.current_entity, ecs_, &player)) return "no list of bases";
        struct {
            uint8_t error;
            uint8_t padding[7];
        } status{};
        struct {
            const uint32_t* data;
            uint64_t size;
            const uint32_t* other_data;
            uint64_t other_size;
        } list{};
        void* result = nullptr;
        if (!call(result, api_.base_inventories, &status, &list, nullptr, bases, position, player)) {
            return "the list of bases is unreadable";
        }
        if (status.error) return "not inside a base (code " + std::to_string(status.error) + ")";
        if (list.size > kMaxInventories) return "the list of chests is unreadable";
        inventories.resize(static_cast<size_t>(list.size));
        if (!read_bytes(list.data, inventories.data(), inventories.size() * sizeof(uint32_t))) {
            return "the list of chests is unreadable";
        }
        return {};
    }

    void read_stacks(const InventorySetup& setup, RawChest& chest) const {
        void* const items = parameter(param::kItemRegistry);
        for (size_t i = 0; i < std::size(setup.links) && setup.links[i]; ++i) {
            InventoryPage page;
            if (setup.categories[i] != kGenericSlots) continue;
            if (!component(entity(setup.links[i]), param::kInventory, page)) continue;
            for (uint32_t index = 0; index < std::size(page.slots); ++index) {
                const auto& slot = page.slots[index];
                if (slot.item_id == 0 || slot.amount == 0) {
                    chest.cells.push_back({setup.links[i], index, {}});
                    continue;
                }
                const uint8_t* info = nullptr;
                if (!call(info, api_.item_info, slot.item_id, items)) info = nullptr;
                chest.cells.push_back({setup.links[i], index, {slot.item_id, slot.instance_id, slot.amount, 0, info}});
            }
        }
    }

private:
    const GameApi& api_;
    void* ecs_;
    const uint8_t* action_;
};

template <class Function>
void assign(Function& function, uint8_t* address) {
    function = reinterpret_cast<Function>(address);
}

// Reads the target inventory (input + 74h) and its setup (parameter 160h).
constexpr std::string_view kSortInventory =
    "48 89 4C 24 08 55 53 57 41 56 48 8D AC 24 78 7F FF FF B8 88 81 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 5A 10 "
    "4C 8B F2 48 8B 92 60 01 00 00 48 8B F9 8B 5B 74 44 8B C3 E8 ?? ?? ?? ?? 48 8B D0 48 85 C0 0F 84 ?? ?? ?? ?? "
    "80 78 53 00";
// inventory_actions itself. 1B8h is the size of its parameters: it changes if
// a parameter is added or removed.
constexpr std::string_view kInventoryActions =
    "40 55 41 55 48 8D AC 24 78 A6 FE FF B8 88 5A 01 00 E8 ?? ?? ?? ?? 48 2B E0 4C 8B E9 E8 ?? ?? ?? ?? 84 C0 "
    "0F 85 ?? ?? ?? ?? 41 B8 B8 01 00 00 48 8D 55 A0 49 8B CD E8 ?? ?? ?? ?? 41 B8 B8 01 00 00 48 8D 55 A0";
// Registers BasicPlayerInfos (state + 498h) and CustomPlayerStringsSystem
// (state + 58h) one after the other.
constexpr std::string_view kServerState =
    "4C 8D 87 98 04 00 00 C6 85 E0 1B 00 00 00 48 8D 95 60 04 00 00 48 89 9D E8 1B 00 00 48 8B CE 48 C7 85 68 04 "
    "00 00 10 00 00 00 E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? C6 85 F0 1B 00 00 01 C6 85 18 1C 00 00 00 4C 8D 8D F0 "
    "1B 00 00 48 89 9D 20 1C 00 00 48 8D 95 70 04 00 00 4C 8B 47 58";
constexpr std::string_view kCurrentEntity =
    "8B 41 08 4C 8B C2 85 C0 75 06 89 02 48 8B C2 C3 8D 50 FF 48 8B 01 48 03 D2 48 8B 88 38 08 00 00 8B 04 D1 41 "
    "89 00 49 8B C0 C3";
constexpr std::string_view kFindEntity =
    "40 53 48 83 EC 20 48 8B 01 89 54 24 38 48 8D 54 24 38 48 8B 58 30 48 8D 8B 48 01 00 00 E8 ?? ?? ?? ?? 48 3B "
    "83 58 01 00 00 73 19 48 8B 8B 88 01 00 00 48 8D 04 C1 48 85 C0 74 09 48 8B 00 48 83 C4 20 5B C3 33 C0 48 83 "
    "C4 20 5B C3";
constexpr std::string_view kComponent =
    "4C 8B D2 4C 8B C9 4D 85 C0 74 5D 48 85 D2 74 58 45 0F B7 00 4C 8B 5A 18 41 8B C0 48 C1 E8 06 41 0F B6 C8 49 "
    "8B 14 C3 48 D3 EA F6 C2 01 75 0D 33 D2 49 8B C1 49 89 11 49 89 51 08 C3 43 0F B7 94 43 84 0A 00 00 41 8B 42 "
    "30 43 0F B7 8C 43 84 00 00 00 48 0F AF C2 48 03 C8 49 8B C1 49 03 4A 20 49 89 09 49 89 51 08 C3";
constexpr std::string_view kSharedComponent =
    "4C 8B C1 48 85 D2 74 42 48 85 C9 74 3D 44 0F B7 0A 4C 8B 51 18 41 8B C1 48 C1 E8 06 41 0F B6 C9 49 8B 14 C2 "
    "48 D3 EA F6 C2 01 74 1E 41 8B 40 30 43 0F B7 8C 4A 84 05 00 00 48 8D 14 C1 49 8B 40 20 48 03 C2 74 04 48 8B "
    "00 C3 33 C0 C3";
constexpr std::string_view kItemInfo =
    "89 4C 24 08 48 83 EC 28 85 C9 74 1B 48 8D 4A 38 48 8D 54 24 30 E8 ?? ?? ?? ?? 48 85 C0 74 08 48 8B 00 48 83 "
    "C4 28 C3 33 C0 48 83 C4 28 C3";
constexpr std::string_view kPlayerString =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 48 8B BA A0 01 00 00 33 ED 4C 8B DA 4C 8B D1 39 "
    "AA E4 01 00 00 74 60 48 8B B2 98 01 00 00 48 8D 47 FF 45 8B C8 49 23 C1 48 8B D0 0F B6 C8 48 C1 EA 06 4C 8B "
    "0C D6 49 D3 E9 41 F6 C1 01 74 38 49 8B 9B B8 01 00 00";
constexpr std::string_view kBaseInventories =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 20 57 48 83 EC 40 49 8B F9 49 8B E8 48 8B F2 48 8B D9 4D 85 C0 0F "
    "84 ?? ?? ?? ?? 4D 8B 40 10 48 8D 4C 24 60 8B 54 24 78 E8 ?? ?? ?? ?? F6 44 24 60 02 75 0F C7 43 04 00 00 00 "
    "00 C6 03 16 E9 ?? ?? ?? ?? 48 8B 44 24 70 4C 8D 44 24 20 48 8B D5 48 8D 4C 24 30 F2 0F 10 00 8B 40 08 F2 0F "
    "11 44 24 20 89 44 24 28 E8 ?? ?? ?? ?? 0F B6 44 24 30 C7 43 04 00 00 00 00 85 C0 74 08 C6 03 1F E9 ?? ?? ?? "
    "?? 0F B6 44 24 38 48 69 C8 30 01 00 00 48 8B 44 29 30 48 89 06 48 8B 44 29 38 48 89 46 08";

}  // namespace

std::string find_game_api(uint8_t* module, GameApi& api) {
    std::string missing;
    const auto find = [&](const char* name, std::string_view pattern, size_t copies = 1) -> uint8_t* {
        const auto found = find_pattern(module, pattern);
        if (found.size() == copies) return found.front();
        missing += (missing.empty() ? "" : ", ") + std::string(name) + " (" + std::to_string(found.size()) + ")";
        return nullptr;
    };
    api = {};
    find("inventory_actions", kInventoryActions);
    find("server state", kServerState);
    auto* const sort_inventory = find("sortInventory", kSortInventory);
    assign(api.sort_inventory, sort_inventory);
    assign(api.current_entity, find("current entity", kCurrentEntity));
    assign(api.find_entity, find("entity lookup", kFindEntity, 2));  // the game has two identical copies
    assign(api.component, find("component", kComponent));
    assign(api.shared_component, find("shared component", kSharedComponent));
    assign(api.item_info, find("item info", kItemInfo));
    assign(api.player_string, find("player string", kPlayerString));
    assign(api.base_inventories, find("base inventories", kBaseInventories));
    if (!sort_inventory) return missing;

    const auto calls = find_calls(module, sort_inventory);
    if (calls.size() != 1) return missing + " sortInventory calls (" + std::to_string(calls.size()) + ")";
    api.sort_inventory_call = calls.front();
    return missing;
}

InstanceQualities read_item_qualities(const GameApi& api, void* ecs, const uint8_t* action,
                                       const std::vector<RawChest>& chests) {
    // keen::ecs::ItemState. Only retain values, never pointers into the world.
    struct State {
        uint32_t inventory;
        uint8_t slot, padding[3];
        uint32_t item;
        uint16_t damage, mask;
        uint8_t rarity, level;
        uint16_t reserved;
    };
    static_assert(sizeof(State) == 0x14 && offsetof(State, rarity) == 0x10);
    const Reader reader(api, ecs, action);
    InstanceQualities result;
    for (const auto& chest : chests) {
        if (!chest.accepts_deposits) continue;
        for (const auto& cell : chest.cells) {
            const auto& s = cell.stack;
            if (!s.instance_id) continue;
            State state{};
            if (!reader.component(reader.entity(s.instance_id), param::kItemState, state) ||
                state.item != s.item_id || state.inventory != cell.inventory || state.slot != cell.index ||
                state.rarity > 4) continue;
            // A zero level is valid for items without a level range (e.g. water containers).
            if (!state.level) {
                uint32_t range[2]{};
                if (!read(s.info, item_info::kLevelRange, range) || range[0] || range[1]) continue;
            }
            result.emplace(s.instance_id, InstanceQuality{state.item, state.rarity, state.level});
        }
    }
    return result;
}

BaseSnapshot read_base(const GameApi& api, void* ecs, const uint8_t* action) {
    const Reader reader(api, ecs, action);
    BaseSnapshot snapshot;
    uint32_t opened = 0;
    if (!read(reader.parameter(param::kInput), kInputTargetInventory, opened) || !opened) {
        snapshot.problem = "the opened inventory is unknown";
        return snapshot;
    }
    std::vector<uint32_t> inventories;
    snapshot.problem = reader.base_of(reader.entity(opened), inventories);
    if (!snapshot.problem.empty()) return snapshot;
    snapshot.opened_is_in_base = std::find(inventories.begin(), inventories.end(), opened) != inventories.end();
    if (!snapshot.opened_is_in_base) inventories = {opened};

    snapshot.state = reader.server_state();
    void* strings = nullptr;
    if (!read(snapshot.state, server::kPlayerStrings, strings) || !strings) {
        snapshot.problem = "the table of chest names was not found";
        return snapshot;
    }
    for (const auto id : inventories) {
        InventorySetup setup;
        void* const entity = reader.entity(id);
        if (!reader.component(entity, param::kInventorySetup, setup) || !setup.is_initialized) continue;
        RawChest chest;
        chest.id = id;
        ChestPosition position{};
        if (reader.component(entity, param::kTransform, position)) chest.position = position;
        chest.name = reader.name(entity, strings, chest);
        chest.accepts_deposits = reader.accepts_deposits(entity);
        reader.read_stacks(setup, chest);
        snapshot.chests.push_back(std::move(chest));
    }
    return snapshot;
}

void* read_parameter(const uint8_t* action, size_t offset) {
    void* value = nullptr;
    return read(action, offset, value) ? value : nullptr;
}

uint32_t max_stack(const uint8_t* info) {
    uint16_t value = 0;
    return read(info, kInfoMaxStack, value) && value ? value : 1;
}

uint32_t name_text_id(const uint8_t* info) {
    uint8_t guid[16];
    if (!read(info, item_info::kNameTag, guid)) return 0;
    uint32_t hash = 0x811C9DC5;  // FNV-1a, how the game makes ids of its texts
    for (const auto byte : guid) hash = (hash ^ byte) * 0x01000193;
    return hash;
}

bool describes(const uint8_t* info, uint32_t item_id) {
    uint32_t id = 0;
    return read(info, item_info::kItemId, id) && id == item_id;
}
