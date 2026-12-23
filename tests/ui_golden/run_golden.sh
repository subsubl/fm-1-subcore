#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# The kit UI golden screens (firmware/src/kit_ui.h; spec: docs/DESIGN-LANGUAGE.md §proofs).
# Renders every NAMED kit screen through the host rig (tests/ui_golden/kit_screens.c — an app
# in the dinghy.c slot's shoes), converts each to a PNG strip (2x nearest, the same step
# tests/run_host.sh uses), and FNV-1a 64-hashes each screen's pixels into
# tests/ui_golden/goldens.txt. The goldens double as PR evidence and as the future site
# gallery source (one render, two consumers — spec §asset-pipeline).
#
#   sh tests/ui_golden/run_golden.sh                     verify against the committed goldens
#   UI_GOLDEN_UPDATE=1 sh tests/ui_golden/run_golden.sh  rewrite the goldens — ONLY for an
#                                                        intended change of the look
#
# Exits nonzero when: the compile fails, a screen fails to render, the reduced-motion
# equivalence proof (kit_roll_end == kit_static_ref, checked in-program AND by hash) fails,
# or a hash drifts from the committed goldens without UI_GOLDEN_UPDATE=1.
set -e
cd "$(dirname "$0")/../.."
mkdir -p build/ui_golden
N=kit_screens
# same compile-line shape as tests/run_host.sh (flags, include paths, -DDINGHY_HOST)
cc -O2 -Wall -Wno-unused-function -DDINGHY_HOST -Ifirmware/hal -Ifirmware/src -Ifirmware/gen \
    -o build/ui_golden/$N tests/ui_golden/kit_screens.c
build/ui_golden/$N build/ui_golden/$N
python3 - <<'PY'
import os, sys
from pathlib import Path
try:
    from PIL import Image
except ImportError:
    sys.exit("run_golden: this python has no Pillow (pip3 install Pillow; see docs/RULES.md)")

NAMES = ["kit_home", "kit_backdrop_grid", "kit_backdrop_sun", "kit_scanlines",
         "kit_roll_mid", "kit_roll_end", "kit_static_ref",
         "kit_palette_grey", "kit_palette_mono", "kit_palette_paper"]

def fnv1a64(data: bytes) -> int:
    h = 0xcbf29ce484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h

update = os.environ.get("UI_GOLDEN_UPDATE", "") not in ("", "0")
goldens_path = Path("tests/ui_golden/goldens.txt")
old = {}
if goldens_path.is_file():
    for line in goldens_path.read_text().splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            n, _, h = line.partition(" ")
            old[n] = h.strip()

fresh, bad = {}, []
for name in NAMES:
    p = Path(f"build/ui_golden/{name}.ppm")
    if not p.is_file():
        bad.append(f"{name}: no PPM rendered")
        continue
    data = p.read_bytes()
    nl = data.index(b"\n")                      # "P6 240 240 255\n" header
    payload = data[nl + 1:]
    if len(payload) != 240 * 240 * 3:          # host.c's write_ppm_as emits RGB888 (3 B/px)
        bad.append(f"{name}: PPM payload is {len(payload)} B, expected {240 * 240 * 3}")
        continue
    fresh[name] = f"{fnv1a64(payload):016x}"
    img = Image.open(p)
    img.resize((480, 480), Image.NEAREST).save(p.with_suffix(".png"))
    p.unlink()                                  # the PNGs are the evidence; the PPMs are fuel

# the reduced-motion equivalence, asserted at the artifact level too
if "kit_roll_end" in fresh and "kit_static_ref" in fresh:
    if fresh["kit_roll_end"] != fresh["kit_static_ref"]:
        bad.append(f"EQUIVALENCE FAIL: kit_roll_end {fresh['kit_roll_end']} != "
                   f"kit_static_ref {fresh['kit_static_ref']} (the roll's last frame MUST be "
                   f"the static composition, spec §motion c.4)")
else:
    bad.append("equivalence proof skipped: roll_end/static_ref missing")

if bad:
    for b in bad:
        print("run_golden: FAIL", b)
    sys.exit(1)

if update:
    lines = ["# SubCore kit UI golden hashes — FNV-1a 64 of each screen's PPM payload",
             "# (240x240 RGB888 as host.c's write_ppm_as emits it). Regenerate ONLY for an",
             "# intended change of the look: UI_GOLDEN_UPDATE=1 sh tests/ui_golden/run_golden.sh.",
             "# kit_roll_end MUST equal kit_static_ref: the roll's last frame IS the static",
             "# composition (reduced-motion equivalence, docs/DESIGN-LANGUAGE.md §motion)."]
    lines += [f"{n} {fresh[n]}" for n in NAMES]
    goldens_path.write_text("\n".join(lines) + "\n")
    print(f"run_golden: goldens rewritten ({goldens_path})")
else:
    drift = [n for n in NAMES if old.get(n) != fresh[n]]
    if drift:
        for n in drift:
            print(f"run_golden: DRIFT {n}: committed {old.get(n)} != rendered {fresh[n]}")
        print("run_golden: FAIL — a screen's pixels moved. Intended change? "
              "UI_GOLDEN_UPDATE=1 sh tests/ui_golden/run_golden.sh")
        sys.exit(1)
    print("run_golden: all 10 screens match the committed goldens; equivalence proof ok")
for n in NAMES:
    print(f"  {n:22s} {fresh[n]}")