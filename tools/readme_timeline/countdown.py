#!/usr/bin/env python3
"""Draws the README's countdown to the next showing of the live event. .github/workflows/event-countdown.yml runs it every few minutes.

A picture in a README cannot look at a clock. So it is drawn anew with the true time, says when that was, and goes on
counting by the minute for whoever keeps the page open. The start times stand beside it: those are always right.
The times are those of README.md, "NCP's first live event". When the last replay is over it says so and stops.

Usage: python3 tools/readme_timeline/countdown.py --out countdown.svg [--now 2026-12-31T12:00:00Z]
"""
import argparse
import datetime as dt
from pathlib import Path

import build
from build import BG, BLUE, INK, LIME, LINE, MID, YELLOW, text, width

UTC, MIN = dt.timezone.utc, dt.timedelta(minutes=1)
at = lambda s: dt.datetime.fromisoformat(s.replace("Z", "+00:00"))
LIVE = [("Asia-Pacific", at("2026-12-31T12:54:00Z"), "11:54 pm AEDT"), ("Europe", at("2026-12-31T23:54:00Z"), "11:54 pm UK time"),
        ("Americas East", at("2027-01-01T04:54:00Z"), "11:54 pm ET"), ("Americas West", at("2027-01-01T07:54:00Z"), "11:54 pm PT")]
REPLAYS = [at("2027-01-01T09:00:00Z") + i * 60 * MIN for i in range(72)]
SHOWINGS = [(n, t, 24 * MIN, 6 * MIN) for n, t, _ in LIVE] + [("Replay", t, 15 * MIN, 5 * MIN) for t in REPLAYS]   # doors open so long before, and shut so long after it begins
AHEAD = 90                                                                                  # minutes it goes on counting by itself


def span(minutes):
    h, m = divmod(max(0, minutes), 60)
    return f"{h} h {m:02d} min" if h else f"{m} min"


def left(t, now):
    return max(0, -((now - t) // MIN))                                                      # whole minutes, never one too few


def draw(now):
    build.used.clear()
    nxt = next(((n, t, before, after) for n, t, before, after in SHOWINGS if now < t + after), None)
    body, css = f'<rect width="1200" height="330" rx="10" fill="{BG}"/>', ""
    if not nxt:
        body += text(40, 130, "THE EVENT IS OVER", 64, LIME, 800) + text(40, 190, "Thank you to everybody who was there. Happy 2027!", 27, INK)
        said = "over"
    else:
        name, t, before, after = nxt
        doors, begun = now >= t - before, now >= t
        head = "NEXT REPLAY" if name == "Replay" else f"NEXT SHOWING: {name.upper()}"
        body += text(40, 58, head, 25, LIME, 800) + text(40, 90, "It has begun, and the doors are still open. Come in for another" if begun else
                                                       "The doors are open. It starts in" if doors else "It starts in", 25, INK)
        n = left(t + after if begun else t, now)
        rows = [span(n - i) for i in range(min(n, AHEAD) + 1)]
        strip = "".join(text(40, 172 + i * 96, r, 84, YELLOW if doors else INK, 800) for i, r in enumerate(rows))
        body += f'<clipPath id="c"><rect x="0" y="100" width="820" height="92"/></clipPath><g clip-path="url(#c)"><g class="k">{strip}</g></g>'
        if len(rows) > 1:                                                                   # one row a minute: the strip moves up by itself
            steps = len(rows) - 1
            css = f".k{{animation:k {steps * 60}s steps({steps}) forwards}}@keyframes k{{to{{transform:translateY(-{steps * 96}px)}}}}"
        clock = f"Starts {t:%H:%M} UTC, {build.nice(t)}"
        door = f"Doors {'opened' if doors else 'open'} {t - before:%H:%M} UTC"
        for i, (line, colour) in enumerate(((clock, INK), (door, MID), (f"Counted at {now:%H:%M} UTC", MID))):
            body += text(1160, 58 + i * 34, line, 23, colour, 500, 400, 'text-anchor="end"')
        said = f"{name}, {rows[0]}"
    if now < LIVE[-1][1] + 6 * MIN:                                                         # the four over midnight
        tiles = [(n, local, f"{t:%H:%M} UTC, {build.nice(t)}", "over" if now >= t + 6 * MIN else "next" if nxt and t == nxt[1] else "") for n, t, local in LIVE]
    elif nxt:
        tiles = [("Replay", "the same for everybody", f"{t:%H:%M} UTC, {build.nice(t)}", "next" if t == nxt[1] else "") for t in REPLAYS if t >= nxt[1]][:4]
    else:
        tiles = []
    for i, (n, local, utc, state) in enumerate(tiles):
        x, on = 40 + i * 283, state == "next"
        a, b = (BG, BG) if on else (MID, MID) if state else (INK, MID)
        body += f'<rect x="{x}" y="212" width="271" height="96" rx="8" fill="{LIME if on else LINE}"{" opacity=" + chr(34) + ".6" + chr(34) if state == "over" else ""}/>'
        body += text(x + 18, 243, n, 23, a, 800, 235) + text(x + 18, 269, "over, see it as a replay" if state == "over" else local, 19, a, 500, 235) + text(x + 18, 293, utc, 19, b, 500, 235)
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1200 330" width="1200" height="330" role="img"><title>Countdown to the live event</title>'
            f"<style>{build.font_css()}{css}</style>{body}</svg>"), said


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--now")
    args = ap.parse_args()
    svg, said = draw(at(args.now) if args.now else dt.datetime.now(UTC))
    if build.cut:
        raise SystemExit(f"these words do not fit: {build.cut}")
    args.out.write_text(svg, encoding="utf-8", newline="\n")
    print(f"{args.out.name}, {len(svg) // 1024} KB: {said}")


if __name__ == "__main__":
    main()
