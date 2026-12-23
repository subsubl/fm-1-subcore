# SUBCORE DEVICE DESIGN LANGUAGE — v1.0 (RATIFIED)

Status: **RATIFIED 2026-12-23** — owner ratified all recommendations (q1–q6) + blanket plan
confirmation; recorded verbatim in §decision-log below. Source draft:
`SubFM-1/design-language/SUBCORE-DESIGN-LANGUAGE-DRAFT.md` (§a–f); forensic companion:
`SubFM-1/research/fm1-ui-graphics-study.md` (cited as "study §X").

**SSOT:** this file is the single source of truth for the SubCore device design language.
The SubFM-1 hub repo links here (per plan WP-C C2); do not fork its content into the hub.

Hardware contract: ST7789-class 240×240 RGB565 over SPI1 @ **12 MHz** [H `firmware/src/lcd.c:9-10`,
`LCD_BAUD 4`]; full frame ≈ **77 ms**; canvas strip 240×64 ≈ **20.5 ms** (corrected — study §4.7;
`docs/API.md` carried a stale "~3 ms" until this release — fixed, see §timing-truth); `.pool` 336 KB;
XIP slot ≈ 568 KB; audio ISR every 5.8 ms, render target < 2.9 ms [H `docs/RULES.md:28-38`].
Identity source: the live SubFM-1 site (`site/css/site.css`) — night-indigo base, magenta→sun→cyan
ramp, glass/chrome exhibit language, round-4 chip taxonomy. Every device token maps to a site var
so phone-and-synth read as one brand.

---

## 1. Tokens

### 1.1 Core palette — site vars quantized to RGB565

Conversion: `RGB565 = (r>>3)<<11 | (g>>2)<<5 | (b>>3)` (integer-only; computed offline, regenerated
with proof per §7). Site values are the single source of truth; device tokens are their 565
quantisation. **No new hues invented** — the device is the site's palette at panel resolution.
House values are FROZEN verbatim (owner q1/q4: the site CSS vars are the SSOT).

| Token (device name) | Site var | Hex (site) | RGB565 | Device role |
|---|---|---|---|---|
| `SUB_T_BG` | `--bg` | `#0a0918` | **`0x0843`** | screen background (deep-indigo near-black) |
| `SUB_T_BG_DEEP` | `--bg-deep` | `#060512` | **`0x0022`** | wells, recessed margins, footer legibility well |
| `SUB_T_PANEL` | `--panel` | `#161331` | **`0x1086`** | raised panels/cards, header strip |
| `SUB_T_LINE` | `--line` | `#322c55` | **`0x316A`** | hairlines, borders, dividers |
| `SUB_T_TEXT` | `--text` | `#edeafc` | **`0xEF5F`** | primary text (lavender white) |
| `SUB_T_DIM` | `--dim` | `#b6b0d4` | **`0xB59A`** | secondary text, inactive states |
| `SUB_T_MAGENTA` | `--accent` | `#ff6ec7` | **`0xFB78`** | **channel-magenta**: the ONE active thing — hot knob, cursor, playhead, selected step |
| `SUB_T_CYAN` | `--cyan` | `#67e8f9` | **`0x675F`** | **semantic-glow cyan**: info/version chips, focus, scope traces — never loudest |
| `SUB_T_SUN` | `--sun` | `#fb923c` | **`0xFC87`** | **sunset-orange**: heat/warning values, gauge tops; large/decorative only |
| `SUB_T_PEACH` | `--peach` | `#fdba74` | **`0xFDCE`** | dusk-ramp light stop |
| `SUB_T_OK` | `--ok` | `#5eead4` | **`0x5F5A`** | success/teal, save-complete, link-up |
| `SUB_T_BAD` | `--bad` | `#ffa1b4` | **`0xFD16`** | rec/error pink |
| `SUB_T_CHROME` | `--chrome` | `#cfcbe6` | **`0xCE5C`** | chrome-neutral: bezels, rim-light, structural voice |
| `SUB_T_INK` | `--accent-ink` | `#1c0616` | **`0x1822`** | deep-plum ink drawn ON bright accents |

Semantic tone aliases used by the components (round-4 chip doctrine):
`SUB_T_INFO` = cyan (version/state-info) · `SUB_T_CHANNEL` = magenta (channel/state-warn) ·
`SUB_T_WARN` = sun (heat) · `SUB_T_STRUCT` = chrome (structural). Colour is never the only cue:
every coloured chip carries its words (Skiff rule 9, adopted verbatim as house law).

### 1.2 Derived tokens — the Felucca blend recipe on the house palette

Felucca stores five colours per palette and derives the rest with fixed integer blends at
palette-set time [H `hugelton_Felucca/firmware/src/gfx.c:81-173`; `tools/gen_ui_palettes.py`].
Adopting the recipe (integer maths, no float — RULES.md) gives a proven, WCAG-gatable derivation.
Applied to BG / theme(magenta) / TEXT:

| Derived | Recipe | House result (565) | Role |
|---|---|---|---|
| `SUB_T_SURF` | mix(BG, MAGENTA, 12 %) | **`0x20A5`** | dialogs, menu rows, mixer strips, card fills |
| `SUB_T_MID` | mix(BG, TEXT, 70 %) | **`0xAD37`** | labels, units, secondary text |
| `SUB_T_DIM2` | mix(BG, TEXT, 42 %) | **`0x6B4F`** | inactive, empty steps, disabled |
| `SUB_T_RULE` | mix(BG, TEXT, 18 %) | **`0x3188`** | 1 px dividers, faint gauge track |
| `SUB_T_SEL` | mix(BG, MAGENTA, 80 %) | **`0xCAD4`** | selection fill, gauge fill |
| `SUB_T_TINT` | mix(BG, MAGENTA, 12 %) | **`0x20A5`** | faint theme area (chip-fill recipe) |
| `SUB_T_INK` | = color1 | **`0x0843`** | text drawn ON a SEL/THEME/MAGENTA fill |

14 core + 7 derived = **21 tokens**, the whole house look. An app that only calls these gets the
brand for free. Runtime blending primitive: `sub_mix(a, b, num, den)` — signed intermediates
(unsigned wrap corrupts darkening), Q-denominator integers, the same shape Felucca proves.

### 1.3 Gradients (ramps)

Two house ramps, both built from existing tokens (no new hues):

- **HOUSE-RAMP (horizontal)** = site `--ramp` exactly: accent → sun 50 % → cyan, stops
  `{0xFB78, 0xFC87, 0x675F}`; integer blend along t of 1000. Shipped as `sub_ramp_h()` (footer
  hairline). Pattern inspiration: Skiff's `ne_rule` draws this kind of 3-stop neon rule — our
  stops, our interpolation (attribution row 5).
- **DUSK (vertical)** = sunset behind a graph: peach(top)→sun→magenta(horizon)→fade into BG.
  Shipped procedurally in `sub_backdrop(SUB_BD_DUSK, …)` — integer row mixes, no table
  (JIANT "todo por código" lesson: draw, don't ship tables; attribution row 11).

### 1.4 Typography rules

Current faces [H `LICENSING.md:28`; `firmware/gen/felucca_font.h:1`]:

- **`FONT_S` = Fira Sans 15 px** (SIL OFL 1.1) — labels, units, key hints, list rows: "what is
  read" at describing size.
- **`FONT_L` = Share Tech Mono 32 px** (SIL OFL 1.1) — capitals/digits/signs only (ASCII 32..95):
  **the house big-numeral readout** (frequency, BPM, level dB). Share Tech Mono's techno-monoline
  character *is* the Y2K voice; keep it (owner q1/q6). Tabular digits verified: all ten glyphs
  share advance 16 px, ink within [pen+2, pen+13] — the rolling readout's cells never bleed.

Role system (adopt Felucca's three-role discipline):

| Role | Face | Size | Used for |
|---|---|---|---|
| **L — the one big readout** | `FONT_L` | 32 px | a screen's primary numeral. One per screen. Tabular so rolling keeps pens stable. |
| **M — what is read** | `FONT_S` | 15 px | values, titles, every list row, selected item's detail. |
| **S — what describes** | `FONT_S` (dimmed) | 15 px @ DIM/RULE | labels, units, key hints, footer, map cells, annotations. |

Legibility floor (house law): values in large numerals; no hairline glyph details; high-contrast
floor (WCAG gate §5); colour never the only cue; animations short and ANIM OFF-turns-off-able.
Labels/values must never ellipsis (Felucca layout-lint rule). Scaled digit sets deferred (q6);
a 5×7 pixel micro-face for dense chip labels is a future candidate, not required for v1.0.

**Discrepancy note (q1):** `research/technical-deep-dive.md` §3.1 describes the font as Terminus
8×16; the v0.2+ tree actually renders Fira Sans + Share Tech Mono [H `LICENSING.md:25,28`]. The
deep-dive row describes the Dinghy-line default, not this tree. House identity follows the tree.

---

## 2. Components — shipped API (`firmware/src/kit_ui.h`)

Each component translates a site construct into retained-mode canvas primitives (`cv_rect` /
`cv_line` / `cv_pset` / `cv_text` + §1 tokens). Cost notes assume the corrected 12 MHz budget
(§timing-truth): components draw into the canvas and blit once — never re-drawn per stripe.
All helpers are MAIN-LOOP ONLY (§motion law 4). Integer-only; precompute-at-boot friendly.

| API (shipped) | Site construct | Notes |
|---|---|---|
| `sub_palette_set(id)` | — | HOUSE / GREY / MONO / PAPER (q4). Copies a 20-token table into `sub_pal`; everything downstream reads `sub_tok()`. |
| `sub_frame_motif(x,y,w,h)` | hero-exhibit bezel (`.hero-art`) | 2 px BG_DEEP well + 1 px LINE border outside + top rim-light (CHROME mixed 30 % into BG). Drawn once per page-change. |
| `sub_chip(x,y,w,h,label,tone)` + `sub_chip_w(label)` | round-4 chip taxonomy | 1 px outline in tone, fill = mix(BG,tone,12 %), lit inner row on the top edge (halo substitute), label in tone. Halo omitted — no cheap glow primitive; the lit row carries the cue. |
| `sub_header(title,page,pages,state_tone)` | universal skeleton band 1 | PANEL strip, title (TEXT), unlabelled state pill (tone outline + tint + lit row — the app pairs it with its own words), page chip "n/m" in cyan (info). |
| `sub_footer(hint)` | universal skeleton band 3 | HOUSE-RAMP hairline + hint in a BG_DEEP well with RULE rim (legibility floor: DIM text clears ≥ 7:1 on EVERY screen, even over bright backdrops). |
| `sub_vu_column(x,y,h,level,peak)` | segmented meters | 4 px segments lit foot-up on a cyan→magenta→sun climb ramp, TEXT cap on the level peak, peak-hold dot that decays, LINE baseline tick. Pattern shape from Skiff `ne_vu`; house ramp tokens (row 5). Data-source rule: the audio ISR LEAVES peaks for the main loop — THE ISR NEVER DRAWS. |
| `sub_fader(x,y,w,level)` | mixer faders | BG_DEEP track, RULE rim, SEL fill from the left, TEXT handle. Felucca "RAISE slot, THEME fill, a cap" pattern (row 2 lineage). |
| `sub_backdrop(style,x,y,w,h,ph_q)` | synthwave motifs | `SUB_BD_NONE|GRID|DUSK|STARS|SUN` bitmask, region-scoped, static phase by default (`ph_q`=0); `SUB_BD_SUN` is the OPT-IN committed-hero striped sun (q3), kept single-digit-KB (47-byte row table + procedural falloff). Grid/stars procedural integer lines — no shipped grid tables (JIANT lesson). |
| `sub_scanlines(y0,y1,n,dim_pct)` | CRT texture | every-Nth-row dimming (default n=3, ×~0.72). q2: ON for backdrops/visualisers only; text stays off scanlined bands. Cheapest strongest Y2K cue we have. |
| `sub_roll_set/tick/draw/snap/init/active` + `sub_roll_text` alias | slot-machine readout | see §motion 3. FONT_L tabular cells, ease LUT, snap windows; split set/tick/draw because retained-mode canvas + "ISR never draws" demand it. |
| `sub_ease(t)` | motion curve | Q8 cubic ease-out over 255 via `SUB_EASE[17]` LUT; monotone, never overshoots (row 1). |
| `sub_anim_off_set/get` | reduced motion | global ANIM OFF pref (Felucca `PREF_ANIM_OFF` precedent); rolls snap, ambient halts. |
| `sub_mix(a,b,num,den)` | palette maths | the derived-token blender above; also used internally by every component. |
| `sub_box`, `sub_ramp_h`, `sub_utoa` | internals | published for apps that want the pieces (box = 4 cv_rect edges; utoa = decimal without stdio in the kit). |

Three-band skeleton (header → content → footer) verified across Skiff/SLOOP/JIANT screenshots
(study §1) and codified in Skiff DESIGN.md rule 1. Knob cards: semantic fill per knob, value in
M, unit in S, gauge bar beneath.

**Delivery model:** opt-in take-away header (Dinghy kit-header style): `#include "kit_ui.h"`
after `#include "platform.c"`, call what you need, no build flags. Existing engine/screen
behaviour is UNCHANGED by default — the neutral loader screen and `dinghy.c` renders are
byte-identical with or without the kit present (proof §proofs). Default builds never include it.

---

## 3. Timing truth (rebased — study §4.7)

Our own `docs/API.md` claimed "a strip of 240 x 64 in some 3 ms". Arithmetic at SubCore's mandated
clock: 240×64 px × 2 B = 30,720 B = 245,760 bits. At `LCD_BAUD 4` = **12 MHz** → 245,760 / 12×10⁶
= **20.48 ms ≈ 20.5 ms**, not 3 ms. Full frame 240×240 = 921,600 bits → **76.8 ≈ 77 ms**. The
"3 ms" figure only holds at ~80 MHz — above the ST7789's ~62 MHz ceiling — and appears inherited
from an fm1-base-class (~60 MHz) context. **Fixed in `docs/API.md` this release; every budget
below is rebased on measured reality** (forensics: study §4.7 "Frame-budget correction").

| Quantity | Value @12 MHz | Source |
|---|---|---|
| Full 240×240 frame | **≈ 77 ms** (76.8 ms) | study §4.7; fm1-emu strict |
| Strip 240×64 | **≈ 20.5 ms** (20.48 ms) | study §4.7 correction |
| Main-loop UI frame | ~15-16 ms (~60 fps) | Felucca "the UI's ~60 frames a second"; ROLL_FRAMES 9 ≈ 135 ms ⇒ 15 ms/frame |
| Audio ISR period / render target | 5.8 ms / **< 2.9 ms** | [H `docs/RULES.md:28-38`] |
| Flash sector erase stall | ~50 ms documented; 17.2 ms measured interrupts-off | study §4.6 |

This materially changes what animation fits: a full-screen redraw is NOT free — clip to changed
strips, throttle ambient motion, and remember a 20.5 ms strip blit is ~3.5 main-loop frames.

---

## 4. Motion rules

### 4.1 Easing — integer fixed-point ease-out only

No float anywhere (RULES.md). Shipped mechanism: `SUB_EASE[17]` LUT — cubic ease-out over 255,
computed offline `e(i) = round(255*(1-(1-i/16)^3))`; monotone, over half-way in a quarter of the
time, **never overshoot** (Felucca comment; curve shape adopted per attribution row 1 — a cubic
function, not proprietary art). Rules: ease-**out** for entrances/settling; ease-**in-out** only
for deliberate transports; linear only for continuous loops (grid drift, LED sweep head).

### 4.2 Animation laws

1. **All drawing in the main loop, never in `app_audio`.** GR!MM: "Main loop only"; SLOOP
   visualiser: "drawn in the main loop… no cost to the audio". Enforced in code: every kit helper
   documents MAIN-LOOP ONLY at its definition.
2. **One draw pass per UI frame**, split by region when heavy. House defaults: live regions ≤ 30
   fps, ambient/backdrop ≤ 18 fps, static composited otherwise.
3. **`LCD_IDLE` keeps input alive during DMA** so a 20.5 ms strip blit never eats a chord or CC
   stream. Guard with the app's own flag.
4. **AUDIO PRECEDENCE — animation yields to audio unconditionally.** Any kit animation helper
   MUST yield to the audio ISR path: pixels never block sound. If a frame would overrun its
   budget, **drop the frame (skip the tick / the redraw), never delay `app_audio`**. Saves/erases
   route through the tail-aware `output_silent()` gate; **no UI redraw is scheduled during a
   save**. This rule is documented in `kit_ui.h`'s header comment and at each animated helper
   (`sub_roll_tick`: "under budget pressure SKIP the tick — pixels never block sound").
5. **Clip to the changed strip while animating** (the roll owns only its cell strip); tile-diff
   paging is the aspirational optimisation (pattern inspiration only, row 10).

### 4.3 Signature animations (house set)

- **Rolling digits** (slot machine) for any changing numeral: `SUB_ROLL_FRAMES 9` (~135 ms at
  15 ms/frame), ones-digit first, each place one frame later (stagger), ALL ending together on a
  frame equal to the static render; retarget mid-roll; **snap to static** when a change lands
  within `SUB_ROLL_SNAP 3` frames (~45 ms), on shape/length change, or on page change
  (`sub_roll_snap`). This is the single most recognizable "beautiful FM-1" move; SubCore owns it
  as a kit primitive.
- **Wipe transitions** (page changes): direct-write strip wipes, clipped, one strip per frame.
- **Fade transitions**: only for overlay dismiss via cached ramp blends — NOT full-page
  cross-fades (two canvases = 2× pool).
- **LED breathe / power-on sweep**: hardware-side, cheap, period-correct (note: SubCore's Dinghy
  lineage does NOT carry `fm1_led_anim.h`; adopting the sweep is a v0.3 sync candidate — flagged,
  not assumed present).
- **Ambient grid drift / VU climb**: opt-in per app, ≤ 18 fps, static fallback mandatory.

### 4.4 Reduced-motion equivalence (mandatory)

Mirror the site's `prefers-reduced-motion` handling:

- **ANIM OFF pref** (`sub_anim_off_set(1)`; Felucca `PREF_ANIM_OFF` precedent; Skiff rule 9).
- **Design law: every animation's final frame IS the static composition.** ANIM OFF jumps
  straight to that frame. A screen with ANIM OFF must be a complete, designed composition —
  never a degraded stub.
- Ambient motion halts; state-changing motion becomes instant.
- **PROVEN, not asserted:** the golden harness renders `kit_roll_end` (the roll's LAST animated
  frame, frame == total, still active) and `kit_static_ref` (same composition, readout as plain
  `cv_text`) and requires them EQUAL — framebuffer memcmp in-program AND equal FNV-1a hashes
  (`4b3d257256112f59` both, in `tests/ui_golden/goldens.txt`). Any regression fails the runner.

---

## 5. Accessibility & WCAG gate (q4)

House standard inherited from the site: every text pair AA-verified on the web (`--text` 16.7:1,
`--dim` 9.5:1 on `--bg`; house stretch standard ≥ 7:1 — site.css `:root` comments). **Device
rule: the same pairs must clear 7:1 at panel brightness.** Mechanism precedent: Felucca's
`gen_ui_palettes.py --report` fails exit 1 on any WCAG miss; our regeneration procedure (§7)
carries the same gate.

Ratified palettes (q4-A): HOUSE default + **GREY / MONO / PAPER** accessibility palettes for
low-vision and bright-stage users. Measured at implementation time (WCAG 2.x relative luminance
on the exact 565-quantised tables shipped in `kit_ui.h`):

| Palette | TEXT/BG | DIM/BG | strict-audit worst pair | verdict |
|---|---|---|---|---|
| HOUSE | 16.87 | 9.70 | MAGENTA-on-tint chip label **6.91** | PASS ratified gate; one documented deviation ↓ |
| GREY | 17.17 | 7.75 | CHROME-on-tint chip label 7.11 | PASS all |
| MONO | 21.00 | 8.21 | DIM-on-BG_DEEP footer 8.21 | PASS all |
| PAPER | 16.88 | 9.46 | CYAN-on-tint chip label 7.20 | PASS all |

Strict audit covers every text pair the kit actually draws: header title on PANEL, readout TEXT
on SURF, footer DIM on its BG_DEEP well, and each chip tone on its own mix(BG,tone,12 %) tint —
per palette, 36 pairs total.

**Documented deviation (house palette only):** the magenta chip label on its 12 % tint measures
6.91:1 — above WCAG AA (4.5:1) and AA-large, marginally below the 7:1 house stretch. The house
table is FROZEN verbatim because the site CSS vars are the SSOT (q1/q4: no new hues, phone-and-
synth one brand); the strict 7:1 burden for marginal pairs is carried by the accessibility
palettes (q4). Revisit only via a coordinated site+device palette change.

Implementation-time repairs (measured, then fixed before ratification of this doc): GREY SURF
was too close to GREY TEXT for the readout card (2.00:1 → repaired to `0x39E8`, now 9.99:1);
GREY CHROME equalled GREY BG, making STRUCT chips invisible (1.00:1 → repaired to `0xAD56`,
7.11:1 on tint); MONO CHROME chip label 6.75:1 → repaired to `0xB596`, 8.82:1. HOUSE/GREY/
MONO/PAPER tables in `kit_ui.h` are the post-repair values; grey/mono/paper are ours to tune
(the site governs HOUSE only).

---

## 6. Asset budget (q5)

Default ceilings: **fonts ≤ 24 KB · icons ≤ 8 KB · splash ≤ 16 KB · backdrop ≤ 32 KB · total UI
assets ≤ 64 KB**, per-app override declared in `app.json` (gate enforcement ships with the hub
tooling, WP-B B2). Justified by ecosystem maxima (study §4.3): OberVave's 31 KB splash is the
ecosystem's largest single UI asset; h1 trims fonts to 17.5 KB; JIANT rejected 262 KB of
pre-baked screens outright ("todo por código").

**Measured kit footprint** (host-rig compile, `tests/ui_golden/kit_screens.c` prints these at
runtime; device-toolchain object deltas measured with the real pi32v2 clang):

| Class | Kit contribution | Ceiling | Status |
|---|---|---|---|
| Fonts added by kit | **0 B** (reuses base FONT_S/FONT_L; glyph data belongs to the base tree, counted once per app binary — FONT_L_DATA is 24,576 B and lands in an app image only if that app references it, e.g. via the rolling readout) | 24 KB | PASS |
| Icons | 0 B | 8 KB | PASS |
| Splash | 0 B | 16 KB | PASS |
| Backdrop tables | 67 B (SUB_SUN_ROWS 47 + SUB_STARS 20); grid/dusk fully procedural | 32 KB | PASS |
| Palettes + ease LUT | 177 B (4×20×2 B tables + 17 B) | — | PASS |
| **Total baked data** | **244 B** | 64 KB | PASS (0.4 %) |
| Code (.text delta) | ~4.6 KB FM-1 / ~5.7 KB SMK-37 (unused functions stripped by `-ffunction-sections` + GC in real app links) | — | noted |
| Runtime state (.bss/.data delta) | ~185 B (20-token pal 40 B + 4 roll fields 144 B + flags) | — | noted |

Single-digit-KB discipline honoured: the kit ships **a quarter of a kilobyte** of data. The
striped-sun opt-in variant stays single-digit-KB by construction (row table + procedural
falloff), never a bitmap.

---

## 7. Regeneration procedure (palette tooling, with proof)

House tables regenerate from the site CSS vars with the integer quantisation above; derived
tokens with the §1.2 recipe; accessibility palettes tuned to clear the §5 gate. Procedure:

1. Fetch `site/css/site.css` (hub repo); extract `:root` vars.
2. Quantise core tokens; compute derived tokens with the blend recipe; solve accessibility
   palette values against the gate (TEXT/DIM on BG ≥ 7:1 ratified; strict audit ≥ 7:1 where the
   palette is ours to tune).
3. Emit the four `SUB_PAL_*` tables into `kit_ui.h` with the provenance comment; update
   `sub_pal` initialiser (HOUSE) to match.
4. Re-run `sh tests/ui_golden/run_golden.sh` — palette shifts move the grey/mono/paper goldens
   only if intended; HOUSE moves require an owner-coordinated site change (frozen table).
5. Gate: any WCAG miss fails the procedure (gen_ui_palettes precedent); record measured ratios
   in §5.

---

## 8. Attribution register — borrowed visual patterns

GPL discipline: **patterns inspire; code is ours or attributed.** Rows below are carried VERBATIM
from the ratified draft (§e) for LICENSING.md continuity; the X0X per-directory provenance-table
format is the model [E study §2.3].

| # | Borrowed pattern | Origin (repo · URL · licence) | Our treatment |
|---|---|---|---|
| 1 | Rolling-digit slot animation; `ROLL_EASE` cubic LUT; snap/retarget rules | Felucca · https://github.com/hugelton/Felucca · GPL-3.0-only (`firmware/src/ui_draw.c:61-74`) | Adapt the *rules + curve shape*; write our own `roll_text` implementation. Curve is a cubic function (not copyrightable art); attribution row anyway. |
| 2 | Theme-token derivation recipe (5 colours → 21 tokens via fixed integer blends; WCAG gate) | Felucca · GPL-3.0-only (`gfx.c:81-173`; `tools/gen_ui_palettes.py`) | Adopt recipe + gate; our palette values are ours (from the site). Attribution row. |
| 3 | Canvas-strip + DMA blit + `LCD_IDLE` async redraw | Felucca/Dinghy/SubCore lineage · GPL-3.0-only | Already ours (inherited base). No new row needed; note continuity. |
| 4 | AA-font pipeline concept (4-bit alpha, Huffman, sub-pixel phases) | Felucca · GPL-3.0-only (`tools/gen_aa_font.py`) + Inter Tight (OFL) + Fukiai icons (MIT) | *Not adopting the pipeline for v0.1* (we keep bitmap FONT_S/L). If adopted later: attribution + OFL/MIT notices travel. |
| 5 | **Synthwave motif vocabulary** (striped sun, grid floor, palms, car light-trails, sparkles, VHS snow, glass cards, neon rules, dash bargraph, chrome-italic numerals, scanlines) | Skiff · https://github.com/illuminus5/skiff · GPL-3.0-only (`firmware/src/ui_neon.c`; `design/mock_neon.py`) — author's note: "**Our own pixel drawings**" (`ui_neon.c:3-4`) | **Pattern inspiration ONLY. We draw original pixel art; we never copy Skiff's arrays, code, or mockup outputs.** Attribution row cites Skiff as the motif-vocabulary reference. This is the highest-risk laundering trap — treat with care. |
| 6 | Design-rules culture (DESIGN.md as spec-first, issue-traced rules, legibility floor, ANIM OFF) | Skiff · GPL-3.0-only (`DESIGN.md`) | Adopt the *practice* (a DESIGN-LANGUAGE.md + rules traced to owner feedback); our text is ours. Attribution row. |
| 7 | Golden-hash UI regression + layout lint | Felucca/Skiff · GPL-3.0-only (`tests/ui_render.c`, `ui_golden.txt`) | Adopt the technique (FNV-1a hashes + ink-box lint); our harness is ours. Attribution row. |
| 8 | Loader-screen look (hub colours, 5×7 letters, running light, draw-before-USB-start) | Skiff (idea, 5×7 letters) + OberVave (execution, hub look) · GPL-3.0-only | **Already credited** in `LICENSING.md:15` (SubCore v0.2 carried it). Theme it with house tokens via `LDR_NAME`/`LDR_COLOUR` params; no code change needed. |
| 9 | RLE + palette splash compression | OberVave (`make_logo.py`) / SLOOP (`gen_logo.py`) · GPL-3.0-only | Adopt the *format* (PAL + RLE pairs) for `img2subcore.py --rle`; our encoder is ours. Attribution row. |
| 10 | Tile-diff present (send only what moved) | h1 · https://github.com/jakehandy/h1 · **MIT-declared atop a GPL/MPL chain** | **Pattern inspiration ONLY.** Recon §4.6 cautions: do not read h1 as precedent for permissive relaunch; our code stays GPL-3.0-only. If we implement dirty-rect paging, attribution row + GPL-compatible reimplementation. |
| 11 | All-code-over-pre-baked budget precedent (the measured rejection) | JIANT · https://github.com/juanjiant-bit/JIANT · GPL-3.0-only (`docs/TONIC-UI.md:37-39`) | Cite as the budget argument in §6; no code borrowed. Reference row. |
| 12 | CRT scanline row-conversion machinery | CUdGEL · https://github.com/voxmnemonic/CUdGEL · GPL-3.0-only WITH linking exception (**vendor-SDK lineage — different family**) | **Pattern only** (odd-row dimming constant); vendor-lineage code never enters SubCore. Reference row. |
| 13 | Tile immediate-mode + hash-skip renderer | Floop · https://github.com/DenisMtfl/Floop · GPL-3.0-only (`sloop3/app/gfx.h`) | Architecture inspiration for host/device parity; not adopted v1.0. Reference row. |
| 14 | Site identity (palette, bevel, glass sheen, chip taxonomy, starfield, reduced-motion) | **SubFM-1 site itself** (ours) — `site/css/site.css` | No external attribution; this document *is* the device translation of it. |

**Laundering guardrail:** rows 5, 10, 12 are *different-author visual ideas*. The rule for all
SubCore UI art: **original pixel drawings, original code, original palette values** — we borrow
vocabulary and technique, never arrays. Every borrowed *technique* still gets an attribution row
so LICENSING.md is complete even where no code is copied.

Implementation conformance: `kit_ui.h` contains NO copied pixel arrays, NO copied code from
Skiff/Felucca — the sun stripes (47 B) and star positions (20 B) are original tables generated
for this kit; the roll/ease/derivation adopt *rules and curve shapes* per rows 1–2; the VU/climb
ramp, grid horizon and scanline dimming are our integer geometry implementing ratified patterns
(rows 5, 11, 12). Glass sheen: site keeps exhibit sheen; device ships it OFF (q2 — different
surface, moiré caution, documented why).

---

## 9. Decision log — owner-ratified 2026-12-23 (VERBATIM)

Recorded verbatim from `SubFM-1/design-language/IMPLEMENTATION-PLAN.md` ("Ratified decisions"):

- q1 Typeface: Fira Sans + Share Tech Mono kept (techno-mono = Y2K voice); deep-dive stale font description gets corrected.
- q2 Scanlines/glass: scanlines ON backdrops only; glass OFF on device (site keeps exhibit sheen — different surface, documented why).
- q3 Intensity: subtle house accents default; committed hero screens (sun/grid/dusk) opt-in per app.
- q4 Palettes: house palette + WCAG-gated GREY/MONO/PAPER accessibility palettes retained.
- q5 Budgets: 64 KB total default ceilings (fonts 24 / icons 8 / splash 16 / backdrop 32), per-app override declared in app.json.
- q6 Numerals: FONT_L 32 px Share Tech Mono for v0.1; scaled digit sets deferred.
- Animation truth-rebasing: API.md "3 ms strip" bug fixed to ~20.5 ms @12 MHz (full frame 77 ms); all budgets rebased on measured reality [H from forensics].
- Attribution law: never copy Skiff ui_neon.c pixels or Felucca-family art silently; borrowed PATTERNS cited in LICENSING/attribution register rows; our primitives are original geometry implementing ratified patterns.

Binding inputs: `SUBCORE-DESIGN-LANGUAGE-DRAFT.md` (§a–f) · `fm1-ui-graphics-study.md`
(forensics, attribution register, tooling gaps) · `AUDIO-GUARANTEE-SPEC.md` (audio precedence
over pixels — non-negotiable ordering).

---

## 10. Proofs (this release)

Neutrality — **zero behaviour change by default** (additive-only footprint):

- `git diff` touches exactly one existing file: `docs/API.md` (the §3 timing-truth correction,
  surgical). Everything else is NEW: `firmware/src/kit_ui.h`, `docs/DESIGN-LANGUAGE.md`,
  `tests/ui_golden/`.
- Anchor literals ×1 each across `tools/build.py` + `firmware/src/store.h`, both files ZERO-diff:
  `DATA_FAMILY "TWOOP"`, `SCREEN_NAME "TWO OP"`, `SCREEN_COLOUR 0x471A`, `SCREEN_COLOUR2 0x755F`,
  `PRODUCT "FM-1_070"`, `STORE_MAGIC 0x54574F50u`, board prefix `"FM-1_07"`.
- Host engine render (default `tests/run_host.sh`, hello.txt): `dinghy`, `dinghy.wav`,
  `dinghy-1000.png`, `dinghy-3000.png` — **byte-identical** to pre-change baselines (sha256).
- Neutral loader screen (`tests/ldr_screen_test.c`): all four PPM states **byte-identical**.
- Device builds green on BOTH boards (`sh build.sh`, `sh build.sh --board smk37`); FM-1 artifacts
  `text.bin` / `data.bin` / `dinghy.bin` / `dinghy.fwsc` **byte-identical** to pre-change
  baselines — the kit leaks nothing into default images.
- Kit compile-proved with the REAL toolchain (pi32v2 clang, build.py flags) on both boards via a
  scratch app TU including `platform.c` + `kit_ui.h` exercising every public entry.

Golden harness — `tests/ui_golden/` (namespace: golden harness lives HERE only; sibling repos'
`tests/audio_guarantee/` and `tests/sim/` untouched):

- `run_golden.sh` renders 10 named screens through the EXISTING host rig (same compile-line shape
  as `tests/run_host.sh`, re-used not forked), converts each to a 2× PNG strip (PR evidence +
  future site-gallery source — one render, two consumers), and FNV-1a 64-hashes each screen's
  pixels into `tests/ui_golden/goldens.txt`.
- Verify: `sh tests/ui_golden/run_golden.sh` (exit nonzero on any drift). Regenerate on purpose:
  `UI_GOLDEN_UPDATE=1 sh tests/ui_golden/run_golden.sh`. Hashes stable across consecutive runs
  (proven twice); reduced-motion equivalence enforced (§4.4) in-program AND by hash.
- Deviation note: the plan suggested `tests/scripts/kit_demo.txt` as the demo vehicle; that
  directory feeds `run_host.sh` KEY-EVENT scripts to the unchanged engine, and wiring kit
  rendering into `dinghy.c` would violate zero-behaviour-change. The standalone harness above is
  the additive-safe equivalent (separate binary, separate runner, engine untouched).

## 11. Per-app responsibility

Screen layouts, page flow, motion choreography within §4 laws, own artwork within declared
`asset_budget_kb`, `app.json` metadata. Apps choose `sub_backdrop` style and whether to enable
scanlines — the base supplies the menu, the app picks the dish. **Guarantees the base enforces
on every app:** audio precedence (§4.2 law 4), legibility floor (§2, §5), reduced-motion
equivalence (§4.4), budget ceilings (§6), WCAG-gated palette (§5).

An app that includes `kit_ui.h`, sets its palette, and calls `sub_frame_motif` + `sub_header` +
`sub_backdrop(SUB_BD_DUSK)` + `sub_roll_text` gets the full house identity — Y2K synthwave,
AA-legible, audio-safe, budget-gated — without drawing a single custom pixel. **That is the
"no.1 base" promise: beauty and guarantees inherited, creativity delegated to layout.**