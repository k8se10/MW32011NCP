# Neural rendering for MW3: feasibility (2026-12-12, research only, no code)

Goal (user idea): a neural pass built for this game that cleans up, denoises and improves the picture, ideally on any
GPU. All of this is from public headers, documentation and release file lists. No NVIDIA binary was run or analyzed.

**The SDK has its own repository: [OpenNR](https://github.com/k8se10/OpenNR)** (MIT). Its `docs/design.md` is the
current design; this note keeps the MW3-side research.

The staged plan is `neural_rendering_plan.md`.

## Design rule (user, 2026-12-12): a finisher, not a definer
Replicate the idea, but feed it much better input than a plain game frame. Lighting comes from our baked ray tracing, detail
from upscaled textures, shape from tessellation, edges from render scale or our own anti-aliasing. The network only polishes.
- It predicts a small correction to the frame, with a hard limit on how far a pixel may change.
- It is the last enhancement before the frame is presented: ray tracing, upscaled textures, tessellation, DLSS/DLAA
  or render scale, sharpening, motion blur and dust all come first. It works the same with or without DLSS/DLAA.
- The HUD and overlay text must not be altered: run it on the 3D picture and draw them afterwards, or mask them out.
- It must be trained with those effects switched on, or it will try to clean away motion blur and dust.
- A strength setting down to zero, and a mask for the weapon where needed.
- Turning it off must leave a picture that is already good.
- Training target: the same scene rendered far more expensively (very high render scale, many rays per pixel), so the
  model learns to close a small gap rather than invent a look. Getting matching pairs (static camera, settings switched
  between frames) is the first thing to prove.

## Requirement (user, 2026-12-12): any GPU, ray tracing not required
NVIDIA, AMD and Intel alike, with or without ray tracing hardware.
- Nothing required may be vendor specific. DLSS, DLAA and ray tracing can improve the input where present, never be
  needed.
- The network runs as ordinary Vulkan compute. Cooperative vector or matrix support is only a speed-up, chosen at run
  time, with the same output.
- The time budget is set by the weakest cards we support; strength and network size need tiers.
- Better lighting comes mainly from re-baked lightmaps (`baked_rt_lighting.md`), which cost nothing extra at run time.

## We own the upstream data (user, 2026-12-12)
The whole chain is ours (game hooks, our DXVK fork, our lighting), so the pass need not infer what other techniques
have to guess, and depends on no vendor feature to get its inputs. Where the data exists in the game or in our
renderer, we hand it to the network directly: depth, normals, albedo, motion, lighting and masks for HUD and weapon.
This removes the albedo limitation noted below for ready-made denoisers: our fork can write extra buffers from the
game's own draws. Each buffer still has to be built and validated (motion vectors are not yet), so "available to us"
does not mean "done".

## Portability (user, 2026-12-12): a possible open-source alternative to full NR
Build it as its own library from the first line, usable by any game or engine; MW3 is only its first host.
- **Core:** Vulkan compute, no dependency on NCP, the DXVK fork or this game. Own folder, build, version and licence.
- **Contract:** one full-featured version. Colour, depth, normals, albedo, motion, lighting and masks are all
  required. No reduced mode for hosts that supply less: integrating it is real work, not plug and play.
- **It is an SDK for developers, not a tool for players:** a library, headers, documentation, training code and a
  reference integration. No injector, drop-in DLL or auto-detection for arbitrary games.
- **Host adapters:** everything game specific (capturing buffers, ordering, HUD handling) stays outside the core. NCP
  is the reference adapter.
- **Weights and training data:** frames captured from commercial games cannot be published. Public weights should be
  trained on content we are allowed to share; a game-specific model can be trained locally. The training code and the
  way to make data must be open too.
- **To decide before any code is published:** the licence (a permissive one with a patent grant, such as Apache-2.0,
  suits a library others integrate) and whether it gets its own repository.

## What NVIDIA's public Streamline says about DLSS neural rendering
- `sl_core_types.h` (already in our vendored copy): feature `kFeatureDLSS_NR = 1004`, plugin name `dlss_nr`.
- Buffers: `kBufferTypeUpliftInputColor` (70), `kBufferTypeUpliftOutputColor` (71, may be the same image as the input),
  and an optional 4-channel `kBufferTypeUpliftControlMask` (72).
- The 2.14.0 changelog announces the `sl.dlss_nr` plugin. NVIDIA's driver headers list an override and presets A-D.
- **Not public (checked repo and the v2.14.16 SDK zip):** no `sl.dlss_nr` DLL, model, source or `sl_dlss_nr.h`
  options header, and no mention in the programming guides. So it cannot be integrated today.
- NVIDIA's announcements say the model takes colour and motion vectors and infers lighting and materials.

If NVIDIA publishes it, our side already creates the Streamline frame, constants, motion-vector and colour tags; the
new work would be the three tags above plus whatever options the header defines. NVIDIA GPUs only.

## Community projects (checked 2026-12-12, their public pages only)
- Several projects already run the NR model (`nvngx_dlssnr.dll`, NGX feature 18) in games that don't ship it:
  [dlss5-bridge](https://github.com/NIGos/dlss5-bridge) (MIT, D3D11 and Vulkan, mirrors through D3D12),
  [OptiScaler DLSSNR forks](https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass) (GPL-3.0, including DXVK),
  and [a study of the network structure](https://github.com/GORXE111/DLSS5).
- Their setup notes: NVIDIA's signed 310.9.16 runtime runs on RTX 50 only; older cards need a modified copy. Some
  projects refer to leaked builds or extracted weights.
- **For this project:** no modified, leaked or redistributed NVIDIA files and no analysis of NVIDIA binaries (the RTX
  SDK licence forbids it). Loading an official DLL the player already has would still use an undocumented interface.
  GPL code cannot be copied into this repository's permissively licensed parts.

## Our own pass (GPU-agnostic)
| Piece | Choice | Notes |
|---|---|---|
| Light | Re-baked lightmaps; live ray query optional | RT cores speed up ray intersection only; they do not run networks |
| Noise from tracing | A non-neural denoiser first (NVIDIA NRD or AMD FidelityFX, check licences) | No training needed |
| Network | Compute shaders in our DXVK fork; `VK_EXT_cooperative_vector` where the driver has it | Driver support not yet checked |
| Shape | The existing curved-surface tessellation | A screen pass cannot reliably reshape silhouettes |

- A small open model exists ([lvk-oidn-denoiser](https://huggingface.co/rokuz7/lvk-oidn-denoiser), Apache-2.0, about
  1 ms on an RTX 4090 by its own figures) but expects albedo and normals. The game does not hand out albedo today; we would capture it in our fork, or
  need retraining.
- ncnn as we use it today goes through the CPU, so it is too slow to run every frame.
- Training pairs would have to be captured from the game. Captures are game content and stay out of the repository.

## Suggested order
1. Baked lighting first; denoising matters for the bake and for any live tracing (non-neural).
2. A tiny colour and depth cleanup network in a compute pass; add motion once motion vectors are validated.
3. Give it the same contract as NVIDIA's (colour in, colour out, optional mask), so either backend can sit behind it.
