# System-by-system audit (started 2026-12-07)

Direct instruction: "surgical inspection per system is actually neccesary given the amount of issues you find upon each ... across the proj". Every system reviewed so far (input, issue #22; texture upscaling, issue #23) turned up real defects, so each system gets its own pass.

**Method, per system** (the "RE what the code expects" standard):
1. Read every line of the system's own code, not a skim.
2. For each call into the game, D3D9, Windows or a library: confirm the contract it relies on (inputs, required state, threading, lifetime, failure modes), from the game's own disassembly or the API's documentation, and check that our code meets it.
3. Check against real data wherever it exists (logs, staged captures, crash dumps, config files).
4. Fix what is wrong. Build. Unit-test anything that can run outside the game. Record findings in `known_issues_x64.md` and a PATCHNOTES entry.
5. Mark the system's row below. "Done" means reviewed and fixed, build-verified. It does not mean live-tested unless the row says so.

Ordered by exposure: code every player runs by default comes first. The frozen x86 line (`analog_input_hooks.cpp`, x86-only branches) is out of scope.

| # | System | Main files | Runs by default? | Status |
|---|---|---|---|---|
| 1 | DLL bootstrap and export forwarding | `dllmain.cpp`, `forward_stubs_x64.asm`, `game_exe_detect.*` | Yes, every launch | Done 2026-12-07 (build-verified) |
| 2 | D3D9 device hooks and window subclass | `d3d9_hook.cpp` | Yes | Done 2026-12-07 (build-verified) |
| 3 | Config: parse, migrate, hot-reload | `mod_config.*`, `ncp_safe_sprintf.h` | Yes | Done 2026-12-08 (build-verified) |
| 4 | Signature scanning | `signature_scan.*` | Yes | Done 2026-12-08 (build-verified) |
| 5 | Controller input: integration points | `analog_input_hooks_x64.cpp` (input) | Yes | Done, issue #22 (build-verified) |
| 6 | Controller polling, DualSense, rumble | `controller_input.*`, `dualsense_input.*`, `rumble.*` | Yes | `controller_input` done 2026-12-08 (build-verified); `dualsense_input`/`rumble` pending |
| 7 | Overlay/HUD: glyphs, modals, watermark, cursor | `overlay_hud.*` | Yes | Pending |
| 8 | Netcode security plugin and plugin loader | `security/`, `plugin_loader.*`, `mw3ncp_plugin_api.h` | Yes (security plugin) | Pending |
| 9 | Performance: frame pacing, wait coalescing, IWD read cache | `frame_pacing_x64.cpp`, `wait_coalescing_x64.cpp`, `iwd_read_cache_x64.cpp` | Check config defaults | Pending |
| 10 | Engine limit hooks: image pool expansion, image scratch | `analog_input_hooks_x64.cpp` (pool/scratch) | Yes | Scratch done (issue #23); pool pending |
| 11 | Visual suite: render scale, FSR RCAS, motion blur, SMAA, dvar writes | `overlay_hud.cpp` (post), `*_ps.h`, `dvar_write_x64.cpp` | Opt-in | Pending |
| 12 | Vulkan/DXVK backend and Streamline/DLSS | `dxvk_*`, `streamline_*` | Vulkan is SP default | Pending |
| 13 | Options screen and settings sync | `real_settings.*`, `staged_settings.*`, `vanilla_settings_*`, `native_config_backup.cpp`, `options_*` | Opt-in | Pending |
| 14 | Diagnostics: hang watchdog, profilers, render-loop/GPU/VRAM diag, benchmark, RenderDoc | `hang_watchdog_x64.cpp`, `self_sampling_profiler_x64.cpp`, `render_loop_diag_x64.cpp`, `gpu_timing_probe_x64.cpp`, `vram_diag.*`, `frame_benchmark.*`, `renderdoc_capture_x64.cpp` | Some always on | Pending |
| 15 | Texture upscaling (ESRGAN) | `texture_upscale_*`, `texture_viewport_capture.*`, `texture_capture_staging.*`, `texture_precache_orchestrator.*`, `tools/texture_cache_builder` | Opt-in | Done, issue #23 rounds 1-2 (build/unit-tested) |
| 16 | Asset capture | `asset_capture.*` | Opt-in / dev | Pending |
| 17 | Dev tools (never shipped) | `tools/*` except the cache builder | No | Lowest priority |

## Findings

### 1. DLL bootstrap and export forwarding (2026-12-07)
Checked: init order in `DllMain` (log -> config -> native config backup -> fonts -> exe detection -> real d3d9/DXVK load -> exports -> `MH_Initialize` -> per-exe hooks -> plugins), the export forwarders against the real export tables of both the vendored DXVK and `System32\d3d9.dll`, exe detection against the live log, and `DLL_PROCESS_DETACH` against Microsoft's DllMain rules.
- **Fixed: a missing forwarded export jumped to address 0.** Both shipped `d3d9.dll`s export all 16 forwarded functions (checked), but `DxvkUseBundledFile=1` accepts any DXVK build. A missing export now gets a "not available" stub (`D3DERR_NOTAVAILABLE` plus a null output pointer for the two `HRESULT` creators, zero for the rest). x64 only; the frozen x86 `stdcall` forwarders would need exact argument counts.
- **Fixed: cleanup during process termination.** On termination every other thread is already gone, possibly holding a lock, and DllMain must not call `FreeLibrary`. Detach now only flushes the log in that case; full cleanup still runs for an explicit unload.
- Checked, no change: everything runs under the loader lock at process start (d3d9 is a static import), so the `LoadLibrary`/`MH_EnableHook` calls inside `DllMain` happen while the process is still effectively single-threaded. That is outside Microsoft's guidance but has been stable since day one; moving init out of DllMain is a larger redesign, not a fix.
- Known limits, not fixed: `GetModuleFileNameA(..., MAX_PATH)` is used project-wide, so an install path over 260 characters, or with characters outside the system ANSI code page, would break exe detection and every path built from it (config, log, caches). Uncommon for a Steam library; would need a project-wide wide-char path change.

### 2. D3D9 device hooks and window subclass (2026-12-07)
Checked: the `CreateDevice` vtable hook, device recreation (the game destroys and recreates the device on a display-mode change instead of calling `Reset`; the live log shows two `CreateDevice` calls), the `Reset` hook, the window subclass and its timer, the `GetCursorPos`/`SetCapture`/`ClipCursor` hooks, the startup/welcome/outdated modals, and the hotkeys handled in the window procedure.
- **Fixed: F9 and F10 were live for every player.** F9 writes a full memory dump of the game (can be several GB, and the game stalls while it writes) into the game folder; F10 starts the sampling profiler. Both are developer tools. They now need `[Experimental] DevHotkeys=1` (default 0, config v49). F11 was already safe: it does nothing unless RenderDoc was set up.
- **Fixed: the "Started" toast re-appeared on every resolution change**, because the startup message ran for every device creation. It now runs for the first device only.
- Checked, no change: the `EndScene`/`Reset` vtable hooks install once and stay valid across recreation (every device of the same class shares the same functions, for both the system D3D9 and DXVK). The `Reset` hook releases our cached textures before the real `Reset`.
- **Found, belongs to system 12:** DXVK creates a new Vulkan device for every D3D9 device (`dxvk/src/d3d9/d3d9_interface.cpp:413`), but the Vulkan handles and Streamline's `slSetVulkanInfo` are resolved only for the first device. After a resolution change under Vulkan, Streamline/DLSS and the GPU timing probe hold handles to a destroyed device.

### 3. Config: parse, migrate, hot-reload (2026-12-07; hot-reload threading 2026-12-08)
Checked: the INI template against every reader (a script pairs each `Key=%x` with its argument in order and each `Read*`/`GetPrivateProfile*` call with its field): 110 keys, 110 format specifiers, 110 arguments, every written key read back into the same field. The live INI holds the same 109 keys (v47, before `DevHotkeys`). Locale is not a risk: our DLL links the CRT statically, so its locale stays "C" whatever the game does (and the game never calls `setlocale`).
- **Fixed: non-finite floats were accepted.** `strtof` parses `nan`, `inf` and `1e39` (as infinity), and `ClampFloatSetting` let NaN through because every comparison with NaN is false. All float readers now reject non-finite values and keep the default; the clamp catches NaN.
- **Fixed: five floats had no range check**: both look sensitivities (min 0), `FsrSharpenStrength` (0-1, as documented), `MotionBlurStrength` and `MotionBlurCenterFalloff` (min 0), `ReverbWetScale` (0-1; its consumer already clamped). Out-of-range values now show in the config-issues modal like every other setting.
- Note: `[Video] DxvkUseBundledFile` is read but never written to the INI, so it is a hidden key (dev use).
- Hot-reload threading (2026-12-08). The watcher thread stats the file once a second and sets a pending flag; `CheckConfigHotReload` (called from `InjectMenuInputTick`, the WndProc tick, reachable on x64) consumes it and runs `LoadModConfig` on that thread.
- **Fixed: our own writes could be reported as an external edit.** `SaveModConfig` (options screen, `overlay_hud.cpp`) updated the watcher's baseline write time without the watcher's lock, and neither it nor the post-reload refresh cleared the pending flag. A watcher poll landing between the write and the baseline update caused a second reload and a spurious "Config Reloaded" toast. One helper, `RecordOwnConfigWrite`, now updates the baseline and clears the flag under the lock. The lock is now a statically initialized `SRWLOCK`, valid from any thread before the watcher starts (the old `CRITICAL_SECTION` was only initialized when the WndProc tick first ran).
- Checked, no change: `ModConfig` has no heap members (the two font names are fixed 64-byte arrays), so a reload racing a reader on another thread can at worst see one half-copied font name for a frame, never freed memory. Aligned 4-byte fields are written atomically. `SyncVanillaSettingsToIni` has no callers; the other `WritePrivateProfileString` calls write `mw3ncp_state.ini`, a separate file.
- Known limit, not fixed: the watcher takes its first baseline when it starts (first WndProc tick), so an edit made in the few seconds between `DllMain` reading the file and that tick is not picked up until the next edit.

### 4. Signature scanning (2026-12-08)

- `signature_scan.cpp` read in full. The parser rejects malformed tokens; the scan requires exactly `expectedOccurrences` matches and stops early once ambiguous; `FindPatternInMainModule` walks the PE header for `SizeOfImage`. Log buffers are 1024 bytes and `sprintf_s` truncates via `ncp_safe_sprintf.h`. No change needed.
- Real data: every hex-signature literal in `proxy_d3d9/src` and `security/` (103, adjacent literals joined) was scanned offline against the on-disk `iw5sp.exe` and `iw5mp.exe` (sections mapped at their RVAs). 100 match exactly once in the binary they target. The live log (2026-10-31) shows 83 OK and 6 FAILED: 3 are the security plugin's MP-only signatures under SP (expected), 3 are real bugs.
- **Fixed: three signatures were ambiguous in both binaries, so their features never ran.**
  - `kMasterSequencerReactivationSignature` matched 6 times in SP and MP, so `SkipRedundantMasterSequencerReactivation` never ran since it was added on 2026-09-26, including the test that credited it with ~10% fps (the gain came from the other skips tested that day). Now resolved by the function's unique prologue (0x14018a240 SP, 0x1401b0150 MP), then the call site searched in its first 0x400 bytes (one hit each, +0x1E1 SP, +0x1E9 MP). Because this makes it run for the first time, untested, and its sibling `SkipRedundantShadowActivation` broke shadows once it ran, its default is now 0; config v49->v50 resets an existing `=1` once.
  - `kRenderWait1Signature` (5x/5x) and `kWorkerWaitSignature` (2x SP, 5x MP): the render-thread `WaitForSingleObject(1)` precision and the archive worker's priority restore never ran. Both now carry leading context and are unique in both exes; the SP return addresses equal the source project's fixed RVAs (iw5sp+0x24AA36, +0x24A6B7, read from its public `runtime.hpp`). MP matches are byte-identical apart from displacements.
- **Fixed: the archive priority boost never came back down.** `NotifyArchiveIoActivityX64` raises a reading thread to ABOVE_NORMAL and relies on the worker-idle wait to restore it. With that site unresolved, the in-function restore re-boosted in the same call, so a boosted thread stayed above normal all session. The boost now only happens when the restore site resolved.
- Note, not changed: the security plugin scans its MP-only signatures under SP too, logging 3 harmless "0 matches" lines per SP launch.
- The 2026-09-27 `signature_resolution_sp_mp_2026-09-27.txt` already listed the 6/5/2 hit counts; the code comments read them as fine. Lesson: a resolution table is only useful if every multi-hit row is treated as a failure.

### 6. Controller polling (2026-12-08, `controller_input.*` part)

- `controller_input.cpp`/`.h` read in full. Threads: poll thread (XInput/DualSense reads), vibration thread (writes), callers on the main thread (WndProc, gameplay tick) and the render thread (overlay modal-dismiss check).
- **Fixed: a controller that disconnected mid-press left controls held.** Disconnect only set `connected = false` and kept the last sticks/buttons in the cache. Both tick hooks (`Hook_MovementTick`, `Hook_MovementTickMP`) return early when disconnected, and Fire/ADS/Reload kbuttons, the synthetic Jump/Interact keys and Melee/Lethal/Tactical only release when a tick sees the button go up, so a pad dropping out (wireless battery, cable) kept Fire held until a replug. Also, `overlay_hud.cpp`'s modal-dismiss check reads the buttons without the return value and its comment assumed they were zeroed. Now a disconnect zeroes the snapshot and reports "connected, nothing held" for 500ms before flipping to disconnected (`ApplyDisconnectedToCache`), so every consumer releases through its normal path. Limitation: unplugging while no gameplay tick runs (paused, loading) releases on the next tick after reconnect instead.
- **Fixed: first-call init race.** `EnsurePollThreadStarted`/`EnsureVibrationThreadStarted` used a plain `static bool` set before `InitializeCriticalSection`, while the getters are called from the main and render threads. A second first-caller could enter an uninitialized lock (same class as the 2026-09-29 `IsInFlight` crash). Now `InitOnceExecuteOnce`.
- **Fixed: auto-detected glyph style lost on hot-reload.** Detection runs once at source lock and writes `g_modConfig.glyphStyle`; a reload re-read `GlyphStyle` from the ini and reverted it for the session. The detected style is now remembered and re-applied by `LoadModConfig`.
- Checked, no change: DualSense stick scaling (`int16 * 256`, inputs are -128..127, max 32512, inside `SHORT`; issue #77's overflow stays fixed); `Controller_RequestPoll`'s unsynchronized throttle tick is a benign race; vibration-thread handoff is correctly locked. Stale header comments ("slot 0") corrected.
