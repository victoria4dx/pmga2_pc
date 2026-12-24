/* tc_call for the whole game: a guest address is looked up in the table gen_xbox.py wrote (the game's own translated
 * functions), then in the import table (host calls). A target in neither is a stop: that function is translated next. */
#include <windows.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xb.h"
#include "xb_game.h"
#include "perf.h"   /* the Core's sampler: every guest thread is sampled with its own call stack (perf_thread_stack, PERF_ANY) */

__declspec(thread) u32 tc_sp;
__declspec(thread) u32 tc_r13 = 0x7FFF0000u;   /* the guest thread's processor block; the main thread's is set up by xb_mem_init */
__declspec(thread) u32 tc_vr[128][4]; __declspec(thread) u64 tc_gr[32]; __declspec(thread) f64 tc_fr[32];   /* the port form's v0..v127, and r / f values a caller hands on (fn_parts.vector_abi, hand_over) */
__declspec(thread) const u64 *tc_nv;      /* the caller's r14..r31 for a funclet */
__declspec(thread) u32 tc_r12;      /* the caller r12: a funclet (a __finally block) takes its parent frame from it */
/* The call bookkeeping's thread variables, exported under xb_call_ names for the nativised copies' fused entries (xb_enter.h); this
 * file keeps its own names for them */
#define s_last_r xb_call_last_r
#define s_last_f xb_call_last_f
#define s_trace xb_call_trace
#define s_trace_n xb_call_trace_n
#define s_stack xb_call_stack
#define s_frame xb_call_frame
#define s_stack_arg xb_call_args
#define s_depth xb_call_depth
#define s_listed xb_call_listed
#define s_touched xb_call_touched
#define s_lean xb_call_lean
__declspec(thread) u64 s_last_r;
__declspec(thread) f64 s_last_f;
__declspec(thread) u32 s_trace[32];
__declspec(thread) unsigned s_trace_n;
__declspec(thread) u32 s_stack[256];
__declspec(thread) const TcArgs *s_frame[256];   /* each live call's TcArgs: the C++ throw's frame walk (xb_eh.h) reads ip and sp */
__declspec(thread) u32 s_stack_arg[256][3];   /* r3..r5 of each call on the stack, for a stop's report */
__declspec(thread) unsigned s_depth;
__declspec(thread) int s_listed;
/* With --perf-sample, while the sampler samples (g_perf_live): this thread's calls through the lookup, by what answered them
 * (a translated function, an import, a library entry). Written at exit per thread (perf_kit_report), so the call count and the
 * samples cover the same stretch. Off, the cost is one test of g_perf_live per call */
enum { CALL_FN, CALL_IMP, CALL_LIB, CALL_KINDS };
static __declspec(thread) u64 s_calls[CALL_KINDS];
static volatile LONG64 s_calls_gone[CALL_KINDS];   /* threads that ended */
unsigned char *s_touched;
static unsigned s_touched_n;
static u32 s_first[48];   /* the first functions called, in order: where a run began to go wrong */

/* XB_ARGLOG=target@caller (hex, bring-up): calls of target with that caller among the three innermost frames (no @: every call). The first 8 go in the
 * log; the last 8 are kept and shown with a stop's last calls (xb_trace_dump): the arguments a faulting direct call got, which nothing else records */
typedef struct { u32 tid, frame, r[6], w3[8], w4[8], up[3]; } ArgRec;
static ArgRec s_argring[8];
static volatile LONG s_argring_n;
static u32 s_arglog_t = ~0u, s_arglog_c;

static void arglog_line(const char *head, long n, const ArgRec *a)
{
    port_log("%scall %ld of %08x (frame %u, thread %u, from %08x %08x %08x): r3..r8 %08x %08x %08x %08x %08x %08x; at r3 %08x %08x %08x %08x %08x %08x %08x %08x; at r4 %08x %08x %08x %08x %08x %08x %08x %08x\n",
             head, n, s_arglog_t, a->frame, a->tid, a->up[0], a->up[1], a->up[2], a->r[0], a->r[1], a->r[2], a->r[3], a->r[4], a->r[5],
             a->w3[0], a->w3[1], a->w3[2], a->w3[3], a->w3[4], a->w3[5], a->w3[6], a->w3[7], a->w4[0], a->w4[1], a->w4[2], a->w4[3], a->w4[4], a->w4[5], a->w4[6], a->w4[7]);
}

static void arglog_report(void)
{
    long n = s_argring_n, i;
    if (!n) return;
    port_log("arglog: %ld calls of %08x from %08x; the last %ld, oldest first:\n", n, s_arglog_t, s_arglog_c, n < 8 ? n : 8L);
    for (i = n < 8 ? 0 : n - 8; i < n; i++) arglog_line("arglog kept ", i, &s_argring[i & 7]);
}

/* Every guest call looks its target up here. A flat index over the table's address range (one load, 4 bytes per guest word: 3 MB for
 * pmga2's 16,000 functions) instead of a 14-step binary search over 256 KB, which was a fifth of the game and render threads' busy time
 * (XB_PROF, the hub at 7680x2160, 2026-12-07). Made at the first call, before a second guest thread exists; the binary search stays the
 * fallback (no memory for the index, XB_FN_FLAT=0) */
static const u32 *s_fn_flat;   /* index + 1 into xb_fn_table by (addr - lo) / 4, 0 none */
static u32 s_fn_lo, s_fn_words;
static int s_fn_flat_tried, s_fn_lib_out;   /* s_fn_lib_out: a library range reaches past the index (the ranges' loop then stays for those) */
#define FN_FLAT_LIB 0xffffffffu            /* an index entry inside the cut library's ranges (xb_boundary) */

static void fn_flat_make(void)
{
    u32 *t, i;
    s_fn_flat_tried = 1;
    if (!xb_fn_count || (getenv("XB_FN_FLAT") && !strcmp(getenv("XB_FN_FLAT"), "0"))) return;
    s_fn_lo = xb_fn_table[0].addr & ~3u;
    s_fn_words = ((xb_fn_table[xb_fn_count - 1].addr - s_fn_lo) >> 2) + 1;
    if (s_fn_words > (64u << 20) || !(t = (u32 *)calloc(s_fn_words, sizeof *t))) { s_fn_words = 0; return; }
    for (i = 0; i < xb_fn_count; i++)
        if (!(xb_fn_table[i].addr & 3u)) t[(xb_fn_table[i].addr - s_fn_lo) >> 2] = i + 1;
    {   /* the cut library's ranges marked over the same words (FN_FLAT_LIB), so a call needs one load to know a library entry; a range or part of
         * one outside the index stays the loop's (s_fn_lib_out) */
        u32 b, a;
        for (b = 0; b < xb_boundary_count; b++)
            for (a = (xb_boundary[b].lo + 3u) & ~3u; a < xb_boundary[b].hi; a += 4u)
                if (a >= s_fn_lo && ((a - s_fn_lo) >> 2) < s_fn_words) t[(a - s_fn_lo) >> 2] = FN_FLAT_LIB;
                else s_fn_lib_out = 1;
    }
    s_fn_flat = t;
}

static const XbFn *find_fn_search(u32 a);

static __forceinline const XbFn *find_fn(u32 a)
{
    if (s_fn_flat) {
        u32 k = (a - s_fn_lo) >> 2;
        if (!(a & 3u) && k < s_fn_words) return s_fn_flat[k] && s_fn_flat[k] != FN_FLAT_LIB ? &xb_fn_table[s_fn_flat[k] - 1] : NULL;
        if (!(a & 3u) || a < s_fn_lo) return NULL;   /* outside the range: no translated function there */
    } else if (!s_fn_flat_tried) {
        fn_flat_make();   /* the first lookup (tc_call's first call makes it first, on the one thread there is then) */
        if (s_fn_flat) return find_fn_search(a);
    }
    return find_fn_search(a);
}

static const XbFn *find_fn_search(u32 a)
{
    unsigned lo = 0, hi = xb_fn_count;
    while (lo < hi) {
        unsigned m = (lo + hi) >> 1;
        if (xb_fn_table[m].addr < a) lo = m + 1;
        else hi = m;
    }
    return lo < xb_fn_count && xb_fn_table[lo].addr == a ? &xb_fn_table[lo] : NULL;
}

#define DYN_BASE 0x7FFD0000u   /* dynamic import addresses: 16 bytes apart, never mapped */
static XbImp s_dyn[256];
static unsigned s_dyn_n;

u32 xb_dyn_import(const char *lib, unsigned ord)
{
    unsigned l, i;
    for (l = 0; l < xb_lib_count && strcmp(xb_lib_name[l], lib); l++) {}
    if (l == xb_lib_count) return 0;
    for (i = 0; i < s_dyn_n; i++)
        if (s_dyn[i].lib == l && s_dyn[i].ord == ord) return DYN_BASE + 16 * i;
    if (s_dyn_n == 256) xb_stop("out_of_memory", "dynamic imports", ord);
    s_dyn[s_dyn_n].thunk = DYN_BASE + 16 * s_dyn_n;
    s_dyn[s_dyn_n].lib = (u16)l;
    s_dyn[s_dyn_n].ord = (u16)ord;
    return DYN_BASE + 16 * s_dyn_n++;
}

static const XbImp *find_imp(u32 a)
{
    if (a >= DYN_BASE && a < DYN_BASE + 16 * s_dyn_n && !(a & 15)) return &s_dyn[(a - DYN_BASE) >> 4];
    unsigned lo = 0, hi = xb_imp_count;
    while (lo < hi) {
        unsigned m = (lo + hi) >> 1;
        if (xb_imp_table[m].thunk < a) lo = m + 1;
        else hi = m;
    }
    return lo < xb_imp_count && xb_imp_table[lo].thunk == a ? &xb_imp_table[lo] : NULL;
}

const char *xb_export_name(const char *lib, unsigned ord)
{
    unsigned i;
    for (i = 0; i < xb_name_count; i++)
        if (xb_name_table[i].ord == ord && !strcmp(xb_name_table[i].lib, lib)) return xb_name_table[i].name;
    return "?";
}

unsigned xb_touched(void) { return s_touched_n; }

/* The translated function at table index i, when the run called it (0 otherwise): the list a judged-or-not count is made from. */
u32 xb_touched_addr(unsigned i) { return s_touched && s_touched[i] ? xb_fn_table[i].addr : 0; }

/* Every guest thread's stack, so a run the watchdog ends says where each thread was (a hang has no stop of its own). The entries point into
 * each thread's own storage (__declspec(thread)), which Windows frees when the thread ends: a thread that ends (returns, or ExTerminateThread's
 * ExitThread) clears its entry from a fiber-local slot's callback, which runs on its way out before that storage goes, under the lock the dump
 * holds while it reads, so a dump never reads a thread that has gone (it crashed in xb_threads_dump with an access violation). A critical
 * section, not an SRW lock: during process exit Windows hands over one a killed thread held. Entries stay in place (a profiler numbers threads by
 * their slot); an ended thread's id reads 0 */
static struct { const u32 *stack; const u32 (*arg)[3]; const unsigned *depth; unsigned long id; const u64 *calls; } s_threads[64];
static volatile long s_thread_n;
static CRITICAL_SECTION s_threads_cs;
static INIT_ONCE s_threads_once = INIT_ONCE_STATIC_INIT;
static DWORD s_threads_fls = FLS_OUT_OF_INDEXES;

static void WINAPI thread_gone(void *slot)
{
    long k = (long)(UINT_PTR)slot - 1;
    EnterCriticalSection(&s_threads_cs);
    if (k >= 0 && k < 64) {
        for (int c = 0; s_threads[k].calls && c < CALL_KINDS; c++) s_calls_gone[c] += (LONG64)s_threads[k].calls[c];
        s_threads[k].stack = NULL, s_threads[k].arg = NULL, s_threads[k].depth = NULL, s_threads[k].calls = NULL;
    }
    LeaveCriticalSection(&s_threads_cs);
}

static BOOL CALLBACK threads_init(PINIT_ONCE once, void *unused, void **ctx)
{
    (void)once, (void)unused, (void)ctx;
    InitializeCriticalSection(&s_threads_cs);
    s_threads_fls = FlsAlloc(thread_gone);
    return TRUE;
}

static void calls_report(void);

/* This thread joins the list (its first guest call) */
static void thread_listed(void)
{
    long k;
    InitOnceExecuteOnce(&s_threads_once, threads_init, NULL, NULL);
    EnterCriticalSection(&s_threads_cs);
    k = s_thread_n;
    s_thread_n = k + 1;
    if (k < 64) {
        s_threads[k].stack = s_stack, s_threads[k].arg = s_stack_arg, s_threads[k].depth = &s_depth, s_threads[k].id = GetCurrentThreadId();
        s_threads[k].calls = s_calls;
        if (s_threads_fls != FLS_OUT_OF_INDEXES) FlsSetValue(s_threads_fls, (void *)(UINT_PTR)(k + 1));
    }
    LeaveCriticalSection(&s_threads_cs);
    s_listed = 1;
    if (g_perf_on) { /* the Core's sampler (base/perf.h) reads this stack */
        perf_kit_report(calls_report);
        perf_thread_stack(s_stack, &s_depth, 255u), perf_thread(PERF_ANY);
    }
}

/* At exit with --perf-sample: each guest thread's calls through tc_call while sampled (perf.py's thread split divides them by
 * the frames of that stretch). The entry names the thread: the guest function at the bottom of its stack */
static void calls_report(void)
{
    long k, n = s_thread_n < 64 ? s_thread_n : 64;
    EnterCriticalSection(&s_threads_cs);
    for (k = 0; k < n; k++)
        if (s_threads[k].calls && s_threads[k].stack)
            port_log("perf: calls host thread %lu entry %08x: %llu translated, %llu imports, %llu library entries\n", s_threads[k].id,
                     *s_threads[k].depth ? s_threads[k].stack[0] : 0u, s_threads[k].calls[CALL_FN], s_threads[k].calls[CALL_IMP],
                     s_threads[k].calls[CALL_LIB]);
    port_log("perf: calls ended threads: %lld translated, %lld imports, %lld library entries\n", s_calls_gone[CALL_FN],
             s_calls_gone[CALL_IMP], s_calls_gone[CALL_LIB]);
    LeaveCriticalSection(&s_threads_cs), xb_prof_calls_report();
}

void xb_threads_dump(void)
{
    long k, n;
    unsigned i, d;
    InitOnceExecuteOnce(&s_threads_once, threads_init, NULL, NULL);
    EnterCriticalSection(&s_threads_cs);
    n = s_thread_n < 64 ? s_thread_n : 64;
    for (k = 0; k < n; k++) {
        if (!s_threads[k].stack) { port_log("guest thread %lu has ended\n", s_threads[k].id); continue; }
        d = *s_threads[k].depth;
        port_log("guest thread %lu stack (innermost first):", s_threads[k].id);
        for (i = 0; i < d && i < 24; i++) port_log(" %08x", s_threads[k].stack[(d - 1 - i) & 255]);
        port_log(";");   /* r3 r4 r5 of the innermost calls: what a wait waits on */
        for (i = 0; i < d && i < 4; i++) {
            const u32 *g = s_threads[k].arg[(d - 1 - i) & 255];
            port_log(" [%08x %08x %08x]", g[0], g[1], g[2]);
        }
        port_log("\n");
    }
    LeaveCriticalSection(&s_threads_cs);
}

/* The host thread ids of the guest threads, for XB_DATABP to arm them all (0 for one that has ended: OpenThread refuses it) */
unsigned xb_thread_ids(unsigned long *out, unsigned max)
{
    long k, n;
    InitOnceExecuteOnce(&s_threads_once, threads_init, NULL, NULL);
    EnterCriticalSection(&s_threads_cs);
    n = s_thread_n < (long)max ? s_thread_n : (long)max;
    if (n > 64) n = 64;
    for (k = 0; k < n; k++) out[k] = s_threads[k].stack ? s_threads[k].id : 0;
    LeaveCriticalSection(&s_threads_cs);
    return (unsigned)n;
}
/* end of the thread list */

/* The function `up` calls out from this thread's innermost one (0 the innermost), or 0: the frame log names a library call's caller by it */
u32 xb_caller(unsigned up) { return up < s_depth ? s_stack[(s_depth - 1 - up) & 255] : 0; }

/* This thread's innermost calls into buf, for a log line */
void xb_stack_line(char *buf, unsigned size)
{
    unsigned i, at = 0;
    buf[0] = 0;
    for (i = 0; i < s_depth && i < 12 && at + 10 < size; i++) at += (unsigned)sprintf_s(buf + at, size - at, " %08x", s_stack[(s_depth - 1 - i) & 255]);
}

/* This thread's calls from the outermost, each with its r3, for a log line (bring-up: which screen of a game's UI drew a piece) */
void xb_stack_line_r3(char *buf, unsigned size)
{
    unsigned i, at = 0;
    buf[0] = 0;
    for (i = 0; i < s_depth && i < 64 && at + 20 < size; i++)
        at += (unsigned)sprintf_s(buf + at, size - at, " %08x(%08x)", s_stack[i & 255], s_stack_arg[i & 255][0]);
}

static u32 trace_word(u32 a);

/* r3 of this thread's outermost call of target, 0 if none (a game's UI: the root node a piece was drawn under) */
u32 xb_outer_arg(u32 target)
{
    unsigned i;
    for (i = 0; i < s_depth && i < 256; i++)
        if (s_stack[i] == target) return s_stack_arg[i][0];
    return 0;
}

/* r3 of this thread's innermost call of target, 0 if none (a game's UI: the node whose piece is being drawn) */
u32 xb_inner_arg(u32 target)
{
    unsigned i = s_depth < 256 ? s_depth : 256;
    while (i--)
        if (s_stack[i] == target) return s_stack_arg[i][0];
    return 0;
}

/* Both at one pass, xb_outer_arg's into *outer and xb_inner_arg's into *inner: what the Direct3D thread (xb_d3d_gq.h) takes with each draw */
void xb_outer_inner_arg(u32 target, u32 *outer, u32 *inner)
{
    unsigned i, n = s_depth < 256 ? s_depth : 256;
    int found = 0;
    *outer = *inner = 0;
    for (i = 0; i < n; i++)
        if (s_stack[i] == target) {
            if (!found) *outer = s_stack_arg[i][0], found = 1;
            *inner = s_stack_arg[i][0];
        }
}

/* An object's first words, and the text any of them points at (bring-up: a UI node's name) */
void xb_obj_line(u32 a, char *buf, unsigned size)
{
    unsigned k, at = 0;
    buf[0] = 0;
    for (k = 0; k < 24 && at + 80 < size; k++) {
        u32 w = trace_word(a + 4 * k), j;
        char s[40] = "";
        if (w && trace_word(w & ~3u)) {
            for (j = 0; j < 39; j++) { u8 c = rd8(w + j); if (!c) break; if (c < 32 || c > 126) { j = 0; break; } s[j] = (char)c; }
            s[j] = 0;
            if (j < 3) s[0] = 0;
        }
        at += (unsigned)sprintf_s(buf + at, size - at, s[0] ? " %08x\"%s\"" : " %08x", w, s);
    }
}

void xb_trace_dump(void)
{
    unsigned i, n = s_trace_n < 32 ? s_trace_n : 32;
    port_log("last calls (oldest first):");
    for (i = 0; i < n; i++) port_log(" %08x", s_trace[(s_trace_n - n + i) & 31]);
    port_log("\n");
    port_log("first calls:");
    for (i = 0; i < s_touched_n && i < 48; i++) port_log(" %08x", s_first[i]);
    port_log("\n");
    arglog_report();
    port_log("call stack (innermost first):");
    for (i = 0; i < s_depth && i < 40; i++) port_log(" %08x", s_stack[(s_depth - 1 - i) & 255]);
    port_log("\n");
    port_log("call stack arguments r3 r4 r5 (innermost first):");
    for (i = 0; i < s_depth && i < 12; i++) {
        const u32 *g = s_stack_arg[(s_depth - 1 - i) & 255];
        port_log(" [%08x: %08x %08x %08x]", s_stack[(s_depth - 1 - i) & 255], g[0], g[1], g[2]);
    }
    port_log("\n");
    if (s_depth) {   /* the objects the innermost call was given (r3, then r4): a fault on a pointer read from one shows what overwrote it (text where pointers were) */
        const u32 *g = s_stack_arg[(s_depth - 1) & 255];
        unsigned k;
        for (k = 0; k < 2 && !(k && (g[1] & ~15u) == (g[0] & ~15u)); k++) {
            u32 at = (g[k] & ~15u) - 0x40u, j, b;
            MEMORY_BASIC_INFORMATION m;
            if (at < 0xFFFF0000u && VirtualQuery(tc_base + at, &m, sizeof m) && m.State == MEM_COMMIT && (u8 *)m.BaseAddress + m.RegionSize >= tc_base + at + 0x140u)
                for (j = 0; j < 0x140u; j += 32) {
                    char text[33];
                    port_log("memory %08x:", at + j);
                    for (b = 0; b < 32; b += 4) port_log(" %08x", rd32(at + j + b));
                    for (b = 0; b < 32; b++) { u8 c = rd8(at + j + b); text[b] = c >= 32 && c < 127 ? (char)c : '.'; }
                    text[32] = 0;
                    port_log("  %s\n", text);
                }
            xb_file_reads_over(at, at + 0x140u);
        }
    }
    xb_scan_fill(0);   /* the game's known fill word, if its xb_game.h names one */
}

/* XB_TRACE=821b9b58,82266010 logs the arguments and result of calls to those functions (a diagnostic; unset it is one test) */
static u32 s_watch[16];
static unsigned s_watch_n;
static int s_watch_init;

static void watch_init(void)
{
    const char *e = getenv("XB_TRACE");
    s_watch_init = 1;
    while (e && *e && s_watch_n < 16) {
        char *end;
        s_watch[s_watch_n++] = (u32)strtoul(e, &end, 16);
        e = *end == ',' ? end + 1 : NULL;
    }
}

/* XB_TRACE_AT=n[,n...]: XB_TRACE's lines only in the frames n after the scene marker's latest start (xb_mark_frame), at most 6000 lines; unset, every frame */
static int trace_now(void)
{
    static int nat = -1;
    static unsigned at[8];
    static volatile LONG lines;
    unsigned i, m = xb_mark_frame(), f = xb_frame_number();
    if (nat < 0) {
        const char *e = getenv("XB_TRACE_AT");
        nat = 0;
        while (e && *e && nat < 8) {
            char *end;
            at[nat++] = (unsigned)strtoul(e, &end, 10);
            e = *end == ',' ? end + 1 : NULL;
        }
        if (!getenv("XB_TRACE_AT")) nat = -2;
    }
    if (nat == -2) return 1;
    if (m == ~0u) return 0;
    for (i = 0; i < (unsigned)nat; i++)
        if (f == m + at[i]) return InterlockedIncrement(&lines) <= 6000;
    return 0;
}

static int watched(u32 a)
{
    unsigned i;
    if (!s_watch_init) watch_init();
    for (i = 0; i < s_watch_n; i++) if (s_watch[i] == a) return trace_now();
    return 0;
}

/* With XB_SAMPLE, how often each import was called and what it last returned, so a sample says which kernel or XAM answer a waiting screen keeps asking for */
static volatile LONG *s_imp_calls;
static LONG *s_imp_shown;
static u64 *s_imp_last;

void xb_import_counts_start(void)
{
    s_imp_shown = (LONG *)calloc(xb_imp_count, sizeof *s_imp_shown);
    s_imp_last = (u64 *)calloc(xb_imp_count, sizeof *s_imp_last);
    s_imp_calls = (volatile LONG *)calloc(xb_imp_count, sizeof *s_imp_calls);
}

void xb_import_counts_since(void)
{
    unsigned k;
    if (!s_imp_calls) return;
    port_log("imports since the last sample:");
    for (k = 0; k < xb_imp_count; k++) {
        LONG n = s_imp_calls[k];
        if (n == s_imp_shown[k]) continue;
        port_log(" %s %ld (-> %llx);", xb_export_name(xb_lib_name[xb_imp_table[k].lib], xb_imp_table[k].ord), n - s_imp_shown[k], s_imp_last[k]);
        s_imp_shown[k] = n;
    }
    port_log("\n");
}

static u64 tc_call_inner(u32 target, const TcArgs *args);

/* The word at a guest address for a trace line, or 0 where nothing is committed there (an argument that is a number, not a pointer) */
static u32 trace_word(u32 a)
{
    MEMORY_BASIC_INFORMATION m;
    if (a < 0x10000u || (a & 3u) || !VirtualQuery(tc_base + a, &m, sizeof m) || m.State != MEM_COMMIT) return 0;
    return rd32(a);
}

#ifdef XB_TRACE_PARAMS
/* XB_TRACE_PARAMS (xb_game.h) {target, argument register, effect field, permutation key, handle address, entry size, name field}: at a traced
 * call of target (XB_TRACE, XB_TRACE_AT), the handle word and the name word of each pixel-shader parameter of the effect's permutation (the
 * game's hash map: buckets at +0x18, mask +0x1c minus 1, 12-byte nodes at +0xc of next, key, value; the value's first word the parameter list,
 * its entries at +4, count at +8), with any name string an entry points at: which parameter a draw matches the handle with */
static void trace_params(u32 target, const TcArgs *a)
{
    static const u32 tp[7] = XB_TRACE_PARAMS;
    u32 fx, slot, node = 0, list, base, n, i, k;
    if (target != tp[0]) return;
    fx = trace_word((u32)a->r[tp[1]] + tp[2]);
    port_log("trace params %08x: effect %08x, handle %08x", target, fx, trace_word(tp[4]));
    if (!fx || !trace_word(fx + 0x18) || (int)trace_word(fx + 0x10) <= 0) { port_log(", no permutations\n"); return; }
    for (slot = trace_word(trace_word(fx + 0x18) + 4 * ((trace_word(fx + 0x1c) - 1) & tp[3])), i = 0; slot != ~0u && i < 64; slot = trace_word(node), i++) {
        node = trace_word(fx + 0xc) + slot * 12;
        if (trace_word(node + 4) == tp[3]) break;
    }
    if (slot == ~0u || i == 64) { port_log(", no permutation %x\n", tp[3]); return; }
    list = trace_word(trace_word(node + 8)), base = trace_word(list + 4), n = trace_word(list + 8);
    port_log(", permutation %x pixel parameters %08x: %u\n", tp[3], list, n);
    for (i = 0; i < n && i < 24; i++) {
        u32 e = base + i * tp[5];
        char name[48] = "";
        for (k = 0; k < 4 && !name[0]; k++) {   /* a word of the entry that points at a printable name */
            u32 s = trace_word(e + 4 * k), j;
            if (!s || !trace_word(s & ~3u)) continue;
            for (j = 0; j < 47; j++) { u8 c = rd8(s + j); if (!c) break; if (c < 32 || c > 126) { j = 0; break; } name[j] = (char)c; }
            name[j] = 0;
        }
        port_log("trace params   %u: name word %08x%s, words %08x %08x %08x %08x \"%s\"\n", i, trace_word(e + tp[6]), trace_word(e + tp[6]) == trace_word(tp[4]) ? " = handle" : "",
                 trace_word(e), trace_word(e + 4), trace_word(e + 8), trace_word(e + 12), name);
    }
}
#endif

/* XB_FAULT: a test's planted fault on the game's own path, for the paths a normal run never takes (the C++ throw and longjmp, both
 * error-only in Too Human). Up to four ';'-separated specs, each fired once per run:
 *   zero:TARGET@CALLER#N     the Nth call (default the first) of TARGET made by CALLER returns 0 without running (an allocator that
 *                            fails: Lua's luaM_realloc
 *                            then raises its memory error, which longjmps to luaD_rawrunprotected)
 *   garble:TARGET:REG:BYTES  before the first call of TARGET, BYTES bytes at the guest pointer in register REG become 0xA5 (a tree file
 *                            the SpeedTree parser cannot read, which throws to its loader's catch)
 * Each firing is a log line. Unset, the cost is one test of a flag per call. */
typedef struct { int kind; u32 target, caller, reg, bytes; volatile LONG skip, fired; } XbFault;
static XbFault s_fault[4];
static int s_fault_n = -1;

static void fault_setup(void)
{
    const char *e = getenv("XB_FAULT");
    int n = 0;
    while (e && *e && n < 4) {
        XbFault *f = &s_fault[n];
        char *end;
        memset(f, 0, sizeof *f);
        if (!strncmp(e, "zero:", 5)) {
            f->kind = 1, f->target = (u32)strtoul(e + 5, &end, 16);
            f->caller = *end == '@' ? (u32)strtoul(end + 1, &end, 16) : 0;
            f->skip = *end == '#' ? (LONG)strtoul(end + 1, &end, 10) - 1 : 0;
        } else if (!strncmp(e, "garble:", 7)) {
            f->kind = 2, f->target = (u32)strtoul(e + 7, &end, 16);
            f->reg = *end == ':' ? (u32)strtoul(end + 1, &end, 10) : 4;
            f->bytes = *end == ':' ? (u32)strtoul(end + 1, &end, 0) : 16;
        } else break;
        port_log("fault planted: %s %08x reg/caller %08x bytes %u (XB_FAULT)\n", f->kind == 1 ? "zero" : "garble", f->target,
                 f->kind == 1 ? f->caller : f->reg, f->bytes);
        n++;
        e = strchr(end, ';') ? strchr(end, ';') + 1 : NULL;
    }
    s_fault_n = n;
}

/* 1: the call is taken by a fault (r3 0) */
static int fault_at(u32 target, const TcArgs *args)
{
    int k;
    for (k = 0; k < s_fault_n; k++) {
        XbFault *f = &s_fault[k];
        if (f->target != target || f->fired) continue;
        if (f->kind == 1 && (!f->caller || xb_caller(0) == f->caller) && InterlockedDecrement(&f->skip) < 0 && !InterlockedExchange(&f->fired, 1)) {
            port_log("fault fired: zero %08x from %08x (frame %u, depth %u)\n", target, xb_caller(0), xb_frame_number(), s_depth);
            return 1;
        }
        if (f->kind == 2 && f->reg >= 3 && f->reg <= 10 && !InterlockedExchange(&f->fired, 1)) {
            u32 p = (u32)args->r[f->reg - 3], i;
            if (!trace_word(p & ~3u)) { port_log("fault fired: garble %08x r%u=%08x is no guest pointer: nothing done\n", target, f->reg, p); continue; }
            for (i = 0; i < f->bytes; i++) tc_base[p + i] = 0xA5;
            port_log("fault fired: garble %08x r%u=%08x, %u bytes (frame %u, from %08x)\n", target, f->reg, p, f->bytes, xb_frame_number(), xb_caller(0));
        }
    }
    return 0;
}

/* XB_PADLOG (bring-up, off by default): each change of the buttons import 401 gives the game, each keystroke of import 408 (xb_imports_xam.h),
 * and each call of Too Human's camera-style handlers 82632bb0 and 82632c58 (D-pad Up and Down in TH1Input.ini), with the vertical blank, so a
 * run shows what reached the game's D-pad. XB_PADLOG_HOLD=<host button bits, hex> holds those host buttons on player 1 and applies the
 * player's assignments (--bind-...) to them, as a real pad's press would be (console_x360.c). Set by xb_pads_poll's first call */
int xb_padlog = -1;

int xb_padlog_on(void)
{
    if (xb_padlog < 0) xb_padlog = getenv("XB_PADLOG") != NULL;
    return xb_padlog;
}

/* Every diagnostic tc_call can do (XB_TRACE, XB_ARGLOG, XB_FAULT, XB_PADLOG, XB_TRACE_DUMP, a build's XB_FLOW_CALLS): -1 not looked at yet,
 * 0 none, so each call goes straight to the lookup (tc_call_fast). Each test was a load and a branch on every guest call, and the calls are a
 * tenth of the game's busy time (XB_PROF, 2026-12-07) */
static int s_diag = -1;

static int diag_any(void)
{
    static const char *const k[] = {"XB_TRACE", "XB_ARGLOG", "XB_FAULT", "XB_PADLOG", "XB_TRACE_DUMP", "XB_TRACE_DUMP_FROM"};
    unsigned i;
    int on = 0;
    for (i = 0; i < sizeof k / sizeof k[0]; i++) on |= getenv(k[i]) != NULL;
#ifdef XB_FLOW_CALLS
    on = 1;
#endif
    if (!s_fn_flat_tried) fn_flat_make();
    return on;
}

static u64 tc_call_slow(u32 target, const TcArgs *args);
static __forceinline u64 call_with(u32 target, const TcArgs *args, const XbFn *known);

/* tc_call's work after the diagnostics test: the game's hooks around the call. known: the target's table row when the caller named it
 * (tc_dcall), else NULL (the lookup) */
static __forceinline u64 call_hooked(u32 target, const TcArgs *args, const XbFn *known)
{
    u64 r;
#ifdef XB_XMA_LOCK_FN
    if (target == XB_XMA_LOCK_FN) {   /* the game's XAudio2 locks its XMA contexts and copies them: no decoding meanwhile (xb_xma_hw.c) */
        xb_xma_hold(1);
        r = call_with(target, args, known);
        xb_xma_hold(0);
        return r;
    }
#endif
    r = call_with(target, args, known);
#ifdef XB_XMA_KICK_FN
    if (target == XB_XMA_KICK_FN) xb_xma_kicked((u32)args->r[0]);   /* and kicks them: decoded now */
#endif
#ifdef XB_FOV_FN
    if (target == XB_FOV_FN && (rd32((u32)args->r[0]) & XB_CAM_WORLD_BIT)) xb_gpu_view_angles((u32)args->r[2], (u32)args->r[3], 1);
    if (target == XB_FOV_READ) xb_gpu_view_angles((u32)args->r[1], (u32)args->r[2], 0);
#endif
#ifdef XB_HUD_FIT_FN
    if (target == XB_HUD_FIT_FN) s_last_f *= xb_gpu_view_unwiden((u32)args->r[1] + 0x20u);
#endif
#ifdef XB_SCREEN_FN
    if (target == XB_SCREEN_FN && (u8)args->r[4]) xb_gpu_screen_point((u32)args->r[0], (u32)args->r[1], (u32)args->r[2]);
#endif
    return r;
}

u64 tc_call(u32 target, const TcArgs *args)
{
    if (s_diag) {
        if (s_diag < 0) s_diag = diag_any();
        if (s_diag) return tc_call_slow(target, args);
    }
    return call_hooked(target, args, NULL);
}

/* tc_dcall: a call to a constant target the nativised copy of a function names by its table row (xb_native.py direct_calls; tables.c's
 * xd_ADDR = &xb_fn_table[k]), so no lookup: the hooks, the bookkeeping and the glue are tc_call's own. The diagnostics take tc_call's
 * slow path as before. XB_DCALL=0 sends every one through tc_call (the lookup); XB_DCALL_CHECK=1 looks each one up as well and stops on
 * a row that differs from the lookup's, counting them (the log's "direct calls checked" line at exit and every 16.7 million) */
static int s_dcall = -1;   /* -1 not read yet, 0 off (tc_call), 1 on, 2 checked */
static volatile LONG64 s_dcall_checked;

static int dcall_mode(void)
{
    const char *e = getenv("XB_DCALL"), *c = getenv("XB_DCALL_CHECK");
    int m = e && !strcmp(e, "0") ? 0 : c && !strcmp(c, "1") ? 2 : 1;
    port_log("direct calls: %s\n", m == 0 ? "off (XB_DCALL=0: each looked up)" : m == 2 ? "checked against the lookup (XB_DCALL_CHECK=1)" : "on");
    return m;
}

static void dcall_check(u32 target, const XbFn *known)
{
    unsigned i;
    const XbFn *fn = NULL;
    for (i = 0; i < xb_boundary_count; i++)
        if (target >= xb_boundary[i].lo && target < xb_boundary[i].hi) break;
    if (i == xb_boundary_count) fn = find_fn(target);
    if (fn != known) {
        char d[120];
        sprintf_s(d, sizeof d, "named row %08x, the lookup's %08x%s", known->addr, fn ? fn->addr : 0u, i < xb_boundary_count ? " (a library range)" : "");
        xb_stop("direct_call", d, target);
    }
    if (!(InterlockedIncrement64(&s_dcall_checked) & 0xffffff)) xb_dcall_report("so far");   /* every 16.7 million: a run stopped by its PID still says */
}

void xb_dcall_report(const char *when)
{
    if (s_dcall == 2) port_log("direct calls checked %s: %lld, 0 differ from the lookup\n", when, (long long)s_dcall_checked);
}

/* tools/xb_regsum.py's reg_summaries: after a constant call the nativised copies skip reloading each vector register the callee's
 * whole call tree never stores (its local is the value just stored). xb_rsum: 1 skip (default), 0 reload as before (XB_RSUM=0),
 * 2 compare the local with tc_vr, count, then reload (XB_RSUM_CHECK=1). Set once at start (xb_main.c). */
int xb_rsum = 1;
/* tools/xb_targs.py's trim_args: the copies skip a direct call's stack-word fills (a.s), which only imports and library entries read.
 * 1 skip (default), 0 fill as before (XB_TARGS=0). Set once at start (xb_main.c). */
int xb_targs = 1;
static volatile LONG64 s_rsum_checked, s_rsum_bad;
void xb_rsum_check(u32 target, u32 k, const u32 *v)
{
    if (!(InterlockedIncrement64(&s_rsum_checked) & 0xffffff)) xb_rsum_report("so far");
    if (v[0] != tc_vr[k][0] || v[1] != tc_vr[k][1] || v[2] != tc_vr[k][2] || v[3] != tc_vr[k][3])
        if (InterlockedIncrement64(&s_rsum_bad) <= 32)
            port_log("register summaries: v%u differs after a call of %08x from %08x (the summary says its tree never stores it)\n", k,
                     target, xb_caller(0));
}
void xb_rsum_report(const char *when)
{
    if (xb_rsum == 2) port_log("register summaries checked %s: %lld skipped reloads, %lld differ\n", when, (long long)s_rsum_checked,
                               (long long)s_rsum_bad);
}

/* tools/xb_largs.py's live_args: a direct call skips filling the register fields (r6..r10, f1..f13) its target's whole call tree
 * cannot read. 1 skip (default), 0 fill as before (XB_LARGS=0), 2 check (XB_LARGS_CHECK=1): each skipped field gets a mark
 * (xl_poison), every direct call takes the full path, and its fused entry looks for a mark in the fields its target reads (xl_check). A
 * mark there means a call read a field that was skipped. Set once at start (xb_main.c). */
int xb_largs = 1;
#define XL_R 0xdeadbeefbadc0de5ull
#define XL_F 0x7ff4badc0de5f00dull   /* a signalling NaN: copies keep its bits */
static volatile LONG64 s_xl_checked, s_xl_bad;
void xl_poison(TcArgs *a, u32 mask)
{
    unsigned i;
    for (i = 0; i < 18; i++)
        if (mask >> i & 1) {
            if (i < 5) a->r[3 + i] = XL_R;
            else { u64 p = XL_F; memcpy(&a->f[i - 5], &p, 8); }
        }
}
void xl_check(u32 target, u32 mask, const TcArgs *a)
{
    unsigned i;
    u64 b;
    if (!(InterlockedIncrement64(&s_xl_checked) & 0xffffff)) xb_largs_report("so far");
    for (i = 0; i < 18; i++)
        if (mask >> i & 1) {
            if (i < 5) b = a->r[3 + i];
            else memcpy(&b, &a->f[i - 5], 8);
            if (b == (i < 5 ? XL_R : XL_F) && InterlockedIncrement64(&s_xl_bad) <= 32)
                port_log("live args: a call of %08x from %08x reads %c%u, which a call skipped\n", target, xb_caller(0), i < 5 ? 'r' : 'f',
                         i < 5 ? 6 + i : i - 4);
        }
}
void xb_largs_report(const char *when)
{
    if (xb_largs == 2) port_log("live args checked %s: %lld calls, %lld read a skipped field\n", when, (long long)s_xl_checked,
                                (long long)s_xl_bad);
}

u64 tc_dcall(const void *d, const TcArgs *args)
{
    const XbFn *known = (const XbFn *)d;
    if (s_dcall != 1) {
        if (s_dcall < 0) s_dcall = dcall_mode();
        if (s_dcall == 0) return tc_call(known->addr, args);
        if (s_dcall == 2) {
            if (!s_fn_flat_tried) fn_flat_make();
            dcall_check(known->addr, known);
        }
    }
    if (s_diag) {
        if (s_diag < 0) s_diag = diag_any();
        if (s_diag) return tc_call_slow(known->addr, args);
    }
    return call_hooked(known->addr, args, known);
}

f64 tc_dcallf(const void *d, const TcArgs *args)
{
    (void)tc_dcall(d, args);
    return s_last_f;
}

static u64 tc_call_slow(u32 target, const TcArgs *args)
{
    u64 r;
    int w = watched(target);
#ifdef XB_XMA_LOCK_FN
    if (target == XB_XMA_LOCK_FN) {
        xb_xma_hold(1);
        r = tc_call_inner(target, args);
        xb_xma_hold(0);
        return r;
    }
#endif
    if (xb_padlog > 0 && (target == 0x82632bb0u || target == 0x82632c58u))
        port_log("padlog: call %08x from %08x (vertical blank %u)\n", target, xb_caller(0), xb_frame_number());
    if (s_fault_n) {
        if (s_fault_n < 0) fault_setup();
        if (s_fault_n && fault_at(target, args)) return 0;
    }
#ifdef XB_FLOW_CALLS
    if (target >= XB_FLOW_LO && target <= XB_FLOW_HI) xb_flow_call(target, args);
#endif
    if (w) {   /* r3@ and r4@: the first word of each argument that points into guest memory, so a call on an object names its class (vtable);
                * f1 and f2 for a function that takes a float (a script value's setter) */
        u32 a3 = (u32)args->r[0], a4 = (u32)args->r[1];
        port_log("trace call %08x (frame %u, host thread %lu) r3=%llx r4=%llx r5=%llx r6=%llx r7=%llx f1=%g f2=%g r3@=%08x r4@=%08x from %08x %08x %08x\n", target, xb_frame_number(), GetCurrentThreadId(), args->r[0], args->r[1], args->r[2], args->r[3], args->r[4],
                 args->f[0], args->f[1], trace_word(a3), trace_word(a4),
                 s_depth ? s_stack[(s_depth - 1) & 255] : 0, s_depth > 1 ? s_stack[(s_depth - 2) & 255] : 0, s_depth > 2 ? s_stack[(s_depth - 3) & 255] : 0);
#ifdef XB_TRACE_PARAMS
        trace_params(target, args);
#endif
    }
    if (s_arglog_t == ~0u) {
        const char *e = getenv("XB_ARGLOG");
        s_arglog_c = e && strchr(e, '@') ? (u32)strtoul(strchr(e, '@') + 1, NULL, 16) : 0;
        s_arglog_t = e ? (u32)strtoul(e, NULL, 16) : 0;
    }
    if (s_arglog_t && target == s_arglog_t && (!s_arglog_c || xb_caller(0) == s_arglog_c || xb_caller(1) == s_arglog_c || xb_caller(2) == s_arglog_c)) {
        long n = InterlockedIncrement(&s_argring_n) - 1;
        ArgRec *a = &s_argring[n & 7];
        unsigned k;
        a->tid = GetCurrentThreadId(), a->frame = xb_frame_number();
        for (k = 0; k < 6; k++) a->r[k] = (u32)args->r[k];
        for (k = 0; k < 8; k++) a->w3[k] = trace_word((u32)args->r[0] + 4 * k), a->w4[k] = trace_word((u32)args->r[1] + 4 * k);
        for (k = 0; k < 3; k++) a->up[k] = xb_caller(k);
        if (n < 8) arglog_line("arglog ", n, a);
    }
    {   /* XB_TRACE_DUMP=<bytes>: for a traced call, the words at r4 before it and at r3 after it, when the first word r3 points at comes back a NaN
         * (the first three calls too): which input made a matrix NaN */
        static int dump_n = -1, said;
        u32 pre[64], k, n;
        if (dump_n < 0) dump_n = getenv("XB_TRACE_DUMP") ? (int)strtoul(getenv("XB_TRACE_DUMP"), NULL, 0) : 0;
        n = dump_n > 256 ? 64 : (u32)dump_n / 4;
        if (w && n)
            for (k = 0; k < n; k++) pre[k] = trace_word((u32)args->r[1] + 4 * k);
        r = tc_call_inner(target, args);
        if (w && n && (said < 3 || (getenv("XB_TRACE_DUMP_FROM") && xb_frame_number() >= strtoul(getenv("XB_TRACE_DUMP_FROM"), NULL, 10)) || ((trace_word((u32)args->r[0]) & 0x7f800000u) == 0x7f800000u && said < 13))) {   /* XB_TRACE_DUMP_FROM=frame: every traced call from that frame on */
            said++;
            port_log("trace dump %08x r4 before:", target);
            for (k = 0; k < n; k++) port_log(" %08x", pre[k]);
            port_log("\ntrace dump %08x r3 after:", target);
            for (k = 0; k < 64; k++) port_log(" %08x", trace_word((u32)args->r[0] + 4 * k));
            port_log("\n");
        }
    }
#ifdef XB_FOV_FN
    if (target == XB_FOV_FN && (rd32((u32)args->r[0]) & XB_CAM_WORLD_BIT)) xb_gpu_view_angles((u32)args->r[2], (u32)args->r[3], 1);   /* a world camera's angles, widened (xb_game.h) */
    if (target == XB_FOV_READ) xb_gpu_view_angles((u32)args->r[1], (u32)args->r[2], 0);   /* read back from a projection: the game's own again */
#endif
#ifdef XB_HUD_FIT_FN
    if (target == XB_HUD_FIT_FN) s_last_f *= xb_gpu_view_unwiden((u32)args->r[1] + 0x20u);   /* the HUD's scale from its camera's side plane: the game's own angle's */
#endif
#ifdef XB_SCREEN_FN
    if (target == XB_SCREEN_FN && (u8)args->r[4]) xb_gpu_screen_point((u32)args->r[0], (u32)args->r[1], (u32)args->r[2]);   /* a world point's place on the HUD's canvas, from a widened camera */
#endif
#ifdef XB_XMA_KICK_FN
    if (target == XB_XMA_KICK_FN) xb_xma_kicked((u32)args->r[0]);
#endif
    if (w) port_log("trace ret  %08x -> %llx f1 %g\n", target, r, s_last_f);   /* f1: a float result (a script value's evaluation) */
    return r;
}

static u64 tc_call_inner(u32 target, const TcArgs *args)
{
    return call_with(target, args, NULL);
}

static __forceinline u64 call_with(u32 target, const TcArgs *args, const XbFn *known)
{
    const XbFn *fn;
    const XbImp *imp;
    u64 r3 = 0;
    f64 f1 = 0.0;
    u32 saved = tc_sp;
    unsigned i;
    if (xb_suspends) xb_thread_safe_point();   /* NtSuspendThread stops a thread here (xb_imports.c) */
    s_trace[s_trace_n++ & 31] = target;
    tc_sp = args->sp[0];
    tc_r12 = args->r12[0];
    tc_nv = args->nv;
    s_stack_arg[s_depth & 255][0] = (u32)args->r[0];
    s_stack_arg[s_depth & 255][1] = (u32)args->r[1];
    s_stack_arg[s_depth & 255][2] = (u32)args->r[2];
    s_frame[s_depth & 255] = args;
    s_stack[s_depth++ & 255] = target;
    if (!s_listed) thread_listed();
    if (known) {   /* tc_dcall: the row the caller named, a translated function outside the library ranges (xb_native.py) */
        i = xb_boundary_count;
        fn = known;
    } else if (s_fn_flat && !(target & 3u) && (target - s_fn_lo) >> 2 < s_fn_words && !s_fn_lib_out) {   /* one load: a library entry, a function or neither */
        u32 e = s_fn_flat[(target - s_fn_lo) >> 2];
        i = e == FN_FLAT_LIB ? 0 : xb_boundary_count;
        fn = e && e != FN_FLAT_LIB ? &xb_fn_table[e - 1] : NULL;
    } else {
        for (i = 0; i < xb_boundary_count; i++)
            if (target >= xb_boundary[i].lo && target < xb_boundary[i].hi) break;
        fn = i < xb_boundary_count ? NULL : find_fn(target);
    }
    if (g_perf_live) s_calls[i < xb_boundary_count ? CALL_LIB : fn ? CALL_FN : CALL_IMP]++, xb_prof_call(s_depth > 1 ? s_stack[(s_depth - 2) & 255] : 0u, target);
    if (i < xb_boundary_count) {
        if (!xb_lib_entry(target, args, &r3, &f1)) {
            char d[160];
            sprintf_s(d, sizeof d, "r3=%llx r4=%llx r5=%llx r6=%llx r7=%llx r8=%llx", args->r[0], args->r[1], args->r[2], args->r[3],
                      args->r[4], args->r[5]);
            xb_stop("library_entry", d, target);
        }
    } else if (fn) {
        unsigned t = (unsigned)(fn - xb_fn_table);
        if (!s_touched) s_touched = (unsigned char *)calloc(xb_fn_count, 1);
        if (!s_touched[t]) { s_touched[t] = 1; if (s_touched_n < 48) s_first[s_touched_n] = target; s_touched_n++; }
        /* A body that never writes r3 is void and leaves this alone, and on the console r3 still holds what it came in with: 82e21458 reads a bool through the pointer its
         * comparer 82db14a8 got, which that comparer only writes to */
        r3 = args->r[0];
        fn->fn(args->r, args->f, &r3, &f1);
    } else if ((imp = find_imp(target)) != NULL) {
        if (!xb_import_call(imp, args, &r3, &f1)) {
            char d[160];
            sprintf_s(d, sizeof d, "%s #%u %s thunk %08x r3=%llx r4=%llx r5=%llx r6=%llx", xb_lib_name[imp->lib], imp->ord,
                      xb_export_name(xb_lib_name[imp->lib], imp->ord), imp->thunk, args->r[0], args->r[1], args->r[2], args->r[3]);
            xb_stop("import", d, ((u32)imp->lib << 16) | imp->ord);
        }
        if (s_imp_calls && imp >= xb_imp_table && imp < xb_imp_table + xb_imp_count) {
            InterlockedIncrement(&s_imp_calls[imp - xb_imp_table]);
            s_imp_last[imp - xb_imp_table] = r3;
        }
    } else {
        char d[160];
        sprintf_s(d, sizeof d, "r3=%llx r4=%llx r5=%llx r6=%llx", args->r[0], args->r[1], args->r[2], args->r[3]);
        xb_stop("missing_function", d, target);
    }
    s_depth--;
    s_last_r = r3;
    s_last_f = f1;
    tc_sp = saved;
    return r3;
}

/* tools/xb_dglue.py's direct_glue: a nativised copy calls a direct target's glue xg_ADDR itself, with the address and its table row's
 * index as constants, between xd_enter and xd_leave, which do call_with's bookkeeping for a translated function (the `fn` branch) and
 * nothing else: no row is loaded and no indirect call made (one `call rax` site in call_with served every direct call, and its target
 * was predicted badly). The game's hooked targets (xb_game.h) keep tc_dcall. xb_dglue: -1 not decided, 0 tc_dcall (diagnostics, XB_DCALL
 * other than on, XB_DGLUE=0), 1 on, 2 on and each call's constants checked against the table and the lookup (XB_DGLUE_CHECK=1). */
int xb_dglue = -1;
static volatile LONG64 s_dglue_checked;
static void dglue_decide(void)
{
    const char *e = getenv("XB_DGLUE"), *c = getenv("XB_DGLUE_CHECK");
    if (s_dcall < 0) s_dcall = dcall_mode();
    if (s_diag < 0) s_diag = diag_any();
    xb_dglue = s_dcall != 1 || s_diag || (e && !strcmp(e, "0")) ? 0 : c && !strcmp(c, "1") ? 2 : 1;
    port_log("direct glue calls: %s\n", xb_dglue == 0 ? "off (tc_dcall)" : xb_dglue == 2 ? "on, checked (XB_DGLUE_CHECK=1)" : "on");
}
int xb_dglue_mode(void) { if (xb_dglue < 0) dglue_decide(); return xb_dglue; }
static __declspec(noinline) void dglue_check(u32 target, unsigned k, XbThunk g)   /* out of line: its report buffer gave xd_enter a 176-byte frame */
{
    if (k >= xb_fn_count || xb_fn_table[k].addr != target || xb_fn_table[k].fn != g) {
        char d[120];
        sprintf_s(d, sizeof d, "row %u of %u: %08x", k, xb_fn_count, k < xb_fn_count ? xb_fn_table[k].addr : 0u);
        xb_stop("direct_glue", d, target);
    }
    dcall_check(target, &xb_fn_table[k]);   /* and the lookup finds that row, outside the library ranges */
    InterlockedIncrement64(&s_dglue_checked);
}
void xb_dglue_report(const char *when)
{
    if (xb_dglue == 2) port_log("direct glue calls checked %s: %lld, 0 differ from the table and the lookup\n", when, (long long)s_dglue_checked);
}
/* xd_enter is split in two. xd_enter_full is the whole bookkeeping as it was; xd_enter's fast path does the same stores in the same
 * order with no call before its return, so MSVC saves no register for it (the full one saved six, a seventh of its time on the draw
 * thread, 2026-12-09). Rare work leaves for the full path before anything is stored (the check mode, a suspend pending, a thread not
 * listed yet, the touched list not made, XB_LEAN_ENTER=0) or for xd_enter_tail after (the sampler's counts, a function's first call). */
int s_lean = -1;   /* -1 not read, 0 off (XB_LEAN_ENTER=0: the full path every call), 1 on */
int xb_call_fuse = -1;   /* the copies' fused entries xe_ADDR (xb_enter.h): -1 not read, 0 off (XB_FUSE=0: xd_go as before), 1 on */
static __declspec(noinline) u32 xd_enter_full(u32 target, unsigned k, XbThunk g, const TcArgs *args);
__declspec(noinline) u32 xd_enter_tail(u32 saved, u32 target, unsigned k)
{
    if (g_perf_live) s_calls[CALL_FN]++, xb_prof_call(s_depth > 1 ? s_stack[(s_depth - 2) & 255] : 0u, target);
    if (!s_touched[k]) { s_touched[k] = 1; if (s_touched_n < 48) s_first[s_touched_n] = target; s_touched_n++; }
    return saved;
}
#include "xb_enter.h"
u32 xd_enter(u32 target, unsigned k, XbThunk g, const TcArgs *args)
{
    if (s_lean != 1 || xb_dglue == 2 || xb_suspends || !s_listed || !s_touched) return xd_enter_full(target, k, g, args);
    return xe_enter(target, k, args);
}
static __declspec(noinline) u32 xd_enter_full(u32 target, unsigned k, XbThunk g, const TcArgs *args)
{
    u32 saved = tc_sp;
    if (s_lean < 0) {
        const char *e = getenv("XB_LEAN_ENTER"), *f = getenv("XB_FUSE");
        s_lean = (e && !strcmp(e, "0")) || xb_largs == 2 ? 0 : 1;   /* XB_LARGS_CHECK=1: the fused entries' check is on their full path */
        xb_call_fuse = f && !strcmp(f, "0") ? 0 : 1;
        port_log("direct glue bookkeeping: %s; fused entries: %s\n", s_lean ? "lean fast path" :
                 xb_largs == 2 ? "full path every call (XB_LARGS_CHECK=1)" : "full path every call (XB_LEAN_ENTER=0)", xb_call_fuse ? "on" : "off (XB_FUSE=0)");
    }
    if (xb_dglue == 2) dglue_check(target, k, g);
    if (xb_suspends) xb_thread_safe_point();
    s_trace[s_trace_n++ & 31] = target;
    tc_sp = args->sp[0];
    tc_r12 = args->r12[0];
    tc_nv = args->nv;
    s_stack_arg[s_depth & 255][0] = (u32)args->r[0];
    s_stack_arg[s_depth & 255][1] = (u32)args->r[1];
    s_stack_arg[s_depth & 255][2] = (u32)args->r[2];
    s_frame[s_depth & 255] = args;
    s_stack[s_depth++ & 255] = target;
    if (!s_listed) thread_listed();
    if (g_perf_live) s_calls[CALL_FN]++, xb_prof_call(s_depth > 1 ? s_stack[(s_depth - 2) & 255] : 0u, target);
    if (!s_touched) s_touched = (unsigned char *)calloc(xb_fn_count, 1);
    if (!s_touched[k]) { s_touched[k] = 1; if (s_touched_n < 48) s_first[s_touched_n] = target; s_touched_n++; }
    return saved;
}
u64 xd_leave(u32 saved, u64 r3, f64 f1)
{
    s_depth--;
    s_last_r = r3;
    s_last_f = f1;
    tc_sp = saved;
    return r3;
}

/* tools/xb_dglue.py's call_cache: a nativised copy's call through a register keeps, in a word of its own, the target it last reached
 * and that target's table row (row << 32 | target), and calls the row's glue between xd_enter and xd_leave as a direct call does: no
 * lookup, no tc_call frame, no shared indirect call. xi_resolve fills the word on a target the word does not hold. A target tc_call
 * treats as more than a translated function (a library entry, an import, none, a hooked one: call_hooked's), and every target while
 * the direct glue is off (diagnostics, XB_DCALL other than on, XB_DGLUE=0) or XB_ICACHE=0, gets row ~0: tc_call, as before. Under
 * XB_DGLUE_CHECK=1 xd_enter checks each cached call's row against the table and the lookup. */
static int s_icache = -1;   /* -1 not read, 0 off (XB_ICACHE=0), 1 on */
static volatile LONG64 s_icache_rows, s_icache_tc;
static int call_is_hooked(u32 t)
{
#ifdef XB_XMA_LOCK_FN
    if (t == XB_XMA_LOCK_FN) return 1;
#endif
#ifdef XB_XMA_KICK_FN
    if (t == XB_XMA_KICK_FN) return 1;
#endif
#ifdef XB_FOV_FN
    if (t == XB_FOV_FN || t == XB_FOV_READ) return 1;
#endif
#ifdef XB_HUD_FIT_FN
    if (t == XB_HUD_FIT_FN) return 1;
#endif
#ifdef XB_SCREEN_FN
    if (t == XB_SCREEN_FN) return 1;
#endif
    (void)t;
    return 0;
}
u64 xi_resolve(u32 target)
{
    const XbFn *fn;
    unsigned i;
    if (s_icache < 0) {
        const char *e = getenv("XB_ICACHE");
        s_icache = e && !strcmp(e, "0") ? 0 : 1;
        port_log("calls through a register: %s\n", s_icache && xb_dglue_mode() ? "cached per call site" : "tc_call (XB_ICACHE=0 or the direct glue off)");
    }
    if (!s_icache || !xb_dglue_mode() || call_is_hooked(target)) return InterlockedIncrement64(&s_icache_tc), ((u64)~0u << 32) | target;
    if (!s_fn_flat_tried) fn_flat_make();
    if (s_fn_flat && !(target & 3u) && (target - s_fn_lo) >> 2 < s_fn_words && !s_fn_lib_out) {   /* call_with's lookup */
        u32 e = s_fn_flat[(target - s_fn_lo) >> 2];
        fn = e && e != FN_FLAT_LIB ? &xb_fn_table[e - 1] : NULL;
    } else {
        for (i = 0; i < xb_boundary_count; i++)
            if (target >= xb_boundary[i].lo && target < xb_boundary[i].hi) break;
        fn = i < xb_boundary_count ? NULL : find_fn(target);
    }
    if (!fn) return InterlockedIncrement64(&s_icache_tc), ((u64)~0u << 32) | target;
    InterlockedIncrement64(&s_icache_rows);
    return ((u64)(unsigned)(fn - xb_fn_table) << 32) | target;
}
void xb_icache_report(const char *when)
{
    if (s_icache >= 0) port_log("calls through a register %s: %lld cache fills with a row, %lld left to tc_call\n", when,
                                (long long)s_icache_rows, (long long)s_icache_tc);
}

#include "xb_jmp.h"   /* the game's setjmp and longjmp: xb_setjmp_slot, xb_setjmp_landed, xb_longjmp */
#include "xb_eh.h"    /* the game's C++ throw and catch: xb_eh_slot, xb_eh_landed, xb_eh_sp, xb_eh_raise */

f64 tc_callf(u32 target, const TcArgs *args)
{
    (void)tc_call(target, args);
    return s_last_f;
}

u64 tc_lastr(void) { return s_last_r; }
f64 tc_lastf(void) { return s_last_f; }

/* The guest function a thread started in (the bottom of its call stack), for XB_WAIT_STATS (xb_wait_stats.h): this thread's, and a host thread
 * id's (a critical section's owner). 0 when the thread has made no guest call or is not listed */
u32 xb_thread_entry(void)
{
    return s_depth ? s_stack[0] : 0;
}

u32 xb_thread_entry_of(unsigned long tid)
{
    long k, n = s_thread_n < 64 ? s_thread_n : 64;
    for (k = 0; k < n; k++)
        if (s_threads[k].id == tid && s_threads[k].stack && *s_threads[k].depth) return s_threads[k].stack[0];
    return 0;
}
