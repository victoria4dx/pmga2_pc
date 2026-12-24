/* xb_gpu_draw.h, the vertex ring (one translation unit with xb_gpu.c; here for the 400-line cap).
 *
 * XB_VB_RING (on unless 0): a draw whose vertices are not kept between draws (gpu_draw's keep 0: the quad lists and fans draw_vertices turns
 * into triangles, the UI's and the effects' sprites) has its vertices written into one large dynamic vertex buffer with a no-overwrite map, each
 * at the next free offset, and bound there; only when the ring is full is it mapped with a discard and begun again. Before, each such draw made
 * an immutable buffer of its own and let it go after the draw: CreateBuffer was three quarters of gpu_draw's time, 0.28 ms of a 12.3 ms
 * draw-thread frame in pmga2's Gotta Bounce at 7680x2160 (XB_PROF, 2026-12-08). Indexed draws (XB_VTX_UNIQUE) and draws larger than a quarter of
 * the ring keep the old way. 0: the old way for every draw.
 *
 * The proof is XB_DRAW_AB (xb_gpu_ab.h): its old path draws from an immutable buffer made of the same vertices, as before, at offset 0, and
 * compares every byte of every target with the play path's ring draw. XB_SET_FILTER_CHECK compares the bound offset too.
 * Nearest existing: xb_gpu_ring.h, the constant ring - constant buffers only (bound with *SetConstantBuffers1's offsets), this binds a vertex
 * buffer at an offset */

#define VB_RING_BYTES (16u << 20)
static ID3D11Buffer *s_vbring;
static UINT s_vbring_at = VB_RING_BYTES;   /* full: the first put maps with a discard */
static UINT s_vb_off;   /* draw_bind(0, ...) binds the vertex buffer at this byte offset: the ring's block for this draw, 0 otherwise */
static LONG64 s_vbring_puts, s_vbring_wraps, s_vbring_ab;   /* s_vbring_ab: ring draws XB_DRAW_AB compared */

static int vb_ring_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("XB_VB_RING");
        D3D11_BUFFER_DESC bd;
        HRESULT h;
        on = 0;
        if (e && e[0] == '0' && !e[1]) {
            port_log("d3d vertex ring (XB_VB_RING) off: a buffer made for each unkept draw, as before\n");
            return on;
        }
        memset(&bd, 0, sizeof bd);
        bd.ByteWidth = VB_RING_BYTES;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(h = ID3D11Device_CreateBuffer(s_dev, &bd, 0, &s_vbring))) {
            s_vbring = 0;
            port_log("d3d vertex ring (XB_VB_RING) off: no %u MB dynamic vertex buffer (%08lx); a buffer made for each unkept draw, as before\n", VB_RING_BYTES >> 20, (unsigned long)h);
            return on;
        }
        on = 1;
        port_log("d3d vertex ring (XB_VB_RING) on: %u MB, the vertices of draws not kept written with no-overwrite maps and bound at their offsets\n", VB_RING_BYTES >> 20);
    }
    return on;
}

/* bytes of v into the ring: the ring, its offset in *off; 0 when the ring is off, the block too large or the map refused (then the old way) */
static ID3D11Buffer *vb_ring_put(const void *v, UINT bytes, UINT *off)
{
    D3D11_MAPPED_SUBRESOURCE m;
    D3D11_MAP how = D3D11_MAP_WRITE_NO_OVERWRITE;
    if (!bytes || bytes > VB_RING_BYTES / 4u || !vb_ring_on()) return 0;
    if (s_vbring_at + bytes > VB_RING_BYTES) er_join("the vertex ring is full"), s_vbring_at = 0, how = D3D11_MAP_WRITE_DISCARD, s_vbring_wraps++;   /* new memory: the GPU may still read the old */
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_vbring, 0, how, 0, &m))) {
        s_vbring_at = VB_RING_BYTES;   /* the next put begins again with a discard */
        return 0;
    }
    memcpy((char *)m.pData + s_vbring_at, v, bytes);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_vbring, 0);
    *off = s_vbring_at;
    s_vbring_at = (s_vbring_at + bytes + 255u) & ~255u;
    if (!(++s_vbring_puts & 0x3fff))
        port_log("d3d vertex ring (XB_VB_RING): %lld draws' vertices written, %lld wraps, %lld of the draws compared by XB_DRAW_AB\n", s_vbring_puts, s_vbring_wraps, s_vbring_ab);
    return s_vbring;
}

/* An immutable buffer of n bytes at v, as gpu_draw made one for every unkept draw before XB_VB_RING (XB_DRAW_AB's old path), or 0 */
static ID3D11Buffer *vb_made(const void *v, UINT n)
{
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA sr;
    ID3D11Buffer *b = 0;
    memset(&bd, 0, sizeof bd);
    bd.ByteWidth = n;
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    sr.pSysMem = v;
    sr.SysMemPitch = sr.SysMemSlicePitch = 0;
    if (FAILED(ID3D11Device_CreateBuffer(s_dev, &bd, &sr, &b))) b = 0;
    return b;
}
