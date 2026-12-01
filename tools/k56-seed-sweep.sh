#!/bin/sh
# K56flex's simulated calls at other line-noise seeds (0.8.0 review): run
# test_answer_k56 once per seed with K56_KD_SEED set, PAR at a time, and
# list each seed whose run has a failed check. Exit 0 when every seed is
# clean, 1 otherwise. The seed the golden output pins is 4242; a change that
# only holds at that seed is not a fix.
#
#   tools/k56-seed-sweep.sh [FIRST [COUNT]]     default 4242 and 16
#
# BUILD (default build) holds the test program (built here); PAR (default 2)
# runs at a time. The outputs go to BUILD/seed-sweep/<seed>.txt.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
B=${BUILD:-build}
case $B in /*) ;; *) B=$ROOT/$B ;; esac
first=${1:-4242}
count=${2:-16}
par=${PAR:-2}
make -s -C "$ROOT" BUILD="$B" "$B/test_answer_k56" || exit 1
out=$B/seed-sweep
mkdir -p "$out"
last=$((first + count - 1))
seq "$first" "$last" | xargs -P "$par" -I{} sh -c "K56_KD_SEED={} '$B/test_answer_k56' > '$out/{}.txt' 2>&1"
bad=0
for s in $(seq "$first" "$last"); do
    if grep -q 'FAIL' "$out/$s.txt" || ! grep -q 'answer_k56: .* 0 failures' "$out/$s.txt"; then
        bad=$((bad + 1))
        echo "seed $s: $(grep 'FAIL' "$out/$s.txt" | head -3 | tr '\n' ' ')"
    fi
done
echo "k56 seed sweep: $((count - bad)) of $count seeds clean ($first .. $last)"
[ "$bad" -eq 0 ]
