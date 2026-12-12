# Neural rendering for MW3: feasibility (2026-12-12, research only, no code)

Goal (user idea): a neural pass built for this game that cleans up, denoises and improves the picture, ideally on any
GPU. All of this is from public headers, documentation and release file lists. No NVIDIA binary was run or analyzed.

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

## Our own pass (GPU-agnostic)
| Piece | Choice | Notes |
|---|---|---|
| Light | Ray query (`VK_KHR_ray_query`) | RT cores speed up ray intersection only; they do not run networks |
| Noise from tracing | A non-neural denoiser first (NVIDIA NRD or AMD FidelityFX, check licences) | No training needed |
| Network | Compute shaders in our DXVK fork; `VK_EXT_cooperative_vector` where the driver has it | Driver support not yet checked |
| Shape | The existing curved-surface tessellation | A screen pass cannot reliably reshape silhouettes |

- A small open model exists ([lvk-oidn-denoiser](https://huggingface.co/rokuz7/lvk-oidn-denoiser), Apache-2.0, about
  1 ms on an RTX 4090 by its own figures) but expects albedo and normals. The game gives us no albedo, so it would
  need retraining.
- ncnn as we use it today goes through the CPU, so it is too slow to run every frame.
- Training pairs would have to be captured from the game. Captures are game content and stay out of the repository.

## Suggested order
1. Denoise our own ray tracing (non-neural).
2. A tiny colour and depth cleanup network in a compute pass; add motion once motion vectors are validated.
3. Give it the same contract as NVIDIA's (colour in, colour out, optional mask), so either backend can sit behind it.
