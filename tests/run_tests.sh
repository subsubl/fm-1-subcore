#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Dinghy's host tests (no hardware). Run from the repo root after building, the SMK-37 first, the FM-1 last
# (both boards write the same build/ intermediates; the tests expect the FM-1 binaries):
#   BOARD=smk37 sh build.sh; BOARD=smk37 MODEL=elite sh build.sh; BOARD=smk37 MODEL=mke sh build.sh; sh build.sh
#   sh tests/run_tests.sh
# The FM-1 app on the host (tests/run_host.sh), MIDI and the SMK-37 on the host (tests/scripts), the flash map, the
# update path (ota.c, the loader, tools/fm1_install.py; from the fm1-to-smk37 kit's reference layer,
# genkigenki/sloop-fm1 smk37) and the packages.
set -e
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"   # (fm1pkg_make.py: the SDK files of a package)
cd "$(dirname "$0")/.."
OUT=build/host
mkdir -p "$OUT"
CC="${CC:-cc} -O1 -Wall -Wno-unused-function"
fail=0
run() { echo "== $1"; shift; "$@" || fail=1; }

[ -f build/dinghy.fwsc ] || { echo "run ./build.sh first"; exit 1; }

run "FM-1 app on the host: the default script plays, screens and sound" sh tests/run_host.sh
run "SMK-37 app on the host: the default script" env BOARD=smk37 sh tests/run_host.sh
run "FM-1 MIDI: USB, the TRS jack, a clock, the channel" sh tests/run_host.sh tests/scripts/midi.txt
run "SMK-37: velocity, a pad, an outer key, the pitch wheel" env BOARD=smk37 sh tests/run_host.sh tests/scripts/smk37.txt
run "FM-1 basics: GLOBAL page, click, PLAY, a MIDI clock, bend, sustain, CC 7, all notes off" sh tests/run_host.sh tests/scripts/basics.txt
run "MIDI clock sync: locked to a master for 5 minutes, no drift (kit_clock.h)" python3 tests/clock_sync_test.py
run "Capability Hub resolver: registry hygiene, refusal families, cost sums vs hand-computed refs, determinism (tools/cap_manifest.py)" python3 tests/cap_manifest_test.py
$CC -DFM1_CAPS_HOST_SIM -DFM1_CAP_HWFFT -DFM1_CAP_CRC -Ifirmware/hal -Ifirmware/src -o "$OUT/hub_selftest_host" tests/caps/hub_selftest_host.c
run "Capability Hub PR-2 host harness: JL_FFT write sequences vs the SDK driver order, zero-copy, refusals (-1/-2/-3/-4), CRC vectors vs the decoded-engine model (tests/caps/hub_selftest_host.c)" "$OUT/hub_selftest_host"
run "Capability Hub PR-2: gate erasure, vector determinism, independent CRC refs, SDK transcription, build-hook wiring (tests/caps_test.py)" python3 tests/caps_test.py
run "Capability Hub PR-3: overlay-aware gates -- resolver refusal families, declaration precedence, gate-logic invariance under declared profiles, fixture/store integrity (tests/overlay_test.py)" python3 tests/overlay_test.py
run "Capability Hub PR-4: generated Capabilities doc -- byte-compare drift guard + live tamper controls + prose phrase-identity vs the sha-pinned pre-PR-4 baseline (tests/caps_doc_test.py)" python3 tests/caps_doc_test.py
$CC -Ifirmware/hal -Ifirmware/src -o "$OUT/backup_test" tests/backup_test.c
run "backup over SysEx: HELLO, READ, ERASE, WRITE, DONE, the region guard (kit_backup.h)" "$OUT/backup_test"

# Audio Guarantee Phase 1 (tests/audio_guarantee/): the spine's ring mechanics, P1-P4 ladder
# under forced-overrun injection, telemetry, save gate and parameter-plane primitives. Isolated
# additive block -- it touches nothing above; the suite bar still counts these two binaries.
$CC -Ifirmware/src -o "$OUT/ag_ring_test" tests/audio_guarantee/ring_test.c
run "Audio guarantee spine: mirror ring, P1-P4 underrun ladder, deadline telemetry, silent-moment save gate, click-free plane (audio_guarantee.h)" "$OUT/ag_ring_test"
$CC -o "$OUT/ag_master_gain_test" tests/audio_guarantee/master_gain_test.c
run "Master gain glide ported from OberVave 3.7 (master_gain.h): steady/glide/clamp/click-energy/knob-drift" "$OUT/ag_master_gain_test"

$CC -DBOARD_SMK37=1 -Ifirmware/hal -o "$OUT/smk_flash_test" tests/smk_flash_test.c
run "SMK-37 flash map: settings, blobs, owner tag, slots in the store; never the head, BTIF/USRTRIM, USR, key_mac" "$OUT/smk_flash_test"
$CC -o "$OUT/smk_wheel_test" tests/smk_wheel_test.c
run "SMK-37 pitch wheel: the bend is back to 0 at rest, however slowly the wheel was moved" "$OUT/smk_wheel_test"

$CC -o "$OUT/ota_test" tests/ota_test.c
run "M-UPGRADE entry (FM-1)" "$OUT/ota_test" build/dinghy.fwsc
head -c 60000 build/dinghy.bin > "$OUT/old_app.bin"
python3 tools/fm1pkg_make.py "$OUT/old_app.bin" build/loader/ota.bin "$OUT/old.fwsc" >/dev/null
$CC -o "$OUT/ldr_screen_test" tests/ldr_screen_test.c
run "update loader's screen (from Skiff): UPDATE MODE, WRITING and its bar, UPDATE FAILED" "$OUT/ldr_screen_test" "$OUT"
$CC -o "$OUT/ldr_test" tests/ldr_test.c
run "update loader (FM-1): other app -> this build" "$OUT/ldr_test" "$OUT/old.fwsc" build/dinghy.fwsc

# SMK-37: the OTA staging and the loader windows on SMK-layout packages (made here from the FM-1 binaries: only the
# layout and the protocol are under test), then the real SMK packages
python3 tools/fm1pkg_make.py --board smk37 build/dinghy.bin build/loader/ota.bin "$OUT/smk_new.fwsc" >/dev/null
python3 tools/fm1pkg_make.py --board smk37 "$OUT/old_app.bin" build/loader/ota.bin "$OUT/smk_old.fwsc" >/dev/null
run "SMK-37 package layout (fm1pkg_make --board smk37): PRCT 0x9D000, stock region table" \
    python3 tests/smk_pkg_test.py "$OUT/smk_new.fwsc" "SMK-37 Pro_900"
$CC -DBOARD_SMK37=1 -o "$OUT/ota_test_smk" tests/ota_test.c
run "M-UPGRADE entry, SMK-37 Pro (staging 0xBB000, parm ota-SMK-37 Pro_016)" "$OUT/ota_test_smk" "$OUT/smk_new.fwsc"
for m in 1 2; do
    $CC -DBOARD_SMK37=1 -DT_MODEL=$m -o "$OUT/ota_test_smk_m$m" tests/ota_test.c
    run "M-UPGRADE entry, SMK-37 model $m (1 Elite, 2 MKE-P37): identity and parm under its name" "$OUT/ota_test_smk_m$m" "$OUT/smk_new.fwsc"
done
$CC -DBOARD_SMK37=1 -o "$OUT/ldr_test_smk" tests/ldr_test.c
run "update loader, SMK-37: app area 0x4000-0x9CFFF, protected ranges untouched" "$OUT/ldr_test_smk" "$OUT/smk_old.fwsc" "$OUT/smk_new.fwsc"
found=0
for m in ":SMK-37 Pro_99" "-elite:SMK-37 Elite_99" "-mke:MKE-P37_99"; do
    for f in build/dinghy*-smk37${m%%:*}.fwsc; do
        [ -f "$f" ] || continue
        found=1
        v=$(echo "$f" | sed -n 's/.*dinghy-[0-9]\.\([0-9]\).*/\1/p'); v=${v:-0}
        run "SMK-37 package $f: layout, identity ${m#*:}$v, the loader marker" python3 tests/smk_pkg_test.py "$f" "${m#*:}$v"
    done
done
[ "$found" = 1 ] || echo "(no SMK-37 packages in build/: BOARD=smk37 sh build.sh first)"

run "installer (tools/fm1_install.py): FM-1 and SMK-37, install and the update-mode resume check the model" python3 tests/install_test.py

[ "$fail" = 0 ] && echo "ALL TESTS PASSED" || echo "SOME TESTS FAILED"
exit "$fail"
