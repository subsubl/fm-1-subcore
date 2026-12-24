#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""cap_manifest.py — the Capability Hub resolver (hub stream PR-1: skeleton only).

Doctrine (owner, verbatim): "Our core should include everything and then stuff be
picked when developing an app." Hub ruling: flag-gated capability exposure — the
default image stays lean/pure; capabilities are build-flag-gated modules; apps
DECLARE features in their app.json; per-capability cost accounting FEEDS the
existing budget gates (tools/build.py image/RAM/pool ceilings); nothing enters
without a ledger row (verification-debt rule, AC791N-CAPABILITY-LEDGER.md §5.5).

This tool resolves an app-declared feature list against tools/caps_registry.json
(seeded strictly from ledger VERIFIED/PARTIAL rows; REFUTED claims never enter —
see the registry's "excluded" block) and emits:

  * the resolved cap-set (name, flag gate, class, ledger ref),
  * per-capability + summed cost accounting (xip / ram / pool / ISR-class cycles),
    labelled [E] estimated / [H] measured / [V] vendor-published. Two honest
    null forms: bare null = no cost assumed/N-A; {"value": null, ...} = PENDING
    MEASUREMENT -- excluded from sums and reported by name+source, so a guessed
    zero can never sneak past the budget gates.
  * the -DFM1_CAP_* define strings PR-2's build wiring will consume (--defs),
  * a machine-readable resolution (--json) for the same consumer.

LOUD DISTINCT REFUSAL EXIT FAMILY (house culture: fail closed, name the offender):
    0  OK
    2  usage error (bad arguments, registry file missing/unreadable)
    3  MALFORMED token   — fails the M2 kebab-case vocabulary regex
    4  UNKNOWN capability — not in the registry (close-match suggestions offered)
    5  DUPLICATE token   — declared twice (no silent de-duplication)
    6  DEPRECATED cap    — registry marks it deprecated; successor named
    7  UNROUTED cap      — silicon/SDK capability with no FM-1 board route
                           (declaring it cannot build; pins consumed/conflict)
    8  REGISTRY HYGIENE  — the registry itself violates its contract (an entry
                           without a ledger row, a bad flag name, a REFUTED token
                           smuggled in as an entry, ...). The registry is data,
                           but bad data is a loud build stop, never a shrug.

VOCABULARY ALIGNMENT (cross-repo, for the overseer to relay to SubFM-1):
feature tokens here follow the SAME open lowercase kebab-case vocabulary as
SubFM-1 tools/app_manifest.py FEATURE_RE = ^[a-z0-9][a-z0-9-]*$ (line 98 of
that file at coordination time). Hub tokens are a closed SUB-vocabulary backed
by registry entries; the M2 manifest layer stays open for hub-external
descriptors ("host-render-tested" & kin). A token that is well-formed but not
in the registry is UNKNOWN (exit 4) — the registry, not the manifest, decides
what the hub can resolve.

INTEGRATION HOOK (PR-2, documented not wired — PR-1 ships zero build changes so
the golden image is provably byte-identical):
build.py's main() grows, after `listed = residency_list()` and before
`build_app()`, roughly:

    from cap_manifest import resolve_for_build          # tools/ on sys.path
    caps, sums, defs = resolve_for_build(DECLARED_FEATURES)   # DECLARED_FEATURES:
        # read from the app layer (SubFM-1 build_app.py passes app.json features
        # down; in-repo builds default to [] == the golden default image)
    ...pass *defs into the app CFLAGS (BOARD_DEFS sibling)...
    notes += cap_report_lines(caps, sums)                # printed next to the
        # existing "image N B of APP_SLOT; RAM ...; pool ..." budget line (:421)
        # and summed cap estimates checked against the SAME ceilings, breach
        # naming the culprit capability. Budgets stay global; attribution becomes
        # per-app. Gates FEED on the accounting; they are never replaced.

Usage:
  tools/cap_manifest.py --features hw-fft,hw-crc [--defs] [--json] [--registry P]
  tools/cap_manifest.py --app-json path/to/app.json     # reads its "features" key
  tools/cap_manifest.py --list                          # registry summary, sorted
  tools/cap_manifest.py --self-check                    # registry hygiene audit

Determinism: identical inputs produce byte-identical stdout (sorted where
unordered, declaration order preserved elsewhere, JSON emitted with sort_keys).
"""
import argparse
import difflib
import json
import re
import sys
from pathlib import Path

EXIT_OK = 0
EXIT_USAGE = 2
EXIT_MALFORMED = 3
EXIT_UNKNOWN = 4
EXIT_DUPLICATE = 5
EXIT_DEPRECATED = 6
EXIT_UNROUTED = 7
EXIT_HYGIENE = 8

# Mirrors SubFM-1 tools/app_manifest.py FEATURE_RE (open M2 feature vocabulary:
# lowercase kebab-case). Kept as a literal copy ON PURPOSE -- drift between the
# two is caught by tests/cap_manifest_test.py's vocabulary-alignment check.
FEATURE_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")
# Build-flag convention: FM1_CAP_<UPPER_SNAKE>, house pattern of AG_AUDIO_PROFILE
# (default off, zero bytes unless opted in; kit_ui.h opt-in-header precedent).
FLAG_RE = re.compile(r"^FM1_CAP_[A-Z0-9]+(_[A-Z0-9]+)*$")

CLASSES = ("core", "gated", "unrouted")
STATUS_KEYS = ("silicon_can", "sdk_exposes", "fm1_routes", "subcore_surfaces")
COST_FIELDS = ("xip_bytes", "ram_bytes", "pool_bytes", "isr_cycles_or_frames")
COST_LABELS = ("E", "H", "V")          # estimated / measured / vendor-published
LEDGER_NAME = "AC791N-CAPABILITY-LEDGER.md"

DEFAULT_REGISTRY = Path(__file__).resolve().with_name("caps_registry.json")


class Refusal(Exception):
    """A loud refusal carrying its own exit code from the family above."""

    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


# ---------------------------------------------------------------- registry ----

def load_registry(path=DEFAULT_REGISTRY):
    """Parse + hygiene-validate the registry. Any contract violation is a
    Refusal(EXIT_HYGIENE): the registry is the verification-debt ledger's
    machine-readable face, and bad data here is a build stop, never a shrug."""
    path = Path(path)
    if not path.is_file():
        raise Refusal(EXIT_USAGE, f"cap_manifest: registry not found: {path}")
    try:
        reg = json.loads(path.read_text())
    except (json.JSONDecodeError, OSError) as e:
        raise Refusal(EXIT_USAGE, f"cap_manifest: registry unreadable ({path}): {e}")
    if not isinstance(reg, dict) or not isinstance(reg.get("entries"), list):
        raise Refusal(EXIT_HYGIENE, f"{path}: registry must be an object with an 'entries' list")

    entries, names, flags = {}, [], set()
    excluded_tokens, excluded_why = set(), {}
    for ex in reg.get("excluded", []) or []:
        if not isinstance(ex, dict) or not all(
                isinstance(ex.get(k), str) and ex[k].strip() for k in ("token", "ledger_ref", "why")):
            raise Refusal(EXIT_HYGIENE, f"{path}: 'excluded' rows need token/ledger_ref/why: {ex!r}")
        excluded_tokens.add(ex["token"])
        excluded_why[ex["token"]] = ex["why"]

    for i, e in enumerate(reg["entries"]):
        where = f"{path}: entries[{i}]"
        if not isinstance(e, dict):
            raise Refusal(EXIT_HYGIENE, f"{where}: not an object")
        name = e.get("name")
        if not isinstance(name, str) or not FEATURE_RE.match(name):
            raise Refusal(EXIT_HYGIENE, f"{where}: name {name!r} violates the kebab-case "
                                        f"vocabulary (M2 app_manifest FEATURE_RE)")
        if name in names:
            raise Refusal(EXIT_HYGIENE, f"{where}: duplicate entry name '{name}'")
        if name in excluded_tokens:
            raise Refusal(EXIT_HYGIENE, f"{where}: '{name}' is on the EXCLUDED list "
                                        f"(REFUTED/UNVERIFIED never enters the hub) -- remove it "
                                        f"from entries")
        names.append(name)
        cls = e.get("class")
        if cls not in CLASSES:
            raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): class {cls!r} not in {CLASSES}")
        ref = e.get("ledger_row_ref")
        if not isinstance(ref, str) or not ref.strip().startswith(LEDGER_NAME):
            raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): missing/foreign ledger_row_ref "
                                        f"-- verification-debt rule (§5.5): nothing enters "
                                        f"without a ledger row")
        if e.get("ledger_class") not in ("VERIFIED", "PARTIAL"):
            raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): ledger_class must be VERIFIED or "
                                        f"PARTIAL (got {e.get('ledger_class')!r})")
        st = e.get("status")
        if not isinstance(st, dict) or set(st) != set(STATUS_KEYS) or \
                any(v not in (True, False, None) for v in st.values()):
            raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): status must map "
                                        f"{list(STATUS_KEYS)} to true/false/null")
        flag = e.get("flag_gate_name")
        if cls == "core":
            if flag is not None:
                raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): core capabilities carry no "
                                            f"flag gate (they are already in the golden image)")
        else:
            if not isinstance(flag, str) or not FLAG_RE.match(flag):
                raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): flag_gate_name {flag!r} violates "
                                            f"the FM1_CAP_* convention")
            if flag in flags:
                raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): flag {flag} reused by another "
                                            f"entry -- one gate, one capability")
            flags.add(flag)
        cost = e.get("cost_class")
        if not isinstance(cost, dict) or not all(f in cost for f in COST_FIELDS):
            raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): cost_class must carry "
                                        f"{list(COST_FIELDS)}")
        for f in COST_FIELDS:
            v = cost[f]
            if v is None:
                continue                      # bare null = no cost assumed / N-A: honest
            if not isinstance(v, dict) \
                    or v.get("label") not in COST_LABELS \
                    or not isinstance(v.get("source"), str) or not v["source"].strip():
                raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): cost field {f} must be null or "
                                            f"{{value:int>=0|null, label:E|H|V, source:non-empty}} "
                                            f"-- estimates are labelled, never guessed silently; "
                                            f"value:null means 'pending measurement', stated as such")
            val = v.get("value")
            if val is not None and (not isinstance(val, int) or isinstance(val, bool) or val < 0):
                raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): cost field {f} value {val!r} "
                                            f"must be a non-negative integer or null")
        if e.get("deprecated") and not isinstance(e.get("successor"), str):
            raise Refusal(EXIT_HYGIENE, f"{where} ('{name}'): deprecated entries must name a "
                                        f"'successor' token")
        entries[name] = e

    reg["_entries"] = entries
    reg["_names"] = names
    reg["_excluded"] = excluded_tokens
    reg["_excluded_why"] = excluded_why
    return reg


# --------------------------------------------------------------- resolving ----

def resolve(tokens, reg):
    """Resolve declared feature tokens against the registry. Returns a list of
    resolved-cap dicts (declaration order preserved); raises Refusal with the
    distinct exit family on any violation. Core-surface declarations are LEGAL
    (they document intent) but contribute zero additive cost."""
    if not isinstance(tokens, list):
        raise Refusal(EXIT_USAGE, f"cap_manifest: features must be a list, got {tokens!r}")
    seen, out = set(), []
    for tok in tokens:
        if not isinstance(tok, str) or not FEATURE_RE.match(tok or ""):
            raise Refusal(EXIT_MALFORMED, f"cap_manifest: feature token {tok!r} violates the "
                                          f"lowercase kebab-case vocabulary "
                                          f"(e.g. 'hw-fft'; M2 app_manifest convention)")
        if tok in seen:
            raise Refusal(EXIT_DUPLICATE, f"cap_manifest: feature '{tok}' declared twice -- "
                                          f"duplicates are refused, never silently de-duplicated")
        seen.add(tok)
        e = reg["_entries"].get(tok)
        if e is None:
            if tok in reg.get("_excluded", set()):
                why = reg["_excluded_why"][tok]
                first = why.split(". ")[0]
                if len(first) > 160:
                    first = first[:157] + "..."
                raise Refusal(EXIT_UNKNOWN, f"cap_manifest: '{tok}' is EXCLUDED from the hub -- "
                                            f"{first}. REFUTED/UNVERIFIED claims never enter "
                                            f"(verification-debt rule, ledger §5.5)")
            hint = difflib.get_close_matches(tok, reg["_names"], n=3)
            tail = f" (did you mean: {', '.join(hint)}?)" if hint else ""
            raise Refusal(EXIT_UNKNOWN, f"cap_manifest: unknown capability '{tok}'.{tail} "
                                        f"The hub vocabulary is closed at the registry: add a "
                                        f"ledger-row-backed entry to tools/caps_registry.json "
                                        f"first (verification-debt rule, ledger §5.5)")
        if e.get("deprecated"):
            succ = e.get("successor")
            tail = f" -- use '{succ}'" if succ else ""
            raise Refusal(EXIT_DEPRECATED, f"cap_manifest: capability '{tok}' is DEPRECATED"
                                          f"{tail}; deprecated caps are refused by name")
        if e["class"] == "unrouted":
            raise Refusal(EXIT_UNROUTED, f"cap_manifest: capability '{tok}' is UNROUTED on "
                                        f"FM-1 -- silicon/SDK capability, but the board route is "
                                        f"absent (pins consumed/conflicting; ledger "
                                        f"{e['ledger_row_ref']}). Declaring it cannot build. "
                                        f"See the registry notes / bench questions.")
        out.append({
            "name": tok,
            "flag": e.get("flag_gate_name"),
            "class": e["class"],
            "ledger_row_ref": e["ledger_row_ref"],
            "ledger_class": e["ledger_class"],
            "cost_class": e["cost_class"],
            "additive": e["class"] == "gated",
        })
    return out


def account(resolved):
    """Sum the cost accounting. Two honest null forms, kept apart on purpose:
      - bare null            = no cost assumed / not applicable (silent, unflagged)
      - {"value": null, ...} = PENDING MEASUREMENT: excluded from the sums and
                               reported by name+source, so a cap cannot sneak a
                               guessed zero past the budget gates.
    Returns (sums, labels, unmeasured)."""
    sums = {f: 0 for f in COST_FIELDS}
    labels = {f: set() for f in COST_FIELDS}
    unmeasured = []
    for c in resolved:
        for f in COST_FIELDS:
            v = c["cost_class"].get(f)
            if v is None:
                continue
            if v.get("value") is None:
                if c["class"] == "gated":
                    unmeasured.append(f"{c['name']}.{f} ({v['source']})")
                continue
            sums[f] += v["value"]
            labels[f].add(v["label"])
    return sums, labels, unmeasured


def cap_report_lines(resolved, sums, labels, unmeasured):
    """Build-report lines in the house '  ok   ...' note style, ready to append
    to build.py's notes list next to the budget line (PR-2 integration)."""
    lines = []
    if not resolved:
        lines.append("caps: none declared -- default golden image (zero additive bytes)")
        return lines
    named = ", ".join(c["name"] for c in resolved)
    lines.append(f"caps: {len(resolved)} declared -> {named}")
    for c in resolved:
        bits = []
        for f in COST_FIELDS:
            v = c["cost_class"].get(f)
            if v is None or v.get("value") is None:
                continue                      # bare null / pending measurement: not a summed bit
            short = f[: -len("_bytes")] if f.endswith("_bytes") else f
            bits.append(f"{short} +{v['value']} [{v['label']}]")
        if bits:
            gate = f", {c['flag']}" if c["flag"] else ""
            lines.append(f"caps:   {c['name']} ({c['class']}{gate}): " + "; ".join(bits))
        else:
            lines.append(f"caps:   {c['name']}: no additive cost (core surface)")
    lab = lambda f: "/".join(sorted(labels[f])) if labels[f] else "-"
    lines.append(f"caps: SUM xip +{sums['xip_bytes']} B [{lab('xip_bytes')}], "
                 f"ram +{sums['ram_bytes']} B [{lab('ram_bytes')}], "
                 f"pool +{sums['pool_bytes']} B [{lab('pool_bytes')}], "
                 f"ISR-class +{sums['isr_cycles_or_frames']} [{lab('isr_cycles_or_frames')}]")
    if unmeasured:
        lines.append(f"caps: PENDING MEASUREMENT (value:null -- excluded from sums until measured, "
                     f"never silently zero): " + "; ".join(unmeasured))
    return lines


def defs_for(resolved):
    """The -D flag strings PR-2's build wiring consumes (gated caps only; core
    surfaces need no define -- they are already in the image)."""
    return [f"-D{c['flag']}=1" for c in resolved if c["additive"] and c["flag"]]


def resolve_for_build(tokens, registry_path=DEFAULT_REGISTRY):
    """Convenience wrapper for the PR-2 build.py hook: (resolved, sums, labels,
    unmeasured, defs). Raises Refusal on any violation -- fail closed."""
    reg = load_registry(registry_path)
    resolved = resolve(tokens, reg)
    sums, labels, unmeasured = account(resolved)
    return resolved, sums, labels, unmeasured, defs_for(resolved)


# -------------------------------------------------------------------- CLI -----

def cmd_list(reg):
    for name in sorted(reg["_entries"]):
        e = reg["_entries"][name]
        flag = e.get("flag_gate_name") or "-"
        print(f"{name:16s} {e['class']:8s} {flag:22s} {e['ledger_class']}")
    counts = {c: sum(1 for e in reg["_entries"].values() if e["class"] == c) for c in CLASSES}
    print(f"-- {len(reg['_entries'])} entries: " +
          ", ".join(f"{counts[c]} {c}" for c in CLASSES) +
          f"; {len(reg.get('excluded', []) or [])} excluded (REFUTED/UNVERIFIED never enter)")


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Resolve app-declared Capability Hub features against the registry "
                    "(hub stream PR-1 skeleton; see the module docstring for the refusal "
                    "exit family and the PR-2 build.py integration hook).",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--features", help="comma/space-separated declared feature tokens "
                                        "(M2 kebab-case vocabulary)")
    src.add_argument("--app-json", type=Path, help="app manifest JSON; reads its 'features' key")
    ap.add_argument("--registry", type=Path, default=DEFAULT_REGISTRY)
    ap.add_argument("--defs", action="store_true", help="also emit the -DFM1_CAP_* define strings")
    ap.add_argument("--json", action="store_true", help="machine-readable resolution (sort_keys)")
    ap.add_argument("--list", action="store_true", help="print the registry summary and exit")
    ap.add_argument("--self-check", action="store_true", help="audit registry hygiene and exit")
    a = ap.parse_args(argv)

    try:
        reg = load_registry(a.registry)
        if a.self_check:
            print(f"cap_manifest: registry hygiene OK -- {len(reg['_entries'])} entries, "
                  f"{len(reg.get('excluded', []) or [])} excluded, flags unique, every entry "
                  f"ledger-backed ({LEDGER_NAME})")
            return EXIT_OK
        if a.list:
            cmd_list(reg)
            return EXIT_OK
        if a.app_json is not None:
            try:
                meta = json.loads(a.app_json.read_text())
            except (json.JSONDecodeError, OSError) as e:
                raise Refusal(EXIT_USAGE, f"cap_manifest: app manifest unreadable ({a.app_json}): {e}")
            feats = meta.get("features", [])
            if not isinstance(feats, list):
                raise Refusal(EXIT_USAGE, f"cap_manifest: {a.app_json}: 'features' must be a list")
            tokens = feats
        elif a.features is not None:
            tokens = [t for t in re.split(r"[,\s]+", a.features.strip()) if t]
        else:
            # No declaration source given: the DEFAULT golden-image posture.
            tokens = []
        resolved = resolve(tokens, reg)
        sums, labels, unmeasured = account(resolved)
        defs = defs_for(resolved)
        if a.json:
            print(json.dumps({
                "declared": tokens,
                "resolved": [{"name": c["name"], "flag": c["flag"], "class": c["class"],
                              "ledger_row_ref": c["ledger_row_ref"],
                              "ledger_class": c["ledger_class"], "additive": c["additive"]}
                             for c in resolved],
                "sums": sums,
                "sum_labels": {f: sorted(labels[f]) for f in COST_FIELDS},
                "unmeasured_fields": unmeasured,
                "defs": defs,
            }, sort_keys=True, indent=2))
        else:
            for ln in cap_report_lines(resolved, sums, labels, unmeasured):
                print(ln)
            if a.defs:
                print("defs: " + (" ".join(defs) if defs else "(none -- default golden image)"))
        return EXIT_OK
    except Refusal as r:
        print(r.message, file=sys.stderr)
        return r.code


if __name__ == "__main__":
    sys.exit(main())
