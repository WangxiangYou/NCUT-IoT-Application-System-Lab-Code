#!/usr/bin/env python3
"""Sum actual footprint of libmesh.a input sections from rtthread.map (v2)."""
import re

sec_re = re.compile(r'^\s*(\.[\w.\-]+)\s*$')                     # section name line
addr_re = re.compile(r'^\s+0x[0-9a-f]{8,16}\s+0x([0-9a-f]+)\s*(\S.*)?$')  # addr size [source]
total = {}
count = 0
pending = None
for line in open('rtthread.map', encoding='utf-8', errors='ignore'):
    m = sec_re.match(line)
    if m:
        pending = m.group(1)
        continue
    m = addr_re.match(line)
    if m and pending and 'libmesh.a(' in (m.group(2) or ''):
        size = int(m.group(1), 16)
        sec = pending
        cls = ('SRAM-code' if '.iram' in sec else
               'SRAM-data' if ('.bss' in sec or '.data' in sec or '.noinit' in sec or sec.startswith('.dram')) else
               'FLASH')
        total[cls] = total.get(cls, 0) + size
        count += 1
        pending = None
        continue
    if m and pending:
        # addr/size line without libmesh source -> this pending section belongs to someone else
        pending = None
print('input sections from libmesh.a:', count)
t = 0
for k in ('SRAM-code', 'SRAM-data', 'FLASH'):
    v = total.get(k, 0)
    t += v
    print('%-9s %9d B (%7.1f KB)' % (k, v, v / 1024))
print('TOTAL     %9d B (%7.1f KB)' % (t, t / 1024))
