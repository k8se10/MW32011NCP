// Builds levels on the player's PC out of their own game files (Core API 9: StartLevelBuild). The tools are in
// tools\level_builder beside the game: a zone reader, a zone writer and a small Python (tools/level_builder in the repository).
// What a level is made of comes with the plugin that wants it, as a recipe. Nothing of the game is ever shipped, and nothing
// here knows what any level is about.
#pragma once
#if defined(_M_X64) || defined(_WIN64)

namespace LevelBuild {
enum State { kIdle, kWaiting, kRunning, kDone, kFailed };
// folder: below plugins\, with recipe.py in it. levels: the names of the levels it makes, divided by ';'. needMb: free disk space while it works.
bool Start(const char* folder, const char* levels, unsigned needMb);
State Get(int* percent, char* text, unsigned textSize); // text: what it is doing, or why it failed
void Cancel();
// Add-ons need not ask: one that brings a level.recipe (tools/level_builder/README.md) has its levels built by itself, as soon as it is installed and the player is in the
// main menu, again when a file is gone or a newer revision came. Call once, single player only.
void StartAuto();
bool Progress(char* text, unsigned textSize, int* percent); // true while one is being built: for the line in the corner
}

#endif
