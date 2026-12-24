/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* hub_selftest_host.c — Capability Hub PR-2 HOST harness (CI leg).
 *
 *   cc -DFM1_CAPS_HOST_SIM -DFM1_CAP_HWFFT -DFM1_CAP_CRC \
 *      -Ifirmware/hal -Ifirmware/src -o build/host/hub_selftest_host tests/caps/hub_selftest_host.c
 *   build/host/hub_selftest_host        (exit 0 = all checks passed; deterministic stdout)
 *
 * WHAT THIS PROVES (and what it deliberately does NOT):
 *   PROVED here, off-target, deterministically:
 *     1. the HAL register WRITE SEQUENCE for JL_FFT matches the transcribed SDK
 *        driver order exactly (CON=0 -> CADR=&cfg -> CON=start -> spin -> clr),
 *        observed through the sim write-hook, in order;
 *     2. ZERO-COPY: the config block the engine would DMA-read carries the
 *        CALLER's buffer addresses verbatim (the hook dereferences CADR and
 *        compares) -- no staging copy exists anywhere in the path;
 *     3. SAME_ADR folding: in-place fires carry bit0 in the config word
 *        (jl_fft.c:89/:745-753 semantics), out-of-place fires do not;
 *     4. the internal-RAM invariant REFUSES loudly: out-of-window operands ->
 *        -1 EADDR with ZERO register writes; misaligned -> -2 EALIGN with zero
 *        writes; unsupported size -> -3 before any bus traffic; a wedged bus
 *        -> -4 EBUSY within the (test-overridden) spin bound;
 *     5. the CRC SERVICE LAYER end-to-end: the sim hook emulates the DECODED
 *        engine semantics (REG <- init ; FIFO bytes accumulate poly 0x1021
 *        MSB-first ; REG read) -- an independent model of the silicon derived
 *        from the SDK's own driver disassembly -- and fm1_caps_crc16() driven
 *        through OUR service layer must reproduce every committed vector
 *        EXACTLY (checksums have no tolerance), including the published
 *        family check value "123456789" -> 0x31C3 and the chained form.
 *   NOT proved here (honest boundary, ledger §5.5): the NUMERICAL behaviour of
 *   the real silicon engines. That is the bench leg's job (device selftest +
 *   tests/caps/BENCH-RESULTS.md); until an iron run exists, silicon figures
 *   stay [E]/[V] labelled. The CRC engine MODEL above is semantics-transcribed
 *   from the vendor driver, not invented -- but a model is still a model.
 *
 * Determinism: fixed vectors, no timing dependence in assertions, stable
 * output order -- run twice, stdout must be byte-identical (asserted by
 * tests/caps_test.py).
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Host-test spin-bound override: the device hang-guard bound (1<<22) would make
 * the wedged-bus EBUSY-refusal proof expensive off-target; (1<<18) iterations
 * prove the SAME code path cheaply (bounded spins, never an infinite loop --
 * house rule). fm1_caps.h honours a pre-defined value via its #ifndef, so this
 * must precede the includes. Written as a bit-expression on purpose: lab scripts
 * pass magic numbers poorly through shells. */
#define FM1_CAPS_FFT_SPIN_BOUND (1u << 18)

#include "caps_hub.h"
#include "caps_vectors.h"

#if !(defined(FM1_CAPS_HOST_SIM) && defined(FM1_CAP_HWFFT) && defined(FM1_CAP_CRC))
#error "build with -DFM1_CAPS_HOST_SIM -DFM1_CAP_HWFFT -DFM1_CAP_CRC (see header)"
#endif

/* ---- sim substrate ---------------------------------------------------------- */
volatile uint32_t fm1_caps_sim_regs[FM1_CAPS_R_COUNT];
uintptr_t fm1_caps_sim_ram_lo, fm1_caps_sim_ram_hi;

/* write recorder + engine models */
#define ST_MAX_WRITES 8192
static struct { int id; uint32_t val; } st_writes[ST_MAX_WRITES];
static int st_nwrites;
static int st_hook_fft_done = 1;        /* 1: raise completion bit; 0: wedge the bus */
static int st_hook_fail;                /* sticky: a scenario violated its contract */

/* the decoded-engine CRC model: REG <- init, FIFO bytes shift poly 0x1021
 * MSB-first (transcribed from cpu.a crc16.c.o semantics; family confirmed by
 * the SDK's crc16_sw and by build.py/ota.c's CRC16) */
static uint16_t st_crc_model = 0;
static int st_crc_seen_init = 0;

void fm1_caps_sim_hook(int id, uint32_t val)
{
    if (st_nwrites < ST_MAX_WRITES) {
        st_writes[st_nwrites].id = id;
        st_writes[st_nwrites].val = val;
    }
    st_nwrites++;
    if (id == FM1_CAPS_R_FFT_CON && (val & (1u << 8)) && (val & 1u)) {
        if (st_hook_fft_done)
            fm1_caps_sim_regs[FM1_CAPS_R_FFT_CON] |= (1u << 7);   /* done */
        /* wedged otherwise: the spin bound must catch it (-4 EBUSY) */
    }
    if (id == FM1_CAPS_R_CRC_REG) {
        st_crc_model = (uint16_t)val;
        st_crc_seen_init = 1;
    }
    if (id == FM1_CAPS_R_CRC_FIFO && st_crc_seen_init) {
        uint16_t c = st_crc_model;
        c ^= (uint16_t)(val & 0xFF) << 8;
        for (int k = 0; k < 8; k++)
            c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
        st_crc_model = c;
        fm1_caps_sim_regs[FM1_CAPS_R_CRC_REG] = st_crc_model;     /* engine updates REG */
    }
}

static void st_reset_writes(void) { st_nwrites = 0; st_crc_seen_init = 0; }

static int st_check(int cond, const char *what)
{
    printf("hub host: %-72s %s\n", what, cond ? "ok" : "FAIL");
    if (!cond)
        st_hook_fail = 1;
    return cond;
}

/* ---- scenario helpers -------------------------------------------------------- */
static int32_t buf_a[2048] __attribute__((aligned(4)));
static int32_t buf_b[2048] __attribute__((aligned(4)));

static void st_arm_window(void)
{
    /* cover EVERY static the fired path may legitimately touch (operand buffers
     * AND the HAL config block), with slack -- the window is the simulator's
     * stand-in for internal SRAM, nothing more */
    uintptr_t addrs[] = {(uintptr_t)buf_a, (uintptr_t)buf_b,
                         (uintptr_t)&fm1_caps_fft_cfg};
    uintptr_t lo = addrs[0], hi = addrs[0] + sizeof buf_a;
    for (int i = 1; i < 3; i++) {
        if (addrs[i] < lo)
            lo = addrs[i];
        uintptr_t end = addrs[i] + ((i == 2) ? sizeof fm1_caps_fft_cfg : sizeof buf_a);
        if (end > hi)
            hi = end;
    }
    fm1_caps_sim_ram_lo = lo - 4096;
    fm1_caps_sim_ram_hi = hi + 4096;
}

/* find the (id,val) pair at index i, asserting existence */
static int st_write_at(int i, int id, uint32_t val)
{
    return i < st_nwrites && st_writes[i].id == id && st_writes[i].val == val;
}

/* ---- 1+2+3: FFT sequence, zero-copy, SAME_ADR -------------------------------- */
static void st_fft_sequence(void)
{
    st_arm_window();
    for (int i = 0; i < 256; i++) {
        buf_a[i] = fm1cv_TONE256_COMPLEX_in[i];
        buf_b[i] = 0x5A5AA5A5;
    }
    st_reset_writes();
    int rc = fm1_caps_fft_run(buf_a, buf_b, FM1CV_TONE256_COMPLEX_N, 0, 0);
    st_check(rc == 0, "fft: out-of-place fire completes (rc==0)");
    /* exact write sequence: CON=0, CADR=&cfg, CON=start(1<<8|1), CON|=clr(1<<6) */
    st_check(st_nwrites >= 4 &&
             st_write_at(0, FM1_CAPS_R_FFT_CON, 0) &&
             st_write_at(2, FM1_CAPS_R_FFT_CON, (1u << 8) | (1u << 0)) &&
             (st_writes[3].id == FM1_CAPS_R_FFT_CON) &&
             (st_writes[3].val & (1u << 6)),
             "fft: write sequence CON=0 -> CADR -> start -> clr (SDK order)");
    /* zero-copy: the CADR value points at the config block carrying OUR addresses */
    st_check(st_write_at(1, FM1_CAPS_R_FFT_CADR,
                         (uint32_t)(uintptr_t)&fm1_caps_fft_cfg) &&
             fm1_caps_fft_cfg.iadr == (uint32_t)(uintptr_t)buf_a &&
             fm1_caps_fft_cfg.oadr == (uint32_t)(uintptr_t)buf_b &&
             fm1_caps_fft_cfg.null == 0,
             "fft: ZERO-COPY -- config block carries caller addresses verbatim");
    /* config word: tone256 complex forward == SDK COMPLEX_FFT256_CONFIG, no SAME_ADR */
    st_check(fm1_caps_fft_cfg.con == FM1_FFT_COMPLEX_FFT256_CONFIG,
             "fft: config word == SDK COMPLEX_FFT256_CONFIG (out-of-place)");
    /* in-place fire folds SAME_ADR */
    st_reset_writes();
    rc = fm1_caps_fft_run(buf_a, buf_a, FM1CV_TONE256_COMPLEX_N, 0, 0);
    st_check(rc == 0 && (fm1_caps_fft_cfg.con & FM1_CAPS_FFT_SAME_ADR) &&
             fm1_caps_fft_cfg.iadr == fm1_caps_fft_cfg.oadr,
             "fft: in-place fire folds SAME_ADR (bit0) -- jl_fft.c:89 semantics");
    /* inverse direction bit lands in the config word (backward bit2 per drv header) */
    st_reset_writes();
    rc = fm1_caps_fft_run(buf_a, buf_b, FM1CV_TONE256_COMPLEX_N, 1, 0);
    st_check(rc == 0 && (fm1_caps_fft_cfg.con & (1u << 2)) &&
             fm1_caps_fft_cfg.con == FM1_FFT_COMPLEX_IFFT256_CONFIG,
             "fft: inverse fire carries the backward config (IFFT256 word)");
    /* real-domain selection: 1024-pt real forward == REAL_FFT1024_CONFIG */
    st_reset_writes();
    rc = fm1_caps_fft_run(buf_a, buf_b, FM1CV_TONE1024_REAL_N, 0, 1);
    st_check(rc == 0 && fm1_caps_fft_cfg.con == FM1_FFT_REAL_FFT1024_CONFIG,
             "fft: real 1024 selects REAL_FFT1024_CONFIG (16262-cyc family anchor size)");
}

/* ---- 4: refusal paths (loud, zero bus traffic) -------------------------------- */
static void st_fft_refusals(void)
{
    st_arm_window();
    /* EADDR: operand outside the simulated internal-RAM window */
    st_reset_writes();
    int rc = fm1_caps_fft_run((const void *)0x02001000, buf_b, FM1CV_TONE256_COMPLEX_N, 0, 0);
    st_check(rc == -1 && st_nwrites == 0,
             "refusal: XIP operand -> -1 EADDR with ZERO register writes");
    /* EALIGN: misaligned operand */
    st_reset_writes();
    rc = fm1_caps_fft_run((const void *)((uintptr_t)buf_a + 1), buf_b,
                          FM1CV_TONE256_COMPLEX_N, 0, 0);
    st_check(rc == -2 && st_nwrites == 0,
             "refusal: misaligned operand -> -2 EALIGN with ZERO register writes");
    /* unsupported size: refused BEFORE any bus traffic */
    st_reset_writes();
    rc = fm1_caps_fft_run(buf_a, buf_b, 768, 0, 0);
    st_check(rc == -3 && st_nwrites == 0,
             "refusal: unsupported size 768 -> -3, engine never touched");
    /* EBUSY: wedged bus must hit the (test-bound) spin limit, not hang */
    st_arm_window();
    st_hook_fft_done = 0;
    st_reset_writes();
    rc = fm1_caps_fft_run(buf_a, buf_b, FM1CV_TONE256_COMPLEX_N, 0, 0);
    st_hook_fft_done = 1;
    st_check(rc == -4,
             "refusal: wedged bus -> -4 EBUSY within spin bound (no infinite hang)");
    /* CRC refusals are structural: the engine has no address window to violate
     * (register-streaming only), so there is no EADDR path -- stated, not faked */
}

/* ---- 5: CRC service layer vs the decoded-engine model ------------------------- */
static void st_crc_vectors(void)
{
    struct { const char *tag; const uint8_t *data; uint32_t len; uint16_t init;
             uint16_t expect; } vecs[] = {
        {"lcg0", fm1cv_LCG0_data, FM1CV_LCG0_LEN, FM1CV_LCG0_INIT, FM1CV_LCG0_CRC},
        {"lcg1", fm1cv_LCG1_data, FM1CV_LCG1_LEN, FM1CV_LCG1_INIT, FM1CV_LCG1_CRC},
        {"lcg2", fm1cv_LCG2_data, FM1CV_LCG2_LEN, FM1CV_LCG2_INIT, FM1CV_LCG2_CRC},
        {"lcg3", fm1cv_LCG3_data, FM1CV_LCG3_LEN, FM1CV_LCG3_INIT, FM1CV_LCG3_CRC},
        {"lcg15", fm1cv_LCG15_data, FM1CV_LCG15_LEN, FM1CV_LCG15_INIT, FM1CV_LCG15_CRC},
        {"lcg16", fm1cv_LCG16_data, FM1CV_LCG16_LEN, FM1CV_LCG16_INIT, FM1CV_LCG16_CRC},
        {"lcg17", fm1cv_LCG17_data, FM1CV_LCG17_LEN, FM1CV_LCG17_INIT, FM1CV_LCG17_CRC},
        {"lcg63", fm1cv_LCG63_data, FM1CV_LCG63_LEN, FM1CV_LCG63_INIT, FM1CV_LCG63_CRC},
        {"lcg255", fm1cv_LCG255_data, FM1CV_LCG255_LEN, FM1CV_LCG255_INIT, FM1CV_LCG255_CRC},
        {"lcg256", fm1cv_LCG256_data, FM1CV_LCG256_LEN, FM1CV_LCG256_INIT, FM1CV_LCG256_CRC},
        {"lcg1023", fm1cv_LCG1023_data, FM1CV_LCG1023_LEN, FM1CV_LCG1023_INIT, FM1CV_LCG1023_CRC},
        {"check_123456789", fm1cv_CHECK_123456789_data, FM1CV_CHECK_123456789_LEN,
         FM1CV_CHECK_123456789_INIT, FM1CV_CHECK_123456789_CRC},
        {"initFFFF_64", fm1cv_INITFFFF_64_data, FM1CV_INITFFFF_64_LEN,
         FM1CV_INITFFFF_64_INIT, FM1CV_INITFFFF_64_CRC},
        {"init1234_64", fm1cv_INIT1234_64_data, FM1CV_INIT1234_64_LEN,
         FM1CV_INIT1234_64_INIT, FM1CV_INIT1234_64_CRC},
        {"initA5A5_64", fm1cv_INITA5A5_64_data, FM1CV_INITA5A5_64_LEN,
         FM1CV_INITA5A5_64_INIT, FM1CV_INITA5A5_64_CRC},
    };
    int nvec = (int)(sizeof(vecs) / sizeof(vecs[0]));
    int bad = 0;
    for (int i = 0; i < nvec; i++) {
        st_reset_writes();
        uint16_t got = fm1_caps_crc16(vecs[i].data, vecs[i].len, vecs[i].init);
        /* sequence shape: exactly one REG write (init) FIRST, then len FIFO
         * writes in order, then the REG read (end) -- the decoded SDK order */
        int seq_ok = st_nwrites == (int)vecs[i].len + 1 &&
                     st_writes[0].id == FM1_CAPS_R_CRC_REG &&
                     st_writes[0].val == vecs[i].init;
        for (uint32_t k = 0; seq_ok && k < vecs[i].len; k++)
            if (st_writes[1 + k].id != FM1_CAPS_R_CRC_FIFO ||
                    st_writes[1 + k].val != vecs[i].data[k])
                seq_ok = 0;
        if (got != vecs[i].expect || !seq_ok) {
            printf("hub host:   vector %s: got 0x%04X want 0x%04X seq=%s\n",
                   vecs[i].tag, got, vecs[i].expect, seq_ok ? "ok" : "BAD");
            bad++;
        }
    }
    char summary[96];
    snprintf(summary, sizeof summary,
             "crc: %d/%d vectors exact vs decoded-engine model + stream order", nvec - bad, nvec);
    st_check(bad == 0, summary);
    st_check(fm1_caps_crc16(fm1cv_CHECK_123456789_data, FM1CV_CHECK_123456789_LEN, 0) == 0x31C3,
             "crc: published family check value \"123456789\" -> 0x31C3 (XMODEM)");
    /* chained form reproduces the whole-buffer commitment */
    st_reset_writes();
    uint16_t c = fm1_caps_crc16(fm1cv_CHAIN3X300_b0, 300, 0);
    c = fm1_caps_crc16_chain(fm1cv_CHAIN3X300_b1, 300, c);
    c = fm1_caps_crc16_chain(fm1cv_CHAIN3X300_b2, 300, c);
    st_check(c == FM1CV_CHAIN3X300_CRC,
             "crc: chained 3x300 == committed whole-buffer expectation");
}

int main(void)
{
    printf("hub host: Capability Hub PR-2 host harness (sim legs; silicon = bench leg)\n");
    st_fft_sequence();
    st_fft_refusals();
    st_crc_vectors();
    printf(st_hook_fail ? "HUB HOST TEST FAILED\n" : "hub host test passed\n");
    return st_hook_fail;
}
