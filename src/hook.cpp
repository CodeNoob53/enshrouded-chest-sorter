#include "hook.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <iterator>

namespace {

// Prologue of the routine: void sort(ItemStack* begin, ItemStack* end, bool)
constexpr uint8_t kPrologue[] = {
    0x48, 0x89, 0x5C, 0x24, 0x18,        // mov [rsp+18h], rbx
    0x48, 0x89, 0x6C, 0x24, 0x20,        // mov [rsp+20h], rbp
    0x56, 0x57, 0x41, 0x57,              // push rsi / rdi / r15
    0x48, 0x83, 0xEC, 0x40,              // sub rsp, 40h
    0x41, 0x0F, 0xB6, 0xD8,              // movzx ebx, r8b
    0x4C, 0x89, 0x64, 0x24, 0x60,        // mov [rsp+60h], r12
    0x4C, 0x8B, 0xC2,                    // mov r8, rdx
    0x49, 0xBC, 0xAB, 0xAA, 0xAA, 0xAA,  // mov r12, 2AAAAAAAAAAAAAABh (size 24)
    0xAA, 0xAA, 0xAA, 0x2A,
};

// The comparison itself. It proves that the category and ammunition fields
// are still where the mod expects them.
constexpr uint8_t kCompare[] = {
    0x44, 0x38, 0x88, 0xCC, 0x00, 0x00, 0x00,        // cmp [rax+0CCh], r9b
    0x75, 0x27,                                      // jne
    0x41, 0x0F, 0xB6, 0x8B, 0xCD, 0x00, 0x00, 0x00,  // movzx ecx, byte [r11+0CDh]
};
constexpr size_t kCompareWindow = 0x200;

bool write_code(uint8_t* target, const void* bytes, size_t size) {
    DWORD old = 0;
    if (!VirtualProtect(target, size, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(target, bytes, size);
    VirtualProtect(target, size, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, size);
    return true;
}

}  // namespace

FindResult find_sort_routine(uint8_t* module, uint8_t*& address) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(module + dos->e_lfanew);
    const auto* section = IMAGE_FIRST_SECTION(nt);
    address = nullptr;
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (!(section->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        auto* const end = module + section->VirtualAddress + section->Misc.VirtualSize;
        auto* it = module + section->VirtualAddress;
        while ((it = std::search(it, end, std::begin(kPrologue), std::end(kPrologue))) != end) {
            auto* const window = it + std::min<size_t>(kCompareWindow, static_cast<size_t>(end - it));
            if (std::search(it, window, std::begin(kCompare), std::end(kCompare)) != window) {
                if (address) return FindResult::Ambiguous;
                address = it;
            }
            ++it;
        }
    }
    return address ? FindResult::Found : FindResult::NotFound;
}

bool redirect(uint8_t* target, const void* replacement) {
    uint8_t jump[14] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [rip+0], address follows
    std::memcpy(jump + 6, &replacement, sizeof replacement);
    return write_code(target, jump, sizeof jump);
}

uint8_t* spare_code(uint8_t* redirected_routine, size_t index) { return redirected_routine + 0x20 + index * 0x10; }

bool redirect_call(uint8_t* call, uint8_t* spare, const void* replacement) {
    const auto offset = static_cast<int32_t>(spare - (call + 5));
    return redirect(spare, replacement) && write_code(call + 1, &offset, sizeof offset);
}
