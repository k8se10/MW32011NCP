import math
def elf(s):
    h = 0
    for c in s.encode():
        h = ((h << 4) + c) & 0xFFFFFFFF; x = h & 0xF0000000
        if x: h ^= x >> 24
        h &= ~x & 0xFFFFFFFF
    return h
def rdr_id(n): return 0 if n == "SKEL_ROOT" else (elf(n.upper()) % 0xFE8F) + 0x170

def parents(spine_top="SKEL_Spine6", clav_parent="SKEL_Spine6"):
    P = {"SKEL_Pelvis": "SKEL_ROOT", "SKEL_Spine_Root": "SKEL_ROOT", "SKEL_Spine0": "SKEL_Spine_Root"}
    for i in range(1, 7): P[f"SKEL_Spine{i}"] = f"SKEL_Spine{i-1}"
    P["SKEL_Neck0"] = spine_top; P["SKEL_Neck1"] = "SKEL_Neck0"; P["SKEL_Neck2"] = "SKEL_Neck1"; P["SKEL_Head"] = "SKEL_Neck2"
    for s in "LR":
        P[f"SKEL_{s}_Clavicle"] = clav_parent; P[f"SKEL_{s}_UpperArm"] = f"SKEL_{s}_Clavicle"
        P[f"SKEL_{s}_Forearm"] = f"SKEL_{s}_UpperArm"; P[f"SKEL_{s}_Hand"] = f"SKEL_{s}_Forearm"
        for a in range(5):
            prev = f"SKEL_{s}_Hand"
            for b in range(4 if a else 3):
                n = f"SKEL_{s}_Finger{a}{b}"; P[n] = prev; prev = n
        P[f"SKEL_{s}_Thigh"] = "SKEL_Pelvis"; P[f"SKEL_{s}_Calf"] = f"SKEL_{s}_Thigh"
        P[f"SKEL_{s}_Foot"] = f"SKEL_{s}_Calf"; P[f"SKEL_{s}_Toe0"] = f"SKEL_{s}_Foot"
        P[f"PH_{s}_Hand"] = f"SKEL_{s}_Hand"
    return P

def qmul(a, b):
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return (aw*bx + ax*bw + ay*bz - az*by, aw*by - ax*bz + ay*bw + az*bx, aw*bz + ax*by - ay*bx + az*bw, aw*bw - ax*bx - ay*by - az*bz)
def qrot(q, v):
    x, y, z, w = q; vx, vy, vz = v
    tx = 2*(y*vz - z*vy); ty = 2*(z*vx - x*vz); tz = 2*(x*vy - y*vx)
    return (vx + w*tx + y*tz - z*ty, vy + w*ty + z*tx - x*tz, vz + w*tz + x*ty - y*tx)

def world(local, P):
    W = {}
    def get(n):
        if n in W: return W[n]
        l = local.get(n, (0, 0, 0, 1))
        p = P.get(n)
        W[n] = l if p is None else qmul(get(p), l)
        return W[n]
    for n in list(P) + ["SKEL_ROOT"]: get(n)
    return W
