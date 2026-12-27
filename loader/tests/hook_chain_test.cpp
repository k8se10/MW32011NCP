// Several plugins on one function (loader/src/hook_chain.h). Run by tools/run_offline_tests.bat; needs no game.
#include "../src/hook_chain.h"
#include <atomic>
#include <cstdio>
#include <thread>
using namespace ncp_loader;

typedef int (*Fn)(int, float, const char*);
__declspec(noinline) int Game(int a, float b, const char* c) { volatile int r = a; r = r * 2 + static_cast<int>(b) + (c ? c[0] : 0); return r; }
__declspec(noinline) int Other(int a, float b, const char* c) { volatile int r = a; r = r * 7 - static_cast<int>(b) - (c ? c[0] : 0); return r; }
Fn o1, o2, o3, oOther;
int D1(int a, float b, const char* c) { return o1(a, b, c) + 1000; }
int D2(int a, float b, const char* c) { return o2(a, b, c) * 3; }
int D3(int a, float b, const char* c) { return o3(a + 1, b, c); }
int DOther(int a, float b, const char* c) { return oOther(a, b, c) + 5; }

int g_failed = 0;
void Check(bool ok, const char* what) { printf("%s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++g_failed; }

int main()
{
    MH_Initialize();
    HookChains h;
    Fn volatile game = &Game;
    Fn volatile other = &Other;
    const HMODULE p1 = reinterpret_cast<HMODULE>(1), p2 = reinterpret_cast<HMODULE>(2), p3 = reinterpret_cast<HMODULE>(3);
    void* t = reinterpret_cast<void*>(&Game);
    const auto call = [&] { return game(10, 4.0f, "A"); }; // 20 + 4 + 65 = 89
    const auto put = [&](Fn d, Fn& o, HMODULE p) { return h.Install(t, reinterpret_cast<void*>(d), reinterpret_cast<void**>(&o), p); };

    Check(call() == 89, "untouched");
    Check(put(D1, o1, p1) == MH_OK && call() == 1089, "one plugin");
    Check(put(D1, o1, p1) == MH_ERROR_ALREADY_CREATED && call() == 1089, "the same plugin twice is refused");
    Check(put(D2, o2, p2) == MH_OK && call() == 3267, "a second one: newest first, then the older, then the game");
    Check(put(D3, o3, p3) == MH_OK && call() == 3273, "a third one");
    Check(o1(10, 4.0f, "A") == 89 && o2(10, 4.0f, "A") == 1089, "each original leads to the next older one");
    Check(h.Enable(t, false, p2) && call() == 1091, "one switched off is passed over");
    Check(h.Enable(t, true, p2) && call() == 3273, "and on again");
    Check(!h.Remove(t, reinterpret_cast<HMODULE>(9)) && call() == 3273, "nobody else's can be taken out");
    Check(h.Remove(t, p2) && call() == 1091, "the middle one leaves");
    Check(h.Remove(t, p3) && call() == 1089, "the newest leaves");
    Check(h.Remove(t, p1) && call() == 89 && h.Count(t) == 0, "the last one leaves: the game's own code");
    Check(!h.Remove(t, p1), "nothing left to take out");
    Check(put(D2, o2, p2) == MH_OK && call() == 267, "hooked again afterwards");
    Check(h.Install(reinterpret_cast<void*>(&Other), reinterpret_cast<void*>(DOther), reinterpret_cast<void**>(&oOther), p2) == MH_OK && other(10, 4.0f, "A") == 6 && call() == 267, "another function is not affected");
    h.RemoveAllOf(p2);
    Check(call() == 89 && other(10, 4.0f, "A") == 1, "everything of one plugin at once");

    // Plugins come and go while other threads are in the function. o1 stays put; every answer must be one of the four possible.
    put(D1, o1, p1);
    std::atomic<bool> stop{ false };
    std::atomic<long long> calls{ 0 }, wrong{ 0 };
    std::vector<std::thread> threads;
    for (int i = 0; i < 6; ++i) threads.emplace_back([&] { while (!stop) { const int r = call(); if (r != 1089 && r != 3267 && r != 1091 && r != 3273) ++wrong; ++calls; } });
    for (int i = 0; i < 20000; ++i) { put(D2, o2, p2); put(D3, o3, p3); h.Enable(t, false, p2); h.Enable(t, true, p2); h.Remove(t, p2); h.Remove(t, p3); }
    stop = true;
    for (std::thread& x : threads) x.join();
    printf("      %lld calls while hooks changed 120000 times, %lld wrong\n", calls.load(), wrong.load());
    Check(wrong == 0 && calls > 100000 && call() == 1089, "changing hooks while the function runs");
    printf(g_failed ? "%d FAILED\n" : "shared hooks: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
