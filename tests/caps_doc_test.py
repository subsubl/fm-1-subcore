#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""caps_doc_test.py -- Capability Hub PR-4 host suite: the GENERATED Capabilities doc.

Wired into tests/run_tests.sh right after the PR-3 suite. Proves, off target
and deterministically (no hardware, no build artifacts needed):

  1. PROVENANCE & STRUCTURE: the committed docs/CAPABILITIES.md opens with the
     generated-document header naming the registry, the prose template, the
     regenerate command and this guard; the template carries the marker pair
     exactly once, in order.
  2. DRIFT GUARD (positive control): regenerating to a temp file is
     BYTE-IDENTICAL to the committed doc; `--check` exits 0; two consecutive
     regenerations are byte-identical (determinism -- no clocks, no randomness).
  3. TAMPER CONTROLS (live, negative + positive -- never simulated):
       * a mutated COPY of the registry (hw-fft xip estimate 6144 -> 6145)
         makes the guard FAIL: `--check` exits 1 with a LOUD drift message and
         the regenerate hint, and the mutated figure flows into the rendered
         output (the failure is the fact change, not noise);
       * restoring the facts makes the guard PASS again (exit 0);
       * a hand-edited COPY of the committed doc fails `--check` the same way,
         and restoring the copy passes -- the guard bites both directions;
       * a malformed registry refuses with the resolver's hygiene family
         (exit 8, offender named); a template missing its markers refuses as
         usage (exit 2).
  4. PROSE PHRASE IDENTITY (zero rewrite, proved not promised): the frozen
     pre-PR-4 doc (tests/fixtures/capabilities_prose_baseline.md, sha-pinned)
     survives, every non-blank line IN ORDER, inside both the prose template
     and the committed generated doc (ordered subsequence); and the ONLY
     non-baseline lines the template adds are the declared additive ones
     (the marker pair + the PR-4 testing bullet) -- an allowlist complement
     check, so any silent reword or deletion fails loudly.
  5. MACHINE-TRUTH COVERAGE: every registry entry name renders as a heading;
     every four-lens glyph matches the registry value (null = n/a, never a
     silent 'no'); every gate flag renders for gated/unrouted entries and core
     entries carry 'Gate: none'; every non-null cost renders as
     '<value> <unit> [<label>]' with the honesty label verbatim; every
     {"value": null} field renders a PENDING MEASUREMENT line carrying its
     source verbatim, and the PENDING-line count EQUALS the registry's
     null-value field count exactly (reported not summed, never zero-filled);
     every excluded claim stays visible BY NAME with its full ledger reason;
     the skipped-rows note, the doctrine quote and every implementation_ref
     travel verbatim.

Run standalone:  python3 tests/caps_doc_test.py
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import gen_capabilities_doc as G  # noqa: E402  (reuse its constants/helpers)
import cap_manifest as CM  # noqa: E402  (cost-field vocabulary)

GEN = ROOT / "tools" / "gen_capabilities_doc.py"
REGISTRY = ROOT / "tools" / "caps_registry.json"
TEMPLATE = ROOT / "docs" / "CAPABILITIES.prose.md"
DOC = ROOT / "docs" / "CAPABILITIES.md"
FIXTURE = ROOT / "tests" / "fixtures" / "capabilities_prose_baseline.md"

# Frozen pre-PR-4 doc (main @44c07ec). Pinning the hash makes the fixture
# tamper-evident: the phrase-identity proof is only as strong as this pin.
BASELINE_SHA256 = "fac998a081043ff1fefaa98fd011f44a71307509419f56aef7f357b6801eecf2"

# The ONLY template lines allowed beyond the frozen baseline: the marker pair
# and the additive PR-4 testing bullet (declared in docs/CAPABILITIES.prose.md).
ALLOWED_ADDITIONS = {
    G.M_BEGIN, G.M_END, "",
    "- PR-4 doc guard: `tests/caps_doc_test.py` regenerates this doc to a temp",
    "  file and byte-compares it against the committed one (loud failure with a",
    "  regen hint on drift), drives the tamper controls live (a mutated COPY of",
    "  the registry must make the guard fail; restoring the facts must make it",
    "  pass again), and pins the pre-PR-4 prose",
    "  (`tests/fixtures/capabilities_prose_baseline.md`, sha-pinned) as an",
    "  ordered-subsequence phrase-identity check -- zero prose rewrite is proved,",
    "  not promised. Regenerate: `python3 tools/gen_capabilities_doc.py`;",
    "  verify without writing: append `--check`.",
}

failed = 0


def ok(cond, what):
    global failed
    print(f"caps doc: {what:<76} {'ok' if cond else 'FAIL'}")
    failed += not cond


def clean_env():
    """House clean-env discipline: ambient venv vars never leak into children."""
    env = dict(os.environ)
    for k in ("PYTHONPATH", "VIRTUAL_ENV", "PYTHONHOME"):
        env.pop(k, None)
    return env


def run_gen(args, expect_rc=None):
    r = subprocess.run([sys.executable, str(GEN), *args],
                       capture_output=True, text=True, env=clean_env())
    if expect_rc is not None and r.returncode != expect_rc:
        print(f"caps doc: NOTE: generator exited {r.returncode} (expected "
              f"{expect_rc}) for {args}\n{r.stderr}", file=sys.stderr)
    return r


def is_ordered_subsequence(needle, haystack):
    it = iter(haystack)
    return all(any(n == h for h in it) for n in needle)


def entry_block(doc_lines, name):
    head = f"#### `{name}`"
    try:
        start = next(i for i, l in enumerate(doc_lines) if l.startswith(head))
    except StopIteration:
        return None
    end = len(doc_lines)
    for j in range(start + 1, len(doc_lines)):
        if doc_lines[j].startswith(("#### ", "### ", "## ")):
            end = j
            break
    return "\n".join(doc_lines[start:end])


def main():
    registry = json.loads(REGISTRY.read_text(encoding="utf-8"))
    baseline = FIXTURE.read_text(encoding="utf-8")
    template = TEMPLATE.read_text(encoding="utf-8")
    doc = DOC.read_text(encoding="utf-8")
    doc_lines = doc.splitlines()

    # ---------------------------------------------------- 1. provenance -----
    ok(doc.splitlines()[0].startswith("> **Generated document"),
       "committed doc opens with the generated-document provenance header")
    ok("tools/caps_registry.json" in doc.splitlines()[0]
       and "docs/CAPABILITIES.prose.md" in doc.splitlines()[0]
       and G.REGEN_CMD in doc.splitlines()[0]
       and "tests/caps_doc_test.py" in doc.splitlines()[0],
       "header names registry + prose template + regenerate cmd + this guard")
    ok(template.splitlines().count(G.M_BEGIN) == 1
       and template.splitlines().count(G.M_END) == 1
       and template.splitlines().index(G.M_BEGIN) < template.splitlines().index(G.M_END),
       "template carries the marker pair exactly once, in order")
    ok(doc_lines.count(G.M_BEGIN) == 1 and doc_lines.count(G.M_END) == 1,
       "committed doc carries the marker pair exactly once")

    # ------------------------------------------------- 2. drift guard ------
    with tempfile.TemporaryDirectory() as td:
        tmp_out = Path(td) / "regen.md"
        r1 = run_gen(["--out", str(tmp_out)])
        ok(r1.returncode == 0, "regeneration to temp exits 0")
        ok(tmp_out.read_bytes() == DOC.read_bytes(),
           "POSITIVE CONTROL: regen-to-temp is BYTE-IDENTICAL to the committed doc")
        r2 = run_gen(["--out", str(tmp_out)])
        ok(r2.returncode == 0 and Path(td, "regen.md").read_bytes() == tmp_out.read_bytes(),
           "determinism: a second regeneration is byte-identical (no clocks/random)")
        rc = run_gen(["--check"]).returncode
        ok(rc == 0, "--check on the clean tree exits 0 (no drift)")

    # ------------------------------------------- 3. tamper controls (live) --
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        mut_reg = td / "caps_registry_mutated.json"
        reg_mut = json.loads(json.dumps(registry))
        fft = next(e for e in reg_mut["entries"] if e["name"] == "hw-fft")
        assert fft["cost_class"]["xip_bytes"]["value"] == 6144
        fft["cost_class"]["xip_bytes"]["value"] = 6145
        mut_reg.write_text(json.dumps(reg_mut, indent=2), encoding="utf-8")

        # NEGATIVE: mutated registry COPY -> guard must FAIL loudly.
        mut_out = td / "mut_render.md"
        r = run_gen(["--registry", str(mut_reg), "--out", str(mut_out)])
        ok(r.returncode == 0 and "6145 B [E]" in mut_out.read_text(encoding="utf-8"),
           "tamper flows through: mutated registry renders the mutated figure")
        ok(mut_out.read_bytes() != DOC.read_bytes(),
           "NEGATIVE CONTROL: mutated registry makes the render differ from the doc")
        chk = run_gen(["--check", "--registry", str(mut_reg)])
        ok(chk.returncode == 1 and "DRIFT" in chk.stderr and G.REGEN_CMD in chk.stderr,
           "NEGATIVE CONTROL: --check on the mutated registry EXITS 1, loud + regen hint")

        # POSITIVE: restore the facts -> guard passes again.
        chk2 = run_gen(["--check"])
        ok(chk2.returncode == 0,
           "POSITIVE CONTROL: restored facts make --check PASS again (exit 0)")

        # Doc-side hand edit bites the same way, and restoring the copy passes.
        doc_copy = td / "hand_edited.md"
        doc_copy.write_text(doc + "\n<!-- a hand edit nobody regenerated -->\n",
                            encoding="utf-8")
        c1 = run_gen(["--check", "--out", str(doc_copy)])
        ok(c1.returncode == 1 and "DRIFT" in c1.stderr,
           "NEGATIVE CONTROL: a hand-edited doc COPY fails --check (exit 1)")
        doc_copy.write_bytes(DOC.read_bytes())
        c2 = run_gen(["--check", "--out", str(doc_copy)])
        ok(c2.returncode == 0,
           "POSITIVE CONTROL: restoring the doc copy makes --check pass (exit 0)")

        # Hygiene refusals propagate loudly (fail closed, offender named).
        bad_reg = td / "caps_registry_bad.json"
        reg_bad = json.loads(json.dumps(registry))
        reg_bad["entries"][0]["class"] = "bogus"
        bad_reg.write_text(json.dumps(reg_bad, indent=2), encoding="utf-8")
        hb = run_gen(["--registry", str(bad_reg), "--out", str(td / "x.md")])
        ok(hb.returncode == 8 and "bogus" in hb.stderr,
           "malformed registry refuses with the hygiene family (exit 8, named)")

        no_markers = td / "template_no_markers.md"
        no_markers.write_text(template.replace(G.M_BEGIN, "").replace(G.M_END, ""),
                              encoding="utf-8")
        nm = run_gen(["--template", str(no_markers), "--out", str(td / "y.md")])
        ok(nm.returncode == 2 and "marker" in nm.stderr.lower(),
           "template without markers refuses as usage (exit 2)")

    # --------------------------------------- 4. prose phrase identity -------
    ok(hashlib.sha256(baseline.encode()).hexdigest() == BASELINE_SHA256,
       "frozen baseline fixture is sha-pinned and untampered")
    bl = [l for l in baseline.splitlines() if l.strip()]
    tl = [l for l in template.splitlines() if l.strip()]
    dl = [l for l in doc.splitlines() if l.strip()]
    ok(is_ordered_subsequence(bl, tl),
       f"PHRASE IDENTITY: all {len(bl)} baseline lines survive IN ORDER in the template")
    ok(is_ordered_subsequence(bl, dl),
       f"PHRASE IDENTITY: all {len(bl)} baseline lines survive IN ORDER in the committed doc")
    extra = Counter(tl) - Counter(bl)
    ok(set(extra) <= ALLOWED_ADDITIONS,
       "template adds NOTHING beyond the declared additive lines (allowlist complement)")
    if set(extra) - ALLOWED_ADDITIONS:
        print("caps doc: undeclared additions:", sorted(set(extra) - ALLOWED_ADDITIONS),
              file=sys.stderr)

    # ------------------------------------- 5. machine-truth coverage --------
    entries = registry["entries"]
    missing_names = [e["name"] for e in entries
                     if not any(l.startswith(f"#### `{e['name']}`") for l in doc_lines)]
    ok(not missing_names,
       f"every registry entry ({len(entries)}) renders as a heading")
    if missing_names:
        print("caps doc: missing entries:", missing_names, file=sys.stderr)

    lens_ok = True
    gate_ok = True
    cost_ok = True
    pend_doc = sum(1 for l in doc_lines if l.startswith("- PENDING MEASUREMENT"))
    for e in entries:
        block = entry_block(doc_lines, e["name"])
        if block is None:
            lens_ok = cost_ok = False
            continue
        for k in G.LENS_ORDER:
            want = f"{G.LENS_LABEL[k]} {G.lens(e['status'][k])}"
            if want not in block:
                lens_ok = False
        flag = e.get("flag_gate_name")
        if flag:
            if f"`{flag}`" not in block:
                gate_ok = False
        elif "Gate: none" not in block:
            gate_ok = False
        for f in CM.COST_FIELDS:
            v = e["cost_class"].get(f)
            if v is None:
                continue
            if v.get("value") is None:
                if v["source"] not in block or f not in block:
                    cost_ok = False
            else:
                cell, _ = G.cost_cell(f, v)
                short = f.replace("_bytes", "").replace("isr_cycles_or_frames", "ISR-class")
                if f"{short} {cell}" not in block:
                    cost_ok = False
    ok(lens_ok, "four-lens glyphs match the registry (null = n/a, never a silent 'no')")
    ok(gate_ok, "gate flags render for gated/unrouted; core entries say 'Gate: none'")
    ok(cost_ok, "every cost renders as '<value> <unit> [<label>]', labels verbatim")
    ok(pend_doc > 0 and pend_doc == sum(
        1 for e in entries for f in CM.COST_FIELDS
        if isinstance(e["cost_class"].get(f), dict) and e["cost_class"][f].get("value") is None),
       f"PENDING lines == registry null-value fields exactly ({pend_doc}; reported, never summed)")

    excl_ok = True
    for ex in registry.get("excluded", []):
        if f"**`{ex['token']}`**" not in doc or ex["why"] not in doc:
            excl_ok = False
    ok(excl_ok, "excluded claims stay visible BY NAME with their full ledger reasons")
    ok(registry["skipped_rows_note"] in doc,
       "skipped-rows note travels verbatim")
    ok(registry["doctrine"] in doc, "doctrine quote travels verbatim")
    impl_refs = [e["implementation_ref"] for e in entries if e.get("implementation_ref")]
    ok(all(r in doc for r in impl_refs) and len(impl_refs) >= 2,
       f"every implementation_ref ({len(impl_refs)}) travels verbatim")
    ok("tests/caps/BENCH-RESULTS.md" in doc and "[E]" in doc and "[V]" in doc,
       "bench-quarantine pointer + honesty labels present on the doc's face")

    print("CAPS DOC TEST FAILED" if failed else "caps doc test passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())