/* SPDX-License-Identifier: GPL-3.0-only */
/* Audio Guarantee Phase 1 spine (AUDIO-GUARANTEE-SPEC.md §2 Phase 1): the render-ahead mirror
 * ring layered inside the platform's DMA ping-pong, the declared P1-P4 underrun ladder, deadline
 * telemetry, the tail-aware silent-moment save gate, and the click-free parameter-plane helpers.
 *
 * Pure logic: no registers, no HAL, no timing source of its own. The caller (platform.c on the
 * device; tests/audio_guarantee on a computer) feeds it rendered buffers and tick deltas, so
 * every rule here is unit-testable on the host, and the ring is device-path-only by design:
 * tests/host.c's debt clock keeps calling app_audio() directly, so host renders stay
 * byte-invariant (spec AC-4).
 *
 * Topology (spec §2 Phase 1a, decision D1; S §7.1 options B+C over the A substrate): the
 * hardware's two SRAM halves stay the DMA substrate (ALNK0 physically loops them, S §8.1 fact
 * 1). The ISR renders into a RING SLOT -- zeroed Q15, AG_HALF_FRAMES frames, pointer valid for
 * the call only, exactly the app_audio() contract docs/API.md and tests/host.c already assume --
 * then copies slot -> free DMA half and runs master/clip/tap/scale on the DMA side as before.
 * The app never learns the ring exists: signature, buffer format, call cadence and host-mode
 * behavior are untouched.
 *
 * ---- what "fill" means here (operationalization, flagged for EXP-1) ----
 * The spec mandates same-visit copy ("nominal speaker latency is unchanged") AND watermark
 * triggers on ring fill (P2 at fill < 3, P3 at fill == 0). A queue of UNSERVED halves cannot
 * both exist and keep latency unchanged (serving fresh audio marks every rendered half served;
 * a reserve of served halves would be replayed audio on bridge -- the raw-repeat exclusion).
 * So `fill` is implemented as the ring's rolling ON-TIME HEALTH: a sliding window of the last
 * AG_RING_K half verdicts (1 = rendered within the crystal-derived budget, 0 = late), and
 * fill = popcount(window). It rises when renders are on time, drains under sustained lateness,
 * and drives the P2/P3 triggers exactly at the spec'd thresholds. Every served half is always
 * either the freshly rendered one (bridge: late audio still goes out -- it is the only unserved
 * audio, and withholding it would desync the timeline) or explicitly-faded silence (P3). The
 * ladder has NO code path that replays old audio or silently skips a block: raw repeat and raw
 * drop are excluded by construction (spec §2 Phase 1b, decision D5). EXP-1 device data may
 * recalibrate the window; the structure stands.
 *
 * Underrun policy (spec §2 Phase 1b, normative):
 *   P1  ring healthy                 normal render-and-copy           (nothing audible changes)
 *   P2  fill < AG_LOW_WATERMARK     shed_req raised: engines fade ONE voice out over
 *                                   AG_KILL_BLOCKS blocks (~1.5 ms, no click on a bass); one
 *                                   more per half while it lasts. A single late half sheds
 *                                   NOTHING (USB burst / flash-write transient).
 *   P3  fill == 0                   silence-while-free: zeros written into the FREE DMA half
 *                                   before ack (sanctioned overload response, S §7.2 item 5;
 *                                   never zero an active half from foreign context), with a
 *                                   faded re-entry ramp >= AG_REENTRY_RAMP_FRAMES (>= 2 ms)
 *                                   when the ring refills. Counters record the event honestly
 *                                   (detector interop: the ramp keeps legitimate dips out of
 *                                   the GAP blocking class, spec §2 Phase 1b).
 *   P4  starvation past AG_P4_STARVATION_MS   musical stop: all fades complete (shed_req stays
 *                                   raised so engines finish fading), state exported in
 *                                   telemetry, served halves go silent. NOT a watchdog reset;
 *                                   the 8 s backstop is unchanged. Terminal for the session:
 *                                   only ag_ring_reset() (audio-path restart) clears it.
 *
 * Telemetry (spec §2 Phase 1c, decision D4): the Felucca/SLOOP felucca_dbg field shape (halves,
 * max_us, late, nested-tick accounting, cpu_q8 EMA + ~2 s peak-hold) extended with the ring
 * fields (ring_fill_min, shed_events, silence_events, gap_anomalies). On the device it lives in
 * .noinit (survives resets/UBOOT for post-mortem; the `ag_dbg` symbol's address is in
 * build/layout.json -- read it with a debugger/probe, or wait for the Phase-2 SysEx 73/78
 * read-clear export over the existing USB transport). Host builds exercise the same logic
 * through tests/audio_guarantee/ring_test.c; ag_dbg_format() below is the integer-only kv
 * emitter a future console/menu/fault hook calls. All deadline math uses the crystal-derived
 * figures (spec DISC-3): a 256-frame half is 256*544 = 139264 ticks = 5802.7 us at 24 MHz
 * -- not the prose "5.8 ms", and not OberVave's shipped 5805 us rounding (normalized here,
 * per DISC-3).
 */
#ifndef AUDIO_GUARANTEE_H
#define AUDIO_GUARANTEE_H

#include <stdint.h>
#include "ag_resident.h"      /* AG_RESIDENT: inert in host builds; the marks below bind on
                                 device builds only (-DAG_RESIDE=1 from tools/build.py) */

/* ---- geometry (spec §2 Phase 1a table; starting values [D]/proposal, tuned by EXP-1, never
 * presented as measured) ---- */
#define AG_HALF_FRAMES   256u                    /* the platform's half; usb.c couples its band to 256 */
#define AG_HALF_WORDS    (AG_HALF_FRAMES * 2u)   /* L R interleaved int32, Q15 */
#define AG_RING_K        6u                      /* halves in the ring: 12 KB of the 336 KB pool (DISC-1 corrected) */
#define AG_LOW_WATERMARK 3u                      /* P2 trigger: fill < 3 leaves >= 2 halves (~11.6 ms) of runway */
#define AG_KILL_BLOCKS   2u                      /* voice-kill fade length (~1.5 ms at 32-frame blocks: no click on a bass) */
#define AG_KILL_FADE_FRAMES (AG_KILL_BLOCKS * 32u)   /* the same fade expressed in frames (64) */
#define AG_REENTRY_RAMP_FRAMES 128u              /* P3 faded re-entry: >= 2 ms (128 frames = 2.9 ms at 44.1 kHz) */
#define AG_P4_STARVATION_MS 500u                 /* P4 bound [E proposal; owner reaffirmed the default] */

/* crystal-derived deadline figures (spec DISC-3; S §8.1 fact 2: 544 ticks a frame @ 24 MHz) */
#define AG_TICKS_PER_FRAME 544u
#define AG_HALF_TICKS   (AG_HALF_FRAMES * AG_TICKS_PER_FRAME)      /* 139264 ticks = 5802.7 us */
#define AG_TICKS_PER_US 24u
#define AG_HALF_US      ((AG_HALF_TICKS + AG_TICKS_PER_US / 2u) / AG_TICKS_PER_US)  /* 5803 us */
#define AG_SHED_PCT     85u                        /* the field-tested shed threshold (S §6.5) */
#define AG_GAP_TOL_TICKS 24000u                    /* ~1 ms: inter-render gap tolerance before it counts as an anomaly */

/* ---- serve verdicts (what the DMA half receives this visit) ---- */
enum { AG_SERVE_FRESH = 1,        /* copy the freshly rendered slot (P1/P2, and late halves that
                                     still hold ring health: the bridge) */
       AG_SERVE_SILENCE = 3 };    /* P3/P4: zeros into the free half before ack (faded re-entry
                                     arms for the next fresh serve) */

/* ---- ring state (owned by the caller; cursors monotonic uint32, masked on access) ----
 * uint32, NOT uint64: a 64-bit cursor turns `w % AG_RING_K` into a 64-bit reciprocal-multiply
 * expansion, and the mul64 erratum class (S §4.4) is exactly 64-bit products sitting near 16-bit
 * accesses -- the tools/mul64_audit.py gate caught one inlined into the XIP ISR at a 6-wide
 * modulo. 32-bit cursors wrap after ~4.29e9 halves (~7900 years at 172 halves/s), and every
 * difference taken here is bounded by AG_RING_K, so wraparound-safe modular arithmetic is
 * unchanged. One less 64-bit op in the hot path, for free. */
typedef struct {
    int32_t *slots[AG_RING_K];     /* K rendered-half buffers (AG_HALF_WORDS each), caller-allocated */
    uint32_t w, r;                 /* write / read cursors over the mirror history */
    uint32_t evictions;            /* mirrors dropped at capacity (history, never served audio) */
    uint32_t health;               /* sliding window of the last AG_RING_K verdicts: bit k = half
                                      (visits-ago) k was ON TIME (1) or LATE (0); bit 0 = newest */
    uint32_t visits;               /* halves seen since init/reset */
    uint32_t last_t0;              /* TIMER4 ticks at the last visit start (gap tracking input) */
    uint32_t reentry_left;         /* frames of faded re-entry ramp still to apply (0 = fully in) */
    uint8_t  shed_req;             /* P2: raised by the ladder, cleared by the engine each half */
    uint8_t  silenced;             /* inside a silence-while-free stretch (re-entry ramp armed) */
    uint32_t starve_ms;            /* consecutive P3 milliseconds, for the P4 bound */
    uint8_t  stopped;              /* P4 reached: musical stop exported; terminal until reset */
    /* serve-source counters (the E1 accounting equality's operands, spec §Phase 2) */
    uint32_t served_fresh;         /* halves served from a fresh render (incl. late bridges) */
    uint32_t served_silent;        /* halves served as sanctioned silence */
    uint32_t late_halves;          /* verdicts that blew the crystal-derived budget */
    uint32_t absorbed;             /* late halves that were STILL served fresh, no escalation
                                      (the bridge doing its job). E1-direction accounting:
                                      late_halves == absorbed + shed-escalated + silenced
                                      (the Phase-2 check_late_accounting.py refines this into
                                      the released equality; the operands live here). */
} ag_ring_t;

/* ---- telemetry (Felucca field list + ring extensions, spec §2 Phase 1c) ---- */
typedef struct {
    uint32_t magic;                /* AG_DBG_MAGIC once initialised (.noinit keeps it across resets) */
    uint32_t boots;                /* power-ons seen */
    volatile uint32_t in_audio;    /* TIMER5 reads it to decide what may nest in the render */
    uint32_t halves;               /* halves served */
    uint32_t late;                 /* deadline misses: BOTH instruments feed this counter (see
                                      ag_tel_late_check / ag_tel_half); imperfect by construction
                                      -- pending bits coalesce, so a miss can hide; docs say so */
    uint32_t max_us;               /* peak render us, DEADLINE figure (render + nested TIMER5) */
    uint32_t last_us;              /* last half's load us (render alone, nested subtracted) */
    uint32_t cpu_q8;               /* EMA load, Q8 of the half budget, Felucca 15/16 shape over
                                      ~93 ms windows (16 halves; S §5.4.1) */
    uint32_t cpu_peak_q8;          /* peak-hold: the max instantaneous load of the most recently
                                      completed ~2 s window (OberVave cpu_meter doctrine: one
                                      slow half between fast ones is what a crackle on a
                                      note-on would be) */
    uint32_t peak_win_n;           /* halves in the current peak window */
    uint32_t peak_win_max;         /* max instantaneous q8 seen in the current window */
    uint32_t nested_ticks;         /* TIMER4 ticks TIMER5 spent nested in the last render */
    uint32_t gap_anomalies;        /* inter-render gaps that were not a whole number of halves
                                      (within tolerance): coalesced pendings / missed halves */
    /* ring extensions (spec §2 Phase 1c) */
    uint32_t ring_fill_min;        /* lowest rolling fill since boot */
    uint32_t shed_events;          /* P2 sheds raised */
    uint32_t silence_events;       /* P3 silence-while-free stretches entered */
    uint32_t p4_stops;             /* P4 exports (pulses while the stop persists) */
    uint32_t forced_erases;        /* erase/save paths that proceeded past the gate's bound */
    uint32_t stack_hwm_words;      /* deepest stack reach below the boot-painted floor, in words
                                      (estimate; see ag_stack_hwm_scan's caveats) */
    uint32_t audio_clk;            /* audio PLL CON0 as found at boot (0 = never probed): a
                                      non-stock value here means refuse-to-start fired (T1.6) */
} ag_dbg_t;

#define AG_DBG_MAGIC 0x41474431u  /* "AGD1" */

static int ag_popcount32(uint32_t x)
{
    int n = 0;
    while (x) { x &= x - 1u; n++; }
    return n;
}

/* ---- ring mechanics ---- */
static void ag_ring_init(ag_ring_t *g, int32_t *pool)
{
    uint32_t k;
    for (k = 0; k < AG_RING_K; k++)
        g->slots[k] = pool ? (pool + k * AG_HALF_WORDS) : 0;
    g->w = g->r = 0;
    g->evictions = 0;
    g->health = (1u << AG_RING_K) - 1u;         /* assume healthy until verdicts say otherwise:
                                                    boot transients must not shed */
    g->visits = 0;
    g->last_t0 = 0;
    g->reentry_left = 0;
    g->shed_req = 0;
    g->silenced = 0;
    g->starve_ms = 0;
    g->stopped = 0;
    g->served_fresh = g->served_silent = g->late_halves = g->absorbed = 0;
}

/* restart the ring (audio-path re-init): clears the P4 pause state and the starvation
 * clock; the mirror cursors keep their continuity; telemetry is the caller's to keep or clear */
static void ag_ring_reset(ag_ring_t *g)
{
    g->health = (1u << AG_RING_K) - 1u;          /* assume healthy until verdicts say otherwise */
    g->reentry_left = 0;
    g->shed_req = 0;
    g->silenced = 0;
    g->starve_ms = 0;
    g->stopped = 0;
}

/* the slot the renderer must write this half (NULL in zero-copy direct-to-DMA mode:
 * caller renders straight into the free DMA half) */
static int32_t *ag_ring_render_slot(const ag_ring_t *g) { return g->slots[g->w % AG_RING_K]; }

/* publish one freshly rendered half into the mirror history; the slot may be evicted at
 * capacity (history only -- served audio never depends on the mirrors surviving) */
static void ag_ring_publish(ag_ring_t *g)
{
    if (g->w - g->r >= AG_RING_K) {              /* history at capacity: drop the oldest mirror */
        g->r++;
        g->evictions++;
    }
    g->w++;
}

/* the slot the DMA half must be fed this half (NULL in zero-copy direct-to-DMA mode) */
static const int32_t *ag_ring_serve_src(const ag_ring_t *g) { return g->slots[(g->w - 1u) % AG_RING_K]; }

/* P3/P4 shaping: apply the armed faded re-entry ramp to a half on the DMA side (frames,
 * L/R interleaved). The app never sees it. Called on a fresh serve while reentry_left != 0.
 * Continuation-safe: the gain factor rides the ABSOLUTE ramp position, so a ramp spanning
 * several halves never re-mutes its first frame (that restart would BE the dip-click). */
static void ag_ring_reentry_apply(ag_ring_t *g, int32_t *half)
{
    uint32_t n = g->reentry_left, i, m, total = AG_REENTRY_RAMP_FRAMES, base;
    int32_t f;
    if (!n)
        return;
    if (n > total)                                /* defensive: the ladder arms exactly total;
                                                      a longer manual arm is clamped, never
                                                      re-descended (that would BE a click) */
        n = total;
    base = total - n;                             /* frames already ramped before this half */
    m = n < AG_HALF_FRAMES ? n : AG_HALF_FRAMES;
    for (i = 0; i < m; i++) {
        uint32_t idx = base + i;
        f = idx >= total ? 32767 : (int32_t)((32767u * idx) / total);   /* frame 0 muted: clean
                                     continuity from silence; the tail settles at unity */
        half[2u * i] = (half[2u * i] * f) >> 15;
        half[2u * i + 1u] = (half[2u * i + 1u] * f) >> 15;
    }
    g->reentry_left = n > m ? n - m : 0;
}

/* ---- the P1-P4 ladder (spec §2 Phase 1b). One call per served half, AFTER the render and its
 * deadline verdict, BEFORE the copy decision. `over_budget` = this half took longer than the
 * crystal-derived budget (the deadline instrument; ag_tel_half counts the same verdicts into
 * telemetry `late`). `t0` = this visit's start ticks (gap tracking). Updates the health window,
 * shed_req, re-entry arming, the starvation clock, the P4 export and the serve counters;
 * returns AG_SERVE_FRESH or AG_SERVE_SILENCE. */
static uint32_t ag_visit_end(ag_ring_t *g, ag_dbg_t *d, uint32_t over_budget, uint32_t t0)
{
    uint32_t fill, gap;
    int32_t dd;
    /* publish the mirror + fold the verdict into the health window */
    ag_ring_publish(g);
    g->health = (g->health << 1) | (over_budget ? 0u : 1u);
    g->health &= (1u << AG_RING_K) - 1u;
    g->visits++;
    if (over_budget)
        g->late_halves++;
    /* instrument (ii)-adjacent: the gap between renders should be a whole number of halves
     * (within tolerance); anything else is a coalesced pending or a missed half */
    gap = g->visits > 1u ? t0 - g->last_t0 : AG_HALF_TICKS;
    g->last_t0 = t0;
    if (g->visits > 1u) {
        dd = (int32_t)(gap - AG_HALF_TICKS);
        if (dd > (int32_t)AG_GAP_TOL_TICKS || dd < -(int32_t)AG_GAP_TOL_TICKS)
            d->gap_anomalies++;
    }
    fill = (uint32_t)ag_popcount32(g->health);
    if (fill < d->ring_fill_min)                  /* plain min: 0 is a REAL reading (full
                                                     starvation), not a sentinel -- the cold-boot
                                                     seed lives in ag_dbg_boot */
        d->ring_fill_min = fill;

    /* P4: sustained starvation pauses audio silently until rendering returns on time.
     * On a live instrument, never latch permanently dead: an on-time half clears P4 and
     * fades back in smoothly via reentry_left. */
    if (g->stopped) {
        if (!over_budget) {
            g->stopped = 0;
            g->silenced = 0;
            g->starve_ms = 0;
            if (!g->reentry_left)
                g->reentry_left = AG_REENTRY_RAMP_FRAMES;
        } else {
            d->p4_stops++;                       /* exported every half the pause persists */
            g->shed_req = 1;                     /* engines keep completing their fades */
            g->served_silent++;
            return AG_SERVE_SILENCE;
        }
    }
    if (g->starve_ms >= AG_P4_STARVATION_MS && over_budget) {
        g->stopped = 1;                          /* musical pause: NOT a watchdog reset */
        d->p4_stops++;
        g->shed_req = 1;
        g->served_silent++;
        return AG_SERVE_SILENCE;
    }
    /* P3: the window shows six straight lates AND this half is late: silence-while-free.
     * Zeros go into the FREE half the caller owns, before ack. */
    if (fill == 0 && over_budget) {
        if (!g->silenced) {
            g->silenced = 1;
            d->silence_events++;
            g->reentry_left = AG_REENTRY_RAMP_FRAMES;   /* armed: faded re-entry on refill */
        }
        g->starve_ms += AG_HALF_US / 1000u;      /* ~5 ms of starvation per silent half */
        if (g->starve_ms >= AG_P4_STARVATION_MS) {
            g->stopped = 1;
            d->p4_stops++;
        }
        g->served_silent++;
        return AG_SERVE_SILENCE;
    }
    /* recovered (or healthy): re-entry ramp rides the next fresh serve */
    if (g->silenced) {
        g->silenced = 0;
        g->starve_ms = 0;
    }
    /* P2: low health sheds ONE voice per half while it lasts -- a single late half sheds
     * nothing (fill stays >= 3 with one late in a window of six) */
    if (fill < AG_LOW_WATERMARK) {
        g->shed_req = 1;
        d->shed_events++;
    }
    g->served_fresh++;
    if (over_budget && fill >= AG_LOW_WATERMARK)
        g->absorbed++;                /* bridged: late but served fresh, no escalation */
    return AG_SERVE_FRESH;
}

/* ---- telemetry helpers (spec §2 Phase 1c: both accounting instruments, S §7.2) ---- */

/* ONE increment per late half, both instruments OR-ed in -- counting each instrument separately
 * would double-report a half that trips both. Instrument (i): the free-half snapshot re-check
 * (`snapshot_moved` = fm1_audio_free_half() differs from the ISR-entry snapshot). IMPERFECT by
 * construction: pending bits coalesce, so a miss can hide -- docs/API.md says so (S §3.1).
 * Instrument (ii): the TIMER4 tick delta against 544*frames -- the PROVING method BOARD_IO
 * demands (`all_ticks > AG_HALF_TICKS`, crystal-derived, DISC-3). */
static void ag_tel_late(ag_dbg_t *d, int snapshot_moved, uint32_t all_ticks)
{
    if (snapshot_moved || all_ticks > AG_HALF_TICKS)
        d->late++;
}

/* load accounting for one served half. `all_ticks` = whole visit (render + nested TIMER5);
 * `nested_ticks` = what TIMER5 reported it spent inside. The DEADLINE figure (max_us) does NOT
 * subtract the nested time -- the deadline saw everything (Felucca t5_nested pattern); the LOAD
 * figure (last_us, cpu_q8) does. cpu_q8 is Felucca's 15/16 EMA (~93 ms windows, 16 halves at
 * 172 halves/s; S §5.4.1). cpu_peak_q8 peak-holds the max instantaneous load of the most
 * recently completed ~2 s window (345 halves; OberVave cpu_meter doctrine: one slow half between
 * fast ones is what a crackle on a note-on would be). */
static void ag_tel_half(ag_dbg_t *d, uint32_t all_ticks, uint32_t nested_ticks)
{
    uint32_t us_all = all_ticks / AG_TICKS_PER_US;
    /* saturated subtraction: a stray TIMER5 attribution landing between the audio ISR's last
     * tick read and this delta could otherwise underflow (all - nested) and spike the load
     * figures. The DEADLINE figure (max_us) keeps the raw span either way -- it saw everything. */
    uint32_t us_load = all_ticks > nested_ticks ? (all_ticks - nested_ticks) / AG_TICKS_PER_US : 0u;
    uint32_t q8 = (us_load * 256u) / AG_HALF_US;         /* Q8 of the crystal-derived half budget */
    d->halves++;
    d->last_us = us_load;
    d->nested_ticks = nested_ticks;
    if (us_all > d->max_us)
        d->max_us = us_all;
    d->cpu_q8 = (d->cpu_q8 * 15u + q8) / 16u;            /* Felucca's EMA shape, verbatim */
    if (q8 > d->peak_win_max)
        d->peak_win_max = q8;
    if (++d->peak_win_n >= 345u) {                       /* fold the ~2 s window */
        d->peak_win_n = 0;
        d->cpu_peak_q8 = d->peak_win_max;
        d->peak_win_max = 0;
    }
}

/* ---- the tail-aware silent-moment save gate (spec §2 Phase 1d, obervave 3.7 lineage) ----
 * output_silent() returns true ONLY when (a) the app declares its output silent INCLUDING FX
 * tails and releases -- the reference engine's quiet() inspects voice gate/amp only and is the
 * documented anti-pattern (obervave#18: a save fell into a reverb tail or between two short
 * notes; zvenson's cure = wait until the output has REALLY been silent) -- and (b) ~300 ms of
 * CONTINUOUS true silence have passed, measured on the rendered output, not on voices. The
 * platform wires (a) to an engine-declared hook (AUDIO_TAIL_BUSY(), default 0) and (b) to the
 * served-output view; every erase/save path routes through it ("erase waits for STOP while
 * playing", SLOOP3 3.4.3 doctrine, codified in docs/APPS-INTERFACE.md). Sector-at-a-time erases
 * only (h1 #58/#64 cure). */
#define AG_SILENT_HOLD_MS 300u

typedef struct {
    uint32_t quiet_since_ms;         /* fm1_ms when the output last spoke */
    uint8_t  tail_busy;              /* app-declared FX tail / release activity (engine hook) */
    uint8_t  confirmed;              /* the 300 ms hold has elapsed since quiet_since_ms */
} ag_silent_t;

static void ag_silent_init(ag_silent_t *s) { s->quiet_since_ms = 0; s->tail_busy = 0; s->confirmed = 0; }

/* feed one main-loop ms tick: `speaking` = the rendered output was NOT silent this ms (any
 * non-zero sample served -- output truth, post-master -- or the app's tail hook is busy) */
static void ag_silent_tick(ag_silent_t *s, uint32_t fm1_ms, uint32_t speaking)
{
    if (speaking || s->tail_busy) {
        s->quiet_since_ms = fm1_ms;
        s->confirmed = 0;
        return;
    }
    if (!s->confirmed && fm1_ms - s->quiet_since_ms >= AG_SILENT_HOLD_MS)
        s->confirmed = 1;
}

/* the gate itself: true only inside a confirmed ~300 ms true-silence window */
static int ag_output_silent(const ag_silent_t *s) { return s->confirmed && !s->tail_busy; }

/* ---- the click-free parameter plane (spec §2 Phase 1e, G4) ----
 * Master gain glides PER SAMPLE across the half (obervave 3.7 port, firmware/src/master_gain.h
 * lineage, GPL-3.0 attribution carried): a knob turned while a note sounds must not step the
 * level every 5.8 ms. Voice kills fade over AG_KILL_BLOCKS blocks; algorithm / coefficient swaps
 * crossfade. Instantaneous swaps of ISR-visible state are a contract violation (the C5 rule in
 * docs/APPS-INTERFACE.md). */

/* one glide step toward a target with the minimum-step floor: integer slews stall in a dead
 * zone (|error| < 2^S truncates to zero and freezes short of target -- measured in the overlay
 * dogfood: a gain stalled 511 LSB low and knobs settled one detent off). Every slew site in
 * the platform uses this shape. */
static int32_t ag_slew(int32_t cur, int32_t target, uint32_t shift)
{
    int32_t d = target - cur;
    int32_t step;
    if (!d)
        return target;
    step = d >> shift;
    if (!step)
        step = d < 0 ? -1 : 1;                          /* the floor: never stall short of target */
    return cur + step;
}

/* the voice-kill fade helper (Felucca/SLOOP voice.c pattern): engines with a voice list use
 * this in their shed handler -- fade ONE voice's contribution to zero over AG_KILL_FADE_FRAMES
 * (~1.5 ms: no click on a bass), one voice per shed_req per half. Victim choice stays the
 * engine's: quietest releasing voice first, else oldest held, protecting each part's lowest
 * POLY note and MONO/LEGATO/UNISON leads (Felucca audio.c:61-110 pattern, S §5.4.3/§5.4.8).
 * `amp` is the voice's level now; `frames_left` counts down from AG_KILL_FADE_FRAMES.
 * 32-bit by construction: levels are Q15 (|amp| <= 32767) and done <= 64, so the product
 * fits int32 exactly and the /64 is a shift -- no 64-bit intermediate for the mul64 erratum
 * audit (S §4.4) to flag in resident code. */
AG_RESIDENT static int32_t ag_kill_fade_step(int32_t amp_at_kill, uint32_t frames_left)
{
    /* linear fade to zero over the kill window; the floor keeps the last steps moving */
    uint32_t done = AG_KILL_FADE_FRAMES - frames_left;
    int32_t v;
    if (frames_left == 0)
        return 0;
    v = amp_at_kill - (amp_at_kill * (int32_t)done) / (int32_t)AG_KILL_FADE_FRAMES;
    /* clamp TOWARD zero, whichever sign the envelope carries (an app's voice level may be
     * inverted): crossing past silence is the click this helper exists to remove */
    return amp_at_kill >= 0 ? (v < 0 ? 0 : v) : (v > 0 ? 0 : v);
}

/* ---- single-instance state (the unity-build assumption, documented) ----
 * This repository compiles as ONE translation unit per image: dinghy.c includes platform.c,
 * which includes usb.c / libc.c / lcd.c / gfx.c / store.h / ota.c / recovery.c and the kit
 * headers. Header-scope statics therefore exist ONCE per image on the device, and every host
 * test binary gets its own private copies (isolation for free). The device instances ride
 * .pool (ring slots -- 12 KiB, zeroed by fm1_cstart's pool sweep; DISC-1 corrected figure)
 * and .noinit (telemetry -- survives resets and UBOOT entry for post-mortem; read it with a
 * debugger/probe at the `ag_dbg` address from build/layout.json -- the Phase-2 SysEx 73/78
 * read-clear export over USB is the cable-side target). Host builds carry the section attributes as
 * inert custom sections. */
#define AG_NOINIT_SECTION __attribute__((section(".noinit")))

#ifndef AG_USE_MIRROR_RING
#define AG_USE_MIRROR_RING 0                     /* default off: direct-to-DMA saves 12 KiB .pool + 2 KiB ISR copy */
#endif
#if AG_USE_MIRROR_RING
static int32_t ag_pool_buf[AG_RING_K * AG_HALF_WORDS]
    __attribute__((section(".pool"), aligned(4)));
#endif
static ag_ring_t ag_ring;
static ag_dbg_t ag_dbg AG_NOINIT_SECTION;
static ag_silent_t ag_silent_gate;
static volatile uint8_t ag_audio_started;      /* set by fm1_cstart once the audio ISR is live */
static int (*ag_tail_hook)(void);              /* engine-declared FX-tail/release busyness; NULL = none declared */
static void ag_set_tail_hook(int (*fn)(void)) { ag_tail_hook = fn; }   /* the clean app-facing registration API */
/* Output truth for the save gate, losslessly: the ISR bumps the monotonic sequence on every
 * served half that was NOT silent; each reader (the main-loop poll, the erase-gate waiter)
 * keeps its own "last seen" watermark and derives speaking = (seq != last_seen). A spoken
 * half can never be missed between polls -- no clear-then-read race, 32-bit atomic reads
 * (RULES.md:38). The 300 ms hold integrates on top of this. */
static volatile uint32_t ag_spoke_seq;

/* TIMER5 nested-tick accounting (Felucca t5_nested pattern, S §5.4.2): TIMER5 adds its own
 * duration whenever it fires inside a render window; the audio ISR takes DIFFERENCES of the
 * monotonic total (never clears it), so a nested visit landing between read and bookkeeping
 * cannot be lost -- only attributed to the neighbouring half. The DEADLINE figure (max_us)
 * uses the raw visit span; the LOAD figures (last_us, cpu_q8) subtract the nested time. */
static volatile uint32_t ag_t5_total, ag_t5_last;
static uint32_t ag_t5_delta(void)
{
    uint32_t d = ag_t5_total - ag_t5_last;
    ag_t5_last = ag_t5_total;
    return d;
}

/* telemetry boot/magic semantics (the Felucca felucca_dbg precedent): a valid magic means the
 * block survived a warm reset -- keep the counters and count the reset; a stale or absent
 * magic means cold power-on -- start fresh. Called by fm1_cstart before anything feeds it. */
static void ag_dbg_boot(ag_dbg_t *d)
{
    if (d->magic != AG_DBG_MAGIC) {
        uint32_t *w = (uint32_t *)d, n = sizeof(ag_dbg_t) / 4u;
        while (n--)
            *w++ = 0;
        d->magic = AG_DBG_MAGIC;
        d->boots = 1;
        d->ring_fill_min = AG_RING_K;            /* seed = fullest possible window: ag_visit_end
                                                    takes a plain min from here on, so a real 0
                                                    (P3 starvation) is kept, never re-seeded */
    } else {
        d->boots++;                              /* warm reset: counters (and ring_fill_min)
                                                    survive -- Felucca felucca_dbg precedent */
    }
}
static void ag_audio_boot(void)                /* fm1_cstart: instances live before the ISR can fire */
{
#if AG_USE_MIRROR_RING
    ag_ring_init(&ag_ring, ag_pool_buf);
#else
    ag_ring_init(&ag_ring, 0);
#endif
    ag_silent_init(&ag_silent_gate);
    ag_dbg_boot(&ag_dbg);
}

/* the save-service primitive (spec §2 P1d, AC-7): true only inside a confirmed ~300 ms
 * true-silence window, with the engine's declared tails honoured, and trivially true BEFORE
 * the audio system exists (boot-era erases cannot interrupt sound that was never made).
 * Kits and apps call THIS -- never the raw gate. */
#ifndef AUDIO_TAIL_BUSY
#define AUDIO_TAIL_BUSY() (ag_tail_hook ? ag_tail_hook() : 0)
#endif
static int output_silent(void)
{
    return !ag_audio_started || (ag_output_silent(&ag_silent_gate) && !AUDIO_TAIL_BUSY());
}
/* one feed of the gate: `speaking` = the rendered output was NOT silent this window (the
 * caller ORs in the served-output sequence delta and the tail hook). Platform polls this
 * every millisecond; the erase-gate waiter feeds it too while blocking. */
static void ag_silent_feed(uint32_t now_ms, uint32_t speaking)
{
    ag_silent_tick(&ag_silent_gate, now_ms, speaking);
}

/* bounded wait for a silent moment before an erase/save (C4 routing): 1 = silence reached,
 * 0 = the bound expired -- the caller PROCEEDS and the event is counted (ag_dbg.forced_erases),
 * so a stuck engine can never brick an update. The bound is a proposal [E], owner-tunable. */
#define AG_SAVE_WAIT_MS 2000u

/* did anything sound? (OR-fold of the served half; the scale <<7 preserves zero-ness, so
 * this may run before or after it -- platform.c folds it on the post-master half) */
static uint32_t ag_half_spoke(const int32_t *half, uint32_t words)
{
    uint32_t acc = 0, i;
    for (i = 0; i < words; i++)
        acc |= (uint32_t)half[i];
    return acc != 0;
}

/* P2 consumption side (spec §2 P1b): the engine takes the request at the top of its render
 * and fades ONE voice out over AG_KILL_FADE_FRAMES; 0 means the ladder is healthy. While P4
 * holds, the ladder re-raises every half so engines finish their fades (musical stop). */
AG_RESIDENT static uint8_t ag_shed_take(ag_ring_t *g)
{
    uint8_t r = g->shed_req;
    g->shed_req = 0;
    return r;
}

/* ---- guarded ISR profiler (keremimo/melodee audio_profile.h lineage; overseer course-
 * correction 2026-12-23, learn-from-13 study §1.7). Melodee ships 30+ named spans, a 64-bin
 * x 64 us histogram, peak-held maxima, and the AUDIO_LAB_GUARDED doctrine: diagnostics are
 * COMPILED OUT of production builds ("Production builds contain neither this flag nor the
 * diagnostic commands" [H melodee audio_profile.h:8-59]). We adopt the doctrine and the
 * shape, scaled to SubCore's path:
 *   AG_AUDIO_PROFILE=0 (DEFAULT): every macro below expands to nothing -- ZERO bytes, ZERO
 *     ISR cycles in production. The SPEC-MANDATED counters above stay UNCONDITIONAL: AC-5
 *     puts a `late=0`-class CI gate over the stressed matrix (spec §Phase 2), so guard-everything
 *     telemetry would fail the acceptance criteria -- SPEC WINS over melodee here; the deviation
 *     is flagged in the PR.
 *   AG_AUDIO_PROFILE=1 (lab builds, DINGHY_DEFS=-DAG_AUDIO_PROFILE=1): 7 named spans +
 *     histogram + overflow/peak live in .noinit; measured cost on the fm1/pro build:
 *     .noinit grows 156 -> 496 B = 340 B = 0.33 % of the 96 KiB RAM envelope [H -- objdump
 *     section delta from a real build, not a bench figure; the pre-build estimate was ~360 B [D]].
 *     The lab guard marks who may drain them; diagnostic COMMANDS are a Phase-2 surface whose
 *     recommended target is ChoralRoot's read-clear worst-case export over the EXISTING transport
 *     (SysEx cmd 73 DEBUG counters / 78 PEAK audio maxima, con_kv style -- learn-from-13 study
 *     §1.9 + adoption row 4), not a new protocol. Until then the device export is the .noinit
 *     block read out with a debugger/probe (address in build/layout.json) and
 *     ag_dbg_format() below.
 * Integer-only; no division in the ISR beyond a constant-factor bin index; no allocation,
 * no sorting (melodee's discipline, carried verbatim). */
#ifndef AG_AUDIO_PROFILE
#define AG_AUDIO_PROFILE 0
#endif
#ifndef AG_TICKS_REF                          /* the platform injects fm1_ticks(); host tests
                                                 leave the safe default (the profiler is off there) */
#define AG_TICKS_REF() 0u
#endif
#if AG_AUDIO_PROFILE
enum { AG_SP_VISIT, AG_SP_RENDER, AG_SP_MASTER, AG_SP_COPY, AG_SP_SILENCE, AG_SP_UAC_TAP,
       AG_SP_T5_NEST, AG_SP_COUNT };
typedef struct { uint32_t ticks, calls, max_ticks; } ag_span_t;
static ag_span_t ag_profile[AG_SP_COUNT] AG_NOINIT_SECTION;
#define AG_HIST_BINS 64u
#define AG_HIST_TICKS 1536u                   /* 64 us at 24 MHz (melodee AP_HIST_TICKS, same crystal) */
static uint32_t ag_hist[AG_HIST_BINS] AG_NOINIT_SECTION;
static uint32_t ag_hist_overflow, ag_visit_max;
static uint8_t ag_lab_guard;                  /* explicit laboratory session; reset clears it; deliberately
                                                 no timeout (melodee lesson: a disconnected host must not
                                                 cause temporary preferences to autosave) */
#define AUDIO_LAB_GUARDED() (ag_lab_guard != 0)
static void ag_prof_add(uint32_t id, uint32_t ticks)
{
    ag_span_t *s = &ag_profile[id];
    s->ticks += ticks;
    s->calls++;
    if (ticks > s->max_ticks)
        s->max_ticks = ticks;
}
static void ag_prof_hist(uint32_t ticks)
{
    uint32_t b = ticks / AG_HIST_TICKS;
    if (b >= AG_HIST_BINS) {
        ag_hist_overflow++;
        b = AG_HIST_BINS - 1u;
    }
    ag_hist[b]++;
    if (ticks > ag_visit_max)
        ag_visit_max = ticks;
}
#define AG_SPAN_START(name) uint32_t name = AG_TICKS_REF()
#define AG_SPAN_END(id, name) ag_prof_add((id), AG_TICKS_REF() - (name))
#else
#define AUDIO_LAB_GUARDED() 0
#define AG_SPAN_START(name) ((void)0)
#define AG_SPAN_END(id, name) ((void)0)
#define AG_SP_T5_NEST 0u               /* the id slot TIMER5 nests into; ignored by the no-op */
static inline void ag_prof_add(uint32_t id, uint32_t ticks) { (void)id; (void)ticks; }
static inline void ag_prof_hist(uint32_t ticks) { (void)ticks; }
#endif

/* ---- stack high-water telemetry (spec §2 P1f / C6 / G5; the SHRUB "hard freezes caused by
 * an audio-interrupt stack overflow" class, F §3.B) ----
 * The guard bands remain the HARD stop (overflow = crash screen = an accounted event,
 * platform.c fm1_fault). This is the telemetry companion: fm1_cstart paints a sentinel zone
 * over the stack space provably unused at that instant -- the active stack below the boot
 * probe with a margin, plus the idle stack in full (no ISR is enabled yet, so nothing else
 * can touch them) -- and ag_stack_hwm_scan() later reports how deep execution ever reached
 * INTO the zone. Caveats, documented not hidden: a sentinel-matching value stored naturally
 * UNDER-counts depth; a fully overwritten zone SATURATES at the zone size; stack frames need
 * not be contiguous, so this is an ESTIMATE (upper bound on the deep reach, EXP-calibratable);
 * there are no other stacks in this firmware. The scan is pure logic over a buffer and is
 * host-tested in tests/audio_guarantee/ring_test.c. */
#define AG_STACK_SENTINEL 0x5AA5C3C3u
static void ag_stack_paint(uint32_t *lo, uint32_t *hi)
{
    while (lo < hi)
        *lo++ = AG_STACK_SENTINEL;
}
/* Returns the depth REACHED below the painted floor, in words: the painted zone is
 * [zone, zone+words); scanning up from its bottom, the first non-sentinel word is the
 * deepest address ever written, so depth = words - (leading sentinel run). 0 = the zone was
 * never entered (the common healthy case); words = saturated. */
static uint32_t ag_stack_hwm_scan(const uint32_t *zone, uint32_t words)
{
    uint32_t n = 0;
    while (n < words && zone[n] == AG_STACK_SENTINEL)
        n++;
    return words - n;
}
static uint32_t *ag_zone_u_lo, *ag_zone_u_hi;     /* painted extents, set by fm1_cstart */
static uint32_t *ag_zone_s_lo, *ag_zone_s_hi;
static uint32_t ag_stack_hwm_sample(void)         /* max depth over both zones; fault path calls it */
{
    uint32_t a = 0, b = 0;
    if (ag_zone_u_hi > ag_zone_u_lo)
        a = ag_stack_hwm_scan(ag_zone_u_lo, (uint32_t)(ag_zone_u_hi - ag_zone_u_lo));
    if (ag_zone_s_hi > ag_zone_s_lo)
        b = ag_stack_hwm_scan(ag_zone_s_lo, (uint32_t)(ag_zone_s_hi - ag_zone_s_lo));
    return a > b ? a : b;
}

/* ---- telemetry export formatting (unit-tested in tests/audio_guarantee/ring_test.c; the hook
 * a future console/menu/fault screen calls) ----
 * Integer-only key=value lines into a caller buffer; no libc dependency (the header stays
 * standalone for host tests). Device export TODAY: the .noinit block read out with a debugger/probe
 * (the `ag_dbg` address is in build/layout.json; Phase-2 target: the ChoralRoot 73/78 read-clear
 * drain -- inherited, not invented). */
static char *ag_put_u(char *p, uint32_t v)
{
    char b[11];
    uint32_t n = 0;
    do {
        b[n++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v);
    while (n)
        *p++ = b[--n];
    *p = 0;
    return p;
}
/* Append " key=val" ONLY if the whole field fits (space + key + '=' + digits + NUL); returns
 * `end` as the stop signal when it does not. The old macro form wrote the digits unconditionally
 * and could NUL-terminate one byte past cap when a buffer filled exactly at a field boundary --
 * found by review, pinned by the truncation cases in tests/audio_guarantee/ring_test.c. */
static char *ag_fmt_kv(char *p, char *end, const char *key, uint32_t val)
{
    uint32_t klen = 0, vlen = 1, v = val;
    while (key[klen])
        klen++;
    while (v) {
        vlen++;
        v /= 10u;
    }
    if ((uint32_t)(end - p) < klen + vlen + 3u)
        return end;                               /* does not fit entirely: stop here */
    *p++ = ' ';
    while (*key)
        *p++ = *key++;
    *p++ = '=';
    return ag_put_u(p, val);                      /* fits by the check above */
}
static uint32_t ag_dbg_format(char *buf, uint32_t cap, const ag_dbg_t *d)
{
    char *p, *end;
    if (!cap)
        return 0;
    p = buf;
    end = buf + cap - 1;
    p = ag_fmt_kv(p, end, "boots", d->boots);        if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "halves", d->halves);      if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "late", d->late);          if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "max_us", d->max_us);      if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "last_us", d->last_us);    if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "cpu_q8", d->cpu_q8);      if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "peak_q8", d->cpu_peak_q8); if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "nested_ticks", d->nested_ticks); if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "gaps", d->gap_anomalies); if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "fill_min", d->ring_fill_min); if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "sheds", d->shed_events);  if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "silents", d->silence_events); if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "p4", d->p4_stops);        if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "forced", d->forced_erases); if (p >= end) goto fin;
    p = ag_fmt_kv(p, end, "hwm", d->stack_hwm_words);
fin:
    if (p < end)
        *p++ = '\n';
    *p = 0;
    return (uint32_t)(p - buf);
}

#endif /* AUDIO_GUARANTEE_H */