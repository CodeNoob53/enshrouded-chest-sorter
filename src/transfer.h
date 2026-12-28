#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "base_chests.h"
#include "plan.h"
#include "rules.h"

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
    void (*commit)(void* transaction);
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
// Stacks that move only later, in another transaction, stay untouched.
Steps make_steps(const std::vector<RawChest>& chests, const Plan& plan, std::span<const Move> later = {});

struct Transfer {
    std::string problem;       // empty if every step has worked, otherwise all are taken back
    bool must_stop = false;    // the game may be in a state nobody expects
};

enum class Finish { kTakeBack, kKeep };

// Does all steps, then takes them back or keeps them.
Transfer transfer(const TransferApi& api, void* ecs, const uint8_t* action, const Steps& steps, Finish finish);

// What the chests must look like after the steps.
std::vector<RawChest> after_steps(std::vector<RawChest> chests, const Steps& steps);

// Compares all slots. Returns an empty string or the first difference.
std::string find_difference(const std::vector<RawChest>& before, const std::vector<RawChest>& after);

// Compares what every chest holds, no matter in which slot.
std::string find_missing(const std::vector<RawChest>& before, const std::vector<RawChest>& after);

// Sorts the chests that need it: with several incomplete stacks of one item, so that
// the plan knows how much room there really is, or not in the order of the rules.
// chests is read again. Returns an empty string, or what went wrong: then do not
// move anything more.
std::string tidy_chests(const GameApi& game, void* ecs, const uint8_t* action, std::vector<RawChest>& chests,
                        const Rules& rules, const InstanceQualities& qualities = {});

// One bounded correction after all transfers, without another distribution.
struct OrderCheck {
    std::string problem;
    std::vector<uint32_t> retried, unresolved;
};
OrderCheck finish_order(const GameApi& game, void* ecs, const uint8_t* action, std::vector<RawChest>& chests,
                        const Rules& rules, const InstanceQualities& qualities);

struct Distribution {
    std::string problem;      // empty if everything went as planned
    bool must_stop = false;   // the chests are not as expected, do not move anything more
    std::vector<Move> moved;
    std::vector<Move> left;   // not done
    std::vector<RawChest> after;  // actual slots when transfers took place
};

// Really carries out the plan, checks every slot and sorts the chests that have
// changed. Usually this is one transaction: all or nothing. A plan that is too
// long for one is done in parts. before is what read_base gave for the plan.
Distribution distribute(const GameApi& game, const TransferApi& api, void* ecs, const uint8_t* action,
                        const std::vector<RawChest>& before, const Plan& plan);
