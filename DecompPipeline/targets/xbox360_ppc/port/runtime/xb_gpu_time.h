/* xb_gpu.c, XB_GPU_TIME=1 (a diagnostic, off unless set): the host GPU's time for each shown frame, from timestamp queries around it (one
 * translation unit with xb_gpu.c; here for the 400-line cap). The "d3d frames" line then gives the mean and the longest of the last 5 s, so a
 * slow scene says whether the GPU or the CPU sets the rate (the user's 7680x2160, 2026-12-08: GPU use under 40%).
 * Nearest existing: port/base/draw_split.c (PG_DRAW_SPLIT) - the same queries for the base's native frame loop, which this kit does not use */
#define GT_RING 8u
static struct { ID3D11Query *dis, *t0, *t1; int state; } s_gt[GT_RING];   /* state: 0 free, 1 open, 2 ended */
static unsigned s_gt_at;
static double s_gt_sum, s_gt_most;
static unsigned s_gt_n;

static int gpu_time_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("XB_GPU_TIME"); on = e && e[0] == '1'; }
    return on;
}

static void gpu_time_collect(void)   /* every ended frame whose data has come, without waiting */
{
    unsigned i;
    for (i = 0; i < GT_RING; i++) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d;
        UINT64 a, b;
        if (s_gt[i].state != 2) continue;
        if (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gt[i].dis, &d, sizeof d, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        if (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gt[i].t0, &a, sizeof a, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        if (ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_gt[i].t1, &b, sizeof b, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
        s_gt[i].state = 0;
        if (d.Disjoint || !d.Frequency || b < a) continue;
        {
            double ms = (double)(b - a) * 1000.0 / (double)d.Frequency;
            s_gt_sum += ms, s_gt_n++;
            if (ms > s_gt_most) s_gt_most = ms;
        }
    }
}

static void gpu_time_frame(void)   /* at the end of a shown frame: that frame's queries ended, the next frame's begun */
{
    D3D11_QUERY_DESC q;
    unsigned k;
    if (!gpu_time_on()) return;
    k = s_gt_at % GT_RING;
    if (s_gt[k].state == 1) {
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gt[k].t1);
        ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gt[k].dis);
        s_gt[k].state = 2;
        s_gt_at++, k = s_gt_at % GT_RING;
    }
    gpu_time_collect();
    if (s_gt[k].state) return;   /* the ring is full of frames still in flight: this frame is not timed */
    if (!s_gt[k].dis) {
        memset(&q, 0, sizeof q);
        q.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        if (FAILED(ID3D11Device_CreateQuery(s_dev, &q, &s_gt[k].dis))) return;
        q.Query = D3D11_QUERY_TIMESTAMP;
        if (FAILED(ID3D11Device_CreateQuery(s_dev, &q, &s_gt[k].t0)) || FAILED(ID3D11Device_CreateQuery(s_dev, &q, &s_gt[k].t1))) return;
    }
    ID3D11DeviceContext_Begin(s_ctx, (ID3D11Asynchronous *)s_gt[k].dis);
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_gt[k].t0);
    s_gt[k].state = 1;
}

static void gpu_time_line(char *out, size_t n)   /* for the 5 s line: ", GPU <mean> ms a frame (longest <most>)", then counted afresh */
{
    out[0] = 0;
    if (!gpu_time_on() || !s_gt_n) return;
    sprintf_s(out, n, ", GPU %.2f ms a frame (longest %.2f, %u timed)", s_gt_sum / s_gt_n, s_gt_most, s_gt_n);
    s_gt_sum = 0, s_gt_most = 0, s_gt_n = 0;
}
