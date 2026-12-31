#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "sorter.h"

// Reads the magic chests of a flame altar base. Everything here only reads:
// the game functions it calls are lookups that change nothing.

struct Component {
    void* data;
    uint64_t size;
};

// Functions of the game, found by signature.
struct GameApi {
    using SortInventory = void (*)(void* ecs, void* action);

    SortInventory sort_inventory;
    uint8_t* sort_inventory_call;  // the only call of sort_inventory

    uint32_t* (*current_entity)(void* ecs, uint32_t* out);
    void* (*find_entity)(void* ecs, uint32_t id);
    Component* (*component)(Component* out, void* entity, const void* type);
    void* (*shared_component)(void* entity, const void* type);
    const uint8_t* (*item_info)(uint32_t item_id, void* item_registry);
    void* (*player_string)(void* out, void* strings, uint64_t id);
    void* (*base_inventories)(void* out, void* list, void* unused, void* bases, const float* position,
                              uint32_t player);
};

// Returns an empty string, or what was not recognised in this game version.
std::string find_game_api(uint8_t* module, GameApi& api);

// One slot of a chest, empty if stack.item_id is 0.
struct Cell {
    uint32_t inventory;  // the entity that holds this and 7 other slots
    uint32_t index;
    ItemStack stack;
};

using ChestPosition = std::array<int64_t, 3>;

struct RawChest {
    uint32_t id = 0;
    std::string name;
    std::string name_problem;  // why a chest that seems to have a name has none here
    bool accepts_deposits = false;
    std::vector<Cell> cells;
    std::optional<uint64_t> name_id;  // absent component vs present with ID 0
    std::optional<ChestPosition> position;  // exact fixed-point world coordinates
};

struct BaseSnapshot {
    std::string problem;  // empty on success
    bool opened_is_in_base = false;
    void* state = nullptr;         // the play state of the server, it leads to the table of chest names
    std::vector<RawChest> chests;  // only the opened one if it is not a magic chest
};

// ecs and action are the arguments of sortInventory.
BaseSnapshot read_base(const GameApi& api, void* ecs, const uint8_t* action);

InstanceQualities read_item_qualities(const GameApi& api, void* ecs, const uint8_t* action,
                                       const std::vector<RawChest>& chests);

// A pointer from the action context, or null.
void* read_parameter(const uint8_t* action, size_t offset);

// Largest amount of the item in one slot.
uint32_t max_stack(const uint8_t* info);

// Id of the text with the name of the item, or 0.
uint32_t name_text_id(const uint8_t* info);

// True if this is the description of the item.
bool describes(const uint8_t* info, uint32_t item_id);
