#include <windows.h>

#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>

#include "hook.h"
#include "sorter.h"
#include "version.h"

namespace {

namespace fs = std::filesystem;

std::mutex g_mutex;
fs::path g_directory;
fs::file_time_type g_config_time{};
Rules g_rules;
bool g_names_checked = false;

void log(const std::string& text, bool truncate = false) {
    std::ofstream file(g_directory / "chest-sorter.log", truncate ? std::ios::trunc : std::ios::app);
    file << text << '\n';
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

void install(HMODULE self) {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(self, path, MAX_PATH);
    g_directory = fs::path(path).parent_path();
    log("Enshrouded Chest Sorter " MOD_VERSION "+" MOD_COMMIT, true);

    uint8_t* target = nullptr;
    switch (find_sort_routine(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr)), target)) {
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
    log(redirect(target, reinterpret_cast<const void*>(&sort_replacement)) ? "Hook installed"
                                                                           : "Could not patch memory");
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        try {
            install(module);
        } catch (const std::exception&) {
            // Never stop the game from starting.
        }
    }
    return TRUE;
}
