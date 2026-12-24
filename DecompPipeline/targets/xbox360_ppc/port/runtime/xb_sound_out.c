/* The kit's sound output: one tick's mix (44100 Hz, stereo, 16 bit) to the base's output, base/audio_out.c, and to a WAV file with XB_WAV=FILE, which is how
 * a headless or fixed-clock run is checked: no device is opened there. The device's volume is the base's; the WAV file is never scaled.
 *
 * Nearest existing: port/saturn/sat_audio.c (the same output and WAV file; it is that console's, and this kit stands on its own mixer). */
#include <share.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xb.h"
#include "xb_game.h"
#include "audio_out.h"
#include "audio_surround.h"
#include "console.h"
#include "present.h"

enum { RATE = XB_SOUND_RATE, TICK_FRAMES = RATE / 60, QUEUE_TICKS = 8 };

static AudioOut *s_out;
static FILE *s_wav;
static u32 s_wav_rate = RATE, s_wav_frames, s_mixed, s_dropped;

static void wav_header(u32 frames)
{
    u32 bytes = frames * 4u;
    u32 v[] = {36u + bytes, s_wav_rate, s_wav_rate * 4u, bytes};
    fseek(s_wav, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, s_wav);
    fwrite(&v[0], 4, 1, s_wav);
    fwrite("WAVEfmt \x10\0\0\0\x01\0\x02\0", 1, 16, s_wav);
    fwrite(&v[1], 4, 2, s_wav);
    fwrite("\x04\0\x10\0" "data", 1, 8, s_wav);
    fwrite(&v[3], 4, 1, s_wav);
}

/* One tick's sound, from the tick's end */
void xb_sound_tick(void)
{
    static int opened;
    static s32 mix[TICK_FRAMES * 2];
    static s16 out[TICK_FRAMES * 2];
    if (!xb_sound_up()) return;
    if (!opened) {
        const char *wav = getenv("XB_WAV");
        opened = 1;
        if (wav && !fopen_s(&s_wav, wav, "wb")) wav_header(0);
        if (!g_gfx.headless) {
            s_out = audio_out_open(RATE);
            if (s_out) audio_out_start(s_out);
        }
    }
    memset(mix, 0, sizeof mix);
    xb_sound_mix(mix, TICK_FRAMES);
    for (unsigned i = 0; i < TICK_FRAMES * 2; i++) out[i] = (s16)(mix[i] > 32767 ? 32767 : mix[i] < -32768 ? -32768 : mix[i]);
    s_mixed += TICK_FRAMES;
    if (s_wav) {
        fwrite(out, 4, TICK_FRAMES, s_wav);
        s_wav_frames += TICK_FRAMES;
    }
    if (!s_out) return;
    if (audio_out_queued(s_out) >= QUEUE_TICKS * TICK_FRAMES * 4u) {
        s_dropped += TICK_FRAMES;   /* the device is behind: this tick's sound is lost */
        return;
    }
    audio_out_put(s_out, out, TICK_FRAMES * 4u);
}

/* A game with its own mixer (Too Human) gives the console's audio driver a frame on the driver's clock instead: 256 samples at 48 kHz for each of six
 * channels, one channel after the other (front left, front right, centre, low frequency, back left, back right), as big-endian floats. The output
 * gets all six, for the speakers there are (base/audio_surround.c, the Speakers option); two speakers and the WAV file get it mixed down
 * to stereo, at 48 kHz. A game that uses XACT has no driver client, so the two never meet */
enum { DRIVER_RATE = 48000, DRIVER_FRAMES = 256, DRIVER_QUEUE = DRIVER_RATE / 10,
       DRIVER_RESERVE = DRIVER_RATE * 4 / 100 };   /* waiting in the queue, 40 ms: the driver's clock gives sound only as fast as the device plays it, so without
                                                    * one every frame a little late was a gap, for as long as the game ran (the user, 2026-12-24: "it skips") */
static u32 s_driver_frames, s_underruns;   /* s_underruns: frames put when the device had played everything: a gap, heard as a click */

/* The speakers played to: 2 (stereo), 4, 6 or 8. XB_SPEAKERS=N stands in for a device in a headless run, whose raw six channels (XB_WAV6) then hold
 * what those speakers would be sent */
static u32 s_speakers = 2u;
static float s_lfe = 1.0f;

u32 xb_sound_speakers(void) { return s_speakers; }

static void pick_speakers(void)   /* about twice a second: another choice, or another device */
{
    static int at = -1, at_sub;
    static unsigned n;
    const char *name;
    u32 want;
    static const float lfe[] = {0.0f, 0.5f, 1.0f, 1.6f};
    int sub;
    if (!s_out || n++ % 94u) return;
    if (at < 0) at = port_option_find("speakers"), at_sub = port_option_find("subwoofer");
    sub = port_option_at(at_sub);
    s_lfe = lfe[sub >= 0 && sub < 4 ? sub : 2];
    want = audio_surround_channels(s_out, port_option_at(at));
    if (want == s_speakers || !audio_out_format(s_out, want, want > 2u)) return;
    s_speakers = want;
    port_log("sound: %u channels to \"%s\", which has %u\n", want, audio_out_device(s_out, &name) && name ? name : "?", audio_out_device(s_out, NULL));
}

/* XB_WAV6=FILE (bring-up): the game's six channels as it gave them, before any mixing here: raw 32-bit floats at 48 kHz, no header */
static void raw_six(u32 samples)
{
    static FILE *f;
    static int opened;
    float v[DRIVER_FRAMES * 6];
    if (!opened) opened = 1, f = getenv("XB_WAV6") ? _fsopen(getenv("XB_WAV6"), "wb", _SH_DENYWR) : NULL;
    if (!f) return;
    for (unsigned i = 0; i < DRIVER_FRAMES * 6; i++) {
        u32 w = rd32(samples + 4u * ((i % 6) * DRIVER_FRAMES + i / 6));
        memcpy(&v[i], &w, 4);
    }
    fwrite(v, sizeof v, 1, f);
    fflush(f);
}

void xb_sound_driver_frame(u32 samples)
{
    static int opened;
    static s16 out[DRIVER_FRAMES * 2];
    static float six[DRIVER_FRAMES * 6], wide[DRIVER_FRAMES * 8];
    u32 bytes = s_speakers > 2u ? s_speakers * 4u : 4u;   /* a frame's, as put */
    float ch[6];
    if (!opened) {
        const char *wav = getenv("XB_WAV");
        opened = 1;
        s_wav_rate = DRIVER_RATE;
        if (wav && !s_wav && !fopen_s(&s_wav, wav, "wb")) wav_header(0);
        if (g_gfx.headless && getenv("XB_SPEAKERS")) s_speakers = (u32)atoi(getenv("XB_SPEAKERS"));
        if (!g_gfx.headless || getenv("XB_SOUND_DEVICE")) {   /* XB_SOUND_DEVICE=1 (bring-up): the device in a hidden run, given silence */
            s_out = audio_out_open(DRIVER_RATE);
            if (s_out) audio_out_start(s_out);
        }
    }
    raw_six(samples);
    pick_speakers();
    for (unsigned i = 0; i < DRIVER_FRAMES; i++) {
        for (unsigned c = 0; c < 6; c++) {
            u32 w = rd32(samples + 4u * (c * DRIVER_FRAMES + i));
            memcpy(&ch[c], &w, 4);
            if (ch[c] != ch[c]) ch[c] = 0;
            six[i * 6u + c] = ch[c];
        }
        float l = ch[0] + 0.7071f * (ch[2] + ch[4]), r = ch[1] + 0.7071f * (ch[2] + ch[5]);   /* the low-frequency channel is left out, as stereo downmixes do */
        l = l > 1.0f ? 1.0f : l < -1.0f ? -1.0f : l;
        r = r > 1.0f ? 1.0f : r < -1.0f ? -1.0f : r;
        out[2 * i] = (s16)(l * 32767.0f);
        out[2 * i + 1] = (s16)(r * 32767.0f);
    }
    s_driver_frames += DRIVER_FRAMES;
    if (s_wav) {
        fwrite(out, 4, DRIVER_FRAMES, s_wav);
        s_wav_frames += DRIVER_FRAMES;
    }
    if (!s_out) return;
    static u32 least = ~0u;
    static int reserve = -1;   /* XB_SOUND_RESERVE=0: none, as before 2026-12-24 */
    u32 queued = audio_out_queued(s_out);
    if (queued / bytes < least) least = queued / bytes;
    if (queued >= DRIVER_QUEUE * bytes) {
        s_dropped += DRIVER_FRAMES;   /* the device is behind: this frame's sound is lost */
        return;
    }
    if (reserve < 0) reserve = !(getenv("XB_SOUND_RESERVE") && getenv("XB_SOUND_RESERVE")[0] == '0');
    if (!queued && s_driver_frames > DRIVER_QUEUE) s_underruns++;
    if (!queued && reserve) {   /* the start, or it ran dry: one gap with the reserve behind it, not one gap after another */
        static const float quiet[DRIVER_RESERVE * 3 / 2 * 8];   /* half as much again: the device takes its own buffer full of it at once */
        audio_out_rest(s_out);
        audio_out_put(s_out, quiet, DRIVER_RESERVE * 3 / 2 * bytes);
        queued = DRIVER_RESERVE * bytes;
    }
    if (reserve) audio_out_steer(s_out, queued / bytes, DRIVER_RESERVE);
    if (s_driver_frames % (DRIVER_FRAMES * 1875u) == 0)   /* every 10 s */
        port_log("sound: %u underruns so far (the device ran dry), %u frames dropped; the least waiting in the last 10 s was %u ms\n", s_underruns, s_dropped,
                 least / (DRIVER_RATE / 1000)), least = ~0u;
    if (s_speakers > 2u) audio_surround_mix(six, wide, DRIVER_FRAMES, s_speakers, s_lfe);
    if (g_gfx.headless) memset(wide, 0, sizeof wide), memset(out, 0, sizeof out);
    audio_out_put(s_out, s_speakers > 2u ? (void *)wide : (void *)out, DRIVER_FRAMES * bytes);
}

void xb_sound_close(void)
{
    u32 pcm, xma;
    xb_sound_counts(&pcm, &xma);
    port_log("sound: %u frames mixed, %u dropped because the device queue was full; %u PCM cues and %u XMA cues played\n", s_mixed, s_dropped, pcm, xma);
    if (s_driver_frames) port_log("sound: %u frames of the game's own mix (48 kHz) went to the output, %u underruns\n", s_driver_frames, s_underruns);
#ifdef XB_XMA_WINDOW
    xb_xma_report();
#endif
    if (!s_wav) return;
    wav_header(s_wav_frames);
    fclose(s_wav);
    s_wav = NULL;
}
