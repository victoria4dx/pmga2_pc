/* Surround output (audio_surround.h): a console's own 5.1 mix sent to the speakers there are, as 32-bit float, instead of folded to stereo.
 *   - 5.1 gets it channel for channel; 7.1 gets the back pair shared between the sides and the back at equal power; four speakers get the centre
 *     as a phantom between the fronts.
 *   - The low-frequency channel is kept to what a subwoofer plays (120 Hz, 24 dB an octave), since a console leaves that to its receiver and a
 *     PC's sound device passes on whatever it is given.
 *   - A sum past full scale is rounded off smoothly, not cut.
 * A controller that is also a sound device (a DualSense has four channels, the last two its vibration) is only ever given stereo.
 *
 * Nearest existing: audio_out.c - the device and its queue; it knows nothing of what a channel is for. */
#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>
#include "audio_surround.h"

#define LFE_HZ 120.0
#define RATE 48000.0
#define HALF 0.70710678f /* half the power */
#define KNEE 0.9f

static struct { float b0, b1, b2, a1, a2, z1[2], z2[2]; int made; } s_low; /* one second-order section, run twice (Linkwitz-Riley) */

static float low_pass(float x)
{
    if (!s_low.made) {
        double w = tan(3.14159265358979323846 * LFE_HZ / RATE), n = 1.0 / (1.0 + sqrt(2.0) * w + w * w);
        s_low.b0 = (float)(w * w * n), s_low.b1 = 2.0f * s_low.b0, s_low.b2 = s_low.b0;
        s_low.a1 = (float)(2.0 * (w * w - 1.0) * n), s_low.a2 = (float)((1.0 - sqrt(2.0) * w + w * w) * n);
        s_low.made = 1;
    }
    for (int i = 0; i < 2; i++) {
        float y = s_low.b0 * x + s_low.z1[i];
        s_low.z1[i] = s_low.b1 * x - s_low.a1 * y + s_low.z2[i] + 1e-20f; /* never a denormal */
        s_low.z2[i] = s_low.b2 * x - s_low.a2 * y;
        x = y;
    }
    return x;
}

static float soft(float x)
{
    float a = fabsf(x);
    if (a <= KNEE) return x;
    a = KNEE + (1.0f - KNEE) * tanhf((a - KNEE) / (1.0f - KNEE));
    return x < 0 ? -a : a;
}

u32 audio_surround_channels(AudioOut *a, int speakers)
{
    static const u32 k[] = {0u, 2u, 4u, 6u, 8u};
    const char *name;
    u32 n;
    if (speakers > SPEAKERS_AUTO && speakers <= SPEAKERS_7_1) return k[speakers];
    n = audio_out_device(a, &name);
    if (n == 4u && name && (strstr(name, "DualSense") || strstr(name, "Wireless Controller"))) return 2u;
    return n >= 8u ? 8u : n >= 6u ? 6u : n >= 4u ? 4u : 2u;
}

void audio_surround_mix(const float *six, float *out, u32 frames, u32 channels, float lfe)
{
    for (u32 i = 0; i < frames; i++, six += 6, out += channels) {
        float low = low_pass(six[3]) * lfe;
        if (channels == 4u) {
            out[0] = soft(six[0] + HALF * six[2]), out[1] = soft(six[1] + HALF * six[2]);
            out[2] = soft(six[4]), out[3] = soft(six[5]);
            continue;
        }
        out[0] = soft(six[0]), out[1] = soft(six[1]), out[2] = soft(six[2]), out[3] = soft(low);
        if (channels == 6u) {
            out[4] = soft(six[4]), out[5] = soft(six[5]);
            continue;
        }
        out[4] = out[6] = soft(HALF * six[4]), out[5] = out[7] = soft(HALF * six[5]); /* back left, back right, side left, side right */
    }
}
