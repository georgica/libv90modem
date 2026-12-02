#!/usr/bin/env python3
"""Two one-direction G.711 files to v90m-replay's recording format.

    python3 -I tools/g711pair2rec.py [-a] HEARD SENT OUT

HEARD is the caller's channel (what the answerer heard; a Gough Lui file's
_R), SENT the far end's (the answerer's; _L). OUT gets, per 10 ms, 80
octets heard then 80 sent (tools/rec.h), as long as the shorter of the two
(whole blocks). Prints "onset N": the first sample of the first 10 ms block
of SENT whose 2100 Hz share of power (Goertzel) is at least 0.3 (the answer
tone), or "onset -1". -a: the files are A-law (for the onset only; the
octets are copied as they are). Only tools/replay-proof.sh runs it on
recordings."""
import math
import sys


def ulaw(o):
    o = ~o & 0xFF
    t = ((o & 0x0F) << 3) + 0x84
    t <<= (o & 0x70) >> 4
    return (0x84 - t) if o & 0x80 else (t - 0x84)


def alaw(o):
    o ^= 0x55
    t = (o & 0x0F) << 4
    seg = (o & 0x70) >> 4
    if seg == 0:
        t += 8
    elif seg == 1:
        t += 0x108
    else:
        t += 0x108
        t <<= seg - 1
    return t if o & 0x80 else -t


def main(argv):
    law = ulaw
    if argv and argv[0] == "-a":
        law = alaw
        argv = argv[1:]
    if len(argv) != 3:
        sys.stderr.write("usage: g711pair2rec.py [-a] HEARD SENT OUT\n")
        return 2
    heard = open(argv[0], "rb").read()
    sent = open(argv[1], "rb").read()
    n = min(len(heard), len(sent)) // 80 * 80
    out = bytearray()
    for b in range(0, n, 80):
        out += heard[b:b + 80]
        out += sent[b:b + 80]
    open(argv[2], "wb").write(bytes(out))
    w = 2.0 * math.pi * 2100.0 / 8000.0
    c = 2.0 * math.cos(w)
    onset = -1
    for b in range(0, n, 80):
        s1 = s2 = 0.0
        pw = 0.0
        for o in sent[b:b + 80]:
            x = float(law(o))
            pw += x * x
            s0 = x + c * s1 - s2
            s2, s1 = s1, s0
        tone = s1 * s1 + s2 * s2 - c * s1 * s2      # |X|^2 at 2100 Hz
        # a sine of power P gives |X|^2 = N^2 P / 2 = N pw / 2
        if pw > 0 and tone / (80.0 * pw / 2.0) >= 0.3:
            onset = b
            break
    print("onset %d" % onset)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
