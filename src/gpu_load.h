// How busy the GPU is, from the same Windows performance counters Task Manager uses (Windows 10 1709+).
// pdh.dll is loaded at run time; where the counters do not exist Sample() simply returns -1.
// Use from one thread only (the plugin's worker thread).
#pragma once

namespace cbf {

class GpuLoad {
public:
    double Sample();   // 0..1, or -1 = unknown. Call about once per second (the first call only takes a baseline).

private:
    bool Open();
    void* query_ = nullptr;
    void* counter_ = nullptr;
    bool tried_ = false;
    bool primed_ = false;
};

}  // namespace cbf
