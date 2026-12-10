#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
check_kb.py - knowledge base consistency checker / AUTO block generator.

Why this exists
---------------
The KB stores facts that are also present in source code. Hand-maintained copies
drift. This script extracts the facts from the authoritative sources and compares
them with the AUTO blocks in kb/facts/*.md.

Authoritative sources (see kb/INDEX.md section 2):
  - applications/common/driver/drv_*.h        pin / device / baud macros
  - applications/common/config/exp3_cfg.h     thread priorities and stack sizes
  - applications/common/thread/wifi_mgr.h     WiFi thread parameters
  - applications/SConscript                  using_app_xxx switches and src
  - applications/**/*.c                      MSH_CMD_EXPORT definitions
  - rtthread.elf                             __fsym_<name> hard evidence

Responsibility checks (see kb/INDEX.md section 1):
  - SKILL.md must not contain current facts / capability conclusions
  - EXPERIMENT_NOTES.md must not claim to be the only source of truth
  - kb/pitfalls/PITFALLS.md range must cover the highest numbered pit in the notes

Usage
-----
    python3 kb/tools/check_kb.py --update    # rewrite AUTO blocks
    python3 kb/tools/check_kb.py             # read-only check (default), exit 1 on drift
    python3 kb/tools/check_kb.py --quiet     # suppress the summary lines

Exit codes: 0 consistent / 1 drift or broken rule / 2 missing file or marker
"""

from __future__ import annotations

import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
KB = os.path.dirname(HERE)
ROOT = os.path.dirname(KB)
APPS = os.path.join(ROOT, "applications")
MSH_DIR = os.path.join(ROOT, "msh_doc")

sys.path.insert(0, MSH_DIR)
try:
    import gen_msh_doc as msh
except ImportError:
    print("[ERR] cannot import msh_doc/gen_msh_doc.py")
    sys.exit(2)

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


def read(path: str) -> str:
    with open(path, "r", encoding="utf-8", errors="replace") as fp:
        return fp.read()


def write(path: str, text: str) -> None:
    with open(path, "w", encoding="utf-8", newline="\n") as fp:
        fp.write(text)


# --------------------------------------------------------------------------
# 1. Extraction
# --------------------------------------------------------------------------
def macros_from(path: str, pattern: str) -> list:
    """Return [(name, value, line_no), ...] for #define NAME value."""
    out = []
    if not os.path.exists(path):
        return out
    text = read(path)
    for m in re.finditer(r"^\s*#define\s+(" + pattern + r")\s+([^/\n]+?)\s*(?:/\*.*)?$",
                         text, re.M):
        name = m.group(1)
        value = m.group(2).strip().rstrip("uUlL").strip()
        line = text[:m.start()].count("\n") + 1
        out.append((name, value, line))
    return out


def collect_pins():
    rows = []
    for fn in sorted(os.listdir(os.path.join(APPS, "common", "driver"))):
        if not (fn.startswith("drv_") and fn.endswith(".h")):
            continue
        path = os.path.join(APPS, "common", "driver", fn)
        for name, value, line in macros_from(
                path, r"(?:[A-Z0-9_]+_PIN|[A-Z0-9_]+_ADC_CHANNEL|[A-Z0-9_]+_DEV_NAME|"
                      r"[A-Z0-9_]+_BAUDRATE|RELAY_ACTIVE_LEVEL|[A-Z0-9_]+_FREQ_HZ|"
                      r"[A-Z0-9_]+_PWM_HZ)"):
            rows.append((name, value, "applications/common/driver/%s:%d" % (fn, line)))
    return rows


def collect_threads():
    rows = []
    for rel, pat in (
        ("applications/common/config/exp3_cfg.h", r"(?:PRIO_[A-Z0-9_]+|STACK_[A-Z0-9_]+)"),
        # 2026-11-21：wifi_mgr.h 已归档；实验五的线程参数在 net_sta.c 顶部。
        ("applications/common/components/net_sta/net_sta.c", r"STA_WORKER_[A-Z0-9_]+"),
    ):
        for name, value, line in macros_from(os.path.join(ROOT, rel), pat):
            rows.append((name, value, "%s:%d" % (rel, line)))
    return rows


def collect_switches():
    text = read(os.path.join(APPS, "SConscript"))
    found = [(m.group(1), m.group(2)) for m in
             re.finditer(r"^(using_app_\w+)\s*=\s*(\d+)", text, re.M)]
    active = [(n, v) for n, v in found if v == "1"]
    return found, active


def collect_commands():
    cmds = msh.scan_commands()
    _sw, active_files, _all = msh.parse_sconscript(os.path.join(APPS, "SConscript"))
    elf = msh.scan_elf(os.path.join(ROOT, "rtthread.elf"))
    out = []
    for c in cmds:
        if c["file"] in active_files:
            out.append((c["name"], "%s:%d" % (c["file"], c["line"]),
                        "yes" if c["name"] in elf else "NO"))
    return sorted(out)


def collect_components():
    """扫描 components/ 目录，得出每个组件提供什么、独占哪个弱符号、依赖谁。

    依赖靠 #include "<组件名>.h" 推断：组件之间的耦合只有这一种形式
    （共享 net_port.h / run_*.h），所以这个推断是完整的。
    """
    root = os.path.join(APPS, "common", "components")
    if not os.path.isdir(root):
        return []

    names = [n for n in sorted(os.listdir(root))
             if os.path.isdir(os.path.join(root, n))]

    rows = []
    for name in names:
        d = os.path.join(root, name)
        blob = ""
        has_src = False
        for f in sorted(os.listdir(d)):
            if f.endswith((".c", ".h")):
                blob += read(os.path.join(d, f)) + "\n"
                if f.endswith(".c"):
                    has_src = True
        if not has_src:
            continue

        devs = re.findall(r"const\s+dev_handle_t\s+(dev_\w+)\s*=", blob)
        syms = re.findall(r"^void\s+(sta_netif_rx|ap_dhcpd_rx|ap_http_rx)\s*\(",
                          blob, re.M)
        deps = [o for o in names
                if o != name and ('#include "%s.h"' % o) in blob]

        rows.append((name,
                     ", ".join(devs) if devs else "-",
                     ", ".join(syms) if syms else "-",
                     ", ".join(deps) if deps else "-"))
    return rows


def collect_experiments():
    """每个实验的入口文件与装配清单。内存数字无法静态取得，只列结构。

    目录按 `IoT_wsn_*` 前缀扫描，而不是按 01..06 编号枚举：实验五有
    ThingsCloud / ThingsPanel 两个孪生分支（`IoT_wsn_05` 与 `IoT_wsn_05_TP`），
    编号枚举会静默漏掉后者，而它恰好是当前激活的固件。
    """
    rows = []
    tags = [name for name in sorted(os.listdir(APPS))
            if name.startswith("IoT_wsn_") and os.path.isdir(os.path.join(APPS, name))]

    for tag in tags:
        d = os.path.join(APPS, tag)

        mains = [f for f in sorted(os.listdir(d))
                 if f.endswith("_main.c") or f == "main.c"]
        clist = os.path.join(d, "components.list")
        comps = []
        if os.path.exists(clist):
            for line in read(clist).splitlines():
                line = line.split("#")[0].strip()
                if line:
                    comps.append(line)

        rows.append((tag,
                     ", ".join(mains) if mains else "-",
                     str(len(comps)),
                     ", ".join(comps) if comps else "_(manual src list)_"))
    return rows


# --------------------------------------------------------------------------
# 2. Rendering
# --------------------------------------------------------------------------
def table(head, rows):
    lines = ["| " + " | ".join(head) + " |",
             "|" + "|".join(["---"] * len(head)) + "|"]
    for row in rows:
        lines.append("| " + " | ".join(str(x) for x in row) + " |")
    return "\n".join(lines)


def render_pins():
    return table(["Macro", "Value", "Source"],
                 [("`%s`" % n, "`%s`" % v, "`%s`" % s) for n, v, s in collect_pins()])


def render_threads():
    return table(["Macro", "Value", "Source"],
                 [("`%s`" % n, "`%s`" % v, "`%s`" % s) for n, v, s in collect_threads()])


def render_switches():
    found, active = collect_switches()
    rows = [("`%s`" % n, "`%s`" % v) for n, v in active] or [("(none)", "-")]
    body = table(["Active switch", "Value"], rows)
    return body + "\n\n_Total `using_app_*` entries: %d. Exactly one must be 1._" % len(found)


def render_commands():
    rows = [("`%s`" % n, "`%s`" % s, mark) for n, s, mark in collect_commands()]
    return table(["Command", "Source", "In ELF"], rows) or "_none_"


def render_components():
    rows = []
    for name, devs, syms, deps in collect_components():
        rows.append(("`%s`" % name,
                     ", ".join("`%s`" % d for d in devs.split(", ")) if devs != "-" else "-",
                     ", ".join("`%s`" % s for s in syms.split(", ")) if syms != "-" else "-",
                     ", ".join("`%s`" % d for d in deps.split(", ")) if deps != "-" else "-"))
    if not rows:
        return "_none_"
    return table(["Component", "Provides", "Owns BSP weak symbol", "Depends on"], rows) + \
           "\n\n_Total components in tree: %d._" % len(rows)


def render_experiments():
    rows = [("`%s`" % tag, "`%s`" % entry, str(n), comps if comps.startswith("_") else "`%s`" % comps.replace(", ", "`, `"))
            for tag, entry, n, comps in collect_experiments()]
    if not rows:
        return "_none_"
    return table(["Lab", "Entry", "#components", "Assembly list"], rows)


def collect_tp_config():
    """ThingsPanel 固件的编译期常量、静态缓冲与线程请求，全部从源码抽取。

    实测的段大小必须手工刷新（见 memory-thingspanel.md §1），但配置值可以从
    源码静态取得：改了宏却忘了改文档，check_kb.py 必须立刻发现。
    """
    app_rel = "IoT_wsn_05_TP/app_main.c"
    sta_rel = "common/components/net_sta/net_sta.c"
    app = os.path.join(APPS, app_rel)
    sta = os.path.join(APPS, sta_rel)
    rows = []

    def add(kind, name, value, rel, line):
        rows.append(("`%s`" % kind, "`%s`" % name, "`%s`" % value,
                     "`%s:%d`" % (rel, line)))

    if os.path.exists(app):
        pat = (r"APP_MQTT_IP|APP_MQTT_PORT|APP_MQTT_KEEPALIVE|"
               r"APP_PUBLISH_PERIOD_MS|APP_NET_WAIT_MS|APP_IP_STALE_AFTER|"
               r"APP_EVT_MIN_INTERVAL_MS|APP_BACKOFF_MAX_MS|APP_EVT_QUEUE_LEN|"
               r"APP_CACHE_MAX_AGE_MS|APP_FLUSH_INTERVAL_MS|APP_FLUSH_RETRY|"
               r"APP_FLUSH_ACK_WAIT_MS|APP_FLUSH_BACKOFF_MIN_MS|"
               r"APP_FLUSH_BACKOFF_MAX_MS")
        for name, value, line in macros_from(app, pat):
            add("macro", name, value, app_rel, line)
        text = read(app)
        for m in re.finditer(r"static\s+(?:char|rt_uint8_t)\s+(\w+)\[([^\]]+)\]", text):
            name, size = m.group(1), m.group(2).strip()
            if name.startswith("s_"):
                line = text[:m.start()].count("\n") + 1
                add("buffer", name, size, app_rel, line)

    if os.path.exists(sta):
        for name, value, line in macros_from(sta, r"STA_WORKER_PRIO|STA_WORKER_STACK"):
            add("thread", name, value, sta_rel, line)
    return rows


def render_tp_config():
    rows = collect_tp_config()
    return table(["Kind", "Name", "Value / size", "Source"], rows) if rows else "_none_"


# --------------------------------------------------------------------------
# 3. AUTO region handling
# --------------------------------------------------------------------------
def replace_region(text, key, body):
    pat = re.compile(
        r"(<!-- AUTO:BEGIN %s -->\n).*?(\n<!-- AUTO:END %s -->)" % (re.escape(key), re.escape(key)),
        re.S)
    if not pat.search(text):
        raise KeyError(key)
    return pat.sub(lambda m: m.group(1) + body + m.group(2), text)


def region_body(text, key):
    m = re.search(r"<!-- AUTO:BEGIN %s -->\n(.*?)\n<!-- AUTO:END %s -->"
                  % (re.escape(key), re.escape(key)), text, re.S)
    return m.group(1) if m else None


BLOCKS = (
    ("kb/facts/hardware.md", "pins", render_pins),
    ("kb/facts/hardware.md", "threads", render_threads),
    ("kb/facts/build-and-config.md", "switches", render_switches),
    ("kb/facts/interfaces.md", "commands", render_commands),
    # 2026-11-21：接口与内存两份文档的"结构"部分由脚本维护，
    # 保证组件增删后文档立刻过期并被 check_kb.py 抓到。
    ("kb/facts/interfaces-map.md", "components", render_components),
    ("kb/facts/memory-map.md", "experiments", render_experiments),
    ("kb/facts/memory-thingspanel.md", "tp_config", render_tp_config),
)


# --------------------------------------------------------------------------
# main
# --------------------------------------------------------------------------
def main():
    update = "--update" in sys.argv
    quiet = "--quiet" in sys.argv
    rc = 0

    required = [os.path.join(KB, "INDEX.md"),
                os.path.join(ROOT, ".workbuddy", "skills", "rtt-c6-dev-rules", "SKILL.md"),
                os.path.join(MSH_DIR, "MSH命令手册.md")]
    for p in required:
        if not os.path.exists(p):
            print("[ERR] missing file: %s" % p)
            return 2

    # --- AUTO blocks ---
    cache = {}
    for rel, key, renderer in BLOCKS:
        path = os.path.join(ROOT, rel)
        if not os.path.exists(path):
            print("[ERR] missing KB file: %s" % rel)
            return 2
        if rel not in cache:
            cache[rel] = read(path)
        want = renderer()
        got = region_body(cache[rel], key)
        if got is None:
            print("[ERR] %s: missing AUTO markers for '%s'" % (rel, key))
            return 2
        if got != want:
            rc = 1 if not update else 0
            if update:
                try:
                    cache[rel] = replace_region(cache[rel], key, want)
                except KeyError:
                    return 2
                if not quiet:
                    print("[OK ] updated %s :: %s" % (rel, key))
            else:
                print("[ERR] %s :: AUTO '%s' is stale (source changed)." % (rel, key))
                print("      run: python3 kb/tools/check_kb.py --update")

    if update:
        for rel, text in cache.items():
            write(os.path.join(ROOT, rel), text)

    # --- rules that must not be broken ---
    skill = read(required[1])
    if "kb/INDEX.md" not in skill:
        rc = 1
        print("[ERR] SKILL.md no longer points to kb/INDEX.md (mandatory read-before-code rule)")

    # 2026-11-21：原规则"设计文档不得含旧命令名 wifi_cmd"已删除。
    # 该文档（IoT_wsn_04/实验四设计方案.md）随实验四三模式实现一并归档到
    # applications/_archive_20261121/docs/，归档件保留历史原貌，不应被规则改写。

    switches_all, active = collect_switches()
    if len(active) != 1:
        rc = 1
        print("[ERR] SConscript must have exactly one using_app_xxx=1, found %d" % len(active))

    # --- ThingsPanel device identity must match the KB (pit 64) ---
    # 换设备凭证但忘了换设备编号，现象是"能上报、订阅全部 0x80"，已踩过一次。
    # 这条规则只盯 device_number（稳定身份），不盯 broker IP——IP 随热点租约漂移。
    tp_src = os.path.join(APPS, "IoT_wsn_05_TP", "app_main.c")
    if os.path.exists(tp_src):
        m = re.search(r'#define\s+APP_DEVICE_NUMBER\s+"([^"]+)"', read(tp_src))
        if m:
            dn = m.group(1)
            for rel in ("kb/experiments/exp5-mqtt.md", "kb/INDEX.md"):
                p = os.path.join(ROOT, rel)
                if os.path.exists(p) and dn not in read(p):
                    rc = 1
                    print("[ERR] %s does not mention APP_DEVICE_NUMBER %s" % (rel, dn))
                    print("      platform re-created the device? update the doc with the new id (pit 64)")

    # --- three-document responsibility boundary ---
    notes_path = os.path.join(ROOT, "EXPERIMENT_NOTES.md")
    pitfalls_path = os.path.join(KB, "pitfalls", "PITFALLS.md")
    capability_path = os.path.join(KB, "facts", "capabilities.md")
    for p in (notes_path, pitfalls_path, capability_path):
        if not os.path.exists(p):
            print("[ERR] missing responsibility-boundary file: %s" % p)
            return 2

    skill_text = skill
    forbidden_in_skill = [
        "99.98%", "99.81%", "957792", "975728", "word_esp32", "word_phone",
        "10244096", "ygq20050228", "libmesh.a", "s_wifi_hw_inited",
        "s_ps_level", "esp_wifi_set_ps", "esp_wifi_ap_get_sta_list",
    ]
    leaks = [token for token in forbidden_in_skill if token in skill_text]
    if leaks:
        rc = 1
        print("[ERR] SKILL.md contains current facts / capability conclusions: %s"
              % ", ".join(leaks))
        print("      move them to kb/facts/capabilities.md (or the matching facts file)")

    notes_text = read(notes_path)
    if "唯一事实来源" in notes_text:
        rc = 1
        print("[ERR] EXPERIMENT_NOTES.md still claims to be the only source of truth")
        print("      current facts belong to kb/INDEX.md; notes are the historical evidence layer")

    notes_pits = sorted({int(n) for n in re.findall(r"^\s+(\d+)\.\s+\*\*", notes_text, re.M)})
    max_pit = max(notes_pits) if notes_pits else 0
    pit_index = read(pitfalls_path)
    if "pits 33-%d" % max_pit not in pit_index or "26-%d" % max_pit not in pit_index:
        rc = 1
        print("[ERR] kb/pitfalls/PITFALLS.md range does not match EXPERIMENT_NOTES.md (max pit %d)"
              % max_pit)
    for stale in ("pits 1-49", "26-49"):
        if stale in pit_index:
            rc = 1
            print("[ERR] kb/pitfalls/PITFALLS.md still contains stale range '%s'" % stale)

    # --- authority order must be spelled the same way in both renderings ---
    # KB §2 (English) and SKILL §0 (Chinese) are two renderings of one rule.
    # Normalise each to the sequence of tier keywords and require identical order.
    tiers = ("source", "kb", "notes", "design", "history")
    index_text = read(os.path.join(KB, "INDEX.md"))

    def tier_sequence(text, tokens):
        hits = [(text.find(tok), name) for name, tok in tokens if text.find(tok) >= 0]
        hits.sort()
        return [name for _pos, name in hits]

    index_seq = tier_sequence(index_text, (
        ("source", "Source code + rtthread.elf"),
        ("kb", "kb/ (current facts"),
        ("notes", "EXPERIMENT_NOTES.md (historical"),
        ("design", "Design docs in"),
        ("history", "Historical comments"),
    ))
    skill_seq = tier_sequence(skill, (
        ("source", "源码 / ELF"),
        ("kb", "> kb/ >"),
        ("notes", "EXPERIMENT_NOTES.md >"),
        ("design", "实验设计文档 >"),
        ("history", "历史注释"),
    ))
    if index_seq != list(tiers) or skill_seq != list(tiers):
        rc = 1
        print("[ERR] authority order drift between renderings (expected %s)" % ", ".join(tiers))
        print("      kb/INDEX.md §2 : %s" % (index_seq or "(not found)"))
        print("      SKILL.md §0    : %s" % (skill_seq or "(not found)"))
        print("      fix: align both to measurement >= source > kb > notes > design > history")

    # --- msh command doc check ---
    import subprocess
    env = dict(os.environ)
    r = subprocess.run([sys.executable, os.path.join(MSH_DIR, "gen_msh_doc.py"), "--check"],
                       cwd=ROOT, env=env, capture_output=True, text=True)
    if r.returncode != 0:
        rc = 1
        print("[ERR] msh command manual is out of sync (gen_msh_doc.py --check failed):")
        for line in (r.stdout or "").strip().splitlines():
            print("      " + line)

    if not quiet:
        print("[..] %d pin/device macros, %d thread macros, %d switches, %d active switches, "
              "%d own commands"
              % (len(collect_pins()), len(collect_threads()), len(switches_all),
                 len(active), len(collect_commands())))
        if rc == 0:
            print("[OK ] knowledge base consistent with source")
    return rc


if __name__ == "__main__":
    sys.exit(main())
