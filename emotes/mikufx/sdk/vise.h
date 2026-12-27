#ifndef VISE_H
#define VISE_H

/*
 * VISE public C ABI.
 *
 * Plugins talk to the host through this header only. No C++ types, no
 * exceptions, and no raw pointers into the game image cross this boundary.
 * See docs/abi.md for versioning and lifetime rules.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VISE_ABI_MAJOR 1
#define VISE_ABI_MINOR 10

#if defined(_WIN32)
#  define VISE_CALL __cdecl
#  ifdef VISE_BUILDING_CORE
#    define VISE_EXPORT __declspec(dllexport)
#  else
#    define VISE_EXPORT __declspec(dllimport)
#  endif
#  define VISE_PLUGIN_EXPORT __declspec(dllexport)
#else
#  define VISE_CALL
#  if defined(VISE_BUILDING_CORE)
#    define VISE_EXPORT __attribute__((visibility("default")))
#  else
#    define VISE_EXPORT
#  endif
#  define VISE_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

typedef enum vise_status {
    VISE_OK = 0,
    VISE_ERR_INVALID_ARG = 1,
    VISE_ERR_ABI_MISMATCH = 2,
    VISE_ERR_NOT_SUPPORTED = 3,
    VISE_ERR_ALREADY_REGISTERED = 4,
    VISE_ERR_OUT_OF_MEMORY = 5,
    VISE_ERR_NOT_FOUND = 6,
    VISE_ERR_UNAVAILABLE = 7,
    VISE_ERR_INTERNAL = 8
} vise_status_t;

/* Borrowed view. Valid only for the duration of the call, unless a
 * function's docs say otherwise. data may be NULL when len is 0. */
typedef struct vise_str_view {
    const char *data;
    size_t len;
} vise_str_view_t;

/* Opaque generation-counted handle. id == 0 is never a valid object. */
typedef struct vise_handle {
    uint32_t id;
    uint32_t generation;
} vise_handle_t;

typedef enum vise_log_level {
    VISE_LOG_TRACE = 0,
    VISE_LOG_DEBUG = 1,
    VISE_LOG_INFO = 2,
    VISE_LOG_WARN = 3,
    VISE_LOG_ERROR = 4
} vise_log_level_t;

/* Host log history (ABI 1.7). The host keeps the most recent
 * VISE_LOG_HISTORY_LINES lines it wrote to its log, each cut to at most
 * VISE_LOG_HISTORY_LINE_BYTES bytes. */
#define VISE_LOG_HISTORY_LINES      512u
#define VISE_LOG_HISTORY_LINE_BYTES 2048u

/* Receives one stored host log line from read_log (ABI 1.7). sequence starts
 * at 1 and grows by one per line. message is a borrowed UTF-8 view without
 * the level prefix or line break, valid only for this call. */
typedef void (VISE_CALL *vise_log_line_fn)(
    void *user,
    uint64_t sequence,
    vise_log_level_t level,
    vise_str_view_t message);

/* dt_seconds is the time since the previous tick delivered to this callback. */
typedef void (VISE_CALL *vise_tick_fn)(void *user, double dt_seconds);

/* Called on the overlay thread once the shared UI is up. May be a no-op
 * until the DX12 host lands. */
typedef void (VISE_CALL *vise_ui_fn)(void *user);

/* Limits and flags for the host event bus (ABI 1.3). */
#define VISE_EVENT_MAX_NAME_BYTES    128u
#define VISE_EVENT_MAX_PAYLOAD_BYTES 32768u

enum {
    VISE_EVENT_EMIT_NONE         = 0u,
    /* Always enqueue for delivery on the script tick thread instead of
     * delivering synchronously when called inside a script tick. */
    VISE_EVENT_EMIT_DEFERRED     = 1u << 0u,
    /* Skip subscriptions owned by the calling plugin. */
    VISE_EVENT_EMIT_EXCLUDE_SELF = 1u << 1u
};

/* Invoked on the script tick thread when a matching host event is delivered.
 * name and payload_json are borrowed UTF-8 views valid only for this call.
 * payload_json is empty (len == 0) when no payload / nil was supplied, or a
 * UTF-8 JSON value otherwise. */
typedef void (VISE_CALL *vise_event_fn)(
    void *user,
    vise_str_view_t name,
    vise_str_view_t payload_json);

/* Entry point for a cooperative native script fiber (ABI 1.4).
 * Runs on the script tick thread; call host->script_wait(ctx, ms) to yield.
 * Returning from this function completes the fiber cleanly. */
typedef void (VISE_CALL *vise_script_fn)(void *user);

/* Text horizontal alignment values for vise_draw_api_v1::draw_text (ABI 1.4). */
enum {
    VISE_TEXT_ALIGN_LEFT   = 0,
    VISE_TEXT_ALIGN_CENTER = 1,
    VISE_TEXT_ALIGN_RIGHT  = 2
};

/* Weights of the overlay's default typeface for vise_draw_api_v1::draw_text_px
 * (ABI 1.8). Any other value draws regular. */
enum {
    VISE_TEXT_WEIGHT_REGULAR  = 0,
    VISE_TEXT_WEIGHT_SEMIBOLD = 1,
    VISE_TEXT_WEIGHT_BOLD     = 2
};

/* 2D immediate-mode overlay drawing primitives passed to vise_hud_fn (ABI 1.4).
 * Coordinates are in pixels (origin top-left); RGBA channels are 0.0f..1.0f.
 * Borrowed table valid only for the duration of the vise_hud_fn callback. */
/* Gradient directions for vise_draw_api_v1::draw_rect_gradient (ABI 1.10). */
enum {
    VISE_GRADIENT_HORIZONTAL = 0, /* Left (r0..a0) -> Right (r1..a1) */
    VISE_GRADIENT_VERTICAL   = 1  /* Top (r0..a0) -> Bottom (r1..a1) */
};

typedef struct vise_draw_api_v1 {
    uint32_t size; /* sizeof(vise_draw_api_v1) */
    void *ctx;
    float viewport_width;
    float viewport_height;

    void (VISE_CALL *draw_rect)(
        void *ctx,
        float x, float y, float w, float h,
        float r, float g, float b, float a,
        float rounding);

    void (VISE_CALL *draw_rect_outline)(
        void *ctx,
        float x, float y, float w, float h,
        float r, float g, float b, float a,
        float rounding, float thickness);

    void (VISE_CALL *draw_line)(
        void *ctx,
        float x1, float y1, float x2, float y2,
        float r, float g, float b, float a,
        float thickness);

    void (VISE_CALL *draw_text)(
        void *ctx,
        float x, float y,
        vise_str_view_t text,
        float font_scale,
        float r, float g, float b, float a,
        int32_t align);

    void (VISE_CALL *measure_text)(
        void *ctx,
        vise_str_view_t text,
        float font_scale,
        float *out_width,
        float *out_height);

    /* ABI 1.8: text in the overlay's default typeface at size_px pixels and a
     * VISE_TEXT_WEIGHT_*, from glyphs rasterised at (or within an eighth of) that
     * size. A weight is rasterised the first time it is asked for and shows from
     * the next frame; until then the text is drawn regular. A size that is not
     * finite and positive draws nothing and measures 0. Present when
     * size >= offsetof(vise_draw_api_v1, measure_text_px) + sizeof(void *). */
    void (VISE_CALL *draw_text_px)(
        void *ctx,
        float x, float y,
        vise_str_view_t text,
        float size_px,
        int32_t weight,
        float r, float g, float b, float a,
        int32_t align);

    void (VISE_CALL *measure_text_px)(
        void *ctx,
        vise_str_view_t text,
        float size_px,
        int32_t weight,
        float *out_width,
        float *out_height);

    /* ABI 1.10: hardware linear gradient rect, clip rect stack, and RGBA
     * canvas/sprite helpers backed by the DX12 ImGui overlay. Present when
     * size >= offsetof(vise_draw_api_v1, destroy_canvas) + sizeof(void *). */
    void (VISE_CALL *draw_rect_gradient)(
        void *ctx,
        float x, float y, float w, float h,
        float r0, float g0, float b0, float a0,
        float r1, float g1, float b1, float a1,
        int32_t direction);

    void (VISE_CALL *push_clip_rect)(
        void *ctx,
        float x, float y, float w, float h);

    void (VISE_CALL *pop_clip_rect)(
        void *ctx);

    uint32_t (VISE_CALL *create_canvas)(
        void *ctx,
        uint32_t width, uint32_t height);

    int32_t (VISE_CALL *update_canvas)(
        void *ctx,
        uint32_t canvas_id,
        const uint8_t *rgba, size_t byte_len,
        uint32_t stride_bytes);

    int32_t (VISE_CALL *draw_canvas)(
        void *ctx,
        uint32_t canvas_id,
        float x, float y, float w, float h,
        float r, float g, float b, float a);

    void (VISE_CALL *destroy_canvas)(
        void *ctx,
        uint32_t canvas_id);
} vise_draw_api_v1;

/* Per-frame 2D overlay / HUD draw callback invoked on the overlay render thread
 * even while the VISE overlay window is hidden (ABI 1.4). Do NOT invoke game
 * natives from this callback. */
typedef void (VISE_CALL *vise_hud_fn)(
    void *user,
    const vise_draw_api_v1 *draw);

/* Modifier bitflags for vise_key_fn (ABI 1.4). */
enum {
    VISE_KEY_MOD_NONE   = 0u,
    VISE_KEY_MOD_SHIFT  = 1u << 0u,
    VISE_KEY_MOD_CTRL   = 1u << 1u,
    VISE_KEY_MOD_ALT    = 1u << 2u,
    VISE_KEY_MOD_REPEAT = 1u << 3u
};

/* Invoked when a key is pressed (down == 1) or released (down == 0) in the
 * game window (ABI 1.4). May run on the game window thread: do NOT invoke
 * game natives directly; record state or emit a deferred event instead. */
typedef void (VISE_CALL *vise_key_fn)(
    void *user,
    uint32_t vk_code,
    int32_t down,
    uint32_t modifiers);

/* Native pause menu entry and command callbacks (ABI 1.5, "pause_menu" capability). */
#define VISE_PAUSE_ENTRY_MAX_LABEL_BYTES 255u

typedef enum vise_pause_command_kind {
    VISE_PAUSE_CMD_UNKNOWN = 0,
    VISE_PAUSE_CMD_ACCEPT  = 1  /* Accept / A / Enter on the pause menu */
} vise_pause_command_kind_t;

/* Command delivered to vise_pause_command_fn while an entry's custom settings
 * page is active. router and event are borrowed pointers valid only for the
 * duration of the callback. */
typedef struct vise_pause_command_v1 {
    uint32_t size;          /* sizeof(vise_pause_command_v1) */
    uint32_t kind;          /* vise_pause_command_kind_t */
    uint64_t event_rva;     /* Event vtable RVA relative to game image base, or 0 */
    void *router;           /* Borrowed game UI router pointer */
    void *event;            /* Borrowed game UI event pointer */
} vise_pause_command_v1;

/* Invoked when the player selects (Accept / A) this custom pause menu entry.
 * Return non-zero if the plugin handled the selection (suppressing VISE's
 * default page and the game's cloned Settings action), or 0 to pass through
 * to VISE and the game as usual. */
typedef int32_t (VISE_CALL *vise_pause_select_fn)(
    void *user,
    vise_handle_t entry);

/* Invoked for pause menu router commands while this entry's custom page is
 * active (set_pause_page_active(..., 1)). Return non-zero to consume the
 * command so VISE and the game do not act on it (e.g. Back/B closes the page
 * without unpausing); return 0 to pass through to VISE and the game as usual. */
typedef int32_t (VISE_CALL *vise_pause_command_fn)(
    void *user,
    vise_handle_t entry,
    const vise_pause_command_v1 *command);

/* ABI 1.5 callers retain their 48-byte prefix; incomplete tails are ignored. */
#define VISE_PAUSE_ENTRY_DESC_V15_SIZE 48u
#define VISE_PAUSE_ENTRY_DESC_ICON_SIZE 64u

typedef enum vise_pause_icon_kind {
    VISE_PAUSE_ICON_DEFAULT = 0, /* Clone Settings (stock child 5). */
    VISE_PAUSE_ICON_NONE = 1,    /* NOT_SUPPORTED: no verified hide operation. */
    VISE_PAUSE_ICON_STOCK = 2,   /* Clone stock child icon_index (0..5). */
    VISE_PAUSE_ICON_KEY = 3      /* NOT_SUPPORTED: reserved texture key. */
} vise_pause_icon_kind_t;

typedef struct vise_pause_entry_desc_v1 {
    uint32_t size;                    /* sizeof, or the ABI 1.5 prefix size */
    uint32_t flags;                   /* Reserved; must be 0 in ABI 1.5 */
    vise_str_view_t label;            /* 1..255 UTF-8 bytes, no control characters */
    vise_pause_select_fn on_select;   /* Required: selection callback */
    vise_pause_command_fn on_command; /* Optional: command handler while page active */
    void *user;                       /* Opaque pointer passed to callbacks */
    /* ABI 1.9: present when size >= VISE_PAUSE_ENTRY_DESC_ICON_SIZE. */
    uint32_t icon_kind;               /* vise_pause_icon_kind_t */
    uint32_t icon_index;              /* Stock source child, only for STOCK */
    uint64_t icon_key;                /* Reserved; KEY is not supported */
} vise_pause_entry_desc_v1;

/* A hook on one function of the matched game image (ABI 1.6, "hooks"
 * capability). The function is named by its offset from the image base
 * (target_image), so no pointer into the game crosses this boundary.
 *
 * detour is called in place of the function, on whatever thread the game
 * calls it from and outside the host's fault guard. It must take the
 * function's exact arguments and calling convention. *original receives an
 * address with that same signature that runs the function as it was; it is
 * written before the hook goes live and stays callable for the life of the
 * process, after unregister_hook too.
 *
 * expected is an optional check that the function is the one the plugin was
 * built for: registration fails unless the function starts with those bytes. */
#define VISE_HOOK_MAX_EXPECTED_BYTES 32u

typedef struct vise_hook_desc_v1 {
    uint32_t size;           /* Must be sizeof(vise_hook_desc_v1) */
    uint32_t flags;          /* Reserved; must be 0 in ABI 1.6 */
    uint64_t target_rva;     /* Function entry, relative to the game image base */
    void *detour;            /* Required: called instead of the function */
    void **original;         /* Optional: receives the way to call the original */
    const uint8_t *expected; /* Optional: bytes the function must start with */
    uint32_t expected_len;   /* 0, or 1..VISE_HOOK_MAX_EXPECTED_BYTES */
    uint32_t reserved;       /* Must be 0 */
} vise_hook_desc_v1;

/* Fixed-capacity, allocation-free call context for ABI 1.1 native and
 * typed interface calls. Each 64-bit slot matches an 8-byte RAGE script
 * stack cell (16-byte entity handles and 3D vectors span 2 consecutive slots). */
#define VISE_NATIVE_MAX_ARGS    32u
#define VISE_NATIVE_MAX_RETURNS 4u

typedef struct vise_native_ctx_v1 {
    uint32_t size;                             /* Must be sizeof(vise_native_ctx_v1) */
    uint32_t arg_count;                        /* 0..VISE_NATIVE_MAX_ARGS */
    uint32_t return_count;                     /* Written by host/handler: 0..VISE_NATIVE_MAX_RETURNS */
    uint32_t flags;                            /* Reserved; must be 0 in ABI 1.1 */
    uint64_t args[VISE_NATIVE_MAX_ARGS];       /* Caller-populated argument slots */
    uint64_t returns[VISE_NATIVE_MAX_RETURNS]; /* Host-populated return slots */
} vise_native_ctx_v1;

/* Matched target game image identity reported by the host (ABI 1.2). */
typedef struct vise_target_image_info_v1 {
    uint32_t size;          /* Must be sizeof(vise_target_image_info_v1) */
    uint32_t coff_timestamp;
    uint64_t base_address;
    uint64_t image_size;
    vise_str_view_t build;  /* Borrowed view valid for the life of the host session */
} vise_target_image_info_v1;

/*
 * Size-tagged host vtable. Always check size, abi_major, and abi_minor
 * before calling anything. ctx is an opaque host pointer; pass it back
 * as the first argument of every function in this struct.
 *
 * Major must match exactly. A host is usable if its minor is >= the
 * minor this plugin was compiled against and size >= sizeof(*host)
 * as known to the plugin.
 */
typedef struct vise_host_api_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;
    void *ctx;

    void (VISE_CALL *log)(
        void *ctx,
        vise_log_level_t level,
        vise_str_view_t message);

    vise_status_t (VISE_CALL *register_tick)(
        void *ctx,
        vise_tick_fn fn,
        void *user,
        vise_handle_t *out_handle);

    vise_status_t (VISE_CALL *unregister_tick)(
        void *ctx,
        vise_handle_t handle);

    /* out_present is set to 1 if the named capability is available, 0 if not.
     * Unknown names return VISE_OK and 0, not an error. */
    vise_status_t (VISE_CALL *query_capability)(
        void *ctx,
        vise_str_view_t name,
        int32_t *out_present);

    vise_status_t (VISE_CALL *register_ui)(
        void *ctx,
        vise_str_view_t tab_name,
        vise_ui_fn fn,
        void *user,
        vise_handle_t *out_handle);

    vise_status_t (VISE_CALL *unregister_ui)(
        void *ctx,
        vise_handle_t handle);

    /* --- Appended in ABI 1.1 --- */

    /* Invoke a 64-bit hash-addressed native on the active script thread. */
    vise_status_t (VISE_CALL *invoke_native)(
        void *ctx,
        uint64_t native_hash,
        vise_native_ctx_v1 *call_ctx);

    /* Invoke a typed interface virtual-slot method (type_id != 0, 0-based method_slot). */
    vise_status_t (VISE_CALL *invoke_interface)(
        void *ctx,
        uint32_t type_id,
        uint32_t method_slot,
        vise_native_ctx_v1 *call_ctx);

    /* Look up a canonical native name from the loaded build native map. */
    vise_status_t (VISE_CALL *resolve_native_name)(
        void *ctx,
        vise_str_view_t name,
        uint64_t *out_hash);

    /* --- Appended in ABI 1.2 --- */

    /* Sets *out_open to 1 while a VISE menu or UI capturing input is open, 0 otherwise. */
    vise_status_t (VISE_CALL *is_menu_open)(
        void *ctx,
        int32_t *out_open);

    /* Fills *out_info with the matched game image base, size, COFF timestamp,
     * and build string. Returns VISE_ERR_UNAVAILABLE when no target image is matched. */
    vise_status_t (VISE_CALL *target_image)(
        void *ctx,
        vise_target_image_info_v1 *out_info);

    /* --- Appended in ABI 1.3 --- */

    /* Subscribe to a named host event (1..VISE_EVENT_MAX_NAME_BYTES UTF-8 bytes
     * without NUL) or "*" to receive all host events. Callbacks always run on
     * the script tick thread with fault isolation. */
    vise_status_t (VISE_CALL *subscribe_event)(
        void *ctx,
        vise_str_view_t name,
        vise_event_fn fn,
        void *user,
        vise_handle_t *out_handle);

    /* Remove a host event subscription previously created by subscribe_event. */
    vise_status_t (VISE_CALL *unsubscribe_event)(
        void *ctx,
        vise_handle_t handle);

    /* Emit a named event (1..VISE_EVENT_MAX_NAME_BYTES bytes, not "*", no NUL)
     * with an optional UTF-8 JSON payload (0..VISE_EVENT_MAX_PAYLOAD_BYTES bytes,
     * no NUL). Delivers synchronously when called on the script tick thread
     * without VISE_EVENT_EMIT_DEFERRED; otherwise queues safely for the next
     * script tick (safe to call from any thread, init, or overlay UI). */
    vise_status_t (VISE_CALL *emit_event)(
        void *ctx,
        vise_str_view_t name,
        vise_str_view_t payload_json,
        uint32_t flags);

    /* --- Appended in ABI 1.4 --- */

    /* Spawn a cooperative script fiber owned by this plugin ("fibers" capability).
     * Runs on the script tick thread with native call access and fault isolation. */
    vise_status_t (VISE_CALL *register_script)(
        void *ctx,
        vise_script_fn fn,
        void *user,
        vise_handle_t *out_handle);

    /* Cancel a script fiber previously created by register_script. */
    vise_status_t (VISE_CALL *unregister_script)(
        void *ctx,
        vise_handle_t handle);

    /* Yield the currently running script fiber for ms milliseconds (0..60000).
     * 0 yields until the next tick. Returns VISE_ERR_UNAVAILABLE outside a fiber. */
    vise_status_t (VISE_CALL *script_wait)(
        void *ctx,
        double ms);

    /* Register a per-frame 2D HUD / overlay draw callback ("overlay_draw" capability).
     * Runs on the overlay render thread every frame even while the VISE menu is closed. */
    vise_status_t (VISE_CALL *register_hud)(
        void *ctx,
        vise_hud_fn fn,
        void *user,
        vise_handle_t *out_handle);

    /* Remove a HUD draw callback previously created by register_hud. */
    vise_status_t (VISE_CALL *unregister_hud)(
        void *ctx,
        vise_handle_t handle);

    /* Register a game-window keyboard event callback ("keyboard" capability). */
    vise_status_t (VISE_CALL *register_key)(
        void *ctx,
        vise_key_fn fn,
        void *user,
        vise_handle_t *out_handle);

    /* Remove a keyboard event callback previously created by register_key. */
    vise_status_t (VISE_CALL *unregister_key)(
        void *ctx,
        vise_handle_t handle);

    /* --- Appended in ABI 1.5 --- */

    /* Register a custom native pause menu entry ("pause_menu" capability).
     * Automatically unregistered on plugin shutdown or fault quarantine. */
    vise_status_t (VISE_CALL *register_pause_entry)(
        void *ctx,
        const vise_pause_entry_desc_v1 *desc,
        vise_handle_t *out_handle);

    /* Remove a pause menu entry previously created by register_pause_entry. */
    vise_status_t (VISE_CALL *unregister_pause_entry)(
        void *ctx,
        vise_handle_t handle);

    /* Mark this entry's custom settings page active (1) or inactive (0).
     * While active, pause menu commands are routed to the entry's on_command
     * callback before VISE or the game handles them. Only one entry may hold
     * active page ownership at a time. */
    vise_status_t (VISE_CALL *set_pause_page_active)(
        void *ctx,
        vise_handle_t handle,
        int32_t active);

    /* Close this entry's custom settings page and return focus to this same
     * pause menu entry without unpausing the game. Safe to call from
     * on_command (return non-zero to consume Back/B) or from a script tick. */
    vise_status_t (VISE_CALL *return_to_pause_entry)(
        void *ctx,
        vise_handle_t handle);

    /* --- Appended in ABI 1.6 --- */

    /* Hook a function of the matched game image ("hooks" capability; Windows
     * x64 only). Safe from any thread. Removed automatically on plugin
     * shutdown or fault quarantine, before vise_plugin_shutdown runs; a hook
     * that cannot be removed then stays in place but no longer enters the
     * detour (a call already inside it still finishes there).
     *
     * VISE_ERR_INVALID_ARG: a bad descriptor, an offset outside the image, or
     * a target or detour that is not executable memory.
     * VISE_ERR_NOT_FOUND: the function does not start with the expected bytes.
     * VISE_ERR_NOT_SUPPORTED: no "hooks" capability, or the function's first
     * instructions cannot be moved (the log says why).
     * VISE_ERR_ALREADY_REGISTERED: a plugin already hooks this function.
     * VISE_ERR_OUT_OF_MEMORY: no free hook, or no memory near the function.
     * VISE_ERR_UNAVAILABLE: the hook could not be written just now; retry. */
    vise_status_t (VISE_CALL *register_hook)(
        void *ctx,
        const vise_hook_desc_v1 *desc,
        vise_handle_t *out_handle);

    /* Remove a hook previously created by register_hook. A call already inside
     * the detour still finishes there; once it returns VISE_OK no new call
     * enters the detour. VISE_ERR_UNAVAILABLE means the function
     * could not be restored just now (something else patched over the hook, or
     * a thread is inside it); the hook stays in place and the handle stays
     * valid. */
    vise_status_t (VISE_CALL *unregister_hook)(
        void *ctx,
        vise_handle_t handle);

    /* --- Appended in ABI 1.7 --- */

    /* Read host log lines newer than after_sequence, oldest first ("log_read"
     * capability). Covers every line the host writes to vise.log, from the
     * core and from every plugin. fn runs synchronously on the calling thread,
     * outside host locks; lines it logs arrive on a later call. Pass 0 to read
     * all stored lines. *out_last_sequence receives the sequence of the last
     * line delivered, or after_sequence when nothing newer is stored; pass it
     * back on the next call. A gap between after_sequence and the first line
     * delivered means older lines left the history before they were read.
     * Safe from any thread, including init. */
    vise_status_t (VISE_CALL *read_log)(
        void *ctx,
        uint64_t after_sequence,
        vise_log_line_fn fn,
        void *user,
        uint64_t *out_last_sequence);
} vise_host_api_v1;

/* Pose FK override service (not a vise_host_api_v1 slot). The Luau plugin
 * exports vise_luau_set_anim_pose_bridge to bind or clear this table. NULL
 * clears it. A usable table has size >= sizeof(vise_anim_pose_api_v1). */
#define VISE_SERVICE_ANIM_POSE_V1 "vise.anim_pose.v1"

/* vise_anim_pose_override_v1::flags */
enum {
    VISE_ANIM_POSE_WRITE_ROTATION    = 1u << 0, /* rot_x..rot_w is a quaternion */
    VISE_ANIM_POSE_WRITE_TRANSLATION = 1u << 1, /* pos_x..pos_z */
    VISE_ANIM_POSE_ADDITIVE          = 1u << 2, /* otherwise replace */
    VISE_ANIM_POSE_WRITE_SCALE       = 1u << 3  /* scale_x..scale_z */
};

/* One bone on one ped. ttl_ms == 0 stays until clear_ped / clear_owner.
 * A positive ttl_ms expires that many milliseconds after set_override.
 * Callers set size to sizeof(vise_anim_pose_override_v1). A caller that
 * leaves VISE_ANIM_POSE_WRITE_SCALE clear may still pass the historical
 * size (offset of scale_x). WRITE_SCALE requires the full struct. The w
 * lane of the scale float4 is not part of this struct and is left as stored. */
typedef struct vise_anim_pose_override_v1 {
    uint32_t size;
    uint32_t bone;   /* JOAAT32 of the lowercased bone name */
    uint32_t flags;  /* VISE_ANIM_POSE_* */
    float weight;    /* 0..1 */
    float rot_x;
    float rot_y;
    float rot_z;
    float rot_w;
    float pos_x;
    float pos_y;
    float pos_z;
    int64_t ttl_ms;
    float scale_x;
    float scale_y;
    float scale_z;
} vise_anim_pose_override_v1;

/* Size-tagged. A table is usable when size >= sizeof(vise_anim_pose_api_v1),
 * ctx is non-NULL, and every function pointer below is non-NULL.
 * owner_tag is the caller's cookie; clear_owner drops every override it set. */
typedef struct vise_anim_pose_api_v1 {
    uint32_t size;
    uint32_t reserved; /* must be 0 */
    void *ctx;

    vise_status_t (VISE_CALL *set_override)(
        void *ctx,
        uint64_t ped,
        uint64_t owner_tag,
        const vise_anim_pose_override_v1 *override);

    vise_status_t (VISE_CALL *clear_ped)(
        void *ctx,
        uint64_t ped);

    vise_status_t (VISE_CALL *clear_owner)(
        void *ctx,
        uint64_t owner_tag);

    /* 1 when the pose FK hook is installed, 0 otherwise. */
    int32_t (VISE_CALL *is_hook_active)(void *ctx);
} vise_anim_pose_api_v1;

typedef struct vise_plugin_info_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;
    vise_str_view_t name;
    vise_str_view_t version;
    vise_str_view_t author;
} vise_plugin_info_v1;

/* Exported by every .asi as vise_plugin_init. Fill *info before returning.
 * The name/version/author views must remain valid for the life of the plugin. */
typedef vise_status_t (VISE_CALL *vise_plugin_entry_fn)(
    const vise_host_api_v1 *host,
    vise_plugin_info_v1 *info);

/* Optional vise_plugin_shutdown export. Called with the original host table
 * after init has returned VISE_OK, before the session or module is destroyed. */
typedef void (VISE_CALL *vise_plugin_shutdown_fn)(const vise_host_api_v1 *host);

#ifdef __cplusplus
#define VISE_PLUGIN_ENTRY_LINKAGE extern "C"
#else
#define VISE_PLUGIN_ENTRY_LINKAGE
#endif

#define VISE_PLUGIN_ENTRY \
    VISE_PLUGIN_ENTRY_LINKAGE VISE_PLUGIN_EXPORT vise_status_t VISE_CALL vise_plugin_init

#define VISE_PLUGIN_SHUTDOWN \
    VISE_PLUGIN_ENTRY_LINKAGE VISE_PLUGIN_EXPORT void VISE_CALL vise_plugin_shutdown

static inline int vise_handle_valid(vise_handle_t handle)
{
    return handle.id != 0;
}

static inline int vise_host_compatible(const vise_host_api_v1 *host)
{
    if (!host || host->size < sizeof(vise_host_api_v1))
        return 0;
    if (host->abi_major != VISE_ABI_MAJOR)
        return 0;
#if VISE_ABI_MINOR > 0
    if (host->abi_minor < VISE_ABI_MINOR)
        return 0;
#endif
    return 1;
}

static inline const char *vise_status_name(vise_status_t status)
{
    switch (status) {
    case VISE_OK:                    return "ok";
    case VISE_ERR_INVALID_ARG:       return "invalid_arg";
    case VISE_ERR_ABI_MISMATCH:      return "abi_mismatch";
    case VISE_ERR_NOT_SUPPORTED:     return "not_supported";
    case VISE_ERR_ALREADY_REGISTERED: return "already_registered";
    case VISE_ERR_OUT_OF_MEMORY:     return "out_of_memory";
    case VISE_ERR_NOT_FOUND:         return "not_found";
    case VISE_ERR_UNAVAILABLE:       return "unavailable";
    case VISE_ERR_INTERNAL:          return "internal";
    default:                         return "unknown";
    }
}

#ifdef __cplusplus
}
#endif

#endif /* VISE_H */
