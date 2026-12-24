"""Turning agent output into short, safe, ASCII strings for a tiny screen."""
import json
import os
import re
import unicodedata

_FRIENDLY = {"\u2018": "'", "\u2019": "'", "\u201c": '"', "\u201d": '"', "\u2013": "-", "\u2014": "-", "\u2026": "...",
             "\u2022": "-", "\u2192": "->", "\u2190": "<-", "\u2713": "ok", "\u2714": "ok", "\u00d7": "x", "\u00a0": " ", "\u2265": ">=", "\u2264": "<="}


def friendly(s):
    """For prose: approximate anything the device has no glyph for."""
    s = "".join(_FRIENDLY.get(c, c) for c in s or "")
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode()
    return re.sub(r"[^\n\x20-\x7e]", " ", s)


def exact(s):
    """For anything being approved: never hide or disguise a character, spell it out instead."""
    out = []
    for c in (s or "").replace("\r\n", "\n"):
        if c == "\n" or " " <= c <= "~":
            out.append(c)
        elif c == "\t":
            out.append("    ")
        else:
            out.append("\\u{%x}" % ord(c))
    return "".join(out)


def headline(s, n=110):
    """First meaningful line of a markdown reply."""
    for line in friendly(s).splitlines():
        line = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", line)
        line = re.sub(r"[*`]|^\s*(#+|[-+]|\d+\.|>)\s+", "", line).strip()
        if re.search(r"[A-Za-z0-9]", line) and not line.startswith("|"):
            first = re.split(r"(?<=[.!?])\s", line)[0]
            return first if len(first) <= n else first[: n - 3].rstrip() + "..."
    return ""


PAGE = 8000      # about 50 screens; past that it's easier on the Mac
CODE_LINES = 14


def _table(rows):
    """Columns don't fit, so each row becomes a short list."""
    cells = [[c.strip() for c in re.split(r"(?<!\\)\|", r.strip().strip("|"))] for r in rows]
    if len(cells) < 2 or not all(re.fullmatch(r":?-+:?", c) for c in cells[1] if c):
        return rows
    head, out = cells[0], []
    for row in cells[2:]:
        if len(head) <= 2:
            out.append("- " + ": ".join(c for c in row if c))
        else:
            out.append("- " + row[0])
            out += ["  %s: %s" % (h, c) if h else "  " + c for h, c in zip(head[1:], row[1:]) if c]
    return out


def _inline(s):
    s = re.sub(r"!?\[([^\]]*)\]\([^)]*\)", r"\1", s)
    parts = re.split(r"(`+)(.+?)\1", s)              # leave what's inside backticks alone
    for i in range(0, len(parts), 3):
        parts[i] = re.sub(r"\*\*(?=\S)(.+?)(?<=\S)\*\*", r"\1", parts[i])
        parts[i] = re.sub(r"(?<!\w)__(?=\S)([^_]+?)(?<=\S)__(?![\w.(])", r"\1", parts[i])   # but not __init__.py
        parts[i] = re.sub(r"(?<![\w*])\*(?=\S)([^*]+?)(?<=\S)\*(?![\w*])", r"\1", parts[i])
    return "".join(p for i, p in enumerate(parts) if i % 3 != 1)


def readable(s, limit=PAGE):
    """A whole markdown reply as plain lines for the small screen. Lines of code start with a tab."""
    out, table, code, fence = [], [], None, ""

    def flush():
        if table:
            out.extend(_inline(x) for x in _table(table))
            table.clear()

    def end_code():
        while code and not code[-1].strip():
            code.pop()
        pad = min((len(x) - len(x.lstrip()) for x in code if x.strip()), default=0)
        out.extend("\t" + x[pad:] for x in code[:CODE_LINES])
        if len(code) > CODE_LINES:
            out.append("[%d more lines on your Mac]" % (len(code) - CODE_LINES))

    for line in friendly((s or "").replace("\r\n", "\n").replace("\t", "    ")).split("\n"):
        mark = re.match(r"\s*(```+|~~~+)", line)
        if code is not None:
            if mark and mark.group(1).startswith(fence) and not line.strip().strip("`~"):
                end_code()
                code = None
            else:
                code.append(line.rstrip())
            continue
        if line.lstrip().startswith("|"):
            table.append(line)
            continue
        flush()
        if mark:
            code, fence = [], mark.group(1)
        elif re.fullmatch(r"\s*([-*_])(\s*\1){2,}\s*", line):
            out.append("")
        elif re.match(r"\s*#+\s", line):
            out += ["", _inline(re.sub(r"^\s*#+\s+|\s+#+\s*$", "", line))]
        else:
            line = re.sub(r"^\s*(>\s?)+", "", line)
            line = re.sub(r"^(\s*)[*+-]\s+", r"\1- ", line)
            out.append(_inline(line).rstrip())
    flush()
    if code is not None:
        end_code()
    text = re.sub(r"\n{3,}", "\n\n", "\n".join(out)).strip("\n")
    if len(text) > limit:
        text = text[:limit].rsplit("\n" if "\n" in text[limit - 400:limit] else " ", 1)[0].rstrip() + "\n\n[The rest is on your Mac]"
    return text


def base(path):
    return friendly(os.path.basename(str(path or "").rstrip("/"))) or "a file"


def activity(tool, inp):
    """What an agent is doing right now, in a few words."""
    inp = inp if isinstance(inp, dict) else {}
    t = (tool or "").lower()
    path = inp.get("file_path") or inp.get("path") or inp.get("notebook_path") or inp.get("absolute_path")
    if t in ("bash", "shell", "run_shell_command", "exec_command", "powershell"):
        cmd = inp.get("command") or inp.get("cmd") or ""
        cmd = " ".join(cmd) if isinstance(cmd, list) else str(cmd)
        return "$ " + friendly(cmd).replace("\n", " ")[:80]
    if t == "apply_patch":
        m = re.search(r"\*\*\* (?:Update|Add|Delete) File: (.+)", str(inp.get("command", "")))
        return "Editing " + base(m.group(1) if m else "")
    if t in ("edit", "multiedit", "write", "notebookedit", "write_file", "replace"):
        return ("Writing " if t in ("write", "write_file") else "Editing ") + base(path)
    if t in ("read", "read_file", "read_many_files"):
        return "Reading " + base(path)
    if t in ("grep", "glob", "search_file_content", "grep_search", "list_directory", "ls"):
        return "Searching the code"
    if t in ("websearch", "google_web_search"):
        return "Searching the web"
    if t in ("webfetch", "web_fetch"):
        return "Reading a web page"
    if t in ("agent", "task"):
        return "Briefing a helper"
    if t in ("todowrite", "taskcreate", "taskupdate", "update_plan"):
        return "Planning"
    if t == "askuserquestion":
        return "Asking you something"
    m = re.match(r"mcp_+([^_].*?)_+(.+)", tool or "")
    return "Using " + friendly(m.group(1) if m else tool or "a tool")


LIMIT = 3000


def describe(tool, inp):
    """(title, body, cut) for an approval. `cut` means the device must not approve it."""
    inp = inp if isinstance(inp, dict) else {"input": inp}
    t = (tool or "").lower()
    if t in ("bash", "shell", "run_shell_command", "exec_command", "powershell") and (inp.get("command") or inp.get("cmd")):
        cmd = inp.get("command") or inp.get("cmd")
        body = exact(" ".join(cmd) if isinstance(cmd, list) else str(cmd))
        return "Run a command?", body[:LIMIT], len(body) > LIMIT
    if t in ("edit", "multiedit", "write", "notebookedit"):
        path = str(inp.get("file_path") or inp.get("notebook_path") or "")
        edits = inp.get("edits") or [inp]
        lines = []
        for e in edits:
            lines += ["- " + x for x in exact(str(e.get("old_string") or "")).splitlines()]
            lines += ["+ " + x for x in exact(str(e.get("new_string") or e.get("content") or e.get("new_source") or "")).splitlines()]
        shown = [x[:160] for x in lines[:24]]
        if len(lines) > len(shown):
            shown.append("[%d more lines, see your Mac]" % (len(lines) - len(shown)))
        return ("Write a file?" if t == "write" else "Edit a file?"), exact(path) + "\n" + "\n".join(shown), False
    if t == "exitplanmode":
        body = friendly(re.sub(r"[*`#]", "", str(inp.get("plan") or "")))
        return "Start on this plan?", body[:LIMIT], len(body) > LIMIT
    if t == "webfetch" and inp.get("url"):
        return "Open a web page?", exact(str(inp["url"]))[:LIMIT], len(str(inp["url"])) > LIMIT
    if t == "apply_patch":
        body = exact(str(inp.get("command") or ""))
        return "Edit files?", body[:LIMIT], len(body) > LIMIT
    m = re.match(r"mcp_+([^_].*?)_+(.+)", tool or "")
    body = exact((m.group(2) if m else str(tool)) + "\n" + json.dumps(inp, indent=1, ensure_ascii=False))
    return "Use %s?" % friendly(m.group(1) if m else tool or "a tool"), body[:LIMIT], len(body) > LIMIT
