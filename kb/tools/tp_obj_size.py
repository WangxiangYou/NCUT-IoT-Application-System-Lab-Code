#!/usr/bin/env python3
"""Per-object text/data/bss for the ThingsPanel firmware.

The object list comes from `applications/IoT_wsn_05_TP/components.list`, not from a
glob of build/: old experiments leave net_ap.o / net_prov.o behind and including them
would overstate this firmware's footprint.
"""
import glob
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
CLIST = os.path.join(ROOT, 'applications', 'IoT_wsn_05_TP', 'components.list')
BUILD = os.path.join(ROOT, 'build', 'applications', 'common', 'components')
APP = os.path.join(ROOT, 'build', 'applications', 'IoT_wsn_05_TP', 'app_main.o')


def size(path):
    r = subprocess.run(['riscv32-esp-elf-size', path], capture_output=True, text=True)
    parts = r.stdout.strip().splitlines()[-1].split()
    return tuple(int(x) for x in parts[:3])


def main():
    names = []
    for line in open(CLIST, encoding='utf-8'):
        line = line.split('#')[0].strip()
        if line:
            names.append(line)

    files = [os.path.join(BUILD, n, n + '.o') for n in names]
    files.append(APP)
    files = [f for f in files if os.path.exists(f)]

    total = [0, 0, 0]
    print('%-38s %8s %6s %6s' % ('object', 'text', 'data', 'bss'))
    for f in files:
        t, d, b = size(f)
        total[0] += t
        total[1] += d
        total[2] += b
        rel = os.path.relpath(f, ROOT)
        print('%-38s %8d %6d %6d' % (rel, t, d, b))
    print('%-38s %8d %6d %6d' % ('TOTAL', total[0], total[1], total[2]))
    print('static RAM (data + bss) = %d B' % (total[1] + total[2]))


if __name__ == '__main__':
    main()
