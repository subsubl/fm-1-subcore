#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Layout canary (Audio Guarantee AC-9; the JIANT 0.9.10 lesson).

JIANT shipped a +6 KB relayout that silently moved the XIP render code and cost 94 % load -- nobody
noticed because nothing compared placement across builds. This tool hashes the audio-path geometry
(section sizes/addresses + key symbol addresses, per board/model) of build/layout.json and FAILS on
any shift that is not in the committed baseline. Workflow:

  1. intentional layout change (like the Phase-1 carve itself): review the diff the canary prints,
     then re-record:  tools/check_layout_canary.py --build build --record   (commit the baseline
     together with the change that caused it -- the documentation IS the baseline update);
  2. every build after that: plain `--build build` compares; an undocumented shift exits 1 and
     names every moved entry.

Baseline keys are (board, model) pairs; models whose identity strings differ in LENGTH can move
.rodata/.text legitimately, so each tested combination gets its own recorded geometry.

  tools/check_layout_canary.py --build build [--baseline PATH] [--record] [--key BOARD MODEL]

Exit 0 = geometry matches the baseline (or recorded), 1 = undocumented shift, 2 = bad input.
"""
import argparse
import json
import sys
from pathlib import Path

DEFAULT_BASELINE = Path(__file__).resolve().parent / "layout_canary_baseline.json"
# The AUDIO-PATH geometry the guarantee lives or dies by (spec §1f: "hashes audio-path section
# addresses/sizes"): the SRAM sections (carve + RAM-text + engine state + ring pool + telemetry)
# and the symbols that place the hot path and bound the ISR stacks. XIP .text size/addr and the
# image length are RECORDED for forensics but NOT compared: they grow and shrink with every
# feature, and comparing them would train everyone to blind --record. The JIANT 0.9.10 failure
# mode -- render placement shifting under an unrelated addition -- is caught by everything below.
SECTIONS = (".ram_text", ".audio_text", ".data", ".bss", ".pool", ".noinit")
SYMBOLS = ("_rt_start", "_rt_end", "_at_start", "_at_end", "_data_start", "_bss_end",
           "_pool_start", "_pool_end", "_ustack_lo", "_sstack_top",
           "app_audio", "sine", "fm1_alnk0_irq")


def geometry(doc, key_board, key_model):
    """The comparable fingerprint: per-section [size, addr, types] for the audio-path sections
    + the placed-symbol addresses. Informational fields ride along, uncompared."""
    sec = doc.get("sections", {})
    sym = doc.get("symbols", {})
    return {
        "board": key_board, "model": key_model,
        "sections": {name: sec.get(name) for name in SECTIONS if name in sec},
        "symbols": {name: sym.get(name) for name in SYMBOLS if name in sym},
        "info": {"text": sec.get(".text"), "image_bytes": doc.get("image_bytes")},
    }


def diff(old, new):
    """Human-readable list of every moved entry (recursive over the two dicts)."""
    out = []

    def walk(path, a, b):
        if isinstance(a, dict) and isinstance(b, dict):
            for k in sorted(set(a) | set(b)):
                walk(f"{path}.{k}" if path else k, a.get(k), b.get(k))
        elif isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
            for i, (x, y) in enumerate(zip(a, b)):
                walk(f"{path}[{i}]", x, y)
        elif a != b:
            out.append(f"{path}: {a} -> {b}")
    walk("", old, new)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", type=Path, required=True)
    ap.add_argument("--baseline", type=Path, default=DEFAULT_BASELINE)
    ap.add_argument("--record", action="store_true", help="write the current geometry as the baseline")
    ap.add_argument("--key", nargs=2, metavar=("BOARD", "MODEL"), default=None,
                    help="which (board, model) slot this build belongs to (default: from layout.json)")
    a = ap.parse_args()
    lay = a.build / "layout.json"
    if not lay.exists():
        print(f"canary: {lay} not found (run the device build first)", file=sys.stderr)
        return 2
    doc = json.loads(lay.read_text())
    # Provenance over guessing: layout.json carries (board, model) from the build that made it.
    # --key overrides only for hand-inspection of an archived layout.
    board = a.key[0] if a.key else doc.get("board", "?")
    model = a.key[1] if a.key else doc.get("model", "default")
    cur = geometry(doc, board, model)

    base = {}
    if a.baseline.exists():
        try:
            base = json.loads(a.baseline.read_text())
        except ValueError:
            print(f"canary: {a.baseline} is not valid JSON", file=sys.stderr)
            return 2
    slot = base.get(board, {}).get(model)

    if a.record or slot is None:
        base.setdefault(board, {})[model] = cur
        a.baseline.write_text(json.dumps(base, indent=1, sort_keys=True) + "\n")
        verb = "RECORDED" if a.record else "bootstrapped (no baseline entry yet)"
        print(f"check_layout_canary: {verb} geometry for {board}/{model} -> {a.baseline}")
        if slot is None and not a.record:
            print("  (commit this baseline WITH the change that produced it -- an undocumented")
            print("   shift must never reach a release build unreviewed; JIANT 0.9.10)")
        return 0

    d = diff({k: v for k, v in slot.items() if k != "info"},
             {k: v for k, v in cur.items() if k != "info"})   # `info` is forensics, never a gate
    if d:
        n = "y" if len(d) == 1 else "ies"
        print(f"check_layout_canary: UNDOCUMENTED LAYOUT SHIFT for {board}/{model} "
              f"({len(d)} entr{n}):", file=sys.stderr)
        for line in d[:40]:
            print(f"  {line}", file=sys.stderr)
        if len(d) > 40:
            print(f"  ... {len(d)-40} more", file=sys.stderr)
        print("  if this shift is intentional, review it and re-record:"
              " tools/check_layout_canary.py --build <dir> --record --key " + board + " " + model,
              file=sys.stderr)
        return 1
    print(f"check_layout_canary: geometry stable for {board}/{model} "
          f"(sections {sorted(cur['sections'])}, image {cur['info']['image_bytes']} B).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
