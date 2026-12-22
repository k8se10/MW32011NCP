#!/usr/bin/env python3
"""Draws the animated README timeline: one bar per day since the first commit, as tall as
that day was busy, with slow-motion stops at the big moments.

Read live on every run (.github/workflows/readme-timeline.yml, hourly and on every release change):
  - GitHub Releases, drafts included (a draft is an archived release), with their download counts
  - release_policy.json, for which release is the LTS
  - git history, for the commits on each day (the bar heights); runs of more than away_days days without one are drawn in yellow
Written by hand: events.json, the words shown for each moment.

Usage: GITHUB_TOKEN=... python3 tools/readme_timeline/build.py --repo k8se10/MW32011NCP --out timeline.svg
The token must be able to see drafts. Needs the full commit history (git fetch --unshallow) and: pip install fonttools brotli
"""
import argparse
import base64
import collections
import datetime as dt
import io
import json
import math
import os
import random
import re
import subprocess
import urllib.request
from html import escape
from pathlib import Path
from zoneinfo import ZoneInfo

from fontTools import subset
from fontTools.ttLib import TTFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
LONDON = ZoneInfo("Europe/London")
BG, LINE, INK, MID = "#0f1214", "#252b2f", "#f1f3ee", "#98a4aa"
LIME, RED, BLUE, YELLOW = "#b4e61e", "#ff4b3e", "#4d9dff", "#ffb52e"
MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "June", "July", "Aug", "Sept", "Oct", "Nov", "Dec"]
W, H = 1200, 500
LEFT, RIGHT, BASE = 40, 1160, 372       # the bars: left edge, right edge, ground line
VIEW_TOP, VIEW_BOTTOM = 126, 388        # the camera's window
FOCUS = 250                             # where on screen the camera puts a moment
FONT = {w: TTFont(HERE / "fonts" / f"IsothermSans-{n}.ttf") for w, n in ((800, "ExtraBold"), (500, "Medium"))}
used = set()
cut = []                                # words that did not fit, reported after every build


# ---------------------------------------------------------------------------------------------- live data
def releases(repo, token):
    out, page = [], 1
    while True:
        req = urllib.request.Request(f"https://api.github.com/repos/{repo}/releases?per_page=100&page={page}")
        req.add_header("Accept", "application/vnd.github+json")
        req.add_header("User-Agent", "MW32011NCP-readme-timeline")
        if token:
            req.add_header("Authorization", f"Bearer {token}")
        with urllib.request.urlopen(req, timeout=30) as resp:
            batch = json.load(resp)
        out += batch
        if len(batch) < 100:
            return out
        page += 1


def commit_days():
    log = subprocess.run(["git", "log", "--first-parent", "--format=%aI%x09%an"], cwd=ROOT, check=True,
                         capture_output=True, text=True, encoding="utf-8").stdout
    days = collections.Counter()
    for line in log.splitlines():
        when, who = line.split("\t", 1)
        if "[bot]" not in who:
            days[dt.datetime.fromisoformat(when).astimezone(LONDON).date()] += 1
    return days


def away_spans(days, today, longest):
    marks = sorted(days) + [today + dt.timedelta(days=1)]
    one = dt.timedelta(days=1)
    return [(a + one, b - one) for a, b in zip(marks, marks[1:]) if (b - a).days - 1 > longest]


# ---------------------------------------------------------------------------------------------- drawing
def width(text, size, weight):
    f = FONT[weight]
    cmap, hmtx = f.getBestCmap(), f["hmtx"]
    return sum(hmtx[cmap.get(ord(c), ".notdef")][0] for c in text) * size / f["head"].unitsPerEm


def fit(text, size, weight, room):
    if width(text, size, weight) <= room:
        return text
    cut.append(text)
    while text and width(text + "…", size, weight) > room:
        text = text[:-1]
    return text.rstrip() + "…"


def wrap(lines, size, weight, room, most=2):
    """Hand-broken lines that fit are kept; anything longer is broken again at the words."""
    if len(lines) <= most and all(width(l, size, weight) <= room for l in lines):
        return lines
    out = [""]
    for word in " ".join(lines).split():
        trial = f"{out[-1]} {word}".strip()
        if width(trial, size, weight) <= room or not out[-1]:
            out[-1] = trial
        else:
            out.append(word)
    return out[:most - 1] + [" ".join(out[most - 1:])] if len(out) > most else out


def text(x, y, s, size, fill, weight=500, room=1120, extra=""):
    s = fit(str(s), size, weight, room)
    used.update(s)
    return f'<text x="{x:.1f}" y="{y:.1f}" fill="{fill}" font-size="{size}" font-weight="{weight}" {extra}>{escape(s)}</text>'


def font_css():
    css = ""
    for weight, name in ((800, "ExtraBold"), (500, "Medium")):
        f = TTFont(HERE / "fonts" / f"IsothermSans-{name}.ttf", recalcTimestamp=False)
        o = subset.Options()
        o.layout_features = ["kern", "liga"]
        s = subset.Subsetter(o)
        s.populate(text="".join(sorted(used)))
        s.subset(f)
        f.flavor = "woff2"
        b = io.BytesIO()
        f.save(b)
        css += (f"@font-face{{font-family:Iso;font-weight:{weight};src:url(data:font/woff2;base64,"
                f"{base64.b64encode(b.getvalue()).decode()}) format('woff2');font-display:swap}}")
    return css + "text{font-family:Iso,system-ui,sans-serif}"


def nice(d):
    return f"{d.day} {MONTHS[d.month - 1]}"


def plural(n, word):
    return f"{n:,} {word}" + ("" if n == 1 else "s")


# ---------------------------------------------------------------------------------------------- the story
def story(rels, days, policy, ev, today):
    """Every stop on the timeline, in order: big ones are played in slow motion, quick ones flash past."""
    born = dt.date.fromisoformat(ev["born"])
    one = dt.timedelta(days=1)
    lts = {v for v, e in policy.get("versions", {}).items() if e.get("status") == "lts"}
    live = [r for r in rels if not r["draft"] and not r["prerelease"]]
    x64 = [r for r in live if r["tag_name"].endswith("-x64")]
    latest = max(x64, key=lambda r: r["published_at"])["tag_name"] if x64 else None
    stops, dates = [], {}
    for r in rels:
        tag, e = r["tag_name"], ev["releases"].get(r["tag_name"], {})
        when = dt.datetime.fromisoformat((r["published_at"] or r["created_at"]).replace("Z", "+00:00")).astimezone(LONDON)
        day = dt.date.fromisoformat(e["date"]) if "date" in e else when.date()
        dates[tag] = day
        state = ("Latest and LTS" if tag == latest and tag in lts else "Latest" if tag == latest else "LTS" if tag in lts
                 else "Archived" if r["draft"] else "Supported" if tag.endswith("-x64") else "Legacy")
        got = sum(a["download_count"] for a in r["assets"])
        name = tag.replace("-prealpha", "")
        title = re.split(r"\s(?:—|--)\s", r["name"] or tag)[-1]
        stops.append({"day": day, "end": day, "order": (day, 1, when.isoformat()), "kind": "good" if e.get("big") else "quick",
                      "word": e.get("word", name), "sub": f"{name}  ·  {nice(day)}", "lines": e.get("text", [title]),
                      "stats": [(f"{got:,}", "download" if got == 1 else "downloads"), (state, "status"),
                                (str(days[day]), "commit that day" if days[day] == 1 else "commits that day")], "live": not r["draft"]})
    broke = dt.date.fromisoformat(ev["broken"]["from"])
    fixed = dates.get(ev["broken"]["until_release"], today + one)
    away = away_spans(days, today, ev["away_days"])
    for m in ev["moments"]:
        day = dt.date.fromisoformat(m["date"])
        end = fixed - one if m["kind"] == "broken" else day
        if m["kind"] == "broken":
            work = sum(n for d, n in days.items() if day <= d <= end)
            stats = [(str((fixed - broke).days), "days to rebuild"), (f"{work:,}", "commits")]
        elif day == born:
            stats = [(f"{(today - born).days:,}", "days ago"), (f"{sum(days.values()):,}", "commits since")]
        else:
            stats = [(f"{(day - born).days:,}", "days in"), (str(sum(1 for d in dates.values() if d <= day)), "releases so far")]
        stops.append({"day": day, "end": end, "order": (day, 0 if day == born or m["kind"] == "broken" else 2, ""), "kind": m["kind"],
                      "word": m["word"], "sub": nice(day), "lines": m["lines"], "stats": stats, "live": False})
    for a, b in away:
        n = (b - a).days + 1
        still = b == today
        stops.append({"day": a, "end": b, "order": (a, 0, ""), "kind": "away", "word": "Time away",
                      "sub": f"{nice(a)} to {'today' if still else nice(b)}",
                      "lines": ["The mod keeps running.", "The work waits."],
                      "stats": [(str(n), "days"), ("0", "commits")], "live": False})
    stops.sort(key=lambda s: s["order"])
    total = sum(a["download_count"] for r in rels for a in r["assets"])
    stops.append({"day": today, "end": today, "order": (today, 9, ""), "kind": "good", "word": "And counting", "sub": f"Today, {nice(today)}",
                  "lines": [f"{plural(len(rels), 'release')} and {sum(days.values()):,} commits", f"in {plural((today - born).days + 1, 'day')}."],
                  "stats": [(f"{total:,}", "GitHub downloads"), (latest or "", "latest")], "live": True})
    return stops, dates, away, (broke, fixed - one), born


def build(rels, days, policy, ev, today):
    stops, dates, away, broken, born = story(rels, days, policy, ev, today)
    n = (today - born).days + 1
    step = (RIGHT - LEFT) / n
    x_of = lambda d: LEFT + (d - born).days * step
    colour = {"good": LIME, "quick": INK, "broken": RED, "away": YELLOW}
    first64 = dates.get(ev["broken"]["until_release"], today)

    # The clock. The whole timeline is shown first. Then the camera moves in and rolls through every day at one zoom:
    # it eases down to a stop at each moment, waits while the words are up, and eases away again the same way.
    quick = [s for s in stops if s["kind"] == "quick"]
    hold = {"good": 6.4, "broken": 8.6, "away": 8.0, "quick": max(2.4, min(3.2, 64 / max(1, len(quick))))}
    t, here = 4.0, born
    for s in stops:
        far = (s["day"] - here).days
        s["go"] = t                                          # leaves the last stop
        s["at"] = t + (2.6 if s is stops[0] else .35 if far == 0 else 1.0 + .17 * far)    # has stopped here
        t = s["at"] + hold[s["kind"]]
        here = s["end"] if s["kind"] == "away" else s["day"]
    T = t + 3.4
    pc = lambda sec: f"{100 * sec / T:.3f}%"
    smooth = "cubic-bezier(.45,0,.55,1)"
    PX = 34                                                  # width of a day while travelling

    # Only the bars move and widen, so words and edges stay crisp.
    def cam(day):
        z = PX / step
        return f"translateX({FOCUS - (x_of(day) + step / 2) * z:.1f}px) scaleX({z:.3f})"

    def track(rest, place):
        """Keyframes for something that follows the camera: still while stopped, smooth in between."""
        keys = [f"0%,{pc(stops[0]['go'])}{{transform:{rest};animation-timing-function:{smooth}}}"]
        for s in stops:
            stay = s["at"] + (1.3 if s["kind"] == "away" else hold[s["kind"]])
            keys.append(f"{pc(s['at'])}{{transform:{place(s['day'])}}}{pc(stay)}{{transform:{place(s['day'])};animation-timing-function:{smooth}}}")
            if s["kind"] == "away":                          # roll through the quiet days while the words stay up
                keys.append(f"{pc(s['at'] + hold['away'])}{{transform:{place(s['end'])};animation-timing-function:{smooth}}}")
        keys.append(f"{pc(T - .8)},100%{{transform:{rest}}}")
        return "".join(keys)

    css = f".cam{{animation:cam {T:.2f}s infinite}}@keyframes cam{{{track('none', cam)}}}"

    def beat(name, frames):
        """Shared keyframes for one kind of stop; each element adds its own delay. Hidden outside its own few seconds,
        so the browser only paints what is on screen and the motion stays smooth."""
        (first, rule), rest = frames[0], frames[1:]
        end = rest[-1][0]
        return (f".{name}{{animation:{name} {T:.2f}s infinite both}}@keyframes {name}{{0%{{visibility:hidden;{rule}}}"
                + "".join(f"{pc(sec)}{{visibility:visible;{rule}}}" for sec, rule in rest)
                + f"{pc(end + .02)},100%{{visibility:hidden;opacity:0}}}}")

    for kind in ("good", "broken", "away"):
        d = hold[kind]
        css += beat("w" + kind, [(0, "opacity:0;transform:translateX(300px) skewX(-20deg);animation-timing-function:cubic-bezier(.1,.8,.2,1)"),
                                 (.9, "opacity:1;transform:translateX(0) skewX(-8deg);animation-timing-function:linear"),
                                 (d - .8, "opacity:1;transform:translateX(-14px) skewX(-8deg);animation-timing-function:ease-in"),
                                 (d - .2, "opacity:0;transform:translateX(-120px) skewX(-14deg)")])
        css += beat("l" + kind, [(0, "opacity:0;transform:translateY(16px)"), (.5, "opacity:1;transform:none"),
                                 (d - 2.4, "opacity:1;transform:none"), (d - 2.0, "opacity:0;transform:translateY(-10px)")])
        css += beat("v" + kind, [(0, "opacity:0"), (.6, "opacity:1"), (d - .7, "opacity:1"), (d, "opacity:0")])
    q = hold["quick"]
    css += beat("q", [(0, "opacity:0;transform:translateX(40px)"), (.4, "opacity:1;transform:none"),
                      (q - .45, "opacity:1;transform:translateX(-6px)"), (q - .05, "opacity:0;transform:translateX(-40px)")])
    css += beat("q0", [(0, "opacity:0"), (.4, "opacity:1"), (q - .4, "opacity:1"), (q, "opacity:0")])
    css += beat("ring", [(0, "opacity:0;transform:scale(.05)"), (.02, "opacity:.9;transform:scale(.05);animation-timing-function:cubic-bezier(.05,.8,.2,1)"), (4.2, "opacity:0;transform:scale(1)")])
    css += beat("bit", [(0, "opacity:0;transform:none"), (.02, "opacity:1;transform:none;animation-timing-function:cubic-bezier(.03,.75,.2,1)"),
                        (4.8, "opacity:.9;transform:translate(var(--x),var(--y)) rotate(var(--r));animation-timing-function:ease-in"),
                        (5.7, "opacity:0;transform:translate(var(--x),calc(var(--y) + 60px)) rotate(var(--r))")])

    # Bars: as tall as the number of commits that day, with a white cap on release days. Broken and away days are shaded.
    released = set(dates.values())
    in_span = lambda d, spans: any(a <= d <= b for a, b in spans)
    peak = max(days.values())
    tall = lambda d: 3 + 187 * days[d] / peak if days[d] else 3
    zones = [f'<rect x="{x_of(a):.2f}" y="{BASE - 190}" width="{((b - a).days + 1) * step:.2f}" height="190" fill="{c}" opacity=".11"/>'
             for a, b, c in [(*broken, RED)] + [(a, b, YELLOW) for a, b in away]]
    paths = collections.OrderedDict()                        # one path per colour: far cheaper to redraw than 160 bars

    def bar(where, col, alpha, x, y, w, h):
        paths.setdefault((where, col, alpha), []).append(f"M{x:.2f} {y:.1f}h{w:.2f}v{h:.1f}h-{w:.2f}z")

    for i in range(n):
        d = born + dt.timedelta(days=i)
        col = YELLOW if in_span(d, away) else RED if broken[0] <= d <= broken[1] else BLUE if d < first64 else LIME
        rel, h = d in released, tall(d)
        x, w = LEFT + i * step, step * .76
        bar("bars", col, 1 if rel else .72, x, BASE - h, w, h)
        if rel:
            bar("bars", INK, 1, x, BASE - h - 8, w, 5)
        bar("mini", INK if rel else col, 1 if rel else .5, x, 446, w, 8)
    draw = lambda which: "".join(f'<path d="{"".join(d)}" fill="{c}" opacity="{a}"/>' for (where, c, a), d in paths.items() if where == which)
    bars, mini = zones + [draw("bars")], [draw("mini")]

    out = [text(40, 70, "They rebuilt the game. So we rebuilt the mod.", 36, INK, 800),
           text(40, 108, "One bar is one day since the start. The taller it is, the more work went in.", 22, MID)]
    out.append(f'<clipPath id="v"><rect x="2" y="{VIEW_TOP}" width="{W - 4}" height="{VIEW_BOTTOM - VIEW_TOP}"/></clipPath><g clip-path="url(#v)">')
    rnd = random.Random(1309)
    glow, over = [], []
    for s in stops:
        k, col = s["kind"], colour[s["kind"]]
        at = s["at"] - .15
        go = lambda more=0: f'style="animation-delay:{at + more:.2f}s"'
        if k == "quick":
            col = LIME if s["live"] else INK
            lines = wrap(s["lines"], 23, 500, 610)
            over.append(f'<rect class="q0" {go(-.1)} x="2" y="{VIEW_TOP}" width="{W - 4}" height="{VIEW_BOTTOM - VIEW_TOP}" fill="url(#fade)"/>')
            over.append(f'<g class="q" {go()}><rect x="520" y="196" width="6" height="{84 + len(lines) * 28}" rx="2" fill="{col}"/>'
                        + text(546, 226, s["word"], 36, col, 800, 460) + "".join(text(546, 260 + j * 28, l, 23, INK, 500, 610) for j, l in enumerate(lines))
                        + text(1160, 226, nice(s["day"]), 23, MID, 500, 200, 'text-anchor="end"')
                        + text(546, 266 + len(lines) * 28, "  ·  ".join(a if b == "status" else f"{a} {b}" for a, b in s["stats"]), 20, MID, 500, 610)
                        + "</g>")
            continue
        area = f'x="2" y="{VIEW_TOP}" width="{W - 4}" height="{VIEW_BOTTOM - VIEW_TOP}"'
        glow.append(f'<rect class="v{k}" {go(-.1)} {area} fill="url(#g{k})"/>')
        over.append(f'<rect class="v{k}" {go(-.1)} {area} fill="url(#fade)"/>')
        cx, cy = FOCUS, BASE - 60
        for j in range(3 if k == "broken" else 2):
            over.append(f'<circle class="ring" {go(j * .3)} cx="{cx}" cy="{cy}" r="{250 - j * 60}" fill="none" stroke="{col}" stroke-width="{6 - j * 2}"/>')
        if k != "away":
            for _ in range(26 if k == "broken" else 12):
                ang, far, size = rnd.uniform(-2.9, -.25), rnd.uniform(60, 330 if k == "broken" else 200), rnd.choice((6, 9, 13))
                over.append(f'<rect class="bit" style="animation-delay:{at:.2f}s;--x:{math.cos(ang) * far:.0f}px;--y:{math.sin(ang) * far * .62:.0f}px;--r:{rnd.randrange(-260, 260)}deg" '
                            f'x="{cx - size / 2}" y="{cy - size / 2}" width="{size}" height="{size}" rx="1.5" fill="{rnd.choice((col, col, INK))}"/>')
        over.append(f'<g class="w{k}" {go()}>' + text(520, 192, s["word"], 58 if k == "broken" else 50, col, 800, 640) + "</g>")
        over.append(f'<g class="l{k}" {go(.7)}>' + text(520, 228, s["sub"], 21, MID, 500, 620) + "</g>")
        over.append(f'<g class="l{k}" {go(1.0)}>' + "".join(text(520, 264 + j * 29, l, 24, INK, 500, 640) for j, l in enumerate(wrap(s["lines"], 24, 500, 640))) + "</g>")
        sx = 520
        for j, (big, small) in enumerate(s["stats"][:3]):
            over.append(f'<g class="l{k}" {go(1.35 + j * .2)}>' + text(sx, 344, big, 32, col, 800, 300) + text(sx, 368, small, 18, MID, 500, 260) + "</g>")
            sx += max(width(big, 32, 800), width(small, 18, 500)) + 44
    out += glow + [f'<g class="shake"><g class="cam">{"".join(bars)}</g></g>'] + over
    for y in (VIEW_TOP, VIEW_BOTTOM - 14):
        out += [f'<rect class="v{s["kind"]}" style="animation-delay:{s["at"] - .3:.2f}s" x="2" y="{y}" width="{W - 4}" height="14" fill="#000"/>' for s in stops if s["kind"] != "quick"]
    out.append("</g>")

    # The resting view: labels under the whole timeline, and the slim map that never moves.
    lab = lambda d, a, b, col, anchor="start", dx=0: (text(x_of(d) + dx, 410, a, 18, col, 800, 260, f'text-anchor="{anchor}"') + text(x_of(d) + dx, 432, b, 16, MID, 500, 260, f'text-anchor="{anchor}"'))
    rest = [lab(born, nice(born), "Day one", BLUE), lab(broken[0], nice(broken[0]), "Every hook broken", RED)]
    for a, b in sorted(away, key=lambda s: s[0] - s[1])[:2]:
        rest.append(lab(a + (b - a) / 2, f"{(b - a).days + 1} days", "Time away", YELLOW, "middle"))
    rest.append(lab(today, nice(today), "Today", LIME, "end", step * .76))
    out.append(f'<g>{"".join(rest)}</g>' + "".join(mini))
    spot = lambda d: f"translateX({x_of(d) - LEFT:.1f}px)"
    css += f".head{{animation:head {T:.2f}s infinite}}@keyframes head{{{track('none', spot)}}}"
    out.append(f'<rect class="head" x="{LEFT - 1:.1f}" y="440" width="5" height="20" rx="2" fill="{INK}"/>')
    kx = 40
    for col, name in ((INK, "Release"), (BLUE, "32-bit"), (RED, "Broken"), (LIME, "64-bit"), (YELLOW, f"Away for more than {ev['away_days']} days")):
        out.append(f'<rect x="{kx}" y="471" width="14" height="14" rx="3" fill="{col}"/>' + text(kx + 22, 484, name, 16, MID))
        kx += 22 + width(name, 16, 500) + 28
    out.append(text(1160, 484, f"Updated {nice(today)}. Busiest day: {plural(peak, 'commit')}.", 16, "#7d888e", 500, 500, 'text-anchor="end"'))
    out.append(f'<rect x="40" y="0" width="120" height="6" fill="{RED}"/>')

    # Impact shake, for the day everything broke.
    b = next((s for s in stops if s["kind"] == "broken"), None)
    if b:
        t0, jolts = b["at"] - .15, ((-16, 7), (13, -9), (-10, 6), (8, -4), (-5, 3), (3, -2))
        css += (f".shake{{animation:shake {T:.2f}s infinite}}@keyframes shake{{0%,{pc(t0)}{{transform:none}}"
                + "".join(f"{pc(t0 + .08 + i * .14)}{{transform:translate({x}px,{y}px)}}" for i, (x, y) in enumerate(jolts)) + f"{pc(t0 + 1.0)},100%{{transform:none}}}}")
    css += ".wgood,.wbroken,.waway{transform-box:fill-box;transform-origin:left center}.ring{transform-box:fill-box;transform-origin:center}.bit{transform-box:fill-box;transform-origin:center}"
    css += "@media (prefers-reduced-motion:reduce){*{animation:none!important}.q,.q0,.ring,.bit,.head,[class^=w],[class^=l],[class^=v]{display:none}}"
    # A glow behind the bars in the moment's colour, and a fade over them so the words on the right stay readable.
    grads = "".join(f'<radialGradient id="g{k}" gradientUnits="userSpaceOnUse" cx="{FOCUS}" cy="{BASE - 40}" r="420"><stop offset="0" stop-color="{colour[k]}" stop-opacity=".34"/>'
                    f'<stop offset="1" stop-color="{colour[k]}" stop-opacity="0"/></radialGradient>' for k in ("good", "broken", "away"))
    grads += (f'<linearGradient id="fade" gradientUnits="userSpaceOnUse" x1="390" y1="0" x2="520" y2="0"><stop offset="0" stop-color="{BG}" stop-opacity="0"/>'
              f'<stop offset="1" stop-color="{BG}" stop-opacity=".97"/></linearGradient>')
    title = f"MW32011NCP timeline, {nice(born)} {born.year} to {nice(today)} {today.year}: {len(rels)} releases"
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" role="img"><title>{escape(title)}</title>'
            f"<style>{font_css()}{css}</style><defs>{grads}</defs>"
            f'<rect x="1" y="1" width="{W - 2}" height="{H - 2}" rx="14" fill="{BG}" stroke="{LINE}" stroke-width="2"/>{"".join(out)}</svg>'), stops, T


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--today", help="YYYY-MM-DD, to preview another day")
    ap.add_argument("--releases", help="a saved API answer, to build without the network")
    args = ap.parse_args()
    today = dt.date.fromisoformat(args.today) if args.today else dt.datetime.now(LONDON).date()
    rels = json.loads(Path(args.releases).read_text(encoding="utf-8")) if args.releases else releases(args.repo, os.environ.get("GITHUB_TOKEN", ""))
    if not any(r["draft"] for r in rels):
        raise SystemExit("no draft releases visible: the token cannot see archived releases, so the timeline would be wrong")
    ev = json.loads((HERE / "events.json").read_text(encoding="utf-8"))
    policy = json.loads((ROOT / "release_policy.json").read_text(encoding="utf-8"))
    svg, stops, T = build(rels, commit_days(), policy, ev, today)
    Path(args.out).write_text(svg, encoding="utf-8", newline="\n")
    print(f"{len(rels)} releases, {len(stops)} stops, {T:.0f} s loop, {len(svg) // 1024} KB -> {args.out}")
    for words in cut:
        print(f"  WARNING, did not fit: {words}")
    for s in stops:
        print(f"  {s['at']:6.2f}s {s['kind']:7} {s['day']} {s['word']} {s['stats']}")


if __name__ == "__main__":
    main()
