# pmga2 bring-up notes

## First picture (2026-12-05)

The port draws the game's boot loading screen: the key art and the copyright line (`pictures/first_picture_frame1200.png`, frame 1200 of a
headless run with `XB_POKE=82864ee8=0`). Two fixes made it appear:

- **Draws read the device.** The kit filled a draw's texture fetch constants and shader constants from the device only for Too Human's
  draw entries. pmga2's DrawVertices (82305eb8) and DrawIndexedVertices (823062d0) are now listed in `XB_DEV_DRAWS`
  (games/pmga2/xb_game.h, used in runtime/xb_d3d.c lib_entry). Before this, every draw had all-zero constants and no textures.
- **SetTexture offset.** The body computes `device + 24 * (0x30 + sampler)`, which is already `device + 0x480 + 24 * sampler`. The
  port's case (runtime/xb_d3d_pm.h, 82300bf8) added 0x480 a second time, so textures landed in the vertex constants.

Not right yet at the time (the glyph block was later found to be the vertex cache, below, not the scissor):

- A block of glyphs sat in the middle of the screen.
- getTextureWeights follows the host's 2x texel grid, not the console's.
- XMA audio is silent (no xma_decoder.dll).

## The boot stall (solved): script values lost their float result

The boot used to stop in the first loop of 821818e8 (called from 822ec388), waiting for scene 82864d80's busy count +0x168 to reach 0.
The count was held by **DG_BootSequence879** (widget flags +0x220 bit 0x100), which the .gam start script shows together with
**DG_Logo096**. Two readings in the earlier notes were wrong: 822cb480 *closes* a widget (flag 0x2 means "closing", and its outro
finishing, event 0xe in 822c3a50, detaches it through 821f4f50), and 822ec1f0 is gcDoUIShowDialog, not a spawn.

How the boot script should advance (read from the .ls/.gam in the heap):

- DG_BootSequence's states: Default, _ESRB, _NamcoBandai, _Namco, _Dolby, _DTS, _VE2, _Initialize, _Legal, _AntiPiracy, _Autosave, Done.
- DG_Logo's OnShow sets its timer ttmrDG_Logo to `max(EventVar[1] - DG_LogoMinTime, 0.01)` (BOOT_LogoTimeout 3.0, minus 0.333).
  When the timer runs out, its Timeout handler hides DG_Logo and sends "Next" to DG_BootSequence, which steps to the next logo.

**The cause.** That max() is gcValBinaryOp (vtable 8200f0bc, evaluate 82206590): it returns its operands' results through a call through
a pointer, so `returns.py` cannot tell its result register ('?'). The port translator then made it return r3 only, and the caller read
f1 as 0.0. The timer was set to 0 ms, never fired, and DG_BootSequence never advanced. 3290 functions had this shape.

**The fix (DecompPipeline, uncommitted).** A '?' function in a port build now returns r3 and hands its f1 on as well, as both registers
reach the caller on the console:

- `translator/xenontranslate/translate.py`: `Signature.both` (set when `facts.port` and the result kind is '?'); such a function ends
  `return tc_ret2(r3, f1);`.
- `runtime/tc_rt.h` (`tc_ret2`, thread-local `tc_ret_f`), `port/runtime/xb_mem.c` (its definition).
- `x360_check.py` gen_thunk: the thunk also writes `*out_f1 = tc_ret_f`; `port/tools/gen_xbox.py` passes `both` in the meta.
- The 3290 functions were re-translated with `translate --again`. gen/ is not re-translated when translator code changes, so another
  port (Too Human) needs the same `--again` over its '?' functions to get this.
- Judge mode is unchanged by construction (the change is gated on `facts.port`); regress.py has not been run on it.

New diagnostic: XB_TRACE now prints f1/f2 on each call and the f1 a call returned, so a script value's evaluation and setter can be read.

## Logos, title and main menu (2026-12-05)

Without any poke the boot now plays through. A headless 30 s run shows the Bandai Namco and Vicious Engine logos (`pictures/logos_frame180.png`),
the autosave notice, a loading screen, and the title, "Press START Button", from about frame 660 (`pictures/title_frame660.png`). Left alone, the
title moves on to a second map at frame 1248 (probably the attract demo); its very large logo then was the vertex cache bug below.

With `--input START@720`, the game shows "Saving content", then a loading screen with a tip (`pictures/loading_tip_frame960.png`), then the
**main menu** from about frame 1080 (`pictures/main_menu_frame1200.png`). It keeps running to the 45 s limit with no missing function.

## The title's glyph block and the broken menu (solved): the vertex cache key missed streams 1 and 2

Both came from one kit bug. pmga2's UI quads are drawn with a vertex declaration that keeps the colour on stream 0 and the positions and
texture coordinates on streams 1 and 2. The kit's default vertex cache key (`vcache_key_fast`, runtime/xb_d3d_vconv.h) hashed stream 0's
bytes only for a declared draw, so every white quad of the same size found an earlier quad's converted rows:

- the title's key art was drawn from another quad's positions (cropped and zoomed);
- the copyright line's one glyph on the font's second page (the "©") was drawn as a full-screen quad of that page: the "glyph block";
- the main menu's panels and button legend were drawn at other quads' places and sizes, and its three entries all read "New Game".

The older key (`vcache_key`, XB_VTX_OLD=1) already refused to keep such a draw. The fast key now hashes every byte `decl_stream_at` reads
on those streams (buffer, offset, stride and the bytes over the draw's vertex range), so the draws stay cached and miss when their data
changes. Too Human draws through the shader's own fetches, which hash the same values in the same order as before.

How it was found: a frame capture (`--scene-dump-at`, then XB_FCAP_DRAWS for the vertices) showed the glyph block as one 6-vertex quad
of font page 31 with the full-screen quad's vertices. XB_TRACE showed the text code (821b55a8 → 8215d298 → 8212a1c8 → 820e42a8) emitting
the "©" correctly, XB_VTX_OLD=1 drew the title right, and XB_VTX_CHECK=1 then logged "kept" draws whose positions differed from a fresh
conversion (-640 kept, -256 fresh).

Proof: XB_VTX_CHECK=1 over a run from boot through the main menu (to frame 1505, START at 720): 260,723 draws (244,537 from the cache),
0 bytes differ. The pictures in this folder are from that build: `pictures/logos_frame180.png`, `pictures/title_frame660.png`, `pictures/loading_tip_frame960.png`,
`pictures/main_menu_frame1200.png` (New Game, Credits, Options).

Also in this round:

- **Scissor.** SetScissorRect (822fdea0) now hands the rectangle to the host, which clips draws while render state 200
  (D3DRS_SCISSORTESTENABLE) is on (`scissor_for_draw`, xb_gpu_draw.h; XB_SCISSOR=0 turns it off). pmga2 sets only whole-target
  rectangles so far (1280x768, 640x384, 320x192, 160x96, 512x512, 256x256), so the picture does not change; each new rectangle is logged.
- **Scene dumps leave the clipboard alone when headless** (port/base/scene_dump.c). A diagnostic run had put the dump's prompt on the
  clipboard of the desktop.

Still open then (see the next section for what was done):

- The menu frame skips 269 draws as "a made shader with no converted copy" (shaders the game builds at run time).
- Left alone, the title loads a second map at frame 1248 (probably the attract demo). Since the fix it shows the small corner logo,
  "Loading..." and then "Press START Button" over black: the demo's 3D draws are among the skipped made shaders.
- getTextureWeights follows the host's 2x texel grid; XMA audio is silent (no xma_decoder.dll).

## The 3D world and XMA audio (2026-12-05)

Runs here start from an empty save folder (`XB_SAVE_DIR`): with a save, the menu offers Continue and the path differs. The inputs
`START@720,A@1320,A@1620,A@1920,A@2220,A@2520` take New Game, "No" to the tutorial question, the intro cutscene and the tutorial level.

**Game-built shaders.** pmga2 builds most of its shaders at run time. The kit saves each one it meets (`XB_SHADER_CAPTURE`) and the build
converts the saved ones with the packs' (`XB_SHADER_EXTRA`). Three runs into gameplay gathered 92 into `decomp/shader_capture`; all
convert and compile (135 texts, 0 failed), and a run to the tutorial level skips no draw. Build with
`XB_SHADER_EXTRA=<project>\decomp\shader_capture`. A run that reaches new places can save more: the log says
"d3d draw skipped ... new pair", and the capture folder then has new files to copy in.

Drawing them brought out four kit gaps, each fixed in turn:

1. **Blend operation 4 stopped the run** (frame 1027, "a blend operation the host has no case for"). The kit knew only add. Render
   states 80 and 92 now map the console's add 0, subtract 1, min 2, max 3 and reverse subtract 4 (`host_blend_op`, xb_gpu_draw.h).
2. **Reversed depth drew no world.** pmga2 sets its viewports with the depth range 1..0, clears depth to 0 and tests "greater". Without the
   device's depth-control word the kit mirrored the comparison to "less" but kept the clear at 0, so every world draw failed. pmga2's
   setters (822fc300, 822fc370, 822fc340) keep the word at device +0x2934, as Too Human's do, and write the comparison unchanged.
   `games/pmga2/xb_game.h` now declares it (`XB_DEV_DEPTHCONTROL`, `XB_DEV_ZENABLE` +0x3014, the 64-bit dirty word's bits), so the kit takes
   its exact path: the vertex shader stores the console's depth and the comparison stays the game's. The world pass then drew the
   tutorial garden.
3. **The HUD went over black.** The frame's last pass clears the HUD's target for depth and stencil only (flags 0x300) and draws the HUD
   over the finished picture, which that target shares on-chip with the scene's target (both at tile 768). With a host texture of its
   own, the HUD was drawn over black and that replaced the frame. The kit's on-chip memory model (`XB_EDRAM`, xb_d3d_edram.h) handles
   this, and is now on by default for pmga2 (`XB_EDRAM_DEFAULT`; `XB_EDRAM=0` turns it off). With it the stuck "Saving..." also clears.
4. **The G-buffer's second target stayed black.** The world's pixel shaders write normals to their second colour export (oC1); the
   converter returned oC0 alone. Converted pixel shaders now return every colour export they write (SV_Target0..3; `XB_SHADER_MRT=0` at
   build time converts as before). The normals then filled, but the frame stayed light blue, for the next reason.
5. **No depth copy: every pixel read as the far plane.** The lighting is deferred. Each frame the game resolves the G-buffer's three
   colour targets and its depth surface (82787938, `Resolve` flags 4, both tiles) into textures. The position pass (pixel shader
   f28dacca) samples that depth (1 - z, the depth being reversed) for the ambient occlusion and the fog; the composite (f299c1e1) writes
   it back as depth; the shadow maps are depth resolves too. The kit skips depth resolves unless `XB_DEPTH_RESOLVE=1` (it whitened Too
   Human's intro), so the slot was unbound, read 0 (far) and the fog covered everything. pmga2 now has the copy on by default
   (`XB_DEPTH_RESOLVE_DEFAULT`, xb_gpu.c; `XB_DEPTH_RESOLVE=0` turns it off). Found with `XB_DIAG_EDRAM=3000`, which logs each resolve's flags.
6. **A white band down the right edge** of every gameplay frame came from the bloom. Its downsample's vertex shader (made, fd11d21c)
   fetches its position with selects 447 (r0.y z w = x y z). For a made shader the converter leaves the selects to the draw, which applies
   them on the fetch path (Too Human) but not on the declared path pmga2 uses, so every corner went to x = -1 and the quad drew nothing;
   the blurs smeared what the target held and the bloom added it. The declared path now applies a made shader's selects, read from the
   microcode the game bound (`decl_selects`, xb_d3d_vtx.h), and keys kept vertices by them. Found with `XB_FCAP_DRAWS` (pictures after
   chosen draws, then their vertices: (x, 0, y, 1) where the shader wanted (?, x, 0, y)).

With all six, a headless run from boot (`START@720,A@1320,A@1620,A@1920,A@2220,A@2520,A@2820,A@3120`, to frame 3600, no switches set)
shows the logos, title, menus, the intro cutscene in 3D and the tutorial garden lit, shadowed, fogged and with its bloom
(`pictures/tutorial_garden_frame3060.png`). It skips no draw, and `XB_VTX_CHECK=1` over the whole run found 0 bytes differing in 1,833,502 draws
(1,772,275 from the vertex cache), so the selects in the cache key hold.

**XMA audio.** `xma_decoder.dll` is now built here, in `port/xma_decoder/` (a separate work outside the MIT repository, as the kit's
README asks). It loads FFmpeg 8's DLLs at run time (`C:\tools`; a GPL v3 build, fine for local play, see its README for packages) and
decodes each XMA frame through FFmpeg's WMA Pro decoder, frame in, frame out, as the console's decoder does. Build it with
`py -3.12 port\xma_decoder\build.py` and pass it to the kit's build with `--xma-dll`.

Checked three ways:

- The kit's log: "sound: XMA from xma_decoder.dll, packet-fed voices too, mono and stereo"; to frame 3600, 33,770 XMA frames decoded,
  0 that could not be read, 100 voices (84 mono, 16 stereo, all 44.1 kHz).
- Against FFmpeg's own XMA2 decoder (`XMA_DECODER_DUMP` then `xma_test.exe`) on five dumped voices: four agree to the sample (largest
  difference 0.000) and the fifth in every frame but its last (frame 714 of 715, where the dump stops mid-voice). The two outputs are 576
  samples apart (13 ms at 44.1 kHz); which one matches the console's start was not checked.
- The game's mix recorded with `XB_WAV`: silent through the logos, then the title music, menus, cutscene and tutorial at about -15 to
  -24 dBFS (`audio_title_menu_10-30s.wav`, `audio_tutorial_44-64s.wav`). A few cutscene moments reach full scale (32767); whether the
  console's mix clips there too is not known. The recording follows the audio clock, not the game's frames: a slowed run records longer.

**Edges: the console's pixel centres.** Gameplay then still had a bright vertical line near the right edge and stale texels down the right
edge and along the bottom row. pmga2's full-screen passes are quads from -0.5 to w - 0.5 through the viewport, and its viewport setter
(822fe508) adds no half-pixel term: the console's pixel centres are at whole numbers. The kit already treats them so for draws with the
viewport off, but drew viewport draws with the host's centres at halves, so each pass missed its last host column and row and sampled half
a texel off; the bloom's 160x96 level turned that into the line. Converted vertex shaders now shift a viewport draw half a pixel right and
down (`xb_hp`, a fourth kit register: shader_convert.py, xb_gpu_bind.h), on for pmga2 (`XB_HALF_PIXEL_DEFAULT`; `XB_HALF_PIXEL=0` turns
it off, `=1` turns it on for another game). Found with `XB_FCAP_DRAWS` pictures: the edge texels were wrong from the composite on, the line
came in with the bloom's add (pixel shader f2a4a653). A run from boot to frame 3600 shows both gone; logos, title and menus are the same
pictures moved by one host pixel.

Still open:

- Bright highlights in the cutscene show the bloom's 160x96 texels as soft cells when stretched over the frame; that is probably the
  game's own look (linear filtering, as asked), not compared with a console.
- The half-pixel shift is likely right for Too Human too (it uses the same convention for viewport-off draws), but it stays off there until
  Too Human is re-run.
- The select change also reaches any other game's made shader drawn with a declaration (Too Human's deferred BeginVertices draws); Too
  Human was not re-run.
- getTextureWeights still follows the host's 2x texel grid. Frame time against the 60 fps target was not measured (all runs here were
  headless at Idle priority).

## Playing the first level (2026-12-05, not finished)

Played from New Game into the first level (the gardens) with scripted pads, headless. Two bugs fixed on the way, one tool added:

1. **The left stick pushed fully forward walked backwards.** `console_x360.c` negated the stick's y in 16 bits: fully up is -32768, and
   its negation stays -32768, fully down. Pac-Man walked toward the camera and stuck in the first corner. Now negated in an int and clamped
   to 32767. Any pad pushed all the way up did this, in every Xbox 360 game on the kit (Too Human too).
2. **The death iris showed the scene around its circle.** The iris is a circle in a square plus four quads round it, drawn black with a
   4x4 DXT5 white texture. That texture has packed mips (fetch word 5 bit 11), so its base sits inside the 32x32 mip-tail tile at 16
   texels across (Xenia's GetPackedMipOffset), not at the tile's corner. Read from the corner its alpha was 0 and the four quads drew
   nothing. `xb_d3d_tex.h` `packed_base_offset` now reads such a base (2D, shorter side 16 or less) from its place; `XB_PACKED_MIPS=0` is
   the old read. Found with `XB_FCAP_DRAWS` on the death frame (draws 590-597). Every 4x4 packed texture is read this way now: the log
   names DXT1 and DXT5 ones in slots 0 and 1. Too Human was not re-run.
3. **`XB_LIVE=FILE`, a run stepped from outside** (`xb_main.c`, with base `input_script_add`). There are no save states, so every scripted
   try replayed from boot (2-4 minutes). With `XB_LIVE`, `XB_SHOT_DIR` and `--fixed-clock 1` the run pauses at `XB_LIVE_AT`, saves
   `live_<frame>.bmp`, writes the frame to `FILE.at` and waits for a line `N|entries` (the `--input` syntax, frames counted from the pause).
   It then runs N frames and pauses again; `quit` ends it. A step of 100 frames takes 2-5 s.

Checked and left alone:

- Pac-Man stops against low risers: the bench along the first road, a lip in the road before the plaza, the rim of the dark pool. A jump
  always gets him over, and the fixed clock gives the same stops, so this is taken as the level's design. `XB_VMX_CHECK=1` over the same
  play: 0 of about 500 million vector helper calls differ between the SSE route and the scalar answer key.
- The fixed clock does not wait for the real clock, but loading still takes host time: the menu came at frame 3180 on the fixed clock
  against about 1320 on the real one, and the help card's frame changed between runs. Scripts by frame number do not carry between the two.
- Ghosts take hearts fast: three hits in about 8 seconds when Pac-Man stands among them. Chomp (X) only hits a ghost in front of him;
  Boo (Y) uses the five-ghost meter and turns ghosts blue, and then a chomp eats them (+100). Not compared with a console.
- On a death the score goes back to 0 and Pac-Man starts again on the pad beside the first garden. Not compared with a console.

Reached: the first road, the round plaza with the fountain, and the dark pool behind it (`pictures/level1_plaza_exit_frame8300.png`). The iris after
the fix: `pictures/death_iris_frame6600.png`. The way on from the pool's far end was not found: there are no pellets there, and the plaza's other
exit, the stairs to the archway on its left, is where the scripted runs died. The level's end was not reached.

## Compared with Xenia Canary (2026-12-05)

Xenia Canary 886f7ec (`tools_ext/xenia_canary_886f7ec`, portable, keyboard input) ran beside the port; colours were read from Xenia's own
F12 screenshots, since desktop captures come out HDR-brightened. Menus, HUD and loading tips matched. The 3D scenes did not: they were dark
grey with no sun and no shadows. Two causes, both fixed:

- **PsParamGen** (`tools/shader_convert.py` `param_gen_reg`, `xb_gpu_bind.h` k[14]). The sun pass `faf41f5e` reads the pixel's position
  from the register the GPU fills (`SQ_PROGRAM_CNTL` bit 18; the register is `SQ_CONTEXT_MISC` bits 8..15, from the container's info
  block). The converter left it at zero, so every pixel looked up the same world point. It now gets `floor(SV_Position.xy)` in the
  game's pixels, x negated on a back face, as Xenia does. `XB_PARAM_GEN=0` turns it off.
- **8-bit declaration elements** (`runtime/xb_d3d_vconv.h`, `vtx_convert_old` format 6). Every one was read as D3DCOLOR. pmga2's
  world normals are UBYTE4 (`0x1a2286`, whole bytes, and the shader subtracts 127 itself). Read normalised and reordered, each
  normal was wrong, so N·L stayed below zero and the sun lit nothing. Now bits 8 and 9 of the type give signed and
  unnormalised, and bits 10..21 give its swizzle. D3DCOLOR (`0x182886`, swizzle `60a`) decodes exactly as before.

Diagnostics added for this:

- `XB_FCAP_TEXDUMP=1` writes each captured draw's textures as `tex_<rec>_<id>.bin`.
- `XB_DECL_LOG=1` logs each made shader's patched fetch selects and the 8-bit element types.

`pictures/xenia_vs_port_plaza.png` shows the result, Xenia on the left. The first two fixes brought back the light and the sun's shadows. Four more
removed the remaining differences:

- **Texel offsets on 2D fetches** (`tools/shader_convert.py`). The shadow filters (`faf41f5e`, `fba464be`) take nine taps at whole-texel
  offsets around one point. The converter dropped the offsets, so all nine read one texel and Pac-Man was speckled by his own shadow.
  The offsets are in half texels, as in Xenia's `ucode.h`. `XB_TFETCH_OFFSET=0` turns them off.
- **Depth bias** (`runtime/xb_gpu_draw.h` `raster_biased`). The shadow casters set render states 204 (`SLOPESCALEDEPTHBIAS`, -1 or -2)
  and 208 (`DEPTHBIAS`, about -0.00005 or -0.006). The kit ignored both, and once the taps were spread the lit floor shadowed itself
  in rings. They now go to the host rasterizer: the bias in steps of the D24 buffer (2^-24), mirrored where the host keeps depth
  mirrored. `XB_DEPTH_BIAS=0` turns it off.
- **32-bit depth textures** (`runtime/xb_d3d.c` `host_tex_as`). A resolve destination in a depth format (22 `k_24_8`,
  23 `k_24_8_FLOAT`) is now 32-bit float RGBA instead of half float. `XB_DEPTH_TEX_HALF=1` keeps the old half-float format.
- **Vertex shader keys** (`tools/shader_decode.py` `made_key`/`vfetch_slots`, `runtime/xb_d3d_th.h` `made_shader_key`). A made
  vertex shader was keyed by its container alone, since Bind patches its microcode. The two glow-blur vertex shaders share a container
  but differ in code, so both took key `f41840a1`. The vertical blur then ran the horizontal one's HLSL, the glow came out transposed,
  and the cyan beams' glow landed as smears on the left of the floor. The key now covers the microcode as well, minus the vertex-fetch
  slots that the control flow names. Both sides walk the control flow the same way, and the walk agrees with the converter's fetch list
  on all 54 vertex shaders. `c_table` keys the blobs by their bytes, not their file names. The split gave two new keys, `fb4586de`
  (vertical blur) and `fa5f8083`, captured into `shader_capture`.

`XB_DECL_LOG=1` logs the patched fetch words and 8-bit element types. `XB_DECL_LOG=<shader key>` logs every draw of that shader:
its fetch words, declaration elements, stream bytes and a microcode hash.

Now the plaza matches Xenia: lit floor, sun shadows, Pac-Man's shadow at his feet, a smooth body and no smears. The main menu is
unchanged. Not compared yet: the garden, the cutscene and the other levels.

## Game speed (2026-12-06)

The user found every movement and animation too fast. The game makes its device with presentation interval 2 (`d3d CreateDevice ...
interval 2`). On the console each Swap then shows its frame for two vertical blanks, and the game's next frame waits for that, so the
game runs at 30 frames a second (Xenia's title bar shows about 30 FPS in play). The game steps its world one fixed step a frame. The kit
paced one blank a Swap, so the game ran at 60 frames a second, twice the speed.

The fix: `xb_present_interval` (`runtime/xb_d3d.c`) returns the device's interval, 1 to 4. `xb_tick_end` (`runtime/xb_main.c`) gives
each Swap that many ticks: a 1/60 s sound mix and a pacing wait (or a fixed-clock step) for each. The game makes 30 frames a second,
and sound and the clock stay at 60 ticks a second. `XB_PRESENT_INTERVAL=1` restores the old pacing.

Checked:

- A real-clock run to the plaza: `d3d frames: 30.0 a second`, 1,604 sound samples per game frame (two ticks), 0 underruns.
- A fixed-clock run to frame 1210: completed.

`--input` and `--stop-at` count game frames (the Swap count), as before, so a script now spans twice the real time.

Showing more than 30 different frames a second: the Game frame rate option, below ("Launcher, frame rate and depth of field").

## Attract demos compared with Xenia (2026-12-06)

Left idle on the title, the game plays five attract demos in a random order: the cyber tower, the plaza, the cave, the canyon (the
dinosaur chase) and the underwater ship. Each demo is a `.str` load after the shared `4AF70AE532BFC8EA.loc`; the canyon is
`EAF7C0C1AFC8E9DE.str`. Xenia's F12 shots were paired with the port's (`XB_SHOT_AT=1400:7800:15`, 1280x720) by picture likeness.

Errors found and fixed:

- 110 shaders the game made in the demos had no converted copy, so their draws were skipped: the canyon's cliff walls, water and
  rolling ball, the underwater reef, brain corals, grass and jellyfish, the ship's floor grate, the plaza's glowing orbs, and the cyber
  tower's purple pads and green buttons. A run with `XB_SHADER_CAPTURE` added them to `decomp\shader_capture` (94 to 204 shaders),
  and the build with `XB_SHADER_EXTRA` converts them. The re-recorded demos skip no draws, and the five demos match Xenia's
  shots apart from timing.

Diagnostic added: `XB_FCAP_AT` takes `m+N` entries, N frames from the scene marker's latest start (`XB_MARK=<pixel shader>`), so a
draw-by-draw capture lands in a chosen demo whatever the loading times (`runtime/xb_main.c`). The fixed clock does not repeat runs
for pmga2: two fixed-clock runs to the same frame were in different demos.

Still different (open): Pac-Man's rock ball in the canyon looks dim and hollow, where Xenia's is a bright solid ball of tiles. A
draw-by-draw capture from the dinosaur's shader as marker (`XB_MARK=fb36ff7a XB_FCAP_AT=m+500 XB_FCAP_DRAWS=138-150`) shows the
ball as the vertex shader `ffffac7c` with pixel shader `fb36ff7a`, three draws (about 24,500, 5,000 and 800 vertices) into the
G-buffer. After the first the ball's inside shows, the far wall with a dark opening and Pac-Man's eyes at the bottom; the second
covers it with a darker layer. All three have cull mode 2, depth greater with write, the same constants and textures, and no
alpha test. Ruled out: the depth bias (`XB_DEPTH_BIAS=0` changes nothing), the occlusion chain (flat), the normals (a proper
sphere), and a per-material cull word (pmga2's device keeps nothing at Too Human's +0x2948). Next: the two-bone skinning of
`ffffac7c` (a mirrored bone matrix would turn the ball inside out) against Xenia's, one draw at a time.

Comparison sheet: `port/pictures/xenia_vs_port_attract.png` (Xenia left).

## Launcher, frame rate and depth of field (2026-12-06)

The user asked for a launcher that sets the graphics before play: the resolution, depth of field off, and a frame rate cap of 30, 60,
120 or unlimited, with the game not sped up at the higher rates.

`Launcher.exe` beside `Start Game.bat` (source `port/src/launcher`, since 2026-12-24 in parts, built by `port/src/launcher/build_launcher.py`) is a
small window: Display (window or full screen), Resolution (fit to the screen or a standard size for a window; the monitor's modes or
the desktop's for full screen), Frame rate cap, Depth of field and Vertical sync. Play saves them to `data\settings.txt` (the base's
keys `window`, `fullscreen-mode`, `frame-rate`, `depth-of-field`, `vsync`, other lines kept) and starts the game the way
`Start Game.bat` does; Save only saves. The kit draws the game's targets at the output size, so the resolution is the render
resolution. `build_launcher.py --check DIR` runs its self-test (the settings file read, changed, written back) and draws the window
into a picture without showing it.

The two switches are kit options with menu entries (`runtime/console_x360.c`, Display menu), as the base's rule asks:

- Game frame rate (`--frame-rate 30|60|120|unlimited`, from the next start). The game steps its world by the word at `824d330c`
  (ticks of 1/600 s, 20 on the console), read each frame (xb_game.h). Measured: the engine's clock moved exactly 1/30 s a frame at 21
  to 33 frames a second, a fixed step. `runtime/xb_main.c` `frame_pace` now paces the chosen rate on a grid (`pace.h`), gives the
  sound every 1/60 s tick passed, and writes the time the frame took into that word: 10 at 60, 5 at 120, the measured time for
  unlimited, at most 20. "30" is the original pacing, unchanged. Play runs default to 60; checks keep the original.
- Depth of field (`--depth-of-field off`). The pass `f25997a1` blends the sharp picture to the blurred one by a focus factor; off, the
  kit draws a copy whose last instruction keeps the sharp picture (`runtime/xb_gpu_draw.h` make_host, `xb_gpu_bind.h`).

Checked:

- Speed at 120 against 30 (fixed clock, the same title, menu and plaza script with the times four times over): the title's and
  attract's timers land within a second of game time, and a 3 s walk in the plaza covers the same ground (shots at matching game
  seconds side by side).
- Depth of field off: the plaza's far trees and wall are sharp where they are blurred with it on, the rest of the picture the same.
- The attract demos were not right at other rates: they replay recorded input one sample a frame (a script's InputRecorder,
  `RecordedInput_N` in the `.gam`), so at 120 a 30.5 s demo ended after 8 s with Pac-Man short of his path. Fix: each demo cycle opens
  `4AF70AE532BFC8EA.loc` first (play never opened it in the runs to the plaza) and a button ends a demo, so from that file's opening
  until a pad is touched the kit uses the original rate and step (`XB_ATTRACT_FILE`, `xb_attract_begin`, `xb_pads_touched`). The log
  says "frame rate: attract demos..." and "a pad touched...". Checked at 120 on the fixed clock: the first demo ran 856 frames from its
  stream to the next cycle, as at 30 (855), and START in the second demo turned 120 back on and went on to the menus.

Not checked: unlimited and 60 on the real clock in a window (no window runs on this laptop); sound at those rates.

Two faults after the launcher, fixed the same day:
- Window mode from the launcher stopped at once (`CreateSwapChainForHwnd failed`, window 180x-15): the launcher and `Start Game.bat`
  start the program minimised (for the log's console) and Windows applies that to the game window too. The base
  (`port/base/host_window.cpp`) now restores a window that opens minimised before sizing it.
- No level geometry in play (only sky and HUD): builds that day were made without `XB_SHADER_EXTRA`, so the made shaders in
  `decomp/shader_capture` were left out (80 shader rows instead of 284) and the level's draws were skipped ("no converted copy").
  `gen_xbox.py` now always takes the workspace's `shader_capture`. The fixed build also took `data/shader_capture` (the shaders
  the user's own runs captured): 297 rows, no skipped draws in the hub at 60 fps. Shaders a run captures in `data/shader_capture`
  join a build only through `XB_SHADER_EXTRA` (or by copying them into `decomp/shader_capture`).
  The 52 shaders in `data/shader_capture` that `decomp/shader_capture` lacked were copied into it the same day (256 there now), so a plain
  build has them.

## 2026-12-06: shader pre-compile, Hor+/Vert+, field of view

- Every shader the game has: `tools/shader_decode.py` now reads pmga2's LZF packs (magic `2fa9c056 cd332e57`, 32 KB chunks) and
  `shader_convert.py --packs` takes every shader container in them into `decomp/shaders` (1509 from the packs, 1514 convert; 6
  containers don't). A build turns them all into the shader table, so nothing is missing later in the game.
- Pre-compile (launcher: "Pre-compile all shaders before play", on by default; `--compile-shaders 1`): the launcher first runs
  `xbox_run.exe --compile-shaders 1 --headless`, which makes the D3D11 object for every shader and prints `shaders: N of M`. The launcher shows
  that as a progress bar with "Compiling shaders: N of M", then starts the game. Off, the game makes them on worker threads as before.
  Checked: 1507 made in 1.2 s (the driver's own cache was warm; a cold cache was not measured).
- Any shape: a frame wider than 16:9 is Hor+ (more picture at the sides), a narrower one Vert+ (more at the top and bottom). By default
  the game itself draws the wider view (see "The view in the game" below); the shaders' way described here is the fallback
  (`XB_VIEW_IN_GAME=0`, and any game without `XB_FOV_FN`), in which the game still renders its 16:9 scene. The kit sizes its frame-size targets to the window's shape (`s_sx`, `s_sy`), and the converted vertex
  shaders scale the camera (`veLocalToProjection`) for perspective positions (w not 1). 2D (`veOrthoLocalToProjection`) is squeezed to the
  middle at its own proportions, except corners at the frame's edge. Flat positions through a camera shader (screen passes, the frame's
  tiles) keep their place. Screen-space UVs (`veScreenProjection`) follow (`xb_sp`).
- Field of view (launcher: 80% to 150%, default 100%; `--field-of-view N`): divides the camera's scales, so 130 shows 1.3 times as
  wide and as tall a view. It's a percentage of the view's width, not degrees.
- Checked headless at 3840x1080 (32:9), 1440x1080 (4:3), and 1920x1080 at 130%: no skipped draws, the plaza wider (or taller), HUD and
  loading screens at their 16:9 proportions.

Known limits of the shader-side view:
- The game culls against its own 16:9 view, so objects at the new edges can be missing or appear late.
- The sun's shadow cascades are fitted to the 16:9 view: beyond its edges the floor's shading differs (a lighter or darker band; at 130% a
  box). Scaling the pixel shaders' screen matrices (`veViewportToCamera`, `veScreenProjection`) to match was tried: the box stayed and the
  cascades' bands showed, so it was taken out.
- The shape is fixed when the game starts (resizing or switching to full screen later gives bars). Checks and goldens stay at 16:9.

The view in the game (the default since 2026-12-06, later the same day; `XB_VIEW_IN_GAME=0` goes back to the shaders' way above): after the game's
angle function `820dfff0` the kit widens a world camera's angles (flag bit 0x40) by the frame's shape and the field of view, and gives the game's
own back where `820db7d0` reads them out of a projection (`8215b808` rebuilds its projection from them every frame; without that the view widened
every frame). The game's culling and sun shadow cascades follow the wider view, so the shaded band or box beyond the old edges is gone.
- The HUD: the hearts and ghosts are their own scene (`82864d80`), drawn by `82247b20` through the main scene camera that `8224b148` builds
  (75 degrees, flags 0x44, so it is widened too). The scene's root matrix is a uniform scale of 2 over a distance that `821f35a8` works out each
  frame from that camera's side plane (planes + 0x20, the sine of the half angle; the distance goes with 1 over its tangent), so the wider camera
  made the HUD bigger (twice at 32:9: too tall and off the top). The kit scales that distance back to what the game's own angle gives, and nearer
  by the field of view (`XB_HUD_FIT_FN`, `xb_gpu_view_unwiden`): the HUD keeps its 16:9 size and place in the middle 16:9 at any shape and any
  field of view (before, 130% shrank it to 1/1.3 in both ways).
- How it was found: `XB_FCAP` showed the HUD matrix's x scale unchanged and its y scale and position doubled at 32:9; widening only `8215b808`'s
  cameras put the HUD's numbers back (so it follows `8224b148`'s camera); `XB_FINDW` (new: a word searched in guest memory at a frame) found the
  matrix, a write watch (`XB_DATABP`) its maker (`82195330` under `821e1638`), `XB_PEEK` the root scale (0.0024 at 16:9, 0.0048 at 32:9), and
  watches back from there `821f3660` and `821f35a8`. `XB_TRACE_DUMP_FROM=frame` (new) dumps every traced call from a frame on.
- Checked headless to frame 10800 (loading screens and the plaza) at 32:9, 21:9, 4:3, 16:9, 16:9 at 130%, 32:9 at 80%, and 32:9 with
  `XB_VIEW_IN_GAME=0`: no skipped draws, every run to the end, the HUD at its 16:9 size in each. 16:9 at 100% writes nothing (the hooks see a
  factor of 1); against the shaders' way its shots differ only where trees sway and characters wander, which also differ between two runs of
  the same build and settings.
- Still: the shape is fixed when the game starts. Not tried in a real window.

Streaks and specks at wide shapes (fixed 2026-12-06, from the user's 32:9 shot: streaks on the characters, banding on the poles, brushed
shadow edges, "fuzzier" than before the ultrawide work):
- The cause: pmga2 lights each character's shadow (ps `fba464be`, vs `f2af938a`) as a 2D rectangle around the character, with texture
  coordinates for the depth and normals under it. The kit squeezes 2D drawn into the frame to the middle 16:9 (`xb_view.zw`, for the HUD
  and menus); squeezed to half its width at 32:9 while its coordinates stayed, each pixel read the depth of another pixel, and the
  character shadowed itself in streaks and specks. Mild at 21:9, none at 16:9.
- The fix (`xb_gpu_bind.h` `reads_frame`): a 2D draw whose pixel shader reads a frame-sized target (its HLSL's `texN` slots) is a pass over
  the frame's own pixels and is not squeezed. `XB_VIEW_SCREEN_2D=0` squeezes them as before.
- How it was found: 16:9 at 3840x2160 (3x both ways) and 1920x1080 at 150% were clean, so neither the size nor the wider view; `XB_DIAG_REGION`
  around Pac-Man put the streaks at draw 1072 (`fba464be`, the character shadow), and its vertex shader's ortho epilogue showed the squeeze.
  Not the cause, tried on the way: the PsParamGen pixel position at the host pixel's centre (taken back out), and widening only the main
  camera (`XB_VIEW_ONLY`, taken back out).
- Also changed: the slope depth bias (render state 204) is scaled by the host's pixels per game pixel, the larger of the two axes, or a
  map's one scale (`xb_gpu_draw.h` `raster_biased`; it was per host pixel, so too small between the shadow filter's taps).
- Also changed: a target that isn't the frame's shape keeps one scale on both axes at a wide shape (`xb_gpu.c` `frame_shaped`: a width the
  game's frame divides by 1, 2, 4, 8 or 16 follows each axis, any other, like the 256x256 and 512x512 shadow maps, takes `s_scale`),
  and so do its viewport, scissor, clear rectangles and depth bias. It didn't change the streaks; it keeps the shadow maps' texels square.
  `XB_WIDE_MAPS=0` goes back.
- The softness (fixed the same day): the middle of a 32:9 frame was about 5% softer than 16:9 (edge measure), smeared across. The game's own
  pixels are twice as wide a view as tall at 32:9, and its last pass, FXAA (ps `fbb51b89`, vs `f3e9717d`), places its taps by
  `$veTexelSize` (1/1280, 1/720), so it reached twice as far across; per-pass edge measures around the plaza's arch (`XB_DIAG_REGION`)
  matched 16:9 until that pass. `tools/shader_convert.py` now scales `$veTexelSize.x` by s_sy / s_sx (`xb_hp.z / xb_hp.w`) in every
  shader that reads it (48 in pmga2, all reading only .x and .y): its steps are as many host pixels across as down, exactly as before at
  16:9. After it 32:9 measures 8.48 against 16:9's 8.48 (8.06 before).

## 2026-12-06: 32:9, slow menus, drawing at the set resolution, FXAA option

The user: wider than 21:9 not offered and play stopping at 21:9 at 7680x2160; menus and HUD animations "very slow"; "natively rendering the
game at the resolution the user sets"; an option to turn FXAA off.

- 32:9: the base's Display > Aspect menu offered Fit, 4:3, 16:9 and 21:9 only (`port/base/host_menu.cpp`, `present_aspect.c`), and the
  user's `data\settings.txt` held `aspect=21:9`, so a 7680x2160 screen showed a 5040x2160 picture. 32:9 is now in the menu, and the
  launcher has an Aspect ratio choice (Fit the resolution, the default, 4:3, 16:9, 21:9, 32:9; key `aspect`). The user's file still
  says 21:9 until they pick another.
- Slow menus: the user's logs (`data/logs/port*.log`) show the menus at "unlimited" making 400 to 1,000 frames a second, and in full
  screen the display taking 1.4 to 8.5 of them a second, up to 0.8 s apart (in a window it took 174 to 240). Above 600 a second each frame
  also stepped a whole 1/600 s tick, so the game ran fast. `runtime/xb_main.c` frame_pace, unlimited: at most the display's refresh with
  vertical sync on (read once a second), at most 600 with it off; the time measured as before. Checked headless on the real clock: 495 to
  598 frames a second with vsync off, 59 with it on (this laptop's display is 59 Hz). At fixed 60 and 120 the HUD's changes in the plaza
  fall on the same game times (0.1 s shots), so the game's own timing was right. Not checked on a real display.
- Drawing at the set resolution: the kit fixed its targets' size at the first picture, so a window resized or maximised later (the user's
  2560x1440 window maximised to 7680x2016), another full-screen mode or another Aspect kept drawing the old size, stretched.
  `runtime/xb_gpu.c` frame_scale now runs again at the end of a shown frame when the frame's size has changed; each host texture keeps the
  scale it was made at (`epoch`) and one of an earlier scale is made again in place at the new size (`xb_gpu_tex`, `depth_tex`), so every
  holder of it follows. Checked headless to frame 10800, no skipped draws, the HUD right: 3840x2160, 7680x2160 (Hor+, 6x across, 3x
  down) and 7680x4320, each drawn at that size; and 2560x1440 resized to 7680x2160 at frame 6600 (`XB_RESIZE_AT`), drawn at 7680x2160 from
  6601 and matching the run that started there (`port/pictures/resize_live_7680x2160.png`, resized above, started there below).
- FXAA: pass `fbb51b89` (xb_game.h `XB_FXAA_PS`). The option `fxaa` (Display menu, launcher, `--fxaa off`) draws it with its last
  instruction the pixel's own colour (`xb_gpu_draw.h` make_sharp, shared with depth of field now). Edge measure at 1920x1080: 8.48 with it,
  11.92 without; edges are stepped and the characters' dithered shadow shows its dots (`port/pictures/fxaa_on_off.png`, on left).

## 2026-12-07: the HUD at wide shapes, shadow filters, shadow quality and softness

The user (32:9 shots): HUD boxes that slide in and out stay visible beside the 16:9 middle and animate slowly; the pause dim and the cutscene
bars cover only the middle 16:9, and the dim fades slowly; shadows look stepped; options for better and softer shadows than the game's.

- The HUD: pmga2 draws its HUD, menus, pause dim and cutscene bars as one scene after FXAA, all with vertex shader `f40239b2`, laid out on a
  16:9 canvas the kit keeps at its 16:9 size in the middle (2026-12-06, `XB_HUD_FIT_FN`). What the game parks off the 16:9 screen sits just
  past the canvas, and the wider view showed it: the pellet box's hidden place is 0.55 to 0.75 of the half-width at 32:9 (the canvas ends at
  0.5), the RB Pac-Man icon's -0.89. The box's shown place matches 16:9's exactly, so its slide was right; it never left view, and the visible
  part of its slide is its slow end. `xb_gpu_bind.h` `hud_fit` (xb_game.h `XB_HUD_VS`, `XB_HUD_POS_ATTR`, `XB_HUD_FIXED`, `XB_HUD_MAT`) works
  out each such draw's extent from its vertices and the camera constants on the CPU: a plain piece (no texture 0 or one of 8x8 or less, the
  game's 4x4 white) on the canvas that reaches its edge is stretched there to the frame's edge (`xb_hud` in the kit constants, a map
  x' = a x + b w and the same for y, `tools/shader_convert.py`); any other piece past the canvas is clipped to it (the scissor). So the dim,
  bars and the death iris cover the frame, and what slides off 16:9 leaves the view at the canvas's edge, as at 16:9. `XB_HUD_FIT=0` is
  the old way, `XB_HUD_LOG=frame` logs each piece of a frame.
- Checked at 32:9 (2560x720, the hub script to frame 11400): the box slides in to its 16:9 place and out, cut at the canvas's edge, and is gone
  when parked; the RB icon is gone; under the main menu the world at the sides is dimmed as in the middle (the menu's dim, a plain piece, was
  stretched). The in-level pause and the medal cutscene were not reached by the scripts, so they were not seen; they are the same kind of
  plain piece.
- The slow animations: the frame log of the user's run (`data/logs/port.log`) shows play at 27 to 34 frames a second at 7680x2160, and below 30
  the game steps at most its original 1/30 s a frame (as the console), so it runs up to 10% slow there. The rest was the parked travel above.
- The shadows: the sun pass (`faf41f5e`) and the character pass (`fba464be`) filter their maps by hand: point taps at texel offsets and
  bilinear weights from getTextureWeights. The host maps are larger than the game's (the drawing scale), so the taps spanned a fraction of a
  game texel and the edges came out stepped. For those passes' map slots (xb_game.h `XB_SHADOW_PS`) the converted shader now snaps each tap
  to the centre of a texel of a "grid" and takes the weights on the same grid (`xb_tsc[8]` in the kit constants, set in `kit_regs` from
  the map's size against the game's). At the original settings the grid is the game's texel, so the filter is the console's: a smooth edge
  as wide as there. `XB_TEX_SCALE=0` turns it off.
- Shadow quality (Display menu and launcher, `shadow-quality` = original, high, very-high): the shadow maps are drawn at least 2x or 4x the
  game's texels (capped at 8x the game's size); a map larger than the frame's depth surface gets a larger depth texture beside it, cleared
  with it. The grid is the game's texel divided by the quality, so edges get sharper and follow shapes more closely.
- Shadow softness (`shadow-softness` = original, softer 1.5x, soft 2x, very soft 3x): the grid is multiplied, so the same taps cover a wider
  edge. The depth bias of shadow-map draws scales with the grid (slope bias by the grid, constant bias by at least 1), so wide filters do not
  shade lit floors (seen as grey acne before the bias change). Both options apply live and default to original.
- Checked at 3840x2160 and 1280x720 at the hub's stand (`port/pictures/shadow_options.png`): original is now smooth instead of stepped, very high is
  sharper, very soft is wide with no acne. At 1280x720 very high used the larger depth texture (log: "depth surface 1280x720 bound with a
  2048x2048 target").

## 2026-12-07: frame rate, HUD at the edges, HUD off, HDR

The user: the game "performs poorly despite strength of the hardware"; an option to put the HUD at the periphery of an ultrawide frame; an option
to turn the HUD off; HDR with peak and paper-white sliders whose values can also be typed in.

Frame rate:
- Measured first (`XB_PROF=1000`, the hub at 7680x2160, real clock, headless; a scratch reader of the `.prof` against `xbox_run.map`): 35 frames
  a second with about 1,100 draws; the RTX 5090 was not the limit (1280x720 was only 1.4x faster). The render thread was busy the whole time, the
  game thread waited on it a third of the time. A fifth of both threads' busy time was `tc_call` and `tc_call_inner` themselves, and helpers such
  as `_byteswap_ulong`, `xv_ld` and `xv_vperm` showed as functions of their own: the game's 16,155 translated files and most of the kit were built
  `/O1`, which in MSVC leaves out `/Oi` (intrinsics) and most inlining.
- The game's C and the whole kit now build `/O2` (still `/fp:strict`): `games/pmga2/game.json` `game_o2`, `tools/xb_build_flags.py`
  (`XB_GAME_O2`, `XB_KIT_O2` to go back), and gen_xbox.py recompiles a whole group when its flags change (`obj/cl.rsp.flags`,
  `obj/cl_o2.rsp.flags`). A full rebuild takes about 4 minutes on the tower.
- `tc_call`'s lookup is a flat index over the code range (one load, 3 MB) instead of a 14-step binary search (`XB_FN_FLAT=0` for the search),
  and a call goes straight to it when no diagnostic is set (XB_TRACE, XB_ARGLOG, XB_FAULT, XB_PADLOG, XB_TRACE_DUMP).
- Result at 7680x2160 (the user's settings: 32:9, shadows very high and very soft, depth of field and FXAA off, 120 cap): 66 to 70 frames a
  second where the hub's view is heaviest and 86 to 89 elsewhere, from 35 to 38 before; with the 60 cap it holds 60. What is left is the render
  thread: the kit's per-draw work (`entry_draw`, `data_hash` of vertex and texture data) and the Direct3D 11 calls for 1,100 draws.
- Not proven identical by a replay: the fixed clock does not repeat a pmga2 run. The same scripts reached the same screens with no stop.

HUD layout (Display > HUD layout, `hud-layout=centred|edges`, live; `xb_gpu_bind.h` hud_fit): with "At the screen's edges" a piece whose middle
is in the outer third of the 16:9 canvas moves out by the frame's extra width (the shader's `xb_hud` map with scale 1), so at 32:9 the hearts and
ghosts sit at the frame's top-left and the boxes slide in from its right edge; parked pieces move further out of view. Pieces drawn after a plain
piece covering the canvas in the same frame (the pause and menu dims) are not moved. Checked at 2560x720 (frames 10500 and 11100).

HUD off (Display > Show the HUD, `hud=on|off`, live): the UI is a node tree drawn by `821e1638` (r3 the node); a scene's root node points at its
scene object (+4), whose name is inline at +8. `XB_HUD_LOG=frame` with `XB_HUD_LOG_NODE=821e1638` logs each piece's guest stack with r3 and the
root's objects: the hub's HUD is `DG_HUD009`, the pause overlay `DG_Proxy_Pause259`, the main menu `DG_MM_MainMenu627`. With the HUD off, pieces
under a `DG_HUD*` scene are not drawn (xb_game.h `XB_HUD_NODE_FN`, `XB_HUD_SCENE`). Checked at 32:9 and 16:9: no hearts or ghosts in play,
the main menu whole.

HDR (Display > HDR output, `hdr=on|off`, live; `hdr-peak-nits` 100 to 10000, default 1000; `hdr-paper-white` 80 to 500, default 200): in the
shared base (`port/base/present_hdr.c`), so every port has it. With Windows' HDR on for the window's display the swap chain becomes FP16 scRGB and
the frame is drawn into it through an inverse tone map: code values decoded with a 2.2 power, everything below linear 0.6 shown at paper white
as it is, highlights above expanded on a curve that keeps the slope there and ends at the peak (on luminance, the hue kept). With Windows' HDR
off it stays SDR and says so in the log. The numbers are read again when the settings file changes. The launcher has the checkbox, two sliders
and two boxes (typed values clamp to the range; its self-test writes 20000 as 10000). Checked headless only: the pass drawn off screen
(`gfx: HDR check`) gave a brightest pixel of 999 nits at a 1000 peak. The real swap chain and a display were not seen (no window on this machine).

## 2026-12-07: native HDR

The user: "Update the HDR implementation to be a native implementation instead of simply an inverse tone map from SDR. Ensure that the menus
and UI elements retain appropriate levels of brightness."

What the game draws (one hub frame captured draw by draw, `--scene-dump-at 10400`): no HDR buffer and no tone map. The G-buffer goes into
three 8_8_8_8 targets and depth, the position pass into 16_16_16_16_FLOAT, and from there every pass writes an 8_8_8_8 target:

- the composite `f299c1e1`, 2 x albedo x (environment x occlusion) plus the second surface, display code values with a 2x overbright;
- the sun `faf41f5e`, added onto it;
- the shadow and fog blends, then the sky;
- depth of field `f25997a1`;
- the bloom, whose mask is the composite's alpha (the colour's sum / 6), so what is over 1 blooms;
- luma `f14a46ac` and FXAA `fbb51b89`;
- then the HUD and menus (vs `f40239b2`) over the result.

The console cuts every pass at 1. The kit already holds every target as FP16 and cuts in the converted shader's last line (`xb_rt`, by the
target's format), so the game's light over 1 is there to keep.

Native HDR (`games/pmga2/xb_game.h` `XB_HDR_NATIVE`):

- With HDR output on, the converted shaders' cut has a fourth mode (`tools/shader_convert.py` `xb_rt`, `runtime/xb_gpu.c`
  `target_clamp_mode`): colour kept from 0 to 32, alpha still 0 to 1. It applies to every draw into a fixed-point target except two kinds,
  which stay cut at 1 as before:
  - the G-buffer's (more than one target): its normals and albedo stay as the lighting reads them;
  - the HUD's and menus' (`XB_HUD_VS`).
- The base's frame is FP16 then (`port/base/present_hdr.c` `gfx_hdr_native`, `gfx_hdr_frame_format`). The kit's present takes the gamma
  ramp past 1 (`rampx`: the ramp's white times the value).
- The base's pass reads the frame as the game's code values: decoded with a 2.2 power, 1.0 is paper white. Up to the knee it is shown as it
  is: the knee is paper white, or 3/4 of the peak when the peak is under 4/3 of paper white. So menus, HUD, text and every part of the
  picture SDR showed keep their SDR brightness at paper white. Above the knee the largest channel rolls off toward the peak,
  `k + (r - k)(1 - e^(-(x - k)/(r - k)))`: slope 1 at the knee, the hue kept, the peak never passed.
- Every other port and game (no `gfx_hdr_native` call: Too Human, Mega Man 10, the other consoles' kits) keeps the earlier expansion of its SDR frames.
- With HDR off, or Windows' HDR off, nothing changes: the shaders' modes 0 to 3 and the 8-bit frame are as before.

Checked headless (`--hdr on` takes the path without a display; `PORT_HDR_CHECK_AT` and `PORT_HDR_CHECK_DUMP` log and write the pass's
output in nits):

- **Which passes are cut.** A hub frame with HDR on, captured draw by draw (`XB_FCAP_TEXDUMP=1`):
  - the G-buffer draws are in mode 1 and the HUD in mode 1;
  - the composite, sun, shadow and fog blends, sky, depth of field, bloom, luma and FXAA are in mode 4.
- **How bright the game's own light gets.** In that plaza frame the scene after the sun and sky reaches 1.58 x white on 0.56% of its pixels.
  - Bloom pulls it down to 1.39: the game's vertical blur `f98719c6` has its own `saturate`, left as the game wrote it.
  - pmga2's light rarely goes much past white, so its native HDR is mostly sunlit highlights.
- **Checkpoints** (one scripted run at 1280x720, peak 1000, paper white 200, compared with the old expansion worked out from the same
  frame's SDR picture; `port/pictures/hdr_native_compare.png`):

  | Screen | Over paper white, native | Brightest, native | Old expansion |
  |---|---|---|---|
  | Title, blank 1300 | 0% | 200 nits | 4.9% over, its white text and logo at 1000 nits |
  | Hub, blanks 3000 to 8500 | 2.1% | 436 to 610 nits (the sunlit floor) | 6.7% over, that floor at 600 to 1000 nits |
  | Plaza, blank 10300 | 0.4% | 237 nits | 14.5% over |
  | Main menu over the dim, blank 10700 | 0% | 200 nits | menu text at about 950 nits |

- **A low peak.** With peak 300 and paper white 200 the hub's brightest pixel is 281 nits and its mean is unchanged (77.6 nits): the
  roll-off holds under the peak and leaves the SDR part alone.
- **SDR unchanged.** An SDR run through the same route (no `--hdr`) reached the same screens; its pictures match the HDR run's SDR panel.
  By construction the shaders' modes 0 to 3, the 8-bit frame and the ramp shader are untouched when HDR is off.
- **Frame rate.** At 7680x2160 with the user's settings (32:9, shadows very high and very soft, 120 cap), on the same build minutes apart:
  - HDR on: 60 to 61 frames a second in the hub's heaviest view, 67 to 76 elsewhere;
  - HDR off: 59 to 62 and 70 to 77.

  So the FP16 frame and the unclamped passes cost nothing measurable. Both runs are below the 66 to 89 measured at 3 AM: a video encode
  (`x265`) was running on the machine at normal priority while these runs ran at Idle.

Not seen: the real swap chain on a display with Windows' HDR (no window on this machine).

## 2026-12-07: high-brightness buffer and brighter native highlights

The user: "Add a high-brightness buffer to the game as well as whichever other measures are necessary to ensure that native peak highlights
can reach significantly higher nit levels than the 237 peak nit level you measured."

What held the highlights down (the hub frame captured draw by draw, its shaders read):

- The scene's targets were already FP16 on the host and, since native HDR, kept their light past 1. What capped the picture was the game's own
  light and three of its passes:
  - its emissive layer (the G-buffer's third target, the glowing things: light columns, door arches, screens) is 8-bit, so at most 1, and the
    composite `f299c1e1` adds it once onto the lit albedo;
  - the sun `faf41f5e` is dim (light colour 0.35); its specular, `10 x gloss x (N.H)^power x 0.35`, reaches 3.5 only on the few glossy pixels;
  - the bloom's vertical blur `f98719c6` weights its taps to twice their mean and saturates, so the glow (laid over the scene by its mask in
    `f2a4a653`) was cut at 1 and pulled anything brighter down toward 1.
- The base's roll-off started at paper white, so everything over 200 nits was compressed from the first nit.
- The HUD and menus draw into the same target as the scene, over its light. Brighter highlights would have shown through every translucent
  piece (a menu's dim, a fade, a panel) brighter than the menu's white.

What was added:

- **The high-brightness buffer** (`runtime/xb_gpu_hb.h`, kit, for any game with `XB_HDR_NATIVE` and a `XB_HUD_VS`). At the frame's first
  UI draw the scene's target is split: the light over paper white moves into an FP16 buffer the target's size, and the target keeps
  min(colour, 1), the picture the console's 8-bit target held, so the HUD and menus draw over exactly what they drew over on the console.
  Every later draw into that target is drawn into the buffer as well, just before it, with its own blend applied twice and nothing added
  (depth and stencil tested as the draw's, neither written): light behind an opaque piece is gone, behind a dim it falls as the dim's square,
  through clear parts it stays. Resolves of the target carry the buffer to the texture they write; the kit's present adds it back when that
  texture is the frame shown. A frame with no UI draw is not split. Cost: two full-screen passes a frame and two extra draws for each UI draw.
- **The game's own light past 1** (`games/pmga2/xb_game.h` `XB_HDR_EDITS`, drawn instead of the built shader while native HDR is on,
  compiled at its first such draw):
  - the bloom blur without its saturate: the glow the game asks for, twice the bright picture, is no longer cut at 1;
  - the emissive layer added twice in the composite: the glowing things at twice the code value, about 4.6 times the light. The bloom's mask
    (the composite's alpha) is left as the game made it, so glows don't spread further.
- **The roll-off's knee** (`port/base/present_hdr.c`, native pass): at half the peak, at least paper white (3/4 of the peak when the peak is
  under 4/3 of paper white, as before). Up to 500 nits at a 1000-nit peak is now shown as it is; above it rolls off to the peak.

Checked headless (same route and settings as the native HDR checks: 1280x720, peak 1000, paper white 200; `port/pictures/hdr_highlights_compare.png`):

- **Highlights** (heat maps before and after in `port/pictures/hdr_highlights_compare.png`; nits, the share over paper white and the 99.9th
  percentile of the frame's luminance):

  | Screen | Before (native HDR as first made) | Now |
  |---|---|---|
  | Title, blank 1300 | 0% over, brightest 200 | 0% over, brightest 200 |
  | Hub, blanks 3000 to 8500 | 2.1% over, 99.9th 204, brightest 436 to 610 | 3.1% over, 99.9th 700, brightest 870 to 927 |
  | Plaza, blank 10300 | 0.4% over, 99.9th 229, brightest 237 | 2.7% over, 99.9th 794, brightest 795 |
  | Main menu, blank 10700 | 0% over, brightest 200 | 0% over, brightest 200 |

  The brightest things now are the glowing ones: the light columns over the hub's doors and the plaza's, the display case's screen, the door
  arches' light strips. The paving, grass, characters, HUD and menus are where they were: the frame's mean went from 77.7 to 82.5 nits in the
  hub and from 72.5 to 85.2 in the plaza, where a light column fills the right of the view.
- **UI over the light.** The HUD (hearts, ghosts) stays at or under paper white over a scene that reaches 927 nits; the main menu (a full
  screen of its own, with 3D ghosts) at 200. The return from that menu to the hub fades a black layer off the lit scene (blanks 7814 to
  7834): the highlights fade with the rest of the picture, a little behind it (at the darkest frame 38% of their settled light against 46%
  for the rest), and reach their settled level together with it, with no flash.
- **SDR unchanged.** With HDR off the split, the buffer, the shader edits and the present's addition never run (the edits are not even
  compiled). Two SDR runs of the new build through the route land on the same frames as the old build's HDR run of the same route (no
  camera offset, mean difference 0.5 of 255 at the plaza); they differ from each other only by the plaza's moving characters (about 1.3% of
  pixels). The old build's SDR shot of the plaza is the odd one out: 2 pixels of camera off every other run, old or new, a run that drifted.
- **Frame rate.** At 7680x2160 with the user's settings (32:9, shadows very high and very soft, 120 cap), the same build minutes apart:
  HDR on (the buffer 7680x2304) 58 to 61 frames a second in the hub's heaviest view and 65 to 71 elsewhere; HDR off 59 to 60 and 64 to
  75. No difference above the runs' own spread in the heavy view; in the lighter ones at most a frame or two, inside it (the `x265` encode
  was still running, at below-normal priority, against these runs at Idle).

- **The other games.** Too Human and Mega Man 10 have no `XB_HDR_NATIVE`: the kit's `xb_gpu.c` compiles for them with the buffer's
  empty stand-ins and nothing of it runs.

Not seen: the real swap chain on a display with Windows' HDR (no window on this machine). The emissive gain (1 more of the layer, in the
composite's edit) is a choice, not the game's: raise or lower it there.

## 2026-12-07: stereoscopic 3D (side by side, over and under, Leia SR displays)

The user: "Add stereoscopic 3D support to the game by using a second camera view and fix shaders that are broken in 3D mode. Include
side-by-side, over/under, and support for Leia Simulated Reality displays (i.e. Samsung Odyssey 3D or Acer SpatialLabs). Include a depth
and convergence slider in the options menu."

What was added:

- **The options** (the base, `port/base/present_stereo.c`, so every port gets them; greyed where the console kit draws only one eye):
  Display > 3D output (Off, Side by side, Over and under, Leia SR display), 3D depth and 3D convergence (0 to 100 in steps of 10 in the
  menu); the launcher has a 3D group with the output choice and a slider and a box for each number (any whole number from 0 to 100).
  Settings `stereo`, `stereo-depth`, `stereo-convergence`; the same on the command line. Depth is the eyes' separation: at 100 a point at
  infinity is 6.5% of the picture's width apart between the eyes, at 50 (the default) 3.25%, at 0 the picture is flat. Convergence is the
  distance of the screen's plane in the game's units, 0.5 x 2^(N/10): 50 (the default, 16 units) puts Pac-Man about at the screen in the
  hub and the plaza, with the world behind it and the near ground in front.
- **The second camera** (kit, `runtime/xb_gpu_stereo.h`, for a game with `XB_STEREO` in its `xb_game.h`: pmga2). The game draws its frame
  once; with 3D on, every draw into the frame's targets is issued twice. Each target, depth texture and resolve destination those draws
  touch gets a twin made from it, and for the right eye the twins take the records' places, so binding, clears, resolves and native HDR's
  high-brightness buffer (one per eye) work unchanged. The shadow maps are drawn once and read by both eyes. The camera's vertex shaders
  (those with `veLocalToProjection`, `tools/shader_convert.py`) move each point across by `xb_eye.x * (w - xb_eye.y)`: the picture of a
  camera moved sideways by half the eyes' distance and turned in to meet at the convergence plane. 2D draws (w 1) and the HUD's scene
  (`XB_HUD_VS`) are not moved, so menus, HUD, fades and full-screen passes stay at the screen.
- **The shaders the shift broke**: the passes that turn a pixel back into a point (`veViewportToCamera`: the sun, fog and shadow passes,
  soft particles; 48 pixel shaders) and those that turn a point into a pixel (`veScreenProjection`, 58 shaders). Their matrices get each
  eye's shift for the draw, so the lighting and shadows land on the moved picture. Two vertex shaders (`f0c4ef13`, `fd88b33d`) take the
  point's components in another order; the fix finds the depth column, and none is left unfixed on the route.
- **Two bugs found on the way.** The kit sent its registers again only when their first 224 bytes changed (`xb_gpu_ring.h`
  `s_kit_last`), and `xb_eye` sits after them, so the shift of whichever eye came first stuck for both. Both eyes were the same picture and
  the HUD was drawn with a stale shift, 65 pixels off its characters. The cache now covers all 240 bytes. The other bug: the strip at each
  eye's inner edge is seen only by the moved camera. It lies outside the game's view and its shadow maps, so it was lit as if in shadow (a
  dark band where the halves meet). The present shows each eye 1 / (1 - the shift at infinity) larger, cut at its half (3.3% at depth 50),
  so that strip is not shown.
- **The outputs.** Side by side: each eye squeezed into its half (half-SBS, as 3D televisions take it). Over and under: each into its
  half from the top. Leia SR (`port/base/present_sr.cpp`): the frame is made side by side and, when the window is shown, given to the SR
  platform's weaver, which weaves it for the display's lens and the viewer's tracked eyes and switches the lens to 3D (back to 2D when 3D
  output is turned off). It uses the platform already installed with the display (`SimulatedRealityCore.dll` found on PATH, or in
  Program Files under SpatialLabs', Leia's or Simulated Reality's folder); there is no SDK in the build. It is 64-bit only; without the
  platform, or with its service not running, the output stays side by side and the log says why.

Checked headless (1280x720 unless said; the hub and plaza route used for the HDR checks; `port/pictures/stereo_3d.png`):

- **Depth.** Block matching between the eyes (16x16 blocks, the eye's own pixels): hub at depth 50, convergence 50: median 12 px apart
  (behind the screen), 93% of blocks behind, 4% in front (the ground nearest the camera), Pac-Man near 0. Plaza: median 10, 85% behind,
  10% in front. Over and under at depth 100, convergence 40: about twice that. Title, main menu and loading screens: 0 everywhere, and
  each eye matches the 2D picture squeezed (mean difference 0.3 of 255 on the title, the menu's own animation on the menu).
- **The broken passes.** Sun light, shadows (character shadows included) and fog line up with the geometry in both eyes; no seam
  where the halves meet (the inner strip's band, 50 levels darker before the crop, is gone); the HUD and the Bio/Talk prompts sit where they
  do in 2D, at the screen.
- **Leia SR.** `--stereo leia` headless loads the SR platform (v1.34 from SpatialLabs here) and makes and frees an SR context; the weaver
  and the lens are not touched without a window, so the woven picture and the lens switching are not seen.
- **Frame rate** at 2560x1600, the 120 cap, the same route a few minutes apart: 3D off 69 to 74 frames a second in the hub's heaviest
  views and 90 to 97 elsewhere; side by side 66 to 75 and 84 to 91. About 8% fewer in the ordinary views, none in the heavy ones,
  above 60 throughout. Each eye is drawn at the full frame size.
- **The other games.** Too Human and Mega Man 10 have no `XB_STEREO`: the options stay greyed and `xb_gpu.c` compiles for them with
  nothing of it running (syntax-checked).
- **Launcher.** `--selftest` (defaults 0/50/50, a round trip of `leia`, 37 and 140 written as 100) and `--snapshot` pass.

Not seen: a real Leia SR display weaving (no window on this machine), and a 3D television. Each eye is drawn at full size even for the
half-size outputs; drawing each at half width would cut the cost if a heavier scene needs it.

## 2026-12-07: Bloom option

The user: "Add an option to disable bloom".

The game's bloom, from a frame capture of the hub: a bright pass (`f518b7ee`) into the scratch target, two steps down to 160x96 (`f8c754af`,
`f81f7224`), the vertical blur (`f98719c6`), then `f2a4a653` draws that glow over the scene with source alpha / inverse source alpha, the
glow's alpha its mask. Display > Bloom (kit option `bloom`, on by default, live; `--bloom on|off`; a Bloom box in the launcher beside Depth of
field), off, draws `f2a4a653` with alpha 0 (`xb_game.h` `XB_BLOOM_PS`, the same switch as depth of field and FXAA, `xb_gpu_draw.h`
`make_sharp`): the blend leaves the scene as it was. The alpha it writes is read by no later pass (`f14a46ac` takes only the colour and
makes FXAA's luma from it), so nothing after it changes. The passes before it still run (small targets).

Checked headless, the hub and plaza route at 1280x720, bloom on and off in two runs that land on the same frames
(`port/pictures/bloom_on_off.png`): in the hub 1.7% of pixels differ by more than 8 of 255, all of them the glows round the light columns, the
lamps and the display case's light; the rest of the picture is the same. The plaza's view on this route has almost no glow (0.04 mean
difference). Launcher `--selftest` (on by default, off written as `bloom=off` and read back) and `--snapshot` pass.

## 2026-12-07: bug list (music, shadows, menu at wide shapes)

The user's list, worked headless at 32:9 and 1280x720, with a scratch copy of their save for the hub, world map and level 2 (route: START, Continue,
walk up to the hub's screen, B for the world map, A on Pacopolis, one node left is Just Chillin', A).

- **Music played wrong at the title and in Just Chillin'; dropouts in level 1** (`runtime/xb_xma_hw.c`, `xb_call.c`, `xb_main.c`, `xb_imports.c`):
  - The XMA register 0x1800 (the contexts' array base) read 0 before the first context was made, so the game's library worked out every
    context's index wrong (15360) and its per-frame refresh, lock and kick missed them. The array is now made at start (`XB_XMA_ARRAY_AT_START`).
  - The library locks the contexts while it reads them back (`8232de18`) and kicks them after writing (`8232df88`); the decoder now holds off
    while they are locked and works a context at its kick (`XB_XMA_LOCK_FN`, `XB_XMA_KICK_FN`, xb_game.h), as Xenia does.
  - Loops (loop count, start, end, subframe end and skip) and the padding are decoded as Xenia's decoder does; the library counts play-length
    buffers' ends by the loop count.
  - The music is streamed a 64 KB block at a time, one buffer given at once, with a frame across each pair of blocks. Each block started the
    decoder again and lost that frame: a 10-30 ms dropout every 2.3 s. The window now keeps the split frame's packets and the next block finishes it.
  - The sound clock uses a high-resolution timer and, more than 20 ms behind, starts again from now instead of catching up in a burst.
  - Checked: the title 60 s and level 1 and level 2 (`tools`-less: a dropout counter on the recording, `XB_WAV`): no ring found empty, the
    block dropouts gone; what remains are the music's own stops and starts. `XB_XMA_TRACE=N` (one voice's driver writes) and `XB_XMA_LOG=1` stay
    as diagnostics.
- **Broken shadows at level 2's start and on its pipes** (`runtime/xb_gpu_draw.h` `shadow_wide_bias`): with the view widened in the game the sun's
  cascades cover the wider view, each map texel a wider patch, and the game's depth bias (set for 16:9) fell short: the posts, pipes and bushes
  shadowed themselves in streaks (strong at 32:9, faint at 16:9, none with `XB_VIEW_IN_GAME=0`). Shadow maps' bias goes up by the widening
  (the larger of the two axes; 1 at 16:9 and 100%). `XB_SHADOW_WIDE_BIAS=0` leaves it out. Checked at 32:9, 100%: the posts are clean and the
  shadows still sit at their casters' feet.
- **The main menu at wide shapes** (`runtime/xb_gpu_bind.h` `hud_fit`, `xb_gpu.c` `clear_outside_canvas`): the menu's backdrop is a textured
  piece covering the 16:9 canvas; beside it the hub drawn under the menu showed, and with the edges HUD layout the menu's own pieces were moved to
  the frame's edges. A textured piece covering the whole canvas (opaque, or a frame-sized picture) is now a backdrop: the frame beyond the canvas
  is filled black first and the menu over it stays laid out in the middle. `XB_HUD_BARS=0` leaves the sides as before.
- Not changed, waiting on the user:
  - **The world map's background**: found later the same day, below (the unlimited frame rate).
  - **The checkpoint box's left edge at 32:9**: not reached in the headless runs. A first guess (a plain piece of a sliding box moved rather than
    stretched) broke the death iris's side quads and was taken out. Done later the same day, below.
  - **The attract demos at 30 fps**: the demos replay one recorded sample a game frame from the game's scripts (no recorder in the executable),
    so the original step stays until the replay is found and made to advance by time.

### The world map's background and the stray "World Map" prompt (2026-12-07, later)

The user's shot: the world map over the hub's daylight sky, the islands lit as the hub, and the hub's "B World Map" prompt left in the frame's
lower right. Reproduced only with the unlimited frame rate on the real clock (5 of 6 runs headless, about 90 frames a second); 60, 120 on the real
clock and the fixed clock were right every time. A capture of a bad frame (`XB_FCAP_AT`) had no starfield dome (`fcfef46d`) and had the hub's
sun shadow and sky passes instead: the map was drawn in the hub's lighting set, its switch never made.

A first fix capped the unlimited rate at 120 (`XB_FRAME_TICKS_MIN 5`, a shortest step of 5 ticks). Digging after showed that was the wrong
reading and not a cure: at 120 the map still broke 2 runs in 5.

How it was found. Runs to the map driven by their own pictures (scratch `l3/drive.py`: title, START, main menu, A, hub, B; each picture classed
against reference shots), so the route holds at any frame rate; the map judged by its sky's brightness. Bring-up knobs in `xb_main.c`:
`XB_TICK_FAKE=n[,m...]` (the unlimited rate's steps fixed, apart from the time), the live file's `ticks MIN STEPS` line (another rate for one
stretch of a run) and `dump ADDR LEN PATH` (guest memory to a file).
- The step's size is not it: 2, 4, 5 and 4/6 in turn were right at 120 a second, and 5 at 450.
- The move to the map is not it: the clock's own steps from the B press on, right; the hub's load uncapped alone, right.
- The fade from the main menu's loading screen into the menu is it: 30 there and uncapped everywhere else, right 2 of 2 (30 on every black
  screen, 4 of 4); 30 on "Checking content..." only, broken 2 of 2.
- Good and broken runs at 120 show the same screens at the same frame numbers: the game's threads' timing, not its arithmetic. Dumps of the
  globals at the hub (2 good, 4 broken) differ in the render passes' pool (`827c59e8` on, filled and freed each frame by `820d2df0`), not in
  progress: a race at the menu's start that leaves the game drawing in a different set of passes until the map.

The fix: `xb_game.h XB_HOLD_LOADS` (`xb_main.c xb_hold_begin`, `xb_flow.c`): the original rate and step from each load's first file until 3 s
after the load ends, then the chosen rate, uncapped. The menu's load opens a loading tip's package first, a different one each time
(`B5CCFA918245AEBC.loc`, `3CA0E94E3D0CF739.loc`), so no one file marks it (a hold keyed on one of them missed 2 runs of 4, both broken). A pad's
use does not end the hold: players press through loads, and the race is in the fade after one. Loading screens are outside the frame-rate
target. `XB_HOLD_RATE=0` turns it off. Checked: 5 of 5 runs right, unlimited, frames up to 157 a second headless (the display's refresh with
vertical sync). `XB_FRAME_TICKS_MIN` and `XB_TICK_MIN` stay in the kit for other games, unset for pmga2.

### The checkpoint box's left edge at 32:9 (2026-12-07, later)

The user: with the edges HUD layout at 32:9 the "checkpoint reached" box slides in with part of its left edge left in the 16:9 middle. Read as:
the box's plain fill reaches the canvas's right edge, so hud_fit stretched it to the frame's edge (its left side stays put) while the box's
textured pieces were moved out by the edges layout.

Data first this time. `XB_HUD_LOG=s` (bring-up, `xb_gpu_bind.h`) logs every HUD piece stretched on one side only, with its frame. A headless
32:9 run from a fresh save (New Game, no tutorial, level 1 walked to the plaza until a death; scratch `cp2`, `cp3`, stepped with `XB_LIVE`)
logged only the death iris's side quads: 4x4 white, x -1.17..-0.17 (and the mirror), y -1..1, the full height every frame. Nothing else in
the level, the menus or the cutscenes was stretched on one side.

The rule (`hud_fit`): with the edges layout, a plain piece that reaches one side of the canvas but not the full height, its middle in an outer
third, is moved with the box (the edges shift) instead of stretched. The iris quads (full height), the dims and the cutscene bars (full width)
are stretched as before; the log names the first box fill moved.

Checked: the same route at 32:9 with the rule, the iris closes over the whole frame (`cp3/iris.png`), and the rule did not touch any piece in
that run (no log line), so the rest of the HUD is as before. Not checked: the checkpoint box itself, which the route never reached (the
respawn put Pac-Man back at the level's start, so no checkpoint was passed). If the box's own left cap is a textured piece in the middle third
the rule does not cover it; the user's report decides.

Seen on the way, not changed: in the opening cutscene's dialogue box the right bracket is moved to the frame's edge while the box stays in the
middle (a box split across the middle and outer thirds by the per-piece edges rule).

### The dialogue box split at 32:9 (2026-12-07, later)

The user: fix the dialogue box first. In the opening cutscene with the edges HUD layout at 32:9 the box stayed in the middle, its right bracket
and left side went to the frame's edges, and the speaker's portrait to the frame's left edge.

Found with a live `hudlog N` line (bring-up, `xb_main.c`: XB_HUD_LOG's lines for the frame N after the pause, since the dialogue's frame moves
between runs) and `XB_HUD_LOG_NODE=821e1638`: the scene is `DG_Subtitles139`; the box is a nine-slice drawn by one node (`821f4888`, corners,
sides and middle each a piece), the side slices at x -0.372..-0.360 and 0.394..0.406 of a 0.5 canvas, so each was in an outer third and moved
alone; the portrait is two pieces of two sibling nodes at x -0.42..-0.33.

Fix (`xb_gpu_bind.h`):
- the edges layout decides by element, not by piece (`hud_group_extent`): the node a piece is drawn under (the innermost call of
  `XB_HUD_NODE_FN`, new `xb_call.c` `xb_inner_arg`) collects the extent of its pieces this frame and the frame before, and the shift goes by
  that. A nine-slice and the checkpoint box's fill move with their box. `XB_HUD_GROUP=0`: by piece as before;
- a scene named in `xb_game.h` `XB_HUD_WHOLE` ("DG_Subtitles") is laid out as a whole: nothing in it is moved, so the box and its portrait
  stay together in the middle, as at 16:9.

Checked headless at 32:9 (scratch `cp6`): both dialogue lines whole in the middle with the portrait at the box's left; in play the hearts and
ghosts at the frame's top left, the score at its top right, the pellet box sliding in at the right edge whole (frames 7050..7700); the death
iris over the whole frame. Not checked in a window, and the checkpoint box still not reached.

## 2026-12-08: the crash at level 3's medal

The user: "The game crashes at the end of level 3 just as the medal is collected." Their log (`data/logs/port.log`, session of 2026-12-07
22:54, crash-20261207-231457.ptrec): `STOP import 000001f7 xam.xex #503 XMsgStartIORequest`, r3 0xfb, r4 0xb0008, overlapped 828362b0, under
820d73e0 -> 822f6440, at vertical blank 67804. Not a fault: a system call the kit did not answer, so it stopped on purpose.

0xb0008 to the XGI application (0xfb) is XUserWriteAchievements: the medal awards an achievement. 822f6440 builds the block { count,
achievements * } (each { user, achievement id }) and passes the caller's overlapped; with one it returns 0x3e5 and 820d73e0 waits on the
overlapped's first word. `xb_imports_xam.h` case 503 now answers 0xb0008 with success, logs the achievement ids (`import xam#503 achievement N
for user U`) and finishes the overlapped (`xb_overlapped_finish`: result 0, its event set), as Xenia's XGI application does.

The game's other messages through that call (the wrappers 822f6440, 822f64b8, 822f6550, 822f6a60, 822f6ae8 in the matched C): 0xb0006 and
0xb0007 (already answered), 0xb0008 (now), and 0xb0041 from 822f6a60 and 822f6ae8 (a 0x20 block, read back by the caller; not seen yet, so it
still stops and names itself rather than answering with a guessed layout).

Checked: the build only. The crash recording replayed headless against a copy of the save (scratch `med`) left the session's path after
vertical blank 10670 (the session loaded 1B950BE1955B5CE0.str, the replay AED95AE87785B0B4.str): the recording does not hold the save the
session started from, and the save has the session's progress since. So the medal itself was not reached; the user's next level-3 finish is
the check (the log line `import xam#503 achievement` shows it was answered).

## 2026-12-08: the unlimited rate locked at 30 in play

The user: with the unlimited frame rate, level 2 jumps between a locked 30 and a locked 50, or 30 and 60. Their log (2026-12-07 session, 240 Hz
display, 7680x2160 borderless, vsync on, tearing allowed): in level play every 5 s line was 30.0 frames a second around a load and 44 to 58
between them. The levels stream a .str package every few seconds in play, and each was a "load" to xb_flow.c, so the hold added for the world
map (XB_HOLD_LOADS: the original rate through each load and 3 s after) held play at 30 for 3 to 5 s each time, about half of level 2.

Fix: `XB_HOLD_LOADS` is now a list of first-file extensions (`".loc .cfg"`: a loading tip's package, the boot's configuration); a load that starts
with another file (.str streaming, .sav at a checkpoint) is not held. The menu's load, the one that races, starts with a .loc every time.

Checked headless: the world-map route (scratch l3/drive.py k1..k3) showed the starfield 3 of 3, the holds only at the .cfg and .loc loads; a
level-1 run at unlimited (scratch cp7) held its .loc loads and not its .str or .sav ones. The rate between loads, 44 to 58 on the user's tower,
is the game's own work a frame there (tick_ms median 12, p99 26 at 7680x2160), not a lock; with vsync on and no variable refresh it shows in
steps of the display's (240/4 = 60, 240/5 = 48). Not checked in a window.

The same run reached a checkpoint: "Checkpoint Reached!" at the frame's right edge, whole, its left edge with the box (cp7/cpbox.png, one frame,
the box at rest; not seen sliding).

## 2026-12-08: frame rate at 7680x2160, the render thread's work a draw

The user: hold at least 120 frames a second throughout at 7680x2160 (the GPU under 40% busy, even where the rate dropped).

Measured first (headless, real clock, the user's settings: 32:9, unlimited, vsync off, shadows very high and very soft, bloom on, FXAA and
depth of field off; scratch `pf/drive.py`, the route to level 2 driven by its pictures, then 1,800 frames standing and 1,800 walking up the
stick in Gotta Bounce at 7680x2160; `XB_SAMPLE=10` for each draw step's time, `XB_PROF=1000` for where the threads go):

- Gotta Bounce makes about 2,290 draws and 4.3 million indices a frame. 28 to 46 frames a second, about 35 most of the time.
- The render thread was busy the whole frame (25 to 29 ms); the game thread waited on it. The GPU was not the limit.
- The kit's own draw steps were 11.8 ms of it a frame: gather 4.8 (walking every index one at a time), host draw 3.2, textures 2.3
  (all 16 fetch slots of every draw asked again, and a 4 KB hash of a Resolve's memory at every fetch of a shadow or light map), convert 0.7,
  index check 0.4, constants 0.4.

Changes (each on by default, `=0` the old way):

- `XB_IDX_LAZY` (`runtime/xb_d3d_fast.h`): an indexed draw's lowest and highest index from one SSE4.1 pass, which the bounds check
  (`check_indexed`) and the vertex key share; the list base + index is written only when a conversion or a check reads it. 99.99% of the
  draws are found in the vertex cache and never read it. `XB_IDX_LAZY_CHECK=1` compares each draw with the old walk.
- `XB_TEX_MEMO` (`xb_d3d_fast.h`): each fetch slot's answer kept for the rest of its frame while its six fetch words, the device and the
  Resolve records (`s_resolved_epoch`) are unchanged. `XB_TEX_MEMO_CHECK=1` asks again and compares.
- `XB_RESOLVED_ONCE` (`xb_d3d_tex.h`): a Resolve's copy whose memory passed the written-since check is not hashed again in that frame.
  `XB_RESOLVED_ONCE_CHECK=1` hashes anyway and compares. The one way it can differ: the game writing that memory between two draws of a
  frame is seen at the next frame instead.
- `XB_RING_ONE_MAP` (`xb_gpu_ring.h`): a draw's constant blocks (up to three) written under one map of the constant ring.
- `XB_SLOT_USE` (`xb_gpu_bind.h`): textures and samplers bound only in the slots the pixel shader declares (`register(tN)`/`register(sN)`);
  a shader cannot read the others.
- `XB_MADE_KEY_KEPT` (`xb_d3d_th.h`): a game-made shader's key kept while its header names the same container and microcode and their bytes
  hash the same, instead of a byte-wise hash at every SetVertexShader and SetPixelShader.
- Smaller, not switched: `xb_shader_find` keeps "no row" too (a depth-only pass asks for 0 every draw); the per-draw options read through a
  kept index (`kit_option`, `sharp_option`, `fov_factor`), not `port_option`'s name compares; `frame_shaped` keeps its last four widths;
  `xb_host_object` looks up under a shared lock; `tc_call` tells a library entry from a function with the flat index's one load.
- `/GS-` on the `/O2` groups (`tools/xb_build_flags.py` `o2_extra`; `XB_GS=1` keeps the stack cookie checks). About 1% of both busy threads.
  The change recompiles the game's C once (about 4 minutes).

Proof, the same route with every check on (scratch `c1`, about 17,000 frames, boot to the level): the index span against the old walk
10,982,468 draws, 0 differ; the texture memo 183,410,570 kept answers, 0 differ from a fresh one; the Resolve check 39,232,268 skipped, 0
whose memory differed; the shader lookup 62,914,560 kept answers, 0 differ; `XB_HASH_KEPT_CHECK` 0 differ. Pictures at the map, the level's
start, after standing and after walking look as before (shadows, light maps, HUD).

Result, the kit's draw steps a frame in Gotta Bounce (`XB_SAMPLE`): gather 4.8 to 0.7 ms, textures 2.3 to 0.45, host draw 3.2 to 1.75, index
check 0.44 to 0.33, convert 0.65 to 0.45, constants 0.39 to 0.24: 11.8 to 3.9 ms.

Frames a second in Gotta Bounce at 7680x2160 (each 5 s line of the stretch):

| Run | Standing | Walking |
|---|---|---|
| Before (g0, `XB_SAMPLE` on) | 28 to 37 | 28 to 46 |
| After (l4, `XB_SAMPLE` and `XB_PROF` on) | 61 to 62 | 58 to 73 |
| After, no diagnostics (f1) | 65.5 to 67 | 63 to 76 |
| The same build with the six switches at 0 (f0) | 43 to 50 | 48 to 58 |

Elsewhere on f1's route (all of it at 7680x2160): the hub 42 to 130 and the world map 113 to 164. These are low: the route's short live
steps pause the run while the driver reads each picture (longest frames of 0.8 s), which only the level's two long stretches are free of.

Not reached: 120 a second in Gotta Bounce. What is left of the render thread's frame (`XB_PROF`, about 16 ms): the game's own code 5.5 ms
(the bit-exact VMX helpers `xv_vmsum3fp`, `xv_vmulfp`, `xs_fma4` among the top), the kit 4 ms, the driver and kernel 3.7 ms, the call path
(`tc_call`, `tc_call_inner`) 1.6 ms. The game thread is busy about 8.6 ms a frame. 120 needs both under 8.3 ms, and the game's code and the
call path on the render thread alone are about 7 ms: the next steps are the nativiser's direct calls and native VMX (`docs/NATIVISER.md`), and
moving the host Direct3D calls off the render thread.

Seen on the way, not changed: the world map's starfield missing (the hub's daylight sky) in 2 of 4 headless runs before these changes (a0,
g0) and 2 of 4 after (l4, c1), and right in the others: the race at the menu's start (above) is still there on this route.

## 2026-12-14: hotkeys and steps of 1 for the 3D output's depth and convergence

The user: "Implement hotkeys bound to "Ctrl + the up/down keys" to control the depth and "Alt + the up/down keys" to control convergence for 3D
mode and also allow fine tuning of both parameters by increments of 1 ... holding down the keys for longer than a second cycles through the value".

- `port/base/present_stereo_keys.c`: Ctrl+Up/Down depth, Alt+Up/Down convergence, 1 a press; held for a second, 20 a second until let go or at 0
  or 100. Only while 3D output is on. The number is shown over the window and written to the settings once, when the keys are let go. The game
  does not see the arrow; an arrow already held when Ctrl or Alt goes down stays the game's.
- The menu's two entries are now options of 101 values each, shown in tens (`present_stereo.c`, `host_menu_tagged.cpp`: a choice of more than 16).
- Checked headless with `--kbm-inject`: single presses, both Ctrl and both Alt keys, holding to each end, Ctrl let go first, an arrow held
  before Ctrl, 3D off (the game gets the keys), the settings written and read back, 37.6 and 140 read as 38 and 100; the menu's 202 entries
  picked and marked by its own code without a window; in the hub, side by side, depth 50 to 13 by the keys moved the best match between the eyes
  from 22 px to 5. Not seen: the number over a real window, and real key presses.

## 2026-12-20: automatic convergence for 3D output

The user: "Implement an automatic convergence adjustment option that can be enabled for the game's 3D mode to automatically adjust the convergence
levels when the camera shifts perspective, cutscenes, etc."

- Option `stereo-auto-convergence` (Display > 3D automatic convergence; a box in the launcher's 3D group), off by default. With it on, the convergence
  number is where the subject stands: 50 at the screen, higher in front of it, lower behind it.
- `runtime/xb_gpu_autoconv.h` has the measurement (the game's resolved depth at 64x36 points, read back without waiting) and the rule.
- Intro cutscene, side by side at 1280x720 (each eye 640 wide), depth 50, convergence 50, patches matched between the eyes: the close shots' middle
  was 20 to 69 px apart with the fixed number and 0 to 12 with the automatic one; the nearest things up to 100 px against 33 at most.
- A cut's first frame or two are still drawn with the number before it.
- Speed (2026-12-21, 7680x2160 side by side, standing in Just Chillin', switched live four times each in one run, 5 s stretches): off 84.7 to 84.9
  frames a second, on 84.5 to 84.7; GPU 11.8 ms a frame either way. The stretches around each switch hold a saved picture and are left out.
- `regress.py`'s five cases pass. Not checked: the look on the Leia display, and the menu entry clicked in a window.
- Installed copy (G:\Games) updated 2026-12-21: pmga2.exe and pmgaLauncher.exe; the ones before are in dist/installed-before-2026-12-21. The setup file and GitHub are not.

## 2026-12-23: the attract demos back at the original step

The user: "The fix you implemented to make the attract scenes run at a higher framerate breaks them; characters now wander off the fixed paths".

- Cause: since 2026-12-10 the demos ran at the chosen rate with the recording read by time. The recording holds only the pad. The same presses over
  shorter physics steps end elsewhere, and nothing puts the characters back.
- Fix: the hold of 2026-12-06 again (`runtime/xb_main.c` xb_attract_begin): 1/30 s steps from the demos' first file until a pad is touched.
  `XB_ATTRACT_HOLD=0` is the free rate, `XB_PATH_DUMP=<file>` writes each entity's memory every 15th sample (its place is the floats at +0x100).
- Measured, all five demos, 59 samples each, against a run at 30: a second run at 30 and the fix at 120, every CHAR_ entity 0.000 units off;
  the free rate at 120, Pac-Man 22 to 123 units off at most, and the dinosaur chase restarted partway.
- The demos, and the title between them, are shown at 30 a second. More needs in-between pictures drawn, not more game steps.
- The user, 2026-12-23: leave the installed copy and the setup alone until told; the setup is to be redone. The development build is kept up to date.
- Also measured: unlimited at 16:9, 0.000 off in four demos and at most 0.5 for a moment in the fire one (so does 32:9). 32:9, at 30 and
  unlimited alike: Pac-Man at most 1.8 off for a moment in the plaza, 3.0 off for the last 6 s of the underwater demo, one of the plaza's other
  characters 22 at most. So the wide shape, not the rate, makes these; probably what the wider view brings into play (not looked into). Left.
- START in a demo at the unlimited rate: the log says the original rate ends, and the rate goes from 28 to 78 a second and up.
  `regress.py`'s five cases pass.

## 2026-12-23: the 3D output overhauled

The user: "Overhaul the stereoscopic 3D mode using the tricks learned in optimizing other games for 3D. Allow for strength adjustment in addition to
depth and implement anti-crosstalk features for LeiaSR, check UI elements are at appropriate level of convergence in relation to the game's scene".

- Speed: each eye's draws go in runs, the right eye recorded on a deferred context (`runtime/xb_gpu_eyerun.h`), not target by target. 7680x2160 side
  by side in Just Chillin': 15.0 to 15.5 ms a frame before, 9.5 to 9.8 after. Pictures the same.
  With everything below in as well: 101 frames a second side by side, 99 with the full-size pictures for Leia SR (the weave itself not in it), 122 in 2D.
- Strength and depth (`base/present_stereo.c`): `stereo-strength` is how far apart the eyes are, `stereo-depth` now the most the farthest thing in view may
  be apart. 50 and 50 is the old look; an old depth keeps its look in open views, close views keep their relief. Keys: Ctrl+Right/Left strength,
  Ctrl+Up/Down depth, Alt+Up/Down convergence, Alt+Right/Left HUD distance.
- Leia SR (`base/present_sr.cpp`, `present_sr_find.cpp`): each eye handed over at full size (it was half the width), blended in linear light, late latching
  on; `stereo-act` (auto, off, static, dynamic) and `stereo-contrast` (50 to 100). With HDR on, or a picture wider than 8192, the half-width form is used.
  `gfx_stereo_check` (`PORT_SR_CHECK_AT`, `PORT_SR_CHECK_DUMP`) makes the weaver without a window: platform 1.34.10, its own mode dynamic, all calls
  accepted. The woven picture is black without eye tracking, so how much ghosting is left was not seen: only the display can show it.
- HUD (`runtime/xb_gpu_eyehud.h`): crosshairs at the distance of their own point; the HUD's particles with the HUD; the HUD comes forward when something
  under it stands well out of the screen; no longer enlarged and cut at the edges; `stereo-hud-depth`. `XB_EYE_HUD=0` is as before, `XB_EYE_HUD_LOG=1` logs.
- Automatic convergence: the nearest 0.3% in the middle of the view (or by a crosshair) counts too. In the flying levels the player's own copter was too small
  to count and hung out of the screen by 8% of the picture's width. 0.3% anywhere was tried first: at 32:9 a ledge at the side pushed Pac-Man back.
- `base/game_options.c`: room for 48 options, with a function for each (this game has 26).
- Checked: the menu's code without a window (every 0 to 100 of the four numbers picked, saved and marked), the hotkeys with injected keys, the launcher's
  self test and picture, red and cyan sheets of the hub, map, level, pause and flying level at 32:9.
- MSAA and DLSS are off while 3D is on, as before.
- Not checked: the Leia display itself, real key presses. The installed copy, the setup and GitHub are not updated (the user, 2026-12-23).
- `regress.py`'s five cases pass on the final build.

## 2026-12-23: PC Settings and Exit Game in the game's main menu

The user: "Add a new 'PC Settings' menu in the game's main menu itself, below the original 'Options'. Have that new menu item contain adjustments
to all of the settings available on the launcher and top bar settings menu. Below that ... an 'Exit Game' menu option, which exits the game to
Windows. Have these menus utilize the same style as the game's original menus."

- `games/pmga2/xb_menu_pm.c`: nothing is drawn by the port. The main menu's scene has two rows hidden on the console, Awards and ExitToDesktop; Awards
  is moved below Options and reads "PC Settings". The six rows then show each page, scrolling when it is longer. Font, outline, highlight, arrow and
  sounds are the game's. `XB_PC_MENU=0` is the console's menu. The main menu that START opens in the hub has both rows too.
- `port/base/settings_pages.cpp` has the pages (Display, Graphics, HDR, Stereoscopic 3D, Audio, Controls with buttons, keys and mouse), with no
  game in it: another game's menu can show them through `settings_pages.h`. They write the same settings.txt keys as the launcher and the menu bar;
  every key those two write has a row. An option added later without a place of its own shows at the end of its menu's page.
- Threads: the game's thread asks (`port/base/settings_ask.cpp`), the window's thread makes the change after a frame. The resolution row reads the
  display's modes on the window's thread too, and changes the mode when the player stops on one, not at each step.
- Changes that need a restart say "(On Restart)" beside the value.
- Exit Game waits for the setting to be written and for an open save package to close (`xb_content_busy`, at most 5 s): saves are written straight
  into their file. The run then ends on the window's thread, as closing the window ends it (`port_settings_exit`).
- What the engine needed (addresses in the file's header): the hidden rows have scripts that hide them again; the order on screen, the order of
  up and down, and the order in the tree are three separate things; a text longer than 32 characters needs its own buffers in both places, or the
  engine frees memory that is not the heap's.
- Checked without a window: every page and row by picture at 16:9, the menus also at 4:3 and 32:9; with no save; from the hub; 3D switched on from the menu;
  the sounds by trace against the game's Options; settings changed on each page and read back from a throwaway settings file; Exit Game while
  "Saving..." showed, the save complete; the resolution row's code against this display's modes, with stand-ins for the window.
- Not checked: the window itself changing size, mode or full screen from the menu, and real pad or key presses.
- `regress.py`'s five cases pass on the final build (run from three copies of `port/checks` at once, 5 minutes in all). The installed copy, the setup and GitHub are not updated.

## 2026-12-23: the Cheats menu, infinite health and infinite lives

The user: "Add a cheats menu with infinite health and infinite lives."

- Main menu > PC Settings > Cheats, and Cheats on the title bar (shown only for a game whose options name that menu). Both off unless chosen, kept in
  settings.txt (`infinite-health`, `infinite-lives`), taken at once, and kept in a session recording. The launcher has no boxes for them.
- `games/pmga2/xb_cheats_pm.c`; its header has how the game's scripts keep the two numbers. Health is held at the one place that lowers it
  (`8226fbf8` under the script FIGHTER_OnHit), for the players' team only, so hits still knock him back and enemies still lose theirs. Lives are
  held where the setting is written (`822186d8`); a last life lost becomes one again.
- A fall costs a heart and puts him back on the ledge: with infinite health it only puts him back.
- A type's id has a handle in it whose high half is another each run: compare the object's name, not the number (the first build compared the number
  from a memory snapshot and did nothing).
- Checked in headless runs: health kept through falls and hits on foot and in the chopper, ghosts still lose theirs (team 2; four shot down); 18 lives
  still 18 after a death, a death with none left goes on (without the cheat: Game Over); a new game has 4 lives either way; the menu's choice is in
  the settings; the five regression cases ok. Not seen: the title bar's Cheats menu (needs a window), a crushing or lava death.
- The death screen's own counter still shows one less for a moment; the number kept does not change.

## 2026-12-23: surround sound, shooting with the triggers, HD rumble and trigger effects

The user: "Overhaul the game's surround sound ... Ensure the correct game elements go to the correct speakers and make sure C/LFE and surround channels
get used fully." and "Overhaul the game's rumble support and allow shooting with triggers. Add support for HD Rumble and all the haptics features
present in the DualSense and Flydigi Apex 5 controllers."

Sound:
- The game mixes 5.1 itself, but nothing it plays ever reaches the low frequency channel, the centre is near silent, and the back pair is a quieter
  copy of the front. The port then folded it to stereo, so no surround ever left the PC.
- `port/base/audio_surround.c` plays the game's six channels on what the device has: stereo as before, four, 5.1 or 7.1 (Audio > Speakers; automatic
  asks the device). Low frequency passes a 120 Hz filter; Audio > Subwoofer level.
- `games/pmga2/xb_sound_pm.c` (Audio > Fuller surround mix, on, only with four speakers or more) changes the levels each sound is given, by its name:
  voices to the centre, music wide with its side difference in the back, ambience around, impacts and engines also to the low frequency channel.
- Measured, dB over 20 s windows, before and after: low frequency -120, now -29 to -39; centre -31 to -46 or silent (up to -20 in flight), now -25 to
  -34; back correlation with the front 0.45 to 1.0, now 0.72 to 0.94. A window's levels also depend on what happened in it.

Controllers:
- The flying levels read only X (tap shoots, hold charges). `games/pmga2/xb_triggers_pm.c`: RT shoots while held, 7.5 a second of the game's time; LT
  charges and let go shoots the big one. X is unchanged. On foot the game uses no trigger and the port adds none; PacZilla's levels were not looked at.
- The game itself asks for the motors at a charged shot, a hit and a bite (`XB_RUMBLE_LOG=1` logs every call). `port/base/haptics.c` adds moments from the sounds (hits, shots, landings, explosions)
  and trigger effects; all of it stops with the game's own Options > Vibration (`pm_vibration`).
- `port/base/haptics_renhdrum.c` sends them through `renhdrum.dll` (vendored bridge in `port/base/third_party/renhdrum`) for the DualSense, Apex 5 and
  Switch pads; without the dll, or on another pad, SDL's two motors and trigger motors. The dll is copied beside the exe from `renhdrum_dll` in
  `config.local.json` (or `XB_RENHDRUM_DLL`).
- Logs: `PORT_HAPTICS_LOG=1`, `XB_SOUND_LOG=1`; `XB_SPEAKERS=6` stands in for a device without a window, `XB_WAV6=FILE` writes the game's six channels.
- Checked without a window: both levels replayed; RT, LT and X in flight; no added feel with the game's Vibration off; the settings pages by picture;
  stereo placement the same with the mix on and off (two equal runs already differ in the samples, by thread timing); the receiver takes six channels
  (silence only). A short test program drove a real DualSense (USB) and an Apex 5: both attached and took motors, moments and trigger effects.
- Not checked: how any of it sounds or feels, 7.1 and four-speaker devices, Bluetooth, the menus on the title bar (needs a window).
- `regress.py`'s five cases pass on the final build. The installed copy, the setup and GitHub are not updated.

## 2026-12-24: the music skipped, and a bite shook the controller for two seconds

The user, after playing that build: "the music does not playback properly; it skips around throughout" (chapter map) and "a delayed strong vibration
after which lasts too long after eating the ghost" (Flydigi Apex 5).

The music:
- Its data and decoding are right: 574 packets in order, none twice, the same samples as FFmpeg's own decoder; it loops after 57.957 s to the sample.
  (Its bars at 33 s are close to its first ones; that looked like a bad loop for a while.)
- The device ran dry. The game's driver clock makes sound only as fast as the device plays it, so with nothing waiting in the queue every late frame
  was a gap, until chance built a queue: 151 gaps in the user's log, all in the first 100 s, the menus and the map.
- `runtime/xb_sound_out.c` now keeps 40 ms waiting (`DRIVER_RESERVE`, `audio_out_steer` holds it by up to 0.5 % of speed), and the driver's clock
  thread runs at the highest priority. Sound is that much later. `XB_SOUND_RESERVE=0` is the old way.
- Measured, two hidden runs at once, 7680x2160, start to the map, about 90 s: 106 gaps the old way, 0 with the reserve, never under 25 ms waiting
  after the start. `XB_SOUND_DEVICE=1` opens the real device in a hidden run and gives it silence.

The vibration:
- A bite's sound is `pac_ghost_chomp`: one short pulse. A frame later the ghost's `ghost_death_splort` matched "*death": the collapse effect, 1.8 s of
  heavy rumble at full strength on the Apex 5. The table in `games/pmga2/xb_sound_pm.c` now gives no feel to a ghost's end or the score number, a
  short thud to any other "*death", and a softer pulse to the gulp of a big enemy. Pac-Man's own death keeps the collapse.
- Traced on the new build, a ghost eaten in a walking level: the bite's pulse, 0.16 s later the game's own motors at a quarter for 0.1 s as the ghost
  bursts, then nothing. Two ghosts at once on the old build: the game's motors up to 45 %, about 0.3 s. How it feels on the Apex 5 is the user's to say.

## 2026-12-24: the launcher's new interface, and PC Settings and Exit Game in a level

The user: "overhaul the game's launcher to have a more modernized interface; and a dark mode if dark mode is enabled in Windows. Allow the launcher to
be controlled with a controller. Allow the 'PC Settings' and 'Exit Game' menu items added to the in-game main menu to be accessed while in a level as well."

The launcher (`port/src/launcher`, the parts listed in `launcher.h`; the old single `launcher.c` is gone):
- Drawn with Direct2D and DirectWrite: pages in a side bar, one row a setting, Close, Save and Play below. Light or dark as Windows has it for apps, changed
  live, the title bar too; Windows' own colours with a contrast theme. Resizable, any scaling. The shader pass is Pac-Man eating along a row of pellets.
- One table of settings (`launcher_settings.c`), with Sound and Controller pages new. A setting nobody touched and the file does not name is no longer written,
  so the game's default keeps applying. A full-screen mode the present display lacks stays in the file.
- Keys, the mouse and a controller all become the same few actions (`launcher_ui.cpp`). The controller comes through the `SDL3.dll` beside the game
  (`launcher_pad.c`): d-pad or left stick, A, B, LB/RB for pages, Start plays, X saves. It is read only while the launcher is in front, and let go before the
  game starts. A joystick with no SDL layout (the wireless Apex 5) uses the button places of `port/base/input.c`.
- Checks that show nothing: `--selftest` (with virtual controllers, every real one's driver off), `--window-check` (the window made and never shown, sent keys, the
  mouse, new sizes), `--snapshot` with `--theme`, `--do` and more. `build_launcher.py --check DIR` runs them all.
- Not there any more: a screen reader reads nothing in the drawn window. The old window's Windows controls had that by themselves.

The pause menu (`games/pmga2/xb_menu_scene_pm.c`, new, split from `xb_menu_pm.c`, which keeps the pages and presses):
- `DG_Pause` has four rows, the last, `N_ExitGame`, hidden on the console: shown now. PC Settings and a spare sixth row are added with the engine's own call for
  a new child from a template, `82287fc8`(parent, template, four flags); the engine gives each an id, its place in the owner's table (+0x60), and finds rows by
  it: an id of ours written over it put Exit Game at the top and the cursor could not reach PC Settings.
- The dialog is made anew each pause, often at the same address, so the rows are looked for in it, not the address trusted (`pm_menu_there`).
- The title and box stand about 32 units higher and the prompts lower; an open page takes the place of the counts.
- In a level Exit Game asks first ("Exit? Level progress will be lost."), as the game's Quit to Chapter Map does. In the main menu it still leaves at once.
- The chapter map has no pause menu (START does nothing there); Park leads to the main menu.
- Checked hidden: a walking and a flying level at 32:9, the flying one at 16:9 and 4:3 too, changed from the open page; the game's Options from there; both answers
  of Exit Game; the pause menu opened ten times in one level and then the level left; the main menu again.

## 2026-12-24: a release that makes the game from the player's own copy, and RecompLauncher

The user: "Add RecompLauncher support ... Make it friendly for a GitHub release. Require the user to supply their own copy of the Xbox 360 game, then build
the necessary files ... either already decrypted files, or their copy of the encrypted .iso. If they supply an encrypted .iso, require them to supply the
Xbox 360 retail key. Include the necessary FFmpeg DLLs ... Rename the launcher to pmga2_Launcher.exe. Also, allow the game's .exe to launch without requiring
the launcher or a .bat file". Chosen by the user: only the game's files are made on the player's PC (the translated program ships), and a small LGPL FFmpeg.

How it works now:
- One setup, in `pmga2.exe --prepare` (`runtime/xb_setup.c`, `xb_setup_src.c`): it reads the disc image or folder, decrypts `default.xex` with the player's
  key, refuses another title, another version (SHA-1 of the image) or a copy with files missing, and writes `data/game/`. `setup.txt` is written last, so
  a stopped setup starts again. The launcher's setup page and RecompLauncher both run it. The key arrives by a file or standard input, never on the
  command line, and is not kept. No key is in any program or file of the release, unlike the private 1.0 setup, which held this game's own.
- `pmga2.exe` with no arguments (`runtime/xb_start.c`) finds its data folder and `settings.txt`. It is a Windows program now: no console beside it.
- `pmga2_Launcher.exe` (`launcher_setup.cpp`): choose, drop or paste the copy; the key only when it is asked for. (The controller's own file
  list and key pad came the same day: next section.)
- `port/xma_decoder/build_ffmpeg.py`: avcodec and avutil 8.1.1, 1.5 MB, no other DLL needed. Ten dumped voices decode to the same samples as with the full build.
- `scripts/build_release.py`: the zip (57 MB), FFmpeg's source as a second file, and a look through every file for keys, private paths and the game's code.
- `scripts/release/recomplauncher.json`: its settings come from the launcher's table (`pmga2_Launcher.exe --options`) at every release.
- The launcher showed "Window" when `settings.txt` had no `window` line; the game opens full screen then. The launcher shows full screen now.
- Gone: `port/src/setup` (the 1.0 installer), and `Start Game.bat`'s arguments.

Checked, nothing shown and no sound:
- From the zip, in a folder with Japanese letters and no other program on PATH: not set up ends with code 4; the launcher's setup from the .iso with a pasted
  key; then played with the settings from `settings.txt`, sound decoded. The same with RecompLauncher's variables: nothing written beside the program.
- All 3459 files the same as the extracted copy, 7 s. Stopped part way and started again. No key, a wrong key, text without a key, a UTF-16 key file, not a
  disc image, another game, another version, one file missing, a file gone afterwards.
- `recomplauncher.json` against RecompLauncher's schema.
- `regress.py`'s five cases on the final build: all pass.

Not checked: RecompLauncher itself, Proton or Linux, a PC without Visual Studio, and the file dialogs by hand. The installed copy and GitHub are not updated.

## 2026-12-24: version 1.0 again: setup with a controller, achievements, and Linux

The user: "Since the GitHub repo isn't public yet I'd like it to be overhauled, the current 1.0 release made on there removed, and this made the true v1.0
release instead of 1.1. For RecompLauncher, You can use the game iso currently in the folder to get a checksum. Address the RecompLauncher problems; fix
setup being only able to be done with a M/K. Add Achievements and make a build that should work for Linux, but keep in mind WSL is not available on this PC
to test it."

Setup and RecompLauncher:
- With a controller the launcher opens its own list of drives and folders and a pad of sixteen digits (`launcher_browse.cpp`); the mouse and the keyboard keep
  Windows' file window. A first argument starting with `--` that lacks its file ends the launcher with code 2; it used to open the window.
- `recomplauncher.json` has the disc image's size and CRC-32, the DLSS file as an optional input (NVIDIA's file is no longer shipped), and the Linux file.
- `--prepare` writes `settings.txt` with every setting, its words and its default (`xb_settings_text.h`, made by `build_release.py` from the launcher's table).

Achievements (`runtime/xb_achieve.c`): the game unlocks its 25 itself with `XUserWriteAchievements` and holds their list in its XDBF resource. What is unlocked is
kept in `achievements.dat` with the saves and listed in PC Settings; both go to RecompLauncher through its own library (`port/base/third_party/rl_achievements`).

Linux:
- `targets/xbox360_ppc/port/tools/build_linux.py` compiles the same translated C and kit with Zig, on this PC, for glibc 2.35 and AVX2 (AVX-512 is left out). The
  Windows calls the kit makes are answered in `port/base/linux/`; Direct3D 11 is DXVK native, the window SDL3's. The game's 16,000 files are a library of
  their own, made again only when one of them or a header changed (10 minutes; the rest takes one).
- There is no HLSL compiler there: `d3dcompile_table.py` runs the kit's 31 run-time shaders through Windows' at build time and the program looks them up
  by a hash of their text. One it does not have is logged as `hlsl:`.
- `--headless` needs SDL's off-screen video driver started first: DXVK asks SDL for its Vulkan parts even when nothing is shown.
- DXVK 3.1.1 needs a driver with Vulkan 1.4 (Mesa 25.1, NVIDIA 575). Ubuntu 22.04's own Mesa 23.2 is refused: no `VK_KHR_load_store_op_none`.
- `runtime/xb_setup_screen.cpp`: the first start's setup screen, for a controller, the keyboard or a mouse. The settings are in the game's PC Settings.
- Left out: DLSS, Leia SR, RenHDrum's HD rumble, the launcher and the title bar's menu.

Checked in a virtual PC (QEMU without hardware help, Mesa's software renderer, so about one frame a second; nothing shown on this PC): setup from the .iso
with a virtual controller through the setup screen, then the game by itself, full screen; stepped without a window to the main menu, the first cutscene and the tutorial level,
pictures and sound level right; the AppImage by itself, unpacked in a read-only folder with a space in its name, and with RecompLauncher's variables.
On Windows `regress.py`'s five cases pass on the same source.

Not checked: a real Linux PC, a graphics card's driver, the speed there, a real controller there, RecompLauncher itself, and an achievement unlocked in play.

## 2026-12-29: 30 seconds of nothing at the start, from a keyboard's adapter

The user: the launcher and the game "freezing for quite a while after being launched". The game's log had one picture and then 30.1 s without another, twice that
day and never before. SDL's start of the controllers took 33 s by itself, outside the game, in `SDL_DINPUT_JoystickDetect`: DirectInput asks every input device for
its name, one after another, on the calling thread, and the 8BitDo Retro 108's adapter (2dc8:520a, connected that day) let each question run into Windows' limit of
5 s, once for each of its parts. All the other devices but one (a Flydigi CD2, 37d7:6001, silent too) answered within 0.1 s.

`DecompPipeline/port/base/hid_silent.c` asks the same question first, all devices at once on threads of their own. If one has not answered in a second, SDL starts
without DirectInput (`SDL_JOYSTICK_DIRECTINPUT=0`). The game, its setup screen and the launcher use it; the launcher's window does not wait for it. With the adapter
connected: the check 1.0 s, the controllers then 0.02 s. With every device answering nothing changes.

- `CancelSynchronousIo` on a silent question holds the caller until the 5 s are over, so the threads are left; a program ended at once stays in the task list till then.
- A controller only DirectInput knows is not seen while a device is silent. SDL's environment variable `SDL_JOYSTICK_DIRECTINPUT=1` brings the old way back.
- The launcher's check had SDL's hint by a wrong name (`SDL_DIRECTINPUT_ENABLED`), so it still asked DirectInput.

The user's own run of the new build, the adapter still silent and an Apex 5 on: the longest gap there 0.65 s, not 30.1 s. Released as 1.0.1 ("v1.01").
