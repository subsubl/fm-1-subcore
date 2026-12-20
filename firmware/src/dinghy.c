/* SPDX-License-Identifier: GPL-3.0-only */
/* ARP WAV: three voices, built on Dinghy. The same machine as the emulator (fm1.html): switch on, turn the knobs.
 *
 *   PRESETS             three voices, left to right: ARP, WAV, KIT
 *   KEYS                ARP: the chord you play is held and loops, until you play another one (the arpeggio)
 *                       WAV: a bass drone: the note sounds until you play another key
 *                       KIT: the keys are off, the drums play by themselves
 *                       the keys are the notes of the C major scale (do re mi fa sol la si do ...), as on the emulator
 *   KNOB 1..4           ARP  range, cutoff, rush, volume
 *                       WAV  cutoff, saturation + detune, spaceship, volume
 *                       KIT  kick, snare, hi-hat, radio (volumes, they start at zero; the radio sweeps the dial)
 *   SELECT              the tempo, 20 .. 200 BPM
 *   HOME                every voice fades out over 4 s, then silence. The knobs stay where they are.
 *                       The radio's stations change places. A key (ARP / WAV) or a KIT knob starts the sound again.
 *
 * The three voices run on one clock of 16 steps, so the arpeggio and the drums are always locked together.
 * Integers only (no FPU, no libgcc, no 64-bit division). The tables are in acid_tables.h and in this file.
 * Settings: the ARP and WAV knobs, the tempo and the preset are kept when the FM-1 is switched off, like a physical machine.
 *   The KIT knobs always restart at 0 (the drums play by themselves). The Master is kept by the platform.
 *   The save happens after HOME, once the sound has faded out and the knobs have not moved for 2 s
 *   (writing the flash stops the sound for about 50 ms). Changes made without pressing HOME are not kept. */
#define APP_NAME "ARP WAV"
static void app_idle(void) {}
#define LCD_IDLE app_idle
#include "platform.c"
#include "acid_tables.h"

/* @ENGINE_BEGIN */
#define NP 12u                                  /* the knobs: ARP 0..3, WAV 4..7, KIT 8..11 (the 4th of ARP and WAV is the volume) */

/* ---- tanh (made once, by script) */
static const int16_t TANHQ[257] = {0,512,1024,1535,2045,2555,3063,3570,4075,4578,5079,5577,6073,6566,7056,7542,8025,8505,8980,9452,9919,10382,10840,11294,11742,12186,12625,13058,13486,13908,14325,14737,15142,15542,15936,16324,16706,17081,17451,17815,18173,18524,18869,19208,19541,19868,20189,20503,20812,21114,21411,21701,21986,22264,22537,22804,23065,23320,23570,23815,24053,24287,24515,24738,24955,25168,25375,25578,25775,25968,26156,26339,26518,26693,26863,27029,27190,27348,27501,27650,27796,27937,28075,28210,28340,28468,28592,28712,28829,28943,29054,29162,29267,29369,29469,29565,29659,29750,29839,29925,30009,30090,30169,30246,30321,30393,30464,30532,30599,30663,30726,30787,30846,30903,30959,31013,31066,31117,31166,31215,31261,31306,31350,31393,31435,31475,31514,31552,31588,31624,31658,31692,31725,31756,31787,31817,31845,31873,31900,31927,31952,31977,32001,32024,32047,32069,32090,32111,32131,32150,32169,32187,32205,32222,32239,32255,32270,32286,32300,32315,32328,32342,32355,32367,32380,32391,32403,32414,32425,32435,32446,32455,32465,32474,32483,32492,32500,32508,32516,32524,32531,32539,32546,32553,32559,32565,32572,32578,32583,32589,32595,32600,32605,32610,32615,32619,32624,32628,32633,32637,32641,32645,32648,32652,32656,32659,32662,32666,32669,32672,32675,32677,32680,32683,32685,32688,32690,32693,32695,32697,32699,32701,32703,32705,32707,32709,32711,32713,32714,32716,32717,32719,32720,32722,32723,32725,32726,32727,32728,32730,32731,32732,32733,32734,32735,32736,32737,32738,32739,32740,32740,32741,32742,32743,32744,32744,32745};
/* GT[i] = tan(pi fc / 44100) in Q16 for fc = 40 Hz * 2^(i/16): the coefficient of the state-variable filters (made once, by script) */
static const uint32_t GT[140] = {187,195,204,213,222,232,242,253,264,276,288,301,314,328,342,358,373,390,407,425,444,464,484,506,528,552,576,602,628,656,685,715,747,780,815,851,888,928,969,1012,1056,1103,1152,1203,1256,1312,1370,1431,1494,1560,1630,1702,1777,1856,1938,2024,2114,2207,2305,2407,2514,2625,2742,2863,2990,3123,3261,3406,3557,3715,3879,4052,4231,4419,4616,4821,5035,5259,5493,5737,5992,6259,6538,6830,7135,7453,7786,8134,8498,8879,9277,9694,10130,10586,11063,11563,12086,12634,13208,13810,14440,15101,15795,16523,17287,18090,18934,19821,20755,21739,22775,23869,25023,26243,27535,28903,30354,31897,33538,35289,37160,39164,41317,43634,46138,48853,51807,55038,58588,62510,66874,71763,77288,83595,90877,99399,109539,121842,137141,156760};

/* ---- the level of the ARP after its filter (the other voices are set where they are made) */
#define ARPG 31130                              /* 0.95 (Q15) */

/* ---- shared with the audio ISR: one writer each */
static volatile uint32_t P[NP] = {0, 0, 0, 100, 0, 0, 0, 100, 0, 0, 0, 0};
static volatile uint32_t step_len = 5512u;      /* frames per 16th (120 BPM) */
static volatile uint32_t a_mask;                /* the held chord: bit k = key k (for the LEDs) */
static volatile uint32_t b_key = 255u;          /* the bass note's key, 255: none */
static volatile uint32_t cur_tg;                /* the voice on the screen: 0 ARP, 1 WAV, 2 KIT */
static volatile uint32_t load_peak;             /* the longest app_audio call, in timer ticks */

#define EV_HOME 67u
#define EV_REL 68u
#define EV_KIT 69u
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
#define RT10(d) (3804490u / (uint32_t)(d))      /* the same, the time in tenths of a millisecond */

static int32_t m15(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 15); }
static int32_t sn(uint32_t ph)                  /* a sine of a 32-bit phase, Q15 */
{
    uint32_t i = ph >> 24, f = (ph >> 16) & 255u;
    int32_t a = SIN256[i], b = SIN256[(i + 1u) & 255u];
    return a + (((b - a) * (int32_t)f) >> 8);
}
static uint32_t pw2(int32_t x100)               /* 2^(x/1200), Q16, x in cents */
{
    int32_t o = 0, s, f;
    while (x100 < 0) { x100 += 1200; o--; }
    while (x100 >= 1200) { x100 -= 1200; o++; }
    s = x100 / 100; f = x100 % 100;
    {
        uint32_t v = PW2[s] + (uint32_t)(((int32_t)(PW2[s + 1] - PW2[s]) * f) / 100);
        return o >= 0 ? v << o : v >> -o;
    }
}
static uint32_t ae_mulq(uint32_t a, uint32_t r) { return (uint32_t)(((uint64_t)a * r) >> 16); }
static int32_t tanhq(int32_t x)                 /* tanh of a Q15 number (up to 4.0 and beyond: it is 1), Q15 */
{
    uint32_t at = (uint32_t)(x < 0 ? -x : x), ti;
    int32_t th;
    if (at >= 131072u) th = 32767; else { ti = at >> 9; th = TANHQ[ti] + (((TANHQ[ti + 1u] - TANHQ[ti]) * (int32_t)(at & 511u)) >> 9); }
    return x < 0 ? -th : th;
}

/* a Chamberlin low-pass (the radio's hiss) */
typedef struct { int32_t low, band; } svf_t;
static int32_t svf(svf_t *s, int32_t in, int32_t f, int32_t q)   /* the band is in s->band */
{
    int32_t high;
    s->low += (int32_t)(((int64_t)f * s->band) >> 15);
    high = in - s->low - (int32_t)(((int64_t)q * s->band) >> 15);
    s->band += (int32_t)(((int64_t)f * high) >> 15);
    if (s->band > 262143) s->band = 262143; else if (s->band < -262143) s->band = -262143;
    if (s->low > 262143) s->low = 262143; else if (s->low < -262143) s->low = -262143;
    return s->low;
}

/* the voices' filters: a state-variable low-pass that stays stable and keeps its resonance when it opens (the "TPT" one)
   g: the cutoff in Q16 (GT), k: the damping in Q16 (small = resonant); a[0..2]: the three coefficients, Q16 */
typedef struct { int32_t s1, s2; } tp_t;
static int32_t gt(int32_t cents)                /* the coefficient g for a cutoff of 40 Hz * 2^(cents/1200), up to 15 kHz */
{
    uint32_t i, f;
    if (cents < 0) cents = 0; else if (cents > 10260) cents = 10260;
    i = (uint32_t)cents / 75u; f = (uint32_t)cents % 75u;
    return (int32_t)(GT[i] + (uint32_t)(((int32_t)(GT[i + 1u] - GT[i]) * (int32_t)f) / 75));
}
static void tpt_k(int32_t g, int32_t k, int32_t *a)
{
    uint32_t den = 65536u + (uint32_t)(((int64_t)g * (g + k)) >> 16);
    a[0] = (int32_t)(0xFFFFFFFFu / den);
    a[1] = (int32_t)(((int64_t)g * a[0]) >> 16);
    a[2] = (int32_t)(((int64_t)g * a[1]) >> 16);
}
static int32_t tpt(tp_t *f, int32_t x, const int32_t *a)
{
    int32_t v3 = x - f->s2, v1, v2;
    v1 = (int32_t)(((int64_t)a[0] * f->s1 + (int64_t)a[1] * v3) >> 16);
    v2 = f->s2 + (int32_t)(((int64_t)a[1] * f->s1 + (int64_t)a[2] * v3) >> 16);
    f->s1 = 2 * v1 - f->s1; f->s2 = 2 * v2 - f->s2;
    if (f->s1 > 3000000) f->s1 = 3000000; else if (f->s1 < -3000000) f->s1 = -3000000;
    if (f->s2 > 3000000) f->s2 = 3000000; else if (f->s2 < -3000000) f->s2 = -3000000;
    return v2;
}

/* a saw and a pulse without aliasing (polyBLEP): t the phase, dt its step, q = dt >> 15 */
static int32_t pbr(uint32_t t, uint32_t dt, uint32_t q)     /* the correction near a jump, Q15 */
{
    int32_t x;
    if (t < dt) { x = (int32_t)(t / q); if (x > 32768) x = 32768; return 2 * x - ((x * x) >> 15) - 32768; }
    t = 0u - t;
    if (t < dt) { x = (int32_t)(t / q); if (x > 32768) x = 32768; return ((x * x) >> 15) - 2 * x + 32768; }
    return 0;
}
static int32_t saw(uint32_t t, uint32_t dt) { return ((int32_t)(t ^ 0x80000000u) >> 16) - pbr(t, dt, (dt >> 15) | 1u); }
static int32_t pulse(uint32_t t, uint32_t dt, uint32_t w)
{
    uint32_t q = (dt >> 15) | 1u;
    return (t < w ? 32767 : -32767) + pbr(t, dt, q) - pbr(t - w, dt, q);
}
static int32_t tclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x;
    if (a > 24000) { uint32_t o = (uint32_t)(a - 24000); a = 24000 + (int32_t)(o * 8767u / (o + 8767u)); }
    return x < 0 ? -a : a;
}
static int16_t sat16(int32_t x) { return (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x); }

static uint32_t ae_rng = 2463534242u;
static uint32_t ae_rnd(void) { ae_rng ^= ae_rng << 13; ae_rng ^= ae_rng >> 17; ae_rng ^= ae_rng << 5; return ae_rng; }
static int32_t ae_noise(void) { return (int32_t)(ae_rnd() >> 16) - 32768; }
static uint32_t deg(uint32_t k)                 /* the key k = the k-th note of the C major scale: do re mi fa sol la si do... (as on the emulator) */
{
    static const uint8_t T[7] = {0, 2, 4, 5, 7, 9, 11};
    return 12u * (k / 7u) + T[k % 7u];
}

/* ================================================================================================================
 * The engine (the audio interrupt only). One clock of 16 steps for the three voices.
 * ============================================================================================================ */
static int32_t ks[NP] = {0, 0, 0, 100 << 16, 0, 0, 0, 100 << 16, 0, 0, 0, 0};   /* the knobs, smoothed (Q16): no crackle when you turn one */
static int32_t kq[NP];                          /* the same, 0..1 in Q15 */
static uint32_t ae_stcnt, ae_stp, bars;         /* frames into the step, the step 0..15, the bars played */
static volatile uint32_t hm_s;
static uint32_t hm_n;                     /* HOME: 0 playing, 1 fading, 2 silent; frames faded */
static int32_t hm_g = 32768;
#define HM_LEN (4u * 44100u)
static uint32_t k_dn, kpart[27], a_heldn, kit_run = 1u;
static uint32_t fx_clr = 32768u;                         /* the echo and reverb memory still to wipe (a little each block, after HOME) */

/* the pumping: the kick digs a hole in the bass and the arp */
static int32_t pu_e, pu_s;

/* ---- ARP: plucked voices (two detuned saws and a sine), a 24 dB resonant filter that opens at every note, a ping-pong echo */
#define NV 12u
typedef struct { uint32_t p0, p1, p2, inc, d0, d1, d2, dec; int32_t e, a, atk, v; } av_t;
static av_t AV[NV];
static uint32_t av_next, a_cnt, a_rl, a_rg, a_rc, a_n;
static uint8_t a_list[27];
static int32_t a_rt, a_rs, a_fe, a_vol, a_c1[3], a_c2[3];
static uint32_t a_l1, a_l2, a_pm = 65536u, a_det;
static tp_t a_f1, a_f2;
static void arp_rebuild(void)
{
    uint32_t k, m = a_mask;
    a_n = 0;
    for (k = 0; k < 27u; k++) if (m >> k & 1u) a_list[a_n++] = (uint8_t)k;
}
static uint32_t arp_midi(uint32_t idx) { return 48u + deg(a_list[idx % a_n]) + 12u * (idx / a_n); }   /* the list: the chord, then the chord an octave up... */
static void av_rates(av_t *v)
{
    uint32_t d0 = ae_mulq(v->inc, a_pm), t;
    if (d0 > 0x60000000u) d0 = 0x60000000u;
    t = (uint32_t)(((uint64_t)d0 * a_det) >> 16);
    v->d0 = d0; v->d1 = d0 + t; v->d2 = d0 - t;
}
static void arp_trig(uint32_t note, int32_t vel)
{
    av_t *v = &AV[av_next];
    int32_t r = kq[2], c = kq[1], x, cents, r25;
    av_next = (av_next + 1u) % NV;
    r25 = (m15(m15(r, r), r) + m15(r, r)) >> 1;                         /* about r^2.5 */
    x = (int32_t)(ae_rnd() >> 17) - 16384;                              /* -1..1 in Q14 */
    cents = (int32_t)(((((int64_t)x * r25) >> 15) * 173) >> 14);        /* each note slips by up to 173 cents when the arp is wild */
    v->inc = ae_mulq(note_inc(note), pw2(cents));
    v->p0 = 0; v->p1 = ae_rnd(); v->p2 = ae_rnd();
    v->e = E30; v->a = 0; v->v = vel;
    v->atk = 7430 / (50 - ((30 * c) >> 15));                            /* 5 ms (soft) .. 2 ms (open) */
    v->dec = RT(300 - ((120 * r) >> 15) - ((60 * c) >> 15));            /* soft: long notes; wild: short ones */
    a_fe = 32768;                                                       /* every note opens the filter for a moment: the pluck */
    av_rates(v);
}
static void arp_step(uint32_t s)
{
    uint32_t R = 1u + (P[0] > 127u ? 3u : P[0] >> 5), r = P[2] > 127u ? 127u : P[2], sub;
    int32_t vel;
    if (!a_n) return;
    vel = (s & 3u) == 0u ? 32767 : (s & 1u) ? 22938 : 28836;            /* a little accent: the beat sounds more */
    arp_trig(arp_midi(a_cnt % (a_n * R)), vel); a_cnt++;
    /* knob 3, the rush: in each bar the arpeggio runs away: more and more notes per step (up to 4), and the pitch climbs */
    a_rt = (int32_t)((r * 258u * s) / 15u);
    sub = 1u + (r * s * 399u) / 190500u;
    a_rl = sub - 1u; a_rg = step_len / sub; if (a_rg < 1u) a_rg = 1u; a_rc = a_rg;
}
static void arp_block(void)                     /* every 32 frames */
{
    int32_t rn = kq[0], cn = kq[1], un = kq[2], ft = (rn + cn + un) / 3, ftq = m15(ft, ft), l1, l2, pc, cents, g, k1;
    uint32_t j;
    (void)rn;
    a_l1 += (32u * HZ_INC / 100u) * (23u + (uint32_t)((260 * ft) >> 15));        /* the slow drift: 0.23 .. 2.8 Hz */
    a_l2 += (32u * HZ_INC / 100u) * (8u + (uint32_t)((90 * ft) >> 15));
    l1 = sn(a_l1); l2 = sn(a_l2);
    a_rs += ((a_rt - a_rs) * 26) >> 10;                                          /* the run-away follows its target slowly */
    pc = (m15(ftq, l1 + ((l2 * 22938) >> 15)) * 10386) / 32768000 + ((900 * a_rs) >> 15);   /* a vibrato, and up to 9/12 of an octave */
    a_pm = pw2(pc);
    a_det = 131u + (uint32_t)((393 * ft) >> 15) + (uint32_t)((786 * m15(a_rs, a_rs)) >> 15);   /* the two saws drift apart */
    a_fe = (a_fe * 32628) >> 15;
    cents = 3897 + ((5760 * cn) >> 15) + ((2400 * a_fe) >> 15) - ((1080 * m15(a_fe, cn)) >> 15) + ((720 * m15(ft, l2)) >> 15);   /* 380 Hz * 2^(...) */
    g = gt(cents);
    k1 = 81920 - ((40632 * cn) >> 15) - ((13107 * un) >> 15);
    tpt_k(g, k1, a_c1); tpt_k(g, 85197, a_c2);
    a_vol = m15(kq[3], ARPG);
    for (j = 0; j < NV; j++) if (AV[j].e >= 107374) av_rates(&AV[j]);
}

/* ---- the echo (ping-pong, a dotted eighth) and the reverb */
#define DMASK 32767u
static int16_t dl[32768] __attribute__((section(".pool")));
static int16_t dr[32768] __attribute__((section(".pool")));
static uint32_t dpos, dlen = 16536u, dq = 16536u << 8, d_lfo;
static int32_t dlpl, dlpr, dq_off, d_fb;
#define RV_TOT 12006u
static int16_t rvb[RV_TOT] __attribute__((section(".pool")));
static const uint16_t RV_LEN[12] = {1116, 1188, 1277, 1356, 1139, 1211, 1300, 1379, 556, 441, 579, 464};
static const uint16_t RV_OFF[12] = {0, 1116, 2304, 3581, 4937, 6076, 7287, 8587, 9966, 10522, 10963, 11542};
static uint16_t rvp[12];
static int32_t rv_cf[8];
static void reverb(int32_t in, int32_t *oL, int32_t *oR)       /* four combs and two all-passes a side (a small room) */
{
    int32_t sl = 0, sr = 0, y, i, bo;
    int16_t *b;
    for (i = 0; i < 4; i++) {
        b = &rvb[RV_OFF[i]]; y = b[rvp[i]];
        rv_cf[i] += ((y - rv_cf[i]) * 19661) >> 15;
        b[rvp[i]] = sat16(in + ((rv_cf[i] * 27525) >> 15));
        if (++rvp[i] >= RV_LEN[i]) rvp[i] = 0;
        sl += y;
        b = &rvb[RV_OFF[4 + i]]; y = b[rvp[4 + i]];
        rv_cf[4 + i] += ((y - rv_cf[4 + i]) * 19661) >> 15;
        b[rvp[4 + i]] = sat16(in + ((rv_cf[4 + i] * 27525) >> 15));
        if (++rvp[4 + i] >= RV_LEN[4 + i]) rvp[4 + i] = 0;
        sr += y;
    }
    for (i = 0; i < 2; i++) {
        b = &rvb[RV_OFF[8 + i]]; bo = b[rvp[8 + i]];
        b[rvp[8 + i]] = sat16(sl + (bo >> 1)); sl = bo - sl;
        if (++rvp[8 + i] >= RV_LEN[8 + i]) rvp[8 + i] = 0;
        b = &rvb[RV_OFF[10 + i]]; bo = b[rvp[10 + i]];
        b[rvp[10 + i]] = sat16(sr + (bo >> 1)); sr = bo - sr;
        if (++rvp[10 + i] >= RV_LEN[10 + i]) rvp[10 + i] = 0;
    }
    *oL = sl; *oR = sr;
}

/* ---- WAV: the bass. Two saws, a moving pulse and a sine in a 24 dB resonant filter; knob 1 opens it, knob 2 saturates and detunes,
   knob 3 is the spaceship engine (lower, drifting, FM, a rhythmic chop) */
static uint32_t b_on, b_p1, b_p2, b_p3, b_pm, b_l1, b_l2, b_inc, b_inct, b_dt1, b_dt2, b_dt3, b_dm, b_w;
static int32_t b_gs = 32768, b_gt = 32768, b_fe, b_amp, b_dc, b_gsaw, b_gsin, b_dv, b_bias, b_tb, b_sq, b_c1[3], b_c2[3];
static int64_t b_pmk;
static tp_t b_f1, b_f2;
static void bass_block(void)                    /* every 32 frames */
{
    int32_t c1 = kq[4], d2 = kq[5], sh = kq[6], shq = m15(sh, sh), m1, m2, pc, cents, g, idx;
    uint32_t dtb, bdet, pos, bp;
    b_l1 += (32u * HZ_INC / 100u) * (17u + (uint32_t)((240 * sh) >> 15));         /* 0.17 .. 2.6 Hz */
    b_l2 += (3116u) * (71u + (uint32_t)((530 * sh) >> 15));                      /* 0.07 .. 0.6 Hz */
    m1 = sn(b_l1); m2 = sn(b_l2);
    b_inc = (uint32_t)((int32_t)b_inc + (int32_t)(((int64_t)((int32_t)(b_inct - b_inc)) * 1235) >> 15));   /* the glide to a new note */
    pc = (m15(shq, m1 * 31 + m2 * 19) >> 15) - ((1440 * sh) >> 15);              /* the pitch drifts, and falls up to 1.2 octave */
    dtb = ae_mulq(b_inc, pw2(pc));
    bdet = 164u + (uint32_t)((721 * d2) >> 15) + (uint32_t)((2294 * sh) >> 15);   /* the detune: 0.25 % .. 4.7 % */
    b_dt1 = dtb;
    b_dt2 = dtb + (uint32_t)(((uint64_t)dtb * bdet) >> 16);
    b_dt3 = dtb - (uint32_t)(((uint64_t)dtb * ((bdet * 52429u) >> 16)) >> 16);
    b_dm = ae_mulq(dtb, (uint32_t)(98304 + 3 * sh));                          /* the modulator runs 1.5 .. 3 times faster */
    b_w = 0x80000000u + (uint32_t)(m2 * 26214);                                  /* the pulse width moves slowly: 30 % .. 70 % */
    b_pmk = ((int64_t)shq * 384418000) >> 15;                                       /* the FM index (9 rad at most), in turns of Q28 */
    b_fe = (b_fe * 32700) >> 15;
    cents = 1200 + ((6600 * c1) >> 15) + ((2160 * b_fe) >> 15) + ((1200 * m15(sh, (39322 * m2 + 16384 * m1) >> 15)) >> 15);   /* 80 Hz * 2^(...) */
    if (cents > 9875) cents = 9875;
    g = gt(cents);
    tpt_k(g, 62259 - ((36045 * c1) >> 15) - ((16384 * sh) >> 15), b_c1);
    tpt_k(g, 65536, b_c2);
    b_gsaw = 32768 - ((9830 * sh) >> 15); b_gsin = 13763 + ((16384 * sh) >> 15);
    b_dv = 256 + ((2560 * d2) >> 15); b_bias = (8192 * d2) >> 15; b_tb = tanhq(b_bias);
    idx = (144 * d2) >> 15;
    b_sq = 17039 + ((32112 * (int32_t)EXP256[idx]) >> 15);                       /* the saturation does not make it louder */
    /* the chop: a rhythmic gate that doubles its speed every bar (1, 2, 4, 8 a beat) */
    pos = ((((ae_stp + 15u) & 3u) * step_len + ae_stcnt) * 16384u) / step_len;
    bp = (pos << (bars & 3u)) & 0xFFFFu;
    b_gt = bp < 36045u ? 32768 : 32768 - ((26214 * sh) >> 15);
}
static int32_t bass_sample(void)
{
    int32_t o, by, x, si;
    if (!b_on && b_amp < 16) return 0;
    b_amp += ((b_on ? 32767 : 0) - b_amp) >> 9;
    b_gs += (b_gt - b_gs) >> 7;
    b_p1 += b_dt1; b_p2 += b_dt2; b_p3 += b_dt3; b_pm += b_dm;
    si = sn(b_p1 + (uint32_t)(((int64_t)sn(b_pm) * b_pmk) >> 11));
    o = m15((13107 * saw(b_p1, b_dt1) + 11141 * saw(b_p2, b_dt2) + 7209 * pulse(b_p3, b_dt3, b_w)) >> 15, b_gsaw) + m15(si, b_gsin);
    by = tpt(&b_f1, o, b_c1);
    by = tpt(&b_f2, by, b_c2);
    x = tanhq((int32_t)(((int64_t)by * b_dv) >> 8) + b_bias) - b_tb;
    x = m15(x, b_sq);
    b_dc += (x - b_dc) >> 8; x -= b_dc;
    return m15(m15(m15(x, 22938), b_amp), b_gs);
}

/* ---- KIT: a drum machine from the eighties: a kick, a gated snare, a hi-hat, and a radio (the fourth knob) */
static int32_t kk_e, kk_pe, kk_c, sn_k, sn_t, sn_l1, sn_l2, hat_e, hat_l, rv_sn;
static uint32_t kk_ph, sn_ph, sn_n, sn_on, hat_ph[6];
static const uint16_t HAT_F[6] = {370, 548, 665, 941, 972, 1440};
static void kit_hit(uint32_t s)                 /* the 4 on the floor: a kick on every beat, the snare on 2 and 4, the hat on the off-beats */
{
    if ((s & 3u) == 0u) { kk_e = E30; kk_pe = E30; kk_c = E30; kk_ph = 0; if (P[8]) pu_e = E30; }
    if (s == 4u || s == 12u) { sn_on = 1u; sn_n = 0; sn_k = E30; sn_t = E30; sn_ph = 0; }
    if ((s & 3u) == 2u) hat_e = 1449551462;     /* 1.35 */
}
static int32_t kit_sample(void)
{
    int32_t out = 0, n, g;
    if (kk_e > 1000) {
        uint32_t inc = 46u * HZ_INC + (uint32_t)(((uint64_t)(150u * HZ_INC) * (uint32_t)(kk_pe >> 15)) >> 15);
        int32_t s;
        kk_ph += inc;
        s = m15(tanhq(m15(sn(kk_ph), 55706)), kk_e >> 15);
        s += m15(m15(ae_noise(), kk_c >> 15), 11469);
        out += m15(m15(s, 31130), kq[8]);
        kk_e -= (int32_t)(((int64_t)kk_e * RT(200)) >> 24);
        kk_pe -= (int32_t)(((int64_t)kk_pe * RT(22)) >> 24);
        kk_c -= (int32_t)(((int64_t)kk_c * RT10(25)) >> 24);
    }
    if (sn_on) {                                /* gated: the noise is cut short, as in the old records */
        sn_n++;
        if (sn_n < 4851u) g = 32768 - (int32_t)((sn_n * 132800u) >> 16);
        else if (sn_n < 5512u) g = 22938 - (int32_t)(((sn_n - 4851u) * 2221u) >> 6);
        else { g = 0; sn_on = 0; }
        n = ae_noise();
        sn_l1 += ((n - sn_l1) * 5243) >> 15;
        sn_l2 += (((n - sn_l1) - sn_l2) * 19661) >> 15;
        sn_ph += 170u * HZ_INC + (uint32_t)(((uint64_t)(70u * HZ_INC) * (uint32_t)(sn_t >> 15)) >> 15);
        g = m15(m15(sn_l2, g), 45875) + m15(m15(sn_l2, sn_k >> 15), 22938) + m15(m15(sn(sn_ph), sn_t >> 15), 16384);
        g = m15(g, kq[9]);
        out += g; rv_sn += g;
        sn_k -= (int32_t)(((int64_t)sn_k * RT(12)) >> 24);
        sn_t -= (int32_t)(((int64_t)sn_t * RT(55)) >> 24);
    }
    if (hat_e > 107374) {                       /* six square waves and noise: metallic */
        int32_t hs = 0, hn, q;
        for (q = 0; q < 6; q++) { hat_ph[q] += (uint32_t)HAT_F[q] * HZ_INC; hs += (int32_t)hat_ph[q] < 0 ? -1 : 1; }
        hn = hs * 4588 + (ae_noise() >> 1);
        hat_l += ((hn - hat_l) * 13763) >> 15;
        out += m15(m15(m15(hn - hat_l, hat_e >> 15), 55706), kq[10]);
        hat_e -= (int32_t)(((int64_t)hat_e * RT(75)) >> 24);
    }
    return out;
}

/* the radio: a hiss that follows the dial, a whistle between the stations, and seven stations of odd little sounds (a small speaker).
   The seven sounds change places at every start and every HOME. */
static const uint16_t STN[7] = {2621, 7209, 11796, 16384, 20972, 25559, 30147};      /* 0.08 + 0.14 i, Q15 */
static uint8_t rd_perm[7] = {0, 1, 2, 3, 4, 5, 6};
static void rd_shuffle(void)
{
    uint32_t a, b;
    uint8_t t;
    for (a = 6; a > 0; a--) { b = ae_rnd() % (a + 1u); t = rd_perm[a]; rd_perm[a] = rd_perm[b]; rd_perm[b] = t; }
}
static int32_t rd_q, rd_cr, rd_h, rd_lp;
static uint32_t rd_t, rd_a, rd_b, rd_wh, rd_l, rd_m, rd_u, rd_hold, rd_tr;
static int32_t rd_b2;
static svf_t rd_sv;
static uint32_t rd_f;
static int32_t radio_sample(void)
{
    int32_t d, gate, sg, x, n, s = 0, dist, wa, f, si;
    uint32_t t9, t6, t4, fc;
    rd_q += (((int32_t)(P[11] * 258u)) - rd_q) >> 9;
    gate = rd_q;                                                           /* the knob also raises the volume, in a straight line */
    rd_t++;
    if (gate < 66) return 0;
    d = 1311 + ((rd_q * 30147) >> 15);                                     /* the dial: 0.04 .. 0.96 */
    si = d < 2621 ? 0 : ((d - 2621) * 7143 / 1000 + 16384) >> 15; if (si > 6) si = 6;
    dist = d - (int32_t)STN[si]; if (dist < 0) dist = -dist;
    sg = 32768 - dist * 32768 / 1311; if (sg < 0) sg = 0; sg = (sg * sg) >> 15;
    si = rd_perm[si];
    t9 = (rd_t * 9u / 44100u) & 15u; t6 = (rd_t * 6u / 44100u) & 1u; t4 = (rd_t * 4u / 44100u) & 1u;
    n = ae_noise();
    /* the hiss: a band-pass that follows the dial (300 Hz .. 9 kHz) */
    fc = (uint32_t)(((uint64_t)pw2((int32_t)((uint32_t)d * 6000u >> 15)) * 300u) >> 16);
    f = 2 * sn(fc * 48696u); if (f > 30000) f = 30000;
    svf(&rd_sv, n, f, 36000);
    x = (int32_t)(((int64_t)rd_sv.band * 22938 >> 15) * (32768 - ((sg * 27853) >> 15)) >> 15);
    if ((ae_rnd() >> 12) < 2097u) rd_cr = 32768;                 /* a crackle now and then (0.0005 per frame) */
    rd_cr -= rd_cr >> 7;
    x += (((n * rd_cr) >> 15) * 13107) >> 15;
    /* the whistle between the stations: the beat note falls to nothing when the station is tuned */
    if (dist < 655) wa = (dist - 98) * 32768 / 557; else if (dist < 1638) wa = 32768; else if (dist < 3932) wa = (3932 - dist) * 32768 / 2294; else wa = 0;
    if (wa < 0) wa = 0;
    rd_wh += (120u + (uint32_t)dist * 9000u / 32768u) * HZ_INC;
    x += (((sn(rd_wh) * wa) >> 15) * 5243) >> 15;
    /* the station */
    if (sg > 30) {
        if (si == 0) { rd_a += 650u * HZ_INC; s = (0xB5D1u >> t9) & 1u ? sn(rd_a) : 0; }
        else if (si == 1) { rd_l += 5u * HZ_INC; rd_m += 20150u; rd_a += (uint32_t)(440 + ((70 * sn(rd_l)) >> 15)) * HZ_INC; s = (int32_t)(((int64_t)sn(rd_a) * (19661 + ((13107 * sn(rd_m)) >> 15))) >> 15); }
        else if (si == 2) { if (rd_hold == 0) { rd_f = 300u + ae_rnd() % 1500u; rd_hold = 4851u; rd_b2 = 32768; } rd_hold--; rd_b2 -= rd_b2 >> 11; rd_a += rd_f * HZ_INC; s = (sn(rd_a) * rd_b2) >> 15; }
        else if (si == 3) { rd_a += 110u * HZ_INC; s = (int32_t)rd_a < 0 ? -19661 : 19661; if (!t6) s = (s * 5) >> 5; }
        else if (si == 4) {
            int32_t br;
            if (rd_hold == 0) { rd_f = 200u + ae_rnd() % 2300u; rd_hold = 3528u; rd_b2 = (ae_rnd() % 10u) < 8u; }
            rd_hold--;
            br = rd_f * 41u > 32768u ? 32768 : (int32_t)(rd_f * 41u);
            rd_a += rd_f * HZ_INC;
            s = rd_b2 ? ((((n * br) >> 15) * 16384) >> 15) + ((sn(rd_a) * 9830) >> 15) : 0;
        }
        else if (si == 5) { int32_t u2; rd_u += 68173u; u2 = (int32_t)((rd_u >> 17) * (rd_u >> 17) >> 15); rd_a += (uint32_t)(300 + ((1500 * u2) >> 15)) * HZ_INC; s = (sn(rd_a) * (32768 - (int32_t)(rd_u >> 17))) >> 15; }
        else { rd_a += 90u * HZ_INC; rd_b += 333u * HZ_INC; s = (((int32_t)rd_a >> 16) * sn(rd_b)) >> 15; if (!t4) s = (s * 6554) >> 15; }
        x += (((s * sg) >> 15) * 22938) >> 15;
    }
    /* a small speaker: no bass, no treble, a little distortion, a signal that waves */
    rd_tr += 88u * HZ_INC / 100u;
    x = m15(x, 26214 + ((6554 * sn(rd_tr)) >> 15));
    rd_h += ((x - rd_h) * 1638) >> 15; x -= rd_h;
    rd_lp += ((x - rd_lp) * 10813) >> 15;
    return m15(m15(tanhq(m15(rd_lp, 52429)), gate), 16384);
}

/* ---- HOME, and the way back */
static void stop_all(void)
{
    uint32_t i;
    a_mask = 0; a_n = 0; a_heldn = 0; k_dn = 0; a_rl = 0; b_on = 0; b_key = 255u; b_amp = 0; kit_run = 0;
    for (i = 0; i < NV; i++) AV[i].e = 0;
    kk_e = 0; sn_on = 0; hat_e = 0; rd_q = 0; rd_cr = 0; pu_e = 0; pu_s = 0; a_fe = 0; b_fe = 0; rd_h = 0; rd_lp = 0;
    a_f1.s1 = a_f1.s2 = a_f2.s1 = a_f2.s2 = 0; b_f1.s1 = b_f1.s2 = b_f2.s1 = b_f2.s2 = 0;
    dlpl = 0; dlpr = 0; fx_clr = 32768u;
    rd_shuffle();                                /* the radio's stations change places */
}
static void resume(void) { if (hm_s) { stop_all(); hm_s = 0; hm_n = 0; hm_g = 32768; } }

static void key_down(uint32_t k)
{
    uint32_t tg = cur_tg;
    if (tg > 1u) return;                         /* the KIT plays by itself: its keys are off */
    resume();
    k_dn |= 1u << k; kpart[k] = tg;
    if (tg == 0u) {                              /* the arp: a new chord when you start from nothing, otherwise the keys are added */
        if (a_heldn == 0u) a_mask = 0;
        a_mask |= 1u << k;
        a_heldn++;
        arp_rebuild();
    } else {                                     /* the bass: this note sounds until another key */
        b_key = k; b_inct = note_inc(36u + deg(k));
        if (!b_on) { b_inc = b_inct; }
        b_on = 1u; b_fe = 32768;
    }
}
static void key_up(uint32_t k)
{
    if (!(k_dn >> k & 1u)) return;
    k_dn &= ~(1u << k);
    if (kpart[k] == 0u && a_heldn) a_heldn--;
}
static void keys_release(void)                   /* the voice changed: the keys held let go */
{
    uint32_t k;
    for (k = 0; k < 27u; k++) key_up(k);
    a_heldn = 0;
}
static void ev_drain(void)
{
    while (ev_r != ev_w) {
        uint32_t e = ev_q[ev_r & 31u];
        ev_r++;
        if (e < 27u) key_down(e);
        else if (e >= 32u && e < 59u) key_up(e - 32u);
        else if (e == EV_HOME) { if (hm_s == 0) { hm_s = 1; hm_n = 0; } }
        else if (e == EV_REL) keys_release();
        else if (e == EV_KIT) { resume(); kit_run = 1u; }
    }
}

static void app_audio(int32_t *out, uint32_t n)
{
    static uint32_t blk, gain = 14418u;
    static int32_t d_ds;
    uint32_t i, t0 = fm1_ticks();
    for (i = 0; i < n; i++) {
        int32_t arpS, wl, wr, a0, a1, kt, aw, sl, sr, rl, rr, xl, xr, sum, ay, dkA, dkB, kv, di, df, j;
        av_t *v;
        uint32_t dt, pos;
        if (blk == 0) {                          /* every 32 frames: the knobs, the envelopes, the filters, the fade */
            uint32_t q;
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
            gain = (uint32_t)(((int64_t)14418 * hm_g) >> 15);               /* 0.55 * 0.8 and the fade */
            arp_block();
            bass_block();
            {                                    /* the echo: the longer the arp goes, the more it repeats */
                int32_t ft = (kq[0] + kq[1] + kq[2]) / 3, m;
                dlen = 3u * step_len;            /* a dotted eighth (halved until it fits, at slow tempi) */
                while (dlen > 32000u) dlen >>= 1;
                d_fb = 7209 + ((13107 * ft) >> 15);              /* 0.22 .. 0.62 */
                d_ds = 3277 + m15(9830, m15(ft, ft));            /* 0.10 .. 0.40 */
                d_lfo += 2181558u;
                m = m15(sn(d_lfo), ft);
                dq_off = (int32_t)(((int64_t)((int64_t)dq * m >> 15) * 49) >> 15);
            }
            if (fx_clr) {                        /* after HOME: the echo and reverb memory is wiped, a little each block */
                uint32_t z, c0 = 32768u - fx_clr;
                for (z = 0; z < 1024u; z++) { dl[c0 + z] = 0; dr[c0 + z] = 0; }
                fx_clr -= 1024u;
                if (!fx_clr) { for (z = 0; z < RV_TOT; z++) rvb[z] = 0; for (z = 0; z < 8u; z++) rv_cf[z] = 0; }
            }
            blk = 32;
        }
        blk--;

        if (++ae_stcnt >= step_len) {            /* the clock: a 16th */
            ae_stcnt = 0;
            if (hm_s != 2u) {
                if (ae_stp == 0u) bars++;
                arp_step(ae_stp);
                if (kit_run) kit_hit(ae_stp);
            }
            ae_stp = (ae_stp + 1u) & 15u;
        }
        if (hm_s == 2u) continue;                /* silent after HOME: nothing to compute */
        if (a_rl && --a_rc == 0u) {              /* the rush: more notes inside the step */
            if (a_n) { uint32_t R = 1u + (P[0] > 127u ? 3u : P[0] >> 5); arp_trig(arp_midi(a_cnt % (a_n * R)), 19661); a_cnt++; }
            a_rl--; a_rc = a_rg;
        }

        /* the pumping: after every kick the bass (a lot) and the arp (a little) come back */
        pu_e -= (int32_t)(((int64_t)pu_e * RT(110)) >> 24);
        pu_s += (pu_e - pu_s) >> 5;
        kv = kq[8] * 3; if (kv > 32768) kv = 32768;
        dkA = 32768 - m15(m15(16384, kv), pu_s >> 15);
        dkB = 32768 - m15(m15(26870, kv), pu_s >> 15);

        /* ARP */
        sum = 0;
        for (j = 0; j < (int32_t)NV; j++) {
            int32_t o, amp;
            v = &AV[j];
            if (v->e < 107374) continue;
            v->p0 += v->d0; v->p1 += v->d1; v->p2 += v->d2;
            v->a += v->atk; if (v->a > 32768) v->a = 32768;
            o = (int32_t)(((int64_t)9830 * (saw(v->p1, v->d1) + saw(v->p2, v->d2)) + (int64_t)14746 * sn(v->p0)) >> 15);
            amp = m15(m15(v->e >> 15, v->a), v->v);
            sum += m15(o, amp);
            v->e -= (int32_t)(((int64_t)v->e * v->dec) >> 24);
        }
        ay = tanhq(sum >> 1) << 1;
        ay = tpt(&a_f1, ay, a_c1);
        ay = tpt(&a_f2, ay, a_c2);
        arpS = m15(m15(ay, a_vol), dkA);

        /* the echo */
        dt = dlen << 8;
        if (dq < dt) { dq += 64u; if (dq > dt) dq = dt; }
        else if (dq > dt) { dq -= 64u; if (dq < dt) dq = dt; }
        pos = (uint32_t)((int32_t)dq + dq_off);
        di = (int32_t)(pos >> 8); df = (int32_t)(pos & 255u);
        a0 = dl[(dpos - (uint32_t)di) & DMASK]; a1 = dl[(dpos - (uint32_t)di - 1u) & DMASK];
        wl = a0 + (((a1 - a0) * df) >> 8);
        a0 = dr[(dpos - (uint32_t)di) & DMASK]; a1 = dr[(dpos - (uint32_t)di - 1u) & DMASK];
        wr = a0 + (((a1 - a0) * df) >> 8);
        dlpl += ((wl - dlpl) * 12780) >> 15;
        dlpr += ((wr - dlpr) * 12780) >> 15;
        dl[dpos & DMASK] = (int16_t)tclip(m15(arpS, d_ds) + m15(dlpr, d_fb));
        dr[dpos & DMASK] = (int16_t)tclip(m15(dlpl, d_fb));
        dpos++;

        /* WAV */
        aw = m15(m15(bass_sample(), dkB), kq[7]);

        /* KIT */
        rv_sn = 0;
        kt = kit_sample();
        if (kit_run) kt += radio_sample();

        /* the reverb: a little of the arp and of its echo, and the snare (the gated snare of the eighties) */
        reverb((m15(arpS, 3277) + m15(wl + wr, 2294) + m15(rv_sn, 11469)) >> 2, &sl, &sr);
        rl = m15(sl, 19661); rr = m15(sr, 19661);

        xl = arpS + m15(wl, 26214) + aw + kt + rl;
        xr = arpS + m15(wr, 26214) + aw + kt + rr;
        xl = m15(tanhq(m15(m15(xl, (int32_t)gain), 36045)), 29789);        /* the last glue: a soft tanh */
        xr = m15(tanhq(m15(m15(xr, (int32_t)gain), 36045)), 29789);
        if (xl > 32767) xl = 32767; else if (xl < -32767) xl = -32767;
        if (xr > 32767) xr = 32767; else if (xr < -32767) xr = -32767;
        out[2u * i] += xl;
        out[2u * i + 1u] += xr;
    }
    t0 = fm1_ticks() - t0;
    if (t0 > load_peak) load_peak = t0;
}
/* @ENGINE_END */

/* ---- the screen: night blue, soft pink / blue / violet type, nothing else */
#define C_BG RGB(9, 11, 32)
#define C_LAB RGB(176, 152, 255)
#define C_TRK RGB(30, 29, 68)
#define C_CPU RGB(96, 90, 160)
#define C_ARP RGB(255, 125, 205)
#define C_WAV RGB(112, 170, 255)
#define C_KIT RGB(166, 107, 255)

/* ---- the start screen and the titles: an oscilloscope (night blue, a faint grid) and the name in dot-matrix letters,
   lit one letter after the other (the same picture as the emulator and the web page). The screen is black until it starts. */
#define SB 60                                   /* the screen is drawn in bands of 60 rows: the canvas holds 64 at most on the Wave */
#define C_GRID RGB(19, 23, 54)
#define C_AXIS RGB(32, 37, 81)
static const char DM_CH[] = "ARPWVKIT";
static const uint8_t DM_F[sizeof DM_CH - 1u][7] = {              /* the rows of a letter, bit 4 the left dot */
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},   /* A R */
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11},   /* P W */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}, {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},   /* V K */
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}};  /* I T */

static uint16_t dm_mix(uint16_t c, uint32_t a)  /* the colour c at a/256 over the night blue */
{
    uint32_t bg = C_BG, r = c >> 11, g = (c >> 5) & 63u, b = c & 31u;
    r = (bg >> 11) + (uint32_t)(((int32_t)r - (int32_t)(bg >> 11)) * (int32_t)a >> 8);
    g = ((bg >> 5) & 63u) + (uint32_t)(((int32_t)g - (int32_t)((bg >> 5) & 63u)) * (int32_t)a >> 8);
    b = (bg & 31u) + (uint32_t)(((int32_t)b - (int32_t)(bg & 31u)) * (int32_t)a >> 8);
    return (uint16_t)(r << 11 | g << 5 | b);
}
static const uint8_t *dm_rows(char ch)
{
    uint32_t k;
    for (k = 0; DM_CH[k]; k++) if (DM_CH[k] == ch) return DM_F[k];
    return DM_F[0];
}

/* ---- the picture: 240 x 240, the horizon at y 134 ---- */
#define SP_RGB(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
#define SP_HZ 134u
static const uint32_t sp_cx0 = 0, sp_cy0 = 0, sp_cx1 = 240u, sp_cy1 = 240u;
static void sp_fc(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)   /* a fill, cut to the clip */
{
    int32_t x1 = x + w, y1 = y + h;
    if (x < (int32_t)sp_cx0) x = (int32_t)sp_cx0;
    if (y < (int32_t)sp_cy0) y = (int32_t)sp_cy0;
    if (x1 > (int32_t)sp_cx1) x1 = (int32_t)sp_cx1;
    if (y1 > (int32_t)sp_cy1) y1 = (int32_t)sp_cy1;
    if (x1 > x && y1 > y)
        lcd_fill((uint32_t)x, (uint32_t)y, (uint32_t)(x1 - x), (uint32_t)(y1 - y), c);
}
static uint32_t sp_mix(uint16_t a, uint16_t b, uint32_t t, uint32_t d)   /* a -> b, t / d of the way (RGB565, a channel at a time) */
{
    uint32_t ar = a >> 11, ag = (a >> 5) & 63u, ab = a & 31u, br = b >> 11, bg = (b >> 5) & 63u, bb = b & 31u;
    uint32_t r = (ar * (d - t) + br * t) / d, g = (ag * (d - t) + bg * t) / d, bl = (ab * (d - t) + bb * t) / d;
    return (r << 11) | (g << 5) | bl;
}
#define SP_SKY0 SP_RGB(0x09, 0x0B, 0x20)
#define SP_SKY1 SP_RGB(0x1D, 0x0F, 0x45)
#define SP_SKY2 SP_RGB(0x3B, 0x1D, 0x7A)
#define SP_PINK SP_RGB(0xFF, 0x7D, 0xCD)
#define SP_BLUE SP_RGB(0x70, 0xAA, 0xFF)
#define SP_VIOLET SP_RGB(0xA6, 0x6B, 0xFF)
#define SP_MOUNT SP_RGB(0x15, 0x0A, 0x30)
static uint16_t sp_sky(uint32_t y)                 /* the sky's colour at a line: 3 stops over 134 lines */
{
    return y < 74u ? (uint16_t)sp_mix(SP_SKY0, SP_SKY1, y, 74u) : (uint16_t)sp_mix(SP_SKY1, SP_SKY2, y - 74u > 60u ? 60u : y - 74u, 60u);
}
static uint16_t sp_ground(uint32_t y) { return (uint16_t)sp_mix(SP_RGB(0x12, 0x30, 0x6A), SP_RGB(0x08, 0x0F, 0x2A), y - SP_HZ, 106u); }
static const uint8_t RX1[7] = {0, 18, 34, 52, 70, 86, 100}, RH1[7] = {14, 30, 18, 40, 20, 12, 8};          /* the left mountains */
static const uint8_t RX2[7] = {140, 156, 176, 194, 210, 228, 239}, RH2[7] = {8, 18, 44, 24, 34, 16, 22};   /* the right ones */
static uint32_t sp_ridge(const uint8_t *px, const uint8_t *ph, uint32_t x)   /* the height of a polyline at a column, x inside it */
{
    uint32_t k = 0, x0, x1, h0, h1;
    while (k < 5u && x > px[k + 1u]) k++;
    x0 = px[k]; x1 = px[k + 1u]; h0 = ph[k]; h1 = ph[k + 1u];
    if (x1 == x0) return h0;
    return h1 >= h0 ? h0 + (h1 - h0) * (x - x0) / (x1 - x0) : h0 - (h0 - h1) * (x - x0) / (x1 - x0);
}
static uint32_t sp_h(uint32_t x, uint32_t *edge)   /* the mountains' height at a column; *edge: 1 if the violet line is drawn there */
{
    uint32_t h1 = x <= 100u ? sp_ridge(RX1, RH1, x) : 8u * (240u - x) / 140u;
    uint32_t h2 = x < 140u ? 8u * x / 140u : sp_ridge(RX2, RH2, x);
    *edge = (x <= 100u && h1 >= h2) || (x >= 140u && h2 >= h1);
    return h1 > h2 ? h1 : h2;
}
static uint32_t sp_isqrt(uint32_t n)
{
    uint32_t r = 0;
    while ((r + 1u) * (r + 1u) <= n)
        r++;
    return r;
}
static void sp_paint(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)   /* the whole picture, or a rectangle of it */
{
    uint32_t y, x, i, hp = 0, h, e;
    (void)x0; (void)y0; (void)x1; (void)y1;
    for (y = 0; y < SP_HZ; y += 2u)                                     /* the sky: bands of 2 lines */
        sp_fc(0, (int32_t)y, 240, 2, sp_sky(y));
    for (i = 0; i < 46u; i++) {                                          /* the stars: fixed, dim, a little less as they go down */
        uint32_t sx = i * 97u % 240u, sy = i * 53u % 118u + 2u, kd = i % 3u, a = 60u * (150u - sy) / 150u;
        sp_fc((int32_t)sx, (int32_t)sy, kd == 2u ? 2 : 1, 1, (uint16_t)sp_mix(sp_sky(sy), kd ? SP_RGB(0xCF, 0xD8, 0xFF) : SP_RGB(0xFF, 0x9F, 0xDC), a, 100u));
    }
    for (y = 83u; y < SP_HZ; y++) {                                     /* the pink setting sun: a disc of 25, three stripes let the sky through */
        uint32_t dy = y > 108u ? y - 108u : 108u - y, w = sp_isqrt(625u - dy * dy);
        uint16_t c = y < 108u ? (uint16_t)sp_mix(SP_RGB(0xFF, 0xC4, 0xE8), SP_PINK, y - 83u, 25u) : (uint16_t)sp_mix(SP_PINK, SP_RGB(0xA8, 0x3F, 0x93), y - 108u, 25u);
        if (y == 107u || (y >= 115u && y < 117u) || (y >= 124u && y < 127u))
            continue;
        sp_fc((int32_t)(120u - w), (int32_t)y, (int32_t)(2u * w), 1, c);
    }
    for (x = 0; x < 240u; x++) {                                         /* the mountains: a column each, the violet line on top */
        h = sp_h(x, &e);
        if (h > 1u) sp_fc((int32_t)x, (int32_t)(SP_HZ - h + 1u), 1, (int32_t)(h - 1u), SP_MOUNT);
        if (e) {
            uint32_t top = h > hp ? h : hp, run = (h > hp ? h - hp : hp - h) + 1u;
            if (x == 0) { top = h; run = 1u; }
            sp_fc((int32_t)x, (int32_t)(SP_HZ - top), 1, (int32_t)run, SP_VIOLET);
        }
        hp = h;
    }
    for (y = SP_HZ; y < 240u; y += 4u)                                  /* the ground: bands of 4 lines */
        sp_fc(0, (int32_t)y, 240, 4, sp_ground(y));
    for (i = 0; i < 12u; i++) {                                          /* the grid: 12 lines across, closer and brighter as they come */
        y = SP_HZ + 106u * i * i / 144u;
        sp_fc(0, (int32_t)y, 240, 1, (uint16_t)sp_mix(sp_ground(y), SP_BLUE, 30u + 70u * i / 12u, 100u));
    }
    for (i = 0; i <= 14u; i++)                                           /* 29 lines running to the horizon's middle */
        for (y = SP_HZ; y < 240u; y++) {
            uint32_t xa = 120u + 3u * i + 43u * i * (y - SP_HZ) / 106u, xb = 120u + 3u * i + 43u * i * (y + 1u - SP_HZ) / 106u;
            uint16_t c = (uint16_t)sp_mix(sp_ground(y), SP_BLUE, 60u, 100u);
            if (y < sp_cy0 || y >= sp_cy1) continue;
            sp_fc((int32_t)xa, (int32_t)y, (int32_t)(xb > xa ? xb - xa : 1u), 1, c);
            if (i) sp_fc((int32_t)(240u - xb), (int32_t)y, (int32_t)(xb > xa ? xb - xa : 1u), 1, c);
        }
    sp_fc(0, (int32_t)SP_HZ, 240, 1, SP_BLUE);                        /* the horizon */
}


#define SP_END 4200u
static void splash(void)                        /* the start picture of the emulator: night sky, setting sun, mountains, blue grid (4.2 s) */
{
    uint32_t t0 = fm1_ms;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    sp_paint(0, 0, 240u, 240u);
    lcd_sync();
    while (fm1_ms - t0 < SP_END)
        platform_poll();
    lcd_fill(0, 0, 240, 240, C_BG);
}

static char *put_num(char *p, uint32_t v)
{
    if (v >= 100u) *p++ = (char)('0' + v / 100u);
    if (v >= 10u) *p++ = (char)('0' + v / 10u % 10u);
    *p++ = (char)('0' + v % 10u);
    return p;
}

#define BAT_LO 505u                             /* ADC reading of an empty / a full battery: an estimate (to be set from two real readings) */
#define BAT_HI 630u
static uint32_t bat_pct(uint32_t raw) { return raw <= BAT_LO ? 0u : raw >= BAT_HI ? 100u : (raw - BAT_LO) * 100u / (BAT_HI - BAT_LO); }   /* like a phone: 0..100 % */
static void draw_battery(uint32_t raw)          /* top right: a battery with four bars, and its percentage under it (the font of the knob names) */
{
    uint32_t pct = bat_pct(raw), lv = (pct + 12u) / 25u, i;
    uint16_t c = lv == 0u ? RGB(255, 80, 90) : C_LAB;
    char s[6], *p = put_num(s, pct);
    *p++ = '%'; *p = 0;
    cv_begin(48, 38, C_BG);
    cv_rect(8, 2, 30, 10, c);
    cv_rect(9, 3, 28, 8, C_BG);
    cv_rect(38, 5, 3, 4, c);
    for (i = 0; i < lv; i++) cv_rect((int32_t)(11u + 6u * i), 5, 5, 4, c);
    cv_text(24 - (int32_t)text_w(&FONT_S, s) / 2, 18, &FONT_S, s, C_LAB);
    cv_blit(176, 8);
    lcd_sync();
}

static const uint16_t VCOL[3] = {C_ARP, C_WAV, C_KIT};
static void draw_knob(uint32_t y, uint32_t v, uint16_t col)   /* a bar across the screen, a 24 px margin each side, no name */
{
    cv_begin(240, 22, C_BG);
    cv_rect(24, 7, 192, 8, C_TRK);
    cv_rect(24, 7, (int32_t)(v * 192u / 127u), 8, col);
    cv_blit(0, y);
}
static uint32_t row_y(uint32_t row) { return 78u + 41u * row; }   /* four rows: the four knobs (the 4th of ARP and WAV is the volume) */

/* ---- the main loop: no settings are kept; every start is the same. HOME only cuts the sound: the knobs stay where they are. */
static struct { uint8_t v[NP], bpm, pos; } set;
static const uint8_t DEF[NP] = {0, 0, 0, 100, 0, 0, 0, 100, 0, 0, 0, 0};

static void apply_tempo(uint32_t bpm) { step_len = 661500u / bpm; }   /* 44100 * 60 / (4 * bpm) */

static int32_t turn(uint32_t *t, int32_t e)     /* detents -> a step; turn fast and it gets bigger */
{
    int32_t step = (fm1_ms - *t < 90u || e > 1 || e < -1) ? 10 : 4;
    *t = fm1_ms;
    return step * e;
}

static void draw_status(uint32_t bpm)           /* top left: the tempo, only the number (the font of the knob names) */
{
    char s[6], *p = put_num(s, bpm);
    *p = 0;
    cv_begin(56, 16, C_BG);                     /* 56 wide from x 24: it ends well before the title (x 86) */
    cv_text(0, 0, &FONT_S, s, C_LAB);
    cv_text(1, 0, &FONT_S, s, C_LAB);           /* drawn twice, one pixel apart: a little heavier than the battery percentage */
    cv_blit(24, 16);
    lcd_sync();
}

static void app_main(void)
{
    uint8_t sv[12];
    uint32_t dirty = 0, chg_t = 0;
    uint32_t prev = 0, drawn[4] = {~0u, ~0u, ~0u, ~0u}, view_drawn = ~0u, kt[6] = {0, 0, 0, 0, 0, 0}, k, b, rel, bat = 0, bat_t = 0, bat_drawn = ~0u, bpm_drawn = ~0u;
    int32_t e;

    for (k = 0; k < NP; k++) set.v[k] = DEF[k];
    set.bpm = 120; set.pos = 0;
    if (settings_load(sv, sizeof sv) == 0 && sv[10] == 1u && sv[8] >= 20u && sv[8] <= 200u && sv[9] <= 2u) {
        for (k = 0; k < 8u; k++) set.v[k] = sv[k] > 127u ? 127u : sv[k];   /* the KIT (8..11) stays at 0 */
        set.bpm = sv[8]; set.pos = sv[9];
    }
    for (k = 0; k < NP; k++) P[k] = set.v[k];
    apply_tempo(set.bpm);
    fm1_led_key(BTN_FX, 0); fm1_led_key(BTN_SEL, 0); fm1_led_key(BTN_PLAY, 0); fm1_led_key(BTN_REC, 0);

    ae_rng ^= fm1_ticks() * 2654435761u; if (!ae_rng) ae_rng = 1u;       /* the radio's stations change places at every start */
    rd_shuffle();

    splash();

    for (;;) {
        uint32_t keys, down, up, tg;
        platform_poll();
        tg = set.pos;
        cur_tg = tg;

        keys = fm1_in.notes;
        down = keys & ~prev;
        up = prev & ~keys;
        prev = keys;
        for (k = 0; k < 27u; k++) {             /* the keys go to the audio interrupt, which owns the clock */
            if (down >> k & 1u) ev_post(k);
            if (up >> k & 1u) ev_post(32u + k);
        }

        b = fm1_input_edges(&rel);
        if (b & (1u << BTN_HOME)) ev_post(EV_HOME);      /* every voice fades out; the knobs do not move */

        if ((e = fm1_enc_take(ENC_PRESETS)) != 0) {   /* left to right: ARP WAV KIT */
            int32_t t = (int32_t)set.pos + (e > 0 ? 1 : -1);
            t = t < 0 ? 0 : t > 2 ? 2 : t;
            if ((uint8_t)t != set.pos) ev_post(EV_REL);
            if ((uint8_t)t != set.pos) { dirty = 1; chg_t = fm1_ms; }
            set.pos = (uint8_t)t; tg = set.pos; cur_tg = tg;
        }
        for (k = 0; k < 4u; k++) {              /* the four knobs act on the voice */
            uint8_t *v = &set.v[tg * 4u + k];
            if ((e = fm1_enc_take(ENC_KNOB1 + k)) != 0) {
                int32_t x = (int32_t)*v + turn(&kt[k], e);
                *v = (uint8_t)(x < 0 ? 0 : x > 127 ? 127 : x);
                P[tg * 4u + k] = *v;
                if (tg < 2u) { dirty = 1; chg_t = fm1_ms; }
                if (tg == 2u) ev_post(EV_KIT);  /* a KIT knob starts the drums again after HOME */
            }
        }
        if ((e = fm1_enc_take(ENC_SELECT)) != 0) {      /* the tempo */
            int32_t x = (int32_t)set.bpm + ((fm1_ms - kt[5] < 90u || e > 1 || e < -1) ? 3 : 1) * e;
            kt[5] = fm1_ms;
            x = x < 20 ? 20 : x > 200 ? 200 : x;      /* 20 .. 200 BPM: slow, to let the drift play */
            if (x != (int32_t)set.bpm) { set.bpm = (uint8_t)x; apply_tempo((uint32_t)x); dirty = 1; chg_t = fm1_ms; }
        }

        if (dirty && hm_s == 2u && fm1_ms - chg_t > 2000u) {   /* silent after HOME: the flash may be written */
            for (k = 0; k < 8u; k++) sv[k] = set.v[k];
            sv[8] = set.bpm; sv[9] = set.pos; sv[10] = 1u; sv[11] = 0u;
            (void)settings_save(sv, sizeof sv);
            dirty = 0;
        }

        for (k = 0; k < 27u; k++)               /* the lights: the keys held, the arp chord and the bass note */
            fm1_led_key(KEY_LED(k), (keys >> k & 1u) || (a_mask >> k & 1u) || b_key == k);

        if (tg != view_drawn) {
            lcd_fill(0, 48, 240, 192, C_BG);
            view_drawn = tg;
            cv_begin(172, 36, C_BG); cv_blit(0, 8); lcd_sync();               /* wipe the old title; the battery stays */
            for (k = 0; k < 4u; k++) drawn[k] = ~0u;
            bpm_drawn = ~0u;
        }
        for (k = 0; k < 4u; k++) {
            uint32_t v = set.v[tg * 4u + k];
            if (v != drawn[k]) { drawn[k] = v; draw_knob(row_y(k), v, VCOL[tg]); }
        }
        if (set.bpm != bpm_drawn) { bpm_drawn = set.bpm; draw_status(set.bpm); }
        if (fm1_ms - bat_t > 2000u || !bat) {            /* the battery, every 2 s, smoothed */
            int32_t r = fm1_adc_read(FM1_ADC_BATT);
            bat_t = fm1_ms;
            if (r >= 0) bat = bat ? (bat * 3u + (uint32_t)r + 2u) / 4u : (uint32_t)r + 1u;
        }
        if (bat != bat_drawn) { bat_drawn = bat; draw_battery(bat); }
    }
}
