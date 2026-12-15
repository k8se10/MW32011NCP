#pragma once

// native_hook_iw5_x64.h -- "NativeHookIW5" (2026-12-15), a small generic pre/post listener broker on top of the
// engine's own per-tick movement call (the same native function Hook_PmoveTick in analog_input_hooks_x64.cpp
// already hooks for Controller_RequestPoll and other core input work).
//
// Why this exists: MinHook allows exactly one hook per native target, so a plugin can never install its own hook
// on a function the core mod already hooks. Before this, a dev-only feature that needed to act at that exact
// moment (noclip's "force pm_type to 2 for one real call, then restore it") had to be written directly into the
// core mod itself, gated by a [Developer] config key -- real, always-shipped code a modified copy of the release
// DLL could in principle re-enable. NativeHookIW5 moves that risk out of the core mod: the ONE real hook stays
// here, calling through to a plain list of listeners before and after the real call, and does nothing feature-
// specific itself. A dev plugin (see dev_plugins/) registers a listener via the Core API (AddPmoveTickListener)
// and does its own read/write of the player-state pointer through the process API it already has -- the core mod
// never has to contain the noclip (or similar) logic at all, since the unshipped dev plugin is the only place a
// listener can come from.
//
// Thread-safety: listeners are only ever added/removed/called from the game's own thread that runs the tick
// (the same thread Hook_PmoveTick fires on), so no locking is needed.

typedef void (*NativeHookIW5_PmoveTickListener)(int phase, unsigned long long playerStatePtr);

// Called once per real engine tick from inside Hook_PmoveTick -- phase 0 right before the real call, phase 1
// right after. playerStatePtr is the raw address of the tick's own player-state pointer-to-pointer argument.
void NativeHookIW5_FirePmoveTick(int phase, unsigned long long playerStatePtr);

// Growable, no fixed cap (matches the project's own "no plugin-facing count limits" convention). Returns 1 on
// success, 0 if callback is null or already registered.
int NativeHookIW5_AddPmoveTickListener(NativeHookIW5_PmoveTickListener callback);
int NativeHookIW5_RemovePmoveTickListener(NativeHookIW5_PmoveTickListener callback);
