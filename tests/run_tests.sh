#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# AERIAL's tests (in WSL or on Linux):
#   - the sound on the computer (tests/synth_test.c): the notes in the scale or chord, the arpeggios, SLIDE, DENSITY,
#     the delay on the beat, GAP, the throws, the crackle's grid, every oscillator's level
#   - the dice (tests/dice_test.c): 100 TONAL throws at 90 and 150 BPM, shrill and busy ones few (RADIO is so on purpose)
#   - the host simulator runs every script in app/tests/ (but migrate_*: they need a flash image an older AERIAL
#     saved, see migrate_v5.txt); a script fails on a FAIL line or a non-zero exit
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
OUT="$ROOT/build/tests"
mkdir -p "$OUT"
fails=0
CC="${CC:-cc}"
$CC -O2 -Wall -DPLAT_HOST -Ibase/include -Iapp/synth tests/synth_test.c app/synth/synth.c app/synth/dice.c -lm     -o build/synth_test
if build/synth_test >"$OUT/synth.log" 2>&1; then echo "ok    synth"; else
    echo "FAIL  synth"; grep -i "fail\|expected otherwise" "$OUT/synth.log"; fails=$((fails + 1)); fi
$CC -O2 -Wall -DPLAT_HOST -Ibase/include -Iapp/synth tests/dice_test.c app/synth/synth.c app/synth/dice.c -lm     -o build/dice_test
if DICE_CHAR=0 build/dice_test 100 90 150 >"$OUT/dice_throws.log" 2>&1; then echo "ok    dice (shrill, busy)"; else
    echo "FAIL  dice (shrill, busy)"; cat "$OUT/dice_throws.log"; fails=$((fails + 1)); fi
sh build.sh --host >"$OUT/host-build.log" 2>&1 || { cat "$OUT/host-build.log"; exit 1; }
for t in app/tests/*.txt; do
    name="$(basename "$t" .txt)"
    case "$name" in migrate_*) continue ;; esac
    env=""
    case "$name" in boot_dice) env="AERIAL_BOOT_DICE=1" ;; esac   # (the others start from the default patch)
    mkdir -p "$OUT/$name"
    if env $env app/build/host/aerial_host "$t" "$OUT/$name" >"$OUT/$name.log" 2>&1 && ! grep -q '^ *FAIL' "$OUT/$name.log"; then
        echo "ok    $name"
    else
        echo "FAIL  $name"
        grep '^ *FAIL' "$OUT/$name.log" || tail -5 "$OUT/$name.log"
        fails=$((fails + 1))
    fi
done
[ "$fails" = 0 ] || { echo "$fails failed"; exit 1; }
echo "all passed"
