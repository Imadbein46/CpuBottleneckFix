// Drives the REAL AbController (src/ab_controller.h) with a fake game and a fake tuner that records every call.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/ab_controller.h"

using namespace cbf;
static int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 2685821657736338717ull; }
    double uni() { return (next() >> 11) * (1.0 / 9007199254740992.0); }
    double normal() { double u = uni(), v = uni(); if (u < 1e-12) u = 1e-12; return std::sqrt(-2.0 * std::log(u)) * std::cos(6.283185307179586 * v); }
};

// A game whose frame time depends on which parts of the fix are switched on.
struct FakePort {
    // state of the "tuner"
    bool fixOn = false;
    uint32_t mask = kCompAll;
    int violations = 0;           // SetComponents called while the fix was ON (forbidden)
    int fixSwitches = 0;
    // the game
    double base = 12.0, noise = 0.005;
    double effect[8] = {0, 0, 0, 0, 0, 0, 0, 0};   // by log2(component): fractional change of frame time when that part is active
    bool presenting = true;
    Rng rng{2024};
    // recorded events
    int blocks = 0, onBlocksWithWrongMask = 0;
    int singleFinished = 0, sweepFinished = 0, cancelled = 0, partsFinished = 0;
    bool lastFinalFix = false, lastRestored = false;
    AbResult lastSingle;
    std::vector<SweepRow> rows;
    std::vector<uint32_t> partOrder;

    static int Index(uint32_t c) { int i = 0; while (c > 1) { c >>= 1; ++i; } return i; }
    bool FixEnabled() { return fixOn; }
    void SetFixEnabled(bool on) { if (on != fixOn) ++fixSwitches; fixOn = on; }
    void SetComponents(uint32_t m) { if (fixOn) ++violations; mask = m; }
    SecondSample Sample() {
        SecondSample s; s.valid = presenting; if (!presenting) return s;
        double f = 0;
        if (fixOn) for (uint32_t c : AllComponents()) if (mask & c) f += effect[Index(c)];
        const double ms = base * (1 + f) * (1 + noise * rng.normal());
        s.frameMsAvg = ms; s.frameMsMax = ms * 1.1; s.presentShare = 0.05;
        return s;
    }
    void OnBlock(const AbStep& st, uint32_t component, bool sweep, int) {
        ++blocks;
        if (st.completed.fixOn && sweep && mask != component) ++onBlocksWithWrongMask;      // an ON block must run with exactly its part
        if (st.completed.fixOn && !sweep && mask != kCompAll) ++onBlocksWithWrongMask;
    }
    void OnSingleFinished(const AbResult& r, bool finalOn) { ++singleFinished; lastSingle = r; lastFinalFix = finalOn; }
    void OnPartFinished(uint32_t c, const AbResult&) { ++partsFinished; partOrder.push_back(c); }
    void OnSweepFinished(const std::vector<SweepRow>& r, bool restored) { ++sweepFinished; rows = r; lastRestored = restored; }
    void OnCancelled(const char*, bool, bool restored) { ++cancelled; lastRestored = restored; }
};

static AbConfig Cfg() { AbConfig c; c.blocks = 12; c.blockSeconds = 12; c.warmupSeconds = 4; return c; }

// runs until the controller stops; optionally cancels at second `cancelAt` or silences the game from `silentFrom`
static int Run(FakePort& port, AbController<FakePort>& ctl, int cancelAt = -1, int silentFrom = -1) {
    int sec = 0;
    while (ctl.running() && sec < 100000) {
        if (sec == cancelAt) { ctl.Cancel("test"); break; }
        port.presenting = !(silentFrom >= 0 && sec >= silentFrom);
        ctl.OnSecond();
        ++sec;
    }
    return sec;
}

static void CheckPristine(const FakePort& p, bool expectedFix) {
    CHECK(p.mask == kCompAll);          // every part active again
    CHECK(p.fixOn == expectedFix);      // and the fix in the expected state
    CHECK(p.violations == 0);           // parts were never changed while the fix was on
}

static void TestSingle() {
    for (bool original : {false, true}) {
        FakePort p; p.fixOn = original;
        AbController<FakePort> c(p, Cfg());
        c.StartSingle();
        const int secs = Run(p, c);
        CHECK(secs == 144 && p.blocks == 12 && p.singleFinished == 1 && p.onBlocksWithWrongMask == 0);
        // whatever the verdict, a no-effect game with an original state of X ends in X unless the result is decisive
        if (p.lastSingle.verdict != AbVerdict::Helps && p.lastSingle.verdict != AbVerdict::Hurts) CheckPristine(p, original);
        else CheckPristine(p, p.lastFinalFix);
    }
    { FakePort p; p.fixOn = true; for (double& e : p.effect) e = 0.0; p.effect[FakePort::Index(kCompTimer)] = 0.06;   // the fix hurts by 6%
      AbController<FakePort> c(p, Cfg()); c.StartSingle(); Run(p, c);
      CHECK(p.lastSingle.verdict == AbVerdict::Hurts); CheckPristine(p, false); }                                      // switched off even though it was on
    { FakePort p; p.fixOn = false; p.effect[FakePort::Index(kCompThreadPriority)] = -0.06;                            // the fix helps by 6%
      AbController<FakePort> c(p, Cfg()); c.StartSingle(); Run(p, c);
      CHECK(p.lastSingle.verdict == AbVerdict::Helps); CheckPristine(p, true); }                                       // switched on even though it was off
    { FakePort p; AbController<FakePort> c(p, Cfg()); c.StartSingle(); c.StartSingle(); c.StartSweep({kCompTimer});   // starting while running does nothing
      CHECK(!c.sweep()); Run(p, c); CHECK(p.singleFinished == 1); }
}

static void TestCancelAndSilence() {
    const std::vector<uint32_t> parts = {kCompTimer, kCompMmcss, kCompThreadPriority};
    for (bool original : {false, true}) {
        for (int at : {0, 1, 3, 12, 13, 40, 143, 144, 150, 300, 431}) {
            if (at < 144) {   // a single test lasts 144 s; cancelling after it ended is not a cancel
              FakePort p; p.fixOn = original; AbController<FakePort> c(p, Cfg()); c.StartSingle(); Run(p, c, at);
              CHECK(p.cancelled == 1 && p.singleFinished == 0); CheckPristine(p, original); CHECK(p.lastRestored == original); }
            { FakePort p; p.fixOn = original; AbController<FakePort> c(p, Cfg()); c.StartSweep(parts); Run(p, c, at);
              CHECK(p.cancelled == 1 && p.sweepFinished == 0); CheckPristine(p, original); CHECK(p.lastRestored == original); }
        }
        // the game stops presenting: after 5 s of silence the test gives up and restores, in a single test and in a sweep
        { FakePort p; p.fixOn = original; AbController<FakePort> c(p, Cfg()); c.StartSingle(); const int s = Run(p, c, -1, 60);
          CHECK(p.cancelled == 1 && s == 65); CheckPristine(p, original); }
        { FakePort p; p.fixOn = original; AbController<FakePort> c(p, Cfg()); c.StartSweep(parts); const int s = Run(p, c, -1, 200);   // inside the second part
          CHECK(p.cancelled == 1 && p.sweepFinished == 0 && s == 205); CheckPristine(p, original); }
    }
}

static void TestSweep() {
    // timer hurts by 6%, thread priority helps by 6%, MMCSS does nothing
    for (bool original : {false, true}) {
        FakePort p; p.fixOn = original;
        p.effect[FakePort::Index(kCompTimer)] = +0.06;
        p.effect[FakePort::Index(kCompThreadPriority)] = -0.06;
        AbController<FakePort> c(p, Cfg());
        c.StartSweep({kCompTimer, kCompMmcss, kCompThreadPriority});
        CHECK(c.sweep() && c.partCount() == 3);
        const int secs = Run(p, c);
        CHECK(secs == 3 * 144 && p.sweepFinished == 1 && p.partsFinished == 3 && p.onBlocksWithWrongMask == 0);
        CHECK((p.partOrder == std::vector<uint32_t>{kCompTimer, kCompMmcss, kCompThreadPriority}));
        CHECK(p.rows.size() == 3 && p.rows[0].result.verdict == AbVerdict::Hurts && p.rows[2].result.verdict == AbVerdict::Helps);
        CheckPristine(p, original);                                    // a sweep never leaves the fix in a different state
        CHECK(p.lastRestored == original);
        const std::vector<std::string> rec = RecommendedSettings(p.rows);
        CHECK(rec[1] == "Enabled=1");                                  // a part helped
        bool timerOff = false, prioKept = false;
        for (const auto& l : rec) { if (l.rfind("TimerResolution=0", 0) == 0) timerOff = true; if (l.rfind("; HotThreadPriority: kept", 0) == 0) prioKept = true; }
        CHECK(timerOff && prioKept);
    }
    // all seven parts, nothing has any effect: seven tests, one per part, in the canonical order, then everything restored
    { FakePort p; p.fixOn = true; AbController<FakePort> c(p, Cfg());
      c.StartSweep(AllComponents());
      const int secs = Run(p, c);
      CHECK(secs == 7 * 144 && p.partsFinished == 7 && p.onBlocksWithWrongMask == 0);
      CHECK(p.partOrder == AllComponents());
      CheckPristine(p, true);
      bool any = false; for (const auto& r : p.rows) any = any || r.result.verdict == AbVerdict::Helps;
      CHECK(RecommendedSettings(p.rows)[1] == (any ? "Enabled=1" : "Enabled=0")); }                // the recommendation always follows the measured verdicts
    { FakePort p; AbController<FakePort> c(p, Cfg()); c.StartSweep({}); CHECK(!c.running() && p.fixSwitches == 0); }   // an empty sweep touches nothing
}

int main() {
    TestSingle();
    TestCancelAndSilence();
    TestSweep();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
