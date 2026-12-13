// Offline test for rt_sunshadow_patch: runs the patcher over every captured sun-shadow pixel shader in
// shader_dump\ (made by the developer-only dump_shaders.txt run; the test skips with a note if there is none)
// and checks the structure of each result. Usage: rt_sunshadow_patch_test.exe [shader_dump dir] [out dir for samples]
#include "../src/rt_sunshadow_patch.h"
#include <windows.h>
#include <cstdio>
#include <string>
#include <vector>

static std::vector<uint32_t> ReadBin(const std::string& path)
{
    std::vector<uint32_t> v;
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") || !f) return v;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz > 0 && sz % 4 == 0) { v.resize(sz / 4); fread(v.data(), 1, sz, f); }
    fclose(f);
    return v;
}

int main(int argc, char** argv)
{
    int failures = 0;
    // Synthetic checks first.
    {
        std::vector<uint32_t> out;
        const uint32_t junk[4] = { 0xFFFF0200u, 0, 0, 0xFFFF };
        if (RtSunShadow::IsSunShadowShader(junk, 4) || RtSunShadow::PatchSunShadowShader(junk, 4, 221, out)) { printf("FAIL: junk accepted\n"); ++failures; }
        if (RtSunShadow::IsSunShadowShader(nullptr, 0)) { printf("FAIL: null accepted\n"); ++failures; }
    }
    const std::string dir = argc > 1 ? argv[1] : "D:\\SteamLibrary\\steamapps\\common\\Call of Duty Modern Warfare 3\\shader_dump";
    const std::string sampleDir = argc > 2 ? argv[2] : "";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\ps_*.bin").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) { printf("no captured shaders at %s -- synthetic checks only.\n", dir.c_str()); return failures ? 1 : 0; }
    int total = 0, sun = 0, patched = 0, saved = 0;
    do {
        ++total;
        std::vector<uint32_t> in = ReadBin(dir + "\\" + fd.cFileName);
        if (in.empty() || !RtSunShadow::IsSunShadowShader(in.data(), in.size())) continue;
        ++sun;
        std::vector<uint32_t> out;
        if (!RtSunShadow::PatchSunShadowShader(in.data(), in.size(), 221, out)) { printf("FAIL: could not patch %s\n", fd.cFileName); ++failures; continue; }
        ++patched;
        // Structure: header kept, 31 tokens added (6 dp3/add pairs of 4, rcp 3, mul 4), same tail, no texldl-from-s5 left, END last.
        if (out.size() != in.size() + 31) { printf("FAIL: %s size %zu vs %zu\n", fd.cFileName, out.size(), in.size()); ++failures; }
        if (out.back() != 0xFFFF) { printf("FAIL: %s not END-terminated\n", fd.cFileName); ++failures; }
        if (RtSunShadow::IsSunShadowShader(out.data(), out.size())) { printf("FAIL: %s still has texldl from s5\n", fd.cFileName); ++failures; }
        if (!sampleDir.empty() && saved < 3) {
            CreateDirectoryA(sampleDir.c_str(), nullptr);
            FILE* f = nullptr;
            if (!fopen_s(&f, (sampleDir + "\\" + fd.cFileName).c_str(), "wb") && f) { fwrite(out.data(), 4, out.size(), f); fclose(f); ++saved; }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    printf("%d pixel shaders scanned, %d sun-shadow, %d patched.\n", total, sun, patched);
    if (sun == 0) { printf("FAIL: no sun-shadow shaders found in the dump\n"); ++failures; }
    printf(failures ? "rt_sunshadow_patch_test FAILED (%d)\n" : "rt_sunshadow_patch_test passed\n", failures);
    return failures ? 1 : 0;
}
