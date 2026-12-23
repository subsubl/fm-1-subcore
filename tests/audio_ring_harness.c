/* SPDX-License-Identifier: GPL-3.0-only */
/* audio_ring_harness.c — host simulation of the USB-audio (UAC) ring of firmware/src/usb.c.
 *
 * Purpose (AUDIO-GUARANTEE-SPEC §2 Phase 0, ladder step V0-b; the seed of the Phase 2 E2
 * harness): reproduce the zvenson/dinghy#13 fault class with the v0.2 ring constants and
 * prove the Phase 0 constants remove it, entirely on the host. The fix was tested by the
 * issue reporter but never reviewed or merged upstream, so its correctness is NOT assumed
 * here — it is executed against a model of the firmware's own control law. Placement: an
 * additive file under tests/, deliberately NOT wired into run_tests.sh in Phase 0 (the
 * spec sequences the production form as E2/T2.3; keeping the hotfix PR's suite identical
 * to the v0.2 baseline keeps the regression comparable).
 *
 * What is simulated (transcribed from firmware/src/usb.c; line refs are the v0.2 file):
 *   - uac_render_start()   usb.c:973-1008  fill sampled when a render starts (fill_min);
 *                                          UA_PRIME silence frames primed at stream start
 *   - uac_tap() TONE arm   usb.c:1065-1098 per-32-frame-block overrun check (drop the
 *                                          block, overruns++); the FELUCCA_UAC_TONE bench
 *                                          pattern (period-100 triangle, L/R antiphase,
 *                                          usb.c:1080-1090) as the fed signal — "every
 *                                          recorded frame must follow the one before"
 *   - uac_tap48() counts   usb.c:1020-1062 the 44.1->48 kHz phase machine (x160/147) that
 *                                          decides how many frames a render yields, and
 *                                          its n + n/8 + 2 room check (usb.c:1023)
 *   - uac_packet()         usb.c:1102-1149 44/45-frame acc pattern at 44.1 kHz (48 flat
 *                                          at 48 kHz); +-1 band adjust from fill_min vs
 *                                          UA_LO..UA_HI; empty ring -> pad with the last
 *                                          frame, underruns++ (the repeat source)
 *
 * Timing model (integer, 24 MHz crystal domain — spec DISC-3: deadline math uses the
 * crystal-derived figures):
 *   - audio half  = 256 frames x 544 ticks = 139,264 ticks (5,802.7 us)  [HALF_FRAMES]
 *   - USB packet  = 24,000 ticks (1 ms); the host is present every ms. Stalls and missed
 *     IN tokens are host-behaviour axes outside V0-b scope (E2/E5); not modeled.
 *   - render cost D per half drawn from a documented load arm, below; the append lands at
 *     render_start + D — the ring is filled only at the END of a render while packets keep
 *     draining it meanwhile (nested TIMER5), exactly the dinghy#13 mechanism.
 *   - ties at one tick resolve in the fixed order render_start, packet, render_end append
 *     (measure-zero effect; the order is made deterministic).
 *   - the audio and USB grids shift relative to each other by 19,264 ticks per render
 *     (139,264 mod 24,000 != 0), and the randomised render cost breaks any strict
 *     periodicity: the phase relationship sweeps, as on the async endpoint in reality.
 *
 * Deviations from firmware, listed for the record (none can affect a reported number):
 *   D-1  48 kHz output VALUES are sample-and-hold of the input tone, not the 12-tap FIR;
 *        output COUNTS and phases are the firmware's exact machine. Detection is
 *        sequence-tag based, so value fidelity is immaterial to ring accounting.
 *   D-2  feed/alt/flowing are assumed active for the whole run (the host is recording);
 *        single-rate sessions (no mid-run SET_CUR rate change / re-prime).
 *   D-3  a parallel ring array carries a producer sequence tag per frame (the firmware
 *        has none), logged per emitted frame. Tags only OBSERVE the simulated stream;
 *        they never steer the logic. Tag 0 marks untagged frames (prime silence and
 *        not-yet-primed packets); repeat metrics cover the tagged (music) region only.
 *
 * Detection — generator side and stream side must agree (three independent accounts):
 *   - generator: underrun/overrun events and pad frames counted inside the transcribed
 *     uac_packet/tap paths; a conservation identity (written == emitted + residual)
 *   - stream analyzer: a post-hoc scan of the emitted-tag log recomputes repeats
 *     (adjacent equal tags), repeat runs (I13's signature was runs of 7-16 frames at
 *     ~1.68 % of frames), and losses (tag-space skips, expected zero: FIFO tag space)
 *   - cross-checks: analyzer repeats == generator padded-tag frames; analyzer real
 *     frames == generator ring reads; analyzer losses == 0
 *
 * Load arms (render duration D, uniform integer us; anchors cited):
 *   L0   400..1000   control: reference-engine-class light load — expect CLEAN at both
 *                    constant sets (proves the harness discriminates, not always-fails)
 *   L1  2800..3100   docs/RULES.md working target ("under half the budget (2.9 ms)") + slack
 *   L2  2900..3300   dinghy#13 field condition ("a long render runs (~3 ms with the
 *                    TIMER5 work nested in it)", issue Cause section)
 *   L3  3300..3700   S1Vave max-polyphony class ("~3.5 ms renders" draining the ring "on
 *                    every single audio block", FORENSICS.md §1.7/§3.A)
 *   LF  1600..2600 with 12 % excursions 2900..3300
 *                    dinghy#13 FIELD profile: the reporter's 1.68 % came in episodic runs
 *                    of 7-16 frames "every ~288 or ~1,128 frames" — i.e. mostly-in-budget
 *                    renders punctuated by ~3 ms excursions, not sustained overload. This
 *                    arm aims the sensitivity proof at the field signature itself.
 *
 * Build & run:
 *   cc -O2 -Wall -o build/host/audio_ring_harness tests/audio_ring_harness.c \
 *       && build/host/audio_ring_harness
 *
 * Exit 0 = V0-b PASS: every NEW-constant arm (L0..L3 x both rates) shows 0 repeats /
 * 0 losses / 0 underruns / 0 overruns over 30 s, the accounting cross-checks all hold,
 * and the OLD constants reproduce the fault under load (>= 1 loaded OLD arm repeats —
 * the sensitivity proof that this defect class is catchable on a computer, not on
 * hardware, FORENSICS.md §4.4-E2). Exit 1 = a gate failed, with the reason printed.
 *
 * Honesty scope (spec AC-14): every percentage below is a HOST SIMULATION result under
 * the stated load model — not a device measurement. Device confirmation is the V0-c
 * bench protocol (FELUCCA_UAC_TONE recording at 48 kHz, >= 20 s, 0 exact-repeat runs),
 * pending hardware.
 */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICKS_PER_MS  24000u                 /* 1 ms of USB bus time at 24 MHz */
#define HALF_TICKS    (256u * 544u)          /* one audio half: 139,264 ticks = 5,802.7 us */
#define SIM_SECONDS   30u                    /* spec V0-b: >= 20 s simulated */
#define SIM_TICKS     ((uint64_t)SIM_SECONDS * 24000u * 1000u)
#define RENDER_FIRST  31000ull              /* first render_start: after packet #1 (24,000),
                                               so the not-yet-primed silence path (usb.c:1119) runs */
#define LOG_CAP       2000000u              /* <= 30,000 packets x 49 frames + slack */
#define LF_EXCURSION_PCT 12u                /* LF arm: share of renders that are ~3 ms excursions */

/* ---- the two constant sets (usb.c:75-84 at v0.2 = OLD; Phase 0 / dinghy#13 = NEW) ---- */
typedef struct { uint32_t n, prime, lo, hi; } band44_t;
static const band44_t BAND_OLD44 = { 512u, 104u, 80u, 128u };    /* usb.c:75-78 @ v0.2 */
static const band44_t BAND_NEW44 = { 1024u, 202u, 176u, 228u };  /* Phase 0 */
static const uint32_t PRIME_OLD48 = 113u, LO_OLD48 = 87u,  HI_OLD48 = 139u; /* usb.c:82-84 @ v0.2 */
static const uint32_t PRIME_NEW48 = 220u, LO_NEW48 = 192u, HI_NEW48 = 248u; /* Phase 0 */
/* UA_REND48, usb.c:85 — unchanged by the fix; recomputed here for the 48 kHz arm */
#define UA_REND48 ((256u * 160u + 146u) / 147u)                  /* = 279 */

typedef struct {
    /* ring + tags (D-3) */
    uint32_t *ring, *rtag, *log;
    uint64_t log_n;
    uint32_t bn, n_mask;                  /* UA_N, UA_N-1 */
    uint64_t w, r;                        /* ua_w / ua_r, monotonic (masked on access) */
    /* uac state subset (usb.c:96-115) */
    int go;
    uint32_t fill_min, acc, last_tag;
    uint64_t underruns, overruns, pkts, frames_sent, adj_up, adj_down;
    uint64_t written, emitted_ring, emitted_silent, repeated_pad_tagged, lost_drop;
    uint64_t produced;                    /* highest sequence tag written into the ring */
    uint64_t fm_lo, fm_hi;                /* observed range of fill_min samples (report only) */
    int fm_seen;
    int rate48;
    band44_t b44;
    uint32_t prime48, lo48, hi48;
    uint32_t rs_ph, tone_ph;              /* resampler phase (usb.c:124) / TONE phase (usb.c:1083) */
    uint32_t dlo_us, dhi_us;              /* load arm */
    uint32_t rng;
} sim_t;

/* deterministic PRNG: xorshift32 (integer-only => reproducible on every platform) */
static uint32_t rnd(sim_t *s)
{
    uint32_t x = s->rng;
    x ^= x << 13; x >>= 17; x ^= x << 5;
    return s->rng = x;
}
static uint64_t rnd_ticks(sim_t *s, uint32_t lo_us, uint32_t hi_us)
{
    return (uint64_t)(lo_us + rnd(s) % (hi_us - lo_us + 1u)) * 24u;   /* us -> crystal ticks */
}

/* ---- the FELUCCA_UAC_TONE bench pattern, usb.c:1080-1090, verbatim arithmetic ---- */
static uint32_t tone_val(uint32_t *ph)      /* advances *ph with the 99->0 wrap of usb.c:1084 */
{
    uint32_t p = *ph;
    uint32_t q = p < 50u ? p : 100u - p;
    uint32_t q2 = p < 50u ? 50u - p : p - 50u;
    uint32_t l = (uint16_t)(int16_t)((int32_t)q * 1000 - 25000);
    uint32_t rr = (uint16_t)(int16_t)((int32_t)q2 * 1000 - 25000);
    *ph = (p == 99u) ? 0u : p + 1u;
    return l | (rr << 16);
}

static void ring_write(sim_t *s, uint64_t idx, uint32_t val, uint32_t tag)
{
    s->ring[idx & s->n_mask] = val;
    s->rtag[idx & s->n_mask] = tag;
    s->written++;
}

static void emit(sim_t *s, uint32_t tag)    /* one frame leaves toward the host: log it (D-3) */
{
    if (s->log_n >= LOG_CAP) {
        fprintf(stderr, "harness: log overflow (bug: LOG_CAP)\n");
        exit(2);
    }
    s->log[s->log_n++] = tag;
}

/* ---- uac_render_start(), usb.c:973-1008 ---- */
static void render_start(sim_t *s)
{
    if (!s->go) {                          /* (re)start: silence ahead, then this render */
        uint32_t prime = s->rate48 ? s->prime48 : s->b44.prime;
        s->go = 0;
        if (s->rate48)
            s->rs_ph = 0;                  /* the resampler starts from silence, usb.c:986-991 */
        for (uint32_t i = 0; i < prime; i++)
            ring_write(s, s->r + i, 0u, 0u);       /* prime silence: untagged (D-3) */
        s->w = s->r + prime;
        s->fill_min = prime;               /* usb.c:997 */
        s->go = 1;
        return;
    }
    uint32_t fill = (uint32_t)(s->w - s->r);       /* usb.c:1002-1003: the saw tooth's low point */
    s->fill_min = fill;
    if (!s->fm_seen || fill < s->fm_lo) s->fm_lo = fill;
    if (!s->fm_seen || fill > s->fm_hi) s->fm_hi = fill;
    s->fm_seen = 1;
}

/* ---- producer: one half's append, 8 blocks of 32 (platform.c:378,383-384) ----
 * 44.1 kHz: the uac_tap TONE arm, usb.c:1065-1098 (per-block room check, drop on full).
 * 48 kHz:   the uac_tap48 phase machine, usb.c:1020-1062 — counts and phases exact,
 *           values sample-and-hold (D-1); room check n + n/8 + 2 = 38 (usb.c:1023). */
static void append_half(sim_t *s)
{
    for (uint32_t b = 0; b < 8u; b++) {
        uint32_t avail = s->bn - (uint32_t)(s->w - s->r);
        if (!s->rate48) {
            if (avail < 32u) {                     /* usb.c:1076-1078: nobody reads: drop the block */
                s->overruns++;
                s->lost_drop += 32u;
                continue;
            }
            for (uint32_t i = 0; i < 32u; i++)
                ring_write(s, s->w + i, tone_val(&s->tone_ph), (uint32_t)(++s->produced));
            s->w += 32u;
        } else {
            uint32_t ph = s->rs_ph, k = 0;         /* dry run: the block's output count */
            for (uint32_t i = 0; i < 32u; i++) {
                do { k++; ph += 147u; } while (ph < 160u);
                ph -= 160u;
            }
            if (avail < 32u + 32u / 8u + 2u) {     /* usb.c:1023-1026: drop the block */
                s->overruns++;
                s->lost_drop += k;
                continue;                         /* resampler state not advanced, as in firmware */
            }
            ph = s->rs_ph;
            k = 0;                                /* per-block output counter, as firmware's local k */
            for (uint32_t i = 0; i < 32u; i++) {
                uint32_t v = tone_val(&s->tone_ph);
                do {
                    ring_write(s, s->w + k, v, (uint32_t)(++s->produced));
                    k++;
                    ph += 147u;
                } while (ph < 160u);
                ph -= 160u;
            }
            s->rs_ph = ph;
            s->w += k;
        }
    }
}

/* ---- uac_packet(), usb.c:1102-1149: pacing, band adjust, underrun padding ---- */
static void packet(sim_t *s)
{
    uint32_t n = 44u, lo = s->b44.lo, hi = s->b44.hi;
    if (s->rate48) {
        n = 48u;                                   /* usb.c:1106-1109: 48 frames a ms, no pattern */
        lo = s->lo48;
        hi = s->hi48;
    } else {
        s->acc += 44100u % 1000u;                  /* usb.c:1113-1117: the 44.1 pattern */
        if (s->acc >= 1000u) { s->acc -= 1000u; n++; }
    }
    if (!s->go) {                                  /* usb.c:1119-1123: not primed yet -> silence;
                                                      NOTE: firmware returns here WITHOUT counting
                                                      pkts/frames (those count ring-sent packets) */
        for (uint32_t i = 0; i < n; i++)
            emit(s, 0u);
        return;
    }
    if (s->fill_min > hi) { n++; s->adj_up++; }    /* usb.c:1124-1130: rate control */
    else if (s->fill_min < lo) { n--; s->adj_down++; }
    uint64_t r = s->r;
    uint32_t fill = (uint32_t)(s->w - r);
    uint32_t k = fill < n ? fill : n;              /* usb.c:1134 */
    for (uint32_t i = 0; i < k; i++) {
        uint32_t tag = s->rtag[(r + i) & s->n_mask];
        emit(s, tag);
        if (tag)
            s->emitted_ring++;
        else
            s->emitted_silent++;
    }
    if (k < n) {                                   /* usb.c:1137-1141: EMPTY ring -> repeat the last */
        uint32_t last = k ? s->rtag[(r + k - 1u) & s->n_mask] : s->last_tag;
        s->underruns++;
        for (uint32_t i = k; i < n; i++) {
            emit(s, last);
            if (last)
                s->repeated_pad_tagged++;
        }
        s->last_tag = last;                        /* usb.c:1143: uac.last = d[n-1] */
    } else if (k) {
        s->last_tag = s->rtag[(r + k - 1u) & s->n_mask];
    }
    s->r = r + k;                                  /* usb.c:1145 */
    s->pkts++;
    s->frames_sent += n;
}

/* ---- stream analyzer: post-hoc scan of the emitted-tag log (independent of the
 * generator's counters). Repeats = adjacent equal tags in the tagged region; runs =
 * maximal repeat chains (I13: runs of 7-16 frames); losses = tag-space skips. ---- */
typedef struct {
    uint64_t repeats, runs_done, run_max, runs_i13, losses, real_frames, silent_frames;
} analysis_t;

static void close_run(analysis_t *a, uint64_t *run)
{
    if (*run) {
        a->runs_done++;
        if (*run > a->run_max) a->run_max = *run;
        if (*run >= 7u && *run <= 16u) a->runs_i13++;   /* I13 signature band */
        *run = 0;
    }
}

static analysis_t analyze(const sim_t *s)
{
    analysis_t a = {0};
    uint64_t prev = 0, run = 0;
    int started = 0;
    for (uint64_t i = 0; i < s->log_n; i++) {
        uint64_t t = s->log[i];
        if (t == 0) {                             /* prime silence / unprimed: region boundary */
            a.silent_frames++;
            close_run(&a, &run);
            prev = 0;
            continue;
        }
        if (!started) { started = 1; prev = t; a.real_frames++; continue; }
        if (t == prev) {
            a.repeats++;
            run++;
        } else {
            close_run(&a, &run);
            if (prev && t != prev + 1u)
                a.losses += t - prev - 1u;        /* a skip = a lost frame: expected never */
            a.real_frames++;
            prev = t;
        }
    }
    close_run(&a, &run);
    return a;
}

typedef struct {
    const char *arm, *rate, *set;
    uint32_t dlo_us, dhi_us;
    uint64_t renders, pkts, frames_sent;
    uint64_t underruns, overruns, lost_drop, repeated;
    double repeat_pct;
    uint64_t run_max, runs_i13;
    uint64_t fm_lo, fm_hi, adj_up, adj_down;
    int clean, fault, acct_ok;
    uint32_t seed;
} row_t;

static void run_one(const char *arm_name, uint32_t dlo, uint32_t dhi,
                    uint32_t ex_lo, uint32_t ex_hi, int bimodal,
                    int rate48, int is_new, uint32_t seed, row_t *row)
{
    sim_t s;
    memset(&s, 0, sizeof s);
    s.b44 = is_new ? BAND_NEW44 : BAND_OLD44;
    s.bn = s.b44.n;
    s.n_mask = s.bn - 1u;
    s.prime48 = rate48 ? (is_new ? PRIME_NEW48 : PRIME_OLD48) : 0;
    s.lo48 = rate48 ? (is_new ? LO_NEW48 : LO_OLD48) : 0;
    s.hi48 = rate48 ? (is_new ? HI_NEW48 : HI_OLD48) : 0;
    s.rate48 = rate48;
    s.dlo_us = dlo;
    s.dhi_us = dhi;
    s.rng = seed ? seed : 1u;
    s.ring = calloc(s.bn, sizeof *s.ring);
    s.rtag = calloc(s.bn, sizeof *s.rtag);
    s.log = calloc(LOG_CAP, sizeof *s.log);
    if (!s.ring || !s.rtag || !s.log) {
        fprintf(stderr, "harness: out of memory\n");
        exit(2);
    }
    /* --- event loop: crystal ticks; ties resolve render_start, packet, append --- */
    uint64_t t_render = RENDER_FIRST, t_packet = TICKS_PER_MS;
    uint64_t t_append = 0;
    int has_append = 0;
    uint64_t renders = 0;
    for (;;) {
        uint64_t tn = t_render;
        if (t_packet < tn) tn = t_packet;
        if (has_append && t_append < tn) tn = t_append;
        if (tn >= SIM_TICKS)
            break;
        if (tn == t_render) {
            render_start(&s);
            uint64_t D;
            if (bimodal && (rnd(&s) % 100u) < LF_EXCURSION_PCT)
                D = rnd_ticks(&s, ex_lo, ex_hi);  /* episodic excursion: the I13 field shape */
            else
                D = rnd_ticks(&s, dlo, dhi);
            if (D >= HALF_TICKS) {                /* never in these arms; guard the invariant */
                fprintf(stderr, "harness: render D >= half period (model violation)\n");
                exit(2);
            }
            t_append = tn + D;
            has_append = 1;
            t_render += HALF_TICKS;
            renders++;
        }
        if (tn == t_packet) {
            packet(&s);
            t_packet += TICKS_PER_MS;
        }
        if (has_append && tn == t_append) {
            append_half(&s);
            has_append = 0;
        }
    }
    analysis_t a = analyze(&s);
    /* --- accounting cross-checks (three independent accounts must agree) --- */
    int acct_ok = (a.repeats == s.repeated_pad_tagged)
               && (a.real_frames == s.emitted_ring)
               && (a.losses == 0)
               && (s.written == s.emitted_ring + s.emitted_silent + (s.w - s.r));
    uint64_t music = a.real_frames + a.repeats;
    row->arm = arm_name;
    row->rate = rate48 ? "48k" : "44.1k";
    row->set = is_new ? "NEW" : "OLD";
    row->dlo_us = dlo;
    row->dhi_us = dhi;
    row->renders = renders;
    row->pkts = s.pkts;
    row->frames_sent = s.frames_sent;
    row->underruns = s.underruns;
    row->overruns = s.overruns;
    row->lost_drop = s.lost_drop;
    row->repeated = a.repeats;
    row->repeat_pct = music ? 100.0 * (double)a.repeats / (double)music : 0.0;
    row->run_max = a.run_max;
    row->runs_i13 = a.runs_i13;
    row->fm_lo = s.fm_seen ? s.fm_lo : s.b44.prime;
    row->fm_hi = s.fm_seen ? s.fm_hi : s.b44.prime;
    row->adj_up = s.adj_up;
    row->adj_down = s.adj_down;
    row->acct_ok = acct_ok;
    row->seed = seed;
    int glitch = a.repeats || a.losses || s.overruns || s.underruns || !acct_ok;
    row->clean = !glitch;
    row->fault = (a.repeats > 0);
    free(s.ring);
    free(s.rtag);
    free(s.log);
}

int main(void)
{
    typedef struct { const char *name; uint32_t lo, hi, ex_lo, ex_hi; int bimodal; } arm_t;
    static const arm_t ARMS[] = {
        { "L0",  400u, 1000u,    0u,    0u, 0 },
        { "L1", 2800u, 3100u,    0u,    0u, 0 },
        { "L2", 2900u, 3300u,    0u,    0u, 0 },
        { "L3", 3300u, 3700u,    0u,    0u, 0 },
        { "LF", 1600u, 2600u, 2900u, 3300u, 1 },   /* 12 % excursions: the I13 field profile */
    };
    printf("UAC ring harness — host simulation of firmware/src/usb.c (V0-b; E2 seed)\n");
    printf("model: 24 MHz crystal ticks; half = 139,264 ticks (5,802.7 us); packet = 24,000;\n");
    printf("sim = %u s per run; OLD = v0.2 constants (512/104/80..128 | 113/87..139),\n", SIM_SECONDS);
    printf("NEW = Phase 0 (1024/202/176..228 | 220/192..248) + HALF_FRAMES==256 assert.\n");
    printf("rep%% = repeated frames / tagged-region frames; runs = maximal repeat chains\n");
    printf("(I13 field signature: ~1.68 %% in runs of 7-16). Simulation, not device data.\n\n");
    printf("%-3s %-5s %-4s %-15s %7s %7s %10s %8s %6s %6s %8s %10s %12s %14s %9s %s\n",
           "arm", "rate", "set", "D(us)", "renders", "pkts", "sent", "under", "over",
           "drop", "rep%", "runs(max/i13)", "fillmin[lo..hi]", "adj(+/-)", "seed", "verdict");
    int n_new_glitch = 0, n_old_acct_bad = 0, old_loaded_faults = 0, old_loaded_runs = 0;
    int n_new_runs = 0, n_total_runs = 0;
    double old_rep_sum = 0.0;
    int old_rep_n = 0;
    for (unsigned ai = 0; ai < sizeof ARMS / sizeof ARMS[0]; ai++) {
        for (int rate48 = 0; rate48 <= 1; rate48++) {
            for (int is_new = 0; is_new <= 1; is_new++) {
                uint32_t seed = 0x5EEDC0DEu
                              ^ (uint32_t)(ai * 0x9E3779B9u)
                              ^ (rate48 ? 0x85EBCA6Bu : 0xC2B2AE35u)
                              ^ (is_new ? 0x27D4EB2Fu : 0x165667B1u);
                row_t row;
                memset(&row, 0, sizeof row);
                run_one(ARMS[ai].name, ARMS[ai].lo, ARMS[ai].hi, ARMS[ai].ex_lo,
                        ARMS[ai].ex_hi, ARMS[ai].bimodal, rate48, is_new, seed, &row);
                const char *verdict;
                if (is_new)
                    verdict = row.clean ? "CLEAN(pass)" : "GLITCH(FAIL)";
                else if (strcmp(row.arm, "L0") == 0)
                    verdict = row.clean ? "CONTROL(clean)" : "CONTROL(faulted?!)";
                else
                    verdict = row.fault ? "FAULT(reproduced)" : "CLEAN(no fault)";
                printf("%-3s %-5s %-4s %5u..%-9u %7" PRIu64 " %7" PRIu64 " %10" PRIu64
                       " %8" PRIu64 " %6" PRIu64 " %6" PRIu64 " %7.3f%% %6" PRIu64 "/%-5" PRIu64
                       " %6" PRIu64 "..%-6" PRIu64 " %4" PRIu64 "/%-5" PRIu64 " %8x %s%s\n",
                       row.arm, row.rate, row.set, row.dlo_us, row.dhi_us, row.renders,
                       row.pkts, row.frames_sent, row.underruns, row.overruns, row.lost_drop,
                       row.repeat_pct, row.run_max, row.runs_i13, row.fm_lo, row.fm_hi,
                       row.adj_up, row.adj_down, row.seed, verdict,
                       row.acct_ok ? "" : " [ACCOUNTING FAIL]");
                if (is_new) {
                    n_new_runs++;
                    if (!row.clean)
                        n_new_glitch++;
                }
                if (!row.acct_ok)
                    n_old_acct_bad++;               /* any run whose accounts disagree */
                n_total_runs++;
                if (!is_new && strcmp(row.arm, "L0") != 0) {
                    old_loaded_runs++;
                    if (row.fault)
                        old_loaded_faults++;
                    old_rep_sum += row.repeat_pct;
                    old_rep_n++;
                }
            }
        }
    }
    printf("\ngates:\n");
    printf("  new-constant arms clean (%d runs, 0 repeats/losses/underruns/overruns): %s (%d glitching)\n",
           n_new_runs, n_new_glitch == 0 ? "PASS" : "FAIL", n_new_glitch);
    printf("  accounting cross-checks hold (generator == stream analyzer, all %d runs):  %s (%d bad)\n",
           n_total_runs, n_old_acct_bad == 0 ? "PASS" : "FAIL", n_old_acct_bad);
    printf("  old constants reproduce the fault under load (>=1 of %d loaded OLD arms):  %s (%d faulted,\n",
           old_loaded_runs, old_loaded_faults > 0 ? "PASS" : "FAIL", old_loaded_faults);
    printf("   mean repeat %% across loaded OLD arms: %.3f%% — I13 field baseline: ~1.68%% in runs\n",
           old_rep_n ? old_rep_sum / old_rep_n : 0.0);
    printf("   of 7-16 frames; magnitude is load-model dependent, the mechanism is identical)\n");
    int pass = (n_new_glitch == 0) && (n_old_acct_bad == 0) && (old_loaded_faults > 0);
    printf("\nOVERALL: %s\n", pass ? "PASS — V0-b satisfied" : "FAIL");
    return pass ? 0 : 1;
}