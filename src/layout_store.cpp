#include "layout_store.h"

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

    Base(const fs::path& directory, const std::vector<RawChest>& raw, uint64_t settings, bool seed = false) {
        if (directory.empty()) return;
        for (const auto& c : raw) {
            if (!c.accepts_deposits || c.cells.empty()) continue;
            std::ostringstream identity;
            if (seed) {
                std::set<uint32_t> items;
                for (const auto& cell : c.cells)
                    if (cell.stack.item_id) items.insert(cell.stack.item_id);
                identity << "items";
                for (const auto item : items) identity << ' ' << item;
            } else {
                if (!c.position) return;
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
}  // namespace

void LayoutStore::configure(const fs::path& directory, std::string_view ini) {
    directory_ = directory;
    settings_ = fingerprint(ini);
}

Layout LayoutStore::restore(const std::vector<RawChest>& raw, const Rules& rules) const {
    Base base(directory_, raw, settings_);
    if (base.path.empty()) return {};
    std::error_code ec;
    if (!fs::exists(base.path, ec) && !ec && fs::exists(directory_ / "import.layout", ec)) {
        base = Base(directory_, raw, settings_, true);
        if (base.path.empty()) return {};
    }
    const auto text = read_layout(base.path);
    if (!text.starts_with(base.header)) return {};
    const auto end = text.rfind('#');
    if (end == text.npos || end < base.header.size() ||
        text.substr(end + 1) != std::to_string(fingerprint(std::string_view(text).substr(0, end)))) return {};
    std::istringstream input(text.substr(base.header.size(), end - base.header.size()));
    Layout result;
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
    if (read_layout(base.path) == text) return true;
    std::error_code ec;
    fs::create_directories(base.path.parent_path(), ec);
    if (ec) return false;
    auto temp = base.path;
    temp += ".tmp";
    if (fs::exists(temp, ec) && !fs::is_regular_file(temp, ec)) return false;
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file << text;
    file.close();
    if (file) {
        fs::rename(temp, base.path, ec);
        if (!ec) return true;
    }
    fs::remove(temp, ec);
    return false;
}

bool LayoutStore::save(const std::vector<RawChest>& raw, const Layout& layout) const {
    return write_layout(Base(directory_, raw, settings_), layout);
}

bool LayoutStore::export_seed(const std::vector<RawChest>& raw, const Layout& layout) const {
    return write_layout(Base(directory_, raw, settings_, true), layout);
}
