# security/tools

## `verify_fixes_against_binaries.py`

Offline, read-only check of the four tracked NSP fixes against the real `iw5sp.exe`/`iw5mp.exe` on disk. It re-derives, straight from the C++ source constants (never hand-copied), that:

- each fix's signature still resolves to exactly one address,
- every return-address offset really sits right after a `CALL rel32`, to the function the fix expects to hook,
- the shared copy primitive and the buffer-resolve function still look like real function entries,
- Finding 1's function still contains the vtable-indirect call through the `+0x10` slot (`ReadP2PPacket`), and the documented function-body size still lands exactly on its real `RET`.

Run it after any game update, and after touching a signature or offset in `security/proxy_d3d9/src/`:

```
pip install capstone
python security/tools/verify_fixes_against_binaries.py
```

It never launches the game and never attaches a debugger — it only reads the two `.exe` files. Exit code 0 means every check passed; 1 means at least one fix's assumption no longer holds and needs a fresh look before trusting it.

Confirmed passing 2026-12-11 against the binaries dated 2026-09-03 (all four findings, both executables).
