#!/bin/sh
# tools/check-deps.sh BUILD
# The Makefile's own dependencies: a changed header (or source) rebuilds
# what is made from it. For each FILE below, `make -n -W FILE TARGETS`
# (FILE taken as new) must name every one of its TARGETS (their compile or
# link line, `-o TARGET `). The targets must be up to date first (make
# check has built them), or every one would be named anyway.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
B=${1:?usage: tools/check-deps.sh BUILD}
MK=${MAKE:-make}
cd "$ROOT" || exit 1
API_T="api_test_api api_test_ec_fields api_test_reneg api_test_restarts api_test_data_end api_test_diag api_test_neg api_test_qc api_test_mnp_call api_test_ec_hstlink api_test_answer_hst_1"
TOOLS="rec_orig rec_hst bench_hst"
fail=0; n=0
deps() {
    f=$1; shift; t=
    for x in "$@"; do t="$t $B/$x"; done
    if ! $MK -q --no-print-directory BUILD="$B" $t 2>/dev/null; then
        echo "deps: $t not up to date (run make check BUILD=$B first)"; fail=1; return
    fi
    out=$($MK -n --no-print-directory BUILD="$B" -W "$f" $t 2>&1) || { echo "deps: make -n -W $f failed"; fail=1; return; }
    for x in $t; do
        n=$((n + 1))
        case $out in *" -o $x "*) ;; *) echo "deps: $f changed, $x not rebuilt"; fail=1 ;; esac
    done
}
# the tools make check runs (test-fixtures) and the bench hashes use
deps include/v90modem.h $TOOLS
deps api/v90modem_fields.h $TOOLS
deps api/v90modem_priv.h $TOOLS
deps v42/v42.h $TOOLS
deps v42/v42.c $TOOLS
# the development archive's simulator objects and the API tests
deps sim/v92call.h obj/sim/v92call.o
deps sim/callpeer.h obj/sim/callpeer.o
deps v90/test/v90_dec.h obj/v90/test/v90_dec.o
deps test/test.h $API_T
deps sim/mnppeer.h api_test_mnp_call api_test_ec_hstlink
[ $fail -eq 0 ] && echo "deps: $n rebuilds named, each where its header changed"
exit $fail
