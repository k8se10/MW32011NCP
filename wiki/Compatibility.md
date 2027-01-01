# Compatibility

## Game version

| Your game | Use |
|---|---|
| **Retail Steam MW3, current version** (64-bit since the 2026-09-03 update) | The latest **`-x64`** release |
| A copy kept on the **old pre-update 32-bit version** | **`v0.3.5-x86`**, the frozen Legacy build. It gets no updates or support. |

This is about the game's version, not your PC. The [[Installation Guide]] explains how to check.

## Client Compatibility

This project is built and verified only against **retail Steam MW3**.

| Client | SP/MP | Status |
|---|---|---|
| **Retail Steam (Windows)** | Both | ✅ Supported, the only verified target |
| Retail Steam via Proton (Linux, Steam Deck) | SP/Survival | 🟡 Runs with the default `GraphicsApi=Vulkan`; the game's own Direct3D 9 mode does not work there. Not regularly tested, and the x64 line is not yet confirmed on a Steam Deck. |
| Plutonium — Multiplayer | MP | ⚠️ **Do not use — see the warning below** |
| Plutonium — Singleplayer | SP | Different binary from retail; not investigated |
| AlterWare IW5-Mod | SP + Spec Ops | Not investigated |
| DeckOps (MW3) | MP via Plutonium | Not investigated; the Plutonium warning applies |

> ### ⚠️ Do Not Use With Plutonium Multiplayer
>
> Plutonium's anti-cheat bans **DLL injection and memory access**: 7 days on a first offense, permanent after that. This project is a proxy `d3d9.dll` that hooks game functions, which is exactly what that system detects, even though the mod only remaps input.

## Modes

| Mode | Status |
|---|---|
| **Survival** | ✅ Recommended. Every core control is live-confirmed, including Predator Missile guidance. |
| **Campaign** | 🟡 Playable on controller. Not every mission has been checked; from `v0.0.10-x64` it has to pass the same tests as Survival. |
| **Special Ops missions** | 🟡 Not tracked mission by mission. They run on the same binary as Campaign/Survival. |
| **Multiplayer** | 🟡 Partial. Controller menu navigation, Vulkan (since `v0.0.7-x64`), render scale, the performance fixes and the netcode fixes. No controller movement, aiming, firing, Sprint or Hold Breath yet (built, held back over a jitter bug); DLSS, motion blur, FSR and the emote wheel are Campaign/Survival-only. |

**Multiplayer and VAC:** VAC is active on retail Multiplayer. No user of this mod has reported a ban, but the risk is real. Every Multiplayer launch shows a notice saying so.

## Campaign missions with special sequences

These sections needed a keyboard/mouse fallback on the old 32-bit line. Their x64 status:

| Mission | Sequence | x64 status |
|---|---|---|
| Hunter Killer | DPV underwater aiming | ✅ Fixed (2026-09-14) |
| Goalpost | Mortar and M2 turret aiming | ✅ Fixed (2026-09-14) |
| Dust to Dust | Elevator/chopper jump QTE | ✅ Fixed (2026-09-14) |
| Iron Lady (AC-130) | Gun switching (105/40/25mm) | 🟡 Likely works since `v0.0.5-x64` (Y sends the command the gunship script listens for); not confirmed in game |
| Turbulence | A scripted sequence where the player should be frozen but isn't | Not re-tested on x64 |
| Mind the Gap | A vehicle-exit prompt | Not re-tested on x64 |

On the old line, Persona Non Grata, Davis Family Vacation and Return to Sender were confirmed fully working. The rest of Campaign was simply untested, not known to be broken.

## Controllers

Any XInput controller, plus native DualSense support. See [[Controller Setup]].

## Operating Systems

Windows only for a native install. See the Proton row above for the unofficial alternative.

## See Also

- [[Known Issues]]
- [[Installation Guide]]
