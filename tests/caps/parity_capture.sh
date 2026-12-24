#!/bin/sh
# Parity capture for hub-pr3 (overlay-aware residency gates): DEFAULT-posture
# golden-image capture, one phase per invocation.
#
#   PHASE=pre|post BASE=<dir> sh tests/caps/parity_capture.sh
#
# Discipline copied from capture_post.sh / capture_final.sh (PR-2):
#   * house order: SMK-37 pro -> elite -> mke, FM-1 LAST (shared build/
#     intermediates; per-config artifacts copied+hashed IMMEDIATELY, before
#     the next config overwrites them);
#   * DEFAULT posture only: nothing declared (--caps absent, $FM1_CAPS unset,
#     no caps.declare, no overlay declaration) -- the parity contract covers
#     the default path;
#   * env-clean shells: env -u PYTHONPATH -u VIRTUAL_ENV, PYTHON=/usr/bin/python3;
#   * artifacts OUTSIDE the repo (BASE), per-config subdir, SHA256SUMS written
#     in the same breath as the copy.
set -e
REPO="${REPO:-$(cd "$(dirname "$0")/../.." && pwd)}"
PHASE="${PHASE:?PHASE=pre|post required}"
BASE="${BASE:?BASE=<capture dir> required}"
cd "$REPO"
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}"
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
unset FM1_CAPS FM1_OVERLAY || true
rm -f caps.declare overlay.declare 2>/dev/null || true
mkdir -p "$BASE"

capture() {
    tag="$1"; shift
    d="$BASE/$tag"
    mkdir -p "$d"
    rm -rf build
    env -u PYTHONPATH -u VIRTUAL_ENV PYTHON=/usr/bin/python3 "$@" sh build.sh > "$d/build.log" 2>&1
    cp build/text.bin "$d/text.bin"
    cp build/data.bin "$d/data.bin" 2>/dev/null || true
    cp build/dinghy.bin "$d/dinghy.bin"
    cp build/loader/ota.bin "$d/ota.bin"
    for f in build/*.fwsc; do [ -f "$f" ] && cp "$f" "$d/$(basename "$f")"; done
    cp build/layout.json "$d/layout.json" 2>/dev/null || true
    ( cd "$d" && sha256sum text.bin data.bin dinghy.bin ota.bin *.fwsc > SHA256SUMS )
    echo "== [$PHASE] captured $tag"
}

capture smk37-pro     env BOARD=smk37
capture smk37-elite   env BOARD=smk37 MODEL=elite
capture smk37-mke     env BOARD=smk37 MODEL=mke
capture fm1           env
echo "== $PHASE-phase parity capture complete -> $BASE"
