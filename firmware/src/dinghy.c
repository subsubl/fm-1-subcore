/* SPDX-License-Identifier: GPL-3.0-only */
/* TWOOP: two-operator FM, eight voices — built on Dinghy. One job: a carrier sine, modulated by
 * another sine, eight at a time, the last note over poly.
 *
 *   KEYS                the twelve white keys play do re mi fa sol la si do ... (as on the emulator),
 *                       MIDI 36 up from there; a key takes the next voice slot, eight in rotation
 *   KNOB 1              operator ratio: 0.25x .. 2x of the carrier (five steps)
 *   KNOB 2              FM depth: 0.03 .. 0.25 of a cycle, the modulator's peak swing
 *   KNOB 3              decay / brightness: 3 s down to 0.3 s, and the sustain level that follows
 *   KNOB 4              volume
 *   HOME                every voice fades out over 4 s, then silence. A key starts the sound again.
 *
 * Integers only (no FPU, no libgcc, no 64-bit division). The tables are in acid_tables.h and in
 * this file. Nothing is kept between power-offs: v0.1 has no settings, the knobs restart gentle
 * (KNOB 4 at 100/127). The MASTER knob is the platform's, as always. */
#define APP_NAME "TWOOP"
static void app_idle(void) {}
#define LCD_IDLE app_idle
#include "platform.c"
#include "acid_tables.h"

/* @ENGINE_BEGIN */
#define NP 4u                                  /* the four knobs: ratio, depth, decay/brightness, volume */

/* ---- shared with the audio ISR: one writer each */
static volatile uint32_t P[NP] = {64, 64, 64, 100};     /* the knobs, 0..127, set by the main loop */
/* the FM-1 keyboard: the low row (the white keys) = our 12 keys; bit n of fm1_in.notes = the n-th semitone from the lowest key.
 * The 12 first white keys, in a row: bits 0 2 4 6 7 9 11 12 14 16 18 19 -> do re mi fa sol la si do re mi fa sol. The upper row (the black keys) is off. */
static const uint8_t KB[12] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19};
#define NKEYS 12u                               /* 12 keys: do re mi fa sol la si do re mi fa sol; the keys above are disabled */
static volatile uint32_t load_peak;             /* the longest app_audio call, in timer ticks */

#define EV_HOME 67u
static volatile uint32_t ev_q[32], ev_w, ev_r;
static void ev_post(uint32_t e)                 /* the main loop is the only writer, the ISR the only reader */
{
    uint32_t w = ev_w;
    if (w - ev_r >= 31u) return;
    ev_q[w & 31u] = e;
    ev_w = w + 1u;
}

static const uint32_t INC_C9[12] = {            /* MIDI 120..131 (C9..B9); lower octaves shift right */
    815363807u, 863847862u, 915214929u, 969636441u, 1027294024u, 1088380105u,
    1153098554u, 1221665363u, 1294309365u, 1371273005u, 1452813141u, 1539201906u};
static uint32_t note_inc(uint32_t note) { if (note > 131u) note = 131u; return INC_C9[note % 12u] >> (10u - note / 12u); }
#define HZ_INC 97391u                           /* 2^32 / 44100: the phase step of 1 Hz */
#define E30 1073741824
#define RT(ms) (380449u / (uint32_t)(ms))       /* 2^24 / (44.1 * ms): the per-sample decay rate for a time constant in ms */

static int32_t m15(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 15); }
static int32_t sn(uint32_t ph)                  /* a sine of a 32-bit phase, Q15 */
{
    uint32_t i = ph >> 24, f = (ph >> 16) & 255u;
    int32_t a = SIN256[i], b = SIN256[(i + 1u) & 255u];
    return a + (((b - a) * (int32_t)f) >> 8);
}
static int16_t sat16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x); }
static uint32_t deg(uint32_t k)                 /* the key k = the k-th note of the C major scale: do re mi fa sol la si do... (as on the emulator) */
{
    static const uint8_t T[7] = {0, 2, 4, 5, 7, 9, 11};
    return 12u * (k / 7u) + T[k % 7u];
}

/* ================================================================================================================
 * The engine (the audio interrupt only). Eight voices of two-operator FM: the modulator's sine feeds
 * its swing into the carrier's phase. Per voice: two phases, an increment pair, and an envelope
 * (e = the level, a = the attack ramp, stage = 0 idle, 1 attack, 2 decay, 3 sustain, 4 release).
 * ============================================================================================================ */
typedef struct { uint32_t cph, mph, inc, minc, age; int32_t e, a; uint8_t stage; } voice_t;
#define NV 8u
static voice_t V[NV];
static uint32_t v_next;                        /* the slot the next key takes: round robin over the eight */
static uint8_t key_slot[NKEYS];                /* which slot each key holds, 255 = none */
static uint32_t k_dn;                          /* the held keys: bit k = key k */

static int32_t ks[NP] = {64 << 16, 64 << 16, 64 << 16, 100 << 16};   /* the knobs, smoothed (Q16): no crackle when you turn one */
static int32_t kq[NP];                          /* the same, 0..1 in Q15 */

/* the knob-derived coefficients, refreshed once a block — never per sample */
static uint32_t g_ratio_q16 = 65536u;           /* KNOB 1: the modulator runs at this x the carrier (Q16) */
static int32_t g_dev_q15 = 4608;                /* KNOB 2: the modulator's peak swing, 0.03 .. 0.25 of a cycle (Q15) */
static uint32_t g_dec_rt = RT(1678);            /* KNOB 3: the decay rate, RT(decay_ms); decay_ms = 3000 .. 300 */
static int32_t g_sus_q15 = 20480;               /* KNOB 3: the sustain level the decay settles at (Q15) */
static int32_t g_vol_q15 = 23209;               /* KNOB 4: the volume, m15(kq, 29491) (Q15) */
static int32_t g_gain = 14418;                  /* the output gain: 14418 * hm_g >> 15, the HOME fade inside */
static int32_t g_vol_gain = 14418;              /* g_gain x g_vol >> 15: the one gain the samples use */
#define ATK_STEP 74                             /* 32768 / 441: the attack ramp (Q15, as the parent's 'a') reaches full in ~10 ms */
#define SIL 107374                              /* below this a voice is silent and the slot is free (the parent's threshold) */
#define AGE_MAX (4u * 44100u)                   /* the hard cap: no voice lives longer than 4 s */
#define REL_RT RT(300)                          /* the release: a 300 ms time constant */
static const uint32_t RAT_Q16[5] = {16384u, 32768u, 65536u, 98304u, 131072u};   /* KNOB 1: 0.25x .. 2x of the carrier */

/* ---- HOME, and the way back (the parent's pattern: a 4 s fade, then stop_all) */
static volatile uint32_t hm_s;
static uint32_t hm_n;                     /* HOME: 0 playing, 1 fading, 2 silent; frames faded */
static int32_t hm_g = 32768;
#define HM_LEN (4u * 44100u)

static void stop_all(void)
{
    uint32_t i;
    k_dn = 0;
    for (i = 0; i < NKEYS; i++) key_slot[i] = 255u;
    for (i = 0; i < NV; i++) V[i].stage = 0;
}
static void resume(void) { if (hm_s) { stop_all(); hm_s = 0; hm_n = 0; hm_g = 32768; } }

static void key_down(uint32_t k)
{
    voice_t *v;
    uint32_t slot = v_next++ % NV, midi = 36u + deg(k);
    resume();                                   /* a key ends the HOME fade */
    /* pitch and increment BEFORE the gate: the ISR ordering rule (docs/RULES.md) */
    v = &V[slot];
    v->inc = note_inc(midi);
    v->minc = (uint32_t)(((uint64_t)v->inc * g_ratio_q16) >> 16);
    v->cph = 0; v->mph = 0;
    v->e = E30; v->a = 0; v->age = AGE_MAX;
    v->stage = 1;                               /* the gate last */
    k_dn |= 1u << k;
    key_slot[k] = (uint8_t)slot;
}
static void key_up(uint32_t k)
{
    if (!(k_dn >> k & 1u)) return;
    k_dn &= ~(1u << k);
    if (key_slot[k] != 255u) V[key_slot[k]].stage = 4;      /* its slot goes into release */
}
static void ev_drain(void)
{
    while (ev_r != ev_w) {
        uint32_t e = ev_q[ev_r & 31u];
        ev_r++;
        if (e < NKEYS) key_down(e);
        else if (e >= 32u && e < 32u + NKEYS) key_up(e - 32u);
        else if (e == EV_HOME) { if (hm_s == 0) { hm_s = 1; hm_n = 0; } }
    }
}

static void app_audio(int32_t *out, uint32_t n)
{
    static uint32_t blk;
    uint32_t i, t0 = fm1_ticks();
    for (i = 0; i < n; i++) {
        int32_t sum, xl;
        uint32_t j;
        voice_t *v;
        if (blk == 0) {                          /* every 32 frames: the knobs, the coefficients, the fade */
            uint32_t q, z;
            ev_drain();
            if (hm_s == 1u) {
                hm_n += 32u;
                if (hm_n >= HM_LEN) { hm_s = 2u; hm_g = 0; stop_all(); }
                else { uint32_t u = ((HM_LEN - hm_n) * 190u) >> 10; if (u > 32768u) u = 32768u; hm_g = (int32_t)((u * u) >> 15); }
            }
            for (q = 0; q < NP; q++) {
                int32_t tg = (int32_t)(P[q] > 127u ? 127u : P[q]) << 16;
                ks[q] += (tg - ks[q]) >> 4;
                kq[q] = (int32_t)(((int64_t)ks[q] * 258) >> 16);
            }
            g_ratio_q16 = RAT_Q16[(kq[0] * 4u) >> 15];                    /* KNOB 1: five steps, 0.25x .. 2x */
            g_dev_q15 = 1024 + ((kq[1] * 7168) >> 15);                    /* KNOB 2: 0.03 .. 0.25 of a cycle */
            {   int32_t dms = 3000 - ((2700 * kq[2]) >> 15);              /* KNOB 3: 3000 .. 300 ms, clamped */
                if (dms < 200) dms = 200;
                g_dec_rt = RT((uint32_t)dms);
                g_sus_q15 = 8192 + ((kq[2] * 24576) >> 15);               /* the sustain level, 0.25 .. 1.0 */
            }
            g_vol_q15 = m15(kq[3], 29491);                                /* KNOB 4: the volume */
            g_gain = (int32_t)(((int64_t)14418 * hm_g) >> 15);            /* 0.44 and the HOME fade, as the parent */
            g_vol_gain = m15(g_gain, g_vol_q15);                          /* the volume folded into the gain */
            for (z = 0; z < NV; z++)                                      /* held voices follow the ratio knob */
                if (V[z].stage) V[z].minc = (uint32_t)(((uint64_t)V[z].inc * g_ratio_q16) >> 16);
            blk = 32;
        }
        blk--;
        if (hm_s == 2u) continue;                /* silent after HOME: nothing to compute */
        sum = 0;
        for (j = 0; j < NV; j++) {
            int32_t m, off, s, env;
            v = &V[j];
            if (v->stage == 0) continue;
            /* the envelope, per sample but cheap: integer shifts only */
            if (v->stage == 1) {                 /* attack: ~10 ms up to full */
                v->a += ATK_STEP;
                if (v->a >= 32768) { v->a = 32768; v->stage = 2; }
            } else if (v->stage == 2) {          /* decay: down to the sustain level the knob sets */
                v->e -= (int32_t)(((int64_t)v->e * (int64_t)g_dec_rt) >> 24);
                if (v->e <= (g_sus_q15 << 15)) { v->e = g_sus_q15 << 15; v->stage = 3; }
            } else if (v->stage == 4) {          /* release: 300 ms down to silence */
                v->e -= (int32_t)(((int64_t)v->e * (int64_t)REL_RT) >> 24);
            }
            /* stage 3 holds e where it is: the sustain */
            if (--v->age == 0 || v->e < SIL) { v->stage = 0; continue; }   /* the slot frees: silent, or the 4 s cap */
            /* the two operators: the modulator's swing rides into the carrier's phase */
            m = sn(v->mph);
            v->mph += v->minc;
            off = (int32_t)(((int64_t)m * g_dev_q15) >> 15);
            v->cph += v->inc + ((uint32_t)off << 8);
            s = sn(v->cph);
            env = m15(m15(v->e >> 15, v->a), 32767);      /* vel fixed at full: the parent's amp shape */
            sum += m15(s, env);
        }
        xl = sat16(m15(sum, g_vol_gain));         /* the one gain: 14418 * HOME fade * volume; sat16 to +/-32767 */
        out[2u * i] += xl;
        out[2u * i + 1u] += xl;
    }
    t0 = fm1_ticks() - t0;
    if (t0 > load_peak) load_peak = t0;
}
/* @ENGINE_END */

/* ---- the screen: one page — the name band, the four knob bars, the keys that light.
   Night blue, turquoise type (tools/build.py SCREEN_COLOUR). */
#define C_BG RGB(9, 11, 32)
#define C_TRK RGB(30, 29, 68)
#define C_TWO RGB(66, 226, 214)                 /* the turquoise 0x471A, as tools/build.py SCREEN_COLOUR */
#define SP_END 1500u                            /* the start screen: ~1.5 s, the panel polled throughout */

static void draw_knob(uint32_t y, uint32_t v, uint16_t col)   /* a bar across the screen, a 24 px margin each side, no name */
{
    cv_begin(240, 22, C_BG);
    cv_rect(24, 7, 192, 8, C_TRK);
    cv_rect(24, 7, (int32_t)(v * 192u / 127u), 8, col);
    cv_blit(0, y);
}
static uint32_t row_y(uint32_t row) { return 78u + 41u * row; }   /* four rows: the four knobs */

static void draw_band(void)                     /* the app-name band, centred, above the knob rows */
{
    cv_begin(240, 44, C_BG);
    cv_text((int32_t)((240u - (uint32_t)text_w(&FONT_L, "TWO OP")) / 2u), 6, &FONT_L, "TWO OP", C_TWO);
    cv_blit(0, 16);
    lcd_sync();
}

static void splash(void)
{
    uint32_t t0 = fm1_ms, k;
    lcd_fill(0, 0, 240, 240, C_BG);
    draw_band();
    for (k = 0; k < 4u; k++) lcd_fill(24, row_y(k) + 7u, 192, 8, C_TRK);   /* the four empty tracks */
    lcd_sync();
    while (fm1_ms - t0 < SP_END)
        platform_poll();
    lcd_fill(0, 0, 240, 240, C_BG);
}

static int32_t turn(uint32_t *t, int32_t e)     /* detents -> a step; turn fast and it gets bigger */
{
    int32_t step = (fm1_ms - *t < 90u || e > 1 || e < -1) ? 10 : 4;
    *t = fm1_ms;
    return step * e;
}

/* ---- the main loop: no settings are kept; every start is the same. HOME only cuts the sound. */
static void app_main(void)
{
    uint8_t kn[NP];
    uint32_t prev = 0, drawn[NP] = {~0u, ~0u, ~0u, ~0u}, kt[NP], k;
    int32_t e;

    lcd_fill(0, 0, 240, 240, C_BG); lcd_sync();           /* first of all: the night blue wipes whatever the screen showed before */
    for (k = 0; k < NP; k++) kn[k] = (uint8_t)P[k];       /* the knobs restart where the engine's defaults are (they are not kept) */
    fm1_led_key(BTN_FX, 0); fm1_led_key(BTN_SEL, 0); fm1_led_key(BTN_PLAY, 0); fm1_led_key(BTN_REC, 0);

    splash();
    draw_band();                                          /* the page proper: the name stays up, the bars fill in below */
    for (k = 0; k < NP; k++) kt[k] = fm1_ms;

    for (;;) {
        uint32_t keys, down, up, b, rel;
        platform_poll();

        { uint32_t n = fm1_in.notes, j; keys = 0;     /* only our 12 keys exist (the white ones, in a row): all the other keys are off */
          for (j = 0; j < NKEYS; j++) if (n >> KB[j] & 1u) keys |= 1u << j; }
        down = keys & ~prev;
        up = prev & ~keys;
        prev = keys;
        for (k = 0; k < NKEYS; k++) {           /* the keys go to the audio interrupt, which owns the clock */
            if (down >> k & 1u) ev_post(k);
            if (up >> k & 1u) ev_post(32u + k);
        }

        b = fm1_input_edges(&rel);
        if (b & (1u << BTN_HOME)) ev_post(EV_HOME);      /* every voice fades out over 4 s; the knobs stay where they are */

        for (k = 0; k < NP; k++) {              /* the four knobs act on the engine, globally */
            if ((e = fm1_enc_take(ENC_KNOB1 + k)) != 0) {
                int32_t x = (int32_t)kn[k] + turn(&kt[k], e);
                kn[k] = (uint8_t)(x < 0 ? 0 : x > 127 ? 127 : x);
                P[k] = kn[k];
            }
        }

        for (k = 0; k < NKEYS; k++)             /* the lights: the keys held */
            fm1_led_key(KEY_LED(KB[k]), (int)(keys >> k & 1u));

        for (k = 0; k < NP; k++)                /* the bars follow the knobs, only when they moved */
            if (kn[k] != drawn[k]) { drawn[k] = kn[k]; draw_knob(row_y(k), kn[k], C_TWO); }
    }
}