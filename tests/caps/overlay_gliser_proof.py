#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""overlay_gliser_proof.py -- GO-B DEVICE proof for the gliser overlay profile.

Mirrors tests/caps/overlay_device_proof.py's workspace procedure EXACTLY --
copytree the subcore tree (ignoring .git/build/__pycache__), lay the GLISER
engine onto firmware/src/dinghy.c (THE engine-slot replacement step, the same
step SubFM-1's tools/build_app.py performs), then run build.sh inside the
workspace. Overlay identity travels as $FM1_OVERLAY=gliser through the copied
environment: the builder relay needs NO new plumbing.

The engine source lives in the PAIRED repo (SubFM-1 apps/gliser/src/app.c --
one C file, single source of truth). Point at it with:
    GLISER_ENGINE=/path/to/apps/gliser/src/app.c python3 tests/caps/overlay_gliser_proof.py
(default: the sibling checkout ../poc-subfm/apps/gliser/src/app.c)

Legs (each prints PASS/FAIL + verbatim witness lines; exit 1 on any FAIL):

  SETUP  workspace copy + engine-slot overlay laid down
  L1     POSITIVE: FM1_OVERLAY=gliser build -> rc 0 with the gate witnesses:
         overlay declared note, "residency: 17/17 listed functions resident",
         canary stand-down for the DECLARED overlay, measured budget lines
         still speaking, package produced -- AND the AUDIT EXTRACTION: the
         placed set parsed from the linked image (objdump -t, symbols inside
         [_at_start,_at_end)) must EQUAL firmware/overlays/gliser/residency.list
         exactly (that equality IS the attestation).
  L2     TAMPER-DROP: remove gl_render from the workspace profile's
         residency.list -> rc 6 MISMATCH, offender named (the committed list
         is load-bearing, not decorative).
  L7     DEFAULT-IN-HARNESS: restore the STOCK engine, declare nothing ->
         rc 0, STOCK 'none declared' notes, the canary RUNS (geometry
         stable), the rebuilt stock image sha256 equals the frozen fm1 golden
         (2450bde7...e1f5) -- the default posture is byte-identical INSIDE
         the same harness that ran the overlay legs (additive-only law).

HONEST LABELLING: this proves the GATES end-to-end on a real pi32v2 device
build of the GO-B engine; musical completeness is proven on the host side by
SubFM-1's apps/gliser probe (determinism double-run + coupled-advance table).
Runtime: three device builds.

Usage: python3 tests/caps/overlay_gliser_proof.py   (from anywhere)
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE_DEFAULT = ROOT.parent / "poc-subfm" / "apps" / "gliser" / "src" / "app.c"
ENGINE = Path(os.environ.get("GLISER_ENGINE", ENGINE_DEFAULT))
PROFILE = ROOT / "firmware" / "overlays" / "gliser"
STOCK_DINGHY = ROOT / "firmware" / "src" / "dinghy.c"
# Frozen fm1 golden from the PRE-capture chain (verified against the mission's
# golden list before any edit; see the paired PR body parity table).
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
                       capture_output=True, text=True, timeout=1500)
    out = r.stdout + r.stderr
    print(f"---- build[{tag}] exit {r.returncode} ----")
    for ln in out.splitlines():
        if ln.strip():
            print(f"  | {ln}")
    print(f"---- end build[{tag}] ----")
    return r.returncode, out


def placed_set(ws):
    """The AUDIT EXTRACTION: every symbol the linker placed inside .audio_text,
    parsed from the linked image with the SAME tolerant range logic as
    tools/build.py::residency_check (membership decided by ADDRESS RANGE)."""
    elf = ws / "build" / "dinghy.elf"
    tc = Path(build_env()["JIELI_TOOLCHAIN"])
    objdump = next(tc.rglob("common/bin/objdump"), None)
    if objdump is None:
        return None
    syms = subprocess.run([str(objdump), "-t", str(elf)],
                          capture_output=True, text=True).stdout
    hexre = re.compile(r"^[0-9a-f]+$")
    idre = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")

    def symaddr(name):
        m = re.search(r"^([0-9a-f]+)\s+\w\s+\S+\s+\S+\s+" + re.escape(name) + r"$", syms, re.M)
        if not m:
            m = re.search(r"^([0-9a-f]+) .*[\t ]" + re.escape(name) + r"$", syms, re.M)
        return int(m.group(1), 16) if m else None

    at_start, at_end = symaddr("_at_start"), symaddr("_at_end")
    placed = set()
    if at_start is not None and at_end is not None and at_end > at_start:
        for ln in syms.splitlines():
            parts = ln.split()
            if len(parts) < 4 or not hexre.match(parts[0]):
                continue
            nm = parts[-1]
            if not idre.match(nm) or nm.startswith("_"):
                continue
            a = int(parts[0], 16)
            if at_start <= a < at_end:
                placed.add(nm)
    return placed


def list_names(profile_dir):
    names = []
    for ln in (profile_dir / "residency.list").read_text().splitlines():
        ln = ln.split("#")[0].strip()
        if ln:
            names.append(ln)
    return names


def main():
    if not ENGINE.is_file():
        print(f"proof: engine source missing ({ENGINE}) -- set GLISER_ENGINE", file=sys.stderr)
        return 2
    if not PROFILE.is_dir():
        print("proof: profile directory missing -- aborting", file=sys.stderr)
        return 2
    ws = Path(tempfile.mkdtemp(prefix="fm1-gliser-proof-"))
    try:
        # ---- SETUP: mirror build_app.py's workspace procedure -------------
        shutil.copytree(ROOT, ws, dirs_exist_ok=True, ignore=shutil.ignore_patterns(
            ".git", "build", "__pycache__", "*.pyc", ".venv", "node_modules"))
        shutil.copyfile(ENGINE, ws / "firmware" / "src" / "dinghy.c")   # THE overlay step
        for stray in ("caps.declare", "overlay.declare"):
            (ws / stray).unlink(missing_ok=True)
        ok((ws / "firmware" / "src" / "dinghy.c").read_bytes() == ENGINE.read_bytes(),
           "setup: GLISER engine laid onto firmware/src/dinghy.c (build_app.py step)")
        pristine_list = (PROFILE / "residency.list").read_text()
        committed = sorted(list_names(PROFILE))
        ok(len(committed) == 17 and "app_audio" in committed
           and "ag_shed_take" in committed and "ag_kill_fade_step" in committed,
           f"setup: committed residency.list parses ({len(committed)} names, spine pair present)")

        # ---- L1 POSITIVE ---------------------------------------------------
        rc, out = run_build(ws, {"FM1_OVERLAY": "gliser"}, tag="L1-positive")
        ok(rc == 0, "L1: declared-overlay device build exits 0 (gates unlocked)")
        ok("overlay: gliser declared ($FM1_OVERLAY)" in out,
           "L1: overlay declared note names profile + source channel")
        ok("residency: 17/17 listed functions resident in .audio_text" in out,
           "L1: residency gate judged the OVERLAY list 17/17 (unchanged logic)")
        ok("stood down for declared overlay 'gliser'" in out,
           "L1: layout canary stood down FOR THE DECLARED OVERLAY (announced)")
        ok("image " in out and " RAM " in out and " pool " in out,
           "L1: measured budget lines still speak under the overlay (feed, A6)")
        ok("caps: none declared" in out,
           "L1: caps channel orthogonal -- its 'none declared' note unchanged")
        ok(" FAIL " not in out, "L1: zero FAIL lines")
        ok((ws / "build" / "dinghy.fwsc").is_file(), "L1: package produced")
        placed = placed_set(ws)
        if placed is None:
            ok(False, "L1: placed-set extraction (objdump found?)")
        else:
            ok(sorted(placed) == committed,
               "L1: AUDIT EXTRACTION -- placed set == residency.list exactly "
               f"({len(placed)} placed vs {len(committed)} listed)")
            if sorted(placed) != committed:
                print("  placed-but-unlisted:", sorted(set(placed) - set(committed)))
                print("  listed-but-not-placed:", sorted(set(committed) - set(placed)))

        # ---- L2 TAMPER-DROP -------------------------------------------------
        tl = ws / "firmware" / "overlays" / "gliser" / "residency.list"
        tl.write_text("\n".join(ln for ln in pristine_list.splitlines()
                                if ln.strip() != "gl_render") + "\n")
        shutil.rmtree(ws / "build", ignore_errors=True)
        rc, out = run_build(ws, {"FM1_OVERLAY": "gliser"}, tag="L2-tamper-drop")
        ok(rc == 6, f"L2: wrong residency list vs declared app -> MISMATCH exit 6 (got {rc})")
        ok("gl_render" in out and "NOT in firmware/overlays/gliser/residency.list" in out,
           "L2: offender gl_render named in the unlisted-mark FAIL line")

        # ---- L7 DEFAULT-IN-HARNESS ------------------------------------------
        shutil.copyfile(STOCK_DINGHY, ws / "firmware" / "src" / "dinghy.c")  # restore stock engine
        tl.write_text(pristine_list)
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

    print("GLISER DEVICE PROOF FAILED" if failed else "gliser device proof passed "
          f"(all legs; workspace cleaned)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
