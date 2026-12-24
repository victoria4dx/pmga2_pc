/* audio_surround.c: a console's 5.1 mix for the speakers the player has. */
#ifndef AUDIO_SURROUND_H
#define AUDIO_SURROUND_H
#include "audio_out.h"
#ifdef __cplusplus
extern "C" {
#endif

/* The "speakers" option's choices */
enum { SPEAKERS_AUTO, SPEAKERS_STEREO, SPEAKERS_QUAD, SPEAKERS_5_1, SPEAKERS_7_1 };
u32 audio_surround_channels(AudioOut *a, int speakers); /* the channels to put for that choice: 2, 4, 6 or 8 (auto: what the device has) */
/* six: `frames` of front left, front right, centre, low frequency, back left, back right, interleaved; out: the same sound for `channels`
 * (4, 6 or 8, in SDL's order). lfe: the low-frequency channel's gain. */
void audio_surround_mix(const float *six, float *out, u32 frames, u32 channels, float lfe);

#ifdef __cplusplus
}
#endif
#endif
