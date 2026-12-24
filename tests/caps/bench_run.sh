#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Capability Hub PR-2 bench-leg builder/announcer (tests/caps/bench_run.sh).
#
# HONEST LABELLING (ledger §5.5 verification-debt rule):
#   * This script BUILDS and ANNOUNCES the armed lab image. It cannot flash or
#     read .noinit from here -- those steps need iron + a probe; the procedure
#     lives in BENCH-RESULTS.md and is printed below for the operator.
#   * The CI-provable legs (write sequences, zero-copy, refusals, CRC vectors
#     vs the decoded-engine model) run OFF TARGET in tests/caps/hub_selftest_host.c
#     via tests/run_tests.sh. Everything this image proves happens ON TARGET is
#     labelled accordingly and lands in BENCH-RESULTS.md or nowhere.
#
# Usage:  sh tests/caps/bench_run.sh          (FM-1, both caps declared+armed)
set -e
cd "$(dirname "$0")/../.."
export JIELI_TOOLCHAIN="${JIELI_TOOLCHAIN:-$HOME/.jieli/toolchain}"
export AC79_SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
unset FM1_CAPS || true

echo "== Capability Hub PR-2 bench image: declaring hw-fft,hw-crc + arming SELFTEST"
echo "== NOTE: NON-canonical config (declared caps + DINGHY_DEFS knob) -- the layout"
echo "==       canary stands down BY DESIGN; the DEFAULT no-caps build keeps the"
echo "==       golden-parity contract and is rebuilt separately (capture_post.sh)."
FM1_CAPS="hw-fft,hw-crc" DINGHY_DEFS="-DFM1_CAP_SELFTEST=1" \
  PYTHON="${PYTHON:-/usr/bin/python3}" sh build.sh

echo
echo "== Built. ON-TARGET procedure (BENCH-RESULTS.md §'Bench run procedure'):"
echo "   1. flash with tools/fm1_install.py (dev identity FM-1_070)"
echo "   2. power-on: fm1_caps_selftest() runs ONCE at boot, main-loop context"
echo "   3. objdump -t build/dinghy.elf | grep fm1_caps_st -> probe-read the .noinit block:"
echo "      magic must be 0x53504143 ('CAPS'); checks_failed must be 0;"
echo "      rt_max_dev records worst round-trip recovery deviation (words)."
echo "   4. record the run in tests/caps/BENCH-RESULTS.md (dated, with versions)."
echo "      checks_failed>0 = investigate; NEVER widen the committed bands."
