#!/bin/sh
# Final-tree DEFAULT-posture parity capture (hub-pr2): nothing declared.
# House order: SMK-37 pro -> elite -> mke, FM-1 LAST. NO cleaning between
# configs, so the SMK fwsc artifacts accumulate in build/ for run_tests.sh;
# per-config artifacts are copied+hashed IMMEDIATELY (before the next config
# overwrites the shared intermediates). Only the model-named fwsc is copied
# per config (no stale-sibling leakage).
set -e
REPO="${REPO:-$(cd "$(dirname "$0")/../.." && pwd)}"
BASE="$HOME/workspace/fm1-caps3-baseline-final"
cd "$REPO"
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}"
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
unset FM1_CAPS || true
rm -f caps.declare 2>/dev/null || true
rm -rf build
mkdir -p build

snap() {  # snap <tag> <fwsc-name>
    tag="$1"; fw="$2"
    d="$BASE/$tag"
    mkdir -p "$d"
    cp build/text.bin build/data.bin build/dinghy.bin build/loader/ota.bin "$d/" 2>/dev/null || true
    [ -f "build/$fw" ] && cp "build/$fw" "$d/"
    cp build/layout.json "$d/layout.json" 2>/dev/null || true
    ( cd "$d" && sha256sum text.bin data.bin dinghy.bin ota.bin $([ -f "$fw" ] && echo "$fw") layout.json > SHA256SUMS 2>/dev/null ) || true
    echo "== snapped $tag"
}

env -u PYTHONPATH -u VIRTUAL_ENV PYTHON=/usr/bin/python3 BOARD=smk37 sh build.sh > /tmp/final_smk_pro.log 2>&1
snap smk37-pro dinghy-smk37.fwsc
env -u PYTHONPATH -u VIRTUAL_ENV PYTHON=/usr/bin/python3 BOARD=smk37 MODEL=elite sh build.sh > /tmp/final_smk_elite.log 2>&1
snap smk37-elite dinghy-smk37-elite.fwsc
env -u PYTHONPATH -u VIRTUAL_ENV PYTHON=/usr/bin/python3 BOARD=smk37 MODEL=mke sh build.sh > /tmp/final_smk_mke.log 2>&1
snap smk37-mke dinghy-smk37-mke.fwsc
env -u PYTHONPATH -u VIRTUAL_ENV PYTHON=/usr/bin/python3 sh build.sh > /tmp/final_fm1.log 2>&1
snap fm1 dinghy.fwsc
echo "== final-tree parity capture complete"
