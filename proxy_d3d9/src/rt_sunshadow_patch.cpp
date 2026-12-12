// rt_sunshadow_patch.cpp -- see rt_sunshadow_patch.h.
#include "rt_sunshadow_patch.h"
#include <cstring>

namespace RtSunShadow {
namespace {

constexpr uint32_t kVersionPs30 = 0xFFFF0300u;
constexpr uint32_t kOpComment = 0xFFFE, kOpEnd = 0xFFFF, kOpDcl = 31, kOpDef = 81, kOpDefI = 82, kOpDefB = 83;
constexpr uint32_t kOpMul = 5, kOpTexld = 66, kOpTexldl = 95;
constexpr uint32_t kRegTemp = 0, kRegSampler = 10, kRegMisc = 17, kRegConst = 2;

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

bool PatchSunShadowShader(const uint32_t* t, size_t n, int constReg, std::vector<uint32_t>& out)
{
    if (constReg < 0 || constReg > 223 || !IsSunShadowShader(t, n)) return false;

    // Pass 1: highest temp register used, and where the first real instruction starts.
    int maxTemp = -1;
    size_t firstReal = 0;
    size_t i = 1;
    while (i < n) {
        const uint32_t tok = t[i];
        const uint32_t op = tok & 0xFFFFu;
        if (op == kOpEnd) break;
        const size_t len = InstrLength(tok);
        if (i + len > n) return false;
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
    if (!firstReal) return false;
    const int temp = maxTemp + 1;
    if (temp > 31) return false;

    out.clear();
    out.reserve(n + 16);
    // Everything before the first real instruction (version, comments, defs, dcls), then our additions.
    out.insert(out.end(), t, t + firstReal);
    // dcl vPos.xy -- usage token 0, destination = misc register 0 with write mask xy (0x3 << 16).
    out.push_back((2u << 24) | kOpDcl);
    out.push_back(0x80000000u);
    out.push_back(MakeReg(kRegMisc, 0) | (0x3u << 16));
    // mul rT.xy, vPos.xy, c<constReg> -- identity swizzles.
    out.push_back((3u << 24) | kOpMul);
    out.push_back(MakeReg(kRegTemp, static_cast<uint32_t>(temp)) | (0x3u << 16));
    out.push_back(MakeReg(kRegMisc, 0) | (0xE4u << 16));
    out.push_back(MakeReg(kRegConst, static_cast<uint32_t>(constReg)) | (0xE4u << 16));

    // Pass 2: copy the body, turning each texldl from s5 into a texld at the screen coordinate.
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
            out.push_back(MakeReg(kRegTemp, static_cast<uint32_t>(temp)) | (0xE4u << 16));
            out.push_back(t[i + 3]);
        } else {
            out.insert(out.end(), t + i, t + i + len);
        }
        i += len;
    }
    return true;
}

} // namespace RtSunShadow
