/* SPDX-License-Identifier: GPL-3.0-only */
/* The SubCore kit UI golden-screen harness (spec: docs/DESIGN-LANGUAGE.md §proofs).
 *
 * Renders every NAMED kit screen (firmware/src/kit_ui.h) through the EXISTING host rig:
 * this file is an app in the dinghy.c slot's shoes — it includes platform.c (which pulls
 * tests/host.c's fake FM-1, gfx.c and store.h under DINGHY_HOST) plus kit_ui.h, and reuses
 * the rig's own write_ppm_as()/fb[]. Nothing here forks run_host.sh: the runner
 * (tests/ui_golden/run_golden.sh) uses the same compile-line shape and the same PPM->PNG
 * step; this app writes each screen's PPM under its OWN name so the goldens are addressable.
 *
 * Determinism rules (spec §motion): every screen is a fixed composition — no wall-clock, no
 * random, no timing-dependent state. The rolling readout is stepped by an explicit tick
 * COUNT, so kit_roll_mid / kit_roll_end never move between runs.
 *
 * Reduced-motion equivalence PROOF (spec §motion, c.4 law): kit_roll_end (the roll's LAST
 * ANIMATED frame — frame == total, still active, every place fully landed) and kit_static_ref
 * (the same composition with the readout drawn as plain cv_text) are compared
 * framebuffer-to-framebuffer inside this program AND by hash in the runner; any difference
 * prints FAIL and makes the runner exit nonzero.
 *
 * Budget evidence (q5 ceilings: fonts 24 KB / icons 8 KB / splash 16 KB / backdrop 32 KB /
 * total 64 KB): the app prints the COMPILE-TIME sizes of every baked table the kit carries —
 * ~0.3 KB of data in total and ZERO font/icon/splash assets (it reuses the base faces
 * FONT_S / FONT_L, whose bytes are the base's, counted once, not per app).
 *
 * Usage (normally via run_golden.sh):
 *   build/ui_golden/kit_screens OUTPREFIX          (OUTPREFIX is unused; screens land in
 *                                                   build/ui_golden/<name>.ppm by contract)
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CV_MAX (240u * 240u)                 /* full-frame canvases (API.md Screen: 113 KB of the 336 KB pool) */
#include "platform.c"                        /* DINGHY_HOST: tests/host.c -> gfx.c, store.h, main() */
#include "kit_ui.h"                          /* the kit under test — included AFTER the platform, as apps do */

/* ---- the screens (names are the golden addresses; keep tests/ui_golden/goldens.txt in step) */
enum {
    KIT_HOME,           /* the whole component vocabulary on one page, HOUSE palette */
    KIT_BACKDROP_GRID,  /* grid-horizon + starfield backdrops (procedural, q3 subtle default) */
    KIT_BACKDROP_SUN,   /* the OPT-IN striped sun on a dusk sky (q3 committed-hero style) */
    KIT_SCANLINES,      /* q2: scanlines ON a backdrop band, text kept OFF it */
    KIT_ROLL_MID,       /* the rolling readout mid-animation (fixed tick count) */
    KIT_ROLL_END,       /* the roll's LAST animated frame — must equal KIT_STATIC_REF pixel for pixel */
    KIT_STATIC_REF,     /* the same composition, readout as plain cv_text (the equivalence twin) */
    KIT_PALETTE_GREY,   /* q4 accessibility palettes: the home composition under each */
    KIT_PALETTE_MONO,
    KIT_PALETTE_PAPER,
    KIT_NSCREENS
};
static const char *const KIT_NAMES[KIT_NSCREENS] = {
    "kit_home", "kit_backdrop_grid", "kit_backdrop_sun", "kit_scanlines",
    "kit_roll_mid", "kit_roll_end", "kit_static_ref",
    "kit_palette_grey", "kit_palette_mono", "kit_palette_paper" };

/* ---- helpers --------------------------------------------------------------------------- */
static uint16_t snap_a[240 * 240];           /* the previous screen's framebuffer, for the proof */
static int have_snap;
static int equiv_fail;

static void take_snapshot(void)
{
    memcpy(snap_a, fb, sizeof snap_a);
    have_snap = 1;
}
static void compare_to_snapshot(const char *what)
{
    int ok = have_snap && !memcmp(snap_a, fb, sizeof snap_a);
    printf("kit-equiv: %s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        equiv_fail = 1;
    have_snap = 0;
}
static void shot(int s)
{
    char path[128];
    snprintf(path, sizeof path, "build/ui_golden/%s.ppm", KIT_NAMES[s]);
    lcd_sync();
    write_ppm_as(path);
}

/* The shared composition: dusk band + frame motif + header + the chip taxonomy + VU columns +
 * faders + a big FONT_L readout drawn by `ro` — so the equivalence twins differ in NOTHING
 * but the readout's production path. All strings are FONT_S-representable ASCII (the faces
 * fold what they lack; non-ASCII would show as '?' and muddy the goldens). */
typedef void (*readout_fn)(void);
static void compose(uint16_t pal_id, const char *title, readout_fn ro)
{
    sub_palette_set(pal_id);
    cv_begin(240, 240, sub_tok(SUB_T_BG));
    sub_backdrop(SUB_BD_DUSK, 0, 168, 240, 72, 0);            /* a dusk band low on the page */
    sub_frame_motif(12, 36, 216, 128);
    sub_header(title, 2, 5, SUB_T_CHANNEL);
    /* the chip taxonomy, round-4 doctrine: cyan = version/state-info, magenta = channel,
     * chrome-neutral = structural, sun = warn — colour is never the only cue: every chip
     * carries its words (Skiff rule 9, adopted verbatim as house law) */
    {
        int32_t x = 20;
        const char *labels[4] = { "v0.4", "CH 1", "MIDI", "HOT" };
        uint16_t tones[4] = { SUB_T_INFO, SUB_T_CHANNEL, SUB_T_STRUCT, SUB_T_WARN };
        uint32_t i;
        for (i = 0; i < 4; i++) {
            int32_t w = sub_chip_w(labels[i]);
            sub_chip(x, 44, w, 18, labels[i], tones[i]);
            x += w + 6;
        }
    }
    sub_vu_column(24, 76, 80, 640, 820);
    sub_vu_column(36, 76, 80, 410, 560);
    sub_fader(146, 140, 76, 430);
    sub_fader(146, 152, 76, 700);
    ro();                                                      /* the readout: the only variable part */
    sub_footer("KNOB TUNE / PLAY RUN / GLO PAGE");
    cv_blit(0, 0);
    lcd_sync();
}
/* The readout card the roll owns: SURF fill, "5678" centred in it (card 60..210 x 76..120,
 * text 4 places x 16 px starting at x=103, y=82). BOTH production paths must land on these
 * exact pixels — that is what the equivalence proof checks. */
#define RO_CARD_X 60
#define RO_CARD_Y 76
#define RO_TEXT_X 103
#define RO_TEXT_Y 82
#define RO_INK    sub_tok(SUB_T_TEXT)
#define RO_BG    sub_tok(SUB_T_SURF)

static void readout_static(void)                               /* plain cv_text: the reference render */
{
    cv_rect(RO_CARD_X, RO_CARD_Y, 150, 44, RO_BG);
    cv_text(RO_TEXT_X, RO_TEXT_Y, &FONT_L, "5678", RO_INK);
}
static void readout_roll_mid(void)                             /* mid-animation: tick 5 of 12 */
{
    cv_rect(RO_CARD_X, RO_CARD_Y, 150, 44, RO_BG);
    sub_roll_init(0);
    sub_roll_set(0, "1000");                                   /* settle the seed ... */
    sub_roll_set(0, "5678");                                   /* ... then roll to the target */
    for (uint32_t i = 0; i < 5; i++)
        sub_roll_tick(0);
    sub_roll_draw(0, RO_TEXT_X + 4 * 16, RO_TEXT_Y, RO_INK, RO_BG);   /* x_right = 167 -> x_left = 103 */
}
static void readout_roll_end(void)                             /* frame == total: every place FULLY landed */
{
    cv_rect(RO_CARD_X, RO_CARD_Y, 150, 44, RO_BG);
    sub_roll_init(0);
    sub_roll_set(0, "1000");
    sub_roll_set(0, "5678");                                   /* span = 3 (all four places differ) */
    for (uint32_t i = 0; i < (uint32_t)(SUB_ROLL_FRAMES + 3); i++)   /* == total: last ANIMATED frame */
        sub_roll_tick(0);
    if (!sub_roll_active(0)) {                                 /* the proof needs frame == total WHILE active */
        printf("kit-equiv: roll setup FAIL (settled before the last frame)\n");
        equiv_fail = 1;
    }
    sub_roll_draw(0, RO_TEXT_X + 4 * 16, RO_TEXT_Y, RO_INK, RO_BG);
}

/* ---- the screen painter ------------------------------------------------------------------ */
static void draw_screen(int s)
{
    switch (s) {
    case KIT_HOME:
        compose(SUB_PAL_HOUSE, "SUBCORE KIT", readout_static);
        break;
    case KIT_BACKDROP_GRID:
        sub_palette_set(SUB_PAL_HOUSE);
        cv_begin(240, 240, sub_tok(SUB_T_BG));
        sub_backdrop(SUB_BD_GRID | SUB_BD_STARS, 0, 60, 240, 180, 0);   /* static phase: ph_q = 0 */
        sub_header("BACKDROP GRID", 3, 5, SUB_T_INFO);
        sub_footer("PROCEDURAL / NO TABLES SHIPPED");
        cv_blit(0, 0);
        lcd_sync();
        break;
    case KIT_BACKDROP_SUN:
        sub_palette_set(SUB_PAL_HOUSE);
        cv_begin(240, 240, sub_tok(SUB_T_BG));
        sub_backdrop(SUB_BD_DUSK | SUB_BD_SUN | SUB_BD_GRID | SUB_BD_STARS, 0, 40, 240, 200, 0);
        sub_header("HERO SUN / OPT-IN", 4, 5, SUB_T_WARN);
        sub_footer("Q3: COMMITTED HEROES ARE PER-APP");
        cv_blit(0, 0);
        lcd_sync();
        break;
    case KIT_SCANLINES:
        sub_palette_set(SUB_PAL_HOUSE);
        cv_begin(240, 240, sub_tok(SUB_T_BG));
        sub_backdrop(SUB_BD_DUSK | SUB_BD_GRID, 0, 30, 240, 130, 0);
        sub_scanlines(30, 160, 3, 28);                         /* q2: the backdrop band only ... */
        sub_header("SCANLINES / Q2", 5, 5, SUB_T_STRUCT);
        sub_footer("TEXT STAYS OFF THE SCANLINED BAND");       /* ... text lives below it, crisp */
        cv_blit(0, 0);
        lcd_sync();
        break;
    case KIT_ROLL_MID:
        compose(SUB_PAL_HOUSE, "ROLL / MID", readout_roll_mid);
        break;
    case KIT_ROLL_END:
        compose(SUB_PAL_HOUSE, "EQUIV PROOF", readout_roll_end);
        take_snapshot();                                       /* the roll's last frame ... */
        break;
    case KIT_STATIC_REF:
        compose(SUB_PAL_HOUSE, "EQUIV PROOF", readout_static);
        compare_to_snapshot("kit_roll_end == kit_static_ref"); /* ... must BE the static render */
        break;
    case KIT_PALETTE_GREY:
        compose(SUB_PAL_GREY, "PALETTE GREY", readout_static);
        break;
    case KIT_PALETTE_MONO:
        compose(SUB_PAL_MONO, "PALETTE MONO", readout_static);
        break;
    case KIT_PALETTE_PAPER:
        compose(SUB_PAL_PAPER, "PALETTE PAPER", readout_static);
        break;
    default:
        break;
    }
    shot(s);
}

/* ---- the app ------------------------------------------------------------------------------ */
static void app_audio(int32_t *out, uint32_t n)                /* silence: this harness measures pixels */
{
    (void)n;
    for (uint32_t i = 0; i < n; i++)
        out[i] = 0;
}
static void budget_report(void)                                /* q5: compile-time sizes of EVERY baked byte */
{
    printf("kit-budget: palettes %u B + sun rows %u B + stars %u B + ease LUT %u B = %u B baked "
           "(fonts/icons/splash added by the kit: 0 B; base faces reused)\n",
           (unsigned)(sizeof SUB_PAL_house + sizeof SUB_PAL_grey + sizeof SUB_PAL_mono + sizeof SUB_PAL_paper),
           (unsigned)sizeof SUB_SUN_ROWS, (unsigned)sizeof SUB_STARS, (unsigned)sizeof SUB_EASE,
           (unsigned)(sizeof SUB_PAL_house + sizeof SUB_PAL_grey + sizeof SUB_PAL_mono + sizeof SUB_PAL_paper
                      + sizeof SUB_SUN_ROWS + sizeof SUB_STARS + sizeof SUB_EASE));
    printf("kit-budget: runtime state %u B (sub_pal %u + sub_roll %u + flags)\n",
           (unsigned)(sizeof sub_pal + sizeof sub_roll + sizeof sub_anim_off),
           (unsigned)sizeof sub_pal, (unsigned)sizeof sub_roll);
}
static void app_main(void)
{
    budget_report();
    for (int s = 0; s < KIT_NSCREENS; s++)
        draw_screen(s);
    if (equiv_fail)
        printf("kit-equiv: RESULT FAIL\n");
    else
        printf("kit-equiv: RESULT ok\n");
    /* no platform_poll(): the harness is a headless renderer — main() simply returns */
}