#!/usr/bin/env python3
"""Mirror the known-issues trackers and the release notes' fixes into GitHub Issues. The markdown files are the
source of truth; the issues are regenerated from them.

Sources:
  re_notes/known_issues.md       x86 tracker   -> label "x86 (legacy)" + "known-issue"
  re_notes/known_issues_x64.md   x64 tracker   -> label "x64"          + "known-issue"
  legacy-x86-docs/PATCHNOTES.md  x86 releases  -> label "x86 (legacy)" + "release-note fix" + "fixed in <version>"
  PATCHNOTES.md                  x64 releases  -> label "x64"          + "release-note fix" + "fixed in <version>"

Tracker entries: each Index line ("- [#N](#anchor) -- title -- **Status**") becomes "[x64 #N] title", with the
status, how it was resolved, the opening of the entry and a link to the full entry.
  resolved / fixed / superseded / moved ...  -> closed as completed
  not planned -> closed as "not planned"
  open / investigating / partially resolved / deferred / roadmap
      x64 -> open
      x86 -> closed as "not planned" (the x86 line gets no updates); the status label keeps where it stood
An issue that a person closes or reopens stays that way: the sync never undoes it, it only warns that the file is behind.
Release-note fixes: every item under a release's "### Fixed" heading becomes "[v0.3.4-x86 fix] title", closed as
completed. Fixes in the Unreleased section stay open ("fixed: unreleased") and close once that section becomes a
release (they're keyed by line + title, so the rename updates them in place).

Issues are created oldest to newest (tracker entries dated by the commit that added their heading, fixes by their
release date), so GitHub's numbering follows the project's history.

A hidden marker (<!-- ncp-mirror:<key> -->) ties each issue to its source, so later runs update it in place.
Community-filed issues are never touched: see main().

--annotate writes "(Git issue #N)" links back into the source files: on each tracker Index line, on a line under
each tracker heading (headings themselves are left alone, their text is the anchor everything links to), and after
each release-note fix's bold title. Those annotations are stripped before parsing, so they never change an issue.

Usage:
  python tools/sync_known_issues.py --dry-run [--preview-dir DIR]   # print the plan, change nothing
  python tools/sync_known_issues.py --annotate                      # apply (needs GITHUB_TOKEN with issues:write)
"""

import argparse
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request

REPO = os.environ.get("GITHUB_REPOSITORY", "k8se10/MW32011NCP")
BRANCH = "main"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TRACKERS = [
    # (line, file, line label, frozen)
    ("x86", "re_notes/known_issues.md", "x86 (legacy)", True),
    ("x64", "re_notes/known_issues_x64.md", "x64", False),
]
RELEASE_NOTES = [
    ("x86", "legacy-x86-docs/PATCHNOTES.md", "x86 (legacy)", True),
    ("x64", "PATCHNOTES.md", "x64", False),
]
LINE_START = {"x86": "2026-07-13", "x64": "2026-09-03"}  # project start; the x64 recompile

LABELS = {
    "known-issue": ("5319e7", "Mirrored from a re_notes/known_issues*.md tracker (regenerated automatically)"),
    "release-note fix": ("5319e7", "A fix from the release notes (PATCHNOTES.md), mirrored automatically"),
    "fixed: unreleased": ("c2e0c6", "Fixed on main, ships in the next release"),
    "x64": ("1d76db", "Current x64 line"),
    "x86 (legacy)": ("bfbfbf", "Frozen x86 line (no updates since the 2026-09-03 x64 recompile)"),
    "status: resolved": ("0e8a16", "Fixed or otherwise closed out"),
    "status: partially resolved": ("c2e0c6", "Some of it fixed, the rest still open"),
    "status: investigating": ("fbca04", "Being worked on"),
    "status: open": ("d93f0b", "Known, not being worked on yet"),
    "status: deferred": ("cfd3d7", "Parked on purpose"),
    "status: not planned": ("cfd3d7", "Will not be done in NCP"),
    "status: roadmap": ("a2eeef", "Roadmap idea, not a bug"),
}

EXCERPT_CHARS = 6000
MARKER_RE = re.compile(r"<!-- ncp-mirror:(\S+) -->")

# "(Git issue #N)" written back into the sources, as a link ("#N" doesn't autolink inside .md files).
_ANNOT = r"\((?:\[Git issue #\d+\]\([^)\s]*\)|Git issue #\d+)\)"
ANNOT_INLINE_RE = re.compile(r"[ \t]?" + _ANNOT)
ANNOT_LINE_RE = re.compile(r"(?m)^" + _ANNOT + r"[ \t]*\n?")


def annotation(number):
    return f"([Git issue #{number}](https://github.com/{REPO}/issues/{number}))"


def strip_annotations(text):
    return ANNOT_INLINE_RE.sub("", ANNOT_LINE_RE.sub("", text))


def read_lf(path):
    with open(os.path.join(ROOT, path), encoding="utf-8", newline="") as f:
        return f.read().replace("\r\n", "\n")


# ---------------------------------------------------------------------------------------------------------------
# Trackers

INDEX_RE = re.compile(r"^- \[#(\d+)\]\(#([^)]+)\)\s+—\s+(.*)$")
STATUS_TAIL_RE = re.compile(r"\s+—\s+\*\*([^*]+)\*\*(.*)$")
SECTION_RE = re.compile(r"^## (\d+)\.\s+(.*)$", re.M)
DATE_RE = re.compile(r"\b(20\d\d-\d\d-\d\d)\b")


def classify_words(s):
    s = s.lower()
    if "partial" in s:
        return "partially resolved"
    if "not planned" in s:
        return "not planned"
    if "roadmap" in s:
        return "roadmap"
    if "defer" in s or "parked" in s or "paused" in s:
        return "deferred"
    if "investigat" in s:
        return "investigating"
    if re.search(r"\bopen\b|not yet|wip|preview|reverted", s):
        return "open"
    for word in ("resolved", "fixed", "confirmed", "implemented", "superseded", "moved", "verified",
                 "solved", "documented", "working", "removed", "closed", "not a bug", "snapshot"):
        if word in s:
            return "resolved"
    return None


def classify(status):
    """Category from the status's leading phrase ("Investigating; main driver ... FIXED" is investigating), falling
    back to the whole status text, then to open."""
    lead = re.split(r"[;,(]|\s[—–-]{1,2}\s|\.\s", status, maxsplit=1)[0]
    return classify_words(lead) or classify_words(status) or "open"


def parse_tracker(path):
    text = read_lf(path)
    entries = {}
    for line in text.splitlines():
        m = INDEX_RE.match(line)
        if not m:
            continue
        num, anchor, rest = int(m.group(1)), m.group(2), strip_annotations(m.group(3)).rstrip()
        tail = None
        for t in STATUS_TAIL_RE.finditer(rest):
            tail = t
        if tail:
            title = rest[: tail.start()]
            status = (tail.group(1) + tail.group(2)).strip()
        else:
            title, status = rest, "Open"
        entries[num] = {"num": num, "anchor": anchor, "title": title.replace("**", "").strip(), "status": status,
                        "category": classify(status), "body": "", "heading": ""}
    # Section bodies: from "## N. ..." to the next level-2 heading.
    heads = [(m.start(), m.end(), int(m.group(1)), m.group(2)) for m in SECTION_RE.finditer(text)]
    level2 = [m.start() for m in re.finditer(r"^## ", text, re.M)]
    for start, end, num, heading in heads:
        nxt = next((p for p in level2 if p > start), len(text))
        if num in entries:
            entries[num]["body"] = strip_annotations(text[end:nxt]).strip()
            entries[num]["heading"] = heading
    return entries


def git_heading_dates(path):
    """{entry number: date of the commit that first added its "## N." heading}. Empty without full history."""
    try:
        shallow = subprocess.run(["git", "-C", ROOT, "rev-parse", "--is-shallow-repository"],
                                 capture_output=True, text=True).stdout.strip()
        if shallow != "false":
            return {}
        log = subprocess.run(["git", "-C", ROOT, "log", "--reverse", "--date=short", "--format=@@%ad", "-p",
                              "--no-renames", "--", path], capture_output=True, text=True, encoding="utf-8",
                             errors="replace", check=True).stdout
    except Exception:
        return {}
    dates, cur = {}, ""
    for line in log.splitlines():
        if line.startswith("@@") and line[2:3].isdigit():
            cur = line[2:]
            continue
        m = re.match(r"\+## (\d+)\. ", line)
        if m and int(m.group(1)) not in dates:
            dates[int(m.group(1))] = cur
    return dates


def tracker_entry_date(arch, e):
    """Fallback when git history isn't available: the date in the heading, else the earliest date near the top of
    the entry (later dates there are usually update notes), never before the line existed."""
    floor = LINE_START[arch]
    head = [d for d in DATE_RE.findall(e.get("heading", "")) if d >= floor]
    if head:
        return head[0]
    top = sorted(d for d in DATE_RE.findall(e["body"][:1500]) if d >= floor)
    return top[0] if top else ""


# ---------------------------------------------------------------------------------------------------------------
# Rendering

EMAIL_RE = re.compile(r"[\w.+-]+@[\w-]+(?:\.[\w-]+)+")
CODE_SPLIT_RE = re.compile(r"(```.*?```|`[^`\n]*`)", re.S)
LINK_RE = re.compile(r"\]\((?!https?:|mailto:)([^)\s]+)\)")


def file_url(path):
    return f"https://github.com/{REPO}/blob/{BRANCH}/{path}"


def neutralise(text, path):
    """Stop the mirrored text from creating GitHub cross-links or mentions it never meant to.

    "#27" in a tracker means that tracker's issue 27 (or sometimes the other tracker's), never GitHub issue 27, so
    it's written as an HTML entity that renders as "#27" without linking -- which also means a mirrored issue never
    links to, or notifies the author of, a community issue. "@name" likewise never pings anyone. Relative links are
    pointed at the file on GitHub. Code spans are left untouched (GitHub doesn't link inside them).
    """
    text = EMAIL_RE.sub("(email removed)", text)
    base_dir = os.path.dirname(path)

    def fix_link(m):
        target = m.group(1)
        if target.startswith("#"):
            return f"]({file_url(path)}{target})"
        return f"](https://github.com/{REPO}/blob/{BRANCH}/{os.path.normpath(os.path.join(base_dir, target)).replace(os.sep, '/')})"

    out = []
    for i, part in enumerate(CODE_SPLIT_RE.split(text)):
        if i % 2 == 1:
            out.append(part)
            continue
        part = LINK_RE.sub(fix_link, part)
        part = re.sub(r"#(\d)", r"&#35;\1", part)
        part = re.sub(r"(?<![\w/])@(?=\w)", "&#64;", part)
        out.append(part)
    return "".join(out)


def excerpt(body):
    if len(body) <= EXCERPT_CHARS:
        return body, False
    cut = body.rfind("\n\n", 0, EXCERPT_CHARS)
    if cut < EXCERPT_CHARS // 2:
        cut = body.rfind("\n", 0, EXCERPT_CHARS)
    out = body[:cut].rstrip()
    if out.count("```") % 2:
        out += "\n```"
    return out, True


RESOLUTION_HEAD_RE = re.compile(r"^(?:#{3,5}[ \t]+[^\n]*|\*\*[^*\n]{0,80}\*\*[^\n]*)$", re.M)
RESOLUTION_WORDS_RE = re.compile(r"\b(fix|fixed|resolution|resolved|solved|solution|root cause)\b", re.I)
NEXT_BOLD_OR_HEAD_RE = re.compile(r"^(?:#{2,5}[ \t]|\*\*[^*\n]{0,80}\*\*)", re.M)


def find_resolution(body):
    """The entry's own fix/resolution/root-cause section, if it has one: (start offset, text)."""
    for m in RESOLUTION_HEAD_RE.finditer(body):
        head = m.group(0)
        lead = head[: head.find("**", 2) + 2] if head.startswith("**") else head
        if not RESOLUTION_WORDS_RE.search(lead):
            continue
        if head.startswith("#"):
            level = len(head) - len(head.lstrip("#"))
            nxt = re.compile(r"^#{2,%d}[ \t]" % level, re.M).search(body, m.end())
        else:
            nxt = NEXT_BOLD_OR_HEAD_RE.search(body, m.end())
        end = nxt.start() if nxt else len(body)
        text = body[m.start():end].strip()
        if len(text) > 3500:
            cut = text.rfind("\n\n", 0, 3500)
            text = text[: cut if cut > 1000 else 3500].rstrip() + "\n\n*(continued in the full entry)*"
        if text.count("```") % 2:
            text += "\n```"
        return m.start(), text
    return None, None


def render_tracker(arch, path, frozen, e):
    link = f"{file_url(path)}#{e['anchor']}"
    ex, truncated = excerpt(e["body"])
    lines = [
        f"<!-- ncp-mirror:known-issue:{arch}-{e['num']} -->",
        f"> Mirrored from [`{path}` entry #{e['num']}]({link}). That file is the source of truth: this issue is "
        f"regenerated from it, so edits to this text are overwritten. Comments are welcome.",
    ]
    if frozen:
        lines.append(">")
        lines.append("> **Historical (x86 legacy line).** The x86 build has had no updates since the game's "
                     "2026-09-03 x64 recompile; this is kept as a record of what was found and how it was handled. "
                     "Current issues are tracked under the `x64` label.")
    lines += ["", f"**Tracker:** {'x86 (legacy)' if frozen else 'x64'} · **Status:** {neutralise(e['status'], path)}"]
    if e["category"] in ("resolved", "partially resolved"):
        start, res = find_resolution(e["body"])
        if res and start >= len(ex):  # only when the excerpt below doesn't already contain it
            lines += ["", "### How it was resolved", "", neutralise(res, path)]
    lines += ["", "---", "", neutralise(ex, path), ""]
    if truncated:
        lines += ["---", "", f"*Excerpt only. The full entry, with the complete investigation history, root cause "
                             f"and fix, is in [`{path}` #{e['num']}]({link}).*"]
    return "\n".join(lines).strip() + "\n"


def clip_title(title):
    return title if len(title) <= 240 else title[:237].rstrip() + "..."


def desired_tracker(arch, path, label, frozen, e, date):
    cat = e["category"]
    labels = {"known-issue", label, f"status: {cat}"}
    if cat == "resolved":
        state, reason = "closed", "completed"
    elif frozen or cat == "not planned":
        state, reason = "closed", "not_planned"
    else:
        state, reason = "open", None
    return {"key": f"known-issue:{arch}-{e['num']}", "kind": "known-issue", "arch": arch, "date": date,
            "title": clip_title(f"[{arch} #{e['num']}] {e['title']}"), "body": render_tracker(arch, path, frozen, e),
            "labels": labels, "state": state, "reason": reason, "src": (path, "index", e["num"])}


# ---------------------------------------------------------------------------------------------------------------
# Release notes: every item under a release's "### Fixed" heading becomes its own issue, so fixes that never got a
# tracker number are part of the history too.

FIXED_SECTION_RE = re.compile(r"(?ms)^### Fixed[^\n]*\n(.*?)(?=^### |^## |\Z)")
ITEM_START_RE = re.compile(r"(?m)^(?:\d+\.|-) ")


def github_slug(heading):
    return re.sub(r"[^\w\- ]", "", heading.strip().lower()).replace(" ", "-")


def parse_release_notes(arch, path):
    """Release-note fixes, oldest release first: dicts with version (None = unreleased), date, heading, title, text
    and pos (offset of the item in the LF-normalised file, for --annotate)."""
    text = read_lf(path)
    starts = [m.start() for m in re.finditer(r"(?m)^## ", text)] + [len(text)]
    out = []
    for a, b in reversed(list(zip(starts, starts[1:]))):
        rel = text[a:b]
        heading = rel[3:].split("\n", 1)[0].strip()
        if heading.lower().startswith("unreleased"):
            if arch == "x86":
                continue  # the legacy file's "Unreleased" notice is x64 port work, covered by the x64 notes
            version = None
        else:
            m = re.match(r"(v\d+(?:\.\d+)*(?:\.h\d+)?(?:-prealpha)?(?:-x64|-x86)?)", heading)
            if not m:
                continue
            version = m.group(1)
            if not version.endswith(("-x64", "-x86")):
                version += f"-{arch}"
        date = re.search(r"\((\d{4}-\d{2}-\d{2})", heading)
        for sec in FIXED_SECTION_RE.finditer(rel):
            body = re.split(r"(?m)^---\s*$", sec.group(1))[0]
            item_starts = [m.start() for m in ITEM_START_RE.finditer(body)] + [len(body)]
            for s, e in zip(item_starts, item_starts[1:]):
                item = strip_annotations(body[s:e]).strip()
                item = re.sub(r"^(?:\d+\.|-)\s+", "", item)
                bold = re.match(r"\*\*(.+?)\*\*", item, re.S)
                title = bold.group(1) if bold else re.split(r"(?<=[.!?])\s", item, 1)[0]
                title = re.sub(r"\s+", " ", title.replace("**", "").replace("`", "")).strip().rstrip(".")
                out.append({"version": version, "date": date.group(1) if date else None, "heading": heading,
                            "title": title, "text": item, "pos": a + sec.start(1) + s})
    return out


def desired_release_fixes(arch, path, label, frozen):
    out, seen = [], {}
    for f in parse_release_notes(arch, path):
        version, date, title = f["version"], f["date"], f["title"]
        slug = re.sub(r"[^a-z0-9]+", "-", title.lower()).strip("-")[:80] or "fix"
        seen[slug] = seen.get(slug, 0) + 1
        if seen[slug] > 1:
            slug = f"{slug}-{seen[slug]}"
        link = f"{file_url(path)}#{github_slug(f['heading'])}"
        lines = [f"<!-- ncp-mirror:release-fix:{arch}:{slug} -->"]
        if version:
            lines.append(f"> Mirrored from the [`{version}` release notes]({link}) (`{path}`), the source of truth: "
                         f"this issue is regenerated from them, so edits to this text are overwritten. Comments are welcome.")
        else:
            lines.append(f"> Mirrored from the [unreleased section]({link}) of `{path}`, the source of truth. Fixed on "
                         f"`main`, ships in the next release; this issue closes when that release is published.")
        if frozen:
            lines += [">", "> **Historical (x86 legacy line).** The x86 build has had no updates since the game's "
                           "2026-09-03 x64 recompile. Current work is tracked under the `x64` label."]
        when = f"{version} ({date})" if version and date else (version or "not released yet")
        lines += ["", f"**Fixed in:** {when}", "", "---", "", neutralise(f["text"], path)[:60000], ""]
        if version:
            labels = {"release-note fix", label, f"fixed in {version}"}
            state, reason, prefix = "closed", "completed", version
        else:
            labels = {"release-note fix", label, "fixed: unreleased"}
            state, reason, prefix = "open", None, f"{arch} unreleased"
        out.append({"key": f"release-fix:{arch}:{slug}", "kind": "release-note fix", "arch": arch,
                    "date": date or ("9999-12-31" if not version else LINE_START[arch]),
                    "title": clip_title(f"[{prefix} fix] {title}"), "body": "\n".join(lines).strip() + "\n",
                    "labels": labels, "state": state, "reason": reason, "src": (path, "item", f["pos"])})
    return out


def build_plan():
    """Everything to mirror, oldest to newest, so GitHub's numbering follows the project's history.

    Tracker entries are dated by the commit that first added their heading (falling back to dates in the text when
    history isn't available); release-note fixes by their release date. On the same day an entry comes before a fix.
    Unreleased fixes go last.
    """
    items = []
    for (arch, tpath, label, frozen), (_, rpath, _, _) in zip(TRACKERS, RELEASE_NOTES):
        git_dates = git_heading_dates(tpath)
        last = LINE_START[arch]
        for num, e in sorted(parse_tracker(tpath).items()):
            if not e["body"]:
                print(f"warning: {arch} #{num} is in the index but has no section; skipped", file=sys.stderr)
                continue
            last = git_dates.get(num) or tracker_entry_date(arch, e) or last
            items.append(desired_tracker(arch, tpath, label, frozen, e, last))
        items += desired_release_fixes(arch, rpath, label, frozen)
    order = {id(d): i for i, d in enumerate(items)}
    items.sort(key=lambda d: (d["date"], d["kind"] != "known-issue", order[id(d)]))
    return items


# ---------------------------------------------------------------------------------------------------------------
# Writing "(Git issue #N)" back into the sources

def annotate_sources(plan, numbers):
    """numbers: {plan key: GitHub issue number}. Returns the files changed."""
    by_path = {}
    for d in plan:
        if d["key"] in numbers:
            path, kind, where = d["src"]
            by_path.setdefault(path, []).append((kind, where, numbers[d["key"]]))
    changed = []
    for path, marks in by_path.items():
        full = os.path.join(ROOT, path)
        with open(full, encoding="utf-8", newline="") as f:
            original = f.read()
        crlf = "\r\n" in original
        text = original.replace("\r\n", "\n")

        # Release-note items, last first so earlier offsets stay valid: right after the bold title (or the list
        # marker when there's no bold title).
        for _, pos, number in sorted((m for m in marks if m[0] == "item"), key=lambda m: -m[1]):
            m = re.match(r"((?:\d+\.|-)\s+)(\*\*.+?\*\*)?", text[pos:], re.S)
            at = pos + m.end()
            old = re.match(ANNOT_INLINE_RE.pattern, text[at:])
            if old:
                text = text[:at] + text[at + old.end():]
            ins = f" {annotation(number)}" if m.group(2) else f"{annotation(number)} "
            text = text[:at] + ins + text[at:]

        # Tracker entries: the Index line, and a line under the heading.
        index_marks = {where: number for kind, where, number in marks if kind == "index"}
        if index_marks:
            lines = text.split("\n")
            out, i = [], 0
            while i < len(lines):
                line = lines[i]
                im = INDEX_RE.match(line)
                hm = re.match(r"^## (\d+)\.\s", line)
                if im and int(im.group(1)) in index_marks:
                    out.append(ANNOT_INLINE_RE.sub("", line).rstrip() + " " + annotation(index_marks[int(im.group(1))]))
                    i += 1
                    continue
                if hm and int(hm.group(1)) in index_marks:
                    out.append(line)
                    j = i + 1
                    while j < len(lines) and not lines[j].strip():
                        j += 1
                    if j < len(lines) and ANNOT_LINE_RE.fullmatch(lines[j] + "\n"):
                        i = j + 1  # drop the old annotation line; re-added below
                        while i < len(lines) and not lines[i].strip():
                            i += 1
                    else:
                        i += 1
                        while i < len(lines) and not lines[i].strip():
                            i += 1
                    out += ["", annotation(index_marks[int(hm.group(1))]), ""]
                    continue
                out.append(line)
                i += 1
            text = "\n".join(out)

        if crlf:
            text = text.replace("\n", "\r\n")
        if text != original:
            with open(full, "w", encoding="utf-8", newline="") as f:
                f.write(text)
            changed.append(path)
    return changed


# ---------------------------------------------------------------------------------------------------------------
# GitHub API

def token():
    t = os.environ.get("GITHUB_TOKEN") or os.environ.get("GH_TOKEN")
    if t:
        return t
    try:
        return subprocess.check_output(["gh", "auth", "token"], text=True).strip()
    except Exception:
        return None


class GitHub:
    def __init__(self, tok, dry_run):
        self.tok = tok
        self.dry_run = dry_run

    def call(self, method, url, data=None):
        if not url.startswith("http"):
            url = f"https://api.github.com/repos/{REPO}{url}"
        for attempt in range(6):
            req = urllib.request.Request(url, method=method,
                                         data=json.dumps(data).encode() if data is not None else None)
            req.add_header("Accept", "application/vnd.github+json")
            req.add_header("X-GitHub-Api-Version", "2022-11-28")
            if self.tok:
                req.add_header("Authorization", f"Bearer {self.tok}")
            try:
                with urllib.request.urlopen(req) as r:
                    body = r.read()
                    return json.loads(body) if body else None, r.headers
            except urllib.error.HTTPError as err:
                if err.code in (403, 429) and attempt < 5:
                    wait = int(err.headers.get("Retry-After") or 300 * (attempt + 1))
                    print(f"  rate limited ({err.code}), waiting {wait}s", flush=True)
                    time.sleep(wait)
                    continue
                raise SystemExit(f"GitHub API {method} {url} failed: {err.code} {err.read()[:500]!r}")
        raise SystemExit("GitHub API: gave up after repeated rate limits")

    def write(self, method, url, data):
        if self.dry_run:
            return None
        result, _ = self.call(method, url, data)
        # GitHub's secondary limit is about 500 content-creating requests an hour; 8 s keeps a full first sync
        # (~700 writes) under it, and incremental runs only make a handful of writes.
        time.sleep(8.0)
        return result

    def paged(self, url):
        out = []
        while url:
            page, headers = self.call("GET", url)
            out += page
            m = re.search(r'<([^>]+)>;\s*rel="next"', headers.get("Link") or "")
            url = m.group(1) if m else None
        return out


SYNC_BOT = "github-actions[bot]"


def by_hand(gh, number, event):
    """Was the last "closed" or "reopened" of this issue done by a person, not by this sync?"""
    last = None
    for e in gh.paged(f"/issues/{number}/events?per_page=100"):
        if e.get("event") in ("closed", "reopened"):
            last = e
    return bool(last) and last["event"] == event and (last.get("actor") or {}).get("login", "") != SYNC_BOT


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true", help="print the plan; change nothing on GitHub")
    ap.add_argument("--preview-dir", help="write each rendered issue body here")
    ap.add_argument("--annotate", action="store_true", help='write "(Git issue #N)" links back into the sources')
    args = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")

    gh = GitHub(token(), args.dry_run)
    plan = build_plan()

    # Community-filed issues are never touched. An issue counts as a mirror only if it has one of the mirror labels
    # (only collaborators can set labels), the hidden marker, and was opened by this sync itself (the Actions bot, or
    # the repo owner when run locally). Anything else -- including a community issue that quotes a marker -- is ignored.
    sync_authors = {SYNC_BOT, REPO.split("/")[0]}
    existing = {}
    for mirror_label in ("known-issue", "release-note fix"):
        q = urllib.request.quote(mirror_label)
        for issue in gh.paged(f"/issues?state=all&labels={q}&per_page=100&sort=created&direction=asc"):
            m = MARKER_RE.search(issue.get("body") or "")
            if not m or "pull_request" in issue:
                continue
            author = (issue.get("user") or {}).get("login", "")
            if author not in sync_authors:
                print(f"warning: GitHub #{issue['number']} carries a mirror marker but was opened by {author}; "
                      f"not a mirror, left alone", file=sys.stderr)
                continue
            key = m.group(1)
            if key in existing and existing[key]["number"] != issue["number"]:
                print(f"warning: GitHub #{issue['number']} and #{existing[key]['number']} both mirror {key}; "
                      f"updating #{existing[key]['number']} only", file=sys.stderr)
                continue
            existing[key] = issue

    if args.preview_dir:
        os.makedirs(args.preview_dir, exist_ok=True)

    wanted = dict(LABELS)
    for d in plan:
        for name in d["labels"]:
            if name.startswith("fixed in "):
                wanted[name] = ("0e8a16", f"Fixed in {name[len('fixed in '):]}")
    have_labels = {l["name"] for l in gh.paged("/labels?per_page=100")}
    for name, (color, desc) in wanted.items():
        if name not in have_labels:
            print(f"create label: {name}")
            gh.write("POST", "/labels", {"name": name, "color": color, "description": desc})

    counts, numbers = {}, {}
    planned_keys = {d["key"] for d in plan}
    for d in plan:
        ck = (d["kind"], d["arch"], d["state"], d["reason"])
        counts[ck] = counts.get(ck, 0) + 1
        if args.preview_dir:
            fname = re.sub(r"[^\w.-]+", "_", d["key"])[:120] + ".md"
            with open(os.path.join(args.preview_dir, fname), "w", encoding="utf-8") as f:
                f.write(f"# {d['title']}\n\ndate: {d['date']}\nlabels: {sorted(d['labels'])}\n"
                        f"state: {d['state']} {d['reason'] or ''}\n\n")
                f.write(d["body"])
        cur = existing.get(d["key"])
        if cur is None:
            print(f"create: {d['date']} {d['title'][:100]}  [{d['state']}]", flush=True)
            made = gh.write("POST", "/issues", {"title": d["title"], "body": d["body"], "labels": sorted(d["labels"])})
            if made:
                numbers[d["key"]] = made["number"]
                if d["state"] == "closed":
                    gh.write("PATCH", f"/issues/{made['number']}", {"state": "closed", "state_reason": d["reason"]})
            continue
        numbers[d["key"]] = cur["number"]
        patch = {}
        if cur["title"] != d["title"]:
            patch["title"] = d["title"]
        if (cur.get("body") or "").replace("\r\n", "\n") != d["body"]:
            patch["body"] = d["body"]
        # What a person closed stays closed, and what a person reopened stays open, whatever the tracker says: it is the
        # tracker that is behind then, and the run says so.
        state_differs = cur["state"] != d["state"] or (d["state"] == "closed" and cur.get("state_reason") != d["reason"])
        if state_differs and by_hand(gh, cur["number"], "closed" if cur["state"] == "closed" else "reopened"):
            state_differs = False
            if cur["state"] == "closed":
                status = "status: not planned" if cur.get("state_reason") == "not_planned" else "status: resolved"
                d["labels"] = {n for n in d["labels"] if not n.startswith("status: ")} | {status}
            print(f"::warning::GitHub #{cur['number']} was {cur['state']} by hand and stays so, but {d['src'][0]} "
                  f"says otherwise ({d['title'][:70]}). Please bring the file up to date.", flush=True)
        if {l["name"] for l in cur["labels"]} != d["labels"]:
            patch["labels"] = sorted(d["labels"])
        if state_differs:
            patch["state"] = d["state"]
            if d["reason"]:
                patch["state_reason"] = d["reason"]
        if patch:
            print(f"update #{cur['number']} ({', '.join(patch)}): {d['title'][:90]}", flush=True)
            gh.write("PATCH", f"/issues/{cur['number']}", patch)

    for key, issue in sorted(existing.items()):
        if key not in planned_keys:
            print(f"warning: GitHub #{issue['number']} mirrors {key}, which is no longer in the source; left as is",
                  file=sys.stderr)

    if args.annotate:
        changed = annotate_sources(plan, numbers)
        print(f"annotated: {', '.join(changed) if changed else 'nothing to change'}")

    print("\nSummary (kind, line, state, reason):")
    for (kind, arch, state, reason), n in sorted(counts.items(), key=str):
        print(f"  {kind:17} {arch}  {state}{'/' + reason if reason else '':14} {n}")
    print(f"{len(plan)} issues planned, {len(existing)} already mirrored."
          + (" Dry run: nothing changed on GitHub." if args.dry_run else ""))


if __name__ == "__main__":
    main()
