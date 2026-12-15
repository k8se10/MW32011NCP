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
   build. The one bug class with a CVE specifically naming MW2 (the Huffman/compressed-message
   decompression overflow) has no string anchor in the binary and is not yet checked — same
   structural-RE gap already open on the MW3 side. See `re_notes/vulnerability_research.md`.
