// CpuMeter: turns one reading per second into "how often was the CPU the limit in the last 30 s" and one piece of
// advice that fits the evidence. Also the maths behind the GPU load figure. Pure logic (no Windows code), unit-tested.
//
//   FrameClock ─┐
//   CpuTuner  ──┼─> ClassifyBottleneck ─> MeterSample (1/s) ─> CpuMeter ─> overlay / log
//   GpuLoad   ──┘
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "bottleneck.h"

namespace cbf {

struct MeterSample {
    Bound bound = Bound::Unknown;
    double otherCpu = -1;          // 0..1 of all CPUs used by OTHER programs, -1 = unknown
    double processLoad = 0;        // 0..1 of the CPUs the game may use
    double kernelShare = 0;        // kernel-mode share of the busiest thread
    bool driverThread = false;     // the busiest thread started in a graphics driver / runtime module
    bool coresBlocked = false;     // the game may not use every logical CPU
};

enum class Advice { Measuring, None, GpuLimit, LiftCoreLimit, CloseOtherPrograms, AllCoresBusy, KernelTime, DriverThread, GameThread };

struct MeterReport {
    int seconds = 0;               // readings inside the window
    int cpuPercent = 0;            // share of them limited by the CPU
    int gpuPercent = 0;            // share limited by GPU / vsync
    int otherPercent = 0;          // average CPU use of other programs during the CPU-limited readings
    Advice advice = Advice::Measuring;
};

class CpuMeter {
public:
    static constexpr uint64_t kWindowMs = 30000;
    static constexpr int kMinSamples = 10;

    void Add(uint64_t nowMs, const MeterSample& s);   // Unknown readings are ignored
    MeterReport Report(uint64_t nowMs) const;

private:
    std::deque<std::pair<uint64_t, MeterSample>> samples_;
};

// One overlay line. `api` is the name shown on the overlay ("Direct3D 9", "DXGI (D3D10/11/12)" ...), may be null.
std::string AdviceText(const MeterReport& r, const char* api);

// How full the CPU is from the game's point of view, 0..1: its own share of the CPUs it may use, or the whole machine
// (game + other programs) when that is higher. A starved game thread never reaches 85 % of a core by itself.
double CpuSaturation(double processLoad, double otherCpu, int allowedCpus, int systemCpus);

// `label` is CpuTuner's thread label, e.g.  "Name" [nvwgf2umx.dll] render
bool IsGraphicsDriverThread(const std::string& label);

// GPU load from Windows' per-process "GPU Engine" counters. Instance names look like
//   pid_1234_luid_0x00000000_0x0000C739_phys_0_eng_3_engtype_3D
// Returns the busiest 3D engine (all processes summed, 0..1) of the adapter this process renders on, or -1 when
// this process has no 3D activity (so the adapter cannot be told).
double GameGpuLoad(const std::vector<std::pair<std::string, double>>& instances, uint32_t pid);

}  // namespace cbf
