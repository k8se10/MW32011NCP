MW32011NCP -- Native Community Patches for MW3 (2011)
v0.0.6-x64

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

NEW IN v0.0.6-x64: hotfix. tools\TextureCacheBuilder.exe now writes its cache to the game's
texture_upscale_cache folder (it wrote to tools\texture_upscale_cache, which the mod never reads).
Everything else is as in v0.0.5-x64 (major release: the graphics suite)
-----------------------------------------------------
This is the biggest graphical improvement so far and completes the graphical
enhancement suite (polish continues). Ray-traced lighting is planned for
v0.0.7-x64 and stays off.
- Vulkan + NVIDIA DLSS/DLAA at any render scale (StreamlineEnabled=1 for DLSS).
- AI texture upscaling (opt-in, TextureRenderRes=2x/3x/4x): Real-ESRGAN
  upscales the game's textures and caches them; the cache fills as you play,
  with parallel loading and a GPU limit so it doesn't hurt play. The first
  loads with it on are slow while the cache fills; those waits are normal.
- Curved surfaces (preview, off by default, CurvedSurfaces=1): GPU tessellation
  rounds model and world edges. Campaign/Survival with Vulkan.
- Depth-aware dust (beta, off by default, ModernizeSandstormFx=1): replaces
  Dome's clipping sandstorm sprites with wind-driven dust that respects walls.
- NCPConfigurator.exe: a settings window with a Visual Enhancements page and
  Off/Light/Balanced/High/Ultra presets.
- In-game updates and version status (new loader + plugins layout). Updating
  FROM v0.0.4-x64 is a manual copy; from here on the game offers updates.
- Controller buttons press the game's real binds, hold-Y ready-up survives
  rebinding, no input leaking into menus, vibration only for controller play.
- A large crash, freeze and stutter hardening pass. All diagnostics and
  developer tools are now off by default ([Developer] keys).
v0.0.6-x64 is the long-term support (LTS) release since 2026-12-20.
Every earlier x64 release is archived.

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
one, it asks: A / Enter downloads it while you keep playing, B / Esc skips
that version. It installs itself and is used the next time you start the
game; your config is never replaced. Signed add-ons from this project are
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
