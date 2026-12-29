// Tests for src/vtable_patch.h with a fake method table: chaining in every order, no self-loops, failed writes.
#include <cstdio>

#include "../src/jump_decode.h"
#include "../src/vtable_patch.h"

using namespace cbf;
static int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

// a "method" is int(int); the fake table holds plain function pointers
using Fn = int (*)(int);
static int g_trace = 0;                              // digits appended in call order: 1 = original, 2 = ours, 3 = a foreign tool
static int Original(int x) { g_trace = g_trace * 10 + 1; return x + 1; }

static Fn g_oursNext = nullptr, g_foreignNext = nullptr;
static int Ours(int x) { g_trace = g_trace * 10 + 2; return g_oursNext(x); }
static int Foreign(int x) { g_trace = g_trace * 10 + 3; return g_foreignNext(x); }

static bool WriteOk(void** where, void* value) { *where = value; return true; }
static bool WriteFails(void**, void*) { return false; }
static int Call(void** vt, int slot) { g_trace = 0; return reinterpret_cast<Fn>(vt[slot])(10); }

int main() {
    // 1. plain patch: the previous pointer is remembered and the detour is in place
    {
        void* vt[8] = {}; vt[3] = reinterpret_cast<void*>(&Original);
        VtableSlotPatch p;
        CHECK(PatchVtableSlot(vt, 3, reinterpret_cast<void*>(&Ours), p, WriteOk));
        CHECK(p.active && p.original == reinterpret_cast<void*>(&Original) && vt[3] == reinterpret_cast<void*>(&Ours) && VtableSlotIsOurs(p));
        g_oursNext = reinterpret_cast<Fn>(p.original);
        CHECK(Call(vt, 3) == 11 && g_trace == 21);                      // ours, then the original
    }
    // 2. patching with the same detour again does nothing (it would call itself forever)
    {
        void* vt[8] = {}; vt[3] = reinterpret_cast<void*>(&Original);
        VtableSlotPatch p;
        PatchVtableSlot(vt, 3, reinterpret_cast<void*>(&Ours), p, WriteOk);
        VtableSlotPatch again;
        CHECK(!PatchVtableSlot(vt, 3, reinterpret_cast<void*>(&Ours), again, WriteOk));
        CHECK(!again.active && again.original == nullptr);
        CHECK(p.original == reinterpret_cast<void*>(&Original) && vt[3] == reinterpret_cast<void*>(&Ours));   // the first patch is intact
    }
    // 3. a foreign tool patches AFTER us and chains to us: foreign -> ours -> original; we can tell we were replaced
    {
        void* vt[8] = {}; vt[3] = reinterpret_cast<void*>(&Original);
        VtableSlotPatch p;
        PatchVtableSlot(vt, 3, reinterpret_cast<void*>(&Ours), p, WriteOk);
        g_oursNext = reinterpret_cast<Fn>(p.original);
        g_foreignNext = reinterpret_cast<Fn>(vt[3]); vt[3] = reinterpret_cast<void*>(&Foreign);
        CHECK(!VtableSlotIsOurs(p));
        CHECK(Call(vt, 3) == 11 && g_trace == 321);
    }
    // 4. a foreign tool patched BEFORE us: we chain to it, and it chains to the original
    {
        void* vt[8] = {}; vt[3] = reinterpret_cast<void*>(&Foreign);
        g_foreignNext = &Original;
        VtableSlotPatch p;
        CHECK(PatchVtableSlot(vt, 3, reinterpret_cast<void*>(&Ours), p, WriteOk));
        CHECK(p.original == reinterpret_cast<void*>(&Foreign));
        g_oursNext = reinterpret_cast<Fn>(p.original);
        CHECK(Call(vt, 3) == 11 && g_trace == 231);
    }
    // 5. a failed write reports failure, leaves the table alone and does not claim to be active
    {
        void* vt[8] = {}; vt[3] = reinterpret_cast<void*>(&Original);
        VtableSlotPatch p;
        CHECK(!PatchVtableSlot(vt, 3, reinterpret_cast<void*>(&Ours), p, WriteFails));
        CHECK(!p.active && vt[3] == reinterpret_cast<void*>(&Original) && !VtableSlotIsOurs(p));
    }
    // 6. null / out-of-range arguments are refused
    {
        void* vt[8] = {}; VtableSlotPatch p;
        CHECK(!PatchVtableSlot(nullptr, 3, reinterpret_cast<void*>(&Ours), p, WriteOk));
        CHECK(!PatchVtableSlot(vt, 3, nullptr, p, WriteOk));
        CHECK(!PatchVtableSlot(vt, -1, reinterpret_cast<void*>(&Ours), p, WriteOk));
    }
    // 7. two slots of one table (Present = 8 and Present1 = 22 in the real table) patch independently
    {
        void* vt[30] = {}; vt[8] = reinterpret_cast<void*>(&Original); vt[22] = reinterpret_cast<void*>(&Foreign);
        VtableSlotPatch a, b;
        CHECK(PatchVtableSlot(vt, 8, reinterpret_cast<void*>(&Ours), a, WriteOk));
        CHECK(PatchVtableSlot(vt, 22, reinterpret_cast<void*>(&Ours), b, WriteOk));
        CHECK(a.original == reinterpret_cast<void*>(&Original) && b.original == reinterpret_cast<void*>(&Foreign) && VtableSlotIsOurs(a) && VtableSlotIsOurs(b));
    }
    // 8. recognising a function that another tool has already patched
    {
        const uint8_t e9[6] = {0xE9, 0x10, 0x00, 0x00, 0x00, 0x90};            // jmp +0x10
        Jump j = DecodeJump(e9, 0x1000, true);
        CHECK(j.found && !j.indirect && j.address == 0x1015);
        const uint8_t back[6] = {0xE9, 0xFB, 0xFF, 0xFF, 0xFF, 0x90};          // jmp -5 (to itself)
        CHECK(DecodeJump(back, 0x1000, true).address == 0x1000);
        const uint8_t eb[6] = {0xEB, 0xF9, 0, 0, 0, 0};                        // short jmp -7 (the hot-patch form)
        CHECK(DecodeJump(eb, 0x2000, true).address == 0x1FFB);
        const uint8_t ff[6] = {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00};            // x64: pointer right after the instruction
        j = DecodeJump(ff, 0x3000, true);
        CHECK(j.found && j.indirect && j.address == 0x3006);
        const uint8_t ff32[6] = {0xFF, 0x25, 0x78, 0x56, 0x34, 0x12};          // x86: absolute address of the pointer
        j = DecodeJump(ff32, 0x3000, false);
        CHECK(j.found && j.indirect && j.address == 0x12345678);
        const uint8_t plain[6] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57};         // an ordinary prologue
        const uint8_t call[6] = {0xFF, 0x15, 0, 0, 0, 0};                      // a call, not a jump
        CHECK(!DecodeJump(plain, 0x1000, true).found && !DecodeJump(call, 0x1000, true).found);
    }
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
