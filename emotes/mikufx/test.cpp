// Draws moments of the emote into pictures over a plain street scene, and times them. Usage: test <out folder> [w h]
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <chrono>
#include <cstdio>
#include <string>
#include "gpu.hpp"
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
using namespace mikufx;
int main(int c, char** v)
{
    const std::string out = v[1];
    const int W = c > 3 ? atoi(v[2]) : 1920, H = c > 3 ? atoi(v[3]) : 1080;
    Gpu gpu;
    if (!gpu.Open()) { printf("%s\n", gpu.error.c_str()); return 1; }
    std::vector<unsigned char> rgba(static_cast<size_t>(W) * H * 4);
    const auto scene = [&](float t, float yaw, float pitch, V cam) {
        State s; // the dancer stands at 0,0,0 facing +y; `cam` is the camera
        s.t = t; s.fy = 1.15f; s.fx = s.fy * H / W;
        s.ahead = { -std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch) };
        s.right = { std::cos(yaw), std::sin(yaw), 0 };
        s.up = cross(s.right, s.ahead);
        s.feet = cam * -1.0f; s.chest = s.feet + V{ 0, 0, 50 };
        const float at[3] = { 0.20f, 1.30f, 2.60f };
        for (int i = 0; i < 3; ++i) if (t >= at[i] && t < at[i] + 1) { s.digit = i + 1; s.age = t - at[i]; s.mark = s.feet + V{ 0, 0, 84 }; }
        if (t > 4.75f && t < 9.9f) {
            s.beam = true; s.charge = ramp(t, 4.75f, 5.4f) * (1 - ramp(t, 5.4f, 5.65f)); s.power = ramp(t, 5.4f, 5.52f) * (1 - ramp(t, 9.7f, 9.9f)); s.time = t - 5.4f;
            s.way = norm({ 0.12f * std::sin(t), 1, 0 }); s.from = s.feet + V{ 0, 14, 52 }; s.length = 900; s.wall = true;
        }
        return s;
    };
    struct Shot { const char* name; float t, yaw, pitch; V cam; } shots[] = {
        { "count", 1.30f + 0.40f, 3.14159f, 0.02f, { 0, 130, 66 } }, { "disc", 0.20f + 0.16f, 3.14159f, 0.05f, { 0, 110, 70 } },
        { "fire", 5.62f, 0.45f, -0.10f, { 62, -105, 84 } }, { "beam", 7.0f, 0.35f, -0.12f, { 48, -120, 86 } }, { "side", 6.4f, 1.35f, -0.05f, { 190, 60, 62 } }, { "close", 8.8f, 2.9f, 0.0f, { -40, 170, 60 } } };
    for (const Shot& q : shots) {
        double total = 0, worst = 0;
        int n = 0;
        Scene f;
        size_t shapes = 0;
        for (float t = q.t - 0.4f; t <= q.t + 0.001f; t += 1 / 60.0f, ++n) {
            const State s = scene(std::max(0.0f, t), q.yaw, q.pitch, q.cam);
            const auto a = std::chrono::steady_clock::now();
            const auto& list = f.Build(s, 1 / 60.0f);
            shapes = list.size();
            if (!gpu.Draw(s, list, W, H, [&](const unsigned char* p, size_t row) { for (int y = 0; y < H; ++y) memcpy(&rgba[static_cast<size_t>(y) * W * 4], p + y * row, static_cast<size_t>(W) * 4); })) { printf("%s\n", gpu.error.c_str()); return 1; }
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
            total += ms; worst = std::max(worst, ms);
        }
        printf("%-6s %.1f ms a frame, worst %.1f (%zu shapes)\n", q.name, total / n, worst, shapes);
        FILE* o = fopen((out + "/" + q.name + ".rgba").c_str(), "wb");
        fwrite(rgba.data(), 1, rgba.size(), o);
        fclose(o);
    }
}
