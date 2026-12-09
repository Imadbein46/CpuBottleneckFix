// Prints what ParseSmbiosDimms() reads from a raw SMBIOS structure table file (used by check_smbios_vs_dmidecode.py).
#include <cstdio>
#include <vector>
#include "../src/hw_report.h"
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    FILE* f = std::fopen(argv[1], "rb"); if (!f) return 2;
    std::vector<unsigned char> buf(1 << 20); size_t n = std::fread(buf.data(), 1, buf.size(), f); std::fclose(f);
    for (const cbf::DimmInfo& d : cbf::ParseSmbiosDimms(buf.data(), n))
        std::printf("%u|%s|%u|%u|%s|%s|%s\n", d.sizeMB, cbf::MemoryTypeName(d.type), d.speedMTs, d.configuredMTs, d.locator.c_str(), d.manufacturer.c_str(), d.partNumber.c_str());
}
