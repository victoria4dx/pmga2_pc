# pmga2: ultrawide regressions (2026-12-12)

The user: "Several things you fixed have regressed": the plaza beside the main menu again; the yellow ring and stars outside the HUD boxes.

| Fault | Cause | Fix | Switch |
|---|---|---|---|
| Plaza beside the main menu | The black bars (2026-12-08) were cleared into the single-sampled surface only. MSAA and DLSS (2026-12-10) draw into a twin, which was then resolved over them | `xb_gpu_msaa.h` `ms_clear_part`: partial colour clears go to the twin too (also the game's own) | `XB_MS_CLEAR_PART=0` |
| Ring and stars away from the box (edges layout) | Not a regression: never handled. They are particles (vs fc00efe9) under the HUD's scene, and only vs f40239b2 counted as HUD | `xb_game.h` `XB_HUD_FX_VS`, `xb_gpu_bind.h` `hud_fx_piece`: placed, clipped and hidden as HUD pieces | `XB_HUD_FX=0` |
| Stop "more raster states than the scissor's table holds" when shadow options change in play (twice in the user's logs) | A table of 16; each shadow or field-of-view choice adds entries | 640 entries; the depth-bias table 32 to 512 (past 32, shadows silently lost their bias) | none |

Checked headless at 32:9: menu bars black, picture in columns 1920..5759 at 7680x2160 with MSAA 2x and with DLSS Quality; ring and stars in
the pellet box with MSAA 2x and DLSS; gone with the HUD off; 36 shadow and field-of-view combinations in one run, 39 biased states, no stop.
World map stars, World Map prompt and level board looked right with MSAA 2x and HDR.

Not checked: the ghost and lives boxes' ring (same draw path), a cutscene's bars and the checkpoint box with MSAA or DLSS, a real window.

Kept as a check: `pmga2_pc/port/checks/regress.py`.
