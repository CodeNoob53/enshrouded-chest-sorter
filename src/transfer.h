#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "base_chests.h"
#include "plan.h"

// Moves stacks with the transaction of the game: it writes down every step and
// can take all of them back.

struct TransferApi {
    void* (*construct)(void* transaction);
    void (*destroy)(void* transaction);
    void (*begin)(void* transaction, const void* parameters);
    void* (*take)(void* out, void* transaction, uint64_t slot, int mode, uint8_t flag);
    void* (*put)(void* out, void* transaction, uint64_t slot, const uint8_t* info, uint32_t instance_id,
                 uint32_t amount);
    void (*discard)(void* transaction);
};

// Returns an empty string, or what was not recognised in this game version.
std::string find_transfer_api(uint8_t* module, TransferApi& api);

// One slot of a chest and what to take from it or to put into it.
struct Step {
    uint32_t inventory;
    uint32_t index;
    uint32_t item_id, instance_id, amount;
    const uint8_t* info;
};

struct Steps {
    std::string problem;  // empty on success
    std::vector<Step> takes, puts;
};

// Turns the plan into slots. The plan must be made for the same chests, in the
// same order.
Steps make_steps(const std::vector<RawChest>& chests, const Plan& plan);

struct Rehearsal {
    std::string problem;       // empty if every step has worked
    bool must_stop = false;    // the game may be in a state nobody expects
};

// Does all steps and takes them back.
Rehearsal rehearse(const TransferApi& api, void* ecs, const uint8_t* action, const Steps& steps);

// Compares all slots. Returns an empty string or the first difference.
std::string find_difference(const std::vector<RawChest>& before, const std::vector<RawChest>& after);
