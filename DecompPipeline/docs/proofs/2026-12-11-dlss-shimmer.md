# DLSS shimmer fix (pmga2, 2026-12-11)

The user: "DLSS needs tweaking. There is shimmering in certain areas of the game with it enabled, such as the screen in the plaza."

## Cause

The game's 3D pass writes four colour targets and depth. DLSS upscales one of them, the lit colour. The others are read by the game's
later full-screen passes:
- target 2 holds the emissive light, which is the plaza screen's picture;
- the fog and edge passes read the depth and the normals.

Those targets were brought up to full size with a plain bilinear (or nearest, for depth) draw from the low-res copy. That copy is drawn
moved by DLSS's per-frame jitter, so everything in it moved by up to a pixel every frame.

Measured from 8 consecutive plaza frames at 1920x540 (mean change from one frame to the next, 0–255 per channel):

| | Screen | Trees | Whole frame |
|---|---|---|---|
| Native | 0.02 | 0.06 | 0.02 |
| DLSS Quality (before) | 10.82 | 3.37 | 2.41 |
| DLSS's own output (its dumps) | 0.09 | 0.20 | – |
| DLSS Quality, jitter off (`XB_DLSS_JITTER=0`) | 0.03 | 0.04 | 0.02 |

DLSS's own output was steady, so the shimmer came from the other targets, and the jitter was what moved them. Bloom on or off made no difference.

## Fix (all switchable)

- **`runtime/xb_gpu_dlss_taa.h`** (new): each target that DLSS does not handle keeps a full-size history, as DLSS does internally.
  - Each frame, the low-res texel nearest to the pixel (with the jitter taken back out) is blended 10/90 with last frame's history.
  - The history is read where the camera's motion vectors say the pixel was last frame.
  - It is clamped to the texel's 3x3 neighbourhood, so moving or newly visible things don't trail.
  - Depth is treated the same way.
  - `XB_DLSS_TAA=0` restores the old plain bring-up.
- **`dl_motion`** (`xb_gpu_dlss.h`): the motion vectors are now made once a frame and shared by DLSS and the accumulation.
- **Plain bring-up** (`xb_gpu_dlss.h`): it now samples where the jitter moved the picture. `XB_DLSS_UNJITTER=0` turns that off.
  On its own this only took the screen from 10.8 to 8.9.
- **Mip bias** (`dl_sampler`): draws into the low-res copies sample textures with a bias of log2(render/output), NVIDIA's guidance for DLSS
  (−0.58 at Quality). `XB_DLSS_BIAS=0` turns it off.
- **`XB_DLSS_JITTER=0`** is a diagnostic switch only: it turns the jitter off.

## Result

| DLSS Quality | Screen | Trees | Whole frame |
|---|---|---|---|
| Before | 10.82 | 3.37 | 2.41 |
| Accumulation | 0.83 | 0.39 | 0.32 |
| Accumulation + mip bias (default) | 1.15 | 0.48 | 0.38 |

- With the default settings, the screen shimmers about 9 times less and the trees and whole frame about 6–7 times less.
- The mip bias makes the screen a little sharper: edge strength 16.3 against 15.7 (native 20.6).
- Pictures:
  - [`flicker_before_after.png`](2026-12-11-dlss-shimmer/flicker_before_after.png): the frame-to-frame change map.
  - [`screen_before_after.png`](2026-12-11-dlss-shimmer/screen_before_after.png): 3 consecutive frames of the screen, native / before / after.

**Frame rate.** 7680x2160 with DLSS Quality, the same drive route with `XB_DLSS_TAA=1` and `XB_DLSS_TAA=0`:
- the uncapped menu stretches gave 163–171 fps against 169–173;
- the plaza walk was about 60 fps in both (even-step pacing).

The cost is within run-to-run noise.

**Not covered.** Only the camera's motion is in the motion vectors, as for DLSS itself. Things that move on their own rely on the
neighbourhood clamp, so a fast-moving object can still show a slight soft edge. 3D (stereo) output does not use DLSS, so it is unchanged.
