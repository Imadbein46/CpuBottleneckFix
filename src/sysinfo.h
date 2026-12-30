// One-time system summary for the log (CPU model, RAM, Windows build, power plan, security features that cost
// CPU time). Only written when Log=1; nothing is sent anywhere.
#pragma once

namespace cbf {
void LogSystemInfo();
// Names of the DLLs loaded in the process (to spot overlays, wrappers, second copies of graphics DLLs).
void LogLoadedModules();
// Remember which DLLs are loaded now; LogNewModules() later lists the ones that appeared since (the suspects when a hook
// is removed by another tool).
void SnapshotModules();
void LogNewModules(const char* why);
// Caches and installed memory (read-only, a few lines in the log).
void LogCacheAndMemory();
bool IsMemoryBelowRated();
// Measures memory latency on a separate short-lived thread and logs the result (about 1.5 s, temporary 64-256 MB).
void StartMemoryLatencyMeasurement();
}
