# Changelog

Every SubCore release. The packages and their build attestations are on the
[releases page](https://github.com/subsubl/fm-1-subcore/releases) when they are published; the Firmware Hub
installs them ([thefirmwarehub.com](https://thefirmwarehub.com)). Identity: packages from `subcore-v0.3` carry the
owner-chosen family FM-1_07Y (SMK-37 Pro_99Y) for release 0.Y — decision 2026-12-23, minors 070–079 verified FREE
on the live catalog; repoint landed as ONE coordinated two-repo edit with SubFM-1's builder, which now serves both
literal generations ([docs/APPS-INTERFACE.md](docs/APPS-INTERFACE.md), Decision log). Tags follow `subcore-vX.Y`;
apps pin those tags, never branches.

## Unreleased

_Applied 2026-12-24: PR-2 (#10 -> main 8c2dd8c), PR-3 (#11 -> main 3ca1c5d) and PR-4 (#12 -> main 41b6e6b53956) staged at their merge touches; the PR-1 (#9) bullet was caught up in the first surgery — none of these merges had yet touched CHANGELOG (house convention drafts these at merge time)._

- Capability Hub PR-4: generated Capabilities doc -- docs/CAPABILITIES.md is
  now rendered directly from tools/caps_registry.json by
  tools/gen_capabilities_doc.py (all 34 entries: four-lens status, gate
  flags, [E]/[H]/[V] cost labels verbatim, PENDING-MEASUREMENT nulls
  reported by name+source and never summed, implementation refs; excluded
  REFUTED/UNVERIFIED claims stay visible by name with ledger reasons;
  skipped-rows note carried through), with a provenance header, the
  handwritten prose preserved verbatim via docs/CAPABILITIES.prose.md
  (phrase-identity asserted against a sha-pinned pre-PR-4 baseline), and a
  drift-guard suite (tests/caps_doc_test.py, run_tests.sh) with live
  tamper controls: mutating a registry copy or hand-editing the doc makes
  --check fail loudly with a regen hint; restoring passes. firmware/,
  tools/build.py, store.h and CHANGELOG.md zero-diff; anchors x1 intact.

- Capability Hub PR-3: overlay-aware residency-gate unlock -- declared overlay
  profiles (firmware/overlays/<name>/: audited residency.list + attested
  profile.json) let app-engine overlays keep the v0.4 audio guarantees: the
  unchanged carve/residency/XIP-call gate logic judges the DECLARED contract
  instead of rejecting every engine-slot replacement, measured budget gates
  judge overlay builds as stock, the layout canary extends PR-2's
  declared-config stand-down (announced, never silent), and tampered/unknown/
  malformed/duplicate declarations refuse loudly with distinct exit codes
  (family 2/3/4/5/6/8). Declaration channel mirrors the caps precedence
  (--overlay > $FM1_OVERLAY > overlay.declare > none) so builders relay
  identity without new plumbing. Default posture byte-identical on all four
  board configs (PRE/POST golden-parity chain, goldens re-matched); anchors
  x1 intact; store.h, stock list, registry, CHANGELOG and the bench
  quarantine untouched.

- Capability Hub PR-2: hardware FFT (JL_FFT) and CRC16 (JL_CRC) wired behind
  FM1_CAP_HWFFT / FM1_CAP_CRC feature flags (declared via --caps, $FM1_CAPS or
  caps.declare; resolved by tools/cap_manifest.py). SDK-transcribed register
  sequences, internal-RAM operand invariant, zero-copy runners, bounded-spin
  hang guards; deterministic cross-validated test vectors (host harness + armed
  device bench leg); cost accounting feeds the build budget gates without
  replacing them. Default no-capability builds stay byte-identical on both
  boards (golden-parity proven). Silicon numerical correctness and cycle
  figures remain bench-pending (ledger §5.5): see tests/caps/BENCH-RESULTS.md.

- Capability Hub PR-1: flag-gated capability registry skeleton (`tools/caps_registry.json`, 34 ledger-seeded entries, REFUTED claims excluded by name) + `tools/cap_manifest.py` resolver (M2 feature-vocab validation, loud refusal exit family, per-capability cost accounting feeding the existing budget gates) + suite. Zero behavior change: golden image byte-identical on all four board configs (parity-proved); no firmware/src, build.py, or store.h changes.

## 0.4 – 2026-12-23

- **Audio guarantee spine:** **Audio guarantee spine (Phase 1 of the audio-guarantee program):** the platform now renders ahead of the DMA through a mirror ring inside `platform.c` — the `app_audio(out, n)` contract is untouched and host renders stay byte-identical — and declares its overload behaviour as policy P1–P4: thin one voice with a ~1.5 ms fade under low health, then silence-while-free with a faded ≥2 ms re-entry, then a musical stop; raw repeat and raw drop of old audio are excluded by construction. Deadline telemetry (`late`, `max_us`, `cpu_q8` + ring/gap/stack fields, Felucca `felucca_dbg` shape) lives in `.noinit` and survives resets for post-mortem; a lab-only span profiler (melodee lineage) sits behind `AG_AUDIO_PROFILE`, off in production. Every erase/save path now waits for a tail-aware ~300 ms true-silence moment (bounded — a stuck engine defers an update, never bricks one), and the master level glides per sample (OberVave 3.7 lineage) with a floor-guarded slew + voice-kill fade utility for apps. New build-time guarantees: a 32 KiB SRAM `.audio_text` carve (owner decision Q1=(a)) holding the engine hot path, enforced from `firmware/audio_residency.list` (16 functions, provisional pending bench data) with loud failures on stale lists, lost marks and XIP calls from resident code; mul64-erratum audit, pool/headroom check and a layout canary (JIANT 0.9.10 lesson) gate every build. Host-proven: 32 new unit checks incl. a 600-visit forced-overrun injection matched against an independently derived ladder model; deterministic double-build; anchors and `store.h` untouched. Device numbers await the EXP-1 bench checklist (Phase 3); none are claimed here.

## 0.3.1 – 2026-12-23

- **UAC ring fix (backport of [zvenson/dinghy#13](https://github.com/zvenson/dinghy/issues/13), tested
  there, unmerged upstream):** the USB-audio ring band was sized for 128-frame renders while the platform
  renders 256 — recordings over USB carried ~1.7 % repeat frames under load (dinghy#13, independently
  reproduced in S1Vave). Ring resized (`UA_N` 512→1024) and re-banded (44.1 kHz 80..128 → 176..228;
  48 kHz 87..139 → 192..248) with a `_Static_assert` coupling the band to `HALF_FRAMES == 256` so any
  future half-size change must re-band deliberately. Cost: +2 KB RAM, ~2 ms more USB latency. Validated:
  host ring harness (`tests/audio_ring_harness.c`: 0 repeats/losses/underruns/overruns with the new
  constants over 30 s at both rates; the old constants reproduce the fault class — 0.84–2.16 % repeats
  across loaded arms, mean 1.44 % against the field's ~1.68 %), static asserts, device tone-bench
  protocol queued for hardware. Credit: dinghy#13 reporter; S1Vave.

## 0.3 – 2026-12-23

- **Standalone identities repointed to the owner-chosen FM-1_07x family (decision 2026-12-23) — the coordinated
  window LANDED.** `BOARD_PREFIX` fm1 value `FM-1_94` → `FM-1_07` and dev `PRODUCT` `FM-1_940` → `FM-1_070` here,
  paired with SubFM-1's builder learning both literal generations (`ANCHOR_GENERATIONS` detection table; SubFM-1
  PR `feat/anchor-generations`). Fail-closed semantics unchanged: a tree fitting no known generation (unknown /
  moved / duplicated / half-repointed literals) still fails every overlay build loudly (exit 3), never silently.
  Apps pinned at `subcore-v0.1`/`v0.2` keep building on the gen-0 literals — values come from each app's own
  `app.json`, so nothing about an existing pin changes; `apps/twoop` stays at `subcore-v0.1`, no rebuild, no
  re-release. SMK-37 prefixes unchanged (`SMK-37 Pro_99x` verified free). Family evidence: `SubFM-1-sys
  tools/make_catalog.py --check-identities`, minors 070–079 all FREE; probe builds proved end-to-end (identity
  `FM-1_070` decoded from package bytes on both the legacy and the repointed tree — see docs/APPS-INTERFACE.md
  proof records). Cut as the `subcore-v0.3` tag.

## 0.2 – 2026-12-23

**The pure base.** Per the approved purification study of 2026-12-23 (option D — refine in place, sync the platform
from [zvenson/dinghy](https://github.com/zvenson/dinghy) v0.6.1, adopt the base conventions): the instrument comes
out, the core stays. SubCore is now ONLY the core firmware driving the M-VAVE FM-1 (and the SMK-37 layer): no synth,
no voice engine, no marketing — a neutral reference sine in the slot you replace, the kit around it, and the
contract documented for builders that lay apps over a pinned base.

- **Engine**: the TWOOP two-operator FM synth is replaced by Dinghy HEAD's neutral reference engine
  (`firmware/src/dinghy.c`, 439 lines: a 4-voice sine + the GLOBAL page), taken verbatim from zvenson/dinghy
  @ 14cda7a except ONE added line (`#define APP_NAME "SUBCORE"`, the base's own display name; the package identity
  stays the placeholder in `tools/build.py`). Upstream copyright travels in the file; the attribution rows are in
  [LICENSING.md](LICENSING.md).
- **Kit adopted** (Dinghy 0.6, from OberVave): `kit_clock.h` (MIDI clock lock — OberVave 3.5.4's PI loop; five
  minutes at odd tempos, no drift: `tests/clock_sync_test.py`), `kit_midi.h` (channel, bend, sustain, CC 7, …),
  `kit_mirror.h` (Patrick F. Kellogg's `screen_mirror`, MIT — its LICENSE travels with it), `kit_backup.h` (SysEx
  backup, OberVave's protocol, asked for by dmochen in zvenson/obervave#15), `kit_link.h` (VIBE LINK), and
  `MIDI_RT_HOOK` in `usb.c` / `midi_uart.c` / `tests/host.c` (clock and transport taken where they arrive).
- **Hardware compat synced** from Dinghy v0.5–v0.6.1: the newer units' flash chip, the UC25HQ80 (0xB36014), accepted
  beside the Puya (0x856014) — before, such units saved to RAM only (v0.5); and M-VAVE's own ST7789V register values
  in M-VAVE's order for the newer FM-1s' screens (v0.6.1), found and measured by **Jake Handy**
  ([jakehandy/h1](https://github.com/jakehandy/h1)) — credited in [docs/NEWER-FM1-SCREEN.md](docs/NEWER-FM1-SCREEN.md),
  taken verbatim. Every FM-1 firmware should carry both; this base now does.
- **Loader's screen**: upstream's neutral variant (name in the firmware's colour, UPDATE MODE / WRITING / FAILED, hub
  address) replaces this tree's ARP-WAV-era picture variant; its test re-enabled in `run_tests.sh`.
- **Identity purified, anchors kept**: the TWOOP mark (`assets/logo.svg`), the ARP WAV emulator pages, the orphaned
  lettering art (`neon_img.h`, no OFL text in tree), stale strays and the nested `firmware/.github/` publisher are
  removed; the workflow `acid.yml` is de-branded. The SEVEN overlay anchor literals (`tools/build.py`: BOARD_PREFIX /
  DATA_FAMILY / SCREEN_NAME / SCREEN_COLOUR / SCREEN_COLOUR2 / PRODUCT; `store.h`: STORE_MAGIC) are KEPT BYTE-IDENTICAL
  as documented placeholders — SubFM-1-sys' `tools/build_app.py` patches exactly those strings
  ([docs/APPS-INTERFACE.md](docs/APPS-INTERFACE.md)); proven end-to-end against the real builder on 2026-12-23.
- **Kept on purpose**: `firmware/src/acid_tables.h` and `tests/host.c`'s host stubs (`fm1_ticks()` etc.) — v0.1-era
  single-file app engines (SubFM-1's `twoop` included) must keep compiling when overlaid on a newer base.
- **Docs reframed**: README rewritten as the base contract ("Build your own on SubCore"); `docs/API.md` retitled
  *SubCore API* and the kit documented (upstream's text); `docs/APPS-INTERFACE.md` added (the overlay contract);
  this changelog adopted (Dinghy convention). `tests/scripts/hello.txt` retargeted at the reference engine;
  `basics.txt` added.
- **Verified** (2026-12-23, host): guarded cross-builds green for the FM-1 and SMK-37 Pro/Elite/MKE; full suite
  green (21 sections — real WAV+PNG renders, clock lock ≤ +0.9 ms drift over 5-minute runs, backup protocol, loader
  screen, flash maps, update path, installer); overlay contract proven via a scratch swap of the real builder
  (all seven anchors patched; package identity decoded from the bytes; never committed in SubFM-1-sys). Not yet
  bench-tested on a real FM-1 in this cycle.
- **Your fork:** take the kit headers you want (they are optional includes after `platform.c`); set your own
  `APP_NAME`, `BACKUP_TAG0/1` (the kit default is Dinghy's `'D''Y'`), logo and identity family (run the catalog
  check first — see above). The slot filenames `dinghy.c` / `dinghy.fwsc` stay put by contract.

## 0.1 – 2026-12-23

**TWOOP, the instrument era (historical).** The first release of this repo: TWOOP, a minimal two-operator FM synth
— eight voices, a modulator sine bending a carrier sine, four knobs, no menus — replacing the ARP WAV demo engine
that arrived with the base snapshot (this tree's fork origin: the wav0902/wav-fm1 → arp-wav zip upload, Dinghy
v0.4-era platform). Tag `subcore-v0.1` (= commit `b55d31c`) is immutable; apps pinned there (SubFM-1-sys' `twoop`)
keep building against it forever. Identity FM-1_94x (dev FM-1_940, releases FM-1_94Y); splash shortened to ~1.5 s;
settings persistence dropped for v0.1. Superseded as the BASE by 0.2's purification — the TWOOP engine itself lives
on in `SubFM-1-sys`'s `apps/twoop` and in this tag.
