/* SPDX-License-Identifier: GPL-3.0-only */
/* Audio Guarantee Phase-1 spine unit tests (AUDIO-GUARANTEE-SPEC.md §2 Phase 1, AC list §3):
 * mirror-ring mechanics, the declared P1-P4 underrun ladder with E1-direction forced-overrun
 * injection, deadline telemetry cross-checked against independently computed reference series,
 * the tail-aware silent-moment save gate, the click-free parameter-plane primitives (slew floor,
 * voice-kill fade), stack high-water scanning, and the telemetry formatter's truncation bounds.
 *
 * Everything here runs on the host against firmware/src/audio_guarantee.h -- pure logic by
 * design (no registers, no HAL, no timing source of its own), which is exactly why the spec
 * requires it to be unit-testable on a computer. The header's statics give this binary private
 * instances; the device instance is a separate compilation unit. Expected values are hand-
 * derived from the crystal figures (DISC-3: a 256-frame half = 139264 ticks = 5803 us at
 * 24 MHz) or computed by an independent model inside the test -- never copied from the
 * implementation's own output. No fabricated measurements: these are logic proofs, not bench
 * data (bench data is EXP-1's job, spec §5). */
#include <stdio.h>
#include <string.h>
#include "../../firmware/src/audio_guarantee.h"

static int fails;
static void check(int ok, const char *what)
{
    printf("audio_guarantee: %-76s %s\n", what, ok ? "ok" : "FAIL");
    fails += !ok;
}

static int32_t pool[AG_RING_K * AG_HALF_WORDS];

/* FRESH verdicts whose serve source was not THIS visit's render -- the raw-repeat exclusion
 * (D5) checked on every single visit of every ladder test */
static uint32_t serve_src_bad;

/* seed a telemetry block exactly like a cold boot (ag_dbg_boot semantics, exercised below) */
static void dbg_seed(ag_dbg_t *d)
{
    memset(d, 0, sizeof *d);
    ag_dbg_boot(d);
}

/* ------------------------------------------------------------------ ring mechanics */

static void test_ring_init(void)
{
    ag_ring_t g;
    ag_ring_init(&g, pool);
    int ok = g.health == ((1u << AG_RING_K) - 1u)      /* assume healthy until verdicts say
                                                               otherwise: boot transients
                                                               must not shed (file header) */
             && g.w == 0 && g.r == 0 && g.evictions == 0
             && g.visits == 0 && g.served_fresh == 0 && g.served_silent == 0
             && g.late_halves == 0 && g.absorbed == 0
             && g.shed_req == 0 && g.silenced == 0 && g.starve_ms == 0 && g.stopped == 0
             && g.reentry_left == 0
             && g.slots[0] == pool && g.slots[AG_RING_K - 1] == pool + (AG_RING_K - 1) * AG_HALF_WORDS;
    check(ok, "ring init: healthy window, zeroed counters, slots straddle the pool");
}

static void test_publish_evict_and_no_raw_repeat(void)
{
    ag_ring_t g;
    ag_ring_init(&g, pool);
    int32_t *slot;
    uint32_t i;
    /* publish K halves, each carrying its visit marker */
    for (i = 0; i < AG_RING_K; i++) {
        slot = ag_ring_render_slot(&g);
        slot[0] = (int32_t)(1000 + i);
        ag_ring_publish(&g);
    }
    int ok = g.evictions == 0 && g.w == AG_RING_K && g.r == 0;
    /* the K+1-th publish evicts the oldest mirror -- history only, never served audio */
    slot = ag_ring_render_slot(&g);
    slot[0] = 2000;
    ag_ring_publish(&g);
    ok = ok && g.evictions == 1 && g.r == 1 && g.w == AG_RING_K + 1;
    /* structural exclusion of raw repeat (D5): the serve source is ALWAYS the latest render.
     * Pointer and content pinned; an older mirror can never resurface as audio. */
    ok = ok && ag_ring_serve_src(&g) == g.slots[(g.w - 1u) % AG_RING_K]
         && ag_ring_serve_src(&g)[0] == 2000;
    check(ok, "publish: evict-at-capacity; serve source is always the fresh render (no raw repeat)");
}

static void test_cursor_wraparound(void)
{
    ag_ring_t g;
    ag_ring_init(&g, pool);
    /* park the cursors three halves from the uint32 wrap and keep publishing: the eviction
     * distance and the slot index must stay correct across the boundary (the cursors are
     * deliberately uint32 -- see the struct comment; this pins that decision) */
    g.w = g.r = 0xFFFFFFFFu - 2u;
    uint32_t i;
    for (i = 0; i < 10; i++) {
        ag_ring_render_slot(&g)[0] = (int32_t)(3000 + i);
        ag_ring_publish(&g);
    }
    /* hand-derived: from equal cursors the distance grows 1/publish; eviction starts once
     * distance reaches K, so 10 publishes give 4 evictions and a final distance of exactly K.
     * The cursors cross the uint32 boundary mid-run (w wraps to 0..7) -- unsigned difference
     * arithmetic must stay correct through it, and the 10th render lands in slots[(w-1)%K]. */
    int ok = g.evictions == 4 && g.w - g.r == AG_RING_K
         && ag_ring_serve_src(&g)[0] == 3009 && serve_src_bad == 0;
    check(ok, "cursor wraparound: eviction distance and slot choice survive the uint32 boundary");
}

/* ------------------------------------------------------------------ the P1-P4 ladder */

/* one visit helper: render a marker into the slot, run the ladder, verify the serve contract */
static uint32_t visit(ag_ring_t *g, ag_dbg_t *d, int late, uint32_t t0, int32_t marker)
{
    ag_ring_render_slot(g)[0] = marker;
    uint32_t v = ag_visit_end(g, d, late ? 1u : 0u, t0);
    if (v == AG_SERVE_FRESH && ag_ring_serve_src(g)[0] != marker)
        serve_src_bad++;                        /* raw-repeat exclusion, checked on every visit */
    return v;
}

static void test_ladder_single_late_bridges(void)
{
    ag_ring_t g; ag_dbg_t d;
    ag_ring_init(&g, pool); dbg_seed(&d);
    uint32_t t = 0, i;
    for (i = 0; i < 3; i++) visit(&g, &d, 0, t += AG_HALF_TICKS, (int32_t)i);
    /* ONE late half sheds NOTHING (spec §2 Phase 1b P2): USB burst / flash transient class.
     * It is bridged -- late audio still goes out, it is the only unserved audio. */
    uint32_t v = visit(&g, &d, 1, t += AG_HALF_TICKS, 99);
    int ok = v == AG_SERVE_FRESH && g.absorbed == 1 && g.late_halves == 1
         && g.shed_req == 0 && d.shed_events == 0 && g.served_fresh == 4;
    for (i = 0; i < 3; i++) visit(&g, &d, 0, t += AG_HALF_TICKS, (int32_t)(100 + i));
    ok = ok && d.ring_fill_min == 5          /* hand-derived: worst window had five on-time */
         && g.shed_req == 0;                 /* recovered; nothing left raised */
    check(ok, "P1 bridge: a single late half is absorbed fresh, sheds nothing, fill_min=5");
}

static void test_ladder_p2_threshold(void)
{
    ag_ring_t g; ag_dbg_t d;
    ag_ring_init(&g, pool); dbg_seed(&d);
    uint32_t t = 0;
    int i;
    int ok = 1;
    /* consecutive lates from a healthy window (hand-derived fill trajectory 6->5->4->3->2->1):
     * P2 raises shed_req exactly when fill drops below AG_LOW_WATERMARK (3), i.e. from the
     * 4th consecutive late on; the verdict stays FRESH throughout (the bridge keeps serving). */
    for (i = 1; i <= 5; i++) {
        uint32_t v = visit(&g, &d, 1, t += AG_HALF_TICKS, 1000 + i);
        uint32_t want_shed = (i >= 4) ? 1u : 0u;
        ok = ok && v == AG_SERVE_FRESH && g.shed_req == want_shed;
    }
    ok = ok && d.shed_events == 2            /* halves 4 and 5 each raised one shed request */
         && g.late_halves == 5 && g.absorbed == 3   /* halves 1-3 bridged (fill >= 3) */
         && d.ring_fill_min == 1;
    check(ok, "P2 threshold: sheds ride fill<3 from the 4th straight late; bridges below that");
}

static void test_ladder_p3_entry_and_recovery(void)
{
    ag_ring_t g; ag_dbg_t d;
    ag_ring_init(&g, pool); dbg_seed(&d);
    uint32_t t = 0;
    int i;
    for (i = 0; i < 5; i++) visit(&g, &d, 1, t += AG_HALF_TICKS, 2000 + i);
    /* the 6th straight late empties the window: silence-while-free, zeros go into the FREE
     * half before ack (sanctioned overload response), re-entry ramp ARMED for the refill */
    uint32_t v = visit(&g, &d, 1, t += AG_HALF_TICKS, 2999);
    int ok = v == AG_SERVE_SILENCE && g.silenced == 1 && d.silence_events == 1
         && g.reentry_left == AG_REENTRY_RAMP_FRAMES && g.starve_ms == AG_HALF_US / 1000u
         && g.served_silent == 1 && d.ring_fill_min == 0;
    /* recovery: an ON-TIME visit clears the silence stretch and the starvation clock; the
     * armed ramp rides the next fresh serve (platform applies it DMA-side) */
    v = visit(&g, &d, 0, t += AG_HALF_TICKS, 3000);
    ok = ok && v == AG_SERVE_FRESH && g.silenced == 0 && g.starve_ms == 0
         && g.reentry_left == AG_REENTRY_RAMP_FRAMES && g.served_fresh == 6;   /* 5 bridges + this */
    /* the ramp then shapes that fresh serve and disarms -- frame 0 muted, monotone rise */
    int32_t half[2 * AG_HALF_FRAMES];
    uint32_t j;
    for (j = 0; j < 2 * AG_HALF_FRAMES; j++) half[j] = 32767;
    ag_ring_reentry_apply(&g, half);
    int mono = half[0] == 0;                 /* frame 0 muted: clean continuity from silence */
    for (j = 1; j < AG_REENTRY_RAMP_FRAMES; j++)
        mono = mono && half[2 * j] >= half[2 * (j - 1)];
    ok = ok && mono && g.reentry_left == 0
         && half[2 * AG_REENTRY_RAMP_FRAMES] == 32767;   /* past the ramp: untouched */
    check(ok, "P3: entry silences+arms ramp; recovery clears state; ramp is mute->monotone->off");
}

static void test_ladder_p4_terminal_and_reset(void)
{
    ag_ring_t g; ag_dbg_t d;
    ag_ring_init(&g, pool); dbg_seed(&d);
    uint32_t t = 0;
    int i;
    for (i = 0; i < 6; i++) visit(&g, &d, 1, t += AG_HALF_TICKS, 4000 + i);
    /* keep starving: ~5 ms per silent half, the bound is AG_P4_STARVATION_MS (500) -> musical
     * stop within ~100 silent halves. NOT a watchdog reset; terminal for the session. */
    int saw_stop = 0;
    for (i = 0; i < 200 && !saw_stop; i++) {
        uint32_t v = visit(&g, &d, 1, t += AG_HALF_TICKS, (int32_t)(5000 + i));
        saw_stop = (v == AG_SERVE_SILENCE && g.stopped == 1);
    }
    int ok = saw_stop && g.starve_ms >= AG_P4_STARVATION_MS && d.p4_stops >= 1
         && d.silence_events == 1;            /* one stretch entered, however long it ran */
    /* while still late, P4 continues to hold silence and shed voices */
    uint32_t stops_before = d.p4_stops;
    uint32_t v = visit(&g, &d, 1, t += AG_HALF_TICKS, 7776);
    ok = ok && v == AG_SERVE_SILENCE && g.shed_req == 1 && d.p4_stops == stops_before + 1;
    /* live-instrument auto-recovery: an ON-TIME visit clears P4 and arms a smooth fade-in */
    v = visit(&g, &d, 0, t += AG_HALF_TICKS, 7777);
    ok = ok && v == AG_SERVE_FRESH && !g.stopped && !g.silenced && g.starve_ms == 0
         && g.reentry_left == AG_REENTRY_RAMP_FRAMES;
    /* the E1-direction accounting identity: every visit served exactly one way, and bridged
     * lates are a subset of all lates (Phase 2 refines this into the released equality) */
    ok = ok && g.served_fresh + g.served_silent == g.visits;
    ok = ok && g.absorbed <= g.late_halves;
    /* ag_ring_reset still cleanly restores full health */
    ag_ring_reset(&g);
    ok = ok && !g.stopped && g.health == ((1u << AG_RING_K) - 1u) && g.starve_ms == 0
         && g.silenced == 0 && g.reentry_left == 0 && g.shed_req == 0;
    v = visit(&g, &d, 0, t += AG_HALF_TICKS, 8888);
    ok = ok && v == AG_SERVE_FRESH;
    check(ok, "P4: starvation pauses silently while late; on-time visit auto-recovers with fade");
}

/* E1-direction forced-overrun injection: a deterministic pseudo-random script of on-time and
 * late halves (LCG seeded 0xE1 -- the injection direction the spec names), checked against an
 * INDEPENDENT re-derivation of the ladder from the spec's declared policy (P1..P4 semantics,
 * written here from the prose, not from the implementation). This is the host-level stand-in
 * for the Phase-2 device injection rig; it proves the ladder's decisions, not silicon timing. */
static void test_forced_overrun_shadow_model(void)
{
    ag_ring_t g; ag_dbg_t d;
    ag_ring_init(&g, pool); dbg_seed(&d);
    /* shadow state, re-derived from spec §2 Phase 1b: sliding health window, silence flag,
     * starvation clock (~5 ms per silent half), the P4 bound and auto-recovery on on-time */
    uint32_t sh_health = (1u << AG_RING_K) - 1u, sh_min = (1u << AG_RING_K) - 1u;
    int sh_silenced = 0, sh_stopped = 0;
    uint32_t sh_starve = 0;
    uint32_t state = 0xE1E1E1E1u, t = 0;
    uint32_t mismatches = 0;
    uint32_t sh_fresh = 0, sh_silent = 0, sh_late = 0, sh_silence_events = 0, sh_p4 = 0;
    int i;
    for (i = 0; i < 600; i++) {
        state = state * 1664525u + 1013904223u;
        int late = ((state >> 24) % 100u) < 35u;         /* ~35% overrun injection */
        t += AG_HALF_TICKS;                              /* perfect cadence: gap instrument idle */
        uint32_t v = visit(&g, &d, late, t, (int32_t)i);
        /* --- shadow ladder (spec prose, independent of the implementation's ordering) --- */
        sh_health = ((sh_health << 1) | (late ? 0u : 1u)) & ((1u << AG_RING_K) - 1u);
        uint32_t sfill = (uint32_t)ag_popcount32(sh_health);
        if (sfill < sh_min) sh_min = sfill;
        uint32_t want;
        if (sh_stopped) {
            if (!late) {                                 /* P4 auto-recovers on an on-time half */
                sh_stopped = 0; sh_silenced = 0; sh_starve = 0;
                want = AG_SERVE_FRESH; sh_fresh++;
            } else {
                want = AG_SERVE_SILENCE; sh_p4++; sh_silent++;
            }
        } else if (sh_starve >= AG_P4_STARVATION_MS && late) {
            sh_stopped = 1; want = AG_SERVE_SILENCE; sh_p4++; sh_silent++;
        } else if (sfill == 0 && late) {                 /* P3 silence-while-free */
            if (!sh_silenced) { sh_silenced = 1; sh_silence_events++; }
            sh_starve += AG_HALF_US / 1000u;
            if (sh_starve >= AG_P4_STARVATION_MS) {      /* the bound fires ON the crossing */
                sh_stopped = 1;                          /* half -- and that half pulses p4 */
                sh_p4++;
            }
            want = AG_SERVE_SILENCE; sh_silent++;
        } else {                                         /* P1/P2 bridge: fresh, shed under watermark */
            sh_silenced = 0; sh_starve = 0;
            want = AG_SERVE_FRESH; sh_fresh++;
        }
        if (late) sh_late++;
        if (v != want) mismatches++;
    }
    int ok = mismatches == 0 && serve_src_bad == 0
         && g.visits == 600
         && g.late_halves == sh_late && d.late == 0      /* tel instrument idle in this script */
         && g.served_fresh == sh_fresh && g.served_silent == sh_silent
         && sh_fresh + sh_silent == 600
         && d.silence_events == sh_silence_events
         && d.p4_stops == sh_p4
         && d.ring_fill_min == sh_min
         && g.absorbed <= g.late_halves;                 /* bridged lates are a subset of lates */
    printf("audio_guarantee:   (600-visit injection: %u late halves, %u shadow mismatches, "
           "%u silences, %u p4 pulses)\n", sh_late, mismatches, sh_silence_events, sh_p4);
    check(ok, "E1-direction injection: 600 mixed halves match an independently derived ladder");
}

/* ------------------------------------------------------------------ telemetry */

static void test_tel_late_single_increment(void)
{
    ag_dbg_t d; dbg_seed(&d);
    ag_tel_late(&d, 1, AG_HALF_TICKS + 1u);       /* BOTH instruments trip ... */
    int ok = d.late == 1;                          /* ... counted ONCE (no double-report) */
    ag_tel_late(&d, 0, AG_HALF_TICKS);             /* neither trips */
    ok = ok && d.late == 1;
    ag_tel_late(&d, 1, AG_HALF_TICKS);             /* instrument (i) alone */
    ag_tel_late(&d, 0, AG_HALF_TICKS + 1u);        /* instrument (ii) alone */
    ok = ok && d.late == 3;
    check(ok, "tel_late: one increment per late half however many instruments fire");
}

static void test_tel_half_deadline_vs_load(void)
{
    ag_dbg_t d; dbg_seed(&d);
    /* hand-derived (DISC-3 figures): all=200000 ticks -> us_all=200000/24=8333 (the DEADLINE
     * figure sees everything, nested included); nested=50000 -> us_load=(200000-50000)/24=6250
     * (the LOAD figure subtracts); q8=(6250*256)/5803=275; EMA from 0: (0*15+275)/16=17. */
    ag_tel_half(&d, 200000u, 50000u);
    int ok = d.max_us == 8333 && d.last_us == 6250 && d.nested_ticks == 50000
         && d.cpu_q8 == 17 && d.halves == 1;
    /* saturated subtraction: nested > all (stray TIMER5 attribution) must NOT underflow the
     * load figures into a spike; max_us keeps the raw span either way */
    ag_tel_half(&d, 1000u, 50000u);
    ok = ok && d.last_us == 0 && d.max_us == 8333;
    check(ok, "tel_half: max_us=deadline(raw), last_us/cpu_q8=load(nested-subtracted, saturated)");
}

static void test_tel_cpu_q8_reference_series(void)
{
    ag_dbg_t d; dbg_seed(&d);
    /* an independent integer reference chain (Felucca 15/16 EMA shape, S §5.4.1): the test
     * computes q8 and the EMA itself from the load list and compares EXACTLY */
    static const uint32_t loads_us[16] = { 4000, 6000, 5000, 7000, 3000, 8000, 5500, 4500,
                                           6500, 3500, 7500, 5000, 6000, 4000, 8500, 3000 };
    uint32_t ema = 0, i;
    for (i = 0; i < 16; i++) {
        uint32_t q8 = (loads_us[i] * 256u) / AG_HALF_US;
        ema = (ema * 15u + q8) / 16u;
        ag_tel_half(&d, loads_us[i] * AG_TICKS_PER_US, 0u);
        if (d.cpu_q8 != ema) { printf("  (q8 ref mismatch at %u: %u vs %u)\n", i, d.cpu_q8, ema); break; }
    }
    int ok = d.cpu_q8 == ema && d.halves == 16 && d.last_us == loads_us[15];
    check(ok, "cpu_q8: EMA matches an independently computed Felucca-shape reference series");
}

static void test_tel_peak_window_fold(void)
{
    ag_dbg_t d; dbg_seed(&d);
    /* peak-hold doctrine (OberVave cpu_meter): the max INSTANTANEOUS load of the most recently
     * completed ~2 s window (345 halves). Window 1 carries a distinctive spike at call 200:
     * 12000 us -> q8=(12000*256)/5803=529; everything else <= 3000 us (q8<=132). */
    uint32_t i;
    for (i = 0; i < 345; i++) {
        uint32_t us = (i == 200) ? 12000u : 3000u;
        ag_tel_half(&d, us * AG_TICKS_PER_US, 0u);
    }
    int ok = d.cpu_peak_q8 == 529 && d.peak_win_n == 0 && d.peak_win_max == 0;
    /* window 2 folds its own max (13000 us -> q8=(13000*256)/5803=573 at its call 100): the
     * held peak is the LAST COMPLETED window's, not a since-boot maximum */
    for (i = 0; i < 345; i++) {
        uint32_t us = (i == 100) ? 13000u : 2000u;
        ag_tel_half(&d, us * AG_TICKS_PER_US, 0u);
    }
    ok = ok && d.cpu_peak_q8 == 573 && d.peak_win_n == 0;
    check(ok, "peak_q8: folds the max instantaneous load every 345 halves (~2 s windows)");
}

static void test_gap_anomalies(void)
{
    ag_ring_t g; ag_dbg_t d;
    ag_ring_init(&g, pool); dbg_seed(&d);
    uint32_t t = 0;
    int i;
    for (i = 0; i < 10; i++) visit(&g, &d, 0, t += AG_HALF_TICKS, i);      /* perfect cadence */
    int ok = d.gap_anomalies == 0;
    for (i = 0; i < 10; i++) {
        /* alternating +/-20 000-tick jitter around the cadence (~0.83 ms, inside the
         * AG_GAP_TOL_TICKS ~1 ms tolerance): clean, no anomalies */
        t += AG_HALF_TICKS + ((i & 1u) ? 20000u : -20000u);
        visit(&g, &d, 0, t, 100 + i);
    }
    ok = ok && d.gap_anomalies == 0;
    /* a missed half: the gap jumps a whole extra half-period -> anomaly */
    visit(&g, &d, 0, t += 2u * AG_HALF_TICKS + 1000u, 200);
    ok = ok && d.gap_anomalies == 1;
    /* a backwards stumble likewise (coalesced pendings class) */
    visit(&g, &d, 0, t - (AG_HALF_TICKS + AG_GAP_TOL_TICKS + 1u), 201);
    ok = ok && d.gap_anomalies == 2;
    check(ok, "gap instrument: cadence-exact and +-tolerance jitter clean; misses/stumbles counted");
}

/* ------------------------------------------------------------------ save gate */

static void test_silent_gate_boundary(void)
{
    ag_silent_t s;
    ag_silent_init(&s);
    ag_silent_tick(&s, 1000u, 1u);                  /* output spoke at ms 1000 */
    int ok = s.quiet_since_ms == 1000 && !s.confirmed;
    ag_silent_tick(&s, 1299u, 0u);                  /* 299 ms of true silence ... */
    ok = ok && !s.confirmed;
    ag_silent_tick(&s, 1300u, 0u);                  /* ... 300 ms confirms (boundary exact) */
    ok = ok && s.confirmed && ag_output_silent(&s);
    ag_silent_tick(&s, 1301u, 1u);                  /* one spoken ms resets the hold */
    ok = ok && !s.confirmed && s.quiet_since_ms == 1301;
    /* the engine's declared tails veto confirmation even while samples are silent */
    s.tail_busy = 1;
    uint32_t ms;
    for (ms = 1302u; ms < 2000u; ms++) ag_silent_tick(&s, ms, 0u);
    ok = ok && !s.confirmed && !ag_output_silent(&s);
    s.tail_busy = 0;
    ag_silent_tick(&s, 2300u, 0u);                  /* 300 ms after the tails cleared */
    ok = ok && s.confirmed;
    check(ok, "save gate: 300 ms hold exact at the boundary; speech and tails reset it");
}

static int tail_was_busy(void) { return 1; }

static void test_output_silent_global_contract(void)
{
    /* BEFORE the audio system exists, erases are trivially safe (boot-era saves cannot
     * interrupt sound that was never made) */
    int ok = output_silent();
    ag_audio_started = 1;
    ag_silent_init(&ag_silent_gate);
    ag_silent_feed(5000u, 1u);                      /* output spoke at ms 5000: hold restarts */
    ag_silent_feed(5299u, 0u);                      /* 299 ms of silence: not yet */
    ok = ok && !output_silent();
    ag_silent_feed(5300u, 0u);                      /* 300 ms: confirmed */
    ok = ok && output_silent();
    /* the engine-declared tail hook vetoes even inside a confirmed window */
    ag_set_tail_hook(tail_was_busy);
    ok = ok && !output_silent();
    ag_set_tail_hook(0);
    ok = ok && output_silent();
    /* lossless spoke sequencing: a spoken half between polls resets the hold (watermark
     * semantics -- ag_spoke_seq readers derive speaking from the delta) */
    ag_spoke_seq++;
    ag_silent_feed(6000u, 1u);
    ok = ok && !output_silent();
    ag_silent_feed(6300u, 0u);
    ok = ok && output_silent();
    ag_audio_started = 0;                           /* leave the TU's instance clean */
    check(ok, "output_silent(): pre-start trivial, hold-gated, tail-vetoed, spoke-reset");
}

/* ------------------------------------------------------------------ parameter plane */

static void test_slew_floor_properties(void)
{
    int32_t cur;
    uint32_t steps;
    /* the dead-zone floor: |error| < 2^shift must still move +-1, never freeze short of
     * target (the overlay dogfood measured a gain stalled 511 LSB low this way) */
    int ok = ag_slew(100, 101, 8) == 101            /* d=1, 1>>8=0 -> floor +1 */
          && ag_slew(101, 100, 8) == 100            /* mirrored: floor -1 */
          && ag_slew(500, 500, 3) == 500            /* at target: exact, idempotent */
          && ag_slew(-5, 5, 8) == -4;               /* negative direction steps -1 first */
    /* convergence: every slew reaches the target EXACTLY, monotonically, within |d|+1 steps */
    cur = 0; steps = 0;
    while (cur != 1000 && steps < 1100) { cur = ag_slew(cur, 1000, 8); steps++; }
    ok = ok && cur == 1000 && steps <= 1001;
    cur = -3000; steps = 0;
    while (cur != -32767 && steps < 40000) { cur = ag_slew(cur, -32767, 4); steps++; }
    ok = ok && cur == -32767;
    check(ok, "slew floor: dead zone always moves, lands exactly on target, never overshoots");
}

static void test_kill_fade_endpoints(void)
{
    /* hand-derived endpoints for amp=32767 over AG_KILL_FADE_FRAMES=64:
     * fl=64 -> done=0 -> 32767; fl=32 -> 32767-(32767*32)/64 = 32767-floor(16383.5)
     *        = 32767-16383 = 16384; fl=1 -> 32767-floor(32255.01)=32767-32255=512;
     * fl=0 -> 0 (exact silence, no stall) */
    int ok = ag_kill_fade_step(32767, AG_KILL_FADE_FRAMES) == 32767
          && ag_kill_fade_step(32767, 32) == 16384
          && ag_kill_fade_step(32767, 1) == 512
          && ag_kill_fade_step(32767, 0) == 0;
    /* monotone decay across the whole window, and the tiny-envelope case stays honest */
    int32_t prev_amp = 32768;
    uint32_t fl;
    for (fl = AG_KILL_FADE_FRAMES; fl > 0; fl--) {
        int32_t v = ag_kill_fade_step(32767, fl);
        ok = ok && v <= prev_amp && v >= 0;
        prev_amp = v;
    }
    ok = ok && ag_kill_fade_step(1, AG_KILL_FADE_FRAMES) == 1
         && ag_kill_fade_step(1, 1) == 1            /* integer fade holds the last LSB ... */
         && ag_kill_fade_step(1, 0) == 0;           /* ... then lands exactly on silence */
    /* INVERTED envelopes (an app whose voice level is negative) fade toward zero and never
     * cross into the wrong sign -- the clamp is toward zero, not at zero */
    prev_amp = -32767;
    for (fl = AG_KILL_FADE_FRAMES; fl > 0; fl--) {
        int32_t v = ag_kill_fade_step(-32767, fl);
        ok = ok && v >= prev_amp && v <= 0;
        prev_amp = v;
    }
    ok = ok && ag_kill_fade_step(-32767, 0) == 0;
    check(ok, "kill fade: exact endpoints, monotone, LSB-honest, sign-safe for inverted levels");
}

static void test_shed_take_consumption(void)
{
    ag_ring_t g;
    ag_ring_init(&g, pool);
    g.shed_req = 1;
    int ok = ag_shed_take(&g) == 1 && g.shed_req == 0 && ag_shed_take(&g) == 0;
    check(ok, "shed consumption: the engine takes the request once per half (take-and-clear)");
}

/* ------------------------------------------------------------------ stack high-water */

static void test_stack_hwm_scan(void)
{
    uint32_t zone[64];
    ag_stack_paint(zone, zone + 64);
    int ok = ag_stack_hwm_scan(zone, 64) == 0;              /* untouched: never entered */
    zone[60] = 1; zone[61] = 2; zone[62] = 3; zone[63] = 4; /* shallow reach: 4 words deep */
    ok = ok && ag_stack_hwm_scan(zone, 64) == 4;
    ag_stack_paint(zone, zone + 64);
    zone[31] = 0xDEADu;                                     /* mid-zone reach */
    ok = ok && ag_stack_hwm_scan(zone, 64) == 33;           /* 64 - leading run of 31 */
    ag_stack_paint(zone, zone + 64);
    zone[0] = 1;                                            /* deepest possible: saturates */
    ok = ok && ag_stack_hwm_scan(zone, 64) == 64;
    /* the fault-path sampler takes the max over BOTH painted zones (user + supervisor);
     * with the supervisor zone unset (this TU never runs fm1_cstart) it reports the user
     * zone alone -- proving the wiring the device fault handler relies on */
    uint32_t zu[64], zs[64];
    ag_stack_paint(zu, zu + 64);
    ag_stack_paint(zs, zs + 64);
    zu[54] = 7; zu[55] = 8;                                 /* 10-word deep reach */
    ag_zone_u_lo = zu; ag_zone_u_hi = zu + 64;
    ag_zone_s_lo = 0; ag_zone_s_hi = 0;                     /* unset: hi > lo false */
    ok = ok && ag_stack_hwm_sample() == 10;
    zs[60] = 9; zs[61] = 10; zs[62] = 11; zs[63] = 12;      /* supervisor 4 deep < user 10 */
    ag_zone_s_lo = zs; ag_zone_s_hi = zs + 64;
    ok = ok && ag_stack_hwm_sample() == 10;                  /* still the max */
    zu[0] = 3;                                               /* user now 64 deep */
    ok = ok && ag_stack_hwm_sample() == 64;
    ag_zone_u_lo = ag_zone_u_hi = ag_zone_s_lo = ag_zone_s_hi = 0;   /* leave clean */
    check(ok, "stack hwm: paint/scan round-trips; sampler takes the max over both zones");
}

/* ------------------------------------------------------------------ telemetry formatter */

static void test_dbg_format_roundtrip_and_bounds(void)
{
    ag_dbg_t d;
    dbg_seed(&d);
    d.boots = 7; d.halves = 123456; d.late = 42; d.max_us = 5803; d.last_us = 2900;
    d.cpu_q8 = 128; d.cpu_peak_q8 = 200; d.nested_ticks = 1000; d.gap_anomalies = 3;
    d.ring_fill_min = 2; d.shed_events = 5; d.silence_events = 1; d.p4_stops = 0;
    d.forced_erases = 0; d.stack_hwm_words = 17;
    char buf[256];
    uint32_t n = ag_dbg_format(buf, sizeof buf, &d);
    int ok = n < sizeof buf && strlen(buf) == n && buf[n] == 0
          && strstr(buf, "boots=7") && strstr(buf, "halves=123456")
          && strstr(buf, "late=42") && strstr(buf, "max_us=5803")
          && strstr(buf, "cpu_q8=128") && strstr(buf, "peak_q8=200")
          && strstr(buf, "fill_min=2") && strstr(buf, "hwm=17")
          && buf[n - 1] == '\n';
    /* truncation bounds: a too-small buffer must stop cleanly AT cap-1, never past it.
     * The canary band proves no byte escapes. NB: re-memset between subtests -- each one
     * writes into the region, and the assertions are about that subtest's writes alone. */
    char region[64];
    memset(region, 'X', sizeof region);
    uint32_t m = ag_dbg_format(region + 10, 20, &d);
    ok = ok && m < 20 && region[10 + (int)m] == 0
         && memcmp(region + 30, "XXXXXX", 6) == 0;          /* untouched past the window */
    memset(region, 'X', sizeof region);
    m = ag_dbg_format(region + 10, 1, &d);                 /* cap=1: NUL at buf[0], nothing else */
    ok = ok && m == 0 && region[10] == 0 && region[11] == 'X';
    memset(region, 'X', sizeof region);
    m = ag_dbg_format(region + 10, 0, &d);                 /* cap=0: writes nothing at all */
    ok = ok && m == 0 && region[10] == 'X';
    check(ok, "formatter: key=value round-trip; truncation stops at cap-1 with canaries intact");
}

/* ------------------------------------------------------------------ globals touched sanity
 * (the header's device-shaped statics exist in this TU too; reading them keeps -Wall quiet
 *  and proves they are reachable/private per the unity-build assumption. Pointer-valued
 *  statics are referenced, never truncated to int.) */
static volatile int ag_sink;
static void touch_globals(void)
{
    ag_sink += (int)ag_ring.w + (int)ag_ring.evictions + (int)ag_dbg.boots
             + (int)ag_silent_gate.confirmed + (int)ag_spoke_seq + (int)ag_t5_total
             + (int)ag_t5_last
#if AG_USE_MIRROR_RING
             + (int)ag_pool_buf[0]
#endif
             + (int)ag_audio_started;
    (void)&ag_zone_u_lo; (void)&ag_zone_u_hi; (void)&ag_zone_s_lo; (void)&ag_zone_s_hi;
    (void)(uintptr_t)ag_tail_hook;
}

int main(void)
{
    touch_globals();
    test_ring_init();
    test_publish_evict_and_no_raw_repeat();
    test_cursor_wraparound();
    test_ladder_single_late_bridges();
    test_ladder_p2_threshold();
    test_ladder_p3_entry_and_recovery();
    test_ladder_p4_terminal_and_reset();
    test_forced_overrun_shadow_model();
    test_tel_late_single_increment();
    test_tel_half_deadline_vs_load();
    test_tel_cpu_q8_reference_series();
    test_tel_peak_window_fold();
    test_gap_anomalies();
    test_silent_gate_boundary();
    test_output_silent_global_contract();
    test_slew_floor_properties();
    test_kill_fade_endpoints();
    test_shed_take_consumption();
    test_stack_hwm_scan();
    test_dbg_format_roundtrip_and_bounds();
    printf(fails ? "audio_guarantee: FAILED (%d)\n" : "audio_guarantee: all ok\n", fails);
    return fails != 0;
}
