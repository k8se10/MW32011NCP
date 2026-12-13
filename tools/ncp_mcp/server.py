"""mw32011ncpmcp -- an MCP server for developing MW32011NCP (Native Community Patches).

Gives a model structured, permission-controlled access to the project: config, logs, dumps, builds, the issue
tracker, PATCHNOTES, docs hygiene, git hygiene and the plugin API. The project's hard rules are enforced in code
(see ncp_rules.py) and exposed as a resource, so they travel with the tool instead of living only in a prompt.

Deliberately absent: launching the game, attaching a live debugger, publishing a release, force-pushing, editing
the permission policy. See README.md.
"""
from __future__ import annotations

import functools, json, os, re, shutil, struct, subprocess, sys, tempfile, time
from glob import glob
from pathlib import Path

from mcp.server.mcpserver import MCPServer

sys.path.insert(0, str(Path(__file__).resolve().parent))
import ncp_rules as R
from ncp_perms import Policy, Denied, audit, AUDIT_DIR

ROOT = Path(__file__).resolve().parents[2]          # .../MW32011NCP
P = Policy()
GAME = Path(P.get("game_dir"))
MAXOUT = int(P.get("max_output_chars", 60000))

INSTRUCTIONS = (
    "MW32011NCP developer server. Hard rules (enforced): never launch the game or attach a live debugger; build x64 only; "
    "stage named paths only; no game binaries/archives/decompiled scripts in git; commit as `type: description` with no "
    "session URLs; commit/push straight to main after pull --rebase; release-flagged builds and UNSECURED MODE need a "
    "confirmation token; never re-enable ImagePoolOverflowFallback. Read `ncp_rules` for the full list with reasons. "
    "Dangerous tools return a one-time confirmation token: show the summary to the user, and only call again with the "
    "token if the user approves. Report build-verified work as build-verified, not as tested in game."
)
mcp = MCPServer("mw32011ncpmcp", instructions=INSTRUCTIONS)


# --------------------------------------------------------------------------------------------- plumbing
def clip(s) -> str:
    if not isinstance(s, str):
        s = json.dumps(s, indent=1, default=str)
    return s if len(s) <= MAXOUT else s[:MAXOUT] + f"\n...[truncated, {len(s) - MAXOUT} more chars]"


def tool(name: str, needs: str, desc: str):
    def deco(fn):
        @functools.wraps(fn)
        def wrapper(*a, **kw):
            t0 = time.time()
            try:
                P.check(name, needs)
                # Commits and pushes fail closed: no action that cannot be recorded.
                if needs in ("git", "push") and not audit({"tool": name, "tier": P.tier, "status": "starting"}):
                    raise Denied("the audit log cannot be written")
                out = fn(*a, **kw)
                status = "ok"
            except Denied as e:
                out, status = f"DENIED: {e}", "denied"
            except Exception as e:  # never let a tool crash the server
                out, status = f"ERROR: {type(e).__name__}: {e}", "error"
            audit({"tool": name, "tier": P.tier, "status": status, "args": kw or list(a), "ms": int((time.time() - t0) * 1000)})
            return clip(out)
        mcp.tool(name=name, description=f"[tier: {needs}] {desc}")(wrapper)
        return wrapper
    return deco


def gate(action: str, args: dict, token: str | None, summary: str):
    """Return None when the action may proceed, else a message carrying a one-time confirmation token."""
    if not P.needs_confirm(action):
        return None
    if P.redeem(action, args, token):
        return None
    return json.dumps({"needs_confirmation": True, "action": action, "summary": summary,
                       "confirm_token": P.issue(action, args),
                       "how": "Show this summary to the user. If they approve, call the same tool again with the same arguments plus confirm_token."}, indent=1)


def run(cmd: list[str], cwd: Path | None = None, timeout: int = 120, stdin: str | None = None) -> tuple[int, str]:
    p = subprocess.run(cmd, cwd=str(cwd or ROOT), capture_output=True, text=True, timeout=timeout, input=stdin, encoding="utf-8", errors="replace")
    return p.returncode, (p.stdout or "") + (p.stderr or "")


def git(*args: str, timeout: int = 120, stdin: str | None = None) -> tuple[int, str]:
    return run(["git", "-C", str(ROOT), *args], timeout=timeout, stdin=stdin)


def safe_repo_path(rel: str) -> Path:
    p = (ROOT / rel).resolve()
    try:
        r = p.relative_to(ROOT.resolve())
    except ValueError:
        raise Denied(f"{rel!r} is outside the repository.")
    if ".git" in r.parts[:1] or r.name.lower() in (".env", "credentials.json") or p.suffix.lower() in (".exe", ".dll", ".dmp", ".ff", ".iwd"):
        raise Denied(f"{rel!r} is not readable through this server.")
    return p


def tail_bytes(path: Path, nbytes: int) -> str:
    size = path.stat().st_size
    with open(path, "rb") as f:
        f.seek(max(0, size - nbytes))
        return f.read().decode("utf-8", errors="replace")


# --------------------------------------------------------------------------------------------- rules / policy
@tool("ncp_rules", "read", "The project's rules with reasons. Optional topic: safety|build|git|release|docs|code|scope|method|config.")
def ncp_rules(topic: str = "") -> str:
    return R.rules_text(topic or None)


@mcp.resource("ncp://rules")
def rules_resource() -> str:
    return R.rules_text()


@mcp.prompt()
def ncp_session_start() -> str:
    return ("You are working on MW32011NCP. Start by calling ncp_status and preflight, and read ncp_rules. "
            "Never launch the game or use a live debugger. Build x64 only. Stage named paths. Report build-verified vs tested honestly.\n\n"
            + R.rules_text())


@tool("policy_show", "read", "Show the effective permission policy: tier, allow/deny, which actions need confirmation.")
def policy_show() -> str:
    return {"policy_file": P.source, "tier": P.tier, "allow": sorted(P.allow), "deny": sorted(P.deny),
            "require_confirm": sorted(P.confirm), "game_dir": str(GAME),
            "note": "Raise the tier only by editing the policy file yourself; the server never changes it.",
            "tiers": {"read": "inspect only", "config": "+ edit the live ini and PATCHNOTES", "build": "+ x64 builds",
                      "git": "+ stage/commit locally", "push": "+ push to origin/main"}}


@tool("audit_tail", "read", "Last N entries of the server's own audit log (every tool call, with status).")
def audit_tail(n: int = 30) -> str:
    f = AUDIT_DIR / "audit.jsonl"
    return "".join(f.read_text(encoding="utf-8").splitlines(True)[-n:]) if f.exists() else "(empty)"


# --------------------------------------------------------------------------------------------- status / install
def pe_machine(p: Path) -> str:
    try:
        with open(p, "rb") as f:
            d = f.read(4096)
        off = struct.unpack_from("<I", d, 0x3C)[0]
        return {0x8664: "x64", 0x14C: "x86"}.get(struct.unpack_from("<H", d, off + 4)[0], "other")
    except Exception:
        return "?"


def has_release_marker(p: Path) -> bool:
    try:
        return b"NCP_RELEASE_BUILD_OK" in p.read_bytes()
    except OSError:
        return False


def game_running() -> list[str]:
    try:
        _, out = run(["tasklist", "/FO", "CSV", "/NH"], timeout=20)
    except Exception:
        return []
    return sorted({l.split('","')[0].strip('"') for l in out.splitlines() if re.match(r'"iw5(sp|mp)', l, re.I)})


@tool("deployed_status", "read", "What is installed in the game folder: files, sizes, times, architecture, and whether d3d9.dll/the core is a RELEASE-flagged build.")
def deployed_status() -> str:
    rows = []
    for rel in ("d3d9.dll", "plugins/mw32011ncp.dll", "plugins/mw32011nsp_security.dll", "NCPConfigurator.exe", "tools/TextureCacheBuilder.exe"):
        p = GAME / rel
        if p.exists():
            st = p.stat()
            rows.append({"file": rel, "mb": round(st.st_size / 1048576, 2), "modified": time.strftime("%Y-%m-%d %H:%M", time.localtime(st.st_mtime)),
                         "arch": pe_machine(p), "release_flagged": has_release_marker(p) if rel in ("d3d9.dll", "plugins/mw32011ncp.dll") else None})
        else:
            rows.append({"file": rel, "missing": True})
    return {"game_dir": str(GAME), "running_game_processes": game_running(), "files": rows}


@tool("ncp_status", "read", "One-call overview: version, branch, dirty tree, release-flag state, UNSECURED MODE, enabled diagnostics, running game.")
def ncp_status() -> str:
    ver = re.search(r'kModVersionString\s*=\s*"([^"]+)"', (ROOT / "proxy_d3d9/src/ncp_version.h").read_text(encoding="utf-8", errors="replace"))
    _, branch = git("rev-parse", "--abbrev-ref", "HEAD")
    _, head = git("log", "-1", "--format=%h %s")
    _, st = git("status", "--porcelain")
    lines = [l for l in st.splitlines() if l.strip()]
    warns = []
    for rel in ("d3d9.dll", "plugins/mw32011ncp.dll"):
        if (GAME / rel).exists() and has_release_marker(GAME / rel):
            warns.append(f"{rel} in the game folder is a RELEASE-flagged build: rebuild without NcpReleaseBuild so it reads as a dev build.")
    cfg = parse_ini()
    if cfg.get(("Plugins", "Enabled"), {}).get("value") == "1":
        warns.append("[Plugins] Enabled=1: UNSECURED MODE is active.")
    diag = [f"[{s}] {k}={e['value']}" for (s, k), e in cfg.items() if s == "Developer" and e["value"] not in ("0", "")]
    if diag:
        warns.append("Developer/diagnostic keys on (restore to 0 when done): " + ", ".join(diag))
    gp = game_running()
    if gp:
        warns.append(f"Game running ({', '.join(gp)}): builds that deploy into the game folder will fail until it exits.")
    return {"version": ver.group(1) if ver else "?", "branch": branch.strip(), "head": head.strip(), "changed_files": len(lines),
            "untracked": sum(1 for l in lines if l.startswith("??")), "tier": P.tier, "warnings": warns}


# --------------------------------------------------------------------------------------------- config
def ini_path() -> Path:
    return GAME / "mw3ncp_config.ini"


def parse_ini(path: Path | None = None) -> dict:
    p = path or ini_path()
    if not p.exists():
        return {}
    sec, comment, out = "", [], {}
    for line in p.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.strip()
        if s.startswith(";"):
            comment.append(s[1:].strip())
        elif s.startswith("[") and s.endswith("]"):
            sec, comment = s[1:-1], []
        elif "=" in s:
            k, v = s.split("=", 1)
            out[(sec, k.strip())] = {"value": v.strip(), "comment": "\n".join(comment)}
            comment = []
        else:
            comment = []
    return out


@tool("config_list", "read", "List mw3ncp_config.ini keys with values (live file in the game folder). Filter by section and/or text in key/comment.")
def config_list(section: str = "", contains: str = "", with_comments: bool = False) -> str:
    rows = []
    for (s, k), e in parse_ini().items():
        if section and s.lower() != section.lower():
            continue
        if contains and contains.lower() not in (k + " " + e["comment"]).lower():
            continue
        rows.append(f"[{s}] {k}={e['value']}" + (f"\n    {e['comment'][:400]}" if with_comments else ""))
    return "\n".join(rows) or "no matches"


@tool("config_get", "read", "One key with its full help comment (the comment is also what NCPConfigurator shows).")
def config_get(section: str, key: str) -> str:
    e = next((v for (s, k), v in parse_ini().items() if s.lower() == section.lower() and k.lower() == key.lower()), None)
    return f"[{section}] {key}={e['value']}\n{e['comment']}" if e else f"No such key [{section}] {key}"


@tool("config_set", "config", "Set one EXISTING key in the live mw3ncp_config.ini (the game hot-reloads within ~1s). Backs up first. Some keys are refused; UNSECURED MODE needs a token.")
def config_set(section: str, key: str, value: str, confirm_token: str = "") -> str:
    if not re.fullmatch(r"[\w .,:\\/+\-]*", value):
        raise Denied("value contains characters outside [A-Za-z0-9_ .,:\\/+-].")
    cfg = parse_ini()
    hit = next(((s, k) for (s, k) in cfg if s.lower() == section.lower() and k.lower() == key.lower()), None)
    if not hit:
        return f"No such key [{section}] {key}. Use config_list to find the exact name; this tool never adds keys."
    section, key = hit
    bad = R.CONFIG_DENY.get((section, key))
    if bad and value.strip() == bad[0]:
        raise Denied(f"[{section}] {key}={value} is refused: {bad[1]}")
    cf = R.CONFIRM_CONFIG.get((section, key))
    if cf and value.strip() == cf[0]:
        g = gate(cf[1], {"s": section, "k": key, "v": value}, confirm_token,
                 "Turning plugins on puts the mod in UNSECURED MODE: every DLL in plugins\\ loads with full access to the game and NCP, and a warning modal shows each launch.")
        if g:
            return g
    p = ini_path()
    raw = p.read_bytes().decode("utf-8", errors="replace")
    nl = "\r\n" if "\r\n" in raw else "\n"
    lines, cur, done, old = raw.split(nl), "", False, ""
    for i, l in enumerate(lines):
        s = l.strip()
        if s.startswith("[") and s.endswith("]"):
            cur = s[1:-1]
        elif cur == section and "=" in s and not s.startswith(";") and s.split("=", 1)[0].strip() == key:
            old = s.split("=", 1)[1].strip()
            lines[i] = f"{key}={value}"
            done = True
            break
    if not done:
        return "Key found by the parser but not by the writer; refusing to guess."
    bk = AUDIT_DIR / "backups"
    bk.mkdir(parents=True, exist_ok=True)
    shutil.copy2(p, bk / f"mw3ncp_config.{time.strftime('%Y%m%d_%H%M%S')}.ini")
    for old_b in sorted(bk.glob("mw3ncp_config.*.ini"))[:-20]:
        old_b.unlink(missing_ok=True)
    p.write_bytes(nl.join(lines).encode("utf-8"))
    note = " (a [Developer] switch: set it back to 0 when finished)" if section == "Developer" and value.strip() not in ("0", "") else ""
    return f"[{section}] {key}: {old} -> {value}{note}. Backup kept in tools/ncp_mcp/audit/backups."


# --------------------------------------------------------------------------------------------- logs / dumps
@tool("log_list", "read", "Logs in the game folder with size and age.")
def log_list() -> str:
    return [{"name": p.name, "mb": round(p.stat().st_size / 1048576, 2), "modified": time.strftime("%Y-%m-%d %H:%M", time.localtime(p.stat().st_mtime))}
            for p in sorted(GAME.glob("*.log"))]


def log_path(name: str) -> Path:
    if not re.fullmatch(r"[\w.\-]+\.log", name):
        raise Denied("log name must be a plain *.log file name in the game folder.")
    p = GAME / name
    if not p.exists():
        raise Denied(f"{name} not found; use log_list.")
    return p


@tool("log_tail", "read", "Last N lines of a log (default proxy_d3d9.log), optionally only lines matching a regex. Scans at most the policy's max_log_scan_bytes from the end.")
def log_tail(name: str = "proxy_d3d9.log", lines: int = 80, pattern: str = "") -> str:
    ls = tail_bytes(log_path(name), int(P.get("max_log_scan_bytes"))).splitlines()
    if pattern:
        rx = re.compile(pattern, re.I)
        ls = [l for l in ls if rx.search(l)]
    return "\n".join(ls[-max(1, min(lines, 1000)):])


@tool("log_summary", "read", "Triage a log: counts of FATAL/failed/error lines, hook installs, plugin-loader and updater lines, release/unsecured markers, and the newest problems.")
def log_summary(name: str = "proxy_d3d9.log") -> str:
    ls = tail_bytes(log_path(name), int(P.get("max_log_scan_bytes"))).splitlines()
    pats = {"fatal": r"FATAL", "failed": r"\bfail(ed|ure)\b", "error": r"\berror\b", "hook_lines": r"hook(ed| install)", "plugin_loader": r"\[plugin-loader\]",
            "updater": r"\[updater\]", "release_marker": r"NCP_RELEASE_BUILD_OK", "unsecured": r"UNSECURED MODE", "diag_lines": r"-diag"}
    counts = {k: sum(1 for l in ls if re.search(v, l, re.I)) for k, v in pats.items()}
    recent = [l for l in ls if re.search(r"FATAL|\bfail(ed|ure)\b", l, re.I)][-12:]
    return {"scanned_lines": len(ls), "counts": counts, "newest_problems": recent,
            "hint": "diag_lines in the thousands means a [Developer] diagnostic is on." if counts["diag_lines"] > 1000 else ""}


@tool("crash_dumps_list", "read", "Crash and hang dumps (WER CrashDumps for the game/tools, hangdump_*.dmp in the game folder). Analyse them OFFLINE only (static .dmp reading).")
def crash_dumps_list(limit: int = 15) -> str:
    dirs = [Path(os.environ.get("LOCALAPPDATA", "")) / "CrashDumps", GAME]
    found = []
    for d in dirs:
        for p in (d.glob("*.dmp") if d.exists() else []):
            if re.match(r"(iw5|NCP|TextureCache|hangdump)", p.name, re.I):
                found.append(p)
    found.sort(key=lambda p: p.stat().st_mtime, reverse=True)
    return {"dumps": [{"path": str(p), "mb": round(p.stat().st_size / 1048576, 1), "modified": time.strftime("%Y-%m-%d %H:%M", time.localtime(p.stat().st_mtime))} for p in found[:limit]],
            "note": "A dump only symbolizes against the exact DLL build it came from: do not rebuild before reading it. Never attach live."}


# --------------------------------------------------------------------------------------------- repo reading / search
@tool("repo_read", "read", "Read a text file from the repo (line range). Binaries, .git and secrets are refused.")
def repo_read(path: str, start: int = 1, count: int = 200) -> str:
    p = safe_repo_path(path)
    ls = p.read_text(encoding="utf-8", errors="replace").splitlines()
    s = max(1, start)
    return "\n".join(f"{i}\t{l}" for i, l in enumerate(ls[s - 1:s - 1 + min(count, 1500)], s))


@tool("repo_search", "read", "git grep the tracked repo (fixed string unless regex=true). Vendored trees (dxvk, tools/iw5oat) are excluded unless include_vendor.")
def repo_search(pattern: str, path: str = "", regex: bool = False, include_vendor: bool = False, max_lines: int = 150) -> str:
    args = ["grep", "-n", "-I", "--no-color"] + ([] if regex else ["-F"]) + ["-e", pattern, "--"]
    args += [path] if path else ["."]
    if not include_vendor:
        args += [":(exclude)dxvk", ":(exclude)tools/iw5oat"]
    _, out = git(*args, timeout=60)
    ls = out.splitlines()
    if not ls:
        return "no matches"
    return "\n".join(ls[:max_lines]) + (f"\n...{len(ls) - max_lines} more" if len(ls) > max_lines else "")


# --------------------------------------------------------------------------------------------- tracker / versions / patchnotes
def tracker() -> list[tuple[int, str, int, int]]:
    ls = (ROOT / "re_notes/known_issues_x64.md").read_text(encoding="utf-8", errors="replace").splitlines()
    heads = [(i, int(m.group(1)), m.group(2)) for i, l in enumerate(ls) if (m := re.match(r"## (\d+)\. (.*)", l))]
    return [(n, t, a, heads[j + 1][0] if j + 1 < len(heads) else len(ls)) for j, (a, n, t) in enumerate(heads)]


@tool("issues_index", "read", "x64 known-issues tracker index: number, title, status line. Optional text filter.")
def issues_index(contains: str = "") -> str:
    ls = (ROOT / "re_notes/known_issues_x64.md").read_text(encoding="utf-8", errors="replace").splitlines()
    out = []
    for n, t, a, b in tracker():
        st = next((l.strip() for l in ls[a:min(b, a + 12)] if l.strip().lower().startswith("**status")), "")
        if contains.lower() in (t + st).lower():
            out.append(f"#{n} {t[:110]} | {st[:90]}")
    return "\n".join(out)


@tool("issue_get", "read", "One tracker issue's text (status line first), capped. Use start to page.")
def issue_get(number: int, start: int = 0, max_lines: int = 120) -> str:
    ls = (ROOT / "re_notes/known_issues_x64.md").read_text(encoding="utf-8", errors="replace").splitlines()
    for n, t, a, b in tracker():
        if n == number:
            return "\n".join(ls[a + start:min(b, a + start + max_lines)]) + f"\n[lines {a + start + 1}-{min(b, a + start + max_lines)} of {b}]"
    return f"No issue #{number}"


@tool("versions_db", "read", "versions.json (release status database) and release_policy.json.")
def versions_db() -> str:
    return {"versions": json.loads((ROOT / "versions.json").read_text(encoding="utf-8")),
            "policy": json.loads((ROOT / "release_policy.json").read_text(encoding="utf-8"))}


def patchnotes_blocks() -> list[tuple[str, int, int]]:
    ls = (ROOT / "PATCHNOTES.md").read_text(encoding="utf-8", errors="replace").splitlines()
    hs = [i for i, l in enumerate(ls) if l.startswith("## ")]
    return [(ls[h], h, hs[j + 1] if j + 1 < len(hs) else len(ls)) for j, h in enumerate(hs)]


@tool("patchnotes_unreleased", "read", "The current '## Unreleased' section of PATCHNOTES.md.")
def patchnotes_unreleased() -> str:
    ls = (ROOT / "PATCHNOTES.md").read_text(encoding="utf-8", errors="replace").splitlines()
    for h, a, b in patchnotes_blocks():
        if h.lower().startswith("## unreleased"):
            return "\n".join(ls[a:b])
    return "No Unreleased section."


def _patchnotes_problems() -> list[str]:
    ls = (ROOT / "PATCHNOTES.md").read_text(encoding="utf-8", errors="replace").splitlines()
    canon = {"What's New", "Fixed", "Documentation", "Groundwork", "Investigated, Not Yet Resolved"}
    probs = []
    for bi, (h, a, b) in enumerate(patchnotes_blocks()[:3]):
        seen, last = set(), 0
        for l in ls[a:b]:
            if l.startswith("### "):
                name = l[4:].strip()
                if name in seen:
                    probs.append(f"{h[:50]}: duplicate '### {name}'")
                seen.add(name)
                last = 0
                if name not in canon:
                    probs.append(f"{h[:50]}: non-canonical heading '### {name}'")
            elif bi == 0 and (m := re.match(r"(\d+)\. \*\*", l)):
                n = int(m.group(1))
                if n != last + 1:
                    probs.append(f"{h[:50]}: numbering jumps {last} -> {n}")
                last = n
    return probs


@tool("patchnotes_check", "read", "Lint PATCHNOTES.md: duplicate ### headings inside one release, non-canonical heading names, numbering that does not restart at 1 (newest 3 sections; numbering only in the newest).")
def patchnotes_check() -> str:
    return "\n".join(_patchnotes_problems()) or "PATCHNOTES structure OK."


@tool("patchnotes_add", "config", "Append a numbered entry to a section of '## Unreleased' (creates the section once, in canonical order). Never creates a second heading of a kind.")
def patchnotes_add(section: str, text: str) -> str:
    order = ["What's New", "Fixed", "Documentation", "Groundwork", "Investigated, Not Yet Resolved"]
    if section not in order:
        raise Denied(f"section must be one of {order}")
    if "\n" in text or re.search(r"claude-session|claude\.ai/code", text, re.I):
        raise Denied("one line, no session URLs.")
    p = ROOT / "PATCHNOTES.md"
    raw = p.read_bytes().decode("utf-8")
    nl = "\r\n" if "\r\n" in raw else "\n"
    ls = raw.split(nl)
    blk = next(((a, b) for h, a, b in patchnotes_blocks() if h.lower().startswith("## unreleased")), None)
    if not blk:
        raise Denied("no '## Unreleased' section.")
    a, b = blk
    heads = {ls[i][4:].strip(): i for i in range(a, b) if ls[i].startswith("### ")}
    if section in heads:
        h = heads[section]
        end = next((i for i in range(h + 1, b) if ls[i].startswith("### ")), b)
        items = [i for i in range(h + 1, end) if re.match(r"\d+\. ", ls[i])]
        n = int(re.match(r"(\d+)\.", ls[items[-1]]).group(1)) + 1 if items else 1
        ls.insert((items[-1] if items else h) + 1, f"{n}. {text}")
    else:
        later = [heads[s] for s in order[order.index(section) + 1:] if s in heads]
        at = min(later) if later else b
        ls[at:at] = [f"### {section}", f"1. {text}", ""]
    p.write_bytes(nl.join(ls).encode("utf-8"))
    return f"Added to Unreleased > {section}. Run patchnotes_check."


# --------------------------------------------------------------------------------------------- docs hygiene
PUBLIC_DOCS = ["README.md", "PATCHNOTES.md", "PLUGIN_API.md", "CODE_STANDARDS.md", "LTS_POLICY.md", "plugin_api", "nexus", "wiki", "re_notes"]
HYGIENE = [(r"Claude-Session|claude\.ai/code/session", "session URL"),
           (r"GitHub Support ticket|support ticket #?\d{5,}", "internal support-ticket detail"),
           (r"leaked? (the )?(game )?(binar|executable|exe)", "game-binary incident wording")]


def _hygiene_findings() -> list[str]:
    findings = []
    _, files = git("ls-files", *PUBLIC_DOCS)
    for f in files.splitlines():
        if not f.lower().endswith((".md", ".txt")):
            continue
        try:
            txt = (ROOT / f).read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        for rx, what in HYGIENE:
            m = re.search(rx, txt, re.I)
            if m:
                findings.append(f"{f}: {what}: ...{txt[max(0, m.start() - 30):m.end() + 30]!r}")
    _, tracked = git("ls-files")
    for f in tracked.splitlines():
        low = f.lower()
        if low.startswith(R.ALLOWED_STAGE_PREFIXES):
            continue
        if low.endswith((".exe", ".dll", ".pdb", ".dmp", ".ff", ".iwd", ".gsc", ".gscbin")):
            findings.append(f"TRACKED forbidden file type: {f}")
    return findings


@tool("docs_hygiene_check", "read", "Scan tracked public docs for session URLs, internal-incident wording and tracked game binaries/decompiled scripts; show README vs LTS_POLICY status lines.")
def docs_hygiene_check() -> str:
    lts = [l.strip()[:140] for l in (ROOT / "README.md").read_text(encoding="utf-8", errors="replace").splitlines() if "LTS" in l][:8]
    pol = (ROOT / "LTS_POLICY.md").read_text(encoding="utf-8", errors="replace")
    cs = re.search(r"(?is)current status(.{0,500})", pol)
    return {"findings": _hygiene_findings() or ["none"], "readme_LTS_lines": lts,
            "LTS_POLICY_current_status": cs.group(1).strip()[:400] if cs else "?",
            "reminder": "README badges and callout are live status: re-check them whenever LTS_POLICY changes."}


# --------------------------------------------------------------------------------------------- plugin API
@tool("plugin_api_info", "read", "Plugin API and Core API versions and function tables parsed from plugin_api/include, plus the docs list.")
def plugin_api_info() -> str:
    inc = ROOT / "plugin_api/include"
    out = {}
    for hdr, ver in (("mw3ncp_plugin_api.h", "MW3NCP_PLUGIN_API_VERSION"), ("mw3ncp_core_api.h", "MW3NCP_CORE_API_VERSION")):
        t = (inc / hdr).read_text(encoding="utf-8", errors="replace")
        v = re.search(ver + r"\s+(\d+)", t)
        out[hdr] = {"version": v.group(1) if v else "?", "functions": re.findall(r"\(\*\s*(\w+)\s*\)\s*\(", t)}
    out["docs"] = sorted(str(p.relative_to(ROOT)) for p in (ROOT / "plugin_api").rglob("*.md"))
    out["unsecured_mode"] = "[Plugins] Enabled=1 shows a per-launch modal and marks the watermark."
    return out


# --------------------------------------------------------------------------------------------- build
def find_msbuild() -> str:
    for pat in ("C:/Program Files/Microsoft Visual Studio/*/*/MSBuild/Current/Bin/MSBuild.exe",
                "C:/Program Files/Microsoft Visual Studio/*/*/MSBuild/*/Bin/MSBuild.exe"):
        hits = sorted(glob(pat))
        if hits:
            return hits[-1]
    raise Denied("MSBuild.exe not found under Program Files\\Microsoft Visual Studio.")


# name -> (project, supports release flag, deploys into the game folder)
BUILD_TARGETS = {
    "core": ("proxy_d3d9/proxy_d3d9.vcxproj", True, True),
    "loader": ("loader/ncp_loader.vcxproj", True, True),
    "nsp": ("security/tools/ncp_plugin_netcode_fixes/ncp_plugin_netcode_fixes.vcxproj", False, True),
    "configurator": ("configurator/ncp_configurator.vcxproj", False, False),
    "cache_builder": ("tools/texture_cache_builder/TextureCacheBuilder.vcxproj", False, False),
    "example_rgb_text": ("tools/example_plugin_rgb_text/example_plugin_rgb_text.vcxproj", False, False),
}
STATE = AUDIT_DIR / "state.json"


@tool("build_list", "read", "Buildable targets and whether each supports the release flag / deploys into the game folder.")
def build_list() -> str:
    return {k: {"project": v[0], "release_flag_supported": v[1], "deploys_into_game_folder": v[2]} for k, v in BUILD_TARGETS.items()} | {"_platform": "x64 only, always"}


@tool("build", "build", "MSBuild a target for x64 (never Win32). Returns errors/warnings and outputs. release_flag needs a token and a user greenlight; rebuild without it afterwards. Refuses deploying targets while the game runs.")
def build(target: str, configuration: str = "Release", release_flag: bool = False, confirm_token: str = "") -> str:
    if target not in BUILD_TARGETS:
        raise Denied(f"unknown target {target!r}; one of {sorted(BUILD_TARGETS)}")
    if configuration not in ("Release", "Debug"):
        raise Denied("configuration must be Release or Debug.")
    proj, can_flag, deploys = BUILD_TARGETS[target]
    if release_flag:
        if not can_flag:
            raise Denied(f"{target} has no release flag.")
        g = gate("build_release", {"t": target, "c": configuration}, confirm_token,
                 f"Build {target} with -p:NcpReleaseBuild=true. The result reports itself as an official build. Only do this on the user's explicit release greenlight, and rebuild without the flag afterwards.")
        if g:
            return g
    running = game_running()
    if deploys and running:
        raise Denied(f"{', '.join(running)} is running; {target} deploys into the game folder and the link would fail. Ask the user to close the game (this server never kills processes).")
    cmd = [find_msbuild(), str(ROOT / proj), f"-p:Configuration={configuration}", "-p:Platform=x64", "-v:m", "-nologo", "-m"]
    if release_flag:
        cmd.append("-p:NcpReleaseBuild=true")
    t0 = time.time()
    rc, out = run(cmd, timeout=int(P.get("build_timeout_s")))
    ls = out.splitlines()
    errs = [l.strip() for l in ls if re.search(r"\berror\b", l, re.I)]
    warns = [l for l in ls if re.search(r"\bwarning\b", l, re.I)]
    outs = [l.strip() for l in ls if "->" in l]
    res = {"target": target, "ok": rc == 0 and not errs, "seconds": int(time.time() - t0), "errors": errs[:30], "warning_count": len(warns),
           "outputs": outs[:6], "verified": "build-verified only; NOT tested in game"}
    if release_flag:
        res["REMINDER"] = "Release-flagged build deployed. Run tools/package_release.ps1, then rebuild this target WITHOUT release_flag so the install is a dev build again."
    return res


# --------------------------------------------------------------------------------------------- plugins
EXAMPLES = ROOT / "plugin_api/examples"
HARNESS = ROOT / "tools/plugin_harness"
FIRST_PARTY_DLLS = {"mw32011ncp", "mw32011nsp_security", "d3d9"}


def plugin_dir(name: str) -> Path:
    d = EXAMPLES / name
    if not re.fullmatch(r"[a-z0-9_]+", name) or name in FIRST_PARTY_DLLS or not d.is_dir() or not [*d.glob("*.c"), *d.glob("*.cpp")]:
        have = sorted(p.name for p in EXAMPLES.iterdir() if p.is_dir() and [*p.glob("*.c"), *p.glob("*.cpp")])
        raise Denied(f"unknown plugin {name!r}; one of {have}")
    return d


def vcvars() -> str:
    hits = sorted(glob("C:/Program Files/Microsoft Visual Studio/*/*/VC/Auxiliary/Build/vcvars64.bat"))
    if not hits:
        raise Denied("vcvars64.bat not found under Program Files\\Microsoft Visual Studio.")
    return hits[-1]


def cl_build(folder: Path, arguments: str) -> tuple[bool, list[str]]:
    """Run cl.exe (x64) in folder with a fixed command line. No project or script from the plugin folder runs."""
    with tempfile.TemporaryDirectory() as tmp:
        bat = Path(tmp) / "cl.bat"
        bat.write_text(f'@echo off\ncall "{vcvars()}" >nul\ncd /d "{folder}"\ncl /nologo {arguments}\n', encoding="mbcs")
        rc, out = run(["cmd", "/c", str(bat)], timeout=int(P.get("build_timeout_s")))
    return rc == 0, [l.strip() for l in out.splitlines() if re.search(r"\b(error|warning)\b", l, re.I)][:30]


def compile_plugin(name: str) -> tuple[Path, list[str]]:
    d = plugin_dir(name)
    sources = " ".join(f'"{p.name}"' for p in [*sorted(d.glob("*.c")), *sorted(d.glob("*.cpp"))])
    ok, messages = cl_build(d, f'/O2 /W3 /EHsc /LD /I"..\\..\\include" /I"..\\common" {sources} /Fe:{name}.dll /link /DEBUG user32.lib gdi32.lib')
    if not ok:
        raise Denied("compile failed: " + " | ".join(messages))
    return d / f"{name}.dll", messages


@tool("plugin_build", "build", "Compile plugin_api/examples/<name> into <name>.dll (x64, fixed compiler flags).")
def plugin_build(name: str) -> str:
    dll, messages = compile_plugin(name)
    return {"dll": str(dll), "messages": messages, "verified": "build-verified only; NOT tested in game"}


@tool("plugin_preview", "build", "Run an example plugin in the offline harness (no game; a 3D test room unless image is given) and save the last frame. turn (degrees) also saves a frame after turning the camera, to check world anchoring. settings are ini values such as {'Section.Key': 3}; with_plugins loads more example plugins; ui is a list of menu changes 'plugin.key=value@frame'; menu opens the plugin menu at that frame; clicks are 'x,y@frame'; notify is 'name@frame'; image is an optional BMP. Also checks that a D3D9 reset works.")
def plugin_preview(name: str, settings: dict | None = None, frames: int = 90, notify: str = "", image: str = "", turn: int = 0, with_plugins: list | None = None,
                   ui: list | None = None, menu: int = -1, clicks: list | None = None) -> str:
    dll, _ = compile_plugin(name)
    exe = HARNESS / "harness.exe"
    if not exe.exists() or exe.stat().st_mtime < (HARNESS / "harness.cpp").stat().st_mtime:
        ok, messages = cl_build(HARNESS, '/EHsc /O2 /W3 /I"..\\..\\plugin_api\\include" harness.cpp /Fe:harness.exe user32.lib')
        if not ok:
            raise Denied("harness compile failed: " + " | ".join(messages))
    out_dir = Path(tempfile.gettempdir()) / "ncp_plugin_previews"
    out_dir.mkdir(exist_ok=True)
    tag = "_".join(f"{v}" for v in (settings or {}).values())
    bmp = out_dir / f"{name}{('_' + re.sub(r'[^0-9A-Za-z_]', '', tag)) if tag else ''}.bmp"
    cmd = [str(exe), str(dll), str(bmp), "--frames", str(max(1, min(frames, 600)))]
    for key, value in (settings or {}).items():
        cmd += ["--set", f"{key}={int(value)}"]
    if notify:
        cmd += ["--notify", notify]
    if image:
        cmd += ["--image", image]
    if turn:
        cmd += ["--turn", str(int(turn))]
    for other in with_plugins or []:
        cmd += ["--with", str(compile_plugin(other)[0])]
    for change in ui or []:
        cmd += ["--ui", str(change)]
    if menu >= 0:
        cmd += ["--menu", str(int(menu))]
    for click in clicks or []:
        cmd += ["--click", str(click)]
    rc, out = run(cmd, timeout=120)
    def as_png(source: Path) -> str | None:
        if not source.exists():
            return None
        try:
            from PIL import Image
            png = source.with_name(source.name[:-4].replace(".bmp", "_") + ".png")
            with Image.open(source) as picture:
                picture.convert("RGB").save(png)
            return str(png)
        except Exception:
            return str(source)
    return {"passed": rc == 0, "image": as_png(bmp),
            "turned": as_png(Path(str(bmp) + ".turned.bmp")) if turn else None, "output": out.splitlines()[-20:]}


@tool("plugin_deploy", "build", "Copy a built example plugin into the game's plugins folder (remove=true takes it out). It only loads with [Plugins] Enabled=1, which is UNSECURED MODE.")
def plugin_deploy(name: str, remove: bool = False) -> str:
    d = plugin_dir(name)
    running = game_running()
    if running:
        raise Denied(f"{', '.join(running)} is running; ask the user to close the game.")
    target = GAME / "plugins" / f"{name}.dll"
    if remove:
        existed = target.exists()
        target.unlink(missing_ok=True)
        return {"removed": existed, "path": str(target)}
    if not (d / f"{name}.dll").exists():
        raise Denied("build it first with plugin_build.")
    shutil.copy2(d / f"{name}.dll", target)
    enabled = parse_ini().get(("Plugins", "Enabled"), {}).get("value")
    return {"deployed": str(target), "note": "Not loaded until [Plugins] Enabled=1 (UNSECURED MODE).", "plugins_enabled": enabled}


# --------------------------------------------------------------------------------------------- git (hygiene-enforcing)
def forbidden(path: str) -> str | None:
    p = path.replace("\\", "/").lower()
    if p.startswith(R.ALLOWED_STAGE_PREFIXES):
        return None
    if p.endswith(R.FORBIDDEN_STAGE_SUFFIXES):
        return "forbidden file type"
    if any(f in p for f in R.FORBIDDEN_STAGE_FRAGMENTS):
        return "forbidden path fragment"
    if p.endswith((".png", ".jpg", ".jpeg", ".gif")) and not p.startswith(("assets/", "wiki/", "docs/", "nexus/", "plugin_api/", "proxy_d3d9/", "re_notes/", "configurator/")):
        return "loose image outside asset/doc folders"
    return None


@tool("git_status", "read", "Short status, with untracked files flagged when they must never be staged.")
def git_status() -> str:
    _, out = git("status", "--porcelain=v1", "-uall")
    rows = []
    for l in out.splitlines():
        f = l[3:].strip('"')
        why = forbidden(f) if l.startswith("??") else None
        rows.append(f"{l[:2]} {f}" + (f"   <-- DO NOT STAGE ({why})" if why else ""))
    return "\n".join(rows[:300]) or "clean"


@tool("git_diff", "read", "Diff stat (and optionally the diff of one path) for staged or unstaged changes.")
def git_diff(path: str = "", staged: bool = False) -> str:
    a = ["diff"] + (["--cached"] if staged else [])
    return git(*a, "--stat")[1] if not path else git(*a, "--", path)[1]


@tool("git_stage", "git", "Stage NAMED paths only. Refuses '.', '-A', wildcards, paths outside the repo, and game binaries/archives/decompiled scripts.")
def git_stage(paths: list[str]) -> str:
    if not paths:
        raise Denied("name at least one path.")
    for p in paths:
        if p.strip() in (".", "..", "-A", "--all", "*", "") or re.search(r"[*?\[]", p) or p.startswith("-"):
            raise Denied(f"{p!r}: stage explicit named paths only (rule stage-named-paths).")
        safe_repo_path(p.rstrip("/"))
    rc, dry = git("add", "--dry-run", "--", *paths)
    if rc:
        return f"git refused: {dry}"
    bad = []
    for l in dry.splitlines():
        m = re.match(r"(add|remove) '(.+)'", l)
        if m and (why := forbidden(m.group(2))):
            bad.append(f"{m.group(2)} ({why})")
    if bad:
        raise Denied("these would be staged but must not be: " + "; ".join(bad[:10]))
    _, out = git("add", "--", *paths)
    return out or f"staged {len(dry.splitlines())} file(s)"


@tool("git_unstage", "git", "Unstage named paths (git restore --staged). Never touches the working tree.")
def git_unstage(paths: list[str]) -> str:
    return git("restore", "--staged", "--", *paths)[1] or "unstaged"


COMMIT_RX = re.compile(r"^(feat|fix|docs|chore|refactor|test): \S.{2,}")


@tool("git_commit", "git", "Commit what is staged. Validates `type: description`, rejects session URLs, re-checks staged files, appends the Co-Authored-By trailer. Needs a token by default.")
def git_commit(message: str, confirm_token: str = "") -> str:
    subject = message.strip().splitlines()[0] if message.strip() else ""
    if not COMMIT_RX.match(subject):
        raise Denied("subject must look like `fix: description` (types: feat fix docs chore refactor test).")
    if re.search(r"claude-session|claude\.ai/code|session_[0-9a-z]{16,}", message, re.I):
        raise Denied("no Claude-Session line or session URL in commit messages (rule no-session-urls).")
    _, names = git("diff", "--cached", "--name-only")
    staged = names.splitlines()
    if not staged:
        raise Denied("nothing staged.")
    bad = [f"{f} ({w})" for f in staged if (w := forbidden(f))]
    if bad:
        raise Denied("staged files that must not be committed: " + "; ".join(bad[:10]))
    warn = ""
    if any(f.startswith(("proxy_d3d9/src/", "loader/src/", "security/")) for f in staged) and "PATCHNOTES.md" not in staged:
        if P.get("strict_patchnotes"):
            raise Denied("source changed but PATCHNOTES.md is not staged (strict_patchnotes).")
        warn = " WARNING: source staged without PATCHNOTES.md (rule patchnotes-same-pass)."
    g = gate("git_commit", {"m": message, "files": staged}, confirm_token, f"Commit {len(staged)} file(s): {subject}")
    if g:
        return g
    trailer = f"Co-Authored-By: {P.get('coauthor')}"
    full = message.rstrip() + ("" if trailer in message else f"\n\n{trailer}") + "\n"
    _, out = git("commit", "-F", "-", stdin=full)
    return out.strip()[:600] + warn


@tool("git_push", "push", "git pull --rebase then push origin main. Only from branch main, no force. Needs a token by default.")
def git_push(confirm_token: str = "") -> str:
    _, br = git("rev-parse", "--abbrev-ref", "HEAD")
    if br.strip() != "main":
        raise Denied(f"on branch {br.strip()!r}; this project commits and pushes straight to main (rule no-feature-branches).")
    _, st = git("status", "--porcelain", "--untracked-files=no")
    if st.strip():
        raise Denied("tracked changes are uncommitted; commit or stash them first (pull --rebase needs a clean tree).")
    _, ahead = git("log", "origin/main..HEAD", "--oneline")
    g = gate("git_push", {"ahead": ahead}, confirm_token, f"Push {len(ahead.splitlines())} commit(s) to origin/main (after pull --rebase):\n{ahead[:600]}")
    if g:
        return g
    rc, o1 = git("pull", "--rebase", timeout=180)
    if rc:
        return f"pull --rebase failed, nothing pushed:\n{o1[:800]}"
    _, o2 = git("push", "origin", "main", timeout=180)
    return (o1 + o2)[-900:]


# --------------------------------------------------------------------------------------------- preflight
@tool("preflight", "read", "Before you commit or hand over: staged-file hygiene, PATCHNOTES lint, docs hygiene, release-flag leftovers, UNSECURED MODE and diagnostics left on.")
def preflight() -> str:
    problems = []
    _, names = git("diff", "--cached", "--name-only")
    for f in names.splitlines():
        if (w := forbidden(f)):
            problems.append(f"staged: {f} ({w})")
    problems += [f"PATCHNOTES: {p}" for p in _patchnotes_problems()]
    problems += [f"docs hygiene: {p}" for p in _hygiene_findings()]
    problems += json.loads(ncp_status())["warnings"]
    return {"ok": not problems, "problems": problems or ["none"]}


if __name__ == "__main__":
    mcp.run()
