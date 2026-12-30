// Read-only reports about the CPU caches and the installed memory, plus the logic that turns a memory-latency
// measurement into a short summary. Pure logic (no Windows code) so it is unit-tested natively.
//
// None of this changes any setting: cache size and memory speed are hardware. The point is to show what the machine
// really has, because a game thread that is "100% busy" is often waiting for memory.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cbf {

// ---------------------------------------------------------------- CPU caches
struct CacheRecord {
    int level = 0;                 // 1, 2, 3
    char kind = 'U';               // 'U' unified, 'I' instruction, 'D' data, 'T' trace
    uint64_t sizeBytes = 0;
    int sharingCpus = 0;           // logical CPUs that share this cache instance
};

// One line per kind of cache ("L3 12 MB x1, shared by 8 logical CPUs") plus factual notes, e.g. when the CPU has
// several L3 domains of different sizes (stacked-cache chiplets on some AMD CPUs).
std::vector<std::string> SummarizeCaches(const std::vector<CacheRecord>& caches);
uint64_t LargestCache(const std::vector<CacheRecord>& caches, int level);   // size of one instance, 0 if none

// ---------------------------------------------------------------- installed memory (SMBIOS type 17)
struct DimmInfo {
    std::string locator, manufacturer, partNumber;   // the serial number is deliberately not read
    uint32_t sizeMB = 0;                              // 0 = empty slot
    uint8_t type = 0;                                 // SMBIOS memory type code (0x1A DDR4, 0x22 DDR5, ...)
    uint32_t speedMTs = 0;                            // what the module is rated for (0 = unknown)
    uint32_t configuredMTs = 0;                       // what it is actually running at (0 = unknown)
    bool populated = false;
};

// `table` is the SMBIOS structure table (the bytes after the 8-byte header of GetSystemFirmwareTable('RSMB')).
// The data comes from firmware, so any bytes are tolerated: the parser never reads out of bounds.
std::vector<DimmInfo> ParseSmbiosDimms(const uint8_t* table, size_t length);
const char* MemoryTypeName(uint8_t code);
std::vector<std::string> SummarizeDimms(const std::vector<DimmInfo>& dimms);
bool MemoryBelowRated(const std::vector<DimmInfo>& dimms);   // a module runs slower than it is rated for

// ---------------------------------------------------------------- memory latency
struct LatencyPoint {
    uint64_t bytes = 0;   // size of the memory region walked
    double ns = 0;        // average time of one dependent random access
};

// Picks a representative latency for each level (the biggest region that still fits in half of that cache, and the
// smallest region at least 4x the last-level cache for RAM) and says it in a line. Sizes of 0 fall back to typical values.
std::vector<std::string> SummarizeLatency(const std::vector<LatencyPoint>& points, uint64_t l1Bytes, uint64_t l2Bytes, uint64_t l3Bytes);

}  // namespace cbf
