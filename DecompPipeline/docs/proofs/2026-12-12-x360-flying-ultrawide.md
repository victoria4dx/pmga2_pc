# pmga2: the flying levels at ultrawide (2026-12-12)

The user: in Spiral Chopper the player cannot leave the 16:9 area and the crosshair jumps from the 16:9 edge to the 32:9 edge; in Cyli Skies
the crosshair does the same, the player does not stop.

| Fault | Cause | Fix | Switch |
|---|---|---|---|
| Crosshair jumps | The game's world-to-screen answer (`8221b9e0`) takes the frame's edges as +-640, but the HUD draws +-640 at the 16:9 edges: the crosshair stood at half its true distance. Past a third of the width the edges layout then threw it outward as a corner piece | `xb_gpu_view_screen`: the answer scaled to the frame. `hud_world_pinned`: crosshairs, reticles and the interact prompt are never moved by the layout | `XB_HUD_SCREEN=0`, `XB_HUD_PINNED=0` |
| Chopper stops at 16:9 | Its script holds it within 20 units of its path (variable 496b0004) | `flight_reach` in `xb_native_pm.c`: times the frame's width over 16:9's, 40 at 32:9 | `XB_FLIGHT_REACH=0` |

Cylindria (Cyli Skies) has the same variable but already passes 16:9 with it. Doubled, she hit a dome and lost all her hearts in the test, so
hers is the original.

Checked headless: both levels at 32:9, held right and left; Spiral Chopper with the edges and the centred layout, and with DLSS and HDR (DLAA);
at 16:9 neither change applies; the World Map prompt stays over its console. `port/checks/regress.py` has `flight` and `flight16` cases, and
now uses fixed saves (it read the player's own, which had moved on to another level).

Known: with the wider reach the chopper can touch scenery that the original reach kept out of its way. Held hard left from the start of Spiral
Chopper it ran into a sign post and lost hearts; it comes free when steered away.

Not checked: a level played to its end, shooting at targets in the outer areas, 21:9, other flying levels, a real window.

The whole `regress.py` (plain, msaa2, dlss, flight, flight16) passes on this build.
