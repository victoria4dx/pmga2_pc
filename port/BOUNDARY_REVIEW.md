# Direct3D cut review: pmga2 (Xbox 360)

Reviewed 2026-12-05 from `port/boundary_candidates.json` (made by `DecompPipeline/targets/xbox360_ppc/port/tools/boundary.py`)
against the workspace `decomp/` (image.bin, catalog_inputs.json). Reference: Mega Man 10's cut in
`targets/xbox360_ppc/port/games/mega_man_10/boundary.json` and `DESIGN_PORT.md` sections 1 and 2.

## Verdict

Take boundary.py's best span as the cut: **`822faf00`–`8231c9d8`**, the XDK Direct3D library, 567 functions, 136,044 bytes.
Proposed file: `port/boundary.proposed.json` (Mega Man 10's format). Rename it to `port/boundary.json` to adopt it.

Do **not** use the 108-function call-graph set (`members`, `ranges`) as the cut. It finds only the functions reachable from the
`Vd*` and GPU-window seeds. It misses the library's state setters, which the game reaches through tables, not calls.

## Evidence

| Check | Result |
|---|---|
| Every seed inside the span | yes: all 19 `Vd*` callers and 7 GPU-window functions (`823037e8`–`8231c540`) |
| `Vd*` import or GPU-window access outside the span | none |
| Size against Mega Man 10's Direct3D block | 567 functions, 136 KB here; 545 functions, 127 KB there (same library, another XDK build) |
| Library strings inside | `WRN[D3D]: Blank region within stereoscopic 3D front buffer...` (`82303b70`), `D3DCommandBuffer`, `D3DALLOCATECALLBACK` (`8230beb0`), texture-constant dumps (`8230c090`) |
| The 307 functions below the first seed (`822faf00`–`823037e8`) | **Direct3D's render and sampler state getters and setters.** The state tables have exactly Mega Man 10's layout: 101 render-state rows (get, set, default) at `824d4f90`, a zero pad word, then 20 sampler-state rows at `824d5450`. Every row's getter and setter is in this part of the span, apart from two shared stubs below. 96 of the 118 entry points are these setters, called from the game's render module at `820d4xxx`–`820d7xxx` (`820d77b0` alone calls dozens) |
| State-table pointers outside the span | only `8231fbf0` (4 bytes) and `823bdff8` (8 bytes), each used by about 10 rows and with 13 callers: probably shared do-nothing stubs |
| Low edge | `822faef0` (12 bytes, 14 callers, none in the span) stays out; `822faf00` is called only from inside the span |
| Top edge | Moving it past the code just above, which calls span internals (`8231cbb8`, `8231cc40`, `8231cf88`, `8231cff0`, `8231daa8`, `8231db48`, `8231de50`), raises the entry points from 118 to 121–124 with no fewer callees: worse. Including `8231c9d8` (180 bytes, no callers) or not changes nothing |
| Callees the library leaves for (38) | C runtime and kernel-thunk code (`8236fee0` with 386 callers, `82463xxx`, `822f5xxx` near the CRT entry `822f7078`): expected |

## For the port's game header (`port/games/<game>/xb_game.h`)

- `XB_RS_ROWS 0x824D4F90u`, `XB_SS_ROWS 0x824D5450u`. The kit's `XB_RS_COUNT = 101` and `XB_SS_COUNT = 20` (`runtime/xb.h`)
  match this game.
- Entry addresses differ from Mega Man 10's (another build of the library), so this game needs its own entry table
  (`DESIGN_PORT.md`, "Shared with Too Human?").

## Not part of this cut

- **Sound:** no XACT strings, but the XAudio and XMA imports are called from `82320cd0`–`82358518`, just above the Direct3D
  block (`XAudioRegisterRenderDriverClient`, `XAudioSubmitRenderDriverFrame` and `XAudioGetSpeakerConfig` in `82358518` and
  near it; `XMACreateContext` in `8232d5f0`). Mega Man 10 cut its sound engine at one entry each (`XACT3CreateEngine`,
  `XAudio2Create`), found at bring-up. Expect the same here.
- **Waste already spent:** the first translation pass translated the span's functions too. Harmless: the kit never runs them once
  the cut is in place.

## Still needed for the boot stage

`DecompPipeline/targets/xbox360_ppc/port/boundary.json`, which the onboarding tool also asks for, is not in the public repository
(its message says the private remote's master has it).
