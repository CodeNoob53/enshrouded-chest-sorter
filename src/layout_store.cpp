#include "layout_store.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace {
namespace fs = std::filesystem;
constexpr size_t kMaxBytes = 1024 * 1024;

// Stable FNV-1a for filenames and accidental corruption. Always compare
// the actual positions and capacities too.
uint64_t fingerprint(std::string_view text) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char c : text) h = (h ^ c) * 1099511628211ULL;
    return h;
}

struct Base {
    std::map<std::string, const RawChest*> boxes;
    std::string header;
    fs::path path;

    Base(const fs::path& directory, const std::vector<RawChest>& raw, uint64_t settings, bool seed = false,
         bool skip_empty = false) {
        if (directory.empty()) return;
        std::set<ChestPosition> positions;
        for (const auto& c : raw) {
            if (!c.accepts_deposits || c.cells.empty()) continue;
            if (skip_empty && c.name.empty() && c.name_problem.empty() &&
                std::none_of(c.cells.begin(), c.cells.end(), [](const auto& cell) { return cell.stack.item_id; }))
                continue;
            std::ostringstream identity;
            if (seed) {
                std::set<uint32_t> items;
                for (const auto& cell : c.cells)
                    if (cell.stack.item_id) items.insert(cell.stack.item_id);
                identity << "items";
                for (const auto item : items) identity << ' ' << item;
            } else {
                if (!c.position || !positions.insert(*c.position).second) return;
                for (const auto axis : *c.position) identity << ' ' << axis;
            }
            identity << " slots " << c.cells.size();
            if (!boxes.emplace(identity.str(), &c).second) return;
        }
        if (boxes.empty()) return;
        std::ostringstream key;
        for (const auto& box : boxes) key << box.first << '\n';
        path = directory / (seed ? "import.layout" : std::to_string(fingerprint(key.str())) + ".layout");
        header = "chest-layout-v1 " + std::to_string(settings) + "\n" + key.str();
    }
};

std::string read_layout(const fs::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const auto size = static_cast<std::streamoff>(file.tellg());
    if (size <= 0 || size > static_cast<std::streamoff>(kMaxBytes)) return {};
    std::string text(static_cast<size_t>(size), '\0');
    if (!file.seekg(0).read(text.data(), size)) return {};
    return text;
}

Layout decode(const Base& base, const std::string& text, const Rules& rules) {
    Layout result;
    if (!text.starts_with(base.header)) return {};
    const auto end = text.rfind('#');
    if (end == text.npos || end < base.header.size() ||
        text.substr(end + 1) != std::to_string(fingerprint(std::string_view(text).substr(0, end)))) return {};
    std::istringstream input(text.substr(base.header.size(), end - base.header.size()));
    for (const auto& [pos, c] : base.boxes) {
        Layout::Role role{static_cast<uint32_t>(c->cells.size()), 0, {}};
        size_t count;
        if (!(input >> role.item >> count) || count > rules.total() || (role.item && count != 1)) return {};
        for (size_t j = 0; j < count; ++j) {
            uint32_t group;
            if (!(input >> group) || group >= rules.total()) return {};
            role.groups.push_back(group);
        }
        if (!result.roles.emplace(c->id, std::move(role)).second) return {};
    }
    if (!(input >> std::ws).eof()) return {};
    return result;
}

// A v1 filename includes capacities. Only on a cache miss, look for the
// most recent valid predecessor with the same settings and exact positions.
// Rebuild its header in canonical order and bind roles to today's IDs and sizes.
Layout before_upgrade(const Base& current, const Rules& rules) {
    const auto prefix = current.header.substr(0, current.header.find('\n') + 1);
    std::error_code ec;
    fs::file_time_type newest = fs::file_time_type::min();
    Layout best;
    for (fs::directory_iterator it(current.path.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        const auto& path = it->path();
        if (path.extension() != ".layout" || path.filename() == "import.layout") continue;
        std::error_code error;
        if (!it->is_regular_file(error)) continue;
        const auto time = it->last_write_time(error);
        if (error || time < newest) continue;
        const auto text = read_layout(path);
        if (!text.starts_with(prefix)) continue;
        std::istringstream input(text.substr(prefix.size()));
        std::string key;
        bool grew = false;
        size_t matched = 0;
        for (const auto& [identity, chest] : current.boxes) {
            std::string line;
            const auto position = identity.substr(0, identity.rfind(' ') + 1);
            if (!std::getline(input, line) || !line.starts_with(position)) break;
            size_t slots = 0;
            const auto stop = line.data() + line.size();
            const auto parsed = std::from_chars(line.data() + position.size(), stop, slots);
            if (parsed.ec != std::errc{} || parsed.ptr != stop || !slots || slots > chest->cells.size()) break;
            grew |= slots < chest->cells.size();
            key += line + "\n";
            ++matched;
        }
        if (!grew || matched != current.boxes.size() ||
            path.filename() != std::to_string(fingerprint(key)) + ".layout") continue;
        Base previous = current;
        previous.header = prefix + key;
        auto candidate = decode(previous, text, rules);
        if (candidate.roles.empty()) continue;
        best = std::move(candidate);
        newest = time;
    }
    return best;
}
}  // namespace

void LayoutStore::configure(const fs::path& directory, std::string_view ini) {
    directory_ = directory;
    settings_ = fingerprint(ini);
}

Layout LayoutStore::restore(const std::vector<RawChest>& raw, const Rules& rules) const {
    Base base(directory_, raw, settings_);
    if (base.path.empty()) return {};
    std::error_code ec;
    if (fs::exists(base.path, ec)) return decode(base, read_layout(base.path), rules);
    if (ec) return {};

    // A matching full base takes precedence over dropping empty chests.
    auto upgraded = before_upgrade(base, rules);
    if (!upgraded.roles.empty()) return upgraded;

    // Empty additions may coincide with upgrades of the existing chests.
    const Base occupied(directory_, raw, settings_, false, true);
    if (!occupied.path.empty() && occupied.boxes.size() < base.boxes.size()) {
        const bool exact = fs::exists(occupied.path, ec);
        if (ec) return {};
        auto result = exact ? decode(occupied, read_layout(occupied.path), rules) : before_upgrade(occupied, rules);
        if (!result.roles.empty()) {
            for (const auto& [pos, c] : base.boxes) {
                if (!occupied.boxes.contains(pos) &&
                    !result.roles.emplace(c->id, Layout::Role{static_cast<uint32_t>(c->cells.size()), 0, {}}).second)
                    return {};
            }
            return result;
        }
        if (exact) return {};
    }
    if (!fs::exists(directory_ / "import.layout", ec)) return {};
    const Base seed(directory_, raw, settings_, true);
    return seed.path.empty() ? Layout{} : decode(seed, read_layout(seed.path), rules);
}

static bool write_data(const fs::path& path, std::string_view text) {
    if (read_layout(path) == text) return true;
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    auto temp = path;
    temp += ".tmp";
    if (fs::exists(temp, ec) && !fs::is_regular_file(temp, ec)) return false;
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file << text;
    file.close();
    if (file) {
        fs::rename(temp, path, ec);
        if (!ec) return true;
    }
    fs::remove(temp, ec);
    return false;
}

static bool write_layout(const Base& base, const Layout& layout) {
    if (base.path.empty() || base.boxes.size() != layout.roles.size()) return false;
    std::ostringstream output;
    output << base.header;
    for (const auto& [pos, c] : base.boxes) {
        const auto it = layout.roles.find(c->id);
        if (it == layout.roles.end() || it->second.slots != c->cells.size()) return false;
        const auto& role = it->second;
        output << role.item << ' ' << role.groups.size();
        for (const auto g : role.groups) output << ' ' << g;
        output << '\n';
    }
    auto text = output.str();
    text += "#" + std::to_string(fingerprint(text));
    if (text.size() > kMaxBytes) return false;
    return write_data(base.path, text);
}

bool LayoutStore::save(const std::vector<RawChest>& raw, const Layout& layout) const {
    return write_layout(Base(directory_, raw, settings_), layout);
}

bool LayoutStore::export_seed(const std::vector<RawChest>& raw, const Layout& layout) const {
    return write_layout(Base(directory_, raw, settings_, true), layout);
}

std::optional<ChestPosition> LayoutStore::unique_position(const std::vector<RawChest>& raw, size_t index) {
    const auto& pos = raw[index].position;
    if (!pos || std::count_if(raw.begin(), raw.end(), [&](const auto& c) { return c.position == pos; }) != 1)
        return std::nullopt;
    return pos;
}

namespace {
std::string name_key(const ChestPosition& position) {
    std::string key = "chest-name-v1";
    for (const auto axis : position) key += " " + std::to_string(axis);
    return key + "\n";
}

std::string name_record(const std::string& key, size_t capacity, std::string_view label) {
    return key + std::to_string(capacity) + " " + std::to_string(label.size()) + "\n" + std::string(label);
}
}  // namespace

bool LayoutStore::record_name(const ChestPosition& position, size_t capacity, std::string_view label) const {
    if (directory_.empty() || !capacity || label.size() > 256) return false;
    const auto key = name_key(position);
    return write_data(directory_ / (std::to_string(fingerprint(key)) + ".name"), name_record(key, capacity, label));
}

bool LayoutStore::automatic_name(const RawChest& chest) const {
    if (directory_.empty() || !chest.position || chest.cells.empty() || !chest.name_problem.empty()) return false;
    const auto key = name_key(*chest.position);
    const auto path = directory_ / (std::to_string(fingerprint(key)) + ".name");
    const auto saved = read_layout(path);
    if (!saved.starts_with(key)) return false;
    // A confirmed automatic clear (mixed contents) is a valid managed state.
    // It matches only an empty name, never a subsequent player label.
    if (saved == name_record(key, chest.cells.size(), chest.name)) return true;

    // Upgrading a chest can replace its entity while keeping the label
    // and position. Validate the entire old record before migrating it.
    size_t old_slots = 0;
    const auto parsed = std::from_chars(saved.data() + key.size(), saved.data() + saved.size(), old_slots);
    if (parsed.ec == std::errc{} && old_slots && old_slots < chest.cells.size() &&
        saved == name_record(key, old_slots, chest.name)) {
        record_name(*chest.position, chest.cells.size(), chest.name);
        return true;
    }

    // An observed edit revokes the previous label even if the player later
    // types it again. Keep this distinct from a zero-length automatic label.
    const auto revoked = key + "revoked\n";
    if (saved != revoked) write_data(path, revoked);
    return false;
}
