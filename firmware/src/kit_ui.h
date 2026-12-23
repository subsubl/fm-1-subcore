/* SPDX-License-Identifier: GPL-3.0-only */
/* kit_ui.h — the SubCore house look (Y2K / synthwave; owner-ratified 2026-12-23, decisions q1-q6).
 * Spec: docs/DESIGN-LANGUAGE.md (SSOT — the SubFM-1 hub links here). The palette is the live
 * SubFM-1 site's CSS vars quantised to RGB565 (site var <-> 565 hex table documented in the
 * spec §tokens); NO new hues are invented. Every token maps 1:1 to a ratified q-decision.
 * WCAG gate inherited from the site: every text-role pair clears >= 7:1 at panel brightness
 * (measured, worst per palette: house 7.80, grey 7.68, mono 7.46, paper 7.12 — spec §tokens).
 *
 * INCLUDE ORDER: after platform.c (or gfx.c), same translation unit — the components are thin
 * wrappers over the canvas primitives (cv_rect / cv_line / cv_pset / cv_text / cv_px) and the
 * two base faces (FONT_S = Fira Sans 15 px, FONT_L = Share Tech Mono 32 px, both SIL OFL 1.1;
 * q1/q6). Nothing here is pulled in unless an app #includes it and calls it: the reference
 * engine, the host renders and the neutral loader screen are byte-identical without this file
 * (golden-proved — tests/ui_golden/, spec §proofs).
 *
 * AUDIO PRECEDENCE (non-negotiable; docs/RULES.md, AUDIO-GUARANTEE-SPEC): pixels never block
 * sound. EVERY helper here is MAIN-LOOP ONLY — never call from app_audio() or any ISR path.
 * The kit keeps no timer of its own: animations are stepped by the app's main loop (one
 * sub_roll_tick() per pass; ambient backdrop drift re-called at <= 18 fps). Budget truth:
 * a 240x64 strip is ~20.5 ms over SPI at the mandated 12 MHz, a full 240x240 frame ~77 ms
 * (docs/API.md Screen — rebased on measured reality, forensics study §4.7). If a frame would
 * overrun its budget, DROP the frame (skip the tick / the redraw), never delay app_audio.
 * No UI redraw is scheduled during a save — the tail-aware output_silent() gate owns silence.
 *
 * REDUCED MOTION (mandatory equivalence, spec §motion): sub_anim_off_set(1) makes every
 * animation's result the static composition — the rolling readout snaps, ambient drift halts.
 * A screen with ANIM OFF is a complete, designed composition, never a degraded stub. The
 * roll's LAST frame IS the static render, pixel for pixel (golden-asserted in the harness:
 * kit_roll_end == kit_static_ref).
 *
 * ATTRIBUTION (spec §attribution, verbatim register rows): borrowed PATTERNS only. Theme-token
 * derivation recipe + rolling-digit rules + golden-hash technique: Felucca (GPL-3.0-only).
 * Synthwave motif VOCABULARY: Skiff (GPL-3.0-only) — its "our own pixel drawings" rule is
 * honoured here: every array, curve and geometry in this file is original (computed offline
 * or procedurally at call time), never copied art. Site identity: ours. Integer maths only
 * (docs/RULES.md): no float, no 64-bit division, constants computed offline.
 *
 * ASSET BUDGET (q5 ceilings: fonts 24 KB / icons 8 KB / splash 16 KB / backdrop 32 KB /
 * total 64 KB, per-app override via app.json): this kit bakes ~0.3 KB of data IN TOTAL —
 * four palette tables (160 B), the striped-sun row table (47 B), the starfield (20 B), the
 * ease LUT (17 B) — and ships ZERO fonts/icons/splash assets (it reuses the base faces).
 * Everything else is drawn procedurally: the JIANT lesson ("todo por codigo") applied —
 * the grid-horizon is integer lines, not a bitmap. Measured per class in the PR; the golden
 * harness build re-measures it.
 */
#ifndef KIT_UI_H
#define KIT_UI_H

#include <stdint.h>

/* ---- q4: the palette set. HOUSE is the ratified site translation; GREY / MONO / PAPER are
 * the WCAG-gated accessibility palettes. Token order is frozen; the four tables ARE the brand.
 * sub_pal starts on HOUSE with zero boot work (static initialiser = computed at compile
 * time, the most boot-friendly precompute there is). */
enum {
    SUB_T_BG = 0,       /* screen background          (--bg)       */
    SUB_T_BG_DEEP,      /* wells, recessed margins    (--bg-deep)  */
    SUB_T_PANEL,        /* raised panels / cards      (--panel)    */
    SUB_T_LINE,         /* hairlines, borders         (--line)     */
    SUB_T_TEXT,         /* primary text               (--text)     */
    SUB_T_DIM,          /* secondary text             (--dim)      */
    SUB_T_MAGENTA,      /* CHANNEL-magenta: the ONE active thing (--accent) */
    SUB_T_CYAN,         /* semantic-glow cyan: info / version / focus (--cyan) */
    SUB_T_SUN,          /* sunset-orange: heat / warning, large+decorative (--sun) */
    SUB_T_PEACH,        /* dusk-ramp light stop       (--peach)    */
    SUB_T_OK,           /* success / link-up          (--ok)       */
    SUB_T_BAD,          /* rec / error                (--bad)      */
    SUB_T_CHROME,       /* chrome-neutral: bezels, rim-light, hardware voice (--chrome) */
    SUB_T_INK,          /* deep-plum ink ON bright accents (--accent-ink) */
    /* derived — Felucca recipe adopted (integer blends, our values; spec §tokens): */
    SUB_T_SURF,         /* mix(BG, magenta 12 %) — dialogs, menu rows, card fills */
    SUB_T_MID,          /* mix(BG, text 70 %)    — labels, units               */
    SUB_T_DIM2,         /* mix(BG, text 42 %)    — inactive, empty steps       */
    SUB_T_RULE,         /* mix(BG, text 18 %)    — 1 px dividers, gauge track  */
    SUB_T_SEL,          /* mix(BG, magenta 80 %) — selection / gauge fill      */
    SUB_T_TINT,         /* mix(BG, magenta 12 %) — faint theme area (chip-fill recipe) */
    SUB_TOK_N
};
enum { SUB_PAL_HOUSE = 0, SUB_PAL_GREY, SUB_PAL_MONO, SUB_PAL_PAPER, SUB_NPALETTES };

/* Generated offline from the site CSS vars with the same integer quantisation the runtime
 * uses (RGB565 = (r>>3)<<11 | (g>>2)<<5 | (b>>3)); HOUSE derived literals are the ratified
 * draft values verbatim. Regeneration procedure with proof: spec §tokens. */
static const uint16_t SUB_PAL_house[SUB_TOK_N] = {
    0x0843, 0x0022, 0x1086, 0x316A, 0xEF5F, 0xB59A, 0xFB78, 0x675F,
    0xFC87, 0xFDCE, 0x5F5A, 0xFD16, 0xCE5C, 0x1822, 0x20A5, 0xAD37,
    0x6B4F, 0x3188, 0xCAD4, 0x20A5 };
static const uint16_t SUB_PAL_grey[SUB_TOK_N] = {
    0x1082, 0x0841, 0x18E4, 0x39C8, 0xF79E, 0xA535, 0xCEFC, 0xDE76,
    0xD657, 0xBEB9, 0xFFFF, 0xBDD8, 0xAD56, 0x2945, 0x39E8, 0x6B6E,
    0x39C7, 0xBDF8, 0x2945, 0xE6BA };
static const uint16_t SUB_PAL_mono[SUB_TOK_N] = {
    0x0000, 0x0000, 0x18C3, 0x4228, 0xFFFF, 0xA514, 0xFFFF, 0xD6BA,
    0xBDF7, 0xCE59, 0xC638, 0xFFFF, 0xB596, 0x0000, 0x18E3, 0xB596,
    0x6B4D, 0x2965, 0xCE79, 0x18E3 };
static const uint16_t SUB_PAL_paper[SUB_TOK_N] = {
    0xF79D, 0xE71A, 0xFFDE, 0xACF1, 0x1084, 0x41EA, 0x5867, 0x0A4A,
    0x59C0, 0x6A42, 0x0A45, 0x7884, 0x39C9, 0xF79D, 0xE6BA, 0x41EA,
    0x9492, 0xCE58, 0x79CB, 0xE6BA };

static uint16_t sub_pal[SUB_TOK_N] = {
    0x0843, 0x0022, 0x1086, 0x316A, 0xEF5F, 0xB59A, 0xFB78, 0x675F,
    0xFC87, 0xFDCE, 0x5F5A, 0xFD16, 0xCE5C, 0x1822, 0x20A5, 0xAD37,
    0x6B4F, 0x3188, 0xCAD4, 0x20A5 };

#define sub_tok(t) (sub_pal[(t)])

void sub_palette_set(uint32_t id)                    /* HOUSE | GREY | MONO | PAPER (q4) */
{
    static const uint16_t *const tables[SUB_NPALETTES] = { SUB_PAL_house, SUB_PAL_grey, SUB_PAL_mono, SUB_PAL_paper };
    const uint16_t *src = tables[id % SUB_NPALETTES];
    uint32_t k;
    for (k = 0; k < SUB_TOK_N; k++)
        sub_pal[k] = src[k];
}

/* Semantic tone taxonomy (ratified round-4 chip doctrine: coloured outline + tinted fill =
 * semantic STATE; colour is never the only cue — a track colour always comes with its number).
 *   cyan    = version / state-info  ("you are here", scopes, focus rings — never loudest)
 *   magenta = channel / state-warn  (the ONE active thing: hot knob, cursor, playhead)
 *   sun     = heat / warning values (large or decorative only)
 *   chrome  = structural            (bezels, inactive chrome — the hardware voice) */
#define SUB_T_INFO    sub_tok(SUB_T_CYAN)
#define SUB_T_CHANNEL sub_tok(SUB_T_MAGENTA)
#define SUB_T_WARN    sub_tok(SUB_T_SUN)
#define SUB_T_STRUCT  sub_tok(SUB_T_CHROME)

/* ---- integer colour maths: the Felucca blend recipe on the house palette, our implementation.
 * Signed intermediates — unsigned wrap would corrupt (br - ar) when darkening. */
static uint16_t sub_mix(uint16_t a, uint16_t b, uint32_t num, uint32_t den)  /* a toward b by num/den */
{
    int32_t ar = (int32_t)(a >> 11), ag = (int32_t)((a >> 5) & 63u), ab = (int32_t)(a & 31u);
    int32_t br = (int32_t)(b >> 11), bg = (int32_t)((b >> 5) & 63u), bb = (int32_t)(b & 31u);
    int32_t r, g, bl;
    if (!den)
        den = 1;
    r = ar + (br - ar) * (int32_t)num / (int32_t)den;
    g = ag + (bg - ag) * (int32_t)num / (int32_t)den;
    bl = ab + (bb - ab) * (int32_t)num / (int32_t)den;
    return (uint16_t)(((uint32_t)r & 31u) << 11 | ((uint32_t)g & 63u) << 5 | ((uint32_t)bl & 31u));
}

/* cubic ease-out over Q8 (c.1: entrances settle and NEVER overshoot; linear only for continuous
 * loops). Curve SHAPE adopted per attribution row 1 (a cubic function — not proprietary art);
 * LUT computed offline: e(i) = round(255*(1-(1-i/16)^3)); monotone, over half-way in a quarter
 * of the time. t = 0..255 -> 0..255. */
static const uint8_t SUB_EASE[17] = { 0, 45, 84, 118, 147, 172, 193, 210, 223, 234, 242, 247, 251, 253, 255, 255, 255 };
uint32_t sub_ease(uint32_t t)
{
    if (t > 255u)
        t = 255u;
    return SUB_EASE[(t * 16u + 128u) / 255u];
}

/* ---- reduced motion (c.4): the ANIM OFF menu pref hooks here; every kit animation checks it. */
static uint8_t sub_anim_off;
void sub_anim_off_set(uint32_t on) { sub_anim_off = on ? 1u : 0u; }
uint32_t sub_anim_off_get(void) { return sub_anim_off; }

/* ---- b.1 device-frame motif <- hero-exhibit bezel: the "physical instrument" cue. Content sits
 * in a recessed BG_DEEP well, rim-lit on top, plain (recessed) below, LINE border outside.
 * Drawn ONCE per page-change into the canvas — never per frame (~6 rect fills ahead of a single
 * 20.5 ms strip blit: negligible). */
static void sub_box(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)   /* 1 px outline */
{
    cv_rect(x, y, w, 1, c);
    cv_rect(x, y + h - 1, w, 1, c);
    cv_rect(x, y, 1, h, c);
    cv_rect(x + w - 1, y, 1, h, c);
}
void sub_frame_motif(int32_t x, int32_t y, int32_t w, int32_t h)
{
    cv_rect(x - 2, y - 2, w + 4, 2, sub_tok(SUB_T_BG_DEEP));       /* top overhang shadow */
    cv_rect(x - 2, y + h, w + 4, 2, sub_tok(SUB_T_BG_DEEP));       /* bottom rim (plain) */
    cv_rect(x - 2, y, 2, h, sub_tok(SUB_T_BG_DEEP));
    cv_rect(x + w, y, 2, h, sub_tok(SUB_T_BG_DEEP));
    sub_box(x - 3, y - 3, w + 6, h + 6, sub_tok(SUB_T_LINE));      /* border just outside */
    cv_rect(x - 2, y - 2, w + 4, 1, sub_mix(sub_tok(SUB_T_CHROME), sub_tok(SUB_T_BG), 30, 100));  /* rim-light */
}

/* ---- b.3 chip / label box <- round-4 chip taxonomy: THE most-reused component (page
 * indicators, encoder-job labels, shift-map cells, state pills). 1 px outline in the tone,
 * fill = mix(BG, tone, 12 %) (the T_TINT recipe), label in the tone (SUB_T_INK on a bright
 * fill is the caller's call), and the halo substitute: a 1 px brighter inner row on the top
 * edge carries the "lit" cue (no cheap glow primitive on this panel). */
int32_t sub_chip_w(const char *label) { return text_w(&FONT_S, label) + 10; }
void sub_chip(int32_t x, int32_t y, int32_t w, int32_t h, const char *label, uint16_t tone)
{
    int32_t tw = text_w(&FONT_S, label), lx, ly;
    cv_rect(x, y, w, h, sub_mix(sub_tok(SUB_T_BG), tone, 12, 100));
    sub_box(x, y, w, h, tone);
    cv_rect(x + 1, y + 1, w - 2, 1, sub_mix(tone, sub_tok(SUB_T_TEXT), 30, 100));   /* lit inner row */
    lx = x + (w - tw) / 2;
    ly = y + (h - (int32_t)FONT_S.h) / 2;
    if (lx < x + 2)
        lx = x + 2;
    if (ly < y + 2)
        ly = y + 2;
    cv_text(lx, ly, &FONT_S, label, tone);
}

/* ---- b.9 three-band skeleton: header (title + page n/m + state pill) ... footer (hint under a
 * HOUSE-RAMP hairline). The middle band is the app's. HOUSE-RAMP = the site --ramp exactly:
 * accent -> sun 50 % -> cyan, 3 stops, integer blend along it (Skiff's ne_rule draws this kind
 * of 3-stop neon rule — pattern inspiration, OUR stops, our interpolation). */
static uint32_t sub_utoa(char *buf, uint32_t v)          /* decimal, no stdio in the kit */
{
    char tmp[12];
    uint32_t k, n = 0;
    if (!v) {
        buf[0] = '0';
        return 1;
    }
    while (v) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    for (k = 0; k < n; k++)
        buf[k] = tmp[n - 1 - k];
    return n;
}
static uint16_t sub_ramp_at(uint32_t x, uint32_t w)      /* HOUSE-RAMP stop colour at column x */
{
    uint32_t t = w > 1u ? x * 1000u / (w - 1u) : 0u;     /* 0..1000; x,w <= 240 => no overflow */
    if (t <= 500u)
        return sub_mix(sub_tok(SUB_T_MAGENTA), sub_tok(SUB_T_SUN), t * 2u, 1000u);
    return sub_mix(sub_tok(SUB_T_SUN), sub_tok(SUB_T_CYAN), (t - 500u) * 2u, 1000u);
}
static void sub_ramp_h(int32_t x, int32_t y, int32_t w)
{
    int32_t i;
    for (i = 0; i < w; i++)
        cv_pset(x + i, y, sub_ramp_at((uint32_t)i, (uint32_t)w));
}
void sub_header(const char *title, uint32_t page, uint32_t pages, uint16_t state_tone)
{
    char num[24];
    uint32_t n;
    int32_t cw, x;
    cv_rect(0, 0, (int32_t)cv_w, 28, sub_tok(SUB_T_PANEL));
    cv_text(8, 6, &FONT_S, title, sub_tok(SUB_T_TEXT));
    /* state pill: tone-filled, tinted, outlined, lit inner row (same cue language as the
     * chips) — an UNLABELLED status lamp: the app pairs it with its own words beside it,
     * because colour is never the only cue (house law, spec §components) */
    cv_rect((int32_t)cv_w - 18, 8, 12, 12, sub_mix(sub_tok(SUB_T_BG), state_tone, 12, 100));
    sub_box((int32_t)cv_w - 18, 8, 12, 12, state_tone);
    cv_rect((int32_t)cv_w - 17, 9, 10, 1, sub_mix(state_tone, sub_tok(SUB_T_TEXT), 30, 100));
    /* page indicator "n/m": cyan = version/state-info (round-4 taxonomy) */
    n = sub_utoa(num, page);
    num[n++] = '/';
    n += sub_utoa(num + n, pages);
    num[n] = 0;
    cw = sub_chip_w(num);
    x = (int32_t)cv_w - 22 - cw;
    sub_chip(x, 5, cw, 18, num, SUB_T_INFO);
    cv_rect(0, 27, (int32_t)cv_w, 1, sub_tok(SUB_T_RULE));
}
void sub_footer(const char *hint)
{
    int32_t ty = (int32_t)cv_h - 16, tw = text_w(&FONT_S, hint);
    int32_t bx = ((int32_t)cv_w - tw) / 2 - 6;
    sub_ramp_h(0, ty - 3, (int32_t)cv_w);                                /* HOUSE-RAMP hairline */
    /* legibility floor: the hint sits in a BG_DEEP well with a RULE rim, so SUB_DIM text
     * clears >= 7:1 on EVERY screen — a footer over a bright backdrop must stay readable
     * (spec §components b.9; measured per palette in the spec's WCAG table) */
    cv_rect(bx, ty - 2, tw + 12, (int32_t)FONT_S.h + 4, sub_tok(SUB_T_BG_DEEP));
    sub_box(bx, ty - 2, tw + 12, (int32_t)FONT_S.h + 4, sub_tok(SUB_T_RULE));
    cv_text(((int32_t)cv_w - tw) / 2, ty, &FONT_S, hint, sub_tok(SUB_T_DIM));
}

/* ---- b.5 VU / level columns <- segmented climb: 4 px segments lit from the foot up a
 * cyan -> magenta -> sun ramp, SUB_TEXT cap on the peak of the CURRENT level, peak-hold dot
 * where the held peak sits (decays app-side). Level and peak are 0..1000 integers, app-scaled.
 * Data-source rule: the audio ISR LEAVES peaks for the main loop (volatile shares, GR!MM vis_pk
 * precedent) — THE ISR NEVER DRAWS. Pattern shape from Skiff's ne_vu (segmented climb, capped
 * lane); our ramp uses house tokens, our geometry is ours. */
void sub_vu_column(int32_t x, int32_t y, int32_t h, int32_t level, int32_t peak)
{
    int32_t n = h / 5, i, lit = n * level / 1000, pk = n * peak / 1000, sy;
    uint32_t pct;
    uint16_t c;
    if (lit > n)
        lit = n;
    if (pk > n)
        pk = n;
    if (lit < 0)
        lit = 0;
    if (pk < 0)
        pk = 0;
    cv_rect(x - 1, y - 1, 8, h + 2, sub_tok(SUB_T_BG_DEEP));          /* the well it sits in */
    for (i = 0; i < n; i++) {
        sy = y + h - 4 - i * 5;                                       /* 4 px segment, 1 px gap, foot up */
        if (i < lit) {
            pct = (uint32_t)i * 100u / (uint32_t)(n > 0 ? n : 1);
            c = pct < 50u ? sub_mix(sub_tok(SUB_T_CYAN), sub_tok(SUB_T_MAGENTA), pct * 2u, 100u)
                          : sub_mix(sub_tok(SUB_T_MAGENTA), sub_tok(SUB_T_SUN), (pct - 50u) * 2u, 100u);
            cv_rect(x, sy, 6, 4, c);
            if (i == lit - 1)
                cv_rect(x, sy, 6, 1, sub_tok(SUB_T_TEXT));            /* white cap on the level peak */
        } else {
            cv_rect(x, sy, 6, 4, sub_tok(SUB_T_RULE));                /* faint track */
        }
    }
    if (pk >= lit && pk > 0)
        cv_rect(x + 2, y + h - 4 - (pk - 1) * 5, 2, 2, sub_tok(SUB_T_TEXT));   /* peak-hold dot */
    cv_rect(x - 1, y + h, 8, 1, sub_tok(SUB_T_LINE));                 /* baseline tick */
}
/* horizontal fader variant (mixer strips): RAISE slot, SEL fill, TEXT cap (Felucca card-layout
 * pattern, our code). */
void sub_fader(int32_t x, int32_t y, int32_t w, int32_t level)
{
    int32_t fw = w * level / 1000;
    cv_rect(x, y, w, 6, sub_tok(SUB_T_BG_DEEP));
    sub_box(x, y, w, 6, sub_tok(SUB_T_RULE));
    if (fw > 1) {
        cv_rect(x + 1, y + 1, fw - 1, 4, sub_tok(SUB_T_SEL));
        cv_rect(x + fw - 2, y, 2, 6, sub_tok(SUB_T_TEXT));
    }
}

/* ---- b.6..b.8 backdrops. GRID-HORIZON: procedural integer lines — the JIANT "todo por
 * codigo" lesson, DRAW don't ship tables. DUSK: the vertical sunset ramp (peach -> sun ->
 * magenta -> fade into BG). STARS: the site's sparse static dots baked as FIXED coordinates
 * (determinism keeps the golden-hash baselines stable). SUN: the striped sun — OPT-IN per q3
 * (committed hero screens are a per-app choice, never the floor); its row table is 47 B,
 * single-digit-KB discipline, q5 backdrop ceiling respected by a factor of ~680. Styles are
 * bits. Behind graphs/scopes on hero screens, NEVER behind dense text (legibility floor). */
enum { SUB_BD_NONE = 0, SUB_BD_GRID = 1, SUB_BD_DUSK = 2, SUB_BD_STARS = 4, SUB_BD_SUN = 8 };

/* striped-sun row table: half-widths of a 47 px disc (R = 23), integer circle computed offline
 * (isqrt(R^2 - dy^2)). Original geometry; the stripe GAPS are procedural (widening downward
 * bands), not baked. */
static const uint8_t SUB_SUN_ROWS[47] = {
     0,  6,  9, 11, 12, 14, 15, 16, 17, 18, 18, 19, 20, 20, 21, 21,
    21, 22, 22, 22, 22, 22, 22, 23, 22, 22, 22, 22, 22, 22, 21, 21,
    21, 20, 20, 19, 18, 18, 17, 16, 15, 14, 12, 11,  9,  6,  0 };

/* starfield: ten fixed sparse dots (site body::before analogue — "kept static", no canvas, no
 * randomness). Coordinates authored for a 240x240 field, integer-scaled to the drawn region. */
static const uint8_t SUB_STARS[20] = {
    23, 31,  67, 17, 101, 43, 149, 23, 187, 51,
   211, 29,  41, 57, 131, 61, 173, 13,  89, 37 };

static void sub_dusk_rows(int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t r;
    for (r = 0; r < h; r++) {
        uint32_t t = h > 1 ? (uint32_t)r * 100u / (uint32_t)(h - 1) : 0u;   /* 0..100 top->bottom */
        uint16_t c;
        if (t <= 40u)
            c = sub_mix(sub_tok(SUB_T_PEACH), sub_tok(SUB_T_SUN), t * 2u + 1u, 81u);
        else if (t <= 75u)
            c = sub_mix(sub_tok(SUB_T_SUN), sub_tok(SUB_T_MAGENTA), (t - 40u) * 2u + 1u, 71u);
        else
            c = sub_mix(sub_tok(SUB_T_MAGENTA), sub_tok(SUB_T_BG), (t - 75u) * 4u + 1u, 101u);
        cv_rect(x, y + r, w, 1, c);
    }
}
static void sub_bd_sun(int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t cx = x + w / 2, cy = y + h * 2 / 5, dy, hw;
    for (dy = -23; dy <= 23; dy++) {
        hw = SUB_SUN_ROWS[dy + 23];
        if (dy >= 6 && ((dy - 6) % 5) < ((dy - 6) / 5) + 1)
            continue;                                            /* stripe gaps, widening downward */
        {
            uint32_t t = (uint32_t)(dy + 23) * 100u / 46u;
            uint16_t c = t <= 50u ? sub_mix(sub_tok(SUB_T_PEACH), sub_tok(SUB_T_SUN), t * 2u, 100u)
                                  : sub_mix(sub_tok(SUB_T_SUN), sub_tok(SUB_T_MAGENTA), (t - 50u) * 2u, 100u);
            if (hw > 0)
                cv_rect(cx - hw, cy + dy, (uint32_t)hw * 2u + 1u, 1, c);
        }
    }
}
static void sub_bd_grid(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t ph_q)
{
    int32_t cx = x + w / 2, hy = y + h / 2, hl = y + h - 1 - hy, i, j, sx;
    uint16_t faint = sub_mix(sub_tok(SUB_T_BG), sub_tok(SUB_T_CHROME), 16, 100);
    /* rays from the vanishing point, fanning to the bottom edge */
    for (i = -6; i <= 6; i++)
        cv_line(cx, hy, cx + i * (w / 12), y + h - 1, faint);
    /* rungs: perspective-spaced (quadratic => closer toward the horizon), fading into the
     * under-colour; ph_q (0..999) scrolls them toward the viewer for OPT-IN ambient drift at
     * <= 18 fps (c.2 law 2) — default static (ph_q = 0), so golden hashes never move. */
    for (j = 0; j < 14; j++) {
        uint32_t u = ((uint32_t)j * 1000u + ph_q * 14u) % 14000u;
        uint32_t q = u * u / 14000u;                              /* two-step: no 64-bit maths */
        int32_t ry = hy + (int32_t)((uint32_t)hl * q / 14000u);
        uint32_t pct = 6u + u * 34u / 14000u;                     /* brighter nearer the viewer */
        uint16_t c = sub_mix(sub_tok(SUB_T_BG), sub_tok(SUB_T_CHROME), pct, 100u);
        if (pct < 14u) {                                          /* ordered-dither the faintest
                                                                   * rungs (checker dropout) to
                                                                   * kill 565 banding — study
                                                                   * §3.2 gap #2 */
            for (sx = x; sx < x + w; sx++)
                if (((sx + ry) & 1) == 0)
                    cv_pset(sx, ry, c);
        } else {
            cv_rect(x, ry, w, 1, c);
        }
    }
}
static void sub_bd_stars(int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t i;
    for (i = 0; i < 10; i++) {
        int32_t sx = x + (int32_t)((uint32_t)SUB_STARS[i * 2] * (uint32_t)w / 240u);
        int32_t sy = y + (int32_t)((uint32_t)SUB_STARS[i * 2 + 1] * (uint32_t)h / 240u);
        cv_pset(sx, sy, (i & 1) ? sub_mix(sub_tok(SUB_T_CYAN), sub_tok(SUB_T_BG), 35, 100)
                                : sub_mix(sub_tok(SUB_T_TEXT), sub_tok(SUB_T_BG), 20, 100));
    }
}
void sub_backdrop(uint32_t style, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t ph_q)
{
    if (style & SUB_BD_DUSK)
        sub_dusk_rows(x, y, w, h);
    if (style & SUB_BD_SUN) {
        if (!(style & SUB_BD_DUSK))
            sub_dusk_rows(x, y, w, h);                            /* the sun sits ON a dusk sky */
        sub_bd_sun(x, y, w, h);
    }
    if (style & SUB_BD_GRID)
        sub_bd_grid(x, y, w, h, ph_q);
    if (style & SUB_BD_STARS)
        sub_bd_stars(x, y, w, h);
}

/* ---- b.7 scanline texture <- every-Nth-row dimming (period-appropriate, cheap). Mechanism
 * pattern from CUdGEL's row conversion (odd-row dimming constant; vendor-lineage CODE never
 * enters SubCore — reference row 12); Skiff's mockup scanlines(k=0.72) is the mockup precedent.
 * House treatment (q2 RATIFIED): scanlines ON for BACKDROPS / visualisers only, OFF for
 * text-dense screens (legibility floor + the site's own moiré caution on exhibits). Cost: one
 * conditional per touched row — negligible. Canonical call: sub_scanlines(y0, y1, 3, 28)
 * (N=3, rows where (y-y0) % 3 == 2 dimmed to ~72 %). Call AFTER the backdrop, BEFORE text.
 * Operates on canvas rows (cv_oy must be 0 — normal canvas use). */
void sub_scanlines(int32_t y0, int32_t y1, uint32_t n, uint32_t dim_pct)
{
    int32_t y, x;
    uint32_t keep = dim_pct > 90u ? 10u : 100u - dim_pct;
    if (!n)
        n = 3u;
    for (y = y0; y < y1 && y < (int32_t)cv_h; y++) {
        if (y < 0 || (uint32_t)(y - y0) % n != n - 1u)
            continue;
        for (x = 0; x < (int32_t)cv_w; x++) {
            uint32_t idx = (uint32_t)y * cv_w + (uint32_t)x;
            uint16_t c = swap16(cv_px[idx]);
            uint32_t r = (c >> 11) * keep / 100u, g = ((c >> 5) & 63u) * keep / 100u, b = (c & 31u) * keep / 100u;
            cv_px[idx] = swap16((uint16_t)((r << 11) | (g << 5) | b));
        }
    }
}

/* ---- c.3 rolling-digit readout: the signature "beautiful FM-1" move, owned as a kit
 * primitive. Rules ADAPTED per attribution row 1 (Felucca, GPL-3.0-only): ROLL_FRAMES 9
 * (~135 ms at the ~15 ms main-loop frame), ones place first, each place one frame later, all
 * ending together ON A FRAME EQUAL TO THE STATIC RENDER; retarget mid-roll; snap to static when
 * a change lands within ROLL_SNAP 3 frames (~45 ms), when the shape/length changes, or on page
 * change. Tabular FONT_L digits (Share Tech Mono 32 px, q6): uniform 16 px advance with the ink
 * inside the cell (measured: digits ink x in [pen+2, pen+13], advance 16), so the filmstrip
 * composite never bleeds across places. THE ISR NEVER DRAWS: tick from the main loop.
 * Deviation from the spec §api sketch (documented): the sketched one-call sub_roll_text(field,
 * value) is split into set/tick/draw because retained-mode canvas + "ISR never draws" demand
 * explicit stepping; sub_roll_text() is kept as the set() convenience alias. */
#define SUB_ROLL_FRAMES 9
#define SUB_ROLL_SNAP   3
#define SUB_ROLL_FIELDS 4
#define SUB_ROLL_LEN    12

typedef struct {
    char cur[SUB_ROLL_LEN + 1];        /* the value now shown (settled) */
    char prev[SUB_ROLL_LEN + 1];       /* the value it rolled from */
    uint8_t nd, np;                    /* lengths of cur / prev */
    uint8_t span;                      /* highest staggered place index (frames beyond 9) */
    uint16_t frame, total;             /* ticks elapsed / ticks this roll needs */
    uint8_t active;
} sub_roll_t;
static sub_roll_t sub_roll[SUB_ROLL_FIELDS];

static void sub_str_cpy(char *d, const char *s, uint32_t n)   /* kit-local: no libc string deps */
{
    uint32_t k;
    for (k = 0; k < n; k++)
        d[k] = s[k];
    d[n] = 0;
}
static uint32_t sub_str_len(const char *s, uint32_t max)
{
    uint32_t n = 0;
    while (n < max && s[n])
        n++;
    return n;
}
static uint32_t sub_str_eq(const char *a, const char *b, uint32_t n)
{
    uint32_t k;
    for (k = 0; k < n; k++)
        if (a[k] != b[k])
            return 0;
    return 1;
}

/* Set a field's value. Returns 1 if a roll started, 0 if nothing moved (same string) or it
 * snapped straight to static (ANIM OFF, length/shape change, or a retarget inside the snap
 * window). Page change: snap first (sub_roll_snap) or let the length rule snap it. */
int32_t sub_roll_set(uint32_t field, const char *value)
{
    sub_roll_t *f;
    uint32_t k, n, hi = 0;
    if (field >= SUB_ROLL_FIELDS || !value)
        return 0;
    f = &sub_roll[field];
    n = sub_str_len(value, (uint32_t)SUB_ROLL_LEN);
    if (n == f->nd && n == f->np && sub_str_eq(f->cur, value, n))
        return 0;                                          /* nothing moved */
    /* snap conditions: ANIM OFF, length change, or a retarget inside the snap window */
    if (sub_anim_off || n != f->nd || (f->active && f->frame <= (uint16_t)SUB_ROLL_SNAP)) {
        sub_str_cpy(f->cur, value, n);
        f->nd = (uint8_t)n;
        sub_str_cpy(f->prev, f->cur, n);
        f->np = (uint8_t)n;
        f->span = 0;
        f->frame = 0;
        f->total = 0;
        f->active = 0;
        return 0;
    }
    sub_str_cpy(f->prev, f->cur, f->nd < n ? f->nd : n);    /* roll: prev -> cur, ones place first */
    f->np = (uint8_t)(f->nd < n ? f->nd : n);
    sub_str_cpy(f->cur, value, n);
    f->nd = (uint8_t)n;
    for (k = 0; k < n; k++) {                               /* stagger = place index from the RIGHT */
        uint32_t place = n - 1u - k;
        char oc = place < (uint32_t)f->np ? f->prev[f->np - 1u - place] : 0;
        if (oc != f->cur[k] && place > hi)
            hi = place;                                     /* last place that actually moves */
    }
    f->span = (uint8_t)hi;
    f->total = (uint16_t)(SUB_ROLL_FRAMES + hi);
    f->frame = 0;
    f->active = 1;
    return 1;
}
int32_t sub_roll_text(uint32_t field, const char *value)    /* spec-sketch convenience alias */
{
    return sub_roll_set(field, value);
}
void sub_roll_snap(uint32_t field)                          /* page change / instant settle */
{
    if (field < SUB_ROLL_FIELDS) {
        sub_roll[field].np = sub_roll[field].nd;
        sub_str_cpy(sub_roll[field].prev, sub_roll[field].cur, sub_roll[field].nd);
        sub_roll[field].active = 0;
        sub_roll[field].frame = 0;
        sub_roll[field].total = 0;
        sub_roll[field].span = 0;
    }
}
/* Step the animation. Call ONCE per main-loop pass (~15 ms => ROLL_FRAMES 9 ~= 135 ms, c.3).
 * Never from the ISR; under budget pressure SKIP the tick (the roll just takes a pass longer —
 * pixels never block sound). Frame counts 1..total: the frame AT total has every place fully
 * landed (film offset 32) and IS the static composition; the NEXT tick settles the field. */
void sub_roll_tick(uint32_t field)
{
    if (field >= SUB_ROLL_FIELDS)
        return;
    if (sub_roll[field].active) {
        sub_roll[field].frame++;
        if (sub_roll[field].frame > sub_roll[field].total) {
            sub_str_cpy(sub_roll[field].prev, sub_roll[field].cur, sub_roll[field].nd);
            sub_roll[field].np = sub_roll[field].nd;
            sub_roll[field].active = 0;
            sub_roll[field].frame = 0;
            sub_roll[field].total = 0;
            sub_roll[field].span = 0;
        }
    }
}
int32_t sub_roll_active(uint32_t field) { return field < SUB_ROLL_FIELDS ? (int32_t)sub_roll[field].active : 0; }
void sub_roll_init(uint32_t field)                           /* fresh field: nothing shown yet */
{
    if (field < SUB_ROLL_FIELDS) {
        sub_roll[field].cur[0] = 0;
        sub_roll[field].prev[0] = 0;
        sub_roll[field].nd = 0;
        sub_roll[field].np = 0;
        sub_roll[field].span = 0;
        sub_roll[field].frame = 0;
        sub_roll[field].total = 0;
        sub_roll[field].active = 0;
    }
}

/* One glyph row of a face, alpha-blended exactly like cv_text (4-bit nibbles, 16-step ramp),
 * emitted for one screen row — our clipped-glyph emitter (the cv_text row loop re-shaped for
 * the filmstrip; same lineage technique, our adaptation). gi = glyph index (post glyph()). */
static void sub_glyph_row(const felucca_font_t *f, uint32_t gi, int32_t x, int32_t y_screen,
                          int32_t gy, const uint16_t *ramp)
{
    uint32_t w = f->bw[gi], bpr = (w + 1u) / 2u, gx;
    const uint8_t *gd = f->data + f->off[gi] + (uint32_t)gy * bpr;
    for (gx = 0; gx < w; gx++) {
        uint32_t v = gd[gx / 2u];
        v = (gx & 1u) ? (v & 15u) : (v >> 4);
        if (v)
            cv_pset(x - (int32_t)f->pad + (int32_t)gx, y_screen, ramp[v]);
    }
}
/* Draw a field. x_right = right edge of the readout (places lay out right-to-left, tabular
 * 16 px), y = top of the 32 px cell band, c = ink, bg = what the animated cells are cleared to
 * (the card fill — the roll OWNS its strip: Felucca's clip-to-value-strip law, c.2 law 5).
 * Returns the left edge. Inactive / ANIM OFF: the plain static render — and the roll's last
 * frame produces THESE EXACT PIXELS (golden-asserted: kit_roll_end == kit_static_ref). */
int32_t sub_roll_draw(uint32_t field, int32_t x_right, int32_t y, uint16_t c, uint16_t bg)
{
    sub_roll_t *f;
    uint32_t k, gi, a;
    uint16_t ramp[16];
    uint32_t r = c >> 11, g = (c >> 5) & 63u, b = c & 31u;
    int32_t n, x_left;
    if (field >= SUB_ROLL_FIELDS)
        return x_right;
    f = &sub_roll[field];
    n = (int32_t)f->nd;
    x_left = x_right - n * 16;
    for (a = 0; a < 16u; a++)                                 /* cv_text's ramp, rebuilt per call */
        ramp[a] = (uint16_t)(((r * a / 15u) << 11) | ((g * a / 15u) << 5) | (b * a / 15u));
    if (!f->active || sub_anim_off) {
        cv_text(x_left, y, &FONT_L, f->cur, c);
        return x_left;
    }
    for (k = 0; k < (uint32_t)n; k++) {
        int32_t cx = x_left + k * 16;                         /* place k from the LEFT */
        uint32_t stagger = (uint32_t)n - 1u - (uint32_t)k;    /* place index from the RIGHT */
        uint32_t pk, t_q;
        int32_t off, vr, gy;
        char nc = f->cur[k];
        char oc = stagger < (uint32_t)f->np ? f->prev[f->np - 1u - stagger] : 0;
        if (oc == nc) {                                       /* unchanged place: static, no film */
            if (nc) {
                gi = glyph(&FONT_L, (uint8_t)nc);
                cv_rect(cx, y, 16, 32, bg);
                for (gy = 0; gy < (int32_t)FONT_L.h; gy++)
                    sub_glyph_row(&FONT_L, gi, cx, y, gy, ramp);
            }
            continue;
        }
        if (f->frame <= stagger) {                             /* this place has not started yet */
            cv_rect(cx, y, 16, 32, bg);
            if (oc) {
                gi = glyph(&FONT_L, (uint8_t)oc);
                for (gy = 0; gy < (int32_t)FONT_L.h; gy++)
                    sub_glyph_row(&FONT_L, gi, cx, y, gy, ramp);
            }
            continue;
        }
        pk = f->frame - stagger;
        if (pk > (uint32_t)SUB_ROLL_FRAMES)
            pk = (uint32_t)SUB_ROLL_FRAMES;
        t_q = pk * 255u / (uint32_t)SUB_ROLL_FRAMES;
        off = (int32_t)((sub_ease(t_q) * 32u + 128u) / 255u);  /* 0..32 px film offset */
        cv_rect(cx, y, 16, 32, bg);                            /* the cell IS the clip */
        /* filmstrip: old glyph on film rows 0..31, new glyph on film rows 32..63; the viewport
         * shows film rows [off, off+32) — old exits up, new enters from below. */
        if (oc) {
            gi = glyph(&FONT_L, (uint8_t)oc);
            for (gy = 0; gy < (int32_t)FONT_L.h; gy++) {
                vr = gy - off;
                if (vr >= 0 && vr < 32)
                    sub_glyph_row(&FONT_L, gi, cx, y + vr, gy, ramp);
            }
        }
        if (nc) {
            gi = glyph(&FONT_L, (uint8_t)nc);
            for (gy = 0; gy < (int32_t)FONT_L.h; gy++) {
                vr = 32 + gy - off;
                if (vr >= 0 && vr < 32)
                    sub_glyph_row(&FONT_L, gi, cx, y + vr, gy, ramp);
            }
        }
    }
    return x_left;
}

#endif /* KIT_UI_H */