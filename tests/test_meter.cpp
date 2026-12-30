// CPU meter, advice selection, GPU counter maths and the GPU-aware classifier.
#include <cstdio>

#include "../src/cpu_meter.h"
#include "../src/hw_report.h"

using namespace cbf;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static MeterReport Run(MeterSample s, int seconds) {
    CpuMeter m;
    for (int i = 0; i < seconds; ++i) m.Add(1000u * static_cast<unsigned>(i), s);
    return m.Report(1000u * static_cast<unsigned>(seconds - 1));
}

static void TestClassifierWithGpu() {
    FrameStats f;
    f.valid = true;
    f.frameMsAvg = 10;
    f.presentMsAvg = 0.2;
    CHECK(ClassifyBottleneck(f, true, 0.99, 0.97) == Bound::GpuOrVsync);   // spinning thread, full GPU: not the CPU
    CHECK(ClassifyBottleneck(f, true, 0.99, 0.50) == Bound::Cpu);
    CHECK(ClassifyBottleneck(f, true, 0.60, 0.50, 0.95) == Bound::Cpu);    // all cores busy, no single thread maxed
    CHECK(ClassifyBottleneck(f, true, 0.40, 0.30, 0.20) == Bound::Neither);
    CHECK(ClassifyBottleneck(f, true, 0.99) == Bound::Cpu);                // GPU unknown: as before
}

static void TestMeter() {
    MeterSample s;
    CHECK(Run(s, 30).seconds == 0);                                        // Unknown readings do not count
    s.bound = Bound::Cpu;
    CHECK(Run(s, 9).advice == Advice::Measuring);
    CHECK(Run(s, 10).advice == Advice::GameThread);
    CHECK(Run(s, 100).seconds == 30 && Run(s, 100).cpuPercent == 100);     // 30 s window

    MeterSample x = s; x.driverThread = true;
    CHECK(Run(x, 15).advice == Advice::DriverThread);
    x.kernelShare = 0.4;
    CHECK(Run(x, 15).advice == Advice::KernelTime);
    x.processLoad = 0.9;
    CHECK(Run(x, 15).advice == Advice::AllCoresBusy);
    x.otherCpu = 0.25;
    CHECK(Run(x, 15).advice == Advice::CloseOtherPrograms && Run(x, 15).otherPercent == 25);
    x.coresBlocked = true;
    CHECK(Run(x, 15).advice == Advice::LiftCoreLimit);

    MeterSample g; g.bound = Bound::GpuOrVsync; g.otherCpu = 0.9;
    CHECK(Run(g, 20).advice == Advice::GpuLimit && Run(g, 20).otherPercent == 0);
    MeterSample n; n.bound = Bound::Neither;
    CHECK(Run(n, 20).advice == Advice::None);

    CpuMeter m;                                                            // old readings expire after a pause
    for (unsigned i = 0; i < 20; ++i) m.Add(1000 * i, s);
    CHECK(m.Report(100000).seconds == 0);
}

static void TestTextAndDrivers() {
    MeterReport r;
    CHECK(AdviceText(r, nullptr).empty());
    r.advice = Advice::DriverThread;
    CHECK(AdviceText(r, "Direct3D 9").find("DXVK") != std::string::npos);
    CHECK(AdviceText(r, "Vulkan").find("DXVK") == std::string::npos);
    CHECK(AdviceText(r, nullptr).find("DXVK") == std::string::npos);
    for (int a = static_cast<int>(Advice::None); a <= static_cast<int>(Advice::GameThread); ++a) {
        r.advice = static_cast<Advice>(a);
        r.otherPercent = 100;
        const std::string t = AdviceText(r, "DXGI (D3D10/11/12)");
        CHECK(!t.empty() && t.size() <= 62);                               // stays one short overlay line
    }
    CHECK(IsGraphicsDriverThread("[nvwgf2umx.dll] render"));
    CHECK(IsGraphicsDriverThread("\"x [1]\" [AMDXX64.DLL]"));
    CHECK(!IsGraphicsDriverThread("\"RenderThread\" [game.exe] main"));
    CHECK(!IsGraphicsDriverThread("(unnamed)"));
    CHECK(!IsGraphicsDriverThread("\"dxvk-cs\" [d3d9.dll]"));
    CHECK(CpuSaturation(0.3, 0.7, 8, 8) == 1.0);           // other programs fill the rest of the machine
    CHECK(CpuSaturation(0.3, -1, 8, 8) == 0.3);
    CHECK(CpuSaturation(0.9, 0.0, 4, 8) == 0.9);           // game's own allowed CPUs are full
}

static void TestGpuCounters() {
    const std::string a = "luid_0x00000000_0x0000AAAA_phys_0_eng_0_engtype_3D", b = "luid_0x00000000_0x0000BBBB_phys_0_eng_0_engtype_3D";
    CHECK(GameGpuLoad({}, 7) == -1);
    CHECK(GameGpuLoad({{"pid_8_" + a, 90}}, 7) == -1);                     // not our adapter
    CHECK(GameGpuLoad({{"pid_7_" + a, 40}, {"pid_8_" + a, 30}, {"pid_9_" + b, 99}}, 7) == 0.7);
    CHECK(GameGpuLoad({{"pid_7_" + a, 80}, {"pid_8_" + a, 80}}, 7) == 1.0);
    CHECK(GameGpuLoad({{"pid_77_" + a, 50}}, 7) == -1);                    // pid 77 is not pid 7
    CHECK(GameGpuLoad({{"garbage", 50}, {"pid_7_luid_x_phys_0_eng_1_engtype_Copy", 50}}, 7) == -1);
}

static void TestMemoryBelowRated() {
    DimmInfo d;
    d.populated = true;
    d.speedMTs = 3600;
    d.configuredMTs = 2133;
    CHECK(MemoryBelowRated({d}));
    d.configuredMTs = 3600;
    CHECK(!MemoryBelowRated({d}) && !MemoryBelowRated({}));
}

int main() {
    TestClassifierWithGpu();
    TestMeter();
    TestTextAndDrivers();
    TestGpuCounters();
    TestMemoryBelowRated();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
