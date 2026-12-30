// Plugin settings, read once from CpuBottleneckFix.ini (next to the .asi).
#pragma once
#include "hotkey.h"

namespace cbf {

enum class Corner { TopLeft, TopRight, BottomLeft, BottomRight };
enum class ProcessPriority { Unchanged, Normal, AboveNormal, High };
enum class ThreadPriority { Unchanged, AboveNormal, Highest };

struct OverlayConfig {
    bool showAtStart = true;
    Corner corner = Corner::TopLeft;
    int refreshMs = 500;   // 100..5000
    int opacity = 215;     // 40..255
    int fontPt = 11;       // 8..32
    bool fps = true;
    bool latency = true;
    bool low1pct = true;
    bool presentWait = true;
    bool cpuLoad = true;
    bool busiestThread = true;
    bool bottleneck = true;
    bool cpuFixState = true;
    bool syncInfo = true;
    bool cpuMeter = true;   // share of the last 30 s limited by the CPU, GPU load, other programs
    bool advice = true;     // one line: what to try
};

struct CpuFixConfig {
    bool enabledAtStart = true;
    bool timerResolution = true;
    int timerResolutionUs = 500;  // 500..15600 microseconds
    bool disablePowerThrottling = true;
    ProcessPriority processPriority = ProcessPriority::AboveNormal;
    bool threadTuning = true;
    bool threadPlacement = true;      // give the tuned threads an ideal processor (core hint)
    int workerThreads = 0;        // 0..6 extra busy background threads to give their own core (never a priority boost)
    ThreadPriority threadPriority = ThreadPriority::AboveNormal;
    bool preferPerformanceCores = true;
    bool avoidCpu0 = true;
    bool useMmcss = true;
    int sampleMs = 2000;          // 250..10000
    bool useAllCpus = true;           // let the process use every logical CPU (undo a restricted process affinity)
    bool widenThreadAffinity = false; // also widen threads the game pinned to fewer CPUs than the process may use
};

struct SyncConfig {
    bool enabledAtStart = false;   // frame-latency control is opt-in
    int maxFrameLatency = 1;       // frames the CPU may queue ahead of the GPU while it is on (1..8)
};

struct AutoTestConfig {
    int blocks = 12;                 // 8..24, multiple of 4
    int blockSeconds = 12;           // 6..60
    int warmupSeconds = 4;           // 0..blockSeconds-4 (must cover the tuner's sample interval)
    double minEffectPercent = 1.0;   // smaller effects are never reported as help or harm
};

struct DiagnosticsConfig {
    bool measureMemoryLatency = false;   // run a ~1.5 s memory-latency measurement at start (needs Log=1; uses up to 64-256 MB temporarily)
};

struct Config {
    bool enabled = true;
    bool log = false;
    Hotkey keyOverlay;
    Hotkey keyCpuFix;
    Hotkey keySync;
    Hotkey keyAutoTest;
    Hotkey keyAutoSweep;
    AutoTestConfig autoTest;
    DiagnosticsConfig diagnostics;
    SyncConfig sync;
    OverlayConfig overlay;
    CpuFixConfig cpu;
};

// Fills `cfg` with defaults, then overrides from the ini file if it exists. Unreadable or invalid values keep
// their defaults. Never fails.
void LoadConfig(const wchar_t* iniPath, Config& cfg);

}  // namespace cbf
