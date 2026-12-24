> **Generated document — do not hand-edit.** The machine-truth sections are rendered directly from `tools/caps_registry.json`; the handwritten prose is preserved verbatim from `docs/CAPABILITIES.prose.md`. Regenerate via `python3 tools/gen_capabilities_doc.py`; drift is guarded by `tests/caps_doc_test.py` (byte-compare) with live tamper controls.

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

## Overlay declarations (hub PR-3)

App overlays REPLACE the engine slot: SubFM-1's builder lays one app C file
onto `firmware/src/dinghy.c` in a copied workspace. The v0.4 audio-guarantee
gates (the 32 KiB `.audio_text` carve contract + the layout canary) were built
for the STOCK engine geometry and therefore rejected every legitimate overlay
build -- an empirical rejection record lives SubFM-1-side (x-wave
`apps/subtest/TECHNICAL.md` §17.3; read-only reference, never edited here).
PR-3's ruling: the gates LEARN DECLARED overlay geometry instead of
blanket-rejecting deltas. This is NOT a disable switch.

Precedence, highest first (the same winner-takes-all pattern as declared
features above -- SubFM-1's `tools/build_app.py` relays overlay identity
through it WITHOUT new plumbing):

1. `--overlay NAME` on `tools/build.py`
2. `$FM1_OVERLAY=NAME` environment
3. `overlay.declare` file at the repo root (gitignored; one name, `#` comments)
4. nothing -> DEFAULT posture: stock engine, stock residency list, stock
   canary baseline -- byte-identical golden image (parity chain in the PR body)

The engine slot is SINGULAR: two different names inside one declaration source
refuse (exit 2); the same name repeated refuses (exit 5). Across sources,
precedence decides and lower-precedence disagreements are printed as notes --
visible, not fatal.

Storage: committed profiles under `firmware/overlays/<name>/`:

- `profile.json` -- strict schema 1 (unknown keys refuse): `name` (kebab-case,
  MUST equal the directory), `title`, `engine_slot` (only
  `firmware/src/dinghy.c` is supported), `status`
  (`fixture`/`candidate`/`audited`), `audit_ref` + `date_audited`
  (verification-debt culture: nothing enters without an attestation), optional
  `notes`.
- `residency.list` -- the overlay's audited SRAM-residency contract; parse
  rules identical to `firmware/audio_residency.list` (one C identifier per
  line, `#` comments, blanks ignored). Empty refuses (Q1=(a) doctrine
  travels); duplicates refuse; non-identifiers refuse.

Enforcement: `tools/build.py::residency_check` logic is UNCHANGED -- with an
overlay declared it judges the profile's list instead of the stock list, with
every property in force: non-empty contract, every listed name placed inside
`.audio_text`, set equality against the AG_RESIDENT marks (both directions),
no XIP/ROM calls from resident code, carve within the owner-approved 32 KiB
cap. The stock list stays a tree-health invariant (parsed and required
non-empty) even for overlay builds. Every measured budget gate (image slot,
RAM, pool, mul64 erratum, pool headroom) judges an overlay build exactly as a
stock build. The layout canary stands down for declared overlays by extending
PR-2's declared-config precedent (announced in the build report, never
silent); a per-overlay geometry baseline would be a second source of truth for
the same property (drift risk), so the profile carries the audit instead.

Refusal family (`tools/overlay_manifest.py`; numbered to mirror
`cap_manifest.py` where the semantic classes correspond -- 6/7 are reserved
and NEVER reused for another meaning):

| Code | Class | Fires on |
|---|---|---|
| 0 | OK | resolved |
| 2 | USAGE | bad arguments; >1 name in one source; missing root/profile files when declared |
| 3 | MALFORMED | name violates the kebab vocabulary; invalid JSON; non-identifier list lines |
| 4 | UNKNOWN | no `firmware/overlays/<name>/` (close-match hints offered) |
| 5 | DUPLICATE | repeated name in one source; duplicate list entries |
| 6 | MISMATCH | post-link: declared expectations contradict the LINKED image (tampered/stale audited list vs placed set, carve over cap, XIP call from resident code) -- raised by `tools/build.py` |
| 8 | HYGIENE | profile data violates its own contract (strict keys, engine-slot lock, empty list, bad status/date/attestation) |

Proofs: `tests/overlay_test.py` (host suite wired into `run_tests.sh`:
refusal families, precedence, gate-logic invariance, fixture/store integrity)
and `tests/caps/overlay_device_proof.py` (DEVICE leg: mirrors the builder's
workspace procedure -- copytree + engine-slot overlay + `build.sh` -- positive
control L1 plus tamper/unknown/malformed/duplicate negatives L2-L6 plus the
default-in-harness parity leg L7). Production profiles for real SubFM-1 apps
(subtest/x-wave, twoop) are committed during the coordinated re-pin window --
owner word pending; see `firmware/overlays/README.md` for the audit procedure.

## Testing

- `tests/run_tests.sh` wires: PR-1 resolver suite, PR-2 host harness
  (deterministic stdout, twice), `tests/caps_test.py` (erasure, vector
  determinism, independent CRC references, SDK transcription, build-hook
  wiring incl. negative tests), and `tests/overlay_test.py` (PR-3: overlay
  resolver refusal families, declaration precedence, gate-logic invariance
  under declared profiles, fixture/store integrity; DEVICE leg via
  `tests/caps/overlay_device_proof.py`, run separately like the bench leg).
- Bench leg: `tests/caps/bench_run.sh` builds the armed lab image; readout
  procedure + measurement log in `tests/caps/BENCH-RESULTS.md`. Nothing may be
  upgraded [E]->[H] without a dated iron measurement there.

- PR-4 doc guard: `tests/caps_doc_test.py` regenerates this doc to a temp
  file and byte-compares it against the committed one (loud failure with a
  regen hint on drift), drives the tamper controls live (a mutated COPY of
  the registry must make the guard fail; restoring the facts must make it
  pass again), and pins the pre-PR-4 prose
  (`tests/fixtures/capabilities_prose_baseline.md`, sha-pinned) as an
  ordered-subsequence phrase-identity check -- zero prose rewrite is proved,
  not promised. Regenerate: `python3 tools/gen_capabilities_doc.py`;
  verify without writing: append `--check`.

<!-- BEGIN GENERATED: capability-surface -->

## Capability surface — every registry entry, rendered from the registry

_Source: `tools/caps_registry.json` (schema 1, seeded 2026-12-24). 34 entries: 12 core, 13 gated, 9 unrouted; 3 excluded claims refused by name below. Ledger: AC791N-CAPABILITY-LEDGER.md (SubFM-1-plans)._

> Owner: 'Our core should include everything and then stuff be picked when developing an app.' Hub ruling: flag-gated capability exposure; default image stays lean/pure; nothing enters without a ledger row (verification-debt rule, ledger §5.5). REFUTED claims NEVER enter -- see 'excluded'.

_Honesty legend — labels travel verbatim from the registry: **[E]** estimated (ledger/SDK evidence, not measured) · **[H]** measured (host/device/bench) · **[V]** vendor-published. A cost field rendered **PENDING** is `{"value": null}`: PENDING MEASUREMENT — reported by name+source on its entry, excluded from every sum, never silently zero-filled. An em-dash cost means no cost assumed / not applicable. Four-lens **n/a** is a registry null: neither affirmed nor denied. Nothing may be upgraded [E]→[H] without a dated iron measurement in `tests/caps/BENCH-RESULTS.md` (verification-debt rule, ledger §5.5). Full notes, sources and evidence live in the registry — this doc mirrors it, it does not replace it._

### Core surfaces — surfaced by SubCore today; non-additive cost (already in the golden-proved base image); no gate (12)

_surfaced by SubCore today; non-additive cost (already in the golden-proved base image); gate: null_

#### `audio-out` — I2S/ALNK0 audio output path (24-bit DMA, Q15->24 bit) + codec control lines
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.2 'I2S/ALNK x2' + 'External codec' rows
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: already in the base image (golden-proved v0.4 geometry); audio ISR cost is specced in AUDIO-GUARANTEE-SPEC, not here

#### `ext-codec` — External 24-bit stereo audio codec over ALNK0 (part number unresolved)
- Ledger: PARTIAL — AC791N-CAPABILITY-LEDGER.md §4.2 'External codec part number CS4344' row
- Four lenses: silicon can n/a · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface. The 'CS4344' part number appears in NO consulted source; settle visually or by sniffing the control bus (ledger BQ-2)
- Dependencies:
  - audio-out

#### `usb-device` — USB FS device: USB-MIDI, UAC-out stream, SysEx updater, optional CDC
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.4 'USB FS device' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (docs/API.md midi_get/midi_send, FELUCCA_UAC; EP4 IN isochronous)

#### `gpio` — GPIO ports A-H matrix: keys, knobs (software-decoded encoders), LEDs, codec ctrl
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'GPIO ports A-H' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (hal/fm1_input.h matrix; all 48 pins assigned/active on FM-1, WEB aroum §8)

#### `uart-midi` — UART1 TRS MIDI-IN (31250 baud, DMA ring)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'UART x3' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (src/midi_uart.c; PH8 MIDI-IN; UART0/UART2 exist in silicon but are not routed to user-accessible connectors)

#### `spi-lcd` — SPI1 display path: ST7789-class 240x240 panel (PC9 CLK, PC10 DO, PC7 CS, PC8 D/C)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'SPI x4 controllers' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (src/lcd.c; 12 MHz mandated budget, docs/API.md Screen)

#### `sar-adc` — SAR ADC: 10 external-mux channels, 10-bit (/1024); PB6 MASTER pot + PB1 battery in use
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'SAR ADC' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (hal/fm1_adc.h; owner '10-ch 10-bit' claim VERIFIED by ledger)

#### `timers` — Timer resources: TIMER4 24 MHz free-running tick, TIMER5 10 kHz scan / 2 kHz polls
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'Timers x6' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (hal/fm1_time.h FM1_TICKS_PER_US 24; src/midi_uart.c TIMER5 ISR). TIMER0-3, GPCNT capture exist in silicon, unused by core.

#### `watchdog` — Watchdog (armed, 8 s), fed by the platform contract
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'Watchdog' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (docs/API.md contract 'feeds the watchdog (8 s ...)')

#### `pmu` — Integrated PMU (LDO/DCDC, power domains, sleep targets); reset paths used today
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'Integrated PMU' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: partly surfaced (reset paths only, ledger 'partly (reset paths)'); SW node + 10 uH inductor L2, DCVDD14 rail (WEB aroum §7)

#### `flash-xip` — Co-packaged SFC flash (Puya 0x856014 / UC25HQ80 0xB36014): XIP window + runtime flash driver + NSLOT store
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'Co-packaged Puya P25Q80-family flash' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface (hal/fm1_flash.h mirrors SDK sequence; store.h regions per board; app slot 581564 B fm1 / 619520 B smk37)

#### `boot-rom` — Mask-ROM boot + USB recovery (WL82 UBOOT1.00, VID 0x4C4A PID 0x8057)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'Boot ROM' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces yes
- Gate: none — core surface, already in the golden image
- Cost: no additive cost model — non-additive: core surface; rescue depends on it (src/platform.c boot guard -> USB rescue -> ROM; build.sh requires uboot.boot)

### Flag-gated candidates — zero bytes until the flag and its driver land; declaring one feeds the budget gates (13)

_flag-gated capability candidate; zero bytes until the flag and its driver land (PR-2+)_

#### `hw-fft` — Hardware FFT/IFFT (JL_FFT: real & complex, 10-2048 pts incl. non-power-of-2)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.1 'Hardware FFT/IFFT' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces yes
- Gate: `FM1_CAP_HWFFT` (off by default; zero bytes until declared)
- Cost: xip 6144 B [E] · ram 0 B [E] · pool 8192 B [E] · ISR-class 16262 cyc [V]
- Dependencies:
  - operand buffers in internal RAM (ledger §4.1)
  - IRQ_FFT_IDX shared with nothing else in core; spinlock-guarded wrappers exist in SDK (jl_fft.c ~390)
- Implementation: PR-2 (caps/hub-pr2): firmware/hal/fm1_caps.h (JL_FFT CON@0x1EE0400/CADR@0x1EE0404 primitives; start-poll-clear sequence transcribed from SDK apps/common/jl_math/jl_fft.c vc_hw_fft/vc_hw_ifft + fftvec_math_drv.h config tables); firmware/src/caps_hub.h (config-word selector, internal-RAM window invariant [_rt_start,0x01C80000), zero-copy runner, bounded-spin hang guard); firmware/src/caps_selftest.c (device bench leg, .noinit readout fm1_caps_st); cross-validation: tests/caps/hub_selftest_host.c (host sim) + committed deterministic vectors tests/caps/vectors/hub_vectors.json <-> firmware/src/caps_vectors.h; wiring: tools/build.py resolve_for_build hook (--caps/$FM1_CAPS/caps.declare)

#### `hw-vector` — Vector/matrix engine (strided s8/s16/s32 add/sub/mul/MAC/dot/min/max/mag^2)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.1 'Vector/matrix engine' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_VECTOR` (off by default; zero bytes until declared)
- Cost: xip 3072 B [E] · ram 0 B [E] · pool 0 B [E] · ISR-class —

#### `hw-eq` — Hardware EQ: cascaded float biquads, <=63 sections, 8 ch (JL_EQ)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.1 'Hardware EQ' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_EQ` (off by default; zero bytes until declared)
- Cost: xip 2048 B [E] · ram 0 B [E] · pool 1280 B [E] · ISR-class —
- Dependencies:
  - EQ_CORE_V1 / CONFIG_EQ_SUPPORT_ASYNC board DEFINES precedent (ledger §4.1)
  - IRQ_EQ_IDX

#### `hw-src` — Sample-rate converter (JL_SRC: s16, 1-8 ch, <=65535 Hz)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.1 'Sample-rate converter' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_SRC` (off by default; zero bytes until declared)
- Cost: xip 2048 B [E] · ram 0 B [E] · pool 0 B [E] · ISR-class —

#### `dma-copy` — Copy DMA (sync/async/list) for bulk transfers
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.1 'Copy DMA' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_DMA` (off by default; zero bytes until declared)
- Cost: xip 1024 B [E] · ram 0 B [E] · pool 0 B [E] · ISR-class —
- Dependencies:
  - IRQ_DMA_COPY_IDX / IRQ_LDMA_IDX

#### `perf-counters` — Performance counters / guards / trace (corex2 block 0x1EEE000: per-core IF/RD/WR_UACNT, TL_CKCNT, TTMR; WR_LIMITn, PC_LIMIT0/1, JL_DBG bp/watchpoint, 4-entry ETM)
- Ledger: PARTIAL — AC791N-CAPABILITY-LEDGER.md §4.1 'Performance counters / guards / trace' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_PERF` (off by default; zero bytes until declared)
- Cost: xip 1024 B [E] · ram 512 B [E] · pool 0 B [E] · ISR-class —
- Dependencies:
  - LAB-GATE DOCTRINE: ships behind an AG_AUDIO_PROFILE-style lab gate only (ledger §7.1 #4); never in production builds (melodee AUDIO_LAB_GUARDED doctrine, audio_guarantee.h lineage)

#### `internal-dac` — Internal DAC (on-chip analog out; DACL/VCM/HPVSS/DACVDD/AHVDD pins bonded)
- Ledger: PARTIAL — AC791N-CAPABILITY-LEDGER.md §4.2 'Internal DAC' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_DAC` (off by default; zero bytes until declared)
- Cost: xip 1024 B [E] · ram 0 B [E] · pool 0 B [E] · ISR-class —
- Dependencies:
  - BENCH GATE BQ-2: whether DACL nets to anything on the FM-1 PCB is unconfirmed (ledger §4.2 '?')

#### `wifi-sta` — Wi-Fi 802.11 b/g/n 2.4 GHz (MCS0-7, 20/40 MHz); STA start minimal, AP/P2P later
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.3 'Wi-Fi' + 'Modes STA / AP / P2P' rows
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces no
- Gate: `FM1_CAP_WIFI` (off by default; zero bytes until declared)
- Cost: xip 153600 B [E] · ram PENDING · pool PENDING · ISR-class —
- PENDING MEASUREMENT (excluded from sums, never zero-filled): ram_bytes — "unknown until a real WiFi build is measured; not guessed" [E]
- PENDING MEASUREMENT (excluded from sums, never zero-filled): pool_bytes — "unknown until measured" [E]
- Dependencies:
  - OWNER RADIO SIGN-OFF + jurisdiction check before ANY transmitting build ships (ledger §6.4 risk register: stock certification covers the STOCK product, not our mods)
  - antenna confirmed soldered (red wire at pad P1, WEB aroum §6); '1x1 SISO' phrase itself UNVERIFIED

#### `bt-dual` — Bluetooth Dual-Mode V5.0 BR/EDR + BLE (same antenna as Wi-Fi; PTA coexistence)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.3 'BT Dual-Mode' + 'PTA coexistence' rows
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces no
- Gate: `FM1_CAP_BT` (off by default; zero bytes until declared)
- Cost: xip 122880 B [E] · ram PENDING · pool PENDING · ISR-class —
- PENDING MEASUREMENT (excluded from sums, never zero-filled): ram_bytes — "unknown until measured" [E]
- PENDING MEASUREMENT (excluded from sums, never zero-filled): pool_bytes — "unknown until measured" [E]
- Dependencies:
  - OWNER RADIO SIGN-OFF + jurisdiction check (ledger §6.4)
  - PTA time-sharing with wifi-sta (rf_coexistence_config.h)

#### `ble-midi` — BLE MIDI (product-level; stock M-VAVE firmware uses it)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.3 'Stock BLE MIDI' row + §5.3 tension resolution
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes yes · SubCore surfaces no
- Gate: `FM1_CAP_BLE_MIDI` (off by default; zero bytes until declared)
- Cost: xip 24576 B [E] · ram PENDING · pool PENDING · ISR-class —
- PENDING MEASUREMENT (excluded from sums, never zero-filled): ram_bytes — "unknown until measured" [E]
- PENDING MEASUREMENT (excluded from sums, never zero-filled): pool_bytes — "unknown until measured" [E]
- Dependencies:
  - bt-dual
  - OWNER RADIO SIGN-OFF (ledger §6.4)

#### `usb-host-uac` — USB host-mode UAC1 mic IN (real RTA measurement path)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.4 'Host-mode UAC1 mic IN' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_USB_HOST_UAC` (off by default; zero bytes until declared)
- Cost: xip 20480 B [E] · ram PENDING · pool PENDING · ISR-class —
- PENDING MEASUREMENT (excluded from sums, never zero-filled): ram_bytes — "unknown until bring-up measurement" [E]
- PENDING MEASUREMENT (excluded from sums, never zero-filled): pool_bytes — "unknown until bring-up measurement" [E]
- Dependencies:
  - BENCH GATES BQ-5/BQ-6: USB-C connector VBUS/ID wiring + host bring-up plan (ledger §4.4 '?', §7.2)
  - FM-1 USB-C is currently device-wired; OTG controller present in register map but 'USB 2.0 OTG' speed-class wording PARTIAL (FS PHY pins only on board)

#### `hw-crc` — Hardware CRC (JL_CRC16/32) for store/slot integrity and update checks
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §5.1 roll-up (AES/SHA/CRC/TRNG VERIFIED block) + §7.1 #2 recommendation; core SW precedent: tools/build.py crc16 (CCITT) over store regions
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces yes
- Gate: `FM1_CAP_CRC` (off by default; zero bytes until declared)
- Cost: xip 512 B [E] · ram 0 B [E] · pool 0 B [E] · ISR-class —
- Implementation: PR-2 (caps/hub-pr2): firmware/hal/fm1_caps.h (JL_CRC FIFO@0x13500 WO / REG@0x13504 RW streaming primitives; engine family decoded from cpu/wl82/liba/cpu.a crc16.c.o LLVM-IR disassembly: poly 0x1021 MSB-first, init-configurable REG seed, FIXED-FUNCTION -- no poly register exists); firmware/src/caps_hub.h fm1_caps_crc16()/fm1_caps_crc16_chain() service + endurance duty statement; cross-validation: tests/caps/hub_selftest_host.c vs decoded-engine model + tools/build.py crc16 (in-repo SW reference) + published check value '123456789'->0x31C3; wiring: tools/build.py resolve_for_build hook

#### `trng-aes-sha` — TRNG / AES / SHA crypto blocks (silicon + SDK-exposed)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §5.1 roll-up VERIFIED block ('AES/SHA/CRC/TRNG')
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes n/a · SubCore surfaces no
- Gate: `FM1_CAP_CRYPTO` (off by default; zero bytes until declared)
- Cost: xip 4096 B [E] · ram 0 B [E] · pool 0 B [E] · ISR-class —

### Unrouted silicon — NO FM-1 board route (pins consumed, conflicting or absent); declaring one is refused loudly (NOT_ROUTED family, resolver exit 7) (9)

_silicon/SDK capability with NO FM-1 board route (pins consumed, conflicting or absent); declaring it is refused loudly (NOT_ROUTED family)_

#### `mic-adc` — Audio ADC / mic preamps x4 differential (MIC0..MIC3) + 4 line-in AUX
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.2 'Audio ADC / mic preamps' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_MIC_ADC` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: capability is UNAVAILABLE on FM-1 -- pins consumed (PA1/PA2 = 595 RCLK + backlight; PH8/PH9 = UART MIDI-IN + LED row; PA3/PA4 = 595 SER/SRCLK; PH5/PH6 = LED rows)

#### `pdm-mic` — PDM links x2 (PLNK0/PLNK1, mic L/R or DAT0/1)
- Ledger: PARTIAL — AC791N-CAPABILITY-LEDGER.md §4.2 'PDM links' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_PDM` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: not routed on FM-1 per ledger ('not routed (?)')

#### `spdif-rx` — S/PDIF receive (ports A-D: PC7/PC8/PA7/PA8, IEC61937 passthrough)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.2 'S/PDIF receive' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_SPDIF` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: pins conflict with LCD CS/D-C -> effectively unroutable on FM-1 (ledger §4.2 'dormant')

#### `i2c` — I2C controller x1 (4 IO-map options)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'I2C' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_I2C` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: not routed per ledger ('not routed (?)'); codec control might ride I2C or bit-bang -- BQ-2 covers

#### `sd-sdio` — SD/SDIO controllers x2 (SD0/SD1)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'SD/SDIO' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_SDIO` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: not routed; dormant per ledger §7.4

#### `touch-keys` — Capacitive touch (CTMU x3 ch, PLCNT x3 ch)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'Capacitive touch' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_TOUCH` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: not routed; dormant per ledger §7.4

#### `ir-remote` — IR remote (receiver + codes)
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'IR remote' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_IR` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: not routed; dormant per ledger §7.4

#### `pwm` — PWM x8 channels + dead-time/complementary knobs; MCPWM block
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'PWM' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_PWM` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: not routed; MCPWM explicitly dormant per ledger §7.4

#### `camera-video` — Camera ISP / JPEG codec / UVC-video / RGB-LCD (LCDC) / OSD block
- Ledger: VERIFIED — AC791N-CAPABILITY-LEDGER.md §4.5 'Camera ISP / JPEG codec / UVC-video / RGB-LCD (LCDC) / OSD' row
- Four lenses: silicon can yes · SDK exposes yes · FM-1 routes no · SubCore surfaces no
- Gate: `FM1_CAP_CAMERA` (off by default; zero bytes until declared)
- Cost: no additive cost model — no cost model: NO camera/video pins on FM-1 (ledger 'correctly' unused; dormancy confirmed)

## Excluded claims — REFUSED entry, visible by name

_Verification-debt rule (ledger §5.5): no row-grade evidence, no entry. These tokens are NOT capabilities and never enter the hub; they stay visible HERE, by name, with their ledger reason, so nobody re-declares them. The resolver refuses them by name with the reason (exit family 4, UNKNOWN)._

- **`quadrature-decoder`** — ledger row: AC791N-CAPABILITY-LEDGER.md §4.5 'Hardware quadrature decoder' row — REFUTED -- exhaustive SDK search (asm/WL82.h register map, include_lib/driver/**, full-tree grep 'quadrature|qdec|rotary|EC11|incremental enc') found ZERO hits. FM-1 encoders are GPIO matrix rows decoded in SOFTWARE (hal/fm1_input.h:22-30, 10 kHz poll). The cautionary precedent for the verification-debt rule (ledger §5.5): an owner-dump bullet died on contact with the register map. Never enters the hub.
- **`wifi-monitor-rawrf`** — ledger row: AC791N-CAPABILITY-LEDGER.md §4.3 'Monitor mode / raw-RF bypass' row — UNVERIFIED -- MP_TEST_MODE exists and rf_coexistence_config.h is present, but no public monitor-mode API was found in headers; would need wl_rf lib spelunking / JieLi NDA docs. Verification-debt rule (ledger §5.5): no row-grade evidence, no entry.
- **`chip-temp-range`** — ledger row: AC791N-CAPABILITY-LEDGER.md §4.5 'Operating temp' row — UNVERIFIED for the chip locally -- the -40..+85 figure seen belongs to the FLASH datasheet's industrial grade (Puya P25Q80SL), not the SoC. Not a declarable peripheral capability in any case.

## Ledger rows intentionally not seeded

_Ledger rows intentionally NOT seeded as capabilities (documented for the overseer): 'Network stacks' (lwIP/mbedTLS/wolfSSL/curl/MQTT/... inventory row -- library inventory, not a declarable peripheral; consumers arrive with wifi-sta/bt-dual), 'Audio server / codecs libs' (SDK library inventory), 'PTA coexistence' (infrastructure detail folded into wifi-sta/bt-dual dependencies), 'Modes STA/AP/P2P' (folded into wifi-sta notes), platform-fact rows (identity, clocks, SRAM arithmetic, cache/MMU) which live in ledger §1-§3, not the capability tables._

---

_End of generated region. Rendered by `python3 tools/gen_capabilities_doc.py` from `tools/caps_registry.json` + `docs/CAPABILITIES.prose.md`; drift is caught by `tests/caps_doc_test.py` (byte-compare) and by `python3 tools/gen_capabilities_doc.py --check`. The prose above and below this region is handwritten and preserved verbatim._

<!-- END GENERATED: capability-surface -->
