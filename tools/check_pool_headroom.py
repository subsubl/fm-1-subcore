#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Budget headroom gate (Audio Guarantee AC-9 / spec §2 Phase 1f: "prove headroom math AFTER carve").

Reads build/layout.json (written by tools/build.py from the linked ELF) and asserts the deterministic
memory budgets survive the Audio Guarantee Phase-1 SRAM carve, printing the headroom table that goes
in the PR body. Budgets are the platform's fixed envelope -- NONE of them may move for the carve:

    RAM   .data + .bss        <= 96 KiB   (98304 B)   engine state, voice[], kits
    POOL  .pool               <= 336 KiB  (344064 B)  FX lines, canvases, + the 12 KiB audio ring
    STACK user + supervisor    fixed      (app.ld _ustack/_sstack, 256 B guard bands) -- must not move
    XIP   image               <= slot     (568 KiB / APP_SLOT)  code + rodata in flash
    CARVE .audio_text         <= 32 KiB   (AUDIO_CAP, owner Q1=(a))  the resident hot path
    WINDOW .ram_text+.audio_text contiguous inside the 32 KiB RAMTEXT region (PC-guard window 1)

Any breach FAILS the build. This is observation + assertion only; it never mutates the image.

  tools/check_pool_headroom.py --build build [--json]

Exit 0 = all budgets hold, 1 = a budget is breached, 2 = missing/unparseable input.
"""
import argparse
import json
import re
import sys
from pathlib import Path

RAM_BUDGET = 96 * 1024          # 98304
POOL_BUDGET = 0x54000           # 344064
CARVE_CAP = 32 * 1024           # 32768 (owner Q1=(a))
RAMTEXT_WINDOW = 0x8000         # 32768: the contiguous .ram_text+.audio_text region (app.ld MEMORY)
RAM_ORIGIN = 0x01C08000
POOL_ORIGIN = 0x01C20000
RAMTEXT_ORIGIN = 0x01C00000


def gi(doc, *keys):
    for k in keys:
        v = doc.get(k)
        if isinstance(v, int):
            return v
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", type=Path, required=True)
    ap.add_argument("--json", action="store_true", help="emit machine-readable JSON instead of a table")
    a = ap.parse_args()
    lay = a.build / "layout.json"
    if not lay.exists():
        print(f"check_pool_headroom: {lay} not found (run the device build first)", file=sys.stderr)
        return 2
    doc = json.loads(lay.read_text())
    sec = doc.get("sections", {})
    sym = doc.get("symbols", {})

    def ssize(name):
        e = sec.get(name)
        return e[0] if e else None       # [size, addr, types]

    data_sz = ssize(".data") or 0
    bss_sz = ssize(".bss") or 0
    pool_sz = ssize(".pool") or 0
    ram_used = data_sz + bss_sz
    carve_sz = ssize(".audio_text") or 0
    rt_sz = ssize(".ram_text") or 0
    img = doc.get("image_bytes")

    # Cross-checks against the symbol view when present.
    bss_end = sym.get("_bss_end")
    if isinstance(bss_end, int):
        ram_used = max(ram_used, bss_end - RAM_ORIGIN)
    pool_end = sym.get("_pool_end")
    if isinstance(pool_end, int):
        pool_sz = max(pool_sz, pool_end - POOL_ORIGIN)
    at_start, at_end = sym.get("_at_start"), sym.get("_at_end")
    rt_start, rt_end = sym.get("_rt_start"), sym.get("_rt_end")

    breaches = []
    if ram_used > RAM_BUDGET:
        breaches.append(f"RAM .data+.bss {ram_used} > {RAM_BUDGET}")
    if pool_sz > POOL_BUDGET:
        breaches.append(f"POOL {pool_sz} > {POOL_BUDGET}")
    if carve_sz > CARVE_CAP:
        breaches.append(f".audio_text carve {carve_sz} > {CARVE_CAP} (owner cap Q1=(a))")
    # Contiguity + window fit: audio_text must start exactly where ram_text ends, and both must fit
    # inside the 32 KiB RAMTEXT region so PC-limit window 1 (fm1_guard.h) covers them as one range.
    span = (at_end - RAMTEXT_ORIGIN) if isinstance(at_end, int) and isinstance(at_start, int) else rt_sz + carve_sz
    if isinstance(at_start, int) and isinstance(rt_end, int) and at_start != rt_end:
        breaches.append(f".audio_text not contiguous with .ram_text (_at_start {at_start:#x} != _rt_end {rt_end:#x})")
    if span > RAMTEXT_WINDOW:
        breaches.append(f".ram_text+.audio_text span {span} exceeds the {RAMTEXT_WINDOW} B RAMTEXT window")

    rows = [
        ("RAM  .data+.bss", ram_used, RAM_BUDGET, RAM_BUDGET - ram_used),
        ("POOL .pool", pool_sz, POOL_BUDGET, POOL_BUDGET - pool_sz),
        ("CARVE .audio_text", carve_sz, CARVE_CAP, CARVE_CAP - carve_sz),
        ("WINDOW ram+audio", span, RAMTEXT_WINDOW, RAMTEXT_WINDOW - span),
    ]   # (the XIP image vs its slot stays in build.py check(): the slot differs per board/model)

    if a.json:
        print(json.dumps({"ram_used": ram_used, "pool": pool_sz, "carve": carve_sz,
                          "ramtext_span": span, "breaches": breaches}, indent=1))
    else:
        print("  budget            used        limit       headroom")
        for name, used, limit, head in rows:
            mark = "  ok " if used <= limit else " FAIL"
            print(f"{mark} {name:<16} {used:>9} {limit:>10} {head:>10}")
        if isinstance(rt_start, int) and isinstance(at_start, int) and isinstance(rt_end, int) and isinstance(at_end, int):
            print(f"  contiguity: .ram_text @{rt_start:#x}..@{rt_end:#x} | .audio_text @{at_start:#x}..@{at_end:#x}"
                  f" (window origin {RAMTEXT_ORIGIN:#x}, span {span} B of {RAMTEXT_WINDOW})")
    if breaches:
        for b in breaches:
            print(f"check_pool_headroom: BREACH -- {b}", file=sys.stderr)
        return 1
    print(f"check_pool_headroom: all budgets hold after the carve "
          f"(RAM {ram_used}/{RAM_BUDGET}, POOL {pool_sz}/{POOL_BUDGET}, carve {carve_sz}/{CARVE_CAP}).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
