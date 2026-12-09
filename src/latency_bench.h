// Memory latency by pointer chasing: walks a randomly shuffled cycle through a region, every load depending on the
// previous one, so neither the CPU's out-of-order engine nor the hardware prefetcher can hide the latency.
// Portable standard C++ (no Windows code) so it is tested natively.
#pragma once
#include <cstdint>
#include <vector>

#include "hw_report.h"

namespace cbf {

// Regions of 8 KB, 16 KB, ... up to `maxBytes` (powers of two), each walked for about `secondsPerPoint`.
// A region that cannot be allocated is skipped. Takes roughly points * secondsPerPoint plus the setup time.
std::vector<LatencyPoint> RunLatencyBenchmark(uint64_t maxBytes, double secondsPerPoint);

}  // namespace cbf
