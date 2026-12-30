/* What the kit knows of this game by address. Each game has its own folder, chosen by gen_xbox.py --game.
 * pmga2 (title 4E4D086A, Game.exe, XDK build 21256): the Direct3D cut and the state rows from the review in the
 * project's port/BOUNDARY_REVIEW.md (2026-12-05). */
#ifndef XB_GAME_H
#define XB_GAME_H
#define XB_GAME_NAME "pmga2"
/* A start by a double click, and --prepare from the player's own copy (xb_start.c, xb_setup.c): the program's entry, its default.xex's title ID and the
 * SHA-1 of the code image this port was translated from (decomp/image.json loaded_sha1); and how many files a whole copy holds beside default.xex and
 * $SystemUpdate, and their size */
#define XB_START_ENTRY "822f7078"
#define XB_START_TITLE_ID 0x4E4D086Au
#define XB_START_IMAGE_SHA1 "6400ed043200ab8cbf30c56011acdeb9dd358f7a"
#define XB_START_FILES 3456
#define XB_START_BYTES 4370832535ull
#define XB_START_NAME L"PAC-MAN and the Ghostly Adventures 2"
#define XB_START_LAUNCHER L"pmga2_Launcher.exe"
#define XB_SETTINGS_TEXT 1   /* xb_settings_text.h: --prepare writes every setting out */
/* What RecompLauncher knows the port as, and its version (xb_achieve.c; scripts/build_release.py checks it against the release's) */
#define XB_ACHIEVE_GAME "pmga2_pc"
#define XB_ACHIEVE_VERSION "1.0.1"
/* The game's own XAudio2 (statically linked, 82320cd0..82358518, run as guest code) drives the console's XMA decoder through its registers: first fault a
 * write of 7fea1804 in 8232de18 under 82320cd0 on the audio thread 823544b8. As for Too Human, the registers are plain memory with the kit's decoder behind
 * them (xb_xma_hw.c): silent without xma_decoder.dll */
#define XB_XMA_WINDOW 1
/* Its XAudio2 keeps a copy of each context (0x60 bytes in a context set: { count, flags, copies }, the context's address at +0x40). Each audio frame
 * 8232de18 (on the driver client's thread, under 82320cd0) copies each busy context's first 16 bytes into the copy and locks it (register 0x1A40);
 * the voices are worked from the copies on another thread, and 8232df88 (r3 the set, from 82329e88) writes the changed 16-byte parts back and kicks
 * (0x1940). Found 2026-12-07 from the title music: decoded while locked, a given-back buffer came back valid (xb_xma_hw.c) */
#define XB_XMA_LOCK_FN 0x8232de18u
#define XB_XMA_KICK_FN 0x8232df88u
#define XB_XMA_SET_STRIDE 0x60u
#define XB_XMA_SET_CONTEXT 0x40u
/* It reads the context array's address (register 0x1800, 8232d590 into 8287d908) before its first XMACreateContext and works out each context's index
 * from it: the kit makes the array at the start (2026-12-07; made at the first create, it read 0 and every index was 15360) */
#define XB_XMA_ARRAY_AT_START 1
/* Its post-process copies take texture headers from a ring of about 3,500 at 82532820, a few dozen memory bases among them: host textures by base
 * (runtime/xb_d3d.c host_tex_as) */
#define XB_TEX_KEY_BASE 1
/* Its draws read the device's fetch constants (+0x480) and shader constants (+16 * (120 + n) vertex, +16 * (376 + n) pixel), which its setters
 * (kept.json 82301620..823017d0, SetTexture, SetStreamSource) write: without this every draw had no textures and all-zero constants, and the
 * frame was black (2026-12-05) */
#define XB_DEV_DRAWS 0x82305eb8u, 0x823062d0u
/* The device's depth-control word (RB_DEPTHCONTROL: bit 1 z enable, bit 2 z write, bits 4-6 the comparison) at the same place as Too Human's, kept by
 * the library's setters 822fc300 (render state 40, its copy at +0x3014; the bit only with a depth surface at +0x3220), 822fc370 (44, the comparison
 * unchanged) and 822fc340 (48). The dirty word is the 64-bit one at +0x10: all three set 0x800, 40 and 44 also 0x20000. The game draws its world with
 * reversed depth: viewport range 1..0, depth cleared to 0, comparison greater (4). Without the word the kit mirrored the comparison (less) against the
 * clear's 0 and every world draw failed: gameplay and its cutscenes were black but for the HUD (2026-12-05) */
#define XB_DEV_DEPTHCONTROL 0x2934u
#define XB_DEV_ZENABLE 0x3014u
#define XB_DEV_DIRTY_DEPTH 0x800u
#define XB_DEV_DIRTY_DEPTH64 0x20000u
/* Its frame's last pass needs the console's on-chip render memory (xb_d3d_edram.h): the HUD's target 82787878 (base 768) covers the tiles the scene's
 * 8250b6e0 left the finished picture in, is cleared for depth and stencil only (flags 0x300), and has the HUD drawn over that picture before the
 * resolve to the front buffer. With a host texture of its own the HUD went over black and gameplay showed nothing else (2026-12-05). XB_EDRAM=0 turns
 * the model off */
#define XB_EDRAM_DEFAULT 1
/* Its deferred lighting reads the scene's depth: each frame it resolves the depth surface 82787938 (flags 4, both tiles) into 82531a28, which the
 * position pass f28dacca samples (1 - z, the depth being reversed) for the ambient occlusion and the composite f299c1e1 writes back as its depth;
 * the shadow maps (1024x1024) are depth resolves too. Without the copy every pixel read as the far plane: gameplay was one flat fog colour, light
 * blue, with only the HUD and the particles over it (2026-12-05). XB_DEPTH_RESOLVE=0 turns the copy off (xb_gpu.c xb_depth_resolve_on) */
#define XB_DEPTH_RESOLVE_DEFAULT 1
/* Its full-screen passes are quads from -0.5 to w - 0.5 through the viewport (the viewport setter 822fe508 writes offset x + w / 2, no half-pixel
 * term): the console's pixel centres at whole numbers. Drawn with the host's centres at halves, each pass missed its last column and row (stale
 * texels down the right edge and along the bottom of gameplay) and sampled half a texel off, which the bloom's 160x96 level turned into a bright
 * line near the right edge (2026-12-05). XB_HALF_PIXEL=0 turns the shift off (xb_gpu_bind.h half_pixel_on) */
#define XB_HALF_PIXEL_DEFAULT 1
/* Its world steps a fixed time each frame, the word at 824d330c in ticks of 1/600 s: 20, one frame at 30 a second (the device's interval 2). The main
 * loop (82181a08) hands it to each frame's update (822efa30 under 822f0220), and the engine's clocks add it (82183900: time += ticks * (1/600) * speed;
 * the shader constant veTimeElapsed follows). Measured: it steps 1/30 s a frame whatever the frame rate, so a kit pacing one blank a Swap ran the game
 * twice as fast. The kit's Game frame rate option (xb_main.c frame_rate) writes the time each frame took there: 10 at 60 a second, 5 at 120, at most
 * 20 (a slower frame steps as the console's did) (2026-12-06) */
#define XB_FRAME_TICKS_VAR 0x824d330cu
#define XB_FRAME_TICKS_HZ 600u
/* And a frame's length in seconds, a double constant in its data (1/29.97 s, read nowhere else): each shown frame's end (82118968 in the main loop
 * 82181a08) turns it into ticks (x600, truncated: 20) and hands them to 820ee6c0, whose 820c38d0 adds them to the clock at 8252ffe0 that the UI's
 * animations run on. So the menus' animations, the "Saving..." icon and the pop-ins in play stepped 1/30 s a frame at any rate: 8 times their
 * speed at 240 a second (the user, 2026-12-09). Found with XB_SNAPMEM at 120 a second on the fixed clock (8252ffe0 gaining 20 a frame while the
 * step word was 5) and XB_DATABP on it. The kit writes the frame's own length there with the step (xb_main.c frame_step); XB_FRAME_SECONDS=0 not.
 * The main loop's other frame end (820ee6c0 with the step it read when it started) is games/pmga2/xb_native_pm.c's */
#define XB_FRAME_SECONDS_VAR 0x824d1980u
/* The unlimited rate with one step for every frame, paced (xb_main.c even_step_pace; XB_EVEN_STEP=0 the frame's own time): the plaza's World Map
 * prompt shows only at a constant step (docs/proofs/2026-12-09-x360-even-step.md) */
#define XB_EVEN_STEP_DEFAULT 1
/* Its main menu's load races at fast frames: run fast there and the world map, much later, kept the hub's daylight sky and lighting instead of
 * its starfield, with the level screen's "B World Map" prompt stuck in the corner (the user's 32:9 shot, 2026-12-07). Found by runs driven by
 * their pictures, each stretch's rate set apart (scratch l3/drive.py, xb_main.c's live "ticks" line): the step's size is not it (2, 4, 5 and 4/6
 * in turn right at 120 a second, 5 right at 450), nor the move to the map, the hub's load, the boot's notice or "Checking content..." (each
 * uncapped alone: right, or 30 there and broken still). The fade from the menu's loading screen into the menu is: 30 there and uncapped
 * elsewhere right 2 of 2 (30 on every black screen, 4 of 4); uncapped throughout broke 5 of 6, and at most 120 still 2 of 5. Good and broken
 * runs at 120 show the same screens at the same frames, so it is the timing of the game's threads, not its arithmetic (the broken runs' globals
 * differ in the render passes' pool, 827c59e8 on, not in progress). The menu's load opens a loading tip's package first, a different one each
 * time (B5CCFA918245AEBC.loc, 3CA0E94E3D0CF739.loc), so no one file marks it: the kit holds the original rate and step through every load and
 * 3 s after it (xb_main.c xb_hold_begin, xb_flow.c; XB_HOLD_RATE=0 not), loading screens being outside the frame-rate target anyway, and the
 * unlimited rate is not capped (it was at 120, XB_FRAME_TICKS_MIN 5, before this was found).
 * Only loads that start with a loading screen's file: a loading tip's package (.loc) or the boot's configuration (.cfg). The levels stream a .str
 * package every few seconds in play (level 2: 40 in four minutes), and held each one locked play to 30 for 3 s and more, so the unlimited rate
 * jumped between 30 and the free rate (the user, 2026-12-08) */
#define XB_HOLD_LOADS ".loc .cfg"
/* Its attract demos replay recorded input one sample a frame (a script's InputRecorder, "RecordedInput_N" in the .gam), not a time: at 120 a second a
 * 30.5 s demo ended after 8 s with Pac-Man short of his path. Play steps by time and is right at every rate (a 3 s walk in the plaza covers the same
 * ground at 30 and 120). Each demo cycle opens this file first (the attract's shared level; play never opened it in the runs to the plaza), and a
 * button ends a demo, so the kit steps the original 1/30 s from its opening until a pad is touched (xb_main.c xb_attract_begin, xb_flow.c) (2026-12-06) */
#define XB_ATTRACT_FILE "4AF70AE532BFC8EA.loc"
/* From 2026-12-10 to 2026-12-23 the hold was off and the recording stepped by time instead (xb_native_pm.c fn_8226fbf8, XB_DEMO_TIME). The recording
 * then lasted the right time at any rate, but it holds only the pad, no places: the same presses over shorter physics steps land the characters
 * a little elsewhere each time, and they left their paths (the user, 2026-12-23). Only the step it was recorded at replays it, so the hold is
 * back; XB_ATTRACT_HOLD=0 is the free rate */
/* Its cameras' angles: 820dfff0(fov in f1, f2, camera r3, r4, horizontal out r5, vertical out r6) keeps the horizontal angle for any shape wider
 * than square (the 1.0 at 82000d30) and takes the vertical from the aspect (820d7750, the 16:9 display over the 1280x720 back buffer: 1); its two
 * callers (821254a8, 8215b808) build the projection from them (820db840). The kit widens a world camera's angles after it by the frame's shape
 * and the Field of view option (xb_call.c, xb_gpu_bind.h xb_gpu_view_angles; XB_VIEW_IN_GAME=0 scales in the shaders instead), so the game's
 * own culling and sun shadow cascades follow the wider view; the shaders' camera scaling leaves the cascades fitted to the 16:9 view, and the
 * floor beyond its edges is shaded differently. 820db7d0(projection r3, horizontal out r4, vertical out r5) reads the angles back
 * (for 8215b808, which rebuilds its projection through 820dfff0 each frame, and 820dff88): the kit gives back the game's own there, or the view
 * widened every frame. World cameras have 0x40 in their flag word (the camera's first; 8215b808's, 70 degrees, flags 0x44); the UI's (821254a8
 * under 821a18e0, a square 75, flags 4) are left alone. The HUD (hearts and ghosts) is a scene of its own (82864d80) drawn through the main scene
 * camera (8224b148 builds it, 75 degrees, flags 0x40, so it is widened too); the scene's root matrix is a uniform scale, 2 over the distance that
 * 821f35a8(width f1 1280, r3, planes r4) works out each frame from that camera's side plane (planes + 0x20: its normal's sine, the sine of the half
 * angle; the distance goes with 1 over its tangent; called from 821f3660 and 8221b9e0), so a wider camera gave a bigger HUD (twice at 32:9: the
 * hearts too tall and off the top). The kit scales that distance back to what the game's own angle gives (XB_HUD_FIT_FN, xb_gpu_bind.h
 * xb_gpu_view_unwiden) (2026-12-06) */
#define XB_FOV_FN 0x820dfff0u
#define XB_FOV_READ 0x820db7d0u
#define XB_CAM_WORLD_BIT 0x40u
#define XB_HUD_FIT_FN 0x821f35a8u
/* That HUD scene's draws (and the menus', the pause dim's, the cutscene bars'): vertex shader f40239b2, its position attribute 1 in fixed point times
 * c0.x, then the matrix c1..c4. In a wider frame the kit stretches its plain pieces at the 16:9 canvas's edge to the frame's and clips the rest to the
 * canvas (xb_gpu_bind.h hud_fit), so what the game parks off the 16:9 screen stays out of view (the user's 32:9 shots, 2026-12-07) */
#define XB_HUD_VS 0xf40239b2u
#define XB_HUD_POS_ATTR 1u
#define XB_HUD_FIXED 0u
#define XB_HUD_MAT 1u
/* Which UI scene a piece belongs to: the UI tree's node draw 821e1638 (r3 the node) recurses from each scene's root node; the root's +4 is its
 * scene object, whose name is inline at +8: "DG_HUD009" the gameplay HUD (hearts, ghosts, pellet and fruit boxes, the RB Pac-Man),
 * "DG_Proxy_Pause259" the pause overlay, "DG_MM_MainMenu627" the main menu (XB_HUD_LOG with XB_HUD_LOG_NODE=821e1638, 2026-12-07). The kit's
 * HUD option (off) leaves out every piece drawn under a scene named DG_HUD* (xb_gpu_bind.h hud_fit) */
#define XB_HUD_NODE_FN 0x821e1638u
#define XB_HUD_NODE_OWNER 4u
#define XB_HUD_OWNER_NAME 8u
#define XB_HUD_SCENE "DG_HUD"
/* The gameplay HUD's particles (the yellow ring and stars on the pellet, ghost and lives boxes when one is eaten): a particle system under a node
 * of the HUD's scene, drawn by 820b3b98 with the world particles' vertex shader fc00efe9, not XB_HUD_VS; its position attribute, fixed point and
 * matrix are laid out as that one's. Only those drawn under XB_HUD_SCENE are HUD pieces. In the edges layout the box moved to the frame's edge and
 * its ring and stars stayed where the box is at 16:9 (the user, 2026-12-12) */
#define XB_HUD_FX_VS 0xfc00efe9u
/* The cutscenes' dialogue ("DG_Subtitles139": the box, a nine-slice under one node, and the speaker's portrait beside it at the left) is laid out
 * as a whole in the edges HUD layout: at 32:9 the box's side slices and the portrait went to the frame's edges while the box stayed in the middle
 * (the user, 2026-12-07). Other scenes are moved by element: every piece of one node together (xb_gpu_bind.h hud_group_extent) */
#define XB_HUD_WHOLE "DG_Subtitles"
/* Where a world point is on the screen: 8221b9e0(camera r3, point r4, out r5, limit to the screen r6, through the projection r7) for the script's
 * "entity screen value" (822e7a00). With r7 set it projects through 8217c1a8 and answers x at +0 and y at +8 in the HUD's 1280x720 units,
 * limited to +-640 with r6. The flying levels' crosshairs are placed by it every frame (the user, 2026-12-12: in Spiral Chopper and Cyli Skies
 * the crosshair jumped from the 16:9 edge to the 32:9 edge) */
#define XB_SCREEN_FN 0x8221b9e0u
/* The matrix 8217c1a8 projects that point with, from the camera: four registers, x y z 1 times them; their fourth numbers give the point's distance
 * (3D output: what stands on the point takes its distance, runtime/xb_gpu_eyehud.h) */
#define XB_SCREEN_MATRIX 0x1b0u
/* UI templates pinned to a world point, by the start of the name of a piece's template (the innermost node's +10, its name inline at +8):
 * the flying levels' two crosshairs (Crosshairs_Far and its near one, scene DG_CF_HUD*), the aiming reticles, the button over an object */
#define XB_HUD_NODE_TEMPLATE 0x10u
#define XB_HUD_WORLD "TP_CF_Crosshairs,TP_PacForm_Reticle,TP_Reticle,TP_InteractButtonIcon"
/* those of them that aim: in 3D output they lie at their point's distance; the others are read, and lie at the screen (runtime/xb_gpu_eyehud.h) */
#define XB_HUD_AIM "TP_CF_Crosshairs,TP_PacForm_Reticle,TP_Reticle"
/* Native HDR (the user, 2026-12-07): the game lights in display space into 8_8_8_8 targets and never tone-maps. The composite f299c1e1 writes
 * 2 x albedo x light, the sun faf41f5e adds onto it, the sky, depth of field, bloom (whose mask is the colour over 1, kept in alpha) and FXAA
 * follow, all cut at 1. With HDR output on, the kit keeps those draws' colour past 1 and the base's frame is FP16 (xb_gpu.c target_clamp_mode);
 * the G-buffer and the HUD and menus (XB_HUD_VS) stay cut at 1. The HUD and menus draw over min(scene, 1) and the light over 1 waits in the
 * kit's high-brightness buffer (xb_gpu_hb.h) */
#define XB_HDR_NATIVE 1
/* Its shader edits under native HDR (the user, 2026-12-07: "whichever other measures are necessary to ensure that native peak highlights can reach
 * significantly higher nit levels"), each { pixel shader, text as built, text drawn instead } (xb_gpu_hb.h make_hdr):
 * - the bloom's vertical blur f98719c6 weights its taps to twice their mean (0.125 over weights that sum to 16) and saturates: the glow the game
 *   asks for is twice the bright picture, cut at 1 by that saturate and the 8-bit target. The saturate goes (alpha, the glow's mask, is still cut
 *   at 1 by the target's mode), so the glow of light over 1 is light over 1.
 * - the composite f299c1e1 adds the emissive layer (the G-buffer's third target, 8-bit, so at most 1) onto the lit albedo: it is added twice
 *   (1 more of r1), the glowing things' light at twice the code value, about 4.6 times as bright. The alpha written before it, the bloom's mask, is
 *   left as the game made it, so glows don't grow */
#define XB_HDR_EDITS \
    {0xf98719c6u, "saturate(xm(r0.xyzw, float4(3.0, 2.0, 0.125, 4.0).zzzz))", "xm(r0.xyzw, float4(3.0, 2.0, 0.125, 4.0).zzzz)"}, \
    {0xf299c1e1u, "{ float4 vr = max(r0.xyzw, r0.xyzw); oC0.xyzw = vr.xyzw; }", "{ oC0 = float4(r0.xyz + r1.xyz * 1.0, r0.w); }"}
/* Its shadow filters: the sun's (faf41f5e) and the characters' (fba464be), nine taps at whole-texel offsets with the texture weights; the kit's
 * Shadow softness option spreads them (xb_gpu_bind.h shadow_soft) */
#define XB_SHADOW_PS 0xfaf41f5eu, 0xfba464beu
/* 3D output (runtime/xb_gpu_stereo.h; the user, 2026-12-07): this game's camera draws through veLocalToProjection (every perspective vertex shader,
 * 472 of 473), its passes that turn pixels back into points through veViewportToCamera (48 pixel shaders) and points into pixels through
 * veScreenProjection (58): the kit's second eye and its fixes take all of them, so the Display menu's 3D entries are on for this game */
#define XB_STEREO 1
/* Its depth of field: the pass f25997a1 blends each pixel from the sharp picture (tex0 at r0.xy, r1) to the blurred taps by a focus factor from the
 * depth (r0.x). The kit's Depth of field option, off, draws it with the factor 0: the blend's last instruction made the sharp picture (xb_gpu_draw.h
 * make_host), so the pass still writes its target and later passes read the same picture they would (2026-12-06) */
#define XB_DOF_PS 0xf25997a1u
#define XB_DOF_BLEND "{ float4 vr = xm(r0.xxxx, r2.xyzz) + r1.xyzz; oC0.xyz = vr.xyz; }"
#define XB_DOF_SHARP "{ oC0.xyz = r1.xyz; }"
/* Its anti-aliasing: the pass fbb51b89 (vertex shader f3e9717d) is FXAA over the finished picture (tex0, the pixel at i2.xy, its luma in alpha), its
 * last instruction choosing between two blends of four taps along the edge. The kit's FXAA option, off, draws it with that instruction the pixel's own
 * colour, in the same channels (xb_gpu_draw.h make_sharp); its early-out for flat areas is kept as it was (2026-12-06) */
#define XB_FXAA_PS 0xfbb51b89u
#define XB_FXAA_BLEND "{ float4 vr = float4((r0.xxxx.x == 0.0) ? r2.zyxx.x : r1.zyxx.x, (r0.xxxx.y == 0.0) ? r2.zyxx.y : r1.zyxx.y, (r0.xxxx.z == 0.0) ? r2.zyxx.z : r1.zyxx.z, (r0.xxxx.w == 0.0) ? r2.zyxx.w : r1.zyxx.w); oC0.xyzw = vr.xyzw; }"
#define XB_FXAA_SHARP "{ float4 t = xb_tg(tex0.Sample(smp0, p.i2.xy), 0u); oC0 = float4(t.xyz, t.z); }"
/* Its bloom: a bright pass (f518b7ee) into the scratch target, two steps down to 160x96 (f8c754af, f81f7224), the vertical blur (f98719c6), then
 * f2a4a653 (vertex shader f2af938a) draws that glow over the scene with source alpha / inverse source alpha, the glow's alpha its mask. The kit's
 * Bloom option, off, draws it with alpha 0 (xb_gpu_draw.h make_sharp): the blend leaves the scene as it was. The alpha it writes is read by no
 * later pass (f14a46ac takes only the colour and makes FXAA's luma from it). The user, 2026-12-07: "Add an option to disable bloom" */
#define XB_BLOOM_PS 0xf2a4a653u
#define XB_BLOOM_BLEND "{ float4 vr = max(r0.xyzw, r0.xyzw); oC0.xyzw = vr.xyzw; }"
#define XB_BLOOM_SHARP "{ oC0 = float4(r0.xyz, 0); }"
/* The Bloom strength option (25, 50, 75%): the same pass with its mask times the share (%s), the scene moved that far towards the glow (make_part) */
#define XB_BLOOM_PART "{ oC0 = float4(r0.xyz, r0.w * %s); }"
#define XB_GQ_DEFAULT 1   /* the Direct3D layer on a thread of its own (runtime/xb_d3d_gq.h) unless XB_GQ=0. The user, 2026-12-09: "Turn it on"
                           * (docs/proofs/2026-12-09-x360-d3d-thread.md) */
#define XB_RS_ROWS 0x824D4F90u   /* the library's render state rows (101, get/set/default): xb_state.c */
#define XB_SS_ROWS 0x824D5450u   /* and its sampler state rows (20) */
/* This game's Direct3D entries to the kit's names for them: { this game's entry, the kit's label }, the label Mega Man 10's address
 * (the case labels of xb_d3d_res.h and xb_d3d_draw.h) or this game's own (xb_d3d_pm.h). A library_entry stop adds one. The game builds
 * its shaders, declarations and texture headers itself with the library's helpers, translated as game code (kept.json) */
#define XB_LIB_CALLS \
    {0x822fb818u, 0x821c6c50u}, /* Direct3D_CreateDevice(0, 1, 0, 1, D3DPRESENT_PARAMETERS *, D3DDevice **): first stop 821a6be8 under 822f0220, the block on its stack at +0xa0, the device into 82513ba8 */ \
    {0x8230a058u, 0x8230a058u}, /* BlockUntilIdle(device): first stop 821900f8 under 820c36c8; its own case */ \
    {0x822fef08u, 0x822fef08u}, /* SetSurfaces(device, {depth, target 0..3} *, flags): first stop 820d4260; its own case, the kit's SetRenderTarget and SetDepthStencilSurface */ \
    {0x822fe770u, 0x821c9bf0u}, /* SetViewport(device, D3DVIEWPORT9 *): first stop 820d4110 under 820d4260; the body converts {x, y, w, h} to floats with the z range for 822fe508 */ \
    {0x822fdea0u, 0x822fdea0u}, /* SetScissorRect(device, RECT *): first stop 820d41c0; its own case */ \
    {0x82303660u, 0x82765b00u}, /* Clear(device, count, rects, flags, D3DCOLOR, z in f1, stencil in r9): first stop 82114f20 under 821321d8, (0, 0, 0xf, 0); the colour unpacked to a vector (vupkd3d128) for 82303528 */ \
    {0x823082d0u, 0x821d24b0u}, /* Resolve(device, flags, source rect, destination texture, point, level, slice, colour *, z, stencil): first stop 820d42f0 under 821321d8, (0, 0, 8250b678): the frame's target into the front buffer texture */ \
    {0x822fb4e8u, 0x821c6920u}, /* (device): every binding back to none, first stop 820d42f0 right after Resolve: render targets to the device's own (+0x3b84), the depth (+0x3b7c), the shaders, declaration, 16 samplers and streams */ \
    {0x823046a8u, 0x821ce2e8u}, /* (device): loads r4 = 0 and joins 823041f0, the ring packets before Swap: first stop 82118968 under 821321d8 */ \
    {0x823046b0u, 0x821ce2f0u}, /* Swap(device, front buffer texture, ...): 82118968 right after, the header 8250b678 + 0x34 * [82513bb8]; copies the fetch constant at +0x1c and queues it for scan-out */ \
    {0x8230b560u, 0x8230b560u}, /* InvalidateGpuCache(device, base, size, flags): first stop 820d4cf8; its own case */ \
    {0x823051c0u, 0x82761f00u}, /* BeginTiling(device, flags, count, rects, colour *, z in f1, stencil): first stop 821175a0 under 8214f368 at frame 2, (1, 2 tiles, 82787974); the count at +0x3344, the rects copied to +0x3348 */ \
    {0x82305050u, 0x82761d90u}, /* SetPredication(device, tile mask): first stop 820d69f0 under 820d6c40 with 3, both tiles; the mask at +0x331c and one packet (c0006000, mask) */ \
    {0x82305530u, 0x821d0708u}, /* EndTiling(device, flags, rects, destination texture, colour *, z, stencil): first stop 820d6c40 after the tiles' SetPredication and Resolve, all zero; reads the tiles at +0x3344 */ \
    {0x82301a60u, 0x82301a60u}, /* SetVertexShader(device, shader): first stop 820d59b0 under 82113b38; the shader at +0x3310 and its fetch patches into +0x480; its own case */ \
    {0x82301858u, 0x82301858u}, /* SetPixelShader(device, shader): first stop 820d59b0 right after SetVertexShader; the shader at +0x330c; its own case */ \
    {0x82300bf8u, 0x82300bf8u}, /* SetTexture(device, sampler, header, dirty mask): first stop 82116f00 under 82195330; the fetch constant at +0x480 + 24 * (0x30 + sampler); its own case */ \
    {0x822fdf98u, 0x822fdf98u}, /* SetStreamSource(device, stream, buffer, offset, stride, dirty mask): first stop 82115218 under 821b1c48; the fetch constant at +0x778 - 8 * stream; its own case */ \
    {0x82305eb8u, 0x821d18f0u}, /* DrawVertices(device, primitive type, first vertex, vertex count): first stop 82115218 under 821b1c48, a quad list (0xd) of 4 from 0; the body flushes the dirty constants (82311270) and fetches first */ \
    {0x82301c78u, 0x82301c78u}, /* SetVertexDeclaration(device, declaration): called by 820d59b0 right after SetVertexShader; stores at +0x2fd0; its own case */ \
    {0x822fb450u, 0x822fb450u}, /* (device, wait): a cache flush event to the ring, first stop 821b2d30 on a worker at the boot map's load; its own case */ \
    {0x822fe140u, 0x822fe140u}, /* SetIndices(device, index buffer): first stop 82115218 on a worker at the boot map's load; stores at +0x320c; its own case */ \
    {0x823062d0u, 0x829fcfc0u}, /* DrawIndexedVertices(device, primitive type, base vertex, start index, index count): first stop 82115218 on a worker at the boot map's load, a triangle list of 12 */ \
    {0x82301e00u, 0x82758c98u}, /* SetShaderGPRAllocation(device, flags, vertex count, pixel count): first stop 820d56e0 on a worker at the boot map's load, (0, 0x10, 0x70); Too Human's case */ \
    {0, 0}
#define XB_SECTIONS {0, 0, 0}   /* none named yet (XexGetModuleSection stops name them) */
#define XB_TLS_RAW 0u            /* the image has no thread-local data (image.json tls: 0 bytes) */
#define XB_TLS_SIZE 0u
/* The game's own say on a pad once a frame: its triggers in, the buttons to press beside what is held out (xb_triggers_pm.c: shooting with them) */
unsigned xb_game_pad(unsigned user, unsigned lt, unsigned rt);
#define XB_GAME_PAD xb_game_pad
#endif
