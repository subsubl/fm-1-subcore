/* SPDX-License-Identifier: GPL-3.0-only */
/* The SRAM-residency mark (Audio Guarantee Phase-1, owner decision Q1=(a)).
 *
 * AG_RESIDENT places a function in section .audio_text, which firmware/app.ld maps into the
 * 32 KiB SRAM window after .ram_text (0x01C00000..0x01C08000): the engine hot path then runs
 * from SRAM instead of XIP flash. DUB-1 A/B evidence (SILICON-AUDIO-DOCS §5.6): identical
 * arithmetic hot path in SRAM vs flash dropped peak deviations 6-35 % and dropouts to zero on
 * all five test pieces. The mark is inert unless tools/build.py defines AG_RESIDE (device
 * builds only), so host renders and computer-side tests keep their exact codegen -- the
 * byte-invariance contract (spec AC-4) holds structurally, not by hope.
 *
 * noinline is load-bearing, not stylistic: an inlined copy would execute from the CALLER's
 * section (XIP), silently defeating residency. used keeps the symbol alive for the linker's
 * --gc-sections pass (the script also KEEP()s the section).
 *
 * CONTRACT (enforced by tools/build.py at every device build, melodee/M-VAVE sram_required
 * pattern): firmware/audio_residency.list names the functions that must reside; a name with
 * no mark, a mark with no list entry that the build notices, a listed symbol outside
 * .audio_text, or a call from resident code into XIP/ROM fails the build loudly. The list is
 * provisional engine hot path; EXP-1 bench data finalises it (spec §2 Phase 1f, §5 Q1). */
#pragma once
#ifdef AG_RESIDE
#define AG_RESIDENT __attribute__((section(".audio_text"), noinline, used))
#else
#define AG_RESIDENT
#endif

/* The 23-bit call range does not reach from XIP (0x02xxxxxx) into the carve (0x01C0xxxx):
 * a direct call truncates at link time (R_PI32V2_LONG_JUMP_23M2). The platform's own
 * precedent for crossing that gap is hal/fm1_flash.h's fl_far(): route the address through
 * a volatile slot so the compiler must emit an indirect call through a register. Phase 1
 * needs it on exactly ONE edge -- the audio ISR (XIP) calling app_audio (resident); every
 * other resident call is resident->resident, short-range and direct. Resident code still
 * must NEVER call out (tools/build.py rejects XIP/ROM targets from .audio_text). */
static inline void *ag_far(void *p) { void *volatile q = p; return q; }
#define AG_FAR(fn) ((__typeof__(&fn))ag_far((void *)&fn))