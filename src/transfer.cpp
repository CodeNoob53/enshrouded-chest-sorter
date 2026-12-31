#include "transfer.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include "scan.h"

namespace {

constexpr size_t kTransactionSize = 0x8000;  // the game uses about 71B0h
// The game keeps this many steps without asking for more memory.
constexpr size_t kMaxSteps = 500;
constexpr int kTakeAll = 0;

// Where sortInventory gets the parameters of its transaction from: offset in
// the parameters, offset in the action context.
constexpr struct {
    size_t to, from;
} kParameters[] = {{0x10, 0xD8},  {0x18, 0xA8},  {0x28, 0x160}, {0x30, 0x148},
                   {0x38, 0x190}, {0x40, 0x168}, {0x48, 0x178}, {0x58, 0x158}};
constexpr size_t kParametersSize = 0xF0;
constexpr size_t kParameterEcs = 0x08;

// To sort another chest the game gets a copy of its own parameters that names
// this chest as the target. sortInventory reads nothing else from the input.
constexpr size_t kActionSize = 0x1B8;
constexpr size_t kActionInput = 0x10;
constexpr size_t kInputTargetInventory = 0x74;

struct Taken {
    uint8_t error;
    uint8_t padding[7];
    uint32_t item_id, instance_id, amount;
    uint8_t is_all;
    uint8_t padding2[3];
};
static_assert(sizeof(Taken) == 0x18);

struct Put {
    uint8_t error;
    uint8_t padding[7];
    uint32_t rest;
    uint8_t padding2[20];
};

uint64_t slot_of(const Step& step) { return step.inventory | static_cast<uint64_t>(step.index) << 32; }

enum class Result { kDone, kTakeFailed, kPutFailed, kCrashed };

struct Outcome {
    Result result;
    size_t step;
    uint32_t error;
};

// __try cannot live next to C++ objects, so these two take plain memory.
Outcome run(const TransferApi& api, void* transaction, const void* parameters, const Step* takes, size_t take_count,
            const Step* puts, size_t put_count) noexcept {
    volatile size_t step = 0;
    __try {
        api.construct(transaction);
        api.begin(transaction, parameters);
        for (; step < take_count; ++step) {
            const Step& wanted = takes[step];
            Taken taken{};
            api.take(&taken, transaction, slot_of(wanted), kTakeAll, 1);
            if (taken.error || taken.item_id != wanted.item_id || taken.instance_id != wanted.instance_id ||
                taken.amount != wanted.amount) {
                return {Result::kTakeFailed, step, taken.error};
            }
        }
        for (step = 0; step < put_count; ++step) {
            const Step& wanted = puts[step];
            Put put{};
            api.put(&put, transaction, slot_of(wanted), wanted.info, wanted.instance_id, wanted.amount);
            if (put.error || put.rest) return {Result::kPutFailed, step, put.error};
        }
        return {Result::kDone, 0, 0};
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {Result::kCrashed, step, 0};
    }
}

bool finish_with(const TransferApi& api, void* transaction, void (*finish)(void*)) noexcept {
    __try {
        finish(transaction);
        api.destroy(transaction);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool sort_guarded(const GameApi& game, void* ecs, void* action) noexcept {
    __try {
        game.sort_inventory(ecs, action);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool copy_action(const uint8_t* action, uint8_t* copy) noexcept {
    __try {
        std::memcpy(copy, action, kActionSize);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <class Function>
void assign(Function& function, uint8_t* address) {
    function = reinterpret_cast<Function>(address);
}

constexpr std::string_view kConstruct =
    "33 D2 48 8D 81 18 01 00 00 88 91 8C 00 00 00 88 91 B0 00 00 00 48 89 91 E0 00 00 00 48 89 11 48 89 51 08 48 "
    "89 51 10 48 89 51 18 48 89 51 20 48 89 51 28 48 89 51 30 48 89 51 38 48 89 51 40 48 89 51 48 48 89 51 50 48 "
    "89 51 58 48 89 51 60 48 89 51 68 48 89 51 70 48 89 51 78 48 89 91 90 00 00 00";
constexpr std::string_view kDestroy =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 45 33 C0 48 81 C1 40 71 00 00 33 D2 E8 ?? ?? ?? ?? 33 "
    "F6 48 8D 8F 18 69 00 00 45 33 C0 48 89 B7 60 71 00 00 33 D2 48 89 B7 58 71 00 00 E8 ?? ?? ?? ?? 45 33 C0 48 "
    "89 B7 38 69 00 00 33 D2 48 89 B7 30 69 00 00 48 8D 8F F0 00 00 00 E8 ?? ?? ?? ??";
constexpr std::string_view kBegin =
    "C6 81 A8 71 00 00 00 48 8B 42 08 48 89 01 48 8B 42 10 48 89 41 08 48 8B 42 28 48 89 41 18 48 8B 42 18 48 89 "
    "41 10 48 8B 42 20 48 89 41 78 48 8B 42 30 48 89 41 20 48 8B 42 38 48 89 81 E8 00 00 00 0F B6 02 88 81 B0 00 "
    "00 00 0F B6 42 01 88 81 B1 00 00 00 48 8B 42 40 48 89 41 28 48 8B 42 48";
constexpr std::string_view kTake =
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 50 48 8B F9 41 8B F1 48 8D 4C 24 40 49 8B D8 48 8B "
    "EA E8 ?? ?? ?? ?? 0F B6 44 24 40 84 C0 74 15 0F 57 C0 0F 11 47 08 C7 47 04 00 00 00 00 88 07 E9 ?? ?? ?? ?? "
    "48 8B 55 08 4C 89 74 24 60 4C 8B 74 24 48 49 8B CE";
constexpr std::string_view kPut =
    "40 53 48 83 EC 30 8B 44 24 68 48 8B D9 89 44 24 28 8B 44 24 60 89 44 24 20 E8 ?? ?? ?? ?? 48 8B C3 48 83 C4 "
    "30 5B C3";
constexpr std::string_view kDiscard =
    "4C 8B DC 55 56 41 55 41 56 41 57 49 8D 6B A1 48 81 EC C0 00 00 00 48 8B 81 F8 00 00 00 4C 8D 71 08 33 F6 4C "
    "8B F9 44 8B EE 48 85 C0 0F 84 ?? ?? ?? ?? 49 89 5B D0 48 8D 1D ?? ?? ?? ?? 49 89 7B C8 4D 89 63 C0 66 66 66 "
    "0F 1F 84 00 00 00 00 00 49 8B 16 49 2B C5 48 FF C8 4C 6B E0 34 4D 03 A7 F0 00 00 00";

constexpr std::string_view kCommit =
    "40 55 53 41 55 48 8D AC 24 30 FC FF FF 48 81 EC D0 04 00 00 F6 81 B0 00 00 00 40 4C 8B E9 75 1E 48 83 B9 A0 "
    "00 00 00 00 48 8D 99 48 71 00 00 48 89 9D F0 03 00 00 75 17 48 83 3B 00 74 18 E8 ?? ?? ?? ?? 48 81 C4 D0 04 "
    "00 00 41 5D 5B 5D C3 48 89 9D F0 03 00 00 48 89 B4 24 C8 04 00 00 48 8D 4D 80";

}  // namespace

std::string find_transfer_api(uint8_t* module, TransferApi& api) {
    std::string missing;
    const auto find = [&](const char* name, std::string_view pattern) -> uint8_t* {
        const auto found = find_pattern(module, pattern);
        if (found.size() == 1) return found.front();
        missing += (missing.empty() ? "" : ", ") + std::string(name) + " (" + std::to_string(found.size()) + ")";
        return nullptr;
    };
    api = {};
    assign(api.construct, find("transaction", kConstruct));
    assign(api.destroy, find("transaction end", kDestroy));
    assign(api.begin, find("transaction begin", kBegin));
    assign(api.take, find("take", kTake));
    assign(api.put, find("put", kPut));
    assign(api.discard, find("discard", kDiscard));
    assign(api.commit, find("commit", kCommit));
    return missing;
}

Steps make_steps(const std::vector<RawChest>& chests, const Plan& plan, std::span<const Move> later) {
    Steps steps;
    // What the slots hold while the steps are done: first everything that moves
    // is taken out, then it is put in, so two full chests can swap.
    std::vector<std::vector<ItemStack>> slots;
    for (const auto& chest : chests) {
        slots.emplace_back();
        for (const auto& cell : chest.cells) slots.back().push_back(cell.stack);
    }
    const auto step_for = [&](size_t chest, size_t slot, const ItemStack& stack, uint32_t amount) {
        const auto& cell = chests[chest].cells[slot];
        return Step{cell.inventory, cell.index, stack.item_id, stack.instance_id, amount, stack.info};
    };
    std::vector<ItemStack> moving;
    std::set<std::pair<size_t, size_t>> taken;
    for (const auto& move : plan.moves) {
        const bool known = move.from < slots.size() && move.to < slots.size() && move.stack.slot < slots[move.from].size();
        auto* const stack = known ? &slots[move.from][move.stack.slot] : nullptr;
        if (!stack || stack->item_id != move.stack.item_id || stack->instance_id != move.stack.instance_id ||
            stack->amount != (move.source_amount ? move.source_amount : move.stack.amount) ||
            !move.stack.amount || move.stack.amount > stack->amount ||
            (stack->instance_id && move.stack.amount != stack->amount) || !describes(stack->info, stack->item_id)) {
            return {"the plan does not fit the chests", {}, {}};
        }
        // The game takes a whole slot. Split it across destinations and
        // return any remainder to its original slot in the same transaction.
        if (taken.emplace(move.from, move.stack.slot).second)
            steps.takes.push_back(step_for(move.from, move.stack.slot, *stack, stack->amount));
        moving.push_back(*stack);
        moving.back().amount = move.stack.amount;
        stack->amount -= move.stack.amount;
        if (!stack->amount) *stack = {};
    }
    for (const auto& [from, slot] : taken) {
        const auto& rest = slots[from][slot];
        if (rest.amount) steps.puts.push_back(step_for(from, slot, rest, rest.amount));
    }
    std::set<std::pair<size_t, size_t>> leaving;
    for (const auto& move : later) leaving.insert({move.from, move.stack.slot});
    for (size_t m = 0; m < moving.size(); ++m) {
        auto stack = moving[m];
        const auto to = plan.moves[m].to;
        const auto most = max_stack(stack.info);
        const auto put = [&](size_t slot, uint32_t amount) {
            steps.puts.push_back(step_for(to, slot, stack, amount));
            slots[to][slot] = {stack.item_id, stack.instance_id, slots[to][slot].amount + amount, 0, stack.info};
            stack.amount -= amount;
        };
        for (size_t s = 0; s < slots[to].size() && stack.amount && !stack.instance_id; ++s) {
            const auto& slot = slots[to][s];
            if (slot.item_id != stack.item_id || slot.instance_id || slot.amount >= most || leaving.contains({to, s})) continue;
            put(s, std::min(stack.amount, most - slot.amount));
        }
        for (size_t s = 0; s < slots[to].size() && stack.amount; ++s) {
            if (slots[to][s].item_id == 0) put(s, stack.amount);
        }
        if (stack.amount) return {"there is no room for a stack of the plan", {}, {}};
    }
    if (steps.takes.size() + steps.puts.size() > kMaxSteps) return {"the plan is too long", {}, {}};
    return steps;
}

std::vector<RawChest> after_steps(std::vector<RawChest> chests, const Steps& steps) {
    const auto stack_at = [&](const Step& step) -> ItemStack& {
        for (auto& chest : chests) {
            for (auto& cell : chest.cells) {
                if (cell.inventory == step.inventory && cell.index == step.index) return cell.stack;
            }
        }
        static ItemStack nowhere;
        return nowhere;
    };
    for (const auto& step : steps.takes) stack_at(step) = {};
    for (const auto& step : steps.puts) {
        auto& stack = stack_at(step);
        stack = {step.item_id, step.instance_id, stack.amount + step.amount, 0, step.info};
    }
    return chests;
}

Transfer transfer(const TransferApi& api, void* ecs, const uint8_t* action, const Steps& steps, Finish finish) {
    if (!steps.problem.empty()) return {steps.problem, false};
    alignas(16) uint8_t parameters[kParametersSize]{};
    std::memcpy(parameters + kParameterEcs, &ecs, sizeof ecs);
    for (const auto& [to, from] : kParameters) {
        void* const value = read_parameter(action, from);
        if (!value) return {"a parameter of the game is missing", false};
        std::memcpy(parameters + to, &value, sizeof value);
    }
    struct alignas(16) Block {
        uint8_t bytes[kTransactionSize];
    };
    const auto transaction = std::make_unique<Block>();
    const auto outcome = run(api, transaction->bytes, parameters, steps.takes.data(), steps.takes.size(),
                             steps.puts.data(), steps.puts.size());
    // Anything but a complete success is taken back.
    if (outcome.result == Result::kDone && finish == Finish::kKeep) {
        if (finish_with(api, transaction->bytes, api.commit)) return {};
        return {"an error inside the game while it kept the changes", true};
    }
    if (!finish_with(api, transaction->bytes, api.discard)) return {"the game could not take the steps back", true};

    const auto where = " step " + std::to_string(outcome.step + 1) + ", code " + std::to_string(outcome.error);
    switch (outcome.result) {
        case Result::kDone: return {};
        case Result::kTakeFailed: return {"could not take a stack," + where, false};
        case Result::kPutFailed: return {"could not put a stack," + where, false};
        case Result::kCrashed: break;
    }
    return {"an error inside the game," + where, true};
}

std::string find_difference(const std::vector<RawChest>& before, const std::vector<RawChest>& after) {
    if (before.size() != after.size()) return "the number of chests has changed";
    for (const auto& chest : before) {
        const auto same = std::find_if(after.begin(), after.end(), [&](const RawChest& c) { return c.id == chest.id; });
        const auto name = "chest #" + std::to_string(chest.id);
        if (same == after.end() || same->cells.size() != chest.cells.size()) return name + " has changed";
        for (size_t s = 0; s < chest.cells.size(); ++s) {
            const auto &a = chest.cells[s].stack, &b = same->cells[s].stack;
            if (a.item_id == b.item_id && a.instance_id == b.instance_id && a.amount == b.amount) continue;
            return name + ", slot " + std::to_string(s + 1) + ": item " + std::to_string(a.item_id) + " x " +
                   std::to_string(a.amount) + " became item " + std::to_string(b.item_id) + " x " +
                   std::to_string(b.amount);
        }
    }
    return {};
}

std::string find_missing(const std::vector<RawChest>& before, const std::vector<RawChest>& after) {
    using Contents = std::map<std::pair<uint32_t, uint32_t>, uint64_t>;
    const auto contents = [](const std::vector<RawChest>& chests) {
        std::map<uint32_t, Contents> result;
        for (const auto& chest : chests) {
            auto& sums = result[chest.id];
            for (const auto& cell : chest.cells) {
                if (cell.stack.item_id) sums[{cell.stack.item_id, cell.stack.instance_id}] += cell.stack.amount;
            }
        }
        return result;
    };
    const auto a = contents(before), b = contents(after);
    if (a.size() != b.size()) return "the number of chests has changed";
    for (const auto& [id, sums] : a) {
        const auto found = b.find(id);
        if (found == b.end() || found->second != sums) return "chest #" + std::to_string(id) + " holds something else";
    }
    return {};
}

namespace {

// Puts the moves in an order that can be interrupted almost anywhere: each one
// finds a free slot, or belongs to a ring of full chests that stands together.
std::vector<Move> in_order(const std::vector<RawChest>& chests, std::vector<Move> moves) {
    std::vector<size_t> free;
    for (const auto& chest : chests) {
        free.push_back(static_cast<size_t>(std::count_if(chest.cells.begin(), chest.cells.end(),
                                                         [](const auto& cell) { return cell.stack.item_id == 0; })));
    }
    std::vector<Move> result;
    const auto known = [&](const Move& m) { return m.from < free.size() && m.to < free.size(); };
    if (!std::all_of(moves.begin(), moves.end(), known)) return moves;
    // These deposits never depend on another move. Keep their order even
    // across transaction boundaries. Only the final part can free a slot.
    const auto first = std::find_if(moves.begin(), moves.end(), [](const Move& m) { return !m.source_amount; });
    for (auto it = moves.begin(); it != first; ++it) {
        result.push_back(*it);
        if (it->stack.amount == it->source_amount) ++free[it->from];
    }
    moves.erase(moves.begin(), first);
    const auto emit = [&](size_t i) {
        result.push_back(moves[i]);
        moves.erase(moves.begin() + static_cast<std::ptrdiff_t>(i));
    };
    while (!moves.empty()) {
        const auto open = std::find_if(moves.begin(), moves.end(), [&](const Move& m) { return free[m.to] > 0; });
        if (open != moves.end()) {
            --free[open->to];
            ++free[open->from];
            emit(static_cast<size_t>(open - moves.begin()));
            continue;
        }
        // Every target is full: follow the moves until they come back.
        std::vector<size_t> path{0};
        for (;;) {
            const auto to = moves[path.back()].to;
            const auto start = std::find_if(path.begin(), path.end(), [&](size_t i) { return moves[i].from == to; });
            if (start != path.end()) {
                path.erase(path.begin(), start);
                break;
            }
            const auto next = std::find_if(moves.begin(), moves.end(), [&](const Move& m) { return m.from == to; });
            if (next == moves.end()) {  // nothing leaves this chest: the stack is added to another one
                path = {path.back()};
                ++free[moves[path.back()].from];
                break;
            }
            path.push_back(static_cast<size_t>(next - moves.begin()));
        }
        for (const auto i : path) result.push_back(moves[i]);
        std::sort(path.rbegin(), path.rend());
        for (const auto i : path) moves.erase(moves.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return result;
}

// Lets the game sort these chests. chests is what they all hold and is read
// again. Returns what went wrong, then nothing more may be moved.
std::string sort_chests(const GameApi& game, void* ecs, const uint8_t* action, const std::set<uint32_t>& ids,
                        std::vector<RawChest>& chests) {
    alignas(16) uint8_t copy[kActionSize];
    if (!copy_action(action, copy)) return "the parameters of the game are unreadable";
    for (const auto id : ids) {
        alignas(16) uint8_t input[0x100]{};
        const void* const address = input;
        std::memcpy(input + kInputTargetInventory, &id, sizeof id);
        std::memcpy(copy + kActionInput, &address, sizeof address);
        if (!sort_guarded(game, ecs, copy)) return "an error inside the game while it sorted a chest";
    }
    auto sorted = read_base(game, ecs, action);
    const auto missing = sorted.problem.empty() ? find_missing(chests, sorted.chests) : sorted.problem;
    if (!missing.empty()) return "after sorting " + missing;
    chests = std::move(sorted.chests);
    return {};
}

}  // namespace

Distribution distribute(const GameApi& game, const TransferApi& api, void* ecs, const uint8_t* action,
                        const std::vector<RawChest>& before, const Plan& plan) {
    Distribution result;
    result.left = in_order(before, plan.moves);
    auto chests = before;
    while (!result.left.empty()) {
        // As many moves as fit into one transaction.
        const auto most = std::min(result.left.size(), kMaxSteps / 2);
        Plan part{{result.left.begin(), result.left.begin() + static_cast<std::ptrdiff_t>(most)}, {}};
        const auto later = [&] { return std::span<const Move>(result.left).subspan(part.moves.size()); };
        auto steps = make_steps(chests, part, later());
        const auto problem = steps.problem;
        while (!steps.problem.empty() && !part.moves.empty()) {
            part.moves.pop_back();
            steps = make_steps(chests, part, later());
        }
        if (part.moves.empty()) {
            result.problem = problem;
            break;
        }
        const auto done = transfer(api, ecs, action, steps, Finish::kKeep);
        const auto expected = done.problem.empty() ? after_steps(chests, steps) : chests;
        auto now = read_base(game, ecs, action);
        const auto difference = now.problem.empty() ? find_difference(expected, now.chests) : now.problem;
        if (!done.problem.empty() || !difference.empty()) {
            result.problem = done.problem + (done.problem.empty() || difference.empty() ? "" : "; ") + difference;
            result.must_stop = done.must_stop || !difference.empty();
            if (result.must_stop) return result;
            break;
        }
        const auto count = static_cast<std::ptrdiff_t>(part.moves.size());
        result.moved.insert(result.moved.end(), part.moves.begin(), part.moves.end());
        result.left.erase(result.left.begin(), result.left.begin() + count);
        chests = std::move(now.chests);
    }
    if (result.moved.empty()) return result;

    std::set<uint32_t> changed;
    for (const auto& move : result.moved) changed.insert({before[move.from].id, before[move.to].id});
    if (const auto problem = sort_chests(game, ecs, action, changed, chests); !problem.empty()) {
        result.problem += (result.problem.empty() ? "" : "; ") + problem;
        result.must_stop = true;
    } else {
        result.after = std::move(chests);
    }
    return result;
}

OrderCheck finish_order(const GameApi& game, void* ecs, const uint8_t* action, std::vector<RawChest>& chests,
                        const Rules& rules, const InstanceQualities& qualities) {
    const auto ordered = [&](const RawChest& chest) {
        std::vector<ItemStack> stacks;
        for (const auto& cell : chest.cells)
            if (cell.stack.item_id) stacks.push_back(cell.stack);
        return is_sorted_by_rules(stacks, rules, qualities);
    };
    OrderCheck result;
    std::set<uint32_t> retry;
    for (const auto& chest : chests)
        if (chest.accepts_deposits && !ordered(chest)) retry.insert(chest.id);
    if (retry.empty()) return result;
    result.retried.assign(retry.begin(), retry.end());
    result.problem = sort_chests(game, ecs, action, retry, chests);
    if (result.problem.empty()) {
        for (const auto& chest : chests)
            if (retry.contains(chest.id) && !ordered(chest)) result.unresolved.push_back(chest.id);
    }
    return result;
}

std::string tidy_chests(const GameApi& game, void* ecs, const uint8_t* action, std::vector<RawChest>& chests,
                        const Rules& rules, const InstanceQualities& qualities) {
    std::set<uint32_t> untidy;
    for (const auto& chest : chests) {
        std::set<uint32_t> parts;  // items with a stack that is not full
        std::vector<ItemStack> stacks;
        bool gap = false;
        for (const auto& [inventory, index, stack] : chest.cells) {
            if (!chest.accepts_deposits) break;
            if (stack.item_id == 0) {
                gap = true;
                continue;
            }
            if (gap) untidy.insert(chest.id);
            stacks.push_back(stack);
            if ( stack.instance_id || stack.amount >= max_stack(stack.info)) continue;
            if (!parts.insert(stack.item_id).second) untidy.insert(chest.id);
        }
        if (rules.size() != 0 && !is_sorted_by_rules(stacks, rules, qualities)) untidy.insert(chest.id);
    }
    return untidy.empty() ? std::string() : sort_chests(game, ecs, action, untidy, chests);
}
