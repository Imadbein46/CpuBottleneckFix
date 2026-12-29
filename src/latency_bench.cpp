#include "latency_bench.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <new>

namespace cbf {
namespace {

constexpr size_t kLine = 64;                       // one node per cache line
struct Node { uint32_t next; uint8_t pad[kLine - sizeof(uint32_t)]; };
static_assert(sizeof(Node) == kLine, "one node must be exactly one cache line");

struct Xorshift {
    uint64_t s;
    uint64_t next() { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 2685821657736338717ull; }
};

volatile uint32_t g_sink = 0;   // keeps the walk from being optimised away

double Seconds(std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

// Average time of one dependent load, in ns, for a region of `count` nodes. Returns <0 if it cannot be allocated.
// The minimum of `repeats` runs rejects interference from other threads (a game loading in parallel): noise only ever adds time.
double ChaseNs(size_t count, double seconds, int repeats) {
    uint8_t* raw = new (std::nothrow) uint8_t[count * kLine + kLine];
    if (!raw) return -1.0;
    void* aligned = raw;
    size_t space = count * kLine + kLine;
    if (!std::align(kLine, count * kLine, aligned, space)) { delete[] raw; return -1.0; }   // cannot fail: one spare line was allocated
    Node* nodes = static_cast<Node*>(aligned);

    // Sattolo's algorithm: a random permutation that is ONE cycle through every node
    uint32_t* order = new (std::nothrow) uint32_t[count];
    if (!order) { delete[] raw; return -1.0; }
    for (size_t i = 0; i < count; ++i) order[i] = static_cast<uint32_t>(i);
    Xorshift rng{0x9E3779B97F4A7C15ull ^ count};
    for (size_t i = count - 1; i > 0; --i) {
        const size_t j = static_cast<size_t>(rng.next() % i);   // j < i, never i itself: that is what keeps it a single cycle
        const uint32_t t = order[i]; order[i] = order[j]; order[j] = t;
    }
    for (size_t i = 0; i < count; ++i) nodes[i].next = order[i];
    delete[] order;

    uint32_t idx = 0;
    for (size_t i = 0; i < count; ++i) idx = nodes[idx].next;   // one lap to bring everything into the caches it will fit in

    double best = -1.0;
    for (int r = 0; r < repeats; ++r) {
        uint64_t steps = 0;
        const auto t0 = std::chrono::steady_clock::now();
        auto t1 = t0;
        do {
            for (int k = 0; k < 4096; ++k) idx = nodes[idx].next;
            steps += 4096;
            t1 = std::chrono::steady_clock::now();
        } while (Seconds(t0, t1) < seconds / repeats);
        const double ns = Seconds(t0, t1) * 1e9 / static_cast<double>(steps);
        if (best < 0 || ns < best) best = ns;
    }
    g_sink = idx;   // keeps the whole walk alive: without a use of idx the compiler may delete it and report ~0 ns
    delete[] raw;
    return best;
}

}  // namespace

std::vector<LatencyPoint> RunLatencyBenchmark(uint64_t maxBytes, double secondsPerPoint) {
    std::vector<LatencyPoint> out;
    for (uint64_t bytes = 8ull * 1024; bytes <= maxBytes; bytes *= 2) {
        const double ns = ChaseNs(static_cast<size_t>(bytes / kLine), secondsPerPoint, 3);
        if (ns > 0) out.push_back({bytes, ns});
    }
    return out;
}

}  // namespace cbf
