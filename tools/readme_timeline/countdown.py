#!/usr/bin/env python3
"""Draws the README's countdown to the next showing of the live event. .github/workflows/event-countdown.yml runs it every few minutes.

A picture in a README cannot look at a clock. So it is drawn anew with the true time, says when that was, and goes on
counting by the minute for whoever keeps the page open. The start times stand beside it: those are always right.
Below it: whether the hangout is open, and when the replays are.
The times are those of README.md, "NCP's first live event". When the last replay is over it says so, and when the hangout has closed for good it stops.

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
# The hangout is open whenever no showing or replay is on: it closes as their doors open, and opens again some minutes after they began
_ENDS = [t + dt.timedelta(minutes=11) for _, t, _ in LIVE] + [t + dt.timedelta(minutes=10, seconds=12) for t in REPLAYS]
_SHUTS = [t - before for _, t, before, _ in SHOWINGS[1:]] + [at("2027-01-08T00:00:00Z")]
HANGOUT = [(at("2026-12-31T01:00:00Z"), SHOWINGS[0][1] - SHOWINGS[0][2])] + list(zip(_ENDS, _SHUTS))
AHEAD = 90                                                                                  # minutes it goes on counting by itself


def span(minutes):
    h, m = divmod(max(0, minutes), 60)
    return f"{h} h {m:02d} min" if h else f"{m} min"


def left(t, now):
    return max(0, -((now - t) // MIN))                                                      # whole minutes, never one too few


def draw(now):
    build.used.clear()
    nxt = next(((n, t, before, after) for n, t, before, after in SHOWINGS if now < t + after), None)
    body, css = f'<rect width="1200" height="386" rx="10" fill="{BG}"/>', ""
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
    # below: the hangout, and the replays while they are still to come
    here = next(((a, b) for a, b in HANGOUT if now < b), None)
    day = lambda t: "" if t.date() == now.date() else f", {build.nice(t)}"
    if here:
        a, b = here
        last = b == HANGOUT[-1][1]
        words = ("Open now, until the end of 7 January" if last else f"Open now, until {b:%H:%M} UTC{day(b)}") if now >= a else f"Opens again at {(a + dt.timedelta(seconds=59)).replace(second=0):%H:%M} UTC{day(a)}"
        body += f'<circle cx="52" cy="346" r="8" fill="{LIME if now >= a else MID}"/>' + text(72, 354, "HANGOUT", 23, INK, 800) + text(72 + width("HANGOUT", 23, 800) + 14, 354, words, 23, INK if now >= a else MID, 500, 430)
    if nxt:
        words = "Every hour, last one 08:00 UTC, 4 Jan" if now >= LIVE[-1][1] + 6 * MIN else "Every hour from 09:00 UTC, 1 Jan"
        body += text(1160 - width(words, 23, 500) - 14 - width("REPLAYS", 23, 800), 354, "REPLAYS", 23, INK, 800) + text(1160, 354, words, 23, MID, 500, 600, 'text-anchor="end"')
    elif here:
        said = "the event is over, the hangout is open"
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1200 386" width="1200" height="386" role="img"><title>Countdown to the live event</title>'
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
