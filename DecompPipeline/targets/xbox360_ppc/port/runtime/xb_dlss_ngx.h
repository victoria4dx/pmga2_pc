/* xb_dlss_ngx.h: the kit's calls into NVIDIA DLSS (xb_dlss_ngx.c), used by xb_gpu_dlss.h. Plain C, no SDK types.
 * Nearest existing: xb_xma_dll.c's declarations in xb.h - a library behind a few calls; this one has its own header so xb_gpu.c alone sees D3D types. */
#ifndef XB_DLSS_NGX_H
#define XB_DLSS_NGX_H
#include <d3d11.h>

enum { XB_DLSS_OFF, XB_DLSS_DLAA, XB_DLSS_QUALITY, XB_DLSS_BALANCED, XB_DLSS_PERFORMANCE, XB_DLSS_ULTRA };
enum { XB_NGX_HDR = 1, XB_NGX_DEPTH_INVERTED = 2 };

typedef struct {
    ID3D11Resource *colour, *depth, *mv, *output;   /* render-size colour, depth and motion vectors (render pixels); output at the output size */
    unsigned rw, rh, ow, oh;
    int quality, flags, reset;
    float jx, jy, ms;   /* the jitter in render pixels; the frame's time */
} XbNgxEval;

int xb_ngx_init(ID3D11Device *dev);   /* 1 when DLSS can run */
const char *xb_ngx_why(void);         /* why it cannot (or the last failure) */
int xb_ngx_render_size(int quality, unsigned ow, unsigned oh, unsigned *rw, unsigned *rh);
int xb_ngx_eval(ID3D11DeviceContext *ctx, const XbNgxEval *e);
void xb_ngx_shutdown(ID3D11Device *dev);
#endif
