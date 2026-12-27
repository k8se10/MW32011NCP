// Controller button icons inside the game's own text, x64 single-player binary only. See engine_glyphs_x64.cpp.
#pragma once

// True while prompts are being written with engine icons: hooks installed, [Bindings] EngineGlyphs on, controller in use.
bool EngineGlyphs_ActiveX64();

// True whenever the engine draws the game's button icons, controller in use or not: the overlay draws none of them then.
bool EngineGlyphs_ReplacesOverlayX64();

// Resolves and hooks everything. All or nothing: if any part is missing, the old overlay icons stay in charge.
void EngineGlyphs_InstallX64();

// True if the text carries one of the engine's inline icons ("^" followed by 0x01).
bool EngineGlyphs_HasIconX64(const char* text);

// Writes "^7" and the inline icon for a glyph asset ("xbox360_a"). False if the asset is unknown or does not fit.
bool EngineGlyphs_WriteIconX64(const char* assetName, char* out, int outSize);

// Told of every text with an icon as it is drawn, to know when the engine shows the select button beside the focused
// row itself. The overlay's copy stays away then.
void EngineGlyphs_NoteTextX64(const char* text);
bool EngineGlyphs_SelectDrawnRecentlyX64();

// How often the select button was asked for and drawn since the last call. For the log of development builds.
void EngineGlyphs_TakeSelectCountsX64(long* asked, long* drawn);

// True for the text of the select button beside the focused row: an icon and nothing else.
bool EngineGlyphs_IsSelectSlotX64(const char* text);

// "Back" with its icon, in the game's language; null while no icons are shown. Valid until a few more texts are asked for.
const char* EngineGlyphs_BackTextX64();

// The line under the main screen's cards, as on the consoles: "(A) Select   (Y) Set as Default".
bool EngineGlyphs_MainScreenHintX64(bool withDefault, char* out, int outSize);

// Width of a text in the menus' own units, icons included.
float EngineGlyphs_TextUnitsX64(const char* text, void* font, float scale);

// When the text of a "ready up" prompt was last asked for (GetTickCount), 0 if never.
unsigned long EngineGlyphs_ReadyUpAskedMsX64();

// Gives the icon textures back before the device is reset or replaced. They are made again when next drawn.
void EngineGlyphs_ReleaseTexturesX64();
