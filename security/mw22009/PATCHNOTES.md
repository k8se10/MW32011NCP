# Patch Notes — MW22009

Findings and fixes for the MW2 (2009) netcode audit. See `re_notes/vulnerability_research.md`
for the full investigation trail.

---

## Unreleased

### Documentation
1. **Checked Activision's own claim, and three of four tracked bug classes, against the real
   current `iw4mp.exe` binary.** Activision's 2026-09-05 "all known vulnerabilities" statement names
   no CVEs and gives no technical detail. Decompiled the real Steam-Auth, `joinParty`, and
   `memberJoin` receiving handlers directly: all three have correct bounds checks in the current
   build. See `re_notes/vulnerability_research.md`.
2. **Traced the 4th tracked class (Huffman/compressed-message decompression overflow, the one bug
   class with a CVE naming MW2 directly) end to end via structural RE (no string anchor exists for
   it).** The real server-receive path (a connecting client's packet) has a correctly-implemented
   reliable-sequence/ack window guard, unlike MW3's broken equivalents in the same bug class. One
   unclamped "warn but don't enforce" length check was found on the opposite direction (client
   parsing a server message) but traced to be very likely unreachable in practice — neither real
   caller ever inflates the message size past a single real UDP packet's limit. See
   `re_notes/vulnerability_research.md`.
3. **Checked `iw4sp.exe` (confirmed x64) and exhausted MW3's own `iw5mp.exe` candidate list for a
   twin of the Huffman-class finding above.** `iw4sp.exe` has no `steamAuth`/`memberJoin`/
   `getchallenge`/`ihear`/`icanthear` strings at all (a smaller surface than MP, same as MW3's
   `iw5sp.exe`); its own `joinParty` receiving handler only ever copies fixed, compile-time command
   text into a correctly-bounded per-party queue, never attacker data. All 13 of `iw5mp.exe`'s
   remaining `0x20000`-using functions are SEND-side message-building — no twin of the MW2 finding
   exists there. No fragment-reassembly mechanism distinct from what's already been traced was
   found in either MW2 binary after two separate structural leads. See
   `re_notes/vulnerability_research.md`.
4. **Closed the last open avenue (`iw4sp.exe`'s "coop-connect chain") and concluded the audit: no
   fix to make.** That chain turned out to be client-side console-command registration, not a
   network receive path. Re-checked the two real receive-side branches it pointed back at
   (`"coopDis"`, `"coopLoaded"`, both inside the dispatcher already found): a correctly-bounded
   `MSG_ReadStringLine`-equivalent plus a bounded `strncpy` into a global whose real size (inferred
   from the gap to the next distinct global, `+0x105`) matches what the copy assumes; the other is
   a hardcoded native-array bound, not attacker-influenced. Both safe. **No concrete vulnerability
   survived this audit — per direct instruction, NSP's scope does not expand to MW2.** This remains
   a static, call-chain-driven investigation, not an exhaustive byte-for-byte audit, and no live
   testing was done. See `re_notes/vulnerability_research.md`.
5. **The user's own separate research reports Activision's "MW2 is fixed" claim holds.** The user's
   own words, not independent third-party corroboration and not a re-check performed by this
   project's own tooling -- it agrees with this audit's own negative findings either way. Also
   raises a real, unresolved question: both games were updated the same day (2026-09-03), MW3's own
   update included substantial real engineering work, yet MW3's tracked netcode bugs survived it
   unfixed while MW2's equivalents did not. Not something this project can explain, but relevant
   context for why NSP's own MW3-side work continues to matter. See
   `re_notes/vulnerability_research.md`.
