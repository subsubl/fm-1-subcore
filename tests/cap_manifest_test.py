#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Capability Hub resolver tests (hub stream PR-1): registry hygiene, vocabulary alignment with
SubFM-1's M2 feature convention, the loud refusal exit family, cost-accounting sums proven against
hand-computed references, and determinism. No hardware, no build artifacts needed:
  python3 tests/cap_manifest_test.py
Exit family under test (tools/cap_manifest.py): 0 ok / 2 usage / 3 malformed token / 4 unknown cap
/ 5 duplicate / 6 deprecated / 7 unrouted / 8 registry hygiene."""
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import cap_manifest as CM  # noqa: E402

TOOL = ROOT / "tools" / "cap_manifest.py"
REGISTRY = ROOT / "tools" / "caps_registry.json"
LEDGER = "AC791N-CAPABILITY-LEDGER.md"

failed = 0


def ok(cond, what):
    global failed
    print(f"cap manifest: {what:<76} {'ok' if cond else 'FAIL'}")
    failed += not cond


def cli(args, registry=None):
    """Run the resolver as a subprocess; return (rc, stdout, stderr)."""
    cmd = [sys.executable, str(TOOL), *args]
    if registry is not None:
        cmd += ["--registry", str(registry)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr


def synth(entries, excluded=()):
    """Write a minimal synthetic registry; return its path."""
    reg = {"schema": 1, "entries": entries, "excluded": list(excluded)}
    f = tempfile.NamedTemporaryFile("w", suffix=".json", delete=False)
    json.dump(reg, f)
    f.close()
    return Path(f.name)


def entry(name, flag="FM1_CAP_X", cls="gated", ledger_class="VERIFIED", ref=f"{LEDGER} §4.1 'x' row",
          costs=None, **extra):
    e = {"name": name, "title": f"synthetic {name}", "class": cls, "ledger_row_ref": ref,
         "ledger_class": ledger_class,
         "status": {"silicon_can": True, "sdk_exposes": True, "fm1_routes": None,
                    "subcore_surfaces": False},
         "flag_gate_name": flag if cls != "core" else None,
         "cost_class": costs if costs is not None else {
             "xip_bytes": {"value": 100, "label": "E", "source": "test"},
             "ram_bytes": None,
             "pool_bytes": None,
             "isr_cycles_or_frames": None},
         "dependencies": [], "notes": ""}
    e.update(extra)
    return e


# ---- 1. the shipped registry passes its own hygiene audit -------------------
rc, out, err = cli(["--self-check"])
ok(rc == 0 and "hygiene OK" in out, "shipped registry: hygiene self-check passes")

reg = CM.load_registry(REGISTRY)
entries = reg["_entries"]
ok(len(entries) >= 30, f"registry seeded from ledger VERIFIED/PARTIAL rows ({len(entries)} entries)")

# ---- 2. vocabulary alignment (SubFM-1 M2 app_manifest.py convention) --------
# Literal copy of SubFM-1 tools/app_manifest.py FEATURE_RE (open lowercase kebab-case
# feature vocabulary); if that repo is present locally, assert the literals still agree.
FEATURE_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")
upstream = Path.home() / "workspace" / "SubFM-1-dlt" / "tools" / "app_manifest.py"
if upstream.is_file():
    m = re.search(r"FEATURE_RE\s*=\s*re\.compile\(r\"([^\"]+)\"\)", upstream.read_text())
    ok(m is not None and m.group(1) == FEATURE_RE.pattern,
       "vocab: FEATURE_RE literal agrees with SubFM-1 app_manifest.py")
else:
    ok(True, "vocab: FEATURE_RE literal (SubFM-1 checkout absent -- convention pinned in test)")
ok(all(FEATURE_RE.match(n) for n in entries), "vocab: every registry name is lowercase kebab-case")
ok(all(re.match(CM.FLAG_RE.pattern, e["flag_gate_name"])
       for e in entries.values() if e["flag_gate_name"]),
   "flags: every gate matches the FM1_CAP_<UPPER_SNAKE> convention")
ok(all(e["flag_gate_name"] is None for e in entries.values() if e["class"] == "core"),
   "flags: core surfaces carry no gate (they are already in the golden image)")
gated_flags = [e["flag_gate_name"] for e in entries.values() if e["flag_gate_name"]]
ok(len(gated_flags) == len(set(gated_flags)), "flags: one gate, one capability (unique)")

# ---- 3. verification-debt rule: every entry is ledger-backed ----------------
ok(all(e["ledger_row_ref"].startswith(LEDGER) for e in entries.values()),
   f"ledger: every entry cites {LEDGER}")
ok(all(e["ledger_class"] in ("VERIFIED", "PARTIAL") for e in entries.values()),
   "ledger: only VERIFIED/PARTIAL rows entered (REFUTED never)")
ok(set(reg.get("_excluded", set())) >= {"quadrature-decoder"},
   "ledger: the REFUTED hardware-quadrature claim sits in 'excluded', not entries")

# ---- 4. refusal families, live through the CLI ------------------------------
rc, out, err = cli(["--features", "hw-ft"])
ok(rc == CM.EXIT_UNKNOWN and "unknown capability" in err and "hw-fft" in err,
   f"refusal: unknown cap -> exit {CM.EXIT_UNKNOWN} with close-match suggestion")

rc, _, err = cli(["--features", "HW_FFT"])
ok(rc == CM.EXIT_MALFORMED and "kebab-case" in err,
   f"refusal: malformed token -> exit {CM.EXIT_MALFORMED}")

rc, _, err = cli(["--features", "hw-fft,hw-fft"])
ok(rc == CM.EXIT_DUPLICATE and "twice" in err,
   f"refusal: duplicate declaration -> exit {CM.EXIT_DUPLICATE} (never silently de-duplicated)")

rc, _, err = cli(["--features", "quadrature-decoder"])
ok(rc == CM.EXIT_UNKNOWN and "EXCLUDED" in err and "REFUTED" in err,
   "refusal: REFUTED excluded token -> exit 4, named EXCLUDED with the ledger reason")

rc, _, err = cli(["--features", "mic-adc"])
ok(rc == CM.EXIT_UNROUTED and "UNROUTED" in err,
   f"refusal: unrouted cap -> exit {CM.EXIT_UNROUTED}, board-route reason given")

rc, out, _ = cli(["--features", "audio-out"])
ok(rc == CM.EXIT_OK and "no additive cost" in out,
   "core-surface declaration is legal and additive-zero (documents intent)")

# ---- 5. registry-hygiene refusals (synthetic registries) --------------------
bad = synth([entry("no-ref", ref="")])
rc, _, err = cli(["--features", "no-ref"], registry=bad)
ok(rc == CM.EXIT_HYGIENE and "ledger_row_ref" in err,
   f"hygiene: entry lacking a ledger row refused -> exit {CM.EXIT_HYGIENE}")

bad = synth([entry("smuggled", )], excluded=[{"token": "smuggled", "ledger_ref": f"{LEDGER} x",
                                              "why": "REFUTED test row"}])
rc, _, err = cli(["--features", "smuggled"], registry=bad)
ok(rc == CM.EXIT_HYGIENE and "EXCLUDED" in err,
   "hygiene: an excluded (REFUTED) token smuggled in as an entry is refused")

bad = synth([entry("dupflag", flag="FM1_CAP_SHARED"), entry("dupflag2", flag="FM1_CAP_SHARED")])
rc, _, err = cli([], registry=bad)
ok(rc == CM.EXIT_HYGIENE and "reused" in err, "hygiene: two entries sharing one flag refused")

bad = synth([dict(entry("coreflagged", cls="core"), flag_gate_name="FM1_CAP_NO")])
rc, _, err = cli([], registry=bad)
ok(rc == CM.EXIT_HYGIENE and "no flag gate" in err,
   "hygiene: a core surface carrying a flag gate is refused")

bad = synth([entry("dep", deprecated=True)])
rc, _, err = cli(["--features", "dep"], registry=bad)
ok(rc == CM.EXIT_HYGIENE and "successor" in err,
   "hygiene: deprecated entry without a successor token refused")

bad = synth([entry("dep2", deprecated=True, successor="hw-fft")])
rc, _, err = cli(["--features", "dep2"], registry=bad)
ok(rc == CM.EXIT_DEPRECATED and "hw-fft" in err,
   f"refusal: deprecated cap -> exit {CM.EXIT_DEPRECATED}, successor named")

bad = synth([entry("neg", costs={"xip_bytes": {"value": -5, "label": "E", "source": "t"},
                                 "ram_bytes": None, "pool_bytes": None,
                                 "isr_cycles_or_frames": None})])
rc, _, err = cli([], registry=bad)
ok(rc == CM.EXIT_HYGIENE, "hygiene: negative cost value refused")

bad = synth([entry("badlab", costs={"xip_bytes": {"value": 5, "label": "Q", "source": "t"},
                                    "ram_bytes": None, "pool_bytes": None,
                                    "isr_cycles_or_frames": None})])
rc, _, err = cli([], registry=bad)
ok(rc == CM.EXIT_HYGIENE, "hygiene: unlabelled cost (label outside E/H/V) refused")

bad = synth([entry("nosrc", costs={"xip_bytes": {"value": 5, "label": "E", "source": ""},
                                   "ram_bytes": None, "pool_bytes": None,
                                   "isr_cycles_or_frames": None})])
rc, _, err = cli([], registry=bad)
ok(rc == CM.EXIT_HYGIENE, "hygiene: cost without a non-empty source refused")

# ---- 6. cost accounting: sums proven against HAND-COMPUTED references -------
# Synthetic registry with exactly known numbers; expected sums computed by hand here:
#   cap-a: xip 100 [E], ram 10 [H], pool 5 [V], isr 1000 [V]
#   cap-b: xip 250 [E], ram bare-null, pool {"value": null} PENDING, isr 2000 [H]
#   => declared [cap-a, cap-b]: xip 350, ram 10, pool 5, isr 3000; pending = cap-b.pool_bytes
a = entry("cap-a", flag="FM1_CAP_A", costs={
    "xip_bytes": {"value": 100, "label": "E", "source": "test"},
    "ram_bytes": {"value": 10, "label": "H", "source": "test"},
    "pool_bytes": {"value": 5, "label": "V", "source": "test"},
    "isr_cycles_or_frames": {"value": 1000, "label": "V", "source": "test"}})
b = entry("cap-b", flag="FM1_CAP_B", costs={
    "xip_bytes": {"value": 250, "label": "E", "source": "test"},
    "ram_bytes": None,
    "pool_bytes": {"value": None, "label": "E", "source": "pending bench measurement"},
    "isr_cycles_or_frames": {"value": 2000, "label": "H", "source": "test"}})
bad = synth([a, b])
resolved, sums, labels, unmeasured, defs = CM.resolve_for_build(["cap-a", "cap-b"], bad)
ok(sums == {"xip_bytes": 350, "ram_bytes": 10, "pool_bytes": 5,
            "isr_cycles_or_frames": 3000},
   f"sums: hand-computed reference matched exactly ({sums})")
ok(labels["xip_bytes"] == {"E"} and labels["ram_bytes"] == {"H"}
   and labels["pool_bytes"] == {"V"} and labels["isr_cycles_or_frames"] == {"V", "H"},
   "sums: per-field evidence labels carried through (E/H/V mixed correctly)")
ok(len(unmeasured) == 1 and "cap-b.pool_bytes" in unmeasured[0]
   and "pending bench measurement" in unmeasured[0],
   "sums: value:null field reported PENDING by name+source, excluded from sums")
ok(defs == ["-DFM1_CAP_A=1", "-DFM1_CAP_B=1"],
   f"defs: gated caps emit their -D defines in declaration order ({defs})")

# Real registry cross-check: the resolver's aggregation must equal an independent
# recomputation straight from the JSON (catches aggregation drift, not seeds).
resolved_real = CM.resolve(["hw-fft", "hw-crc", "hw-eq", "wifi-sta"], reg)
sums_real, _labels_real, _unmeas_real = CM.account(resolved_real)
indep = {f: 0 for f in CM.COST_FIELDS}
pending = []
for c in resolved_real:
    for f in CM.COST_FIELDS:
        v = c["cost_class"].get(f)
        if isinstance(v, dict):
            if v["value"] is None:
                pending.append(f"{c['name']}.{f}")
            else:
                indep[f] += v["value"]
ok(sums_real == indep, f"sums: resolver aggregation == independent recomputation ({sums_real})")
ok(any(p.startswith("wifi-sta.") for p in pending),
   "sums: wifi-sta's unpublished ram/pool fields land in PENDING, not in the sums")
hwfft = next(e for e in entries.values() if e["name"] == "hw-fft")
ok(hwfft["cost_class"]["isr_cycles_or_frames"]["value"] == 16262
   and hwfft["cost_class"]["isr_cycles_or_frames"]["label"] == "V",
   "seed: hw-fft ISR figure is the ledger/SDK-cited 16262 cyc [V], not a guess")

# ---- 7. the golden-default posture ------------------------------------------
rc, out, _ = cli(["--defs"])
ok(rc == CM.EXIT_OK and "none declared" in out and "zero additive bytes" in out
   and "(none -- default golden image)" in out,
   "golden: no declarations -> 'default golden image (zero additive bytes)', no defines")

# ---- 8. app.json declaration path (the SubFM-1 M2 manifest shape) -----------
with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
    json.dump({"name": "test-app", "features": ["hw-fft", "hw-crc"]}, f)
    appjson = Path(f.name)
rc, out, _ = cli(["--app-json", str(appjson)])
ok(rc == CM.EXIT_OK and "hw-fft, hw-crc" in out and "-DFM1_CAP_HWFFT=1" not in out,
   "app.json: 'features' list resolves (text mode carries no defines unless --defs)")
rc, out, _ = cli(["--app-json", str(appjson), "--defs"])
ok(rc == CM.EXIT_OK and "-DFM1_CAP_HWFFT=1 -DFM1_CAP_CRC=1" in out,
   "app.json: --defs emits the gated define strings for the build wiring")
with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
    json.dump({"name": "bad-app", "features": "hw-fft"}, f)
    badjson = Path(f.name)
rc, _, err = cli(["--app-json", str(badjson)])
ok(rc == CM.EXIT_USAGE and "must be a list" in err,
   "app.json: non-list 'features' -> usage refusal")
with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
    json.dump({"name": "no-feats"}, f)
    nofeat = Path(f.name)
rc, out, _ = cli(["--app-json", str(nofeat)])
ok(rc == CM.EXIT_OK and "none declared" in out,
   "app.json: absent 'features' == the golden default posture")

# ---- 9. determinism ----------------------------------------------------------
_, o1, _ = cli(["--features", "hw-fft,hw-eq,hw-crc", "--defs"])
_, o2, _ = cli(["--features", "hw-fft,hw-eq,hw-crc", "--defs"])
ok(o1 == o2 and o1 != "", "determinism: identical inputs -> byte-identical stdout")
_, j1, _ = cli(["--features", "hw-fft,wifi-sta", "--json"])
_, j2, _ = cli(["--features", "hw-fft,wifi-sta", "--json"])
ok(j1 == j2, "determinism: --json output stable across runs (sort_keys)")
j = json.loads(j1)
ok(set(j) >= {"declared", "resolved", "sums", "sum_labels", "unmeasured_fields", "defs"}
   and [c["name"] for c in j["resolved"]] == ["hw-fft", "wifi-sta"]
   and j["defs"] == ["-DFM1_CAP_HWFFT=1", "-DFM1_CAP_WIFI=1"]
   and j["unmeasured_fields"],
   "--json: machine-readable resolution parses; defs + PENDING fields present")

print("CAP MANIFEST TEST FAILED" if failed else "cap manifest test passed")
sys.exit(1 if failed else 0)
