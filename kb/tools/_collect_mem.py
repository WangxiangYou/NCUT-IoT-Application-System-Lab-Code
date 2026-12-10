#!/usr/bin/env python3
"""Collect per-region usage from rtthread.map for the memory/flash report."""
import re, json

MAP = 'rtthread.map'

# region defs parsed from Memory Configuration
regions = {}
sec = None
for line in open(MAP, encoding='utf-8', errors='ignore'):
    if line.strip() == 'Memory Configuration':
        sec = 'regions'; continue
    if sec == 'regions':
        m = re.match(r'^(\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\w+)', line)
        if m and m.group(1) != '*default*':
            regions[m.group(1)] = {
                'origin': int(m.group(2), 16),
                'size': int(m.group(3), 16),
                'attr': m.group(4),
            }
        elif line.startswith('Linker script and memory map'):
            sec = 'map'
        continue
    if sec == 'map':
        # output section line:  .name         0xADDR   0xSIZE  ...
        m = re.match(r'^(\.[\w.\-]+)\s+0x([0-9a-f]{8,16})\s+0x([0-9a-f]+)', line)
        if m:
            addr = int(m.group(2), 16)
            size = int(m.group(3), 16)
            for rn, r in regions.items():
                if r['origin'] <= addr < r['origin'] + r['size']:
                    d = r.setdefault('sections', {})
                    d[m.group(1)] = d.get(m.group(1), 0) + size
                    r['used'] = r.get('used', 0) + size
                    break

out = {}
for rn, r in regions.items():
    out[rn] = {
        'origin': hex(r['origin']), 'size': r['size'], 'attr': r['attr'],
        'used': r.get('used', 0),
        'top_sections': sorted(r.get('sections', {}).items(),
                               key=lambda kv: -kv[1])[:14],
    }
print(json.dumps(out, indent=1))
