#!/usr/bin/env python3
"""Offline check of the NSP fixes against the game executables on disk (read-only, no game launch, no debugger).

Run it after every game update, and after touching a signature or offset in security/proxy_d3d9/src:

    python security/tools/verify_fixes_against_binaries.py [game_dir]

For each fix it re-derives, from the CURRENT iw5sp.exe / iw5mp.exe bytes:
  * every signature resolves to exactly one place,
  * every return-address offset lands right after a `CALL rel32` (E8),
  * that call's target is the function the fix hooks (copy primitive / buffer resolve),
  * the hooked functions begin like real function entries,
  * Finding 1's function really contains the indirect call through vtable slot +0x10 (ReadP2PPacket).
The constants are parsed straight out of the C++ sources, so this cannot drift from what the DLL does.
Exit code 0 = all checks pass, 1 = at least one failed.
"""
import re
import struct
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parents[1] / "proxy_d3d9" / "src"
GAME = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(r"D:\SteamLibrary\steamapps\common\Call of Duty Modern Warfare 3")
failures = 0


def check(ok, msg):
    global failures
    print(("  PASS  " if ok else "  FAIL  ") + msg)
    if not ok:
        failures += 1
    return ok


class PE:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        d = self.data
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        assert d[pe:pe + 4] == b"PE\0\0", "not a PE file"
        self.machine = struct.unpack_from("<H", d, pe + 4)[0]
        nsec = struct.unpack_from("<H", d, pe + 6)[0]
        opt_size = struct.unpack_from("<H", d, pe + 20)[0]
        opt = pe + 24
        self.image_base = struct.unpack_from("<Q", d, opt + 24)[0]
        sec = opt + opt_size
        self.sections = []
        for i in range(nsec):
            o = sec + 40 * i
            name = d[o:o + 8].rstrip(b"\0").decode("latin1")
            vsize, rva, rsize, raw, _, _, _, _, chars = struct.unpack_from("<IIIIIIHHI", d, o + 8)
            self.sections.append((name, rva, vsize, raw, rsize, chars))

    def va_to_off(self, va):
        rva = va - self.image_base
        for name, srva, vsize, raw, rsize, chars in self.sections:
            if srva <= rva < srva + max(vsize, rsize):
                off = raw + (rva - srva)
                return off if off < len(self.data) else None
        return None

    def is_exec(self, va):
        rva = va - self.image_base
        return any(s[1] <= rva < s[1] + s[2] and s[5] & 0x20000000 for s in self.sections)

    def find(self, pattern):
        toks = pattern.split()
        rx = b"".join(b"." if t == "??" else re.escape(bytes([int(t, 16)])) for t in toks)
        out = []
        for name, srva, vsize, raw, rsize, chars in self.sections:
            for m in re.finditer(rx, self.data[raw:raw + rsize], re.S):
                out.append(self.image_base + srva + m.start())
        return out

    def read(self, va, n):
        off = self.va_to_off(va)
        return self.data[off:off + n] if off is not None else b""


def parse_sources():
    txt = {p.name: p.read_text(encoding="utf-8", errors="replace") for p in SRC.glob("*.cpp")}
    sigs = {}
    for t in txt.values():
        for m in re.finditer(r"constexpr char (k\w+Signature)\[\]\s*=\s*((?:\s*\"[^\"]*\")+);", t):
            sigs[m.group(1)] = "".join(re.findall(r"\"([^\"]*)\"", m.group(2))).strip()
    mp = txt["matchdatadone_memberjoin_fix.cpp"]
    ghidra = {m.group(1): int(m.group(2), 16) for m in re.finditer(r"constexpr uintptr_t (k\w+GhidraAddr)\s*=\s*(0x[0-9a-fA-F]+)", mp)}
    offs = {m.group(1): int(m.group(2), 16) - ghidra[m.group(3)]
            for m in re.finditer(r"constexpr ptrdiff_t (k\w+Offset)\s*=\s*(0x[0-9a-fA-F]+)\s*-\s*(k\w+GhidraAddr)", mp)}
    for m in re.finditer(r"constexpr ptrdiff_t (k\w+Offset\w*)\s*=\s*(k\w+GhidraAddr)\s*-\s*(k\w+GhidraAddr)", mp):
        offs[m.group(1)] = ghidra[m.group(2)] - ghidra[m.group(3)]
    p2p = txt["p2p_fix.cpp"]
    body = int(re.search(r"kP2PFuncBodySize\s*=\s*(0x[0-9a-fA-F]+)", p2p).group(1), 16)
    return sigs, offs, body


def unique(pe, name, sig):
    hits = pe.find(sig)
    check(len(hits) == 1, f"{name}: signature matches exactly once ({len(hits)} found)")
    return hits[0] if len(hits) == 1 else None


def call_target(pe, ret):
    b = pe.read(ret - 5, 5)
    if len(b) != 5 or b[0] != 0xE8:
        return None
    return ret + struct.unpack("<i", b[1:])[0]


def prologue_ok(pe, va):
    b = pe.read(va, 8)
    return len(b) == 8 and pe.is_exec(va) and b not in (b"\xcc" * 8, b"\0" * 8)


def verify_mp(path):
    print(f"\n== iw5mp.exe ({path}) ==")
    pe = PE(path)
    check(pe.machine == 0x8664, "binary is x64")
    sigs, offs, _ = parse_sources()
    md = unique(pe, "matchdatadone", sigs["kMatchdatadoneSignature"])
    mj = unique(pe, "memberjoin", sigs["kMemberjoinSignature"])
    fr = unique(pe, "fragment-reassembly", sigs["kFragmentReassemblySignature"])
    prim = None
    if md:
        prim = md + offs["kCopyPrimitiveOffsetFromMatchdatadone"]
    if fr:
        prim2 = fr + offs["kCopyPrimitiveOffsetFromFragmentReassembly"]
        check(prim is None or prim == prim2, "copy primitive derived from both anchors agrees")
        prim = prim or prim2
    check(prim is not None and prologue_ok(pe, prim), f"shared copy primitive @ {prim and hex(prim)} starts like a function")
    resolve = fr + offs["kBufferResolveOffsetFromFragmentReassembly"] if fr else None
    if resolve:
        check(prologue_ok(pe, resolve), f"buffer-resolve function @ {hex(resolve)} starts like a function")
    sites = []
    if md:
        sites.append(("Finding 2 (matchdatadone)", md + offs["kMatchdatadoneVulnCallReturnOffset"], prim))
    if mj:
        sites.append(("Finding 3 (memberjoin)", mj + offs["kMemberjoinVulnCallReturnOffset"], prim))
    if fr:
        sites.append(("Finding 4 copy call", fr + offs["kFragmentReassemblyVulnCallReturnOffset"], prim))
        sites.append(("Finding 4 resolve call", fr + offs["kFragmentReassemblyResolveCallReturnOffset"], resolve))
    for name, ret, want in sites:
        got = call_target(pe, ret)
        check(got is not None and got == want,
              f"{name}: return address {hex(ret)} follows `CALL rel32` to {hex(got) if got else 'n/a'} (expected {hex(want) if want else 'n/a'})")


def verify_sp(path):
    print(f"\n== iw5sp.exe ({path}) ==")
    pe = PE(path)
    check(pe.machine == 0x8664, "binary is x64")
    sigs, _, body = parse_sources()
    fn = unique(pe, "P2P function", sigs["kP2PFuncSignature"])
    if not fn:
        return
    # Documented body range is HALF-OPEN [fn, fn+body) and deliberately excludes the trailing RET itself
    # (confirmed live below), so disassemble a little past it rather than slicing exactly at `body`.
    code = pe.read(fn, body + 16)

    # The real call isn't a flat `FF 50 10`: the vtable pointer is loaded into a register first
    # (`mov rX, [rY+0x10]`), then called indirectly (`call rX`). Match that two-instruction shape via
    # capstone instead of a raw byte pattern, which is what the original fix's own comment describes
    # ("ReadP2PPacket (vtable slot at interface+0x10)") but the C++ source never re-derives mechanically.
    try:
        import capstone
        md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
        md.detail = True
        insns = list(md.disasm(code, fn))  # a little past `body` too, so the trailing RET itself is included
        loaded_from_0x10 = set()
        vtable_calls = 0
        for i in insns:
            if i.address - fn >= body:
                break
            if i.mnemonic == "mov" and i.op_str.endswith("+ 0x10]") and i.operands[0].type == capstone.x86.X86_OP_REG:
                loaded_from_0x10.add(i.reg_name(i.operands[0].reg))
            if i.mnemonic == "call" and i.op_str in loaded_from_0x10:
                vtable_calls += 1
        check(vtable_calls >= 1, f"function contains {vtable_calls} indirect call(s) through a register loaded from [reg+0x10] (ReadP2PPacket's vtable slot)")
        ret_at_body_end = next((i for i in insns if i.address == fn + body and i.mnemonic == "ret"), None)
        nearby_ret = next((i for i in insns if i.mnemonic == "ret"), None)
        check(ret_at_body_end is not None,
              f"the documented body size 0x{body:X} lands exactly on the function's real RET "
              f"({'nearest RET at +' + hex(nearby_ret.address - fn) if nearby_ret else 'no RET found nearby'})")
    except ImportError:
        check(False, "capstone not installed -- cannot verify the indirect-call shape or the real RET position (pip install capstone)")


if __name__ == "__main__":
    for exe, fn in (("iw5sp.exe", verify_sp), ("iw5mp.exe", verify_mp)):
        p = GAME / exe
        if p.exists():
            fn(p)
        else:
            check(False, f"{exe} not found in {GAME}")
    print("\nALL CHECKS PASSED" if not failures else f"\n{failures} CHECK(S) FAILED")
    sys.exit(1 if failures else 0)
