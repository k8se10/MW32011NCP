# NSP in-process firewall: design notes (2026-12-12)

An in-process packet filter in front of the game's own network handling. Not Windows Firewall rules, no driver.

## Choke points (from offline analysis of the x64 multiplayer binary)
1. **Socket receive**: one generic wrapper plus a few other receive sites. Good for a global size ceiling and per-source rate limit.
2. **Server-side connectionless dispatcher** (reachable by anyone against a hosting player): getchallenge, getinfo, connect, stats, mrules, steamauth, disconnect, ihear, icanthear. It reads the command line with a 1 KB limit. Best place for the command allowlist and per-source token buckets (getinfo is the amplification case).
3. **Client-side connectionless dispatcher** (server to client): openport, voicefail, relay, hostquit, challengeResponse, connectResponse, statResponse, infoResponse, steam auth, disconnect, print, error, loadingnewmap, requeststats, fastrestart and others. Only accept replies the client is expecting (state-gated, as the game already does for some).
4. **Party/lobby handlers**: matchdatadone and member join, already covered by NSP fixes.
5. **Steam P2P receive** (both binaries): covered for the single-player path by NSP finding 1.

## Rules
Drop only, never rewrite. Fail open when a hook does not resolve. Log-only mode first, then enforce. One `[Firewall]` config section, per-rule counters.

## Risks to connectivity
Ceilings must be above the largest legitimate packet (join and server rule replies can be large); rate limits must allow server-browser bursts; command allowlists must include every command the game itself handles (the list above is what the decompile showed and may be incomplete).

## Open
Measure legitimate sizes from a log-only build, map netchan fragmentation and the server-list parser.

## Status (2026-12-12)
Stage 2 (rate limits) is built: `proxy_d3d9/src/firewall.cpp`, `firewall_logic.h`, offline test
`tests/firewall_logic_test.cpp`. Log-only by default. Not yet run in game. The command allowlist is not being built:
the server dispatcher passes commands it does not name on to other handlers, so refusing them would break things.
Size ceilings wait for real packet sizes from a log-only session.

Stage 3's class-wide widening of the shared copy primitive's bounds is also built, but as a generic OS-level check
rather than a per-caller one: `matchdatadone_memberjoin_fix.cpp`'s `Hook_CopyPrimitive` now checks, for every caller
OTHER than the three already-fixed findings, that the destination has enough real committed and writable memory
left for the requested length (`VirtualQuery`), clamping only if not. Auditing all ~80+ other callers individually
to derive each one's real destination bound, as originally planned, turned out not to be necessary for a useful
first pass: a region-level check is cheap, needs no per-caller work, and covers the actual failure shape (a write
leaving memory the caller owns) even though it cannot see a smaller overrun that stays inside a bigger region.
Own key, `[Firewall] UnscopedCopyBoundsMode`, same 0/1/2 meaning, log only by default. Not yet run in game.
