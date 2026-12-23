#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""mul64 erratum audit (Audio Guarantee AC-9, S SILICON-AUDIO-DOCS §4.4 / kmplngj D6 docs/CPU.md).

The pi32v2 silicon bug: an INLINED 32x32->64 multiply sitting AMONG 16-bit (halfword) loads leaves
a register one bit off -- it crashes with interrupts off, never pairs, and a nop after each multiply
does not help. 32-bit loads beside a 64-bit multiply gave 2 errors in 4 billion; float code is immune.
The prescribed cure for a genuine 64-bit intermediate is a noinline helper whose product is consumed
immediately (S §4.4), keeping the wide multiply OUT of any halfword-access neighbourhood.

This tool scans a built disassembly for every 64-bit multiply result (the pi32v2 form
`rN_rM = rA * rB`) and classifies each by whether a halfword access (h[...]) appears in the enclosing
instruction window. RISK (a 64-bit mul amid halfword ops) FAILS the build; SAFE (word-only context,
e.g. our ag_inc_scale phase-step helper) is reported and passes. It is a heuristic static audit --
the definitive confirmation is EXP-4 silicon stress at 360/320 MHz (Phase 2 / bench), documented here
so nobody mistakes a green audit for a measured one.

  tools/mul64_audit.py --build build [--window 16] [--quiet]

Exit 0 = clean (no risky 64-bit multiply), 1 = a risky pattern was found, 2 = bad usage/missing input.
"""
import argparse
import re
import sys
from pathlib import Path

# pi32v2 64-bit multiply result: "r13_r12 = r0 * r8 (u)" (optionally a trailing '#' marker).
MUL64 = re.compile(r"\br(\d+)_r(\d+)\s*=\s*r\d+\s*\*\s*r\d+")
# Any halfword (16-bit) load or store: "h[...]" in any addressing form.
HALFWORD = re.compile(r"\bh\[[^\]]*\]")
# An instruction line: leading hex address, then bytes, then a tab and the mnemonic/operand text.
INSN = re.compile(r"^\s*([0-9a-f]+):\s+(?:[0-9a-f]{2}\s)+\s*\t(.*)$")


def audit(text, window):
    """Return (risks, safes): each a list of (lineno, addr, snippet, note)."""
    lines = text.splitlines()
    # Pre-index every instruction line and every halfword access by line number.
    insns = []          # (idx, addr, body)
    half_at = set()     # idx of lines carrying an h[...] access
    for i, ln in enumerate(lines):
        m = INSN.match(ln)
        if m:
            insns.append((i, m.group(1), m.group(2)))
            if HALFWORD.search(m.group(2)):
                half_at.add(i)
    idx_of = {i for i, _, _ in insns}
    risks, safes = [], []
    for i, addr, body in insns:
        if not MUL64.search(body):
            continue
        # Window = the `window` instruction-lines before and after this multiply, in program order.
        pos = [k for k, (ii, _, _) in enumerate(insns) if ii == i][0]
        lo = max(0, pos - window)
        hi = min(len(insns), pos + window + 1)
        neigh_half = [insns[k] for k in range(lo, hi) if k in half_at]
        if neigh_half:
            risks.append((i + 1, addr, body.strip(),
                          f"{len(neigh_half)} halfword access(es) in +/-{window}-insn window"))
        else:
            safes.append((i + 1, addr, body.strip(),
                          f"word-only context (+/-{window} insn), no h[...] neighbour"))
    return risks, safes


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", type=Path, required=True, help="build/ dir holding dinghy.dis")
    ap.add_argument("--window", type=int, default=16, help="halfword-neighbourhood radius (insn lines)")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args()
    dis = a.build / "dinghy.dis"
    if not dis.exists():
        print(f"mul64_audit: {dis} not found (run the device build first)", file=sys.stderr)
        return 2
    risks, safes = audit(dis.read_text(), a.window)
    if not a.quiet:
        for lineno, addr, body, note in safes:
            print(f"  mul64 SAFE   {addr} (line {lineno}): {body}  [{note}]")
    if risks:
        for lineno, addr, body, note in risks:
            print(f"  mul64 RISK   {addr} (line {lineno}): {body}  [{note}]", file=sys.stderr)
        print(f"mul64_audit: {len(risks)} RISKY 64-bit multiply site(s) amid halfword access -- "
              f"route the wide intermediate through a noinline helper consumed immediately "
              f"(S §4.4) or split to 32-bit. Definitive check is EXP-4 silicon stress.",
              file=sys.stderr)
        return 1
    print(f"mul64_audit: clean -- {len(safes)} 64-bit multiply site(s), all word-only "
          f"(no halfword neighbour); no inlined 64x64-amid-h16 pattern (S §4.4).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
