#!/bin/sh
# A/B runs: two builds, A (the base) and B (the change), alternately over
# the same seeds and fault profiles, each trial graded pass or fail; then
# each arm's pass rate, the trials where they differ, and a confidence
# figure for the difference.
#
#   tools/ab-run.sh [-s SEEDS] [-p PROFILES] [-m MODS] [-r ROUNDS]
#                   [-x 'TRIAL ARGS'] [-o OUT] A B
#
#   A, B         each arm: a trial program (anything taking MOD PROFILE SEED
#                and exiting 0 for a pass, 1 for a fail, as build/bearer-trial
#                does); a build directory holding bearer-trial; "." for this
#                tree (make build/bearer-trial); or git:REF, the tree at REF
#                (git archive, never a worktree) under build/ab/, its
#                development archive built there and this tree's trial
#                harness (tools/bearer_trial.c, test/callpair.h,
#                test/bearerrun.h, sim/) linked against it, so that a REF from
#                before the harness can be the base
#   -s SEEDS     1-10 (the default), or a list: 1,4,9
#   -p PROFILES  sim/impair's profiles, comma-separated (default
#                loss,late,dup,ht802v2,audiocodes)
#   -m MODS      modulations (default V.32bis,V.22bis,V.34,V.90)
#   -r ROUNDS    each trial this many times (default 1: the simulator gives
#                the same result every time; more for an arm that does not,
#                such as a runner of live calls)
#   -x ARGS      more arguments for every trial (bearer-trial: "-s 30",
#                "-g 950", ...)
#   -o OUT       the trials' lines into OUT (default build/ab/trials.txt)
#
# The order alternates trial by trial (A then B, then B then A), so that
# whatever drifts with time (a machine's load, a live line) falls on both
# arms alike. A trial's pair is the same MOD PROFILE SEED on both arms.
#
# The report: per arm the passes, the rate and its 95 % Wilson interval;
# per modulation and profile the passes of each; the pairs that differ
# (A passed and B failed: b; A failed and B passed: c) and McNemar's exact
# two-sided p for b against c (the chance of a split at least that uneven
# if the change made no difference); then "B better", "B worse" (p < 0.05)
# or "no difference shown". Exit 0, or 2 for a usage or build error.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SEEDS=1-10; PROFILES=loss,late,dup,ht802v2,audiocodes; MODS=V.32bis,V.22bis,V.34,V.90; ROUNDS=1; XARGS=; OUT=
usage() { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//' >&2; exit 2; }
while getopts s:p:m:r:x:o:h o; do
    case $o in
    s) SEEDS=$OPTARG ;; p) PROFILES=$OPTARG ;; m) MODS=$OPTARG ;; r) ROUNDS=$OPTARG ;;
    x) XARGS=$OPTARG ;; o) OUT=$OPTARG ;; *) usage ;;
    esac
done
shift $((OPTIND - 1))
[ $# -eq 2 ] || usage
case $ROUNDS in ''|*[!0-9]*|0) echo "ab-run: -r wants a count" >&2; exit 2 ;; esac
AB=$ROOT/build/ab
mkdir -p "$AB" || exit 2
[ -n "$OUT" ] || OUT=$AB/trials.txt

# the seeds as a list
case $SEEDS in
*-*) lo=${SEEDS%-*}; hi=${SEEDS#*-}; SEEDLIST=$(awk -v a="$lo" -v b="$hi" 'BEGIN { for (i = a; i <= b; i++) print i }') ;;
*) SEEDLIST=$(echo "$SEEDS" | tr ',' ' ') ;;
esac

# an arm's spec to the program to run
arm() {
    spec=$1
    case $spec in
    git:*)
        ref=${spec#git:}
        sha=$(git -C "$ROOT" rev-parse --short "$ref^{commit}" 2>/dev/null) || { echo "ab-run: no commit $ref" >&2; return 1; }
        d=$AB/$sha
        if [ ! -x "$d/bearer-trial" ]; then
            echo "ab-run: building $ref ($sha) in $d" >&2
            rm -rf "$d" && mkdir -p "$d/src" || return 1
            git -C "$ROOT" archive "$sha" | tar -x -C "$d/src" || return 1
            (cd "$d/src" && unset MAKEFLAGS BUILD && make -s -j2 BUILD=build build/libv90modem-dev.a) > "$d/build.log" 2>&1 \
                || { tail -5 "$d/build.log" >&2; return 1; }
            # this tree's harness and simulator against REF's library
            ${CC:-cc} -std=c99 -O2 -D_POSIX_C_SOURCE=200809L -I"$d/src/include" -I"$ROOT/test" -I"$ROOT/sim" \
                -o "$d/bearer-trial" "$ROOT/tools/bearer_trial.c" "$ROOT/sim/bert.c" "$ROOT/sim/impair.c" \
                "$ROOT/sim/resamp.c" "$ROOT/sim/dschan.c" "$ROOT/sim/g711.c" "$ROOT/sim/noise.c" \
                "$d/src/build/libv90modem-dev.a" -lm >> "$d/build.log" 2>&1 || { tail -5 "$d/build.log" >&2; return 1; }
        fi
        echo "$d/bearer-trial" ;;
    .)
        (cd "$ROOT" && make -s build/bearer-trial) >&2 || return 1
        echo "$ROOT/build/bearer-trial" ;;
    *)
        if [ -d "$spec" ]; then
            [ -x "$spec/bearer-trial" ] || { echo "ab-run: no $spec/bearer-trial (make BUILD=$spec $spec/bearer-trial)" >&2; return 1; }
            (cd "$spec" && echo "$PWD/bearer-trial")
        elif [ -x "$spec" ]; then
            case $spec in /*) echo "$spec" ;; *) echo "$PWD/$spec" ;; esac
        else
            echo "ab-run: $spec is no program, directory or git:REF" >&2; return 1
        fi ;;
    esac
}
PA=$(arm "$1") || exit 2
PB=$(arm "$2") || exit 2
echo "ab-run: A = $1 ($PA)"
echo "ab-run: B = $2 ($PB)"

# the trials, the order alternating
: > "$OUT" || exit 2
i=0
for m in $(echo "$MODS" | tr ',' ' '); do
  for p in $(echo "$PROFILES" | tr ',' ' '); do
    for s in $SEEDLIST; do
      r=1
      while [ "$r" -le "$ROUNDS" ]; do
        for which in $(if [ $((i % 2)) -eq 0 ]; then echo A B; else echo B A; fi); do
            if [ "$which" = A ]; then prog=$PA; else prog=$PB; fi
            # shellcheck disable=SC2086
            line=$("$prog" $XARGS "$m" "$p" "$s" 2>&1); st=$?
            case $st in 0) v=PASS ;; 1) v=FAIL ;; *) echo "ab-run: $which $m $p $s: $line (exit $st)" >&2; exit 2 ;; esac
            echo "$which $m $p $s $r $v $line" >> "$OUT"
        done
        i=$((i + 1)); r=$((r + 1))
      done
    done
  done
done

awk -v out="$OUT" '
function wilson(k, n,   p, z, d, c, h) {
    if (n == 0) return "-"
    z = 1.959964; p = k / n; d = 1 + z * z / n; c = (p + z * z / (2 * n)) / d
    h = z * sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / d
    return sprintf("%.1f-%.1f", 100 * (c - h), 100 * (c + h))
}
# McNemar exact, two-sided: 2 P(X <= min(b, c)), X ~ Bin(b + c, 1/2)
function mcnemar(b, c,   n, k, lo, pk, s) {
    n = b + c; if (n == 0) return 1
    lo = b < c ? b : c; pk = 0.5 ^ n; s = 0
    for (k = 0; k <= lo; k++) { s += pk; pk = pk * (n - k) / (k + 1) }
    s *= 2; return s > 1 ? 1 : s
}
{
    key = $2 " " $3 " " $4 " " $5
    if ($6 == "PASS") pass[$1]++
    n[$1]++
    res[$1, key] = $6
    keys[key] = 1
    cell = $2 " " $3
    cells[cell] = 1; cn[$1, cell]++; if ($6 == "PASS") cp[$1, cell]++
}
END {
    printf "  trials: %d pairs (%s)\n", n["A"], out
    for (a = 0; a < 2; a++) {
        w = a ? "B" : "A"
        printf "  %s: %d of %d pass (%.1f %%, 95 %% interval %s %%)\n", w, pass[w], n[w], n[w] ? 100 * pass[w] / n[w] : 0, wilson(pass[w], n[w])
    }
    printf "  by modulation and profile (A, B passes):\n"
    m = 0
    for (c in cells) list[++m] = c
    for (i = 2; i <= m; i++) { t = list[i]; for (j = i - 1; j >= 1 && list[j] > t; j--) list[j + 1] = list[j]; list[j + 1] = t }
    for (i = 1; i <= m; i++) {
        c = list[i]
        printf "    %-22s %d/%d  %d/%d%s\n", c, cp["A", c], cn["A", c], cp["B", c], cn["B", c], (cp["A", c] != cp["B", c] ? "  <- differs" : "")
    }
    b = 0; cc = 0
    for (k in keys) {
        if (res["A", k] == "PASS" && res["B", k] == "FAIL") { b++; diffs[++nd] = "A pass, B fail: " k }
        if (res["A", k] == "FAIL" && res["B", k] == "PASS") { cc++; diffs[++nd] = "A fail, B pass: " k }
    }
    for (i = 2; i <= nd; i++) { t = diffs[i]; for (j = i - 1; j >= 1 && diffs[j] > t; j--) diffs[j + 1] = diffs[j]; diffs[j + 1] = t }
    for (i = 1; i <= nd; i++) printf "    %s\n", diffs[i]
    p = mcnemar(b, cc)
    printf "  pairs that differ: %d (A pass, B fail: %d; A fail, B pass: %d); McNemar exact p = %.3g\n", b + cc, b, cc, p
    if (p < 0.05) printf "  verdict: B %s (p < 0.05)\n", (cc > b ? "better" : "worse")
    else printf "  verdict: no difference shown (p >= 0.05)\n"
}' "$OUT"
