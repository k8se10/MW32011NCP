#pragma once

// MW32011NCP Core API (plugin API v2, 2026-12-11) -- full access to the NCP mod itself.
//
// The process-level API in mw3ncp_plugin_api.h gives a plugin the game process: hooks, memory, pattern scanning.
// This header is the other half: the NCP mod's own state and services, through plain C function pointers (nothing
// but C types crosses the DLL boundary). Get it with api->GetCoreApi() inside MW3NCP_PluginInit. That call returns
// NULL when the NCP core mod (plugins\mw32011ncp.dll) is not installed, so check it. Every function pointer below
// is non-NULL in a table whose coreApiVersion matches; new functions are only ever appended, and coreApiVersion
// goes up when they are, so test the version before using a newer field.
//
// Threading: unless a function says otherwise, call it from the game's own threads you were invoked on (a frame
// callback, a GSC callback, a hook). The functions are thread-safe against NCP's own state but do not block.
//
// Same opt-in as every plugin: this is only reachable by a plugin DLL the player chose to load. See
// plugin_api/docs/safety.md.

#ifdef __cplusplus
extern "C" {
#endif

// v1 (2026-12-11): identity, config, live state, input, UI, events, GetNcpAddress.
// v2 (2026-12-12): plugin intercommunication -- a message bus (PluginMessage*) and a shared blob store
// (SharedBlob*) so plugins can talk to each other and to the mod without knowing who else is loaded.
// v3 (2026-12-13): AddDeviceResetCallback, so a plugin that owns GPU resources can release them; frame callbacks
// now run only while the back buffer is the render target (they used to run on the offscreen blur passes too).
// v4 (2026-12-15): AddPmoveTickListener -- backed internally by "NativeHookIW5", a small generic pre/post broker
// on the engine's own per-tick movement call. Single player only. This replaces feature-specific toggles (noclip,
// etc.) living in the core mod: the core mod's own MinHook detour on this native function is the only one (MinHook
// allows exactly one hook per target), but it now just relays to every registered listener before and after
// calling through, instead of doing feature logic itself. A listener gets the raw address of the tick's
// player-state pointer and reads/writes it with the process API it already has (ReadMemory/WriteMemory) -- the
// core mod carries no domain knowledge of what a listener does with it. Intended for dev-only plugins (see
// dev_plugins/) that would otherwise need their own hook on a target the core mod already owns.
// v5 (2026-12-15): the read-only surface dev_plugins/glyph_editor needs, now that the F2/F3 glyph-position
// editor itself lives there instead of in the core mod. GetFocusedGlyphHint wraps the core mod's own shared,
// debounced "what menu item is really focused right now" lookup (load-bearing for the real glyph-substitution
// feature too, so it stays in the core mod); GetManualGlyphPosition reads the real calibrated-position table so
// a plugin can seed a drag handle from an existing calibration instead of starting blind; SetSwallowMouseClicks
// is a narrow toggle (mouse clicks only, unlike SetUiCapture which holds the whole game's input) so a plugin can
// stop a drag click from also reaching the real menu's own native mouse handling underneath it.
// v6 (2026-12-15): the three remaining F-key dev triggers moved out of the core mod's own WndProc --
// TriggerSelfMemoryDump/TriggerSelfSamplingProfile/TriggerGpuCapture (real, already-shipped capture actions;
// only the hotkey-watching and the [Developer] gate moved) and SetAiSpawnDisabled/GetAiSpawnDisabled (the real
// ai_disableSpawn dvar write, same reasoning -- a dev plugin owns the F4 toggle, the core mod still does the
// actual write). None of these need NativeHookIW5: they were never riding on a native hook the core mod
// exclusively owns, just a WM_KEYDOWN check in the core mod's own WndProc subclass.
// v7 (2026-12-21): the first-person pass. AddViewmodelPassCallback runs a callback inside the game's own frame, right
// after it draws the player's gun and hands and before the world: what you draw there with the game's own camera
// (GetPassView) and depth buffer sits behind the gun and is covered by the world wherever the world is nearer, like
// real scene geometry. AcquireViewmodelMask gives the gun's shape as a texture, for effects drawn later (scene pass)
// that must not cover the gun. Both share the core mod's one hook on that draw with ray tracing, on or off.
// v10 (2026-12-30): SetMovesWithCamera. And frame callbacks come whatever size the game draws at: v0.0.7 only called them
// while the back buffer was the render target, which without render scale is never the case.
#define MW3NCP_CORE_API_VERSION 11u

// Which game executable NCP is running in.
#define MW3NCP_GAME_UNKNOWN 0
#define MW3NCP_GAME_SP 1 // iw5sp.exe: Campaign, Spec Ops, Survival
#define MW3NCP_GAME_MP 2 // iw5mp.exe: Multiplayer

// Modal flags (same values as the loader's own update prompt uses).
#define MW3NCP_MODAL_CANCELABLE 1u // Esc / B closes it (choice becomes 2)
#define MW3NCP_MODAL_BUSY 2u       // nothing closes it; your code closes it

// MW3NCP_CoreAPI::ModalTakeChoice results.
#define MW3NCP_MODAL_CHOICE_NONE 0
#define MW3NCP_MODAL_CHOICE_CONFIRMED 1 // Enter / Space / click / A
#define MW3NCP_MODAL_CHOICE_CANCELLED 2 // Esc / B

// The main view's camera, in game units (1 unit is about an inch, Z is up). A pixel at screen position (u, v), with
// u and v from 0 to 1, whose scene depth is d, is at the world position
//   origin + (forward + right * ((2u - 1) * tanHalfFovX) + up * ((1 - 2v) * tanHalfFovY)) * d
typedef struct MW3NCP_Camera {
    float origin[3];
    float right[3], up[3], forward[3]; // unit vectors
    float tanHalfFovX, tanHalfFovY;
} MW3NCP_Camera;

// One entity placed in the map file (spawn points, triggers, script points, props the scripts use).
typedef struct MW3NCP_MapEntity {
    char classname[64];
    char targetname[64];
    char target[64];
    char model[64];
    float origin[3];
    float angles[3];
    int hasOrigin;
} MW3NCP_MapEntity;

// One light placed in the map.
typedef struct MW3NCP_MapLight {
    int type; // 1 sun, 2 spot, 3 omni
    float color[3];
    float origin[3];
    float direction[3];
    float radius;
    float cosHalfFovOuter, cosHalfFovInner;
} MW3NCP_MapLight;

typedef struct MW3NCP_MapHit {
    float position[3];
    float normal[3]; // faces the ray's start
    float distance;
    int isStaticModel; // 0 = a world surface
} MW3NCP_MapHit;

// The mouse, for a plugin's own on-screen menu. x and y are in the window's client area (width by height), which can
// differ in size from the back buffer.
typedef struct MW3NCP_UiMouse {
    int x, y;
    int width, height;
    int leftDown, rightDown;
    int wheel; // notches since the last call
} MW3NCP_UiMouse;

// XInput button bits, as in <xinput.h> (XINPUT_GAMEPAD_*), reported by GetControllerState.
typedef struct MW3NCP_ControllerState {
    unsigned int connected;      // 1 when a controller is connected and polling
    unsigned short buttons;      // raw XINPUT_GAMEPAD_* bits (physical buttons, before any layout preset)
    unsigned char leftTrigger;   // 0-255
    unsigned char rightTrigger;  // 0-255
    float leftX, leftY;          // sticks in [-1, 1], deadzone and response curve already applied by NCP
    float rightX, rightY;
} MW3NCP_ControllerState;

// Called on the game's render thread after NCP drew its own overlay and just before the game's real EndScene, only
// while the back buffer is the render target. That is normally once per frame, but the game can end more than one
// back-buffer scene in a frame, so time animations from a clock, not by counting calls. device is the IDirect3DDevice9* (it is a DXVK device under GraphicsApi=Vulkan). You may issue draw calls
// on it; restore any state you change. Keep it fast.
typedef void (*MW3NCP_FrameCallback)(void* d3dDevice);

// The game's own camera inside the first-person pass (v7). Matrices are row-major, row-vector (D3D) convention: a
// position goes through mul(float4(p, 1), viewProjection). The game draws relative to the camera: when cameraRelative
// is 1, subtract cameraOrigin from world positions before the matrix (doing it on the CPU also keeps precision).
// Depth is standard (near 0, far 1), the near plane is about 4 units.
typedef struct MW3NCP_PassView {
    float view[16], projection[16], viewProjection[16];
    float cameraOrigin[3]; // world position of the camera
    int cameraRelative;
} MW3NCP_PassView;

// Called for every GSC notify the game's script VM sends (VM_Notify), on the game's script thread, with the notify
// name resolved from the script string table (for example "death", "wave_started", "armory_opened") and the entity
// id the notify was sent on. Only notifies whose name resolves are delivered. Fires thousands of times a minute in
// play: filter on name first and return immediately for the rest. Read-only: the call is a view of the notify, it
// cannot cancel it. (NCP's policy on GSC: reading and observing existing script state is allowed, injecting new
// script behavior is not part of this API.)
typedef void (*MW3NCP_GscNotifyCallback)(const char* name, unsigned int ownerId);

// Called right before the game resets its D3D9 device (resolution or video-settings change), and right after it has
// thrown the device away and made a new one. Release every D3DPOOL_DEFAULT resource and state block you hold on
// device, or the reset fails and the game cannot change its video mode. Create them again in your next frame
// callback. On the recreation path device is the NEW device: release what you hold, do not draw.
typedef void (*MW3NCP_DeviceResetCallback)(void* d3dDevice);

// Called when a message is published (PluginMessagePublish) on a topic you subscribed to (PluginMessageSubscribe),
// on the thread of whoever published it -- usually a frame or GSC callback, but do not assume one. senderName is
// the publisher's own module file name (e.g. "my_plugin.dll"), or "" if it could not be resolved. data/size are
// only valid for the duration of the call: copy them if you need them afterwards.
typedef void (*MW3NCP_PluginMessageCallback)(const char* topic, const void* data, unsigned int size,
                                             const char* senderName);

// Called around the engine's own per-tick movement call (NativeHookIW5's one broker on that native function),
// single player only. phase is 0 just before the real call (read/write playerStatePtr now to affect this tick)
// and 1 just after (undo whatever you changed, so the rest of the game keeps seeing the real state). playerStatePtr
// is the raw address of the tick's player-state pointer-to-pointer; dereference and index it yourself with
// ReadMemory/WriteMemory the same way the core mod's own hooks do. Called every real tick while a level is live --
// keep it fast, and never assume you are the only listener.
typedef void (*MW3NCP_PmoveTickCallback)(int phase, unsigned long long playerStatePtr);

typedef enum MW3NCP_LevelBuildState {
    MW3NCP_LEVEL_NONE = 0,
    MW3NCP_LEVEL_WAITING = 1, // another copy of the game is building
    MW3NCP_LEVEL_BUILDING = 2,
    MW3NCP_LEVEL_DONE = 3,
    MW3NCP_LEVEL_FAILED = 4
} MW3NCP_LevelBuildState;

typedef struct MW3NCP_CoreAPI {
    unsigned int coreApiVersion; // MW3NCP_CORE_API_VERSION when the table was built
    unsigned int structSize;     // sizeof(MW3NCP_CoreAPI) in the host's build

    // ---- Identity ---------------------------------------------------------------------------------------------
    const char* (*GetVersion)(void);   // NCP's version string, e.g. "0.0.6-x64". Valid for the process lifetime.
    int (*IsReleaseBuild)(void);       // 1 for an official release build, 0 for a developer build
    int (*GetGameExecutable)(void);    // MW3NCP_GAME_*

    // ---- Config (mw3ncp_config.ini) ---------------------------------------------------------------------------
    // NCP re-reads the file within about a second of a change, so ConfigSetString applies live for hot-reloadable
    // keys. Section and key names are exactly as in the file.
    int (*ConfigGetInt)(const char* section, const char* key, int defaultValue);
    // Copies the value into out (always NUL-terminated, truncated to outSize) and returns the length copied.
    unsigned long (*ConfigGetString)(const char* section, const char* key, const char* defaultValue, char* out,
                                     unsigned long outSize);
    // Returns 1 on success. Writes the file. Do not call it every frame.
    int (*ConfigSetString)(const char* section, const char* key, const char* value);

    // ---- Live state -------------------------------------------------------------------------------------------
    int (*GetControllerState)(MW3NCP_ControllerState* out); // 1 when out was filled (a controller is connected, and the player lets NCP use it)
    int (*IsMenuActive)(void);       // 1 while a menu has the game's input
    int (*IsGameplayPaused)(void);   // 1 while the gameplay tick has stopped (pause menu open)
    int (*IsInSurvivalMode)(void);   // 1 on a Survival map (SP only)

    // ---- Input ------------------------------------------------------------------------------------------------
    // Posts a real WM_KEYDOWN/WM_KEYUP for a virtual-key code to the game window, exactly what a keyboard does.
    int (*SendKey)(unsigned int virtualKey, int down);
    // Runs ONE native bind-dispatcher case (the same call NCP's own controller buttons use, which also sends the
    // command notify GSC scripts wait on). A held command has a down case and an up case: call the down case when
    // the button goes down and the up case when it comes up (for example +attack is 1 then 2). Commands with no
    // up case (weapnext, 0x42) are called once. Case numbers are index + 1 in the game's bind-name table; the ones
    // NCP uses are listed in plugin_api/docs/native-binds.md. Returns 1 when the dispatcher was called. SP only
    // (returns 0 under Multiplayer or if the dispatcher did not resolve). The game only acts on it in a level.
    int (*DispatchBind)(int caseNumber);

    // ---- UI ---------------------------------------------------------------------------------------------------
    void (*ShowToast)(const char* text, unsigned long durationMs); // on-screen message, same style as NCP's own
    // Tagged modals. Pick a tag of your own at or above 0x10000 (NCP's own use 0x4E435055 and below). A modal with
    // the same tag is replaced, not stacked. Poll ModalTakeChoice for the result.
    void (*ModalShow)(int tag, const char* text, unsigned int flags);
    int (*ModalUpdate)(int tag, const char* text, unsigned int flags); // 1 when the modal was showing
    void (*ModalClose)(int tag);
    int (*ModalTakeChoice)(int tag); // MW3NCP_MODAL_CHOICE_*; reading it consumes the result

    // ---- Events -----------------------------------------------------------------------------------------------
    // Add returns 1 on success (0 if the table is full or the pointer is NULL or already added). Remove returns 1
    // when it was registered. No limit on the number of callbacks. Remove them in MW3NCP_PluginShutdown.
    int (*AddFrameCallback)(MW3NCP_FrameCallback callback);
    int (*RemoveFrameCallback)(MW3NCP_FrameCallback callback);
    int (*AddGscNotifyCallback)(MW3NCP_GscNotifyCallback callback);
    int (*RemoveGscNotifyCallback)(MW3NCP_GscNotifyCallback callback);

    // ---- Internals --------------------------------------------------------------------------------------------
    // Addresses NCP has already resolved in the game (by signature scan), so a plugin can use them without
    // repeating the scan. Names: see plugin_api/docs/core-api.md ("Resolved addresses"). Returns NULL when the name
    // is unknown or NCP has not resolved it in this process. Addresses are only valid in the current process.
    void* (*GetNcpAddress)(const char* name);

    // ---- Plugin intercommunication (v2) ------------------------------------------------------------------------
    // A small message bus and a shared key/value blob store so plugins can talk to each other and to the mod,
    // without needing to know which other plugins (if any) are loaded. There is exactly one bus and one blob
    // store per game process -- every plugin shares the same ones, not one each.
    //
    // Messages: PluginMessagePublish fans a message out SYNCHRONOUSLY, on the calling thread, to every current
    // subscriber of that exact topic plus every subscriber of the wildcard topic "*" (receives everything). A
    // subscriber that faults is removed, the same policy as a frame/GSC callback. Topics and payloads are
    // plugins' own convention; NCP does not interpret them. Remove your subscriptions in MW3NCP_PluginShutdown.
    int (*PluginMessageSubscribe)(const char* topic, MW3NCP_PluginMessageCallback callback);
    int (*PluginMessageUnsubscribe)(const char* topic, MW3NCP_PluginMessageCallback callback);
    int (*PluginMessagePublish)(const char* topic, const void* data, unsigned int size);  // size capped at 4096,
                                                                                           // 0 on an oversized payload

    // Shared blobs: a small, named, in-memory key/value store (any number of entries, up to 64 KiB each) any plugin can read
    // or write -- the closest thing to shared memory this API offers, without handing out raw pointers between
    // plugins or process-wide shared memory. Lives for the game session; gone when the process exits.
    // SharedBlobGet copies into out (truncated to outSize) and returns the blob's REAL size, 0 if the name does
    // not exist -- call it once with outSize 0 to size a buffer, then again to read it.
    // SharedBlobSet copies data in (NCP owns the storage, not you); size 0 deletes the entry. Returns 1 on
    // success, 0 if the name doesn't exist (for a delete), the store is full, or size exceeds 64 KiB.
    unsigned int (*SharedBlobGet)(const char* name, void* out, unsigned int outSize);
    int (*SharedBlobSet)(const char* name, const void* data, unsigned int size);

    // ---- Device lifetime (v3) ----------------------------------------------------------------------------------
    int (*AddDeviceResetCallback)(MW3NCP_DeviceResetCallback callback);
    int (*RemoveDeviceResetCallback)(MW3NCP_DeviceResetCallback callback);

    // ---- World space (v3, single player) -------------------------------------------------------------------------
    // Call RequestSceneAccess once in MW3NCP_PluginInit before using the three functions below; it switches on the
    // camera and depth capture they need. Returns 0 under Multiplayer.
    int (*RequestSceneAccess)(void);
    // Called once per frame after the 3D scene is drawn and before the HUD, in a level with no menu open. The
    // render target is the scene image (its size can differ from the screen's with render scaling), so what you
    // draw sits under the HUD and crosshair. Restore any state you change.
    int (*AddScenePassCallback)(MW3NCP_FrameCallback callback);
    int (*RemoveScenePassCallback)(MW3NCP_FrameCallback callback);
    int (*GetSceneCamera)(MW3NCP_Camera* out); // 1 when out was filled; call from a scene pass
    // The scene's linear depth as an R32F IDirect3DTexture9*: distance along the camera's forward axis in game
    // units, sampled by screen position (point filtering). 0 or a very large value means sky. NULL until the game
    // has drawn it. Adds a reference: Release it before your callback returns, do not keep it.
    void* (*AcquireSceneDepthTexture)(void);

    // ---- The loaded map (v3, single player) -----------------------------------------------------------------------
    // Read from the map's own assets, not from the screen: it covers the whole level, behind you included. Call
    // RequestMapData once (PluginInit). State: 0 no level, 1 loading (entities and lights usable), 2 ready
    // (RaycastMap usable). The geometry is what gets drawn (world surfaces and static models), not collision.
    int (*RequestMapData)(void); // 0 under Multiplayer
    int (*GetMapState)(void);
    int (*GetMapName)(char* out, int size); // e.g. "maps/mp/mp_dome.d3dbsp"; returns the length
    int (*GetMapEntityCount)(void);
    int (*GetMapEntity)(int index, MW3NCP_MapEntity* out);
    int (*GetMapLightCount)(void);
    int (*GetMapLight)(int index, MW3NCP_MapLight* out);
    // Nearest surface along the ray within maxDistance. direction does not need to be normalised.
    int (*RaycastMap)(const float origin[3], const float direction[3], float maxDistance, MW3NCP_MapHit* out);

    // ---- A plugin's own menu (v3) ---------------------------------------------------------------------------------
    // While on, the game gets no new key or button presses, its view does not turn and controller gameplay input is
    // held. Call with 1 every frame while the menu is open (it lapses after a second without that, so a broken menu cannot
    // lock the player out) and with 0 when it closes. Pad input still held then stays ignored until it is let go.
    // One flag for all plugins.
    void (*SetUiCapture)(int on);
    int (*GetUiMouse)(MW3NCP_UiMouse* out); // 1 when out was filled

    // ---- NativeHookIW5 (v4, single player) --------------------------------------------------------------------
    int (*AddPmoveTickListener)(MW3NCP_PmoveTickCallback callback);
    int (*RemovePmoveTickListener)(MW3NCP_PmoveTickCallback callback);

    // ---- Glyph calibration (v5) --------------------------------------------------------------------------------
    // 1 when a menu item is genuinely, stably focused right now (debounced over several frames, so a transient
    // misread during a menu transition never reports a different item for an instant); 0 otherwise, and the
    // out-params are left untouched.
    int (*GetFocusedGlyphHint)(char* outGroupName, int outGroupNameSize, int* outDepth, int* outIndex,
                                int* outSiblingCount);
    // 1 when (groupName, depth, index, siblingCount) already has a calibrated position in the real table; 0 and
    // outX/outY untouched otherwise.
    int (*GetManualGlyphPosition)(const char* groupName, int depth, int index, int siblingCount, float* outX,
                                   float* outY);
    // While on, the real game never sees mouse input at all (move, buttons, wheel; GetCursorPos/SetCapture/
    // ClipCursor are isolated too, so a mouse-driven look/drag accumulator inside the game stops updating) --
    // keyboard, controller and menu navigation are unaffected. Turn off when done, or the game stays mouse-blind.
    // One flag for all plugins, same shape as SetUiCapture (which is broader: it also holds keyboard/controller).
    void (*SetSwallowMouseClicks)(int on);

    // Gameplay hints (Interact/ReadyUp/Reload/Mantle/Qte -- slotName; "Default"/"Condensed" -- roleName).
    // GetGameplayHintDrawPosition: 1 and fills outTextX/Y, outIconX/Y with this slot's current (already-nudged)
    // handle position if it drew this frame; 0 otherwise. GetGameplayHintNudge: 1 and fills the current nudge
    // values (seed a drag from where it already sits). SetGameplayHintNudge: writes a new nudge -- applied by
    // the core mod's own real draw code every frame from then on, same as a shipped calibration value.
    int (*GetGameplayHintDrawPosition)(const char* slotName, const char* roleName, float* outTextX,
                                        float* outTextY, float* outIconX, float* outIconY);
    int (*GetGameplayHintNudge)(const char* slotName, const char* roleName, float* outTextNudgeX,
                                 float* outTextNudgeY, float* outIconNudgeX, float* outIconNudgeY);
    void (*SetGameplayHintNudge)(const char* slotName, const char* roleName, float textNudgeX, float textNudgeY,
                                  float iconNudgeX, float iconNudgeY);

    // ---- Dev capture triggers (v6) -----------------------------------------------------------------------------
    // Each is a real, already-shipped capture action; call it in response to your own key, right where the core
    // mod's own WndProc used to check VK_F9/F10/F11. Can be slow (a memory dump can be GBs) -- call from a frame
    // callback's key-edge check, not every frame.
    void (*TriggerSelfMemoryDump)(void);        // was F9: a full process memory dump next to the DLL
    void (*TriggerSelfSamplingProfile)(void);   // was F10: an in-process CPU sampling profile
    void (*TriggerGpuCapture)(void);            // was F11: a RenderDoc frame capture, if RenderDoc is attached
    // ai_disableSpawn (blocks new AI from spawning -- also an easy Survival round-skip). SetAiSpawnDisabled does
    // the real dvar write and returns 1 on success, 0 if the write path is unavailable (the toggle is not
    // applied in that case); GetAiSpawnDisabled reads the current state back for your own status display.
    int (*SetAiSpawnDisabled)(int on);
    int (*GetAiSpawnDisabled)(void);

    // ---- The first-person pass (v7, single player) ----------------------------------------------------------------
    // Called once per frame inside the game's 3D pass, right after it draws the player's gun and hands and before it
    // draws the world. The render target is the game's scene target and its depth buffer holds only the gun so far.
    // Draw with depth test and depth write on (LESSEQUAL) and GetPassView's matrix: you end up behind the gun, and the
    // world drawn next covers you wherever it is nearer. The game's lighting, fog and post effects are not applied to
    // what you draw (light it yourself). Restore every state you change, render targets and depth surface included.
    // Not called while no gun is drawn (no viewmodel list), so keep a fallback (e.g. the scene pass) for that.
    int (*AddViewmodelPassCallback)(MW3NCP_FrameCallback callback);
    int (*RemoveViewmodelPassCallback)(MW3NCP_FrameCallback callback);
    int (*GetPassView)(MW3NCP_PassView* out); // 1 when filled; only inside a viewmodel-pass callback
    // The gun and hands as an A8R8G8B8 IDirect3DTexture9*: white where they are, black elsewhere, the game's internal
    // render size (sample it by screen position, it lines up with a scene pass at any render scale). For effects drawn
    // after the scene (scene pass) that must not cover the gun. NULL until it has been drawn: the first call switches it
    // on, so call it once in PluginInit too. Adds a reference: Release it before your callback returns.
    void* (*AcquireViewmodelMask)(void);

    // ---- Temporary settings (v8) -----------------------------------------------------------------------------------
    // Lays your value over the player's own setting, in memory only: mw3ncp_config.ini is never written for it. Call it
    // before you load your level, or in it; every setting NCP re-reads while the game runs takes effect within a tick.
    // NCP puts the player's own values back by itself once they are in the main menu again after a level (left, over or
    // disconnected), or when no level was reached within two minutes; after a crash the next launch has them anyway.
    // Returns 1 when taken, 0 for a setting plugins may not change: [Plugins], [Firewall], [Developer], updates, turning
    // the controller off, and what is only read at launch (ModZones, GraphicsApi, PreferredGpuName). Up to 48 at a time.
    // While any are in force NCP does not save its settings. ConfigGetInt/ConfigGetString return the value in force.
    int (*ConfigOverride)(const char* section, const char* key, const char* value);
    void (*ConfigOverridesClear)(void); // puts the player's own back now

    // ---- Levels built on the player's PC (v9, single player) -------------------------------------------------------------
    // A level made of the game's own maps, models or animations must not be shipped: it holds game content. Ship a recipe
    // instead, and NCP builds the level out of the player's own files, in the background, while they play or after a restart.
    // folder is below plugins\ ("my_level" for plugins\my_level) and holds recipe.py, a program for the Python that comes
    // with NCP (NumPy and Pillow are there, nothing else is). It gets one argument, the path of a json file: "game", "zones"
    // (the folder with the game's .ff files in the player's language), "tools" (Linker.exe, Unlinker.exe, raw\iw5), "recipe"
    // (its own folder), "work" (scratch space, deleted afterwards), "out", "levels". It writes <level>.ff for every level
    // into "out" and ends with 0. A line "NCP <percent> <what it is doing>" on its output is what GetLevelBuild tells.
    // levels: names divided by ';', each begins with "ncp" or "so_ncp" (small letters, digits, _), none the game has itself.
    // They end up in plugins\levels, where NCP opens them without any setting. needMb: free disk space it takes meanwhile.
    // Returns 1 when it was started, 0 for a wrong name or while another one is being built. One runs at a time, for all
    // copies of the game on the PC, below normal priority; it ends with the game and starts over when you ask again.
    // tools/level_builder/README.md has an example. List the finished files as "leaves" of your add-on.
    int (*StartLevelBuild)(const char* folder, const char* levels, unsigned int needMb);
    int (*GetLevelBuild)(int* percent, char* text, unsigned int textSize); // an MW3NCP_LevelBuildState; text: what it does, or what went wrong
    void (*CancelLevelBuild)(void);

    // ---- DLSS (v10) ----------------------------------------------------------------------------------------------
    // Say 1 while you show something that moves along with the camera (the player's own body, the inside of a vehicle that
    // carries them), and 0 when it is gone. DLSS builds each picture out of the ones before and takes such a thing for one
    // that stands in the world, so it smears. While it is 1 and the camera moves, older pictures are not used. It costs
    // some smoothness of edges, so say it only while the thing is really seen. No effect without DLSS.
    void (*SetMovesWithCamera)(int on);

    // ---- World effects while a menu is open (v11) ------------------------------------------------------------------
    // Scene passes stop while a menu is open. Something that belongs to the world (water, a prop) would vanish with the
    // pause menu: say 1 for your scene pass and it is called then, too, as long as a level is running. Let it stand still
    // while IsGameplayPaused() says 1. Call it after AddScenePassCallback; returns 0 when that callback is not added.
    int (*SetScenePassInMenus)(MW3NCP_FrameCallback callback, int on);
} MW3NCP_CoreAPI;

#ifdef __cplusplus
} // extern "C"
#endif
