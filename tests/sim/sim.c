/* SPDX-License-Identifier: GPL-3.0-only */
/* SubCore in a browser tab (pilot): the firmware's own sources — firmware/src/dinghy.c and everything below it,
 * UNCHANGED — compiled to WebAssembly by tests/sim/build.sh (zig cc, wasm32-freestanding + Binaryen Asyncify).
 * The pattern is OberVave's web/sim/sim.c retargeted to SubCore's tests/host.c fake (research:
 * SubFM-1-wasm-study/WASM-STRATEGY.md §2; the Asyncify park/rewind shape below is from the study's §2.4
 * micro-proof, which ran bit-exact on this exact toolchain pair).
 *
 * WHY THE PARK LIVES HERE, NOT IN platform_poll: on the host rig, tests/host.c OWNS platform_poll (the script
 * clock + the 256-frame ISR-block renderer) and it is static — the sim cannot redefine it without editing the
 * rig (forbidden: additive-only). But host.c calls two libc functions per rendered block that the sim DOES own:
 *   - realloc(wav, ...)  — once per 256-frame audio block (tests/host.c:354), the ISR's take-turns seam;
 *   - exit(0)            — once, at end_ms (tests/host.c:382), the terminal seam.
 * So: step mode parks the coroutine at each block boundary inside the realloc shim (proving repeated
 * park/rewind on the real app, block granularity ≈ 5.8 ms of audio), and run mode lets the script execute to
 * completion in one synchronous drive, escaped by the exit() shim's unwind. Both seams are host.c's own
 * contract; neither edits it. Per-MILLIsecond parking would need a call inside platform_poll — a documented
 * future step (T2.3/E2), not this pilot.
 *
 * The libc surface host.c needs (stdio/stdlib/string) is shimmed over a never-freed bump arena + in-memory
 * FILE captures: fopen("r") serves the script text uploaded by the harness; fopen("wb") captures what
 * write_wav/write_ppm would have written to disk, exported for byte-comparison against the native rig's WAV.
 * Nothing here touches firmware/src, tests/host.c, tools/build.py, store.h, or any workflow. */

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#define EXPORT __attribute__((used, visibility("default")))

/* ---- Asyncify (Binaryen --asyncify turns these imports into module-owned exports; node instantiates with {}) */
__attribute__((import_module("asyncify"), import_name("start_unwind"))) void asyncify_start_unwind(void *p);
__attribute__((import_module("asyncify"), import_name("stop_unwind"))) void asyncify_stop_unwind(void);
__attribute__((import_module("asyncify"), import_name("start_rewind"))) void asyncify_start_rewind(void *p);
__attribute__((import_module("asyncify"), import_name("stop_rewind"))) void asyncify_stop_rewind(void);

/* ---- the shim headers (tests/sim/shim) declare the libc surface host.c uses; definitions follow further down */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the app, unchanged: dinghy.c -> platform.c -> (DINGHY_HOST) tests/host.c + gfx.c + store.h + kits ---- */
#include "../../firmware/src/dinghy.c"

/* ============================== shared driver state (declared before its users: realloc parks, exit escapes) === */
static struct { void *pos, *end; } aco;               /* the parked loop's locals go here (Asyncify's data) */
static uint8_t aco_stack[65536] __attribute__((aligned(8)));   /* raised from the micro-proof's 16 KB: the real
                                                                  app_main + platform_poll + write_* frames are deeper */
static volatile uint32_t parked, booted, finished, in_coroutine, sim_step_mode, park_count, exit_code, init_done;

/* ============================== bump arena (malloc/calloc/realloc/free) ============================== */
/* host.c only ever GROWS its wav buffer (realloc per block) and never frees; captures grow too. A never-freed
 * arena with geometric realloc is therefore exact for this workload. 8 MB covers scripts up to ~45 s of audio
 * plus their PPM captures (docs/WASM-SIM-PILOT.md, memory ceilings). Out-of-arena = malloc/realloc return 0 and
 * host.c's own fopen-failure path (perror + exit) fires: loud, never silent. */
#define SIM_ARENA (8u * 1024u * 1024u)
static uint8_t sim_arena[SIM_ARENA] __attribute__((aligned(8)));
static uint32_t sim_arena_cur;

static uint32_t align8(uint32_t n) { return (n + 7u) & ~7u; }

static void *arena_block(uint32_t need)
{
    if (sim_arena_cur + need > SIM_ARENA)
        return 0;
    void *b = sim_arena + sim_arena_cur;
    sim_arena_cur += need;
    return b;
}
EXPORT uint32_t sim_oom(void) { return sim_arena_cur >= SIM_ARENA ? 1 : 0; }

void *malloc(size_t n)
{
    void *b = arena_block(align8((uint32_t)n) + 8u);
    if (!b)
        return 0;
    *(uint32_t *)b = align8((uint32_t)n);             /* capacity of the data area (the header is 8 B) */
    return (uint8_t *)b + 8;
}
void *calloc(size_t n, size_t sz)
{
    void *p = malloc(n * sz);
    if (p)
        memset(p, 0, n * sz);
    return p;
}
/* noinline is LOAD-BEARING: Binaryen's Asyncify unwinds through real CALL boundaries — it inserts state checks
 * after each call site. With -O2 clang merged app_main + host.c's platform_poll + realloc into one giant
 * function, erasing the call boundary at start_unwind: the unwind could not escape, and the run trapped at the
 * function-end assertion (observed 2026-12-23: full render done, then RuntimeError: unreachable). The same
 * attribute makes obervave's platform_poll ("Asyncify instruments the callers of the function that unwinds"). */
__attribute__((noinline)) void *realloc(void *p, size_t n)
{
    void *r;
    /* Idempotence insurance: when Asyncify resumes a parked coroutine, the suspended function's body can be
     * re-entered from the top (the parked/else toggle below depends on that shape — study §2.4 micro-proof).
     * The allocation must therefore be side-effect-free on a repeat: memoize the last (p, n) -> r answer and
     * hand it back WITHOUT touching the arena. The park toggle always runs, so the resume path resolves at
     * the same place under either resume semantics. */
    static void *last_p;
    static size_t last_n;
    static void *last_r;
    if (p == last_p && n == last_n && last_r)
        r = last_r;
    else {
        uint32_t cap = p ? *(uint32_t *)((uint8_t *)p - 8) : 0;
        if (p && (uint32_t)n <= cap)
            r = p;                                    /* fits: keep it (the accounting stays honest) */
        else {
            uint32_t want = align8((uint32_t)n) > cap * 2u ? align8((uint32_t)n) : cap * 2u;
            void *b = arena_block(want + 8u);
            if (!b)
                return 0;
            *(uint32_t *)b = want;
            r = (uint8_t *)b + 8;
            if (p)
                memcpy(r, p, cap < (uint32_t)n ? cap : (uint32_t)n);
        }
        last_p = p; last_n = n; last_r = r;
    }
    /* THE PARK (step mode): host.c calls realloc once per rendered 256-frame block — the ISR's take-turns seam.
     * Shape verbatim from the study's micro-proof poll_park. */
    if (sim_step_mode && in_coroutine && !finished) {
        if (!parked) {
            parked = 1;
            park_count++;
            asyncify_start_unwind(&aco);
        } else {
            parked = 0;
            asyncify_stop_rewind();
        }
    }
    return r;
}
void free(void *p) { (void)p; }                       /* the arena never frees — host.c never frees either */

/* ============================== string ops (-fno-builtin: the compiler's implicit struct copies call these) === */
void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *a = d; const uint8_t *b = s;
    while (n--) *a++ = *b++;
    return d;
}
void *memmove(void *d, const void *s, size_t n)
{
    uint8_t *a = d; const uint8_t *b = s;
    if (a < b)
        while (n--) *a++ = *b++;
    else {
        a += n; b += n;
        while (n--) *--a = *--b;
    }
    return d;
}
void *memset(void *d, int c, size_t n)
{
    uint8_t *a = d;
    while (n--) *a++ = (uint8_t)c;
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y) return *x - *y;
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
char *strcpy(char *d, const char *s) { size_t n = 0; while ((d[n] = s[n])) n++; return d; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (uint8_t)*a - (uint8_t)*b; }
int strncmp(const char *a, const char *b, size_t n) { while (n && *a && *a == *b) { a++; b++; n--; } return n ? (uint8_t)*a - (uint8_t)*b : 0; }
char *strchr(const char *s, int c) { while (*s && *s != (char)c) s++; return *s ? (char *)s : 0; }

/* ============================== stdio shim: script reader + write captures ============================== */
/* FILE kinds: READ = a cursor over the uploaded script text (fopen "r"); WRITE = a capture buffer (fopen "w*");
 * DISCARD = stdout/stderr sinks (host.c's log lines go nowhere in the sim — printf/fprintf/perror drop them). */
enum { FK_READ, FK_WRITE, FK_DISCARD };
struct sim_FILE {
    int kind;
    const char *p; size_t pos, len;                   /* READ */
    uint8_t *buf; size_t blen, bcap;                  /* WRITE */
    char name[96];                                    /* capture identity (for the exports/node) */
};
#define SIM_CAPTURES 32
static struct sim_FILE sim_caps[SIM_CAPTURES];
static uint32_t sim_ncaps;
static struct sim_FILE sim_discard = {.kind = FK_DISCARD};
FILE *stderr = &sim_discard, *stdout = &sim_discard;

#define SCRIPT_MAX (256u * 1024u)
static char sim_script[SCRIPT_MAX];
static uint32_t sim_script_len, sim_uploaded;

static struct sim_FILE *file_new(int kind, const char *name)
{
    struct sim_FILE *f = calloc(1, sizeof *f);
    if (!f)
        return 0;
    f->kind = kind;
    if (name) {
        size_t n = strlen(name);
        if (n >= sizeof f->name) n = sizeof f->name - 1;
        memcpy(f->name, name, n);
        f->name[n] = 0;
    }
    return f;
}
FILE *fopen(const char *name, const char *mode)
{
    if (mode[0] == 'r') {
        if (!sim_uploaded)
            return 0;                                 /* read_script: perror + exit(1); sim_boot pre-validates */
        struct sim_FILE *f = file_new(FK_READ, name);
        if (f) { f->p = sim_script; f->len = sim_script_len; }
        return f;
    }
    struct sim_FILE *f = file_new(FK_WRITE, name);    /* "wb" (wav/ppm) and "w" (film log, unused) both capture */
    if (f) {
        f->bcap = 4096;
        f->buf = malloc(f->bcap);
        if (!f->buf) { free(f); return 0; }
    }
    return f;
}
static int cap_append(struct sim_FILE *f, const void *p, size_t n)
{
    if (f->blen + n > f->bcap) {
        size_t want = f->bcap;
        while (want < f->blen + n) want *= 2;
        uint8_t *nb = malloc(want);
        if (!nb)
            return -1;
        memcpy(nb, f->buf, f->blen);
        free(f->buf);
        f->buf = nb;
        f->bcap = want;
    }
    memcpy(f->buf + f->blen, p, n);
    f->blen += n;
    return 0;
}
int fclose(FILE *fp)
{
    struct sim_FILE *f = fp;
    if (f->kind == FK_WRITE) {
        if (sim_ncaps < SIM_CAPTURES) {
            strcpy(sim_caps[sim_ncaps].name, f->name);
            sim_caps[sim_ncaps].buf = f->buf;         /* registered: ownership moves to sim_caps */
            sim_caps[sim_ncaps].blen = f->blen;
            sim_ncaps++;
            f->buf = 0;
        } else
            free(f->buf);                             /* (never happens: 32 captures >> a script's handful) */
    }
    free(f);
    return 0;
}
char *fgets(char *buf, int n, FILE *fp)
{
    struct sim_FILE *f = fp;
    if (f->kind != FK_READ || f->pos >= f->len || n <= 0)
        return 0;
    int i = 0;
    while (i < n - 1 && f->pos < f->len) {
        char c = f->p[f->pos++];
        buf[i++] = c;
        if (c == '\n')
            break;
    }
    buf[i] = 0;
    return buf;
}
int feof(FILE *fp) { struct sim_FILE *f = fp; return f->kind == FK_READ && f->pos >= f->len ? 1 : 0; }
int fflush(FILE *fp) { (void)fp; return 0; }
void perror(const char *s) { (void)s; }               /* (discarded — sim_boot pre-validates, so this never fires) */
int fputc(int c, FILE *fp)
{
    struct sim_FILE *f = fp;
    unsigned char b = (unsigned char)c;
    if (f->kind != FK_WRITE)
        return c;
    return cap_append(f, &b, 1) ? EOF : c;
}
size_t fwrite(const void *p, size_t sz, size_t n, FILE *fp)
{
    struct sim_FILE *f = fp;
    if (f->kind != FK_WRITE)
        return 0;
    return cap_append(f, p, sz * n) ? 0 : n;
}

/* ---- the mini format engine (snprintf + fprintf-to-capture). Surface host.c actually uses: %s %u %d %c %x %X
 * %o %i %%, with '-'/'0' flags, width, and h/l length modifiers accepted-and-ignored. No precision (unused). ---- */
static void fmt_put(uint8_t *out, size_t cap, size_t *n, int c)
{
    if (*n < cap)
        out[(*n)++] = (uint8_t)c;
}
static void fmt_num(uint8_t *out, size_t cap, size_t *n, unsigned long v, int base, int upper,
                    int neg, int width, int zero, int left)
{
    char tmp[24];
    int tl = 0, i;
    if (neg)
        tmp[tl++] = '-';
    const char *D = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do { tmp[tl++] = D[v % (unsigned)base]; v /= (unsigned)base; } while (v);
    if (left) {
        for (i = tl; i < width; i++) fmt_put(out, cap, n, ' ');
        for (i = 0; i < tl; i++) fmt_put(out, cap, n, (uint8_t)tmp[i]);
    } else if (zero) {
        for (i = 0; i < tl && tmp[i] != '-'; i++) fmt_put(out, cap, n, (uint8_t)tmp[i]);
        /* (sign first, then zeros, then digits — glibc's %-02d order; host.c's %02X has no sign) */
        if (tmp[0] == '-') fmt_put(out, cap, n, '-');
        for (i = tl; i < width; i++) fmt_put(out, cap, n, '0');
    } else {
        for (i = tl; i < width; i++) fmt_put(out, cap, n, ' ');
        for (i = 0; i < tl; i++) fmt_put(out, cap, n, (uint8_t)tmp[i]);
    }
}
static int do_format(uint8_t *out, size_t cap, const char *fmt, va_list ap)
{
    size_t n = 0;
    /* while(*fmt) with manual advance: a for-loop's trailing fmt++ would read ONE PAST the closing NUL after
     * a final conversion (observed 2026-12-23: garbage format bytes -> bogus va_arg -> corrupted state). */
    while (*fmt) {
        if (*fmt != '%') { fmt_put(out, cap, &n, (uint8_t)*fmt++); continue; }
        fmt++;
        int left = 0, zero = 0, width = 0;
        while (*fmt == '-' || *fmt == '0') { if (*fmt == '-') left = 1; else zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'h' || *fmt == 'l' || *fmt == 'z' || *fmt == 'j' || *fmt == 't') fmt++;
        char c = *fmt++;
        switch (c) {
        case 0: break;                               /* trailing '%': nothing emitted, stop */
        case '%': fmt_put(out, cap, &n, '%'); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            size_t sl = strlen(s);
            if (width && (int)sl > width) sl = (unsigned)width;
            if (!left)
                for (int i = (int)sl; i < width; i++) fmt_put(out, cap, &n, ' ');
            for (size_t i = 0; i < sl; i++) fmt_put(out, cap, &n, (uint8_t)s[i]);
            if (left)
                for (int i = (int)sl; i < width; i++) fmt_put(out, cap, &n, ' ');
            break;
        }
        case 'c': fmt_put(out, cap, &n, va_arg(ap, int)); break;
        case 'd': case 'i': {
            long v = va_arg(ap, long);
            int neg = v < 0;
            fmt_num(out, cap, &n, neg ? (unsigned long)(-(long)v) : (unsigned long)v, 10, 0, neg, width, zero, left);
            break;
        }
        case 'u': case 'x': case 'X': case 'o': {
            unsigned long v = va_arg(ap, unsigned long);
            int base = c == 'x' || c == 'X' ? 16 : c == 'o' ? 8 : 10;
            fmt_num(out, cap, &n, v, base, c == 'X', 0, width, zero, left);
            break;
        }
        default: fmt_put(out, cap, &n, '?'); break;  /* (never hit by host.c's formats) */
        }
        if (!c) break;
    }
    if (cap) {
        size_t last = n < cap ? n : cap - 1;
        out[last] = 0;
    }
    return (int)n;
}
int snprintf(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = do_format((uint8_t *)buf, cap, fmt, ap);
    va_end(ap);
    return r;
}
int fprintf(FILE *fp, const char *fmt, ...)
{
    va_list ap;
    struct sim_FILE *f = fp;
    int r;
    va_start(ap, fmt);
    if (f->kind == FK_WRITE) {
        char tmp[512];
        r = do_format((uint8_t *)tmp, sizeof tmp, fmt, ap);
        cap_append(f, tmp, (size_t)(r < (int)sizeof tmp ? r : (int)sizeof tmp - 1));
    } else
        r = 0;                                       /* stdout/stderr: dropped */
    va_end(ap);
    return r;
}
int printf(const char *fmt, ...) { (void)fmt; return 0; }   /* (host.c's log lines: nowhere to go — dropped whole) */

/* ---- sscanf: the subset read_script uses ("%u %15s", "%*u %*s %i|%d" with optional extra fields, widths, '*').
 * Semantics matched to glibc for THESE inputs; sim_selftest_sscanf() proves it against fixed expectations. ---- */
static int is_ws(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }
static int parse_uint(const char **sp, unsigned long *out, int base_auto)
{
    const char *s = *sp;
    int any = 0, neg = 0;
    for (;;) {
        if (*s == '-' && !any) { neg = 1; s++; any = 1; }
        else if (*s == '+' && !any) { s++; any = 1; }
        else break;
    }
    unsigned long v = 0;
    int base = 10;
    if (base_auto && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; any = 1; }
    else if (base_auto && s[0] == '0') { base = 8; any = 1; }
    for (; *s; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' :
                *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 :
                *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (d < 0 || d >= base) break;
        v = v * (unsigned)base + (unsigned)d;
        any = 1;
    }
    if (!any)
        return 0;
    *out = neg ? (unsigned long)(-(long)v) : v;
    *sp = s;
    return 1;
}
int sscanf(const char *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int count = -1, started = 0;
    /* while(*fmt) with manual advance — the for-loop version read ONE PAST the closing NUL after the last
     * conversion (observed 2026-12-23: phantom formats -> bogus va_arg -> arbitrary writes -> corrupted state
     * and a trap minutes later in the drive). */
    while (*fmt) {
        if (is_ws((uint8_t)*fmt)) {
            while (is_ws((uint8_t)*s)) s++;
            fmt++;
            continue;
        }
        if (*fmt != '%') {
            if (*s != *fmt) break;                   /* literal must match (none occur in host.c's formats) */
            s++;
            fmt++;
            continue;
        }
        fmt++;
        int supp = 0;
        if (*fmt == '*') { supp = 1; fmt++; }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'h' || *fmt == 'l' || *fmt == 'z' || *fmt == 'j' || *fmt == 't') fmt++;
        char c = *fmt;
        if (!c) break;
        fmt++;
        if (c == 's') {
            while (is_ws((uint8_t)*s)) s++;
            /* glibc/host.c contract: a SUPPRESSED conversion consumes no argument (host.c relies on this:
             * sscanf(line, "%*u %*s %i", (int*)&e.keys) passes one pointer for three conversions). */
            char *dst = supp ? 0 : va_arg(ap, char *);
            int i = 0;
            while (*s && !is_ws((uint8_t)*s) && (!width || i < width)) {
                if (dst)
                    dst[i] = *s;
                i++;
                s++;
            }
            if (dst)
                dst[i] = 0;
            if (!supp) count = (count < 0 ? 0 : count) + 1;
            started = 1;
            continue;
        }
        if (c == 'u' || c == 'd' || c == 'i') {
            unsigned long v = 0;
            const char *save = s;
            if (!parse_uint(&s, &v, c == 'i'))
                break;                               /* no conversion: glibc stops here */
            (void)save;
            if (!supp) {
                if (c == 'u') {
                    unsigned *dst = va_arg(ap, unsigned *);
                    *dst = (unsigned)v;
                } else {
                    int *dst = va_arg(ap, int *);
                    *dst = (int)v;
                }
                count = (count < 0 ? 0 : count) + 1;
            }
            started = 1;
            continue;
        }
        break;                                       /* unsupported conversion: stop (host.c never reaches here) */
    }
    va_end(ap);
    return started ? count : -1;                     /* (read_script only compares against the expected count) */
}

/* ============================== exit / getenv / atoi ============================== */
/* exit() is host.c's end_ms seam. Shape is VERBATIM the study's proven poll_park toggle (micro-proof §2.4, and
 * obervave web/sim/sim.c): set the flag, call start_unwind, fall off the end of the function. No `return`, no
 * __builtin_trap after it: an earlier version trapped when control came back from start_unwind instead of
 * unwinding, and the unreachable poisoned the escape (observed 2026-12-23: RuntimeError: unreachable at the
 * end-of-script seam with the whole render already done). Loudness lives in the harness instead: sim_done(),
 * sim_exit_code() and the captured WAV are checked by smoke.mjs / check_wasm_parity.py — a silent non-escape
 * shows up as finished-without-done or a missing capture, never as plausible audio. */
__attribute__((noinline)) void exit(int code)
{
    exit_code = (uint32_t)code;
    finished = 1;
    if (in_coroutine && !parked) {
        parked = 1;
        asyncify_start_unwind(&aco);
    }
    /* (if we are NOT in a drive — e.g. read_script's fopen-failure path — there is nothing to unwind: the
     * harness sees finished + exit_code != 0 and fails loudly. Exiting mid-render from outside a coroutine
     * cannot happen: every exit() call site in this build is reached from app_main, i.e. inside a drive.) */
}
int atoi(const char *s)
{
    int v = 0, neg = 0;
    while (is_ws((uint8_t)*s)) s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}
char *getenv(const char *name) { (void)name; return 0; }   /* (no environment in the sim: DINGHY_PERF stays off) */

/* ============================== the coroutine driver (micro-proof shape) ============================== */
static void sim_app(void) { app_main(); }
static void (*volatile sim_app_p)(void) = sim_app;   /* through a pointer: app_main never returns, so a direct call
                                                       would let the compiler drop what follows it (obervave trick) */

static void sim_drive(void)
{
    if (finished)
        return;
    if (!booted) {
        booted = 1;
        aco.pos = aco_stack;
        aco.end = aco_stack + sizeof aco_stack;
    } else
        asyncify_start_rewind(&aco);
    in_coroutine = 1;
    sim_app_p();
    in_coroutine = 0;
    asyncify_stop_unwind();
}

#define SIM_RUN_GUARD 20000000u                      /* one drive >= one 256-frame block; bounds any runaway */

/* ============================== exports for the harness ============================== */
EXPORT int sim_init(uint32_t rate)                   /* 44100 only (the engine's tables); obervave's contract */
{
    if (rate != FS)
        return -1;
    init_done = 1;
    return 0;
}
EXPORT uint32_t sim_rate(void) { return FS; }
EXPORT uint32_t sim_ms(void) { return fm1_ms; }
EXPORT int sim_done(void) { return (int)finished; }
EXPORT int sim_exit_code(void) { return (int)exit_code; }
EXPORT int sim_scratch(size_t n) { return (int)(intptr_t)malloc(n); }
EXPORT int sim_upload_script(int ptr, int len)       /* harness-written script text -> the fopen("r") backend */
{
    if (ptr <= 0 || len <= 0 || (size_t)len > SCRIPT_MAX)
        return -1;
    memcpy(sim_script, (const void *)(intptr_t)ptr, (size_t)len);
    sim_script_len = (uint32_t)len;
    sim_uploaded = 1;
    return 0;
}
EXPORT int sim_boot(void)                            /* read_script through host.c's OWN parser (unchanged) */
{
    if (!sim_uploaded || init_done != 1)
        return -1;
    read_script("sim-script");
    return 0;
}
EXPORT int sim_run(void)                             /* to completion: step mode off = one synchronous drive */
{
    uint32_t g = 0;
    while (!finished && g++ < SIM_RUN_GUARD)
        sim_drive();
    return finished ? 0 : (int)g;
}
EXPORT int sim_step(void)                            /* one park/resume cycle; 1 = parked for the next, 0 = done */
{
    if (finished)
        return 0;
    sim_step_mode = 1;
    sim_drive();
    return finished ? 0 : 1;
}
EXPORT void sim_set_step(int on) { sim_step_mode = (uint32_t)(on != 0); }
EXPORT uint32_t sim_park_count(void) { return park_count; }

EXPORT int16_t *sim_wav(void) { return wav; }        /* host.c's accumulated samples, int16 LRLR (as written) */
EXPORT uint32_t sim_wav_frames(void) { return wav_n; }
EXPORT uint16_t *sim_fb(void) { return fb; }         /* 240 x 240 RGB565 */
EXPORT uint32_t sim_fb_hash(void)                    /* FNV-1a over the framebuffer (obervave's shape) */
{
    uint32_t h = 2166136261u, i;
    const uint32_t *p = (const uint32_t *)fb;
    for (i = 0; i < 240u * 240u / 2u; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}
EXPORT uint32_t sim_capture_count(void) { return sim_ncaps; }
EXPORT int sim_capture_name(int i) { return i < (int)sim_ncaps ? (int)(intptr_t)sim_caps[i].name : -1; }
EXPORT int sim_capture_data(int i) { return i < (int)sim_ncaps ? (int)(intptr_t)sim_caps[i].buf : -1; }
EXPORT int sim_capture_len(int i) { return i < (int)sim_ncaps ? (int)sim_caps[i].blen : -1; }

EXPORT int sim_selftest_sscanf(void)                 /* direct proof of the riskiest shim piece (bitmask of passes) */
{
    int pass = 0, t;
    char what[16];
    unsigned u;
    int d1, d2;
    t = 0; u = 0;
    if (sscanf("6000 keys 0x4880", "%u %15s", &t, what) == 2 && t == 6000 && !strcmp(what, "keys")) pass |= 1;
    if (sscanf("6000 keys 0x4880", "%*u %*s %i", (int *)&u) == 1 && u == 0x4880u) pass |= 2;
    d1 = d2 = 0;
    if (sscanf("900 enc 4 -20", "%*u %*s %d %d", &d1, &d2) == 2 && d1 == 4 && d2 == -20) pass |= 4;
    u = 0; d1 = d2 = 0;
    if (sscanf("3500 midi 0xFA 0 0", "%*u %*s %i %u %u", &d1, &u, &d2) == 3 && d1 == 250 && u == 0 && d2 == 0) pass |= 8;
    d1 = d2 = 0;
    if (sscanf("1000 clock 128 240", "%*u %*s %u %u", (unsigned *)&d1, (unsigned *)&d2) == 2 && d1 == 128 && d2 == 240) pass |= 16;
    t = 0;
    if (sscanf("7900 btn 7", "%*u %*s %d", &t) == 1 && t == 7) pass |= 32;
    return pass;
}
