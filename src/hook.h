#pragma once
#include <cstddef>
#include <cstdint>

enum class FindResult { Found, NotFound, Ambiguous };

// Finds the game's stack sorting routine in a loaded image.
FindResult find_sort_routine(uint8_t* module, uint8_t*& address);

// Replaces the function at target with a jump to replacement.
bool redirect(uint8_t* target, const void* replacement);

// Room for a few jumps inside the routine from find_sort_routine. Its code is dead
// after redirect(), and it is close enough for a "call rel32".
uint8_t* spare_code(uint8_t* redirected_routine, size_t index);

// Makes an existing "call rel32" go to replacement through a jump at spare.
bool redirect_call(uint8_t* call, uint8_t* spare, const void* replacement);
