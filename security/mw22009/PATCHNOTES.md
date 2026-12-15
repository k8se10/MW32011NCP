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
   found in either MW2 binary after two separate structural leads. Not a clean bill of health —
   this is a static, call-chain-driven investigation, not an exhaustive audit, and
   `iw4sp.exe`'s own coop-connect/handshake chain remains unchecked. See
   `re_notes/vulnerability_research.md`.
