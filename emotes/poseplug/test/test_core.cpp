// Offline check of pose_core.hpp: Kyle's body as a fake game skeleton (A-pose bind, turned
// model space). The retargeted pose must put every joint where Unity's own FK puts it.
#include "../src/pose_core.hpp"

#include <cstdio>
#include <cstdlib>

using namespace vip;

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::puts("usage: test_core <clip.vian> <kyle_test.txt>");
        return 2;
    }
    Clip clip;
    std::string err;
    std::wstring wpath(argv[1], argv[1] + std::strlen(argv[1]));
    if (!clip.load(wpath.c_str(), err)) {
        std::printf("FAIL load: %s\n", err.c_str());
        return 1;
    }
    FILE* f = std::fopen(argv[2], "r");
    if (!f)
        return 1;
    int n = 0;
    if (std::fscanf(f, "%d", &n) != 1)
        return 1;
    Skeleton s;
    std::vector<uint32_t> tags(n);
    s.parent.resize(n);
    s.bind_rot.resize(n);
    s.bind_pos.resize(n);
    for (int i = 0; i < n; ++i) {
        Q q;
        V3 t;
        if (std::fscanf(f, "%u %d %f %f %f %f %f %f %f", &tags[i], &s.parent[i], &q.x, &q.y, &q.z, &q.w, &t.x,
                        &t.y, &t.z) != 9)
            return 1;
        s.bind_rot[i] = q;
        s.bind_pos[i] = t;
    }
    s.entry_bone.assign(clip.entries.size(), -1);
    for (size_t e = 0; e < clip.entries.size(); ++e)
        for (int i = 0; i < n; ++i)
            if (tags[i] && tags[i] == clip.entries[e].tag)
                s.entry_bone[e] = i;

    Retarget r;
    if (!r.prepare(clip, s)) {
        std::printf("FAIL prepare: %s\n", r.note.c_str());
        return 1;
    }
    std::printf("mapped %d entries, writing %zu bones, basis (%.3f %.3f %.3f %.3f)\n", r.mapped, r.write.size(),
                r.basis.x, r.basis.y, r.basis.z, r.basis.w);

    int nf = 0;
    if (std::fscanf(f, "%d", &nf) != 1)
        return 1;
    float worst = 0;
    int bad = 0;
    for (int k = 0; k < nf; ++k) {
        int frame = 0;
        if (std::fscanf(f, "%d", &frame) != 1)
            return 1;
        std::vector<V3> expect(n);
        for (int i = 0; i < n; ++i)
            if (std::fscanf(f, "%f %f %f", &expect[i].x, &expect[i].y, &expect[i].z) != 3)
                return 1;
        std::vector<Q> rot;
        std::vector<V3> pel;
        r.evaluate(clip, s, frame / clip.fps, rot, pel);
        // FK with the written locals, bind for the rest
        std::vector<Q> lq = s.bind_rot;
        for (size_t i = 0; i < r.write.size(); ++i)
            lq[r.write[i]] = rot[i];
        std::vector<Q> wq(n);
        std::vector<V3> wp(n);
        for (int i = 0; i < n; ++i) {
            const int p = s.parent[i];
            if (p < 0) {
                wq[i] = lq[i];
                wp[i] = s.bind_pos[i];
            } else {
                wq[i] = qnorm(mul(wq[p], lq[i]));
                wp[i] = wp[p] + rotate(wq[p], s.bind_pos[i]);
            }
        }
        const int hip = r.pelvis;
        float frame_worst = 0;
        int worst_bone = -1;
        for (int i = 0; i < n; ++i) {
            if (tags[i] == joaat("SKEL_Spine1") || s.parent[i] < 0)
                continue;
            const float d = len((wp[i] - wp[hip]) - expect[i]);
            if (d > frame_worst) {
                frame_worst = d;
                worst_bone = i;
            }
        }
        std::printf("frame %2d: worst joint error %.4f m (bone %d)\n", frame, frame_worst, worst_bone);
        if (frame_worst > worst)
            worst = frame_worst;
        if (frame_worst > 0.01f)
            ++bad;
    }
    std::fclose(f);
    std::printf("%s: worst %.4f m over %d frames\n", bad ? "FAIL" : "PASS", worst, nf);
    return bad ? 1 : 0;
}
