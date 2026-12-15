// native_hook_iw5_x64.cpp -- see native_hook_iw5_x64.h for the full rationale.

#include "native_hook_iw5_x64.h"
#include <vector>
#include <algorithm>

namespace {
std::vector<NativeHookIW5_PmoveTickListener> g_pmoveTickListeners;
}

void NativeHookIW5_FirePmoveTick(int phase, unsigned long long playerStatePtr)
{
    // Copy isn't needed: listeners are only touched from this same thread, and a listener is never expected to
    // add/remove another listener from inside its own callback.
    for (auto cb : g_pmoveTickListeners) {
        if (cb) cb(phase, playerStatePtr);
    }
}

int NativeHookIW5_AddPmoveTickListener(NativeHookIW5_PmoveTickListener callback)
{
    if (!callback) return 0;
    if (std::find(g_pmoveTickListeners.begin(), g_pmoveTickListeners.end(), callback) != g_pmoveTickListeners.end())
        return 0;
    g_pmoveTickListeners.push_back(callback);
    return 1;
}

int NativeHookIW5_RemovePmoveTickListener(NativeHookIW5_PmoveTickListener callback)
{
    auto it = std::find(g_pmoveTickListeners.begin(), g_pmoveTickListeners.end(), callback);
    if (it == g_pmoveTickListeners.end()) return 0;
    g_pmoveTickListeners.erase(it);
    return 1;
}
