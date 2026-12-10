#!/usr/bin/env python3
"""Parse ESP firmware image segment table from rtthread.bin (v2 header, segs at 24)."""
import struct

f = open('rtthread.bin', 'rb').read()
segcnt = f[1]
entry = struct.unpack('<I', f[4:8])[0]
print('magic=0x%02X segcnt=%d entry=0x%08X file=%d B (%.1f KB)' % (f[0], segcnt, entry, len(f), len(f)/1024))
off = 24
tot = 24
for i in range(segcnt):
    addr, ln = struct.unpack('<II', f[off:off+8])
    print('  seg%d addr=0x%08X len=%8d (%7.1f KB)' % (i, addr, ln, ln/1024))
    off += 8 + ln
    tot += 8 + ln
print('consumed=%d  remaining=%d (hash/sha256 appended=32B + padding)' % (off, len(f)-off))
