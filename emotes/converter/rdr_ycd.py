"""Reader for Red Dead Redemption 2 clip dictionaries (.ycd, RSC8 version 58).
Layout facts cross-checked with CodeWalker (GTA V) and Two-Play/openRAGE (RDR2 offsets)."""
import struct, zlib, math

def load(path):
    d = open(path, "rb").read()
    magic, ver, sysf, gfxf = struct.unpack_from("<4sIII", d)
    assert magic == b"RSC8" and ver == 58, (magic, ver)
    return zlib.decompress(d[16:], -15)

class Res:
    def __init__(s, d): s.d = d
    def off(s, p):
        assert p >> 28 == 5, hex(p); return p & 0x0FFFFFFF
    def u8(s, o): return s.d[o]
    def u16(s, o): return struct.unpack_from("<H", s.d, o)[0]
    def u32(s, o): return struct.unpack_from("<I", s.d, o)[0]
    def u64(s, o): return struct.unpack_from("<Q", s.d, o)[0]
    def f32(s, o): return struct.unpack_from("<f", s.d, o)[0]
    def ptr(s, o):
        v = s.u64(o); return s.off(v) if v else 0
    def cstr(s, o):
        e = s.d.index(b"\0", o); return s.d[o:e].decode("latin-1")

def bits(data, start, n):
    if n == 0: return 0
    b0 = start >> 3; chunk = int.from_bytes(data[b0:b0 + 9].ljust(9, b"\0"), "little")
    return (chunk >> (start & 7)) & ((1 << n) - 1)

def map_objects(r, buckets, count):
    out = []
    for b in range(count):
        e = r.ptr(buckets + 8 * b)
        while e:
            o = r.ptr(e + 8)
            if o: out.append(o)
            e = r.ptr(e + 0x10)
    return out

# ---- channels --------------------------------------------------------------
class Ch:
    def __init__(s, kind): s.kind = kind; s.bit = 0; s.fbits = 0
    def val(s, data, f, fstart):
        k = s.kind
        if k == 2: return s.v
        if k == 3: return struct.unpack("<f", struct.pack("<I", bits(data, fstart + s.bit, 32)))[0]
        if k == 4: return bits(data, fstart + s.bit, s.fbits) * s.q + s.o
        if k == 5:
            i = bits(data, fstart + s.bit, s.fbits); return s.table[i] if i < len(s.table) else 0.0
        if k in (6, 9, 10): return s.vals[min(f, len(s.vals) - 1)]
        return 0.0

def linear_float(data, base, frames, counts, q, o):
    c1, c2, c3 = counts & 0xFF, (counts >> 8) & 0xFF, (counts >> 16) & 0xFF
    chunks = max(1, -(-frames // 64)); deltas = base + chunks * (c1 + c2); out = []
    for ch in range(chunks):
        pos = deltas + bits(data, base + ch * c1, min(c1, 32))
        value = bits(data, base + chunks * c1 + ch * c2, min(c2, 32)); inc = 0
        for k in range(min(64, frames - ch * 64)):
            if k:
                delta = bits(data, pos, c3); pos += c3; z = 0
                while bits(data, pos, 1) == 0 and z < 32: z += 1; pos += 1
                pos += 1; delta |= z << c3
                if delta:
                    if bits(data, pos, 1): delta = -delta
                    pos += 1
                inc += delta; value += inc
            out.append(value * q + o)
    return out

def chunk_starts(data, base, frames, counts, q, o):
    # RDR2 kind 9: only the per-64-frame start values are known; interpolate between them.
    c1, c2 = counts & 0xFF, (counts >> 8) & 0xFF
    chunks = max(1, -(-frames // 64))
    st = [bits(data, base + chunks * c1 + i * c2, min(c2, 32)) * q + o for i in range(chunks)]
    out = []
    for f in range(frames):
        i, k = divmod(f, 64)
        a = st[i]; b = st[i + 1] if i + 1 < len(st) else a
        out.append(a + (b - a) * (k / 64.0))
    return out

def read_channel(kind, data, pos, frames):
    c = Ch(kind)
    if kind in (0, 1):
        v = struct.unpack_from("<3f", data, pos); pos += 12
        c.v = v if kind == 1 else (*v, math.sqrt(max(0.0, 1 - sum(x * x for x in v))))
    elif kind == 2: c.v = struct.unpack_from("<f", data, pos)[0]; pos += 4
    elif kind == 3: c.fbits = 32
    elif kind == 4:
        n, c.q, c.o = struct.unpack_from("<Iff", data, pos); pos += 12; c.fbits = min(n, 32)
    elif kind == 5:
        fb, vb, ni, q, o = struct.unpack_from("<IIIff", data, pos); pos += 20
        c.fbits = min(fb, 32); vb = max(1, min(vb, 32))
        cnt = min((ni * 32) // vb, (1 << min(fb, 20)) - 1)
        c.table = [bits(data, pos * 8 + i * vb, vb) * q + o for i in range(cnt)]
        pos += ni * 4
    elif kind in (6, 9):
        start = pos; ni, counts, q, o = struct.unpack_from("<IIff", data, pos); pos += 16
        fn = chunk_starts if kind == 9 else linear_float
        c.vals = fn(data, pos * 8, frames, counts, q, o)
        pos = start + max(ni * 4, 16)
    elif kind in (7, 8): pass
    else: raise ValueError(f"channel kind {kind}")
    return c, pos

KINDS = 10
def read_block(r, p, ntracks):
    dlen = r.u32(p + 4); foff = r.u32(p + 0xC); frames = r.u16(p + 0x16); flen = r.u16(p + 0x18)
    data = r.d[p + 0x20:p + 0x20 + dlen]
    lst = foff + flen * frames; item = lst + KINDS * 2; pos = 0; fbit = 0
    slots = {}
    for kind in range(KINDS):
        n = struct.unpack_from("<H", data, lst + 2 * kind)[0]
        for _ in range(n):
            raw = struct.unpack_from("<H", data, item)[0]; item += 2
            c, pos = read_channel(kind, data, pos, frames)
            c.bit = fbit; fbit += c.fbits
            seq, slot = raw >> 2, raw & 3
            if kind in (7, 8): slot = 3 if kind == 7 else 4
            slots.setdefault(seq, {})[slot] = c
        if n % 4: item += (4 - n % 4) * 2
    out = [[None] * frames for _ in range(ntracks)]
    for seq, sl in slots.items():
        if seq >= ntracks: continue
        explicit = all(i in sl and sl[i].kind in (2, 3, 4, 5, 6, 9, 10) for i in range(4))
        cached = (not explicit) and any(c.kind in (7, 8) for c in sl.values())
        for f in range(frames):
            fs = (foff + flen * f) * 8
            if cached:
                x, y, z = (sl[i].val(data, f, fs) if i in sl else 0.0 for i in range(3))
                w = math.sqrt(max(0.0, 1 - x * x - y * y - z * z)); n = math.sqrt(x*x+y*y+z*z+w*w) or 1
                v = [x / n, y / n, z / n, w / n]
            else:
                v = [0.0, 0.0, 0.0, 1.0]; k = 0
                for i in sorted(sl):
                    c = sl[i]
                    if k >= 4: break
                    if c.kind == 0: v = list(c.v); k = 4
                    elif c.kind == 1: v[k:k + 3] = c.v; v = v[:4]; k += 3
                    elif c.kind in (7, 8): continue
                    else: v[k] = c.val(data, f, fs); k += 1
            out[seq][f] = v
    return frames, out

def read_animation(r, a):
    frames = r.u16(a + 0x24); fpb = r.u16(a + 0x26); dur = r.f32(a + 0x28)
    seqp = r.ptr(a + 0x50); nseq = r.u16(a + 0x58); trp = r.ptr(a + 0x60); ntr = r.u16(a + 0x68)
    tracks = []
    for i in range(ntr):
        v = r.u32(trp + 4 * i); tracks.append((v & 0xFFFF, (v >> 16) & 0xFF, v >> 24))
    values = [[] for _ in tracks]
    for b in range(nseq):
        _, vals = read_block(r, r.ptr(seqp + 8 * b), len(tracks))
        for t in range(len(tracks)): values[t].extend(vals[t])
    for t in range(len(tracks)): values[t] = values[t][:frames]
    return dict(frames=frames, duration=dur, tracks=tracks, values=values)

def read_ycd(path):
    r = Res(load(path))
    anims = {}
    dicts = r.ptr(0x70); nd = r.u16(0x78)
    for i in range(nd):
        dct = r.ptr(dicts + 16 * i)
        if not dct: continue
        for a in map_objects(r, r.ptr(dct + 0x48), r.u16(dct + 0x50)):
            if a not in anims: anims[a] = read_animation(r, a)
    clips = {}
    for c in map_objects(r, r.ptr(0x48), r.u16(0x50)):
        np_ = r.ptr(c + 0x28); name = r.cstr(np_) if np_ else ""
        name = name.removeprefix("pack:/").removesuffix(".clip")
        def layer(at):
            ap = r.ptr(at)
            if ap not in anims: return None
            return dict(anim=ap, start=r.f32(at + 0x28), end=r.f32(at + 0x2C), rate=r.f32(at + 0x30))
        parts = []
        if r.u32(c + 0x20) == 1:
            l = layer(c + 0x68); parts = [l] if l else []
        else:
            lp = r.ptr(c + 0x68); n = r.u16(c + 0x70)
            for i in range(n):
                pp = lp + 0x18 * i; ly = r.ptr(pp)
                if ly and r.u16(pp + 8):
                    l = layer(ly)
                    if l: parts.append(l)
        clips[name] = parts
    return anims, clips
