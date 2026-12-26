#include "game_text.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string_view>

#include "hook.h"
#include "scan.h"

namespace {

// Offsets inside the game's LocaPool.
constexpr size_t kMagic = 0x18;
constexpr size_t kLanguage = 0xD8;
constexpr uint32_t kMagicValue = 0x69691905;
constexpr uint64_t kMaxLength = 256;

using CreatePool = void* (*)(void*, void*, void*, uint32_t, uint32_t);
struct Found {
    uint8_t error;
    uint8_t padding[7];
    const char* text;
    uint64_t length;
};
using FindText = Found* (*)(Found* out, void* pool, uint32_t id);

CreatePool g_create_pool = nullptr;
FindText g_find_text = nullptr;
std::atomic<void*> g_pool = nullptr;

// keen::LanguageId.
constexpr std::array<std::string_view, 35> kLanguages = {
    "",      "en-US", "en-GB",  "de-DE", "nl-NL", "fr-FR", "it-IT", "es-ES", "es-MX", "ru-RU", "pl-PL", "ja-JP",
    "id-ID", "ko-KR", "ms-MY",  "pt-PT", "pt-BR", "th-TH", "tr-TR", "vi-VN", "zh-CN", "zh-TW", "fr-CA", "es-419",
    "bg-BG", "cs-CZ", "da-DK",  "fi-FI", "el-GR", "hu-HU", "no-NO", "nb-NO", "ro-RO", "sv-SE", "uk-UA"};

void* create_pool_replacement(void* allocator, void* resources, void* id, uint32_t language, uint32_t extra) {
    void* const pool = g_create_pool(allocator, resources, id, language, extra);
    g_pool = pool;
    return pool;
}

bool read_language(const void* pool, uint32_t& language) noexcept {
    __try {
        uint32_t magic;
        std::memcpy(&magic, static_cast<const uint8_t*>(pool) + kMagic, sizeof magic);
        std::memcpy(&language, static_cast<const uint8_t*>(pool) + kLanguage, sizeof language);
        return magic == kMagicValue;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint64_t read_text(void* pool, uint32_t id, char* buffer) noexcept {
    __try {
        Found found{};
        g_find_text(&found, pool, id);
        if (found.error || !found.text || found.length > kMaxLength) return 0;
        std::memcpy(buffer, found.text, static_cast<size_t>(found.length));
        return found.length;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

constexpr std::string_view kCreatePool =
    "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 56 41 57 48 83 EC 70 48 8B 01 45 8B F1 4D 8B F8 C6 44 24 "
    "20 00 48 8B EA 41 B1 08 BA 28 01 00 00 41 B8 08 00 00 00 48 8B F1 FF 50 08 33 FF 48 8B D8";
// There is a similar function that reads only the English drafts of the
// developers. This one asks for the language of the player first.
constexpr std::string_view kFindText =
    "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 30 33 FF 48 8B F2 48 8B D9 45 85 C0 75 21 48 89 79 08 48 8B C1 48 "
    "89 79 10 89 79 04 C6 01 12 48 8B 5C 24 48 48 8B 74 24 50 48 83 C4 30 5F C3 44 3B 42 18 75 24 0F 10 05 ?? ?? "
    "?? ?? 89 79 04 48 8B C3 40 88 39 0F 11 41 08 48 8B 5C 24 48 48 8B 74 24 50 48 83 C4 30 5F C3 48 81 C2 E0 00 "
    "00 00 48 89 6C 24 40 48 89 7C 24 20 48 89 7C 24 28 48 39 7A 20 74 0E 48 8D 4C 24 20 E8 ?? ?? ?? ?? 84 C0 75 "
    "38 48 8D 6E 40 39 BE D8 00 00 00 75 11 48 8B D5 48 8D 4C 24 20 E8 ?? ?? ?? ?? 84 C0 75 1B 48 8D 96 90 00 00 "
    "00 48 39 7A 20 74 1F 48 8D 4C 24 20 E8 ?? ?? ?? ?? 84 C0 74 11 0F 10 44 24 20 89 7B 04 40 88 3B 0F 11 43 08 "
    "EB 43 48 39 7D 20 75 10";

}  // namespace

std::string GameText::install(uint8_t* module, uint8_t* spare) {
    const auto create = find_pattern(module, kCreatePool);
    const auto find = find_pattern(module, kFindText);
    if (create.size() != 1) return "text pool (" + std::to_string(create.size()) + ")";
    if (find.size() != 1) return "text lookup (" + std::to_string(find.size()) + ")";
    const auto calls = find_calls(module, create.front());
    if (calls.size() != 1) return "text pool calls (" + std::to_string(calls.size()) + ")";
    g_create_pool = reinterpret_cast<CreatePool>(create.front());
    g_find_text = reinterpret_cast<FindText>(find.front());
    return redirect_call(calls.front(), spare, reinterpret_cast<const void*>(&create_pool_replacement))
               ? ""
               : "could not patch memory";
}

std::string GameText::find(uint32_t id) const {
    void* const pool = g_pool;
    uint32_t language = 0;
    if (!pool || !g_find_text || !read_language(pool, language)) return {};
    char buffer[kMaxLength];
    const auto length = read_text(pool, id, buffer);
    std::string text(buffer, static_cast<size_t>(length));
    // Some texts contain a no-break space, players type an ordinary one.
    for (size_t at; (at = text.find("\xC2\xA0")) != text.npos;) text.replace(at, 2, " ");
    return text;
}

std::string GameText::language() const {
    void* const pool = g_pool;
    uint32_t language = 0;
    if (!pool || !read_language(pool, language) || language >= kLanguages.size()) return {};
    return std::string(kLanguages[language]);
}

void GameText::use_pool(void* pool) { g_pool = pool; }
