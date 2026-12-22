<p align="center"><img src="assets/logo.svg" width="96" alt="TWOOP"></p>

# TWOOP

**Two-operator FM, eight voices — the smallest thing that makes FM on an FM-1.**

TWOOP is a Hello World synth for the M-VAVE FM-1, built on Dinghy: eight voices of classic
two-operator FM — a modulator sine bending a carrier sine — four knobs, no menus, nothing
saved between power-offs. Under it is everything Dinghy carries: the update path, the USB
rescue, MIDI over USB and the TRS jack, USB audio, the keys, knobs and LEDs, the screen,
flash storage, and the same again for the M-VAVE SMK-37. It all works, so the whole
instrument is one file: `firmware/src/dinghy.c`.

## Controls

| | |
| --- | --- |
| **White keys** | the notes: the twelve lower white keys play do re mi fa sol la si do ... (as on the emulator), MIDI 36 up from there; a key takes the next of eight voice slots, last note over poly |
| **KNOB 1** | operator ratio: the modulator runs at 0.25x .. 1.5x of the carrier (steps of the frozen ratio table; the 2x step sits beyond the knob's travel) |
| **KNOB 2** | FM depth: 0.03 .. 0.25 of a cycle, the modulator's peak swing — from barely there to pronounced |
| **KNOB 3** | decay / brightness: 3 s down to 0.3 s to the sustain level, and the sustain level (0.25 .. 1.0) follows it |
| **KNOB 4** | volume |
| **HOME** | every voice fades out over 4 s, then silence. A key starts the sound again |
| **MASTER** | the platform's master volume, as always |

The envelope per voice: ~10 ms attack, exponential decay to the sustain level, the sustain
held while the key is down, a 300 ms release on key-up (a voice also frees itself at 4 s,
hard cap). No velocity, no portamento, no chorus — on purpose.

## Build

```sh
./build.sh                                       # -> build/dinghy.fwsc (fails on what would brick the FM-1)
./build.sh --release 0.1                         # identity FM-1_941, version 0.1
```

You need Linux on x86-64 (or macOS / Windows with Docker), Python 3 with Pillow, the JieLi
toolchain (`JIELI_TOOLCHAIN`, default `~/.jieli/toolchain`) and three files of the JieLi AC79
SDK (`AC79_SDK`, default `~/fw-AC79_AIoT_SDK`; see [docs/RULES.md](docs/RULES.md) and
[docs/MAKE-IT-YOURS.md](docs/MAKE-IT-YOURS.md) for the full setup). The build enforces the
chip's rules: integers only, no 64-bit division, no calls into the chip ROM, no registers
touched outside `hal/`, RAM and image budgets.

Identity: dev builds report **FM-1_940**, releases **FM-1_94Y** (`tools/build.py`). For v0.1
the package and binary filenames stay Dinghy's (`dinghy.c`, `dinghy.fwsc`) — only the identity
strings changed — so the web installers, the hub and the release workflow work as-is.

## Hear it without an FM-1

```sh
tests/run_host.sh tests/scripts/hello.txt        # -> build/host/dinghy.wav + screen PNGs
```

Host mode runs the same `firmware/src/dinghy.c` on your computer: the sound as a WAV, the
screen as images, keyed by a script ([tests/host.c](tests/host.c) documents the lines).
`tests/scripts/hello.txt` presses C4, turns the FM-depth knob, releases, and shoots the
screen mid-play. Without an FM-1, most ideas can be tried here first, in seconds.

## Install

- **Web installers / the [FM-1 Firmware Hub](https://thefirmwarehub.com)**: TWOOP answers the
  hub's updater like every Felucca-family firmware; its identity is FM-1_94x.
- **Over USB**: `python3 tools/fm1_install.py build/dinghy.fwsc` — asks before it writes,
  restarts into the new build; `--info` shows what runs on the connected FM-1.
- **Rescue**: hold **OCT-** while switching on — the USB rescue, no sound, only the updater.
  If a build crashes twice at boot, the FM-1 goes there by itself.

Installing firmware is at your own risk.

## Credits and lineage

TWOOP replaces Dinghy's ARP WAV engine with a two-operator FM synth and changes the identity
strings; the platform underneath is untouched. The chain it stands on:

- [Felucca](https://github.com/hugelton/Felucca) — Leo Kuroshita (@kurogedelic), Hügelton
  Instruments: the platform TWOOP rides on.
- [SLOOP](https://github.com/isod89/sloop-fm1) — isod89: carries the Felucca platform.
- **OberVave** — zvenson: the platform wiring Dinghy keeps (storage, `LCD_IDLE`, the SMK-37
  layer, the tests, the CI).
- [genkigenki/sloop-fm1](https://github.com/genkigenki/sloop-fm1) and the
  [fm1-to-smk37](https://github.com/genkigenki/fm1-to-smk37) kit — M. Geisler (genkigenki):
  the SMK-37 board layer.
- [Dinghy](https://github.com/wav0902/wav-fm1) — wav0902: the smallest boat of the family,
  and the base TWOOP is built on.

GPL-3.0-only throughout; every copyright line and attribution is in
[LICENSING.md](LICENSING.md). The logo is two overlapping circles — carrier and modulator.

## Status

**v0.1.** Host-verified: the build guards pass, the host render is audible (the acceptance
script above), the instruction budget and the full test suite are green. Not yet bench-tested
on a real FM-1; the engine sticks to patterns the platform already proved on-device (the
`m15`/`RT`/phase-accumulator shapes of Dinghy and SLOOP). Settings persistence is dropped for
v0.1 — the knobs restart gentle every power-on. What comes next is the obvious: velocity,
algo morphs, keeping the knobs.