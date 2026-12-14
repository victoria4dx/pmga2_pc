/* xb_dlss_ngx.c: NVIDIA DLSS Super Resolution through the NGX SDK (D3D11), for xb_gpu_dlss.h.
 *
 * The user, 2026-12-10: "Add DLSS to the game. This feature does not have to work with 3D enabled." The SDK is not in this repository: the build
 * compiles this file with XB_HAVE_DLSS and the SDK's include folder when config.local.json "dlss_sdk" (or XB_DLSS_SDK) names one
 * (gen_xbox.py), links its static loader (nvsdk_ngx_s.lib, the static C runtime the kit uses) and puts nvngx_dlss.dll beside the exe. Without it
 * every call says DLSS is not there, and the option does nothing.
 * The calls run on the thread that draws (the device context's), like the rest of xb_gpu.c.
 * Nearest existing: xb_xma_dll.c - also a separate library the kit calls, but loaded by hand from its own DLL; NGX comes with a loader to link. */
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include "xb_dlss_ngx.h"

#ifdef XB_HAVE_DLSS
#include <stdbool.h>
#include <wchar.h>
#include "nvsdk_ngx.h"
#include "nvsdk_ngx_helpers.h"
#include "nvsdk_ngx_helpers_d3d.h"

static int s_state;   /* 0 not tried, 1 ready, -1 not there */
static NVSDK_NGX_Parameter *s_caps;
static NVSDK_NGX_Handle *s_feat;
static unsigned s_rw, s_rh, s_ow, s_oh;
static int s_q, s_flags;
static char s_why[160];

static NVSDK_NGX_PerfQuality_Value q_value(int q)
{
    switch (q) {
    case XB_DLSS_DLAA: return NVSDK_NGX_PerfQuality_Value_DLAA;
    case XB_DLSS_QUALITY: return NVSDK_NGX_PerfQuality_Value_MaxQuality;
    case XB_DLSS_BALANCED: return NVSDK_NGX_PerfQuality_Value_Balanced;
    case XB_DLSS_PERFORMANCE: return NVSDK_NGX_PerfQuality_Value_MaxPerf;
    default: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
    }
}

int xb_ngx_init(ID3D11Device *dev)
{
    wchar_t dir[MAX_PATH], *slash;
    NVSDK_NGX_Result r;
    int avail = 0;
    if (s_state) return s_state > 0;
    s_state = -1;
    if (!GetModuleFileNameW(0, dir, MAX_PATH)) dir[0] = 0;
    if ((slash = wcsrchr(dir, L'\\')) != 0) *slash = 0;
    /* a project id of the kit's own (NVSDK_NGX_ENGINE_TYPE_CUSTOM: no id from NVIDIA); logs go beside the exe */
    r = NVSDK_NGX_D3D11_Init_with_ProjectID("3f9d2c1e-6b7a-4e58-9c0d-5a2b7e1f4c83", NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", dir, dev, 0, NVSDK_NGX_Version_API);
    if (NVSDK_NGX_FAILED(r)) return sprintf_s(s_why, sizeof s_why, "NGX did not start (0x%08x)", (unsigned)r), 0;
    r = NVSDK_NGX_D3D11_GetCapabilityParameters(&s_caps);
    if (NVSDK_NGX_FAILED(r) || !s_caps) return sprintf_s(s_why, sizeof s_why, "no NGX capabilities (0x%08x)", (unsigned)r), 0;
    NVSDK_NGX_Parameter_GetI(s_caps, NVSDK_NGX_Parameter_SuperSampling_Available, &avail);
    if (!avail) {
        int needs = 0;
        NVSDK_NGX_Parameter_GetI(s_caps, NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needs);
        return sprintf_s(s_why, sizeof s_why, "DLSS not available on this GPU or driver%s", needs ? " (a newer driver is needed)" : ""), 0;
    }
    s_state = 1;
    return 1;
}

const char *xb_ngx_why(void) { return s_why[0] ? s_why : "not tried"; }

int xb_ngx_render_size(int q, unsigned ow, unsigned oh, unsigned *rw, unsigned *rh)
{
    unsigned w = 0, h = 0, a, b, c, d;
    float sharp = 0;
    if (s_state <= 0) return 0;
    if (NVSDK_NGX_FAILED(NGX_DLSS_GET_OPTIMAL_SETTINGS(s_caps, ow, oh, q_value(q), &w, &h, &a, &b, &c, &d, &sharp)) || !w || !h) return 0;
    *rw = w, *rh = h;
    return 1;
}

static void release_feature(void)
{
    if (s_feat) NVSDK_NGX_D3D11_ReleaseFeature(s_feat), s_feat = 0;
}

int xb_ngx_eval(ID3D11DeviceContext *ctx, const XbNgxEval *e)
{
    NVSDK_NGX_D3D11_DLSS_Eval_Params p;
    NVSDK_NGX_Result r;
    int reset = e->reset;
    if (s_state <= 0) return 0;
    if (!s_feat || s_rw != e->rw || s_rh != e->rh || s_ow != e->ow || s_oh != e->oh || s_q != e->quality || s_flags != e->flags) {
        NVSDK_NGX_DLSS_Create_Params c;
        release_feature();
        memset(&c, 0, sizeof c);
        c.Feature.InWidth = e->rw, c.Feature.InHeight = e->rh, c.Feature.InTargetWidth = e->ow, c.Feature.InTargetHeight = e->oh;
        c.Feature.InPerfQualityValue = q_value(e->quality);
        c.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | (e->flags & XB_NGX_HDR ? NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure : 0) |
                                 (e->flags & XB_NGX_DEPTH_INVERTED ? NVSDK_NGX_DLSS_Feature_Flags_DepthInverted : 0);
        r = NGX_D3D11_CREATE_DLSS_EXT(ctx, &s_feat, s_caps, &c);
        if (NVSDK_NGX_FAILED(r) || !s_feat) {
            sprintf_s(s_why, sizeof s_why, "DLSS %ux%u to %ux%u was not made (0x%08x)", e->rw, e->rh, e->ow, e->oh, (unsigned)r);
            s_feat = 0, s_state = -1;
            return 0;
        }
        s_rw = e->rw, s_rh = e->rh, s_ow = e->ow, s_oh = e->oh, s_q = e->quality, s_flags = e->flags, reset = 1;
    }
    memset(&p, 0, sizeof p);
    p.Feature.pInColor = e->colour, p.Feature.pInOutput = e->output;
    p.pInDepth = e->depth, p.pInMotionVectors = e->mv;
    p.InJitterOffsetX = e->jx, p.InJitterOffsetY = e->jy;
    p.InRenderSubrectDimensions.Width = e->rw, p.InRenderSubrectDimensions.Height = e->rh;
    p.InReset = reset;
    p.InMVScaleX = 1.0f, p.InMVScaleY = 1.0f;
    p.InFrameTimeDeltaInMsec = e->ms;
    r = NGX_D3D11_EVALUATE_DLSS_EXT(ctx, s_feat, s_caps, &p);
    if (NVSDK_NGX_FAILED(r)) return sprintf_s(s_why, sizeof s_why, "DLSS evaluate failed (0x%08x)", (unsigned)r), 0;
    return 1;
}

void xb_ngx_shutdown(ID3D11Device *dev)
{
    if (s_state <= 0 && !s_caps) return;
    release_feature();
    if (s_caps) NVSDK_NGX_D3D11_DestroyParameters(s_caps), s_caps = 0;
    NVSDK_NGX_D3D11_Shutdown1(dev);
    s_state = 0;
}

#else   /* built without the SDK */
int xb_ngx_init(ID3D11Device *dev) { (void)dev; return 0; }
const char *xb_ngx_why(void) { return "this build has no DLSS SDK (config.local.json \"dlss_sdk\")"; }
int xb_ngx_render_size(int q, unsigned ow, unsigned oh, unsigned *rw, unsigned *rh) { (void)q, (void)ow, (void)oh, (void)rw, (void)rh; return 0; }
int xb_ngx_eval(ID3D11DeviceContext *ctx, const XbNgxEval *e) { (void)ctx, (void)e; return 0; }
void xb_ngx_shutdown(ID3D11Device *dev) { (void)dev; }
#endif
