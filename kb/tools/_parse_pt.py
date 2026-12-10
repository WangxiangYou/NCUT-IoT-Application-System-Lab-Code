#!/usr/bin/env python3
"""Parse ESP-IDF partition table binary (v2 format, 32-byte entries)."""
import struct

data = open('build/partition_table/partition-table.bin', 'rb').read()
TYPES = {0: 'app', 1: 'data'}
SUB = {0: {0: 'factory', 16: 'ota_0', 17: 'ota_1', 32: 'test'},
       1: {0: 'ota', 1: 'phy', 2: 'nvs', 130: 'coredump', 128: 'nvs_keys'}}
for i in range(0, len(data), 32):
    e = data[i:i + 32]
    if len(e) < 32:
        break
    if e[0:2] != b'\xaa\x50':
        print('(non-entry record)')
        continue
    ptype, sub = e[2], e[3]
    off, size = struct.unpack('<I', e[4:8])[0], struct.unpack('<I', e[8:12])[0]
    name = e[12:28].rstrip(b'\x00').decode()
    tname = TYPES.get(ptype, str(ptype))
    sname = SUB.get(ptype, {}).get(sub, str(sub))
    print('%-12s type=%-4s sub=%-8s off=0x%05X (%5d KB) size=%8.1f KB' %
          (name, tname, sname, off, off // 1024, size / 1024))
