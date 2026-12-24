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

<!-- END GENERATED: capability-surface -->
