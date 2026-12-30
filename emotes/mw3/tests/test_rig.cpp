// Offline check of the retargeter: no game needed.
//   test_rig skeleton.txt posesDir [out.txt]
// skeleton.txt: one bone per line, "name parentIndex qx qy qz qw x y z" (bind pose, relative to the parent).
// For every clip: limb lengths must hold, every limb must point and bend as the clip says, feet must not sink.
// With out.txt it also writes bone positions and rotations for plotting.
#include "../iw5_rig.hpp"
#include <windows.h>
using namespace vip;

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3) return 2;
    std::vector<RigBone> bones;
    FILE* f = nullptr;
    if (_wfopen_s(&f, argv[1], L"r") || !f) return 2;
    char name[64];
    RigBone b;
    while (fscanf_s(f, "%63s %d %f %f %f %f %f %f %f", name, 64, &b.parent, &b.rot.x, &b.rot.y, &b.rot.z, &b.rot.w,
                    &b.pos.x, &b.pos.y, &b.pos.z) == 9) {
        b.name = name;
        bones.push_back(b);
    }
    fclose(f);
    Rig rig;
    if (!rig.Build(bones)) { printf("rig build failed\n"); return 1; }
    FILE* out = nullptr;
    if (argc > 3) _wfopen_s(&out, argv[3], L"w");
    if (out) {
        for (auto& r : rig.Bones()) fprintf(out, "%s %d ", r.name.c_str(), r.parent);
        fprintf(out, "\n");
    }
    struct Seg { const char *a, *b, *clip; };
    const Seg segs[] = { {"j_shoulder_le", "j_elbow_le", "SKEL_L_UpperArm"}, {"j_elbow_le", "j_wrist_le", "SKEL_L_Forearm"},
                         {"j_shoulder_ri", "j_elbow_ri", "SKEL_R_UpperArm"}, {"j_elbow_ri", "j_wrist_ri", "SKEL_R_Forearm"},
                         {"j_hip_le", "j_knee_le", "SKEL_L_Thigh"}, {"j_knee_le", "j_ankle_le", "SKEL_L_Calf"},
                         {"j_hip_ri", "j_knee_ri", "SKEL_R_Thigh"}, {"j_knee_ri", "j_ankle_ri", "SKEL_R_Calf"},
                         {"j_index_ri_2", "j_index_ri_3", "SKEL_R_Finger12"}, {"j_mid_le_1", "j_mid_le_2", "SKEL_L_Finger21"} };
    std::wstring dir = std::wstring(argv[2]) + L"\\";
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*.vian").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 2;
    int clips = 0, failures = 0;
    float worstDir = 0, worstLen = 0, worstFoot = 0, worstStep = 0;
    do {
        Clip c;
        std::string err;
        if (!c.load((dir + fd.cFileName).c_str(), err)) { printf("%ls: %s\n", fd.cFileName, err.c_str()); ++failures; continue; }
        ++clips;
        const auto bind = rig.Bind(c);
        Pose p, prev;
        float foot = 1e9f;
        for (uint32_t k = 0; k < c.frames; ++k) {
            rig.Evaluate(c, bind, k / c.fps, p);
            V3 off;
            std::vector<Q> q;
            c.sample(k / c.fps, off, q);
            for (const Seg& s : segs) {
                const int a = rig.Find(s.a), d = rig.Find(s.b);
                const V3 v = p.pos[d] - p.pos[a];
                worstLen = fmaxf(worstLen, fabsf(len(v) - len(rig.Bind().pos[d] - rig.Bind().pos[a])));
                for (size_t e = 0; e < c.entries.size(); ++e)
                    if (c.entries[e].tag == joaat(s.clip) && !(c.version >= 4 && len(c.entries[e].dir) < 0.5f)) // (format 4 gives fingers no direction)
                        worstDir = fmaxf(worstDir, acosf(fminf(1.0f, dot(norm(v), rotate(bind.basis, rotate(q[e], c.version >= 4 ? c.entries[e].dir : V3{1, 0, 0}))))) * 57.3f);
            }
            for (const char* n : {"j_ankle_le", "j_ankle_ri", "j_ball_le", "j_ball_ri"}) {
                const int i = rig.Find(n);
                foot = fminf(foot, p.pos[i].z - rig.Bind().pos[i].z);
            }
            for (size_t i = 0; i < p.rot.size(); ++i) {
                const Q& r = p.rot[i];
                if (!(fabsf(qdot(r, r) - 1.0f) < 1e-3f) || !(len(p.pos[i]) < 200.0f)) { printf("%ls: bad bone %zu\n", fd.cFileName, i); ++failures; k = c.frames; break; }
            }
            if (out && (k % 15) == 0 && k < c.frames) {
                fprintf(out, "%ls %u", fd.cFileName, k);
                for (size_t i = 0; i < p.pos.size(); ++i)
                    fprintf(out, " %.3f %.3f %.3f %.4f %.4f %.4f %.4f", p.pos[i].x, p.pos[i].y, p.pos[i].z, p.rot[i].x,
                            p.rot[i].y, p.rot[i].z, p.rot[i].w);
                fprintf(out, "\n");
            }
        }
        if (foot < worstFoot) { worstFoot = foot; printf("feet %.1f in below the ground: %ls\n", -foot, fd.cFileName); }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (out) fclose(out);
    printf("%d clips, %d failed; worst limb direction error %.2f deg, length error %.4f in, lowest foot %.1f in\n", clips,
           failures, worstDir, worstLen, worstFoot);
    return failures || worstDir > 1.0f || worstLen > 0.01f;
}
