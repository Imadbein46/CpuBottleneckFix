#include "sysinfo.h"

#include <windows.h>

#include <cpuid.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "log.h"
#include "hw_report.h"
#include "latency_bench.h"
#include "power_guids.h"

namespace cbf {
namespace {

template <class T>
T Resolve(HMODULE m, const char* name) {
    return m ? reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(m, name))) : nullptr;
}

using RegGetValueWFn = LONG(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);

// -1 = unknown / not present, otherwise the DWORD value
long ReadDword(RegGetValueWFn fn, HKEY root, const wchar_t* key, const wchar_t* value) {
    if (!fn) return -1;
    DWORD data = 0, size = sizeof(data);
    if (fn(root, key, value, 0x10 /* RRF_RT_REG_DWORD */, nullptr, &data, &size) != ERROR_SUCCESS) return -1;
    return static_cast<long>(data);
}

const char* OnOff(long v) { return v < 0 ? "unknown/not set" : (v ? "ON" : "off"); }

}  // namespace

void LogSystemInfo() {
    // CPU model
    char brand[49] = {};
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid_max(0x80000000, nullptr) >= 0x80000004) {
        for (unsigned i = 0; i < 3; ++i) {
            __cpuid(0x80000002 + i, a, b, c, d);
            std::memcpy(brand + i * 16 + 0, &a, 4);
            std::memcpy(brand + i * 16 + 4, &b, 4);
            std::memcpy(brand + i * 16 + 8, &c, 4);
            std::memcpy(brand + i * 16 + 12, &d, 4);
        }
    }
    const char* p = brand;
    while (*p == ' ') ++p;

    SYSTEM_INFO si;
    GetSystemInfo(&si);
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    log::Write("system: CPU \"%s\", %lu logical processors in this group, RAM %lu MB", p, static_cast<unsigned long>(si.dwNumberOfProcessors),
               static_cast<unsigned long>(ms.ullTotalPhys / (1024ull * 1024ull)));

    // Windows version (RtlGetVersion is not subject to compatibility shims)
    struct OsVersion {
        ULONG size, major, minor, build, platform;
        WCHAR csd[128];
    } ov{};
    ov.size = sizeof(ov);
    auto rtlGetVersion = Resolve<LONG(WINAPI*)(void*)>(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (rtlGetVersion && rtlGetVersion(&ov) >= 0) log::Write("system: Windows %lu.%lu build %lu", ov.major, ov.minor, ov.build);

    // registry switches that influence CPU-bound games
    HMODULE adv = LoadLibraryW(L"advapi32.dll");
    auto regGet = Resolve<RegGetValueWFn>(adv, "RegGetValueW");
    const long hvci = ReadDword(regGet, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity", L"Enabled");
    const long vbs = ReadDword(regGet, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"EnableVirtualizationBasedSecurity");
    const long gameMode = ReadDword(regGet, HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled");
    log::Write("system: memory integrity (HVCI) %s, virtualization-based security %s, Game Mode %s", OnOff(hvci), OnOff(vbs), OnOff(gameMode));
    // Hardware-accelerated GPU scheduling: the GPU schedules its own work instead of the CPU doing it (2 = on, 1 = off)
    const long hags = ReadDword(regGet, HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode");
    log::Write("system: hardware GPU scheduling (HAGS) %s", hags == 2 ? "ON" : (hags == 1 ? "off" : "unknown/not set"));

    LogCacheAndMemory();

    // active power plan
    HMODULE pp = LoadLibraryW(L"powrprof.dll");
    auto getScheme = Resolve<DWORD(WINAPI*)(HKEY, GUID**)>(pp, "PowerGetActiveScheme");
    GUID* scheme = nullptr;
    if (getScheme && getScheme(nullptr, &scheme) == ERROR_SUCCESS && scheme) {
        static const GUID kBalanced = {0x381b4222, 0xf694, 0x41f0, {0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e}};
        static const GUID kHigh = {0x8c5e7fda, 0xe8bf, 0x4a96, {0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c}};
        static const GUID kSaver = {0xa1841308, 0x3541, 0x4fab, {0xbc, 0x81, 0xf7, 0x15, 0x56, 0xf2, 0x0b, 0x4a}};
        static const GUID kUltimate = {0xe9a42b02, 0xd5df, 0x448d, {0xaa, 0x00, 0x03, 0xf1, 0x47, 0x49, 0xeb, 0x61}};
        const char* name = "custom";
        if (IsEqualGUID(*scheme, kBalanced)) name = "Balanced";
        else if (IsEqualGUID(*scheme, kHigh)) name = "High performance";
        else if (IsEqualGUID(*scheme, kSaver)) name = "Power saver";
        else if (IsEqualGUID(*scheme, kUltimate)) name = "Ultimate performance";
        log::Write("system: power plan %s", name);

        // The plan's CPU limits (plugged-in values). Below 100 % means the plan holds the CPU back.
        static_assert(sizeof(GuidBytes) == sizeof(GUID), "GuidBytes must have the layout of GUID");
        auto readAc = Resolve<DWORD(WINAPI*)(HKEY, const GUID*, const GUID*, const GUID*, PDWORD)>(pp, "PowerReadACValueIndex");
        auto value = [&](const GuidBytes& setting) -> long {
            DWORD v = 0;
            if (!readAc || readAc(nullptr, scheme, reinterpret_cast<const GUID*>(&kGuidProcessorSubgroup), reinterpret_cast<const GUID*>(&setting), &v) != ERROR_SUCCESS) return -1;
            return static_cast<long>(v);
        };
        const long minState = value(kGuidMinProcessorState), maxState = value(kGuidMaxProcessorState), parkMin = value(kGuidCoreParkingMinCores), boost = value(kGuidPerfBoostMode);
        auto num = [](long v) { return v < 0 ? std::string("n/a") : std::to_string(v); };
        log::Write("system: power plan CPU limits (plugged in): min processor state %s%%, max processor state %s%%, core parking keeps at least %s%% of cores awake, boost mode %s (0 disabled, 1 enabled, 2 aggressive)",
                   num(minState).c_str(), num(maxState).c_str(), num(parkMin).c_str(), num(boost).c_str());
        if (maxState >= 0 && maxState < 100) log::Write("system: WARNING the power plan caps the CPU at %ld%% of its speed", maxState);
        if (parkMin >= 0 && parkMin < 100) log::Write("system: note: core parking may put up to %ld%% of the cores to sleep when they look idle", 100 - parkMin);
        if (boost == 0) log::Write("system: WARNING processor boost is disabled in the power plan");
        LocalFree(scheme);
    }
}

namespace {
std::vector<std::string> ListModuleNames() {
    std::vector<std::string> names;
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto enumModules = Resolve<BOOL(WINAPI*)(HANDLE, HMODULE*, DWORD, LPDWORD)>(k32, "K32EnumProcessModules");
    auto baseName = Resolve<DWORD(WINAPI*)(HANDLE, HMODULE, LPWSTR, DWORD)>(k32, "K32GetModuleBaseNameW");
    if (!enumModules || !baseName) return names;
    std::vector<HMODULE> mods(1024);
    DWORD needed = 0;
    if (!enumModules(GetCurrentProcess(), mods.data(), static_cast<DWORD>(mods.size() * sizeof(HMODULE)), &needed)) return names;
    const size_t count = std::min<size_t>(needed / sizeof(HMODULE), mods.size());
    for (size_t i = 0; i < count; ++i) {
        wchar_t name[128];
        if (!baseName(GetCurrentProcess(), mods[i], name, 128)) continue;
        std::string n;
        for (const wchar_t* p = name; *p && n.size() < 60; ++p) n.push_back((*p >= 32 && *p < 127) ? static_cast<char>(*p) : '?');
        names.push_back(n);
    }
    return names;
}
std::vector<std::string> g_snapshot;   // init / worker threads only, never from the render thread

void LogNames(const char* prefix, const std::vector<std::string>& names) {
    std::string line = prefix;
    for (const std::string& n : names) {
        if (line.size() + n.size() + 2 > 460) {
            log::Write("%s", line.c_str());
            line = "modules (cont.):";
        }
        line += " " + n;
    }
    log::Write("%s", line.c_str());
}
}  // namespace

void LogLoadedModules() { LogNames("modules:", ListModuleNames()); }

void SnapshotModules() { g_snapshot = ListModuleNames(); }

void LogNewModules(const char* why) {
    if (g_snapshot.empty()) return;
    const std::vector<std::string> now = ListModuleNames();
    std::vector<std::string> added;
    for (const std::string& n : now) if (std::find(g_snapshot.begin(), g_snapshot.end(), n) == g_snapshot.end()) added.push_back(n);
    if (added.empty()) {
        log::Write("modules loaded since start-up (%s): none", why);
    } else {
        LogNames((std::string("modules loaded since start-up (") + why + "):").c_str(), added);
        g_snapshot = now;   // report each batch once
    }
}

namespace {

int CountBits(ULONG_PTR m) {
    int n = 0;
    for (; m; m &= (m - 1)) ++n;
    return n;
}

std::vector<CacheRecord> CollectCaches() {
    std::vector<CacheRecord> out;
    auto fn = Resolve<BOOL(WINAPI*)(LOGICAL_PROCESSOR_RELATIONSHIP, PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, PDWORD)>(GetModuleHandleW(L"kernel32.dll"), "GetLogicalProcessorInformationEx");
    if (!fn) return out;
    DWORD len = 0;
    fn(RelationCache, nullptr, &len);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0) return out;
    std::vector<BYTE> buf(len);
    if (!fn(RelationCache, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) return out;
    for (DWORD off = 0; off + 8 <= len;) {
        auto* r = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
        if (r->Size == 0) break;
        if (r->Relationship == RelationCache) {
            CacheRecord c;
            c.level = r->Cache.Level;
            c.kind = r->Cache.Type == CacheInstruction ? 'I' : (r->Cache.Type == CacheData ? 'D' : (r->Cache.Type == CacheTrace ? 'T' : 'U'));
            c.sizeBytes = r->Cache.CacheSize;
            c.sharingCpus = CountBits(r->Cache.GroupMask.Mask);   // the first processor group is enough for the usual single-group system
            out.push_back(c);
        }
        off += r->Size;
    }
    return out;
}

std::vector<DimmInfo> ReadDimms() {
    auto fn = Resolve<UINT(WINAPI*)(DWORD, DWORD, PVOID, DWORD)>(GetModuleHandleW(L"kernel32.dll"), "GetSystemFirmwareTable");
    if (!fn) return {};
    const DWORD kRSMB = 0x52534D42;   // 'RSMB': the raw SMBIOS tables
    const UINT need = fn(kRSMB, 0, nullptr, 0);
    if (need < 8) return {};
    std::vector<BYTE> buf(need);
    const UINT got = fn(kRSMB, 0, buf.data(), need);
    if (got < 8 || got > need) return {};
    // RawSMBIOSData: Used20CallingMethod, SMBIOSMajorVersion, SMBIOSMinorVersion, DmiRevision, DWORD Length, then the table
    DWORD length = static_cast<DWORD>(buf[4]) | (static_cast<DWORD>(buf[5]) << 8) | (static_cast<DWORD>(buf[6]) << 16) | (static_cast<DWORD>(buf[7]) << 24);
    if (length > got - 8) length = got - 8;
    return ParseSmbiosDimms(buf.data() + 8, length);
}

DWORD WINAPI LatencyThread(LPVOID) {
    const std::vector<CacheRecord> caches = CollectCaches();
    const uint64_t l1 = LargestCache(caches, 1), l2 = LargestCache(caches, 2), l3 = LargestCache(caches, 3);
    const uint64_t kMB = 1024ull * 1024ull;
    uint64_t maxBytes = std::min<uint64_t>(256 * kMB, std::max<uint64_t>(64 * kMB, l3 * 4));
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) maxBytes = std::min<uint64_t>(maxBytes, ms.ullAvailPhys / 8);   // never more than an eighth of the free RAM
    if (maxBytes < 1 * kMB) {
        log::Write("memory latency: skipped, not enough free memory");
        return 0;
    }
    log::Write("memory latency: measuring (about 1-2 seconds, up to %lu MB, on a separate thread)...", static_cast<unsigned long>(maxBytes / kMB));
    const std::vector<LatencyPoint> pts = RunLatencyBenchmark(maxBytes, 0.08);
    for (const std::string& line : SummarizeLatency(pts, l1, l2, l3)) log::Write("%s", line.c_str());
    std::string curve = "memory latency curve:";
    char b[64];
    for (const LatencyPoint& p : pts) {
        std::snprintf(b, sizeof(b), " %lluK=%.1f", static_cast<unsigned long long>(p.bytes / 1024), p.ns);
        curve += b;
        if (curve.size() > 480) {
            log::Write("%s", curve.c_str());
            curve = "memory latency curve (cont.):";
        }
    }
    log::Write("%s ns", curve.c_str());
    return 0;
}

}  // namespace

bool IsMemoryBelowRated() { return MemoryBelowRated(ReadDimms()); }

void LogCacheAndMemory() {
    for (const std::string& line : SummarizeCaches(CollectCaches())) log::Write("system: %s", line.c_str());
    for (const std::string& line : SummarizeDimms(ReadDimms())) log::Write("system: %s", line.c_str());
}

void StartMemoryLatencyMeasurement() {
    if (HANDLE t = CreateThread(nullptr, 0, &LatencyThread, nullptr, 0, nullptr)) CloseHandle(t);
}

}  // namespace cbf
