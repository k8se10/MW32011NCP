// rt_sunshadow_patch.cpp -- see rt_sunshadow_patch.h.
#include "rt_sunshadow_patch.h"
#include <cstring>

namespace RtSunShadow {
namespace {

constexpr uint32_t kVersionPs30 = 0xFFFF0300u;
constexpr uint32_t kOpComment = 0xFFFE, kOpEnd = 0xFFFF, kOpDcl = 31, kOpDef = 81, kOpDefI = 82, kOpDefB = 83;
constexpr uint32_t kOpAdd = 2, kOpMul = 5, kOpRcp = 6, kOpDp3 = 8, kOpTexld = 66, kOpTexldl = 95;
constexpr uint32_t kRegTemp = 0, kRegInput = 1, kRegSampler = 10, kRegConst = 2;
constexpr uint32_t kUsageTexcoord = 5;

inline uint32_t RegType(uint32_t tok) { return ((tok >> 28) & 0x7u) | ((tok >> 8) & 0x18u); }
inline uint32_t RegNum(uint32_t tok) { return tok & 0x7FFu; }
inline uint32_t MakeReg(uint32_t type, uint32_t num) { return 0x80000000u | ((type & 7u) << 28) | ((type & 0x18u) << 8) | (num & 0x7FFu); }

// Instruction length in dwords including the opcode token; comments carry a 15-bit dword count instead.
inline size_t InstrLength(uint32_t tok)
{
    const uint32_t op = tok & 0xFFFFu;
    if (op == kOpComment) return 1 + ((tok >> 16) & 0x7FFFu);
    if (op == kOpEnd) return 1;
    return 1 + ((tok >> 24) & 0xFu);
}

// True if the CTAB comment (or any comment) mentions the sun shadow sampler.
bool MentionsSunSampler(const uint32_t* t, size_t n)
{
    static const char kName[] = "shadowmapSamplerSun";
    size_t i = 1;
    while (i < n) {
        const uint32_t tok = t[i];
        const uint32_t op = tok & 0xFFFFu;
        if (op == kOpEnd) break;
        const size_t len = InstrLength(tok);
        if (i + len > n) return false;
        if (op == kOpComment && len > 2) {
            const char* p = reinterpret_cast<const char*>(&t[i + 1]);
            const size_t bytes = (len - 1) * 4;
            for (size_t b = 0; b + sizeof(kName) - 1 <= bytes; ++b)
                if (std::memcmp(p + b, kName, sizeof(kName) - 1) == 0) return true;
        }
        i += len;
    }
    return false;
}

} // namespace

bool IsSunShadowShader(const uint32_t* t, size_t n)
{
    if (!t || n < 4 || t[0] != kVersionPs30) return false;
    if (!MentionsSunSampler(t, n)) return false;
    bool hasDcl5 = false, hasTexldl5 = false;
    size_t i = 1;
    while (i < n) {
        const uint32_t tok = t[i];
        const uint32_t op = tok & 0xFFFFu;
        if (op == kOpEnd) break;
        const size_t len = InstrLength(tok);
        if (i + len > n) return false;
        if (op == kOpDcl && len == 3 && RegType(t[i + 2]) == kRegSampler && RegNum(t[i + 2]) == 5) hasDcl5 = true;
        if (op == kOpTexldl && len == 4 && RegType(t[i + 3]) == kRegSampler && RegNum(t[i + 3]) == 5) hasTexldl5 = true;
        i += len;
    }
    return hasDcl5 && hasTexldl5;
}

bool PatchSunShadowShader(const uint32_t* t, size_t n, int constBase, std::vector<uint32_t>& out)
{
    if (constBase < 0 || constBase + 2 > 223 || !IsSunShadowShader(t, n)) return false;

    // Pass 1: highest temp register used, where the first real instruction starts, and which input register carries
    // the sun coordinate (the varying declared dcl_texcoord4 with xyz).
    int maxTemp = -1;
    int sunReg = -1;
    size_t firstReal = 0;
    size_t i = 1;
    while (i < n) {
        const uint32_t tok = t[i];
        const uint32_t op = tok & 0xFFFFu;
        if (op == kOpEnd) break;
        const size_t len = InstrLength(tok);
        if (i + len > n) return false;
        if (op == kOpDcl && len == 3 && (t[i + 1] & 0x1Fu) == kUsageTexcoord && ((t[i + 1] >> 16) & 0xFu) == 4u &&
            RegType(t[i + 2]) == kRegInput && ((t[i + 2] >> 16) & 0xFu) == 0x7u)
            sunReg = static_cast<int>(RegNum(t[i + 2]));
        if (op != kOpComment) {
            const bool header = (op == kOpDcl || op == kOpDef || op == kOpDefI || op == kOpDefB);
            if (!header && !firstReal) firstReal = i;
            // Parameter tokens: everything after the opcode, except a def's immediates (everything after its dst).
            const size_t paramEnd = (op == kOpDef || op == kOpDefI || op == kOpDefB) ? i + 2 : i + len;
            const size_t paramStart = (op == kOpDcl) ? i + 2 : i + 1; // skip dcl's usage token
            for (size_t p = paramStart; p < paramEnd; ++p) {
                if ((t[p] & 0x80000000u) && RegType(t[p]) == kRegTemp) {
                    const int r = static_cast<int>(RegNum(t[p]));
                    if (r > maxTemp) maxTemp = r;
                }
            }
        }
        i += len;
    }
    if (!firstReal || sunReg < 0) return false;
    const int temp = maxTemp + 1;
    if (temp > 31) return false;

    const uint32_t T = static_cast<uint32_t>(temp);
    const uint32_t cA = static_cast<uint32_t>(constBase), cB = cA + 1, cC = cA + 2;
    const uint32_t src = MakeReg(kRegInput, static_cast<uint32_t>(sunReg)) | (0xE4u << 16);
    auto temp_sw = [&](uint32_t swz) { return MakeReg(kRegTemp, T) | (swz << 16); };
    auto cst = [&](uint32_t reg, uint32_t swz) { return MakeReg(kRegConst, reg) | (swz << 16); };

    out.clear();
    out.reserve(n + 32);
    // Everything before the first real instruction (version, comments, defs, dcls), then our additions.
    out.insert(out.end(), t, t + firstReal);
    // Reproject: the sun coordinate s (v<sunReg>.xyz) -> screen position in the view the visibility was traced for.
    //   num_x = dot3(s, cA) + cA.w ; num_y = dot3(s, cB) + cB.w ; w = dot3(s, cC) + cC.w ; uv = num.xy / w
    // (the three constants are built on the CPU from the sun matrix and the trace camera, rt_sunshadow_x64.cpp).
    auto dp3 = [&](uint32_t mask, uint32_t reg) {
        out.push_back((3u << 24) | kOpDp3);
        out.push_back(MakeReg(kRegTemp, T) | (mask << 16));
        out.push_back(src);
        out.push_back(cst(reg, 0xE4u));
    };
    auto addw = [&](uint32_t mask, uint32_t reg) {
        out.push_back((3u << 24) | kOpAdd);
        out.push_back(MakeReg(kRegTemp, T) | (mask << 16));
        out.push_back(temp_sw(0xE4u));
        out.push_back(cst(reg, 0xFFu)); // .wwww
    };
    dp3(0x1u, cA); addw(0x1u, cA);
    dp3(0x2u, cB); addw(0x2u, cB);
    dp3(0x8u, cC); addw(0x8u, cC);
    out.push_back((2u << 24) | kOpRcp);           // rcp rT.w, rT.w
    out.push_back(MakeReg(kRegTemp, T) | (0x8u << 16));
    out.push_back(temp_sw(0xFFu));
    out.push_back((3u << 24) | kOpMul);           // mul rT.xy, rT.xy, rT.wwww
    out.push_back(MakeReg(kRegTemp, T) | (0x3u << 16));
    out.push_back(temp_sw(0xE4u));
    out.push_back(temp_sw(0xFFu));

    // Pass 2: copy the body, turning each texldl from s5 into a texld at the reprojected coordinate.
    i = firstReal;
    while (i < n) {
        const uint32_t tok = t[i];
        const uint32_t op = tok & 0xFFFFu;
        const size_t len = InstrLength(tok);
        if (op == kOpEnd) { out.push_back(tok); break; }
        if (i + len > n) { out.clear(); return false; }
        if (op == kOpTexldl && len == 4 && RegType(t[i + 3]) == kRegSampler && RegNum(t[i + 3]) == 5) {
            out.push_back((3u << 24) | kOpTexld);
            out.push_back(t[i + 1]);
            out.push_back(temp_sw(0xE4u));
            out.push_back(t[i + 3]);
        } else {
            out.insert(out.end(), t + i, t + i + len);
        }
        i += len;
    }
    return true;
}

} // namespace RtSunShadow
