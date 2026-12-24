#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""overlay_manifest.py — the overlay-profile resolver (hub stream PR-3).

Doctrine (owner, verbatim, backlog card t_94a8c9a7): the v0.4 audio-guarantee
gates (the 32 KiB .audio_text carve contract + the layout canary) were built
for the STOCK engine geometry and therefore reject every legitimate SubFM-1
overlay build -- an overlay REPLACES the dinghy.c engine slot wholesale, so
the stock residency list and the stock canary baseline structurally cannot
match (empirical rejection record: SubFM-1 x-wave apps/subtest/TECHNICAL.md
§17.3, read-only reference). PR-3's ruling: the gates LEARN DECLARED overlay
geometry instead of blanket-rejecting deltas -- while every security property
survives. This is NOT a disable switch:

  * the DEFAULT posture (nothing declared) is byte-identical: golden-image
    parity continues to rule (proved by the PRE/POST capture chain), and the
    stock residency list + stock canary baseline remain fully in force;
  * a declared overlay swaps WHICH audited contract the unchanged gate logic
    enforces: firmware/overlays/<name>/residency.list becomes the residency
    contract, with the SAME four loud properties (non-empty list, every name
    placed inside .audio_text, set equality against the AG_RESIDENT marks,
    no XIP/ROM calls from resident code, carve within the owner-approved
    32 KiB cap -- tools/build.py::residency_check, verbatim);
  * every measured budget gate (image slot, RAM, pool, mul64 erratum, pool
    headroom) judges an overlay build exactly as it judges a stock build;
  * the layout canary stands down for declared overlays by extending PR-2's
    declared-config precedent (canary_ok already stands it down for declared
    caps / DINGHY_DEFS / AG_NO_CARVE: flag-on geometry differs BY DESIGN and
    the parity contract covers the DEFAULT no-declaration path only). The
    overlay's audited residency list is its geometry contract; a SEPARATE
    per-overlay geometry baseline would be a second source of truth for the
    same property (drift risk), so PR-3 records bounds inside the profile
    instead (see below). The stand-down is announced in the build report --
    never silent.

DECLARATION PRECEDENCE (mirrors tools/build.py::cap_declared_tokens, PR-2,
highest first -- SubFM-1's tools/build_app.py passes overlay identity through
WITHOUT new plumbing, exactly as it will pass app.json features as --caps):

  1. --overlay NAME        CLI (build.sh forwards "$@" to tools/build.py)
  2. $FM1_OVERLAY=NAME     environment
  3. overlay.declare       lab-local declaration file at the repo root
                           (gitignored; single name, '#' comments ok)
  4. (nothing)             -> stock engine posture (the golden default)

The engine slot is SINGULAR: exactly one overlay may be declared per build.
Inside ONE source, several different names refuse (exit 2, usage) and the same
name repeated refuses (exit 5, duplicate -- never silently de-duplicated), as
in cap_manifest.py. ACROSS sources, precedence decides winner-takes-all (the
cap_declared_tokens pattern) and lower-precedence disagreements are reported
as build-note lines -- visible, not fatal.

STORAGE FORMAT (committed under firmware/overlays/<name>/ -- the contract
data home, sibling of firmware/audio_residency.list; rationale in the PR
body):

  profile.json   the audited declaration (schema 1, strict: unknown keys are
                 a hygiene refusal -- nothing smuggles in silently):
                   schema         int, must be 1
                   name           str, kebab-case, MUST equal the directory name
                   title          non-empty str
                   engine_slot    str, must be "firmware/src/dinghy.c" -- the
                                  ONLY slot PR-3 supports; other values refuse
                                  (future slots are additive schema work)
                   status         "fixture" | "candidate" | "audited"
                   audit_ref      non-empty str (ledger row / backlog card /
                                  bench evidence -- verification-debt culture:
                                  nothing enters without an attestation)
                   date_audited   str, YYYY-MM-DD
                   notes          optional str
  residency.list the overlay's SRAM-residency contract: one function name per
                 line, '#' comments and blanks ignored (SAME parse rules as
                 firmware/audio_residency.list). Names must be C identifiers;
                 duplicates refuse (exit 5); an EMPTY list refuses (exit 8) --
                 the Q1=(a) doctrine travels: the carve must carry something,
                 or the profile is not honest about its own geometry.

VOCABULARY ALIGNMENT (cross-repo, for the overseer to relay to SubFM-1):
overlay names follow the SAME open lowercase kebab-case vocabulary as
capability tokens and SubFM-1 app ids (tools/app_manifest.py APP_ID_RE /
FEATURE_RE lineage: ^[a-z0-9][a-z0-9-]*$). An app id drops straight in as its
overlay name; the hub-side registry stays closed at firmware/overlays/ (a
name with no committed profile directory is UNKNOWN, exit 4, close-match
hints offered). Production profiles (SubFM-1 subtest/twoop/x-wave and kin)
are committed during the coordinated re-pin window -- owner word pending --
audited by the recorded procedure: build the overlay, extract the placed set
from the linked image, commit it with its audit_ref; from then on the gate
enforces set equality in BOTH directions forever (drift in either direction
fails loud -- that IS the tamper detection).

LOUD DISTINCT REFUSAL EXIT FAMILY (house culture, numbered to mirror
cap_manifest.py where the semantic classes correspond; 6/7 are reserved:
cap's DEPRECATED/UNROUTED have no overlay analogue and are NEVER reused for
another meaning):

    0  OK
    2  USAGE error        bad arguments; more than one overlay name declared
                          (the engine slot is singular); profile root/dir or
                          files missing/unreadable WHEN DECLARED
    3  MALFORMED          overlay name violates the kebab-case vocabulary;
                          residency.list line is not a C identifier;
                          profile.json is not valid JSON / wrong JSON type
    4  UNKNOWN overlay    no firmware/overlays/<name>/ directory (close-match
                          suggestions offered, as in cap_manifest)
    5  DUPLICATE          same overlay name declared twice, or the same
                          function listed twice in residency.list
    6  MISMATCH (build)   declared expectations contradict the LINKED image:
                          the residency gate fired under a declared overlay
                          (tampered/stale audited list vs placed set, carve
                          over cap, XIP call from resident code). Raised by
                          tools/build.py post-link; this module defines the
                          code so the family lives in one place.
    8  REGISTRY HYGIENE   the profile data violates its own contract beyond
                          syntax: missing/extra keys, bad schema version,
                          name != directory, empty residency.list, bad
                          status/audit_ref/date form, unsupported engine_slot

Usage:
  tools/overlay_manifest.py --resolve NAME [--json]   # validate one profile
  tools/overlay_manifest.py --list                    # committed profiles
  tools/overlay_manifest.py --self-check              # hygiene audit of all

Determinism: identical inputs produce byte-identical stdout (sorted where
unordered, declaration order preserved elsewhere, JSON emitted with
sort_keys) -- the same contract cap_manifest.py ships under.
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
EXIT_MISMATCH = 6        # post-link, raised by tools/build.py (family lives here)
EXIT_HYGIENE = 8

# Mirrors cap_manifest.FEATURE_RE (and the SubFM-1 app-id vocabulary): open
# lowercase kebab-case. Kept as a literal copy ON PURPOSE -- drift between the
# tools is caught by tests/caps/overlay_test.py's vocabulary-alignment check.
NAME_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")
# Residency contract lines name C functions (same shape as the stock list).
IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")

OVERLAY_ROOT = Path(__file__).resolve().parents[1] / "firmware" / "overlays"
ENGINE_SLOT = "firmware/src/dinghy.c"      # the only slot PR-3 supports
SCHEMA = 1
STATUSES = ("fixture", "candidate", "audited")
REQUIRED_KEYS = ("schema", "name", "title", "engine_slot", "status",
                 "audit_ref", "date_audited")
OPTIONAL_KEYS = ("notes",)


class Refusal(Exception):
    """A loud refusal carrying its own exit code from the family above."""

    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


# ---------------------------------------------------------------- profile ----

def validate_name(name):
    """Kebab-case vocabulary check for a declared overlay name (exit 3)."""
    if not isinstance(name, str) or not NAME_RE.match(name or ""):
        raise Refusal(EXIT_MALFORMED,
                      f"overlay: name {name!r} violates the lowercase kebab-case "
                      f"vocabulary (e.g. 'subtest'; same vocabulary as capability "
                      f"tokens and SubFM-1 app ids)")
    return name


def parse_residency_list(path):
    """Parse an overlay residency.list with the STOCK list's rules (one name
    per line, '#' comments, blanks ignored); identifiers only (exit 3), no
    duplicates (exit 5), never empty (exit 8 -- Q1=(a) doctrine travels)."""
    path = Path(path)
    if not path.is_file():
        raise Refusal(EXIT_USAGE, f"overlay: residency list not found: {path}")
    try:
        text = path.read_text()
    except OSError as e:
        raise Refusal(EXIT_USAGE, f"overlay: residency list unreadable ({path}): {e}")
    names, seen = [], set()
    for ln in text.splitlines():
        s = ln.split("#", 1)[0].strip()
        if not s:
            continue
        if not IDENT_RE.match(s):
            raise Refusal(EXIT_MALFORMED,
                          f"overlay: {path}: '{s}' is not a C identifier -- a "
                          f"residency list names FUNCTIONS (one per line, '#' "
                          f"comments and blanks ignored, as in "
                          f"firmware/audio_residency.list)")
        if s in seen:
            raise Refusal(EXIT_DUPLICATE,
                          f"overlay: {path}: function '{s}' listed twice -- "
                          f"duplicates are refused, never silently de-duplicated")
        seen.add(s)
        names.append(s)
    if not names:
        raise Refusal(EXIT_HYGIENE,
                      f"overlay: {path} names ZERO functions -- an empty residency "
                      f"list fails by design (Q1=(a): the carve must carry the "
                      f"engine hot path; a profile that claims no residency is "
                      f"not honest about its own geometry)")
    return names


def load_profile(name, root=OVERLAY_ROOT):
    """Resolve + hygiene-validate firmware/overlays/<name>/. Returns the
    profile dict with 'residency' (parsed names) and 'dir' attached. Any
    violation raises Refusal with its family code -- fail closed."""
    root = Path(root)
    validate_name(name)
    if not root.is_dir():
        raise Refusal(EXIT_USAGE,
                      f"overlay: profile root not found: {root} -- no overlay "
                      f"profiles are committed in this tree")
    d = root / name
    if not d.is_dir():
        try:
            known = sorted(q.name for q in root.iterdir() if q.is_dir())
        except OSError:
            known = []
        hint = difflib.get_close_matches(name, known, n=3)
        tail = f" (did you mean: {', '.join(hint)}?)" if hint else ""
        raise Refusal(EXIT_UNKNOWN,
                      f"overlay: unknown overlay '{name}'.{tail} Overlays are "
                      f"committed profiles under firmware/overlays/ (attested by "
                      f"their audit_ref); add one -- or fix the declaration -- "
                      f"first. Committed now: {', '.join(known) if known else '(none)'}")
    pj = d / "profile.json"
    if not pj.is_file():
        raise Refusal(EXIT_USAGE, f"overlay: {d}: profile.json is missing")
    try:
        prof = json.loads(pj.read_text())
    except (json.JSONDecodeError, OSError) as e:
        raise Refusal(EXIT_MALFORMED, f"overlay: {pj} is not valid JSON: {e}")
    if not isinstance(prof, dict):
        raise Refusal(EXIT_MALFORMED, f"overlay: {pj} must contain a JSON object")

    where = f"overlay: {pj}"
    unknown = sorted(set(prof) - set(REQUIRED_KEYS) - set(OPTIONAL_KEYS))
    if unknown:
        raise Refusal(EXIT_HYGIENE, f"{where}: unknown key(s) {unknown} -- "
                                    f"the schema is strict so nothing smuggles in "
                                    f"silently")
    missing = sorted(set(REQUIRED_KEYS) - set(prof))
    if missing:
        raise Refusal(EXIT_HYGIENE, f"{where}: missing required key(s): {missing}")
    if prof["schema"] != SCHEMA or isinstance(prof["schema"], bool):
        raise Refusal(EXIT_HYGIENE, f"{where}: schema must be {SCHEMA} "
                                    f"(got {prof['schema']!r})")
    if prof["name"] != name:
        raise Refusal(EXIT_HYGIENE, f"{where}: name {prof['name']!r} != directory "
                                    f"name {name!r} -- a profile speaks for itself "
                                    f"and for itself alone")
    validate_name(prof["name"])
    for k in ("title", "audit_ref"):
        v = prof[k]
        if not isinstance(v, str) or not v.strip():
            raise Refusal(EXIT_HYGIENE, f"{where}: {k} must be a non-empty string "
                                        f"(verification-debt culture: nothing enters "
                                        f"without an attestation)")
    if prof["engine_slot"] != ENGINE_SLOT:
        raise Refusal(EXIT_HYGIENE, f"{where}: engine_slot must be {ENGINE_SLOT!r} "
                                    f"-- PR-3 supports the engine slot only; other "
                                    f"values are additive schema work, not a silent "
                                    f"pass")
    if prof["status"] not in STATUSES:
        raise Refusal(EXIT_HYGIENE, f"{where}: status must be one of {STATUSES} "
                                    f"(got {prof['status']!r}) -- 'fixture' profiles "
                                    f"are test assets, never shipping attestations")
    if not isinstance(prof["date_audited"], str) or not DATE_RE.match(prof["date_audited"]):
        raise Refusal(EXIT_HYGIENE, f"{where}: date_audited must be YYYY-MM-DD "
                                    f"(got {prof['date_audited']!r})")
    if "notes" in prof and not isinstance(prof["notes"], str):
        raise Refusal(EXIT_HYGIENE, f"{where}: notes must be a string when present")

    rlist = d / "residency.list"
    prof = dict(prof)
    prof["dir"] = str(d)
    prof["residency"] = parse_residency_list(rlist)
    return prof


def none_report_lines(stock_count):
    """The DEFAULT-posture note (nothing declared): one line, house style, stating
    plainly that the STOCK contract is in force -- the anti-false-green witness that
    PR-3 did not disable anything. Appended to build.py's notes next to the budget
    lines; never replaces a measured gate."""
    return [f"overlay: none declared -- STOCK engine posture: firmware/audio_residency.list "
            f"({stock_count} function(s)) is the enforced residency contract; the gates judge "
            f"the stock contract verbatim (zero overlay effect)"]


def report_lines(prof, source):
    """Build-report lines in the house '  ok   ...' note style, ready to append
    to build.py's notes next to the residency/budget lines. These FEED the
    report; they never replace a measured gate (PR-2 feed discipline)."""
    lines = [f"overlay: {prof['name']} declared ({source}) -- engine-slot contract "
             f"{prof['dir']}/ (status {prof['status']}, audited {prof['date_audited']})"]
    lines.append(f"overlay:   residency contract: {len(prof['residency'])} function(s): "
                 + ", ".join(prof["residency"]))
    lines.append(f"overlay:   audit_ref: {prof['audit_ref']}")
    lines.append("overlay:   stock firmware/audio_residency.list stays a tree-health "
                 "invariant (parsed and required non-empty, NOT enforced, for this build); "
                 "the audited overlay list above IS the enforced residency contract")
    return lines


# -------------------------------------------------------------------- CLI ----

def cmd_list(root):
    root = Path(root)
    if not root.is_dir():
        print(f"overlay_manifest: no profiles committed (root not found: {root})")
        return EXIT_OK
    names = sorted(p.name for p in root.iterdir() if p.is_dir())
    if not names:
        print("overlay_manifest: no profiles committed under firmware/overlays/")
        return EXIT_OK
    for n in names:
        try:
            p = load_profile(n, root)
            print(f"{n:24s} {p['status']:10s} {len(p['residency']):3d} function(s)  "
                  f"audited {p['date_audited']}  ({p['title'][:48]})")
        except Refusal as r:
            print(f"{n:24s} REFUSAL exit {r.code}: {r.message}")
    print(f"-- {len(names)} committed profile dir(s); --list validates each "
          f"(a REFUSAL row is a loud finding, not a crash)")
    return EXIT_OK


def cmd_self_check(root):
    root = Path(root)
    if not root.is_dir():
        print(f"overlay_manifest: self-check OK (vacuous) -- no profile root: {root}")
        return EXIT_OK
    names = sorted(p.name for p in root.iterdir() if p.is_dir())
    bad = 0
    for n in names:
        try:
            p = load_profile(n, root)
            print(f"  ok   {n}: schema {p['schema']}, status {p['status']}, "
                  f"{len(p['residency'])} resident function(s), slot {p['engine_slot']}")
        except Refusal as r:
            bad += 1
            print(f"  FAIL {n}: exit {r.code}: {r.message}", file=sys.stderr)
    print(f"overlay_manifest: self-check {'FAILED' if bad else 'OK'} -- "
          f"{len(names)} profile(s), {bad} violation(s)")
    return 1 if bad else EXIT_OK


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Resolve + validate declared overlay profiles (hub PR-3: the "
                    "overlay-aware residency-gate unlock). See the module docstring "
                    "for the storage format and the refusal exit family.",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--resolve", metavar="NAME", help="validate one profile and print it")
    ap.add_argument("--root", type=Path, default=OVERLAY_ROOT,
                    help="profile root (default: firmware/overlays/)")
    ap.add_argument("--json", action="store_true", help="machine-readable output (sort_keys)")
    ap.add_argument("--list", action="store_true", help="print committed profiles and exit")
    ap.add_argument("--self-check", action="store_true", help="hygiene-audit every profile and exit")
    a = ap.parse_args(argv)

    try:
        if a.self_check:
            return cmd_self_check(a.root)
        if a.list:
            return cmd_list(a.root)
        if a.resolve is None:
            raise Refusal(EXIT_USAGE, "overlay_manifest: give --resolve NAME, --list "
                                      "or --self-check")
        prof = load_profile(a.resolve, a.root)
        if a.json:
            out = {k: v for k, v in prof.items()}
            print(json.dumps(out, sort_keys=True, indent=2))
        else:
            for ln in report_lines(prof, "(cli --resolve)"):
                print(ln)
        return EXIT_OK
    except Refusal as r:
        print(r.message, file=sys.stderr)
        return r.code


if __name__ == "__main__":
    sys.exit(main())
