#include <windows.h>

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base_chests.h"
#include "base_plan.h"
#include "chest_names.h"
#include "game_text.h"
#include "hook.h"
#include "plan.h"
#include "layout_store.h"
#include "rename.h"
#include "report.h"
#include "sorter.h"
#include "transfer.h"
#include "version.h"

namespace {

namespace fs = std::filesystem;

// Recursive: sorting a chest from inside of distribute comes back to sort_replacement.
std::recursive_mutex g_mutex;
// Only the follow-up sorts of confirmed magic chests use the grouping rules.
thread_local const InstanceQualities* g_magic_sort = nullptr;
struct MagicSortScope {
    const InstanceQualities* previous;
    explicit MagicSortScope(const InstanceQualities& values) : previous(std::exchange(g_magic_sort, &values)) {}
    ~MagicSortScope() { g_magic_sort = previous; }
};
fs::path g_directory;
fs::file_time_type g_config_time{};
Rules g_rules;
bool g_names_checked = false;
GameText g_game_text;
ChestOptions g_options;
Balance g_balance;
LayoutStore g_store;
Layout g_layout;
bool g_layout_saved = false;
std::map<uint32_t, std::pair<std::optional<ChestPosition>, size_t>> g_positions;
GameApi g_game{};
TransferApi g_transfer{};
bool g_can_transfer = false;
RenameApi g_rename{};
bool g_can_rename = false;

WaitingNames g_waiting;
bool g_ukrainian = false;  // the language of the last plan

std::string now() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char text[32];
    std::snprintf(text, sizeof text, "%04d-%02d-%02d %02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                  t.wSecond);
    return text;
}

#if MOD_DEV_BUILD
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

#else
void log(const std::string&) {}
void start_log() {}
#endif

// Picks up edits of the ini file while the game is running.
void reload_rules_if_changed() {
    const auto path = g_directory / "chest-sorter.ini";
    std::error_code error;
    const auto time = fs::last_write_time(path, error);
    if (error || time == g_config_time) return;
    std::ifstream file(path, std::ios::binary);
    if (!file) return;
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    g_layout.roles.clear();
    g_positions.clear();
    g_layout_saved = false;
    g_store.configure(g_directory / "chest-sorter-layouts", text);
    g_rules = Rules::parse(text);
    g_options = read_chest_options(text);
#if !MOD_DEV_BUILD
    // Keep the same INI and layout fingerprint across public and dev builds.
    g_options.log_plan = false;
    g_options.snapshot = false;
#endif
    g_balance = Balance::parse(text, g_rules);
    g_config_time = time;
    log("Loaded " + std::to_string(g_rules.size()) + " groups from chest-sorter.ini");
}

void sort_replacement(ItemStack* begin, ItemStack* end, bool) noexcept {
    if (!g_magic_sort) {
        sort_like_game(begin, end);
        return;
    }
    try {
        const std::lock_guard lock(g_mutex);
        if (!g_names_checked && begin != end) {
            g_names_checked = true;
            log(debug_name(begin->info).empty()
                    ? "WARNING: item names are unreadable, only @Category rules will work"
                    : "First sort: item names are readable");
        }
        if (g_rules.size() != 0) {
            sort_by_rules(begin, end, g_rules, *g_magic_sort);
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

void stop_moving(const std::string& reason, bool ukrainian) {
    g_can_transfer = false;
    log((ukrainian ? "УВАГА: щось пішло не за планом, перенесення вимкнене до перезапуску гри. Перевірте ящики, і якщо "
                     "чогось бракує, поверніть копію збереження. Причина: "
                   : "WARNING: something has not gone as planned, moving is off until the game is started again. Look into "
                     "the chests and restore your save if anything is missing. Reason: ") +
        reason);
}

// Lets the game carry out the plan and tells the player what has happened. Returns
// true if everything lies where the plan wants it.
bool move_items(void* ecs, const uint8_t* action, std::vector<RawChest>& raw, const std::vector<Chest>& chests,
                const Plan& plan, const ChestNames& names, bool ukrainian) {
    const auto say = [&](const char* in_ukrainian, const char* in_english) {
        return std::string(ukrainian ? in_ukrainian : in_english);
    };
    if (!g_can_transfer) {
        log(say("Перенесення вимкнене, причина вище в журналі", "Moving is off, see the messages above"));
        return false;
    }
    auto result = distribute(g_game, g_transfer, ecs, action, raw, plan);
    if (g_options.log_plan && (plan.moves.empty() || !result.moved.empty())) {
        log(report(chests, {result.moved, plan.no_space}, names, ukrainian, true));
    }
    if (result.must_stop) {
        stop_moving(result.problem, ukrainian);
    } else if (!result.problem.empty()) {
        log((result.moved.empty() ? say("Не вийшло перенести, усе лишилося як було. Причина: ",
                                        "Moving has not worked, everything is as before. Reason: ")
                                  : say("Перенесено не все, решту можна перенести наступним сортуванням. Причина: ",
                                        "Not everything was moved, sort again for the rest. Reason: ")) +
            result.problem);
    } else if (g_options.log_plan && !result.moved.empty()) {
        log(say("Перевірено: у ящиках усе, що має бути, нічого не зникло.",
                "Checked: the chests hold what they should, nothing is missing."));
    }
    if (result.must_stop || !result.problem.empty()) return false;
    auto& final_chests = result.moved.empty() ? raw : result.after;
    const auto check = finish_order(g_game, ecs, action, final_chests, g_rules, *g_magic_sort);
    if (!check.problem.empty()) {
        stop_moving(check.problem, ukrainian);
        return false;
    }
    if (g_options.log_plan) {
        for (auto id : check.retried) log("Retried slot order for chest #" + std::to_string(id));
        for (auto id : check.unresolved) log("WARNING: slot order still differs for chest #" + std::to_string(id));
        log(report_rarity(final_chests, *g_magic_sort));
    }
    return true;
}

void rename_later(const BaseSnapshot& snapshot, const std::vector<Chest>& chests, bool ukrainian, bool moved) {
    if (!g_can_rename) return;
    g_ukrainian = ukrainian;
    auto pending = names_to_give(chests, g_options);
    std::erase_if(pending, [&](const Rename& r) { return !snapshot.chests[r.number].name_problem.empty(); });
    for (auto& r : pending) {
        const auto& raw = snapshot.chests[r.number];
        r.expected_id = raw.name_id.value_or(0);
        r.position = LayoutStore::unique_position(snapshot.chests, r.number);
        r.capacity = raw.cells.size();
    }
    if (g_options.log_plan && moved && !pending.empty()) log("Deferring chest names for one server tick after transfer");
    g_waiting.put(snapshot.state, std::move(pending), WaitingNames::Clock::now(), moved);
}

// Gives the waiting names, right after the game has handled the names typed by players.
void rename_now(void* server) {
    const auto [reason, renames] = g_waiting.take(server);
    if (reason.empty() && renames.empty()) return;
    const std::lock_guard lock(g_mutex);
    auto result = reason.empty() ? rename_chests(g_rename, server, renames) : Renaming{reason};
    for (const auto& r : result.done) {
        if (!r.position || !g_store.record_name(*r.position, r.capacity, r.to))
            log("Could not record automatic label for chest #" + std::to_string(r.chest));
    }
    if (g_options.log_plan && result.superseded)
        log("Skipped names changed since planning: " + std::to_string(result.superseded));
    if (g_options.log_plan && !result.done.empty()) log(report_names(result.done, g_ukrainian));
    if (result.problem.empty() && !result.gone.empty()) {
        result.problem = "the game does not know " + std::to_string(result.gone.size()) + " of the chests";
    }
    if (result.problem.empty()) return;
    log((g_ukrainian ? "Не всі ящики отримали назви. Причина: " : "Not every chest has got its name. Reason: ") +
        result.problem);
    if (result.must_stop) {
        g_can_rename = false;
        log(g_ukrainian ? "Перейменування вимкнене до перезапуску гри" : "Renaming is off until the game is started again");
    }
}

void receive_replacement(void* server) noexcept {
    g_rename.receive(server);
    try {
        rename_now(server);
    } catch (const std::exception&) {
        // The chests keep the names they have.
    }
}

// Works out what belongs where in the chests of the base, moves it if the player
// wants this, and writes it to the log.
void distribute_items(void* ecs, const uint8_t* action) {
    auto snapshot = read_base(g_game, ecs, action);
    const auto language = g_game_text.language();
    const bool ukrainian = language == "uk-UA";
    if (!snapshot.problem.empty()) {
        log(now() + " Chests: " + snapshot.problem);
        return;
    }
    if (!snapshot.opened_is_in_base) {
        if (g_options.log_plan) {
            log(now() + (ukrainian ? " Посортовано рюкзак або звичайний ящик, інші ящики не чіпаємо"
                                   : " Sorted a backpack or an ordinary chest, the other chests are left alone"));
        }
        return;
    }
    // Built every time: both the file and the language can change in the game.
    const auto game_text = [](uint32_t id) { return g_game_text.find(id); };
    const auto names = ChestNames::build(read_names_csv(), g_rules, language, game_text);
    if (g_options.log_plan) {
        log("\n" + now() + (language.empty() ? " The language of the game is unknown, using English names" : ""));
    }
    for (const auto& raw : snapshot.chests) {
        if (!raw.name_problem.empty()) {
            log("Chest #" + std::to_string(raw.id) + ": " + raw.name_problem);
            return;  // An unreadable name might be a player label.
        }
        if (g_options.log_plan && raw.accepts_deposits && raw.position) {
            const auto& pos = *raw.position;
            log("Chest #" + std::to_string(raw.id) + " at " + std::to_string(pos[0]) + "," +
                std::to_string(pos[1]) + "," + std::to_string(pos[2]) + " name ID " +
                (raw.name_id ? std::to_string(*raw.name_id) : raw.name_problem.empty() ? "absent" : "unreadable"));
        }
    }
#if MOD_DEV_BUILD
    if (g_options.log_plan && g_options.snapshot) {
        std::ofstream file(g_directory / "chest-sorter.snapshot", std::ios::binary);
        file << bench_snapshot(snapshot.chests);
        file.close();
        if (!file) log("Cannot write chest-sorter.snapshot");
    }
#endif
    if (!g_can_transfer || g_rules.size() == 0) return;
    const auto qualities = read_item_qualities(g_game, ecs, action, snapshot.chests);
    const MagicSortScope magic_sort(qualities);
    if (const auto problem = tidy_chests(g_game, ecs, action, snapshot.chests, g_rules, qualities); !problem.empty()) {
        stop_moving(problem, ukrainian);
        return;
    }
    auto chests = make_chests(snapshot.chests, g_rules, names, game_text);
    for (size_t i = 0; i < chests.size(); ++i) {
        const auto& raw = snapshot.chests[i];
        chests[i].auto_named = LayoutStore::unique_position(snapshot.chests, i) && g_store.automatic_name(raw);
        if (g_options.log_plan && raw.accepts_deposits) {
            const auto label = chests[i].auto_command() ? "ECS AUTO" :
                               chests[i].auto_named ? (raw.name.empty() ? "mod (cleared)" : "mod") :
                               !raw.name_problem.empty() ? "unreadable" :
                               raw.name.empty() ? "unnamed" : "player or unknown";
            log("Chest #" + std::to_string(raw.id) + " label: " + label);
        }
    }
    const bool persist = g_options.assign && g_balance.stability > 0;
    if (persist) {
        decltype(g_positions) positions;
        for (const auto& c : snapshot.chests)
            if (c.accepts_deposits) positions.emplace(c.id, std::make_pair(c.position, c.cells.size()));
        if (positions != g_positions) {
            g_positions = std::move(positions);
            g_layout_saved = false;  // An imported layout still needs its position file.
            g_layout = g_store.restore(snapshot.chests, g_rules);
            if (g_options.log_plan && !g_layout.roles.empty()) log("Restored chest layout from disk");
        }
    }
    const auto plan = plan_base(chests, g_rules, names, g_options, g_balance, g_layout);
    // A name tells what lies in the chest, so it is given only after moving.
    if (move_items(ecs, action, snapshot.chests, chests, plan, names, ukrainian)) {
        if (persist) {
            Layout current;
            current.remember(chests);
            if (!g_layout_saved || current.roles != g_layout.roles) {
                g_layout = std::move(current);
                g_layout_saved = g_store.save(snapshot.chests, g_layout);
                if (g_options.log_plan)
                    log(g_layout_saved ? "Chest layout saved" : "Could not save chest layout. Keeping it in memory only.");
            }
        }
        rename_later(snapshot, chests, ukrainian, !plan.moves.empty());
    }
}

void sort_inventory_replacement(void* ecs, void* action) noexcept {
    g_game.sort_inventory(ecs, action);
    try {
        const std::lock_guard lock(g_mutex);
        reload_rules_if_changed();
        distribute_items(ecs, static_cast<const uint8_t*>(action));
    } catch (const std::exception&) {
        // The opened inventory is already sorted, a transaction is never left open.
    }
}

void install_chest_log(uint8_t* module, uint8_t* sort_routine) {
    const auto missing = find_game_api(module, g_game);
    if (!missing.empty()) {
        log("Chest log is off, not recognised in this game version: " + missing);
        return;
    }
    const bool installed = redirect_call(g_game.sort_inventory_call, spare_code(sort_routine, 0),
                                         reinterpret_cast<const void*>(&sort_inventory_replacement));
    log(installed ? "Chest log is ready" : "Chest log is off, could not patch memory");
    const auto unknown = find_transfer_api(module, g_transfer);
    g_can_transfer = unknown.empty();
    if (!g_can_transfer) log("Moving is off, not recognised in this game version: " + unknown);
    const auto unnamed = find_rename_api(module, g_game, g_rename);
    g_can_rename = unnamed.empty() && redirect_call(g_rename.receive_call, spare_code(sort_routine, 2),
                                                    reinterpret_cast<const void*>(&receive_replacement));
    if (!g_can_rename) {
        log("Renaming is off, " + (unnamed.empty() ? "could not patch memory" : "not recognised in this game version: " + unnamed));
    }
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
