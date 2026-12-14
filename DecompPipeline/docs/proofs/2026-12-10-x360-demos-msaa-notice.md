# pmga2: attract demos at any frame rate, MSAA 2x/4x/8x, and the boot notice's wording (2026-12-10)

User requests:
- "Fix the attract demo scenes when first loading the game to be able to run at unlocked framerates. Currently they run at 30 FPS locked."
- "Implement MSAA anti-aliasing, with 2x, 4x, and 8x options."
- "change the text on this initial loading screen to say "computer" instead of "Xbox 360 console""

## Attract demos: cause
The demos replay recorded pad input: 11 channels of 900 16-bit samples, one sample per 1/30 s. The kit held demos at 30 fps (`XB_ATTRACT_FILE`, since 2026-12-06) because at 120 fps a demo ran 4 times fast and Pac-Man left his path.

Where the sample index comes from:
- The demo level has a script entity named `MGR_InputRecorderN`. Its script variables are the sample index and the length (900).
- The script adds 1 to the index on every script update, so one sample per frame, whatever the frame's length.
- 822b0fc0 truncates that float index, and 822791f8 reads the sample of each channel.

How it was found:
1. XB_DATABP read watches on the recordings in the .gam found no reads. Playback works from copies in the level's heap.
2. Watches on those copies found the reader, 822791f8.
3. A float gaining exactly 1 per frame in XB_SNAPMEM's frames was the index.
4. A write watch on that float found the writer: 8226fbf8, the script runtime's "set a variable".

`XB_DATABP` now takes up to four addresses (`r<a>,<b>,<c>,<d>@frame`), using the other debug registers (`runtime/xb_mem.c`).

## Attract demos: change (switchable)
`games/pmga2/xb_native_pm.c` fn_8226fbf8 (native.json). This is the generated body with one test before its store:
- When the entity's name contains "InputRecorder" and the new value is exactly the old value plus 1, the store becomes the old value plus the frame's step over 20 (the step word at 824d330c, in 1/600 s ticks).
- The float is truncated as before, so each sample lasts 1/30 s at any rate and the demo ends after the same time.
- At the console's step of 20 the value is the same, bit for bit.

Defaults and switches:
- `games/pmga2/xb_game.h` defines `XB_ATTRACT_TIMED`. With it, `runtime/xb_main.c` xb_attract_begin no longer holds demos at 30 fps.
- **XB_DEMO_TIME=0** gives the translated route, and the 30 fps hold comes back with it.
- **XB_ATTRACT_HOLD=1** holds 30 fps anyway.
- The log line "demo time: sample N after T ticks (S s) of game time" is written every 300 samples (10 s of recording).

## Attract demos: proof
Headless real-clock runs at 640x360, `--frame-rate` 30, 120 and unlimited. All three played the same demos in the same order. A demo's wall time is the time from its .str load to the next .str load.

| rate | frame step | samples 300 / 600 reached after | frames for 300 samples | CF3B… demo, wall time |
|---|---|---|---|---|
| 30 | 20 | 10.00 s / 20.00 s of game time | 300 | 46.7 → 82.4 s (35.7 s) |
| 120 | 5 | 10.00 s / 20.00 s | 1200 | 46.6 → 82.2 s (35.6 s) |
| unlimited (about 200 fps) | 3–4 | 10.00–10.01 s / 20.00 s | about 1500 | 46.5 → 82.2 s (35.7 s) |

At 60 fps without the fix (`XB_DEMO_TIME=0 XB_ATTRACT_HOLD=0`), the demos cycled every about 1073 frames, about 18 s, instead of 35.6 s.

## MSAA: change (switchable, live)
New option **msaa** = off | 2x | 4x | 8x:
- Kit: `runtime/console_x360.c`, "MSAA anti-aliasing" in the Display menu, off by default.
- Launcher: the "MSAA" list beside "Show the HUD".

New `runtime/xb_gpu_msaa.h`:
- Each surface of the frame's size gets a multisampled twin of the same size and format. That covers the colour targets and depth surfaces the game draws its frame into. It does not cover shadow maps, smaller post targets, or textures a resolve writes.
- `bind_targets` binds the twins when every surface of the draw has one. A draw with no depth test or write (the game's full-screen passes and its 2D) goes to the single-sampled surfaces, unless a twin holds the newer picture.
- The kit tracks, per surface, which copy is newer:
  - Anything that reads a surface first resolves its twin into it. That covers a resolve, a draw sampling it, the frame shown, the HDR split and a saved picture.
  - Colour uses ResolveSubresource. Depth uses a draw that writes sample 0's depth.
  - Clears clear both copies.
- Native HDR's high-brightness buffer gets a twin too (`runtime/xb_gpu_hb.h` hb_ms), which is resolved before the frame is shown. 3D output keeps MSAA off.
- Switches: **XB_MSAA=1/2/4/8** sets the sample count over the menu. **XB_MSAA_POST=1** also draws the full-screen passes into the twins. **XB_MSAA_TRACE=frame** logs that frame's resolves.

## MSAA: proof
- **Picture.** `2026-12-10-x360-msaa.png`: the plaza at 7680x2160 (FXAA off), the same route with MSAA off and at 4x, the frame's most changed part shown 3x. The share of hard steps (neighbouring pixels more than 48 apart) fell from 0.28% to 0.18% (final build). The rest of the picture matches; Pac-Man's idle pose differs between the runs.
- **No errors.** Runs reached the plaza at 2x, 4x and 8x with HDR on and off: no stop, no host error. The high-brightness buffer's twin was made and shown.
- **Resolves.** One plaza frame at 4x had 24 resolves and 2 up-copies of the frame while full-screen passes drew into the twins. Once those passes used the single-sampled surfaces, it had 16 and 0. In level 2 it is about 21 a frame. The rest are the game's own resolves after its geometry passes.
- **Performance.** Level 2 at 7680x2160, 32:9, unlimited, real clock (drive.py), as still / walking frames a second:

| MSAA | HDR off, first build | HDR on, final build |
|---|---|---|
| off | 115.7 / 115.2 | 114.8 / 120.0 |
| 2x | 98.6 / 101.4 | 98.1 / 101.0 |
| 4x | 87.4 / 87.8 | 88.6 / 100.8 |
| 8x | 61.5 / 64.5 | 61.8 / 74.5 |

The first build drew every pass into the twins; the final build sends depth-off passes to the single-sampled surfaces.

## Boot notice: change (switchable)
The notice reads "This game saves data automatically at certain points. Do not switch off the Xbox 360 console when this icon is on the screen."
- It is a string in the boot's `0000000100000001.cfg`, read at frame 2 by the game's wide-string reader 82159038.
- Found with XB_SNAPMEM at the notice (frame 500), then a write watch on the text.

`games/pmga2/xb_native_pm.c` fn_82159038 (native.json) runs the translated body first. Then, in the string just read:
- each "Xbox 360 console" becomes "computer";
- the rest of the text moves up;
- the freed units are set to zero. The text ends at its zero, and the object keeps its size.

The game data is not changed. **XB_TEXT_COMPUTER=0** shows the text as shipped.

## Boot notice: proof
`2026-12-10-x360-notice-text.png` is frame 600 of two headless runs at 1920x1080, with the text as shipped and now. The game wraps the shorter line itself. The log shows one replacement: "text: "Xbox 360 console" read as "computer" (a string of 117 units ...)".

## Not tested
- On the user's laptop through the launcher.
- MSAA with 3D output (kept off there by design).
- The demo pictures at the same moment at two rates; the proof above is the index against game time.
