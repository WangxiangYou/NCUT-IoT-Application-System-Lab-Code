#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
gen_msh_doc.py —— MSH 命令手册生成 / 一致性校验

做什么
------
1. 扫描 applications/ 下所有 .c，提取 MSH_CMD_EXPORT / MSH_CMD_EXPORT_ALIAS 定义的命令；
2. 解析 applications/SConscript，找出当前唯一为 1 的 using_app_xxx 开关，
   算出这个固件真正参与编译的 .c 集合，判定每条命令是否属于"本固件"；
3. 读 rtthread.elf 的 __fsym_<name> 符号，作为命令是否真的编进固件的硬证据；
4. 只重写 MSH命令手册.md 里 AUTO 标记之间的内容，人工详解段落不动；
5. 校验本固件每条命令都有 #### <命令> · 详解 小节，缺失则退出码 1。

用法
----
    python msh_doc/gen_msh_doc.py            # 重新生成 + 校验
    python msh_doc/gen_msh_doc.py --check    # 只校验，不写文件

退出码
------
    0 一致 / 1 文档与源码不一致 / 2 文件缺失或标记损坏
"""

from __future__ import annotations

import os
import re
import sys
import tempfile
import datetime

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)                       # bsp/A__TDY_C6_master
APPS = os.path.join(ROOT, "applications")
SCONSCRIPT = os.path.join(APPS, "SConscript")
ELF = os.path.join(ROOT, "rtthread.elf")
DOC = os.path.join(HERE, "MSH命令手册.md")

# 目录 -> 实验名（未列出的目录退化为目录名本身）
EXP_LABEL = {
    "common": "公共模块 common/",
    "IoT_wsn_02": "实验二 · 传感器采集",
    "IoT_wsn_03": "实验三 · 线程与 IPC",
    "IoT_wsn_04": "实验四 · WiFi 配网",
    "01_blink_LED": "01_blink_LED（红外测试台）",
    "Elementary_Experiments": "基础实验",
}

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


# --------------------------------------------------------------------------
# 基础工具
# --------------------------------------------------------------------------
def read_text(path: str) -> str:
    with open(path, "r", encoding="utf-8", errors="replace") as fp:
        return fp.read()


def strip_comments(text: str) -> str:
    """去掉 C 注释但保留换行，保证行号与原文一致。字符串字面量原样保留。"""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == "/" and i + 1 < n and text[i + 1] == "*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join("\n" if ch == "\n" else " " for ch in text[i:j]))
            i = j
        elif c == "/" and i + 1 < n and text[i + 1] == "/":
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c in "\"'":
            q, j = c, i + 1
            while j < n:
                if text[j] == "\\":
                    j += 2
                    continue
                if text[j] == q:
                    j += 1
                    break
                j += 1
            out.append(text[i:j])
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def norm_path(rel: str) -> str:
    return rel.replace("\\", "/").lstrip("./")


# --------------------------------------------------------------------------
# 1. 扫描 msh 命令
# --------------------------------------------------------------------------
RE_ALIAS = re.compile(
    r"MSH_CMD_EXPORT_ALIAS\s*\(\s*([A-Za-z_]\w*)\s*,\s*([A-Za-z_]\w*)\s*,\s*([^;]*?)\)\s*;",
    re.S,
)
RE_PLAIN = re.compile(r"MSH_CMD_EXPORT\s*\(\s*([A-Za-z_]\w*)\s*,\s*([^;]*?)\)\s*;", re.S)


def function_body(code: str, func: str) -> str:
    """取函数体（大括号配对），用于挖 usage 文案。"""
    m = re.search(r"\b" + re.escape(func) + r"\s*\([^;{]*\)\s*\{", code)
    if not m:
        return ""
    start = m.end() - 1
    depth = 0
    for j in range(start, len(code)):
        if code[j] == "{":
            depth += 1
        elif code[j] == "}":
            depth -= 1
            if depth == 0:
                return code[start:j + 1]
    return code[start:]


def extract_usage(body: str) -> list:
    found = []
    for m in re.finditer(r"usage:\s*([^\"\\\n]*)", body):
        s = m.group(1).strip().rstrip(";").strip()
        # "(usage: servo 0-180)" 的右括号属于外层文案，不是参数的一部分
        while s.endswith(")") and s.count(")") > s.count("("):
            s = s[:-1].rstrip()
        s = s.replace("%d", "N").replace("%u", "N").replace("%%", "%")
        if s and s not in found:
            found.append(s)
    return found


def esc(text: str) -> str:
    """转义 markdown 表格里的竖线。"""
    return text.replace("|", "\\|")


def scan_commands() -> list:
    cmds = []
    for dirpath, _dirnames, filenames in os.walk(APPS):
        for fn in sorted(filenames):
            if not fn.endswith(".c"):
                continue
            full = os.path.join(dirpath, fn)
            rel = norm_path(os.path.relpath(full, APPS))
            code = strip_comments(read_text(full))

            for m in RE_ALIAS.finditer(code):
                func, name, desc = m.group(1), m.group(2), m.group(3)
                cmds.append(_mk_cmd(code, rel, m.start(), func, name, desc, True))
            # 别名注册点从 code 里抹掉，避免被普通导出的正则重复匹配
            code_wo_alias = RE_ALIAS.sub(lambda m: " " * (m.end() - m.start()), code)
            for m in RE_PLAIN.finditer(code_wo_alias):
                func, desc = m.group(1), m.group(2)
                cmds.append(_mk_cmd(code, rel, m.start(), func, func, desc, False))
    cmds.sort(key=lambda c: (c["file"], c["line"]))
    return cmds


def _mk_cmd(code, rel, pos, func, name, desc, is_alias) -> dict:
    desc = " ".join(desc.replace("\n", " ").split())
    desc = desc.strip().strip('"').strip()
    return {
        "name": name,
        "func": func,
        "desc": desc or "（源码未写说明）",
        "file": rel,
        "line": code[:pos].count("\n") + 1,
        "usage": extract_usage(function_body(code, func)),
        "alias": is_alias,
    }


# --------------------------------------------------------------------------
# 2. 解析 SConscript：当前固件编译了哪些 .c
# --------------------------------------------------------------------------
def parse_sconscript(path: str):
    text = read_text(path)
    lines = text.splitlines()

    # 2.1 模块级列表定义  _name = [ 'a.c', ... ]
    lists = {}
    for m in re.finditer(r"^(\w+)\s*=\s*\[", text, re.M):
        start = m.end() - 1
        depth = 0
        body = ""
        for j in range(start, len(text)):
            if text[j] == "[":
                depth += 1
            elif text[j] == "]":
                depth -= 1
                if depth == 0:
                    body = text[start:j + 1]
                    break
        lists.setdefault(m.group(1), []).extend(
            norm_path(p) for p in re.findall(r"[\'\"]([\w./\-]+\.c)[\'\"]", body)
        )
    # 2.2 Split(""" ... """)
    for m in re.finditer(r"^(\w+)\s*\+?=\s*Split\(\s*\"\"\"(.*?)\"\"\"\s*\)", text, re.S | re.M):
        lists.setdefault(m.group(1), []).extend(
            norm_path(p) for p in re.findall(r"([\w./\-]+\.c)", m.group(2))
        )

    # 2.3 if using_app_X==1: 块
    blocks = []
    cur = None
    for line in lines:
        m = re.match(r"^if\s+(using_app_\w+)\s*==\s*1\s*:", line)
        if m:
            cur = [m.group(1), []]
            blocks.append(cur)
            continue
        if cur is not None:
            if line.strip() == "" or line[:1] in (" ", "\t"):
                cur[1].append(line)
            else:
                cur = None

    switches = {k: int(v) for k, v in re.findall(r"^(using_app_\w+)\s*=\s*(\d+)", text, re.M)}
    active_switch = [k for k, v in switches.items() if v == 1]

    active_files = set()
    for name, body_lines in blocks:
        if name not in active_switch:
            continue
        body = "\n".join(body_lines)
        active_files |= {norm_path(p) for p in re.findall(r"[\'\"]([\w./\-]+\.c)[\'\"]", body)}
        for ident in set(re.findall(r"\b(_[A-Za-z]\w*)\b", body)):
            active_files |= set(lists.get(ident, []))

    return active_switch, active_files, switches


# --------------------------------------------------------------------------
# 3. ELF 符号
# --------------------------------------------------------------------------
def scan_elf(path: str) -> set:
    if not os.path.exists(path):
        return set()
    with open(path, "rb") as fp:
        blob = fp.read()
    names = set()
    for m in re.finditer(rb"__fsym_([A-Za-z0-9_]+)", blob):
        n = m.group(1).decode("ascii", "ignore")
        for suffix in ("_desc", "_name"):
            if n.endswith(suffix):
                n = n[: -len(suffix)]
        names.add(n)
    return names


# --------------------------------------------------------------------------
# 4. 渲染
# --------------------------------------------------------------------------
def exp_of(rel: str) -> str:
    parts = rel.split("/")
    head = parts[0]
    if head == "Elementary_Experiments" and len(parts) > 1:
        return "基础实验 · " + parts[1]
    return EXP_LABEL.get(head, head)


def fmt_usage(c: dict) -> str:
    if not c["usage"]:
        return "—"
    return "<br>".join("`%s`" % esc(u) for u in c["usage"])


def render_overview(cmds, active_files, elf_names) -> str:
    rows = []
    for c in cmds:
        if c["file"] not in active_files:
            continue
        mark = "✅" if c["name"] in elf_names else "❌ 未编入"
        rows.append(
            "| `%s` | %s | %s | `%s:%d` | %s |"
            % (c["name"], esc(c["desc"]), fmt_usage(c), c["file"], c["line"], mark)
        )
    head = [
        "| 命令 | 说明（源码 desc） | 参数提示（函数内 usage 文案） | 源文件:行 | 本固件 |",
        "|---|---|---|---|---|",
    ]
    return "\n".join(head + rows) if rows else "_（当前固件没有自有 msh 命令）_"


def render_others(cmds, active_files) -> str:
    rows = []
    for c in sorted(cmds, key=lambda x: (exp_of(x["file"]), x["name"])):
        if c["file"] in active_files:
            continue
        rows.append(
            "| `%s` | %s | %s | `%s:%d` |"
            % (c["name"], esc(c["desc"]), exp_of(c["file"]), c["file"], c["line"])
        )
    head = [
        "| 命令 | 说明（源码 desc） | 所在实验 | 源文件:行 |",
        "|---|---|---|---|",
    ]
    return "\n".join(head + rows) if rows else "_（没有其它实验的专属命令）_"


def render_elf(cmds, elf_names) -> str:
    own = {c["name"] for c in cmds}
    own_in = sorted(own & elf_names)
    off_in = sorted(elf_names - own)
    lines = []
    lines.append("**自有命令 %d 条**：%s" % (len(own_in), "、".join("`%s`" % n for n in own_in) or "—"))
    lines.append("")
    lines.append("**官方 / 框架命令 %d 条**：%s" % (len(off_in), "、".join("`%s`" % n for n in off_in) or "—"))
    return "\n".join(lines)


def render_meta(active_switch, cmds, active_files, elf_names) -> str:
    n_active = sum(1 for c in cmds if c["file"] in active_files)
    sw = "、".join("`%s=1`" % s for s in active_switch) or "**（没有开关为 1）**"
    return "\n".join([
        "- 生成时间：%s" % datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        "- 当前固件开关：%s" % sw,
        "- 源码命令总数：%d 条（本固件 %d 条 / 其它实验 %d 条）"
        % (len(cmds), n_active, len(cmds) - n_active),
        "- ELF 实测命令总数：%d 条（%s）"
        % (len(elf_names), os.path.basename(ELF) if os.path.exists(ELF) else "未找到 ELF"),
    ])


# --------------------------------------------------------------------------
# 5. AUTO 区块替换
# --------------------------------------------------------------------------
def replace_region(text: str, key: str, body: str) -> str:
    pat = re.compile(
        r"(<!-- AUTO:BEGIN %s -->\n).*?(\n<!-- AUTO:END %s -->)" % (re.escape(key), re.escape(key)),
        re.S,
    )
    if not pat.search(text):
        raise KeyError(key)
    return pat.sub(lambda m: m.group(1) + body + m.group(2), text)


def detail_names(doc: str) -> set:
    return set(re.findall(r"^####\s+([A-Za-z_]\w*)\s*·", doc, re.M))


def _no_ts(text: str) -> str:
    return re.sub(r"^- 生成时间：.*$", "", text, flags=re.M)


# --------------------------------------------------------------------------
# main
# --------------------------------------------------------------------------
def main() -> int:
    check_only = "--check" in sys.argv
    doc_path = DOC
    if "--doc" in sys.argv:
        i = sys.argv.index("--doc")
        if i + 1 >= len(sys.argv):
            print("[ERR] --doc 后面要跟路径")
            return 2
        doc_path = sys.argv[i + 1]

    for p in (SCONSCRIPT, doc_path):
        if not os.path.exists(p):
            print("[ERR] 缺少文件：%s" % p)
            return 2

    cmds = scan_commands()
    active_switch, active_files, _switches = parse_sconscript(SCONSCRIPT)
    elf_names = scan_elf(ELF)

    if not active_switch:
        print("[WARN] applications/SConscript 里没有任何 using_app_xxx=1，本固件按空处理")
    elif len(active_switch) > 1:
        print("[WARN] 同时有 %d 个开关为 1（违反一次只开一个的约定）：%s"
              % (len(active_switch), "、".join(active_switch)))

    doc = read_text(doc_path)
    try:
        new_doc = replace_region(doc, "meta", render_meta(active_switch, cmds, active_files, elf_names))
        new_doc = replace_region(new_doc, "overview", render_overview(cmds, active_files, elf_names))
        new_doc = replace_region(new_doc, "others", render_others(cmds, active_files))
        new_doc = replace_region(new_doc, "elf", render_elf(cmds, elf_names))
    except KeyError as e:
        print("[ERR] 手册里找不到 AUTO 标记：%s" % e)
        return 2

    # 时间戳每次都变，比较一致性时先抹掉，否则 --check 永远报"过期"
    stale = _no_ts(new_doc) != _no_ts(doc)
    if not check_only and stale:
        try:
            with open(doc_path, "w", encoding="utf-8", newline="\n") as fp:
                fp.write(new_doc)
        except PermissionError:
            alt = os.path.join(tempfile.gettempdir(), os.path.basename(doc_path))
            with open(alt, "w", encoding="utf-8", newline="\n") as fp:
                fp.write(new_doc)
            print("[WARN] 没有写权限，已把最新内容输出到：%s" % alt)
            print("       请用有写权限的编辑器把它覆盖回：%s" % doc_path)
            return 2
        try:
            shown = os.path.relpath(doc_path, ROOT)
        except ValueError:          # --doc 指到别的盘符时 relpath 会抛错
            shown = doc_path
        print("[OK ] 已更新 %s" % shown)
        doc = new_doc
    elif not check_only:
        print("[OK ] AUTO 区块已是最新，无需改动")

    # ---- 一致性校验 ----
    active_cmds = [c for c in cmds if c["file"] in active_files]
    have = detail_names(doc)
    missing = [c for c in active_cmds if c["name"] not in have]
    all_names = {c["name"] for c in cmds}
    orphan = sorted(have - all_names)

    print("[..] 源码命令 %d 条，本固件 %d 条，ELF 实测 %d 条"
          % (len(cmds), len(active_cmds), len(elf_names)))

    rc = 0
    if check_only and stale:
        rc = 1
        print("[ERR] AUTO 区块与源码不一致（命令表已过期），请运行：python msh_doc/gen_msh_doc.py")

    if missing:
        rc = 1
        print("[ERR] 以下本固件命令在手册里没有详解小节（补写 `#### <命令> · 标题`）：")
        for c in missing:
            print("        %-10s %s:%d  %s" % (c["name"], c["file"], c["line"], c["desc"]))

    if orphan:
        rc = 1
        print("[ERR] 手册里有详解、但源码里已不存在的命令（请删除对应小节）：")
        for n in orphan:
            print("        %s" % n)

    not_in_elf = [c for c in active_cmds if c["name"] not in elf_names]
    if elf_names and not_in_elf:
        print("[WARN] 源码属于本固件但 ELF 里没有符号（可能没重新编译）：%s"
              % "、".join(c["name"] for c in not_in_elf))

    if rc == 0:
        print("[OK ] 手册与源码一致")
    return rc


if __name__ == "__main__":
    sys.exit(main())
