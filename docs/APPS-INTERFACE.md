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

The builder rewrites identity constants **in the workspace copy only**, via a `patch_once` helper that aborts
loudly (exit 3) unless each literal occurs **exactly once** in the copied file. These exact strings, in these
exact files, are the interface:

| # | Literal (byte-exact) | File | Becomes (app.json field) |
| --- | --- | --- | --- |
| 1 | `"fm1": "FM-1_94"` | `tools/build.py` (`BOARD_PREFIX`) | `board_prefix` |
| 2 | `DATA_FAMILY = "TWOOP"` | `tools/build.py` | `data_family` |
| 3 | `SCREEN_NAME = "TWO OP"` | `tools/build.py` | `screen_name` |
| 4 | `SCREEN_COLOUR = 0x471A` | `tools/build.py` | `screen_colour` (reformatted `0x%04X`) |
| 5 | `SCREEN_COLOUR2 = 0x755F` | `tools/build.py` | `screen_colour2` |
| 6 | `PRODUCT = "FM-1_940"` | `tools/build.py` | `product` |
| 7 | `#define STORE_MAGIC 0x54574F50u` | `firmware/src/store.h` | `store_magic` (reformatted `0x%08Xu`) |

Rules for anyone touching those files in SubCore:

1. **Never move, duplicate, reformat or re-quote these literals** without a matching change in the builder, landed
   in the same coordination window. The values themselves are PLACEHOLDERS (see below) — but a placeholder is still
   an anchor: moving it fails every app build loudly, which is the intended behaviour ("fails loud, never silent").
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
package  <path>/build/dinghy.fwsc  612276 B, identity FM-1_940
```

The builder scrapes `r"identity (\S+)"` from the build log, then **independently decodes the identity back out of
the package bytes** using SubCore's marker scheme (`tools/fm1pkg_make.py`: identity blocks of `0x30` bytes with a
marker byte; a character is present where the marker differs from `0x7D`, decoded as `(marker - index - 1) & 0xFF`),
requires the loader mark `FELUCCA-LOADER-1` in the raw image, and demands agreement three ways: log claim == bytes ==
what `app.json` said to expect (`product` for dev; `board_prefix` + minor digit for releases). Any mismatch fails
the build. So: the print format `identity <ID>` and the marker scheme are both interface — changing either breaks
every hub build.

Release identity rule (builder-side, mirrors `build.py`): dev builds report `<board_prefix>0`; `--release X.Y[.Z][-suf]`
reports `<board_prefix><minor-digit>` (one digit of room per minor). The base's placeholder prefixes make dev
`FM-1_940` / `SMK-37 Pro_990`; an app pins its own family there (SubFM-1's `twoop` already declares `FM-1_65x`
sys-side, so the base's placeholders do not affect it — they matter for standalone SubCore builds and for apps that
inherit them until the owner picks the base's own family).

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

## Placeholder identity — the owner's open item

The seven anchor values above are **placeholders inherited from the v0.1 instrument era** (`FM-1_94x` family,
owner tag `TWOOP`, screen name `"TWO OP"`, store magic `"TWOP"`). They are kept byte-identical because the builder
patches exactly those strings. The base's own standalone family/name is deliberately NOT chosen yet: before any
publish under a name, the owner must run `SubFM-1-sys`'s `tools/make_catalog.py --check-identities <candidate>` —
note `FM-1_940/941/943` are claimed on the live Firmware Hub catalog. When a family is chosen, the change lands as
ONE coordinated edit: the six `tools/build.py` literals + `store.h`'s `STORE_MAGIC` line here, and the builder's
anchor table there, in the same window. Until then, treat every identity string as frozen interface.

## Compatibility proof record (2026-12-23, v0.2 tree)

- All seven literals: `grep -Fc` == 1 each in the purified tree (`tools/build.py` ×6, `firmware/src/store.h` ×1);
  `store.h` has no diff against `subcore-v0.1` at all.
- Baseline (untouched, pinned v0.1): `SubFM-1-sys` `python3 tools/build_app.py twoop --check` → all prerequisites
  PASS, exit 0, submodule still `b55d31c` / `subcore-v0.1`.
- Purified tree (scratch swap, never committed in `SubFM-1-sys`): the builder's real code ran end-to-end —
  `--check` PASS (SDK pins parsed from the purified `build.py`, 3 files), full build DONE: all seven anchors
  patched, cross-build guards green, package identity **FM-1_650** decoded independently from the package bytes,
  loader mark present, host render green (1 WAV, 3 screen PNGs), `firmware.json` emitted. Exit 0.