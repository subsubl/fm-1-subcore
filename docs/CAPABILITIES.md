# Capability Hub — declared features (stub)

Flag-gated accelerator surface for the M-VAVE FM-1 synth family base firmware.
The hub is **additive by law**: with nothing declared, every gate erases at
preprocessor level and the golden image stays byte-identical (parity proof in
the PR-2 body; re-proved by `tests/caps_test.py` erasure checks).

## Flags (registry names -> compile gates)

| Registry entry (`tools/caps_registry.json`) | Gate | Silicon | Status this PR |
|---|---|---|---|
| `hw-fft` | `-DFM1_CAP_HWFFT=1` | JieLi JL_FFT @ 0x1EE0400 (CON/CADR), IRQ 57 unused | WIRED, polling mode; pow2 complex+real surfaced; cross-validated off-target; iron numbers PENDING (§5.5) |
| `hw-crc` | `-DFM1_CAP_CRC=1` | JieLi JL_CRC FIFO@0x13500/REG@0x13504, poly 0x1021 MSB-first | WIRED, CRC16 only; cross-validated vs two independent software refs; endurance duty documented in registry notes |

Deferred (lab-gated for later PRs): `hw-eq`, `perf-counters`. Radios/USB host: untouched.

## Declaring capabilities (this repo)

Precedence, highest first:

1. `--caps hw-fft,hw-crc` on `tools/build.py`
2. `$FM1_CAPS="hw-fft hw-crc"` environment
3. `caps.declare` file at the repo root (gitignored; tokens, `#` comments)
4. nothing -> DEFAULT posture: zero defines, zero additive bytes

App-side `app.json` feature declarations arrive through SubFM-1 coordination
(its builder passes them down as `--caps`); this repo never reads another
project's manifests itself.

Resolution goes through `tools/cap_manifest.py::resolve_for_build()` (PR-1):
unknown/deprecated/unrouted/hygiene violations refuse loudly with the resolver's
own exit codes (family 0/2/3/4/5/6/7/8). On success the build threads
`-DFM1_CAP_*` into the app CFLAGS and emits per-capability cost-accounting
lines + projections that FEED (never replace) the measured budget gates in
`tools/build.py` near :421. Cost fields marked PENDING-MEASUREMENT are
reported by name and excluded from sums -- never zero-filled.

## Invariants honored (and where they are proved)

- **hw-fft internal-RAM window**: operand buffers must live in `[_rt_start,
  0x01C80000)`; violations refused (-1/-2) BEFORE any register write. HAL:
  `firmware/hal/fm1_caps.h`; proofs: `tests/caps/hub_selftest_host.c` (sim),
  `firmware/src/caps_selftest.c` (device, armed via `DINGHY_DEFS=-DFM1_CAP_SELFTEST=1`).
- **ZERO-COPY target**: caller addresses go verbatim into the config block's
  iadr/oadr; the SDK wrapper's staging copies (`jl_fft.c:388-395`) are
  deliberately NOT inherited. Documented in `firmware/src/caps_hub.h` contract.
- **hang guard**: bounded spin (`FM1_CAPS_FFT_SPIN_BOUND`, default 1<<22)
  instead of the SDK's unbounded poll; wedged bus refuses -4 (EBUSY), never hangs.
- **hw-crc flash-endurance duty**: RAM-resident checksumming is
  ENDURANCE-NEUTRAL (register traffic only; store saves keep their existing
  erase/write pattern). It MUST NOT motivate new periodic verification sweeps
  over flash-resident sectors, in-place check-and-fix loops bypassing
  `ag_erase_gate_wait()`, or ISR-context use (shared engine state, no
  save/restore contract). Full statement: registry `hw-crc` notes +
  `firmware/src/caps_hub.h`.
- **CRC32 honesty**: the SDK's standalone `CRC32()` is table-driven SOFTWARE
  (same cpu.a member), not this engine; 32-bit behaviour UNVERIFIED ->
  `fm1_caps_crc32` does not exist until a bench dump proves it (ledger §5.5).

## Testing

- `tests/run_tests.sh` wires: PR-1 resolver suite, PR-2 host harness
  (deterministic stdout, twice), and `tests/caps_test.py` (erasure, vector
  determinism, independent CRC references, SDK transcription, build-hook
  wiring incl. negative tests).
- Bench leg: `tests/caps/bench_run.sh` builds the armed lab image; readout
  procedure + measurement log in `tests/caps/BENCH-RESULTS.md`. Nothing may be
  upgraded [E]->[H] without a dated iron measurement there.
