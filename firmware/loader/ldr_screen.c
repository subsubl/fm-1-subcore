/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 zvenson (from OberVave; the Firmware Hub's look)
 * Copyright (C) 2026 illuminus5 (Skiff: the idea, a loader that draws, its 5 x 7 letters and the order of things) */
/* The update loader's screen (loader.c; tests/ldr_screen_test.c). A unit whose install was cut off comes back to the
 * loader at every power-on and showed a black screen; now it shows the FirmWare's quiet picture and, while it writes,
 * only the percent:
 *   the night blue with three flat bars, pink, blue and violet (the same as the FirmWare's start screen, filled)
 *   while it writes: the percent in violet (the KIT's colour), nothing else; while it waits: the picture alone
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

/* ---- the picture: 240 x 240, the night blue and three flat bars (the same as the start screen of the FirmWare) ---- */
#define LDR_RGB(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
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
static void ldr_paint(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)   /* the whole picture, or a rectangle of it */
{
    ldr_cx0 = x0; ldr_cy0 = y0; ldr_cx1 = x1; ldr_cy1 = y1;
    ldr_fc(0, 0, 240, 240, LDR_BG);
    ldr_fc(24, 85, 192, 8, LDR_RGB(0xFF, 0x28, 0xBE));                  /* pink: the ARP */
    ldr_fc(24, 126, 192, 8, LDR_RGB(0x28, 0xC8, 0xFF));                 /* blue: the WAV */
    ldr_fc(24, 167, 192, 8, LDR_RGB(0xA0, 0x32, 0xFF));                 /* violet: the KIT */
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
        ldr_text(196, 3, LDR_RGB(0xA0, 0x32, 0xFF), t);   /* the percent in the KIT's violet */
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
