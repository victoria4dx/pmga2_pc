/* xma_decoder.dll: Xbox 360 XMA (XMA2) decoding for DecompPipeline's Xbox 360 port kit, interface 1 (the kit's runtime/xb_xma_dll.c and xb_xma_dll.h).
 *
 * A separate work, kept outside the MIT repository. It holds no FFmpeg code: it loads FFmpeg's own DLLs at run time (avcodec-62.dll, avutil-60.dll and
 * the swresample-6.dll avcodec needs) and drives their WMA Pro decoder, whose frames are XMA's. Their licence is FFmpeg's (LGPL, or GPL for a GPL
 * build); a package that ships them must carry that licence, its notices and the source of the build. Where they come from: beside this DLL first, then
 * the folder in XMA_DECODER_FFMPEG, then the folder the build was given (FFMPEG_DIR).
 *
 * How a frame is decoded. XMA is a stream of 2048-byte packets, each a 32-bit header (frames that start in it: 6 bits; where the first one starts, in
 * bits after the header: 15; 3 bits; packets to skip: 8) and then the frames' bits, which run on from packet to packet. A frame is a WMA Pro frame: its
 * first 15 bits are its length in bits, its last one says whether another follows; 15 ones where a frame would start mean the rest of the packet is
 * padding. Each frame is copied out whole, without the packet headers it crosses, into a WMA Pro packet of its own (a 4-bit sequence number, 2 bits, a
 * 15-bit count of the previous frame's bits, 0, then the frame), and FFmpeg's WMA Pro decoder, set up as XMA's (16 bits, decode flags 0x10d6, block
 * size 2048..4095 so lengths are 15 bits), gives its 512 samples a channel back at once. FFmpeg's own XMA2 decoder takes whole packets and holds 4096
 * samples back to keep a file's streams in step, which the console's decoder (one frame in, one frame out) does not; the frames are the same. The
 * decoder keeps its state (the overlap of each frame into the next) from frame to frame; it drops the first frame after a start, as the window needs a
 * frame before it, and that frame is given back as silence so every frame still makes 512 samples.
 *
 * Layout this needs beyond FFmpeg's functions and options, for avcodec 62 and avutil 60 (checked when the DLLs load): AVCodecParameters extradata (+16)
 * and extradata_size (+24); AVPacket data (+24) and size (+32); AVFrame data[] (+0), nb_samples (+112) and format (+116); AVBufferRef data (+8). The
 * sample rate, channel layout and block size are set through FFmpeg's named options ("ar", "ch_layout", "block_align"). */
#define _CRT_SECURE_NO_WARNINGS
#ifdef _WIN32
#include <windows.h>
#else
#define _GNU_SOURCE
#include "xma_linux.h"
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif
#define XMA_INTERFACE 1u
#define PKT_BITS (2048u * 8u)
#define BLOCK_ALIGN 4095                 /* av_log2(4095) + 4 = 15: XMA's 15-bit lengths, and room for a frame of up to 32739 bits */
#define WMA_HEADER_BITS 21u
#define FLTP 8                           /* AV_SAMPLE_FMT_FLTP */
#define EAGAIN_ERR (-11)                 /* AVERROR(EAGAIN) */
#ifndef FFMPEG_DIR
#define FFMPEG_DIR ""
#endif

/* ------------------------------------------------------------------------------------------------ FFmpeg, loaded */
static struct {
    void *(*find)(const char *);
    void *(*alloc_ctx)(const void *);
    int (*open2)(void *, const void *, void **);
    int (*send)(void *, const void *);
    int (*receive)(void *, void *);
    void (*free_ctx)(void **);
    void (*flush)(void *);
    void *(*par_alloc)(void);
    int (*par_from)(void *, const void *);
    int (*par_to)(void *, const void *);
    void (*par_free)(void **);
    void *(*pkt_alloc)(void);
    int (*new_packet)(void *, int);
    void (*pkt_unref)(void *);
    unsigned (*codec_version)(void);
    void *(*frame_alloc)(void);
    void (*frame_unref)(void *);
    int (*opt_set_int)(void *, const char *, int64_t, int);
    int (*opt_set)(void *, const char *, const char *, int);
    void *(*mallocz)(size_t);
    void (*log_level)(int);
    void *(*plane_buffer)(const void *, int);
    unsigned (*util_version)(void);
    const void *wmapro;
} ff;
static INIT_ONCE s_once = INIT_ONCE_STATIC_INIT;
static int s_ready;

#ifdef _WIN32
static HMODULE load_from(const wchar_t *dir, const wchar_t *name)
{
    wchar_t path[MAX_PATH * 2];
    size_t n = wcslen(dir);
    if (!n || n + wcslen(name) + 2 >= sizeof path / sizeof *path) return NULL;
    wcscpy(path, dir);
    if (path[n - 1] != L'\\' && path[n - 1] != L'/') path[n++] = L'\\', path[n] = 0;
    wcscat(path, name);
    return LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

static int load_dir(const wchar_t *dir, HMODULE *codec, HMODULE *util)
{
    *util = load_from(dir, L"avutil-60.dll");
    *codec = *util ? load_from(dir, L"avcodec-62.dll") : NULL;
    return *codec != NULL;
}
#else
static HMODULE load_from(const char *dir, const char *name)
{
    char path[4400];
    return snprintf(path, sizeof path, "%s/%s", dir, name) < (int)sizeof path ? dlopen(path, RTLD_NOW | RTLD_GLOBAL) : NULL;
}
#endif

#define GET(m, field, name) (*(FARPROC *)&ff.field = GetProcAddress(m, name)) != NULL

static BOOL CALLBACK init(PINIT_ONCE once, void *param, void **ctx)
{
    HMODULE c = NULL, u = NULL;
#ifdef _WIN32
    wchar_t dir[MAX_PATH], env[MAX_PATH];
    HMODULE self = NULL;
    DWORD n;
    (void)once, (void)param, (void)ctx;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void *)init, &self);
    n = GetModuleFileNameW(self, dir, MAX_PATH);
    while (n && dir[n - 1] != L'\\' && dir[n - 1] != L'/') n--;
    dir[n] = 0;
    if (!load_dir(dir, &c, &u)) {
        n = GetEnvironmentVariableW(L"XMA_DECODER_FFMPEG", env, MAX_PATH);
        if (!(n && n < MAX_PATH && load_dir(env, &c, &u))) {
            MultiByteToWideChar(CP_UTF8, 0, FFMPEG_DIR, -1, env, MAX_PATH);
            if (!load_dir(env, &c, &u)) return TRUE;
        }
    }
#else   /* beside this library (or in XMA_DECODER_FFMPEG), under the names FFmpeg gives them on Linux */
    char dir[4096] = "";
    const char *env = getenv("XMA_DECODER_FFMPEG");
    Dl_info self;
    (void)once, (void)param, (void)ctx;
    if (dladdr((void *)init, &self) && self.dli_fname && strlen(self.dli_fname) < sizeof dir) strcpy(dir, self.dli_fname);
    *(strrchr(dir, '/') ? strrchr(dir, '/') : strcpy(dir, ".") + 1) = 0;
    for (int i = 0; i < 2 && !c; i++)
        if (i ? env != NULL : 1) u = load_from(i ? env : dir, "libavutil.so.60"), c = u ? load_from(i ? env : dir, "libavcodec.so.62") : NULL;
    if (!c) return TRUE;
#endif
    if (!(GET(c, find, "avcodec_find_decoder_by_name") && GET(c, alloc_ctx, "avcodec_alloc_context3") && GET(c, open2, "avcodec_open2") &&
          GET(c, send, "avcodec_send_packet") && GET(c, receive, "avcodec_receive_frame") && GET(c, free_ctx, "avcodec_free_context") &&
          GET(c, flush, "avcodec_flush_buffers") && GET(c, par_alloc, "avcodec_parameters_alloc") && GET(c, par_from, "avcodec_parameters_from_context") &&
          GET(c, par_to, "avcodec_parameters_to_context") && GET(c, par_free, "avcodec_parameters_free") && GET(c, pkt_alloc, "av_packet_alloc") &&
          GET(c, new_packet, "av_new_packet") && GET(c, pkt_unref, "av_packet_unref") && GET(c, codec_version, "avcodec_version") &&
          GET(u, frame_alloc, "av_frame_alloc") && GET(u, frame_unref, "av_frame_unref") && GET(u, opt_set_int, "av_opt_set_int") &&
          GET(u, opt_set, "av_opt_set") && GET(u, mallocz, "av_mallocz") && GET(u, log_level, "av_log_set_level") &&
          GET(u, plane_buffer, "av_frame_get_plane_buffer") && GET(u, util_version, "avutil_version")))
        return TRUE;
    if (ff.codec_version() >> 16 != 62 || ff.util_version() >> 16 != 60) return TRUE;   /* the layout above is theirs */
    ff.log_level(-8);                                                                    /* AV_LOG_QUIET: nothing on the game's stderr */
    ff.wmapro = ff.find("wmapro");
    s_ready = ff.wmapro != NULL;
    return TRUE;
}

static int ready(void)
{
    InitOnceExecuteOnce(&s_once, init, NULL, NULL);
    return s_ready;
}

/* ------------------------------------------------------------------------------------------------ streams */
/* The kit allocates each stream's block (xma_stream_size bytes) and never frees it; the decoder lives here, found again through the block's handle.
 * A block the kit has just allocated holds whatever malloc left, so a handle counts only when its slot names that same block back */
#define MAGIC 0x584d4131u                /* "XMA1" */
typedef struct { uint32_t magic, slot, gen, pad; } Handle;
typedef struct {
    void *owner;                         /* the kit's block */
    uint32_t gen;
    void *ctx, *pkt, *frame;
    uint32_t rate, ch, seq;
    float *pcm;                          /* a whole wave (xma_open): its samples, mono */
    uint32_t samples;
    HANDLE dump;                         /* XMA_DECODER_DUMP: this voice's packets as they leave the window, for xma_test */
    uint8_t last[2048];
    int have_last;
} Dec;
static SRWLOCK s_lock = SRWLOCK_INIT;
static Dec **s_dec;
static uint32_t s_ndec, s_gen;

static Dec *dec_of(void *block, int make)
{
    Handle *h = (Handle *)block;
    Dec *d = NULL;
    AcquireSRWLockExclusive(&s_lock);
    if (h->magic == MAGIC && h->slot < s_ndec && s_dec[h->slot]->owner == block && s_dec[h->slot]->gen == h->gen) d = s_dec[h->slot];
    else if (make) {
        Dec **grown = (Dec **)realloc(s_dec, (s_ndec + 1) * sizeof *s_dec);
        d = (Dec *)calloc(1, sizeof *d);
        if (grown) s_dec = grown;
        if (grown && d) {
            d->owner = block, d->gen = ++s_gen;
            s_dec[s_ndec] = d;
            h->magic = MAGIC, h->slot = s_ndec++, h->gen = d->gen, h->pad = 0;
        } else free(d), d = NULL;
    }
    ReleaseSRWLockExclusive(&s_lock);
    return d;
}

/* A decoder for this rate and channel count, as new: one kept from before is flushed, which is FFmpeg's own start again */
static int dec_start(Dec *d, uint32_t rate, uint32_t ch)
{
    uint8_t *par, *ex;
    if (!ready()) return 0;
    d->seq = 0;
    if (d->ctx && d->rate == rate && d->ch == ch) {
        ff.flush(d->ctx);
        return 1;
    }
    if (d->ctx) ff.free_ctx(&d->ctx);
    if (!d->pkt) d->pkt = ff.pkt_alloc();
    if (!d->frame) d->frame = ff.frame_alloc();
    d->ctx = ff.alloc_ctx(ff.wmapro);
    if (!d->pkt || !d->frame || !d->ctx) return 0;
    if (ff.opt_set_int(d->ctx, "ar", rate, 0) < 0 || ff.opt_set(d->ctx, "ch_layout", ch == 2 ? "stereo" : "mono", 0) < 0 ||
        ff.opt_set_int(d->ctx, "block_align", BLOCK_ALIGN, 0) < 0)
        goto bad;
    par = (uint8_t *)ff.par_alloc();
    ex = (uint8_t *)ff.mallocz(18 + 64);   /* WAVEFORMATEX's extra for WMA Pro: bits per sample, channel mask (none), ..., decode flags at 14 */
    if (!par || !ex || ff.par_from(par, d->ctx) < 0) {
        if (par) ff.par_free((void **)&par);
        goto bad;
    }
    ex[0] = 16, ex[14] = 0xd6, ex[15] = 0x10;
    *(uint8_t **)(par + 16) = ex;          /* AVCodecParameters.extradata, freed with par */
    *(int *)(par + 24) = 18;               /* .extradata_size */
    if (ff.par_to(d->ctx, par) < 0) {
        ff.par_free((void **)&par);
        goto bad;
    }
    ff.par_free((void **)&par);
    if (ff.open2(d->ctx, ff.wmapro, NULL) < 0) goto bad;
    d->rate = rate, d->ch = ch;
    return 1;
bad:
    ff.free_ctx(&d->ctx);
    d->rate = d->ch = 0;
    return 0;
}

/* ------------------------------------------------------------------------------------------------ bits */
static uint32_t bit_at(const uint8_t *data, uint32_t p) { return data[p >> 3] >> (7u - (p & 7u)) & 1u; }

/* The header field of the packet that holds bit p: where its first frame starts, in bits after its header (0x7fff: none starts in it) */
static uint32_t first_frame(const uint8_t *data, uint32_t p)
{
    const uint8_t *h = data + p / PKT_BITS * 2048u;
    return ((uint32_t)h[0] << 24 | (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3]) >> 11 & 0x7fffu;
}

/* n bits of the frames' stream from window bit p, the packet headers on the way left out, into dst at bit q (dst zeroed). The position after them back,
 * or 0 when the window ends first */
static uint32_t copy_bits(const uint8_t *data, uint32_t bits, uint32_t p, uint32_t n, uint8_t *dst, uint32_t q)
{
    while (n) {
        if (p % PKT_BITS < 32u) p += 32u - p % PKT_BITS;
        if (p >= bits) return 0;
        if (dst && bit_at(data, p)) dst[q >> 3] |= (uint8_t)(0x80u >> (q & 7u));
        p++, q++, n--;
    }
    return p;
}

/* Where the frame at or after p starts: past a packet header, and past padding (all ones to the end of the packet where a frame's length would be) to the
 * next packet's first frame. 1 with *at set, 0 when the window ends before that is known */
static int frame_start(const uint8_t *data, uint32_t bits, uint32_t p, uint32_t *at)
{
    for (unsigned guard = 0; guard < 64u; guard++) {
        uint32_t left, k, ones = 1;
        if (p % PKT_BITS < 32u) p += 32u - p % PKT_BITS;
        if (p >= bits) return 0;
        left = PKT_BITS - p % PKT_BITS;
        for (k = 0; k < (left < 15u ? left : 15u); k++) ones &= bit_at(data, p + k);
        if (!ones) {
            *at = p;
            return 1;
        }
        do {                                                   /* padding: the next packet's first frame, or the one after if none starts in it */
            p = (p / PKT_BITS + 1u) * PKT_BITS;
            if (p >= bits) return 0;
        } while (first_frame(data, p) == 0x7fffu && (guard++, guard < 64u));
        p += 32u + first_frame(data, p);
    }
    return 0;
}

/* One frame from window bit p: its 512 samples a channel into out (int16 scale, channel after channel), *next after it. 1 made, 0 more packets needed,
 * -1 bad */
static int decode_frame(Dec *d, const uint8_t *data, uint32_t bits, uint32_t p, uint32_t *next, float *out)
{
    uint8_t len_bits[2] = {0, 0}, *pd;
    uint32_t len, end, c, i;
    int got = 0, r;
    if (!copy_bits(data, bits, p, 15u, len_bits, 0)) return 0;
    len = ((uint32_t)len_bits[0] << 8 | len_bits[1]) >> 1;
    if (len < 16u || len > BLOCK_ALIGN * 8u - WMA_HEADER_BITS) return -1;
    if (!(end = copy_bits(data, bits, p, len, NULL, 0))) return 0;
    ff.pkt_unref(d->pkt);
    if (ff.new_packet(d->pkt, BLOCK_ALIGN) < 0) return -1;
    pd = *(uint8_t **)((uint8_t *)d->pkt + 24);               /* AVPacket.data */
    memset(pd, 0, BLOCK_ALIGN);
    pd[0] = (uint8_t)((d->seq++ & 15u) << 4);                 /* sequence number, 2 bits, no bits of a previous frame */
    copy_bits(data, bits, p, len, pd, WMA_HEADER_BITS);
    r = ff.send(d->ctx, d->pkt);
    ff.pkt_unref(d->pkt);
    if (r < 0) return -1;
    memset(out, 0, 512u * d->ch * sizeof *out);
    for (;;) {                                                /* the frame, then the rest of the packet (no frame) so the next one is taken */
        uint8_t *f = (uint8_t *)d->frame;
        r = ff.receive(d->ctx, d->frame);
        if (r == EAGAIN_ERR) break;
        if (r < 0) return -1;
        if (!got && *(int *)(f + 116) == FLTP) {             /* AVFrame.format */
            uint32_t ns = (uint32_t)*(int *)(f + 112);        /* .nb_samples: 512, or fewer where the stream trims its start or end */
            if (ns > 512u) ns = 512u;
            for (c = 0; c < d->ch; c++) {
                const float *src = ((const float *const *)f)[c];
                uint8_t *plane = (uint8_t *)ff.plane_buffer(d->frame, (int)c);
                uint32_t at = 0;
                if (plane && (const uint8_t *)src > *(uint8_t **)(plane + 8))   /* a trimmed start: the samples kept are the frame's last ones */
                    at = (uint32_t)(((const uint8_t *)src - *(uint8_t **)(plane + 8)) / sizeof(float));
                if (at + ns > 512u) at = 512u - ns;
                for (i = 0; i < ns; i++) out[c * 512u + at + i] = src[i] * 32768.0f;
            }
            got = 1;
        }
        ff.frame_unref(d->frame);
    }
    *next = end;
    return 1;
}

/* ------------------------------------------------------------------------------------------------ XMA_DECODER_DUMP */
/* XMA_DECODER_DUMP=<folder>: each voice's packets, in the order they leave the window (window packet 0 changing), into <folder>\voice_<n>_<rate>_<ch>.xma,
 * whole 2048-byte packets, for xma_test.c to decode both ways. Off without it */
static void dump_close(Dec *d)
{
    DWORD put;
    if (!d->dump) return;
    if (d->have_last) WriteFile(d->dump, d->last, sizeof d->last, &put, NULL);
    CloseHandle(d->dump);
    d->dump = NULL, d->have_last = 0;
}

static void dump_open(Dec *d, uint32_t rate, uint32_t ch)
{
#ifdef _WIN32
    static volatile LONG voices;
    wchar_t dir[MAX_PATH], path[MAX_PATH + 64];
    DWORD n = GetEnvironmentVariableW(L"XMA_DECODER_DUMP", dir, MAX_PATH);
    dump_close(d);
    if (!n || n >= MAX_PATH) return;
    _snwprintf(path, sizeof path / sizeof *path, L"%s\\voice_%04ld_%u_%u.xma", dir, InterlockedIncrement(&voices), rate, ch);
    path[sizeof path / sizeof *path - 1] = 0;
    d->dump = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (d->dump == INVALID_HANDLE_VALUE) d->dump = NULL;
#else
    (void)rate, (void)ch, (void)d;   /* the check (xma_test.c) runs on Windows */
#endif
}

static void dump_window(Dec *d, const uint8_t *data, uint32_t bits)
{
    DWORD put;
    if (!d->dump || bits < PKT_BITS || (d->have_last && !memcmp(d->last, data, sizeof d->last))) return;
    if (d->have_last) WriteFile(d->dump, d->last, sizeof d->last, &put, NULL);
    memcpy(d->last, data, sizeof d->last);
    d->have_last = 1;
}

/* ------------------------------------------------------------------------------------------------ the kit's interface */
EXPORT uint32_t xma_interface_version(void) { return XMA_INTERFACE; }
EXPORT uint32_t xma_stream_size(void) { return (uint32_t)sizeof(Handle); }

EXPORT void xma_packets_open_channels(void *stream, uint32_t rate, uint32_t channels)
{
    Dec *d = dec_of(stream, 1);
    if (!d) return;
    if (!dec_start(d, rate, channels == 2 ? 2u : 1u)) d->ch = 0;
    else dump_open(d, rate, d->ch);
}

EXPORT void xma_packets_open(void *stream, uint32_t rate) { xma_packets_open_channels(stream, rate, 1); }

/* The frame at *pos in a window of packets (bits of them); 1 made (out: 512 samples a channel), 0 more packets needed, 2 ended (final: no more come), -1 bad */
EXPORT int xma_packets_frame(void *stream, const uint8_t *data, uint32_t bits, uint32_t *pos, int final, float *out)
{
    Dec *d = dec_of(stream, 0);
    uint32_t at, next;
    int r;
    if (!d || !d->ctx || !d->ch) return -1;
    if (d->dump) dump_window(d, data, bits);
    if (!frame_start(data, bits, *pos, &at)) return final ? 2 : 0;
    r = decode_frame(d, data, bits, at, &next, out);
    if (r == 0) return final ? 2 : 0;
    if (r < 0) return -1;
    *pos = frame_start(data, bits, next, &at) ? at : next;   /* past padding now if the window shows it, else next time */
    return 1;
}

/* A whole wave (XACT's, Mega Man 10): its packets decoded at once, mono */
EXPORT void xma_open(void *stream, const uint8_t *data, uint32_t bytes, uint32_t rate)
{
    Dec *d = dec_of(stream, 1);
    uint32_t bits, pos, cap = 0, at;
    float frame[512];
    if (!d) return;
    free(d->pcm), d->pcm = NULL, d->samples = 0;
    if (!dec_start(d, rate, 1) || bytes < 2048u) return;
    bits = bytes / 2048u * PKT_BITS;
    pos = first_frame(data, 0) == 0x7fffu ? PKT_BITS : 32u + first_frame(data, 0);
    while (frame_start(data, bits, pos, &at) && decode_frame(d, data, bits, at, &pos, frame) == 1) {
        if (d->samples + 512u > cap) {
            float *grown = (float *)realloc(d->pcm, (cap = cap ? cap * 2u : 65536u) * sizeof *grown);
            if (!grown) break;
            d->pcm = grown;
        }
        memcpy(d->pcm + d->samples, frame, sizeof frame);
        d->samples += 512u;
    }
}

EXPORT float xma_at(void *stream, uint32_t sample)
{
    Dec *d = dec_of(stream, 0);
    return d && sample < d->samples ? d->pcm[sample] : 0.0f;
}
