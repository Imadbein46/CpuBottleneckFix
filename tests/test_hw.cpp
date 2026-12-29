// Tests for src/hw_report.* and src/latency_bench.*: cache / memory / latency reports, and robustness of the firmware parser.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/hw_report.h"
#include "../src/latency_bench.h"

using namespace cbf;
static int g_failed = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_failed; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
static bool Has(const std::vector<std::string>& v, const std::string& part) { for (const auto& s : v) if (s.find(part) != std::string::npos) return true; return false; }
static const uint64_t KB = 1024, MB = 1024 * 1024;

static CacheRecord C(int level, char kind, uint64_t size, int cpus) { CacheRecord c; c.level = level; c.kind = kind; c.sizeBytes = size; c.sharingCpus = cpus; return c; }

static void TestCaches() {
    // Intel desktop, 8 cores no SMT, one 12 MB L3 shared by all (the user's i7-9700K layout)
    std::vector<CacheRecord> intel;
    for (int i = 0; i < 8; ++i) { intel.push_back(C(1, 'D', 32 * KB, 1)); intel.push_back(C(1, 'I', 32 * KB, 1)); intel.push_back(C(2, 'U', 256 * KB, 1)); }
    intel.push_back(C(3, 'U', 12 * MB, 8));
    auto s = SummarizeCaches(intel);
    CHECK(s.size() == 1);                                   // one L3 domain: no note
    CHECK(Has(s, "L1 data 32 KB x8") && Has(s, "L1 instruction 32 KB x8") && Has(s, "L2 256 KB x8") && Has(s, "L3 12 MB x1 (8 logical CPUs each)"));
    CHECK(LargestCache(intel, 3) == 12 * MB && LargestCache(intel, 2) == 256 * KB && LargestCache(intel, 4) == 0);

    // two L3 domains of different sizes (a stacked-cache chiplet next to a normal one)
    std::vector<CacheRecord> x3d = {C(3, 'U', 96 * MB, 16), C(3, 'U', 32 * MB, 16)};
    s = SummarizeCaches(x3d);
    CHECK(s.size() == 2 && Has(s, "DIFFERENT sizes (32 MB and 96 MB)"));
    CHECK(LargestCache(x3d, 3) == 96 * MB);

    // two equal domains: a note, but not the "different" one
    s = SummarizeCaches({C(3, 'U', 16 * MB, 12), C(3, 'U', 16 * MB, 12)});
    CHECK(Has(s, "2 separate L3 domains of 16 MB each") && !Has(s, "DIFFERENT"));

    // nothing reported
    CHECK(Has(SummarizeCaches({}), "not reported"));
}

// ----------------------------------------------------------------------------------------------- SMBIOS
static std::vector<uint8_t> Type17(uint16_t sizeCode, uint8_t type, uint16_t speed, uint16_t configured, const char* locator, const char* manu, const char* part) {
    std::vector<uint8_t> d(0x22, 0);
    d[0] = 17; d[1] = 0x22;
    d[0x0C] = sizeCode & 0xFF; d[0x0D] = sizeCode >> 8;
    d[0x10] = 1; d[0x12] = type;
    d[0x15] = speed & 0xFF; d[0x16] = speed >> 8;
    d[0x17] = 2; d[0x1A] = 3;
    d[0x20] = configured & 0xFF; d[0x21] = configured >> 8;
    for (const char* s : {locator, manu, part}) { for (const char* p = s; *p; ++p) d.push_back(static_cast<uint8_t>(*p)); d.push_back(0); }
    d.push_back(0);
    return d;
}
static void Append(std::vector<uint8_t>& t, const std::vector<uint8_t>& s) { t.insert(t.end(), s.begin(), s.end()); }

static void TestDimms() {
    std::vector<uint8_t> t;
    Append(t, Type17(8192, 0x1A, 3200, 2133, "DIMM_A1", "Corsair", "CMK16GX4M2B3200C16"));
    Append(t, Type17(8192, 0x1A, 3200, 2133, "DIMM_B1", "Corsair", "CMK16GX4M2B3200C16"));
    Append(t, Type17(0, 0x1A, 0, 0, "DIMM_A2", "", ""));
    t.insert(t.end(), {127, 4, 0, 0, 0, 0});
    auto d = ParseSmbiosDimms(t.data(), t.size());
    CHECK(d.size() == 3 && d[0].sizeMB == 8192 && d[0].speedMTs == 3200 && d[0].configuredMTs == 2133 && d[0].locator == "DIMM_A1" && !d[2].populated);
    auto s = SummarizeDimms(d);
    CHECK(Has(s, "2 of 3 slots populated, 16 GB in total"));
    CHECK(Has(s, "rated 3200 MT/s, running at 2133 MT/s"));
    CHECK(Has(s, "runs slower than the speed it is rated for"));          // configured < rated
    CHECK(Has(s, "standard JEDEC speed"));                               // 2133 on DDR4
    CHECK(!Has(s, "different speeds"));

    // a kit already running at its rated speed: no complaint
    std::vector<uint8_t> fast; Append(fast, Type17(16384, 0x1A, 3600, 3600, "A1", "G.Skill", "F4-3600C16")); fast.insert(fast.end(), {127, 4, 0, 0, 0, 0});
    s = SummarizeDimms(ParseSmbiosDimms(fast.data(), fast.size()));
    CHECK(!Has(s, "slower than") && !Has(s, "JEDEC"));
    // DDR5 at 4800 is the JEDEC default; DDR5 at 6000 is not
    std::vector<uint8_t> d5; Append(d5, Type17(16384, 0x22, 6000, 4800, "A1", "X", "Y")); d5.insert(d5.end(), {127, 4, 0, 0, 0, 0});
    CHECK(Has(SummarizeDimms(ParseSmbiosDimms(d5.data(), d5.size())), "standard JEDEC speed"));
    // mixed speeds
    std::vector<uint8_t> mix; Append(mix, Type17(8192, 0x1A, 3200, 3200, "A1", "X", "Y")); Append(mix, Type17(8192, 0x1A, 2666, 2666, "B1", "X", "Y")); mix.insert(mix.end(), {127, 4, 0, 0, 0, 0});
    CHECK(Has(SummarizeDimms(ParseSmbiosDimms(mix.data(), mix.size())), "different speeds"));
    // nothing from the firmware
    CHECK(Has(SummarizeDimms({}), "not reported"));
    // type names
    CHECK(std::string(MemoryTypeName(0x1A)) == "DDR4" && std::string(MemoryTypeName(0x22)) == "DDR5" && std::string(MemoryTypeName(0x18)) == "DDR3" && std::string(MemoryTypeName(0x00)) == "unknown type" &&
          std::string(MemoryTypeName(0x77)) == "unknown type");
    // the serial number is never part of the data model or the report
    for (const auto& line : s) CHECK(line.find("serial") == std::string::npos);
}

// The firmware data is outside our control: whatever bytes arrive, the parser must neither crash, hang nor read out of bounds.
static void TestParserRobustness() {
    uint64_t x = 88172645463325252ull;
    auto rnd = [&x]() { x ^= x >> 12; x ^= x << 25; x ^= x >> 27; return x * 2685821657736338717ull; };
    std::vector<uint8_t> good;
    Append(good, Type17(8192, 0x1A, 3200, 2133, "DIMM_A1", "Corsair", "CMK16GX4M2B3200C16")); good.insert(good.end(), {127, 4, 0, 0, 0, 0});
    for (int round = 0; round < 20000; ++round) {
        std::vector<uint8_t> b;
        switch (round % 4) {
            case 0: b.resize(rnd() % 300); for (auto& v : b) v = static_cast<uint8_t>(rnd()); break;                          // pure noise
            case 1: b = good; b.resize(rnd() % (good.size() + 1)); break;                                                     // truncated at any byte
            case 2: b = good; for (int k = 0; k < 4; ++k) b[rnd() % b.size()] = static_cast<uint8_t>(rnd()); break;           // a few corrupted bytes
            default: b = good; b[1] = static_cast<uint8_t>(rnd()); break;                                                     // a corrupted length byte
        }
        auto r = ParseSmbiosDimms(b.data(), b.size());
        for (const DimmInfo& d : r) { CHECK(d.locator.size() < 4096); }
    }
    CHECK(ParseSmbiosDimms(nullptr, 100).empty());
    CHECK(ParseSmbiosDimms(good.data(), 0).empty());
    // strings: out-of-range index, empty set, unterminated text at the very end
    std::vector<uint8_t> weird = Type17(8192, 0x1A, 3200, 3200, "A", "B", "C");
    weird[0x10] = 9; weird[0x17] = 0; weird[0x1A] = 255;
    auto w = ParseSmbiosDimms(weird.data(), weird.size());
    CHECK(w.size() == 1 && w[0].locator.empty() && w[0].manufacturer.empty() && w[0].partNumber.empty());
    std::vector<uint8_t> unterminated = Type17(8192, 0x1A, 3200, 3200, "LOC", "MAN", "PART"); unterminated.resize(unterminated.size() - 3);
    CHECK(ParseSmbiosDimms(unterminated.data(), unterminated.size()).size() == 1);
    // size encodings: KB units (bit 15), "unknown" and "not installed"
    std::vector<uint8_t> kb = Type17(0x8000 | 2048, 0x1A, 0, 0, "K", "", ""); CHECK(ParseSmbiosDimms(kb.data(), kb.size())[0].sizeMB == 2);
    std::vector<uint8_t> unk = Type17(0xFFFF, 0x1A, 0, 0, "U", "", ""); CHECK(!ParseSmbiosDimms(unk.data(), unk.size())[0].populated);
}

// ----------------------------------------------------------------------------------------------- latency
static void TestLatencySummary() {
    // a typical Intel-like curve: L1 1.2 ns, L2 3.5 ns, L3 10 ns, RAM 70 ns
    std::vector<LatencyPoint> p = {{8 * KB, 1.2}, {16 * KB, 1.2}, {32 * KB, 1.3}, {64 * KB, 3.4}, {128 * KB, 3.5}, {256 * KB, 3.6}, {512 * KB, 6.0}, {1 * MB, 9.8}, {2 * MB, 10.0}, {4 * MB, 10.2},
                                   {8 * MB, 11.0}, {16 * MB, 45.0}, {32 * MB, 62.0}, {64 * MB, 70.0}};
    auto s = SummarizeLatency(p, 32 * KB, 256 * KB, 12 * MB);
    CHECK(s.size() == 2);
    CHECK(Has(s, "L1 1.2 ns (16 KB region)"));      // biggest region <= half of L1 (16 KB)
    CHECK(Has(s, "L2 3.5 ns (128 KB region)"));     // biggest region <= half of L2 (128 KB), above half of L1
    CHECK(Has(s, "L3 10.2 ns (4 MB region)"));      // biggest region <= half of L3 (6 MB), above half of L2
    CHECK(Has(s, "RAM 70.0 ns (64 MB region)"));    // the smallest region that is at least 4x the L3 (4 x 12 MB = 48 MB) is the 64 MB one
    // an L3 bigger than anything that was measured: RAM falls back to the largest region
    s = SummarizeLatency(p, 32 * KB, 256 * KB, 260 * MB);
    CHECK(Has(s, "RAM 70.0 ns (64 MB region)"));
    // unknown cache sizes (0) fall back to typical values instead of failing
    s = SummarizeLatency(p, 0, 0, 0);
    CHECK(s.size() == 2 && Has(s, "L1") && Has(s, "RAM"));
    // too few points: says so
    CHECK(Has(SummarizeLatency({{8 * KB, 1.0}}, 0, 0, 0), "not measured"));
}

static void TestLatencyBenchmark() {
    // the real benchmark, tiny: only checks that it runs, terminates and returns sane numbers (the machine decides the values)
    auto pts = RunLatencyBenchmark(1 * MB, 0.004);
    CHECK(pts.size() == 8);                                     // 8 KB .. 1 MB, powers of two
    uint64_t prev = 0;
    for (const LatencyPoint& q : pts) { CHECK(std::isfinite(q.ns) && q.ns > 0.05 && q.ns < 10000.0); CHECK(q.bytes > prev); prev = q.bytes; }
    // a dependent load cannot finish in under ~0.3 ns on any CPU (it needs several cycles): a smaller number means the compiler
    // deleted the walk, i.e. the benchmark is measuring nothing.
    CHECK(pts.front().ns >= 0.3);
    CHECK(RunLatencyBenchmark(4 * KB, 0.001).empty());          // below the first region: nothing to measure
}

int main() {
    TestCaches();
    TestDimms();
    TestParserRobustness();
    TestLatencySummary();
    TestLatencyBenchmark();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
