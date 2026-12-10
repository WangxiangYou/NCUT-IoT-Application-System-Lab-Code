#!/usr/bin/env python3
"""Per-archive actual footprint from rtthread.map (input-section attribution)."""
import re, collections

sec_re = re.compile(r'^\s*(\.[\w.\-]+)\s*$')
addr_re = re.compile(r'^\s+0x[0-9a-f]{8,16}\s+0x([0-9a-f]+)\s*(\S.*)?$')
# also handle sections with addr/size on the same line as name
same_re = re.compile(r'^\s*(\.[\w.\-]+)\s+0x[0-9a-f]{8,16}\s+0x([0-9a-f]+)\s+(\S.*)?$')

arc = collections.defaultdict(lambda: collections.defaultdict(int))
pending = None
pending_from_same = None

# Only parse the REAL link map (15193..33163): between "Linker script and memory map"
# and "OUTPUT(...)" — skips "Discarded input sections" (gc'd, line ~612).
lines = open('rtthread.map', encoding='utf-8', errors='ignore').readlines()
start = next(i for i, l in enumerate(lines) if l.startswith('Linker script and memory map'))
end = next(i for i, l in enumerate(lines) if l.startswith('OUTPUT('))

def attr(src, size):
    m = re.search(r'(lib[\w]+\.a)\(', src)
    if not m:
        m = re.search(r'build/([\w\-./]+)/([\w\-]+\.(?:o|obj))', src)
        if not m:
            return
        key = 'DIR:' + m.group(1)
    else:
        key = m.group(1)
    sec = pending or pending_from_same or ''
    cls = ('SRAM-code' if '.iram' in sec else
           'SRAM-data' if ('.bss' in sec or '.data' in sec or '.noinit' in sec or sec.startswith('.dram')) else
           'FLASH')
    arc[key][cls] += size

for line in lines[start:end]:
    m = sec_re.match(line)
    if m:
        pending = m.group(1); pending_from_same = None
        continue
    m = same_re.match(line)
    if m:
        pending_from_same = m.group(1)
        # same-line source ref?
        if m.group(3) and '.a(' in m.group(3):
            attr(m.group(3), int(m.group(2), 16))
            pending_from_same = None
        continue
    m = addr_re.match(line)
    if m:
        src = m.group(2) or ''
        if '.a(' in src or 'build/' in src:
            attr(src, int(m.group(1), 16))
            pending = None; pending_from_same = None
        elif src:
            pending = None; pending_from_same = None

rows = []
for k, d in arc.items():
    rows.append((d.get('FLASH', 0) + d.get('SRAM-code', 0) + d.get('SRAM-data', 0), k, d))
rows.sort(reverse=True)
print('%9s %9s %9s %10s  %s' % ('FLASH', 'SRAM-cd', 'SRAM-dt', 'TOTAL', 'archive/object-dir'))
for tot, k, d in rows:
    if tot == 0:
        continue
    print('%9d %9d %9d %10d  %s' % (d.get('FLASH', 0), d.get('SRAM-code', 0),
                                    d.get('SRAM-data', 0), tot, k))
print()
print('--- linked on LIB line but contributed ZERO sections (already gc-free):')
libs_on_line = ['libcore.a','libnet80211.a','libpp.a','libespnow.a','libmesh.a','libsmartconfig.a','libwapi.a',
                'libphy.a','libhal.a','libesp_system.a','libesp_common.a','libesp_hw_support.a','libc.a','libm.a']
for l in libs_on_line:
    if l not in arc:
        print(' ', l)
