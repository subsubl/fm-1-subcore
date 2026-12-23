# WASM toolchain pin — zig 0.13.0 + Binaryen 120

SPDX-License-Identifier: GPL-3.0-only

The Tier-1 wasm sim pilot (`tests/sim/`, branch `feat/wasm-sim-pilot`) compiles
`firmware/src/dinghy.c` unchanged to WebAssembly with **zig cc** and optimises the
result with **wasm-opt --asyncify** (Binaryen). This file pins the exact toolchain,
the way `docs/BUILDING.md` in the SubFM-1 monorepo pins the JieLi toolchain and
`tools/get_toolchain.sh` pins the SDK: *exact version, download URL, observed
SHA-256, observed size, observation date*. Machine-readable twin: `tools/wasm-pin.json`.

Research basis: `SubFM-1-wasm-study/WASM-STRATEGY.md` §2.4 (the bit-exact
native-vs-wasm micro-proof ran on exactly this pair) and §3 R4 (the toolchain
maintenance risk this pin exists to manage).

## The pins (observed 2026-12-23 on this host)

### zig 0.13.0

| | |
|---|---|
| Tarball | https://ziglang.org/download/0.13.0/zig-linux-x86_64-0.13.0.tar.xz |
| SHA-256 | `d45312e61ebcc48032b77bc4cf7fd6915c11fa16e4aad116b66c9468211230ea` |
| Size | 47,082,308 bytes |
| Version check | `zig version` → `0.13.0` |

Dual-source corroboration, same move as the JieLi toolchain's second pin
(`zvenson/fm1-build@v1`): the SHA-256 and size were **computed locally** from the
downloaded tarball *and* matched against the `shasum`/`size` fields of
`https://ziglang.org/download/index.json` fetched the same day. (The download
page itself 403'd to curl; the index.json endpoint is the publisher's own
metadata and is the citable source.)

### Binaryen (wasm-opt) 120

Two interchangeable sources, both reporting `wasm-opt version 120 (version_120)`:

1. **Debian package `binaryen 120-4`** (what ran on this host):
   `/usr/bin/wasm-opt`, sha256
   `649cdf42d5fc1452e509ebaf02a325918a80751fde25dd82b5d030871c2e`.
2. **Upstream release tarball** (for hosts without the package):
   https://github.com/WebAssembly/binaryen/releases/download/version_120/binaryen-version_120-x86_64-linux.tar.gz
   — sha256 `ddb097af51d1bdb17300d986b0de7d97422f1933dedb4c9eda3510e0bf4076cc`,
   95,700,742 bytes (computed locally from the actual download, 2026-12-23).

Note: OberVave's reference build uses Binaryen 133. The study's micro-proof
demonstrated that the Asyncify coroutine path behaves identically on 120 (this
pin) and would on 133 — so 120 is pinned here as an *observation of what was
validated*, not as a claimed compatibility ceiling in either direction.

### node (harness runtime, not part of the build)

`node v22.24.0` (`/usr/bin/node`). The smoke/parity harness needs only
`WebAssembly.instantiate`; with `wasm-opt --asyncify` the asyncify imports become
module-owned exports, so instantiation needs an empty import object (verified on
this host — see `docs/WASM-SIM-PILOT.md`).

## Install (fresh host)

```sh
# zig — unpack anywhere, put on PATH or point tests/sim/build.sh at it with ZIG=
curl -LLO https://ziglang.org/download/0.13.0/zig-linux-x86_64-0.13.0.tar.xz
sha256sum zig-linux-x86_64-0.13.0.tar.xz   # must equal the pin above — fail loud otherwise
tar xf zig-linux-x86_64-0.13.0.tar.xz      # -> zig-linux-x86_64-0.13.0/zig

# binaryen — either the Debian package …
sudo apt install binaryen                  # 120-4 on bookworm
# … or the upstream tarball:
curl -LLO https://github.com/WebAssembly/binaryen/releases/download/version_120/binaryen-version_120-x86_64-linux.tar.gz
tar xzf binaryen-version_120-x86_64-linux.tar.gz   # -> binaryen/bin/wasm-opt
```

`tests/sim/build.sh` finds the tools in this order: `$ZIG` / `$WASM_OPT` env
overrides → `PATH` → `~/.local/share/wasm-sim/` (the conventional install dir
named here). It prints the versions it found and **refuses to build if a tool is
missing**; version drift against this pin produces a loud warning, never a
silent pass (house culture: fails loud, never silent).

## Upgrade policy (mirrors the JieLi-pin discipline)

1. **A pin is an observation.** It records what was downloaded, hashed and
   validated on a date. It is not a compatibility claim and not a licence grant.
   (The JieLi tarball has the same status here: preserved original, rights
   reserved by its owner — the same stance applies to any upstream archive that
   ever disappears.)
2. **Bumping a version is a deliberate, verified act**, in one commit: re-download
   → recompute sha256/size → update `wasm-pin.json` + this file → re-run
   `tests/sim/build.sh`, `tests/sim/smoke.mjs` and `tools/check_wasm_parity.py`
   green → record the new observed numbers. The micro-proof (§2.4) plus the
   120↔133 tolerance note mean a Binaryen bump is expected to be low-drama; a
   zig bump is *not* assumed safe (it changes the code generator the bit-exact
   parity rests on) and must re-pass the parity gate before landing.
3. **Fail loud on mismatch.** If a recorded sha256 does not match what a builder
   downloads, the build stops. Silent substitution of a different tarball is the
   failure mode this pin exists to prevent (SPEC §7.3 R1 class).
4. **If an upstream URL dies:** vendor the tarball as a release asset with the
   observed hash and a "preserved original" note — the exact move made for the
   JieLi toolchain — rather than following a redirect to whatever appears.
5. **Watch job candidate** (study §4(d)): weekly GitHub-API/ziglang checks for
   renames/archival/new releases of the pinned upstreams, alerting on 404. Not
   wired by this pilot; listed as a future step alongside T2.3/E2.
