#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""gen_capabilities_doc.py — Capability Hub PR-4: the GENERATED Capabilities doc.

docs/CAPABILITIES.md is generator output, so the published capability surface
can NEVER drift from tools/caps_registry.json: every machine-truth fact in the
doc (entry names, four-lens status, gate flags, cost classes with their
[E]/[H]/[V] honesty labels, PENDING-MEASUREMENT nulls, implementation refs, the
excluded REFUTED/UNVERIFIED claims BY NAME with reasons, the skipped-rows note)
is rendered DIRECTLY from the registry on every run. There is no second copy
of any of it to fall out of sync.

DESIGN (why it looks like this):

  * Template lives in docs/CAPABILITIES.prose.md — the handwritten human prose
    (intro, flag vocabulary, declaration precedence, invariants, overlay
    description, testing map), preserved VERBATIM from the pre-PR-4 committed
    doc. The generator splices the registry-rendered region between two
    invisible marker comments inside that template; everything outside the
    markers is copied byte-for-byte. Zero prose rewrite is provable, not
    promised: tests/caps_doc_test.py pins the pre-PR-4 doc as a frozen fixture
    (tests/fixtures/capabilities_prose_baseline.md) and asserts every one of
    its non-blank lines survives, in order, in the current prose template and
    in the committed generated doc (ordered-subsequence phrase identity).
    Additive future prose waves may EXTEND the template; deletions or rewords
    of existing lines fail the suite loudly.

  * Provenance header: the committed doc's first line states it is generated,
    names the registry source and the prose template, gives the regenerate
    command, and points at the drift guard. Hand-editing the doc is therefore
    self-defeating: the next regeneration (or the guard suite) undoes it.

  * Null-cost honesty, rendered not summed: a bare null cost field renders as
    an em-dash (no cost assumed / not applicable). A {"value": null} field is
    PENDING MEASUREMENT: it renders per entry BY NAME with its source verbatim
    under an explicit "excluded from sums, never zero-filled" banner, and the
    generator NEVER aggregates it into any total. Honesty labels ([E]
    estimated / [H] measured / [V] vendor-published) travel verbatim from the
    registry; nothing may be upgraded [E]->[H] without a dated iron
    measurement in tests/caps/BENCH-RESULTS.md (verification-debt rule,
    ledger §5.5), and the generated section says so on its face.

  * Hygiene is borrowed, not rebuilt: registry validation goes through
    cap_manifest.load_registry, so a malformed registry stops the generator
    with the resolver's own loud refusal family (exit 8 etc.) instead of
    rendering garbage. Template marker violations are a usage refusal (2).

  * Determinism: no clocks, no randomness, registry order preserved; reruns
    are byte-identical (asserted by the guard suite).

Usage:
  python3 tools/gen_capabilities_doc.py              # write docs/CAPABILITIES.md
  python3 tools/gen_capabilities_doc.py --check      # compare, never write;
                                                     #   exit 0 identical,
                                                     #   exit 1 LOUD drift + hint
  python3 tools/gen_capabilities_doc.py --out P      # write elsewhere (tests)
  python3 tools/gen_capabilities_doc.py --registry P --template P
                                                     # alternate inputs (the
                                                     # tamper controls in the
                                                     # guard suite drive these)

Exit family: 0 ok / 1 DRIFT (--check) / 2 usage or template-marker violation /
registry-hygiene refusals propagate from cap_manifest.load_registry (family
2/8). Same fail-closed spirit as the resolver: bad input is a loud stop, never
a shrug.
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import cap_manifest as CM  # noqa: E402  (same tools/ dir; hygiene validator)

DEFAULT_REGISTRY = ROOT / "tools" / "caps_registry.json"
DEFAULT_TEMPLATE = ROOT / "docs" / "CAPABILITIES.prose.md"
DEFAULT_DOC = ROOT / "docs" / "CAPABILITIES.md"

M_BEGIN = "<!-- BEGIN GENERATED: capability-surface -->"
M_END = "<!-- END GENERATED: capability-surface -->"

REGEN_CMD = "python3 tools/gen_capabilities_doc.py"

PROVENANCE_HEADER = (
    "> **Generated document — do not hand-edit.** The machine-truth sections "
    "are rendered directly from `tools/caps_registry.json`; the handwritten "
    "prose is preserved verbatim from `docs/CAPABILITIES.prose.md`. "
    "Regenerate via `" + REGEN_CMD + "`; drift is guarded by "
    "`tests/caps_doc_test.py` (byte-compare) with live tamper controls."
)

LENS_ORDER = CM.STATUS_KEYS  # silicon_can, sdk_exposes, fm1_routes, subcore_surfaces
LENS_LABEL = {
    "silicon_can": "silicon can",
    "sdk_exposes": "SDK exposes",
    "fm1_routes": "FM-1 routes",
    "subcore_surfaces": "SubCore surfaces",
}


class GenRefusal(Exception):
    """A loud refusal carrying its own exit code (usage family)."""

    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


def lens(v):
    """Four-lens value -> honest glyph. null is n/a, never a silent 'no'."""
    if v is True:
        return "yes"
    if v is False:
        return "no"
    return "n/a"


def cost_cell(field, v):
    """One cost field -> (rendered cell text, pending-info or None).

    Bare null  -> em-dash (no cost assumed / not applicable).
    value null -> PENDING MEASUREMENT info (name+source travel verbatim).
    Otherwise  -> value + unit + honesty label, verbatim from the registry.
    """
    if v is None:
        return "—", None
    if v.get("value") is None:
        return "PENDING", {"field": field, "source": v.get("source", ""),
                           "label": v.get("label", "")}
    unit = "cyc" if field == "isr_cycles_or_frames" else "B"
    return f"{v['value']} {unit} [{v['label']}]", None


def render_entry(e):
    lines = []
    title = e.get("title", "")
    head = f"#### `{e['name']}`" + (f" — {title}" if title else "")
    lines.append(head)
    lines.append(f"- Ledger: {e['ledger_class']} — {e['ledger_row_ref']}")
    st = e["status"]
    lenses = " · ".join(f"{LENS_LABEL[k]} {lens(st[k])}" for k in LENS_ORDER)
    lines.append(f"- Four lenses: {lenses}")
    flag = e.get("flag_gate_name")
    if flag:
        lines.append(f"- Gate: `{flag}` (off by default; zero bytes until declared)")
    else:
        lines.append("- Gate: none — core surface, already in the golden image")

    cc = e.get("cost_class", {})
    cells, pendings = [], []
    for f in CM.COST_FIELDS:
        cell, pend = cost_cell(f, cc.get(f))
        cells.append(f"{f.replace('_bytes', '').replace('isr_cycles_or_frames', 'ISR-class')} {cell}")
        if pend:
            pendings.append(pend)
    note = cc.get("note")
    if all(cc.get(f) is None for f in CM.COST_FIELDS):
        cost_line = "- Cost: no additive cost model"
        if note:
            cost_line += f" — {note}"
        lines.append(cost_line)
    else:
        lines.append("- Cost: " + " · ".join(cells))
        if note:
            lines.append(f"- Cost note: {note}")
    for p in pendings:
        lines.append(f"- PENDING MEASUREMENT (excluded from sums, never zero-filled): "
                     f"{p['field']} — \"{p['source']}\" [{p['label']}]")

    deps = e.get("dependencies") or []
    if deps:
        lines.append("- Dependencies:")
        for d in deps:
            lines.append(f"  - {d}")
    impl = e.get("implementation_ref")
    if impl:
        lines.append(f"- Implementation: {impl}")
    return lines


def render_generated(reg):
    """The whole machine-truth region, rendered from the registry. Order is
    registry order; nothing is summarised away; exclusions stay visible."""
    entries = reg["entries"]
    classes = reg.get("classes", {})
    counts = {c: sum(1 for e in entries if e.get("class") == c) for c in CM.CLASSES}
    excluded = reg.get("excluded", []) or []

    out = []
    out.append("## Capability surface — every registry entry, rendered from the registry")
    out.append("")
    out.append(f"_Source: `tools/caps_registry.json` (schema {reg.get('schema')}, "
               f"seeded {reg.get('seeded')}). {len(entries)} entries: "
               f"{counts['core']} core, {counts['gated']} gated, {counts['unrouted']} unrouted; "
               f"{len(excluded)} excluded claims refused by name below. "
               f"Ledger: {CM.LEDGER_NAME} (SubFM-1-plans)._")
    out.append("")
    doctrine = reg.get("doctrine")
    if doctrine:
        out.append(f"> {doctrine}")
        out.append("")
    out.append("_Honesty legend — labels travel verbatim from the registry: "
               "**[E]** estimated (ledger/SDK evidence, not measured) · **[H]** measured "
               "(host/device/bench) · **[V]** vendor-published. A cost field rendered "
               "**PENDING** is `{\"value\": null}`: PENDING MEASUREMENT — reported by "
               "name+source on its entry, excluded from every sum, never silently "
               "zero-filled. An em-dash cost means no cost assumed / not applicable. "
               "Four-lens **n/a** is a registry null: neither affirmed nor denied. "
               "Nothing may be upgraded [E]→[H] without a dated iron measurement in "
               "`tests/caps/BENCH-RESULTS.md` (verification-debt rule, ledger §5.5). "
               "Full notes, sources and evidence live in the registry — this doc "
               "mirrors it, it does not replace it._")
    out.append("")

    class_intro = {
        "core": "### Core surfaces — surfaced by SubCore today; non-additive cost "
                "(already in the golden-proved base image); no gate",
        "gated": "### Flag-gated candidates — zero bytes until the flag and its "
                 "driver land; declaring one feeds the budget gates",
        "unrouted": "### Unrouted silicon — NO FM-1 board route (pins consumed, "
                    "conflicting or absent); declaring one is refused loudly "
                    "(NOT_ROUTED family, resolver exit 7)",
    }
    for cls in CM.CLASSES:
        group = [e for e in entries if e.get("class") == cls]
        out.append(class_intro[cls] + f" ({len(group)})")
        out.append("")
        if classes.get(cls):
            out.append(f"_{classes[cls]}_")
            out.append("")
        for e in group:
            out.extend(render_entry(e))
            out.append("")

    out.append("## Excluded claims — REFUSED entry, visible by name")
    out.append("")
    out.append("_Verification-debt rule (ledger §5.5): no row-grade evidence, no "
               "entry. These tokens are NOT capabilities and never enter the hub; "
               "they stay visible HERE, by name, with their ledger reason, so "
               "nobody re-declares them. The resolver refuses them by name with "
               "the reason (exit family 4, UNKNOWN)._")
    out.append("")
    for ex in excluded:
        out.append(f"- **`{ex['token']}`** — ledger row: {ex['ledger_ref']} — {ex['why']}")
    out.append("")

    skipped = reg.get("skipped_rows_note")
    if skipped:
        out.append("## Ledger rows intentionally not seeded")
        out.append("")
        out.append(f"_{skipped}_")
        out.append("")

    out.append("---")
    out.append("")
    out.append(f"_End of generated region. Rendered by `{REGEN_CMD}` from "
               f"`tools/caps_registry.json` + `docs/CAPABILITIES.prose.md`; "
               f"drift is caught by `tests/caps_doc_test.py` (byte-compare) and "
               f"by `{REGEN_CMD} --check`. The prose above and below this region "
               f"is handwritten and preserved verbatim._")
    return "\n".join(out)


def splice(template_text, region_text):
    """Replace the region BETWEEN the two markers with rendered content.
    Marker violations are loud usage refusals -- a template that cannot be
    spliced deterministically is never half-written."""
    lines = template_text.split("\n")
    try:
        bi = lines.index(M_BEGIN)
        ei = lines.index(M_END)
    except ValueError:
        raise GenRefusal(2, f"gen_capabilities_doc: template markers missing "
                            f"(need exactly one '{M_BEGIN}' and one '{M_END}' line)")
    if lines.count(M_BEGIN) != 1 or lines.count(M_END) != 1:
        raise GenRefusal(2, "gen_capabilities_doc: template markers must occur "
                            "exactly once each")
    if bi > ei:
        raise GenRefusal(2, "gen_capabilities_doc: template markers inverted "
                            "(BEGIN after END)")
    region_lines = region_text.split("\n")
    out = lines[:bi] + [M_BEGIN, ""] + region_lines + ["", M_END] + lines[ei + 1:]
    return "\n".join(out)


def build_doc(reg, template_text):
    return PROVENANCE_HEADER + "\n\n" + splice(template_text, render_generated(reg))


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Render docs/CAPABILITIES.md from tools/caps_registry.json "
                    "(the handwritten prose template is spliced verbatim; see the "
                    "module docstring for the design rationale).",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--registry", type=Path, default=DEFAULT_REGISTRY)
    ap.add_argument("--template", type=Path, default=DEFAULT_TEMPLATE)
    ap.add_argument("--out", type=Path, default=DEFAULT_DOC,
                    help="write target (default docs/CAPABILITIES.md)")
    ap.add_argument("--check", action="store_true",
                    help="compare the rendered doc with the committed one; never "
                         "write. Exit 0 identical, exit 1 LOUD drift + regen hint.")
    a = ap.parse_args(argv)

    try:
        reg = CM.load_registry(a.registry)          # loud hygiene refusals (2/8)
        template_text = a.template.read_text(encoding="utf-8")
    except CM.Refusal as r:
        print(r.message, file=sys.stderr)
        return r.code
    except OSError as e:
        print(f"gen_capabilities_doc: cannot read inputs: {e}", file=sys.stderr)
        return 2

    try:
        rendered = build_doc(reg, template_text)
    except GenRefusal as r:
        print(r.message, file=sys.stderr)
        return r.code

    if a.check:
        committed = a.out.read_text(encoding="utf-8") if a.out.is_file() else None
        if committed == rendered:
            print(f"gen_capabilities_doc: {a.out} is IDENTICAL to the rendered "
                  f"output -- no drift.")
            return 0
        print(f"DRIFT: {a.out} differs from what "
              f"{REGEN_CMD} renders from {a.registry} + {a.template}.",
              file=sys.stderr)
        print("The generated doc IS the truth: regenerate with "
              f"`{REGEN_CMD}`. Hand-edits to the generated doc are lost by "
              "design -- move them into docs/CAPABILITIES.prose.md (prose) or "
              "tools/caps_registry.json (facts).", file=sys.stderr)
        if committed is not None:
            cl, rl = committed.split("\n"), rendered.split("\n")
            for i, (x, y) in enumerate(zip(cl, rl)):
                if x != y:
                    print(f"first difference at line {i + 1}:\n"
                          f"  committed: {x[:120]}\n"
                          f"  rendered:  {y[:120]}", file=sys.stderr)
                    break
            else:
                print(f"length differs: committed {len(cl)} lines vs rendered "
                      f"{len(rl)} lines", file=sys.stderr)
        else:
            print(f"{a.out} does not exist yet.", file=sys.stderr)
        return 1

    a.out.write_text(rendered, encoding="utf-8")
    print(f"gen_capabilities_doc: wrote {a.out} "
          f"({len(rendered.encode('utf-8'))} bytes) from {a.registry} + "
          f"{a.template}.")
    return 0


if __name__ == "__main__":
    sys.exit(main())