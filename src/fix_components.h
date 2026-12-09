// The CPU fix is made of independent parts. Naming them lets the A/B test switch ONE part at a time and lets the
// result be turned into concrete ini settings. Pure logic (no Windows code), unit-tested natively.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ab_test.h"

namespace cbf {

enum FixComponent : uint32_t {
    kCompTimer = 1,            // finer timer resolution
    kCompPower = 2,            // opt out of power throttling (EcoQoS)
    kCompProcessPriority = 4,  // process priority class
    kCompAffinity = 8,         // let the process use every logical CPU
    kCompThreadPriority = 16,  // higher priority for the presenting / main thread
    kCompThreadPlacement = 32, // ideal processor (core hint) for those threads
    kCompMmcss = 64,           // multimedia scheduler class for the presenting thread
    kCompAll = 127
};

const std::vector<uint32_t>& AllComponents();
const char* ComponentName(uint32_t component);      // "timer resolution"
const char* ComponentIniKey(uint32_t component);    // key in [CpuFix]
const char* ComponentOffValue(uint32_t component);  // value that switches it off: "0" or "Unchanged"

struct SweepRow {
    uint32_t component = 0;
    AbResult result;
};

// Turns the results of a sweep into ini lines for the [CpuFix] section: parts that helped stay, everything else is
// switched off, and when nothing helped the whole fix is left off.
std::vector<std::string> RecommendedSettings(const std::vector<SweepRow>& rows);

}  // namespace cbf
