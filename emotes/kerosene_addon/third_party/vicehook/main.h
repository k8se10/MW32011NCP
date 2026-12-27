// ViceHook SDK: the functions ViceHook.dll exports to plugins (.asi).
//
// The shape follows Script Hook V's SDK on purpose: register a script, loop
// with WAIT, call natives by their 64-bit id. Link against ViceHook.lib.
// This file and types.h are plain C11 too, for bindings (Rust's bindgen, Zig, C#): natives.h and nativecaller.h are
// C++ only.
#pragma once
#include <windows.h>
#include "types.h"

#ifdef __cplusplus
#define VH_EXTERN extern "C"
#else
#define VH_EXTERN extern
#endif
#ifdef VICEHOOK_BUILDING
#define VH_API VH_EXTERN __declspec(dllexport)
#else
#define VH_API VH_EXTERN __declspec(dllimport)
#endif
// A retired export: VH_API VH_DEPRECATED("use X") ... It keeps working for at least 12 months after (STABILITY.md),
// and the compiler warns a plugin that still calls it. Since ViceHook 0.12.0.
#define VH_DEPRECATED(why) __declspec(deprecated(why))

// ---- Scripts --------------------------------------------------------------
// A script's main function runs as a fiber on the game's script update
// thread. It must loop forever and call scriptWait() every iteration.
// scriptRegister and scriptUnregister: any thread, DllMain included.
VH_API void scriptRegister(HMODULE module, void (*main)());
VH_API void scriptUnregister(HMODULE module);
// Another script for the same module, in a fiber of its own beside the first, as in Script Hook V: the same as calling
// scriptRegister again. scriptUnregister ends them all. A null main is ignored (by scriptRegister too). Any thread,
// DllMain included. Since ViceHook 0.11.0 (GetProcAddress for older ones).
VH_API void scriptRegisterAdditionalThread(HMODULE module, void (*main)());
// Gives the frame back to the game; resumes after at least `ms` milliseconds
// (0 = next frame). Only valid inside a script's main fiber.
VH_API void scriptWait(DWORD ms);
#define WAIT(ms) scriptWait(ms)

// ---- Natives --------------------------------------------------------------
// Natives are called by their 64-bit id (see natives.h). Only from a script
// fiber. nativeCall returns the result cells (up to 16).
VH_API void nativeInit(uint64_t id);
VH_API void nativePush64(uint64_t cell);
VH_API uint64_t* nativeCall();
// TRUE when the id was found in the running game. Any thread, once ViceHook has started (not from DllMain).
VH_API BOOL nativeExists(uint64_t id);

// ---- Keyboard and pad -----------------------------------------------------
// Called on the script thread for each key transition while the game window
// has focus. Same signature as Script Hook V's KeyboardHandler. Pad buttons
// also arrive while the game is in plain view behind another program (gameInView). Pad buttons
// (see getPadState: XInput, and SDL 3 under larp) arrive here too, as VK_GAMEPAD_A ... VK_GAMEPAD_VIEW
// (winuser.h): A B X Y, the shoulders, the triggers, the d-pad, Menu and View.
// No keys reach plugins while ViceHook's console is open. Register and unregister from any thread; a handler
// unregistered off the script thread may still get that frame's keys.
typedef void (*KeyboardHandler)(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended,
                                BOOL isWithAlt, BOOL wasDownBefore, BOOL isUpNow);
VH_API void keyboardHandlerRegister(KeyboardHandler handler);
VH_API void keyboardHandlerUnregister(KeyboardHandler handler);
// Keeps input from the game for this frame: call it every frame you need it
// (it lapses on its own). The game reads the keyboard through the layer, which
// is blocked for every key; for pads only the d-pad, A and B are blocked: Xbox
// pads read through XInput, and under larp every pad it reads through SDL 3.
// blockGameInput and blockGameKey: any thread (the block is for the frame being built).
#define VH_BLOCK_KEYBOARD 1
#define VH_BLOCK_PAD_NAV 2
// VH_BLOCK_MOUSE (since ViceHook 0.12.0): mouse clicks and wheel turns over the game's window. A release whose press
// the game got still reaches it. getMouseState still sees them.
#define VH_BLOCK_MOUSE 4
// VH_BLOCK_MOUSE_POINTER (since ViceHook 1.0.0): VH_BLOCK_MOUSE, and while a layer holds the cursor for its camera
// (GetClipCursor gives a box of a few pixels at most: larp's keyboard-and-mouse mode hides the cursor and pins it to the
// window's centre) mouse moves are kept from the game too, and getMouseState's x and y follow the mouse from the
// window's centre: draw a pointer of your own there. Without such a layer it is VH_BLOCK_MOUSE.
#define VH_BLOCK_MOUSE_POINTER 8
VH_API void blockGameInput(uint32_t what);
// Keeps one key (a virtual-key code) from the game for this frame; call it every frame, per key, as above. Other keys
// still reach the game. Since ViceHook 0.9.0 (ViceMenu keeps its own keys from the game with it).
VH_API void blockGameKey(int vk);
// The text a press of key VK (a virtual-key code, as a KeyboardHandler gets it) types with the Shift, Ctrl and Alt keys
// held now, AltGr included, in the calling thread's keyboard layout: what ViceHook's console inserts. UTF-8 into OUT,
// cut to CAP bytes at a whole character; returns the whole length, 0 for a key that types nothing (F1, the arrows,
// Enter, Backspace, Ctrl+C, a dead key, a pad button) and for a VK above 255. Caps Lock is not read, and dead keys don't combine. Any thread. Since ViceHook 0.10.0
// (GetProcAddress for older ones).
VH_API int keyToText(DWORD vk, char* out, int cap);
// Every pad ViceHook reads, merged: XInput pads (Xbox pads, and anything
// DS4Windows or Steam shows as one) and, under a layer that reads controllers
// through SDL 3 (larp), the pads it sees, PlayStation pads included. Same layout
// as XINPUT_GAMEPAD: XINPUT_GAMEPAD_* button bits (A is cross, B circle), sticks
// -32768..32767 with up and right positive, triggers 0..255. Never blocked.
// FALSE, all zero, without a pad. Script thread only (from a script fiber or a
// keyboard handler): the merged state is kept without a lock; off it FALSE, all zero. Since ViceHook
// 0.6.0: a plugin that should also run under older builds looks it up with
// GetProcAddress(GetModuleHandleW(L"ViceHook.dll"), "getPadState").
typedef struct VhPad {
    WORD buttons;
    BYTE leftTrigger, rightTrigger;
    SHORT thumbLX, thumbLY, thumbRX, thumbRY;
} VhPad;
VH_STATIC_ASSERT(sizeof(VhPad) == 12, "VhPad keeps its size for good");
VH_API BOOL getPadState(VhPad* out);
// The kind of pad used last, for button prompts: VH_PAD_XBOX (any XInput pad), VH_PAD_PLAYSTATION (one the layer reads
// through SDL 3 as a PlayStation 3, 4 or 5 pad), VH_PAD_OTHER (another SDL pad), 0 before any pad was seen. Script
// thread only, as getPadState. Since ViceHook 0.12.0 (GetProcAddress for older ones).
#define VH_PAD_XBOX 1
#define VH_PAD_PLAYSTATION 2
#define VH_PAD_OTHER 3
VH_API int getPadKind();
// The mouse over the game's window: x and y from 0 to 1 of its client area (outside it they go past), inside, the
// buttons held (bit 0 left, 1 right, 2 middle) and wheel, a running total in WHEEL_DELTA units (120 a notch: compare
// with the last call). The buttons and the wheel count clicks kept from the game by VH_BLOCK_MOUSE too. Set size to
// sizeof(VhMouse) first. FALSE, with x, y and inside 0, while the game's window is not in front. Any thread. Since
// ViceHook 0.12.0 (GetProcAddress for older ones).
typedef struct VhMouse {
    uint32_t size;
    float x, y;
    BOOL inside;
    uint32_t buttons;
    int32_t wheel;
} VhMouse;
VH_STATIC_ASSERT(sizeof(VhMouse) == 24, "VhMouse keeps its size for good");
VH_API BOOL getMouseState(VhMouse* out);

// ---- Overlay drawing ------------------------------------------------------
// GTA VI has no script drawing natives, so ViceHook draws a 2D overlay on top
// of the game window. Coordinates are 0..1 of the window, origin top left.
// Draw every frame you want it shown; the list is cleared each frame.
// The drawing calls take any thread: from another one, the item lands in the frame being built.
// rgba = 0xRRGGBBAA (alpha 0 = skip, anything else is drawn).
VH_API void drawRect(float x, float y, float w, float h, uint32_t rgba);
// size: text height as a fraction of window height. align: 0 left, 1 centre, 2 right.
VH_API void drawText(const char* utf8, float x, float y, float size, uint32_t rgba, int align);
// How wide drawText draws that text at that size, as a fraction of the window's width (x units), trailing spaces
// included: measured with the font and the text path the overlay uses here (DirectWrite, or GDI where it draws in
// software). 0 for an empty text, and until ViceHook has found the game window (a moment after it starts). The
// answer changes with the window's size (pixels are rounded, and text is never under 6 pixels high): measure again
// after a resize rather than keeping it. Any thread. Since ViceHook 0.10.0 (GetProcAddress for older ones).
VH_API float getTextWidth(const char* utf8, float size);
// Any thread. PNG, JPEG, BMP, GIF and TIFF paths are relative to ViceHook's
// folder unless absolute. Load once and draw every frame.
// Returns a nonnegative texture id for drawImage (0 is valid), or -1 on failure.
// Keep only ids >= 0. A registered path keeps its id. At most 64 images stay decoded.
//
// New in ViceHook 0.12.0: game-preview:v/<key> requests a
// vehicle picture and game-preview:i/<key> an icon on a dark background.
// <key> is the nonzero UI texture name64 as 16 lowercase hex digits without 0x.
// For these requests only, -2 means the store is opening. Retry on a later frame,
// never spin or pass a negative id to drawImage. -1 means unavailable.
// ViceHook 0.11.0 and earlier only accept file paths.
VH_API int createTexture(const char* utf8Path);
// h <= 0 keeps the image's aspect ratio. opacity 0..1. Newer than ViceHook 0.14.2: a GIF of several frames plays, as
// browsers play it, and drawImageAdd plays it too (getImageInfo, drawImageFrame below).
VH_API void drawImage(int texture, float x, float y, float w, float h, float opacity);
// A picture from memory, no file: premultiplied BGRA pixels (0xAARRGGBB as a uint32), width * height of them, row
// after row. Copied; drawn with drawImage like a file's. setTexturePixels gives such a texture new pixels (any size),
// drawn from the next frame on (FALSE for an id that createTextureFromPixels didn't make). -1 for no pixels, a
// width or height of 0 or below, or over 8192. Each call makes a new texture: make one and give it new pixels with
// setTexturePixels. Any thread. Newer than ViceHook 0.14.2 (GetProcAddress for older ones).
VH_API int createTextureFromPixels(const uint32_t* bgra, int width, int height);
VH_API BOOL setTexturePixels(int texture, const uint32_t* bgra, int width, int height);
// A message in the corner of the screen for a few seconds; up to five stack.
// Any thread.
VH_API void showNotification(const char* utf8);
// The eight below: since ViceHook 0.11.0 (GetProcAddress for older ones). The drawing calls take any thread, as drawRect;
// preloadTextures and releaseTexture too. A call with a NaN, an infinity or a
// number past 1e6 either way in any coordinate or size draws nothing.
// drawText in another font: 0 Segoe UI SemiBold (drawText's), 1 Impact, 2 Bahnschrift Bold Condensed, 3 Bahnschrift
// SemiBold SemiCondensed, 4 Bahnschrift Light, 5 Georgia; newer than 0.14.2, also a number from createFont; any other
// number is 0. A font Windows lacks falls back to another. Where the overlay draws in software (Wine), the fonts are
// GDI's and may not be these. getTextWidth measures font 0 only (getTextWidthFont, newer than 0.14.2, any of them).
VH_API void drawTextFont(const char* utf8, float x, float y, float size, uint32_t rgba, int align, int font);
// A filled polygon of n points (3 to 64), xy as x,y pairs in 0..1 of the window. A shape that crosses itself fills
// even-odd. The points are copied.
VH_API void drawPoly(const float* xy, int n, uint32_t rgba);
// A straight line with flat ends. width is a fraction of the window's height. A line is never thinner than half a
// pixel, or one pixel where the overlay draws in software (Wine), so 0 draws the thinnest line.
VH_API void drawLine(float x1, float y1, float x2, float y2, float width, uint32_t rgba);
// What is drawn from beginMask to its endMask shows only where the grid lets it through: w x h bytes (1 to 512 each),
// rows from the top, 0 hidden and 255 shown, stretched smoothly over the whole window. Masks nest; one left open ends
// with the frame's list, and an endMask without a beginMask does nothing. A beginMask refused (a null grid, a size out
// of range) masks nothing, but still pairs with its endMask. The grid is copied; a grid that changes repaints the
// whole overlay, so change it seldom.
VH_API void beginMask(const uint8_t* alpha, int w, int h);
VH_API void endMask();
// Adds an image's light to what is drawn under it (black adds nothing): each colour channel gets the image's times
// tint's (0xRRGGBBSS) times SS/128 (128 adds the image as it is, 255 about twice), capped at 255; alpha becomes at
// least the brightest channel, so light on nothing shows as opaque colour. The image is stretched over x, y, w, h;
// w and h must be over 0. Drawn on the CPU, and not inside a mask (it draws nothing there). With Direct2D, each run
// of these calls in a row copies the repainted part of the window out and back once, so draw glows one after another.
VH_API void drawImageAdd(int texture, float x, float y, float w, float h, uint32_t tint);
// Decodes these textures (ids from createTexture) on a worker thread now, so the first frame that draws them doesn't
// wait for it. Ids already decoded, being decoded, or not valid are skipped, and at most 64 wait at a time (the rest
// decode when drawn). Preloaded images count against the 64 kept decoded: preload what you draw soon. The ids are
// copied.
VH_API void preloadTextures(const int* ids, int n);
// Frees a texture's decoded image. The id stays valid: drawn again, it is decoded again. createTexture gives one path
// one id, so a texture created twice from the same path is released for both. An unknown id is ignored.
VH_API void releaseTexture(int texture);
// The four below: newer than ViceHook 0.14.2 (GetProcAddress for older ones). Any thread.
// A font for drawTextFont and getTextWidthFont: a font file (.ttf, .otf, .ttc; relative to ViceHook's folder unless
// absolute), or a family installed in Windows by its name ("Arial Black"). WEIGHT 1 to 999 (100 thin, 400 regular, 700
// bold, 900 black; 0: a file's own, else 400) and ITALIC choose a face of the family; one the font lacks is made from
// the nearest (bolder or slanted). Returns its font number (64 and up), the same one again for the same file or family,
// weight and italic; or -1: no such file or family, not a TrueType or OpenType font, or 64 fonts made already
// (ViceHook.log says which). A file's font is this process's alone; nothing is installed. Where the overlay draws in
// software (Wine) the text is GDI's, as for the other fonts.
VH_API int createFont(const char* utf8PathOrFamily, int weight, BOOL italic);
// getTextWidth in drawTextFont's font FONT (0 to 5, or a number from createFont; any other draws and measures as 0).
VH_API float getTextWidthFont(const char* utf8, float size, int font);
// A picture's size in pixels, its frames (1 for a still picture) and how long one play of them takes in ms (0 for a
// still picture); any pointer may be NULL. Reads the file's header if it isn't decoded yet. FALSE for an id that
// isn't a texture, a file that can't be read, or a game picture not drawn yet. A GIF's frames last as browsers show
// them (a delay under 20 ms is 100 ms). It plays from the first time it is drawn after it is decoded, as many times as
// the file says (most GIFs: forever), then stays on its last frame. At most 64 MB of its frames are kept: a longer or
// bigger one plays the frames that fit, and getImageInfo counts only those.
VH_API BOOL getImageInfo(int texture, int* width, int* height, int* frames, int* durationMs);
// drawImage of frame FRAME (0 is the first; past the last it counts round again) of an animated GIF, for a plugin that
// plays it on its own clock (restarts it, pauses it, plays it backwards, ties it to a value). Any other picture: as
// drawImage. A negative FRAME draws nothing.
VH_API void drawImageFrame(int texture, int frame, float x, float y, float w, float h, float opacity);

// ---- Spawning -------------------------------------------------------------
// Creates an object, vehicle or ped and waits for it (a few frames): only from a script fiber, as it calls
// scriptWait. Model keys are the game's 64-bit keys (GET_ENTITY_MODEL in the console shows one), not 32-bit
// hashes. FALSE when the game refused it or this game build is unknown; ViceHook.log says why. spawnPed shows the new
// ped (SET_ENTITY_VISIBLE): the game creates it hidden.
VH_API BOOL spawnObject(uint64_t modelKey, Vector3 pos, Object* out);
VH_API BOOL spawnVehicle(uint64_t modelKey, Vector3 pos, float heading, Vehicle* out);
VH_API BOOL spawnPed(uint64_t modelKey, Vector3 pos, float heading, Ped* out);
// Map markers (blips), from a script fiber only (a keyboard handler gets 0/FALSE). mapMarkerAdd puts one at a position, mapMarkerAddForEntity one that
// ViceHook moves to the entity every frame (when the entity is gone it stays at its last place: remove it); both
// return the game's marker id, 0 when the game made none. style is the joaat of a blip style name in lowercase, 0 for
// the pin; the four below were seen drawn on the map and the minimap (2026-12-15), and a style can make a marker
// that is not drawn (BLIP_STYLE_ENEMY, BLIP_STYLE_PLAYER_VISIBLE did). mapMarkerMove (which ends following) and
// mapMarkerRemove take only ids these two returned and say FALSE otherwise. A plugin reload removes every marker.
// Called anywhere else, all five do nothing and return 0/FALSE.
// Since ViceHook 0.10.0 (GetProcAddress for older ones).
#define VH_MARKER_WAYPOINT 0x85C4987Bu   // BLIP_STYLE_WAYPOINT: a green pin
#define VH_MARKER_FRIENDLY 0xFAAB68A9u   // BLIP_STYLE_FRIENDLY: a small blue dot
#define VH_MARKER_OBJECTIVE 0x1857A152u  // BLIP_STYLE_OBJECTIVE: a pink dot
#define VH_MARKER_SAFEHOUSE 0xFA79D23Fu  // BLIP_STYLE_SAFEHOUSE: the safehouse icon, named "Safehouse" on the map
VH_API int mapMarkerAdd(Vector3 pos, uint32_t style);
VH_API int mapMarkerAddForEntity(Entity entity, uint32_t style);
VH_API BOOL mapMarkerMove(int id, Vector3 pos);
VH_API BOOL mapMarkerRemove(int id);
// A marker's name on the map: label is the joaat of a text label's key (CT_CONTACTS shows "Contacts"), so the
// text is one the game has. FALSE for an id mapMarkerAdd did not give. The game has no return value for it.
VH_API BOOL mapMarkerName(int id, uint32_t label);
// Since ViceHook 0.14.0: a marker's sprite (the icon: a sprite hash; the map then names it after the sprite), its
// colour (the joaat of a COLOR_* name such as COLOR_RED; 0 back to the style's own), and its size (above 0, up to 10).
// The pause map's filter row a marker shows under comes with its style (VH_MARKER_SAFEHOUSE shows under
// Safehouses). mapMarkerInfo reads what the game holds for a marker now: FALSE when it can't (an id it no longer has,
// or getHookFeature("mapMarkerInfo") is 0).
typedef struct VhMarkerInfo {
    uint32_t style, sprite, category;  // category: the filter row's
    float scale;
} VhMarkerInfo;
VH_API BOOL mapMarkerSprite(int id, uint32_t sprite);
VH_API BOOL mapMarkerColour(int id, uint32_t colour);
VH_API BOOL mapMarkerScale(int id, float scale);
VH_API BOOL mapMarkerInfo(int id, VhMarkerInfo* out);
// Gives a ped one weapon, as the game's own weapon cheats do, and waits for it (a few frames): only from a script
// fiber. weaponKey is the 32-bit joaat of the uppercase WEAPONSPEC_* name (WEAPONSPEC_PISTOL_SERVICE_DEFAULT,
// 0x63701876, is the Duke 1922), the key HAS_PED_GOT_WEAPON and SET_CURRENT_PED_WEAPON take too. FALSE when the
// game refused it or this build is unknown; ViceHook.log says why. Since ViceHook 0.6.0.
VH_API BOOL giveWeapon(Ped ped, uint32_t weaponKey);
// Gives a ped COUNT (1 to 65535) of an inventory item, by the 32-bit joaat of its name, the same way: only from a
// script fiber. FALSE when the game refused it or this build is unknown; ViceHook.log says why. Since ViceHook 0.14.0.
VH_API BOOL giveItem(Ped ped, uint32_t itemKey, int count);
// Every ped, vehicle or object the game has now, from its own entity pools: up to CAP handles into OUT, and how many
// there are (more than CAP when OUT was too small; call with CAP 0 to count). -1 when this game build lacks what it
// needs (getHookFeature("worldGetAll") is 0). Pickups are the ones the game's scripts made (CREATE_PICKUP's), as
// DOES_PICKUP_EXIST and REMOVE_PICKUP take them. Script thread only.
// Since ViceHook 0.14.0.
#define VH_WORLD_PEDS 0
#define VH_WORLD_VEHICLES 1
#define VH_WORLD_OBJECTS 2
#define VH_WORLD_PICKUPS 3
VH_API int worldGetAll(int kind, Entity* out, int cap);
// Spawns a ped as spawnPed does, then puts OUTFIT (from outfitSave) on it. FALSE when either failed (*OUT is set when
// the ped was made). Script fiber only. Since ViceHook 0.14.0.
VH_API BOOL spawnPedOutfit(uint64_t modelKey, Vector3 pos, float heading, uint32_t outfit, Ped* out);

// ---- The game's own HUD ---------------------------------------------------
// Since ViceHook 0.14.0 (GetProcAddress for older ones). Script thread only.
// The objective line at the bottom of the screen: TEXT (UTF-8, 1 to 255 bytes, no control characters) for MS
// milliseconds (0 to 60000; 0 leaves it up). FALSE when the game shows an objective of its own (never replaced) or
// can't; ViceHook.log says why. hudObjectiveClear takes it away again (only words hudObjective put there).
// hudObjectiveGet copies what the line holds now (UTF-8, cut to CAP bytes) and returns its length; -1 when it can't
// be read (getHookFeature("hudObjective") is 0 on a build where ViceHook can't find the line).
VH_API BOOL hudObjective(const char* text, int ms);
VH_API BOOL hudObjectiveClear();
VH_API int hudObjectiveGet(char* out, int cap);
// The game's hint box with BODY and an optional TITLE (UTF-8, up to 255 bytes each, no control characters) for SECONDS
// (above 0, up to 60): the message's id, or 0 when it can't (ViceHook.log says why). hudHintClear takes it down.
// hudMessageStatus: what the game says of the message now (its _GET_MESSAGE_REQUEST_STATUS).
VH_API int hudHint(const char* title, const char* body, float seconds);
VH_API void hudHintClear(int id);
VH_API int hudMessageStatus(int id);
// A subtitle line through the game's own subtitle renderer: TEXT (UTF-8, up to 511 bytes, no control characters) for
// MS milliseconds (1 to 30000). Its handle, or 0 when the game took none. hudSubtitleClear takes it down early.
// hudSubtitleCount: how many subtitles the renderer has given handles to since the game started (-1 can't read).
VH_API uint32_t hudSubtitle(const char* text, int ms);
VH_API BOOL hudSubtitleClear(uint32_t handle);
VH_API int hudSubtitleCount();
// A one-line HUD message of the game's own: VH_NOTICE_TIP (a tip) or VH_NOTICE_TOAST, with TEXT (UTF-8, up to 255
// bytes, no control characters) for SECONDS (above 0, up to 60). Its id, or 0. hudNoticeClear(kind, id) takes it
// down; hudMessageStatus reads a hint's status (type 7) only.
#define VH_NOTICE_TIP 4
#define VH_NOTICE_TOAST 11
VH_API int hudNotice(int kind, const char* text, float seconds);
VH_API void hudNoticeClear(int kind, int id);
// A prompt of the game's own: a button (A on a pad, E on the keyboard) and TEXT (UTF-8, up to 255 bytes, no control
// characters), shown wherever the player is until hudPromptDelete. Its handle, or 0. hudPromptPressed: pressed since the
// game's last prompt update (poll each frame); hudPromptShown: the game still has it.
VH_API int hudPrompt(const char* text);
VH_API BOOL hudPromptPressed(int handle);
VH_API BOOL hudPromptShown(int handle);
VH_API void hudPromptDelete(int handle);
// ---- Outfits, time-cycle and money ---------------------------------------
// Since ViceHook 0.14.0 (GetProcAddress for older ones). Script thread only: from a script fiber.
// A copy of what PED wears now, kept by the game until outfitRelease: an outfit id, or 0 when the game gave none.
VH_API uint32_t outfitSave(Ped ped);
// Puts a saved outfit on PED (any ped: another's look on the player works). Waits for the game to load it (a few
// frames, 5 s at most). FALSE when it can't; ViceHook.log says why (getHookFeature("outfitApply") is 0 when this
// game build lacks the loader ViceHook calls). The outfit stays saved.
VH_API BOOL outfitApply(Ped ped, uint32_t outfit);
VH_API void outfitRelease(uint32_t outfit);
// The game's time-cycle modifier (the look of a place or an effect: joaat of its name, such as "EquipmentNightVision")
// at STRENGTH (1 is full), over the weather, until timecycleClear. From a script fiber it waits until the game has taken
// it on (a frame or two) and is FALSE when the game has no modifier of that name; off one it is TRUE at once.
VH_API BOOL timecycleSet(uint32_t modifier, float strength);
VH_API void timecycleClear();
// Money in story mode: the wallet (cash on hand, the current character's), Jason's stash, and the two bank accounts
// (BuckMe checking and Family Savings). -1 when it can't be read (a build ViceHook doesn't know). Build 1.0.2.1.
#define VH_MONEY_WALLET 0
#define VH_MONEY_STASH 1
#define VH_MONEY_CHECKING 2
#define VH_MONEY_SAVINGS 3
VH_API int64_t moneyGet(int which);
// Pays AMOUNT (1 to 999,999,999) into the wallet the way the game pays money in, as a transaction of its own; a
// negative AMOUNT takes it out the way the game takes it (FALSE when the wallet has less). Into the stash it is a
// deposit as the game makes one (positive amounts only). The bank accounts are not done yet (FALSE).
// FALSE when it can't; ViceHook.log says why. Build 1.0.2.1.
VH_API BOOL moneyAdd(int which, int64_t amount);

// ---- Vehicle parts --------------------------------------------------------
// Every look in this game is a part (paint, rims, tints, neon, liveries, body parts, performance parts), each a
// 32-bit id of the game's part catalogue. getVehicleParts writes the parts VEHICLE has now into OUT (at most CAP;
// the parts it came with, the ones from the game's shops, and the ones added since) and returns how many it has,
// or -1 when it can't tell (not a vehicle, unknown game build: ViceHook.log says why). addVehiclePart puts a part
// on as the add-a-part native (_0xF8D9720AB9633C40) does, replacing the part in its slot, and also takes the parts
// that native refuses (the ones a preset such as a paint, a neon kit or a trim stands for, which getVehicleParts
// lists). removeVehiclePart takes a part off, those too (the remove native _0xBAF45734DD937C4E refuses them). Both are
// FALSE when the id is not a part. A change shows a frame later. Script thread only (off it -1 or FALSE). Since ViceHook 0.9.0: look them
// up with GetProcAddress to also run under older builds.
VH_API int getVehicleParts(Vehicle vehicle, uint32_t* out, int cap);
VH_API BOOL addVehiclePart(Vehicle vehicle, uint32_t part);
VH_API BOOL removeVehiclePart(Vehicle vehicle, uint32_t part);

// ---- Story ----------------------------------------------------------------
// Runs the story cheat "playercash" (+$250,000; the carried cash stops at its cap). From a script fiber (off the script thread: FALSE). FALSE when
// it did not run (unknown game build, no cheat object yet); ViceHook.log says why. Since ViceHook 0.5.0: a
// plugin that should also run under older builds looks it up with GetProcAddress.
VH_API BOOL addStoryCash();
// The console's `flow` command (README: "Native console"): LINE is what follows "flow" ("" for the status,
// "active 300", "pass 0x1234ABCD", "arm 0x1234ABCD"). Its output lines go into OUT, separated by '\n' and cut to
// CAP bytes. Returns 1 when no output line is an error. Build 1.0.2.1 only; script thread only (from a script
// fiber; off the script thread it returns 0 and says so in OUT). Since ViceHook 0.6.0: look it up with GetProcAddress to also run under older builds.
VH_API int flowRun(const char* line, char* out, int cap);
// The story flow's state without reading flowRun's English lines: running is the flow controller's IsRunning (what
// `flow ctl` shows), ticking is FALSE while the game holds the runner (in the live tests: for as long as a mission was
// in progress; `flow pass` and `flow post` then answer "the runner is paused") and while the flow is stopped, busy is
// TRUE while a flow jump runs, activeNodes is how many nodes are active. FALSE, OUT all zero, when the flow can't be
// read: an unknown game build, no flow yet (still loading), or a frame whose script thread doesn't run the story
// program (try again the next frame). Each call searches the script heaps for the flow, as every `flow` command does:
// ask a few times a second, not every frame. ViceHook.log says why a call failed, once per reason.
typedef struct VhFlow {
    BOOL running, ticking, busy;
    int activeNodes;
} VhFlow;
VH_STATIC_ASSERT(sizeof(VhFlow) == 16, "VhFlow keeps its size for good");
VH_API BOOL getFlowState(VhFlow* out);
// StopFlow (RUN FALSE) or StartFlow (RUN TRUE), as `flow stop` and `flow start`; TRUE when IsRunning then reads as
// asked (nothing is called when it already does). Unlike the console it refuses, FALSE, to start while ticking is
// FALSE (StartFlow under a mission in progress forces the runner on: the game then stopped autosaving) unless its own
// last call stopped the flow while it ticked (a stop clears ticking too) and nothing started it since, and to do
// either while busy. So it starts a flow it stopped, not one `flow stop` or the game stopped, nor one it stopped during
// a mission. FALSE too whenever getFlowState would be.
VH_API BOOL setFlowRunning(BOOL run);
// The active nodes' ids (what `flow active` lists) into OUT, at most CAP; returns how many are active, or -1 when the
// flow can't be read (as getFlowState, but any frame of the script thread will do). OUT may be null to count. The
// three: build 1.0.2.1 only (gameStoryKnown), script thread only (from a script fiber; off it FALSE or -1). Since ViceHook 0.10.0
// (GetProcAddress for older ones).
VH_API int getFlowActiveNodes(uint32_t* out, int cap);

// ---- Events ---------------------------------------------------------------
// One bus for plugins and ViceMenu's Lua mods (vh.on, vh.emit). An event is a NAME, 1 to 128 bytes of letters, digits
// and _ : . -, with a UTF-8 text, JSON by convention, up to 32 KiB. eventEmit queues it, from any thread, and returns
// FALSE for a bad name or text, or when 1,024 events already wait; null JSON is sent as "null". At the start of the
// next tick, on the script thread, every handler subscribed to that name, or to "*" (every event), is called with it,
// in the order the events were emitted. A handler runs as its module's script: it may call natives but not
// scriptWait. Its two strings are valid only during the call. A handler that faults is unsubscribed and named in
// ViceHook.log. A plugin's subscriptions go when it is unloaded (a reload). eventSubscribe returns an id over 0, or 0
// for a bad name or a null handler.
// ViceHook raises these itself, with "{}" unless said: player_spawned (a new player ped, or alive again),
// player_died, entered_vehicle, left_vehicle, wanted_changed ({"level":N,"was":M}), mission_started and
// mission_ended (the story flow's runner held and let go: build 1.0.2.1 only), save_started and save_done (the
// free-roam autosave; not a save from the pause menu). ViceMenu raises menu_opened and menu_closed, and its Lua host
// mod_loaded ({"mod":"<folder>"}) and mods_reloading. Since ViceHook 0.12.0 (GetProcAddress for older ones).
typedef void (*VhEventHandler)(const char* name, const char* json, void* ctx);
VH_API int eventSubscribe(HMODULE module, const char* name, VhEventHandler handler, void* ctx);
VH_API BOOL eventUnsubscribe(int id);
VH_API BOOL eventEmit(const char* name, const char* json);

// ---- Menu pages -----------------------------------------------------------
// Pages of a plugin's own in the menu, without drawing one: ViceMenu shows them under Plugins, and any other menu that
// reads this registry can too. menuPageAdd gives a page id over 0 (0: a bad title, 1 to 128 bytes). menuItemAdd adds
// an item and gives its index (-1: a bad item or page). The item is copied: its strings may go after the call.
//   ACTION  select calls CALLBACK (value 0)
//   TOGGLE  on and off; VALUE 0 or 1. Each change calls CALLBACK with the new value
//   CHOICE  one of OPTIONS ('\n' between them); VALUE the index
//   SLIDER  a number from MIN to MAX in steps of STEP; VALUE where it starts
//   LINK    opens page LINK (made before it)
//   INFO    a line to read
// menuItemSet changes a toggle's, choice's or slider's value from the plugin. menuPageOpen asks the menu to open a
// page. A callback runs on the script thread as the plugin's script (natives yes, scriptWait no); one that faults
// removes its page and is named in ViceHook.log. A plugin's pages go when it is unloaded (a reload).
// The rest are for a menu that draws the registry: menuRegistryVersion changes whenever a page or value changes;
// menuPageList, menuPageInfo and menuItemInfo read it (item strings are copied into LABEL and OPTIONS, its callback
// left out); menuItemUse is the player using an item (VALUE the new value), menuTakeOpen the page a plugin asked to
// open, once. Since ViceHook 0.12.0 (GetProcAddress for older ones).
#define VH_ITEM_ACTION 0
#define VH_ITEM_TOGGLE 1
#define VH_ITEM_CHOICE 2
#define VH_ITEM_SLIDER 3
#define VH_ITEM_LINK 4
#define VH_ITEM_INFO 5
typedef void (*VhMenuCallback)(int page, int item, int value, void* ctx);
typedef struct VhMenuItem {
    uint32_t size;  // sizeof(VhMenuItem)
    int kind;       // VH_ITEM_*
    const char* label;
    const char* options;
    int value, min, max, step;
    int link;
    VhMenuCallback callback;
    void* ctx;
} VhMenuItem;
VH_API int menuPageAdd(HMODULE module, const char* title);
VH_API int menuItemAdd(int page, const VhMenuItem* item);
VH_API BOOL menuItemSet(int page, int item, int value);
VH_API BOOL menuPageOpen(int page);
VH_API uint32_t menuRegistryVersion();
VH_API int menuPageList(int* ids, int cap);
VH_API int menuPageInfo(int page, char* title, int cap);
VH_API int menuItemInfo(int page, int item, VhMenuItem* out, char* label, int labelCap, char* options, int optionsCap);
VH_API BOOL menuItemUse(int page, int item, int value);
VH_API int menuTakeOpen();

// ---- Saves ----------------------------------------------------------------
// Holds the game's own saves for MS more milliseconds; 0 lets them go. Held: its scripts' _QUEUE_SAVEGAME_OPERATION
// calls (ops 0 and 1, in-memory story saves) and the free-roam autosave _0xC558FB942845F764, which writes the story
// save SARC0015 "(Autosave) ...". Not held: a save made from the pause menu. Call it every frame while saves must
// wait: the hold lapses by itself. A save asked for while held is not lost: ViceHook makes it at the end of the first
// tick the hold is off (one the game refuses is tried again each tick and dropped after 10 s). Returns the saves
// waiting (bit 0: op 0, bit 1: op 1, bit 2: the autosave), or 0xFFFFFFFF when neither native could be hooked.
// Plugin calls to the natives are never held. Script thread only (off it: 0xFFFFFFFF, the hold unchanged). One holder: the last call wins. ViceMenu holds
// while its Change model is in use (until the player is their own character again): don't call it then.
VH_API uint32_t holdGameSaves(DWORD ms);
// Forgets the held saves in BITS (as holdGameSaves returns them): they are not made when the hold ends. For a holder
// whose reason went away without it, e.g. the game itself switched the player while the save waited. Any thread.
VH_API void dropHeldSaves(uint32_t bits);
// 1 while the free-roam autosave is queued or being written (it reads the player some frames after it is queued),
// 0 when it is not, -1 when ViceHook can't tell (its engine pattern autosave_job was not found). Any thread.
// The three: since ViceHook 0.9.1 (GetProcAddress for older ones).
VH_API int autosaveRunning();
// WATCHER is called after each call a game script makes to native ID, on the game thread that made it, with the
// arguments as passed (ARGS, ARGC cells) and the result cells (RET; null for a native that returns nothing). A pointer
// argument still points at the game's buffer, filled by then: this is how a plugin reads what a native gave a game
// script. Calls by ViceHook and plugins are not shown. The game runs its scripts on several worker threads, so a
// watcher can run on several threads at once, while the plugin's own script runs: guard what it shares with them (an
// atomic, or a lock held only for a copy). It must return at once: no natives (refused there, nothing happens), no
// waiting, no locks a script fiber holds for long. It must not write through ARGS, RET or the pointers in them. A
// watcher that faults is dropped (logged). Up to four watchers per native; the same one twice is one. FALSE when the
// native is unknown, is PLAYER_PED_ID (ViceHook's own hook), or can't be hooked. A reload forgets every watcher:
// register again from ScriptMain. Script thread only (from a script fiber; off it FALSE). Since ViceHook 0.10.0 (GetProcAddress for
// older ones).
typedef void (*NativeWatcher)(uint64_t id, const uint64_t* args, int argc, const uint64_t* ret);
VH_API BOOL nativeWatch(uint64_t id, NativeWatcher watcher);

// ---- The in-game phone ------------------------------------------------------
// A tile of the plugin's own on the phone's home screen, after the game's, each time the phone is opened from now
// on (a phone that is open shows it the next time). ID is the app id the tile carries: the game sends it on the
// CELLPHONE script event channel when the tile gets focus (ITEM_FOCUSED), so pick one no game app has (theirs are the
// joaat of names such as "camera"). ICON is the name64 of a tiled texture's name (APP_ICON_CAMERA's is
// 0xC25D6A6B7CA1E49F). The game knows nothing else about the app: it shows no name for it, and selecting it opens
// nothing unless the plugin (or a UI mod) reacts to the focus and select events itself. Adding an id again changes
// its icon. Up to six tiles, and only while the home screen has room (16 with the game's own). FALSE when ID is 0, six
// are added, or this game build lacks what it needs. A reload removes every tile: add again from ScriptMain. This
// creates objects in the game's script memory when the phone opens; if the game's list is not as ViceHook expects,
// nothing is added and ViceHook.log says so once. Script thread only (from a script fiber; off it FALSE); phoneAppRemove
// and phoneAppShown any thread. Since ViceHook
// 0.10.0 (all three; GetProcAddress for older ones).
VH_API BOOL phoneAppAdd(uint32_t id, uint64_t icon);
// Takes the tile off again (from the next time the phone opens). FALSE when ID was not added.
VH_API BOOL phoneAppRemove(uint32_t id);
// How many times ViceHook has put the tile ID in the phone's list since it was added (once per phone open), -1 when
// ID is not added. 0 after the phone was opened means the list was not as expected: the tile is not there.
VH_API int phoneAppShown(uint32_t id);

// ---- Sound ----------------------------------------------------------------
// Sound files through Windows (XAudio2), not the game's own mixer, so the game's volume settings don't change them.
// Any thread. Since ViceHook 0.14.0 (GetProcAddress for older ones). A reload stops every sound: play again from
// ScriptMain.
// Plays the file at PATH (WAV, MP3, and what else Windows reads: AAC, FLAC, WMA; up to about 12 minutes) at VOLUME 0
// to 1, again and again with LOOP. It plays once it is decoded, a moment for a long file. An id above 0, or 0 when it
// can't start (audioError says why: no such file, or a Windows without sound; an N edition needs the Media Feature
// Pack). A file that isn't a sound plays nothing: audioPlaying turns 0 and ViceHook.log says why.
VH_API int audioPlay(const wchar_t* path, float volume, BOOL loop);
// The same at POS in the world, heard from the game camera: VOLUME at POS, falling in a straight line to silence RANGE
// metres away (above 0). ViceHook sets it each frame; it is silent until the first.
VH_API int audioPlayAt(const wchar_t* path, Vector3 pos, float range, float volume, BOOL loop);
// Why this thread's last audioPlay or audioPlayAt gave 0 (UTF-8 into OUT, cut to CAP bytes; returns the whole length).
VH_API int audioError(char* out, int cap);
// Stops it. FALSE when ID isn't a sound.
VH_API BOOL audioStop(int id);
// Its volume, 0 to 1 (for audioPlayAt, the volume at POS). FALSE when ID isn't a sound.
VH_API BOOL audioVolume(int id, float volume);
// 1 playing or still decoding, 0 done or failed, -1 not a sound (stopped, or never one).
VH_API int audioPlaying(int id);
// How many samples it has played and the volume it plays at now (for audioPlayAt, after the distance). FALSE when ID
// isn't a sound.
VH_API BOOL audioState(int id, uint64_t* samplesPlayed, float* volume);

// ---- The game's frame ------------------------------------------------------
// Drawing with Direct3D 12 in the game's own frame, before it is presented: what a game capture records. Since
// ViceHook 0.14.0 (GetProcAddress for older ones). FN is called once a frame on the thread that presents (a layer's
// render thread, not the script thread), with an open command list whose render target is the back buffer (viewport
// and scissor set to it). Record into it and return: ViceHook runs it before the game's picture goes out. Don't wait
// in FN, and don't close or execute the list. INFO is valid during the call only. A callback that faults is removed,
// and those of a plugin go when it is unloaded. presentSeen tells whether a frame went through the hook in the last
// 2 s: under a layer whose swap chain isn't dxgi.dll's, none does.
typedef struct VhPresent {
    uint32_t size;      // sizeof(VhPresent)
    void* swapChain;    // IDXGISwapChain3*
    void* queue;        // ID3D12CommandQueue*, the swap chain's
    void* device;       // ID3D12Device*
    void* commandList;  // ID3D12GraphicsCommandList*, open; the back buffer is in D3D12_RESOURCE_STATE_RENDER_TARGET
    void* backBuffer;   // ID3D12Resource*
    uint64_t rtv;       // D3D12_CPU_DESCRIPTOR_HANDLE.ptr of a render target view of it (set on the list)
    int width, height;  // the back buffer's
    uint32_t format;    // its DXGI_FORMAT
} VhPresent;
typedef void (*VhPresentFn)(const VhPresent* info, void* ctx);
// An id above 0, or 0 when the swap chain's Present can't be hooked here. Any thread.
VH_API int presentRegister(VhPresentFn fn, void* ctx);
VH_API BOOL presentUnregister(int id);
VH_API BOOL presentSeen();

// ---- Misc -----------------------------------------------------------------
// Everything in this part takes any thread, except setHookKey.
// The game executable's PE timestamp (1794606036 = Xbox Series 1.0.2.1).
VH_API uint32_t getGameVersion();
// Since ViceHook 0.9.1 (GetProcAddress for older ones): the build's name ("Xbox Series 1.0.2.1"), "" for a build
// ViceHook does not know (UTF-8 into OUT, cut to CAP bytes; returns the whole length); and whether ViceHook knows
// this build's story programs (the flow commands, story cash).
VH_API int getGameBuildName(char* out, int cap);
VH_API bool gameStoryKnown();
// Whether an export works in this game, not only whether it is there: 1 when it does, 0 when this ViceHook has it but
// it can't work here (an engine function it needs wasn't found in this game build, the story programs' layout is
// unknown, or ViceHook stood down), -1 when NAME is not an export of this ViceHook. Ask from a script, once the game
// has started: the answer is 0 for those exports before ViceHook has searched the game. Any thread. Since ViceHook
// 0.12.0 (GetProcAddress for older ones).
VH_API int getHookFeature(const char* name);
// ViceHook's own version, 0xMMmmpp.
VH_API uint32_t getHookVersion();
// Writes a line to ViceHook.log.
VH_API void logLine(const char* utf8);
// Address of the mapped game image (for advanced plugins).
VH_API void* getGameBase();
// Reads SIZE bytes at ADDRESS into OUT; FALSE, and nothing read, when any of it is not readable memory (not committed,
// a guard page, no access) or a fault happens anyway. memWrite writes IN there, only into committed data pages that
// are writable as they are (never code: ViceHook changes no page's protection), and FALSE while ViceHook stands down.
// Neither crashes on a bad address. At most 64 MB a call. Any thread. Since ViceHook 0.12.0 (GetProcAddress for older
// ones).
VH_API BOOL memRead(const void* address, void* out, size_t size);
VH_API BOOL memWrite(void* address, const void* in, size_t size);
// Hooks: hookInstall puts DETOUR in front of the function at TARGET (MinHook's inline detour) and sets *ORIGINAL to a
// pointer that calls the function as it was. With EXPECTED (up to 64 bytes) the hook is made only when the bytes at
// TARGET are those: a check that the game build is the one the plugin knows. Returns an id over 0, or 0: refused
// while ViceHook stands down, a bad argument, the bytes differ, or TARGET is already hooked through this function.
// hookRemove takes one away. A plugin's hooks are removed when it is unloaded (a reload), before its DLL goes. Any
// thread. patternFind looks for PATTERN ("48 8B 05 ? ? ? ? C3": two hex digits a byte, ? or ?? for any byte, at least
// 4 fixed bytes, at most 256) in the game image's code and returns the first match, or null; COUNT (may be null) gets
// how many (up to 16). getGameImage gives the game image's start and, in SIZE, its size. Since ViceHook 0.12.0.
VH_API int hookInstall(HMODULE module, void* target, void* detour, void** original, const void* expected, int expectedSize);
VH_API BOOL hookRemove(int id);
VH_API void* patternFind(const char* pattern, int* count);
VH_API void* getGameImage(size_t* size);
// For a bug report, since ViceHook 0.9.0: the natives bound in this game; the layer ("larp (larp.exe; game image
// larp-image-....dll)"); ViceHook.log's full path. The texts are UTF-8 into OUT, cut to CAP bytes; they return the
// whole length.
VH_API int getNativeCount();
VH_API int getLayerName(char* out, int cap);
VH_API int getLogPath(char* out, int cap);
// Since ViceHook 0.9.0: which engine functions and globals found by byte pattern (pin, unpin, script_call, newobj,
// the GC heap globals, since 0.9.1 the autosave job) resolved in this game: "7 of 7 engine patterns resolved", or
// "...; not found: NAME, ...". UTF-8 into OUT, cut to CAP bytes; returns the whole length.
VH_API int getPatterns(char* out, int cap);

// Plugins, since ViceHook 0.9.0 (look them up with GetProcAddress to also run under older ones).
// Reloads every plugin, as Insert does: at the end of this tick, after the scripts ran. Any thread. The plugin that
// asks is reloaded too: its script ends (its fiber is deleted) and its DllMain gets DLL_PROCESS_DETACH. Call it on a
// user's request, never from DllMain or every time a script starts: that would reload every plugin over and over.
// A request made while a reload is loading the plugins is dropped.
VH_API void pluginsReload();
// HANDLER runs once, just before a reload (Insert, the console's `reload`, pluginsReload) unloads the plugin MODULE: on
// the script thread, before the plugin's script is ended and its DLL_PROCESS_DETACH, so it can put the game back as it
// found it (delete what it spawned, switch off what it switched on). Natives and the script-thread exports work in it.
// It runs inside the game's frame, between two scriptWait calls of the plugin's own script: it must return within a few
// milliseconds and can't wait. scriptWait returns at once in it, so the exports that wait (the spawn functions,
// giveWeapon) are refused there (FALSE), and it must not wait on a lock or a thread either. A handler that faults is
// logged and the reload goes on. Several handlers run in the order registered; a null one is ignored. Not run when the
// game exits (ViceHook unloads nothing then), nor for a module ViceHook did not load itself. Register from DllMain or
// any thread. Since ViceHook 0.10.0 (GetProcAddress for older ones).
VH_API void unloadHandlerRegister(HMODULE module, void (*handler)());
// The .asi files of the last load, in the order they were tried, loaded or not.
VH_API int getPluginCount();
// Plugin INDEX: its file name ("ViceMenu.asi", UTF-8) into NAME, cut to CAP bytes; ERROR gets 0 when it loaded, else
// the Windows error LoadLibrary gave. Returns the name's whole length, or -1 for an INDEX past the end. Any thread.
// The milliseconds of a game frame the plugin at INDEX (as getPluginInfo's) takes: its scripts, keyboard handlers,
// event handlers and menu callbacks, averaged over about a second; MOST (may be null) gets the most in one frame in the
// last 2 s. -1 for one that isn't loaded. One over 5 ms is named once in ViceHook.log. Any thread. Since 0.12.0.
VH_API float getPluginTime(int index, float* most);
// ERROR for a plugin ViceHook switched off after its code faulted three times (its script, a keyboard handler, an event
// handler, a menu callback or a native watcher): its scripts end and its handlers, pages and hooks are gone until the
// next reload. Since ViceHook 0.12.0.
#define VH_PLUGIN_SWITCHED_OFF 0x20564801u
VH_API int getPluginInfo(int index, char* name, int cap, uint32_t* error);

// Since ViceHook 0.9.1 (GetProcAddress for older ones): this build, such as "0.9.1 release 1a2b3c4": the version,
// "release" when tools/release.ps1 built it ("dev" for any other build) and the commit it was built from (with
// "-dirty" when it had changes not committed). UTF-8 into OUT, cut to CAP bytes; returns the whole length. Any thread.
// "release" only says how it was built: the release page's SHA-256, not this text, proves a file official.
VH_API int getHookBuild(char* out, int cap);

// ViceHook's own keys: VH_KEY_CONSOLE (` unless changed) opens the console, VH_KEY_RELOAD (Insert unless changed)
// reloads every plugin. Their presses never reach keyboardHandler. getHookKey: the key's virtual-key code, 0 for none,
// -1 for an unknown `which`. setHookKey: vk 0 takes the key away; saved in ViceHook.ini beside ViceHook.dll ([keys]
// console_key, reload_key), so it holds from the next start's first frame too. FALSE for a mouse or pad button, or the
// other one's key. requestPluginReload: the plugins reload after this frame's scripts (the calling plugin too), as
// pluginsReload does. getHookKey and requestPluginReload: any thread; setHookKey: script thread (a script fiber or a
// keyboard handler; off it FALSE). Since ViceHook 0.9.1 (GetProcAddress for older ones).
#define VH_KEY_CONSOLE 0
#define VH_KEY_RELOAD 1
#define VH_KEY_COUNT 2
VH_API int getHookKey(int which);
VH_API BOOL setHookKey(int which, int vk);
VH_API void requestPluginReload();
// Timings in ViceHook.log every 10 s: the game thread's share (keys and pads, plugins, the end of the frame) and the
// overlay's repaints, as ViceHook.ini [debug] perf_log=1 does from the start. For a plugin's own performance switch.
// Any thread. Since ViceHook 0.9.1 (GetProcAddress for older ones).
VH_API void setPerfLog(BOOL on);
// TRUE while the game is in front (a window of its process is the foreground window), or while another program is in
// front (Discord on a second monitor) but the game is in plain view: nothing of another program covers its picture.
// Pad buttons reach keyboardHandler then too, and the overlay stays on the game; keyboard keys only with the game in
// front. Any thread. Since ViceHook 0.9.1 (GetProcAddress for older ones); the game in plain view counts since
// 0.10.0.
VH_API BOOL gameInView();

// vicerpf mods, since ViceHook 0.13.0 (GetProcAddress for older ones). A vicerpf mod (a folder with vicerpf-mod.json,
// or a zip of one: github.com/0x000NULL/vicerpf) changes the game's own files: textures in its texture stores and
// dictionaries, text labels, map entities and more. ViceHook runs vicerpf.exe for it, which rebuilds the files the mod
// goes into under rpf\ of the mods folder, and puts vicerpf's loader (vicerpf_mods.dll) beside ViceHook.dll the first
// time. The game opens its archives and texture stores at boot, so what a job builds is used from the NEXT START: tell
// the player to restart when a job is VH_RPFMOD_DONE. A rebuild can take from seconds to many minutes and write GBs.
//
// Each call starts a job and returns its id (> 0) at once: one job runs at a time, in the order asked, on a thread of
// ViceHook's own. A job that can't start (no vicerpf.exe, no game folder, no such path) still gets an id, and is
// VH_RPFMOD_FAILED with the reason in its output. Paths are UTF-8, a relative one from ViceHook's folder. While the game
// holds a file a job must replace, vicerpf fails and leaves the mods folder as it was: run the same install from
// install.bat -Mod with the game closed. All six: any thread, not from DllMain.
//
// rpfModInstall: install or upgrade the mod at PATH (vicerpf mod install). rpfModUninstall: remove the installed mod
// NAME (its manifest's name). rpfModList: vicerpf mod list --json, one JSON object per line in the job's output.
#define VH_RPFMOD_UNKNOWN -2  // no such job (or one of the oldest, past the last 256)
#define VH_RPFMOD_FAILED -1
#define VH_RPFMOD_QUEUED 0
#define VH_RPFMOD_RUNNING 1
#define VH_RPFMOD_DONE 2      // built: the game uses it from the next start
VH_API int rpfModInstall(const char* utf8Path);
VH_API int rpfModUninstall(const char* utf8Name);
VH_API int rpfModList();
VH_API int rpfModJobState(int job);
// What vicerpf printed (its last 256 KiB), and ViceHook's own lines, UTF-8 into OUT, cut to CAP bytes; returns the
// whole length, or -1 for an unknown job. Read it again after the job ends for all of it.
VH_API int rpfModJobOutput(int job, char* out, int cap);
// Where ViceHook found vicerpf.exe and the game folder, the mods folder, and whether the loader is in it: four lines,
// UTF-8 into OUT, cut to CAP bytes; returns the whole length. ViceHook.ini [vicerpf] exe= and game= set the first two.
VH_API int rpfModInfo(char* out, int cap);

// ---- Exported by a plugin -------------------------------------------------
// extern "C" __declspec(dllexport) void ViceHookOnLoad();
// Optional. ViceHook calls it once per load, right after it loads the plugin, outside the loader lock: for work the
// plugin's DllMain must not do, such as starting a process. On the first load it runs on ViceHook's start thread, and
// the plugin's script may already be running, on another thread. On a reload (the reload key, the console's `reload`,
// pluginsReload or requestPluginReload) it runs on the script thread at the end of a frame, which waits for it: return
// quickly. No natives in it: they are refused on either thread. A fault in it is caught and logged. Not called for an
// .asi that ViceHook didn't load itself (one the layer or an ASI loader loaded). Since ViceHook 0.9.1; older builds
// never call it.
