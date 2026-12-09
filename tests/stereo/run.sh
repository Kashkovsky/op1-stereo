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
for t in usbtrack_stereo_test tape_width_test strip_width_page_test pairs_mix_test pairs_edit_test pairs_undo_test cpu_shed_test; do
    cc $flags "$root/tests/stereo/$t.c" -o "$out/$t"
    printf '%s: ' "$t"
    "$out/$t" | tail -1
done
