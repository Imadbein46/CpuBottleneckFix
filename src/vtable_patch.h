// Replacing one entry of a COM object's method table ("vtable patch"). Unlike an inline hook, which rewrites the
// first bytes of a function's CODE, this rewrites a DATA pointer. Tools that remove or restore code patches (some
// overlays, wrappers and anti-hook code do) leave it alone, so it keeps working when an inline hook has been undone.
//
// Pure logic: the actual (page-protection + atomic) write is supplied by the caller, so this is unit-tested natively.
#pragma once

namespace cbf {

struct VtableSlotPatch {
    void** vtable = nullptr;
    int slot = 0;
    void* detour = nullptr;
    void* original = nullptr;   // what the slot held before: the function to call on
    bool active = false;
};

// Patches vtable[slot] to `detour` and records the previous pointer in `out`. `write(where, value)` must store the
// pointer and return true on success.
// Returns false, changing nothing, when:
//  * the arguments are null,
//  * the slot already holds `detour` (patching again would make the detour call itself forever),
//  * the write failed.
template <class Writer>
bool PatchVtableSlot(void** vtable, int slot, void* detour, VtableSlotPatch& out, Writer&& write) {
    if (!vtable || !detour || slot < 0) return false;
    void* current = vtable[slot];
    if (current == detour) return false;
    VtableSlotPatch p;
    p.vtable = vtable;
    p.slot = slot;
    p.detour = detour;
    p.original = current;   // recorded BEFORE the slot changes: the detour may run on another thread the instant it is written
    out = p;
    out.active = false;
    if (!write(&vtable[slot], detour)) return false;
    out.active = true;
    return true;
}

// Does the slot still hold our detour? False means another tool replaced it after us.
inline bool VtableSlotIsOurs(const VtableSlotPatch& p) { return p.active && p.vtable[p.slot] == p.detour; }

}  // namespace cbf
