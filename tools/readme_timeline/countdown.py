#!/usr/bin/env python3
"""Draws the README's countdown to the next showing of the live event. .github/workflows/event-countdown.yml runs it every few minutes.

A picture in a README cannot look at a clock. So it is drawn anew with the true time, says when that was, and goes on
counting by the minute for whoever keeps the page open. It always counts to the next phase (the hangout, the doors, the
event, each in its own colour); the phase that is on and the next three stand below it with their times, which are always right.
The times are those of README.md, "NCP's first live event". When the last replay is over it says so, and when the hangout has closed for good it stops.

Usage: python3 tools/readme_timeline/countdown.py --out countdown.svg [--now 2026-12-31T12:00:00Z]
"""
import argparse
import datetime as dt
from pathlib import Path

import build
from build import BG, BLUE, INK, LIME, LINE, MID, RED, YELLOW, text, width

UTC, MIN = dt.timezone.utc, dt.timedelta(minutes=1)
at = lambda s: dt.datetime.fromisoformat(s.replace("Z", "+00:00"))
LIVE = [("Asia-Pacific", at("2026-12-31T12:54:00Z"), "11:54 pm AEDT"), ("Europe", at("2026-12-31T23:54:00Z"), "11:54 pm UK time"),
        ("Americas East", at("2027-01-01T04:54:00Z"), "11:54 pm ET"), ("Americas West", at("2027-01-01T07:54:00Z"), "11:54 pm PT")]
REPLAYS = [at("2027-01-01T09:00:00Z") + i * 60 * MIN for i in range(72)]
SHOWINGS = [(n, t, 24 * MIN, 6 * MIN) for n, t, _ in LIVE] + [("Replay", t, 15 * MIN, 5 * MIN) for t in REPLAYS]   # doors open so long before, and shut so long after it begins
VIOLET = "#a78bfa"
COLOUR = {"hangout": BLUE, "doors": YELLOW, "event": LIME, "replay": VIOLET}
ON = {**COLOUR, "event": RED, "replay": RED}                                                # while it is on: a show that has begun is red
NAME = {"hangout": "HANGOUT", "doors": "DOORS OPEN", "event": "LIVE EVENT", "replay": "REPLAY"}
SHUT = at("2027-01-08T00:00:00Z")                                                           # the hangout closes for good
# One phase follows the other: the hangout, the doors, the event, the hangout again. (when it begins, what, which showing)
PHASES = [(at("2026-12-31T01:00:00Z"), "hangout", "")]
for _n, _t, _before, _ in SHOWINGS:
    PHASES += [(_t - _before, "doors", _n), (_t, "replay" if _n == "Replay" else "event", _n),
               (_t + dt.timedelta(minutes=11), "hangout", "")]                              # (the replays let go of everybody some seconds earlier)
AHEAD = 90                                                                                  # minutes it goes on counting by itself


def span(minutes):
    h, m = divmod(max(0, minutes), 60)
    d, h = divmod(h, 24)
    return f"{d} d {h} h" if d else f"{h} h {m:02d} min" if h else f"{m} min"


def left(t, now):
    return max(0, -((now - t) // MIN))                                                      # whole minutes, never one too few


def draw(now):
    build.used.clear()
    size = 'viewBox="0 0 1200 450" width="1200" height="450"'
    body, css = f'<rect width="1200" height="450" rx="10" fill="{BG}"/>', ""
    clock = lambda t: f"{t:%H:%M} UTC, {build.nice(t)}"
    i = max((k for k, p in enumerate(PHASES) if p[0] <= now), default=0)
    phases = PHASES[i:i + 4]
    (_, what, which), nxt = phases[0], phases[1] if len(phases) > 1 else None
    if now >= SHUT:
        body += text(40, 200, "THE EVENT IS OVER", 64, LIME, 800) + text(40, 260, "Thank you to everybody who was there. Happy 2027!", 27, INK)
        said = "over"
    else:
        now_is = {"hangout": "THE HANGOUT IS OPEN", "doors": "THE DOORS ARE OPEN", "event": "THE EVENT IS ON", "replay": "A REPLAY IS ON"}[what]
        body += f'<circle cx="50" cy="50" r="10" fill="{ON[what]}"/>' + text(72, 58, f"NOW: {now_is}", 25, ON[what], 800)
        goal, kind, name = nxt or (SHUT, "", "")
        coming = {"doors": "The doors open for a replay in" if name == "Replay" else f"The doors open for {name} in", "event": f"The event starts for {name} in",
                  "replay": "The replay starts in", "hangout": "The hangout opens again in", "": "It closes for good in"}[kind]
        body += text(40, 92, coming, 25, INK, 500, 760)
        n = left(goal, now)
        rows = [span(n - k) for k in range(min(n, AHEAD) + 1)]
        strip = "".join(text(40, 174 + k * 96, r, 84, COLOUR.get(kind, INK), 800) for k, r in enumerate(rows))
        body += f'<clipPath id="c"><rect x="0" y="102" width="820" height="92"/></clipPath><g clip-path="url(#c)"><g class="k">{strip}</g></g>'
        if len(rows) > 1:                                                                   # one row a minute: the strip moves up by itself
            steps = len(rows) - 1
            css = f".k{{animation:k {steps * 60}s steps({steps}) forwards}}@keyframes k{{to{{transform:translateY(-{steps * 96}px)}}}}"
        until = next((t + after for n_, t, before, after in SHOWINGS if t - before <= now < t + after), None)
        side = [(f"At {clock(goal)}", INK)] + ([(f"Come in until {until:%H:%M} UTC", INK)] if until else []) + [(f"Counted at {now:%H:%M} UTC", MID)]
        for k, (line, colour) in enumerate(side):
            body += text(1160, 58 + k * 34, line, 23, colour, 500, 400, 'text-anchor="end"')
        said = f"{what} {which}, then {kind or 'the end'} in {rows[0]}"
        for k, (t, w, n_) in enumerate(phases):                                             # the phase that is on, and the next three
            x, on = 40 + k * 283, k == 0
            end = phases[1][0] if on and nxt else SHUT if on else t
            a = BG if on else COLOUR[w]
            body += f'<rect x="{x}" y="212" width="271" height="100" rx="8" fill="{ON[w] if on else LINE}"/>' + ("" if on else f'<rect x="{x}" y="212" width="8" height="100" rx="4" fill="{COLOUR[w]}"/>')
            body += text(x + 22, 244, NAME[w], 24, a, 800, 235) + text(x + 22, 271, n_ if n_ and n_ != "Replay" else "for everybody", 20, BG if on else INK, 500, 235)
            body += text(x + 22, 296, f"now, until {end:%H:%M} UTC" if on and nxt else "until the end of 7 Jan" if on else clock(t), 20, BG if on else MID, 500, 235)
    if now < LIVE[-1][1] + 11 * MIN:                                                                   # the four over midnight, in short
        for k, (n_, t, local) in enumerate(LIVE):
            x, gone, live = 40 + k * 283, now >= t + 11 * MIN, t <= now < t + 11 * MIN
            body += text(x + 22, 352, n_, 20, MID if gone else RED if live else LIME, 800, 240) + text(x + 22, 376, "over" if gone else "on now" if live else local, 20, MID if gone else INK, 500, 240)
    if now < REPLAYS[-1]:
        words = "every hour, on the hour, the last one at 08:00 UTC, 4 Jan" if now >= LIVE[-1][1] + 11 * MIN else "every hour from 09:00 UTC, 1 Jan, for three days"
        body += text(62, 420, "REPLAYS", 21, VIOLET, 800) + text(62 + width("REPLAYS", 21, 800) + 12, 420, words, 21, INK, 500, 900)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" {size} role="img"><title>Countdown to the live event</title>'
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
