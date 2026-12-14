# pmga2: overlay edges at high resolutions, and a Bloom strength option (2026-12-10)

User requests:
- "Fix a minor issue with overlays not entirely covering the top and left side of the screen; you can see a small row of pixels above and/or to the left of the black bars / menu"
- "In addition to the option to disable the bloom entirely, add an option to keep the bloom but reduce how strong it is; 25%, 50%, 75%"

## Edges: cause
The console puts pixel centres on whole numbers; the host puts them on halves. To match, the converted vertex shaders move every position half a *game* pixel right and down (`xb_hp`, and the viewport-off path's `+0.5`). This is right for the game's full-screen passes, whose corners sit at -0.5 and w-0.5.

A shape whose edge is on a whole number is a different case: the game's 2D backdrops, black bars and dims start at 0. The console covers pixel 0 whole, because its centre lies on the shape's edge. At the host's larger scale, the shift moved that edge half a game pixel in, so the frame's first host pixels showed what was underneath:
- at 7680x2160, 3 host pixels on the left;
- at the top, 1 to 3 rows.

The main menu at 32:9 was the plainest case. The game draws its backdrop through its camera to the 16:9 canvas's own edge (x = -0.5 of the frame), and the kit's black bars stop there (`xb_gpu_bind.h` hud_fit). A 3-pixel column of the scene underneath showed between them. On the right, the backdrop reached 3 pixels into the black bar.

## Edges: change (switchable)
`targets/xbox360_ppc/port/tools/shader_convert.py` (every converted vertex shader):
- A corner that the game put exactly on an edge (within a quarter pixel) is not shifted. That means the frame's edge (clip ±1) or the 16:9 canvas's edge (±`xb_view.zw`). The test uses the position before the kit's own moves (`xb_p0`).
- The full-screen passes' corners at -0.5 are a half pixel from the edge, so they shift as before.
- The viewport-off path's `+0.5` follows the same rule at its first and last pixel.

`runtime/xb_gpu_bind.h`:
- `edge_keep_on()` sets `xb_gam.w`.
- **XB_EDGE_KEEP=0** shifts every corner, as before.
- The log line reads "half-pixel shift: corners on the view's and canvas's edges kept there".

## Edges: proof
Headless runs at 7680x2160, 32:9, real clock, all from the same route: main menu, then the plaza. The script is `edge.py` in the session's scratchpad (drive.py's settings).

| | XB_EDGE_KEEP=0 (before) | on (after) |
|---|---|---|
| menu: columns lit at row 500 | 1923..5762: 3 columns of the scene at 1920..1922 (cyan, varying down the column), and 3 columns into the right bar | **1920..5759**, the backdrop's colour from the first column |
| menu: top rows 0-3 / rows 8-11 (mean RGB) | 20.4 21.4 59.8 / 7.9 4.3 44.6 | **7.7 4.1 44.5 / 7.8 4.2 44.5** |
| plaza: columns 0-3 / columns 8-11 (mean RGB) | 126.6 134.2 114.4 / 162.7 170.4 141.8 (a dark band) | **158.7 166.3 140.4 / 161.5 169.1 141.5** |
| menu: bottom row | the backdrop | the backdrop |

Picture: `2026-12-10-x360-edges.png` (the menu's left and right edges, before and after, 8x).

Not checked directly: the in-game cutscene bars from the user's second picture. Those bars reach the frame's top edge, the case the frame-edge rule covers, but no run here reached a cutscene.

## Bloom strength: change
The bloom's last pass, f2a4a653, draws the glow over the scene with source alpha / inverse source alpha. The glow's alpha is its mask. The option multiplies that alpha by the strength, so the scene moves that share of the way towards the glow.

- `games/pmga2/xb_game.h`: `XB_BLOOM_PART`, the pass's last instruction with `r0.w * %s`.
- `runtime/xb_gpu_draw.h`:
  - `make_part` compiles the pass at 0.25, 0.5 and 0.75 beside it (log: "bloom strength: pass f2a4a653 made at 25, 50 and 75% as well (3 of 3)").
  - `make_edited` is the shared text edit that `make_sharp` also uses now.
- `runtime/xb_gpu_bind.h` `bloom_part`: the draw takes the chosen version while Bloom is on. At 100% it takes the pass as made, so 100% is the original.
- `runtime/console_x360.c`: the option `bloom-strength` (Display menu "Bloom strength": 25%, 50%, 75%, 100% (the original)). It is live and changes no game state; the default and the original are both 100%. The flag is `--bloom-strength 25|50|75|100`.
- `port/src/launcher/launcher.c`: a Strength list under the Bloom box (greyed while Bloom is off) and the settings key `bloom-strength`. Its self-test reads the default 100, writes 50 and reads it back ("passed").
- `runtime/xb_main.c`: a bring-up live line, `option ID WORD`, sets a live option before the next frame. That is how one run shows the same moment at each choice.

## Bloom strength: proof
One headless run on the fixed clock (XB_FIXED_TICKS=10) at 7680x2160, standing in the plaza. Frames 3841 to 3846 were drawn at 100%, 75%, 50%, 25%, off, then 100% again, switched by live lines between frames. Each picture's change from "off" was fitted against the 100% picture's change, over the 456,016 pixels the full bloom moves by more than 6:

| strength | fitted share of the full bloom's change |
|---|---|
| 75% | **0.751** |
| 50% | **0.501** |
| 25% | **0.250** |

Between frames, the scene itself changed by a mean of 0.06 per channel, measured from 100% at frame 3841 against 100% at 3846. The second 100% (3846, the frame after bloom was switched back on) fits 0.875 of the first. The game's glow chain seems to take a frame or two to build up again after Bloom is turned off and on. Nothing changes while the option stays put.

Picture: `2026-12-10-x360-bloom-strength.png` (the plaza's right side at 100, 75, 50, 25% and off).
