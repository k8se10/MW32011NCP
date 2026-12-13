# Identifying the first-person weapon's draws (static research, 2026-12-13)

Goal: tell the weapon/arm draws apart from the world, for the ray-traced AO/GI composite, ray-traced sun shadows and
later effects (DLSS motion, neural pass), without guessing from depth.

## Finding

`RB_DrawView` (`FUN_14018e0d0`) draws its lists in this order (offsets relative to the view):

| Order | Call | List | Notes |
|---|---|---|---|
| float-Z pass | `FUN_14018dcd0(5, ...)` | | world depth only |
| clear | `FUN_14018e010` / clear of the scene target | | colour, depth, stencil |
| 1 | `FUN_1401b1d40(view, view+0xc38, state)` | `+0xc38` | **the viewmodel list** (see below) |
| 2 | `FUN_1401b1f00(view, view+0xa18, ...)` | `+0xa18` | lit |
| 3 | `FUN_1401b1fa0(view, view+0xb28, ...)` | `+0xb28` | emissive / transparent |
| SSAO | `FUN_140197670` ... | | where the RT AO and composite run |
| 4 | `FUN_1401b1c10(view, view+0xf68, ...)` | `+0xf68` | alternate view state (`FUN_1401e1640`); not the weapon |

Why `+0xc38` is read as the viewmodel: `FUN_1401b1d40`, and only it among the list functions, applies the dvar at
`0x141884bc0`, registered as `r_fog_depthhack_scale`, "Fog color scale for viewmodel (< 0 disabled) [SP Only]", to the
fog colour before drawing its list. Drawing the first-person weapon first is the usual early-depth arrangement.

## What this explains

- The tank showing through the hand with the composite at the SSAO step: the weapon is already in the scene image.
- "0 sun-shadow binds after the SSAO step": everything sun-shadowed is drawn before it.
- The 2026-12-13 reading that the `+0xf68` list was the weapon was wrong.

## How to use it (not built)

1. **Sun shadows:** hook `FUN_1401b1d40`, set a flag for the duration of the call; a sun-shadow shader bound while the
   flag is set keeps the engine's original. Exact, no threshold, no state change.
2. **Composite mask:** the weapon list is drawn into a freshly cleared depth buffer and nothing else has been drawn
   yet, so the depth buffer right after the call is exactly the weapon's silhouette (every texel nearer than the clear
   value). Copy it at that moment. A copy recorded in DXVK's own command stream (a small fork entry point) keeps the
   order right with no flush, no wait and no D3D9 state change. A stencil bit is the alternative, but the engine's
   material state sets stencil per draw and would have to be checked first.

## To confirm live (one run)

Count calls of `FUN_1401b1d40` and the list's surface count (`view+0xc38`) per frame: non-zero with a weapon out, zero
with no viewmodel (for example `cg_drawGun 0`). Also check whether the clear between the float-Z pass and list 1 covers
depth on every path (`view+0x9dc` selects the clear path).

Signature: not yet taken; `FUN_1401b1d40` is at `0x1401b1d40` in the current `iw5sp.exe`.
