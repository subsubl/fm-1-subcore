# firmware/overlays/ — declared overlay profiles (hub PR-3)

One directory per DECLARED overlay profile. An overlay profile tells the
v0.4 audio-guarantee gates which engine slot replacement this build carries,
so the residency contract and (by extension of PR-2's declared-config
precedent) the layout canary judge the DECLARED geometry instead of rejecting
every legitimate delta. Full contract text: `docs/CAPABILITIES.md`
"Overlay declarations"; resolver: `tools/overlay_manifest.py`.

```
firmware/overlays/<name>/
  profile.json     strict schema 1: name (== directory, kebab-case), title,
                   engine_slot (only firmware/src/dinghy.c), status
                   (fixture|candidate|audited), audit_ref + date_audited
                   (attestation -- verification-debt culture), notes?
  residency.list   the overlay's audited SRAM-residency contract; parse rules
                   identical to firmware/audio_residency.list
  [geometry.json]  RESERVED -- deliberately NOT part of schema 1: a per-overlay
                   geometry baseline would be a second source of truth for the
                   same property (drift risk). If a future PR needs recorded
                   overlay geometry, it lands as additive schema work with its
                   own audit story, decided in review -- never smuggled in.
```

Declaration channels (highest first): `--overlay NAME` > `$FM1_OVERLAY` >
`overlay.declare` (gitignored) > nothing (= stock engine posture, the golden
default). The engine slot is singular: one overlay per build.

## Audit procedure (how a production profile is committed)

Production profiles for real SubFM-1 apps land during the COORDINATED RE-PIN
WINDOW (owner word pending; the app re-pin wave follows the base tag). The
procedure, exercised end-to-end by the `slot-fixture` test asset:

1. Build the overlay against THIS base with the profile's engine laid onto the
   `firmware/src/dinghy.c` slot (builder workspace procedure; see
   `tests/caps/overlay_device_proof.py`).
2. Extract the placed set from the linked image: every symbol inside
   `[_at_start, _at_end)` -- that is engine marks UNION the platform-spine
   pair (`ag_shed_take`, `ag_kill_fade_step`) every device build inherits via
   `platform.c -> audio_guarantee.h`.
3. Commit that set verbatim as `residency.list` with the derivation in the
   profile's `audit_ref` (ledger row / backlog card / bench evidence) and the
   `date_audited`. From then on the gate enforces set equality in BOTH
   directions forever: drift in either direction (renamed function, dropped
   mark, stale list) fails the build loudly -- that IS the tamper detection.
4. Re-audit (re-run 1-3) whenever the engine or the platform spine changes;
   a profile whose list no longer matches its build is a STALE attestation and
   must be refreshed or removed -- never silently widened.

## Current contents

- `slot-fixture/` -- TEST FIXTURE (status `fixture`): the smallest faithful
  engine-slot replacement (`tests/caps/overlay_fixture/engine_slot_fixture.c`),
  proving the mechanism end-to-end on real device builds. NOT a shipping
  instrument; never cited as an app attestation.
- `gliser/` -- PRODUCTION CANDIDATE (status `candidate`, audited 2026-12-24):
  the GO-B coupled game-overlay POC engine from the PAIRED SubFM-1 repo
  (`apps/gliser/src/app.c` -- GLISER Sound System, Slovene for speedboat).
  First FM-1 firmware to combine a game overlay WITH the audio-guarantee
  machinery: fixed-ring activity coupling published from the transport ticks,
  consumed with the "far behind: latest only" clamp. Residency contract: 17
  functions (engine marks UNION kit_clock marks UNION spine pair), extracted
  from the real pi32v2 device build by
  `tests/caps/overlay_gliser_proof.py` (L1 placed-set == list exactly). The
  fixture above stays untouched by this wave; promotion `candidate -> audited`
  awaits the owner's coordinated re-pin window. Declaration relay:
  `FM1_OVERLAY=gliser` (builder passthrough; name == SubFM-1 app id exactly).
