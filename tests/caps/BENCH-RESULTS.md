# Capability Hub PR-2 — bench results ledger (hw-fft / hw-crc)

Verification-debt rule (AC791N-CAPABILITY-LEDGER.md §5.5): **no row-grade evidence,
no upgrade.** This file is where iron measurements land, or nowhere. Until a row
below is filled by an actual bench run, every silicon figure stays labelled as
seeded: vendor-published cycle counts are **[V]**, estimates are **[E]**, and
NOTHING may claim **[H]** ("measured") without a dated measurement line here.

## Status: PENDING-MEASUREMENT (no bench run executed as of PR-2 authoring)

What IS proved today, and by which leg:

| Property | Leg | Proof |
|---|---|---|
| Register write sequence == SDK driver order (CON=0 → CADR=&cfg → start → poll bit7 → clr) | HOST sim | tests/caps/hub_selftest_host.c (write recorder, deterministic stdout) |
| ZERO-COPY: config block carries caller addresses verbatim; no staging copy anywhere | HOST sim + DEVICE selftest structure | hub harness address-equality check; caps_selftest.c iadr/oadr equality + guard words |
| Internal-RAM invariant enforced: XIP/misaligned operands refused (-1/-2) BEFORE any register write | HOST sim + DEVICE selftest | refusal scenarios with zero-write assertions |
| Unsupported size refused (-3); wedged bus refuses (-4 EBUSY) within spin bound — never hangs | HOST sim (bound overridden to 1<<18 for cost) | refusal scenario |
| SAME_ADR folding on in-place fires (jl_fft.c:89 semantics) | HOST sim | in-place fire config-word check |
| CRC16 engine family == poly 0x1021 MSB-first init-configurable; "123456789" → 0x31C3 | HOST sim vs decoded-engine model + repo crc16 + published check value | hub harness 15/15 vectors exact + chained form |
| Config words == SDK macros (22 wired) | static transcription test | tests/caps_test.py re-derives from fftvec_math_drv.h when AC79_SDK present |
| Default golden image byte-identical (parity contract) | full rebuild both boards | SHA256SUMS pre/post comparison (PR body table) |

What is NOT proved (and must not be claimed):

- Numerical correctness of JL_FFT silicon output against fixed-point reference R2
  → requires the DEVICE selftest run below. Tolerance bands per vector are
  committed and derived at generation time from the reference pipeline's own
  deviation (T = 2·max|R2−R1| + 8 LSB); they were NEVER tuned against hardware.
- The 16,262-cycle FFT1024 figure: vendor-published [V] (SDK fftvec_math_drv.h
  comment). Spin-iteration counts recorded by the device selftest are NOT cycle
  counts — the engine:core clock ratio is unknown. A plausibility cross-check
  (spin count consistent across sizes, monotonic in N) is admissible evidence
  for wiring health only, never for upgrading the registry figure.
- Engine behaviour on non-power-of-2 sizes (silicon supports them per ledger
  §4.1; PR-2 surfaces the pow2 set only). Word-level expectations for non-pow2
  are deliberately absent — no radix-2 fixref exists to derive them; inventing
  one would violate the honesty labels. Bench-confirmatory debt, stated.
- Inverse-transform scale semantics ("res x 1" fwd vs per-size inverse factors
  x1/x1.125/x1.25/x1.875 in the SDK comments). The round-trip gate uses a wide
  documented band (8×T per word) that admits the ambiguity while catching a
  broken/wrong-direction path. Pinning exact inverse scaling is bench debt.
- JL_CRC 32-bit mode: UNVERIFIED (SDK's CRC32() is table-driven software, not
  this engine). fm1_caps_crc32 does not exist until a bench dump proves it.

## Bench run procedure (when iron is available)

1. Build the armed lab image (NON-canonical config; layout canary stands down):
   ```sh
   cd <repo checkout on the bench machine>
   FM1_CAPS="hw-fft,hw-crc" DINGHY_DEFS="-DFM1_CAP_SELFTEST=1" \
     JIELI_TOOLCHAIN=~/.jieli/toolchain AC79_SDK=~/fw-AC79_AIoT_SDK sh build.sh
   ```
   (`fm1_install.py` to flash; identity stays FM-1_070 dev.)
2. Power-on the board. The selftest runs ONCE at boot, main-loop context
   (caps_hub.h contract #3), before the panel wakes.
3. Read out the result block (ag_dbg precedent — no device printf channel):
   ```sh
   ~/.jieli/toolchain/common/bin/objdump -t build/dinghy.elf | grep fm1_caps_st
   # probe/debugger read of .noinit at that address, post-reset:
   #   magic==0x53504143 ('CAPS'), checks_failed==0 desired,
   #   rt_max_dev = worst round-trip recovery deviation (words)
   ```
4. Record BELOW, dated, with the toolchain+SDK versions and board identity.
   Any checks_failed > 0 is a loud failure: investigate, do NOT widen bands.

## Measurement log

| Date | Board/identity | Toolchain/SDK | checks_run | checks_failed | rt_max_dev | Notes |
|---|---|---|---|---|---|---|
| (pending) | — | — | — | — | — | First iron run fills this row; nothing above it may be upgraded before it exists |
