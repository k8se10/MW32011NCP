MW32011NCP -- Native Community Patches for MW3 (2011)
v0.0.7-x64

WHAT THIS IS
------------
Native controller support (movement/look/every button hooked directly into
the game's own real engine functions, not a keyboard/mouse emulation
mapper), a visual/performance enhancement suite (render scale, motion blur,
FSR sharpening, frame pacing, Vulkan rendering and optional NVIDIA
DLSS/DLAA), and four fixes for real, exploitable vulnerabilities in MW3's
own base-game netcode -- all built in and enabled by default, except DLSS,
which is opt-in.

Survival's own controller support is Gameplay Complete: every core control
is live-confirmed working, including Predator Missile guidance. Campaign
ships best-effort (never a release gate, same as the prior 32-bit line).
Multiplayer has controller menu navigation (D-pad + A/B, B back) but no
in-game controller support yet; render scale and the performance fixes work
there too.

NEW IN v0.0.7-x64
-----------------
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
- AI textures are kept in packs, which load faster. Ray tracing no longer
  flickers on plants; it is still unfinished and off by default.
- Plugin API 2 for people who write plugins.
Updating from v0.0.5-x64 or v0.0.6-x64: the game offers it when it starts.
v0.0.6-x64 stays the long-term support (LTS) release. Upgrading is recommended.

From v0.0.5-x64 and v0.0.6-x64: Vulkan with NVIDIA DLSS/DLAA at any render
scale, AI texture upscaling (opt-in, TextureRenderRes), curved surfaces
(preview), depth-aware dust (beta), and NCPConfigurator.exe with presets.

Still here from v0.0.4-x64: no launch crashes from long log lines, the
close-up shadow fix and the netcode security plugin. From v0.0.3-x64: Vulkan by default in Campaign/Survival
(GraphicsApi=LegacyD3D9 to go back), major performance fixes, the small-room
reverb fix and Multiplayer menu navigation.

IMPORTANT -- render scale above 100%: this release fixed the main cause of
render scale's disproportionate cost, but the safe ceiling is still not one
fixed percentage -- it depends on the mode, the map and your hardware.
Before this fix, 200% was clean in Campaign/Survival but stuttered in
Multiplayer, and Multiplayer hasn't been re-measured since. Test any
increase deliberately in the mode you actually play; if you see stutter,
lower it back toward 100% rather than trusting a number that was safe
somewhere else. Full detail in PATCHNOTES.md.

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
the main menu with a progress bar; then the game closes and opens again by
itself. Your config is never replaced. Signed add-ons from this project are
offered the same way. A release that fixes something critical
for your exact version downloads without asking. A line above the bottom-right
build text shows your version's status (Latest, LTS, Supported, Archived). To turn
all of this off (no network access at all), set CheckForUpdates=0 under
[General] in mw3ncp_config.ini.

UNINSTALL
---------
Delete d3d9.dll and the plugins folder (and mw3ncp_config.ini / mw3ncp_state.ini / proxy_d3d9*.log / ncp_loader.log
if you want to remove your settings too). The Vulkan/DLSS runtime files the
DLL extracts on launch live in %LOCALAPPDATA%\MW32011NCP\runtime_x64\ and
can be deleted too. The base game files are never modified.

TROUBLESHOOTING
----------------
If anything looks wrong, check proxy_d3d9.log in the same folder -- it
records signature-scan results and hook install/uninstall events.
ncp_loader.log covers the loader: which files it loaded and the update check.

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
