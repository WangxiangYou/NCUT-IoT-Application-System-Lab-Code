#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
probe_a.py - compile-time / static probe (Probe A) for Experiment 4 programming exercises.

Why: the user worried that a more complex threading mechanism could crash memory.
Probe A needs NO hardware and NO serial log. It snapshots the ELF and source so that
every later code batch can be compared against this baseline automatically.

Collected
---------
  git HEAD, scons result (warnings/errors), size(text/data/bss/dec),
  size -A DRAM sections, nm -S symbol table (all b/B/d/D/T symbols),
  counts of thread/IPC/allocation APIs and MSH_CMD_EXPORT in application sources,
  __fsym_* command count in ELF, check_kb.py + gen_msh_doc.py exit codes,
  rtthread.bin size / mtime.

Usage (run inside WSL -d Ubuntu-RTT-C6)
---------------------------------------
  python3 kb/tools/probe_a.py --save-baseline     # snapshot the pre-change state
  python3 kb/tools/probe_a.py                     # compare against baseline (default)
  python3 kb/tools/probe_a.py --no-build          # skip scons (ELF already built)
  python3 kb/tools/probe_a.py --report out.md     # also write a Markdown summary

Exit codes: 0 PASS / 1 FAIL or drift / 2 missing tool or baseline
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from datetime import datetime

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ELF = os.path.join(ROOT, "rtthread.elf")
BIN = os.path.join(ROOT, "rtthread.bin")
BASELINE = os.path.join(HERE, "probe_a_baseline.json")
TC = "/home/rtt/riscv32-esp-elf/bin/riscv32-esp-elf-"
NM = TC + "nm"
SIZE = TC + "size"

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def run(args, cwd=ROOT):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True,
                          encoding="utf-8", errors="replace")


def tool_ok():
    return os.path.exists(NM) and os.path.exists(SIZE)


def scons():
    r = run(["scons", "-j8"])
    out = (r.stdout or "") + (r.stderr or "")
    warnings = len(re.findall(r"\bwarning\b", out, re.I))
    errors = len(re.findall(r"\berror\b", out, re.I))
    # mbedtls "error.o" appears in the link command; subtract filename-only hits
    errors -= len(re.findall(r"error\.o", out, re.I))
    seg = {}
    m = re.search(r"Memory region\s+Used Size\s+Region Size\s+%age Used(.*?)(?:\n\n|\Z)",
                  out, re.S)
    if m:
        for line in m.group(1).strip().splitlines():
            p = line.split()
            if len(p) == 4:
                seg[p[0].rstrip(":")] = {"used": p[1], "size": p[2], "pct": p[3]}
    return {"returncode": r.returncode, "warnings": max(warnings, 0),
            "errors": max(errors, 0), "up_to_date": "is up to date" in out,
            "segments": seg}


def size():
    r = run([SIZE, ELF])
    nums = re.findall(r"^\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+([0-9a-f]+)", r.stdout, re.M)
    if not nums:
        return {}
    text, data, bss, dec, hexv = nums[-1]
    return {"text": int(text), "data": int(data), "bss": int(bss),
            "dec": int(dec), "hex": hexv}


def dram_sections():
    r = run([SIZE, "-A", ELF])
    out = {}
    for m in re.finditer(r"^\.(\S+)\s+(\d+)\s+(\d+)", r.stdout, re.M):
        if m.group(1).startswith("dram0") or m.group(1).startswith("iram0"):
            out["." + m.group(1)] = int(m.group(2))
    return out


def symbols():
    r = run([NM, "-S", "--size-sort", ELF])
    syms = {}
    for m in re.finditer(r"^([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([A-Za-z])\s+(\S+)\s*$",
                         r.stdout, re.M):
        addr, sz, typ, name = m.groups()
        if typ in "bBdDtT":
            syms[name] = {"size": int(sz, 16), "type": typ, "addr": addr}
    return syms


def source_counts():
    patterns = {
        "thread_create": r"\brt_thread_(?:create|init)\s*\(",
        "ipc_static_init": r"\brt_(?:mb|mq|sem|mutex|event)_init\s*\(",
        "dynamic_alloc": r"\brt_(?:malloc|calloc|realloc|free)\s*\(",
        "msh_export": r"\bMSH_CMD_EXPORT(?:_ALIAS)?\s*\(",
    }
    roots = [os.path.join(ROOT, "applications", d)
             for d in ("IoT_wsn_03", "IoT_wsn_04", "common")]
    counts = {k: 0 for k in patterns}
    for root in roots:
        if not os.path.isdir(root):
            continue
        for dirpath, _dirnames, filenames in os.walk(root):
            for fn in filenames:
                if not fn.endswith(".c"):
                    continue
                text = open(os.path.join(dirpath, fn), encoding="utf-8", errors="replace").read()
                for k, pat in patterns.items():
                    counts[k] += len(re.findall(pat, text))
    return counts


def elf_command_count():
    r = run([NM, ELF])
    names = set()
    for m in re.finditer(r"__fsym_([A-Za-z0-9_]+)", r.stdout):
        n = m.group(1)
        for suf in ("_desc", "_name"):
            if n.endswith(suf):
                n = n[:-len(suf)]
        names.add(n)
    return len(names)


def checks():
    kb = run([sys.executable, os.path.join(HERE, "check_kb.py"), "--quiet"])
    msh = run([sys.executable, os.path.join(ROOT, "msh_doc", "gen_msh_doc.py"), "--check"])
    return {"check_kb": kb.returncode, "msh_doc": msh.returncode}


def collect(do_build=True):
    head = run(["git", "rev-parse", "--short", "HEAD"]).stdout.strip()
    return {
        "captured_at": datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        "git_head": head,
        "scons": scons() if do_build else {"skipped": True, "warnings": 0, "errors": 0,
                                            "returncode": 0, "up_to_date": True, "segments": {}},
        "size": size(),
        "dram_sections": dram_sections(),
        "symbols": symbols(),
        "source_counts": source_counts(),
        "elf_commands": elf_command_count(),
        "checks": checks(),
        "bin_bytes": os.path.getsize(BIN) if os.path.exists(BIN) else None,
        "bin_mtime": datetime.fromtimestamp(os.path.getmtime(BIN)).strftime("%Y-%m-%d %H:%M:%S")
        if os.path.exists(BIN) else None,
    }


def compare(cur, base):
    problems = []
    if cur["scons"]["warnings"] or cur["scons"]["errors"] or cur["scons"]["returncode"]:
        problems.append("build not clean: %d warning / %d error (rc=%d)" %
                        (cur["scons"]["warnings"], cur["scons"]["errors"],
                         cur["scons"]["returncode"]))
    if cur["checks"]["check_kb"] or cur["checks"]["msh_doc"]:
        problems.append("doc checks failed: kb=%d msh=%d" %
                        (cur["checks"]["check_kb"], cur["checks"]["msh_doc"]))

    for key in ("thread_create", "ipc_static_init", "msh_export"):
        delta = cur["source_counts"][key] - base["source_counts"][key]
        if delta > 0:
            problems.append("%s increased by %d (plan forbids new threads/IPC/exports)" %
                            (key, delta))

    bss_delta = cur["size"]["bss"] - base["size"]["bss"]
    data_delta = cur["size"]["data"] - base["size"]["data"]

    # `size` 的 data 段里混有 flash 中的只读字符串常量，不能直接当静态 RAM 用。
    # 真正的静态变量占用由 nm 的 b/B/d/D 符号大小求和得出。
    def static_ram(syms):
        return sum(v["size"] for v in syms.values() if v["type"] in "bBdD")

    ram_now = static_ram(cur["symbols"])
    ram_base = static_ram(base["symbols"])
    ram_delta = ram_now - ram_base
    if ram_delta > 256:
        problems.append("static RAM (nm b/B/d/D) grew by %d B (budget 256 B)" % ram_delta)

    new_syms = {k: v for k, v in cur["symbols"].items() if k not in base["symbols"]}
    gone_syms = {k: v for k, v in base["symbols"].items() if k not in cur["symbols"]}
    bad_syms = {k: v for k, v in new_syms.items() if v["type"] not in "bBdDtTrR"}
    if bad_syms:
        problems.append("new symbol in unexpected section: %s" % ", ".join(bad_syms))

    return {
        "text": cur["size"]["text"] - base["size"]["text"],
        "data": data_delta,
        "bss": bss_delta,
        "ram_delta": ram_delta,
        "ram_now": ram_now,
        "ram_base": ram_base,
        "size_b": cur["size"],
        "source_counts": cur["source_counts"],
        "source_delta": {k: cur["source_counts"][k] - base["source_counts"][k]
                         for k in cur["source_counts"]},
        "elf_commands": cur["elf_commands"],
        "elf_commands_delta": cur["elf_commands"] - base["elf_commands"],
        "new_symbols": new_syms,
        "gone_symbols": gone_syms,
        "problems": problems,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--save-baseline", action="store_true")
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--report")
    args = ap.parse_args()

    if not tool_ok():
        print("[ERR] toolchain not found at %s - run inside WSL Ubuntu-RTT-C6" % TC)
        return 2
    if not os.path.exists(ELF):
        print("[ERR] missing %s (build first)" % ELF)
        return 2

    cur = collect(do_build=not args.no_build)
    if args.save_baseline:
        with open(BASELINE, "w", encoding="utf-8", newline="\n") as fp:
            json.dump(cur, fp, ensure_ascii=False, indent=2, sort_keys=True)
        print("[OK ] baseline saved: %s" % os.path.relpath(BASELINE, ROOT))
    elif not os.path.exists(BASELINE):
        print("[ERR] no baseline. Run: python3 kb/tools/probe_a.py --save-baseline")
        return 2

    base = cur if args.save_baseline else json.load(open(BASELINE, encoding="utf-8"))
    res = compare(cur, base)

    lines = []
    lines.append("Probe A - %s" % ("BASELINE" if args.save_baseline else "COMPARE"))
    lines.append("  git HEAD          : %s (baseline %s)" % (cur["git_head"], base["git_head"]))
    lines.append("  scons             : rc=%d  warning=%d  error=%d  up_to_date=%s" %
                 (cur["scons"]["returncode"], cur["scons"]["warnings"],
                  cur["scons"]["errors"], cur["scons"].get("up_to_date")))
    lines.append("  size              : text=%d data=%d bss=%d dec=%d" %
                 (cur["size"]["text"], cur["size"]["data"], cur["size"]["bss"],
                  cur["size"]["dec"]))
    if not args.save_baseline:
        lines.append("  delta vs baseline : text=%+d data=%+d bss=%+d" %
                     (res["text"], res["data"], res["bss"]))
        lines.append("  static RAM (nm)   : %d -> %d B  (delta %+d, budget 256)" %
                     (res["ram_base"], res["ram_now"], res["ram_delta"]))
    lines.append("  source counts     : %s" % cur["source_counts"])
    lines.append("  elf __fsym_ cmds  : %d" % cur["elf_commands"])
    lines.append("  doc checks        : kb=%d msh=%d" %
                 (cur["checks"]["check_kb"], cur["checks"]["msh_doc"]))
    lines.append("  rtthread.bin      : %s B  %s" % (cur["bin_bytes"], cur["bin_mtime"]))
    if not args.save_baseline:
        lines.append("  new symbols       : %d ; gone: %d" %
                     (len(res["new_symbols"]), len(res["gone_symbols"])))
        for k, v in sorted(res["new_symbols"].items(), key=lambda x: -x[1]["size"])[:15]:
            lines.append("      +%-40s %6d B  type=%s" % (k, v["size"], v["type"]))
        for k, v in list(res["gone_symbols"].items())[:8]:
            lines.append("      -%-40s %6d B" % (k, v["size"]))
    if res["problems"]:
        lines.append("  RESULT            : FAIL")
        for p in res["problems"]:
            lines.append("      ! " + p)
    else:
        lines.append("  RESULT            : PASS")

    text = "\n".join(lines)
    print(text)
    if args.report:
        with open(args.report, "w", encoding="utf-8", newline="\n") as fp:
            fp.write("```\n" + text + "\n```\n")
        print("[OK ] report written: %s" % args.report)
    return 1 if res["problems"] else 0


if __name__ == "__main__":
    sys.exit(main())
