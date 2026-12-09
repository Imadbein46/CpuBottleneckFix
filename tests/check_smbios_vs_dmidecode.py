#!/usr/bin/env python3
# Cross-checks src/hw_report.cpp's SMBIOS parser against dmidecode (an independent implementation) on synthetic tables.
# Needs: dmidecode, g++. Run: python3 tests/check_smbios_vs_dmidecode.py
import os, re, struct, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
TYPES = {"DDR3": 0x18, "DDR4": 0x1A, "LPDDR4": 0x1E, "DDR5": 0x22}

def t17(locator, manu, part, size_code, ext_size, mtype, speed, speed_ext, conf, conf_ext, handle):
    d = bytearray(0x5C)
    d[0] = 17; d[1] = 0x5C; struct.pack_into("<H", d, 2, handle)
    struct.pack_into("<H", d, 4, 0x1000)            # physical memory array handle
    struct.pack_into("<H", d, 6, 0xFFFE)            # no error information
    struct.pack_into("<H", d, 8, 64); struct.pack_into("<H", d, 10, 64)   # total / data width
    struct.pack_into("<H", d, 0x0C, size_code)
    d[0x0E] = 0x09                                  # form factor: DIMM
    strings = [s for s in (locator, manu, part) if s]
    idx = {s: i + 1 for i, s in enumerate(strings)}
    d[0x10] = idx.get(locator, 0)
    d[0x12] = mtype
    struct.pack_into("<H", d, 0x15, speed)
    d[0x17] = idx.get(manu, 0)
    d[0x1A] = idx.get(part, 0)
    struct.pack_into("<I", d, 0x1C, ext_size)
    struct.pack_into("<H", d, 0x20, conf)
    struct.pack_into("<I", d, 0x54, speed_ext); struct.pack_into("<I", d, 0x58, conf_ext)
    blob = b"".join(s.encode() + b"\0" for s in strings) + b"\0" if strings else b"\0\0"
    return bytes(d) + blob

def t0():   # a BIOS information structure the parser must skip
    d = bytearray(0x18); d[0] = 0; d[1] = 0x18
    d[4] = 1; d[5] = 2
    return bytes(d) + b"VendorX\0" + b"1.0\0" + b"\0"

CASES = [   # (locator, manufacturer, part, size_code, ext_size, type, speed, speed_ext, conf, conf_ext)
    ("DIMM_A1", "Corsair", "CMK16GX4M2B3200C16", 8192, 0, "DDR4", 3200, 0, 2133, 0),
    ("DIMM_B1", "Samsung", "M378A2K43CB1-CTD", 16384, 0, "DDR4", 3200, 0, 3200, 0),
    ("DIMM_A2", "", "", 0, 0, "DDR4", 0, 0, 0, 0),                                   # empty slot
    ("DIMM_C1", "Kingston", "KF560C36-32", 0x7FFF, 32768, "DDR5", 0xFFFF, 6400, 0xFFFF, 6000),   # extended size and speeds
    ("DIMM_D1", "Micron", "8KTF51264", 4096, 0, "DDR3", 1600, 0, 1333, 0),
]
table = t0()
for i, c in enumerate(CASES):
    table += t17(c[0], c[1], c[2], c[3], c[4], TYPES[c[5]], c[6], c[7], c[8], c[9], 0x1100 + i)
table += bytes([127, 4, 0xFF, 0xFF, 0, 0])      # end-of-table

tmp = tempfile.mkdtemp()
raw = os.path.join(tmp, "table.bin"); open(raw, "wb").write(table)
# SMBIOS 2.x entry point followed by the table (what dmidecode --from-dump reads)
ep = bytearray(0x1F); ep[0:4] = b"_SM_"; ep[5] = 0x1F; ep[6] = 2; ep[7] = 8
struct.pack_into("<H", ep, 8, 0x5C + 40); ep[0x10:0x15] = b"_DMI_"
struct.pack_into("<H", ep, 0x16, len(table)); struct.pack_into("<I", ep, 0x18, 0x20); struct.pack_into("<H", ep, 0x1C, len(CASES) + 2); ep[0x1E] = 0x28
ep[0x15] = (-sum(ep[0x10:0x1F])) & 0xFF; ep[4] = (-sum(ep)) & 0xFF
dump = os.path.join(tmp, "dump.bin"); open(dump, "wb").write(bytes(ep) + b"\0" + table)   # entry point padded to 0x20, table at 0x20

exe = os.path.join(tmp, "smbios_dump")
subprocess.check_call(["g++", "-std=c++17", "-O1", "-fsanitize=address,undefined", "-I", os.path.join(ROOT, "src"), os.path.join(HERE, "smbios_dump.cpp"), os.path.join(ROOT, "src", "hw_report.cpp"), "-o", exe])
mine = subprocess.check_output([exe, raw], text=True).strip().splitlines()

ref_txt = subprocess.run(["dmidecode", "--from-dump", dump, "-t", "17"], capture_output=True, text=True)
if "Memory Device" not in ref_txt.stdout:
    print("dmidecode could not read the synthetic dump:\n", ref_txt.stdout[:600], ref_txt.stderr[:600]); sys.exit(2)
ref = []
for block in ref_txt.stdout.split("Memory Device")[1:]:
    g = lambda k: (re.search(r"^\s*" + k + r": (.*)$", block, re.M) or [None, ""])[1].strip()
    size = g("Size"); m = re.match(r"(\d+) (MB|GB|kB)", size)
    mb = 0 if not m else (int(m.group(1)) * (1024 if m.group(2) == "GB" else (1 if m.group(2) == "MB" else 0)))
    num = lambda k: (lambda v: int(v.split()[0]) if v and v[0].isdigit() else 0)(g(k))
    ref.append("%d|%s|%d|%d|%s|%s|%s" % (mb, g("Type"), num("Speed"), num("Configured Memory Speed"), g("Locator"), g("Manufacturer").replace("Not Specified", ""), g("Part Number").replace("Not Specified", "")))
print("%-62s | %s" % ("dmidecode", "this project's parser"))
ok = True
for a, b in zip(ref, mine):
    same = a == b; ok &= same
    print("%-62s | %-62s %s" % (a, b, "OK" if same else "*** DIFFERENT ***"))
if len(ref) != len(mine): ok = False; print("different number of modules: dmidecode %d, parser %d" % (len(ref), len(mine)))
print("RESULT:", "parser agrees with dmidecode on every field" if ok else "MISMATCH")
sys.exit(0 if ok else 1)
