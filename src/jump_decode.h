// Is a function already patched by another tool? Such patches are a jump at the very start. This decodes the three forms
// hooking libraries use, so the log can say which module an existing hook leads into. Pure logic, unit-tested natively.
#pragma once
#include <cstdint>
#include <cstring>

namespace cbf {

struct Jump {
    bool found = false;
    bool indirect = false;   // true: `address` holds a pointer to the destination; false: `address` IS the destination
    uint64_t address = 0;
};

// `code` = the first 6 bytes found at `at`. E9 rel32 and EB rel8 jump directly; FF 25 jumps through a pointer (on x64
// the pointer is found relative to the next instruction, on x86 the four bytes are its absolute address).
inline Jump DecodeJump(const uint8_t code[6], uint64_t at, bool x64) {
    Jump j;
    int32_t rel = 0;
    if (code[0] == 0xE9) {
        std::memcpy(&rel, code + 1, 4);
        j.found = true;
        j.address = at + 5 + static_cast<int64_t>(rel);
    } else if (code[0] == 0xEB) {
        j.found = true;
        j.address = at + 2 + static_cast<int64_t>(static_cast<int8_t>(code[1]));
    } else if (code[0] == 0xFF && code[1] == 0x25) {
        std::memcpy(&rel, code + 2, 4);
        j.found = true;
        j.indirect = true;
        j.address = x64 ? at + 6 + static_cast<int64_t>(rel) : static_cast<uint64_t>(static_cast<uint32_t>(rel));
    }
    if (!x64) j.address &= 0xFFFFFFFFull;
    return j;
}

}  // namespace cbf
