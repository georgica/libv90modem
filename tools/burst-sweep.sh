#!/bin/sh
# The V.34 upstream receiver's bursts (0.8.0 F13): tools/burst_sweep.c over
# a grid of cells, at the rate TRN's rule gives (the cap) and one step past
# it (the tool built with -DV34UP_RATE_PLUS=1), counting 100 ms windows of
# data mode with 32 or more wrong bits.
#
#   tools/burst-sweep.sh [OUT]    the whole grid; one line per cell in
#                                 OUT/cells.txt (default build/burst-sweep),
#                                 the burst counts summed per mode, step,
#                                 SNR and echo in OUT/summary.txt
#
#   MODES="p34 v34" (v3429: v34 at 3429 symbols a second, 0.8.0 F19)  SNRS="33 34 35 36 37 38 39"  ECHOS="20 26 32"
#   ALIGNS="0 1 2 3 4 5"  SEEDS=16  STEPS="0 1"  JOBS=nproc
#
# Host only, a development tool: not part of check. Each cell is 4 s of
# data mode after a start-up (about 0.2 s of host time).
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT" || exit 1
OUT=${1:-$ROOT/build/burst-sweep}
MODES=${MODES:-p34 v34}; SNRS=${SNRS:-33 34 35 36 37 38 39}; ECHOS=${ECHOS:-20 26 32}
ALIGNS=${ALIGNS:-0 1 2 3 4 5}; SEEDS=${SEEDS:-16}; STEPS=${STEPS:-0 1}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
CC=${CC:-cc}
mkdir -p "$OUT" || exit 1
make -s BUILD="$OUT/lib" "$OUT/lib/libtest.a" || exit 1
for st in $STEPS; do
    # the engines that take the rate, built again with the step (they come
    # before the archive, whose own copies are then not linked)
    $CC -std=c99 -O2 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -DV34UP_RATE_PLUS="$st" \
        -Itest -Iv90 -Imodem -Isim -Iv92 -Iv34 -o "$OUT/burst_sweep.$st" \
        tools/burst_sweep.c modem/p34d.c modem/v34dx.c "$OUT/lib/libtest.a" -lm || exit 1
done
cells=$OUT/cells.txt
: > "$cells"
for st in $STEPS; do for m in $MODES; do for s in $SNRS; do for e in $ECHOS; do for a in $ALIGNS; do
    k=0
    while [ $k -lt "$SEEDS" ]; do echo "$st $m $s $e $a $k"; k=$((k + 1)); done
done; done; done; done; done |
    xargs -P "$JOBS" -n 6 sh -c 'o=$("$0/burst_sweep.$1" "$2" "$3" "$4" "$5" "$6") && echo "$1 $o"' "$OUT" > "$cells.tmp" ||
    { echo "burst-sweep: a cell failed"; exit 1; }
# (sh -c: $0 is OUT, then the cell: step, mode, snr, echo, align, seed; each
# cell's line is written whole, so that the parallel cells do not mix)
sort -k1,1n -k2,2 -k3,3n -k4,4n -k5,5n -k6,6n "$cells.tmp" > "$cells" && rm -f "$cells.tmp"
# per step, mode, SNR and echo: cells, cells with a burst, bursts, the rates
# taken, the mean TRN and data-mode SNR
awk '$7 == "nodata" { nd[$1" "$2" "$3" "$4]++; next }
     { k = $1" "$2" "$3" "$4; n[k]++; if ($12 > 0) c[k]++; b[k] += $12; t[k] += $8; d[k] += $9;
       r[k] = (index(r[k], " "$7" ") ? r[k] : r[k]" "$7" ") }
     END { for (k in n) printf "%s cells %d with_burst %d bursts %d trn %.1f data %.1f nodata %d rates%s\n",
                                k, n[k], c[k] + 0, b[k] + 0, t[k] / n[k] / 10, d[k] / n[k] / 10, nd[k] + 0, r[k] }' "$cells" |
    sort -k1,1n -k2,2 -k3,3n -k4,4n > "$OUT/summary.txt"
cat "$OUT/summary.txt"
