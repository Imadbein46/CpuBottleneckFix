// Reproduces the field failure with the REAL MinHook library: an "unhook - call - rehook" hooker installed BEFORE ours.
#include <sys/mman.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unistd.h>
#include "MinHook.h"
#include "jump_decode.h"
#include "vtable_patch.h"

#define NI __attribute__((noinline, noclone))
using Fn = int (*)(int);
template <int N> NI int Target(int x) { volatile int y = x; return y * 3 + N; }   // stands for dxgi's Present / Present1
static NI int Call(Fn f, int x) { Fn volatile v = f; return v(x); }

static void Write(void* at, const uint8_t* b, size_t n) {
    uintptr_t s = (uintptr_t)at & ~4095UL; mprotect((void*)s, 8192, PROT_READ | PROT_WRITE | PROT_EXEC); memcpy(at, b, n);
}
// The other tool: keeps the bytes it found, writes its own jump; around each call restores those bytes, then re-writes its jump.
struct UnhookRehook {
    uint8_t *target = nullptr, saved[5], jmp[5];
    void Install(void* t, void* detour) {
        target = (uint8_t*)t; memcpy(saved, target, 5); jmp[0] = 0xE9; int32_t rel = (int32_t)((uint8_t*)detour - (target + 5)); memcpy(jmp + 1, &rel, 4); Write(target, jmp, 5);
    }
    void Unhook() { Write(target, saved, 5); }
    void Rehook() { Write(target, jmp, 5); }
};
template <int N> struct Other {
    static inline UnhookRehook h;
    static NI int Detour(int x) { h.Unhook(); int r = Call(&Target<N>, x); h.Rehook(); return r; }
};
// Our side: what the plugin does - MinHook detour that counts a frame (outermost call only), plus the byte check.
static int g_frames = 0, g_depth = 0;
struct Scope { bool outer; Scope() : outer(g_depth++ == 0) { if (outer) ++g_frames; } ~Scope() { --g_depth; } };
template <int N> struct Ours {
    static inline Fn orig = nullptr;
    static inline uint8_t before[8], after[8];
    static NI int Detour(int x) { Scope s; return orig(x); }
    static void Hook() {
        memcpy(before, (void*)&Target<N>, 8);
        if (MH_CreateHook((void*)&Target<N>, (void*)&Detour, (void**)&orig) != MH_OK || MH_EnableHook((void*)&Target<N>) != MH_OK) { printf("MinHook failed\n"); _exit(2); }
        memcpy(after, (void*)&Target<N>, 8);
    }
    static const char* State() {
        uint8_t now[8]; memcpy(now, (void*)&Target<N>, 8);
        return !memcmp(now, after, 8) ? "intact" : (!memcmp(now, before, 8) ? "RESTORED to the bytes found before our hook" : "changed (another hook on top)");
    }
};
static Fn g_vtOrig;
static NI int VtDetour(int x) { Scope s; return g_vtOrig(x); }
static int g_bad = 0;
#define EXPECT(c) do { if (!(c)) { printf("   UNEXPECTED: %s\n", #c); ++g_bad; } } while (0)

int main() {
    MH_Initialize();
    printf("S1  the other hooker is installed FIRST, then MinHook (hypothesis):\n");
    Other<1>::h.Install((void*)&Target<1>, (void*)&Other<1>::Detour);       // e.g. Present
    Other<2>::h.Install((void*)&Target<2>, (void*)&Other<2>::Detour);       // e.g. Present1, which the game never calls
    // what the plugin now logs before hooking: the function is already patched, and where that patch leads
    { uint8_t code[6]; memcpy(code, (void*)&Target<1>, 6); const cbf::Jump j = cbf::DecodeJump(code, (uint64_t)&Target<1>, true);
      printf("    before our hook: already patched: %s, leads to the other hooker's detour: %s\n", j.found ? "yes" : "no", j.address == (uint64_t)&Other<1>::Detour ? "yes" : "no");
      EXPECT(j.found && !j.indirect && j.address == (uint64_t)&Other<1>::Detour);
      memcpy(code, (void*)&Target<3>, 6); EXPECT(!cbf::DecodeJump(code, (uint64_t)&Target<3>, true).found); }   // a clean function
    Ours<1>::Hook(); Ours<2>::Hook();
    g_frames = 0; int sum = 0; for (int i = 0; i < 100; ++i) sum += Call(&Target<1>, i);
    printf("    game called the function 100 times; our detour counted %d frame(s); called function: %s; never-called function: %s\n", g_frames, Ours<1>::State(), Ours<2>::State());
    EXPECT(g_frames == 1); EXPECT(strstr(Ours<1>::State(), "RESTORED")); EXPECT(!strcmp(Ours<2>::State(), "intact")); EXPECT(sum == 3 * 4950 + 100);

    printf("S2  control - no other hooker:\n");
    Ours<3>::Hook(); g_frames = 0; for (int i = 0; i < 100; ++i) Call(&Target<3>, i);
    printf("    counted %d; %s\n", g_frames, Ours<3>::State()); EXPECT(g_frames == 100); EXPECT(!strcmp(Ours<3>::State(), "intact"));

    printf("S3  control - the same hooker installed AFTER ours:\n");
    Ours<4>::Hook(); Other<4>::h.Install((void*)&Target<4>, (void*)&Other<4>::Detour); g_frames = 0; for (int i = 0; i < 100; ++i) Call(&Target<4>, i);
    printf("    counted %d; %s\n", g_frames, Ours<4>::State()); EXPECT(g_frames == 100); EXPECT(strstr(Ours<4>::State(), "changed"));

    printf("S4  hypothesis case plus the v1.9.1 method-table layer:\n");
    Other<5>::h.Install((void*)&Target<5>, (void*)&Other<5>::Detour); Ours<5>::Hook();
    void* table[1] = {(void*)&Target<5>}; cbf::VtableSlotPatch p;
    cbf::PatchVtableSlot(table, 0, (void*)&VtDetour, p, [](void** w, void* v) { *w = v; return true; }); g_vtOrig = (Fn)p.original;
    g_frames = 0; int wrong = 0; for (int i = 0; i < 100; ++i) wrong += Call((Fn)table[0], i) != i * 3 + 5;
    printf("    counted %d frames for 100 calls through the method table; wrong results: %d; inline hook now: %s\n", g_frames, wrong, Ours<5>::State());
    EXPECT(g_frames == 100); EXPECT(wrong == 0);
    printf(g_bad ? "RESULT: the model did NOT behave as predicted\n" : "RESULT: every prediction held\n");
    return g_bad;
}
