/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 zvenson (from OberVave; the Firmware Hub's look)
 * Copyright (C) 2026 illuminus5 (Skiff: the idea, a loader that draws, its 5 x 7 letters and the order of things) */
/* The update loader's screen (loader.c; tests/ldr_screen_test.c). A unit whose install was cut off comes back to the
 * loader at every power-on and showed a black screen; now it shows the FirmWare's quiet picture and, while it writes,
 * only the percent:
 *   a night sky with a few stars, a pink setting sun behind violet mountains, a blue grid on the ground (like the start screen
 *   of the emulator, without the shooting star)
 *   while it writes: the percent in pink (the ARP's colour), nothing else; while it waits: the picture alone
 *   if the install fails: "FAILED" in the same place
 * Drawn with lcd_fill only (rectangles), with the loader's own letters (the app area may be half written: never read),
 * before USB starts (USB is polled: the panel's ~0.3 s init would leave the host's enumeration unanswered).
 * FM-1 only (the SMK-37's stays dark).
 * LDR_COLOUR: the percent's colour (RGB565). */
#ifndef LDR_NAME
#define LDR_NAME "ARP WAV"
#endif
#ifndef LDR_COLOUR
#define LDR_COLOUR 0xFBF9u               /* pink #FF7DCD */
#endif
#ifndef LDR_COLOUR2
#define LDR_COLOUR2 0x755Fu              /* blue #70AAFF */
#endif
#define LDR_BG 0x0844u                   /* the night blue ground, #090B20 */
#define LDR_INK 0xEF5Eu                  /* the text, #E8E8F5 */
#define LDR_SUB 0x8C97u                  /* the grey, #8E92B8 */
/* the letters the screens use (others: a space): capitals, digits, % and the hub's address in small letters */
static const char LDR_CH[] = "ABCDEFGHIKLMNOPRSTUVWXY0123456789%abcefhimortuw.";
static const uint8_t LDR_FONT[sizeof LDR_CH - 1u][7] = {         /* rows, bit 4 the left dot */
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},   /* A B */
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E},   /* C D */
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},   /* E F */
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},   /* G H */
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},   /* I K */
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},   /* L M */
    {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}, {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},   /* N O */
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},   /* P R */
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},   /* S T */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},   /* U V */
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},   /* W X */
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},                                               /* Y */
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},   /* 0 1 */
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},   /* 2 3 */
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},   /* 4 5 */
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},   /* 6 7 */
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},   /* 8 9 */
    {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03},                                               /* % */
    {0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F}, {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E},   /* a b */
    {0x00, 0x00, 0x0E, 0x10, 0x10, 0x11, 0x0E}, {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E},   /* c e */
    {0x06, 0x09, 0x08, 0x1C, 0x08, 0x08, 0x08}, {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11},   /* f h */
    {0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E}, {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11},   /* i m */
    {0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E}, {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10},   /* o r */
    {0x08, 0x08, 0x1C, 0x08, 0x08, 0x09, 0x06}, {0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D},   /* t u */
    {0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},   /* w . */
};

static uint32_t ldr_missing;                        /* letters drawn as gaps: 0 (ldr_screen_test) */
static uint32_t ldr_len(const char *t)
{
    uint32_t n = 0;
    while (t[n])
        n++;
    return n;
}
static void ldr_text(uint32_t y, uint32_t s, uint16_t c, const char *t)   /* centred, a dot s x s px */
{
    uint32_t n = ldr_len(t), x, r, k, i, b;
    if (!n)
        return;
    for (x = (240u - (n * 6u - 1u) * s) / 2u; *t; t++, x += 6u * s) {
        for (k = 0; LDR_CH[k] && LDR_CH[k] != *t; k++)
            ;
        if (!LDR_CH[k]) {
            ldr_missing += *t != ' ';                   /* (a letter the font lacks: a gap) */
            continue;
        }
        for (r = 0; r < 7u; r++)
            for (i = 0; i < 5u; i = b) {                /* each run of dots in the row: one fill */
                for (; i < 5u && !(LDR_FONT[k][r] >> (4u - i) & 1u); i++)
                    ;
                for (b = i; b < 5u && (LDR_FONT[k][r] >> (4u - b) & 1u); b++)
                    ;
                if (b > i)
                    lcd_fill(x + i * s, y + r * s, (b - i) * s, s, c);
            }
    }
}

/* ---- the picture: 240 x 240, the horizon at y 134 ---- */
#define LDR_RGB(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
#define LDR_HZ 134u
static uint32_t ldr_cx0, ldr_cy0 = 0, ldr_cx1 = 240u, ldr_cy1 = 240u;     /* the clip: a part of the picture can be redrawn */
static void ldr_fc(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c)   /* a fill, cut to the clip */
{
    int32_t x1 = x + w, y1 = y + h;
    if (x < (int32_t)ldr_cx0) x = (int32_t)ldr_cx0;
    if (y < (int32_t)ldr_cy0) y = (int32_t)ldr_cy0;
    if (x1 > (int32_t)ldr_cx1) x1 = (int32_t)ldr_cx1;
    if (y1 > (int32_t)ldr_cy1) y1 = (int32_t)ldr_cy1;
    if (x1 > x && y1 > y)
        lcd_fill((uint32_t)x, (uint32_t)y, (uint32_t)(x1 - x), (uint32_t)(y1 - y), c);
}
static uint32_t ldr_mix(uint16_t a, uint16_t b, uint32_t t, uint32_t d)   /* a -> b, t / d of the way (RGB565, a channel at a time) */
{
    uint32_t ar = a >> 11, ag = (a >> 5) & 63u, ab = a & 31u, br = b >> 11, bg = (b >> 5) & 63u, bb = b & 31u;
    uint32_t r = (ar * (d - t) + br * t) / d, g = (ag * (d - t) + bg * t) / d, bl = (ab * (d - t) + bb * t) / d;
    return (r << 11) | (g << 5) | bl;
}
#define LDR_SKY0 LDR_RGB(0x09, 0x0B, 0x20)
#define LDR_SKY1 LDR_RGB(0x1D, 0x0F, 0x45)
#define LDR_SKY2 LDR_RGB(0x3B, 0x1D, 0x7A)
#define LDR_PINK LDR_RGB(0xFF, 0x7D, 0xCD)
#define LDR_BLUE LDR_RGB(0x70, 0xAA, 0xFF)
#define LDR_VIOLET LDR_RGB(0xA6, 0x6B, 0xFF)
#define LDR_MOUNT LDR_RGB(0x15, 0x0A, 0x30)
static uint16_t ldr_sky(uint32_t y)                 /* the sky's colour at a line: 3 stops over 134 lines */
{
    return y < 74u ? (uint16_t)ldr_mix(LDR_SKY0, LDR_SKY1, y, 74u) : (uint16_t)ldr_mix(LDR_SKY1, LDR_SKY2, y - 74u > 60u ? 60u : y - 74u, 60u);
}
static uint16_t ldr_ground(uint32_t y) { return (uint16_t)ldr_mix(LDR_RGB(0x12, 0x30, 0x6A), LDR_RGB(0x08, 0x0F, 0x2A), y - LDR_HZ, 106u); }
static const uint8_t RX1[7] = {0, 18, 34, 52, 70, 86, 100}, RH1[7] = {14, 30, 18, 40, 20, 12, 8};          /* the left mountains */
static const uint8_t RX2[7] = {140, 156, 176, 194, 210, 228, 239}, RH2[7] = {8, 18, 44, 24, 34, 16, 22};   /* the right ones */
static uint32_t ldr_ridge(const uint8_t *px, const uint8_t *ph, uint32_t x)   /* the height of a polyline at a column, x inside it */
{
    uint32_t k = 0, x0, x1, h0, h1;
    while (k < 5u && x > px[k + 1u]) k++;
    x0 = px[k]; x1 = px[k + 1u]; h0 = ph[k]; h1 = ph[k + 1u];
    if (x1 == x0) return h0;
    return h1 >= h0 ? h0 + (h1 - h0) * (x - x0) / (x1 - x0) : h0 - (h0 - h1) * (x - x0) / (x1 - x0);
}
static uint32_t ldr_h(uint32_t x, uint32_t *edge)   /* the mountains' height at a column; *edge: 1 if the violet line is drawn there */
{
    uint32_t h1 = x <= 100u ? ldr_ridge(RX1, RH1, x) : 8u * (240u - x) / 140u;
    uint32_t h2 = x < 140u ? 8u * x / 140u : ldr_ridge(RX2, RH2, x);
    *edge = (x <= 100u && h1 >= h2) || (x >= 140u && h2 >= h1);
    return h1 > h2 ? h1 : h2;
}
static uint32_t ldr_isqrt(uint32_t n)
{
    uint32_t r = 0;
    while ((r + 1u) * (r + 1u) <= n)
        r++;
    return r;
}
static void ldr_paint(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)   /* the whole picture, or a rectangle of it */
{
    uint32_t y, x, i, hp = 0, h, e;
    ldr_cx0 = x0; ldr_cy0 = y0; ldr_cx1 = x1; ldr_cy1 = y1;
    for (y = 0; y < LDR_HZ; y += 2u)                                     /* the sky: bands of 2 lines */
        ldr_fc(0, (int32_t)y, 240, 2, ldr_sky(y));
    for (i = 0; i < 46u; i++) {                                          /* the stars: fixed, dim, a little less as they go down */
        uint32_t sx = i * 97u % 240u, sy = i * 53u % 118u + 2u, kd = i % 3u, a = 60u * (150u - sy) / 150u;
        ldr_fc((int32_t)sx, (int32_t)sy, kd == 2u ? 2 : 1, 1, (uint16_t)ldr_mix(ldr_sky(sy), kd ? LDR_RGB(0xCF, 0xD8, 0xFF) : LDR_RGB(0xFF, 0x9F, 0xDC), a, 100u));
    }
    for (y = 83u; y < LDR_HZ; y++) {                                     /* the pink setting sun: a disc of 25, three stripes let the sky through */
        uint32_t dy = y > 108u ? y - 108u : 108u - y, w = ldr_isqrt(625u - dy * dy);
        uint16_t c = y < 108u ? (uint16_t)ldr_mix(LDR_RGB(0xFF, 0xC4, 0xE8), LDR_PINK, y - 83u, 25u) : (uint16_t)ldr_mix(LDR_PINK, LDR_RGB(0xA8, 0x3F, 0x93), y - 108u, 25u);
        if (y == 107u || (y >= 115u && y < 117u) || (y >= 124u && y < 127u))
            continue;
        ldr_fc((int32_t)(120u - w), (int32_t)y, (int32_t)(2u * w), 1, c);
    }
    for (x = 0; x < 240u; x++) {                                         /* the mountains: a column each, the violet line on top */
        h = ldr_h(x, &e);
        if (h > 1u) ldr_fc((int32_t)x, (int32_t)(LDR_HZ - h + 1u), 1, (int32_t)(h - 1u), LDR_MOUNT);
        if (e) {
            uint32_t top = h > hp ? h : hp, run = (h > hp ? h - hp : hp - h) + 1u;
            if (x == 0) { top = h; run = 1u; }
            ldr_fc((int32_t)x, (int32_t)(LDR_HZ - top), 1, (int32_t)run, LDR_VIOLET);
        }
        hp = h;
    }
    for (y = LDR_HZ; y < 240u; y += 4u)                                  /* the ground: bands of 4 lines */
        ldr_fc(0, (int32_t)y, 240, 4, ldr_ground(y));
    for (i = 0; i < 12u; i++) {                                          /* the grid: 12 lines across, closer and brighter as they come */
        y = LDR_HZ + 106u * i * i / 144u;
        ldr_fc(0, (int32_t)y, 240, 1, (uint16_t)ldr_mix(ldr_ground(y), LDR_BLUE, 30u + 70u * i / 12u, 100u));
    }
    for (i = 0; i <= 14u; i++)                                           /* 29 lines running to the horizon's middle */
        for (y = LDR_HZ; y < 240u; y++) {
            uint32_t xa = 120u + 3u * i + 43u * i * (y - LDR_HZ) / 106u, xb = 120u + 3u * i + 43u * i * (y + 1u - LDR_HZ) / 106u;
            uint16_t c = (uint16_t)ldr_mix(ldr_ground(y), LDR_BLUE, 60u, 100u);
            if (y < ldr_cy0 || y >= ldr_cy1) continue;
            ldr_fc((int32_t)xa, (int32_t)y, (int32_t)(xb > xa ? xb - xa : 1u), 1, c);
            if (i) ldr_fc((int32_t)(240u - xb), (int32_t)y, (int32_t)(xb > xa ? xb - xa : 1u), 1, c);
        }
    ldr_fc(0, (int32_t)LDR_HZ, 240, 1, LDR_BLUE);                        /* the horizon */
    ldr_cx0 = 0; ldr_cy0 = 0; ldr_cx1 = 240u; ldr_cy1 = 240u;
}

static uint32_t ldr_lit;                            /* the percent written */
static uint32_t ldr_pct = 0xFFFFu;                  /* the percent on the screen */
static uint8_t ldr_writing;                         /* a write is on */
static uint8_t ldr_idle = 1;                        /* waiting (not after a write, nor a failure) */
static uint32_t ldr_pos, ldr_next;                  /* (kept for the callers: the picture has no moving light) */
#define LDR_BX0 40u                                 /* the band of the percent / FAILED: redrawn from the picture each time */
#define LDR_BX1 200u
#define LDR_BY0 188u
#define LDR_BY1 224u
static void ldr_band(const char *t)
{
    ldr_paint(LDR_BX0, LDR_BY0, LDR_BX1, LDR_BY1);
    if (t)
        ldr_text(196, 3, LDR_COLOUR, t);
}
static void ldr_screen(void)
{
    lcd_init();                                     /* (the panel cleared, on) */
    ldr_paint(0, 0, 240u, 240u);
    lcd_sync();
}
static void ldr_anim(uint32_t ms)                   /* (the picture is still while it waits) */
{
    (void)ms; (void)ldr_pos; (void)ldr_next; (void)ldr_idle;
}
static void ldr_bar(uint32_t done, uint32_t total)
{
    uint32_t p = done * 100u / total;               /* (the app area * 100: below 2^32) */
    char t[5];
    uint32_t n = 0;
    if (p > 100u)
        p = 100u;
    if (!ldr_writing || p < ldr_lit) {              /* a write starts (again) */
        ldr_idle = 0;
        ldr_writing = 1;
        ldr_pct = 0xFFFFu;
    }
    ldr_lit = p;
    if (p == ldr_pct)                               /* (the number only when it changes: few fills) */
        return;
    ldr_pct = p;
    if (p >= 100u)
        t[n++] = '1';
    if (p >= 10u)
        t[n++] = (char)('0' + p / 10u % 10u);
    t[n++] = (char)('0' + p % 10u);
    t[n++] = '%';
    t[n] = 0;
    ldr_band(t);
    lcd_sync();
}
static void ldr_failed(void)                        /* a session that wrote nothing or stopped: the way out */
{
    ldr_band("FAILED");
    lcd_sync();
    ldr_pct = 0xFFFFu;
    ldr_writing = 0;
    ldr_idle = 0;
}
