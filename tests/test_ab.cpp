// Tests for src/ab_test.*: numerical cross-check against numpy/scipy, statistical error rates by simulation, and the
// state machine's "always put the fix back" guarantees.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/ab_test.h"
#include "ab_reference.inc"

using namespace cbf;
static int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
static bool Near(double a, double b, double tol) { return std::fabs(a - b) <= tol * std::fmax(1.0, std::fabs(b)); }

// ---------------------------------------------------------------- deterministic random numbers
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed ? seed : 88172645463325252ull) {}
    uint64_t next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 2685821657736338717ull; }
    double uni() { return (next() >> 11) * (1.0 / 9007199254740992.0); }
    double normal() { double u = uni(), v = uni(); if (u < 1e-12) u = 1e-12; return std::sqrt(-2.0 * std::log(u)) * std::cos(6.283185307179586 * v); }
};

// ---------------------------------------------------------------- 1. numbers vs numpy / scipy
static void TestAgainstReference() {
    for (const AbRefCase& c : kAbRef) {
        std::vector<AbBlock> blocks;
        for (int i = 0; i < c.n; ++i) { AbBlock b; b.fixOn = c.on[i]; b.valid = c.valid[i]; b.meanFrameMs = c.ms[i]; blocks.push_back(b); }
        const AbResult r = AnalyzeAb(blocks, 0.0);
        CHECK(Near(r.effectPercent, c.effect, 1e-9));
        CHECK(Near(r.ciLowPercent, c.lo, 1e-9));
        CHECK(Near(r.ciHighPercent, c.hi, 1e-9));
    }
    // the interval is flagged as computed only when it really was
    { std::vector<AbBlock> few; for (int i = 0; i < 6; ++i) { AbBlock b; b.fixOn = AbSchedule(6)[static_cast<size_t>(i)]; b.valid = true; b.meanFrameMs = 12; few.push_back(b); }
      CHECK(!AnalyzeAb(few, 1.0).hasInterval);                                  // too few blocks
      std::vector<AbBlock> capped; for (int i = 0; i < 12; ++i) { AbBlock b; b.fixOn = AbSchedule(12)[static_cast<size_t>(i)]; b.valid = true; b.capped = true; b.meanFrameMs = 6; capped.push_back(b); }
      CHECK(!AnalyzeAb(capped, 1.0).hasInterval && AnalyzeAb(capped, 1.0).verdict == AbVerdict::Inconclusive);   // frame-capped: says so, claims nothing
      CHECK(AnalyzeAb(std::vector<AbBlock>(kAbRef[0].n), 1.0).hasInterval == false); }                            // all blocks invalid
    // the t table: exact to rounding for df <= 30, never smaller than the true value beyond that, and close to it
    for (int df = 1; df <= 200; ++df) {
        const double ref = kTRef[df - 1], mine = TCritical95(df);
        if (df <= 30) CHECK(std::fabs(mine - ref) <= 6e-4);
        else { CHECK(mine >= ref - 1e-12); CHECK(mine - ref <= 0.04); }
    }
}

// ---------------------------------------------------------------- 2. schedule and block summary
static void TestScheduleAndBlocks() {
    for (int n : {8, 12, 16, 24}) {
        const std::vector<bool> s = AbSchedule(n);
        int on = 0, run = 0, maxRun = 0, prefix = 0, maxPrefix = 0;
        for (size_t i = 0; i < s.size(); ++i) {
            on += s[i];
            prefix += s[i] ? 1 : -1;
            maxPrefix = std::max(maxPrefix, std::abs(prefix));
            run = (i > 0 && s[i] == s[i - 1]) ? run + 1 : 1;
            maxRun = std::max(maxRun, run);
        }
        CHECK(on == n / 2);
        CHECK(maxRun <= 2);        // never more than two identical blocks in a row
        CHECK(maxPrefix <= 2);     // always nearly balanced so far
    }
    CHECK((AbSchedule(8) == std::vector<bool>{true, false, false, true, true, false, false, true}));

    auto steady = [](double ms, double share = 0.05) { SecondSample s; s.valid = true; s.frameMsAvg = ms; s.frameMsMax = ms * 1.2; s.presentShare = share; return s; };
    std::vector<SecondSample> good(12, steady(12.0));
    AbBlock b = SummarizeBlock(true, good, 3);
    CHECK(b.valid && b.fixOn && !b.capped && Near(b.meanFrameMs, 12.0, 1e-12));
    std::vector<SecondSample> hitch = good; hitch[8].frameMsMax = 250;                  // a loading / compile hitch after warm-up
    CHECK(!SummarizeBlock(false, hitch, 3).valid);
    std::vector<SecondSample> hitchInWarmup = good; hitchInWarmup[1].frameMsMax = 250;  // ... but inside the ignored warm-up is fine
    CHECK(SummarizeBlock(false, hitchInWarmup, 3).valid);
    std::vector<SecondSample> silent = good; silent[7].valid = false;
    CHECK(!SummarizeBlock(false, silent, 3).valid);
    // an invalid block says why
    CHECK(std::string(SummarizeBlock(false, hitch, 3).why) == "a frame over 100 ms");
    CHECK(std::string(SummarizeBlock(false, silent, 3).why) == "frames stopped");
    CHECK(std::string(SummarizeBlock(false, std::vector<SecondSample>(5, steady(12.0)), 3).why) == "too few seconds");
    std::vector<SecondSample> unstable = good; for (size_t i = 3; i < unstable.size(); ++i) unstable[i].frameMsAvg = (i % 2) ? 9.0 : 15.0;
    CHECK(!SummarizeBlock(false, unstable, 3).valid && std::string(SummarizeBlock(false, unstable, 3).why) == "unstable scene");
    std::vector<SecondSample> capped(12, steady(6.3, 0.8));
    CHECK(SummarizeBlock(false, capped, 3).valid && SummarizeBlock(false, capped, 3).capped);
    CHECK(!SummarizeBlock(false, std::vector<SecondSample>(5, steady(12.0)), 3).valid);   // too short after warm-up
}

// ---------------------------------------------------------------- 3. error rates by simulation
struct Sim { double falseAlarm = 0, helps = 0, hurts = 0, noEffect = 0; };
// kind: 0 = linear drift, 1 = quadratic drift, 2 = step change in the middle of the run
static Sim Simulate(double effect, int kind, int runs, uint64_t seed, double noise = 0.015, int n = 12) {
    Rng rng(seed);
    const std::vector<bool> sched = AbSchedule(n);
    Sim out;
    for (int r = 0; r < runs; ++r) {
        const double slope = (rng.uni() * 2 - 1) * 0.04;     // up to +-4% over the run
        std::vector<AbBlock> blocks;
        for (int i = 0; i < n; ++i) {
            const double t = (i - (n - 1) / 2.0) / ((n - 1) / 2.0);   // -1..+1
            double scene = 0;
            if (kind == 0) scene = slope * t;
            else if (kind == 1) scene = slope * (t * t - 0.5) * 2;
            else scene = (i >= n / 2 ? 1 : -1) * 0.03;
            AbBlock b;
            b.fixOn = sched[static_cast<size_t>(i)];
            b.valid = rng.uni() > 0.10;                              // 10% of blocks are lost to hitches
            b.meanFrameMs = 12.0 * (1 + scene + (b.fixOn ? effect : 0) + noise * rng.normal());
            blocks.push_back(b);
        }
        const AbResult res = AnalyzeAb(blocks, 1.0);
        if (res.verdict == AbVerdict::Helps) ++out.helps;
        if (res.verdict == AbVerdict::Hurts) ++out.hurts;
        if (res.verdict == AbVerdict::NoEffect) ++out.noEffect;
    }
    out.helps /= runs; out.hurts /= runs; out.noEffect /= runs;
    out.falseAlarm = out.helps + out.hurts;
    return out;
}

// A 95% confidence interval flags about 5% of no-effect runs BY CONSTRUCTION (measured with 100,000 runs in
// tests/ab_calibration.cpp: 5.04-5.07% +- 0.07%, split 2.5% / 2.5%). A fixed run count therefore has to allow for
// Monte Carlo error: the pass bound is the nominal 5% plus three standard errors.
static double NominalBound(int runs) { return 0.05 + 3.0 * std::sqrt(0.05 * 0.95 / runs); }

// Frame-capped blocks (very different frame time, nothing to do with the CPU) mixed in at random must not create
// verdicts: they are excluded from the fit.
static Sim SimulateMixedRegimes(int runs, uint64_t seed, double cappedShare) {
    Rng rng(seed);
    const std::vector<bool> sched = AbSchedule(16);
    Sim out;
    for (int r = 0; r < runs; ++r) {
        std::vector<AbBlock> blocks;
        for (int i = 0; i < 16; ++i) {
            AbBlock b; b.fixOn = sched[static_cast<size_t>(i)]; b.valid = true;
            b.capped = rng.uni() < cappedShare;
            b.meanFrameMs = b.capped ? 6.3 * (1 + 0.01 * rng.normal()) : 12.0 * (1 + 0.015 * rng.normal());
            blocks.push_back(b);
        }
        const AbResult res = AnalyzeAb(blocks, 1.0);
        if (res.verdict == AbVerdict::Helps || res.verdict == AbVerdict::Hurts) out.falseAlarm += 1;
    }
    out.falseAlarm /= runs;
    return out;
}

static void TestErrorRates() {
    const int N = 5000;
    Sim nul = Simulate(0.0, 0, N, 1);
    std::printf("  no effect, linear drift      : false 'helps/hurts' %.2f%% (helps %.2f%%, hurts %.2f%%), 'no effect' %.1f%%\n", nul.falseAlarm * 100, nul.helps * 100, nul.hurts * 100, nul.noEffect * 100);
    CHECK(nul.falseAlarm <= NominalBound(N));
    Sim faster = Simulate(-0.05, 0, N, 2), slower = Simulate(+0.05, 0, N, 3);
    std::printf("  true -5%% frame time (faster) : detected as 'helps' %.1f%%\n", faster.helps * 100);
    std::printf("  true +5%% frame time (slower) : detected as 'hurts' %.1f%%\n", slower.hurts * 100);
    CHECK(faster.helps >= 0.90);
    CHECK(slower.hurts >= 0.90);
    CHECK(faster.hurts == 0.0 && slower.helps == 0.0);                    // never the wrong direction
    Sim small = Simulate(-0.02, 0, N, 4);
    std::printf("  true -2%% frame time          : detected as 'helps' %.1f%% (informational)\n", small.helps * 100);
    Sim quad = Simulate(0.0, 1, N, 5), step = Simulate(0.0, 2, N, 6);
    std::printf("  no effect, quadratic drift   : false 'helps/hurts' %.2f%%\n", quad.falseAlarm * 100);
    std::printf("  no effect, step change       : false 'helps/hurts' %.2f%%\n", step.falseAlarm * 100);
    CHECK(quad.falseAlarm <= 0.10);
    CHECK(step.falseAlarm <= 0.10);
    Sim mixed = SimulateMixedRegimes(N, 8, 0.25);
    std::printf("  no effect, 25%% of blocks frame-capped: false 'helps/hurts' %.2f%%\n", mixed.falseAlarm * 100);
    CHECK(mixed.falseAlarm <= NominalBound(N));
    // a clear, uncontrolled-looking mix: all capped blocks are ON, all uncapped OFF -> must not claim an effect
    { std::vector<AbBlock> trap; const std::vector<bool> sc = AbSchedule(12);
      for (int i = 0; i < 12; ++i) { AbBlock b; b.fixOn = sc[static_cast<size_t>(i)]; b.valid = true; b.capped = b.fixOn; b.meanFrameMs = b.fixOn ? 6.3 : 12.0; trap.push_back(b); }
      CHECK(AnalyzeAb(trap, 1.0).verdict == AbVerdict::Inconclusive); }
    Sim noisy = Simulate(0.0, 0, N, 7, 0.06);
    std::printf("  no effect, very noisy (6%%)   : false 'helps/hurts' %.2f%%, says 'no effect' %.1f%%\n", noisy.falseAlarm * 100, noisy.noEffect * 100);
    CHECK(noisy.falseAlarm <= NominalBound(N));
}

// ---------------------------------------------------------------- 4. the runner always restores the fix
struct Game {   // frame time as a function of the fix state, with a little noise
    double base = 12.0, effect = 0.0; Rng rng{99};
    SecondSample second(bool fixOn, bool presenting = true) {
        SecondSample s; s.valid = presenting; if (!presenting) return s;
        const double ms = base * (1 + (fixOn ? effect : 0)) * (1 + 0.01 * rng.normal());
        s.frameMsAvg = ms; s.frameMsMax = ms * 1.15; s.presentShare = 0.05; return s;
    }
};
struct Outcome { bool finished = false, cancelled = false, finalFix = false; AbVerdict verdict = AbVerdict::Inconclusive; int fixSwitches = 0; int seconds = 0; int blocksReported = 0; bool inOrder = true; };

static Outcome RunToEnd(const AbConfig& cfg, bool original, double effect, int stopAfterSeconds = -1, bool silentFrom = false, int silentAt = 0) {
    AbRunner runner(cfg); Game g; g.effect = effect; Outcome o;
    bool fix = original;
    AbStep st = runner.Start(original);
    if (st.setFix) { fix = st.fixOn; ++o.fixSwitches; }
    for (int sec = 0; runner.running(); ++sec) {
        if (stopAfterSeconds >= 0 && sec == stopAfterSeconds) st = runner.Cancel("user");
        else st = runner.OnSecond(g.second(fix, !(silentFrom && sec >= silentAt)));
        if (st.setFix) { fix = st.fixOn; ++o.fixSwitches; }
        if (st.blockCompleted) { if (st.completedIndex != o.blocksReported) o.inOrder = false; ++o.blocksReported; }
        if (st.finished) { o.finished = true; o.verdict = st.result.verdict; }
        if (st.cancelled) o.cancelled = true;
        ++o.seconds;
        if (o.seconds > 100000) break;
    }
    o.finalFix = fix;
    return o;
}

static void TestRunner() {
    AbConfig cfg; cfg.blocks = 12; cfg.blockSeconds = 12; cfg.warmupSeconds = 3;
    // runs exactly blocks*blockSeconds seconds and switches the fix once per block (+ the final restore)
    Outcome o = RunToEnd(cfg, true, 0.0);
    CHECK(o.finished && !o.cancelled && o.seconds == 12 * 12);
    CHECK(o.fixSwitches == 1 + 11 + 1);
    CHECK(o.blocksReported == 12 && o.inOrder);                             // every block is reported once, in order
    // no effect: back to how it was, whatever that was
    CHECK(RunToEnd(cfg, true, 0.0).finalFix == true);
    CHECK(RunToEnd(cfg, false, 0.0).finalFix == false);
    CHECK(RunToEnd(cfg, true, 0.0).verdict == AbVerdict::NoEffect);
    // a measurable harm switches the fix OFF even if it was on; a measurable gain switches it ON even if it was off
    o = RunToEnd(cfg, true, +0.06);  CHECK(o.verdict == AbVerdict::Hurts && o.finalFix == false);
    o = RunToEnd(cfg, false, -0.06); CHECK(o.verdict == AbVerdict::Helps && o.finalFix == true);
    // cancelling at any second restores the original state
    for (bool original : {false, true})
        for (int at : {0, 1, 11, 12, 13, 50, 143}) {
            o = RunToEnd(cfg, original, 0.0, at);
            CHECK(o.cancelled && !o.finished && o.finalFix == original);
        }
    // the game stops presenting: the test gives up after 5 s of silence and restores
    for (bool original : {false, true}) {
        o = RunToEnd(cfg, original, 0.0, -1, true, 40);
        CHECK(o.cancelled && !o.finished && o.finalFix == original && o.seconds == 45);
    }
    // a second Start while running is ignored; events after the end do nothing
    AbRunner r(cfg); r.Start(true); AbStep again = r.Start(false); CHECK(!again.setFix);
    AbRunner done(cfg); done.Start(false); done.Cancel("x"); CHECK(!done.OnSecond(SecondSample()).setFix && !done.Cancel("y").cancelled);
    // sanitised configuration
    AbConfig odd; odd.blocks = 13; odd.blockSeconds = 2; odd.warmupSeconds = 99; AbRunner s(odd);
    s.Start(false); CHECK(s.totalBlocks() == 12);
}

int main() {
    TestAgainstReference();
    TestScheduleAndBlocks();
    TestRunner();
    std::printf("error-rate simulation (5000 runs per scenario):\n");
    TestErrorRates();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
