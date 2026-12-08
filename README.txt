MW32011NCP -- Native Community Patches for MW3 (2011)
v0.0.4-x64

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
Multiplayer has controller menu navigation (D-pad + A/B, B back), Sprint
and Hold Breath, but no in-game controller movement/aiming yet; render scale
and the performance fixes work there too.

NEW IN v0.0.4-x64 (stability release)
-------------------------------------
- Launch crashes fixed for good: log lines that outgrew their buffer used to
  kill the game at boot (the cause of most "game won't start" reports on
  v0.0.3-x64). Every one now truncates instead of crashing.
- Close-up shadows fixed. SkipRedundantShadowActivation is now off by
  default, and existing configs are reset to 0 once. Set it back to 1 if you
  prefer the extra FPS over close-up shadow quality.
- The netcode security fixes are now actually in the download: the plugins
  folder (plugins\mw32011nsp_security.dll) was missing from every earlier
  x64 zip. Copy it into the game folder along with d3d9.dll.
- Multiplayer: controller Sprint, Hold Breath and auto-stand-on-sprint
  (new, not yet confirmed in live play).
- AI texture upscaling (TextureRenderRes) is unfinished and stays off.
  Leave it at 1.

Still here from v0.0.3-x64: Vulkan rendering by default in
Campaign/Survival (GraphicsApi=LegacyD3D9 to go back), opt-in NVIDIA
DLSS/DLAA (StreamlineEnabled=1), major performance fixes, the small-room
reverb fix, and controller menu navigation in Multiplayer.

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
2. Copy d3d9.dll (and its companion .pdb) AND the plugins folder into your
   MW3 install folder -- the same folder as iw5sp.exe. d3d9.dll is a small
   loader; the plugins folder holds the mod itself (mw32011ncp.dll) and the
   netcode security fixes (mw32011nsp_security.dll).
3. Launch the game normally. No separate injector is needed; the game loads
   this DLL automatically the same way it loads the real d3d9.dll.
4. mw3ncp_config.ini is generated next to iw5sp.exe on first launch. See the
   GitHub wiki's Configuration page for every available key.

UPDATES
-------
When the game starts, the mod checks GitHub for a newer release. If there is
one, it asks: A / Enter downloads it while you keep playing, B / Esc skips
that version. It installs itself and is used the next time you start the
game; your config is never replaced. A release that fixes something critical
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
