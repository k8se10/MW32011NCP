#!/usr/bin/env python3
"""Carry out scheduled release archivals (run daily by .github/workflows/scheduled-archival.yml).

For every version in release_policy.json with "archiveOn": "YYYY-MM-DD" on or before today (UTC):
  1. set its GitHub Release to Draft (archived), the same way earlier releases were archived by hand;
     refuses to touch the newest published x64 release;
  2. replace the text between <!-- scheduled-archival:VERSION:start --> and
     <!-- scheduled-archival:VERSION:end --> in README.md and LTS_POLICY.md with an "archived" notice;
  3. remove "archiveOn" from the policy entry (so this runs once), and set "mustUpdate": a version is only ever
     archived because of a critical problem, so whoever is on it has to update (gen_versions_db.py does the rest).
The workflow then regenerates versions.json and commits the changed files.

Archiving to Draft never fires the Nexus upload workflow (it only runs on "published").

Usage: apply_scheduled_archivals.py --repo OWNER/NAME [--policy release_policy.json] [--today YYYY-MM-DD] [--dry-run]
Needs GITHUB_TOKEN with contents: write (it must also see drafts).
"""
import argparse
import datetime
import json
import os
import re
import sys
import urllib.request

VERSION_RE = re.compile(r"^v(\d+)\.(\d+)\.(\d+)-x64$")
DOC_FILES = ["README.md", "LTS_POLICY.md"]


def api(method, url, token, body=None):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(url, data=data, method=method)
    req.add_header("Accept", "application/vnd.github+json")
    req.add_header("User-Agent", "MW32011NCP-scheduled-archival")
    if token:
        req.add_header("Authorization", f"Bearer {token}")
    if data is not None:
        req.add_header("Content-Type", "application/json")
    with urllib.request.urlopen(req, timeout=30) as resp:
        return json.load(resp)


def list_releases(repo, token):
    out, page = [], 1
    while True:
        batch = api("GET", f"https://api.github.com/repos/{repo}/releases?per_page=100&page={page}", token)
        out += batch
        if len(batch) < 100:
            return out
        page += 1


def vkey(tag):
    m = VERSION_RE.match(tag)
    return tuple(int(x) for x in m.groups())


def notice(version, date, latest, doc, forced=False):
    if forced and doc == "README.md":
        return (f"> [!NOTE]\n"
                f"> **`{version}` was archived on {date}** and is no longer offered or supported. If you're still on\n"
                f"> it, the game updates itself to the\n"
                f"> [latest release](https://github.com/k8se10/MW32011NCP/releases/latest) when it starts.\n")
    if forced:
        return (f"**`{version}` was archived on {date}** (announced in advance, carried out by the\n"
                f"`scheduled-archival` workflow): set to Draft on GitHub, nothing deleted. For players on\n"
                f"it the [latest release](https://github.com/k8se10/MW32011NCP/releases/latest) is a required\n"
                f"update: the game downloads it without asking.\n")
    if doc == "README.md":
        return (f"> [!NOTE]\n"
                f"> **`{version}` was archived on {date}** and is no longer offered or supported. If you're still on\n"
                f"> it, move to the [latest release](https://github.com/k8se10/MW32011NCP/releases/latest).\n")
    return (f"**`{version}` was archived on {date}** (announced in advance, carried out by the\n"
            f"`scheduled-archival` workflow): set to Draft on GitHub, nothing deleted. Players on it\n"
            f"should move to the [latest release](https://github.com/k8se10/MW32011NCP/releases/latest).\n")


def rewrite_block(path, version, text, dry_run):
    with open(path, encoding="utf-8", newline="") as f:
        s = f.read()
    nl = "\r\n" if "\r\n" in s else "\n"
    start = f"<!-- scheduled-archival:{version}:start -->"
    end = f"<!-- scheduled-archival:{version}:end -->"
    m = re.search(re.escape(start) + r".*?" + re.escape(end), s, re.S)
    if not m:
        print(f"{path}: no {version} block, skipped")
        return False
    body = text.replace("\n", nl)
    s = s[:m.start()] + start + nl + body + end + s[m.end():]
    if not dry_run:
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write(s)
    print(f"{path}: {version} notice rewritten")
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", required=True)
    ap.add_argument("--policy", default="release_policy.json")
    ap.add_argument("--today", default=datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"))
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    token = os.environ.get("GITHUB_TOKEN", "")

    with open(args.policy, encoding="utf-8", newline="") as f:
        raw = f.read()
    policy = json.loads(raw)
    due = {v: e for v, e in policy.get("versions", {}).items()
           if e.get("archiveOn") and e["archiveOn"] <= args.today}
    if not due:
        print(f"nothing due on {args.today}")
        return

    releases = list_releases(args.repo, token)
    by_tag = {r["tag_name"]: r for r in releases}
    published = [r["tag_name"] for r in releases
                 if not r["draft"] and not r["prerelease"] and VERSION_RE.match(r["tag_name"])]
    latest = max(published, key=vkey) if published else None

    failed = False
    for version, entry in due.items():
        date = entry["archiveOn"]
        if entry.get("status") != "lts":
            entry.setdefault("mustUpdate", True)
        rel = by_tag.get(version)
        if rel is None:
            print(f"{version}: no GitHub release with this tag, skipped", file=sys.stderr)
            failed = True
            continue
        if version == latest:
            print(f"{version}: is the newest published release, refusing to archive it", file=sys.stderr)
            failed = True
            continue
        if rel["draft"]:
            print(f"{version}: already a draft")
        elif args.dry_run:
            print(f"{version}: would be set to Draft")
        else:
            api("PATCH", f"https://api.github.com/repos/{args.repo}/releases/{rel['id']}", token, {"draft": True})
            print(f"{version}: set to Draft (archived)")
        for doc in DOC_FILES:
            if os.path.exists(doc):
                rewrite_block(doc, version, notice(version, date, latest, doc, bool(entry.get("mustUpdate"))), args.dry_run)
        entry.pop("archiveOn")
        entry["note"] = f"Archived on {date} by the scheduled-archival workflow"

    if not args.dry_run:
        nl = "\r\n" if "\r\n" in raw else "\n"
        with open(args.policy, "w", encoding="utf-8", newline="") as f:
            f.write(json.dumps(policy, indent=2, ensure_ascii=False).replace("\n", nl) + nl)
    if failed:
        sys.exit(1)


if __name__ == "__main__":
    main()
