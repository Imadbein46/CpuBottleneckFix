#include "cpu_meter.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>

namespace cbf {

void CpuMeter::Add(uint64_t nowMs, const MeterSample& s) {
    while (!samples_.empty() && samples_.front().first + kWindowMs <= nowMs) samples_.pop_front();
    if (s.bound != Bound::Unknown) samples_.emplace_back(nowMs, s);
}

MeterReport CpuMeter::Report(uint64_t nowMs) const {
    MeterReport r;
    int cpu = 0, gpu = 0, blocked = 0, driver = 0, otherKnown = 0;
    double other = 0, load = 0, kernel = 0;
    for (const auto& entry : samples_) {
        if (entry.first + kWindowMs <= nowMs) continue;
        const MeterSample& s = entry.second;
        ++r.seconds;
        if (s.bound == Bound::GpuOrVsync) ++gpu;
        if (s.bound != Bound::Cpu) continue;
        ++cpu;                                   // the evidence below comes from CPU-limited seconds only
        blocked += s.coresBlocked ? 1 : 0;
        driver += s.driverThread ? 1 : 0;
        load += s.processLoad;
        kernel += s.kernelShare;
        if (s.otherCpu >= 0) {
            other += s.otherCpu;
            ++otherKnown;
        }
    }
    if (r.seconds > 0) {
        r.cpuPercent = cpu * 100 / r.seconds;
        r.gpuPercent = gpu * 100 / r.seconds;
    }
    if (otherKnown) r.otherPercent = static_cast<int>(other * 100.0 / otherKnown + 0.5);
    if (r.seconds < kMinSamples) return r;

    if (r.cpuPercent < 50) {
        r.advice = r.gpuPercent >= 70 ? Advice::GpuLimit : Advice::None;
    } else if (blocked * 2 > cpu) {
        r.advice = Advice::LiftCoreLimit;
    } else if (r.otherPercent >= 20) {
        r.advice = Advice::CloseOtherPrograms;
    } else if (load / cpu >= 0.85) {
        r.advice = Advice::AllCoresBusy;
    } else if (kernel / cpu >= 0.30) {
        r.advice = Advice::KernelTime;
    } else if (driver * 2 > cpu) {
        r.advice = Advice::DriverThread;
    } else {
        r.advice = Advice::GameThread;
    }
    return r;
}

std::string AdviceText(const MeterReport& r, const char* api) {
    switch (r.advice) {
        case Advice::Measuring: return "";
        case Advice::None: return "No single limit (frame cap, loading or mixed)";
        case Advice::GpuLimit: return "CPU is fine: lower resolution/GPU settings or check vsync";
        case Advice::LiftCoreLimit: return "Try: CPU fix ON (game is blocked from some CPU cores)";
        case Advice::CloseOtherPrograms: {
            char b[96];
            std::snprintf(b, sizeof(b), "Try: close other programs (they use %d%% of the CPU)", r.otherPercent);
            return b;
        }
        case Advice::AllCoresBusy: return "Try: all cores busy, lower crowds/physics/view distance";
        case Advice::KernelTime: return "Try: high system time, check antivirus and drivers";
        case Advice::DriverThread: {
            // DXVK translates Direct3D 8-11 to Vulkan; it does not apply to D3D12, Vulkan or OpenGL games
            const std::string a = api ? api : "";
            const bool dxvk = a.find("Direct3D 8") != std::string::npos || a.find("Direct3D 9") != std::string::npos || a.find("D3D10/11") != std::string::npos;
            return dxvk ? "Try: driver thread is the limit, test DXVK (if not D3D12)" : "Try: driver thread is the limit, test another renderer";
        }
        case Advice::GameThread: return "Try: lower crowds/view distance/shadows, or frame gen";
    }
    return "";
}

double CpuSaturation(double processLoad, double otherCpu, int allowedCpus, int systemCpus) {
    if (otherCpu < 0 || allowedCpus <= 0 || systemCpus <= 0) return processLoad;
    return std::max(processLoad, std::min(1.0, otherCpu + processLoad * allowedCpus / systemCpus));
}

bool IsGraphicsDriverThread(const std::string& label) {
    const size_t open = label.rfind('['), close = label.rfind(']');
    if (open == std::string::npos || close == std::string::npos || close <= open) return false;
    std::string m = label.substr(open + 1, close - open - 1);
    for (char& c : m) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (label.find("dxvk") != std::string::npos) return false;   // already on DXVK: never suggest it again
    static const char* const prefixes[] = {"nvwgf2um", "nvd3dum", "nvoglv", "atidxx", "atiumd", "atioglxx", "atio6axx", "amdxx", "amdxc",
                                           "amdvlk", "amdumd", "igd", "igvk", "ig4icd", "ig75icd", "ig9icd", "ig11icd", "ig12icd",
                                           "d3d9.dll", "d3d10", "d3d11.dll", "d3d12", "opengl32.dll"};
    return std::any_of(std::begin(prefixes), std::end(prefixes), [&m](const char* p) { return m.rfind(p, 0) == 0; });
}

double GameGpuLoad(const std::vector<std::pair<std::string, double>>& instances, uint32_t pid) {
    const std::string mine = "pid_" + std::to_string(pid) + "_";
    std::map<std::string, double> own;       // adapter -> this process's 3D use
    std::map<std::string, double> engines;   // adapter|engine -> use by all processes
    for (const auto& it : instances) {
        const std::string& n = it.first;
        const size_t luid = n.find("luid_"), phys = n.find("_phys_");
        if (luid == std::string::npos || phys == std::string::npos || phys < luid) continue;
        if (n.find("engtype_3D") == std::string::npos) continue;
        const std::string adapter = n.substr(luid, phys - luid);
        engines[adapter + "|" + n.substr(phys)] += it.second;
        if (n.rfind(mine, 0) == 0) own[adapter] += it.second;
    }
    std::string game;
    double most = 0;
    for (const auto& a : own) {
        if (a.second > most) {
            most = a.second;
            game = a.first;
        }
    }
    if (game.empty()) return -1;
    double busiest = 0;
    for (const auto& e : engines) {
        if (e.first.rfind(game + "|", 0) == 0) busiest = std::max(busiest, e.second);
    }
    return std::min(1.0, busiest / 100.0);
}

}  // namespace cbf
