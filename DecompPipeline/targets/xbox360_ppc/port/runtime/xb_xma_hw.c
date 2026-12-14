/* Too Human's own XMA driver (xb_game.h, XB_XMA_WINDOW) drives the console's XMA decoder through registers, which the kit keeps as plain memory at
 * 0x7FEA0000. This is a decoder behind them: XMACreateContext hands out contexts from an array whose physical address is in register 0x1800, as on the
 * console, and a host thread consumes each context's input buffers and fills its output ring, a frame (512 samples) for each frame the packets hold: decoded
 * through xma_decoder.dll (decoded(), below), mono or stereo, or silence without the library (or, for a stereo voice, with a build too old for one). The game's voices then play out and end as they would. XB_XMA_SILENT=1 leaves every voice silent; XB_XMA_NONE=1 refuses every context.
 *
 * Nearest existing: xb_xma_dll.c, which decodes whole XACT waves for Mega Man 10; Too Human feeds the hardware's contexts itself, packet by packet.
 *
 * A context is 64 bytes, big-endian words (the layout Xenia documents, which the driver's set-up at 82a06534 matches: index = (physical - array) / 64):
 *   +0  input buffer 0 packets (bits 0..11), buffer 0 valid (20), buffer 1 valid (21), output blocks (22..26), output write offset (27..31)
 *   +4  input buffer 1 packets (0..11), sample rate (27..28), stereo (29), output valid (31)
 *   +8  input read offset in bits (0..25)          +16 current input buffer (31)
 *   +20 input buffer 0, +24 input buffer 1, +28 output buffer: physical addresses
 *   +36 output read offset (0..4)
 * The registers are not watched: two kicks written to one word before a look would leave one, so a context works whenever its output is valid and an
 * input buffer is, as the decoder does for an enabled one. The driver's busy test (82a06940 reads 0x1818) sees 0, never one of its contexts. */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "xb.h"
#include "xb_game.h"
#include "xb_xma_dll.h"

#ifdef XB_XMA_WINDOW
#define XMA_REGS 0x7FEA0000u
#define XMA_CONTEXTS 320u
#define PACKET_BYTES 2048u
#define BLOCK_BYTES 256u

static u32 s_array;                       /* guest address of context 0 */
static volatile LONG s_used[XMA_CONTEXTS];
static struct { u32 off, frames_left; } s_at[XMA_CONTEXTS];
static volatile LONG64 s_frames, s_buffers;
static volatile LONG s_kinds[2][4];       /* voices that made a frame, by stereo and sample rate (24, 32, 44.1, 48 kHz), for the report */
static volatile LONG s_counted[XMA_CONTEXTS];

static u32 guest_of(u32 phys) { return phys + 0x20000000u; }   /* MmGetPhysicalAddress (import 190) is the address less the base */

/* A word of the context written back only if the driver has not written it since it was read: the driver's own change wins, and the next look sees it */
static int put(u32 at, u32 was, u32 now)
{
    return was == now || (u32)InterlockedCompareExchange((volatile LONG *)(tc_base + at), (LONG)_byteswap_ulong(now), (LONG)_byteswap_ulong(was)) ==
                             _byteswap_ulong(was);
}

/* A voice decoded (xma_decoder.dll's packet-fed functions): the stream's packets are copied in order into a window of a few, across the two input
 * buffers, and each frame comes out as 512 big-endian 16-bit samples a channel, four blocks of the output ring for a mono voice and eight for a stereo one,
 * its two channels' samples taking turns (left first), as the console's decoder writes them (and Xenia's). A packet used up leaves the window; a buffer used up is
 * given back (its valid bit cleared) and the other one is current. The read offset written back is the next frame's bit in the current buffer; any other value
 * there next time means the driver set it (a new voice), and the voice starts again. */
#define WINDOW 4u
typedef struct {
    void *dec;                            /* the decoder's stream */
    u32 n, pos;                           /* packets in the window, and the next frame's bit in it */
    u32 buf, pkt, addr;                   /* the current input buffer, its packet that window packet 0 is, and its address */
    u32 ch, rate;                         /* channels: 1, or 2 for a stereo voice; the sample rate's code (word 1 bits 27..28) */
    int carry;                            /* the buffer used up ended inside a frame: the window keeps its packets (pkt counts back from the next buffer's
                                           * first, as a negative number) and the next buffer the driver gives finishes it, the decoder not started again.
                                           * A stream given a buffer at a time (pmga2's music, 64 KB blocks) has a frame across each pair; starting again at
                                           * each block lost that frame and the decoder's overlap, a 10 ms dropout every 2.3 s */
    u32 off;                              /* the read offset last written */
    int sync;                             /* the next frame starts at window packet 0's own first frame */
    u32 made, empty;                      /* frames made since the voice began; looks that found its ring empty after its first frames */
    u32 skip;                             /* subframes of the next frame left out: a loop's start (word 1 bits 17..19) */
    u32 seen[6];                          /* XB_XMA_TRACE: the words as last written (0, 1, 2, 4) and the two buffers' addresses */
    u8 win[WINDOW * PACKET_BYTES];
} Voice;
static Voice *s_voice;                    /* NULL with XB_XMA_SILENT: every voice silent, as before the decoder */
static volatile LONG64 s_decoded, s_bad, s_empty, s_loops;
static LONGLONG s_gap_ms;                 /* the decoder thread's longest time between two looks at every context */
static u32 s_trace;                       /* XB_XMA_TRACE=N: every change the driver makes to voice N's context, logged */
static unsigned long long trace_us(void);
static int s_xlog = -1;                   /* XB_XMA_LOG=1: each voice's set-up, and a voice's ring found empty (the game's mixer read past what was made) */

static int decoded(u32 i, u32 c, u32 d0, u32 d1, u32 d2, u32 d4)
{
    static const u32 rates[4] = {24000u, 32000u, 44100u, 48000u};
    Voice *v = &s_voice[i];
    u32 n0 = d0, n1 = d1, n2 = d2, n4 = d4, blocks = d0 >> 22 & 31u, out = guest_of(rd32(c + 28u)), cur = d4 >> 31, ch = (d1 >> 29 & 1u) + 1u;
    float pcm[512 * 2];
    if (s_trace == i + 1u) {
        u32 now[6] = {d0, d1, d2, d4, rd32(c + 20u), rd32(c + 24u)};
        if (memcmp(now, v->seen, sizeof now)) {
            port_log("xma trace %u at %llu us: driver %08x %08x %08x %08x bufs %08x %08x (we left %08x %08x %08x %08x), ring rd %u wr %u, made %u\n", i, trace_us(),
                     d0, d1, d2, d4, now[4], now[5], v->seen[0], v->seen[1], v->seen[2], v->seen[3], rd32(c + 36u) & 31u, d0 >> 27, v->made);
            memcpy(v->seen, now, sizeof now);
        }
    }
    if (!(n0 >> (20u + cur) & 1u)) {
        if (!(n0 >> (21u - cur) & 1u)) return 1;                  /* neither buffer: the voice waits for more */
        n4 ^= 1u << 31, cur ^= 1u, n2 = (n2 & ~0x3ffffffu) | 32u;
    }
    if (v->carry && (n2 & 0x3ffffffu) == 32u && v->ch == ch && v->rate == (d1 >> 27 & 3u)) {   /* the next buffer: the frame carried on into it */
        v->carry = 0, v->buf = cur, v->addr = rd32(c + (cur ? 24u : 20u)), v->off = 32u;
        if (s_trace == i + 1u) port_log("xma trace %u: buffer %u at %08x carries on the stream, %u packet(s) kept\n", i, cur, v->addr, v->n);
    } else if (v->carry || v->off != (n2 & 0x3ffffffu) || v->buf != cur || v->addr != rd32(c + (cur ? 24u : 20u)) || v->ch != ch) {
        u32 off = n2 & 0x3ffffffu;
        void *dec = xb_xma_packets_open(v->dec, rates[d1 >> 27 & 3u], ch);
        if (!dec) return 0;
        v->dec = dec, v->ch = ch, v->rate = d1 >> 27 & 3u, v->carry = 0, v->n = 0, v->buf = cur, v->addr = rd32(c + (cur ? 24u : 20u)), v->pkt = off / (PACKET_BYTES * 8u), v->pos = off % (PACKET_BYTES * 8u);
        v->sync = v->pos <= 32u, v->skip = 0;
        if (s_xlog && v->made)
            port_log("xma: voice %u ended after %u frames, %u looks found its ring empty\n", i, v->made, v->empty);
        v->made = 0, v->empty = 0;
        if (s_trace == i + 1u) {
            const u8 *b = tc_base + guest_of(v->addr) + 16u;
            port_log("xma trace %u: starts buffer %u at %08x, packet %u, its bytes 16..31 %02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x\n", i, cur, v->addr,
                     v->pkt, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
        }
        if (s_xlog)
            port_log("xma: voice %u: %u channel(s) at %u Hz, ring %u blocks, packets %u+%u, read offset %u, loop count %u start %u end %u, subframes end %u skip %u count %u, work %08x, word 9 %08x, context %08x\n",
                     i, ch, rates[d1 >> 27 & 3u], blocks, d0 & 0xfffu, d1 & 0xfffu, off, d0 >> 12 & 0xffu, rd32(c + 12u) & 0x3ffffffu, d4 & 0x3ffffffu,
                     d1 >> 12 & 3u, d1 >> 17 & 7u, d1 >> 20 & 15u, rd32(c + 32u), rd32(c + 36u), c);
    }
    if (v->made > 4u && (rd32(c + 36u) & 31u) == d0 >> 27) {
        v->empty++, InterlockedIncrement64(&s_empty);
        if (s_xlog && v->empty <= 3u) port_log("xma: voice %u ring empty at frame %u\n", i, v->made);
    }
    for (unsigned steps = 0; steps < 16u; steps++) {
        u32 count = cur ? d1 & 0xfffu : d0 & 0xfffu, other = cur ^ 1u, wr, rd, r, final;
        while (v->n < WINDOW) {                                   /* the window filled from this buffer, then the other one if it is valid */
            u32 k = v->pkt + v->n, from;
            if (k < count) from = guest_of(v->addr) + k * PACKET_BYTES;
            else if (n0 >> (20u + other) & 1u && k - count < (other ? d1 & 0xfffu : d0 & 0xfffu)) from = guest_of(rd32(c + (other ? 24u : 20u))) + (k - count) * PACKET_BYTES;
            else break;
            memcpy(v->win + v->n * PACKET_BYTES, tc_base + from, PACKET_BYTES);
            v->n++;
        }
        if (!v->n) break;
        if (v->sync) {
            u32 first = (u32)v->win[0] << 24 | (u32)v->win[1] << 16 | (u32)v->win[2] << 8 | v->win[3];
            first = first >> 11 & 0x7fffu;
            v->sync = 0;
            v->pos = first == 0x7fffu ? PACKET_BYTES * 8u : 32u + first;   /* no frame starts in it: the next packet */
        }
        final = v->n < WINDOW && !(n0 >> (20u + other) & 1u);          /* no more packets until the driver gives some */
        wr = n0 >> 27, rd = rd32(c + 36u) & 31u;
        if (v->pos < PACKET_BYTES * 8u) {
            /* The frame's subframes (128 samples a channel) written: from the skip the driver asked for (the padding, word 1 bits 24..26, at a voice's
             * start) or a loop's start left, to the loop's last subframe (word 1 bits 12..13) when this is the loop's end frame (its bit, word 4, with
             * loops left, word 0 bits 12..19), as Xenia's decoder does. After that frame the voice goes back to the loop's start (word 3), skipping
             * word 1 bits 17..19 subframes there; 255 loops for ever, any other count goes down by one (the game's library counts its buffers' ends
             * by it) */
            u32 at = v->pkt * PACKET_BYTES * 8u + v->pos, loops = n0 >> 12 & 0xffu, end = n4 & 0x3ffffffu;
            int loop_end = loops && end >= 32u && at == end;
            u32 s1 = loop_end ? (n1 >> 12 & 3u) + 1u : 4u, s0 = v->skip > (n1 >> 24 & 7u) ? v->skip : n1 >> 24 & 7u;
            if (s0 > s1) s0 = s1;
            if ((rd + blocks - wr - 1u) % blocks < (s1 - s0) * ch) break;   /* the game's mixer has not read the ring yet */
            r = (u32)xb_xma_packets_frame(v->dec, v->win, v->n * PACKET_BYTES * 8u, &v->pos, (int)final, pcm);
            if (r == 0u) break;
            if (r == 1u) {
                for (u32 k = s0 * 128u * ch, w = 0; k < s1 * 128u * ch; k++, w++) {   /* k: the k-th sample of the frame, channel k % ch of sample k / ch */
                    float f = pcm[k % ch * 512u + k / ch];
                    s32 q = f >= 32767.0f ? 32767 : f <= -32768.0f ? -32768 : (s32)f;
                    u8 *o = tc_base + out + (wr + w / 128u) % blocks * BLOCK_BYTES + w % 128u * 2u;
                    o[0] = (u8)((u32)q >> 8), o[1] = (u8)q;
                }
                n0 = (n0 & 0x07ffffffu) | ((wr + (s1 - s0) * ch) % blocks << 27);
                n1 &= ~(7u << 24), v->skip = 0;
                InterlockedIncrement64(&s_decoded);
                v->made++;
                if (!InterlockedExchange(&s_counted[i], 1)) InterlockedIncrement(&s_kinds[ch - 1u][d1 >> 27 & 3u]);
                if (loop_end) {
                    u32 to = rd32(c + 12u) & 0x3ffffffu;
                    to = to < 32u ? 32u : to;
                    if (loops != 255u) n0 = (n0 & ~0xff000u) | (loops - 1u) << 12;
                    v->pkt = to / (PACKET_BYTES * 8u), v->pos = to % (PACKET_BYTES * 8u), v->n = 0, v->skip = n1 >> 17 & 7u;
                    InterlockedIncrement64(&s_loops);
                    continue;                                          /* the window filled again from the loop's start */
                }
            } else if (r == 2u && (s32)(v->pkt + v->n) >= (s32)count) {   /* the buffer ends inside a frame (or in padding): given back, its packets kept */
                n0 &= ~(1u << (20u + cur)), n4 ^= 1u << 31, cur ^= 1u;
                v->carry = 1, v->pkt = 0u - v->n, v->buf = cur, v->addr = rd32(c + (cur ? 24u : 20u));
                InterlockedIncrement64(&s_buffers);
                if (s_trace == i + 1u) port_log("xma trace %u: buffer used up inside a frame at %llu us after %u frames\n", i, trace_us(), v->made);
                break;
            } else {                                                   /* ended (2), or a frame that cannot be read (-1): the packets are used up */
                if (r != 2u) InterlockedIncrement64(&s_bad), v->sync = 1, v->pos = PACKET_BYTES * 8u;
                else v->pos = v->n * PACKET_BYTES * 8u;
            }
        }
        while (v->pos >= PACKET_BYTES * 8u && v->n) {                  /* packets used up leave the window; a buffer used up is given back */
            memmove(v->win, v->win + PACKET_BYTES, (v->n - 1u) * PACKET_BYTES);
            v->n--, v->pos -= PACKET_BYTES * 8u, v->pkt++;
            if ((s32)v->pkt >= (s32)count) {                           /* signed: packets carried from the last buffer count from below 0 */
                n0 &= ~(1u << (20u + cur)), n4 ^= 1u << 31, cur ^= 1u;
                v->pkt = 0, v->buf = cur, v->addr = rd32(c + (cur ? 24u : 20u)), count = cur ? d1 & 0xfffu : d0 & 0xfffu;
                InterlockedIncrement64(&s_buffers);
                if (s_trace == i + 1u) port_log("xma trace %u: buffer used up at %llu us after %u frames; the other %s\n", i, trace_us(), v->made, n0 >> (20u + cur) & 1u ? "follows" : "is not valid");
                if (!(n0 >> (20u + cur) & 1u)) v->n = 0;                /* nothing after it: the next valid buffer starts afresh */
            }
        }
    }
    v->off = (s32)v->pkt < 0 ? 32u : v->pkt * PACKET_BYTES * 8u + (v->pos < PACKET_BYTES * 8u ? v->pos : 0u);   /* in carried packets: the buffer's start */
    n2 = (n2 & ~0x3ffffffu) | v->off;
    if (put(c, d0, n0)) (void)(put(c + 4u, d1, n1) && put(c + 8u, d2, n2) && put(c + 16u, d4, n4));
    else v->off = ~0u, v->carry = 0;                                              /* the driver wrote the context meanwhile: start again from what it holds */
    v->seen[0] = rd32(c), v->seen[1] = rd32(c + 4u), v->seen[2] = rd32(c + 8u), v->seen[3] = rd32(c + 16u), v->seen[4] = rd32(c + 20u), v->seen[5] = rd32(c + 24u);
    return 1;
}

/* One context: as many frames as there are packets for and room in the output ring, one block always left free (equal offsets are an empty ring) */
static void work(u32 i)
{
    u32 c = s_array + i * 64u, d0 = rd32(c), d1 = rd32(c + 4u), d2 = rd32(c + 8u), d4 = rd32(c + 16u), n0 = d0, n2 = d2, n4 = d4;
    u32 blocks = d0 >> 22 & 31u, need = d1 >> 29 & 1u ? 8u : 4u, out = guest_of(rd32(c + 28u));
    unsigned steps;
    if (!(d1 >> 31) || !blocks) return;
    if (s_voice && decoded(i, c, d0, d1, d2, d4)) return;
    for (steps = 0; steps < 64u; steps++) {
        u32 cur = n4 >> 31, valid = n0 >> (20u + cur) & 1u, packets = cur ? d1 & 0xfffu : n0 & 0xfffu;
        u32 buf = guest_of(rd32(c + (cur ? 24u : 20u))), off = n2 & 0x3ffffffu, packet, wr, rd, room;
        if (!valid) {
            if (!(n0 >> (21u - cur) & 1u)) break;                 /* neither buffer: the voice waits for more */
            n4 ^= 1u << 31, n2 = (n2 & ~0x3ffffffu) | 32u;
            continue;
        }
        if (off < 32u) off = 32u;
        packet = off / (PACKET_BYTES * 8u);
        if (packet >= packets) {                                  /* the buffer is used up: given back, and the other one next */
            n0 &= ~(1u << (20u + cur)), n4 ^= 1u << 31, n2 = (n2 & ~0x3ffffffu) | 32u;
            InterlockedIncrement64(&s_buffers);
            continue;
        }
        if (s_at[i].off != off) s_at[i].off = off, s_at[i].frames_left = rd32(buf + packet * PACKET_BYTES) >> 26;   /* the frames that start in it */
        if (!s_at[i].frames_left) {
            n2 = (n2 & ~0x3ffffffu) | ((packet + 1u) * PACKET_BYTES * 8u + 32u);
            continue;
        }
        wr = n0 >> 27, rd = rd32(c + 36u) & 31u;
        room = (rd + blocks - wr - 1u) % blocks;
        if (room < need) break;                                   /* the game's mixer has not read the ring yet */
        for (u32 b = 0; b < need; b++) memset(tc_base + out + (wr + b) % blocks * BLOCK_BYTES, 0, BLOCK_BYTES);
        n0 = (n0 & 0x07ffffffu) | ((wr + need) % blocks << 27);
        s_at[i].frames_left--;
        if (!InterlockedExchange(&s_counted[i], 1)) InterlockedIncrement(&s_kinds[d1 >> 29 & 1u][d1 >> 27 & 3u]);
        InterlockedIncrement64(&s_frames);
    }
    if (put(c, d0, n0)) (void)(put(c + 8u, d2, n2) && put(c + 16u, d4, n4));
}

/* A game whose own XAudio2 keeps a copy of each context (xb_game.h XB_XMA_LOCK_FN, XB_XMA_KICK_FN; pmga2) runs the console's protocol each audio
 * frame: its lock function locks every context (register 0x1A40) and copies each one's first 16 bytes into its copy; its voices are worked from the
 * copies; its kick function writes the changed parts back and kicks the contexts (register 0x1940). The console's decoder works a context between a
 * kick and the next lock, never while it is locked. Here a kicked context is decoded right after its kick, on the kicking thread (as Xenia does), and the
 * lock function and the decoding never overlap (s_hold). Decoding a context while the library held it let the library's next write-back undo it: a
 * buffer the decoder had given back was valid again (the title music played its first 64 KB twice, then stalled), and the decoder thread's 15 ms
 * looks left rings empty (dropouts) */
static SRWLOCK s_hold = SRWLOCK_INIT;
static volatile LONG s_kicked[XMA_CONTEXTS];     /* a context the library kicks: decoded at its kicks only */
static volatile LONG64 s_kicks;

static unsigned long long trace_us(void)
{
    LARGE_INTEGER f, t;
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&t);
    return (unsigned long long)(t.QuadPart / (f.QuadPart / 1000000));
}

void xb_xma_hold(int on)
{
    if (s_trace && on && s_array) {
        u32 c = s_array + (s_trace - 1u) * 64u;
        port_log("xma trace %u: lock at %llu us, thread %lu, context %08x %08x\n", s_trace - 1u, trace_us(), GetCurrentThreadId(), rd32(c), rd32(c + 16u));
    }
    if (on) AcquireSRWLockExclusive(&s_hold);
    else ReleaseSRWLockExclusive(&s_hold);
}

/* After the kick function: set is its context set, { u32 count, flags, the contexts' copies (XB_XMA_SET_STRIDE bytes each, the context's address at
 * XB_XMA_SET_CONTEXT) } */
void xb_xma_kicked(u32 set)
{
#ifdef XB_XMA_KICK_FN
    u32 n = rd32(set), table = rd32(set + 8u);
    if (!s_array || n > 16u) return;
    AcquireSRWLockExclusive(&s_hold);
    for (u32 k = 0; k < n; k++) {
        u32 c = rd32(table + k * XB_XMA_SET_STRIDE + XB_XMA_SET_CONTEXT), i = (c - s_array) / 64u;
        if (c < s_array || i >= XMA_CONTEXTS || !s_used[i]) continue;
        InterlockedExchange(&s_kicked[i], 1);
        if (s_trace == i + 1u) port_log("xma trace %u: kick at %llu us, thread %lu, set flags %08x, copy %08x, context %08x %08x\n", i, trace_us(), GetCurrentThreadId(), rd32(set + 4u),
                                        rd32(table + k * XB_XMA_SET_STRIDE), rd32(c), rd32(c + 16u));
        InterlockedIncrement64(&s_kicks);
        work(i);
    }
    ReleaseSRWLockExclusive(&s_hold);
#else
    (void)set;
#endif
}

static DWORD WINAPI decoder(LPVOID p)
{
    LARGE_INTEGER f, was, now;
    (void)p;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&was);
    for (;;) {
        AcquireSRWLockExclusive(&s_hold);
        for (u32 i = 0; i < XMA_CONTEXTS; i++)
            if (s_used[i] && !s_kicked[i]) work(i);
        ReleaseSRWLockExclusive(&s_hold);
        Sleep(1);
        QueryPerformanceCounter(&now);
        if ((now.QuadPart - was.QuadPart) * 1000 / f.QuadPart > s_gap_ms) s_gap_ms = (now.QuadPart - was.QuadPart) * 1000 / f.QuadPart;
        was = now;
    }
}

/* The context array, its address in register 0x1800 and the decoder thread: at the first XMACreateContext, or at the start for a game whose library
 * reads the register before its first context (xb_game.h XB_XMA_ARRAY_AT_START, pmga2: 8232d590 keeps it at 8287d908 and works out each context's
 * index from it; read as 0, every index was 15360, past its 320-entry table, so the library's per-frame refresh of its copies never found one) */
static SRWLOCK s_create = SRWLOCK_INIT;

static void array_make(void)
{
    if (!s_array) {
        s_array = xb_alloc_block(XMA_CONTEXTS * 64u, 0x1000u);
        s_xlog = getenv("XB_XMA_LOG") != NULL;
        s_trace = getenv("XB_XMA_TRACE") ? (u32)atoi(getenv("XB_XMA_TRACE")) + 1u : 0u;
        *(u32 *)(tc_base + XMA_REGS + 0x1800u) = s_array & 0x1fffffffu;   /* little-endian, as the driver reads it (lwbrx at 829fdbdc) */
        if (!getenv("XB_XMA_SILENT") && (s_voice = calloc(XMA_CONTEXTS, sizeof *s_voice)) != NULL)
            for (u32 k = 0; k < XMA_CONTEXTS; k++) s_voice[k].off = ~0u, s_voice[k].carry = 0;
        CreateThread(NULL, 1u << 20, decoder, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
        port_log("xma: %u contexts at %08x (register 0x1800 = %08x): %s\n", XMA_CONTEXTS, s_array, s_array & 0x1fffffffu,
                 s_voice ? "voices decoded when xma_decoder.dll can (stereo ones need its xma_packets_open_channels)" : "every voice silent (XB_XMA_SILENT)");
    }
}

void xb_xma_start(void)
{
    AcquireSRWLockExclusive(&s_create);
    array_make();
    ReleaseSRWLockExclusive(&s_create);
}

/* XMACreateContext(u32 *context out): 0, or E_OUTOFMEMORY (0x8007000E) with every context in use */
u32 xb_xma_create(u32 out_p)
{
    u32 i;
    if (getenv("XB_XMA_NONE")) return 0x8007000Eu;   /* E_OUTOFMEMORY, the kernel's answer with every context in use */
    AcquireSRWLockExclusive(&s_create);
    array_make();
    for (i = 0; i < XMA_CONTEXTS && s_used[i]; i++) {}
    if (i < XMA_CONTEXTS) {
        memset(tc_base + s_array + i * 64u, 0, 64u);
        s_at[i].off = ~0u;
        InterlockedExchange(&s_counted[i], 0);
        InterlockedExchange(&s_kicked[i], 0);
        if (s_voice) s_voice[i].off = ~0u, s_voice[i].carry = 0;
        InterlockedExchange(&s_used[i], 1);
        wr32(out_p, s_array + i * 64u);
    }
    ReleaseSRWLockExclusive(&s_create);
    return i < XMA_CONTEXTS ? 0u : 0x8007000Eu;
}

/* XMAReleaseContext(context) */
void xb_xma_release(u32 context)
{
    u32 i = (context - s_array) / 64u;
    if (s_array && context >= s_array && i < XMA_CONTEXTS) InterlockedExchange(&s_used[i], 0);
}

/* For the run's last lines */
void xb_xma_report(void)
{
    if (!s_array) return;
    port_log("xma: %lld frames decoded, %lld silent frames made, %lld input buffers given back, %lld frames that could not be read\n", (long long)s_decoded,
             (long long)s_frames, (long long)s_buffers, (long long)s_bad);
    port_log("xma: %lld looks found a voice's ring empty after its first frames; the decoder's longest gap between looks %lld ms\n", (long long)s_empty, (long long)s_gap_ms);
    port_log("xma: %lld contexts decoded at the library's kicks, %lld loops taken\n", (long long)s_kicks, (long long)s_loops);
    port_log("xma: voices by kind (24/32/44.1/48 kHz): mono %ld/%ld/%ld/%ld, stereo %ld/%ld/%ld/%ld\n", s_kinds[0][0], s_kinds[0][1], s_kinds[0][2],
             s_kinds[0][3], s_kinds[1][0], s_kinds[1][1], s_kinds[1][2], s_kinds[1][3]);
}
#endif
