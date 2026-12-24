/* SPDX-License-Identifier: GPL-3.0-only */
/* SLOT-FIXTURE -- Capability Hub PR-3 gate-proof engine fixture.
 *
 * HONEST LABELLING: this is NOT a shipping instrument and NOT a SubFM-1 app.
 * It is the smallest faithful stand-in for how a SubFM-1 overlay app
 * (SUBTEST / twoop class) takes the engine slot: ONE C file that replaces
 * firmware/src/dinghy.c wholesale, includes platform.c itself, and supplies
 * app_audio() + app_main() over the platform (docs/API.md contract). Its
 * purpose is to exercise the PR-3 overlay-aware residency gates end-to-end
 * on a REAL device build: the declared profile firmware/overlays/slot-fixture/
 * names exactly the functions this engine marks AG_RESIDENT, and
 * tests/caps/overlay_device_proof.sh asserts the unlocked gates PASS -- and
 * fail LOUD (family code 6) when the audited list is tampered with.
 *
 * Musical completeness is deliberately NOT claimed: a fixed quiet tone, no
 * panel UI beyond the idle hook. The P2 shed obligation IS honoured in shape
 * (ag_shed_take at the top of the render) and the C5 glide shape IS honoured
 * in shape (a faded stop via ag_kill_fade_step, never an instantaneous
 * swap). A real engine owes the full duty text of docs/APPS-INTERFACE.md;
 * this fixture owes only enough to be honest about what the gates see.
 *
 * Integer only (no FPU, no libgcc): 32-bit shifts/adds, no 64-bit
 * intermediates anywhere (the mul64 erratum audit stays clean by
 * construction). */
#define APP_NAME "SLOTFIX"
static void app_idle(void) {}
#define LCD_IDLE app_idle
#include "platform.c"

/* ---- the sound (runs in the audio ISR: keep it short, no flash, no screen) ---- */
#define FX_STEP 42844183u          /* ~440 Hz at 44.1 kHz: 2^32 * 440 / 44100 */
static volatile uint32_t fx_ph;    /* the phase accumulator (ISR domain only) */
/* Reserved faded-stop pair, RULES.md:38 shape (payload BEFORE flag). The
 * fixture leaves fx_fade_from at 0 and never arms a fade: a real engine
 * wires this to its panel HOME. The REFERENCE to ag_kill_fade_step below is
 * what keeps the helper placed, referenced and therefore auditable -- the
 * gates judge the reference, not a hope. */
static volatile int32_t fx_fade_from;
static volatile uint32_t fx_fade_left;

/* the wave: a triangle from the phase top bits -- shifts and adds only */
AG_RESIDENT static int32_t fx_tri(uint32_t ph)
{
    uint32_t t = (ph >> 21) & 2047u;             /* 0..2047 across the cycle */
    return (int32_t)((t << 4) - 16368);          /* +-16 k around zero: quiet, Q15-range */
}

AG_RESIDENT static void fx_render(int32_t *out, uint32_t n)
{
    uint32_t i;
    uint32_t ph = fx_ph;
    if (ag_shed_take(&ag_ring)) {                /* P2 in shape: the ladder asked; go quiet this block */
        for (i = 0; i < n; i++) {
            out[2u * i] = 0;
            out[2u * i + 1u] = 0;
        }
        return;
    }
    for (i = 0; i < n; i++) {
        int32_t s = fx_tri(ph);
        if (fx_fade_left) {                      /* C5 in shape: a faded stop, never an instantaneous swap */
            s = ag_kill_fade_step(fx_fade_from, fx_fade_left);
            if (--fx_fade_left == 0)
                fx_fade_from = 0;
        }
        out[2u * i] += s;
        out[2u * i + 1u] += s;
        ph += FX_STEP;
    }
    fx_ph = ph;
}

static void app_audio(int32_t *out, uint32_t n)
{
    /* AG_FAR: the platform's own precedent for the XIP->SRAM edge (ag_resident.h --
     * the 23-bit call range cannot reach the carve directly; route through the
     * volatile slot so the compiler emits an indirect call). Same shape the
     * platform uses for ISR->app_audio; here it is engine->resident-helper. */
    AG_FAR(fx_render)(out, n);                   /* the platform renders ahead through the mirror ring */
}

static void app_main(void)
{
    for (;;) {
        platform_poll();
        fm1_delay_ms(4);                         /* ~250 Hz: ample for a gate fixture */
    }
}
