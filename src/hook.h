#pragma once
#include <cstdint>

enum class FindResult { Found, NotFound, Ambiguous };

// Finds the game's stack sorting routine in a loaded image.
FindResult find_sort_routine(uint8_t* module, uint8_t*& address);

// Replaces the function at target with a jump to replacement.
bool redirect(uint8_t* target, const void* replacement);
