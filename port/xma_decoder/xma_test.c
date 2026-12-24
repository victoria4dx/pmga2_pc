/* xma_test.exe FILE.xma RATE CHANNELS [OUT.wav]: one voice's packets (XMA_DECODER_DUMP) decoded two ways and compared.
 *   1. through xma_decoder.dll beside this exe, as the kit drives it: a window of up to 4 packets, frame by frame (xb_xma_hw.c's loop);
 *   2. through FFmpeg's own XMA2 decoder ("xma2", whole packets, XMA2WAVEFORMATEX extradata), drained at the end.
 * It prints the frames each made, the offset that lines them up best, and the largest and mean difference there (16-bit scale), and writes the
 * first way's samples to OUT.wav when given. Built by build.py beside the DLL; FFmpeg's DLLs found in
 * XMA_DECODER_FFMPEG, the build's FFMPEG_DIR or the current folder */
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FFMPEG_DIR
#define FFMPEG_DIR ""
#endif
#define PKT 2048u
#define WINDOW 4u

typedef uint32_t (*fn_size)(void);
typedef void (*fn_open)(void *, uint32_t, uint32_t);
typedef int (*fn_frame)(void *, const uint8_t *, uint32_t, uint32_t *, int, float *);

static float *g_a, *g_b;
static size_t g_na, g_nb, g_capa, g_capb;

static void push(float **buf, size_t *n, size_t *cap, const float *s, size_t k)
{
    if (*n + k > *cap) {
        *cap = (*n + k) * 2;
        *buf = (float *)realloc(*buf, *cap * sizeof **buf);
        if (!*buf) exit(3);
    }
    memcpy(*buf + *n, s, k * sizeof *s);
    *n += k;
}

/* 1: the DLL, driven as xb_xma_hw.c drives it; interleaved samples into g_a */
static int way_dll(const uint8_t *pk, uint32_t npk, uint32_t rate, uint32_t ch)
{
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
    HMODULE m;
    fn_size size;
    fn_open open;
    fn_frame frame;
    void *st;
    uint8_t win[WINDOW * PKT];
    uint32_t have = 0, next = 0, pos, frames = 0, bad = 0;
    float pcm[1024], il[1024];
    while (n && path[n - 1] != '\\') n--;
    strcpy(path + n, "xma_decoder.dll");
    m = LoadLibraryA(path);
    if (!m) return printf("no xma_decoder.dll beside the exe\n"), -1;
    size = (fn_size)GetProcAddress(m, "xma_stream_size");
    open = (fn_open)GetProcAddress(m, "xma_packets_open_channels");
    frame = (fn_frame)GetProcAddress(m, "xma_packets_frame");
    st = calloc(1, size());
    open(st, rate, ch);
    {
        uint32_t first = ((uint32_t)pk[0] << 24 | (uint32_t)pk[1] << 16 | (uint32_t)pk[2] << 8 | pk[3]) >> 11 & 0x7fffu;
        pos = first == 0x7fffu ? PKT * 8u : 32u + first;
    }
    for (;;) {
        int r;
        while (have < WINDOW && next < npk) memcpy(win + have++ * PKT, pk + next++ * PKT, PKT);
        if (!have) break;
        if (pos < PKT * 8u) {
            r = frame(st, win, have * PKT * 8u, &pos, have < WINDOW && next >= npk, pcm);
            if (r == 1) {
                for (uint32_t k = 0; k < 512u * ch; k++) il[k] = pcm[k % ch * 512u + k / ch];
                push(&g_a, &g_na, &g_capa, il, 512u * ch);
                frames++;
            } else if (r == 0) {
                if (next >= npk) break;
                pos = PKT * 8u * have;                           /* cannot happen with packets left: the window is full */
            } else {
                if (r != 2) bad++;
                pos = have * PKT * 8u;
            }
        }
        while (pos >= PKT * 8u && have) memmove(win, win + PKT, (have - 1) * PKT), have--, pos -= PKT * 8u;
    }
    printf("dll:    %u frames, %u bad\n", frames, bad);
    return (int)frames;
}

/* 2: FFmpeg's own XMA2 decoder on whole packets; interleaved samples into g_b. The struct offsets are xma_decoder.c's (avcodec 62, avutil 60) */
static int way_ffmpeg(const uint8_t *pk, uint32_t npk, uint32_t rate, uint32_t ch)
{
    const char *place = getenv("XMA_DECODER_FFMPEG");
    void *(*find)(const char *); void *(*alloc)(const void *); int (*open2)(void *, const void *, void **);
    int (*send)(void *, const void *); int (*recv)(void *, void *); void *(*par_alloc)(void); int (*from)(void *, const void *);
    int (*to)(void *, const void *); void *(*pkt_alloc)(void); int (*newp)(void *, int); void (*unref)(void *);
    void *(*frame_alloc)(void); void (*frame_unref)(void *); int (*seti)(void *, const char *, int64_t, int);
    int (*sets)(void *, const char *, const char *, int); void *(*mz)(size_t); void (*lvl)(int);
    HMODULE u, c;
    char dir[MAX_PATH * 2];
    uint8_t *ctx, *par, *ex, *pkt, *fr;
    uint32_t outn = 0;
    if (!place || !*place) place = FFMPEG_DIR;
    if (!*place) place = ".";
    snprintf(dir, sizeof dir, "%s\\avutil-60.dll", place);
    u = LoadLibraryExA(dir, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    snprintf(dir, sizeof dir, "%s\\avcodec-62.dll", place);
    c = LoadLibraryExA(dir, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!u || !c) return printf("FFmpeg's DLLs not found in %s\n", place), -1;
#define G(m, v, n) *(FARPROC *)&v = GetProcAddress(m, n)
    G(c, find, "avcodec_find_decoder_by_name"); G(c, alloc, "avcodec_alloc_context3"); G(c, open2, "avcodec_open2");
    G(c, send, "avcodec_send_packet"); G(c, recv, "avcodec_receive_frame"); G(c, par_alloc, "avcodec_parameters_alloc");
    G(c, from, "avcodec_parameters_from_context"); G(c, to, "avcodec_parameters_to_context"); G(c, pkt_alloc, "av_packet_alloc");
    G(c, newp, "av_new_packet"); G(c, unref, "av_packet_unref"); G(u, frame_alloc, "av_frame_alloc"); G(u, frame_unref, "av_frame_unref");
    G(u, seti, "av_opt_set_int"); G(u, sets, "av_opt_set"); G(u, mz, "av_mallocz"); G(u, lvl, "av_log_set_level");
    lvl(16);   /* AV_LOG_ERROR */
    {
        const void *codec = find("xma2");
        ctx = (uint8_t *)alloc(codec);
        seti(ctx, "ar", rate, 0), sets(ctx, "ch_layout", ch == 2 ? "stereo" : "mono", 0), seti(ctx, "block_align", PKT, 0);
        par = (uint8_t *)par_alloc();
        from(par, ctx);
        ex = (uint8_t *)mz(34 + 64);   /* XMA2WAVEFORMATEX: streams 1 (LE16), channel mask 0 (LE32), the rest left 0 */
        ex[0] = 1;
        *(uint8_t **)(par + 16) = ex, *(int *)(par + 24) = 34;
        to(ctx, par);
        if (open2(ctx, codec, NULL) < 0) return printf("xma2 would not open\n"), -1;
    }
    pkt = (uint8_t *)pkt_alloc(), fr = (uint8_t *)frame_alloc();
    for (uint32_t i = 0; i <= npk; i++) {
        int r;
        if (i < npk) {
            newp(pkt, PKT);
            memcpy(*(uint8_t **)(pkt + 24), pk + i * PKT, PKT);
            r = send(ctx, pkt);
            unref(pkt);
        } else r = send(ctx, NULL);                              /* drain: the samples it holds back */
        if (r < 0 && r != -11) printf("ffmpeg: send %d at packet %u\n", r, i);
        while ((r = recv(ctx, fr)) >= 0) {
            int ns = *(int *)(fr + 112), fmt = *(int *)(fr + 116);
            if (fmt == 8)
                for (int s = 0; s < ns; s++)
                    for (uint32_t k = 0; k < ch; k++) {
                        float v = ((float **)fr)[k][s] * 32768.0f;
                        push(&g_b, &g_nb, &g_capb, &v, 1);
                    }
            outn += (uint32_t)ns;
            frame_unref(fr);
        }
    }
    printf("ffmpeg: %u samples a channel (%.1f frames)\n", outn, outn / 512.0);
    return (int)outn;
}

static void write_wav(const char *path, const float *s, size_t n, uint32_t rate, uint32_t ch)
{
    FILE *f = fopen(path, "wb");
    uint32_t bytes = (uint32_t)n * 2u, v;
    if (!f) return;
    fwrite("RIFF", 1, 4, f); v = 36 + bytes; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f);
    {
        uint16_t fmt = 1, c = (uint16_t)ch, bits = 16, align = (uint16_t)(2 * ch);
        uint32_t byterate = rate * align;
        fwrite(&fmt, 2, 1, f); fwrite(&c, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&byterate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    }
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    for (size_t i = 0; i < n; i++) {
        float x = s[i];
        int16_t q = (int16_t)(x >= 32767.0f ? 32767 : x <= -32768.0f ? -32768 : (int)lrintf(x));
        fwrite(&q, 2, 1, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    FILE *f;
    uint8_t *pk;
    long size;
    uint32_t rate, ch, npk;
    long best = 0;
    double best_err = 1e30, peak = 0;
    if (argc < 4) return printf("xma_test FILE.xma RATE CHANNELS [OUT.wav]\n"), 2;
    rate = (uint32_t)atoi(argv[2]), ch = (uint32_t)atoi(argv[3]);
    f = fopen(argv[1], "rb");
    if (!f) return printf("cannot open %s\n", argv[1]), 2;
    fseek(f, 0, SEEK_END), size = ftell(f), fseek(f, 0, SEEK_SET);
    npk = (uint32_t)(size / PKT);
    pk = (uint8_t *)malloc(npk * PKT);
    if (!pk || fread(pk, PKT, npk, f) != npk) return 2;
    fclose(f);
    printf("%s: %u packets, %u Hz, %u channel(s)\n", argv[1], npk, rate, ch);
    if (way_dll(pk, npk, rate, ch) < 0 || way_ffmpeg(pk, npk, rate, ch) < 0) return 1;
    for (size_t i = 0; i < g_na; i++) peak = fmax(peak, fabs(g_a[i]));
    /* the offset (whole sample frames) that lines the two up best, over the overlap */
    for (long off = -4096; off <= 4096; off++) {
        double err = 0;
        size_t cnt = 0;
        for (size_t i = 0; i < g_na; i += 7) {
            long j = (long)i + off * (long)ch;
            if (j < 0 || (size_t)j >= g_nb) continue;
            err += fabs(g_a[i] - g_b[j]), cnt++;
        }
        if (cnt > 1000 && err / cnt < best_err) best_err = err / cnt, best = off;
    }
    {
        double maxd = 0, sum = 0;
        size_t cnt = 0;
        for (size_t i = 0; i < g_na; i++) {
            long j = (long)i + best * (long)ch;
            if (j < 0 || (size_t)j >= g_nb) continue;
            double d = fabs(g_a[i] - g_b[j]);
            maxd = fmax(maxd, d), sum += d, cnt++;
        }
        printf("aligned at %ld samples (dll sample i = ffmpeg sample i%+ld): %zu compared, largest difference %.3f, mean %.5f, dll peak %.0f\n",
               best, best, cnt, maxd, cnt ? sum / cnt : 0.0, peak);
        if (maxd > 1.0) {   /* where they part: the dll's frames (512 samples a channel) with a difference over 1 */
            long last = -2, shown = 0;
            printf("frames that differ:");
            for (size_t i = 0; i < g_na; i++) {
                long j = (long)i + best * (long)ch, fr = (long)(i / ch / 512u);
                if (j < 0 || (size_t)j >= g_nb || fabs(g_a[i] - g_b[j]) <= 1.0 || fr == last) continue;
                if (fr != last + 1 && shown++ < 40) printf(" %ld", fr);
                last = fr;
            }
            printf(" (runs' first frames)\n");
        }
    }
    if (argc > 4) write_wav(argv[4], g_a, g_na, rate, ch);
    return 0;
}
