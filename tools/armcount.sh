#!/bin/sh
# armcount.sh: the ARM instructions a program runs under qemu-user, for the
# cost-* targets (Makefile) and tools/cost-check.sh.
#
#   tools/armcount.sh PROG [ARGS...]           the whole run: one number
#   tools/armcount.sh -m MARK PROG [ARGS...]   split where the run enters the
#                                              function at MARK (hex): the
#                                              instructions before the first
#                                              entry, then from each entry to
#                                              the next, on one line
#
# COUNTER picks the counter:
#   qemu   (default) the official count: qemu -one-insn-per-tb -d exec,nochain
#          logs every instruction it runs, one line each
#   qprof  qemu -d in_asm,exec,nochain logs each block once as translated and
#          every run of it; tools/qprof (QPROF, the built program) adds up
#          block sizes. About 15 times faster; a block cut short by an
#          exception counts whole (156 instructions in x2's 56.7 M, the CPU
#          audit of 2026-11-29; tools/cost-check.sh measures the agreement
#          again: cost-check-agree)
# QEMU the emulator (default qemu-arm-static). The program's own output is
# dropped.
set -u
QEMU=${QEMU:-qemu-arm-static}
COUNTER=${COUNTER:-qemu}
mark=
if [ "${1:-}" = -m ]; then mark=$2; shift 2; fi
[ $# -ge 1 ] || { echo "usage: armcount.sh [-m MARK] PROG [ARGS...]" >&2; exit 2; }
case $COUNTER in
qemu)
    if [ -z "$mark" ]; then
        $QEMU -one-insn-per-tb -d exec,nochain "$@" 2>&1 >/dev/null | grep -c '^Trace'
    else
        $QEMU -one-insn-per-tb -d exec,nochain "$@" 2>&1 >/dev/null \
        | awk -v pc="/00000000$mark/" 'BEGIN { k = 0 } /^Trace/ { if (index($0, pc)) k++; n[k]++ }
              END { s = ""; for (i = 0; i <= k; i++) s = s (i ? " " : "") (n[i] + 0); print s }'
    fi ;;
qprof)
    [ -n "${QPROF:-}" ] && [ -x "$QPROF" ] || { echo "armcount.sh: COUNTER=qprof needs QPROF (tools/qprof built)" >&2; exit 2; }
    t=$(mktemp "${TMPDIR:-/tmp}/armcount.XXXXXX") || exit 1
    # the log on descriptor 3, the program's output dropped
    tot=$( { $QEMU -d in_asm,exec,nochain -D /dev/fd/3 "$@" 3>&1 >/dev/null 2>/dev/null; } \
           | QPROF_TICKS=$t $QPROF "${mark:-0}" -top 0 | sed -n 's/^total \([0-9]*\) .*/\1/p')
    if [ -z "$tot" ]; then rm -f "$t"; echo "armcount.sh: no count from qprof" >&2; exit 1; fi
    if [ -z "$mark" ]; then echo "$tot"
    else od -An -tu4 -v "$t" | awk -v tot="$tot" '{ for (i = 1; i <= NF; i++) { n[++k] = $i; s += $i } }
              END { o = tot - s; for (i = 1; i <= k; i++) o = o " " n[i]; print o }'
    fi
    rm -f "$t" ;;
*) echo "armcount.sh: COUNTER is qemu or qprof" >&2; exit 2 ;;
esac
