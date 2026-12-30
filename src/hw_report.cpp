#include "hw_report.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <tuple>

namespace cbf {
namespace {
#include "memtype_names.inc"

std::string Size(uint64_t bytes) {
    char b[48];
    if (bytes >= (1ull << 30) && bytes % (1ull << 30) == 0) std::snprintf(b, sizeof(b), "%llu GB", static_cast<unsigned long long>(bytes >> 30));
    else if (bytes >= (1ull << 20) && bytes % (1ull << 20) == 0) std::snprintf(b, sizeof(b), "%llu MB", static_cast<unsigned long long>(bytes >> 20));
    else if (bytes >= 1024) std::snprintf(b, sizeof(b), "%llu KB", static_cast<unsigned long long>(bytes >> 10));
    else std::snprintf(b, sizeof(b), "%llu B", static_cast<unsigned long long>(bytes));
    return b;
}
const char* KindName(char k) {
    switch (k) {
        case 'I': return "instruction";
        case 'D': return "data";
        case 'T': return "trace";
        default: return "unified";
    }
}
}  // namespace

// ------------------------------------------------------------------------------------------------ caches

uint64_t LargestCache(const std::vector<CacheRecord>& caches, int level) {
    uint64_t best = 0;
    for (const CacheRecord& c : caches) if (c.level == level) best = std::max(best, c.sizeBytes);
    return best;
}

std::vector<std::string> SummarizeCaches(const std::vector<CacheRecord>& caches) {
    std::vector<std::string> out;
    if (caches.empty()) {
        out.push_back("cache: not reported by Windows");
        return out;
    }
    // group identical caches: (level, kind, size, sharing) -> how many instances
    std::map<std::tuple<int, char, uint64_t, int>, int> groups;
    for (const CacheRecord& c : caches) ++groups[std::make_tuple(c.level, c.kind, c.sizeBytes, c.sharingCpus)];
    std::string line = "cache:";
    for (const auto& g : groups) {
        const int level = std::get<0>(g.first);
        const char kind = std::get<1>(g.first);
        const uint64_t size = std::get<2>(g.first);
        const int sharing = std::get<3>(g.first);
        char b[160];
        std::snprintf(b, sizeof(b), " L%d%s%s %s x%d (%d logical CPU%s each);", level, kind == 'U' ? "" : " ", kind == 'U' ? "" : KindName(kind), Size(size).c_str(), g.second, sharing,
                      sharing == 1 ? "" : "s");
        line += b;
    }
    out.push_back(line);

    // L3 domains: several domains of different sizes means a stacked-cache chiplet or similar
    std::vector<uint64_t> l3;
    for (const CacheRecord& c : caches) if (c.level == 3) l3.push_back(c.sizeBytes);
    if (l3.size() > 1) {
        const uint64_t mn = *std::min_element(l3.begin(), l3.end()), mx = *std::max_element(l3.begin(), l3.end());
        char b[220];
        if (mn != mx) {
            std::snprintf(b, sizeof(b), "cache: note: %d separate L3 domains of DIFFERENT sizes (%s and %s). Threads in the bigger domain get more cache; where a thread runs matters.",
                          static_cast<int>(l3.size()), Size(mn).c_str(), Size(mx).c_str());
        } else {
            std::snprintf(b, sizeof(b), "cache: note: %d separate L3 domains of %s each; threads in different domains do not share cache.", static_cast<int>(l3.size()), Size(mx).c_str());
        }
        out.push_back(b);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ SMBIOS memory

const char* MemoryTypeName(uint8_t code) { return (code >= 0x01 && code <= 0x24) ? kSmbiosMemoryTypes[code - 1] : "unknown type"; }

namespace {
uint16_t W(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t D(const uint8_t* p) { return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24); }

// the string with 1-based index `idx` of the string set that follows the formatted area (which has `length` bytes)
std::string SmbiosString(const uint8_t* table, size_t tableLen, size_t structOff, size_t length, int idx) {
    if (idx <= 0) return "";
    size_t p = structOff + length;
    for (int i = 1; p < tableLen; ++i) {
        size_t e = p;
        while (e < tableLen && table[e] != 0) ++e;
        if (i == idx) {
            std::string s(reinterpret_cast<const char*>(table + p), e - p);
            while (!s.empty() && s.back() == ' ') s.pop_back();
            for (char& c : s) if (c < 32 || c > 126) c = '?';
            return s;
        }
        if (e + 1 >= tableLen || table[e + 1] == 0) break;   // double NUL (or the table ends): no more strings
        p = e + 1;
    }
    return "";
}
}  // namespace

std::vector<DimmInfo> ParseSmbiosDimms(const uint8_t* t, size_t len) {
    std::vector<DimmInfo> out;
    size_t off = 0;
    while (t && off + 4 <= len) {
        const uint8_t type = t[off], length = t[off + 1];
        if (length < 4 || off + length > len) break;
        // end of this structure's string set: a double NUL
        size_t p = off + length;
        if (p + 1 < len && t[p] == 0 && t[p + 1] == 0) {
            p += 2;
        } else {
            while (p + 1 < len && !(t[p] == 0 && t[p + 1] == 0)) ++p;
            p += 2;
        }
        if (type == 127) break;   // end-of-table
        if (type == 17 && length >= 0x15) {
            const uint8_t* d = t + off;
            DimmInfo m;
            const uint16_t size = W(d + 0x0C);
            if (size == 0 || size == 0xFFFF) m.sizeMB = 0;   // 0 = no module installed, 0xFFFF = unknown: both count as not populated
            else if (size == 0x7FFF) m.sizeMB = length >= 0x20 ? (D(d + 0x1C) & 0x7FFFFFFFu) : 0;
            else m.sizeMB = (size & 0x8000) ? static_cast<uint32_t>((size & 0x7FFF) / 1024) : size;   // bit 15: KB, else MB
            m.populated = m.sizeMB > 0;
            m.locator = SmbiosString(t, len, off, length, d[0x10]);
            if (length >= 0x13) m.type = d[0x12];
            if (length >= 0x17) {
                const uint16_t sp = W(d + 0x15);
                m.speedMTs = sp == 0xFFFF ? (length >= 0x5C ? D(d + 0x54) : 0) : sp;
            }
            if (length >= 0x18) m.manufacturer = SmbiosString(t, len, off, length, d[0x17]);
            if (length >= 0x1B) m.partNumber = SmbiosString(t, len, off, length, d[0x1A]);
            if (length >= 0x22) {
                const uint16_t cs = W(d + 0x20);
                m.configuredMTs = cs == 0xFFFF ? (length >= 0x5C ? D(d + 0x58) : 0) : cs;
            }
            out.push_back(m);
        }
        off = p;
    }
    return out;
}

bool MemoryBelowRated(const std::vector<DimmInfo>& dimms) {
    for (const DimmInfo& d : dimms) {
        if (d.populated && d.configuredMTs && d.speedMTs && d.configuredMTs < d.speedMTs) return true;
    }
    return false;
}

std::vector<std::string> SummarizeDimms(const std::vector<DimmInfo>& dimms) {
    std::vector<std::string> out;
    uint32_t totalMB = 0;
    int populated = 0, slots = static_cast<int>(dimms.size());
    for (const DimmInfo& d : dimms) if (d.populated) { totalMB += d.sizeMB; ++populated; }
    if (slots == 0) {
        out.push_back("memory: not reported by the firmware");
        return out;
    }
    char b[300];
    std::snprintf(b, sizeof(b), "memory: %d of %d slots populated, %u GB in total", populated, slots, totalMB / 1024);
    out.push_back(b);

    bool belowRated = false, mixedSpeed = false, atJedec = false;
    uint32_t firstConfigured = 0;
    uint8_t type = 0;
    for (const DimmInfo& d : dimms) {
        if (!d.populated) continue;
        std::string who = d.manufacturer.empty() ? d.partNumber : (d.partNumber.empty() ? d.manufacturer : d.manufacturer + " " + d.partNumber);
        char sp[80];
        if (d.configuredMTs && d.speedMTs) std::snprintf(sp, sizeof(sp), "rated %u MT/s, running at %u MT/s", d.speedMTs, d.configuredMTs);
        else if (d.configuredMTs) std::snprintf(sp, sizeof(sp), "running at %u MT/s", d.configuredMTs);
        else if (d.speedMTs) std::snprintf(sp, sizeof(sp), "rated %u MT/s", d.speedMTs);
        else std::snprintf(sp, sizeof(sp), "speed not reported");
        std::snprintf(b, sizeof(b), "memory: %s: %u GB %s, %s%s%s", d.locator.empty() ? "slot" : d.locator.c_str(), d.sizeMB / 1024, MemoryTypeName(d.type), sp, who.empty() ? "" : ", ", who.c_str());
        out.push_back(b);
        if (d.configuredMTs && d.speedMTs && d.configuredMTs < d.speedMTs) belowRated = true;
        if (firstConfigured && d.configuredMTs && d.configuredMTs != firstConfigured) mixedSpeed = true;
        if (!firstConfigured) firstConfigured = d.configuredMTs;
        type = d.type;
    }
    // 2133 / 2400 / 2666 are the JEDEC defaults of DDR4 and 4800 the first of DDR5: the speed a module runs at when no
    // XMP / EXPO profile is enabled. Kits sold at a higher speed show exactly this until the profile is switched on.
    if ((type == 0x1A && (firstConfigured == 2133 || firstConfigured == 2400 || firstConfigured == 2666)) || (type == 0x22 && firstConfigured == 4800)) atJedec = true;
    if (belowRated) out.push_back("memory: note: a module runs slower than the speed it is rated for; check the memory profile (XMP / EXPO / DOCP) in the BIOS");
    if (mixedSpeed) out.push_back("memory: note: the modules run at different speeds, so the slowest one sets the pace");
    if (atJedec) out.push_back("memory: note: the memory runs at a standard JEDEC speed. If the kit is sold at a higher speed (see its label), an XMP / EXPO profile in the BIOS would raise it; game logic is sensitive to memory speed and latency");
    return out;
}

// ------------------------------------------------------------------------------------------------ latency summary

std::vector<std::string> SummarizeLatency(const std::vector<LatencyPoint>& pts, uint64_t l1, uint64_t l2, uint64_t l3) {
    std::vector<std::string> out;
    if (pts.size() < 3) {
        out.push_back("memory latency: not measured");
        return out;
    }
    if (l1 == 0) l1 = 32ull * 1024;
    if (l2 == 0) l2 = 256ull * 1024;
    if (l3 == 0) l3 = 8ull * 1024 * 1024;
    // the biggest region that fits in half of a cache; for RAM the smallest region of at least 4x the last-level cache
    auto fitsIn = [&pts](uint64_t cacheBytes, uint64_t minBytes) -> const LatencyPoint* {
        const LatencyPoint* best = nullptr;
        for (const LatencyPoint& p : pts) if (p.bytes <= cacheBytes / 2 && p.bytes > minBytes) best = &p;
        return best;
    };
    const LatencyPoint* a = fitsIn(l1, 0);
    const LatencyPoint* b = fitsIn(l2, l1 / 2);
    const LatencyPoint* c = fitsIn(l3, l2 / 2);
    const LatencyPoint* r = nullptr;
    for (const LatencyPoint& p : pts) if (p.bytes >= 4 * l3) { r = &p; break; }
    if (!r) r = &pts.back();
    std::string line = "memory latency (random dependent loads):";
    char buf[96];
    auto add = [&](const char* name, const LatencyPoint* p) {
        if (!p) return;
        std::snprintf(buf, sizeof(buf), " %s %.1f ns (%s region);", name, p->ns, Size(p->bytes).c_str());
        line += buf;
    };
    add("L1", a); add("L2", b); add("L3", c); add("RAM", r);
    out.push_back(line);
    out.push_back("memory latency: measured with random access, so RAM includes address-translation (TLB) misses; it is the cost a game pays for scattered data, not the datasheet figure");
    return out;
}

}  // namespace cbf
