"""Builds kerosene_addon/src/pose_engine.cpp cleanly from poseplug/src/plugin.cpp (lines 1..3450),
replacing VISE host calls with MinHook + vi_pose direct C++ API + XAudio2 SFX voice.
"""
from pathlib import Path

REPO = Path(r"C:\Users\skica\AppData\Local\Claude-Data\claude_pzs8sxrjxfjjc\scratch-workspaces\9bd0a301-d1fa-4acb-b0fc-d49faf1ba01c\ddcf4f8f-cd36-45ec-be6c-4c27cd238c26\scratch-2026-12-18-200765\repo")
SRC = REPO / "poseplug" / "src" / "plugin.cpp"
DST = REPO / "kerosene_addon" / "src" / "pose_engine.cpp"

lines = SRC.read_text(encoding="utf-8").splitlines()

# Extract lines 1..4944 (everything up to VISE_PLUGIN_ENTRY, including full universal InputGate!)
i_entry = next(i for i, l in enumerate(lines) if l.startswith("VISE_PLUGIN_ENTRY("))
body = lines[:i_entry]
# Trim trailing "} // namespace"
while body and body[-1].strip() in ("", "} // namespace"):
    body.pop()

# Remove wheel_thread_proc, on_event, on_tick, and replace VISE headers/logging/status cleanly.
# Find exact line anchors
def find_line(prefix, start=0):
    for i in range(start, len(body)):
        if body[i].startswith(prefix):
            return i
    raise RuntimeError(f"Line not found: {prefix}")

i_hdr_end = find_line("namespace {")
i_wheel_start = find_line("LRESULT CALLBACK low_level_mouse_proc")
i_wheel_end = find_line("std::string hex_of(")
i_status_start = find_line("void status(")
i_status_end = find_line("void retire(")
i_on_event_start = find_line("void install_input_gate_hooks();")
i_tick_slot = find_line("void tick_slot(")
i_on_tick = find_line("void VISE_CALL on_tick(")
i_on_shop = find_line("void on_shop_menu_toggled(")

# Assemble clean pieces
header = r'''// Standalone VI Emotes pose, XAudio2 audio, spatial ped-scanner & game-state engine
// Auto-adapted from poseplug/src/plugin.cpp (v1.0.37) for Kerosene Addon (MinHook + ViceHook).

#include "pose_engine.hpp"
#include "../../poseplug/src/pose_core.hpp"
#include "../third_party/minhook/MinHook.h"

#include <windows.h>
#include <intrin.h>
#include <xaudio2.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

using vise_log_level_t = int;
#define VISE_LOG_INFO 0
#define VISE_LOG_WARN 1
#define VISE_LOG_ERROR 2

namespace {

static vi_pose::LogFn g_log_fn = nullptr;
static bool g_mh_inited = false;
static bool g_ready = false;
static void* g_hook_eval_target = nullptr;
static void* g_hook_fast_target = nullptr;
static void* g_hook_cloth_target = nullptr;
static void* g_hook_expr_target = nullptr;
static void* g_hook_shop_target = nullptr;
'''

# Part A: from `namespace {` + 1 up to `low_level_mouse_proc`, plus `hex_of`
part_a = "\n".join(body[i_hdr_end + 1 : i_wheel_start]) + "\n" + "\n".join(body[i_wheel_end : i_status_start])

# Clean VISE-specific fields/calls in part_a
part_a = part_a.replace("    vise::Host host{nullptr};\n", "")
part_a = part_a.replace("    vise_handle_t hook{}, fast_pose_hook{}, cloth_hook{}, expr_hook{}, shop_toggle_hook{}, tick{}, sub{};\n", "")
part_a = part_a.replace("g.host.log(lvl, line);", "g_log_fn(lvl, line);")
part_a = part_a.replace("if (!g.host)", "if (!g_log_fn)")

# Also remove `status(...)` calls in part_a (none before wheel_proc except maybe audio? Let's define no-op status())
status_stub = r'''
void status(const std::string&) {}
'''

# Part B: from `get_clip` up to `install_input_gate_hooks()`
part_b = "\n".join(body[i_status_end : i_on_event_start])

# Part C: `tick_slot` up to `on_tick`
part_c = "\n".join(body[i_tick_slot : i_on_tick])

# Part D: `on_shop_menu_toggled` + `check_fn` + full universal InputGate
part_d = "\n".join(body[i_on_shop:])
part_d = part_d.replace('g.host.log(lvl, line);', 'g_log_fn(lvl, line);')

# 1) Fix handle-reuse bug that corrupted PNG reads from windowscodecs.dll!
part_d = part_d.replace(
    '    if (!h || h == INVALID_HANDLE_VALUE)\n        return false;\n    {\n        std::lock_guard lk(g_gate.hid_mtx);',
    '    if (!h || h == INVALID_HANDLE_VALUE || GetFileType(h) == FILE_TYPE_DISK)\n        return false;\n    {\n        std::lock_guard lk(g_gate.hid_mtx);',
)
# 2) Whitelist Windows imaging / graphics DLLs so PNG decoding is never intercepted
part_d = part_d.replace(
    'L"kernel32.dll",  L"kernelbase.dll", L"ntdll.dll",',
    'L"kernel32.dll",  L"kernelbase.dll", L"ntdll.dll",\n        L"windowscodecs.dll", L"d2d1.dll", L"dwrite.dll", L"dxgi.dll", L"gdiplus.dll",',
)
# 3) Inject live HID gamepad sniffer (decodes DS4 USB/BT, DualSense USB/BT, Switch Pro BEFORE neutralization!)
sniff_code = r'''
struct SniffSlot {
    HANDLE h = nullptr;
    uint64_t stamp_ms = 0;
    uint32_t bits = 0; // bit0=dleft,1=a,2=b,3=x,4=y,5=lb,6=rb,7=lt,8=rt
    int lx_i = 0, ly_i = 0, rx_i = 0, ry_i = 0;
};
std::mutex g_sniff_mtx;
SniffSlot g_sniff_slots[16]{};
int g_sniff_next = 0;

void sniff_hid_report(HANDLE h, const uint8_t* buf, size_t len, uint16_t vid, uint16_t pid)
{
    if (!buf || len < 4) return;
    const uint8_t rid = buf[0];
    const bool is_sony = (vid == 0x054Cu);
    const bool is_nintendo = (vid == 0x057Eu);
    if (!is_sony && !is_nintendo) return; // NEVER decode non-gamepad HID (e.g. Logitech HID++ 0x11 mouse/kb!)
    const bool is_dualsense = is_sony && (pid == 0x0CE6u || pid == 0x0DF2u);
    auto norm_u8 = [](uint8_t v) -> int {
        const float f = (static_cast<float>(v) - 128.0f) / 127.0f;
        if (std::fabs(f) < 0.08f) return 0;
        return static_cast<int>(std::clamp(f, -1.0f, 1.0f) * 1000.0f);
    };
    uint32_t b = 0;
    int lx = 0, ly = 0, rx = 0, ry = 0;
    bool ok = false;

    if (is_dualsense && rid == 0x01u && len >= 48) {
        lx = norm_u8(buf[1]); ly = -norm_u8(buf[2]);
        rx = norm_u8(buf[3]); ry = -norm_u8(buf[4]);
        const uint8_t hat = buf[8] & 0x0Fu;
        if (hat == 5 || hat == 6 || hat == 7) b |= (1u << 0);
        if (buf[8] & 0x20u) b |= (1u << 1); // Cross (A)
        if (buf[8] & 0x40u) b |= (1u << 2); // Circle (B)
        if (buf[8] & 0x10u) b |= (1u << 3); // Square (X)
        if (buf[8] & 0x80u) b |= (1u << 4); // Triangle (Y)
        if (buf[9] & 0x01u) b |= (1u << 5); // L1
        if (buf[9] & 0x02u) b |= (1u << 6); // R1
        if ((buf[9] & 0x04u) || buf[5] > 115u) b |= (1u << 7); // L2
        if ((buf[9] & 0x08u) || buf[6] > 115u) b |= (1u << 8); // R2
        ok = true;
    } else if (is_dualsense && rid == 0x31u && len >= 78) {
        lx = norm_u8(buf[2]); ly = -norm_u8(buf[3]);
        rx = norm_u8(buf[4]); ry = -norm_u8(buf[5]);
        const uint8_t hat = buf[9] & 0x0Fu;
        if (hat == 5 || hat == 6 || hat == 7) b |= (1u << 0);
        if (buf[9] & 0x20u) b |= (1u << 1);
        if (buf[9] & 0x40u) b |= (1u << 2);
        if (buf[9] & 0x10u) b |= (1u << 3);
        if (buf[9] & 0x80u) b |= (1u << 4);
        if (buf[10] & 0x01u) b |= (1u << 5);
        if (buf[10] & 0x02u) b |= (1u << 6);
        if ((buf[10] & 0x04u) || buf[6] > 115u) b |= (1u << 7);
        if ((buf[10] & 0x08u) || buf[7] > 115u) b |= (1u << 8);
        ok = true;
    } else if (is_sony && rid == 0x11u && len >= 78) {
        // DualShock 4 Bluetooth extended report 0x11
        lx = norm_u8(buf[3]); ly = -norm_u8(buf[4]);
        rx = norm_u8(buf[5]); ry = -norm_u8(buf[6]);
        const uint8_t hat = buf[7] & 0x0Fu;
        if (hat == 5 || hat == 6 || hat == 7) b |= (1u << 0);
        if (buf[7] & 0x20u) b |= (1u << 1);
        if (buf[7] & 0x40u) b |= (1u << 2);
        if (buf[7] & 0x10u) b |= (1u << 3);
        if (buf[7] & 0x80u) b |= (1u << 4);
        if (buf[8] & 0x01u) b |= (1u << 5);
        if (buf[8] & 0x02u) b |= (1u << 6);
        if ((buf[8] & 0x04u) || buf[10] > 115u) b |= (1u << 7);
        if ((buf[8] & 0x08u) || buf[11] > 115u) b |= (1u << 8);
        ok = true;
    } else if (is_sony && rid == 0x01u && len >= 10) {
        // DualShock 4 USB or basic Bluetooth report 0x01
        lx = norm_u8(buf[1]); ly = -norm_u8(buf[2]);
        rx = norm_u8(buf[3]); ry = -norm_u8(buf[4]);
        const uint8_t hat = buf[5] & 0x0Fu;
        if (hat == 5 || hat == 6 || hat == 7) b |= (1u << 0);
        if (buf[5] & 0x20u) b |= (1u << 1);
        if (buf[5] & 0x40u) b |= (1u << 2);
        if (buf[5] & 0x10u) b |= (1u << 3);
        if (buf[5] & 0x80u) b |= (1u << 4);
        if (buf[6] & 0x01u) b |= (1u << 5);
        if (buf[6] & 0x02u) b |= (1u << 6);
        if ((buf[6] & 0x04u) || buf[8] > 115u) b |= (1u << 7);
        if ((buf[6] & 0x08u) || buf[9] > 115u) b |= (1u << 8);
        ok = true;
    } else if (is_nintendo && rid == 0x30u && len >= 12) {
        if (buf[5] & 0x08u) b |= (1u << 0); // D-Left
        if (buf[3] & 0x04u) b |= (1u << 1); // B (bottom)
        if (buf[3] & 0x08u) b |= (1u << 2); // A (right)
        if (buf[3] & 0x01u) b |= (1u << 3); // Y (left)
        if (buf[3] & 0x02u) b |= (1u << 4); // X (top)
        if (buf[5] & 0x40u) b |= (1u << 5); // L
        if (buf[3] & 0x40u) b |= (1u << 6); // R
        if (buf[5] & 0x80u) b |= (1u << 7); // ZL
        if (buf[3] & 0x80u) b |= (1u << 8); // ZR
        const int raw_lx = buf[6] | ((buf[7] & 0x0Fu) << 8);
        const int raw_ly = (buf[7] >> 4) | (buf[8] << 4);
        const int raw_rx = buf[9] | ((buf[10] & 0x0Fu) << 8);
        const int raw_ry = (buf[10] >> 4) | (buf[11] << 4);
        lx = static_cast<int>(std::clamp((raw_lx - 2048) / 1400.0f, -1.0f, 1.0f) * 1000.0f);
        ly = static_cast<int>(std::clamp((raw_ly - 2048) / 1400.0f, -1.0f, 1.0f) * 1000.0f);
        rx = static_cast<int>(std::clamp((raw_rx - 2048) / 1400.0f, -1.0f, 1.0f) * 1000.0f);
        ry = static_cast<int>(std::clamp((raw_ry - 2048) / 1400.0f, -1.0f, 1.0f) * 1000.0f);
        ok = true;
    }
    if (ok) {
        const uint64_t now = GetTickCount64();
        std::lock_guard lk(g_sniff_mtx);
        int slot = -1;
        for (int i = 0; i < 16; ++i) {
            if (g_sniff_slots[i].h == h) { slot = i; break; }
        }
        if (slot < 0) {
            slot = g_sniff_next & 15;
            ++g_sniff_next;
        }
        g_sniff_slots[slot] = {h, now, b, lx, ly, rx, ry};
    }
}
'''
part_d = part_d.replace('void neutralize_hid_report(', sniff_code + '\nvoid neutralize_hid_report(')

# Sniff on EVERY HID ReadFile / GetOverlappedResult / GetOverlappedResultEx (even when wheel is closed!)
part_d = part_d.replace(
    '    if (ok && is_hid && lpBuffer && input_gate_active()) {\n'
    '        size_t got = (lpRead && *lpRead > 0) ? static_cast<size_t>(*lpRead) : 0u;\n'
    '        if (got == 0 && lpOv && lpOv->InternalHigh > 0)\n'
    '            got = static_cast<size_t>(lpOv->InternalHigh);\n'
    '        if (got == 0)\n'
    '            got = static_cast<size_t>(nBytes);\n'
    '        log_gate_block_once("HID ReadFile", caller);\n'
    '        neutralize_hid_report(static_cast<uint8_t*>(lpBuffer), got, vid, pid);\n'
    '    }',
    '    if (ok && is_hid && lpBuffer) {\n'
    '        size_t got = (lpRead && *lpRead > 0) ? static_cast<size_t>(*lpRead) : 0u;\n'
    '        if (got == 0 && lpOv && lpOv->InternalHigh > 0)\n'
    '            got = static_cast<size_t>(lpOv->InternalHigh);\n'
    '        if (got == 0)\n'
    '            got = static_cast<size_t>(nBytes);\n'
    '        sniff_hid_report(hFile, static_cast<const uint8_t*>(lpBuffer), got, vid, pid);\n'
    '        if (input_gate_active()) {\n'
    '            log_gate_block_once("HID ReadFile", caller);\n'
    '            neutralize_hid_report(static_cast<uint8_t*>(lpBuffer), got, vid, pid);\n'
    '        }\n'
    '    }',
)
part_d = part_d.replace(
    '        if (consume_pending_ov(lpOv, rec_h, rec_buf, rec_cap) && rec_buf && input_gate_active()) {\n'
    '            uint16_t vid = 0, pid = 0;\n'
    '            lookup_or_probe_hid_handle(rec_h ? rec_h : hFile, rec_cap, vid, pid, false);\n'
    '            const size_t got = (lpTransferred && *lpTransferred > 0) ? static_cast<size_t>(*lpTransferred) : static_cast<size_t>(rec_cap);\n'
    '            log_gate_block_once("HID GetOverlappedResult", caller);\n'
    '            neutralize_hid_report(rec_buf, got, vid, pid);\n'
    '        }',
    '        if (consume_pending_ov(lpOv, rec_h, rec_buf, rec_cap) && rec_buf) {\n'
    '            uint16_t vid = 0, pid = 0;\n'
    '            lookup_or_probe_hid_handle(rec_h ? rec_h : hFile, rec_cap, vid, pid, false);\n'
    '            const size_t got = (lpTransferred && *lpTransferred > 0) ? static_cast<size_t>(*lpTransferred) : static_cast<size_t>(rec_cap);\n'
    '            sniff_hid_report(rec_h ? rec_h : hFile, rec_buf, got, vid, pid);\n'
    '            if (input_gate_active()) {\n'
    '                log_gate_block_once("HID GetOverlappedResult", caller);\n'
    '                neutralize_hid_report(rec_buf, got, vid, pid);\n'
    '            }\n'
    '        }',
)
part_d = part_d.replace(
    '        if (consume_pending_ov(lpOv, rec_h, rec_buf, rec_cap) && rec_buf && input_gate_active()) {\n'
    '            uint16_t vid = 0, pid = 0;\n'
    '            lookup_or_probe_hid_handle(rec_h ? rec_h : hFile, rec_cap, vid, pid, false);\n'
    '            const size_t got = (lpTransferred && *lpTransferred > 0) ? static_cast<size_t>(*lpTransferred) : static_cast<size_t>(rec_cap);\n'
    '            log_gate_block_once("HID GetOverlappedResultEx", caller);\n'
    '            neutralize_hid_report(rec_buf, got, vid, pid);\n'
    '        }',
    '        if (consume_pending_ov(lpOv, rec_h, rec_buf, rec_cap) && rec_buf) {\n'
    '            uint16_t vid = 0, pid = 0;\n'
    '            lookup_or_probe_hid_handle(rec_h ? rec_h : hFile, rec_cap, vid, pid, false);\n'
    '            const size_t got = (lpTransferred && *lpTransferred > 0) ? static_cast<size_t>(*lpTransferred) : static_cast<size_t>(rec_cap);\n'
    '            sniff_hid_report(rec_h ? rec_h : hFile, rec_buf, got, vid, pid);\n'
    '            if (input_gate_active()) {\n'
    '                log_gate_block_once("HID GetOverlappedResultEx", caller);\n'
    '                neutralize_hid_report(rec_buf, got, vid, pid);\n'
    '            }\n'
    '        }',
)
# Also always allow probing non-disk handles on first ReadFile so HID handles opened before our hook get sniffed immediately!
part_d = part_d.replace(
    'is_hid = lookup_or_probe_hid_handle(hFile, nBytes, vid, pid, input_gate_active());',
    'is_hid = lookup_or_probe_hid_handle(hFile, nBytes, vid, pid, true);',
)

sfx_and_api = r'''
// ---- Lightweight cached XAudio2 SFX player for wheel UI clicks/open/close ----
class SfxPlayer {
    using XAudio2CreateFn = HRESULT(WINAPI*)(IXAudio2**, UINT32, XAUDIO2_PROCESSOR);
    std::mutex mtx_;
    IXAudio2* xa_ = nullptr;
    IXAudio2MasteringVoice* master_ = nullptr;
    IXAudio2SourceVoice* voice_ = nullptr;
    std::map<std::wstring, WavData> cache_;
    std::vector<uint8_t> cur_pcm_;
    bool tried_ = false;

    bool ensure_init() {
        if (xa_) return true;
        if (tried_) return false;
        tried_ = true;
        HMODULE mod = LoadLibraryW(L"xaudio2_9.dll");
        if (!mod) mod = LoadLibraryW(L"xaudio2_9redist.dll");
        if (!mod) return false;
        auto fn = reinterpret_cast<XAudio2CreateFn>(GetProcAddress(mod, "XAudio2Create"));
        if (!fn || FAILED(fn(&xa_, 0, XAUDIO2_DEFAULT_PROCESSOR)) || !xa_) { xa_ = nullptr; return false; }
        if (FAILED(xa_->CreateMasteringVoice(&master_))) { xa_->Release(); xa_ = nullptr; return false; }
        return true;
    }
public:
    void play(const std::wstring& path, float vol) {
        if (path.empty() || vol <= 0.001f) return;
        std::lock_guard<std::mutex> lk(mtx_);
        if (!ensure_init()) return;
        auto it = cache_.find(path);
        if (it == cache_.end()) {
            WavData w;
            if (!load_wav_file(path, w)) return;
            if (cache_.size() >= 32) cache_.clear();
            it = cache_.emplace(path, std::move(w)).first;
        }
        const WavData& w = it->second;
        if (voice_) { voice_->Stop(0); voice_->DestroyVoice(); voice_ = nullptr; }
        if (FAILED(xa_->CreateSourceVoice(&voice_, &w.fmt)) || !voice_) { voice_ = nullptr; return; }
        cur_pcm_ = w.pcm;
        XAUDIO2_BUFFER b{};
        b.AudioBytes = static_cast<UINT32>(cur_pcm_.size());
        b.pAudioData = cur_pcm_.data();
        b.Flags = XAUDIO2_END_OF_STREAM;
        voice_->SetVolume(std::fmax(0.0f, std::fmin(1.0f, vol)));
        if (FAILED(voice_->SubmitSourceBuffer(&b)) || FAILED(voice_->Start(0))) {
            voice_->DestroyVoice(); voice_ = nullptr;
        }
    }
    void shutdown() {
        std::lock_guard<std::mutex> lk(mtx_);
        if (voice_) { voice_->Stop(0); voice_->DestroyVoice(); voice_ = nullptr; }
        if (master_) { master_->DestroyVoice(); master_ = nullptr; }
        if (xa_) { xa_->Release(); xa_ = nullptr; }
        cache_.clear();
        cur_pcm_.clear();
        tried_ = false;
    }
};
SfxPlayer g_sfx;

bool mh_hook_rva(uint64_t rva, const uint8_t* expect, size_t expect_n, void* detour, void** orig_out, void*& target_out, const char* name)
{
    void* target = reinterpret_cast<void*>(g.base + rva);
    if (std::memcmp(target, expect, expect_n) != 0) {
        plog(VISE_LOG_WARN, "vi-emotes: %s prologue mismatch (build != 1.0.2.1)", name);
        return false;
    }
    if (MH_CreateHook(target, detour, orig_out) != MH_OK) {
        plog(VISE_LOG_WARN, "vi-emotes: MH_CreateHook failed for %s", name);
        return false;
    }
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        plog(VISE_LOG_WARN, "vi-emotes: MH_EnableHook failed for %s", name);
        return false;
    }
    target_out = target;
    return true;
}

void mh_unhook(void*& target)
{
    if (target) {
        MH_DisableHook(target);
        MH_RemoveHook(target);
        target = nullptr;
    }
}

void handle_bytes(vi_pose::Handle16 h, uint8_t out[16])
{
    std::memcpy(out, &h.a, 8);
    std::memcpy(out + 8, &h.b, 8);
}

} // namespace

namespace vi_pose {

bool init(uintptr_t game_base, const std::vector<std::wstring>& poses_dirs, const std::wstring& ini_path, LogFn log_fn)
{
    g_log_fn = log_fn;
    g_ready = false;
    g.self_pid = GetCurrentProcessId();
    g.base = static_cast<uint64_t>(game_base);
    if (!g.base) {
        plog(VISE_LOG_WARN, "vi-emotes: no game base address");
        return false;
    }
    if (!check_fn(kHandleToEntity, "handle_to_entity") || !check_fn(kPedSkeleton, "ped_skeleton_of") ||
        !check_fn(kBoneIndex, "bone_index") || !check_fn(kParentOf, "parent_of"))
        return false;

    g.handle_to_entity = reinterpret_cast<HandleToEntityFn*>(g.base + kHandleToEntity.rva);
    g.ped_skeleton = reinterpret_cast<PedSkeletonFn*>(g.base + kPedSkeleton.rva);
    g.bone_index = reinterpret_cast<BoneIndexFn*>(g.base + kBoneIndex.rva);
    g.parent_of = reinterpret_cast<ParentOfFn*>(g.base + kParentOf.rva);

    if (check_fn(kEntityToHandle, "entity_to_handle")) {
        g.entity_to_handle = reinterpret_cast<EntityToHandleFn*>(g.base + kEntityToHandle.rva);
        if (check_fn(kGetClosestPedBody, "get_closest_ped") && check_fn(kQueryPedGrid, "query_ped_grid")) {
            g.query_ped_grid = reinterpret_cast<QueryPedGridFn*>(g.base + kQueryPedGrid.rva);
            g.ped_grid_ready = true;
        }
        if (check_fn(kGetNearbyPedsBody, "entity_pools"))
            g.ped_pool_ready = true;
    }
    if (check_fn(kPauseTimerFn, "pause_timer") && check_fn(kPauseUserFn, "pause_user") && check_fn(kPauseSysFn, "pause_sys"))
        g.pause_flags_ready = true;
    if (check_fn(kAudioEngineFn, "audio_engine"))
        g.audio_pause_ready = true;
    if (check_fn(kShopEntryFn, "shop_entry") && check_fn(kShopExitFn, "shop_exit"))
        g.shop_hash_ready = true;
    if (check_fn(kUiStateFn, "ui_state"))
        g.ui_state_ready = true;

    g.poses_dirs = poses_dirs;
    g.ini_path = ini_path;
    load_arm_config();
    const bool audio_ok = g_music.available();

    if (!g_mh_inited) {
        const MH_STATUS st = MH_Initialize();
        if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
            plog(VISE_LOG_ERROR, "vi-emotes: MH_Initialize failed (%d)", static_cast<int>(st));
            return false;
        }
        g_mh_inited = true;
    }

    if (!mh_hook_rva(kEvalPoseRva, kEvalPoseStart, sizeof(kEvalPoseStart),
                     reinterpret_cast<void*>(&on_eval_pose), reinterpret_cast<void**>(&g.original),
                     g_hook_eval_target, "eval_pose")) {
        return false;
    }

    const bool shop_ok = mh_hook_rva(kShopToggleRva, kShopToggleStart, sizeof(kShopToggleStart),
                                     reinterpret_cast<void*>(&on_shop_menu_toggled),
                                     reinterpret_cast<void**>(&g.shop_toggle_original),
                                     g_hook_shop_target, "shop_toggle");
    bool fast_ok = false, cloth_ok = false, expr_ok = false;
    if (check_fn(kEnqueuePose, "enqueue_pose")) {
        fast_ok = mh_hook_rva(kFastPoseJobRva, kFastPoseJobStart, sizeof(kFastPoseJobStart),
                              reinterpret_cast<void*>(&on_fast_pose_job), reinterpret_cast<void**>(&g.fast_pose_original),
                              g_hook_fast_target, "fast_pose_job");
        cloth_ok = mh_hook_rva(kClothJobRva, kClothJobStart, sizeof(kClothJobStart),
                               reinterpret_cast<void*>(&on_cloth_job), reinterpret_cast<void**>(&g.cloth_original),
                               g_hook_cloth_target, "cloth_job");
        expr_ok = mh_hook_rva(kExprJobRva, kExprJobStart, sizeof(kExprJobStart),
                              reinterpret_cast<void*>(&on_expr_job), reinterpret_cast<void**>(&g.expr_original),
                              g_hook_expr_target, "expr_job");
    }
    if (g.pause_flags_ready || g.audio_pause_ready) {
        g.pause_stop.store(false, std::memory_order_release);
        g.pause_thread = CreateThread(nullptr, 0, &pause_thread_proc, nullptr, 0, nullptr);
    }
    install_input_gate_hooks();
    g_ready = true;
    plog(VISE_LOG_INFO, "vi-emotes: pose engine ready (eval_pose%s%s%s%s%s%s%s)",
         fast_ok ? ", fast_pose" : "", expr_ok ? ", expr" : "", cloth_ok ? ", cloth" : "",
         g.ped_grid_ready ? ", ped_grid" : "", audio_ok ? ", xaudio2" : "",
         g.pause_thread ? ", pause_watch" : "", (shop_ok || g.shop_hash_ready) ? ", shop_watch" : "");
    return true;
}

void shutdown()
{
    g_ready = false;
    g.pause_stop.store(true, std::memory_order_release);
    if (g.pause_thread) {
        WaitForSingleObject(g.pause_thread, 500);
        CloseHandle(g.pause_thread);
        g.pause_thread = nullptr;
    }
    g.wheel_open.store(false, std::memory_order_release);
    g.wheel_hold.store(false, std::memory_order_release);
    g.wheel_lock_until_ms.store(0, std::memory_order_release);
    shutdown_input_gate_hooks();
    mh_unhook(g_hook_eval_target);
    mh_unhook(g_hook_fast_target);
    mh_unhook(g_hook_cloth_target);
    mh_unhook(g_hook_expr_target);
    mh_unhook(g_hook_shop_target);
    g_music.shutdown();
    g_sfx.shutdown();
    for (Slot& sl : g.slots)
        retire_slot(sl);
    g.slot_hi.store(0, std::memory_order_release);
    free_retired();
    if (g_mh_inited) {
        MH_Uninitialize();
        g_mh_inited = false;
    }
    plog(VISE_LOG_INFO, "vi-emotes: pose engine shutdown");
}

bool is_ready() { return g_ready; }

void tick(double dt, std::vector<Handle16>* out_stale)
{
    if (!g_ready) return;
    poll_engine_pause();
    g.last_resume_dt.exchange(-1.0, std::memory_order_acq_rel);
    g.last_reported_paused = g.paused.load(std::memory_order_acquire);

    uint32_t shop_hash = 0xFFFFFFFFu;
    if (g.shop_hash_ready && g.base)
        shop_hash = *reinterpret_cast<const volatile uint32_t*>(g.base + kCurrentShopHashRva);
    const bool shop_tog = g.shop_menu_open.load(std::memory_order_acquire);
    g.last_reported_shop = shop_tog || (shop_hash != 0xFFFFFFFFu && shop_hash != 0u);

    g_music.tick();
    g.log_t += dt;
    bool logged = false;
    int new_hi = 0;
    for (int i = 0; i < kSlots; ++i) {
        tick_slot(g.slots[i], i, logged);
        if (g.slots[i].cur.load(std::memory_order_relaxed))
            new_hi = i + 1;
    }
    g.slot_hi.store(new_hi, std::memory_order_release);
    if (logged) g.log_t = 0;

    g.stale_t += dt;
    if (g.stale_t >= 1.0) {
        g.stale_t = 0;
        if (out_stale) {
            out_stale->clear();
            const double wnow = now_s();
            const double anow = anim_now_s();
            for (int i = 1; i < kSlots && out_stale->size() < 96; ++i) {
                Active* a = g.slots[i].cur.load(std::memory_order_acquire);
                if (!a || !a->state || a->t_stop.load(std::memory_order_relaxed) > 0) continue;
                const bool stale = a->calls.load(std::memory_order_relaxed) > 0
                                       ? (wnow - a->dg_prog_t > 1.0)
                                       : (anow - a->t_created > 2.0);
                if (stale) {
                    Handle16 h{};
                    std::memcpy(&h.a, a->handle, 8);
                    std::memcpy(&h.b, a->handle + 8, 8);
                    out_stale->push_back(h);
                }
            }
        }
    }
    poll_input_gate_hooks(dt);
    free_retired();
}

bool play(Handle16 ped, const std::string& clip_name, const PlayOpts& opts)
{
    if (!g_ready || (!ped.a && !ped.b) || clip_name.empty()) return false;
    uint8_t raw[16];
    handle_bytes(ped, raw);
    if (opts.is_player) {
        static uint64_t last_ini_check_ms = 0;
        const uint64_t now_ms = GetTickCount64();
        if (now_ms - last_ini_check_ms >= 2000u) {
            last_ini_check_ms = now_ms;
            load_arm_config();
        }
        g.luau_paused.store(false, std::memory_order_release);
        poll_engine_pause();
        update_effective_pause();
    }
    ::play(clip_name, hex_of(raw), opts.from_loop, opts.sync, opts.keep_phase, opts.is_player,
           opts.sync_clip, opts.fixed_facing);
    return slot_of(raw) != nullptr;
}

void stop(Handle16 ped)
{
    if (!g_ready || (!ped.a && !ped.b)) return;
    uint8_t raw[16];
    handle_bytes(ped, raw);
    if (Slot* sl = slot_of(raw))
        stop_slot(*sl);
}

void stop_all()
{
    if (!g_ready) return;
    g.luau_paused.store(false, std::memory_order_release);
    poll_engine_pause();
    update_effective_pause();
    for (Slot& sl : g.slots)
        stop_slot(sl);
}

void set_rate(Handle16 ped, float rate)
{
    if (!g_ready || !(rate > 0.0f) || rate != rate) return;
    uint8_t raw[16];
    handle_bytes(ped, raw);
    if (Slot* sl = slot_of(raw)) {
        if (Active* cur = sl->cur.load(std::memory_order_acquire))
            cur->rate.store(std::fmax(0.25f, std::fmin(2.20f, rate)), std::memory_order_relaxed);
    }
}

void set_hand_ik(Handle16 ped, int side, float dr, float df, float dz, float weight)
{
    if (!g_ready) return;
    if (dr != dr || df != df || dz != dz || weight != weight) return;
    uint8_t raw[16];
    handle_bytes(ped, raw);
    Slot* sl = slot_of(raw);
    if (!sl) return;
    const double ts = anim_now_s();
    auto set_one = [&](int idx) {
        HandIKSlot& ik = sl->hand_ik[idx];
        ik.dx.store(std::fmax(-0.38f, std::fmin(0.38f, dr)), std::memory_order_relaxed);
        ik.dy.store(std::fmax(-0.38f, std::fmin(0.38f, df)), std::memory_order_relaxed);
        ik.dz.store(std::fmax(-0.38f, std::fmin(0.38f, dz)), std::memory_order_relaxed);
        ik.w.store(std::fmax(0.0f, std::fmin(1.0f, weight)), std::memory_order_relaxed);
        ik.stamp.store(ts, std::memory_order_release);
    };
    if (side == 0) set_one(0);
    else if (side == 1) set_one(1);
    else { set_one(0); set_one(1); }
}

void clear_hand_ik(Handle16 ped)
{
    if (!g_ready) return;
    uint8_t raw[16];
    handle_bytes(ped, raw);
    if (Slot* sl = slot_of(raw))
        ::clear_hand_ik(*sl);
}

bool probe_contact(Handle16 ped_a, Handle16 ped_b, const char* bone_a, const char* bone_b,
                   float t0, float t1, int n_pts, ProbeResult& out)
{
    out = ProbeResult{};
    if (!g_ready || !bone_a || !bone_b) return false;
    uint8_t ha[16], hb[16];
    handle_bytes(ped_a, ha);
    handle_bytes(ped_b, hb);
    Slot* sa = slot_of(ha);
    Slot* sb = slot_of(hb);
    Active* aa = sa ? sa->cur.load(std::memory_order_acquire) : nullptr;
    Active* ab = sb ? sb->cur.load(std::memory_order_acquire) : nullptr;
    if (!aa || !ab || !aa->clip || !ab->clip ||
        aa->prep.load(std::memory_order_acquire) != 1 || ab->prep.load(std::memory_order_acquire) != 1)
        return false;

    auto side_of = [](const char* bn) -> int {
        if (std::strstr(bn, "_L_")) return 0;
        if (std::strstr(bn, "_R_")) return 1;
        return -1;
    };
    const int side_a = side_of(bone_a);
    const int side_b = side_of(bone_b);
    void* pa = seh_handle_to_entity(g.handle_to_entity, ha);
    void* pb = seh_handle_to_entity(g.handle_to_entity, hb);
    const int idx_a = pa ? seh_bone_index(g.bone_index, pa, joaat(bone_a)) : -1;
    const int idx_b = pb ? seh_bone_index(g.bone_index, pb, joaat(bone_b)) : -1;
    if (idx_a < 0 || idx_b < 0) return false;

    const int n_req = std::clamp(n_pts, 1, 8);
    out.pts.reserve(static_cast<size_t>(n_req));
    for (int k = 0; k < n_req; ++k) {
        const float u = (n_req > 1) ? (static_cast<float>(k) / static_cast<float>(n_req - 1)) : 0.0f;
        const float tk = t0 + (t1 - t0) * u;
        V3 pos_a{}, pos_b{}, sh_a{}, sh_b{}, wr_a{}, wr_b{};
        bool ok_a = false, ok_b = false;
        {
            std::unique_lock lk(aa->mtx);
            if (k == 0) {
                out.skel_a = aa->rt.bones;
                if (!aa->rt.probe_arm_reach(aa->skel, side_a, out.rmin_a, out.rmax_a)) { out.rmin_a = out.rmax_a = 0.0f; }
            }
            ok_a = aa->rt.probe_bone_pos(*aa->clip, aa->skel, idx_a, tk, pos_a, side_a, &sh_a, &wr_a);
        }
        {
            std::unique_lock lk(ab->mtx);
            if (k == 0) {
                out.skel_b = ab->rt.bones;
                if (!ab->rt.probe_arm_reach(ab->skel, side_b, out.rmin_b, out.rmax_b)) { out.rmin_b = out.rmax_b = 0.0f; }
            }
            ok_b = ab->rt.probe_bone_pos(*ab->clip, ab->skel, idx_b, tk, pos_b, side_b, &sh_b, &wr_b);
        }
        if (!ok_a || !ok_b) return false;
        ProbeSample ps{};
        ps.t = tk;
        ps.ax = pos_a.x; ps.ay = pos_a.y; ps.az = pos_a.z;
        ps.bx = pos_b.x; ps.by = pos_b.y; ps.bz = pos_b.z;
        ps.sax = sh_a.x; ps.say = sh_a.y; ps.saz = sh_a.z;
        ps.sbx = sh_b.x; ps.sby = sh_b.y; ps.sbz = sh_b.z;
        ps.wax = wr_a.x; ps.way = wr_a.y; ps.waz = wr_a.z;
        ps.wbx = wr_b.x; ps.wby = wr_b.y; ps.wbz = wr_b.z;
        out.pts.push_back(ps);
    }
    out.ready = true;
    return true;
}

void preload(const std::vector<std::string>& clip_names)
{
    if (!g_ready) return;
    int loaded = 0;
    for (const std::string& name : clip_names) {
        if (name.empty()) continue;
        if (g.clips.find(name) == g.clips.end()) {
            std::string err;
            if (get_clip(name, err)) ++loaded;
        } else {
            g.clip_used[name] = now_s();
        }
    }
    if (loaded > 0)
        plog(VISE_LOG_INFO, "vi-emotes: preloaded %d clip(s) into RAM cache (%zu total)", loaded, g.clips.size());
}

bool clip_exists(const std::string& clip_name)
{
    if (clip_name.empty()) return false;
    std::wstring wn(clip_name.begin(), clip_name.end());
    for (const auto& dir : g.poses_dirs) {
        const std::wstring full = dir + wn + L".vian";
        const DWORD attr = GetFileAttributesW(full.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY))
            return true;
    }
    return false;
}

void scan_peds(Handle16 player_ped, float cx, float cy, float cz, float radius, std::vector<Handle16>& out)
{
    out.clear();
    if (!g_ready || (!g.ped_grid_ready && !g.ped_pool_ready) || !g.entity_to_handle) return;
    uint8_t praw[16];
    handle_bytes(player_ped, praw);
    void* p_entity = seh_handle_to_entity(g.handle_to_entity, praw);
    std::vector<void*> ordered;
    ordered.reserve(1024);
    if (g.ped_grid_ready) {
        std::vector<void*> gpeds(1024);
        std::vector<float> gd2(1024);
        const int n_grid = seh_query_ped_grid(g.base, g.query_ped_grid, cx, cy, cz, radius, gpeds.data(), gd2.data(), 1024);
        std::vector<int> idx(static_cast<size_t>(n_grid));
        for (int i = 0; i < n_grid; ++i) idx[static_cast<size_t>(i)] = i;
        std::sort(idx.begin(), idx.end(), [&](int a, int b) { return gd2[static_cast<size_t>(a)] < gd2[static_cast<size_t>(b)]; });
        for (int i : idx) ordered.push_back(gpeds[static_cast<size_t>(i)]);
    }
    if (g.ped_pool_ready && p_entity) {
        std::vector<void*> ppeds(1024);
        const int n_pool = seh_scan_entity_ped_pool(g.base, p_entity, ppeds.data(), 1024);
        for (int i = 0; i < n_pool; ++i) ordered.push_back(ppeds[static_cast<size_t>(i)]);
    }
    std::vector<void*> seen;
    seen.reserve(ordered.size());
    for (void* p : ordered) {
        if (!p || p == p_entity) continue;
        if (std::find(seen.begin(), seen.end(), p) != seen.end()) continue;
        seen.push_back(p);
        uint8_t h[16];
        if (seh_entity_to_handle(g.entity_to_handle, p, h) && seh_handle_to_entity(g.handle_to_entity, h) == p) {
            Handle16 hh{};
            std::memcpy(&hh.a, h, 8);
            std::memcpy(&hh.b, h + 8, 8);
            out.push_back(hh);
            if (out.size() >= 768) break;
        }
    }
}

bool music_available() { return g_music.available(); }

bool music_play(const std::wstring& intro_wav, const std::wstring& loop_wav, bool should_loop, float volume)
{
    return g_music.play(intro_wav, loop_wav, should_loop, volume, g.paused.load(std::memory_order_acquire));
}

void music_set_volume(float volume) { g_music.set_volume(volume); }
void music_stop() { g_music.stop(); }

void set_external_paused(bool paused)
{
    g.luau_paused.store(paused, std::memory_order_release);
    update_effective_pause();
}

void sfx_play(const std::wstring& wav_path, float volume) { g_sfx.play(wav_path, volume); }

bool is_paused() { return g.paused.load(std::memory_order_acquire); }
bool is_shop_open() { return g.last_reported_shop; }

int active_slot_count()
{
    int n = 0;
    for (const Slot& sl : g.slots)
        if (sl.cur.load(std::memory_order_relaxed)) ++n;
    return n;
}

void set_wheel_gate(bool open, bool hold)
{
    if (open) {
        install_input_gate_hooks();
        g.wheel_hold.store(true, std::memory_order_release);
        g.wheel_open.store(true, std::memory_order_release);
    } else {
        g.wheel_open.store(false, std::memory_order_release);
        g.wheel_hold.store(hold, std::memory_order_release);
        g.wheel_lock_until_ms.store(GetTickCount64() + 350u, std::memory_order_release);
    }
    sync_gate_active_byte();
}

void set_wheel_gate_hold(bool hold)
{
    g.wheel_hold.store(hold, std::memory_order_release);
    if (!hold)
        g.wheel_lock_until_ms.store(GetTickCount64() + 200u, std::memory_order_release);
    sync_gate_active_byte();
}

bool get_sniffed_pad(SniffedPad& out)
{
    out = SniffedPad{};
    const uint64_t now = GetTickCount64();
    uint32_t b = 0;
    int lx = 0, ly = 0, rx = 0, ry = 0;
    bool any = false;
    {
        std::lock_guard lk(g_sniff_mtx);
        for (const SniffSlot& s : g_sniff_slots) {
            if (!s.h || s.stamp_ms == 0 || (now - s.stamp_ms) > 600u) continue;
            any = true;
            b |= s.bits;
            // Pick whole (x,y) stick vector by magnitude squared — NEVER mix X from one handle with Y from another!
            if (s.lx_i * s.lx_i + s.ly_i * s.ly_i > lx * lx + ly * ly) { lx = s.lx_i; ly = s.ly_i; }
            if (s.rx_i * s.rx_i + s.ry_i * s.ry_i > rx * rx + ry * ry) { rx = s.rx_i; ry = s.ry_i; }
        }
    }
    if (!any) return false;
    out.active = true;
    out.dleft = (b & (1u << 0)) != 0;
    out.a     = (b & (1u << 1)) != 0;
    out.b     = (b & (1u << 2)) != 0;
    out.x     = (b & (1u << 3)) != 0;
    out.y     = (b & (1u << 4)) != 0;
    out.lb    = (b & (1u << 5)) != 0;
    out.rb    = (b & (1u << 6)) != 0;
    out.lt    = (b & (1u << 7)) != 0;
    out.rt    = (b & (1u << 8)) != 0;
    out.lx    = static_cast<float>(lx) * 0.001f;
    out.ly    = static_cast<float>(ly) * 0.001f;
    out.rx    = static_cast<float>(rx) * 0.001f;
    out.ry    = static_cast<float>(ry) * 0.001f;
    return true;
}

} // namespace vi_pose
'''

out = header + "\n" + part_a + "\n" + status_stub + "\n" + part_b + "\n" + part_c + "\n" + part_d + "\n" + sfx_and_api
DST.write_text(out, encoding="utf-8")
print(f"Wrote {DST} ({len(out.splitlines())} lines)")
