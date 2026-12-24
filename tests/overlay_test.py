#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""overlay_test.py -- Capability Hub PR-3 host suite: the overlay-aware gates.

Wired into tests/run_tests.sh right after the PR-2 suites. Proves, off target
and deterministically (no JieLi toolchain needed -- the DEVICE leg lives in
tests/caps/overlay_device_proof.py, honestly labelled and run separately):

  1. VOCABULARY ALIGNMENT: overlay names follow the SAME open kebab-case
     regex as capability tokens / SubFM-1 app ids (literal-copy drift guard,
     as in cap_manifest.py).
  2. RESOLVER HYGIENE MATRIX: every refusal class of tools/overlay_manifest.py
     fires with its OWN exit code (family 2/3/4/5/8) on synthetic profiles --
     usage, malformed (vocab/JSON/identifier), unknown (+close-match hints),
     duplicate, schema hygiene (strict keys, engine-slot lock, audit fields).
  3. COMMITTED FIXTURE INTEGRITY: firmware/overlays/slot-fixture/ loads; its
     audited residency list EQUALS, statically, the union of the fixture
     engine's AG_RESIDENT marks + the platform-spine pair every build inherits
     through platform.c -> audio_guarantee.h (the static twin of the device
     proof). The STOCK list is asserted UNCHANGED (16 functions, spine pair
     present) -- PR-3 adds beside it, never replaces.
  4. REPORT SHAPES: declared/none report lines carry name, source, count and
     the STOCK-posture witness (anti-false-green: the default note states the
     stock contract is in force).
  5. DECLARATION PRECEDENCE & SINGULARITY (tools/build.py::overlay_declared):
     --overlay > $FM1_OVERLAY > overlay.declare > none; winner-takes-all with
     disagreement notes; two names in one source refuse (2); repeats refuse
     (5) -- the cap_declared_tokens pattern, proven leg by leg.
  6. GATE-LOGIC INVARIANCE (tools/build.py::residency_check): the SAME logic
     judges an overlay list as a stock list -- positive N/N, dropped member
     (unlisted mark), ghost member (did NOT land), carve over cap, XIP call
     from resident code; the list LABEL plumbs into messages and the DEFAULT
     label reproduces the pre-PR-3 message text byte-for-byte.
  7. CLI DETERMINISM: --resolve --json is byte-stable across runs;
     --self-check/--list exit 0; bare invocation is a usage refusal (2).

Run: python3 tests/overlay_test.py   (exit 0 = pass; deterministic stdout)
"""
import io
import json
import os
import re
import contextlib
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import cap_manifest  # noqa: E402
import overlay_manifest as om  # noqa: E402
import build as B  # noqa: E402   (tools/ on sys.path above; module import is side-effect free)

failed = 0


def ok(cond, msg):
    global failed
    print(f"overlay pr3: {msg:<92s} {'ok' if cond else 'FAIL'}")
    if not cond:
        failed += 1


# --------------------------------------------------------------------------
# 1. vocabulary alignment (drift guard between the three literal copies)
# --------------------------------------------------------------------------
ok(om.NAME_RE.pattern == cap_manifest.FEATURE_RE.pattern,
   "vocab: overlay NAME_RE == cap FEATURE_RE (open lowercase kebab-case, one literal family)")
ok(bool(om.NAME_RE.match("subtest")) and bool(om.NAME_RE.match("twoop"))
   and bool(om.NAME_RE.match("x-wave-2")),
   "vocab: SubFM-1-style app ids (subtest/twoop/x-wave-2) drop straight in")
ok(not om.NAME_RE.match("Slot_Fixture") and not om.NAME_RE.match("Two Op")
   and not om.NAME_RE.match("-leading"),
   "vocab: uppercase / space / leading-dash names violate it")

# --------------------------------------------------------------------------
# 2. resolver hygiene matrix (synthetic profiles; every class, own code)
# --------------------------------------------------------------------------
GOOD = {"schema": 1, "name": None, "title": "synthetic test profile",
          "engine_slot": "firmware/src/dinghy.c", "status": "candidate",
          "audit_ref": "tests/overlay_test.py synthetic matrix", "date_audited": "2026-12-24"}
GOOD_LIST = "# comment line\nalpha_fn\nbeta_fn\n"


def mk(root, name, prof=None, listing=GOOD_LIST, write_list=True):
    d = root / name
    d.mkdir(parents=True, exist_ok=True)
    p = dict(GOOD)
    p["name"] = name
    if prof is not None:
        p.update(prof)
    (d / "profile.json").write_text(json.dumps(p))
    if write_list:
        (d / "residency.list").write_text(listing)
    return d


def expect(code, fn, contains=None):
    try:
        fn()
    except om.Refusal as r:
        good = r.code == code and (contains is None or contains in r.message)
        ok(good, f"matrix: {contains or ('exit ' + str(code)):.<40s} -> exit {r.code} "
                 f"{'(expected)' if good else '(EXPECTED %d, got %d)' % (code, r.code)}: "
                 f"{r.message[:80]}")
        return
    except Exception as e:  # wrong exception type is itself a finding
        ok(False, f"matrix: raised {type(e).__name__} instead of Refusal: {e}")
        return
    ok(False, f"matrix: NO refusal raised (expected exit {code}: {contains or ''})")


with tempfile.TemporaryDirectory() as td:
    root = Path(td) / "overlays"
    root.mkdir()
    # happy paths
    mk(root, "alpha")
    prof = om.load_profile("alpha", root)
    ok(prof["residency"] == ["alpha_fn", "beta_fn"] and prof["status"] == "candidate",
       "matrix: valid profile loads; comments/blanks ignored; order preserved")
    mk(root, "emptylist", listing="# nothing here\n\n")
    expect(om.EXIT_HYGIENE, lambda: om.load_profile("emptylist", root), "ZERO functions")
    mk(root, "badident", listing="alpha_fn\nbad-name!\n")
    expect(om.EXIT_MALFORMED, lambda: om.load_profile("badident", root), "not a C identifier")
    mk(root, "dupfn", listing="alpha_fn\nalpha_fn\n")
    expect(om.EXIT_DUPLICATE, lambda: om.load_profile("dupfn", root), "listed twice")
    # profile.json failures
    d = mk(root, "nojson", write_list=False)
    (d / "profile.json").unlink()
    expect(om.EXIT_USAGE, lambda: om.load_profile("nojson", root), "profile.json is missing")
    (d / "profile.json").write_text("{not json")
    expect(om.EXIT_MALFORMED, lambda: om.load_profile("nojson", root), "not valid JSON")
    (d / "profile.json").write_text("[1,2]")
    expect(om.EXIT_MALFORMED, lambda: om.load_profile("nojson", root), "JSON object")
    (d / "profile.json").write_text(json.dumps({**GOOD, "name": "alpha", "smuggled": 1}))
    expect(om.EXIT_HYGIENE, lambda: om.load_profile("nojson", root), "unknown key")
    p2 = {k: v for k, v in GOOD.items() if k != "audit_ref"}
    (d / "profile.json").write_text(json.dumps({**p2, "name": "nojson"}))
    expect(om.EXIT_HYGIENE, lambda: om.load_profile("nojson", root), "missing required key")
    for bad, why in (({"schema": 2}, "schema must be 1"),
                     ({"schema": True}, "schema must be 1"),
                     ({"status": "shipping"}, "one of"),
                     ({"date_audited": "24-12-2026"}, "YYYY-MM-DD"),
                     ({"engine_slot": "firmware/src/other.c"}, "engine slot only"),
                     ({"title": "  "}, "non-empty"),
                     ({"audit_ref": ""}, "non-empty"),
                     ({"notes": 7}, "notes must be a string")):
        mk(root, "variant", prof=bad)
        expect(om.EXIT_HYGIENE, lambda: om.load_profile("variant", root), why)
    # profile name != directory name -> hygiene refusal BEFORE any content check
    mm = mk(root, "mismatched")
    (mm / "profile.json").write_text(json.dumps({**GOOD, "name": "other-name"}))
    expect(om.EXIT_HYGIENE, lambda: om.load_profile("mismatched", root), "!= directory")
    # a name that violates the vocabulary refuses as MALFORMED (3): validate_name
    # runs on the DECLARED name first, so the directory itself carries the bad vocab
    vb = root / "Bad_Vocab"
    vb.mkdir()
    (vb / "profile.json").write_text(json.dumps({**GOOD, "name": "Bad_Vocab"}))
    (vb / "residency.list").write_text(GOOD_LIST)
    expect(om.EXIT_MALFORMED, lambda: om.load_profile("Bad_Vocab", root), "kebab-case")
    # unknown names + hints + missing root
    mk(root, "slot-fixture-like")
    expect(om.EXIT_UNKNOWN, lambda: om.load_profile("nope", root), "unknown overlay")
    expect(om.EXIT_UNKNOWN, lambda: om.load_profile("slot-fixture-lik", root),
           "did you mean: slot-fixture-like")
    expect(om.EXIT_USAGE, lambda: om.load_profile("alpha", Path(td) / "nonexistent-root"),
           "profile root not found")

# --------------------------------------------------------------------------
# 3. committed fixture integrity + stock-list invariance
# --------------------------------------------------------------------------
fp = om.load_profile("slot-fixture")          # default root = repo firmware/overlays
ok(fp["status"] == "fixture" and fp["schema"] == 1,
   "fixture: loads from the committed store; status 'fixture'; schema 1")
ok(bool(fp["audit_ref"].strip()) and re.match(om.DATE_RE, fp["date_audited"]),
   "fixture: carries audit_ref + YYYY-MM-DD attestation (verification-debt culture)")
engine_src = (ROOT / "tests" / "caps" / "overlay_fixture" / "engine_slot_fixture.c").read_text()
spine_src = (ROOT / "firmware" / "src" / "audio_guarantee.h").read_text()
mark_re = re.compile(r"AG_RESIDENT\s+static\s+\w+\s+(\w+)\s*\(")
engine_marks = set(mark_re.findall(engine_src))
spine_marks = set(mark_re.findall(spine_src))
ok(engine_marks == {"fx_tri", "fx_render"},
   f"fixture: engine's AG_RESIDENT marks extracted statically {sorted(engine_marks)}")
ok(spine_marks == {"ag_shed_take", "ag_kill_fade_step"},
   f"fixture: platform-spine marks extracted statically {sorted(spine_marks)}")
ok(set(fp["residency"]) == engine_marks | spine_marks,
   "fixture: audited list == engine marks UNION spine pair (static twin of the device proof)")
stock = (ROOT / "firmware" / "audio_residency.list").read_text()
stock_names = [ln.split("#", 1)[0].strip() for ln in stock.splitlines()
               if ln.split("#", 1)[0].strip()]
ok(len(stock_names) == 16 and stock_names[0] == "app_audio"
   and {"ag_shed_take", "ag_kill_fade_step"} <= set(stock_names),
   "stock: firmware/audio_residency.list UNCHANGED -- 16 functions, spine pair present "
   "(PR-3 adds beside it, never replaces)")

# --------------------------------------------------------------------------
# 3b. GO-B gliser profile store integrity (paired SubFM-1 apps/gliser wave).
#     Hermetic half of the attestation: schema/status/vocabulary, parse rules,
#     and SUPERSET structure against what THIS tree can witness statically --
#     kit_clock.h's six marks UNION the platform-spine pair. The engine-side
#     nine marks (app_audio + eight gl_*) are witnessed by the DEVICE proof
#     (tests/caps/overlay_gliser_proof.py L1: placed set == list exactly, on a
#     real pi32v2 build of the paired engine); the expected set is pinned here
#     so a rename on either side drifts loudly at review time, not silently.
# --------------------------------------------------------------------------
gp = om.load_profile("gliser")
ok(gp["status"] == "candidate" and gp["schema"] == 1 and gp["name"] == "gliser",
   "gliser: loads from the committed store; status 'candidate'; schema 1; name == dir")
ok(bool(gp["audit_ref"].strip()) and re.match(om.DATE_RE, gp["date_audited"]),
   "gliser: carries audit_ref + YYYY-MM-DD attestation (verification-debt culture)")
kit_src = (ROOT / "firmware" / "src" / "kit_clock.h").read_text()
kit_marks = set(mark_re.findall(kit_src))
ok(kit_marks == {"clk_clamp", "clock_quarter", "clk_measure", "clk_latch",
                 "clk_block", "clock_audio"},
   f"gliser: kit_clock marks extracted statically {sorted(kit_marks)}")
GLISER_ENGINE_MARKS = {"app_audio", "gl_slew", "gl_osc", "gl_shift_note", "gl_voice_off",
                       "gl_voice_on", "gl_render", "gl_pub", "gl_tick"}
ok(set(gp["residency"]) == GLISER_ENGINE_MARKS | kit_marks | spine_marks,
   "gliser: audited list == engine marks UNION kit_clock marks UNION spine pair "
   f"({len(gp['residency'])} names; static twin of the device-proof extraction)")
ok(gp["residency"][0] == "app_audio",
   "gliser: house convention -- the ISR entry app_audio leads the list (as stock)")
ok(all(re.match(om.IDENT_RE, n) for n in gp["residency"]),
   "gliser: every residency name is a valid C identifier (parse rules identical to stock)")
gp_tool = str(ROOT / "tools" / "overlay_manifest.py")
gp_env = {k: v for k, v in os.environ.items() if k not in ("PYTHONPATH", "VIRTUAL_ENV")}
r = subprocess.run([sys.executable, gp_tool, "--resolve", "gliser"], capture_output=True,
                   text=True, env=gp_env, cwd=str(ROOT))
ok(r.returncode == 0 and "gliser declared" in r.stdout and "17 function(s)" in r.stdout,
   "cli: --resolve gliser reports the profile + 17-function contract")

# --------------------------------------------------------------------------
# 4. report shapes
# --------------------------------------------------------------------------
rl = om.report_lines(fp, "$FM1_OVERLAY")
ok(any("slot-fixture declared ($FM1_OVERLAY)" in l for l in rl)
   and any("4 function(s)" in l for l in rl) and any("fx_tri" in l for l in rl),
   "report: declared lines carry name + source channel + count + membership")
nl = om.none_report_lines(16)
ok(len(nl) == 1 and "STOCK engine posture" in nl[0] and "16 function(s)" in nl[0],
   "report: none-declared note is ONE line witnessing the STOCK contract in force")

# --------------------------------------------------------------------------
# 5. declaration precedence & singularity (build.py::overlay_declared)
# --------------------------------------------------------------------------
class A:
    overlay = None


saved_env = os.environ.pop("FM1_OVERLAY", None)
declare = ROOT / "overlay.declare"
had_declare = declare.exists()
try:
    name, src = B.overlay_declared(A())
    ok(name is None and src == "(none)", "precedence: nothing declared -> (None, '(none)') stock")
    os.environ["FM1_OVERLAY"] = "env-one"
    name, src = B.overlay_declared(A())
    ok(name == "env-one" and src == "$FM1_OVERLAY", "precedence: $FM1_OVERLAY honored")
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        name, src = B.overlay_declared(type("Acli", (), {"overlay": "cli-one"})())
    ok(name == "cli-one" and src == "--overlay" and "env-one" in buf.getvalue()
       and "not used" in buf.getvalue(),
       "precedence: --overlay wins over env; disagreement reported as a note (visible, not fatal)")
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        name, src = B.overlay_declared(type("Acli", (), {"overlay": "env-one"})())
    ok(name == "env-one" and buf.getvalue() == "",
       "precedence: same name across sources -> winner, silence (no spurious note)")
    declare.write_text("# lab-local\nfile-one\n")
    os.environ.pop("FM1_OVERLAY", None)
    name, src = B.overlay_declared(A())
    ok(name == "file-one" and src == "overlay.declare",
       "precedence: overlay.declare read (# comments ignored)")
    declare.write_text("file-one\nfile-two\n")
    expect_exit = None
    try:
        with contextlib.redirect_stderr(io.StringIO()) as err:
            B.overlay_declared(A())
    except SystemExit as e:
        expect_exit = e.code
    ok(expect_exit == om.EXIT_USAGE,
       f"precedence: two names in ONE source refuse (exit 2, got {expect_exit})")
    declare.write_text("file-one file-one\n")
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            B.overlay_declared(A())
        dup_exit = None
    except SystemExit as e:
        dup_exit = e.code
    ok(dup_exit == om.EXIT_DUPLICATE,
       f"precedence: repeated name refuses (exit 5, got {dup_exit}) -- never de-duplicated")
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            B.overlay_declared(type("Acli", (), {"overlay": "a,b"})())
        multi_exit = None
    except SystemExit as e:
        multi_exit = e.code
    ok(multi_exit == om.EXIT_USAGE,
       f"precedence: comma-separated pair in --overlay refuses (exit 2, got {multi_exit})")
finally:
    if saved_env is not None:
        os.environ["FM1_OVERLAY"] = saved_env
    else:
        os.environ.pop("FM1_OVERLAY", None)
    if not had_declare and declare.exists():
        declare.unlink()

# --------------------------------------------------------------------------
# 6. gate-logic invariance (residency_check judges ANY list the same way)
# --------------------------------------------------------------------------
SYMS = """\
01c04000 g F .text 00000010 _at_start
01c04010 g F .text 00000020 alpha_fn
01c04040 g F .text 00000020 beta_fn
01c04800 g F .text 00000010 _at_end
01c04900 g F .text 00000020 outside_fn
"""
errors, notes = B.residency_check(SYMS, "", ["alpha_fn", "beta_fn"])
ok(not errors and any("2/2 listed functions resident" in n for n in notes),
   "gate: positive N/N under an overlay-shaped list (logic unchanged)")
errors, _ = B.residency_check(SYMS, "", ["alpha_fn"],
                              list_label="firmware/overlays/x/residency.list")
ok(len(errors) == 1 and "beta_fn" in errors[0]
   and "firmware/overlays/x/residency.list" in errors[0],
   "gate: dropped member -> unlisted-mark refusal naming offender + THE LABEL")
errors, _ = B.residency_check(SYMS, "", ["alpha_fn", "beta_fn", "ghost_fn"])
ok(len(errors) == 1 and "ghost_fn" in errors[0] and "did NOT land in .audio_text" in errors[0],
   "gate: ghost member -> missing-placement refusal naming the offender")
BIG = (SYMS.replace("01c04800", "01c14800")      # carve = 0x10800 > 32 KiB
       .replace("01c04900", "01c24900"))        # keep outside_fn OUTSIDE the widened range
errors, _ = B.residency_check(BIG, "", ["alpha_fn", "beta_fn"])
ok(len(errors) == 1 and "over the owner-approved cap" in errors[0],
   "gate: carve over the 32 KiB cap still refuses (Q1=(a) travels to overlays)")
AT_DIS = "  1c04010: 00 20 40 10 \tjal <flash_driver: 02004567>\n"
errors, _ = B.residency_check(SYMS, AT_DIS, ["alpha_fn", "beta_fn"])
ok(len(errors) == 1 and "calls into XIP" in errors[0],
   "gate: resident->XIP call still refused (melodee-style rejection travels)")
AT_ROM = "  1c04010: 00 20 40 10 \tcall <rom_helper: ffc00010>\n"
errors, _ = B.residency_check(SYMS, AT_ROM, ["alpha_fn", "beta_fn"])
ok(len(errors) == 1 and "calls into ROM" in errors[0],
   "gate: resident->ROM call still refused")
errors, _ = B.residency_check(SYMS, "", ["alpha_fn"])
ok(errors and errors[0].startswith("residency: 1 AG_RESIDENT-marked symbol(s) are NOT in "
                                     "audio_residency.list (set equality required): beta_fn"),
   "gate: DEFAULT label reproduces the pre-PR-3 message text byte-for-byte (stock unchanged)")

# --------------------------------------------------------------------------
# 7. CLI determinism & exit codes
# --------------------------------------------------------------------------
env = {k: v for k, v in os.environ.items()
       if k not in ("PYTHONPATH", "VIRTUAL_ENV", "FM1_CAPS", "FM1_OVERLAY")}
tool = str(ROOT / "tools" / "overlay_manifest.py")
runs = [subprocess.run([sys.executable, tool, "--resolve", "slot-fixture", "--json"],
                       capture_output=True, text=True, env=env, cwd=str(ROOT))
        for _ in range(2)]
ok(runs[0].returncode == runs[1].returncode == 0 and runs[0].stdout == runs[1].stdout,
   "cli: --resolve --json byte-stable across runs, exit 0")
parsed = json.loads(runs[0].stdout)
ok(parsed["name"] == "slot-fixture" and parsed["residency"] == fp["residency"],
   "cli: --json carries the resolved profile (sort_keys, machine-readable)")
r = subprocess.run([sys.executable, tool, "--self-check"], capture_output=True, text=True,
                   env=env, cwd=str(ROOT))
ok(r.returncode == 0 and "self-check OK" in r.stdout, "cli: --self-check exits 0 on the store")
r = subprocess.run([sys.executable, tool, "--list"], capture_output=True, text=True,
                   env=env, cwd=str(ROOT))
ok(r.returncode == 0 and "slot-fixture" in r.stdout, "cli: --list names the committed fixture")
r = subprocess.run([sys.executable, tool], capture_output=True, text=True, env=env, cwd=str(ROOT))
ok(r.returncode == om.EXIT_USAGE, "cli: bare invocation is a usage refusal (exit 2)")

print("OVERLAY PR3 TEST FAILED" if failed else "overlay pr3 test passed")
sys.exit(1 if failed else 0)
