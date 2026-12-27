# vi-miku-fx

Draws the Miku Miku Beam in GTA VI with real light and at the screen's own resolution, using the same shader maths as the
[MW3 version](../mw3/README.md#miku-miku-beam).

**Status:** works in game. The script that drives it is [`vi_emotes_miku.luau`](../gta-extras/scripts/vi_emotes_miku.luau), see
[`gta-extras/`](../gta-extras/README.md); the plugin does nothing on its own.

## How it draws

- **Into the game (needs DLSS on in VODKA, DLAA included).** VODKA has NVIDIA's DLSS finish every frame. That call comes
  with how far away every pixel is, and returns the picture before exposure and HUD. The plugin adds the effects right there:
  people, cars and walls hide them, the rings lie on the ground, and the game's own exposure and glow act on them.
- **On top of the game, without DLSS.** It draws offscreen on a small Direct3D 11 device of its own and VISE shows the
  picture. Nothing hides the effects then. Needs [VISE](https://github.com/letilav0/VISE) 0.9.0 or newer.

It follows the DLSS call in memory while the game runs. No file of NVIDIA's, VODKA's or the game's is changed.

`plugins/vi-miku-fx.ini` is read again every second:

| Setting | What it does |
|---|---|
| `[World] Enabled` | 1 = into the game, 0 = on top of it |
| `Brightness` | In percent. White is about eight times as bright as the picture usually is |
| `Lead` | Try 1 if the effects trail behind when the camera turns |

## Files

| File | What it does |
|---|---|
| `plugin.cpp` | Messages from the script, following DLSS, VISE's canvases |
| `scene.hpp` | One moment of the emote as a list of flat shapes, and the particles |
| `shader.hpp` | What each shape looks like |
| `world.hpp` | Drawing into the game's own picture (Direct3D 12) |
| `gpu.hpp` | Drawing on top of the game (Direct3D 11) |
| `test.cpp`, `test_world.cpp` | Draw moments into files: on their own, and into a made-up street with D3D12's checking layer on |
| `test_host.cpp`, `test_dlss.cpp` | Run the built plugin against stand-ins for VISE and DLSS |
| `sdk/`, `minhook/` | VISE 0.9.0's plugin header (MIT) and MinHook (BSD 2-clause) |

Build: `build.bat` from a 64-bit Visual Studio command prompt.
