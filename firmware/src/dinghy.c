/* SPDX-License-Identifier: GPL-3.0-only */
/* ARP WAV: three voices, built on Dinghy. The same machine as the emulator (emulateur.html): switch on, turn the knobs.
 *
 *   PRESETS             three voices, left to right: ARP, WAV, KIT
 *   KEYS                ARP: the chord you play is held and loops, until you play another one (the arpeggio)
 *                       WAV: a bass drone: the note sounds until you play another key
 *                       KIT: the keys are off, the drums play by themselves
 *   KNOB 1..4           ARP  range, delay, cutoff, chaos
 *                       WAV  envelope (soft to Moog), resonance, cutoff, space (FM and wobble)
 *                       KIT  kick, snare, hi-hat (volumes, they start at zero), radio (sweeps the dial)
 *   ALGORITHM           volume of the voice     SELECT  the tempo (BPM)
 *   HOME                every voice fades out over 4 s, then silence. The knobs stay where they are.
 *                       A key (ARP / WAV) or a KIT knob starts the sound again.
 *
 * The three voices run on one clock of 16 steps, so the arpeggio and the drums are always locked together.
 * Integers only (no FPU, no libgcc, no 64-bit division). The tables are in acid_tables.h. */
#define APP_NAME "ARP WAV"
static void app_idle(void) {}
#define LCD_IDLE app_idle
#include "platform.c"
#include "acid_tables.h"

#define NP 12u                                  /* the knobs: ARP 0..3, WAV 4..7, KIT 8..11 */

/* ---- tanh (made once, by script) */
static const int16_t TANHQ[257] = {0,512,1024,1535,2045,2555,3063,3570,4075,4578,5079,5577,6073,6566,7056,7542,8025,8505,8980,9452,9919,10382,10840,11294,11742,12186,12625,13058,13486,13908,14325,14737,15142,15542,15936,16324,16706,17081,17451,17815,18173,18524,18869,19208,19541,19868,20189,20503,20812,21114,21411,21701,21986,22264,22537,22804,23065,23320,23570,23815,24053,24287,24515,24738,24955,25168,25375,25578,25775,25968,26156,26339,26518,26693,26863,27029,27190,27348,27501,27650,27796,27937,28075,28210,28340,28468,28592,28712,28829,28943,29054,29162,29267,29369,29469,29565,29659,29750,29839,29925,30009,30090,30169,30246,30321,30393,30464,30532,30599,30663,30726,30787,30846,30903,30959,31013,31066,31117,31166,31215,31261,31306,31350,31393,31435,31475,31514,31552,31588,31624,31658,31692,31725,31756,31787,31817,31845,31873,31900,31927,31952,31977,32001,32024,32047,32069,32090,32111,32131,32150,32169,32187,32205,32222,32239,32255,32270,32286,32300,32315,32328,32342,32355,32367,32380,32391,32403,32414,32425,32435,32446,32455,32465,32474,32483,32492,32500,32508,32516,32524,32531,32539,32546,32553,32559,32565,32572,32578,32583,32589,32595,32600,32605,32610,32615,32619,32624,32628,32633,32637,32641,32645,32648,32652,32656,32659,32662,32666,32669,32672,32675,32677,32680,32683,32685,32688,32690,32693,32695,32697,32699,32701,32703,32705,32707,32709,32711,32713,32714,32716,32717,32719,32720,32722,32723,32725,32726,32727,32728,32730,32731,32732,32733,32734,32735,32736,32737,32738,32739,32740,32740,32741,32742,32743,32744,32744,32745};
/* the ladder's resonance: 4.1 (x/127)^0.8 in Q8 */
static const uint16_t BK8[128] = {0,22,38,52,66,79,91,103,115,126,137,148,159,169,180,190,200,210,220,230,239,249,258,268,277,286,295,304,313,322,331,340,348,357,366,374,383,391,400,408,417,425,433,441,450,458,466,474,482,490,498,506,514,522,530,537,545,553,561,568,576,584,591,599,607,614,622,629,637,644,652,659,667,674,681,689,696,703,711,718,725,732,740,747,754,761,768,776,783,790,797,804,811,818,825,832,839,846,853,860,867,874,881,888,895,901,908,915,922,929,936,942,949,956,963,969,976,983,990,996,1003,1010,1016,1023,1030,1036,1043,1050};

/* ---- the levels (set by measuring the three voices alone: they are equal) */
#define ARP_G 6960                              /* the ARP's sum, before its filter (Q15) */
#define BAS_G 4535                              /* the bass, after its ladder (Q15) */
#define KIT_G 12800                             /* the drums and the radio (Q15, 32768 = 1) */
#define DLY_LIM 16000                           /* the echoes' ceiling, inside the delay loop */

/* ---- shared with the audio ISR: one writer each */
static volatile uint32_t P[NP] = {0, 0, 90, 0, 0, 40, 70, 0, 0, 0, 0, 0};
static volatile uint32_t VOL[3] = {100, 100, 100};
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
static uint32_t note_inc(uint32_t note) { return INC_C9[note % 12u] >> (10u - note / 12u); }
#define HZ_INC 97391u                           /* 2^32 / 44100: the phase step of 1 Hz */
#define E30 1073741824
#define RT(ms) (380449u / (ms))                 /* 2^24 / (44.1 * ms): the per-sample decay rate for a time constant in ms */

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

typedef struct { int32_t low, band; } svf_t;
static int32_t svf(svf_t *s, int32_t in, int32_t f, int32_t q)   /* Chamberlin state-variable low-pass (the band is in s->band) */
{
    int32_t high;
    s->low += (int32_t)(((int64_t)f * s->band) >> 15);
    high = in - s->low - (int32_t)(((int64_t)q * s->band) >> 15);
    s->band += (int32_t)(((int64_t)f * high) >> 15);
    if (s->band > 262143) s->band = 262143; else if (s->band < -262143) s->band = -262143;
    if (s->low > 262143) s->low = 262143; else if (s->low < -262143) s->low = -262143;
    return s->low;
}

static int32_t lim_l = 32768, lim_r = 32768;
static int32_t limit(int32_t *g, int32_t x, int32_t top)   /* a gain, not a distortion: it drops at once when a peak comes, and creeps back */
{
    int32_t y = (int32_t)(((int64_t)x * *g) >> 15), a = y < 0 ? -y : y;
    if (a > top) { uint32_t ax = (uint32_t)(x < 0 ? -x : x); *g = (int32_t)(((uint32_t)top << 15) / ax); y = x < 0 ? -top : top; }
    else if (*g < 32768) *g += ((32768 - *g) >> 12) + 1;
    return y;
}
static int32_t tclip(int32_t x)
{
    int32_t a = x < 0 ? -x : x;
    if (a > 24000) { uint32_t o = (uint32_t)(a - 24000); a = 24000 + (int32_t)(o * 8767u / (o + 8767u)); }
    return x < 0 ? -a : a;
}

static uint32_t ae_rng = 2463534242u;
static uint32_t ae_rnd(void) { ae_rng ^= ae_rng << 13; ae_rng ^= ae_rng >> 17; ae_rng ^= ae_rng << 5; return ae_rng; }
static int32_t ae_noise(void) { return (int32_t)(ae_rnd() >> 16) - 32768; }
static uint32_t ae_r7(void) { return ae_rnd() >> 25; }          /* 0..127 */

/* ================================================================================================================
 * The engine (the audio interrupt only). One clock of 16 steps for the three voices.
 * ============================================================================================================ */
static uint32_t ae_stcnt, ae_stp;                    /* frames into the step, the step 0..15 */
static uint32_t hm_s, hm_n;                     /* HOME: 0 playing, 1 fading, 2 silent; frames faded */
static int32_t hm_g = 32768;
#define HM_LEN (4u * 44100u)
static uint32_t k_dn, kpart[27], a_heldn, kit_run = 1u;

/* ---- ARP: eight plucked voices (two detuned saws), one filter, a ping-pong echo */
typedef struct { uint32_t p1, p2, i1, i2; int32_t e, a; } av_t;
static av_t AV[8];
static uint32_t av_next, a_cnt, a_ret, a_retn;
static svf_t a_sv;
static int32_t a_fq = 20000 << 8;               /* the filter's coefficient, in Q8: it glides */
static void arp_trig(uint32_t note, int32_t cents)
{
    av_t *v = &AV[av_next];
    uint32_t inc = note_inc(note);
    av_next = (av_next + 1u) & 7u;
    v->i1 = ae_mulq(inc, pw2(cents - 6)); v->i2 = ae_mulq(inc, pw2(cents + 6));
    v->p1 = ae_rnd(); v->p2 = ae_rnd(); v->e = E30; v->a = 0;
}
static void arp_step(void)
{
    uint32_t m = a_mask, n = 0, k, o, R = 1u + (P[0] >> 5), c = P[3], idx, note;
    uint8_t L[27u * 4u];
    int32_t det = 0;
    if (!m) return;
    for (o = 0; o < R; o++) for (k = 0; k < 27u; k++) if (m >> k & 1u) L[n++] = (uint8_t)(k + 12u * o);
    idx = a_cnt % n; a_cnt++;
    if (c && ae_r7() < ((c * 115u) >> 7)) idx = ae_rnd() % n;       /* knob 4: the arpeggio goes off the rails */
    note = 41u + L[idx];
    if (c && ae_r7() < (c >> 1)) note = ae_r7() < 64u ? note + 12u : note - 12u;
    if (c && ae_r7() < (c >> 2)) return;                            /* a rest */
    if (c) det = (((int32_t)ae_r7() - 64) * (int32_t)c) / 203;
    arp_trig(note, det);
    if (c && ae_r7() < ((c * 51u) >> 7)) { a_ret = step_len / 2u; a_retn = note + (ae_r7() < 64u ? 0u : 7u); }
}

/* ---- WAV: a drone bass. A sine that turns into saw + sub, a 4-pole ladder with its envelope, a wobble and an FM */
static uint32_t b_on, b_ph, b_sph, b_mph, b_lph, b_inc, b_inct, b_incv;
static int32_t b_fe, b_amp, b_s1, b_s2, b_s3, b_s4, b_gc, b_k8, b_dg, b_g8, b_rF;
static uint32_t b_pmk;
static void bass_block(void)                    /* every 32 frames */
{
    uint32_t m = P[4], res = P[5], cu = P[6], sp = P[7], cents, fc, X, den;
    int32_t vib;
    if (m > 127u) m = 127u;
    if (res > 127u) res = 127u;
    if (cu > 127u) cu = 127u;
    if (sp > 127u) sp = 127u;
    b_lph += 32u * (4u * HZ_INC / 10u + (sp * 5u * HZ_INC) / 127u);                    /* the wobble: 0.4 .. 5.4 Hz */
    vib = (sn(b_lph) * (int32_t)(70u * sp / 127u)) >> 15;                              /* up to 0.7 of a semitone */
    b_incv = ae_mulq(b_inc, pw2(vib));
    b_rF = (int32_t)RT(500u - 400u * m / 127u);
    b_k8 = (int32_t)BK8[res];
    b_g8 = (int32_t)((256u + ((uint32_t)b_k8 * 90u >> 8)) * 410u >> 8);
    b_dg = (int32_t)(256u + 640u * m / 127u);                                           /* the drive after the filter: 1 .. 3.5 */
    b_pmk = 169531u * sp * sp;                                                           /* the FM index (4 rad at most) in turns of the phase */
    cents = 7560u * cu / 127u + (uint32_t)(((int64_t)(b_fe >> 15) * (int32_t)(77u + 819u * m / 127u) * 1200) >> 23);
    fc = (uint32_t)(((uint64_t)pw2((int32_t)cents) * 50u) >> 16);
    if (fc > 9000u) fc = 9000u;
    X = fc * 9338u / 1000u;                                                             /* 2 pi fc / 44100, Q16 */
    den = 12u * 65536u + 6u * X + (uint32_t)(((uint64_t)X * X) >> 16);
    b_gc = (int32_t)((12u * X * 256u) / (den >> 7));                                    /* 1 - e^-x, as 12x / (12 + 6x + x^2): Q15 */
    if (b_gc > 24576) b_gc = 24576;
}
static int32_t bass_sample(void)
{
    int32_t x, u, o, mm, saw, sq, si;
    uint32_t m = P[4];
    if (!b_on && b_amp < 16) return 0;
    b_amp += ((b_on ? 32767 : 0) - b_amp) >> 9;
    b_inc += (uint32_t)((int32_t)(b_inct - b_inc) >> 8);                                /* the glide to a new note */
    b_fe -= (int32_t)(((int64_t)b_fe * b_rF) >> 24);
    b_ph += b_incv; b_sph += b_incv >> 1; b_mph += (b_incv << 1) + (b_incv >> 7);
    si = sn(b_ph + (uint32_t)(((int64_t)sn(b_mph) * b_pmk) >> 15));
    saw = (int32_t)b_ph >> 16;
    sq = (int32_t)b_sph < 0 ? -32767 : 32767;
    mm = (int32_t)((m > 127u ? 127u : m) * 258u);                                       /* the morph, Q15 */
    o = (int32_t)(((int64_t)si * (32768 - mm)) >> 15) + (int32_t)(((int64_t)mm * ((saw * 19661 + sq * 9830 + si * 6554) >> 15)) >> 15);
    u = tanhq(o - ((b_k8 * b_s4) >> 8));
    b_s1 += (b_gc * (u - b_s1)) >> 15;
    b_s2 += (b_gc * (b_s1 - b_s2)) >> 15;
    b_s3 += (b_gc * (b_s2 - b_s3)) >> 15;
    b_s4 += (b_gc * (b_s3 - b_s4)) >> 15;
    x = tanhq((((b_s4 * b_g8) >> 8) * b_dg) >> 8);
    return (int32_t)(((int64_t)x * b_amp >> 15) * BAS_G >> 15);
}

/* ---- KIT: a kick, a snare, a hi-hat (on the clock), and a radio (the fourth knob) */
static int32_t kk_e, kk_pe, snr_e, snr_t, snr_l, hat_e, hat_l;
static uint32_t kk_ph, snr_ph;
static void kit_hit(uint32_t s)                 /* the 4 on the floor: a kick on every beat, the snare on 2 and 4, the hat on the off-beats */
{
    if ((s & 3u) == 0u) { kk_e = E30; kk_pe = E30; kk_ph = 0; }
    if (s == 4u || s == 12u) { snr_e = E30; snr_t = E30; snr_ph = 0; }
    if ((s & 3u) == 2u) hat_e = E30;
}
static int32_t kit_sample(void)
{
    int32_t out = 0, n;
    if (kk_e > 1000) {
        uint32_t inc = 48u * HZ_INC + (uint32_t)(((uint64_t)(110u * HZ_INC) * (uint32_t)(kk_pe >> 15)) >> 15);
        int32_t s;
        kk_ph += inc;
        s = tanhq((sn(kk_ph) * 45875) >> 15);
        s = (int32_t)(((int64_t)s * (kk_e >> 15)) >> 15);
        out += ((s * 31130) >> 15) * (int32_t)P[8] >> 7;
        kk_e -= (int32_t)(((int64_t)kk_e * RT(130u)) >> 24);
        kk_pe -= (int32_t)(((int64_t)kk_pe * RT(30u)) >> 24);
    }
    if (snr_e > 1000) {
        int32_t body, tone;
        n = ae_noise();
        snr_l += ((n - snr_l) * 3932) >> 15;
        snr_ph += 185u * HZ_INC;
        body = (int32_t)(((int64_t)snr_l * 72090 >> 15) * (snr_e >> 15) >> 15);
        tone = (int32_t)(((int64_t)sn(snr_ph) * 22938 >> 15) * (snr_t >> 15) >> 15);
        out += (((body + tone) * 19661) >> 15) * (int32_t)P[9] >> 7;
        snr_e -= (int32_t)(((int64_t)snr_e * RT(75u)) >> 24);
        snr_t -= (int32_t)(((int64_t)snr_t * RT(50u)) >> 24);
    }
    if (hat_e > 1000) {
        n = ae_noise();
        hat_l += (n - hat_l) >> 1;
        out += (((int32_t)(((int64_t)(n - hat_l) * (hat_e >> 15)) >> 15) * 13107) >> 15) * (int32_t)P[10] >> 7;
        hat_e -= (int32_t)(((int64_t)hat_e * RT(22u)) >> 24);
    }
    return out;
}

/* the radio: a hiss that follows the dial, a whistle between the stations, and seven stations of odd little sounds */
static const uint16_t STN[7] = {2621, 7209, 11796, 16384, 20972, 25559, 30147};      /* 0.08 + 0.14 i, Q15 */
static int32_t rd_q, rd_cr;
static uint32_t rd_t, rd_a, rd_b, rd_wh, rd_l, rd_m, rd_u, rd_hold;
static int32_t rd_b2;
static svf_t rd_sv;
static uint32_t rd_f;
static int32_t radio_sample(void)
{
    int32_t d, gate, sg, x, n, s = 0, dist, wa, f, si;
    uint32_t t9, t6, t4, fc;
    rd_q += (((int32_t)(P[11] * 258u)) - rd_q) >> 9;
    d = rd_q;
    gate = d * 12; if (gate > 32768) gate = 32768;
    rd_t++;
    if (gate < 66) return 0;
    si = d < 2621 ? 0 : ((d - 2621) * 7143 / 1000 + 16384) >> 15; if (si > 6) si = 6;
    dist = d - (int32_t)STN[si]; if (dist < 0) dist = -dist;
    sg = 32768 - dist * 32768 / 1311; if (sg < 0) sg = 0; sg = (sg * sg) >> 15;
    t9 = (rd_t * 9u / 44100u) & 15u; t6 = (rd_t * 6u / 44100u) & 1u; t4 = (rd_t * 4u / 44100u) & 1u;
    n = ae_noise();
    /* the hiss: a band-pass that follows the dial (300 Hz .. 9 kHz) */
    fc = (uint32_t)(((uint64_t)pw2((int32_t)((uint32_t)d * 6000u >> 15)) * 300u) >> 16);
    f = 2 * sn(fc * 48696u); if (f > 30000) f = 30000;
    svf(&rd_sv, n, f, 36000);
    x = (int32_t)(((int64_t)rd_sv.band * 29491 >> 15) * (32768 - ((sg * 27853) >> 15)) >> 15);
    if ((ae_rnd() >> 12) < 2097u) rd_cr = 32768;                 /* a crackle now and then (0.0005 per frame) */
    rd_cr -= rd_cr >> 7;
    x += ((n * rd_cr) >> 15) >> 1;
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
    return (((x * gate) >> 15) * 9830) >> 15;
}

/* ---- HOME, and the way back */
static void stop_all(void)
{
    uint32_t i;
    a_mask = 0; a_heldn = 0; k_dn = 0; a_ret = 0; b_on = 0; b_key = 255u; b_amp = 0; kit_run = 0;
    for (i = 0; i < 8u; i++) AV[i].e = 0;
    kk_e = 0; snr_e = 0; hat_e = 0; rd_q = 0; rd_cr = 0;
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
    } else {                                     /* the bass: this note sounds until another key */
        b_key = k; b_inct = note_inc(29u + k);
        if (!b_on) { b_inc = b_inct; }
        b_on = 1u; b_fe = E30;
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

/* ---- the ping-pong delay: a left and a right line of 0.74 s, a dotted eighth */
#define DMASK 32767u
static int16_t dl[32768] __attribute__((section(".pool")));
static int16_t dr[32768] __attribute__((section(".pool")));
static uint32_t dpos, dlen = 16536u, dq = 16536u << 8;
static int32_t dlpl, dlpr;

static void app_audio(int32_t *out, uint32_t n)
{
    static uint32_t blk, dfb = 14746u, dwet = 0;
    uint32_t i, t0 = fm1_ticks();
    for (i = 0; i < n; i++) {
        int32_t ax, wl, wr, vl, vr, a0, a1, ml, mr, ar, al, aw, kt;
        uint32_t dt, di, df, j;
        if (blk == 0) {                          /* every 32 frames: envelopes, filter, the fade */
            uint32_t cu = P[2] > 127u ? 127u : P[2], dm = P[1] > 127u ? 127u : P[1];
            int32_t tf;
            ev_drain();
            if (hm_s == 1u) {
                hm_n += 32u;
                if (hm_n >= HM_LEN) { hm_s = 2u; hm_g = 0; stop_all(); }
                else { uint32_t u = ((HM_LEN - hm_n) * 190u) >> 10; if (u > 32768u) u = 32768u; hm_g = (int32_t)((u * u) >> 15); }
            }
            tf = (int32_t)CUT_F[37u + cu * 89u / 127u] << 8;
            a_fq += (tf - a_fq) >> 4;
            dlen = 3u * step_len;                /* the delay: a dotted eighth (halved until it fits, at very slow tempi) */
            while (dlen > 32000u) dlen >>= 1;
            dfb = 9830u + dm * 103u;             /* 0.3 .. 0.7 */
            dwet = dm * 232u;                    /* 0 .. 0.9 */
            bass_block();
            blk = 32;
        }
        blk--;

        if (++ae_stcnt >= step_len) {              /* the clock: a 16th */
            ae_stcnt = 0;
            if (hm_s != 2u) { arp_step(); if (kit_run) kit_hit(ae_stp); }
            ae_stp = (ae_stp + 1u) & 15u;
        }
        if (hm_s == 2u) continue;                /* silent after HOME: nothing to compute */
        if (a_ret && --a_ret == 0) arp_trig(a_retn, 0);

        /* ARP */
        {
            int32_t sum = 0;
            for (j = 0; j < 8u; j++) {
                av_t *v = &AV[j];
                int32_t s;
                if (v->e < 4000) continue;
                v->p1 += v->i1; v->p2 += v->i2;
                if (v->a < 32768) { v->a += 372; if (v->a > 32768) v->a = 32768; }
                s = (((int32_t)v->p1 >> 16) + ((int32_t)v->p2 >> 16)) >> 1;
                sum += (int32_t)(((int64_t)(((int64_t)s * v->a) >> 15) * (v->e >> 15)) >> 15);
                v->e -= (int32_t)(((int64_t)v->e * RT(200u)) >> 24);
            }
            ax = svf(&a_sv, (int32_t)(((int64_t)sum * ARP_G) >> 15), a_fq >> 8, 36000);
        }
        /* the echo */
        dt = dlen << 8;
        if (dq < dt) { dq += 64u; if (dq > dt) dq = dt; }
        else if (dq > dt) { dq -= 64u; if (dq < dt) dq = dt; }
        di = dq >> 8; df = dq & 255u;
        a0 = dl[(dpos - di) & DMASK]; a1 = dl[(dpos - di - 1u) & DMASK];
        wl = a0 + (((a1 - a0) * (int32_t)df) >> 8);
        a0 = dr[(dpos - di) & DMASK]; a1 = dr[(dpos - di - 1u) & DMASK];
        wr = a0 + (((a1 - a0) * (int32_t)df) >> 8);
        dlpl += ((wl - dlpl) * 3) >> 2;
        dlpr += ((wr - dlpr) * 3) >> 2;
        vl = ax + ((dlpr * (int32_t)dfb) >> 15);
        vr = (dlpl * (int32_t)dfb) >> 15;
        dl[dpos & DMASK] = (int16_t)tclip(limit(&lim_l, vl, DLY_LIM));
        dr[dpos & DMASK] = (int16_t)tclip(limit(&lim_r, vr, DLY_LIM));
        dpos++;
        al = ax + (int32_t)(((int64_t)wl * (int32_t)dwet) >> 15);
        ar = ax + (int32_t)(((int64_t)wr * (int32_t)dwet) >> 15);
        al = (int32_t)(((int64_t)al * (int32_t)(VOL[0] * 258u)) >> 15);
        ar = (int32_t)(((int64_t)ar * (int32_t)(VOL[0] * 258u)) >> 15);

        /* WAV */
        aw = (int32_t)(((int64_t)bass_sample() * (int32_t)(VOL[1] * 258u)) >> 15);

        /* KIT */
        kt = kit_sample();
        if (kit_run) kt += radio_sample();
        kt = (int32_t)(((int64_t)kt * KIT_G >> 15) * (int32_t)(VOL[2] * 258u) >> 15);

        ml = (int32_t)(((int64_t)(al + aw + kt) * hm_g) >> 15);
        mr = (int32_t)(((int64_t)(ar + aw + kt) * hm_g) >> 15);
        if (ml > 22000) ml = 22000 + ((ml - 22000) >> 2); else if (ml < -22000) ml = -22000 - ((-22000 - ml) >> 2);   /* a soft knee above 22000 */
        if (mr > 22000) mr = 22000 + ((mr - 22000) >> 2); else if (mr < -22000) mr = -22000 - ((-22000 - mr) >> 2);
        if (ml > 32767) ml = 32767; else if (ml < -32767) ml = -32767;
        if (mr > 32767) mr = 32767; else if (mr < -32767) mr = -32767;
        out[2u * i] += ml;
        out[2u * i + 1u] += mr;
    }
    t0 = fm1_ticks() - t0;
    if (t0 > load_peak) load_peak = t0;
}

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

/* how lit the letter i is at t ms: 0..256. It comes on softly (a smooth ramp over 2 s) with a slow flutter on the way up */
#define SP_ON0 500u
#define SP_STEP 330u
#define SP_FL 2000u
#define SP_END 6200u
static uint32_t dm_level(uint32_t i, uint32_t t)
{
    uint32_t st = SP_ON0 + i * SP_STEP, u, e, s, d;
    if (t < st) return 0;
    u = t - st >= SP_FL ? 256u : (t - st) * 256u / SP_FL;
    e = u * u * (768u - 2u * u) >> 16;
    s = (uint32_t)(32768 + sn(u * 29371945u + i * 1162060969u));       /* 0.5 + 0.5 sin(u * 11 + i * 1.7), in Q16 */
    d = (256u - u) * s >> 17;
    return e * (256u - d) >> 8;
}

static void splash_draw(uint32_t t)
{
    uint32_t band, g, r, q, l, w;
    const uint32_t X0 = (240u - 17u * 11u) / 2u, Y0 = (240u - 15u * 11u) / 2u;
    for (band = 0; band < 4u; band++) {
        int32_t by = (int32_t)band * SB;
        cv_begin(240, SB, C_BG);
        for (g = 1; g < 8u; g++) {                                         /* the grid, and the two axes brighter */
            cv_rect((int32_t)(g * 30u), 0, 1, SB, g == 4u ? C_AXIS : C_GRID);
            cv_rect(0, (int32_t)(g * 30u) - by, 240, 1, g == 4u ? C_AXIS : C_GRID);
        }
        for (g = 0; g <= 240u; g += 12u) {                                 /* ticks on the axes */
            cv_rect((int32_t)g, 118 - by, 1, 5, C_AXIS);
            cv_rect(118, (int32_t)g - by, 5, 1, C_AXIS);
        }
        for (w = 0; w < 2u; w++)
            for (l = 0; l < 3u; l++) {
                const uint8_t *rows = dm_rows("ARPWAV"[w * 3u + l]);
                uint16_t c = dm_mix(w ? C_WAV : C_ARP, 256u);
                uint32_t lv = dm_level(w * 3u + l, t);
                uint16_t cl = dm_mix(c, 18u + (238u * lv >> 8));           /* .07 + .93 * level */
                for (r = 0; r < 7u; r++)
                    for (q = 0; q < 5u; q++)
                        if (rows[r] >> (4u - q) & 1u)
                            cv_rect((int32_t)(X0 + (l * 6u + q) * 11u), (int32_t)(Y0 + (w * 8u + r) * 11u) - by, 9, 9, cl);
            }
        cv_blit(0, (uint32_t)by);
        lcd_sync();
    }
}

static void splash(void)                        /* black, then the scope and the name, letter by letter (6.2 s) */
{
    uint32_t t0 = fm1_ms, t, tl = 0, lq = ~0u, q, i;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    do {
        t = fm1_ms - t0;
        platform_poll();
        if (lq == ~0u || t - tl >= 40u) {       /* the picture follows every 40 ms, only when a letter changed */
            tl = t;
            q = 0;
            for (i = 0; i < 6u; i++) q = q * 31u + (dm_level(i, t) >> 2);
            if (q != lq) { lq = q; splash_draw(t); }
        }
    } while (t < SP_END);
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
    cv_blit(192, 0);
    lcd_sync();
}

static const uint16_t VCOL[3] = {C_ARP, C_WAV, C_KIT};
static void draw_title(uint32_t tg)             /* the voice's name in dot-matrix letters: ARP, WAV, KIT (the same as the emulator) */
{
    static const char *const NM[3] = {"ARP", "WAV", "KIT"};
    uint32_t l, r, q;
    cv_begin(68, 28, C_BG);
    for (l = 0; l < 3u; l++) {
        const uint8_t *rows = dm_rows(NM[tg][l]);
        for (r = 0; r < 7u; r++)
            for (q = 0; q < 5u; q++)
                if (rows[r] >> (4u - q) & 1u) cv_rect((int32_t)((l * 6u + q) * 4u), (int32_t)(r * 4u), 3, 3, VCOL[tg]);
    }
    cv_blit(86, 8);
    lcd_sync();
}
static const char *const UINAME[3][4] = {{"", "", "", ""}, {"", "", "", ""}, {"KICK", "SNARE", "HI-HAT", "FM"}};   /* the bars have no name, except the KIT's */

static void draw_knob(uint32_t y, uint32_t v, uint16_t col, const char *name)
{
    cv_begin(240, 22, C_BG);
    cv_text(12, 3, &FONT_S, name, C_LAB);
    cv_rect(104, 9, 124, 4, C_TRK);
    cv_rect(104, 9, (int32_t)(v * 124u / 127u), 4, col);
    cv_blit(0, y);
}
static uint32_t row_y(uint32_t row) { return 46u + 26u * row; }   /* five rows: the four knobs and the volume */

/* ---- the main loop: no settings are kept; every start is the same. HOME only cuts the sound: the knobs stay where they are. */
static struct { uint8_t v[NP], vol[3], bpm, pos; } set;
static const uint8_t DEF[NP] = {0, 0, 90, 0, 0, 40, 70, 0, 0, 0, 0, 0};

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
    cv_begin(60, 16, C_BG);                     /* 60 wide from x 12: it ends well before the title (x 86) */
    cv_text(0, 0, &FONT_S, s, C_LAB);
    cv_text(1, 0, &FONT_S, s, C_LAB);           /* drawn twice, one pixel apart: a little heavier than the battery percentage */
    cv_blit(12, 8);
    lcd_sync();
}

static void app_main(void)
{
    uint32_t prev = 0, drawn[5] = {~0u, ~0u, ~0u, ~0u, ~0u}, view_drawn = ~0u, kt[6] = {0, 0, 0, 0, 0, 0}, k, b, rel, bat = 0, bat_t = 0, bat_drawn = ~0u, bpm_drawn = ~0u;
    int32_t e;

    for (k = 0; k < NP; k++) set.v[k] = DEF[k];
    for (k = 0; k < 3u; k++) set.vol[k] = 100;
    set.bpm = 120; set.pos = 0;
    for (k = 0; k < NP; k++) P[k] = set.v[k];
    for (k = 0; k < 3u; k++) VOL[k] = set.vol[k];
    apply_tempo(set.bpm);
    fm1_led_key(BTN_FX, 0); fm1_led_key(BTN_SEL, 0); fm1_led_key(BTN_PLAY, 0); fm1_led_key(BTN_REC, 0);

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
            set.pos = (uint8_t)t; tg = set.pos; cur_tg = tg;
        }
        for (k = 0; k < 4u; k++) {              /* the four knobs act on the voice */
            uint8_t *v = &set.v[tg * 4u + k];
            if ((e = fm1_enc_take(ENC_KNOB1 + k)) != 0) {
                int32_t x = (int32_t)*v + turn(&kt[k], e);
                *v = (uint8_t)(x < 0 ? 0 : x > 127 ? 127 : x);
                P[tg * 4u + k] = *v;
                if (tg == 2u) ev_post(EV_KIT);  /* a KIT knob starts the drums again after HOME */
            }
        }
        if ((e = fm1_enc_take(ENC_ALGORITHM)) != 0) {   /* the volume of the voice */
            int32_t x = (int32_t)set.vol[tg] + turn(&kt[4], e);
            set.vol[tg] = (uint8_t)(x < 0 ? 0 : x > 127 ? 127 : x);
            VOL[tg] = set.vol[tg];
        }
        if ((e = fm1_enc_take(ENC_SELECT)) != 0) {      /* the tempo */
            int32_t x = (int32_t)set.bpm + ((fm1_ms - kt[5] < 90u || e > 1 || e < -1) ? 3 : 1) * e;
            kt[5] = fm1_ms;
            x = x < 60 ? 60 : x > 200 ? 200 : x;
            if (x != (int32_t)set.bpm) { set.bpm = (uint8_t)x; apply_tempo((uint32_t)x); }
        }

        for (k = 0; k < 27u; k++)               /* the lights: the keys held, the arp chord and the bass note */
            fm1_led_key(KEY_LED(k), (keys >> k & 1u) || (a_mask >> k & 1u) || b_key == k);

        if (tg != view_drawn) {
            lcd_fill(0, 44, 240, 196, C_BG);
            view_drawn = tg;
            cv_begin(190, 36, C_BG); cv_blit(0, 8); lcd_sync();               /* wipe the old title; the battery stays */
            draw_title(tg);
            for (k = 0; k < 5u; k++) drawn[k] = ~0u;
            bpm_drawn = ~0u;
        }
        for (k = 0; k < 5u; k++) {
            uint32_t v = k < 4u ? set.v[tg * 4u + k] : set.vol[tg];
            if (v != drawn[k]) { drawn[k] = v; draw_knob(row_y(k), v, VCOL[tg], k < 4u ? UINAME[tg][k] : "VOL"); }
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
