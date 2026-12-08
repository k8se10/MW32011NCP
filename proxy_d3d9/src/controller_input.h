#pragma once

// XInput polling + stick shaping (radial deadzone + response curve). The game itself
// links no controller API at all (confirmed via re_notes/iw5sp.md) -- we own this
// entirely, loading XInput dynamically so a missing DLL degrades to "no controller"
// instead of crashing the mod.

// Wakes the background poll thread to take one fresh hardware sample right now
// (2026-08-25, live-reported: "cut the polling and just use the first controller
// that input is detected from and stop polling"). The Controller_Get* functions below
// only ever read an already-cached sample -- they never touch hardware themselves --
// so call this once per real tick, BEFORE reading state, from whichever of this
// project's two real per-tick consumers (the gameplay-tick hook, the WndProc ~60Hz
// WM_TIMER) is currently driving. Safe to call redundantly (a no-op if a poll is
// already pending) and safe to call before anything else in this header has run.
void Controller_RequestPoll();

// Read the cached sample the poll thread last took (no hardware access); safe to call
// from multiple hook sites and threads. Returns false if no controller is connected;
// the outputs are then zero (a disconnect clears the whole cached sample, and for
// ~500ms first reports "connected, nothing held" so held controls release -- see
// ApplyDisconnectedToCache in controller_input.cpp).
bool Controller_GetLeftStick(float& x, float& y);   // both in [-1, 1], deadzone+curve applied
bool Controller_GetRightStick(float& x, float& y);  // both in [-1, 1], deadzone+curve applied

// Seconds since the last call to this function -- used to convert a continuous stick
// deflection into a per-frame look delta, since (unlike a real mouse) the stick reports
// a position, not an already-frame-scaled delta. CAUTION: the implementation uses a
// single process-wide shared timer, NOT one per call site, despite what that might
// suggest -- calling this from more than one place in the same per-frame tick starves
// every caller but the first to a near-zero delta (whichever call happens first each
// frame resets the shared clock; the next call that frame reads almost no elapsed time).
// Currently only InjectControllerLookAngles() uses this; any other per-frame timing
// need (e.g. sprint stamina drain/regen) should keep its own independent GetTickCount()-
// based timer instead of calling this a second time.
float Controller_DeltaTimeSeconds();

// Raw XInput digital buttons (XINPUT_GAMEPAD_* bitmask) and analog trigger values
// (0-255), unshaped -- for button-mapping work (task #10), not stick movement/look.
// Returns false (zeroing outputs) if no controller is connected.
bool Controller_GetRawButtonsAndTriggers(unsigned short& buttons, unsigned char& leftTrigger, unsigned char& rightTrigger);

// True if the locked controller (XInput slot or DualSense) is currently connected --
// reads the same cached sample as every function above, exposed
// standalone for call sites (e.g. the bind-resolver glyph-substitution work, task #6)
// that only need a yes/no gate and don't otherwise need stick/button data this frame.
bool Controller_IsConnected();

// User-requested (2026-08-02): the same "which input method is actually being used
// right now" signal that drives the custom cursor overlay's own visibility
// (overlay_hud.cpp's DrawCustomCursorIfNeeded -- controller activity within the last
// 300ms, or otherwise whichever of controller/real-deadzone-filtered-mouse-movement
// was more recent) should ALSO drive whether this project's own controller-glyph
// hint overlays draw at all: on console you never see both a mouse cursor and
// button-prompt glyphs at once, and the same should hold here. True = controller is
// currently the active input method (glyphs should show, cursor should hide); false
// = keyboard/mouse is (cursor should show, glyphs should hide). Single shared
// definition (controller_input.cpp) rather than two separate call sites re-deriving
// the same decision, so the cursor and the glyph overlays can never disagree with
// each other about which input method is "active" right now.
bool IsControllerActiveInputMethod();

// Raw, uncalibrated gyroscope sensor units (2026-08-11, issue #76) -- only ever
// non-zero/true when the currently active controller is this project's raw-HID
// DualSense backend (dualsense_input.h); any XInput-sourced pad (including one
// reached via a translator like Steam Input) has no gyro data to give, and this
// returns false with zeroed outputs in that case. Deliberately NOT claimed to be
// calibrated degrees/second -- see dualsense_input.h's own header comment for why.
bool Controller_GetGyroRate(float& x, float& y, float& z);

// Sets the controller's two rumble motors directly (task #17). leftMotor/rightMotor
// are normalized [0, 1] -- clamped internally, so an out-of-range caller can't send a
// bogus value to XInputSetState. Sent to the locked input source (its XInput slot, or
// the DualSense). Non-blocking: queues the request for the dedicated vibration thread.
// No-ops (does not error) if no controller is connected or XInput failed to load.
void Controller_SetVibration(float leftMotor, float rightMotor);

// The glyph style auto-detected when the input source locked (GlyphStyleAuto=1), or
// false if detection hasn't run. LoadModConfig re-applies it after reading the ini so
// a config hot-reload doesn't revert the detected style for the rest of the session.
enum class GlyphStyle;
bool Controller_GetAutoDetectedGlyphStyle(GlyphStyle& out);
