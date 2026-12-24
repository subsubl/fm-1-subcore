/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* fm1_caps.h — Capability Hub register primitives (hub stream PR-2).
 *
 * This header is the WHOLE of the FM-1's JL_FFT / JL_CRC register surface: every
 * hardware access lives in hal/ (build.py mmio_check), and nothing here exists in
 * the default golden image. Both blocks are gated — with FM1_CAP_HWFFT /
 * FM1_CAP_CRC undefined (the DEFAULT posture) the preprocessor erases all of it:
 * zero bytes, zero pins, zero ISR exposure (verified by tests/caps_test.py's
 * erasure proof). The gates are threaded in by tools/build.py from the declared
 * feature list (tools/caps_registry.json via cap_manifest.resolve_for_build).
 *
 * Register truth — verified against the SDK checkout (~/fw-AC79_AIoT_SDK), not
 * assumed:
 *   JL_FFT  base 0x1EE0400 = csfr_base (0x1EE0000, SDK asm/csfr.h:41) +
 *          map_adr(0x04,0x00) (SDK asm/csfr.h:88-91: JL_FFT_TypeDef
 *          {CON, CADR, CONST, TEST1}; only CON/CADR are touched by the driver).
 *          Programming sequence transcribed from the SDK's own driver,
 *          apps/common/jl_math/jl_fft.c: vc_hw_fft (:296-333), vc_hw_ifft
 *          (:340-377), hwfft_exec_once (:689-704), hwfft_fill_fft_ctx
 *          (:742-756):
 *            CON = 0 -> config block {con, iadr, oadr, null} filled in INTERNAL
 *            RAM -> CADR = &config -> CON = (1<<8)|(0<<6)|(IE<<2)|(0<<1)|(1<<0)
 *            -> spin while !(CON & (1<<7))  [bit7: hardware sets on completion]
 *            -> CON |= (1<<6)               [clr]
 *          Polling mode (FFT_ISR_IE 0, jl_fft.c:14). IRQ_FFT_IDX is 57 (SDK
 *          asm/hwi.h:102); interrupt mode is NOT surfaced by PR-2 (ledger debt,
 *          noted in the registry row).
 *   JL_CRC  base 0x13500 = lsfr_base (0x10000, SDK asm/WL82.h:15) +
 *          map_adr(0x35,0x00) (SDK asm/WL82.h:750-757: JL_CRC_TypeDef
 *          {FIFO (WO), REG (RW)} — NO polynomial/control register anywhere in
 *          the block: a FIXED-FUNCTION engine). Streaming sequence decoded from
 *          the SDK's own driver — cpu/wl82/liba/cpu.a member crc16.c.o (LLVM
 *          LTO bitcode, disassembled with the pinned toolchain):
 *            REG <- init ; per byte FIFO <- b (no barrier inside the loop) ;
 *            csync ; result <- REG (& 0xFFFF for the 16-bit family).
 *          The SDK's crc16_sw (same member) confirms the family: poly 0x1021,
 *          MSB-first, init configurable — the same CRC16 family as
 *          tools/build.py crc16(), firmware/src/ota.c ota_crc16() and the
 *          update loader. Published check value: "123456789" -> 0x31C3
 *          (CRC-16/XMODEM). NOTE (ledger §5.5 honesty): the SDK's standalone
 *          CRC32() is TABLE-DRIVEN SOFTWARE (crc32_table in the same member),
 *          NOT this engine; the engine's 32-bit behaviour is UNVERIFIED and is
 *          not surfaced by PR-2 — fm1_caps_crc16() is the whole hardware CRC
 *          surface until a bench dump proves otherwise.
 *
 * Internal-RAM invariant (hw-fft, ledger §4.1 row: "Data must live in internal
 * RAM"): the engine DMA-reads the config block and the operand buffers over the
 * SRAM bus — XIP flash is NOT a valid operand source. The window is
 * [FM1_CAPS_RAM_LO, FM1_CAPS_RAM_TOP): device default [_rt_start (linker truth,
 * 0x01C00000), 0x01C80000) covering .ram_text/.audio_text/.data/.bss/.pool/
 * .noinit per firmware/app.ld. Host tests may override the bounds with -D so the
 * refusal paths (EADDR/EALIGN) are testable off-target. Violations are REFUSED
 * loudly (-1/-2), never silently worked around.
 *
 * Zero-copy target (registry hw-fft row): operand buffers STAY PUT — the
 * caller's addresses go straight into the config block's iadr/oadr fields;
 * there is no staging copy anywhere in this path (the SDK's own wrappers memcpy
 * into static datain/dataout, jl_fft.c:388-395 — we deliberately do NOT inherit
 * that). In-place operation (iadr == oadr) is the engine's SAME_ADR case
 * (jl_fft.c:89, :745-753), handled by caps_hub.h's selector.
 *
 * Host-simulated portions: defining FM1_CAPS_HOST_SIM reroutes every register
 * access through the mock register file the test provides
 * (fm1_caps_sim_regs[], indexed by the ids below). Tests use this to prove the
 * WRITE SEQUENCE, the zero-copy property and the refusal paths — properties of
 * OUR code, verifiable off-target. The numerical behaviour of the silicon
 * itself is provable only on-target; tests/caps/ carries those vectors and the
 * bench procedure and says so plainly (verification-debt rule, ledger §5.5).
 */
#pragma once
#include <stdint.h>
#include "fm1_cc.h"

#if !defined(FM1_CAP_HWFFT) && !defined(FM1_CAP_CRC)
/* Default golden-image posture: no capability declared -> this translation unit
 * sees nothing at all. The include stays safe everywhere; the content is not. */
#else

/* ---- register window ------------------------------------------------------ */
#if defined(FM1_CAPS_HOST_SIM)
/* ids double as the host-sim router indices; the device side uses the named
 * macros below (no bare id reads exist on either path). */
enum {
    FM1_CAPS_R_FFT_CON = 0,     /* 0x1EE0400 + 0x00 */
    FM1_CAPS_R_FFT_CADR,        /* 0x1EE0400 + 0x04 */
    FM1_CAPS_R_CRC_FIFO,        /* 0x13500 + 0x00 (write-only) */
    FM1_CAPS_R_CRC_REG,         /* 0x13500 + 0x04 (read-write) */
    FM1_CAPS_R_COUNT
};
extern volatile uint32_t fm1_caps_sim_regs[FM1_CAPS_R_COUNT];
#define FM1_CAPS_REG(id) (fm1_caps_sim_regs[(id)])
/* Write-observation hook (host-sim only): the harness defines
 * fm1_caps_sim_hook(id, val) -- called after every simulated register WRITE,
 * in order -- to record the bus sequence and/or emulate engine behaviour
 * (e.g. raising the FFT done bit when the start word lands). Weak-ish by
 * convention: the header declares it; a harness that provides none links
 * against the default no-op below. Device builds never see any of this. */
extern void fm1_caps_sim_hook(int id, uint32_t val);
#define FM1_CAPS_SIM_WR(id, val) do { FM1_CAPS_REG(id) = (uint32_t)(val); fm1_caps_sim_hook((id), (uint32_t)(val)); } while (0)
#else
#if defined(FM1_CAP_HWFFT)
#define FM1_CAPS_FFT_CON (*(volatile uint32_t *)0x1EE0400u)
#define FM1_CAPS_FFT_CADR (*(volatile uint32_t *)0x1EE0404u)
#endif
#if defined(FM1_CAP_CRC)
#define FM1_CAPS_CRC_FIFO (*(volatile uint32_t *)0x13500u)
#define FM1_CAPS_CRC_REG (*(volatile uint32_t *)0x13504u)
#endif
#define FM1_CAPS_SIM_WR(id, val) ((void)(id), (void)(val))   /* unused on device */
#endif

/* ---- internal-RAM window (invariant enforcement, see file header) ---------- */
#if defined(FM1_CAPS_HOST_SIM)
/* host-sim: the window is whatever the test bounds it to (globals), so both the
 * accept path (buffers inside) and the EADDR refusal (buffers outside) are
 * exercisable off-target. */
extern uintptr_t fm1_caps_sim_ram_lo, fm1_caps_sim_ram_hi;
#define FM1_CAPS_RAM_LO (fm1_caps_sim_ram_lo)
#define FM1_CAPS_RAM_TOP (fm1_caps_sim_ram_hi)
#else
#ifndef FM1_CAPS_RAM_TOP
#define FM1_CAPS_RAM_TOP 0x01C80000u      /* SRAM top per firmware/app.ld MEMORY */
#endif
extern uint32_t _rt_start[];              /* linker truth: RAMTEXT origin (0x01C00000);
                                           * type matched to platform.c's existing extern
                                           * (same TU via dinghy.c unity build -- a char[]
                                           * here was a redeclaration error, caught by the
                                           * first flag-on compile) */
#define FM1_CAPS_RAM_LO ((uintptr_t)_rt_start)
#endif
FM1_INLINE int fm1_caps_in_ram(const void *p, uint32_t len)
{
    uintptr_t a = (uintptr_t)p;
    /* wrap-safe in the pointer width (device: 32-bit; host-sim: 64-bit -- a
     * uint32_t cast here would truncate the window math on the host) */
    return a >= FM1_CAPS_RAM_LO && a < FM1_CAPS_RAM_TOP
           && (FM1_CAPS_RAM_TOP - a) >= (uintptr_t)len;
}

#if defined(FM1_CAP_HWFFT)
/* ---- JL_FFT ----------------------------------------------------------------
 * The config block the engine DMA-reads. STATIC (.bss, internal RAM, 16 bytes,
 * zero image cost when the gate is off) mirroring the SDK's sec(.fft_data)
 * fft_config (jl_fft.c:44-50); filled before every fire, single owner
 * (main-loop contracts in caps_hub.h). */
typedef struct {
    uint32_t con;
    uint32_t iadr;
    uint32_t oadr;
    uint32_t null;
} fm1_caps_fft_cfg_t;
static fm1_caps_fft_cfg_t fm1_caps_fft_cfg;

/* Hang-guard for the completion spin. NOT a cycle measurement: the vendor cycle
 * figures (fftvec_math_drv.h comments, max 19351 cyc for FFT2048) are engine
 * cycles; the spin-iteration count depends on the unknown engine:core clock
 * ratio. This bound is sized >= 100x the largest vendor figure under a
 * pessimistic 10:1 engine:core assumption, so a healthy engine can never trip
 * it while a wedged bus fails LOUDLY (-4) instead of hanging the main loop
 * (house rule: no unproven infinite loop; the SDK's own unbounded spin at
 * jl_fft.c:330 is a hazard we do not inherit). Overridable for tests
 * (-DFM1_CAPS_FFT_SPIN_BOUND=n) so the EBUSY path is cheap to exercise. */
#ifndef FM1_CAPS_FFT_SPIN_BOUND
#define FM1_CAPS_FFT_SPIN_BOUND (1u << 22)
#endif

/* Fire one transform. `cfg_word` is the size/mode configuration word selected
 * by caps_hub.h from the SDK tables (SAME_ADR bit already folded in by the
 * caller); `iadr`/`oadr` are the CALLER's operand buffers (zero-copy: their
 * addresses go straight into the config block). Returns 0 on completion, or:
 *   -1 FM1_CAPS_EADDR  an operand (or the config block) is outside internal RAM
 *   -2 FM1_CAPS_EALIGN an operand is not 4-byte aligned (engine words)
 *   -4 FM1_CAPS_EBUSY  the busy bit did not clear within FM1_CAPS_FFT_SPIN_BOUND
 */
FM1_INLINE int fm1_caps_fft_fire(uint32_t cfg_word, const void *iadr, const void *oadr)
{
    uintptr_t ia = (uintptr_t)iadr, oa = (uintptr_t)oadr;
    if (!fm1_caps_in_ram(iadr, 4) || !fm1_caps_in_ram(oadr, 4)
            || !fm1_caps_in_ram(&fm1_caps_fft_cfg, sizeof fm1_caps_fft_cfg)
            || (ia | oa) & 3u)
        return ((ia | oa) & 3u) ? -2 : -1;
    fm1_caps_fft_cfg.con = cfg_word;
    fm1_caps_fft_cfg.iadr = (uint32_t)ia;
    fm1_caps_fft_cfg.oadr = (uint32_t)oa;
    fm1_caps_fft_cfg.null = 0;
#if defined(FM1_CAPS_HOST_SIM)
    FM1_CAPS_SIM_WR(FM1_CAPS_R_FFT_CON, 0);
    FM1_CAPS_SIM_WR(FM1_CAPS_R_FFT_CADR, (uint32_t)(uintptr_t)&fm1_caps_fft_cfg);
    FM1_CAPS_SIM_WR(FM1_CAPS_R_FFT_CON, (1u << 8) | (1u << 0));   /* IE=0 polling */
    {
        uint32_t spins = 0;
        while ((FM1_CAPS_REG(FM1_CAPS_R_FFT_CON) & (1u << 7)) == 0) {
            if (++spins > FM1_CAPS_FFT_SPIN_BOUND) {
                FM1_CAPS_SIM_WR(FM1_CAPS_R_FFT_CON, FM1_CAPS_REG(FM1_CAPS_R_FFT_CON) | (1u << 6));
                return -4;
            }
        }
    }
    FM1_CAPS_SIM_WR(FM1_CAPS_R_FFT_CON, FM1_CAPS_REG(FM1_CAPS_R_FFT_CON) | (1u << 6));  /* clr */
#else
    FM1_CAPS_FFT_CON = 0;
    FM1_CAPS_FFT_CADR = (uint32_t)(uintptr_t)&fm1_caps_fft_cfg;
    FM1_CAPS_FFT_CON = (1u << 8) | (1u << 0);                   /* CLR=0 FFT=1 IE=0 EN=1 */
    {
        uint32_t spins = 0;
        while ((FM1_CAPS_FFT_CON & (1u << 7)) == 0) {           /* bit7: done */
            if (++spins > FM1_CAPS_FFT_SPIN_BOUND) {
                FM1_CAPS_FFT_CON |= (1u << 6);
                return -4;
            }
        }
    }
    FM1_CAPS_FFT_CON |= (1u << 6);                              /* clr */
#endif
    return 0;
}
#endif /* FM1_CAP_HWFFT */

#if defined(FM1_CAP_CRC)
/* ---- JL_CRC (16-bit fixed-function streaming engine) -----------------------
 * Sequence transcribed from the decoded SDK driver (file header). REG <- init
 * establishes the accumulator state at the START of every transfer (the decoded
 * CRC16 path does not clear after read; relying on a clear would be assuming
 * hardware behaviour we have not proven). Single-owner contract: REG is shared
 * engine state — MAIN LOOP ONLY, never from app_audio or any ISR (no
 * save/restore contract proven; the SDK serialises with a mutex we do not
 * inherit). One csync before the final REG read (decoded sequence; csync
 * precedent: fm1_flash.h:42). */
FM1_INLINE void fm1_caps_crc_begin(uint16_t init)
{
#if defined(FM1_CAPS_HOST_SIM)
    FM1_CAPS_SIM_WR(FM1_CAPS_R_CRC_REG, init);
#else
    FM1_CAPS_CRC_REG = init;
#endif
}
FM1_INLINE void fm1_caps_crc_push(uint8_t b)
{
#if defined(FM1_CAPS_HOST_SIM)
    FM1_CAPS_SIM_WR(FM1_CAPS_R_CRC_FIFO, b);
#else
    FM1_CAPS_CRC_FIFO = b;
#endif
}
FM1_INLINE uint16_t fm1_caps_crc_end(void)
{
#if defined(FM1_CAPS_HOST_SIM)
    return (uint16_t)FM1_CAPS_REG(FM1_CAPS_R_CRC_REG);
#else
    __asm__ volatile("csync" ::: "memory");
    return (uint16_t)FM1_CAPS_CRC_REG;
#endif
}
#endif /* FM1_CAP_CRC */

#endif /* capability gates */
