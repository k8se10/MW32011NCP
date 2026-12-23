#!/usr/bin/env python3
"""Draws the README's live hero and numbers. .github/workflows/readme-timeline.yml runs it next to build.py.

No count, date or version is typed in here. To change one, change its source:
  hero, green line    GitHub Releases (drafts included, they are archived releases), release_policy.json, git history
  days to x64         the "broken" entry in events.json, and the publish date of the release that ended it
  FPS                 README.md: "for ...x the FPS in our hardest test"
  netcode holes       the rows marked Fixed under "Netcode security" in README.md
  lines of code       the code players run, without third-party files and compiled shaders or tables
  words               the Markdown notes in re_notes and security/re_notes
  downloads           GitHub Releases, drafts included
The hero's drawing is hero.template.svg; {{FONTS}} and {{LIVE}} are filled in here.

If a source is missing, it stops. Nothing is published then, and the last good panels stay up.

Usage: GITHUB_TOKEN=... python3 tools/readme_timeline/panels.py --repo k8se10/MW32011NCP --out DIR
"""
import argparse
import datetime as dt
import html
import json
import os
import re
import subprocess
from pathlib import Path

import build
from build import BLUE, HERE, LIME, LONDON, RED, ROOT, YELLOW, commit_days, nice, plural, releases, text, width

INK, VIOLET, PINK = build.BG, "#a78bfa", "#ff6ac1"
CODE = re.compile(r"^(proxy_d3d9|loader|security|configurator|plugin_api)/.*\.(cpp|hpp|h|c|cs|hlsl)$")
NOT_OURS = re.compile(r"/third_party/|/smaa_[^/]*$")
TABLE_ROW = re.compile(r"^(?=[^\d]*\d)[\s{}(),;.+\-\dxa-ful]+$", re.I)                   # only numbers, hex included


def tracked(*paths):
    return subprocess.run(["git", "ls-files", *paths], cwd=ROOT, check=True, capture_output=True, text=True,
                          encoding="utf-8").stdout.splitlines()


def read(path):
    return (ROOT / path).read_text(encoding="utf-8", errors="replace")


def find(pattern, path):
    found = re.search(pattern, read(path), re.S)
    if not found:
        raise SystemExit(f"{path} no longer holds /{pattern}/, keeping the last panels")
    return found[1]


def code_lines():
    total = 0
    for path in tracked():
        if CODE.match(path) and not NOT_OURS.search(path):
            lines = read(path).splitlines()
            if sum(1 for line in lines if TABLE_ROW.match(line)) < len(lines) / 2:      # a compiled shader or a data table
                total += len(lines)
    return total


def published(release):
    return dt.datetime.fromisoformat((release["published_at"] or release["created_at"]).replace("Z", "+00:00")).astimezone(LONDON).date()


def downloads(rels):
    return sum(a["download_count"] for r in rels for a in r["assets"])


def hero(rels, days, policy):
    current = [r for r in rels if not r["draft"] and not r["prerelease"] and r["tag_name"].endswith("-x64")]
    if not current:
        raise SystemExit("no published x64 release, keeping the last panels")
    latest = max(current, key=lambda r: r["published_at"])
    lts = policy.get("versions", {}).get(latest["tag_name"], {}).get("status") == "lts"
    lines = [f"{latest['tag_name']}{' LTS' if lts else ''}, released {nice(published(latest))}",
             f"{plural(downloads(rels), 'GitHub download')} across {plural(len(rels), 'release')}",
             f"{plural(sum(days.values()), 'commit')}, the latest on {nice(max(days))}"]
    template = (HERE / "hero.template.svg").read_text(encoding="utf-8")
    build.used.clear()
    for tag, words in re.findall(r"<text ([^>]*)>([^<]*)</text>", template):
        if 'class="m"' not in tag:                                                       # the hex dump uses the system's font
            build.used.update(html.unescape(words))
    live = "".join(text(40, 274, line, 23, LIME, 500, 700, f'class="r r{i}" style="animation-delay:{i * 3}s"') for i, line in enumerate(lines))
    return template.replace("{{LIVE}}", live).replace("{{FONTS}}", build.font_css()), lines


def numbers(rels, events):
    broke = events["broken"]
    back = next((r for r in rels if r["tag_name"] == broke["until_release"]), None)
    if not back:
        raise SystemExit(f"{broke['until_release']} is not among the releases, keeping the last panels")
    fixed = len(re.findall(r"^\|[^\n]*badge/Fixed-", find(r"## B: Netcode security\n(.*?)\n<a id=", "README.md"), re.M))
    words = sum(len(read(p).split()) for p in tracked("re_notes", "security/re_notes") if p.endswith(".md"))
    tiles = [(f"{(published(back) - dt.date.fromisoformat(broke['from'])).days}", "days to the first x64 release", RED),
             (find(r"for ([\d.]+x) the FPS in our hardest test", "README.md"), "the FPS on our hardest test", YELLOW),
             (f"{fixed}", "netcode hole fixed" if fixed == 1 else "netcode holes fixed", LIME),
             (f"{code_lines() // 1000 * 1000:,}+", "lines of our own code", BLUE),
             (f"{words // 10000 * 10000:,}+", "words of engine research", VIOLET),
             (f"{downloads(rels):,}", "GitHub downloads", PINK)]
    if not (fixed and words):
        raise SystemExit("the netcode table or the notes are empty, keeping the last panels")
    build.used.clear()
    body = ""
    for i, (value, label, colour) in enumerate(tiles):
        x, y, at = 8 + i % 3 * 400, 8 + i // 3 * 206, 0.0
        body += (f'<rect x="{x}" y="{y}" width="384" height="190" rx="10" fill="{colour}"/>'
                 f'<clipPath id="t{i}"><rect x="{x}" y="{y + 34}" width="384" height="76"/></clipPath><g clip-path="url(#t{i})">')
        for j, ch in enumerate(value):
            body += f'<g class="o" style="animation-delay:{i * .18 + j * .07:.2f}s">{text(x + 28 + at, y + 98, ch, 66, INK, 800)}</g>'
            at += width(ch, 66, 800)
        body += "</g>" + text(x + 28, y + 154, label, 23, INK, 500, 336)
    css = (".o{animation:o 10s cubic-bezier(.2,.9,.2,1) infinite both}@keyframes o{0%{transform:translateY(84px)}"
           "7%,95%{transform:none}100%{transform:translateY(-84px)}}@media (prefers-reduced-motion:reduce){*{animation:none!important}}")
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1200 412" width="1200" height="412" role="img"><title>NCP in numbers</title>'
            f"<style>{build.font_css()}{css}</style>{body}</svg>"), [f"{a} {b}" for a, b, _ in tiles]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", required=True)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args()
    rels = releases(args.repo, os.environ.get("GITHUB_TOKEN", ""))
    if not any(r["draft"] for r in rels):
        raise SystemExit("no draft releases visible: the token cannot see archived releases, so the totals would be wrong")
    policy = json.loads(read("release_policy.json"))
    events = json.loads((HERE / "events.json").read_text(encoding="utf-8"))
    drawn = {"hero.svg": hero(rels, commit_days(), policy), "numbers.svg": numbers(rels, events)}
    if build.cut:
        raise SystemExit(f"these words do not fit: {build.cut}")
    args.out.mkdir(parents=True, exist_ok=True)
    for name, (svg, said) in drawn.items():
        (args.out / name).write_text(svg, encoding="utf-8", newline="\n")
        print(f"{name}, {len(svg) // 1024} KB: {'; '.join(said)}")


if __name__ == "__main__":
    main()
