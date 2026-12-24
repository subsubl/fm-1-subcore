/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* caps_hub.h — Capability Hub service layer (hub stream PR-2): hw-fft + hw-crc.
 *
 * INCLUDE ORDER: after platform.c in the SAME translation unit (dinghy.c), like
 * the kit headers. GATED CONTENT: with FM1_CAP_HWFFT / FM1_CAP_CRC undefined --
 * the DEFAULT golden-image posture -- everything below preprocesses away and
 * this file contributes ZERO bytes to any object (erasure-proved by
 * tests/caps_test.py; golden-parity re-checked by tools/build.py's default
 * path, which must stay byte-identical). Nothing here runs unless an app
 * declares the features and build.py threads the -DFM1_CAP_* defines in.
 *
 * The register surface lives in hal/fm1_caps.h (all MMIO in hal/, house rule);
 * this layer carries the policy: SDK config-table selection, the internal-RAM
 * invariant enforcement point, the zero-copy contract, and the CRC16 service
 * with its flash-endurance duty statement.
 *
 * SOURCES (verified against ~/fw-AC79_AIoT_SDK, AC79NN_SDK_V1.2.1 lineage):
 *   - config words + cycle comments: apps/common/jl_math/fftvec_math_drv.h
 *     (:11-50 COMPLEX_*, :54-87 REAL_*; cycle figures e.g. FFT1024=16262 are
 *     vendor-published [V], quoted verbatim below where transcribed)
 *   - driver sequence + SAME_ADR semantics: apps/common/jl_math/jl_fft.c
 *     vc_hw_fft (:296-333), vc_hw_ifft (:340-377), hwfft_fill_fft_ctx
 *     (:742-756), FFT_SAME_ADR definition (:89)
 *   - CRC engine family: cpu/wl82/liba/cpu.a crc16.c.o (decoded LTO bitcode);
 *     poly 0x1021 MSB-first init-configurable == tools/build.py crc16() and
 *     firmware/src/ota.c ota_crc16() family; "123456789" -> 0x31C3 [XMODEM].
 */
#pragma once
#include <stdint.h>

#if !defined(FM1_CAP_HWFFT) && !defined(FM1_CAP_CRC)
#else

#include "fm1_caps.h"

/* ============================================================ hw-fft ======== */
#if defined(FM1_CAP_HWFFT)

/* ---- SDK configuration tables (transcribed VERBATIM from fftvec_math_drv.h;
 * every NON-ZERO bit field of the source macro is carried -- zero fields are
 * omitted for width, nothing else. The numbers are the vendor's, the cycle
 * comments ride along so a future diff of the SDK header shows exactly what
 * moved. Cycle figures in cyc are vendor-published [V] -- ledger §4.1 anchor:
 * FFT1024 complex = 16,262 cyc. tests/caps_test.py re-derives every word from
 * the SDK header when the checkout is present and pins the literals otherwise;
 * a transcription drift is a loud test failure, never a silent misfire. ---- */
#define FM1_FFT_COMPLEX_FFT10_CONFIG    ((2u << 28) | (10u << 16) | (1u << 8) | (1u << 13))
#define FM1_FFT_COMPLEX_IFFT10_CONFIG   ((2u << 28) | (10u << 16) | (1u << 8) | (1u << 13) | (1u << 2))
#define FM1_FFT_REAL_FFT128_CONFIG      ((3u << 28) | (128u << 16) | (6u << 8) | (2u << 4) | (1u << 1))   /* 912 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_REAL_IFFT128_CONFIG     ((4u << 28) | (128u << 16) | (6u << 8) | (1u << 2) | (1u << 1))
#define FM1_FFT_REAL_FFT256_CONFIG      ((3u << 28) | (256u << 16) | (7u << 8) | (3u << 4) | (1u << 1))   /* 2061 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_REAL_IFFT256_CONFIG     ((3u << 28) | (256u << 16) | (7u << 8) | (1u << 2) | (1u << 1))
#define FM1_FFT_REAL_FFT512_CONFIG      ((3u << 28) | (512u << 16) | (8u << 8) | (3u << 4) | (1u << 1))   /* 4239 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_REAL_IFFT512_CONFIG      ((4u << 28) | (512u << 16) | (8u << 8) | (1u << 2) | (1u << 1))
#define FM1_FFT_REAL_FFT1024_CONFIG     ((3u << 28) | (1024u << 16) | (9u << 8) | (4u << 4) | (1u << 1))   /* 9333 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_REAL_IFFT1024_CONFIG    ((3u << 28) | (1024u << 16) | (9u << 8) | (1u << 2) | (1u << 1))
#define FM1_FFT_REAL_FFT2048_CONFIG     ((3u << 28) | (2048u << 16) | (10u << 8) | (4u << 4) | (1u << 1))   /* 19351 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_REAL_IFFT2048_CONFIG    ((4u << 28) | (2048u << 16) | (10u << 8) | (1u << 2) | (1u << 1))
#define FM1_FFT_COMPLEX_FFT128_CONFIG   ((2u << 28) | (128u << 16) | (7u << 8) | (2u << 4))   /* 1660 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_COMPLEX_IFFT128_CONFIG  ((4u << 28) | (128u << 16) | (7u << 8) | (1u << 4) | (1u << 2))
#define FM1_FFT_COMPLEX_FFT256_CONFIG   ((2u << 28) | (256u << 16) | (8u << 8) | (3u << 4))   /* 3456 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_COMPLEX_IFFT256_CONFIG  ((3u << 28) | (256u << 16) | (8u << 8) | (1u << 2))
#define FM1_FFT_COMPLEX_FFT512_CONFIG   ((2u << 28) | (512u << 16) | (9u << 8) | (3u << 4))   /* 7780 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_COMPLEX_IFFT512_CONFIG  ((4u << 28) | (512u << 16) | (9u << 8) | (1u << 4) | (1u << 2))
#define FM1_FFT_COMPLEX_FFT1024_CONFIG  ((2u << 28) | (1024u << 16) | (10u << 8) | (4u << 4))   /* 16262 cyc [V] SDK fftvec_math_drv.h */
#define FM1_FFT_COMPLEX_IFFT1024_CONFIG ((3u << 28) | (1024u << 16) | (10u << 8) | (1u << 2))
#define FM1_FFT_COMPLEX_FFT2048_CONFIG  ((2u << 28) | (2048u << 16) | (11u << 8) | (4u << 4))
#define FM1_FFT_COMPLEX_IFFT2048_CONFIG ((4u << 28) | (2048u << 16) | (11u << 8) | (1u << 4) | (1u << 2))
/* Non-power-of-2 sizes ARE supported by the engine (ledger §4.1 row:
 * "10-2048 pts incl. non-pow-2"); the full SDK table (jl_fft.c complex_tab/
 * real_tab, fftvec_math_drv.h) lists them. PR-2 surfaces the power-of-2 set
 * above as the wired subset; extending the table is additive (one #define +
 * one selector row per size) and needs no architectural change -- noted here
 * so the next PR does not rediscover it. The 10-pt complex pair is included
 * above because the SDK's own test vector (jl_fft.c:1499 family) exercises it. */

#define FM1_CAPS_FFT_SAME_ADR (1u << 0)    /* jl_fft.c:89 */

/* ---- selector -------------------------------------------------------------
 * mode: 0 forward, 1 inverse; real: 0 complex, 1 real. Returns the config word
 * with SAME_ADR folded in when in==out (hwfft_fill_fft_ctx semantics,
 * jl_fft.c:745-753), or 0 for an unsupported size/mode combination -- callers
 * must treat 0 as refusal (the engine's CON field would be garbage otherwise).
 * Transcription check: every word below equals its SDK source line minus the
 * zero-valued bit fields (tests/caps_test.py re-derives each word from the
 * SDK header when the checkout is present, and pins the constants otherwise). */
FM1_INLINE uint32_t fm1_caps_fft_config(uint32_t n, int inverse, int real)
{
    uint32_t base = 0;
    if (real) {
        switch (n) {
        case 128:  base = inverse ? FM1_FFT_REAL_IFFT128_CONFIG : FM1_FFT_REAL_FFT128_CONFIG; break;
        case 256:  base = inverse ? FM1_FFT_REAL_IFFT256_CONFIG : FM1_FFT_REAL_FFT256_CONFIG; break;
        case 512:  base = inverse ? FM1_FFT_REAL_IFFT512_CONFIG : FM1_FFT_REAL_FFT512_CONFIG; break;
        case 1024: base = inverse ? FM1_FFT_REAL_IFFT1024_CONFIG : FM1_FFT_REAL_FFT1024_CONFIG; break;
        case 2048: base = inverse ? FM1_FFT_REAL_IFFT2048_CONFIG : FM1_FFT_REAL_FFT2048_CONFIG; break;
        default: return 0;
        }
    } else {
        switch (n) {
        case 10:   base = inverse ? FM1_FFT_COMPLEX_IFFT10_CONFIG : FM1_FFT_COMPLEX_FFT10_CONFIG; break;
        case 128:  base = inverse ? FM1_FFT_COMPLEX_IFFT128_CONFIG : FM1_FFT_COMPLEX_FFT128_CONFIG; break;
        case 256:  base = inverse ? FM1_FFT_COMPLEX_IFFT256_CONFIG : FM1_FFT_COMPLEX_FFT256_CONFIG; break;
        case 512:  base = inverse ? FM1_FFT_COMPLEX_IFFT512_CONFIG : FM1_FFT_COMPLEX_FFT512_CONFIG; break;
        case 1024: base = inverse ? FM1_FFT_COMPLEX_IFFT1024_CONFIG : FM1_FFT_COMPLEX_FFT1024_CONFIG; break;
        case 2048: base = inverse ? FM1_FFT_COMPLEX_IFFT2048_CONFIG : FM1_FFT_COMPLEX_FFT2048_CONFIG; break;
        default: return 0;
        }
    }
    return base;   /* SAME_ADR folded by the runner below (in==out case) */
}

/* ---- the zero-copy runner ---------------------------------------------------
 * CONTRACT (registry hw-fft row, honored + verified + documented):
 *   1. INTERNAL-RAM INVARIANT: both operand buffers MUST live in internal SRAM
 *      ([_rt_start, 0x01C80000), app.ld MEMORY). The engine DMA-reads operands
 *      and the config block over the SRAM bus; XIP flash is NOT a valid source.
 *      Enforced at hal level (fm1_caps_fft_fire refuses -1 EADDR / -2 EALIGN
 *      BEFORE any register write) -- violations are refused loudly, never
 *      silently worked around (no staging copy is ever inserted: that would
 *      violate the zero-copy target AND burn pool bytes).
 *   2. ZERO-COPY: caller buffers STAY PUT. Their addresses go straight into the
 *      config block's iadr/oadr; no memcpy, no static datain/dataout stage (the
 *      SDK wrappers' staging, jl_fft.c:388-395, is deliberately NOT inherited).
 *      Consequence for callers: output lands IN the buffers you passed -- for
 *      out-of-place transforms pass distinct in/out arrays (both internal RAM);
 *      for in-place, iadr==oadr folds SAME_ADR automatically.
 *   3. SINGLE OWNER, MAIN LOOP ONLY: the config block is one static instance;
 *      the engine has no save/restore context. Never call from app_audio or any
 *      ISR (same doctrine as fm1_caps_crc_*; IRQ_FFT_IDX=57 interrupt mode is
 *      unsurfaced debt, ledger note).
 *   4. POLARITY/Q-FORMAT: operands are the engine's native signed 32-bit words
 *      ("res x 1" per fftvec_math_drv.h comments -- forward transforms carry
 *      unity result scaling; inverse configs differ per size, the SDK's own
 *      res-scale comments say x1/x1.125/x1.25/x1.875). The harness documents
 *      tolerances PER Q-FORMAT rather than assuming exactness (ZCR
 *      three-estimator culture: references independent, gates never loosened).
 * Returns: 0 ok; -1 EADDR; -2 EALIGN; -3 unsupported size/mode (config word 0);
 *          -4 EBUSY (hang-guard tripped; see FM1_CAPS_FFT_SPIN_BOUND). */
FM1_INLINE int fm1_caps_fft_run(const void *in, void *out, uint32_t n, int inverse, int real)
{
    uint32_t cfg = fm1_caps_fft_config(n, inverse, real);
    if (!cfg)
        return -3;
    if (in == out)
        cfg |= FM1_CAPS_FFT_SAME_ADR;
    return fm1_caps_fft_fire(cfg, in, out);
}

/* Output-word count per SDK convention (jl_fft.c:391 copies sizeof(int)*1026
 * for a 1024-pt REAL transform: N+2 words; complex pairs are 2N words). Callers
 * sizing their own buffers need this; the engine itself writes only what the
 * config says. */
FM1_INLINE uint32_t fm1_caps_fft_out_words(uint32_t n, int real)
{
    return real ? n + 2u : 2u * n;
}
#endif /* FM1_CAP_HWFFT */

/* ============================================================ hw-crc ======== */
#if defined(FM1_CAP_CRC)

/* ---- FLASH-ENDURANCE DUTY STATEMENT (plain language, registry hw-crc row) ---
 * WHERE OFFLOAD IS ENDURANCE-NEUTRAL:
 *   Computing a CRC over data ALREADY RESIDENT IN RAM (settings structs before
 *   a save, received MIDI/SysEx packets, decoded blobs, anything on the stack
 *   or in .bss/.pool) touches NO flash: the engine consumes FIFO writes and one
 *   REG read, all register traffic. Erase-cycle budget is unchanged versus the
 *   software CRC it replaces -- same bytes in, same checksum out, zero extra
 *   flash operations. Store saves keep their existing erase/write pattern
 *   (area_save in platform.c erases then writes once; the CRC is computed over
 *   the RAM copy BEFORE the first erase either way).
 * WHERE IT MUST NOT BE USED (endurance-relevant):
 *   1. As a reason to ADD verification passes over flash-resident data: every
 *      extra read of a sector is electrically free, but any policy that turns
 *      "CRC mismatch -> rewrite the sector" into a periodic sweep would spend
 *      erase cycles (~100k per sector, platform.c store comment) that the
 *      software CRC never spent. PR-2 surfaces the ENGINE, not such a policy;
 *      an app adopting it must state its rewrite policy explicitly first.
 *   2. In-place "check and fix" loops over store sectors without the existing
 *      ag_erase_gate_wait()/silence discipline (platform.c C4/AC-7): the CRC
 *      itself is ISR-safe-ish in isolation, but pairing it with NEW erase
 *      activity during audio would stall sound -- the gate exists for that,
 *      and adoption must route through it.
 *   3. NEVER from app_audio or any ISR: REG is shared engine state with no
 *      save/restore contract (single-owner main-loop rule, hal header).
 * The 32-bit question (ledger honesty, §5.5): the SDK's standalone CRC32() is
 * TABLE-DRIVEN SOFTWARE (crc32_table inside cpu.a's crc16.c.o), NOT this
 * engine; the engine's 32-bit behaviour is UNVERIFIED and fm1_caps_crc32()
 * therefore does NOT exist yet. When a bench dump proves the 32-bit mode, the
 * registry row gets the measurement line and the function lands additively.
 * Until then: hw-crc == hardware CRC16 (poly 0x1021 family, XMODEM check
 * value 0x31C3 for "123456789"), full stop. */

/* ---- the service ------------------------------------------------------------
 * Streams len bytes through the engine with accumulator `init` (0 for the
 * family-standard start, matching tools/build.py crc16(d, c=0) and ota.c's
 * chained usage). Pure register traffic; see the duty statement above for the
 * endurance contract. Returns the 16-bit checksum. */
FM1_INLINE uint16_t fm1_caps_crc16(const void *p, uint32_t len, uint16_t init)
{
    const uint8_t *b = (const uint8_t *)p;
    fm1_caps_crc_begin(init);
    while (len--)
        fm1_caps_crc_push(*b++);
    return fm1_caps_crc_end();
}

/* Chained form for multi-block regions (ota.c's ota_crc16(p, n, c) shape):
 * feeds the running checksum back in as `init`. */
FM1_INLINE uint16_t fm1_caps_crc16_chain(const void *p, uint32_t len, uint16_t c)
{
    return fm1_caps_crc16(p, len, c);
}
#endif /* FM1_CAP_CRC */

/* ---- lab/demo selftest hook (bench-runnable) --------------------------------
 * fm1_caps_selftest() runs the committed deterministic vectors through the
 * REAL hardware path and reports per-check results through felucca_dbg-style
 * output where available. It is compiled ONLY when at least one gate is on;
 * the default image contains none of it. The host-side companion
 * (tests/caps/hub_selftest_host.c) runs the SAME vectors against the mock
 * register file + software references and is the CI-provable leg; the device
 * leg is the bench script tests/caps/bench_run.sh (honestly labeled: the
 * numerical correctness of the silicon is provable only on-target). */
#if defined(FM1_CAP_HWFFT) || defined(FM1_CAP_CRC)
int fm1_caps_selftest(void);   /* implemented in caps_selftest.c (gated build) */
#endif

#endif /* capability gates */
