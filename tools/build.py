#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Build SubCore (the FM-1 core base, on Felucca / SLOOP's platform): the app, the update loader and an installable .fwsc package.

  tools/build.py [--release X.Y[-suffix]] [--board fm1|smk37] [--model pro|elite|mke]
                 [--caps TOKENS] [--overlay NAME]

(--caps: Capability Hub declared features, PR-2; --overlay: declared overlay
profile whose audited residency.list becomes the enforced SRAM-residency
contract, PR-3; both default to nothing == the golden-image posture. See
docs/CAPABILITIES.md.)

Outputs in build/: dinghy.bin (app), loader/ota.bin (update loader),
dinghy.fwsc (package). See README.md for the toolchain and the SDK.

--board smk37 (or BOARD=smk37) builds for the M-Vave SMK-37 (docs/SMK37.md): -DBOARD_SMK37=1 for the app and the
loader, identity SMK-37 Pro_990 (release X.Y: SMK-37 Pro_99Y), the SMK flash layout (fm1pkg_make.py, app slot
0x97400), the package build/dinghy-smk37.fwsc. --model elite / mke (or MODEL=) with smk37: the same build under the
SMK-37 Elite's or the MKE-P37's model name (identity, loader and update record; -DSMK_MODEL), so M-Vave's updater
still takes that unit's factory package: dinghy-smk37-elite.fwsc, -mke.fwsc. The default stays the FM-1.

The JieLi toolchain is Linux x86-64 only. JIELI_TOOLCHAIN points at it; on
macOS (or with JIELI_DOCKER=1) each tool runs in a linux/amd64 container.
"""
import argparse
import hashlib
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
FW = SRC / "firmware"
OUT = SRC / "build"
GEN = OUT / "gen"
LDR = OUT / "loader"
sys.path.insert(0, str(SRC / "tools"))
import fm1pkg_make  # noqa: E402
import lz4blk  # noqa: E402
import cap_manifest  # noqa: E402   # Capability Hub PR-1 resolver; PR-2 hooks below consume it
import overlay_manifest  # noqa: E402   # hub PR-3: declared overlay profiles (firmware/overlays/)

APP_XIP = 0x02000120                # app.bin offset 0 in the XIP map; the SPL jumps here
APP_SLOT = fm1pkg_make.APP_SLOT
LOADER_LOAD = 0x01C0A800
LOADER_NAME = b"usb_hid_ota.bin"    # the file name the SPL looks for
DOCKER_IMAGE = os.environ.get("JIELI_DOCKER_IMAGE", "debian:bookworm-slim")
CFLAGS = ["-Os", "-ffunction-sections", "-fno-builtin", "-Wall", "-Wno-unused-function"]   # keep -Os: with -O2 (unity
                                    # build, usb.c inside) the FM-1's USB-MIDI IN babbled on the device (OberVave, 2026-10-13)
LINE = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} )+)\s*\t(.*)$")

# SDK files of AC79NN_SDK_V1.2.1_2023-12-13 (the tested version)
SDK_SHA256 = {
    "uboot.boot": "4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4",
    "cfg_tool.bin": "276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b",
    "cfg/eq_cfg_hw.bin": "41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d",
}

RESIDENCY = FW / "audio_residency.list"   # Audio Guarantee Phase-1 SRAM carve contract (owner Q1=(a), 2026-12-23)
AUDIO_CAP = 32 * 1024                     # the owner-approved initial carve ceiling; EXP-1 may revisit, never silently
BOARD = "fm1"                       # fm1 (default) or smk37: BOARD env or --board
MODEL = "pro"                       # smk37 model name (pro/elite/mke): identity + loader record
# STANDALONE IDENTITY — owner-chosen family FM-1_07x per docs/APPS-INTERFACE.md
# §decision-log (decision 2026-12-23: dev FM-1_070, releases FM-1_07Y; evidence: all
# ten minors 070-079 verified FREE on the live hub catalog — SubFM-1-sys
# tools/make_catalog.py --check-identities, sweep + confirm runs of 2026-12-23; the
# SMK-37 prefixes stay, SMK-37 Pro_99x verified free). These literals remain BYTE-EXACT
# overlay anchors: SubFM-1's tools/build_app.py patches them by exact match, values
# included, and carries a generation table (ANCHOR_GENERATIONS) so trees pinned to
# older tags keep building — an anchor from no known generation, or two generations
# mixed in one tree, fails every overlay build loudly (exit 3), never silently. Any
# future repoint is again ONE coordinated two-repo edit: the new default here + the
# new literal appended to the builder's table, in the same window (SubFM-1
# docs/BUILDING.md, "Anchor generations").
BOARD_PREFIX = {"fm1": "FM-1_07", "smk37": "SMK-37 Pro_99"}   # identity: prefix + minor (0: a dev build)
BOARD_DEFS = {"fm1": [], "smk37": ["-DBOARD_SMK37=1"]}
MODELS = {"pro": "SMK-37 Pro", "elite": "SMK-37 Elite", "mke": "MKE-P37"}   # smk37: one keyboard, three names
DATA_FAMILY = "TWOOP"              # PLACEHOLDER owner tag for the SMK store (store.h): 1..7 of A-Z 0-9. Your fork: your own — docs/APPS-INTERFACE.md
SCREEN_NAME = "TWO OP"                 # PLACEHOLDER name on the update loader's screen (FM-1, ldr_screen.c: one line, in SCREEN_COLOUR). Your fork: your own
SCREEN_COLOUR = 0x471A              # PLACEHOLDER loader colour (turquoise). Your fork: your own
SCREEN_COLOUR2 = 0x755F             # second loader colour (blue #70AAFF): passed to the loader build; the neutral loader screen draws one colour only. Kept as an overlay anchor.
PRODUCT = "FM-1_070"                # owner-chosen dev identity — family FM-1_07x per docs/APPS-INTERFACE.md §decision-log; FROZEN byte-exact overlay anchor (moves only inside a coordinated two-repo window with the builder's ANCHOR_GENERATIONS table). The installer's FM-1_9NN resume path keys off the loader's FIXED self-name (ota-FM-1_900, firmware/loader/loader.c), not this constant.
VERSION = None                      # APP_VER for release builds


def toolchain():
    tc = os.environ.get("JIELI_TOOLCHAIN")
    if not tc or not (Path(tc) / "pi32v2" / "bin" / "clang").exists():
        raise SystemExit("JIELI_TOOLCHAIN must point at the JieLi Linux toolchain "
                         "(the directory with pi32v2/ and common/; see tools/get_toolchain.sh)")
    return Path(tc).resolve()


def use_docker():
    native = platform.system() == "Linux" and platform.machine() in ("x86_64", "AMD64")
    return os.environ.get("JIELI_DOCKER", "0" if native else "1") == "1"


def tc(tool, *args):
    """run a toolchain binary (pi32v2/bin/..., common/bin/...) with cwd SRC; paths relative to SRC"""
    rel = [str(Path(a).resolve().relative_to(SRC)) if isinstance(a, Path) else a for a in args]
    if tool == "cc":                # the toolchain's cc wrapper needs python3; call clang directly
        tool, rel = "pi32v2/bin/clang", ["-target", "pi32v2", *rel]
    if use_docker():
        cmd = ["docker", "run", "--rm", "--platform", "linux/amd64", "-v", f"{SRC}:/work",
               "-v", f"{toolchain()}:/opt/jieli:ro", "-w", "/work", DOCKER_IMAGE, f"/opt/jieli/{tool}", *rel]
    else:
        cmd = [str(toolchain() / tool), *rel]
    r = subprocess.run(cmd, cwd=SRC, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit(f"build: {tool} failed")
    if r.stderr.strip():
        sys.stderr.write(r.stderr)
    return r.stdout


def tc_all(*cmds):
    with ThreadPoolExecutor(len(cmds)) as ex:
        return list(ex.map(lambda c: tc(*c), cmds))


# ---- update loader

def crc16(d, c=0):
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
        c &= 0xFFFF
    return c


def ldr_head(dcrc, a, b, attr, name):
    body = struct.pack("<HIIBBH16s", dcrc, a, b, attr, 0, 0, name)
    return struct.pack("<H", crc16(body)) + body


def ldr_wrap(image):
    """ota.bin = outer JLFS head (32 B) + inner head (32 B, load address) +
    blocks [clen u32][dlen u32][LZ4 block], dlen 4096 except the last"""
    blocks = bytearray()
    for i in range(0, len(image), 4096):
        raw = image[i:i + 4096]
        c = lz4blk.compress(raw)
        if len(c) > 4096 or lz4blk.decompress(c) != raw:
            raise SystemExit(f"loader: block {i // 4096} does not compress below 4096 B")
        blocks += struct.pack("<II", len(c), len(raw)) + c
    inner = ldr_head(crc16(image), len(image), LOADER_LOAD, 0, LOADER_NAME)
    body = inner + bytes(blocks)
    return ldr_head(crc16(body), 0x20, len(body), 0x41, LOADER_NAME) + body


def build_loader():
    LDR.mkdir(parents=True, exist_ok=True)
    src = FW / "loader"
    flags = [*CFLAGS, *BOARD_DEFS[BOARD], "-Ifirmware/hal", "-Ifirmware/src", f'-DLDR_NAME="{SCREEN_NAME}"',
             f"-DLDR_COLOUR={SCREEN_COLOUR:#x}u", f"-DLDR_COLOUR2={SCREEN_COLOUR2:#x}u"]
    tc_all(("cc", "-c", src / "crt0_ldr.S", "-o", LDR / "crt0_ldr.o"),
           ("cc", *flags, "-c", src / "loader.c", "-o", LDR / "loader.o"))
    elf = LDR / "loader.elf"
    tc("pi32v2/bin/ld", "--gc-sections", "-e", "_start", "-T", src / "loader.ld",
       LDR / "crt0_ldr.o", LDR / "loader.o", "-o", elf)
    _, dis, hdr, syms = tc_all(("common/bin/objcopy", "-O", "binary", "-j", ".text", elf, LDR / "loader.bin"),
                               ("common/bin/objdump", "-d", elf),
                               ("common/bin/objdump", "-h", elf),
                               ("common/bin/objdump", "-t", elf))
    (LDR / "loader.dis").write_text(dis)
    for ln in hdr.splitlines():     # the loader rewrites the flash: nothing may run from XIP
        p = ln.split()
        if len(p) > 4 and p[1].startswith(".") and int(p[3], 16) >= 0x02000000 and int(p[2], 16):
            raise SystemExit(f"loader: section {p[1]} at {p[3]} is outside RAM")
    image = (LDR / "loader.bin").read_bytes()
    if not image or len(image) > 0x14000:
        raise SystemExit("loader: image empty or too big")
    ota = ldr_wrap(image)
    (LDR / "ota.bin").write_bytes(ota)
    bss = [int(ln.split()[0], 16) for ln in syms.splitlines() if ln.rstrip().endswith("_bss_end")]
    print(f"loader: image {len(image)} B at {LOADER_LOAD:#x}" + (f", bss end {bss[0]:#x}" if bss else ""))
    print(f"loader: ota.bin {len(ota)} B")
    return ota


# ---- app

def fw_ld_script(no_carve):
    """Return the linker script path for this build. Real builds use firmware/app.ld UNCHANGED
    (zero divergence -- the Audio Guarantee carve lives in the committed script). For the
    AG_NO_CARVE=1 negative control we hand ld a copy with the .audio_text block removed, so the
    link never references _at_start/_at_end/_at_load (fm1_guard.h and platform.c gate those reads
    on AG_RESIDE, which this build does not define) and the RESIDENCY CHECK -- not a stray
    LOADADDR-of-a-discarded-section error -- is what fails the build loudly."""
    if not no_carve:
        return FW / "app.ld"
    txt = (FW / "app.ld").read_text()
    stripped = re.sub(r"[ \t]*/\*AUDIO_TEXT\*/\n"                      # the marker comment
                     r"[ \t]*\.audio_text[^\n]*\n"                     # the section body
                     r"[ \t]*_at_load[^\n]*\n", "", txt)
    if stripped == txt:
        raise SystemExit("app.ld: the /*AUDIO_TEXT*/ carve block was not found to strip "
                         "(AG_NO_CARVE negative control needs it)")
    ld = OUT / "app_nocarve.ld"
    ld.write_text(stripped)
    return ld


def residency_list():
    """The build-enforced SRAM-residency contract (owner decision Q1=(a), AUDIO-GUARANTEE-SPEC.md
    §2 Phase 1f): one function name per line, # comments and blanks ignored. Empty/stale lists are
    a BUILD FAILURE, never a silent pass -- an empty list means the carve was abandoned, and a
    stale one means a renamed/inlined-away function the engine still calls from the hot path."""
    if not RESIDENCY.exists():
        raise SystemExit(f"residency: {RESIDENCY} is missing -- the Audio Guarantee carve contract "
                         f"is mandatory (owner Q1=(a)); refusing to build without it")
    names = []
    for ln in RESIDENCY.read_text().splitlines():
        s = ln.split("#", 1)[0].strip()
        if s:
            names.append(s)
    if not names:
        raise SystemExit(f"residency: {RESIDENCY} names ZERO functions -- an empty residency list "
                         f"fails the build by design (Q1=(a): the carve must carry the engine hot "
                         f"path). Restore the provisional list or land EXP-1 data first.")
    return names


def residency_check(syms, at_dis, listed, list_label="audio_residency.list"):
    """Enforce the residency contract against the LINKED image. Four loud failures, each naming
    the offender: (1) a listed function whose symbol is absent or lands OUTSIDE .audio_text
    (renamed / inlined away / mark dropped); (2) an AG_RESIDENT-marked symbol absent from the
    list (set equality -- a mark with no contract entry); (3) resident code calling into XIP or
    chip ROM (the melodee-style rejection: the flash driver runs with the flash busy, so a call
    out of SRAM into XIP would stall the audio ISR mid-render); (4) a non-empty carve over the
    owner-approved cap. Returns (errors, notes).

    hub PR-3: the gate logic is UNCHANGED -- `listed` may come from a declared overlay profile's
    audited firmware/overlays/<name>/residency.list instead of the stock list (`list_label` only
    steers the message text, so stock builds print byte-identical notes). Learn the declared
    geometry, never sleep: every property below fires exactly as loud under an overlay."""
    errors, notes = [], []

    def symaddr(name):
        m = re.search(r"^([0-9a-f]+)\s+\w\s+\S+\s+\S+\s+" + re.escape(name) + r"$", syms, re.M)
        if not m:   # tolerate objdump -t column variance: fall back to the loose builder form
            m = re.search(r"^([0-9a-f]+) .*[\t ]" + re.escape(name) + r"$", syms, re.M)
        return int(m.group(1), 16) if m else None

    at_start, at_end = symaddr("_at_start"), symaddr("_at_end")
    placed = {}     # name -> addr for every symbol the linker put INSIDE .audio_text
    if at_start is not None and at_end is not None and at_end > at_start:
        hexre = re.compile(r"^[0-9a-f]+$")
        idre = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
        for ln in syms.splitlines():            # tolerant objdump -t parse: <addr> .. <name>,
            parts = ln.split()                  # whatever the column layout; membership decided
            if len(parts) < 4 or not hexre.match(parts[0]):   # by ADDRESS RANGE, not by column
                continue
            nm = parts[-1]
            if not idre.match(nm) or nm.startswith("_"):
                continue                        # _at_start & kin live AT the bounds, not in it
            a = int(parts[0], 16)
            if at_start <= a < at_end:
                placed[nm] = a
    carve_bytes = (at_end - at_start) if (at_start is not None and at_end is not None) else 0

    # (1)+(2) set equality between the contract list and what actually resides
    missing = [n for n in listed if n not in placed]
    unlisted = sorted(set(placed) - set(listed))
    if missing:
        errors.append(f"residency: {len(missing)} listed function(s) did NOT land in .audio_text "
                      f"(renamed? inlined away? AG_RESIDENT mark dropped?): {', '.join(missing[:8])}"
                      + (" ..." if len(missing) > 8 else ""))
    if unlisted:
        errors.append(f"residency: {len(unlisted)} AG_RESIDENT-marked symbol(s) are NOT in "
                      f"{list_label} (set equality required): {', '.join(unlisted[:8])}")
    if carve_bytes > AUDIO_CAP:
        errors.append(f"residency: .audio_text is {carve_bytes} B, over the owner-approved cap "
                      f"{AUDIO_CAP} B (Q1=(a)) -- trim the list or renegotiate the cap with the owner")
    if not placed and listed:
        errors.append(f"residency: .audio_text is EMPTY/absent but the list names {len(listed)} "
                      f"function(s) -- the carve is disabled (AG_NO_CARVE=1?) or every mark went "
                      f"inert; a non-empty contract with an empty section fails the build by design")

    # (3) melodee-style rejection: no control flow from resident SRAM code into XIP or chip ROM
    if at_dis:
        xip_lo, rom_lo, rom_hi = 0x02000000, 0xFFC00000, 0xFFD00000
        for ln in at_dis.splitlines():
            mm = LINE.match(ln)
            if not mm:
                continue
            body = mm.group(3)
            if not re.search(r"\bcall\b|\bjal\b|\bba\b|\bbl\b", body):
                continue
            for v in re.findall(r"<[^:>]*:\s*([0-9a-f]+)\s*>", body):
                val = int(v, 16) & 0xFFFFFFFF
                if (xip_lo <= val < xip_lo + 0x100000) or (rom_lo <= val < rom_hi):
                    errors.append(f"residency: resident code calls into {'XIP' if val < rom_lo else 'ROM'} "
                                  f"{val:#010x} -- SRAM code must not transfer control into flash "
                                  f"(it runs while the flash is busy): {body.strip()[:72]}")
                    break
    notes.append(f"residency: {len(placed)}/{len(listed)} listed functions resident in .audio_text "
                 f"({carve_bytes} B of {AUDIO_CAP} B cap); no XIP/ROM calls from SRAM code"
                 if not errors else f"residency: FAILED ({len(errors)} problem(s))")
    return errors, notes


def layout_dump(syms, img_len, hdr):
    """Write build/layout.json: the audio-path section addresses/sizes + the key symbol values,
    so tools/check_layout_canary.py can hash placement across builds and FAIL on an undocumented
    shift (the JIANT 0.9.10 lesson: a +6 KB relayout silently moved XIP render code and cost
    94 % load). Pure observation -- never fails the build itself."""
    import json
    def symaddr(name):
        m = re.search(r"^([0-9a-f]+) .*[\t ]" + re.escape(name) + r"$", syms, re.M)
        return int(m.group(1), 16) if m else None
    sections = {}
    for ln in hdr.splitlines():                       # pi32v2 objdump -h: Idx Name Size Address Types
        p = ln.split()
        if len(p) >= 4 and p[1].startswith(".") and re.fullmatch(r"[0-9a-f]+", p[2]):
            sections[p[1]] = [int(p[2], 16), int(p[3], 16), " ".join(p[4:])]
    doc = {"board": BOARD, "model": MODEL, "image_bytes": img_len, "sections": sections,
           "symbols": {n: symaddr(n) for n in
                       ("_etext", "_rt_start", "_rt_end", "_at_start", "_at_end", "_data_start",
                        "_bss_end", "_pool_start", "_pool_end", "_ustack_lo", "_sstack_top",
                        "app_audio", "sine", "fm1_alnk0_irq")}}
    (OUT / "layout.json").write_text(json.dumps(doc, indent=1, sort_keys=True) + "\n")


def cap_declared_tokens(a=None):
    """Capability Hub PR-2: the declared-feature list for THIS build.

    Sources, highest precedence first (documented in docs/CAPABILITIES.md):
      1. --caps TOKENS        CLI, comma/space separated
      2. $FM1_CAPS            environment, comma/space separated
      3. caps.declare         lab-local declaration file at the repo root
                              (gitignored; tokens, # comments, blank lines ok)
      4. (nothing)            -> [] == the DEFAULT golden-image posture

    App-side app.json feature declarations arrive through SubFM-1 coordination
    (its builder will pass them down as --caps); this repo never reads another
    project's manifests itself."""
    cli = getattr(a, "caps", None) if a is not None else None
    if cli is not None:
        return [t for t in re.split(r"[,\s]+", cli.strip()) if t], "--caps"
    env = os.environ.get("FM1_CAPS")
    if env is not None and env.strip():
        return [t for t in re.split(r"[,\s]+", env.strip()) if t], "$FM1_CAPS"
    declare = SRC / "caps.declare"
    if declare.is_file():
        toks = []
        for ln in declare.read_text().splitlines():
            s = ln.split("#", 1)[0].strip()
            if s:
                toks += [t for t in re.split(r"[,\s]+", s) if t]
        return toks, "caps.declare"
    return [], "(none)"


def cap_resolve(tokens):
    """Resolve declared tokens through the PR-1 resolver, preserving its loud
    refusal family end-to-end: a Refusal exits the build with the resolver's OWN
    code (usage->2 .. hygiene->8), message prefixed with the declaration source.
    Returns (resolved, sums, labels, unmeasured, defs) on success -- the exact
    tuple cap_manifest.resolve_for_build documents for this hook."""
    try:
        return cap_manifest.resolve_for_build(tokens)
    except cap_manifest.Refusal as r:
        sys.stderr.write(f"caps: {r.message}\n")
        raise SystemExit(r.code)


def overlay_declared(a=None):
    """Hub PR-3: the declared overlay profile name for THIS build -- the engine-slot
    identity an app overlay replaces firmware/src/dinghy.c with.

    Sources, highest precedence first (THE SAME winner-takes-all pattern
    cap_declared_tokens ships under, so SubFM-1's tools/build_app.py can hand
    overlay identity over without new plumbing; docs/CAPABILITIES.md
    'Overlay declarations'):
      1. --overlay NAME       CLI, comma/space separated (single name expected)
      2. $FM1_OVERLAY         environment
      3. overlay.declare      lab-local declaration file at the repo root
                              (gitignored; one name, '#' comments ok)
      4. (nothing)            -> (None, "(none)") == the STOCK engine posture

    The engine slot is SINGULAR: one winning source may name exactly ONE
    overlay. Several different names inside one source refuse (exit 2, usage);
    the same name repeated inside one source refuses (exit 5, duplicate --
    never silently de-duplicated). Lower-precedence sources that disagree with
    the winner are reported as NOTES (visibility, not fatality): precedence
    decides, exactly as it decides for --caps."""
    def split_toks(raw):
        return [t for t in re.split(r"[,\s]+", raw.strip()) if t]

    decls = []                       # (label, tokens) in precedence order
    cli = getattr(a, "overlay", None) if a is not None else None
    if cli is not None and cli.strip():
        decls.append(("--overlay", split_toks(cli)))
    env = os.environ.get("FM1_OVERLAY")
    if env is not None and env.strip():
        decls.append(("$FM1_OVERLAY", split_toks(env)))
    declare = SRC / "overlay.declare"
    if declare.is_file():
        toks = []
        for ln in declare.read_text().splitlines():
            s = ln.split("#", 1)[0].strip()
            if s:
                toks += split_toks(s)
        if toks:
            decls.append(("overlay.declare", toks))
    if not decls:
        return None, "(none)"

    label, toks = decls[0]           # precedence decides the winner
    uniq = sorted(set(toks))
    if len(uniq) > 1:
        sys.stderr.write(f"overlay: {label} names {len(uniq)} different overlays "
                         f"({', '.join(uniq)}) -- the engine slot is SINGULAR, one "
                         f"overlay per build\n")
        raise SystemExit(overlay_manifest.EXIT_USAGE)
    if len(toks) > 1:
        sys.stderr.write(f"overlay: '{toks[0]}' declared twice via {label} -- "
                         f"duplicates are refused, never silently de-duplicated\n")
        raise SystemExit(overlay_manifest.EXIT_DUPLICATE)
    for lower_label, lower_toks in decls[1:]:
        if sorted(set(lower_toks)) != uniq:
            print(f"  note overlay: {lower_label}={','.join(sorted(set(lower_toks)))} "
                  f"not used ({label} wins by precedence)")
    return toks[0], label


def overlay_resolve(name, source):
    """Resolve + hygiene-validate the declared overlay profile through the PR-3
    resolver, preserving its loud refusal family end-to-end: a Refusal exits the
    build with the resolver's OWN code (usage->2 malformed->3 unknown->4
    duplicate->5 hygiene->8), message naming the declaration source. Post-link,
    a residency mismatch under a declared overlay exits 6 (MISMATCH). Returns the
    validated profile dict, or None for the stock posture."""
    if name is None:
        return None
    try:
        prof = overlay_manifest.load_profile(name)
    except overlay_manifest.Refusal as r:
        msg = r.message[len("overlay: "):] if r.message.startswith("overlay: ") else r.message
        sys.stderr.write(f"overlay [{source}]: {msg}\n")
        raise SystemExit(r.code)
    return prof


def cap_gate_feed(resolved, sums, labels, unmeasured, img_len, ram_used, pool_used, cap_defs=()):
    """Cost accounting FEEDING the existing budget gates (never replacing them).

    Returns (notes, errors). Notes are the resolver's per-capability + summed
    lines (house 'caps: ...' style) PLUS projections of the declared estimates
    onto the MEASURED image (image+sums vs the app slot, ram+sums vs 96 KiB,
    pool+sums vs 344064) so the report attributes headroom consumption instead
    of only reporting totals. Errors fire only on predictions impossible on
    their face -- a summed estimate exceeding the WHOLE ceiling for its field --
    naming the culprit capabilities. The measured gates in check() keep judging
    the linked image exactly as before; PENDING-MEASUREMENT fields (value:null)
    are reported by name and excluded from sums and projections -- a guessed
    zero can never sneak past."""
    notes = []
    errors = []
    try:
        import cap_manifest
        notes += cap_manifest.cap_report_lines(resolved, sums, labels, unmeasured)
    except Exception:                                   # pragma: no cover
        pass
    if cap_defs:
        # Define-threading proof, visible in the build report: the exact -D strings
        # the resolver emitted and build_app() appended to the app CFLAGS.
        notes.append("caps: defs threaded into app CFLAGS: " + " ".join(cap_defs))
    if not resolved:
        return notes, errors
    projections = (("xip_bytes", img_len, APP_SLOT, "app slot"),
                   ("ram_bytes", ram_used, 96 * 1024, "96 KiB RAM"),
                   ("pool_bytes", pool_used, 344064, "344064 B pool"))
    for f, measured, ceil, cname in projections:
        est = sums.get(f, 0)
        notes.append(f"caps: projection {f} +{est} B (estimated) on measured {measured} B "
                     f"-> {measured + est} B of {cname} ({ceil} B)")
        if est > ceil:
            culprits = ", ".join(c["name"] for c in resolved
                                 if isinstance(c["cost_class"].get(f), dict)
                                 and c["cost_class"][f].get("value"))
            errors.append(f"caps: summed {f} estimate {est} B exceeds the entire {cname} "
                          f"ceiling ({ceil} B) -- culprits: {culprits}")
    if unmeasured:
        notes.append(f"caps: {len(unmeasured)} field(s) PENDING MEASUREMENT -- projections exclude "
                     f"them (budget gates judge the measured image; pending estimates are never "
                     f"zero-filled): " + "; ".join(unmeasured))
    return notes, errors


def build_app(cap_defs=()):
    flags = [*CFLAGS, *BOARD_DEFS[BOARD], "-Ifirmware/hal", "-Ifirmware/src", "-Ifirmware/gen", f'-DFELUCCA_ID="{PRODUCT}"',
             f'-DAPP_VER="{VERSION or "0.0"}"']
    flags += list(cap_defs)               # Capability Hub PR-2: -DFM1_CAP_* gates threaded by the
                                          # resolver (BOARD_DEFS sibling). DEFAULT posture: empty ->
                                          # the compile line is byte-identical to pre-PR-2 builds.
    if BOARD == "smk37":
        if not re.fullmatch(r"[A-Z0-9]{1,7}", DATA_FAMILY):
            raise SystemExit("DATA_FAMILY: 1..7 of A-Z 0-9")
        flags.append(f'-DDATA_FAMILY="{DATA_FAMILY}"')
    flags += os.environ.get("DINGHY_DEFS", "").split()   # (a test build: DINGHY_DEFS=-DFELUCCA_UAC=0 ./build.sh)
    no_carve = os.environ.get("AG_NO_CARVE") == "1"
    if not no_carve:
        flags.append("-DAG_RESIDE=1")       # the SRAM carve is ON by default (owner decision Q1=(a)).
                                            # AG_NO_CARVE=1 is the NEGATIVE-CONTROL knob only: the marks go
                                            # inert and the residency check below must then fail the build
                                            # LOUDLY (proof ladder, spec §3) -- it is not a shipping option.
    cmds = [("cc", "-c", FW / "crt0.S", "-o", OUT / "crt0.o"),
            ("cc", "-c", FW / "hal" / "fm1_vec.S", "-o", OUT / "fm1_vec.o"),
            ("cc", "-c", FW / "hal" / "fm1_isr.S", "-o", OUT / "fm1_isr.o"),
            ("cc", *flags, "-c", FW / "src" / "dinghy.c", "-o", OUT / "dinghy.o")]
    tc_all(*cmds)
    elf = OUT / "dinghy.elf"
    ld = fw_ld_script(no_carve)
    if APP_SLOT != 0x8DFBC:          # another board's app slot (SMK-37): the same script, its XIP length
        txt = ld.read_text()
        if txt.count("LENGTH = 0x8DFBC") != 1:
            raise SystemExit("app.ld: the XIP LENGTH line was not found")
        ld = OUT / "app.ld"
        ld.write_text(txt.replace("LENGTH = 0x8DFBC", f"LENGTH = {APP_SLOT:#X}".replace("0X", "0x")))
    tc("pi32v2/bin/ld", "--gc-sections", "-e", "_start", "-T", ld, OUT / "crt0.o", OUT / "fm1_vec.o",
       OUT / "fm1_isr.o", OUT / "dinghy.o", "-o", elf)
    for sect in ("text.bin", "data.bin", "ramtext.bin", "audiotext.bin"):
        (OUT / sect).unlink(missing_ok=True)
    *_, syms, dis, rt, hdr = tc_all(("common/bin/objcopy", "-O", "binary", "-j", ".text", elf, OUT / "text.bin"),
                                    ("common/bin/objcopy", "-O", "binary", "-j", ".data", elf, OUT / "data.bin"),
                                    ("common/bin/objcopy", "-O", "binary", "-j", ".ram_text", elf, OUT / "ramtext.bin"),
                                    ("common/bin/objdump", "-t", elf),
                                    ("common/bin/objdump", "-d", elf),
                                    ("common/bin/objdump", "-d", "-j", ".ram_text", elf),
                                    ("common/bin/objdump", "-h", elf))
    (OUT / "dinghy.dis").write_text(dis)
    # .audio_text (the Audio Guarantee carve): extracted and checked only when the linker
    # actually placed it -- an empty build (AG_NO_CARVE=1, marks inert) leaves no section,
    # and the residency check then fails loudly instead of passing vacuously.
    at_cols = [ln.split() for ln in hdr.splitlines() if len(ln.split()) > 2 and ln.split()[1] == ".audio_text"]
    at = ""
    if at_cols and int(at_cols[0][2], 16):
        tc("common/bin/objcopy", "-O", "binary", "-j", ".audio_text", elf, OUT / "audiotext.bin")
        at = tc("common/bin/objdump", "-d", "-j", ".audio_text", elf)
        (OUT / "audiotext.dis").write_text(at)

    def symv(name):
        return int(re.search(r"^([0-9a-f]+) .*\s" + name + r"$", syms, re.M).group(1), 16)
    img = bytearray((OUT / "text.bin").read_bytes())
    # .ram_text, .audio_text and .data follow .text at their load addresses; crt0 copies them by words
    pairs = [("ramtext.bin", "_rt_load")]
    if at_cols and int(at_cols[0][2], 16):
        pairs.append(("audiotext.bin", "_at_load"))
    pairs.append(("data.bin", "_data_load"))
    for sect, lname in pairs:
        load = symv(lname)
        if load % 4:
            raise SystemExit(f"{lname} {load:#x} is not word aligned")
        blob = (OUT / sect).read_bytes() if (OUT / sect).exists() else b""
        if blob:
            if load - APP_XIP < len(img):
                raise SystemExit(f"{lname} overlaps the image")
            img += b"\xff" * (load - APP_XIP - len(img))
            img += blob
    img += b"\xff" * (-len(img) % 4)
    (OUT / "dinghy.bin").write_bytes(img)
    return bytes(img), syms, dis, rt, at


def check(img, syms, dis, rt):
    errors, notes = [], []
    m = re.search(r"^([0-9a-f]+) .*\s_start$", syms, re.M)
    if not m or int(m.group(1), 16) != APP_XIP:
        errors.append(f"_start is not at {APP_XIP:#x}")
    if img[:4] != bytes.fromhex("04818000"):
        errors.append(f"image starts with {img[:4].hex()}, not the entry stub")
    rt_calls = [ln for ln in rt.splitlines() if re.search(r"\bcall\b", ln)]
    if rt_calls:                    # RAM code runs with the flash off: no calls into XIP
        errors.append(f".ram_text contains calls: {rt_calls[:3]}")
    else:
        notes.append(f".ram_text: {len([ln for ln in rt.splitlines() if LINE.match(ln)])} insns, no calls")
    for ln in dis.splitlines():     # nothing may call or load an address in the chip ROM
        mm = LINE.match(ln)
        if not mm:
            continue
        for v in re.findall(r"= (-?\d+) <|call -?\d+ <[^:>]*: ([0-9a-f]+) >", mm.group(3)):
            val = (int(v[0]) & 0xFFFFFFFF) if v[0] else int(v[1], 16) & 0xFFFFFFFF
            if 0xFFC00000 <= val < 0xFFD00000:
                errors.append(f"reference to ROM address {val:#010x}")
    if len(img) > APP_SLOT:
        errors.append(f"image {len(img)} B exceeds the app slot")

    def sym(name):
        mm = re.search(r"^([0-9a-f]+) .*\s" + name + r"$", syms, re.M)
        return int(mm.group(1), 16) if mm else 0
    ram = sym("_bss_end") - 0x01C08000
    pool = sym("_pool_end") - 0x01C20000
    notes.append(f"image {len(img)} B of {APP_SLOT}; RAM .data+.bss {ram} B of 98304; pool {pool} B of 344064")
    if ram > 96 * 1024:
        errors.append(f"RAM .data+.bss {ram} B > 96 KiB")
    return errors, notes


# Every hardware register access lives in hal/. In src/ and loader/ (comments stripped):
#  - no volatile pointer cast, except of a C object's address (`*(volatile T *)&x`: a read-once
#    of a RAM flag shared with an ISR, e.g. usb.c ota_wire_send);
#  - no literal in a register or reserved window (core SFRs 0x10000-0x13FFF, SFC 0x40000-0x43FFF,
#    GPIO/IOMAP 0x50000-0x51FFF, CPU 0x1EE0000-0x1EEFFFF, RAM top 0x01C7F000- (boot info,
#    mailbox, vectors), XIP 0x02000000-0x020FFFFF);
#  - no inline asm, except the empty compiler barrier RING_PUBLISH() (emits no instruction);
#  - no HAL register macro (a hal/ #define that is, or expands to, a volatile access).
# Linker symbols (_bss_start[], _rt_load[], ...) are plain C objects and pass.
MMIO_LIT = re.compile(r"\b0x0*(1[0-3][0-9a-f]{3}|4[0-3][0-9a-f]{3}|5[01][0-9a-f]{3}|1ee[0-9a-f]{4}|"
                      r"1c7f[0-9a-f]{3}|20[0-9a-f]{5})u?l?\b", re.I)
MMIO_CAST = re.compile(r"\(\s*(?:const\s+)?volatile\b[^()]*\*\s*\)(?!\s*&)")
MMIO_ASM = re.compile(r"\b(?:__asm__|asm)\b(?!\s+volatile\s*\(\s*\"\"\s*:::\s*\"memory\"\s*\))")


def mmio_check():
    def strip(s):
        s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
        return re.sub(r"//[^\n]*", "", s)
    defs = {}
    for h in sorted((FW / "hal").glob("*.h")):
        for m in re.finditer(r"^#define\s+(\w+)(?:\([^)]*\))?\s+(.*)$", strip(h.read_text()), re.M):
            defs[m.group(1)] = m.group(2)
    regs = {n for n, b in defs.items() if re.search(r"\bvolatile\b", b)}
    while True:                                   # macros built on register macros (FM1_WR_LIMIT_H -> FM1_X2)
        more = {n for n, b in defs.items() if n not in regs and set(re.findall(r"\w+", b)) & regs}
        if not more:
            break
        regs |= more
    errors = []
    for f in sorted([*(FW / "src").glob("*.[ch]"), *(FW / "loader").glob("*.c")]):
        for no, ln in enumerate(strip(f.read_text()).splitlines(), 1):
            where = f"{f.relative_to(FW)}:{no}"
            for rx, what in ((MMIO_LIT, "register/window address"), (MMIO_CAST, "volatile pointer cast"),
                             (MMIO_ASM, "inline asm")):
                m = rx.search(ln)
                if m:
                    errors.append(f"{where}: {what} outside hal/ ({m.group(0).strip()}); add a hal/ helper")
            used = set(re.findall(r"\b[A-Z_][A-Z0-9_]*\b", ln)) & regs
            if used:
                errors.append(f"{where}: HAL register macro {sorted(used)[0]} outside hal/; use a hal/ helper")
    return errors


def main():
    global PRODUCT, VERSION, BOARD, APP_SLOT, MODEL
    ap = argparse.ArgumentParser()
    ap.add_argument("--release", metavar="X.Y", help="release build: identity FM-1_07Y, version string X.Y")
    ap.add_argument("--board", choices=sorted(BOARD_PREFIX), default=None,
                    help="target board: fm1 (default) or smk37 (default: $BOARD, else fm1)")
    ap.add_argument("--model", choices=sorted(MODELS), default=None,
                    help="smk37: the model name, pro (default), elite or mke (default: $MODEL, else pro)")
    ap.add_argument("--sdk", type=Path, help="JieLi AC79 SDK checkout (default: $AC79_SDK)")
    ap.add_argument("--caps", metavar="TOKENS", default=None,
                    help="Capability Hub: comma/space-separated feature tokens to declare for this "
                         "build (e.g. hw-fft,hw-crc). Precedence: --caps > $FM1_CAPS > caps.declare "
                         "> none. With no declaration the build is the DEFAULT golden-image posture "
                         "(zero additive bytes); see docs/CAPABILITIES.md")
    ap.add_argument("--overlay", metavar="NAME", default=None,
                    help="hub PR-3: declared overlay profile (engine-slot identity) under "
                         "firmware/overlays/NAME -- its audited residency.list becomes the enforced "
                         "SRAM-residency contract; the gate logic is unchanged. Precedence: --overlay "
                         "> $FM1_OVERLAY > overlay.declare > none (= stock engine posture). See "
                         "docs/CAPABILITIES.md 'Overlay declarations'")
    a = ap.parse_args()
    BOARD = (a.board or os.environ.get("BOARD") or "fm1").lower().replace("-", "")
    if BOARD not in BOARD_PREFIX:
        raise SystemExit(f"BOARD={BOARD}: use fm1 or smk37")
    model = (a.model or os.environ.get("MODEL") or "pro").lower()
    if model not in MODELS or (model != "pro" and BOARD != "smk37"):
        raise SystemExit(f"MODEL={model}: pro, elite or mke, with BOARD=smk37")
    MODEL = model                             # (board, model) keys the layout canary's baseline
    fm1pkg_make.set_board(BOARD)
    APP_SLOT = fm1pkg_make.APP_SLOT
    suffix = "" if BOARD == "fm1" else "-" + BOARD
    if model != "pro":              # another model name: identity, loader and update record (fm1_cc.h SMK_MODEL)
        BOARD_DEFS[BOARD] = [*BOARD_DEFS[BOARD], f'-DSMK_MODEL="{MODELS[model]}"']
        BOARD_PREFIX[BOARD] = BOARD_PREFIX[BOARD].replace(MODELS["pro"], MODELS[model])
        suffix += "-" + model
    PRODUCT = BOARD_PREFIX[BOARD] + "0"
    name = f"dinghy{suffix}.fwsc"
    if a.release:                   # one digit each: the identity has room for two (X.Y; a .Z only in the text)
        m = re.fullmatch(r"(\d)\.(\d)(\.\d)?(-[A-Za-z0-9]+)?", a.release)
        if not m:
            raise SystemExit(f"--release {a.release}: use X.Y, X.Y.Z or X.Y-suffix, one digit each")
        PRODUCT = BOARD_PREFIX[BOARD] + m[2]
        VERSION = m[1] + "." + m[2] + (m[3] or "")
        name = f"dinghy-{a.release}{suffix}.fwsc"
    fm1pkg_make.SDK = a.sdk
    for rel, sha in SDK_SHA256.items():          # fail early without the SDK
        if hashlib.sha256(fm1pkg_make.sdk_file(rel)).hexdigest() != sha:
            print(f"warning: SDK {rel} differs from AC79NN_SDK_V1.2.1; the package will not match the reference")
    OUT.mkdir(parents=True, exist_ok=True)
    listed = residency_list()                    # (fails BEFORE any compile on an empty/missing list)
    # ---- Capability Hub PR-2: declared features -> -DFM1_CAP_* defines + cost accounting.
    # Resolution happens HERE (after residency_list, before any compile) per the contract in
    # tools/cap_manifest.py's module docstring; a Refusal exits with the resolver's own code.
    # With nothing declared this is the [] path: zero defines, zero report lines beyond the
    # "none declared" note -- the DEFAULT golden-image posture stays byte-identical.
    cap_tokens, cap_src = cap_declared_tokens(a)
    resolved, cap_sums, cap_labels, cap_unmeasured, cap_defs = cap_resolve(cap_tokens)
    # ---- hub PR-3: declared overlay -> WHICH audited residency contract the UNCHANGED gate
    # enforces. Resolution happens here too (before any compile): a Refusal exits with the
    # resolver's own code (family 2/3/4/5/8). With nothing declared this is the None path:
    # the STOCK list stays the enforced contract and the stock canary baseline keeps gating.
    # Learn the declared geometry, never sleep: every residency property and every measured
    # budget gate fires exactly as loud under an overlay (docs/CAPABILITIES.md).
    ovl_name, ovl_src = overlay_declared(a)
    ovl = overlay_resolve(ovl_name, ovl_src)
    if ovl is not None:
        enforced_names = ovl["residency"]
        enforced_label = f"firmware/overlays/{ovl['name']}/residency.list"
        ovl_notes = overlay_manifest.report_lines(ovl, ovl_src)
    else:
        enforced_names = listed
        enforced_label = "audio_residency.list"
        ovl_notes = overlay_manifest.none_report_lines(len(listed))
    ota = build_loader()
    img, syms, dis, rt, at = build_app(cap_defs)
    errors, notes = check(img, syms, dis, rt)
    res_errors, res_notes = residency_check(syms, at, enforced_names, enforced_label)
    errors += res_errors
    notes += res_notes + ovl_notes
    # Cost-accounting FEED into the budget gates (never a replacement): the measured gates in
    # check()/residency_check above stand exactly as they were; the hub adds per-capability
    # attribution + projections next to them, and only fails the build on predictions that are
    # impossible on their face (a summed estimate over a WHOLE ceiling), naming culprits.
    def _sym(name):
        m = re.search(r"^([0-9a-f]+) .*\s" + name + r"$", syms, re.M)
        return int(m.group(1), 16) if m else 0
    ram_used = max(0, _sym("_bss_end") - 0x01C08000)
    pool_used = max(0, _sym("_pool_end") - 0x01C20000)
    cap_notes, cap_errors = cap_gate_feed(resolved, cap_sums, cap_labels, cap_unmeasured,
                                          len(img), ram_used, pool_used, cap_defs)
    notes += cap_notes
    errors += cap_errors
    layout_dump(syms, len(img), tc("common/bin/objdump", "-h", OUT / "dinghy.elf"))
    hal_err = mmio_check()
    errors += hal_err
    if not hal_err:
        notes.append("register access: hal/ only (src/, loader/ clean)")
    for tool in ("mul64_audit.py", "check_pool_headroom.py"):   # AC-9 gates, shipped with Phase 1:
        r = subprocess.run([sys.executable, str(SRC / "tools" / tool), "--build", str(OUT)],
                           capture_output=True, text=True)      # they read build/ artifacts only;
        for ln in (r.stdout + r.stderr).splitlines():           # a failure here is a build failure.
            print(("  ok   " if r.returncode == 0 else "  FAIL ") + ln)
        if r.returncode:
            errors.append(f"{tool}: exited {r.returncode}")
    # Layout canary (AC-9, spec §1f -- the JIANT 0.9.10 lesson): placement of the audio-path
    # sections/symbols must not shift without a recorded, reviewed baseline update. Bootstrap
    # mode records the first geometry per (board, model); afterwards an undocumented shift
    # fails the build loudly, naming every moved entry.
    # Skipped for non-canonical configurations that intentionally reshape the image (lab
    # profiler builds grow .noinit; AG_NO_CARVE is a negative control; extra DINGHY_DEFS are
    # test knobs) -- the canary gates SHIPPING geometry, not experiments. Capability-Hub
    # PR-2 additive awareness: a build with DECLARED capabilities is likewise a lab/experiment
    # configuration (flag-on geometry differs by design; the parity contract covers the
    # DEFAULT no-declaration path only), so the canary stands down there too. The residency
    # contract and every measured gate remain fully in force regardless. hub PR-3 extends
    # that precedent COHERENTLY (not a parallel system): a DECLARED overlay replaces the
    # engine slot, so stock-baseline geometry cannot describe it by construction -- the
    # canary stands down there too, while the overlay's audited residency contract and
    # EVERY measured budget gate stay in force. A per-overlay geometry baseline would be a
    # second source of truth for the same property (drift risk); the profile carries the
    # audit instead (audit_ref + date_audited). Default posture: nothing declared -> the
    # stock baseline keeps gating exactly as before.
    canary_ok = (os.environ.get("AG_AUDIO_PROFILE") != "1"
                 and os.environ.get("AG_NO_CARVE") != "1"
                 and not os.environ.get("DINGHY_DEFS")
                 and not cap_defs
                 and ovl is None)
    if canary_ok:
        r = subprocess.run([sys.executable, str(SRC / "tools" / "check_layout_canary.py"),
                            "--build", str(OUT)], capture_output=True, text=True)
        for ln in (r.stdout + r.stderr).splitlines():
            print(("  ok   " if r.returncode == 0 else "  FAIL ") + ln)
        if r.returncode:
            errors.append(f"check_layout_canary.py: exited {r.returncode} (undocumented layout shift)")
    elif ovl is not None:
        print(f"  ok   check_layout_canary: stood down for declared overlay '{ovl['name']}' "
              f"(engine-slot geometry differs by design; PR-2 declared-config precedent extended; "
              f"audited expectations: firmware/overlays/{ovl['name']}/)")
    else:
        print("  ok   check_layout_canary: skipped (non-canonical config: lab/test/negative-control build)")
    for n in notes:
        print("  ok   ", n)
    for e in errors:
        print("  FAIL ", e)
    if errors:
        if ovl is not None and res_errors:
            # Declared overlay whose audited expectations contradict the LINKED image:
            # tampered/stale list vs placed set, carve over cap, XIP call from resident code.
            # Loud refusal with the MISMATCH family code (6) -- never a silent pass, never
            # a generic failure that hides WHICH declaration is contradicted.
            sys.stderr.write(f"overlay: '{ovl['name']}' declared expectations contradict the linked "
                             f"image ({len(res_errors)} residency violation(s) above) -- refusing; "
                             f"re-audit the profile or fix the engine\n")
            raise SystemExit(overlay_manifest.EXIT_MISMATCH)
        raise SystemExit("build: checks failed")
    pkg = fm1pkg_make.ufw(fm1pkg_make.flash_image(img, fm1pkg_make.KEY), ota, PRODUCT)
    (OUT / name).write_bytes(pkg)
    print(f"app      {OUT / 'dinghy.bin'}  {len(img)} B")
    print(f"loader   {LDR / 'ota.bin'}  {len(ota)} B")
    print(f"package  {OUT / name}  {len(pkg)} B, identity {PRODUCT}" + (f", board {BOARD}" if BOARD != "fm1" else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
