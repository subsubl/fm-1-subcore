# Apps Interface — the overlay contract, exactly as `tools/build_app.py` consumes it

SubCore is a **base**: the thing apps are built *on*. This page documents the contract between a SubCore checkout
and hub-style builders that lay a single-file app over it — specifically
[SubFM-1](https://github.com/subsubl/SubFM-1)'s `tools/build_app.py` (`SubFM-1-sys`), read line by line on
2026-12-23 against this tree at branch `chore/purify-v0.2`. Source of truth stays with the builder and
`SubFM-1-sys/spec/SPEC.md` §5.2; this page mirrors them. If the two ever disagree, the builder wins — and the
disagreement is a bug here to fix in a coordinated window, not something to work around silently.

The builder's own constraint, verbatim: **"The builder never touches the submodule in place and never edits the
repo outside build/. It performs no network access."** Everything below happens in a scratch workspace copied from
the pinned SubCore tree.

## The app model

An app is **one C file**, `apps/<id>/src/app.c`, plus `apps/<id>/app.json` (and optionally scripts, logo, README).
The file replaces the reference engine wholesale: the builder overlays it onto the `firmware/src/dinghy.c` slot of
a copy of the SubCore tree, so it takes the reference engine's exact job — it includes `platform.c` itself (like
`firmware/src/dinghy.c` does) and supplies the entry points documented in [API.md](API.md), at minimum
`app_audio()` (adds to the stereo frame buffer, called from the audio ISR domain) and `app_main()` (panel +
screen loop). Anything from `firmware/src/kit_*.h` is available to it the same way the reference engine uses them.

Consequences worth stating plainly:

- The app sees the **whole platform**, not a plugin ABI. That is deliberate: one compilation unit, no link step,
  no ABI to keep stable across releases beyond what this page lists.
- Because the overlay replaces `dinghy.c`, **data headers the app `#include`s must exist in the pinned tree.**
  `firmware/src/acid_tables.h` is kept in SubCore on purpose for this reason: v0.1-era app engines (SubFM-1's
  `twoop` among them) `#include "acid_tables.h"`, and they must keep compiling when their base pointer moves
  forward. New apps should inline their own tables or ship none.
- `tests/host.c`'s host-mode stubs (`fm1_ticks()`, `FM1_ADC_BATT`, `fm1_adc_read()`) are kept for the same reason:
  app engines written against `subcore-v0.1` call `fm1_ticks()` and must render on the host against a newer base.

## Audio-guarantee duties that travel with the engine slot (Phase 1, AUDIO-GUARANTEE-SPEC §1d/§1e)

The platform owes every overlay these guarantees, and the overlay owes the platform two duties in return.
Both are contract text, not advice -- the same standing as the anchor rules above:

- **C4 -- erase waits for STOP while playing** (SLOOP3 3.4.3 doctrine). An engine that erases flash (its own
  storage, a backup page, an update path) routes the erase through the platform's bounded silent-moment gate:
  `BACKUP_ERASE_GATE()` (kit_backup.h binds it; default no-op keeps forks building) or, directly,
  `ag_erase_gate_wait()` -- ~300 ms of confirmed true silence on the SERVED output (tails and releases included;
  declare busy tails with `ag_set_tail_hook()`), bounded by `AG_SAVE_WAIT_MS`. If the bound expires the erase
  PROCEEDS and the event is counted (`ag_dbg.forced`): a stuck engine may defer an update, never brick one.
  Sector-at-a-time erases only. The reference engine's auto-save already routes through both gates.
- **C5 -- parameters visible to the ISR glide or crossfade; no instantaneous swaps.** A knob stepped between
  halves must not step the level: the master stage glides per sample (`master_gain.h`, OberVave 3.7 port),
  voice kills fade over `AG_KILL_FADE_FRAMES` (~1.5 ms, `ag_kill_fade_step()`), algorithm/coefficient changes
  crossfade or ramp (`ag_slew()` is the general floor-guarded step -- integer slews stall in a dead zone
  without it). Downstream marks `TODO(audio-phase-1)` resolve against exactly this API.
- **The shed obligation**: when the ladder raises `shed_req` (P2), take it at the top of your render
  (`ag_shed_take(&ag_ring)`) and fade ONE voice out -- quietest releasing first, else oldest held, protecting
  each part's lowest POLY note and MONO/LEGATO/UNISON leads. While P4 (musical stop) holds, keep taking it so
  your fades COMPLETE. An engine that ignores `shed_req` forfeits P2's protection; the telemetry still counts.

Measurement duty ([RULES.md](RULES.md)'s audio-interrupt section): `fm1_ticks()` self-measurement is a gate,
not advice -- under half the crystal-derived half budget (2.9 ms of 5.803 ms) leaves room, because with UAC on
TIMER5 nests `uac_service()` inside your window and you cannot see that from outside. The platform counts the
same figures for you (`ag_dbg`: `max_us`, `late`, `cpu_q8`, ... -- [API.md](API.md#telemetry)); read them after
any stress run before claiming headroom.

## Filenames are contract

| What | Name | Who decides |
| --- | --- | --- |
| App source slot in the SubCore tree | `firmware/src/dinghy.c` | the builder overlays `src/app.c` onto it |
| Dev package | `build/dinghy.fwsc` | SubCore's `tools/build.py` |
| Release package | `build/dinghy-X.Y[.Z][-suffix].fwsc` | same |
| App binary inside the package flow | `build/dinghy.bin` | same |
| Builder output | `build/<package_stem>[-<version>].fwsc` (+ `.bin`, `.sha256` sidecar, `firmware.json` unless `--no-firmware-json`) | the builder renames/copies |

Renaming the slot (`dinghy.c` → something SubCore-branded) would break every pinned app build and is explicitly a
**coordinated conversation**, not a refactor: the slot names above are part of the interface. (They are Dinghy's
names; this base keeps them by contract.)

## The seven patched literals (anchors)

The builder rewrites identity constants **in the workspace copy only**, via a generation-aware patcher that aborts
loudly (exit 3) unless the checked-out tree fits **exactly one** known literal generation and each of that
generation's literals occurs **exactly once** in the copied file (SubFM-1 `tools/build_app.py`,
`ANCHOR_GENERATIONS`; contract spelled out in SubFM-1 `docs/BUILDING.md`, "Anchor generations"). These exact
strings, in these exact files, are the interface — per generation:

| # | Literal (byte-exact) | File | Becomes (app.json field) |
| --- | --- | --- | --- |
| 1 | `"fm1": "FM-1_94"` (v0.1/v0.2 trees) · `"fm1": "FM-1_07"` (this tree, v0.3+) | `tools/build.py` (`BOARD_PREFIX`) | `board_prefix` |
| 2 | `DATA_FAMILY = "TWOOP"` | `tools/build.py` | `data_family` |
| 3 | `SCREEN_NAME = "TWO OP"` | `tools/build.py` | `screen_name` |
| 4 | `SCREEN_COLOUR = 0x471A` | `tools/build.py` | `screen_colour` (reformatted `0x%04X`) |
| 5 | `SCREEN_COLOUR2 = 0x755F` | `tools/build.py` | `screen_colour2` |
| 6 | `PRODUCT = "FM-1_940"` (v0.1/v0.2 trees) · `PRODUCT = "FM-1_070"` (this tree, v0.3+) | `tools/build.py` | `product` |
| 7 | `#define STORE_MAGIC 0x54574F50u` | `firmware/src/store.h` | `store_magic` (reformatted `0x%08Xu`) |

Anchors 2–5 and 7 carry the same literal in every known generation (they are owner-tag / screen placeholders,
not identity family); anchors 1 and 6 moved with the 2026-12-23 repoint (decision log below). Apps pinned at
`subcore-v0.1`/`v0.2` keep the older pair and keep building — the builder detects the generation per tree.

Rules for anyone touching those files in SubCore:

1. **Never move, duplicate, reformat or re-quote these literals** without a matching change in the builder, landed
   in the same coordination window. The values are overlay data too: repointing a default is ONE coordinated
   two-repo edit — the new value here AND the new literal appended to the builder's `ANCHOR_GENERATIONS` table —
   in the same window. Doing one side alone drops the match count to zero and fails every app build loudly,
   which is the intended behaviour ("fails loud, never silent"); see SubFM-1 `docs/BUILDING.md`, "Anchor
   generations".
2. Comments *around* them are free game (v0.2 reworded them; the literals did not move). `store.h`'s anchor line
   itself was not touched at all in v0.2.
3. Adding a *second* occurrence anywhere in the same file breaks the count — including in comments.
4. The reformats (#4/#5/#7) mean the builder normalises colour/magic formatting; keep the hex digits valid so the
   substitution round-trips.

Verified on 2026-12-23 (v0.2 tree): each literal occurs exactly once; `grep -Fc` counts all `1`; full builder run
against the tree passes (proof record at the bottom).

## The identity line and the byte-decode check

`tools/build.py` prints, among other lines:

```
package  <path>/build/dinghy.fwsc  <size> B, identity FM-1_070
```

The builder scrapes `r"identity (\S+)"` from the build log, then **independently decodes the identity back out of
the package bytes** using SubCore's marker scheme (`tools/fm1pkg_make.py`: identity blocks of `0x30` bytes with a
marker byte; a character is present where the marker differs from `0x7D`, decoded as `(marker - index - 1) & 0xFF`),
requires the loader mark `FELUCCA-LOADER-1` in the raw image, and demands agreement three ways: log claim == bytes ==
what `app.json` said to expect (`product` for dev; `board_prefix` + minor digit for releases). Any mismatch fails
the build. So: the print format `identity <ID>` and the marker scheme are both interface — changing either breaks
every hub build.

Release identity rule (builder-side, mirrors `build.py`): dev builds report `<board_prefix>0`; `--release X.Y[.Z][-suf]`
reports `<board_prefix><minor-digit>` (one digit of room per minor). This tree's prefixes make dev `FM-1_070` /
`SMK-37 Pro_990` (v0.1/v0.2 pins keep `FM-1_940` / `SMK-37 Pro_990`); an app pins its own family there
(SubFM-1's `twoop` already declares `FM-1_65x`, so the base's defaults do not affect it — they matter for
standalone SubCore builds). The owner chose `FM-1_07x` on 2026-12-23; see the decision log below.

## SDK pins (parseable, verified, never fetched)

`tools/build.py` carries:

```python
SDK_SHA256 = {
    "uboot.boot":          "<64 hex>",
    "cfg_tool.bin":        "<64 hex>",
    "cfg/eq_cfg_hw.bin":   "<64 hex>",
}
```

The builder parses that dict with `re.search(r"SDK_SHA256\s*=\s*\{(.*?)\}", text, re.S)` then
`re.findall(r'"([^"]+)"\s*:\s*"([0-9a-f]{64})"', ...)` and checks each file against the developer's local AC79 SDK
checkout (`AC79NN_SDK_V1.2.1_2023-12-13`, default `~/fw-AC79_AIoT_SDK`). A mismatch or unparseable block fails
`--check` rather than rebuilding anything. Keep the dict literal-parseable (plain string→64-hex pairs, no computed
values, no trailing-comment tricks inside the braces). The toolchain tarball pin
(`TOOLCHAIN_SHA256`, `jieli-linux-toolchains-20260730.1`) is checked only when `JIELI_TC_TARBALL` is set.

The JieLi SDK itself is **external Apache-2.0 material, never vendored** into this tree — see [LICENSING.md](../LICENSING.md).

## Environment and invocation (builder side, for reference)

- `JIELI_TOOLCHAIN` (default `~/.jieli/toolchain`), `AC79_SDK` (default `~/fw-AC79_AIoT_SDK`); passed through to
  `sh build.sh`. Native Linux x86-64 builds directly; otherwise Docker (`linux/amd64`).
- `build_app.py <id> [--release X.Y[.Z][-suf]] [--host-tests] [--keep-ws] [--no-firmware-json]`, and
  `build_app.py <id> --check` (prerequisites only: Pillow, toolchain, SDK pins, submodule initialized,
  `app.json` complete + identities consistent).
- `--host-tests` runs SubCore's `tests/run_host.sh` on the **overlaid** engine (first script under
  `apps/<id>/scripts/`, else the default) and requires at least one WAV and one screen PNG under `build/host/` —
  real renders, no fabrication. Outputs land at `build/host/<id>/<stem>.wav` + `<stem>-screen-<ms>.png`.
- Workspace materialisation copies the SubCore tree ignoring `.git`, `build/`, `__pycache__/`, `*.pyc`, `.venv/`,
  `node_modules/` — so committed-tree hygiene is the builder's input hygiene.

## Versioning: apps pin tags, never branches

`app.json` carries `min_subcore` (a SubCore **tag**). The submodule pointer is immutable history: an app pinned at
`subcore-v0.1` keeps building against exactly that tree forever, regardless of what v0.2 does. Moving an app to a
newer base is a deliberate, coordinated act:

1. bump the `firmware/subcore` submodule pointer to the new tag in the app repo,
2. raise `min_subcore` to match,
3. re-run `SubFM-1-sys`'s catalog identity check (`tools/make_catalog.py --check-identities`) if identities moved,
4. rebuild + re-run `--host-tests`, and only then publish.

Tags are never force-moved; `subcore-v0.1` (= commit `b55d31c`) and `subcore-v0.2` are both permanent anchors.

## Decision log — standalone identity family (§decision-log)

**Owner decision 2026-12-23: the base's standalone USB identity family is `FM-1_07x`** —
dev `FM-1_070`, releases `FM-1_07Y`. All ten minors 070–079 were verified FREE on the
live Firmware Hub catalog (SubFM-1-sys `tools/make_catalog.py --check-identities`; sweep
and confirm runs of 2026-12-23, evidence in the SubFM-1 ledger `docs/IDENTITIES.md`),
where the old v0.1-era placeholder block `FM-1_94x` is partly taken (940/941/943 claimed
by sloopDX/Bytemania). The SMK-37 prefixes stay: `SMK-37 Pro_99x` verified free as well.

**The repoint LANDED in the coordinated window this branch opens.** Per rule 1 above it
is ONE two-repo edit, and both halves are prepared as linked draft PRs:

- **fm-1-subcore (this side):** `BOARD_PREFIX` fm1 value `FM-1_94` → `FM-1_07` and dev
  `PRODUCT` `FM-1_940` → `FM-1_070` in `tools/build.py`; comment language updated from
  PLACEHOLDER-dead-94x to owner-chosen family. Prepared as the `subcore-v0.3` candidate
  tag (local, unpushed until review).
- **SubFM-1 (builder side):** `tools/build_app.py` gains `ANCHOR_GENERATIONS` — every
  known generation of the seven literals, oldest first — plus `detect_anchor_generation()`
  / `patch_identities()`: the builder detects which generation the checked-out tree
  carries and patches accordingly. A tree fitting NO generation (unknown / moved /
  duplicated / half-repointed literals) still fails EVERY overlay build loudly (exit 3):
  fail-closed semantics unchanged, nothing silent, nothing guessed. Contract documented
  in SubFM-1 `docs/BUILDING.md`, "Anchor generations"; unit-proven by
  `tests/test_build_app_anchors.py` (legacy fixture passes, modern fixture passes,
  garbage fixtures fail closed).

Backward compatibility is structural, not hopeful: apps pin SubCore by TAG, and the
substituted VALUES always come from the app's own `app.json` — the generation only
decides which literals the builder finds. `apps/twoop` stays pinned at `subcore-v0.1`
(gen-0 literals) and builds exactly as before; no pin bump, no rebuild, no re-release
in this window. Two standing facts:

- The installer's resume path is unaffected by the family: `fm1_install.py`'s
  `OWN_LOADER_RE` matches update-loader NAMES (`ota-FM-1_9NN`), and the loader's
  self-name is fixed at `ota-FM-1_900` in `firmware/loader/loader.c` independently of
  `PRODUCT`. Choosing `FM-1_07x` does not strand cut-off installs.
- Any FUTURE repoint repeats the pattern: new default here + new generation appended to
  the builder's table, same window; older generations are never removed while any
  published app pin can still resolve to them.

Before any first standalone RELEASE under the new name: re-run the catalog check (the hub
moves) and only then publish.

## Compatibility proof record (2026-12-23, v0.2 tree)

- All seven literals: `grep -Fc` == 1 each in the purified tree (`tools/build.py` ×6, `firmware/src/store.h` ×1);
  `store.h` has no diff against `subcore-v0.1` at all.
- Baseline (untouched, pinned v0.1): `SubFM-1-sys` `python3 tools/build_app.py twoop --check` → all prerequisites
  PASS, exit 0, submodule still `b55d31c` / `subcore-v0.1`.
- Purified tree (scratch swap, never committed in `SubFM-1-sys`): the builder's real code ran end-to-end —
  `--check` PASS (SDK pins parsed from the purified `build.py`, 3 files), full build DONE: all seven anchors
  patched, cross-build guards green, package identity **FM-1_650** decoded independently from the package bytes,
  loader mark present, host render green (1 WAV, 3 screen PNGs), `firmware.json` emitted. Exit 0.

### Identity-family decision proof (2026-12-23, branch `chore/identity-07x`)

Owner picked `FM-1_07x` (above); the anchor literals were NOT touched. Proofs, all real runs:

- Anchor counts identical before/after: all seven literals `grep -Fc` == 1 AND `patch_once`-equivalent
  whole-file substring count == 1 (`tools/build.py` ×6; `firmware/src/store.h` ×1, file untouched — absent
  from the diff). Only comments around them moved. `python3 -m py_compile tools/build.py` OK.
- Baseline untouched: SubFM-1-sys `python3 tools/build_app.py twoop --check` against pinned
  `subcore-v0.1` → all prerequisites PASS, exit 0; submodule still `b55d31c`; repo `git status` clean
  before and after every step.
- Scratch swap of this branch (`git archive` export of committed files only; never committed anywhere):
  probe app declaring `board_prefix FM-1_07` / `product FM-1_070` over the reference engine —
  `--check` PASS (SDK pins parsed from the swapped `build.py`, 3 files), full build DONE exit 0:
  all seven anchors patched, cross-build guards green, log claim == bytes == expected, package
  identity **FM-1_070** decoded independently from the bytes with an outside decoder,
  `FELUCCA-LOADER-1` mark present, 612276 B, sha256
  `787afe32867eadeca9e7ff9b668a140fbb9549974a9e60bcb34b8b171986bbf2`, host render green
  (1 WAV, 4 screen PNGs); a second full rebuild reproduced the same sha256 (deterministic).
### Lockstep repoint proof record (2026-12-23, branch `chore/identity-live-07x` × SubFM-1 `feat/anchor-generations`)

The coordinated edit, proven with real builds in fresh scratch roots (cores materialised by
`git archive`; source working copies never touched — SubFM-1's `firmware/subcore` gitlink stayed
`b55d31c`, `git status` clean before and after). Builder = SubFM-1 branch `feat/anchor-generations`
(`ANCHOR_GENERATIONS` detection table); decoder = a standalone implementation of the marker scheme,
cross-checked against the builder's own `decode_identity()`.

- **Anchor census (pre-build):** `subcore-v0.1`/`v0.2` trees carry the gen-0 literals ×1 each and
  gen-1 ×0; this branch carries gen-1 ×1 each and gen-0 ×0; `store.h`'s `STORE_MAGIC` ×1 in all
  three (file untouched by the repoint).
- **LEGACY path (backward compatibility):** `subcore-v0.1` + `apps/twoop` (declares `FM-1_65x`)
  through the new builder — detected generation `subcore-v0.1..v0.2 placeholder family FM-1_94x`;
  build DONE exit 0; identity **FM-1_650** decoded from the package bytes; 611892 B; sha256
  `a4ac7a71ec0c169ee40249325b2a9a5efcb3e7153ff75ba3728e313d95136eeb` — **byte-identical to the
  historical `twoop.fwsc` attestation recorded in SubFM-1 `docs/BUILDING.md`**; an immediate
  rebuild reproduced the same sha256 (deterministic). Same run against `subcore-v0.2`: DONE,
  identity FM-1_650, 612276 B, sha256 `bb4cf37208e3b86e746d81927859b1c5417e3cea74bb39d32b2e67c43486db09`.
- **MODERN path (the repoint itself):** this branch + probe app `id07x` (declares board_prefix
  `FM-1_07` / product `FM-1_070`) — detected generation `subcore-v0.3+ owner-chosen family
  FM-1_07x`; build DONE exit 0; identity **FM-1_070** decoded from the package bytes with the
  standalone decoder; `FELUCCA-LOADER-1` mark present; 612276 B; sha256
  `787afe32867eadeca9e7ff9b668a140fbb9549974a9e60bcb34b8b171986bbf2` — **byte-identical to the
  pre-repoint probe artifact recorded above** (the repoint changed no build input the probe
  overrode); rebuild reproduced the same sha256 (deterministic).
- **Generation-independence cross-check:** this branch + `apps/twoop` — gen-1 literals detected,
  substituted with the app's OWN `app.json` values, identity **FM-1_650**, sha256 `bb4cf372…` ==
  the `subcore-v0.2`-tree result: app-built packages do not depend on which generation the tree
  carries, exactly as contracted.
- **Fail-closed negatives (real builder runs, exit 3 each):** a garbage literal
  (`PRODUCT = "FM-1_ZZZ"`) and a half-repointed tree (gen-0 prefix + gen-1 product) both failed
  with per-generation mismatch reports naming the offending anchors — unknown/mixed literals are
  never silently accepted. Unit suite (SubFM-1 `tests/`, 35 tests incl. 15 new anchor-generation
  cases on hand-made fixtures under `tests/fixtures/anchor_generations/`): all green.
