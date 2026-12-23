#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# SubCore in the browser (pilot): firmware/src/dinghy.c + everything below it, UNCHANGED, plus the tests/sim
# shim -> WebAssembly.   sh tests/sim/build.sh   ->  build/sim/{raw.wasm, subcore.wasm, build-info.json}
#
# Tools (pinned in tools/wasm-pin.{md,json}; installed per tools/wasm-pin.md):
#   zig cc  (wasm32-freestanding)          — ZIG=... overrides; else `zig` on PATH
#   wasm-opt (Binaryen, --asyncify)        — WASM_OPT=... overrides; else `wasm-opt` on PATH
# The compile line mirrors tests/run_host.sh's (same -D/-I flags, same APP_VER default) so the native rig and
# the sim see the same program; the payload budget (<= 600 KB, study §5 T1) is enforced here: over budget = fail.
set -e
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
mkdir -p build/sim

if [ -z "$ZIG" ]; then
    if command -v zig >/dev/null 2>&1; then ZIG=zig
    elif [ -x "$HOME/.local/share/wasm-sim/zig/bin/zig" ]; then ZIG="$HOME/.local/share/wasm-sim/zig/bin/zig"
    else echo "sim: no zig — see tools/wasm-pin.md (install) or point ZIG= at a zig 0.13.0 binary"; exit 1; fi
fi
if [ -z "$WASM_OPT" ]; then
    WASM_OPT=$(command -v wasm-opt 2>/dev/null || true)
    [ -n "$WASM_OPT" ] || [ -x "$HOME/.local/share/wasm-sim/binaryen/bin/wasm-opt" ] || { echo "sim: no wasm-opt — see tools/wasm-pin.md"; exit 1; }
    [ -n "$WASM_OPT" ] || WASM_OPT="$HOME/.local/share/wasm-sim/binaryen/bin/wasm-opt"
fi

ZV=$("$ZIG" version 2>&1) || { echo "sim: $ZIG does not run ($ZV)"; exit 1; }
OV=$("$WASM_OPT" --version 2>&1) || { echo "sim: $WASM_OPT does not run ($OV)"; exit 1; }
case "$ZV" in 0.13.0) ;; *) echo "WARNING: zig is $ZV, the pin (tools/wasm-pin.json) says 0.13.0 — building anyway, but the pin is an OBSERVATION: re-validate before trusting parity numbers from a drifted toolchain" >&2 ;; esac
case "$OV" in *"version 120"*) ;; *) echo "WARNING: wasm-opt is '$OV', the pin says 120 — building anyway (see tools/wasm-pin.md, upgrade policy)" >&2 ;; esac

APP_VER="${APP_VER:-dev}"     # same default as tests/run_host.sh, so screens (and their hashes) line up
echo "sim: zig=$ZV  wasm-opt='$OV'  APP_VER=\"$APP_VER\""

"$ZIG" cc --target=wasm32-freestanding -mcpu=generic+bulk_memory -O2 -fno-builtin -ffreestanding -nostdlib \
    -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable \
    -DDINGHY_HOST -DAPP_VER="\"$APP_VER\"" \
    -Itests/sim/shim -Ifirmware/hal -Ifirmware/src -Ifirmware/gen \
    -Wl,--no-entry -Wl,--export-memory -Wl,--export-dynamic -Wl,-z,stack-size=262144 \
    -o build/sim/raw.wasm tests/sim/sim.c

"$WASM_OPT" build/sim/raw.wasm --enable-bulk-memory --asyncify -O2 --strip-debug --strip-producers \
    -o build/sim/subcore.wasm

SZ=$(wc -c < build/sim/subcore.wasm | tr -d ' ')
SHA=$(sha256sum build/sim/subcore.wasm | cut -d' ' -f1)
COMMIT=$(git rev-parse HEAD 2>/dev/null || echo unknown)
DIRTY=$(git status --porcelain 2>/dev/null | wc -l | tr -d ' ')
echo "sim: build/sim/subcore.wasm  $SZ bytes  sha256 $SHA"
if [ "$SZ" -gt 614400 ]; then
    echo "sim: FAIL — $SZ bytes is over the 600 KB payload budget (study §5 T1 / §3 R3); fails loud, never silent" >&2
    exit 1
fi
cat > build/sim/build-info.json <<INFO
{
  "built": "$(date -u +%Y-%m-%dT%H:%M:%SZ)",
  "commit": "$COMMIT",
  "dirty_files_at_build": $DIRTY,
  "zig": "$ZV",
  "wasm_opt": "$OV",
  "app_ver": "$APP_VER",
  "wasm_bytes": $SZ,
  "wasm_sha256": "$SHA",
  "budget_bytes": 614400,
  "source": "tests/sim/sim.c + unchanged firmware/src/dinghy.c (DINGHY_HOST)"
}
INFO
echo "sim: ok ($SZ <= 614400 budget)"
