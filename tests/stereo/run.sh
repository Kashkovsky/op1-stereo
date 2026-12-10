#!/bin/sh
# Builds and runs the stereo tape host tests (address and UB sanitizers). Usage: tests/stereo/run.sh [out-dir]
# Copyright (C) 2026 the op1-stereo authors. GPL-3.0-or-later with the OP-1 firmware permission (see LICENSE and NOTICE).
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:-$(mktemp -d)}
sdk="$root/ext/kennel/synth_sdk"
flags="-O1 -g -Wall -fsanitize=address,undefined -fno-sanitize-recover=undefined -DOP1_HOST -I $root/tests/stereo -I $sdk -I $sdk/plugins/strip"
printf 'clipboard header writers: '                  # one writer, op1_clipboard_write: it forgets a pair lift
if grep -rnE '\*\) *0x01AA71[01][0-9A-Fa-f] *=[^=]' "$sdk" --include='*.c' --include='*.h'; then echo FAIL; exit 1; fi
echo ok
printf 'STEFAN switch toast: '                       # the row must name the refusal stefan_guard_test checks for
grep -q 'KN_STEFAN_EREC.*"stop recording first"' "$sdk/screens/tfscreen.c" || { echo FAIL; exit 1; }
echo ok
fx="$sdk/plugins"
for t in usbtrack_stereo_test tape_width_test strip_width_page_test pairs_mix_test pairs_edit_test pairs_undo_test cpu_shed_test slot_stereo_test stefan_rec_test pairs_rec_test stefan_guard_test l1dump_test; do
    extra=
    [ "$t" = slot_stereo_test ] && extra="$fx/juni_chorus/juni_chorus.c $fx/warble/warble.c $fx/warble/warble_dsp.c $fx/crush/crush.c $fx/crush/crush_dsp.c -Wno-unused-variable"
    [ "$t" = stefan_guard_test ] && extra="$sdk/tape/tm_on.c"      # its own site table and poke: a second unit
    cc $flags "$root/tests/stereo/$t.c" $extra -o "$out/$t"
    printf '%s: ' "$t"
    "$out/$t" "$out" | tail -1
done
# the dump l1dump_test wrote, through the owner's check script: the good one passes and splits, one changed byte fails
python3 "$root/tools/stereo/l1dump_check.py" "$out/kn_l1dump.bin" | head -1
test -s "$out/kn_l1dump.ffa00000.bin" && test -s "$out/kn_l1dump.ff800000.bin"
if python3 "$root/tools/stereo/l1dump_check.py" --check "$out/kn_l1dump_bad.bin"; then echo "FAIL: a damaged dump passed"; exit 1; fi
# the owner's fetch page (tools/stereo/l1dump_fetch.html) against the device's recorded replies
if command -v node >/dev/null; then printf 'l1dump_fetch_test: '; node "$root/tests/stereo/l1dump_fetch_test.mjs" "$out"; else echo "l1dump_fetch_test: skipped (no node)"; fi
