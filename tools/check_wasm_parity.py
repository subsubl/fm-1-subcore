#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""check_wasm_parity.py — the Tier-1 native-vs-wasm PARITY GATE (research task T2).

Renders ONE scripted test (tests/sim/scripts/parity_sweep.txt: hello.txt's fixed tones plus a
27-key ascending sweep) through both paths and proves the outputs agree:

  (a) the native host rig   — cc firmware/src/dinghy.c -DDINGHY_HOST (the tests/run_host.sh recipe),
  (b) the wasm sim          — tests/sim/build.sh (zig 0.13.0 + wasm-opt --asyncify) + node renderer.

Layers (all must pass for verdict PASS):
  L1 stream   int16 PCM compare AFTER offset compensation (search window +-1024 words covers the
              study's known 256-frame ISR-quanta offsets; measured result on this host: offset 0,
              max|delta| = 0 — bit-exact with NO compensation needed). Target: max|delta| = 0.
  L1b step    the Asyncify coroutine path (--step: one drive per 256-frame ISR block) must produce
              byte-identical WAV to the synchronous run path — repeated park/rewind cannot drift.
  L2 fft      tone accuracy: Hann-windowed spectrum of the sustained-chord region; dominant-peak
              frequencies and spectral centroid native vs wasm within 1 FFT bin; >= 2 peaks in
              200-500 Hz proves the chord is really there on both sides.
  L3 glitch   the validated detector (SubFM-1-audio/glitch_detect.py) over BOTH WAVs: zero
              findings on both AND identical finding-class counts (vacuously equal when both are
              empty, which is the requirement: zero-and-identical).

NEGATIVE CONTROLS (house culture: a gate that cannot fail is not a gate). Each must FAIL the L1
comparison; the gate exits non-zero if any of them unexpectedly passes:
  N0 self     native vs native            -> must PASS the comparator (proves it can pass)
  N1 mistime  chord moved 6000 -> 6001 ms -> rendered through wasm, vs native ref: must FAIL
  N2 detune   chord mask 0x4880 -> 0x4881 (adds F3, changes voice allocation): must FAIL
  N3 lsbflip  one sample's low bit flipped in a copy of the wasm WAV: must FAIL (1-LSB sensitivity)

Usage:
  ZIG=/path/to/zig WASM_OPT=/path/to/wasm-opt python3 tools/check_wasm_parity.py [--script S]
  Options: --no-negative  --json PATH  --keep   (artifacts land in build/parity/, gitignored)

NOT wired into tests/run_tests.sh on purpose: production integration gates on the Audio Guarantee
spec's Phase-1a topology (subcore-audio-spec/AUDIO-GUARANTEE-SPEC.md); wiring this in is the
documented future step T2.3/E2 (docs/WASM-SIM-PILOT.md §Future). Touches nothing outside
build/parity/: no firmware/src, no build.py anchors, no store.h, no workflows.
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

try:
    import numpy as np
except ImportError:
    sys.exit("check_wasm_parity: numpy is required (pip install numpy)")

ROOT = Path(__file__).resolve().parent.parent          # repo root
BUILD = ROOT / "build" / "parity"
SIM_WASM = ROOT / "build" / "sim" / "subcore.wasm"
RENDER = "tests/sim/render_wav.mjs"
BUILD_SH = "tests/sim/build.sh"


def die(msg):
    print(f"parity: FAIL (setup) — {msg}", file=sys.stderr)
    sys.exit(2)


def run(cmd, cwd=ROOT, timeout=600):
    t0 = time.time()
    p = subprocess.run(cmd, cwd=str(cwd), timeout=timeout, capture_output=True, text=True)
    if p.returncode != 0:
        die(f"`{' '.join(map(str, cmd))}` exited {p.returncode}\n{p.stdout[-2000:]}\n{p.stderr[-2000:]}")
    return p.stdout, (time.time() - t0) * 1000.0


# ---------------------------------------------------------------- WAV / PCM helpers
def read_pcm(path):
    """RIFF/WAVE 16-bit -> interleaved int16 numpy array (data chunk payload)."""
    b = Path(path).read_bytes()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        die(f"{path}: not RIFF/WAVE")
    i = 12
    while i + 8 <= len(b):
        cid, sz = b[i:i + 4], struct.unpack("<I", b[i + 4:i + 8])[0]
        if cid == b"data":
            return np.frombuffer(b[i + 8:i + 8 + sz], dtype="<i2")
        i += 8 + sz + (sz & 1)
    die(f"{path}: no data chunk")


QUANTUM_WORDS = 512   # 256 ISR frames x 2ch int16 — the study's known-offset quantum (WASM-STRATEGY.md §2)


def stream_compare(a, b, scan=128):
    """L1: offset-compensated int16 compare. Returns dict(offset, ndiff, maxdelta, ok).

    Verdict offsets are QUANTUM-ALIGNED ONLY (-2..+2 ISR blocks): the study's tolerance design
    compensates the KNOWN 256-frame offsets, not arbitrary drift — a sub-quantum content shift is
    a parity failure, not something to slide past. The continuous scan is reported as a diagnostic
    (`cont_*`) so a reviewer can see WHERE any residual shift lives."""
    n = min(len(a), len(b))
    a, b = a[:n].astype(np.int64), b[:n].astype(np.int64)

    def diff_at(off):
        lo, hi = max(0, -off), min(n, n - off)
        if hi - lo < 1000:
            return None
        d = int(np.count_nonzero(a[lo:hi] != b[lo + off:hi + off]))
        m = int(np.abs(a[lo:hi] - b[lo + off:hi + off]).max())
        return d, m, hi - lo

    best = None
    for off in (-2 * QUANTUM_WORDS, -QUANTUM_WORDS, 0, QUANTUM_WORDS, 2 * QUANTUM_WORDS):
        r = diff_at(off)
        if r is None:
            continue
        if best is None or r[0] < best[1]:
            best = (off, r[0], r[1], r[2])
        if r[0] == 0:
            break
    if best is None:
        sys.exit(f"stream_compare: streams too short to compare ({n} words)")
    off, ndiff, maxdelta, nwords = best
    cont = None
    for o in range(-scan, scan + 1):
        r = diff_at(o)
        if r is None:
            continue
        if cont is None or r[0] < cont[1]:
            cont = (o, r[0], r[1])
        if cont[1] == 0:
            break
    if cont is None:
        cont = (off, ndiff, maxdelta)
    return {"offset_words": off, "ndiff_words": ndiff, "maxdelta": maxdelta, "words_compared": nwords,
            "cont_best_offset_words": cont[0], "cont_ndiff_words": cont[1], "cont_maxdelta": cont[2],
            "ok": ndiff == 0}


def fft_layer(a, b, rate, t_from, t_to):
    """L2: tone-accuracy compare over [t_from, t_to) seconds of the interleaved stereo stream."""
    def spec(x):
        s = x[int(t_from * rate) * 2:int(t_to * rate) * 2].reshape(-1, 2).mean(axis=1).astype(np.float64)
        w = np.hanning(len(s))
        mag = np.abs(np.fft.rfft(s * w))
        freqs = np.fft.rfftfreq(len(s), 1.0 / rate)
        return mag, freqs

    def peaks(mag, freqs):
        thr = 0.05 * mag.max()
        out = []
        for i in range(1, len(mag) - 1):
            if mag[i] > thr and mag[i] >= mag[i - 1] and mag[i] > mag[i + 1]:
                out.append(float(freqs[i]))
        return out

    ma, fa = spec(a)
    mb, fb = spec(b)
    pa, pb = peaks(ma, fa), peaks(mb, fb)
    band_a = [f for f in pa if 200.0 <= f <= 500.0]
    band_b = [f for f in pb if 200.0 <= f <= 500.0]
    ca = float((fa * ma).sum() / ma.sum())
    cb = float((fb * mb).sum() / mb.sum())
    binw = rate / len(ma)                      # FFT bin width in Hz
    ok_chord = len(band_a) >= 2 and len(band_b) >= 2
    ok_peaks = len(pa) == len(pb) and all(abs(x - y) <= binw for x, y in zip(pa, pb))
    ok_centroid = abs(ca - cb) <= binw
    return {"peaks_native_hz": [round(f, 1) for f in pa], "peaks_wasm_hz": [round(f, 1) for f in pb],
            "chord_band_peaks": [len(band_a), len(band_b)], "centroid_native": round(ca, 2),
            "centroid_wasm": round(cb, 2), "bin_width_hz": round(binw, 2),
            "ok_chord_present": ok_chord, "ok_peaks_within_1_bin": ok_peaks,
            "ok_centroid_within_1_bin": ok_centroid, "ok": ok_chord and ok_peaks and ok_centroid}


def glitch_layer(wav_n, wav_w, detector):
    """L3: glitch_detect.py --json over both WAVs; zero findings on both, identical classes."""
    outs = {}
    for tag, w in (("native", wav_n), ("wasm", wav_w)):
        p = subprocess.run([sys.executable, str(detector), str(w), "--json"],
                           capture_output=True, text=True, timeout=900)
        if p.returncode not in (0, 1):
            die(f"glitch_detect on {w} exited {p.returncode}: {p.stderr[-500:]}")
        outs[tag] = json.loads(p.stdout)
    cn, cw = outs["native"]["counts"], outs["wasm"]["counts"]
    return {"native_counts": cn, "wasm_counts": cw,
            "native_findings": len(outs["native"]["findings"]),
            "wasm_findings": len(outs["wasm"]["findings"]),
            "frames_native": outs["native"]["frames"], "frames_wasm": outs["wasm"]["frames"],
            "ok": (not cn) and (not cw) and cn == cw}


# ---------------------------------------------------------------- pipeline steps
def build_native(script_rel, prefix):
    binp = BUILD / "dinghy"
    run(["cc", "-O2", "-Wall", "-Wno-unused-function", "-DDINGHY_HOST", '-DAPP_VER="dev"',
         "-Ifirmware/hal", "-Ifirmware/src", "-Ifirmware/gen", "-o", str(binp),
         "firmware/src/dinghy.c"])
    out, _ = run([str(binp), prefix, script_rel])
    wav = Path(str(prefix) + ".wav")
    if not wav.exists():
        die(f"native rig produced no {wav}")
    return wav


def ensure_wasm():
    """build/sim/subcore.wasm must exist and be newer than every sim source; else (re)build via build.sh."""
    srcs = [p for p in (ROOT / "tests/sim").rglob("*") if p.is_file() and p.suffix in (".c", ".h", ".sh", ".mjs")]
    newest = max((p.stat().st_mtime for p in srcs), default=0)
    if not SIM_WASM.exists() or SIM_WASM.stat().st_mtime < newest:
        run(["sh", BUILD_SH])
    if not SIM_WASM.exists():
        die(f"{SIM_WASM} missing — run: ZIG=... WASM_OPT=... sh {BUILD_SH}")


def render_wasm(script_rel, out_wav, stats_json, step=False):
    cmd = ["node", RENDER, script_rel, str(out_wav), "--stats", str(stats_json)]
    if step:
        cmd.append("--step")
    out, _ = run(cmd)
    return json.loads(out.strip().splitlines()[-1])


def sha256(path):
    import hashlib
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--script", default="tests/sim/scripts/parity_sweep.txt")
    ap.add_argument("--glitch-detector", default=os.environ.get("GLITCH_DETECT",
                    str(ROOT.parent / "SubFM-1-audio" / "glitch_detect.py")))
    ap.add_argument("--no-negative", action="store_true")
    ap.add_argument("--json", default=str(BUILD / "report.json"))
    args = ap.parse_args()

    script = ROOT / args.script
    if not script.exists():
        die(f"script {script} missing")
    BUILD.mkdir(parents=True, exist_ok=True)
    detector = Path(args.glitch_detector)
    if not detector.exists():
        die(f"glitch detector not found at {detector} (set GLITCH_DETECT= or --glitch-detector)")

    report = {"generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
              "script": args.script, "layers": {}, "negatives": {}, "verdict": "FAIL"}
    timings = {}

    # ---- toolchain facts (informational; the pin lives in tools/wasm-pin.{md,json})
    zig = os.environ.get("ZIG")
    if zig:
        try:
            report["toolchain_zig_version"] = subprocess.run([zig, "version"], capture_output=True,
                                                             text=True, timeout=30).stdout.strip()
        except Exception:
            report["toolchain_zig_version"] = "unknown"
    wopt = os.environ.get("WASM_OPT", "wasm-opt")
    try:
        report["toolchain_wasm_opt_version"] = subprocess.run([wopt, "--version"], capture_output=True,
                                                              text=True, timeout=30).stdout.strip()
    except Exception:
        report["toolchain_wasm_opt_version"] = "unknown"

    # ---- (a) native host rig
    t0 = time.time()
    native_wav = build_native(args.script, BUILD / "native")
    timings["native_build_and_render_ms"] = round((time.time() - t0) * 1000, 1)

    # ---- (b) wasm sim: synchronous run + Asyncify step run
    ensure_wasm()
    t0 = time.time()
    stats_run = render_wasm(args.script, BUILD / "wasm.wav", BUILD / "wasm_run_stats.json")
    timings["wasm_render_ms"] = round((time.time() - t0) * 1000, 1)
    t0 = time.time()
    stats_step = render_wasm(args.script, BUILD / "wasm_step.wav", BUILD / "wasm_step_stats.json", step=True)
    timings["wasm_step_render_ms"] = round((time.time() - t0) * 1000, 1)
    wasm_wav = BUILD / "wasm.wav"

    report["artifacts"] = {
        "native_wav": {"path": str(native_wav.relative_to(ROOT)), "bytes": native_wav.stat().st_size,
                       "sha256": sha256(native_wav)},
        "wasm_wav": {"path": str(wasm_wav.relative_to(ROOT)), "bytes": wasm_wav.stat().st_size,
                     "sha256": sha256(wasm_wav)},
        "wasm_module": {"path": str(SIM_WASM.relative_to(ROOT)), "bytes": SIM_WASM.stat().st_size,
                        "sha256": sha256(SIM_WASM)},
        "wasm_run_stats": stats_run, "wasm_step_stats": stats_step,
    }

    checks = {}

    # ---- L1 stream (offset-compensated)
    an, aw = read_pcm(native_wav), read_pcm(wasm_wav)
    c1 = stream_compare(an, aw)
    checks["L1_stream_bitexact_after_offset"] = c1
    print(f"L1 stream : offset {c1['offset_words']:+d} words -> {c1['ndiff_words']} diffs, "
          f"max|delta|={c1['maxdelta']} over {c1['words_compared']} words  [{'PASS' if c1['ok'] else 'FAIL'}]")

    # ---- L1b step-mode byte equality (Asyncify park/rewind determinism)
    same_bytes = wasm_wav.read_bytes() == (BUILD / "wasm_step.wav").read_bytes()
    checks["L1b_step_mode_identical"] = {"identical_bytes": same_bytes,
                                         "step_park_count": stats_step.get("park_count"),
                                         "ok": same_bytes}
    print(f"L1b step  : step-mode WAV {'byte-identical' if same_bytes else 'DIFFERS'} to run-mode "
          f"(parks={stats_step.get('park_count')})  [{'PASS' if same_bytes else 'FAIL'}]")

    # ---- L2 FFT tone accuracy (sustained chord 6.3-7.2 s of parity_sweep.txt)
    c2 = fft_layer(an, aw, 44100, 6.3, 7.2)
    checks["L2_fft_tone_accuracy"] = c2
    print(f"L2 fft    : peaks native={c2['peaks_native_hz']} wasm={c2['peaks_wasm_hz']} "
          f"centroid {c2['centroid_native']} vs {c2['centroid_wasm']} Hz (bin {c2['bin_width_hz']})  "
          f"[{'PASS' if c2['ok'] else 'FAIL'}]")

    # ---- L3 glitch detector over both
    c3 = glitch_layer(native_wav, wasm_wav, detector)
    checks["L3_glitch_zero_and_identical"] = c3
    print(f"L3 glitch : native findings={c3['native_findings']} {c3['native_counts']} | "
          f"wasm findings={c3['wasm_findings']} {c3['wasm_counts']}  [{'PASS' if c3['ok'] else 'FAIL'}]")

    positive_ok = all(v["ok"] for v in checks.values())

    # ---- negative controls: the comparator MUST reject wrong audio, and CAN accept right audio
    if not args.no_negative:
        base = script.read_text()

        def neg_render(name, mutate):
            p = BUILD / f"nc_{name}.txt"
            p.write_text(mutate(base))
            st = render_wasm(str(p.relative_to(ROOT)),
                             BUILD / f"nc_{name}.wav", BUILD / f"nc_{name}_stats.json")
            return read_pcm(BUILD / f"nc_{name}.wav"), st

        # N0: comparator sanity — native vs itself must PASS
        c0 = stream_compare(an, an)
        n0_ok = c0["ok"]
        report["negatives"]["N0_self_must_pass"] = {"expected": "pass", "got": "pass" if n0_ok else "fail",
                                                    "detail": c0, "ok": n0_ok}

        # N1: mistimed chord (6000 -> 6012 ms, crossing the 5.8 ms / 256-frame block quantum)
        #     through wasm vs native ref: must FAIL. (A 1 ms shift can land inside the SAME block
        #     and render identically — quantization, not a parity hole; hence the 12 ms shift.)
        pcm1, _ = neg_render("mistime", lambda t: t.replace("6000 keys 0x4880", "6012 keys 0x4880", 1))
        c1n = stream_compare(an, pcm1)
        n1_ok = not c1n["ok"]
        report["negatives"]["N1_mistimed_must_fail"] = {"expected": "fail", "got": "fail" if n1_ok else "PASS(bad)",
                                                        "detail": c1n, "ok": n1_ok}

        # N2: detuned chord (mask +F3 -> different voice allocation): must FAIL
        pcm2, _ = neg_render("detune", lambda t: t.replace("keys 0x4880", "keys 0x4881", 1))
        c2n = stream_compare(an, pcm2)
        n2_ok = not c2n["ok"]
        report["negatives"]["N2_detuned_must_fail"] = {"expected": "fail", "got": "fail" if n2_ok else "PASS(bad)",
                                                       "detail": c2n, "ok": n2_ok}

        # N3: 1-LSB flip inside the wasm WAV, at ~6.5 s (inside the sustained chord, not blank head):
        #     must FAIL — proves the comparator's sensitivity floor is 1 LSB, not "roughly equal".
        flipped = bytearray(wasm_wav.read_bytes())
        pos = flipped.find(b"data") + 8            # data-chunk payload start
        pos += int(6.5 * 44100) * 4                # frame ~287k, left-channel word
        flipped[pos] ^= 0x01                       # low byte of an int16 -> +/-1 LSB
        fp = BUILD / "nc_lsbflip.wav"
        fp.write_bytes(bytes(flipped))
        c3n = stream_compare(an, read_pcm(fp))
        n3_ok = not c3n["ok"]
        report["negatives"]["N3_lsbflip_must_fail"] = {"expected": "fail", "got": "fail" if n3_ok else "PASS(bad)",
                                                       "detail": c3n, "ok": n3_ok}

        for k, v in report["negatives"].items():
            print(f"NC {k.split('_')[0]:>2}   : expected {v['expected']}, got {v['got']} "
                  f"(ndiff={v['detail']['ndiff_words']}, max|delta|={v['detail']['maxdelta']})  "
                  f"[{'PASS' if v['ok'] else 'FAIL'}]")

        negatives_ok = all(v["ok"] for v in report["negatives"].values())
    else:
        negatives_ok = None

    report["timings_ms"] = timings
    report["layers"] = checks
    report["verdict"] = "PASS" if (positive_ok and negatives_ok is not False) else "FAIL"

    json_path = Path(args.json)
    if not json_path.is_absolute():
        json_path = ROOT / json_path
    json_path.parent.mkdir(parents=True, exist_ok=True)
    json_path.write_text(json.dumps(report, indent=1) + "\n")
    try:
        shown = json_path.relative_to(ROOT)
    except ValueError:
        shown = json_path
    print(f"\nparity verdict: {report['verdict']}   (report: {shown})")
    sys.exit(0 if report["verdict"] == "PASS" else 1)


if __name__ == "__main__":
    main()
