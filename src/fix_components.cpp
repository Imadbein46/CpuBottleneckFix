#include "fix_components.h"

namespace cbf {
namespace {
struct Info {
    uint32_t component;
    const char* name;
    const char* iniKey;
    const char* off;
};
const Info kInfo[] = {
    {kCompTimer, "timer resolution", "TimerResolution", "0"},
    {kCompPower, "power throttling opt-out", "DisablePowerThrottling", "0"},
    {kCompProcessPriority, "process priority", "ProcessPriority", "Unchanged"},
    {kCompAffinity, "all-CPU affinity", "UseAllCpus", "0"},
    {kCompThreadPriority, "thread priority", "HotThreadPriority", "Unchanged"},
    {kCompThreadPlacement, "thread core placement", "ThreadPlacement", "0"},
    {kCompMmcss, "multimedia scheduler (MMCSS)", "UseMmcss", "0"},
};
const Info* Find(uint32_t c) {
    for (const Info& i : kInfo) if (i.component == c) return &i;
    return nullptr;
}
}  // namespace

const std::vector<uint32_t>& AllComponents() {
    static const std::vector<uint32_t> all = {kCompTimer, kCompPower, kCompProcessPriority, kCompAffinity, kCompThreadPriority, kCompThreadPlacement, kCompMmcss};
    return all;
}
const char* ComponentName(uint32_t c) { const Info* i = Find(c); return i ? i->name : "?"; }
const char* ComponentIniKey(uint32_t c) { const Info* i = Find(c); return i ? i->iniKey : "?"; }
const char* ComponentOffValue(uint32_t c) { const Info* i = Find(c); return i ? i->off : "0"; }

std::vector<std::string> RecommendedSettings(const std::vector<SweepRow>& rows) {
    std::vector<std::string> out;
    out.push_back("[CpuFix]");
    bool anyHelps = false;
    for (const SweepRow& r : rows) anyHelps = anyHelps || r.result.verdict == AbVerdict::Helps;
    if (!anyHelps) {
        out.push_back("Enabled=0");
        out.push_back("; no part of the fix measurably helped in this scene, so the safest setting is to leave it off");
        return out;
    }
    out.push_back("Enabled=1");
    for (const SweepRow& r : rows) {
        const bool helps = r.result.verdict == AbVerdict::Helps;
        const char* why = r.result.verdict == AbVerdict::Helps ? "helped" : (r.result.verdict == AbVerdict::Hurts ? "hurt" : (r.result.verdict == AbVerdict::NoEffect ? "no measurable effect" : "inconclusive"));
        if (helps) out.push_back(std::string("; ") + ComponentIniKey(r.component) + ": kept, it " + why);
        else out.push_back(std::string(ComponentIniKey(r.component)) + "=" + ComponentOffValue(r.component) + "   ; " + why);
    }
    return out;
}

}  // namespace cbf
