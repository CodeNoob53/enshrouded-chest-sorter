#include "rename.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <utility>

#include "scan.h"

namespace {

namespace server {
constexpr size_t kPlayerStrings = 0x58;
constexpr size_t kWorld = 0x1D0;
constexpr size_t kState = 0x1D8;  // the play state, a separate object
}  // namespace server

// Never apply an old batch after a long stall or a world change.
constexpr auto kTooOld = std::chrono::seconds(5);

// The table has room for 1024 different texts. If it is full, the game lets go of
// the old text before it notices that, so stop a little earlier.
constexpr size_t kTextCount = 0x200;
constexpr uint32_t kMaxTexts = 1000;
constexpr size_t kMaxNameSize = 256;  // bytes in the message of the game

enum class Result { kDone, kGone, kSuperseded, kTableIsFull, kRefused, kNotKept, kCrashed };

struct TextId {
    uint8_t error;
    uint8_t padding[7];
    uint64_t id;
};

struct FoundText {
    uint8_t error;
    uint8_t padding[7];
    const char* text;
    uint64_t length;
};

// The same steps as in the message handler of the game, then a look at the result.
// __try cannot live next to C++ objects, so this takes plain memory.
Result set_name(const RenameApi& api, const uint8_t* state, uint32_t chest, const char* name, size_t size,
                const uint64_t* expected_id) noexcept {
    __try {
        void *strings, *world;
        std::memcpy(&strings, state + server::kPlayerStrings, sizeof strings);
        std::memcpy(&world, state + server::kWorld, sizeof world);
        uint32_t texts;
        std::memcpy(&texts, static_cast<const uint8_t*>(strings) + kTextCount, sizeof texts);
        if (texts >= kMaxTexts) return Result::kTableIsFull;

        Component current{};
        api.component(&current, world, api.name_type, chest);
        if (current.data && current.size < sizeof(uint64_t)) return Result::kNotKept;
        const auto old_id = current.data ? *static_cast<const uint64_t*>(current.data) : 0;
        if (expected_id && *expected_id != old_id) return Result::kSuperseded;
        const RenameApi::Text text{name, size};
        TextId given{};
        api.set_text(&given, strings, old_id, &text);
        if (given.error) return Result::kRefused;
        if (current.data) {
            *static_cast<uint64_t*>(current.data) = given.id;
            // The string table alone cannot tell us what the entity points to.
            Component check{};
            api.component(&check, world, api.name_type, chest);
            if (!check.data || check.size < sizeof(uint64_t) || *static_cast<const uint64_t*>(check.data) != given.id)
                return Result::kNotKept;
        } else {
            const RenameApi::Text value{&given.id, sizeof given.id};
            if (!api.add_component(world, chest, api.name_type, &value)) return Result::kGone;
        }

        if (size == 0) return given.id == 0 ? Result::kDone : Result::kNotKept;
        FoundText found{};
        api.find_text(&found, strings, given.id);
        return !found.error && found.length == size && std::memcmp(found.text, name, size) == 0 ? Result::kDone
                                                                                               : Result::kNotKept;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return Result::kCrashed;
    }
}

bool owns(const void* server, const void* state) noexcept {
    __try {
        const void* owned;
        std::memcpy(&owned, static_cast<const uint8_t*>(server) + server::kState, sizeof owned);
        return state && owned == state;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* describe(Result result) {
    switch (result) {
        case Result::kTableIsFull: return "the game has too many different names already";
        case Result::kRefused: return "the game did not accept the name";
        case Result::kNotKept: return "the chest did not keep the name";
        default: return "the game reported a memory error";
    }
}

// Fits the message of the game and does not cut a letter in two.
std::string fitting(std::string name) {
    std::replace_if(name.begin(), name.end(), [](char c) { return static_cast<uint8_t>(c) < 0x20; }, ' ');
    if (name.size() <= kMaxNameSize) return name;
    size_t size = kMaxNameSize;
    while (size > 0 && (static_cast<uint8_t>(name[size]) & 0xC0) == 0x80) --size;
    name.resize(size);
    return name;
}

// The start of the function that handles the messages of the players.
constexpr std::string_view kReceive =
    "40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 98 F9 FF FF 48 81 EC 68 07 00 00 4C 8B F9 48 8B 49 30 E8 "
    "?? ?? ?? ?? 49 8B 57 10 48 8D 85 B8 00 00 00";
// The part of it that gives a name to an entity. All other functions are taken from
// its calls.
constexpr std::string_view kSetName =
    "44 8B 8D 00 01 00 00 48 8D 4D 08 44 8B 05 ?? ?? ?? ?? 49 8B 97 D0 01 00 00 E8 ?? ?? ?? ?? 48 8B 18 48 85 DB "
    "75 09 33 C9 8B D9 44 8B C1 EB 03 4C 8B 03 49 8B 57 58 48 8D 85 08 01 00 00 48 89 45 70 4C 8D 4D 70 8B 85 04 "
    "01 00 00 48 8D 4D 30 48 89 45 78 E8 ?? ?? ?? ?? 80 7D 30 00 75 53 48 8B 45 38 48 85 DB 74 0A 48 89 03 33 DB "
    "E9 ?? ?? ?? ?? 44 8B 05 ?? ?? ?? ?? 4C 8D 8D 80 00 00 00 8B 95 00 01 00 00 49 8B 8F D0 01 00 00 48 89 85 B0 "
    "06 00 00 48 8D 85 B0 06 00 00 48 89 85 80 00 00 00 48 C7 85 88 00 00 00 08 00 00 00 E8 ?? ?? ?? ??";
constexpr size_t kTypeAt = 0x0B, kTypeAgainAt = 0x71;  // mov r8d, [rip+...]
constexpr size_t kComponentAt = 0x19, kSetTextAt = 0x53, kAddComponentAt = 0xAC;
constexpr ptrdiff_t kReceiveSize = 0xD08;
// The table of texts: names of 256 bytes, FNV-1a as the id.
constexpr std::string_view kSetText =
    "48 89 5C 24 10 55 56 57 41 54 41 57 48 83 EC 30 4D 8B 59 08 45 33 E4 49 8B 39 4D 8B F9 48 8B EA 48 8B F1 48 "
    "BB 25 23 22 84 E4 9C F2 CB";
// Creates the play state and keeps it at +1D8h of the server.
constexpr std::string_view kKeepState = "E8 ?? ?? ?? ?? 48 89 87 D8 01 00 00 48 8D 8F C8 18 00 00";
constexpr std::string_view kCountTexts = "81 BA 00 02 00 00 00 04 00 00";  // cmp [rdx+200h], 400h

// Where an instruction leads that ends with a 32-bit offset.
uint8_t* follow(uint8_t* instruction, size_t size) {
    int32_t offset;
    std::memcpy(&offset, instruction + size - sizeof offset, sizeof offset);
    return instruction + size + offset;
}

}  // namespace

std::string find_rename_api(uint8_t* module, const GameApi& game, RenameApi& api) {
    api = {};
    const auto receive = find_pattern(module, kReceive), set_name = find_pattern(module, kSetName),
               set_text = find_pattern(module, kSetText);
    if (receive.size() != 1) return "messages of players (" + std::to_string(receive.size()) + ")";
    if (set_name.size() != 1) return "naming of chests (" + std::to_string(set_name.size()) + ")";
    if (set_text.size() != 1) return "table of texts (" + std::to_string(set_text.size()) + ")";
    if (find_pattern(module, kCountTexts).empty()) return "size of the table of texts";
    if (find_pattern(module, kKeepState).size() != 1) return "state of the server";
    auto* const code = set_name.front();
    if (code < receive.front() || code - receive.front() >= kReceiveSize) return "naming of chests is elsewhere";
    if (follow(code + kSetTextAt, 5) != set_text.front()) return "naming of chests uses another table";
    const auto calls = find_calls(module, receive.front());
    if (calls.size() != 1) return "calls for messages of players (" + std::to_string(calls.size()) + ")";
    auto* const type = follow(code + kTypeAt, 7);
    if (type != follow(code + kTypeAgainAt, 7)) return "type of a name";
    if (!game.player_string) return "player string";

    std::memcpy(&api.name_type, type, sizeof api.name_type);
    api.receive = reinterpret_cast<decltype(api.receive)>(receive.front());
    api.component = reinterpret_cast<decltype(api.component)>(follow(code + kComponentAt, 5));
    api.set_text = reinterpret_cast<decltype(api.set_text)>(set_text.front());
    api.add_component = reinterpret_cast<decltype(api.add_component)>(follow(code + kAddComponentAt, 5));
    api.find_text = game.player_string;
    api.receive_call = calls.front();
    return {};
}

std::vector<Rename> names_to_give(const std::vector<Chest>& chests, const ChestOptions& options) {
    std::vector<Rename> renames;
    if (!options.rename_chests) return renames;
    for (size_t i = 0; i < chests.size(); ++i) {
        const auto& chest = chests[i];
        if (!chest.accepts_deposits || !(chest.assigned || chest.spare)) continue;
        if (!options.rename_my_names && !chest.name.empty()) continue;
        auto name = fitting(chest.suggested_name);
        if (name != chest.name) renames.push_back({i, chest.id, chest.name, std::move(name)});
    }
    return renames;
}

Renaming rename_chests(const RenameApi& api, void* server, std::span<const Rename> renames) {
    Renaming renaming;
    for (const auto& rename : renames) {
        const auto result = set_name(api, static_cast<const uint8_t*>(server), rename.chest, rename.to.data(),
                                     rename.to.size(), rename.expected_id ? &*rename.expected_id : nullptr);
        if (result == Result::kSuperseded) {
            ++renaming.superseded;
            continue;
        }
        // If somebody has just taken a chest away, the others still get their names.
        if (result == Result::kDone || result == Result::kGone) {
            (result == Result::kDone ? renaming.done : renaming.gone).push_back(rename);
            continue;
        }
        renaming.problem = describe(result);
        renaming.must_stop = result != Result::kTableIsFull;
        break;
    }
    return renaming;
}

void WaitingNames::put(const void* state, std::vector<Rename> renames, Clock::time_point now, bool after_transfer) {
    const std::lock_guard lock(mutex_);
    renames_ = std::move(renames);
    state_ = state;
    time_ = now;
    // Affected saves still referenced the old text after transfers. Separate
    // the writes by one server tick without blocking the message handler.
    skip_tick_ = after_transfer;
}

WaitingNames::Taken WaitingNames::take(const void* server, Clock::time_point now) {
    const std::lock_guard lock(mutex_);
    if (renames_.empty()) return {};
    const bool same_world = owns(server, state_);
    if (!same_world || now - time_ > kTooOld) {
        renames_.clear();
        return {same_world ? "the server was busy for too long" : "the names belong to another world", {}};
    }
    if (std::exchange(skip_tick_, false)) return {};
    return {{}, std::exchange(renames_, {})};
}
