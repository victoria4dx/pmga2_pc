/* xb_d3d.c, pmga2's own library entries (one translation unit with it; a part of its own for the 400-line cap, as xb_d3d_th.h is Too Human's).
 * Each case label is pmga2's entry, mapped to itself in games/pmga2/xb_game.h: calls Mega Man 10's library has no case for */
/* A shader's patch block (vertex shader +0x368, pixel shader +0x28), applied as the library's SetVertexShader and SetPixelShader apply it: at the
 * block's +0x14 offset, a mask the dirty words (device + mask_at, 64 bits) are cleared by, a word whose being nonzero sets bit 56 of +0x20, then
 * a size and runs: entries skipped up to the first with a zero count, runs of {offset, count} words copied into the fetch constants (+0x480),
 * then runs of {offset, count} {and, or} pairs merged into them, the count in words */
static void pm_shader_patch(u32 dev, u32 p, u32 mask_at)
{
    u32 off = rd32(p + 0x14u), q, w, end, n, d;
    if (!off) return;
    q = p + off;
    wr32(dev + mask_at, rd32(dev + mask_at) & ~rd32(q)), wr32(dev + mask_at + 4u, rd32(dev + mask_at + 4u) & ~rd32(q + 4u));
    if (rd32(q + 8u) | rd32(q + 12u)) wr32(dev + 0x20u, rd32(dev + 0x20u) | 0x01000000u);
    w = q + 0x14u, end = w + rd32(q + 0x10u);
    while (w < end) {
        n = rd16(w + 2u), w += 4u;
        if (!n) break;
        w += 4u;
    }
    while (w < end) {
        n = rd16(w + 2u), off = rd16(w), w += 4u;
        if (!n) break;
        for (d = 0; d < n; d++) wr32(dev + 0x480u + off + 4u * d, rd32(w + 4u * d));
        w += 4u * n;
    }
    while (w < end) {
        n = rd16(w + 2u), off = rd16(w), w += 4u;
        if (!n) break;
        for (d = dev + 0x480u + off; n; n = (n - 2u) & 0xFFFFu, d += 4u, w += 8u)
            wr32(d, (rd32(d) & rd32(w)) | rd32(w + 4u));
    }
}

/* A declaration the game built itself (82301c90, kept: type word 0x100005 at +0, the element count at +0x18 and the 12-byte D3DVERTEXELEMENT9s at
 * +0x34, the layout the kit's own create writes, xb_d3d_draw.h 821cd520), taken into the kit's list when the game binds it, so decl_find knows it.
 * Again when the memory at that address holds other elements (one freed and built anew there): decl_find answers the last one added */
static void pm_decl_made(u32 g)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    XbDecl *d;
    unsigned n, k, same;
    if (!g || (rd32(g) & 0xFFFFFFu) != 0x100005u || (n = rd32(g + 0x18u)) == 0 || n > 32) return;
    AcquireSRWLockExclusive(&lock);
    d = decl_find(g);
    same = d && d->n == n;
    for (k = 0; same && k < n; k++) {
        u32 e = g + 0x34u + 12u * k;
        same = d->el[k].stream == (u16)(rd32(e) >> 16) && d->el[k].offset == (u16)rd32(e) && d->el[k].type == rd32(e + 4)
               && d->el[k].usage == (u8)(rd32(e + 8) >> 16) && d->el[k].index == (u8)(rd32(e + 8) >> 8);
    }
    if (!same) {
        if (s_decl_n >= sizeof s_decl / sizeof *s_decl) xb_stop("d3d_resources", "more than 4096 vertex declarations", g);
        d = &s_decl[s_decl_n];
        d->guest = g, d->n = n;
        for (k = 0; k < n; k++) {
            u32 e = g + 0x34u + 12u * k;
            d->el[k].stream = (u16)(rd32(e) >> 16), d->el[k].offset = (u16)rd32(e), d->el[k].type = rd32(e + 4);
            d->el[k].usage = (u8)(rd32(e + 8) >> 16), d->el[k].index = (u8)(rd32(e + 8) >> 8);
        }
        s_decl_n++;
        D3D_LOG("d3d vertex declaration %u the game made at %08x: %u elements\n", s_decl_n - 1, g, n);
        for (k = 0; k < n; k++)
            D3D_LOG("d3d   element %u: stream %u offset %u type %08x usage %u index %u\n", k, d->el[k].stream, d->el[k].offset, d->el[k].type, d->el[k].usage, d->el[k].index);
    }
    ReleaseSRWLockExclusive(&lock);
}

/* On the Direct3D thread (XB_GQ), a surface SetSurfaces names as the game's thread described it when it queued the call (xb_d3d_gq.h gq_surfaces):
 * { CB_RT_MARK, width, type << 16 | height, colour info, surface info } in the block's copy, read by SetRenderTarget and SetDepthStencilSurface as a
 * command buffer's replay reads its recorded ones (RT_MARKED). The game rewrites its tile surfaces' headers between passes */
static void pm_surface_as(TcArgs *b, u32 d)
{
    b->r[5] = 0;
    if (rd32(d) != CB_RT_MARK) return;
    b->r[5] = CB_RT_MARK, b->r[6] = rd32(d + 4u), b->r[7] = rd32(d + 8u), b->r[4] = rd32(d + 12u), b->s[7] = rd32(d + 16u);
}

static int entry_pm(u32 target, const TcArgs *a, u64 *r3)
{
    switch (target) {
    case 0x8230a058:     /* BlockUntilIdle(device): first stop 821900f8 under 820c36c8 <- 821c2580 in the start-up's loading. The body appends one packet
                          * (0x5c8, 0x20000), kicks the ring (823089c8) and spins until the device's +0x2b90 is zero, the GPU's idle. The host draws in order,
                          * so nothing is pending */
        return state_only(target, a, r3, "BlockUntilIdle (the host's draws are in order)");
    case 0x822fef08: {   /* SetSurfaces(device, block *, flags): first stop 820d4260 under 821321d8, the block {0, 8250b6e0, 0, 0, 0} on its stack. The body takes word 0
                          * as the depth surface (device +0x3220, a copy at +0x3340) and words 1..4 as render targets 0..3 (+0x3210 + 4 * index, copies at +0x3330),
                          * then rebuilds their EDRAM words. The same as SetDepthStencilSurface and four SetRenderTarget calls here, and the device's slots are
                          * written as the library writes them, since a game may read them back (Too Human did: runtime/xb_d3d.c lib_entry) */
        u32 dev = (u32)a->r[0], blk = (u32)a->r[1], k;
        TcArgs b = *a;
        u64 ignored;
        for (k = 0; k < 4; k++) {
            b.r[1] = k, b.r[2] = blk ? rd32(blk + 4u + 4u * k) : 0;
            if (t_gq_worker) pm_surface_as(&b, blk + 20u + 20u * k);   /* queued (XB_GQ): each surface as described when the call was made */
            if (dev && PM_FRONT) wr32(dev + 0x3210u + 4u * k, (u32)b.r[2]);   /* PM_FRONT, PM_BACK: xb_d3d_time.h (XB_GQ) */
            if (PM_BACK) entry_res(0x821ca348u, &b, &ignored);
        }
        b.r[1] = blk ? rd32(blk) : 0;
        if (t_gq_worker) pm_surface_as(&b, blk + 100u);
        if (dev && PM_FRONT) wr32(dev + 0x3220u, (u32)b.r[1]);
        if (PM_BACK) entry_res(0x821ca070u, &b, &ignored);
        *r3 = 0;
        return 1;
    }
    case 0x822fdea0: {   /* SetScissorRect(device, RECT *): first stop 820d41c0 under 820d4260 right after SetViewport, (0, 0, 1280, 768). The body keeps the rect at
                          * +0x32fc and, when +0x3000 says so, clips it to the viewport into the window scissor words (+0x28c4, +0x28c8). Kept in the device as
                          * the library keeps it, and given to the host (xb_gpu_scissor), which clips each draw to it while render state 200 is on */
        u32 dev = (u32)a->r[0], rc = (u32)a->r[1], k;
        if (dev && rc && PM_FRONT)
            for (k = 0; k < 4; k++) wr32(dev + 0x32fcu + 4u * k, rd32(rc + 4u * k));
        if (rc && PM_BACK) {
            static int seen[24][4], n;   /* the first 24 different rectangles, logged */
            int v[4], i;
            for (k = 0; k < 4; k++) v[k] = (int)rd32(rc + 4u * k);
            for (i = 0; i < n && memcmp(seen[i], v, sizeof v); i++) {}
            if (i == n && n < 24) memcpy(seen[n++], v, sizeof v), port_log("d3d SetScissorRect %d,%d-%d,%d (a new one, frame %u)\n", v[0], v[1], v[2], v[3], xb_frame_number());
            xb_gpu_scissor(v[0], v[1], v[2], v[3]);
        }
        *r3 = 0;
        return 1;
    }
    case 0x8230b560:     /* InvalidateGpuCache(device, base, size, flags): first stop 820d4cf8 under 820c5a08, (259cf000, 0x280000, 0), after the game wrote a block the
                          * GPU reads. The body appends the coherency packet (registers 0xa2f..0xa31: the range's base and size, then a wait) or, from another
                          * thread, queues the range at +0x2fd8. The host reads guest memory when a draw uses it: no cache to invalidate */
        return state_only(target, a, r3, "InvalidateGpuCache (the host has no GPU cache over guest memory)");
    case 0x82301a60: {   /* SetVertexShader(device, shader): first stop 820d59b0 under 82113b38. The body marks the device dirty (+0x10 |= 0x80000), stores the
                          * shader at +0x3310, clears bit 7 of +0x2b3e and applies the shader's patch block (shader +0x368, at its +0x14 offset): the dirty
                          * words cleared by its mask, then runs of {offset, count} copied into the fetch constants at +0x480 and runs of {and, or} word pairs
                          * merged into them. Done here as the body does it (the kit's draws read the fetch constants at +0x480), less the ring packet for
                          * the shader before, then bound as the kit's SetVertexShader */
        u32 dev = (u32)a->r[0], sh = (u32)a->r[1];
        if (dev && PM_FRONT) {
            if (sh) wr32(dev + 0x14u, rd32(dev + 0x14u) | 0x80000u);
            wr32(dev + 0x3310u, sh);
            wr8(dev + 0x2b3eu, rd8(dev + 0x2b3eu) & 0x7Fu);
            if (sh) pm_shader_patch(dev, sh + 0x368u, 0);
        }
        return PM_BACK ? entry_draw(0x821cd248u, a, r3) : (*r3 = 0, 1);
    }
    case 0x82301858: {   /* SetPixelShader(device, shader): first stop 820d59b0 right after SetVertexShader. The same body: the shader at +0x330c, the device
                          * dirty (+0x10 |= 0x120000, with or without a shader) and the shader's patch block at +0x28, its mask over the dirty words at +8 */
        u32 dev = (u32)a->r[0], sh = (u32)a->r[1];
        if (dev && PM_FRONT) {
            wr32(dev + 0x330cu, sh);
            wr32(dev + 0x14u, rd32(dev + 0x14u) | 0x120000u);
            if (sh) pm_shader_patch(dev, sh + 0x28u, 8u);
        }
        return PM_BACK ? entry_draw(0x821cd088u, a, r3) : (*r3 = 0, 1);
    }
    case 0x82300bf8: {   /* SetTexture(device, sampler, texture header, dirty mask): first stop 82116f00 under 82195330, (0, 82531a28, 1 << 31). The body merges the
                          * header's fetch words (+0x1c..+0x30) into the sampler's fetch constant (+24 * (0x30 + sampler), so +0x480 + 24 * sampler) under the masks below, keeping the
                          * constant's sampler bits, clamps the mip range by the device's bytes at +0x3044 and +0x305e, ORs the mask into the dirty words at +0x18
                          * and stores the header at +0x3278 + 4 * sampler; with no texture, the constant's type bits (0..1) are cleared. Done here as the body
                          * does it, less its tail (a ring packet for the texture replaced, by 8230dc18): the kit's draws read the fetch constants from the device,
                          * as Too Human's (runtime/xb_d3d_tex.h) */
        u32 dev = (u32)a->r[0], s = (u32)a->r[1], t = (u32)a->r[2], f, w0, w1, w4, w5, ws, lo, hi;
        u64 m = a->r[3];
        if (!dev) { *r3 = 0; return 1; }
        f = dev + 24u * (0x30u + s);   /* = dev + 0x480 + 24 * s: until 2026-12-05 the 0x480 was added twice, and every texture landed in the vertex constants */
        if (t) {
            u32 t20 = rd32(t + 0x20u), t2c = rd32(t + 0x2cu), t30 = rd32(t + 0x30u);
            w0 = (rd32(t + 0x1cu) & ~0x003FFC00u) | (rd32(f) & 0x003FFC00u);
            w1 = ((((t20 >> 20) + 0x200u) & 0x1000u) + (t20 & 0x1FFFFFFFu));
            w1 = (w1 & ~0x800u) | (rd32(f + 4u) & 0x800u);
            w4 = (rd32(t + 0x28u) & ~0x7FF80000u) | (rd32(f + 12u) & 0x7FF80000u);
            w5 = (t30 & 0x1FFFFE00u) + (((t30 >> 20) + 0x200u) & 0x1000u);
            w5 = (w5 & ~0x1FFu) | (rd32(f + 0x14u) & 0x1FFu);
            ws = (t2c & 0x3FCu) | (rd32(f + 0x10u) & 0xFFFFFC03u);
            lo = (t2c >> 2) & 0xFu, hi = rd8(dev + 0x3044u + s);
            if (lo > hi) hi = lo;                      /* the lowest mip, no lower than the device's */
            ws = (ws & ~0x3Cu) | ((hi << 2) & 0x3Cu);
            lo = (t2c >> 6) & 0xFu, hi = rd8(dev + 0x305eu + s);
            if (lo < hi) hi = lo;                      /* the highest, no higher */
            ws = (ws & ~0x3C0u) | ((hi << 6) & 0x3C0u);
            wr32(f + 8u, rd32(t + 0x24u));
            wr32(f, w0), wr32(f + 4u, w1), wr32(f + 12u, w4), wr32(f + 0x10u, ws), wr32(f + 0x14u, w5);
            wr32(dev + 0x18u, rd32(dev + 0x18u) | (u32)(m >> 32)), wr32(dev + 0x1cu, rd32(dev + 0x1cu) | (u32)m);
        } else
            wr32(f, rd32(f) & ~3u);
        wr32(dev + 0x3278u + 4u * s, t);
        *r3 = 0;
        return 1;
    }
    case 0x822fdf98: {   /* SetStreamSource(device, stream, buffer, offset, stride, dirty mask): first stop 82115218 under 821b1c48, (0, 8250e0d0, 0, 16, 1). The body
                          * writes the stream's fetch constant (+0x778 - 8 * stream: the buffer's address (+0x18) plus the offset as a GPU address, then its size
                          * (+0x1c) less the offset), ORs the mask into +0x18, keeps the buffer at +0x3224 + 4 * stream and the stride in words at +0x3268 + stream,
                          * and marks the shader dirty (+0x10 |= 0x80000) when that stride differs from the one at +0x2fe8 + stream. Done here as the body does it,
                          * less its ring packet for the buffer replaced (8230dc18), then kept by the kit's SetStreamSource for the draw */
        u32 dev = (u32)a->r[0], s = (u32)a->r[1], b = (u32)a->r[2], off = (u32)a->r[3], st = (u32)a->r[4] >> 2, ad;
        if (dev && s < 16 && PM_FRONT) {
            if (b) {
                ad = rd32(b + 0x18u) + off;
                wr32(dev + 0x778u - 8u * s, ((((ad >> 20) & 0xFFFu) + 0x200u) & 0x1000u) + (ad & 0x1FFFFFFFu));
                wr32(dev + 0x77cu - 8u * s, rd32(b + 0x1cu) - off);
                wr32(dev + 0x18u, rd32(dev + 0x18u) | (u32)(a->r[5] >> 32)), wr32(dev + 0x1cu, rd32(dev + 0x1cu) | (u32)a->r[5]);
            }
            wr32(dev + 0x3224u + 4u * s, b);
            wr8(dev + 0x3268u + s, (u8)st);
            if (st && st != rd8(dev + 0x2fe8u + s)) wr32(dev + 0x14u, rd32(dev + 0x14u) | 0x80000u);
        }
        return PM_BACK ? entry_res(0x821c9428u, a, r3) : (*r3 = 0, 1);
    }
    case 0x822fb450:     /* (device, wait): first stop 821b2d30 under 821b8af0 on a worker thread at the boot map's load, (0). The body appends an event packet
                          * (c0004600, 0xf: a cache flush) to the ring and, with wait 1, a wait (0x5c8, 0x20000) clearing bits 0..1 of +0x2b3f; then clears
                          * bit 2 of +0x2b3d. The host draws in order with no GPU cache: the device bytes as the body leaves them, nothing else */
        if (a->r[0]) {
            u32 dev = (u32)a->r[0];
            if ((u32)a->r[1] == 1) wr8(dev + 0x2b3fu, rd8(dev + 0x2b3fu) & 0xFCu);
            wr8(dev + 0x2b3du, rd8(dev + 0x2b3du) & 0xFBu);
        }
        return state_only(target, a, r3, "cache flush event (the host draws in order, no GPU cache)");
    case 0x822fe140:     /* SetIndices(device, index buffer): first stop 82115218 on a worker at the boot map's load, (8250f1f8). The body stores it at +0x320c
                          * after a ring packet for the one replaced (8230dc18); the slot here, then the kit's SetIndices */
        if (a->r[0] && PM_FRONT) wr32((u32)a->r[0] + 0x320cu, (u32)a->r[1]);
        return PM_BACK ? entry_draw(0x821c9548u, a, r3) : (*r3 = 0, 1);
    case 0x82301c78:     /* SetVertexDeclaration(device, declaration): first called by 820d59b0 right after SetVertexShader. The body stores it at +0x2fd0 and
                          * marks the device dirty (+0x10 |= 0x80000); done here, then bound as the kit's SetVertexDeclaration */
        if (a->r[0] && PM_FRONT) {
            wr32((u32)a->r[0] + 0x2fd0u, (u32)a->r[1]);
            wr32((u32)a->r[0] + 0x14u, rd32((u32)a->r[0] + 0x14u) | 0x80000u);
        }
        if (!PM_BACK) { *r3 = 0; return 1; }
        pm_decl_made((u32)a->r[1]);
        return entry_draw(0x821cd418u, a, r3);
    }
    return 0;
}
