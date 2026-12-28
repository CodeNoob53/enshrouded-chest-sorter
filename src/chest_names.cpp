#include "chest_names.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>

#include "ini.h"

namespace {

// Trimmed lower-case UTF-16, so that Cyrillic names compare too.
std::wstring fold(std::string_view text) {
    text = trim(text);
    if (text.empty()) return {};
    const int size = static_cast<int>(text.size());
    std::wstring wide(text.size(), L'\0');
    wide.resize(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, wide.data(), size)));
    if (!wide.empty()) CharLowerBuffW(wide.data(), static_cast<DWORD>(wide.size()));
    return wide;
}

constexpr std::string_view kSeparators = ",;/+";

// "pt_BR" and "PT-br" are the same language.
std::string normalized(std::string_view language) {
    std::string result(trim(language));
    for (auto& c : result) c = c == '_' ? '-' : c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    return result;
}

// The column "pt-br" is better for Brazilian Portuguese than the column "pt".
size_t find_column(const std::vector<std::string>& header, std::string_view language) {
    const auto wanted = normalized(language);
    size_t found = 0;
    for (size_t i = 1; i < header.size(); ++i) {
        const auto column = normalized(header[i]);
        if (column == wanted) return i;
        if (!column.empty() && column == wanted.substr(0, wanted.find('-'))) found = i;
    }
    return found;
}

}  // namespace

std::vector<std::vector<std::string>> parse_csv(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    const auto first_line = text.substr(0, text.find('\n'));
    char separator = ',';
    for (const char c : {';', '\t'}) {
        if (std::count(first_line.begin(), first_line.end(), c) >
            std::count(first_line.begin(), first_line.end(), separator)) {
            separator = c;
        }
    }
    std::vector<std::vector<std::string>> rows(1, {std::string()});
    bool quoted = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        auto& cell = rows.back().back();
        if (quoted) {
            if (c != '"') {
                cell += c;
            } else if (i + 1 < text.size() && text[i + 1] == '"') {
                cell += c;
                ++i;
            } else {
                quoted = false;
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == separator) {
            rows.back().emplace_back();
        } else if (c == '\n') {
            rows.push_back({std::string()});
        } else if (c != '\r') {
            cell += c;
        }
    }
    return rows;
}

ChestNames ChestNames::build(std::string_view csv, const Rules& rules, std::string_view language,
                             const GameText& game_text) {
    const auto rows = parse_csv(csv);
    const auto text_column = find_column(rows[0], "game text");
    const auto english = find_column(rows[0], "en");
    const auto own = find_column(rows[0], language);

    ChestNames names;
    for (uint32_t g = 0; g < rules.total(); ++g) {
        const std::string key(rules.group_name(g));
        names.aliases_.emplace_back(fold(key), g);
        const auto row = std::find_if(rows.begin() + 1, rows.end(),
                                      [&](const auto& cells) { return fold(cells[0]) == fold(key); });
        const auto cell = [&](size_t column) {
            return row != rows.end() && column != 0 && column < row->size() ? std::string(trim((*row)[column]))
                                                                            : std::string();
        };
        std::vector<std::string> choices = {cell(own)};
        if (const auto id = std::strtoul(cell(text_column).c_str(), nullptr, 0)) {
            choices.push_back(std::string(trim(game_text(static_cast<uint32_t>(id)))));
        }
        choices.push_back(cell(english));
        choices.push_back(key);

        // The name must lead back to this group, so no separators and no name
        // that another group already has.
        for (const auto& choice : choices) {
            if (choice.empty() || choice.find_first_of(kSeparators) != choice.npos) continue;
            const auto same = [&](const auto& other) { return fold(other) == fold(choice); };
            if (std::any_of(names.display_.begin(), names.display_.end(), same)) continue;
            names.display_.push_back(choice);
            break;
        }
        if (names.display_.size() == g) names.display_.push_back(key);
    }
    // Names in the other languages of the table are understood too, unless a
    // name in use means something else.
    const auto add = [&](const std::string& name, uint32_t group) {
        const auto alias = fold(name);
        const bool taken = std::any_of(names.aliases_.begin(), names.aliases_.end(),
                                       [&](const auto& known) { return known.first == alias; });
        if (!alias.empty() && !taken) names.aliases_.emplace_back(alias, group);
    };
    for (uint32_t g = 0; g < rules.total(); ++g) add(names.display_[g], g);
    for (size_t r = 1; r < rows.size(); ++r) {
        for (uint32_t g = 0; g < rules.total(); ++g) {
            if (fold(rules.group_name(g)) != fold(rows[r][0])) continue;
            for (size_t column = 1; column < rows[r].size(); ++column) {
                if (column != text_column) add(rows[r][column], g);
            }
        }
    }
    return names;
}

std::vector<uint32_t> ChestNames::groups_in(std::string_view chest_name) const {
    std::vector<uint32_t> groups;
    for_each_part(chest_name, kSeparators, [&](std::string_view part) {
        const auto wanted = fold(part);
        for (const auto& [alias, group] : aliases_) {
            if (alias == wanted) groups.push_back(group);
        }
    });
    std::sort(groups.begin(), groups.end());
    groups.erase(std::unique(groups.begin(), groups.end()), groups.end());
    return groups;
}

ChestOptions read_chest_options(std::string_view ini) {
    ChestOptions options;
    for_each_entry(ini, "[chests]", [&](std::string_view key, std::string_view value) {
        const auto word = fold(value);
        const bool on = word != L"no" && word != L"off" && word != L"false" && word != L"0";
        if (key == "snapshot") options.snapshot = word == L"1";
        if (key == "log_plan") options.log_plan = on;
        if (key == "assign") options.assign = on;
        if (key == "rename_chests") options.rename_chests = word == L"1";
    });
    // Full automation always assigns by contents, even with an old assign=0.
    if (options.rename_chests) options.assign = true;
    return options;
}
