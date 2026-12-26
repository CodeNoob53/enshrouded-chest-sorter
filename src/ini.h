#pragma once
#include <string_view>

inline std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r");
    if (first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

// Calls visit(key, value) for every "key = value  ; comment" line of one section.
template <class Visit>
void for_each_entry(std::string_view ini, std::string_view section, Visit visit) {
    bool inside = false;
    if (ini.starts_with("\xEF\xBB\xBF")) ini.remove_prefix(3);
    while (!ini.empty()) {
        const auto eol = ini.find('\n');
        auto line = ini.substr(0, eol);
        line = trim(line.substr(0, line.find(';')));
        ini.remove_prefix(eol == ini.npos ? ini.size() : eol + 1);
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            inside = line == section;
            continue;
        }
        const auto eq = line.find('=');
        if (inside && eq != line.npos) visit(trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
    }
}

// Calls visit(part) for every non-empty trimmed part of a list.
template <class Visit>
void for_each_part(std::string_view list, std::string_view separators, Visit visit) {
    while (!list.empty()) {
        const auto end = list.find_first_of(separators);
        if (const auto part = trim(list.substr(0, end)); !part.empty()) visit(part);
        list.remove_prefix(end == list.npos ? list.size() : end + 1);
    }
}
