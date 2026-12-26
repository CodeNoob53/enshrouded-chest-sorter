#include <windows.h>

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "base_chests.h"
#include "chest_names.h"
#include "game_text.h"
#include "hook.h"
#include "plan.h"
#include "sorter.h"
#include "transfer.h"
#include "version.h"

namespace {

namespace fs = std::filesystem;

std::mutex g_mutex;
fs::path g_directory;
fs::file_time_type g_config_time{};
Rules g_rules;
bool g_names_checked = false;
GameText g_game_text;
ChestOptions g_options;
Balance g_balance;
GameApi g_game{};
TransferApi g_transfer{};
bool g_can_transfer = false;

std::string now() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char text[32];
    std::snprintf(text, sizeof text, "%04d-%02d-%02d %02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                  t.wSecond);
    return text;
}

void log(const std::string& text) {
    std::ofstream file(g_directory / "chest-sorter.log", std::ios::app);
    file << text << '\n';
}

// Earlier runs stay in the log until it grows too large.
void start_log() {
    constexpr uintmax_t kMaxSize = 1 << 20;
    const auto path = g_directory / "chest-sorter.log";
    std::error_code error;
    if (const auto size = fs::file_size(path, error); !error && size > kMaxSize) fs::remove(path, error);
    log("\n=== " + now() + " Enshrouded Chest Sorter " MOD_FULL_VERSION);
}

// Picks up edits of the ini file while the game is running.
void reload_rules_if_changed() {
    const auto path = g_directory / "chest-sorter.ini";
    std::error_code error;
    const auto time = fs::last_write_time(path, error);
    if (error || time == g_config_time) return;
    std::ifstream file(path, std::ios::binary);
    if (!file) return;
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    g_rules = Rules::parse(text);
    g_options = read_chest_options(text);
    g_balance = Balance::parse(text, g_rules);
    g_config_time = time;
    log("Loaded " + std::to_string(g_rules.size()) + " groups from chest-sorter.ini");
}

void sort_replacement(ItemStack* begin, ItemStack* end, bool) noexcept {
    try {
        const std::lock_guard lock(g_mutex);
        reload_rules_if_changed();
        if (!g_names_checked && begin != end) {
            g_names_checked = true;
            log(debug_name(begin->info).empty()
                    ? "WARNING: item names are unreadable, only @Category rules will work"
                    : "First sort: item names are readable");
        }
        if (g_rules.size() != 0) {
            sort_by_rules(begin, end, g_rules);
            return;
        }
    } catch (const std::exception&) {
        // The stacks are untouched until sorting succeeds, use the game's order.
    }
    sort_like_game(begin, end);
}

std::string read_names_csv() {
    std::ifstream file(g_directory / "chest-names.csv", std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

std::string describe_steps(const Steps& steps) {
    return std::to_string(steps.takes.size()) + (steps.takes.size() == 1 ? " stack" : " stacks") + " into " +
           std::to_string(steps.puts.size()) + (steps.puts.size() == 1 ? " slot" : " slots");
}

// Lets the game carry out the plan, then compares every slot with what is
// expected: the same as before a rehearsal, or as planned.
void carry_out(void* ecs, const uint8_t* action, const std::vector<RawChest>& before, const Plan& plan) {
    if (!g_can_transfer) {
        log("Moving is off, see the messages above");
        return;
    }
    const bool rehearsal = g_options.move_items == 1;
    const auto wanted = rehearsal ? plan : first_simple_move(before, plan);
    if (wanted.moves.empty()) {
        log(plan.moves.empty() ? "There is nothing to move" : "There is no simple stack to move");
        return;
    }
    const auto steps = make_steps(before, wanted);
    const auto result = steps.problem.empty()
                            ? transfer(g_transfer, ecs, action, steps, rehearsal ? Finish::kTakeBack : Finish::kKeep)
                            : Transfer{steps.problem, false};
    const bool kept = result.problem.empty() && !rehearsal;
    if (!result.problem.empty()) {
        log("Moving has not worked: " + result.problem + ". " +
            (result.must_stop ? "The state of the chests is unknown" : "Everything is as before"));
    } else if (rehearsal) {
        log("Rehearsal: " + describe_steps(steps) + ", then everything was taken back");
    } else {
        const auto& move = wanted.moves.front();
        log("MOVED " + std::to_string(move.stack.amount) + " x " + move.stack.item_name + " from chest #" +
            std::to_string(before[move.from].id) + " to chest #" + std::to_string(before[move.to].id) + ": " +
            describe_steps(steps));
    }

    const auto after = read_base(g_game, ecs, action);
    const auto expected = kept ? after_steps(before, steps) : before;
    const auto difference = after.problem.empty() ? find_difference(expected, after.chests) : after.problem;
    size_t slots = 0;
    for (const auto& chest : before) slots += chest.cells.size();
    log(difference.empty() ? "Checked: all " + std::to_string(slots) + (kept ? " slots are as planned" : " slots are as before")
                           : "WARNING: not everything is where it should be: " + difference);
    if (result.must_stop || !difference.empty()) {
        g_can_transfer = false;
        log("WARNING: moving is off until the game is started again. Restore your saves if an item is missing");
    }
}

// Writes to the log what distributing items between chests would do.
void log_plan(void* ecs, const uint8_t* action) {
    const auto snapshot = read_base(g_game, ecs, action);
    if (!snapshot.problem.empty()) {
        log("Chests: " + snapshot.problem);
        return;
    }
    if (!snapshot.opened_is_in_base) {
        for (const auto& raw : snapshot.chests) {
            log(now() + " Sorted a backpack or an ordinary chest #" + std::to_string(raw.id) + ", name: " +
                (!raw.name.empty()           ? "\"" + raw.name + "\""
                 : raw.name_problem.empty() ? "none"
                                            : raw.name_problem) +
                ". Open a magic chest to see the plan");
        }
        return;
    }
    // Built every time: both the file and the language can change in the game.
    const auto language = g_game_text.language();
    const auto names = ChestNames::build(read_names_csv(), g_rules, language,
                                         [](uint32_t id) { return g_game_text.find(id); });
    log("\n" + now() + " Language of the game: " + (language.empty() ? "unknown, using English names" : language));
    std::vector<Chest> chests;
    for (const auto& raw : snapshot.chests) {
        if (!raw.name_problem.empty()) log("Chest #" + std::to_string(raw.id) + ": " + raw.name_problem);
        Chest chest{raw.id, raw.name, names.groups_in(raw.name), {}, raw.accepts_deposits,
                    static_cast<uint32_t>(raw.cells.size()), {}};
        for (uint32_t slot = 0; slot < raw.cells.size(); ++slot) {
            const auto& stack = raw.cells[slot].stack;
            if (stack.item_id == 0) continue;
            const auto name = debug_name(stack.info);
            const auto category = stack.info ? stack.info[item_info::kCategory] : uint8_t{0xFF};
            // An item without a readable name must not land in "Everything else".
            const auto group = name.empty() ? kNoGroup : g_rules.place(name, category).group;
            chest.stacks.push_back({stack.item_id, stack.instance_id, stack.amount, max_stack(stack.info), group,
                                    std::string(name), g_rules.subgroup(name, category, group), g_rules.category(group), slot});
        }
        chests.push_back(std::move(chest));
    }
    if (g_options.assign) assign_groups(chests, g_rules, names, g_options, g_balance);
    const auto plan = plan_distribution(chests);
    log(describe(chests, plan, g_rules));
    if (g_options.move_items) {
        carry_out(ecs, action, snapshot.chests, plan);
    } else {
        log("Nothing was moved, this is only the plan");
    }
}

void sort_inventory_replacement(void* ecs, void* action) noexcept {
    g_game.sort_inventory(ecs, action);
    try {
        const std::lock_guard lock(g_mutex);
        reload_rules_if_changed();
        if (g_options.log_plan) log_plan(ecs, static_cast<const uint8_t*>(action));
    } catch (const std::exception&) {
        // The log is optional, the inventory is already sorted.
    }
}

void install_chest_log(uint8_t* module, uint8_t* sort_routine) {
    const auto missing = find_game_api(module, g_game);
    if (!missing.empty()) {
        log("Chest log is off, not recognised in this game version: " + missing);
        return;
    }
    log(redirect_call(g_game.sort_inventory_call, spare_code(sort_routine, 0),
                      reinterpret_cast<const void*>(&sort_inventory_replacement))
            ? "Chest log is ready"
            : "Chest log is off, could not patch memory");
    const auto unknown = find_transfer_api(module, g_transfer);
    g_can_transfer = unknown.empty();
    if (!g_can_transfer) log("Moving is off, not recognised in this game version: " + unknown);
}

void install(HMODULE self) {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(self, path, MAX_PATH);
    g_directory = fs::path(path).parent_path();
    start_log();

    uint8_t* target = nullptr;
    auto* const game = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    switch (find_sort_routine(game, target)) {
        case FindResult::NotFound:
            log("Sort routine not found: this game version is not supported, the mod is inactive");
            return;
        case FindResult::Ambiguous:
            log("Several sort routines match, the mod is inactive");
            return;
        case FindResult::Found:
            break;
    }
    reload_rules_if_changed();
    if (g_rules.size() == 0) log("No groups in chest-sorter.ini, using the game's order");
    if (!redirect(target, reinterpret_cast<const void*>(&sort_replacement))) {
        log("Could not patch memory");
        return;
    }
    log("Hook installed");
    install_chest_log(game, target);
    if (const auto missing = g_game_text.install(game, spare_code(target, 1)); !missing.empty()) {
        log("Texts of the game are not available, using English names: " + missing);
    }
}

}  // namespace

// The ASI loader calls this before the game's own code starts. Unlike DllMain
// it runs outside of the Windows loader lock.
extern "C" __declspec(dllexport) void InitializeASI() {
    static bool started = false;
    if (std::exchange(started, true)) return;
    try {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&InitializeASI), &self);
        install(self);
    } catch (const std::exception&) {
        // Never stop the game from starting.
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(module);
    return TRUE;
}
