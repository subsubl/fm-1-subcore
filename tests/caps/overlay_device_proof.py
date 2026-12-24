#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""overlay_device_proof.py -- hub PR-3 DEVICE proof (acceptance A2 + A3).

Mirrors SubFM-1 tools/build_app.py's workspace procedure EXACTLY -- copytree
the subcore tree (ignoring .git/build/__pycache__), lay the overlay engine
onto firmware/src/dinghy.c (THE engine-slot replacement step), then run
build.sh inside the workspace. Overlay identity travels as $FM1_OVERLAY
through the copied environment: the builder relay needs NO new plumbing,
which is the point of the proof.

Legs (each prints PASS/FAIL + verbatim witness lines; exit 1 on any FAIL):

  SETUP  workspace copy + engine-slot overlay laid down
  L1     POSITIVE CONTROL (A3): FM1_OVERLAY=slot-fixture build -> rc 0 with
         the gate witnesses: overlay declared note, "residency: 4/4 listed
         functions resident", canary stand-down line for the declared
         overlay, and the MEASURED budget lines still speaking (feed
         discipline A6: new accounting FEEDS alongside, never replaces)
  L2     TAMPER-DROP (A2): remove fx_render from the workspace profile's
         residency.list (wrong list vs declared app) -> rc 6 MISMATCH,
         offender named in the FAIL lines
  L3     TAMPER-GHOST (A2): add a bogus fx_ghost -> rc 6, "did NOT land"
  L4     UNKNOWN (A2): FM1_OVERLAY=no-such-overlay -> rc 4, pre-link refusal
  L5     MALFORMED (A2): FM1_OVERLAY=Slot_Fixture -> rc 3 vocabulary refusal
  L6     DUPLICATE (A2): FM1_OVERLAY="slot-fixture slot-fixture" -> rc 5
  L7     DEFAULT-IN-HARNESS: restore the STOCK engine + pristine profile,
         declare nothing -> rc 0, both "none declared" notes, the canary
         RUNS (geometry stable), and the rebuilt stock image sha256 equals
         the frozen fm1 golden (2450bde7...e1f5) -- the default posture is
         byte-identical INSIDE the same harness that ran the overlay legs

HONEST LABELLING: the fixture engine (tests/caps/overlay_fixture/) renders a
fixed quiet tone; this proves the GATES end-to-end on real pi32v2 device
builds, not musical completeness. Production SubFM-1 apps (subtest/x-wave,
twoop) relay through the SAME $FM1_OVERLAY channel -- coordination notes
live in the PR body. Runtime: four device builds + six fast legs.

Usage: python3 tests/caps/overlay_device_proof.py   (from anywhere)
"""
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE = ROOT / "tests" / "caps" / "overlay_fixture" / "engine_slot_fixture.c"
PROFILE = ROOT / "firmware" / "overlays" / "slot-fixture"
STOCK_DINGHY = ROOT / "firmware" / "src" / "dinghy.c"
# Frozen fm1 golden from the PRE-capture chain (verified against the mission's
# golden list before any PR-3 edit; see the PR body parity table).
GOLDEN_FM1_DINGHY = "2450bde772c2082f22ef70ea8f50c041b7a8352d63895ab515a5102ee1f3e1f5"

failed = 0


def ok(cond, msg):
    global failed
    print(f"proof: {msg:<88s} {'PASS' if cond else 'FAIL'}")
    if not cond:
        failed += 1


def build_env(**over):
    env = {k: v for k, v in os.environ.items()
           if k not in ("PYTHONPATH", "VIRTUAL_ENV", "FM1_CAPS", "FM1_OVERLAY")}
    env.setdefault("JIELI_TOOLCHAIN", str(Path.home() / ".jieli" / "toolchain"))
    env.setdefault("AC79_SDK", str(Path.home() / "fw-AC79_AIoT_SDK"))
    env["PYTHON"] = "/usr/bin/python3"
    shim = "/tmp/pyshim"
    if Path(shim, "python3").exists():
        env["PATH"] = shim + os.pathsep + env.get("PATH", "")
    env.update(over)
    return env


def run_build(ws, env_over=None, tag=""):
    """Run sh build.sh inside ws; returns (rc, combined-output)."""
    env = build_env(**(env_over or {}))
    r = subprocess.run(["sh", "build.sh"], cwd=ws, env=env,
                       capture_output=True, text=True, timeout=570)
    out = r.stdout + r.stderr
    print(f"---- build[{tag}] exit {r.returncode} ----")
    for ln in out.splitlines():
        if ln.strip():
            print(f"  | {ln}")
    print(f"---- end build[{tag}] ----")
    return r.returncode, out


def main():
    if not ENGINE.is_file() or not PROFILE.is_dir():
        print("proof: fixture files missing -- aborting", file=sys.stderr)
        return 2
    ws = Path(tempfile.mkdtemp(prefix="fm1-overlay-proof-"))
    try:
        # ---- SETUP: mirror build_app.py's workspace procedure -------------
        shutil.copytree(ROOT, ws, dirs_exist_ok=True, ignore=shutil.ignore_patterns(
            ".git", "build", "__pycache__", "*.pyc", ".venv", "node_modules"))
        shutil.copyfile(ENGINE, ws / "firmware" / "src" / "dinghy.c")   # THE overlay step
        # declaration-file hygiene: a stale lab-local declare file in the origin tree
        # must never leak into a proof leg (both channels are gitignored, but belt+)
        for stray in ("caps.declare", "overlay.declare"):
            (ws / stray).unlink(missing_ok=True)
        ok((ws / "firmware" / "src" / "dinghy.c").read_bytes() == ENGINE.read_bytes(),
           "setup: engine-slot overlay laid onto firmware/src/dinghy.c (build_app.py step)")
        pristine_list = (PROFILE / "residency.list").read_text()

        # ---- L1 POSITIVE CONTROL ------------------------------------------
        rc, out = run_build(ws, {"FM1_OVERLAY": "slot-fixture"}, tag="L1-positive")
        ok(rc == 0, "L1: declared-overlay device build exits 0 (gates unlocked)")
        ok("overlay: slot-fixture declared ($FM1_OVERLAY)" in out,
           "L1: overlay declared note names profile + source channel")
        ok("residency: 4/4 listed functions resident in .audio_text" in out,
           "L1: residency gate judged the OVERLAY list 4/4 (unchanged logic)")
        ok("stood down for declared overlay 'slot-fixture'" in out,
           "L1: layout canary stood down FOR THE DECLARED OVERLAY (announced)")
        ok("image " in out and " RAM " in out and " pool " in out,
           "L1: measured budget lines still speak under the overlay (feed, A6)")
        ok("caps: none declared" in out,
           "L1: caps channel orthogonal -- its 'none declared' note unchanged")
        ok(" FAIL " not in out, "L1: zero FAIL lines")
        ok((ws / "build" / "dinghy.fwsc").is_file(), "L1: package produced")

        # ---- L2 TAMPER-DROP ------------------------------------------------
        tl = ws / "firmware" / "overlays" / "slot-fixture" / "residency.list"
        tl.write_text("\n".join(ln for ln in pristine_list.splitlines()
                                 if ln.strip() != "fx_render") + "\n")
        shutil.rmtree(ws / "build", ignore_errors=True)
        rc, out = run_build(ws, {"FM1_OVERLAY": "slot-fixture"}, tag="L2-tamper-drop")
        ok(rc == 6, f"L2: wrong residency list vs declared app -> MISMATCH exit 6 (got {rc})")
        ok("fx_render" in out and "NOT in firmware/overlays/slot-fixture/residency.list" in out,
           "L2: offender fx_render named in the unlisted-mark FAIL line")
        ok("contradict the linked image" in out,
           "L2: refusal banner names the contradicted declaration")

        # ---- L3 TAMPER-GHOST ------------------------------------------------
        tl.write_text(pristine_list + "fx_ghost\n")
        shutil.rmtree(ws / "build", ignore_errors=True)
        rc, out = run_build(ws, {"FM1_OVERLAY": "slot-fixture"}, tag="L3-tamper-ghost")
        ok(rc == 6, f"L3: bogus listed function -> MISMATCH exit 6 (got {rc})")
        ok("fx_ghost" in out and "did NOT land in .audio_text" in out,
           "L3: ghost offender named in the missing-placement FAIL line")

        # ---- L4/L5/L6 declaration refusals (pre-link, fast) -----------------
        tl.write_text(pristine_list)          # restore pristine before fast legs
        rc, out = run_build(ws, {"FM1_OVERLAY": "no-such-overlay"}, tag="L4-unknown")
        ok(rc == 4, f"L4: unknown overlay name -> exit 4 (got {rc})")
        ok("unknown overlay 'no-such-overlay'" in out, "L4: refusal names the unknown overlay")
        rc, out = run_build(ws, {"FM1_OVERLAY": "Slot_Fixture"}, tag="L5-malformed")
        ok(rc == 3, f"L5: malformed name -> exit 3 (got {rc})")
        ok("violates the lowercase kebab-case" in out, "L5: refusal cites the vocabulary rule")
        rc, out = run_build(ws, {"FM1_OVERLAY": "slot-fixture slot-fixture"}, tag="L6-duplicate")
        ok(rc == 5, f"L6: duplicated declaration -> exit 5 (got {rc})")
        ok("declared twice" in out, "L6: refusal cites the duplicate rule")

        # ---- L7 DEFAULT-IN-HARNESS -----------------------------------------
        shutil.copyfile(STOCK_DINGHY, ws / "firmware" / "src" / "dinghy.c")  # restore stock engine
        (ws / "firmware" / "overlays" / "slot-fixture" / "residency.list").write_text(pristine_list)
        shutil.rmtree(ws / "build", ignore_errors=True)
        rc, out = run_build(ws, tag="L7-default")
        ok(rc == 0, f"L7: undeclared stock build in-harness exits 0 (got {rc})")
        ok("overlay: none declared -- STOCK engine posture" in out,
           "L7: default path prints its STOCK 'none declared' note")
        ok("caps: none declared" in out, "L7: caps 'none declared' note unchanged")
        ok("check_layout_canary: geometry stable" in out,
           "L7: layout canary RUNS on the default path (stock baseline in force)")
        ok("residency: 16/16 listed functions resident" in out,
           "L7: STOCK residency contract enforced 16/16 (not weakened)")
        sha = hashlib.sha256((ws / "build" / "dinghy.bin").read_bytes()).hexdigest()
        ok(sha == GOLDEN_FM1_DINGHY,
           f"L7: rebuilt stock image sha256 == frozen fm1 golden ({sha[:16]}...)")
    finally:
        shutil.rmtree(ws, ignore_errors=True)

    print("OVERLAY DEVICE PROOF FAILED" if failed else "overlay device proof passed "
          f"(all legs; workspace cleaned)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
