#pragma once
#include <cstdint>
#include <string_view>
#include <vector>

// Finds every match of a pattern such as "48 8B ?? 10" in executable sections.
std::vector<uint8_t*> find_pattern(uint8_t* module, std::string_view pattern);

// Finds every "call rel32" that leads to the target.
std::vector<uint8_t*> find_calls(uint8_t* module, const uint8_t* target);
