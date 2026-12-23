# WASM sim pilot — Tier-1 prototype report (T1 + T2)

SPDX-License-Identifier: GPL-3.0-only

Branch `feat/wasm-sim-pilot`, base `main @ 9f7e9d4`. **Prototype only**: everything additive
under `tools/` + `tests/sim/` + this doc. No changes to `firmware/src/**`, `tools/build.py`,
`store.h`, workflows, or `tests/run_tests.sh` (verified by `git status --porcelain`: the only
entries are the new paths). Production integration gates on the Audio Guarantee spec's
Phase-1a topology (`SubFM-1/subcore-audio-spec/AUDIO-GUARANTEE-SPEC.md`); wiring this pilot
into CI is the documented future step T2.3/E2 below.

Research basis: `SubFM-1-wasm-study/WASM-STRATEGY.md` — §2 micro-proof method, §3 risk
ledger, §5 tasks T1/T2. The binding parity contract targets the **host rig** as arbiter
(§3 R1): *sim ≡ host rig, not ≡ device preemption*.

## What was built

| Path | Lines | Role |
|---|---|---|
| `tools/wasm-pin.md` / `.json` | 101 / 27 | Toolchain pin: zig 0.13.0 + Binaryen 120, URLs, observed SHA-256s, sizes, upgrade policy (JieLi-pin discipline per `docs/BUILDING.md`) |
| `tests/sim/sim.c` | 632 | The shim: Asyncify driver + libc surface over which the **unchanged** `firmware/src/dinghy.c` (via `platform.c` → `DINGHY_HOST` → `tests/host.c`) compiles to wasm32-freestanding |
| `tests/sim/shim/{stdio,stdlib,string}.h` | 67 | Declarations for the libc subset `tests/host.c` actually calls |
| `tests/sim/build.sh` | 68 | Pinned-toolchain build; mirrors `run_host.sh` flags; enforces the ≤600 KB payload budget (fail loud) |
| `tests/sim/smoke.mjs` | 132 | T1 acceptance harness: boot, init guard, screen hash, real-time factor, WAV capture checks |
| `tests/sim/render_wav.mjs` | 83 | T2 side-B renderer: script → WAV captured from host.c's own `write_wav`, + stats JSON |
| `tests/sim/scripts/parity_sweep.txt` | 42 | The scripted test: hello.txt's fixed tones (C4+E4+G4 chord @6 s, shots, button touches) + a 27-key ascending sweep @40 ms/key |
| `tools/check_wasm_parity.py` | 389 | T2 gate: native rig vs wasm, offset-compensated compare, FFT tone accuracy, glitch_detect over both, negative controls |

The park/rewind seam lives in the sim's `realloc`/`exit` shims, not in `platform_poll`:
`tests/host.c` owns `platform_poll` (static) and calling `realloc` once per rendered 256-frame
ISR block is exactly the device's take-turns granularity — so repeated park/rewind is proved
on the real app without editing the rig (see §Asyncify notes for why this took three attempts).

## T1 acceptance — measured (all numbers from commands actually run, 2026-12-23)

Toolchain: `zig version` → **0.13.0**; `wasm-opt --version` → **wasm-opt version 120
(version_120)** (Debian `binaryen 120-4`, `/usr/bin/wasm-opt`); node **v22.24.0**.
Pins + SHA-256s: `tools/wasm-pin.{md,json}`.

Build (`ZIG=... WASM_OPT=/usr/bin/wasm-opt sh tests/sim/build.sh`):

```
sim: build/sim/subcore.wasm  51454 bytes  sha256 b8b4bfb314063df5899033bbd1642c59d4b65bbbcf2cec0636dceb7b6fb3f154
sim: ok (51454 <= 614400 budget)
```

| Criterion (study §5 T1) | Target | Measured | Verdict |
|---|---|---|---|
| wasm module size | ≤ 600 KB (614,400 B) | **51,454 B** (8.4% of budget; 209,693 B raw before `wasm-opt -O2 --asyncify --strip-*`) | PASS |
| `sim_init(44100)==0` | boots | 0; `sim_init(48000)` rejected −1 (engine is 44.1k-locked like the device tables) | PASS |
| Screen hash non-blank | draws | `fb_hash=0xfb4bbf5c`, 11,133/57,600 non-black pixels | PASS |
| ≥ 10× real time in node, no stall | 10× | **137.3×** (hello.txt, run mode: 68.5 ms wall for 9.40 s audio); **182.7×** run / **142.6×** step mode on parity_sweep (gate stats) | PASS |
| Asyncify coroutine works | park/rewind | step mode: **1,653 park/resume cycles** (one per 256-frame ISR block) → WAV **byte-identical** to synchronous run mode | PASS |
| shim libc correctness | self-tested | `sim_selftest_sscanf()` mask `0b111111` — all six `read_script` formats match glibc semantics (incl. `%*`-suppresses-no-argument) | PASS |

Smoke output (`node tests/sim/smoke.mjs`, full log): every line PASS, `smoke: ALL PASS`.

## T2 parity gate — measured

Run: `ZIG=... WASM_OPT=... python3 tools/check_wasm_parity.py` (script:
`tests/sim/scripts/parity_sweep.txt`; native side built with the exact `run_host.sh` recipe).

```
L1 stream : offset +0 words -> 0 diffs, max|delta|=0 over 846336 words  [PASS]
L1b step  : step-mode WAV byte-identical to run-mode (parks=1653)  [PASS]
L2 fft    : peaks native=[261.1, 330.0, 392.2] wasm=[261.1, 330.0, 392.2] centroid 353.97 vs 353.97 Hz (bin 2.22)  [PASS]
L3 glitch : native findings=0 {} | wasm findings=0 {}  [PASS]
NC N0   : expected pass, got pass (ndiff=0, max|delta|=0)  [PASS]
NC N1   : expected fail, got fail (ndiff=104796, max|delta|=29385)  [PASS]
NC N2   : expected fail, got fail (ndiff=226142, max|delta|=28466)  [PASS]
NC N3   : expected fail, got fail (ndiff=1, max|delta|=1)  [PASS]

parity verdict: PASS   (report: build/parity/report.json)
```

Layer details:

- **L1 stream** — int16 PCM compared after offset compensation. Verdict offsets are
  quantum-aligned only (−2…+2 × 512-word ISR blocks = the study's known 256-frame offsets);
  a continuous ±128-word scan is reported as diagnostic only, so sub-quantum drift can never
  slide past. **Measured: offset 0, zero differing words, max|Δ| = 0 over 846,336 words**
  (423,168 stereo frames ≈ 9.6 s). The known 256-frame offset did not materialise because
  both sides run host.c's identical serialisation and capture host.c's own `write_wav`
  buffer — the two WAVs are byte-identical files
  (sha256 `8b488b6f933a8e68…` on native, wasm-run and wasm-step alike). Stronger than the
  study's tolerance design required (max|Δ|=0 target met with no compensation needed).
- **L1b step-mode determinism** — the Asyncify path (1,653 park/rewind cycles) produces a
  byte-identical WAV to the synchronous path: coroutine round-trips do not drift samples.
- **L2 FFT tone accuracy** — Hann-windowed spectrum of the sustained chord (6.3–7.2 s):
  dominant peaks 261.1 / 330.0 / 392.2 Hz on both sides (the engine's tuning table for
  C4/E4/G4; equal-temperament reference 261.6/329.6/392.0), spectral centroid 353.97 Hz
  both, tolerance 1 FFT bin (2.22 Hz). Tone accuracy preserved, not just sample equality.
- **L3 glitch detector** — validated `SubFM-1-audio/glitch_detect.py --json` over BOTH WAVs:
  zero findings, identical (empty) finding-class counts on each side, exit 0 both.

### Negative controls (proven both ways — house culture)

A gate that cannot fail is not a gate. Each control must behave as labelled; the gate exits
non-zero if any misbehaves:

| Control | Input | Expected | Measured |
|---|---|---|---|
| N0 self | native vs native | comparator PASSes | ndiff=0, max\|Δ\|=0 ✓ |
| N1 mistime | chord moved 6000→6012 ms, rendered through wasm | FAIL | ndiff=104,796 words, max\|Δ\|=29,385 LSB ✓ |
| N2 detune | chord mask 0x4880→0x4881 (+F3, different voice allocation) | FAIL | ndiff=226,142 words, max\|Δ\|=28,466 LSB ✓ |
| N3 lsbflip | one sample's low bit flipped inside the wasm WAV @6.5 s | FAIL | ndiff=1 word, max\|Δ\|=1 LSB ✓ — sensitivity floor is 1 LSB |

Honest note from building N1: the first version shifted the chord by **1 ms** and the gate
reported "pass" — the shift landed inside the same 256-frame render block, so both renders
were legitimately identical (quantisation of the ISR block, not a parity hole). The control
was changed to 12 ms to cross the block quantum. Documented because it defines what "mistimed"
means against this engine's granularity.

### Cross-check: Binaryen 133 (the obervave-referenced version)

Full gate re-run with `WASM_OPT=binaryen-version_133/bin/wasm-opt`: **PASS**, identical
layer results; module 51,471 B, sha256 `4cea1a3b84f92001…` (different bytes, same behaviour).
This upgrades `tools/wasm-pin.md`'s 120↔133 tolerance note from citation to direct
observation on this pilot. The pin stays 120 (what Debian ships here); a bump is a
deliberate, verified act per the pin's upgrade policy.

## Asyncify notes (hard-won, for the next integrator)

1. **Empty imports work**: after `wasm-opt --asyncify`, the four asyncify functions become
   module-owned exports; `WebAssembly.instantiate(buf, {})` succeeds (verified; same shape
   as the study's micro-proof and obervave's worklet).
2. **`__attribute__((noinline))` on `realloc`/`exit` is load-bearing.** With plain `-O2`,
   clang merged `app_main` + host.c's `platform_poll` + `realloc` into one giant function,
   erasing the call boundary at `start_unwind`; the whole 9.4 s render completed and *then*
   trapped (`RuntimeError: unreachable`). Asyncify unwinds through real CALL boundaries —
   obervave marks its `platform_poll` noinline for the same reason ("Asyncify instruments
   the callers of the function that unwinds"). Keep the attribute; comment says why.
3. **`exit()` shape matters**: no `_Noreturn`, no `__builtin_trap()` after `start_unwind` —
   the proven micro-proof toggle shape (set flag, call start_unwind, fall off the end). An
   earlier trap-on-non-escape version poisoned the escape path. Loudness lives in the
   harness instead (`sim_done`/`sim_exit_code`/capture checks all assert).
4. **Coroutine stack**: 64 KB `aco_stack` (raised from the micro-proof's 16 KB — the real
   `app_main`+`platform_poll` frame chain is deeper, exactly as study §2 warned) + lld main
   stack 256 KB via `-Wl,-z,stack-size=262144` (obervave precedent).
5. **Shim size deviates from the study's ~200-line estimate** (632 + 67 lines): obervave
   `#define`s printf/fprintf away and serves samples from arrays; SubCore's `tests/host.c`
   genuinely calls `fopen/fgets/sscanf/fprintf/fwrite/realloc/exit/getenv`, and the
   additive-only rule forbids editing it — so the FILE layer is real (script reader + WAV/PPM
   capture buffers + a mini printf/sscanf subset matched to glibc on host.c's six formats,
   self-tested in-module). That is the cost of "same source, untouched rig".

## Honest limits — what Asyncify cannot yet carry (study §3)

- **ISR-shaped UAC ring stubs**: the host rig bypasses `usb.c`'s UAC path entirely (no USB
  host exists in a browser; study §2.2 row "UAC ring — Yes-ish"). The sim inherits host.c's
  serialisation, so ring/band discipline (dinghy#13's 1.7%-repeat lesson) is **not exercised**
  by this pilot. A future E-phase sim that models the ring must keep band accounting identical
  to host.c or parity tests chase ghosts.
- **Browser AudioWorklet clock**: nothing here ran in a real browser. Latency/jitter/underrun
  under CPU throttle is unmeasured (study §4 item 1; task T3). The node numbers above prove
  compute headroom (≥10× real time), not browser audio-thread behaviour.
- **R1 serialisation contract**: sim ≡ host rig, not ≡ device preemption. Contention-dependent
  apps (USB bursts mid-render, flash-erase blackouts) could differ on device; the AUDIO-
  GUARANTEE Phase-2 deadline-injection stress remains the device-truth arbiter.
- **R2 clock drift**: both sides lock 44,100 Hz like host.c; the device crystal is truly
  44,117.647 Hz (+400 ppm). Sim↔host agree; neither equals the crystal. Preview, not guarantee.
- **Per-millisecond parking** would need a call inside `platform_poll` (host.c-owned) — a
  rig edit, out of scope for the additive pilot; block-granular (5.8 ms) parking is what
  step mode proves today.

## Future steps (deliberately NOT wired)

- **T2.3/E2**: wire `check_wasm_parity.py` into CI *after* Phase-1a topology lands
  (production gate = AUDIO-GUARANTEE-SPEC); until then it is a manual tool. Nothing here
  touches `tests/run_tests.sh`.
- **T3**: headless-Chrome AudioWorklet benchmark on this sim + embed deep-link contract.
- Pin watch job (weekly URL/release checks per study §4(d)) — candidate list in
  `tools/wasm-pin.md` §Upgrade policy item 5.

## Reproduce

```sh
# tools (pinned; see tools/wasm-pin.md for install + hashes)
export ZIG=/path/to/zig-linux-x86_64-0.13.0/zig     # zig 0.13.0
export WASM_OPT=$(command -v wasm-opt)              # Binaryen 120

sh tests/sim/build.sh                               # -> build/sim/subcore.wasm (<=600 KB enforced)
node tests/sim/smoke.mjs                            # T1 acceptance, exits non-zero on any FAIL
python3 tools/check_wasm_parity.py                  # T2 gate + negative controls, verdict PASS/FAIL
```
