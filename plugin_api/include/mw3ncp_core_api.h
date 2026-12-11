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

#define MW3NCP_CORE_API_VERSION 1u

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

// XInput button bits, as in <xinput.h> (XINPUT_GAMEPAD_*), reported by GetControllerState.
typedef struct MW3NCP_ControllerState {
    unsigned int connected;      // 1 when a controller is connected and polling
    unsigned short buttons;      // raw XINPUT_GAMEPAD_* bits (physical buttons, before any layout preset)
    unsigned char leftTrigger;   // 0-255
    unsigned char rightTrigger;  // 0-255
    float leftX, leftY;          // sticks in [-1, 1], deadzone and response curve already applied by NCP
    float rightX, rightY;
} MW3NCP_ControllerState;

// Called on the game's render thread once per frame, after NCP drew its own overlay and just before the game's real
// EndScene. device is the IDirect3DDevice9* (it is a DXVK device under GraphicsApi=Vulkan). You may issue draw calls
// on it; restore any state you change. Keep it fast.
typedef void (*MW3NCP_FrameCallback)(void* d3dDevice);

// Called for every GSC notify the game's script VM sends (VM_Notify), on the game's script thread, with the notify
// name resolved from the script string table (for example "death", "wave_started", "armory_opened") and the entity
// id the notify was sent on. Only notifies whose name resolves are delivered. Fires thousands of times a minute in
// play: filter on name first and return immediately for the rest. Read-only: the call is a view of the notify, it
// cannot cancel it. (NCP's policy on GSC: reading and observing existing script state is allowed, injecting new
// script behavior is not part of this API.)
typedef void (*MW3NCP_GscNotifyCallback)(const char* name, unsigned int ownerId);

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
    int (*GetControllerState)(MW3NCP_ControllerState* out); // 1 when out was filled (a controller is connected)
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
    // when it was registered. Up to 16 callbacks of each kind. Remove them in MW3NCP_PluginShutdown.
    int (*AddFrameCallback)(MW3NCP_FrameCallback callback);
    int (*RemoveFrameCallback)(MW3NCP_FrameCallback callback);
    int (*AddGscNotifyCallback)(MW3NCP_GscNotifyCallback callback);
    int (*RemoveGscNotifyCallback)(MW3NCP_GscNotifyCallback callback);

    // ---- Internals --------------------------------------------------------------------------------------------
    // Addresses NCP has already resolved in the game (by signature scan), so a plugin can use them without
    // repeating the scan. Names: see plugin_api/docs/core-api.md ("Resolved addresses"). Returns NULL when the name
    // is unknown or NCP has not resolved it in this process. Addresses are only valid in the current process.
    void* (*GetNcpAddress)(const char* name);
} MW3NCP_CoreAPI;

#ifdef __cplusplus
} // extern "C"
#endif
