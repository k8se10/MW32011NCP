"""Converts the RDR2 Emote Wheel mod's emotes into VI Emotes pose clips (.vian version 3)
and a Luau catalog.

usage: python -I rdr_to_vian.py <rdr mod folder> <out scripts folder>

Per emote (scripts/lc_emotes/<id>/info.txt + lml/EmoteWheel/<dict>.ycd):
  <out>/vi_emotes/poses/<id>.vian       intro then loop (loop_start = first loop frame)
  <out>/vi_emotes/poses/<id>_move.vian  walking version (emotes with move=)
  <out>/vi_emotes/rdr/<id>/             icon.png, intro.wav, loop.wav (copied)
  <out>/lib/vi_emotes_rdr.luau          the catalog

VIAN 3: "VIAN", u32 3, f32 fps, u32 frames, u32 entries, u32 loop, u32 loop_start, u32 flags
(bit0: offsets in metres), 9 floats body frame (identity here), then per entry
u32 tag, u32 alt_tag, i32 parent_entry, i32 child_entry, u32 flags, f32 dir[3], then per frame
3 offset floats + 4 floats (world rotation, model space x right / y forward / z up) per entry.
Entry flags: mode (bits 0-1) 3 = align the GTA bone's own axis to dir; bit 2 = carries the
body offset (pelvis / spine root).
"""
import math, os, shutil, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rdr_ycd, rdr_skel as S

FPS = 30.0

def joaat(s):
    h = 0
    for ch in s.lower().encode():
        h = (h + ch) & 0xFFFFFFFF; h = (h + (h << 10)) & 0xFFFFFFFF; h ^= h >> 6
    h = (h + (h << 3)) & 0xFFFFFFFF; h ^= h >> 11
    return (h + (h << 15)) & 0xFFFFFFFF

# (RDR2 bone, GTA fallback name or None, preferred child for the bone direction)
BONES = [("SKEL_Pelvis", None, None), ("SKEL_Spine_Root", None, "SKEL_Spine0")]
for i in range(7):
    BONES.append((f"SKEL_Spine{i}", None, f"SKEL_Spine{i + 1}" if i < 6 else "SKEL_Neck0"))
BONES += [("SKEL_Neck0", "SKEL_Neck_1", "SKEL_Neck2"), ("SKEL_Neck2", "SKEL_Neck_2", "SKEL_Head"), ("SKEL_Head", None, None)]
for s in "LR":
    BONES += [(f"SKEL_{s}_Clavicle", None, f"SKEL_{s}_UpperArm"), (f"SKEL_{s}_UpperArm", None, f"SKEL_{s}_Forearm"),
              (f"SKEL_{s}_Forearm", None, f"SKEL_{s}_Hand"), (f"SKEL_{s}_Hand", None, f"SKEL_{s}_Finger20")]
    for a in range(5):
        n = 3 if a == 0 else 4
        for b in range(n):
            BONES.append((f"SKEL_{s}_Finger{a}{b}", None, f"SKEL_{s}_Finger{a}{b + 1}" if b + 1 < n else None))
    BONES += [(f"SKEL_{s}_Thigh", None, f"SKEL_{s}_Calf"), (f"SKEL_{s}_Calf", None, f"SKEL_{s}_Foot"),
              (f"SKEL_{s}_Foot", None, f"SKEL_{s}_Toe0"), (f"SKEL_{s}_Toe0", None, None)]
INDEX = {b[0]: i for i, b in enumerate(BONES)}
PARENTS = S.parents()
OFFSET_BONES = {"SKEL_Pelvis", "SKEL_Spine_Root"}

def entry_parent(name):
    p = PARENTS.get(name)
    while p is not None and p not in INDEX:
        p = PARENTS.get(p)
    return INDEX.get(p, -1) if p else -1

def slerp(a, b, t):
    d = sum(x * y for x, y in zip(a, b))
    if d < 0: b = [-x for x in b]; d = -d
    if d > 0.9995:
        r = [x + (y - x) * t for x, y in zip(a, b)]
    else:
        th = math.acos(d); s = math.sin(th)
        r = [(math.sin((1 - t) * th) * x + math.sin(t * th) * y) / s for x, y in zip(a, b)]
    n = math.sqrt(sum(x * x for x in r)) or 1
    return [x / n for x in r]

def yaw_q(deg):
    h = math.radians(deg) / 2
    return (0.0, 0.0, math.sin(h), math.cos(h))

class Sampler:
    def __init__(s, anim):
        s.a = anim
        s.fps = (anim["frames"] - 1) / anim["duration"] if anim["duration"] > 0 and anim["frames"] > 1 else FPS
        s.rot = {}; s.root_pos = None
        names = {S.rdr_id(n): n for n in list(PARENTS) + ["SKEL_ROOT"]}
        for (b, fmt, tr), vals in zip(anim["tracks"], anim["values"]):
            if b == 0 and tr == 0: s.root_pos = vals
            elif tr == 1 and b in names: s.rot[names[b]] = vals
    def frame_f(s, t):
        return min(max(t * s.fps, 0.0), s.a["frames"] - 1.0)
    def at(s, vals, t):
        f = s.frame_f(t); i = int(f); j = min(i + 1, len(vals) - 1); u = f - i
        return vals[i], vals[j], u
    def pose(s, t):
        loc = {}
        for n, vals in s.rot.items():
            a, b, u = s.at(vals, t); loc[n] = tuple(slerp(a, b, u))
        W = S.world(loc, PARENTS)
        off = (0.0, 0.0, 0.0)
        if s.root_pos:
            a, b, u = s.at(s.root_pos, t); off = tuple(a[k] + (b[k] - a[k]) * u for k in range(3))
        return W, off

def sample_clip(anims, parts, spin=None, spin0=0.0):
    """frames of one clip (its parts one after another) at 30 fps, end exclusive"""
    out = []
    for p in parts:
        smp = Sampler(anims[p["anim"]])
        rate = p["rate"] if p["rate"] > 0 else 1.0
        n = max(1, int(round((p["end"] - p["start"]) * FPS / rate)))
        for k in range(n):
            t = p["start"] + k * rate / FPS
            W, off = smp.pose(t)
            if spin:
                fi = int(round(smp.frame_f(t)))
                q = yaw_q(spin[min(fi, len(spin) - 1)] - spin0)
                W = {n_: S.qmul(q, w) for n_, w in W.items()}
                off = S.qrot(q, off)
            out.append((W, off))
    return out

def write_vian(path, frames, loop_start, loop=True):
    with open(path, "wb") as f:
        f.write(b"VIAN" + struct.pack("<IfIIIII", 3, FPS, len(frames), len(BONES), 1 if loop else 0, loop_start, 1))
        f.write(struct.pack("<9f", 1, 0, 0, 0, 1, 0, 0, 0, 1))
        for name, alt, child in BONES:
            flags = 3 | (4 if name in OFFSET_BONES else 0)
            f.write(struct.pack("<IIiiI3f", joaat(name), joaat(alt) if alt else 0, entry_parent(name),
                                INDEX.get(child, -1) if child else -1, flags, 1.0, 0.0, 0.0))
        buf = bytearray()
        for W, off in frames:
            buf += struct.pack("<3f", *off)
            for name, _, _ in BONES:
                buf += struct.pack("<4f", *W.get(name, (0.0, 0.0, 0.0, 1.0)))
        f.write(buf)

def read_info(path):
    kv = {}
    for line in open(path, encoding="utf-8", errors="replace").read().splitlines():
        if "=" in line:
            k, v = line.split("=", 1); kv[k.strip()] = v.strip()
    return kv

def lua_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'

def main(mod, out):
    emotes_dir = os.path.join(mod, "scripts", "lc_emotes")
    ycd_dir = os.path.join(mod, "lml", "EmoteWheel")
    poses = os.path.join(out, "vi_emotes", "poses"); os.makedirs(poses, exist_ok=True)
    media = os.path.join(out, "vi_emotes", "rdr"); os.makedirs(media, exist_ok=True)
    for fn in os.listdir(emotes_dir):
        if fn.endswith(".png"): shutil.copyfile(os.path.join(emotes_dir, fn), os.path.join(media, fn))
    catalog = []
    for eid in sorted(os.listdir(emotes_dir)):
        info = os.path.join(emotes_dir, eid, "info.txt")
        if not os.path.isfile(info): continue
        kv = read_info(info)
        anims, clips = rdr_ycd.read_ycd(os.path.join(ycd_dir, kv["dict"] + ".ycd"))
        spin = [float(x) for x in kv["spinYaw"].split(",")] if kv.get("spinYaw") else None
        spin0 = spin[0] if spin else 0.0
        intro = sample_clip(anims, clips.get(kv.get("intro", "intro"), []), spin, spin0)
        loop = sample_clip(anims, clips.get(kv.get("loop", "loop"), []), spin, spin0)
        if not loop:
            print("skip (no loop clip)", eid); continue
        # the RDR2 mod plays the intro for introMs (0 = a loop-only emote), then the loop
        intro_ms = int(kv.get("introMs", "0") or 0)
        intro = intro[:max(0, min(len(intro), round(intro_ms * FPS / 1000)))] if intro_ms > 0 else []
        write_vian(os.path.join(poses, eid + ".vian"), intro + loop, len(intro))
        has_move = bool(kv.get("move")) and kv["move"] in clips
        if has_move:
            mv = sample_clip(anims, clips[kv["move"]], spin, spin0)
            write_vian(os.path.join(poses, eid + "_move.vian"), mv, 0)
        dst = os.path.join(media, eid); os.makedirs(dst, exist_ok=True)
        for f in ("icon.png", "intro.wav", "loop.wav"):
            if os.path.isfile(os.path.join(emotes_dir, eid, f)):
                shutil.copyfile(os.path.join(emotes_dir, eid, f), os.path.join(dst, f))
        catalog.append(dict(id=eid, name=kv.get("name", eid), slot=int(kv.get("slot", "999")),
                            intro_s=len(intro) / FPS, loop_s=len(loop) / FPS, loops=kv.get("loops", "1") != "0",
                            move=has_move, move_speed=float(kv.get("moveSpeed", "0") or 0),
                            fwd_only=kv.get("moveForwardOnly", "1") != "0",
                            intro_wav=os.path.isfile(os.path.join(dst, "intro.wav")),
                            loop_wav=os.path.isfile(os.path.join(dst, "loop.wav"))))
        print(f"{eid}: intro {len(intro)} + loop {len(loop)} frames" + (" + move" if has_move else ""))
    catalog.sort(key=lambda e: (e["slot"], e["name"].lower()))
    lines = ["-- Generated by rdr_to_vian.py from the RDR2 Emote Wheel mod: one entry per emote, in wheel order.",
             "-- pose = scripts/vi_emotes/poses/<id>.vian (the vi-emotes-pose plugin), media = scripts/vi_emotes/rdr/<id>/",
             "return {"]
    for e in catalog:
        lines.append("    { " + ", ".join([
            f"id = {lua_str(e['id'])}", f"label = {lua_str(e['name'])}",
            f"intro_s = {e['intro_s']:.3f}", f"loop_s = {e['loop_s']:.3f}",
            f"loops = {'true' if e['loops'] else 'false'}",
            f"move = {'true' if e['move'] else 'false'}", f"move_speed = {e['move_speed']:.3f}",
            f"forward_only = {'true' if e['fwd_only'] else 'false'}",
            f"intro_wav = {'true' if e['intro_wav'] else 'false'}", f"loop_wav = {'true' if e['loop_wav'] else 'false'}",
        ]) + " },")
    lines.append("}")
    os.makedirs(os.path.join(out, "lib"), exist_ok=True)
    with open(os.path.join(out, "lib", "vi_emotes_rdr.luau"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(len(catalog), "emotes")

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
