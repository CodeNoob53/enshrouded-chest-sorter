#include "scan.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <functional>

namespace {

constexpr int kAny = -1;

int hex_digit(char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; }

std::vector<int> parse(std::string_view pattern) {
    std::vector<int> bytes;
    for (size_t i = 0; i + 1 < pattern.size(); i += 3) {
        bytes.push_back(pattern[i] == '?' ? kAny : hex_digit(pattern[i]) * 16 + hex_digit(pattern[i + 1]));
    }
    return bytes;
}

template <class Visit>
void for_each_code_section(uint8_t* module, Visit visit) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(module + dos->e_lfanew);
    const auto* section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (!(section->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        auto* const begin = module + section->VirtualAddress;
        visit(begin, begin + section->Misc.VirtualSize);
    }
}

}  // namespace

std::vector<uint8_t*> find_pattern(uint8_t* module, std::string_view pattern) {
    const auto bytes = parse(pattern);
    // Search for the longest run without wildcards, then compare the rest.
    size_t run = 0, run_size = 0;
    for (size_t i = 0; i < bytes.size();) {
        size_t end = i;
        while (end < bytes.size() && bytes[end] != kAny) ++end;
        if (end - i > run_size) {
            run = i;
            run_size = end - i;
        }
        i = end + 1;
    }
    std::vector<uint8_t*> found;
    if (run_size == 0) return found;
    std::vector<uint8_t> needle;
    for (size_t i = 0; i < run_size; ++i) needle.push_back(static_cast<uint8_t>(bytes[run + i]));
    const std::boyer_moore_horspool_searcher searcher(needle.begin(), needle.end());

    for_each_code_section(module, [&](uint8_t* begin, uint8_t* end) {
        for (auto* it = begin; (it = std::search(it, end, searcher)) != end; ++it) {
            if (static_cast<size_t>(it - begin) < run) continue;
            auto* const start = it - run;
            if (static_cast<size_t>(end - start) < bytes.size()) continue;
            const bool same = std::equal(bytes.begin(), bytes.end(), start,
                                         [](int want, uint8_t have) { return want == kAny || want == have; });
            if (same) found.push_back(start);
        }
    });
    return found;
}

std::vector<uint8_t*> find_calls(uint8_t* module, const uint8_t* target) {
    std::vector<uint8_t*> found;
    for_each_code_section(module, [&](uint8_t* begin, uint8_t* end) {
        for (auto* it = begin; end - it >= 5; ++it) {
            it = static_cast<uint8_t*>(std::memchr(it, 0xE8, static_cast<size_t>(end - it - 4)));
            if (!it) return;
            int32_t offset;
            std::memcpy(&offset, it + 1, sizeof offset);
            if (it + 5 + offset == target) found.push_back(it);
        }
    });
    return found;
}
