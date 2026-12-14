# Plan: in-game recorder and scene editor (single player only)

**Status:** Roadmap Idea, priority raised (2026-12-14). Requested 2026-12-13; a large plan, nothing built. A first
string scan is done (below).

## Goal
A scene recorder in the style of Rockstar Editor, a Blender scene, or the theater mode of Black Ops 1 and 2: record
what is actually happening in the game, then re-render it in the engine from any camera. Used for replays, edits,
animations and trailers, both during live play and from a recording. `iw5sp.exe` only; never Multiplayer.

**Hard requirement:** a recording is game state, not video. Playback must represent what really happened (every
character, vehicle, weapon, pose, shot, effect and sound), so that a new camera angle shows the true scene.

## What it needs (to be researched, none of this is proven)
1. **Capture:** everything visible or audible: entities with transforms and animation poses, the player's full body
   and weapon (from a free camera the first-person weapon view is not enough), shots, effects, destruction, sounds,
   and level script state that changes the world.
2. **Playback:** the engine renders from the recorded state while the live simulation is held, with pause, slow
   motion, rewind and scrubbing.
3. **Free camera and keyframes:** camera paths on a timeline with keys and easing, FOV and roll, usable live and on a
   recording.
4. **Editing:** trim, cut between cameras, retime; save and load projects.
5. **Output:** clean frames without HUD, later depth and motion passes.

## Lead to check first
IW engines descend from id Tech 3, where the client renders from a stream of server snapshots and can record and
replay that stream as a demo. That is how theater modes of this family work. If `iw5sp.exe` single player still feeds
its client through snapshots from its own local server, recording that stream would give true scene state almost for
free; client-side things (first-person weapon, some effects and sounds) would need separate capture. Not yet checked.
The developer expects it to work this way, with the host's own local server in place of multiplayer's remote one. The
point to verify is whether single player really serialises snapshots to its client or shares state directly in memory.

## First string scan (2026-12-14, static, `iw5sp.exe` x64)
Names present in the executable. A name shows only that the string exists, not that the path works in single player.
- Demo and theater: `isdemoplaying`, `isdemofreecamera`, `isdemofollowcamera`, `isdemocliprecording`,
  `getdemosegmentcount`, `getdemosegmentinformation`, `isClientDemoEnabled`, `theater_active`.
- Camera and time: `freecamera`, `noclip`, `set_pip_free_camera`, `cg_fov`, `cg_drawGun`, `cg_draw2D`,
  `timescale`, `com_timescale`.
- Client and server: `<svc_snapshot`, `svc_EOF`, `loopback`. This supports, but does not prove, the snapshot lead.

**Spectator movement survives (same day).** The movement tick `FUN_1400168a0` still branches on `pm_type`
(playerState +4): type 2 runs `FUN_140013eb0` (noclip, follows the view) and type 3 runs `FUN_1400144d0` (level
flight), both without collision. `[Developer] FreeCamera` uses type 2. It moves the player itself; a camera detached
from the player, hiding the weapon and HUD, and keyframed paths are still to do.

## Existing research that applies
- Per-entity transform capture from the dynamic object pool (`x64_migration/vulkan_dlss_pipeline_research.md`).
- The engine's camera matrices, and the weapon's own draw list (`x64_migration/viewmodel_draw_identification.md`).
- Poses are CPU-skinned, so bone data is readable on the CPU (`x64_migration/rt_design_dxvk.md`).
- Save states (`known_issues.md` issue #80, paused) overlap on what the game's state consists of.

## First step when taken up
A scoping pass on the snapshot/demo path in `iw5sp.exe`, then decide between snapshot recording and direct state
capture. The smallest useful first version is a keyframed free camera on live gameplay, with HUD and weapon hidden and time
control, which is enough to shoot footage before recording and playback exist.
