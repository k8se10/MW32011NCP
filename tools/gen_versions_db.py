#!/usr/bin/env python3
"""Generates versions.json, the version database the in-game updater reads (2026-12-08).

versions.json = every GitHub Release of this repo + the hand-edited policy in release_policy.json. It is rebuilt by
.github/workflows/versions-db.yml on every release change, on any push that edits release_policy.json, daily, and
on demand; never edit versions.json by hand.

What comes from GitHub (automatic):
  - each release tag. x64 tags (vX.Y.Z-x64) are listed as-is; the frozen x86 line's tags (vX.Y.Z) as vX.Y.Z-x86.
  - released: publish date (drafts: creation date).
  - default status: a draft is "archived"; a published x86 release is "legacy"; the newest published, non-prerelease
    x64 release is "latest" and the database's top-level "latest"; other published x64 releases are "supported".
What comes from release_policy.json (by hand):
  - per-version overrides: "status" (lts, lts-candidate, withdrawn, ...), "label" (exact in-game wording), "note",
    and the update policy for a release: "update": "required" with "requiredFor": [ranges]. A required update
    applies only to versions inside requiredFor (vA..vB inclusive, vA.., ..vB, or vA), so an LTS line is never forced
    over unless a range names it. Add the policy before (or right after) publishing the release it belongs to.

The in-game status text is "label" when set, otherwise a fixed wording for "status" (kept in step with
StatusLabel() in loader/src/update_checker.cpp).

Usage: GITHUB_TOKEN=... python3 tools/gen_versions_db.py --repo k8se10/MW32011NCP --policy release_policy.json --out versions.json
A token is needed to see drafts (archived releases); without one they are missing from the output.
"""
import argparse
import json
import os
import re
import sys
import urllib.request

STATUS_LABELS = {
    "latest": "Latest",
    "lts": "LTS",
    "lts-candidate": "LTS candidate",
    "supported": "Supported",
    "archived": "Archived - please update",
    "withdrawn": "Withdrawn - please update",
    "legacy": "Legacy",
}
VERSION_RE = re.compile(r"^v(\d+)\.(\d+)\.(\d+)(-x64|-x86)?$")
POLICY_KEYS = {"status", "label", "note", "update", "requiredFor", "archiveOn", "mustUpdate"}


def fetch_releases(repo, token):
    releases, page = [], 1
    while True:
        req = urllib.request.Request(f"https://api.github.com/repos/{repo}/releases?per_page=100&page={page}")
        req.add_header("Accept", "application/vnd.github+json")
        req.add_header("User-Agent", "MW32011NCP-versions-db")
        if token:
            req.add_header("Authorization", f"Bearer {token}")
        with urllib.request.urlopen(req, timeout=30) as resp:
            batch = json.load(resp)
        releases += batch
        if len(batch) < 100:
            return releases
        page += 1


def version_key(version):
    m = VERSION_RE.match(version)
    return (1 if m.group(4) == "-x64" else 0, int(m.group(1)), int(m.group(2)), int(m.group(3)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", required=True)
    ap.add_argument("--policy", required=True)
    ap.add_argument("--out", required=True)
    args = ap.parse_args()

    with open(args.policy, encoding="utf-8") as f:
        policy = json.load(f).get("versions", {})
    errors = []
    for ver, entry in policy.items():
        if not VERSION_RE.match(ver):
            errors.append(f"policy: '{ver}' is not a version (vX.Y.Z-x64)")
        unknown = set(entry) - POLICY_KEYS
        if unknown:
            errors.append(f"policy {ver}: unknown keys {sorted(unknown)}")
        if entry.get("update") not in (None, "suggested", "required"):
            errors.append(f"policy {ver}: update must be 'suggested' or 'required'")
        for r in entry.get("requiredFor", []):
            for part in [p for p in r.split("..") if p]:
                if not re.match(r"^v?\d+\.\d+\.\d+(-x64)?$", part):
                    errors.append(f"policy {ver}: bad range '{r}'")
        if "archiveOn" in entry and not re.match(r"^\d{4}-\d{2}-\d{2}$", str(entry["archiveOn"])):
            errors.append(f"policy {ver}: archiveOn must be YYYY-MM-DD")
        if entry.get("mustUpdate") not in (None, True, False):
            errors.append(f"policy {ver}: mustUpdate must be true or false")
        if entry.get("mustUpdate") and entry.get("status") == "lts":
            errors.append(f"policy {ver}: an LTS version is never forced to update")
        if entry.get("update") == "required" and not entry.get("requiredFor"):
            print(f"warning: {ver} is 'required' with no requiredFor -- it applies to nobody", file=sys.stderr)
    if errors:
        sys.exit("\n".join(errors))

    token = os.environ.get("GITHUB_TOKEN", "")
    entries = {}
    for rel in fetch_releases(args.repo, token):
        tag = rel["tag_name"]
        m = VERSION_RE.match(tag)
        if not m:
            continue
        x64 = m.group(4) == "-x64"
        if m.group(4) == "-x86":
            continue  # x86 tags never carried a suffix; skip anything odd
        version = tag if x64 else tag + "-x86"
        date = (rel.get("published_at") or rel.get("created_at") or "")[:10]
        if rel["draft"]:
            status = "archived"
        elif not x64:
            status = "legacy"
        else:
            status = "supported"
        entries[version] = {"version": version, "tag": tag, "released": date, "status": status,
                            "_published": not rel["draft"] and not rel["prerelease"]}

    published_x64 = [v for v, e in entries.items() if e["_published"] and v.endswith("-x64")]
    if not published_x64:
        sys.exit("no published x64 release found")
    latest = max(published_x64, key=version_key)
    entries[latest]["status"] = "latest"

    for ver, entry in policy.items():
        if ver not in entries:
            print(f"note: policy for {ver} is kept for when that release exists", file=sys.stderr)
            continue
        entries[ver].update(entry)
        # archiveOn is for scheduled-archival.yml, not the game. Until the date
        # the release stays published, so the scheduled label is not shown yet.
        if entries[ver].pop("archiveOn", None) and entries[ver]["status"] != "archived":
            if "label" in entry:
                entries[ver].pop("label")

    # mustUpdate: once such a version is archived, whichever release is the latest is required for it. Not before, and
    # never for an LTS (checked above): versions outside requiredFor keep the normal question.
    forced = [v for v, e in entries.items() if e.pop("mustUpdate", False) and e["status"] == "archived"]
    if forced:
        entries[latest]["update"] = "required"
        entries[latest]["requiredFor"] = sorted(set(entries[latest].get("requiredFor", [])) | set(forced))

    versions = []
    for ver in sorted(entries, key=version_key, reverse=True):
        e = entries[ver]
        e.pop("_published")
        if not ver.endswith("-x64") and e["status"] == "archived":
            e.setdefault("label", "Archived")  # the frozen x86 line has nothing newer to update to
        e.setdefault("label", STATUS_LABELS.get(e["status"], e["status"]))
        if ver == latest:
            e["latest"] = True
        versions.append(e)

    db = {
        "schema": 1,
        "about": "Generated by tools/gen_versions_db.py from the GitHub Releases list and release_policy.json. "
                 "Do not edit by hand. Read by the in-game updater (loader/src/update_checker.cpp).",
        "latest": latest,
        "versions": versions,
    }
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(db, f, indent=2)
        f.write("\n")
    print(f"{args.out}: {len(versions)} versions, latest {latest}")


if __name__ == "__main__":
    main()
