# Licensing

SubCore is free software under the GNU General Public License, version 3 only (`GPL-3.0-only`, full text in
`LICENSE`). You may use, study, change and share it. If you give someone a firmware built from it, give them its
complete source under the same licence too. SubCore stands in Dinghy's place as this line's base —
Felucca → SLOOP → OberVave → Dinghy → SubCore — and every piece below is attributed to its makers.

No closed-source code is accepted into any SubFM tree; closed-source behaviors are rewritten
originally from observation, credited to open precedents. (Owner policy, 2026-12-23 — the family
gratitude ledger lives in SubFM-1's `docs/CREDITS.md`.)

## Who made what

| | |
| --- | --- |
| The platform: `firmware/hal/`, `firmware/loader/`, `crt0.S`, `app.ld`, `firmware/src/` (`usb.c`, `ota.c`, `recovery.c`, `lcd.c`, `gfx.c`, `libc.c`, `bootguard.h`, `uac_fir.h`), `tools/` | Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments ([Felucca](https://github.com/hugelton/Felucca)), with the changes of [SLOOP](https://github.com/isod89/sloop-fm1) (isod89) |
| The SMK-37 board layer: `firmware/hal/smk_input.h`, `fm1_flash_map.h`, the SMK-37 parts of `fm1_cc.h`, `fm1_flash.h`, `fm1_lcd_hw.h`, `lcd.c`, `ota.c`, `bootguard.h`, `firmware/loader/`, `tools/fm1pkg_make.py`, `tools/fm1_install.py`, `tools/build.py`; `firmware/src/smk_wheel.h`; `tests/ota_test.c`, `ldr_test.c`, `install_test.py`, `smk_wheel_test.c`, `smk_pkg_test.py` | Copyright (C) 2026 M. Geisler (genkigenki/makkuro), from [genkigenki/sloop-fm1](https://github.com/genkigenki/sloop-fm1) branch `smk37` (the reference port of the [fm1-to-smk37](https://github.com/genkigenki/fm1-to-smk37) kit) |
| The TRS MIDI IN `firmware/src/midi_uart.c` | Felucca's, as sloopDX carries it, with the ring read by content from Felucca [Salt] 0.9-salt14 by ChanceTheMaker (found by keremimo) |
| The update loader's screen: `firmware/loader/ldr_screen.c`, `tests/ldr_screen_test.c` | Copyright (C) 2026 zvenson (from OberVave, the Firmware Hub's look); the idea, a loader that draws, its 5 x 7 letters and the order of things from [Skiff](https://github.com/illuminus5/skiff) by illuminus5, GPL-3.0 |
| From OberVave: the storage (blobs, slots), `LCD_IDLE`, the SMK-37 wiring of `platform.c`, `store.h`, the pad event queue in `smk_input.h`, `tests/smk_flash_test.c`, `tests/run_tests.sh`, the CI workflow | Copyright (C) 2026 zvenson |
| The app `firmware/src/dinghy.c`, the wiring `platform.c`, the host mode `tests/`, the docs | zvenson |
| Synced into SubCore v0.2 (2026-12-23) from [zvenson/dinghy](https://github.com/zvenson/dinghy) v0.5–v0.6.1: the UC25HQ80 flash acceptance (`firmware/hal/fm1_flash_map.h`; the chip was seen via OberVave 3.3.1), the newer FM-1s' ST7789V register sequence (`firmware/src/lcd.c`'s `LCD_SEQ`) and `docs/NEWER-FM1-SCREEN.md` | Copyright (C) 2026 zvenson; the register values found and measured by Jake Handy ([jakehandy/h1](https://github.com/jakehandy/h1)), credited in the doc |
| From OberVave (0.6), synced the same way: `firmware/src/kit_clock.h` (the MIDI clock lock), `kit_midi.h`, `kit_backup.h`, `kit_link.h`, `kit_mirror.h` and the mirror hooks in `lcd.c`, `MIDI_RT_HOOK` in `usb.c` and `midi_uart.c`; `tests/clock_sync_test.py`, `tests/backup_test.c`, `tests/scripts/basics.txt`; the reference engine `firmware/src/dinghy.c` (HEAD) and the neutral loader-screen variant | Copyright (C) 2026 zvenson; the backup asked for by dmochen (zvenson/obervave#15) |

## Third-party material

| What | Licence | Where |
| --- | --- | --- |
| Terminus font 8x16 (ter-u16n), rendered into `firmware/gen/felucca_font.h` | SIL OFL 1.1 | `assets/fonts/Terminus-LICENSE.txt` |
| JieLi AC79 SDK: `uboot.boot`, `cfg_tool.bin`, `eq_cfg_hw.bin` are read from your SDK checkout at build time and placed in the package; no SDK files are in this tree | Apache-2.0 | <https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK> |
| The screen mirror: `firmware/src/screen_mirror/` (`screen_mirror.c`, `.h`), Copyright (c) 2026 Patrick F. Kellogg, for his FM-1 Mirror app | MIT | `firmware/src/screen_mirror/LICENSE` |
| Fonts rendered in THIS tree's `firmware/gen/felucca_font.h`: FONT_S Fira Sans (15 px), FONT_L Share Tech Mono — both SIL OFL 1.1. Share Tech Mono's licence text is at `firmware/gen/OFL-ShareTechMono.txt`; Fira Sans's text is not vendored yet (owner action). The Terminus row above describes the Dinghy-line default font, not this tree's rendering | SIL OFL 1.1 | `firmware/gen/OFL-ShareTechMono.txt` |

## The logo

`assets/logo.png` carries the designburg signet: Copyright (C) designburg, all rights reserved, not under
the GPL. It marks Dinghy itself; a fork uses its own logo. (v0.2 removed `assets/logo.svg`, the TWOOP-era mark of
the v0.1 instrument fork, per that rule; the signet stays because SubCore-as-base sits in Dinghy's position.)

## Trademarks

"Felucca" and "Hügelton Instruments" are names of Hügelton Instruments; "M-VAVE", "FM-1", "SMK-37" and "MKE-P37"
belong to their owners. Dinghy is not made or endorsed by them. The same is true of SubCore.

## SubCore (this base)

Copyright (C) 2026 SubCore contributors (Prometheus lab), for the v0.2 changes listed below; everything inherited
stays under the copyrights and licences above. SubCore is GPL-3.0-only, like Dinghy.

v0.2 purifies the tree into the pure core-firmware base (the approved purification study of 2026-12-23, option D —
refine in place + sync the platform from zvenson/dinghy v0.6.1 + adopt the base conventions):

- The engine slot `firmware/src/dinghy.c` is Dinghy's neutral reference sine, taken verbatim from
  [zvenson/dinghy](https://github.com/zvenson/dinghy) @ 14cda7a except ONE added line (`#define APP_NAME "SUBCORE"`,
  the base's own display name). The TWOOP engine of v0.1 is gone from the base — it lives on in the immutable
  `subcore-v0.1` tag and in SubFM-1-sys' `apps/twoop`.
- The kit (`kit_*.h`, `screen_mirror/` — Patrick F. Kellogg's MIT module, its LICENSE travelling with it) and the
  hardware-compatibility fixes (UC25HQ80 flash; the newer FM-1s' ST7789V screen sequence, values by Jake Handy) are
  synced in — rows above.
- The instrument-era identity is removed: the TWOOP mark (`assets/logo.svg`), the ARP WAV emulator pages, the
  orphaned lettering art (`neon_img.h`), stale strays and the nested `firmware/.github/` publisher; the workflow
  `acid.yml` is de-branded. The SEVEN overlay anchor literals (`tools/build.py`'s BOARD_PREFIX / DATA_FAMILY /
  SCREEN_NAME / SCREEN_COLOUR / SCREEN_COLOUR2 / PRODUCT and `store.h`'s STORE_MAGIC) are KEPT BYTE-IDENTICAL as
  documented placeholders — SubFM-1-sys' `tools/build_app.py` patches exactly those strings
  ([docs/APPS-INTERFACE.md](docs/APPS-INTERFACE.md)).
- `firmware/src/acid_tables.h` and `tests/host.c`'s host stubs are kept ON PURPOSE: v0.1-era single-file app
  engines (which `#include "acid_tables.h"` / call `fm1_ticks()`) must keep compiling when overlaid on a newer base.
- The JieLi AC79 SDK remains an external Apache-2.0 dependency, read from the builder's SDK checkout at build time
  and NEVER vendored into this tree (third-party table above).

### History: v0.1, the TWOOP instrument era

Copyright (C) 2026 TWOOP contributors (Prometheus lab), for the changes listed below; everything inherited stays
under the copyrights and licences above. TWOOP is GPL-3.0-only, like Dinghy.

Changes from Dinghy: the app engine in `firmware/src/dinghy.c` was replaced — the ARP WAV demo became TWOOP, an
eight-voice two-operator FM synth — and the identity strings changed (`APP_NAME`, `tools/build.py`'s BOARD_PREFIX /
DATA_FAMILY / SCREEN_NAME / SCREEN_COLOUR, `store.h`'s STORE_MAGIC / DATA_FAMILY fallbacks). The splash was shortened
to ~1.5 s and the screens reduced to one page; settings persistence was dropped for v0.1. Package and binary filenames
are unchanged (`dinghy.c`, `dinghy.fwsc`). `assets/logo.svg` in this tree is the fork's own mark — two overlapping
circles, carrier and modulator — per the rule above that a fork uses its own logo; `assets/logo.png` remains the
Dinghy signet and is untouched. `tests/scripts/hello.txt` and this fork's README came with the change.

[v0.2 note, added: this section is preserved verbatim as history. The mark, engine and framing it describes were
removed from the base in v0.2; the magic values and identity strings themselves remain, as documented placeholders.]
