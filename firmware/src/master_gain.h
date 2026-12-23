/* SPDX-License-Identifier: GPL-3.0-only */
/* The MASTER level on an audio half (stereo, interleaved): the gain glides from the last half's to this one's,
 * sample by sample, so a knob turned while a note sounds does not step the level every 5.8 ms (a click a step; the
 * SMK-37's K1 moves ~0.6 dB a detent). Q12 gains (4096 = unity), the output clamped to +-32767 as before. With the
 * same gain on both ends it is exactly the old (o * gain) >> 12. tests/audio_guarantee/master_gain_test.c
 *
 * PORTED from zvenson/obervave firmware/src/master_gain.h (OberVave 3.7, "No more crackle after a save" lineage;
 * GPL-3.0-only, attribution per this repo's LICENSING practice for synced bits). The audio-guarantee program's
 * G4/C5 clause: ISR-visible parameters glide or crossfade -- this is the master-gain primitive, usable by apps
 * (SUBTEST's TODO(audio-phase-1) marks included) through firmware/src/audio_guarantee.h's plane helpers. */
#pragma once
#include <stdint.h>

/* the MASTER knob's 0..1023 -> the gain, Q12 (the square law; 1023 ~ unity). smooth: the FM-1's pot is an ADC and
 * noisy, so it follows 1/8 of the way each main-loop pass; the SMK-37's K1 is an encoder, exact, and that pass rate
 * (the screen in it) made the level drift on for a second or two after the knob stopped: there it follows at once,
 * and master_gain_apply glides each step over the half. avg: the state, x16 */
static int32_t master_knob_q12(int32_t *avg, int32_t raw10, int smooth)
{
    uint32_t k10;
    if (smooth) *avg += (raw10 * 16 - *avg) / 8;
    else *avg = raw10 * 16;
    k10 = (uint32_t)(*avg / 16);
    return (int32_t)((k10 * k10) >> 8);
}

static void master_gain_apply(int32_t *o, uint32_t frames, int32_t from_q12, int32_t to_q12)
{
    int32_t g16 = from_q12 * 65536, dg = frames ? (to_q12 - from_q12) * 65536 / (int32_t)frames : 0;   /* (no shifts of negatives) */
    uint32_t i;
    for (i = 0; i < frames; i++) {
        int32_t g = g16 >> 16, l = (o[2u * i] * g) >> 12, r = (o[2u * i + 1u] * g) >> 12;
        o[2u * i] = l > 32767 ? 32767 : l < -32767 ? -32767 : l;
        o[2u * i + 1u] = r > 32767 ? 32767 : r < -32767 ? -32767 : r;
        g16 += dg;
    }
}