// device_recovery_x64.cpp -- get the game back after a lost GPU device (2026-12-13).
//
// A Vulkan device loss (driver reset, GPU hang) left a black screen: DXVK cannot revive the VkDevice, and it never told
// the engine, so the engine kept drawing into a dead one. The fork now reports D3DERR_DEVICEREMOVED from
// TestCooperativeLevel once the Vulkan device is lost (the engine's own lost-device check ignores that code). This polls
// it once a frame and queues the engine's own `vid_restart`, which destroys the Direct3D device and creates a new one.
// At most two attempts a minute, so a GPU that keeps failing cannot put the game in a restart loop.
// Test: Ctrl+Win+Shift+B restarts the Windows graphics driver.
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include "signature_scan.h"

extern void LogFromController(const char* msg);

namespace {
typedef void (*CbufAddText_t)(int localClientNum, const char* text);
constexpr const char* kCbufAddTextSig =
    "48 89 5C 24 08 57 48 83 EC 20 8B F9 48 8B DA B9 1F 00 00 00 E8 ?? ?? ?? ?? 0F B6 13 80 FA 70";
constexpr HRESULT kDeviceRemoved = static_cast<HRESULT>(0x88760870);
typedef HRESULT(WINAPI* TestCooperativeLevel_t)(void* This);
constexpr int kTestCooperativeLevelVtableIndex = 3;
}

extern "C" void PollDeviceRecoveryX64(void* device)
{
    if (!device) return;
    static void* s_handledDevice = nullptr;
    static ULONGLONG s_attempts[2] = {};
    void** vt = *reinterpret_cast<void***>(device);
    if (reinterpret_cast<TestCooperativeLevel_t>(vt[kTestCooperativeLevelVtableIndex])(device) != kDeviceRemoved) return;
    if (device == s_handledDevice) return; // already asked for a restart for this dead device
    s_handledDevice = device;

    const ULONGLONG now = GetTickCount64();
    if (s_attempts[0] && now - s_attempts[0] < 60000) {
        LogFromController("[device-recovery] GPU device lost again within a minute of the last two restarts; not restarting. Close and relaunch the game.");
        return;
    }
    static CbufAddText_t s_cbuf = nullptr;
    if (!s_cbuf) {
        const SigScan::Result r = SigScan::FindPatternInMainModule(kCbufAddTextSig);
        if (!r.found) {
            LogFromController("[device-recovery] GPU device lost, but the command queue function was not found; cannot restart the renderer.");
            return;
        }
        s_cbuf = reinterpret_cast<CbufAddText_t>(r.address);
    }
    s_attempts[0] = s_attempts[1];
    s_attempts[1] = now;
    LogFromController("[device-recovery] GPU device lost; queueing vid_restart to rebuild the renderer.");
    s_cbuf(0, "vid_restart\n");
}
