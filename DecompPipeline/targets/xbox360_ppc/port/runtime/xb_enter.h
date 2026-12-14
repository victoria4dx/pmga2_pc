/* xb_enter.h: the call bookkeeping's fast path, shared by xb_call.c (xd_enter) and the nativised copies' fused entries
 * (tools/xb_dglue.py fused_entry: xe_ADDR, a translated function's entry that does the enter, the glue's work and the leave in one
 * host function). The thread variables are xb_call.c's (s_trace, s_stack, s_depth, ... there), exported under these names.
 *
 * Why (XB_PROF, pmga2's draw thread, 2026-12-09): a direct call was five host calls and returns (xd_enter, the glue xg_ADDR, the body,
 * xd_leave, tc_lastf), each finding the thread variables again; xd_enter, xd_leave and tc_lastf took 0.7 ms a frame over about 120,000
 * calls. xe_ADDR is two (itself and the body).
 *
 * The stores are xd_enter_full's and xd_leave's, in the same order. XE_LEAN is the test for them: the direct glue on (xb_dglue 1), the
 * lean path on (XB_LEAN_ENTER not 0), the fused entries on (XB_FUSE not 0), no suspend pending, the thread listed, the touched list made;
 * otherwise xe_ADDR takes the direct glue's path as before (xd_go: xd_enter_full, tc_dcall under diagnostics). */
#ifndef XB_ENTER_H
#define XB_ENTER_H

extern __declspec(thread) u32 tc_sp, tc_r12;
extern __declspec(thread) const u64 *tc_nv;
extern __declspec(thread) f64 tc_ret_f;
extern __declspec(thread) u32 xb_call_trace[32], xb_call_stack[256], xb_call_args[256][3];
extern __declspec(thread) unsigned xb_call_trace_n, xb_call_depth;
extern __declspec(thread) const TcArgs *xb_call_frame[256];
extern __declspec(thread) int xb_call_listed;
extern __declspec(thread) u64 xb_call_last_r;
extern __declspec(thread) f64 xb_call_last_f;
extern unsigned char *xb_call_touched;   /* a byte per table row, set at a function's first call; NULL until the first call */
extern int xb_call_lean, xb_call_fuse;   /* XB_LEAN_ENTER and XB_FUSE: -1 not read yet, 0 off, 1 on */
extern int xb_dglue;
extern volatile long xb_suspends;
extern volatile int g_perf_live;
u32 xd_enter_tail(u32 saved, u32 target, unsigned k);   /* the sampler's counts and a function's first call (xb_call.c) */

#define XE_LEAN (xb_call_fuse == 1 && xb_dglue == 1 && xb_call_lean == 1 && !xb_suspends && xb_call_listed && xb_call_touched)

static __forceinline u32 xe_enter(u32 target, unsigned k, const TcArgs *args)
{
    u32 saved = tc_sp, n = xb_call_trace_n, d = xb_call_depth;
    xb_call_trace[n & 31] = target;
    xb_call_trace_n = n + 1;
    tc_sp = args->sp[0];
    tc_r12 = args->r12[0];
    tc_nv = args->nv;
    xb_call_args[d & 255][0] = (u32)args->r[0];
    xb_call_args[d & 255][1] = (u32)args->r[1];
    xb_call_args[d & 255][2] = (u32)args->r[2];
    xb_call_frame[d & 255] = args;
    xb_call_stack[d & 255] = target;
    xb_call_depth = d + 1;
    if (g_perf_live || !xb_call_touched[k]) xd_enter_tail(saved, target, k);
    return saved;
}

static __forceinline u64 xe_leave(u32 saved, u64 r3, f64 f1)
{
    xb_call_depth--;
    xb_call_last_r = r3;
    xb_call_last_f = f1;
    tc_sp = saved;
    return r3;
}

static __forceinline f64 xe_lastf(void) { return xb_call_last_f; }   /* tc_lastf, read in place */
static __forceinline f64 xe_f(u64 r3) { (void)r3; return xb_call_last_f; }   /* the f1 of the fused call just made */

#endif
