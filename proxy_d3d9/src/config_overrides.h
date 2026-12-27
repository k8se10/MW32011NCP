// Settings laid over the player's own for a while, in memory only (Core API 8, ConfigOverride). The settings file is never
// written for them, so there is nothing to put back after a crash: the next launch reads the file as the player left it.
#pragma once
#include <windows.h>

// Lays a value over [section] key. False if that setting is not one a plugin may change, or there are too many.
// Any thread. Takes effect on the main thread's next tick.
bool ConfigOverrides_Set(const char* section, const char* key, const char* value);
void ConfigOverrides_Clear(); // back to the player's own, on the main thread's next tick
bool ConfigOverrides_Active();
bool ConfigOverrides_TakeChanged(); // main thread: true once after every change

// Main thread, every tick. They end by themselves when the player is back in the main menu after a level, and when no
// level was reached within two minutes. inLevel: a level is loading or running.
void ConfigOverrides_Tick(bool inLevel, DWORD nowMs);

// As the Windows functions, but with the values above first. For the settings file only.
DWORD ConfigOverrides_ReadString(const char* section, const char* key, const char* fallback, char* out, DWORD size, const char* path);
UINT ConfigOverrides_ReadInt(const char* section, const char* key, INT fallback, const char* path);
