#!/bin/sh
# Post-change golden-image parity capture for hub-pr2 (PR-2 branch caps/hub-pr2).
# Same shape as the pre-change capture (fm1-caps2-baseline-pre/capture.sh):
# house order SMK-37 pro/elite/mke first, FM-1 LAST. Artifacts OUTSIDE the repo.
# DEFAULT posture only: NO capabilities declared (--caps absent, $FM1_CAPS unset,
# no caps.declare) -- the parity contract covers the default path.
set -e
REPO="${REPO:-$(cd "$(dirname "$0")/../.." && pwd)}"
BASE="$HOME/workspace/fm1-caps3-baseline-post"
cd "$REPO"
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}"
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
unset FM1_CAPS || true
rm -f caps.declare 2>/dev/null || true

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
    echo "== captured $tag"
}

capture smk37-pro     env BOARD=smk37
capture smk37-elite   env BOARD=smk37 MODEL=elite
capture smk37-mke     env BOARD=smk37 MODEL=mke
capture fm1           env
echo "== post-change capture complete"
