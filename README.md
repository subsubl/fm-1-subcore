<p align="center"><img src="assets/logo.png" width="96" alt="SubCore — carrying the Dinghy signet (designburg) per LICENSING.md"></p>

# SubCore

**The smallest boat to build your own on: the core firmware for the M-VAVE FM-1.**

SubCore is the pure base — everything an FM-1 firmware needs before it can be any fun, and no instrument inside.
Under it: the update path, the USB rescue, MIDI over USB and the TRS jack, USB audio, the keys, knobs and LEDs,
the screen, flash storage, and the same again for the M-VAVE SMK-37. On top sits a neutral reference engine — a
4-voice sine and the GLOBAL page, [zvenson's Dinghy](https://github.com/zvenson/dinghy) `dinghy.c` taken verbatim
as the slot you replace — so even the first build behaves like the smallest thing that could be an instrument.
Around it are the basics a player expects, as OberVave has them and Dinghy 0.6 packages them as a kit: MIDI clock
sync locked to the master, the MIDI channel, pitch bend, sustain, volume, a tempo and transport of its own, FM-1
Mirror, a backup to a file, VIBE LINK.

```
firmware/src/dinghy.c     <- your firmware's slot: the reference engine (~450 lines, a sine + the GLOBAL page). Start here.
firmware/src/platform.c   <- the plumbing (boot, USB, MIDI, updates, audio ISR, storage). Done; read it, don't fight it.
firmware/src/kit_*.h      <- the basics from OberVave via Dinghy 0.6: clock sync, MIDI controllers, mirror, backup, VIBE LINK. Take them.
firmware/src/store.h      <- where your data lives in flash, per board
firmware/src/*.c, hal/    <- Felucca's platform, as SLOOP / sloopDX / OberVave carry it; the SMK-37 layer
tools/, tests/, build.sh  <- the guarded build, the host tests, the installer
```

<p align="center"><img src="docs/screen.png" width="240" alt="SubCore's reference engine: the name, the note played, the keyboard with the keys that sound (host render)"></p>

> **The newer FM-1s' screen** (the units with the FM-1/M-VAVE logo under it): washed out, no reds, or blank until
> v0.2 — the panel now gets M-VAVE's own ST7789V register values in M-VAVE's order (`firmware/src/lcd.c`, synced
> from Dinghy 0.6.1, after Jake Handy's h1). **For every FM-1 firmware:**
> [docs/NEWER-FM1-SCREEN.md](docs/NEWER-FM1-SCREEN.md). Also synced (Dinghy 0.5): the newer units' flash chip, the
> UC25HQ80 (0xB36014), beside the Puya (0x856014) — before, a firmware built on this base saved to RAM only on them.

## What you get

| | |
| --- | --- |
| **Updates that always work** | `tools/fm1_install.py`, the web installers and the [FM-1 Firmware Hub](https://thefirmwarehub.com) reach your firmware over USB, so you (and your users) can always install the next build, or go back to the official firmware. |
| **USB rescue** | Hold **OCT-** while switching on: no sound, only the updater. If your firmware crashes twice at boot, the FM-1 goes there by itself. |
| **MIDI** | USB in and out (class compliant) and the FM-1's TRS MIDI IN, in one queue: `midi_get()` says where a message came from, `midi_send()`. Clock, start, stop and continue reach your app where they arrive (`MIDI_RT_HOOK`). |
| **MIDI clock sync** | `kit_clock.h`: a tick 24 times a quarter in the audio ISR, to the frame; our own tempo (PLAY, tap tempo) or a master's, locked to its beat (SYNC AUTO / INTERNAL — OberVave 3.5.4's PI loop; five minutes at odd tempos with jitter, no drift: `tests/clock_sync_test.py`). |
| **MIDI basics** | `kit_midi.h`: the channel (OMNI or 1..16, in and out), pitch bend slewed, mod wheel, sustain pedal, volume (CC 7), all notes off, program change, the other CCs handed to you. |
| **FM-1 Mirror · Backup · VIBE LINK** | `kit_mirror.h` (Patrick F. Kellogg's `screen_mirror`, MIT — the licence travels with it): your screen live and big on a computer. `kit_backup.h`: settings, blobs and slots to a file and back over SysEx. `kit_link.h` (FM-1): the FM-1 as a controller for the VIBE FM. |
| **USB audio** | The FM-1 shows up as a 16-bit stereo audio input (44.1 or 48 kHz): record it into any DAW or phone. Nothing to do. |
| **Panel · Screen · Storage** | 27 keys, 14 buttons, 7 encoders, the MASTER knob, the LEDs, by name. 240 × 240 colour, text in two sizes, canvases by DMA. Settings (4 KB), 8 blobs of 4 KB, 8 slots of 16 KB, each with a CRC, in places no other part of the flash is in reach of. |
| **Never waits for the screen** | `LCD_IDLE`: your app reads MIDI and the keys while the screen's DMA runs, so a chord never stumbles over a redraw. |
| **The SMK-37 too** | `./build.sh --board smk37` (Pro, Elite, MKE-P37): the same app on M-Vave's 37-key keyboard, with velocity, outer keys, 16 coloured pads, faders and wheels. [docs/SMK37.md](docs/SMK37.md) |
| **An update screen · A crash screen** | The update loader draws your name in your colour, what happens and what to do, also after an install was cut off (FM-1). A fault shows where it happened (the PC), then the FM-1 restarts. |
| **Host mode** | The same `dinghy.c` on your computer: the screen as images, the sound as a WAV, scripted keys, knobs, MIDI (USB and TRS, a clock), SMK-37 pads and wheels. No FM-1 needed to try an idea. |
| **Checks** | The build fails on what bricks or breaks an FM-1 firmware: a 64-bit division, a call into the chip ROM, too much RAM, a register touched outside `hal/`. [docs/RULES.md](docs/RULES.md) says why each one matters. |

## Build your own on SubCore

From nothing to your own firmware on the FM-1, step by step. Each step works before you go to the next.

### 1. Copy it

On GitHub: **Use this template** (top right on this page) or fork it, then clone your copy. Rename nothing yet:
first make sure the unchanged base builds on your machine.

### 2. Set up once

You need Linux on x86-64 (or macOS / Windows with Docker or WSL), Python 3 with Pillow, the JieLi toolchain
and three files of the JieLi AC79 SDK — the prerequisites are unchanged from Dinghy's:

```sh
pip3 install Pillow
tools/get_toolchain.sh                      # JieLi's clang for the chip, to ~/.jieli/toolchain
git clone --depth 1 --branch AC79NN_SDK_V1.2.1_2023-12-13 \
    https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git ~/fw-AC79_AIoT_SDK
```

On macOS the build runs the toolchain in a `linux/amd64` Docker container by itself (have Docker running).
`JIELI_TOOLCHAIN` and `AC79_SDK` point elsewhere if your copies live somewhere else. The full setup, the chip's
rules and how to turn this into your firmware: [docs/MAKE-IT-YOURS.md](docs/MAKE-IT-YOURS.md),
[docs/RULES.md](docs/RULES.md).

### 3. Hear it without an FM-1

```sh
tests/run_host.sh tests/scripts/hello.txt        # -> build/host/dinghy.wav and screen PNGs
```

Host mode runs the same `firmware/src/dinghy.c` on your computer: the sound as a WAV, the screen as images, keyed
by a script ([tests/host.c](tests/host.c) documents the lines; `tests/scripts/basics.txt` exercises the kit — the
GLOBAL page, the click, PLAY, a MIDI clock taking over, bend, sustain, CC 7). Most ideas can be tried here first,
in seconds. The whole suite: `sh tests/run_tests.sh` after `./build.sh`.

### 4. Your first change

Open [firmware/src/dinghy.c](firmware/src/dinghy.c) (~450 lines). The sound is `app_audio()`: it gets an empty
buffer of stereo frames and adds to it. Make the sine a square:

```c
s = ((int32_t)ph < 0 ? 8000 : -8000) * amp >> 15;     /* instead of s = (sine(ph) * amp) >> 15; */
```

Run `tests/run_host.sh` again and listen to `build/host/dinghy.wav`. The screen is drawn in `app_main()`, the keys
are read there too: change the text, add a knob ([docs/API.md](docs/API.md) has every call, the kit included).

### 5. Onto the FM-1

```sh
./build.sh                                       # -> build/dinghy.fwsc (fails on what would brick the FM-1)
python3 tools/fm1_install.py build/dinghy.fwsc   # over USB; asks before it writes, restarts into your build
python3 tools/fm1_install.py --info              # what runs on the connected FM-1
```

That is the whole loop: change, hear it on the host, build, install. Back to another firmware, or to the official
one, with the [FM-1 Firmware Hub](https://thefirmwarehub.com) in Chrome or Edge: this base (and every copy of it)
answers the hub's updater like every firmware there. Installing firmware is at your own risk.

### 6. When it goes wrong

- **It crashes:** the screen shows where (the PC), then the FM-1 restarts. Twice at boot and it goes to the USB
  rescue by itself.
- **It won't start at all:** hold **OCT-** while switching on: the USB rescue, no sound, only the updater. Install
  a working build (or another firmware from the hub) from there.
- **The build refuses:** it checks for a 64-bit division, a call into the chip ROM, too much RAM, a register touched
  outside `hal/`. [docs/RULES.md](docs/RULES.md) says why each one matters; read it before your first crash, not after.

### 7. Apps over a pinned base (hubs, catalogs, overlay builders)

One C file (`app_audio()` + `app_main()`) laid over a **tag-pinned** SubCore is the whole app model used by
[SubFM-1](https://github.com/subsubl/SubFM-1)'s builder (`tools/build_app.py`): the slot filenames (`dinghy.c` /
`dinghy.fwsc`), the seven identity strings it patches, the `identity <ID>` build-log line and the SDK pin format
are a documented contract — **[docs/APPS-INTERFACE.md](docs/APPS-INTERFACE.md)**. Read it before touching those
constants: a SubCore refactor that moves one fails app builds loudly, by design.

## Identity: owner-chosen family FM-1_07x (repoint landed)

Dev builds report **FM-1_070**, releases **FM-1_07Y**; on the SMK-37, **SMK-37 Pro_99Y** (`tools/build.py`).
**Owner decision 2026-12-23: the base's standalone family is `FM-1_07x`** — all ten minors 070–079 verified FREE
on the live catalog, SMK-37 prefixes stay. The repoint landed as ONE coordinated two-repo edit: the defaults moved
here AND SubFM-1's builder learned both literal generations (`ANCHOR_GENERATIONS` in its `tools/build_app.py`),
so trees pinned at `subcore-v0.1`/`v0.2` keep building on the older literals while standalone builds from this
tree report the owner family. Fail-closed semantics are unchanged: unknown, moved, duplicated or half-repointed
literals fail every overlay build loudly (exit 3), never silently — see [docs/APPS-INTERFACE.md](docs/APPS-INTERFACE.md),
Decision log, and SubFM-1 `docs/BUILDING.md`, "Anchor generations". Remaining identity strings (owner tag
`TWOOP`, screen name, colours, store magic) stay frozen interface until a future coordinated window.
Package and binary filenames stay Dinghy's (`dinghy.c`, `dinghy.fwsc`) by contract; renaming the slot is a
coordinated conversation with the overlay builders, not a surprise.

## Credits and lineage

The chain this base stands on:

- [Felucca](https://github.com/hugelton/Felucca) — Leo Kuroshita (@kurogedelic), Hügelton Instruments: the
  platform every piece here rides on.
- [SLOOP](https://github.com/isod89/sloop-fm1) — isod89: carries the Felucca platform forward.
- **OberVave** — zvenson: the platform wiring this base keeps (storage, `LCD_IDLE`, the SMK-37 wiring, the tests,
  the CI) and the origins of the kit (its clock lock is OberVave 3.5.4's PI loop; its backup protocol is
  OberVave's).
- [genkigenki/sloop-fm1](https://github.com/genkigenki/sloop-fm1) and the
  [fm1-to-smk37](https://github.com/genkigenki/fm1-to-smk37) kit — M. Geisler (genkigenki): the SMK-37 board layer.
- [Dinghy](https://github.com/zvenson/dinghy) — zvenson: the smallest boat of the family. v0.2 syncs Dinghy's
  0.5–0.6.1 hardware-compatibility bits and takes its reference engine verbatim; the newer FM-1s' screen register
  values were found and measured by [Jake Handy](https://github.com/jakehandy/h1) (credited in
  [docs/NEWER-FM1-SCREEN.md](docs/NEWER-FM1-SCREEN.md)), and the screen-mirror module is Patrick F. Kellogg's
  (`screen_mirror/`, MIT — its licence travels with the code).
- **SubCore** (this repo) — the purified base: v0.1 was the TWOOP instrument era (an eight-voice two-operator FM
  synth over the Dinghy v0.4-era platform, tag `subcore-v0.1`, immutable); v0.2 strips the instrument away and
  keeps the core, per the approved purification study of 2026-12-23 (option D: refine in place + sync the platform
  + adopt the base conventions). See [CHANGELOG.md](CHANGELOG.md).

GPL-3.0-only throughout; every copyright line and attribution is in [LICENSING.md](LICENSING.md). The logo is the
Dinghy signet by designburg (all rights reserved, not under the GPL — see LICENSING.md); a fork uses its own logo.

## Status

**v0.2 (RC, staged locally — not published).** Host-verified on 2026-12-23: the guarded cross-build passes for the
FM-1 and all three SMK-37 models; the full host suite passes (21 sections — real WAV + PNG renders, the five-minute
MIDI-clock lock with no drift, the SysEx backup protocol, the loader's screen, the flash maps, the update path, the
installer); and the overlay contract is proven against SubFM-1-sys' real builder (all seven anchors patched, package
identity decoded from the bytes, host render green). Hardware-compatibility fixes synced from zvenson/dinghy v0.6.1
(UC25HQ80 flash; the newer FM-1s' ST7789V screen sequence). Not yet bench-tested on a real FM-1 in this cycle — the
engine sticks to patterns the platform already proved on-device. See [CHANGELOG.md](CHANGELOG.md).

## License

GPL-3.0-only (`LICENSE`). Attribution, the third-party material (fonts, Patrick F. Kellogg's MIT `screen_mirror`,
the designburg signet) and the trademarks: [LICENSING.md](LICENSING.md). The JieLi AC79 SDK remains an external
Apache-2.0 dependency, read from your SDK checkout at build time and never vendored into this tree.