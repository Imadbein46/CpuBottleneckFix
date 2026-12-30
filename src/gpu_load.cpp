#include "gpu_load.h"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <string>
#include <utility>
#include <vector>

#include "cpu_meter.h"
#include "log.h"

namespace cbf {
namespace {

struct PdhApi {
    PDH_STATUS(WINAPI* OpenQuery)(LPCWSTR, DWORD_PTR, PDH_HQUERY*) = nullptr;
    PDH_STATUS(WINAPI* AddCounter)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER*) = nullptr;
    PDH_STATUS(WINAPI* Collect)(PDH_HQUERY) = nullptr;
    PDH_STATUS(WINAPI* GetArray)(PDH_HCOUNTER, DWORD, LPDWORD, LPDWORD, PPDH_FMT_COUNTERVALUE_ITEM_W) = nullptr;
    PDH_STATUS(WINAPI* CloseQuery)(PDH_HQUERY) = nullptr;
} g_pdh;

template <class T>
void Resolve(HMODULE m, const char* name, T& fn) {
    fn = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(m, name)));
}

}  // namespace

bool GpuLoad::Open() {
    HMODULE m = LoadLibraryW(L"pdh.dll");
    if (!m) return false;
    Resolve(m, "PdhOpenQueryW", g_pdh.OpenQuery);
    Resolve(m, "PdhAddEnglishCounterW", g_pdh.AddCounter);   // English names work on every Windows language
    Resolve(m, "PdhCollectQueryData", g_pdh.Collect);
    Resolve(m, "PdhGetFormattedCounterArrayW", g_pdh.GetArray);
    Resolve(m, "PdhCloseQuery", g_pdh.CloseQuery);
    if (!g_pdh.OpenQuery || !g_pdh.AddCounter || !g_pdh.Collect || !g_pdh.GetArray || !g_pdh.CloseQuery) return false;

    PDH_HQUERY q = nullptr;
    PDH_HCOUNTER c = nullptr;
    if (g_pdh.OpenQuery(nullptr, 0, &q) != ERROR_SUCCESS) return false;
    if (g_pdh.AddCounter(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &c) != ERROR_SUCCESS) {
        g_pdh.CloseQuery(q);
        return false;
    }
    query_ = q;
    counter_ = c;
    return true;
}

double GpuLoad::Sample() {
    if (!tried_) {
        tried_ = true;
        if (!Open()) log::Write("gpu load: counters not available, the limit is judged without them");
    }
    if (!query_ || g_pdh.Collect(static_cast<PDH_HQUERY>(query_)) != ERROR_SUCCESS) return -1;
    if (!primed_) {   // a rate counter needs two collections
        primed_ = true;
        return -1;
    }
    const PDH_HCOUNTER c = static_cast<PDH_HCOUNTER>(counter_);
    DWORD bytes = 0, count = 0;
    if (g_pdh.GetArray(c, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA) || bytes == 0) return -1;
    std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> items(bytes / sizeof(PDH_FMT_COUNTERVALUE_ITEM_W) + 1);   // names are stored behind the items
    if (g_pdh.GetArray(c, PDH_FMT_DOUBLE, &bytes, &count, items.data()) != ERROR_SUCCESS) return -1;

    std::vector<std::pair<std::string, double>> values;
    values.reserve(count);
    for (DWORD i = 0; i < count; ++i) {
        // CStatus 0 = valid data, 1 = new data
        if (items[i].FmtValue.CStatus > 1 || !items[i].szName) continue;
        std::string name;
        for (const wchar_t* p = items[i].szName; *p; ++p) name.push_back(*p < 128 ? static_cast<char>(*p) : '?');
        values.emplace_back(std::move(name), items[i].FmtValue.doubleValue);
    }
    return GameGpuLoad(values, GetCurrentProcessId());
}

}  // namespace cbf
