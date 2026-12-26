#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "base_chests.h"
#include "chest_names.h"
#include "plan.h"

// Gives names to chests the way the game does it when a player types one: the
// server gets a message with the chest and the text, puts the text into its table
// and the id of the text into the chest. The game then sends it to all players and
// saves it.

struct RenameApi {
    struct Text {
        const void* data;
        uint64_t size;
    };

    void (*receive)(void* server);  // handles the messages of the players once per tick
    uint8_t* receive_call;          // the only call of receive
    Component* (*component)(Component* out, void* world, uint32_t type, uint32_t entity);
    void* (*set_text)(void* out, void* strings, uint64_t old_id, const Text* text);
    bool (*add_component)(void* world, uint32_t entity, uint32_t type, const Text* value);
    void* (*find_text)(void* out, void* strings, uint64_t id);
    uint32_t name_type;  // id of the component CustomPlayerString
};

// Returns an empty string, or what was not recognised in this game version.
std::string find_rename_api(uint8_t* module, const GameApi& game, RenameApi& api);

struct Rename {
    size_t number;  // index of the chest, for the log
    uint32_t chest;
    std::string from, to;  // an empty "to" takes the name away
};

// Which chests need another name after the plan was carried out.
std::vector<Rename> names_to_give(const std::vector<Chest>& chests, const ChestOptions& options);

struct Renaming {
    std::string problem;     // empty if every chest has its new name
    bool must_stop = false;  // the game may be in a state nobody expects
    std::vector<Rename> done;
};

// Call it only where the game handles messages of players: no other part of the
// game uses the table of texts at that time.
Renaming rename_chests(const RenameApi& api, void* server, std::span<const Rename> renames);
