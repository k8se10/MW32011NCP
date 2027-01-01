MW32011NCP -- Native Community Patches for MW3 (2011)
v0.0.9-x64

WHAT THIS IS
------------
Native controller support (movement/look/every button hooked directly into
the game's own real engine functions, not a keyboard/mouse emulation
mapper), a visual/performance enhancement suite (render scale, motion blur,
FSR sharpening, frame pacing, Vulkan rendering and optional NVIDIA
DLSS/DLAA), and four fixes for real, exploitable vulnerabilities in MW3's
own base-game netcode. Controller support, Vulkan and the netcode fixes are
on from the start; the heavy graphics features start switched off.

Survival's own controller support is Gameplay Complete: every core control
is live-confirmed working, including Predator Missile guidance. Campaign is
playable, but not every mission has been checked; that is v0.0.10-x64.
Multiplayer has controller menu navigation (D-pad + A/B, B back) but no
in-game controller support yet; render scale and the performance fixes work
there too.

NEW IN v0.0.9-x64 (hotfix)
--------------------------
- The game no longer freezes while it starts.
- A damaged settings file of the game (players2\config.cfg) is moved aside, and
  the game makes a new one, instead of crashing on every start.
- Characters take much less processor time, in every mode but Multiplayer.
- proxy_d3d9.log is complete when a start goes wrong, and has what the engine
  says before it gives up.
- More than one add-on can be installed in one start.
- Walking emotes go on over stairs.

FROM v0.0.8-x64
---------------
- The emote wheel and add-ons work with any graphics settings. In v0.0.7-x64
  they only did with render scale on.
- The ready-up prompt in Survival is back.
- Notices only listen while the game is in front.
- A controller that reconnects is found again without a restart.
- Characters keep all their parts in full scenes.
- Updates and add-ons run to the end once you said yes.

FROM v0.0.7-x64, the last feature release of 2026
-------------------------------------------------
- Button icons are part of the game's own text (Campaign, Special Ops, Survival).
  [Bindings] EngineGlyphs=0 brings the older icons back.
- All of NCP's settings are in the game: Options, NCP SETTINGS.
- An emote wheel with music and a party mode: hold B on the keyboard in a level.
  The emotes are a separate download that it offers the first time. Not in
  Multiplayer. [Plugins] EmotesEnabled=0 turns it off.
- Signed add-ons: the game can offer add-ons made by this project, live events
  among them. It always asks first.
- Vulkan works in Multiplayer too, and you can choose the graphics card
  (PreferredGpuName).
- Controls work at the start of a level without a click.
- Much less memory with Vulkan: each texture is kept once instead of twice.
- AI textures are kept in packs, which load faster. Ray tracing no longer
  flickers on plants; it is still unfinished and off by default.
- Plugin API 2 for people who write plugins.
Updating from v0.0.5-x64 or later: the game offers it when it starts.
v0.0.6-x64 stays the long-term support (LTS) release. Upgrading is recommended.

From v0.0.5-x64 and v0.0.6-x64: Vulkan with NVIDIA DLSS/DLAA at any render
scale, AI texture upscaling (opt-in, TextureRenderRes), curved surfaces
(preview), depth-aware dust (beta), and NCPConfigurator.exe with presets.

IMPORTANT -- render scale above 100%: how high stays smooth depends on the
mode, the map and your hardware. Raise it in steps and test the mode you
actually play. If you see stutter, lower it back toward 100%.

INSTALL
-------
1. Requires a legitimate Steam copy of Call of Duty: Modern Warfare 3 (2011),
   current (post-2026-09-03) 64-bit version.
2. Copy everything in the zip (d3d9.dll and its .pdb, the plugins and custom_assets
   folders, tools, NCPConfigurator.exe) into your MW3 install folder -- the same folder as iw5sp.exe. d3d9.dll is a small
   loader; the plugins folder holds the mod itself (mw32011ncp.dll), the
   netcode security fixes (mw32011nsp_security.dll) and the emote wheel
   (vi_emotes.dll, not used in Multiplayer).
3. Launch the game normally. No separate injector is needed; the game loads
   this DLL automatically the same way it loads the real d3d9.dll.
4. mw3ncp_config.ini is generated next to iw5sp.exe on first launch. See the
   GitHub wiki's Configuration page for every available key.

UPDATES
-------
When the game starts, the mod checks GitHub for a newer release. If there is
one, it asks: A / Enter downloads it, B / Esc skips that version. You wait in
the main menu until it is done; then the game closes and opens again by
itself. Your config is never replaced. Signed add-ons from this project are
offered the same way. A release that fixes something critical
for your exact version downloads without asking. A line above the bottom-right
build text shows your version's status (Latest, LTS, Supported, Archived). To turn
all of this off (no network access at all), set CheckForUpdates=0 under
[General] in mw3ncp_config.ini.

UNINSTALL
---------
Delete d3d9.dll, d3d9.pdb, NCPConfigurator.exe and the plugins, tools and
custom_assets folders (and mw3ncp_config.ini / mw3ncp_state.ini and the logs
if you want to remove your settings too). The Vulkan/DLSS runtime files the
DLL extracts on launch live in %LOCALAPPDATA%\MW32011NCP\runtime_x64\ and
can be deleted too. The base game files are never modified.

TROUBLESHOOTING
----------------
If anything looks wrong, check proxy_d3d9.log in the same folder -- it
records signature-scan results and hook install/uninstall events.
ncp_loader.log covers the loader: which files it loaded and the update check.

Nothing happens and Steam says the game is running? End iw5sp.exe in Task
Manager and start it again.

Game won't start? Rename mw3ncp_config.ini (e.g. to
mw3ncp_config.backup.ini, so you keep a backup) and launch again; the mod
writes a fresh default config.

MORE INFO
---------
Full documentation, the complete patch history, and the source repository:
https://github.com/k8se10/MW32011NCP

Known issues and current status:
https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md

LICENSE
-------
Free to use, modify, and fork. The one restriction: neither this project
nor any fork/derivative may ever be sold or charged for. See LICENSE for
the full text.

Not affiliated with, endorsed by, or sponsored by Activision, Infinity
Ward, or any of their affiliates.
