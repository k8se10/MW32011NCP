#!/usr/bin/env python3
"""Mirror the known-issues trackers into GitHub Issues (one-way: the markdown files are the source of truth).

Trackers:
  re_notes/known_issues_x64.md  -> label "x64"           (current line)
  re_notes/known_issues.md      -> label "x86 (legacy)"  (frozen x86 line, historical record)

Each entry in a tracker's Index ("- [#N](#anchor) -- title -- **Status**") becomes one GitHub issue titled
"[x64 #N] title". The issue body holds the status, the opening of the entry (where the root cause and fix are
usually stated) and a link to the full entry in the file. A hidden marker (<!-- known-issue:x64-N -->) ties the
issue to its entry, so later runs update it in place. Only issues carrying that marker are ever touched; issues
filed by people are left alone.

State:
  resolved / fixed / superseded / moved ...  -> closed as completed
  open / investigating / partially resolved / deferred / roadmap
      x64 -> open
      x86 -> closed as "not planned" (the x86 line gets no updates), status label kept so the record shows where
             it stood when the line was frozen

Usage:
  python tools/sync_known_issues.py --dry-run [--preview-dir DIR]   # print the plan, write rendered bodies
  python tools/sync_known_issues.py                                 # apply (needs GITHUB_TOKEN with issues:write)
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
    # (key, file, tracker label, frozen) -- x86 first so the historical issues get the older GitHub numbers
    ("x86", "re_notes/known_issues.md", "x86 (legacy)", True),
    ("x64", "re_notes/known_issues_x64.md", "x64", False),
]

LABELS = {
    "known-issue": ("5319e7", "Mirrored from a re_notes/known_issues*.md tracker (regenerated automatically)"),
    "x64": ("1d76db", "Current x64 line"),
    "x86 (legacy)": ("bfbfbf", "Frozen x86 line (no updates since the 2026-09-03 x64 recompile)"),
    "status: resolved": ("0e8a16", "Fixed or otherwise closed out"),
    "status: partially resolved": ("c2e0c6", "Some of it fixed, the rest still open"),
    "status: investigating": ("fbca04", "Being worked on"),
    "status: open": ("d93f0b", "Known, not being worked on yet"),
    "status: deferred": ("cfd3d7", "Parked on purpose"),
    "status: roadmap": ("a2eeef", "Roadmap idea, not a bug"),
}

EXCERPT_CHARS = 6000
MARKER_RE = re.compile(r"<!-- known-issue:(x86|x64)-(\d+) -->")


# ---------------------------------------------------------------------------------------------------------------
# Parsing

INDEX_RE = re.compile(r"^- \[#(\d+)\]\(#([^)]+)\)\s+—\s+(.*)$")
STATUS_TAIL_RE = re.compile(r"\s+—\s+\*\*([^*]+)\*\*(.*)$")
SECTION_RE = re.compile(r"^## (\d+)\.\s+(.*)$", re.M)


def classify_words(s):
    s = s.lower()
    if "partial" in s:
        return "partially resolved"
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
    text = open(os.path.join(ROOT, path), encoding="utf-8").read()
    entries = {}
    for line in text.splitlines():
        m = INDEX_RE.match(line)
        if not m:
            continue
        num, anchor, rest = int(m.group(1)), m.group(2), m.group(3)
        tail = None
        for t in STATUS_TAIL_RE.finditer(rest):
            tail = t
        if tail:
            title = rest[: tail.start()]
            status = (tail.group(1) + tail.group(2)).strip()
            status_word = tail.group(1).strip()
        else:
            title, status, status_word = rest, "Open", "Open"
        title = title.replace("**", "").strip()
        entries[num] = {"num": num, "anchor": anchor, "title": title, "status": status,
                        "category": classify(status), "body": ""}
    # Section bodies: from "## N. ..." to the next level-2 heading.
    heads = [(m.start(), m.end(), int(m.group(1))) for m in SECTION_RE.finditer(text)]
    level2 = [m.start() for m in re.finditer(r"^## ", text, re.M)]
    for start, end, num in heads:
        nxt = next((p for p in level2 if p > start), len(text))
        if num in entries:
            entries[num]["body"] = text[end:nxt].strip()
    return entries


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
    it's written as an HTML entity that renders as "#27" without linking. "@name" likewise never pings anyone.
    Relative links are pointed at the file on GitHub. Code spans are left untouched (GitHub doesn't link inside them).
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


def render(key, path, frozen, e):
    link = f"{file_url(path)}#{e['anchor']}"
    ex, truncated = excerpt(e["body"])
    lines = [
        f"<!-- known-issue:{key}-{e['num']} -->",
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


def desired(key, path, label, frozen, e):
    title = f"[{key} #{e['num']}] {e['title']}"
    if len(title) > 240:
        title = title[:237].rstrip() + "..."
    cat = e["category"]
    labels = {"known-issue", label, f"status: {cat}"}
    if cat == "resolved":
        state, reason = "closed", "completed"
    elif frozen:
        state, reason = "closed", "not_planned"
    else:
        state, reason = "open", None
    return {"title": title, "body": render(key, path, frozen, e), "labels": labels, "state": state, "reason": reason}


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
                    wait = int(err.headers.get("Retry-After") or 60 * (attempt + 1))
                    print(f"  rate limited ({err.code}), waiting {wait}s", flush=True)
                    time.sleep(wait)
                    continue
                raise SystemExit(f"GitHub API {method} {url} failed: {err.code} {err.read()[:500]!r}")
        raise SystemExit("GitHub API: gave up after repeated rate limits")

    def write(self, method, url, data):
        if self.dry_run:
            return None
        result, _ = self.call(method, url, data)
        time.sleep(1.0)  # GitHub asks for at least a second between content-creating requests
        return result

    def paged(self, url):
        out = []
        while url:
            page, headers = self.call("GET", url)
            out += page
            m = re.search(r'<([^>]+)>;\s*rel="next"', headers.get("Link") or "")
            url = m.group(1) if m else None
        return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true", help="print the plan; change nothing on GitHub")
    ap.add_argument("--preview-dir", help="write each rendered issue body here (with --dry-run)")
    args = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")

    gh = GitHub(token(), args.dry_run)

    plan = []
    for key, path, label, frozen in TRACKERS:
        for num, e in sorted(parse_tracker(path).items()):
            if not e["body"]:
                print(f"warning: {key} #{num} is in the index but has no section; skipped", file=sys.stderr)
                continue
            plan.append((key, num, desired(key, path, label, frozen, e)))

    # Community-filed issues are never touched. An issue counts as a mirror only if it has the known-issue label
    # (only collaborators can set labels), the hidden marker, and was opened by this sync itself (the Actions bot, or
    # the repo owner when run locally). Anything else -- including a community issue that quotes a marker -- is ignored.
    sync_authors = {"github-actions[bot]", REPO.split("/")[0]}
    existing = {}
    for issue in gh.paged(f"/issues?state=all&labels=known-issue&per_page=100&sort=created&direction=asc"):
        m = MARKER_RE.search(issue.get("body") or "")
        if not m or "pull_request" in issue:
            continue
        author = (issue.get("user") or {}).get("login", "")
        if author not in sync_authors:
            print(f"warning: GitHub #{issue['number']} carries a known-issue marker but was opened by {author}; "
                  f"not a mirror, left alone", file=sys.stderr)
            continue
        key = (m.group(1), int(m.group(2)))
        if key in existing:
            print(f"warning: GitHub #{issue['number']} and #{existing[key]['number']} both mirror {key[0]} #{key[1]}; "
                  f"updating #{existing[key]['number']} only", file=sys.stderr)
            continue
        existing[key] = issue

    if args.preview_dir:
        os.makedirs(args.preview_dir, exist_ok=True)

    have_labels = {l["name"] for l in gh.paged("/labels?per_page=100")}
    for name, (color, desc) in LABELS.items():
        if name not in have_labels:
            print(f"create label: {name}")
            gh.write("POST", "/labels", {"name": name, "color": color, "description": desc})

    counts = {}
    planned_keys = {(k, n) for k, n, _ in plan}
    for key, num, d in plan:
        counts[(key, d["state"], d["reason"])] = counts.get((key, d["state"], d["reason"]), 0) + 1
        if args.preview_dir:
            with open(os.path.join(args.preview_dir, f"{key}-{num:03d}.md"), "w", encoding="utf-8") as f:
                f.write(f"# {d['title']}\n\nlabels: {sorted(d['labels'])}\nstate: {d['state']} {d['reason'] or ''}\n\n")
                f.write(d["body"])
        cur = existing.get((key, num))
        if cur is None:
            print(f"create: {d['title'][:110]}  [{d['state']}]")
            made = gh.write("POST", "/issues", {"title": d["title"], "body": d["body"], "labels": sorted(d["labels"])})
            if d["state"] == "closed" and made:
                gh.write("PATCH", f"/issues/{made['number']}", {"state": "closed", "state_reason": d["reason"]})
            continue
        patch = {}
        if cur["title"] != d["title"]:
            patch["title"] = d["title"]
        if (cur.get("body") or "").replace("\r\n", "\n") != d["body"]:
            patch["body"] = d["body"]
        if {l["name"] for l in cur["labels"]} != d["labels"]:
            patch["labels"] = sorted(d["labels"])
        if cur["state"] != d["state"] or (d["state"] == "closed" and cur.get("state_reason") != d["reason"]):
            patch["state"] = d["state"]
            if d["reason"]:
                patch["state_reason"] = d["reason"]
        if patch:
            print(f"update #{cur['number']} ({', '.join(patch)}): {d['title'][:90]}")
            gh.write("PATCH", f"/issues/{cur['number']}", patch)

    for (key, num), issue in sorted(existing.items()):
        if (key, num) not in planned_keys:
            print(f"warning: GitHub #{issue['number']} mirrors {key} #{num}, which is no longer in the tracker; left as is",
                  file=sys.stderr)

    print("\nSummary (tracker, state, reason): " +
          ", ".join(f"{k} {s}{'/' + r if r else ''}={n}" for (k, s, r), n in sorted(counts.items(), key=str)))
    print(f"{len(plan)} entries, {len(existing)} already mirrored." + (" Dry run: nothing changed." if args.dry_run else ""))


if __name__ == "__main__":
    main()
