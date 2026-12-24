#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""caps_test.py — Capability Hub PR-2 suite: the gates, the vectors, the refs.

Wired into tests/run_tests.sh right after the PR-1 resolver suite. Proves, off
target and deterministically:

  1. ERASURE: with no FM1_CAP_* defined (the DEFAULT golden-image posture), a
     translation unit including caps_hub.h + fm1_caps.h preprocesses to ZERO
     fm1_caps content; with the gates on, the same TU carries the full surface.
     (The byte-level half of this proof is the golden-parity rebuild: default
     images on both boards must stay sha256-identical to the pre-PR-2 baselines.)
  2. VECTOR DETERMINISM: gen_cap_tables.py reruns byte-identical, and every
     committed expectation re-validates against INDEPENDENT references:
       * CRC: a third bitwise estimator written here (poly 0x1021 MSB-first,
         the ZCR three-estimator culture -- references independent, gates never
         loosened) PLUS tools/build.py's loader crc16() (the existing in-repo
         software reference the update path already trusts) must reproduce
         EVERY committed vector exactly, plus the published family check value
         "123456789" -> 0x31C3 (CRC-16/XMODEM). Checksums have no tolerance:
         exact or loud failure.
       * FFT: pow2 complex vectors must satisfy tol >= 2*max|R2-R1| (the
         generation-time band derivation re-checked here), structural vectors
         must carry peak_bin + magnitudes, and the non-pow2 vector must be
         labelled as R1-structural-only (no invented fixref).
  3. SDK TRANSCRIPTION: every FM1_FFT_*_CONFIG literal in caps_hub.h equals the
     SDK's own macro (re-derived by evaluating fftvec_math_drv.h when the
     checkout is present; pinned literals otherwise). Transcription drift is a
     loud failure, never a silent misfire. The 16,262-cycle FFT1024 anchor
     stays vendor-published [V] -- no iron measurement exists yet, so nothing
     here may claim [H].
  4. BUILD WIRING (unit level): cap_declared_tokens precedence
     (--caps > $FM1_CAPS > caps.declare > none), cap_resolve refusing bogus
     tokens with the resolver's OWN exit code, and cap_gate_feed emitting the
     defs-threading proof line + projections only when capabilities are declared.

Run: python3 tests/caps_test.py   (exit 0 = pass; deterministic stdout)
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

failed = 0


def ok(cond, msg):
    global failed
    print(f"caps pr2: {msg:<78s} {'ok' if cond else 'FAIL'}")
    if not cond:
        failed += 1


# --------------------------------------------------------------------------
# 1. erasure proof (preprocessor level, host cc)
# --------------------------------------------------------------------------
ERASURE_TU = r"""
#include "caps_hub.h"
#include "caps_vectors.h"
int erasure_probe(void) { return 0; }
"""

with tempfile.TemporaryDirectory() as td:
    tu = Path(td) / "erasure_tu.c"
    tu.write_text(ERASURE_TU)
    inc = ["-I", str(ROOT / "firmware" / "hal"), "-I", str(ROOT / "firmware" / "src")]

    def preprocess(extra=(), dM=False):
        cmd = ["cc", "-E"] + (["-dM"] if dM else ["-P"]) + [*extra, *inc, str(tu)]
        r = subprocess.run(cmd, capture_output=True, text=True)
        assert r.returncode == 0, r.stderr[-400:]
        return r.stdout

    off = preprocess()
    ok("fm1_caps" not in off and "FM1_FFT_" not in off and "fm1cv_" not in off.lower(),
       "erasure: no-gate TU preprocesses to ZERO caps content (golden posture)")
    # the probe body survives (include chain intact); every caps token is gone
    ok("erasure_probe" in off, "erasure: probe TU itself still compiles (include chain intact)")
    on = preprocess(["-DFM1_CAP_HWFFT", "-DFM1_CAP_CRC"])
    ok("fm1_caps_fft_run" in on and "fm1_caps_crc16" in on,
       "erasure: gates-on TU carries the full hub surface")
    # macro-table reachability via -dM (-P would EXPAND the config words away, so
    # the plain-preprocess route cannot see macro NAMES -- this one can)
    on_defs = preprocess(["-DFM1_CAP_HWFFT", "-DFM1_CAP_CRC"], dM=True)
    off_defs = preprocess(dM=True)
    ok("#define FM1_FFT_COMPLEX_FFT1024_CONFIG" in on_defs
       and "#define FM1_FFT_COMPLEX_FFT1024_CONFIG" not in off_defs,
       "erasure: SDK config tables reachable gates-on only (-dM macro dump)")

# --------------------------------------------------------------------------
# 2. vector determinism + independent reference cross-validation
# --------------------------------------------------------------------------
vec_path = ROOT / "tests" / "caps" / "vectors" / "hub_vectors.json"
before = vec_path.read_bytes()
hdr_path = ROOT / "firmware" / "src" / "caps_vectors.h"
hdr_before = hdr_path.read_bytes()
r = subprocess.run([sys.executable, str(ROOT / "tests" / "caps" / "gen_cap_tables.py")],
                   capture_output=True, text=True,
                   env={k: v for k, v in os.environ.items() if k not in ("PYTHONPATH", "VIRTUAL_ENV")})
ok(r.returncode == 0, f"generator reruns clean ({r.stdout.strip().splitlines()[-1] if r.stdout else r.stderr[-200:]})")
ok(vec_path.read_bytes() == before and hdr_path.read_bytes() == hdr_before,
   "determinism: regeneration is BYTE-IDENTICAL (json + generated header)")

vecs = json.loads(before.decode())


def crc16_bitwise(data: bytes, init: int = 0) -> int:
    """THIRD independent estimator, written fresh here: poly 0x1021, MSB-first,
    init-configurable, no reflection, no final xor (CRC-16/XMODEM family)."""
    c = init & 0xFFFF
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else (c << 1)
            c &= 0xFFFF
    return c


# in-repo software reference: the loader's own crc16 (tools/build.py)
try:
    import importlib.util
    _spec = importlib.util.spec_from_file_location("_build_mod", ROOT / "tools" / "build.py")
    _build = importlib.util.module_from_spec(_spec)
    assert _spec and _spec.loader
    _spec.loader.exec_module(_build)
    repo_crc16 = _build.crc16
except Exception as e:                                    # pragma: no cover
    repo_crc16 = None
    print(f"caps pr2: NOTE tools/build.py not importable for crc16 cross-ref: {e}")

crc_bad = 0
for v in vecs["crc"]:
    if "blocks" in v:
        c = 0
        for blk in v["blocks"]:
            c = crc16_bitwise(bytes(blk), c)
        if c != v["expected_crc16"]:
            crc_bad += 1
        if repo_crc16 and repo_crc16(b"".join(bytes(b) for b in v["blocks"]), 0) != v["expected_crc16"]:
            crc_bad += 1
    else:
        d = bytes(v["data"][:v["len"]])
        if crc16_bitwise(d, v["init"]) != v["expected_crc16"]:
            crc_bad += 1
        if repo_crc16 and repo_crc16(d, v["init"]) != v["expected_crc16"]:
            crc_bad += 1
chk = b"123456789"
ok(crc16_bitwise(chk) == 0x31C3 == (repo_crc16(chk) if repo_crc16 else 0x31C3),
   'published family check: "123456789" -> 0x31C3 (bitwise + repo crc16 agree)')
ok(crc_bad == 0, f"CRC: all {len(vecs['crc'])} committed vectors exact vs TWO independent refs "
                 f"(fresh bitwise estimator + tools/build.py loader crc16)")

fft_ok = True
for v in vecs["fft"]:
    n, kind = v["n"], v["kind"]
    if kind == "complex":
        # band derivation re-check: tol must be >= 2*max|R2-R1| + slack, and the
        # recorded deviation must be consistent with it (never loosened post hoc)
        if v["tolerance_lsb"] < 2 * v["ref_deviation_max"]:
            fft_ok = False
        if len(v["input"]) != 2 * n or len(v["expected_fixref"]) != 2 * n:
            fft_ok = False
    elif kind == "complex_nonpow2":
        if "expected_fixref" in v or len(v["input"]) != 2 * n:
            fft_ok = False          # no invented fixref for non-pow2; layout L1 = 2n words
        if "peak_bin" not in v or not v.get("expected_magnitudes_r1"):
            fft_ok = False
    else:  # real
        if len(v["input"]) != n or "peak_bin" not in v:
            fft_ok = False
ok(fft_ok, f"FFT: {len(vecs['fft'])} committed vectors structurally valid "
           "(pow2 bands coherent, non-pow2 R1-only + labelled, real L2 shapes)")

# --------------------------------------------------------------------------
# 3. SDK transcription + cycle anchor
# --------------------------------------------------------------------------
sdk = os.environ.get("AC79_SDK") or str(Path.home() / "fw-AC79_AIoT_SDK")
drv = Path(sdk) / "apps" / "common" / "jl_math" / "fftvec_math_drv.h"
hub_txt = (ROOT / "firmware" / "src" / "caps_hub.h").read_text()


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def eval_cfg(expr):
    return eval(expr.replace("u ", " ").replace("u<<", "<<"))


hub_cfgs = {m.group(1): eval_cfg(m.group(2))
            for m in re.finditer(r"#define\s+(FM1_FFT_(?:COMPLEX|REAL)_(?:I)?FFT\d+_CONFIG)\s+([^\n]+)",
                                 strip_comments(hub_txt))}
if drv.is_file():
    sdk_txt = strip_comments(drv.read_text())
    sdk_cfgs = {m.group(1): eval_cfg(m.group(2))
                for m in re.finditer(r"#define\s+(COMPLEX_(?:I)?FFT\d+_CONFIG|REAL_(?:I)?FFT\d+_CONFIG)\s+([^\n]+)",
                                     sdk_txt)}
    mism = [hk for hk, hv in hub_cfgs.items()
            if sdk_cfgs.get(hk[len("FM1_FFT_"):]) != hv]
    ok(not mism and len(hub_cfgs) >= 20,
       f"SDK transcription: all {len(hub_cfgs)} wired config words == SDK macros{'' if not mism else f' (DRIFT: {mism[:3]})'}")
else:
    # pinned fallback: the exact word set verified against SDK V1.2.1 lineage
    PINNED = {"FM1_FFT_COMPLEX_FFT1024_CONFIG": 0x2400A040,
              "FM1_FFT_COMPLEX_IFFT1024_CONFIG": 0x31004004,
              "FM1_FFT_COMPLEX_FFT256_CONFIG": 0x22008030,
              "FM1_FFT_REAL_FFT1024_CONFIG": 0x32009092}
    bad = [k for k, w in PINNED.items() if hub_cfgs.get(k) != w]
    ok(not bad, f"SDK absent: pinned literal anchors hold{'' if not bad else f' (DRIFT: {bad})'} "
                "(set AC79_SDK for full transcription proof)")

ok("16262 cyc [V]" in hub_txt and "FM1_FFT_COMPLEX_FFT1024_CONFIG" in hub_txt,
   "cycle anchor: FFT1024 = 16262 cyc rides the config line, labelled [V] (vendor-published)")

reg = json.loads((ROOT / "tools" / "caps_registry.json").read_text())
rows = {e["name"]: e for e in reg["entries"]}
hw = rows["hw-fft"]["cost_class"]["isr_cycles_or_frames"]
ok(hw["value"] == 16262 and hw["label"] == "V",
   "registry: hw-fft ISR figure still 16262 [V] -- no iron measurement exists, nothing upgraded")
ok(rows["hw-fft"].get("implementation_ref") and rows["hw-crc"].get("implementation_ref"),
   "registry lifecycle: hw-fft/hw-crc carry implementation_ref (PR-2 wiring landed)")
ok(rows["hw-fft"]["status"]["subcore_surfaces"] is True
   and rows["hw-crc"]["status"]["subcore_surfaces"] is True,
   "registry lifecycle: subcore_surfaces refined true (gated surfaces exist in-tree)")

# --------------------------------------------------------------------------
# 4. build wiring (unit level)
# --------------------------------------------------------------------------
import build as B  # noqa: E402  (tools/ on sys.path above)


class A:
    caps = None


os.environ.pop("FM1_CAPS", None)
toks, src = B.cap_declared_tokens(A())
ok(toks == [] and src == "(none)", "tokens: no declaration -> [] '(none)' (golden default)")
os.environ["FM1_CAPS"] = "hw-fft"
toks2, src2 = B.cap_declared_tokens(A())
ok(toks2 == ["hw-fft"] and src2 == "$FM1_CAPS", "tokens: $FM1_CAPS honored")
class A2:
    caps = "hw-crc, hw-fft"
toks3, src3 = B.cap_declared_tokens(A2())
ok(toks3 == ["hw-crc", "hw-fft"] and src3 == "--caps", "tokens: --caps wins over env, splits on comma/space")
os.environ.pop("FM1_CAPS", None)

# caps.declare file precedence (created + removed under guard)
declare = ROOT / "caps.declare"
had_declare = declare.exists()
try:
    if not had_declare:
        declare.write_text("# lab-local\nhw-eq\n")
    toks4, src4 = B.cap_declared_tokens(A())
    if had_declare:
        # a lab file exists: honour ITS content; only the source label is under test
        ok(src4 == "caps.declare", "tokens: existing caps.declare is THE declaration source")
    else:
        ok(src4 == "caps.declare" and "hw-eq" in toks4,
           "tokens: caps.declare file read (# comments ignored)")
finally:
    if not had_declare and declare.exists():
        declare.unlink()

# refusal passthrough: bogus token exits with the resolver's own code (4 = unknown)
try:
    B.cap_resolve(["definitely-not-a-cap"])
    ok(False, "refusal: bogus token raises SystemExit")
except SystemExit as e:
    ok(e.code == 4, f"refusal: bogus token exits with resolver code {e.code} (family intact)")

# gate feed: default posture -> single 'none declared' note, no projections, no errors
res, sums, labels, unmeas, defs = B.cap_resolve([])
notes, errors = B.cap_gate_feed(res, sums, labels, unmeas, 61920, 36352, 43008)
ok(len(notes) == 1 and "none declared" in notes[0] and not errors,
   "feed: no declarations -> one 'none declared' note, zero projections, zero errors")
# flagged posture -> defs proof line + per-cap lines + projections
res2, sums2, labels2, unmeas2, defs2 = B.cap_resolve(["hw-fft", "hw-crc"])
notes2, errors2 = B.cap_gate_feed(res2, sums2, labels2, unmeas2, 61920, 36352, 43008, defs2)
joined = "\n".join(notes2)
ok(defs2 == ["-DFM1_CAP_HWFFT=1", "-DFM1_CAP_CRC=1"], "defs: resolver emits both gates in declaration order")
ok("defs threaded into app CFLAGS: -DFM1_CAP_HWFFT=1 -DFM1_CAP_CRC=1" in joined,
   "feed: define-threading proof line present in build report")
ok("caps: projection xip_bytes" in joined and "caps: SUM" in joined and not errors2,
   "feed: projections + summed accounting emitted; sane estimates raise no errors")

# --------------------------------------------------------------------------
# 5. host harness: compile, run TWICE, stdout must be byte-identical (the
#    "cross-validation deterministic across runs" negative test) and exit 0.
#    Skipped with a loud note only if no host cc exists (never on CI).
# --------------------------------------------------------------------------
import shutil as _shutil

_cc = _shutil.which("cc") or _shutil.which("gcc")
if _cc is None:
    print("caps pr2: NOTE no host cc found -- harness leg SKIPPED (install cc/gcc)")
else:
    os.makedirs(ROOT / "build" / "host", exist_ok=True)
    hbin = ROOT / "build" / "host" / "hub_selftest_host"
    cmd = [_cc, "-O1", "-Wall", "-Wno-unused-function",
           "-DFM1_CAPS_HOST_SIM", "-DFM1_CAP_HWFFT", "-DFM1_CAP_CRC",
           "-I", str(ROOT / "firmware" / "hal"), "-I", str(ROOT / "firmware" / "src"),
           "-o", str(hbin), str(ROOT / "tests" / "caps" / "hub_selftest_host.c")]
    r = subprocess.run(cmd, capture_output=True, text=True)
    ok(r.returncode == 0, f"harness compiles clean ({r.stderr.strip().splitlines()[-1] if r.stderr.strip() else 'no warnings'})")
    if r.returncode == 0:
        outs, codes = [], []
        for _ in range(2):
            rr = subprocess.run([str(hbin)], capture_output=True, text=True)
            outs.append(rr.stdout)
            codes.append(rr.returncode)
        ok(codes == [0, 0], f"harness exits 0 both runs ({codes})")
        ok(outs[0] == outs[1] and "hub host test passed" in outs[0],
           "harness stdout BYTE-IDENTICAL across runs + pass banner (deterministic cross-validation)")

print("CAPS PR2 TEST FAILED" if failed else "caps pr2 test passed")
sys.exit(1 if failed else 0)
