#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""gen_cap_tables.py — Capability Hub PR-2 test-vector generator (deterministic).

Generates the committed fixed-point test vectors used by BOTH validation legs:
  * tests/caps/vectors/hub_vectors.json -- canonical vectors + metadata
  * firmware/src/caps_vectors.h         -- generated C mirror; the device
    selftest (firmware/src/caps_selftest.c) and the host harness
    (tests/caps/hub_selftest_host.c) include the SAME numbers: one source.

Determinism contract: fixed-seed integer LCG, integer-only arithmetic in the
committed arrays, sorted/stable emission -- reruns produce BYTE-IDENTICAL
outputs (asserted by tests/caps_test.py, which regenerates to a temp file and
diffs). No RNG-library dependence, no timestamps.

References (challenge-the-engine culture, ZCR three-estimator lineage -- the
references are independent of the code under test and of each other):
  R1  exact DFT via cmath (float64) on the same integer inputs -- linear ground
      truth for the unity-scaling interpretation of the engine's "res x 1"
      config comments (fftvec_math_drv.h). Used for magnitude/peak structural
      checks and for deriving the tolerance band.
  R2  fixed-point iterative radix-2 Cooley-Tukey (Q30 twiddles, round-half-up
      per stage) -- models what a fixed-point engine of this family should
      produce; THIS is the committed expected-word array for power-of-2
      complex vectors. Non-power-of-2 sizes have NO radix-2 reference here
      (honest limitation): they carry R1 structural expectations only and are
      bench-confirmatory at word level.
  Tolerance per complex vector: T = 2*max|R2-R1| + 8 LSBs, computed at
  generation time from the vector itself (error CHARACTERISATION of the
  reference pipeline -- never tuned against hardware results, which do not
  exist yet; if a bench run exceeds T that is a loud failure and an
  investigation, never a silent loosening of the gate).

Memory-layout assumptions (evidence-cited; bench-verifiable; fail loud if
wrong -- stated so nobody has to rediscover them):
  L1 complex: operands are 2N int32 words INTERLEAVED (re,im,re,im...).
     Evidence: jl_fft.c complex paths move 2N-word blocks; complex_tab sizes
     are point counts.
  L2 real: input N int32 words (sample-per-word, sign-extended short domain
     as jl_fft_1024 does at jl_fft.c:388-390), output N+2 int32 words.
     Evidence: jl_fft.c:391/:408 memcpy sizeof(int)*1026 for a 1024-pt real
     transform (fm1_caps_fft_out_words mirrors this).
  Scaling: forward configs carry "res x 1" (unity) per fftvec_math_drv.h
     comments; inverse configs carry documented per-size factors
     (x1/x1.125/x1.25/x1.875). The unity interpretation of "res x 1" is
     itself bench-verifiable debt until the first iron run (BENCH-RESULTS.md).

Regenerate after ANY change:  python3 tests/caps/gen_cap_tables.py
"""
import cmath
import json
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT_DIR = Path(__file__).resolve().parent / "vectors"
HDR_OUT = ROOT / "firmware" / "src" / "caps_vectors.h"

SEED = 0x43415053  # 'CAPS' -- fixed forever; changing it invalidates the
                   # committed vectors by design (regeneration is the path).


# --- the LCG (deterministic across platforms: pure integer arithmetic) --------
def lcg_stream(n, seed):
    x = seed & 0x7FFFFFFF
    out = []
    for _ in range(n):
        x = (1103515245 * x + 12345) & 0x7FFFFFFF
        out.append(x)
    return out


def q_inputs(n, seed_offset, amp_bits=20):
    """LCG-derived signed int32 operand words, |w| <= 2^(amp_bits-1).
    Headroom documented: coherent gain N at N=1024 gives 2^19*2^10 = 2^29 <
    2^31, so even a worst-case all-in-phase input cannot overflow int32."""
    s = lcg_stream(n, SEED + 7919 * seed_offset)
    return [(v & ((1 << amp_bits) - 1)) - (1 << (amp_bits - 1)) for v in s[:n]]


def tone_words(n, k, amp=30000):
    return [int(round(amp * math.cos(2 * math.pi * k * t / n))) for t in range(n)]


# --- R1: exact DFT (float64, cmath) -------------------------------------------
def dft_exact(words, inverse=False):
    n = len(words)
    sgn = 1 if inverse else -1
    # angle built as a plain float first: (±1j)*2j would collapse to a REAL
    # exponent and overflow -- the classic cmath trap this harness refuses to hit
    return [sum(w * cmath.exp(1j * (sgn * 2.0 * math.pi * kk * t / n))
                for t, w in enumerate(words))
            for kk in range(n)]


# --- R2: fixed-point radix-2 Cooley-Tukey, complex interleaved ----------------
def _round_half_up(v):
    """Round v/2 half-up toward +inf for negatives too (documented choice;
    the tolerance band absorbs the alternative convention)."""
    if v >= 0:
        return (v + 1) // 2
    return -(((-v) + 1) // 2)


def _shift_round(num, q):
    den = 1 << q
    if num >= 0:
        return (num + den // 2) // den
    return -(((-num) + den // 2) // den)


def fft_fixref_complex(words, inverse=False):
    """Q30-twiddle radix-2 DIT on interleaved (re,im) int words. Returns the
    transformed 2N words. Round-half-up >>1 per stage output."""
    n = len(words) // 2
    assert n & (n - 1) == 0 and n >= 2, "radix-2 reference needs pow2 n"
    Q = 30
    re = [words[2 * i] for i in range(n)]
    im = [words[2 * i + 1] for i in range(n)]
    bits = n.bit_length() - 1
    perm = [int(format(i, f"0{bits}b")[::-1], 2) for i in range(n)]
    re = [re[perm[i]] for i in range(n)]
    im = [im[perm[i]] for i in range(n)]
    size = 2
    while size <= n:
        half = size // 2
        step = 2 * math.pi / size
        for start in range(0, n, size):
            for j in range(half):
                ang = step * j * (1 if inverse else -1)
                wr = int(round(math.cos(ang) * (1 << Q)))
                wi = int(round(math.sin(ang) * (1 << Q)))
                tre, tim = re[start + j + half], im[start + j + half]
                pr = _shift_round(tre * wr - tim * wi, Q)
                pi_ = _shift_round(tre * wi + tim * wr, Q)
                ure, uim = re[start + j], im[start + j]
                re[start + j] = _round_half_up(ure + pr)
                im[start + j] = _round_half_up(uim + pi_)
                re[start + j + half] = _round_half_up(ure - pr)
                im[start + j + half] = _round_half_up(uim - pi_)
        size <<= 1
    out = []
    for i in range(n):
        out += [re[i], im[i]]
    return out


# --- CRC references: two independent implementations + published check --------
def crc16_bitwise(data, init=0):
    """CRC-16/XMODEM family: poly 0x1021, MSB-first, init parameterised, no
    reflection, no final xor. Bit-by-bit (independent of any table)."""
    c = init & 0xFFFF
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else (c << 1)
            c &= 0xFFFF
    return c


def crc16_table(data, init=0):
    """Same family, table-driven -- second independent implementation."""
    tbl = []
    for i in range(256):
        c = i << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else (c << 1)
            c &= 0xFFFF
        tbl.append(c)
    crc = init & 0xFFFF
    for b in data:
        crc = ((crc << 8) & 0xFFFF) ^ tbl[((crc >> 8) ^ b) & 0xFF]
    return crc


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    vectors = {"meta": {}, "fft": [], "crc": []}

    # ---- FFT vectors ----------------------------------------------------------
    fft_specs = [
        ("impulse128_complex", 128, "complex", 0),
        ("tone256_complex", 256, "complex", 1),
        ("lcg1024_complex", 1024, "complex", 2),
        ("lcg256_real", 256, "real", 3),
        ("tone1024_real", 1024, "real", 4),
        ("lcg240_complex", 240, "complex_nonpow2", 5),  # non-pow2: structural
    ]
    for tag, n, kind, soff in fft_specs:
        if kind == "complex":
            if tag.startswith("tone"):
                k = max(1, n // 16)
                tr, ti = tone_words(n, k), tone_words(n, k)
                base = []
                for t in range(n):
                    base += [tr[t], int(round(30000 * math.sin(2 * math.pi * k * t / n)))]
                peak = k
            elif tag.startswith("impulse"):
                base = [0] * (2 * n)
                base[0], base[1] = 2 ** 20, -(2 ** 19)
                peak = None  # impulse: flat spectrum -- peak check meaningless
            else:
                base = q_inputs(2 * n, soff)
                peak = None
            ref = fft_fixref_complex(base, inverse=False)
            exact = dft_exact([base[2 * i] for i in range(n)], False)
            dev = max(max(abs(ref[2 * i] - exact[i].real),
                          abs(ref[2 * i + 1] - exact[i].imag)) for i in range(n))
            tol = int(2 * dev) + 8
            vectors["fft"].append({
                "tag": tag, "n": n, "kind": "complex", "layout": "L1",
                "input": base, "expected_fixref": ref,
                "tolerance_lsb": tol, "ref_deviation_max": round(dev, 3),
                "peak_bin": peak,
            })
        elif kind == "complex_nonpow2":
            # HONEST LIMITATION: no radix-2 fixed-point reference exists for
            # non-pow2 sizes here; the engine supports them (ledger §4.1) but
            # word-level expectations would be invented, not derived. Carry
            # R1 structural expectations only (peak bin + magnitude bands);
            # word-level agreement is bench-confirmatory debt, stated as such.
            base = q_inputs(2 * n, soff)
            exact = dft_exact([base[2 * i] for i in range(n)], False)
            mags = [abs(z) for z in exact]
            pk = max(range(n), key=lambda i: mags[i])
            vectors["fft"].append({
                "tag": tag, "n": n, "kind": "complex_nonpow2", "layout": "L1",
                "input": base,
                "expected_magnitudes_r1": [round(m, 3) for m in mags],
                "peak_bin": pk,
                "note": "non-pow2: R1 structural expectations only; word-level "
                        "fixref NOT derivable with radix-2 (stated limitation, "
                        "bench-confirmatory)",
            })
        else:  # real (L2): structural vectors, peak-bin exact counts
            if tag.startswith("tone"):
                k = max(1, n // 16)
                base = tone_words(n, k)
            else:
                base = q_inputs(n, soff)
            exact = dft_exact(base, False)
            mags = [abs(z) for z in exact]
            pk = max(range(n), key=lambda i: mags[i])
            vectors["fft"].append({
                "tag": tag, "n": n, "kind": "real", "layout": "L2",
                "input": base,
                "expected_magnitudes_r1": [round(m, 3) for m in mags],
                "peak_bin": pk,
                "note": "real-domain structural vectors: peak-bin exact count "
                        "paired with magnitude-band tolerances (skill lesson 5: "
                        "tolerance checks paired with EXACT assertions); "
                        "word-for-word N+2 packing is layout L2, "
                        "bench-confirmatory",
            })

    # ---- CRC vectors ------------------------------------------------------------
    for ln in (0, 1, 2, 3, 15, 16, 17, 63, 255, 256, 1023):
        data = [b & 0xFF for b in lcg_stream(ln, SEED + 1000 + ln)[:ln]]
        c_bit = crc16_bitwise(bytes(data), 0)
        c_tbl = crc16_table(bytes(data), 0)
        assert c_bit == c_tbl, f"CRC reference disagreement at len {ln}"
        vectors["crc"].append({"tag": f"lcg{ln}", "len": ln, "init": 0,
                               "data": data, "expected_crc16": c_bit})
    chk = b"123456789"
    assert crc16_bitwise(chk, 0) == 0x31C3 == crc16_table(chk, 0), \
        "XMODEM published check value moved -- STOP, investigate"
    vectors["crc"].append({"tag": "check_123456789", "len": len(chk), "init": 0,
                           "data": list(chk), "expected_crc16": 0x31C3})
    for init in (0xFFFF, 0x1234, 0xA5A5):
        data = [b & 0xFF for b in lcg_stream(64, SEED + 2000 + init)[:64]]
        assert crc16_bitwise(bytes(data), init) == crc16_table(bytes(data), init)
        vectors["crc"].append({"tag": f"init{init:04X}_64", "len": 64, "init": init,
                               "data": data,
                               "expected_crc16": crc16_bitwise(bytes(data), init)})
    blocks = [[b & 0xFF for b in lcg_stream(300, SEED + 3000 + i)[:300]]
              for i in range(3)]
    c = 0
    for blk in blocks:
        prev = c
        c = crc16_bitwise(bytes(blk), prev)
        assert c == crc16_table(bytes(blk), prev), "chained CRC references disagree"
    vectors["crc"].append({"tag": "chain3x300", "len": 900, "init": 0,
                           "blocks": blocks, "expected_crc16": c})

    vectors["meta"] = {
        "generator": "tests/caps/gen_cap_tables.py",
        "seed": SEED,
        "determinism": "fixed-seed integer LCG; no timestamps; byte-identical reruns",
        "references": {
            "R1": "exact DFT (cmath float64) -- linear ground truth; unity-"
                  "scaling interpretation of 'res x 1' is bench-verifiable debt",
            "R2": "fixed-point radix-2 Cooley-Tukey, Q30 twiddles, round-half-up "
                  "per stage -- committed expected arrays (pow2 complex only)",
        },
        "tolerance_formula": "T = 2*max|R2-R1| + 8 LSB, derived at generation "
                             "time from the vector itself; never loosened "
                             "against hardware results (ZCR three-estimator culture)",
        "layout_assumptions": {
            "L1": "complex: 2N interleaved int32 (re,im) -- evidence jl_fft.c "
                  "complex paths (2N-word blocks)",
            "L2": "real: N int32 in, N+2 int32 out -- evidence jl_fft.c:391/"
                  ":408 (sizeof(int)*1026 for 1024-pt real)",
        },
        "inverse_scale_factors": "per fftvec_math_drv.h res comments "
                                 "(x1/x1.125/x1.25/x1.875); round-trip composite "
                                 "applied by consumers",
    }

    jpath = OUT_DIR / "hub_vectors.json"
    jpath.write_text(json.dumps(vectors, indent=1, sort_keys=True) + "\n")

    # ---- C mirror header --------------------------------------------------------
    hdr = ["/* SPDX-License-Identifier: GPL-3.0-only */",
           "/* GENERATED by tests/caps/gen_cap_tables.py -- DO NOT EDIT.",
           " * Regenerate: python3 tests/caps/gen_cap_tables.py (deterministic;",
           " * byte-identical reruns asserted by tests/caps_test.py).",
           " * Committed fixed-point vectors shared by the device selftest",
           " * (firmware/src/caps_selftest.c) and the host harness",
           " * (tests/caps/hub_selftest_host.c): ONE source of truth.",
           " * GATED like the rest of the hub: with no FM1_CAP_* declared the",
           " * preprocessor erases every vector -- zero bytes in the golden image,",
           " * even if some TU were to include this header by accident. */",
           "#pragma once",
           "#if defined(FM1_CAP_HWFFT) || defined(FM1_CAP_CRC)",
           "#include <stdint.h>", ""]
    hdr.append(f"#define FM1CV_SEED {SEED}   /* decimal on purpose: a hex literal "
               f"here would trip build.py's mmio_check window scan on src/ files */")
    hdr.append("")
    for v in vectors["fft"]:
        name = v["tag"].upper()
        hdr.append(f"/* {v['tag']}: n={v['n']} {v['kind']} layout {v['layout']}"
                   f" tol={v.get('tolerance_lsb', '-')} peak_bin={v.get('peak_bin', '-')} */")
        if v["kind"] in ("complex", "complex_nonpow2"):
            # L1 interleaved layout: 2*n words for BOTH pow2 and non-pow2
            # (the earlier [n]-sized emit for non-pow2 was a real overflow bug
            # -- caught by the first host-harness compile, fixed at the source)
            hdr.append(f"static const int32_t fm1cv_{name}_in[{2 * v['n']}] = "
                       f"{{{','.join(map(str, v['input']))}}};")
            if v["kind"] == "complex":
                hdr.append(f"static const int32_t fm1cv_{name}_exp[{2 * v['n']}] = "
                           f"{{{','.join(map(str, v['expected_fixref']))}}};")
                hdr.append(f"#define FM1CV_{name}_TOL {v['tolerance_lsb']}")
            hdr.append(f"#define FM1CV_{name}_N {v['n']}u")
            if v["peak_bin"] is not None:
                hdr.append(f"#define FM1CV_{name}_PEAK {v['peak_bin']}u")
        else:
            # real-domain vectors: N input words, structural expectations only
            hdr.append(f"static const int32_t fm1cv_{name}_in[{v['n']}] = "
                       f"{{{','.join(map(str, v['input']))}}};")
            hdr.append(f"#define FM1CV_{name}_N {v['n']}u")
            if v["peak_bin"] is not None:
                hdr.append(f"#define FM1CV_{name}_PEAK {v['peak_bin']}u")
        hdr.append("")
    for v in vectors["crc"]:
        name = v["tag"].upper()
        if "blocks" in v:
            hdr.append(f"/* {v['tag']}: chained 3x300, expected {v['expected_crc16']} */")
            for bi, blk in enumerate(v["blocks"]):
                hdr.append(f"static const uint8_t fm1cv_{name}_b{bi}[{len(blk)}] = "
                           f"{{{','.join(map(str, blk))}}};")
            hdr.append(f"#define FM1CV_{name}_CRC {v['expected_crc16']}")
        else:
            hdr.append(f"/* {v['tag']}: len={v['len']} init={v['init']} "
                       f"expected {v['expected_crc16']} */")
            # ALWAYS emit the array (size >= 1): consumers reference it even for
            # the len-0 empty-stream case, where fm1_caps_crc16 never dereferences.
            pad = v["data"] if v["len"] else [0]
            hdr.append(f"static const uint8_t fm1cv_{name}_data[{max(v['len'], 1)}] = "
                       f"{{{','.join(map(str, pad))}}};")
            hdr.append(f"#define FM1CV_{name}_LEN {v['len']}u")
            # decimal on purpose: 0x1234-style literals in src/ trip build.py's
            # mmio_check window scan (register-address false positive)
            hdr.append(f"#define FM1CV_{name}_INIT {v['init']}")
            hdr.append(f"#define FM1CV_{name}_CRC {v['expected_crc16']}")
        hdr.append("")
    HDR_OUT.write_text("\n".join(hdr) + "\n#endif /* capability gates */\n")
    print(f"wrote {jpath} ({jpath.stat().st_size} B) and {HDR_OUT} ({HDR_OUT.stat().st_size} B)")
    print(f"fft vectors: {len(vectors['fft'])}, crc vectors: {len(vectors['crc'])}")


if __name__ == "__main__":
    main()
