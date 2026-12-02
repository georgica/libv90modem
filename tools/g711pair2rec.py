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
recordings.

HEARD or SENT may also be FILE.wav:C, channel C (0 left, 1 right) of a
16-bit linear PCM WAV at 8 kHz (a recording with no G.711 files of its own,
0.9.0): each sample is encoded to the octet whose G.711 value is nearest
(A-law with -a, mu-law otherwise; a tie to the smaller magnitude)."""
import bisect
import math
import struct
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


def encoder(law):
    """sample -> octet: the octet whose value under law is nearest"""
    pts = sorted((law(o), abs(law(o)), o) for o in range(256))
    # one octet per value (mu-law's two zeros: 0xFF, the positive one)
    vals, octs = [], []
    for v, _, o in pts:
        if vals and vals[-1] == v:
            if o == 0xFF:
                octs[-1] = o
            continue
        vals.append(v)
        octs.append(o)

    def enc(x):
        i = bisect.bisect_left(vals, x)
        if i == 0:
            return octs[0]
        if i == len(vals):
            return octs[-1]
        lo, hi = vals[i - 1], vals[i]
        if x - lo < hi - x or (x - lo == hi - x and abs(lo) < abs(hi)):
            return octs[i - 1]
        return octs[i]
    return enc


def wav_channel(spec, law):
    """FILE.wav:C as G.711 octets"""
    path, ch = spec.rsplit(":", 1)
    ch = int(ch)
    d = open(path, "rb").read()
    if d[0:4] != b"RIFF" or d[8:12] != b"WAVE":
        raise ValueError("%s: not a WAV file" % path)
    pos, fmt, data = 12, None, None
    while pos + 8 <= len(d):
        cid, size = d[pos:pos + 4], struct.unpack("<I", d[pos + 4:pos + 8])[0]
        body = d[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            fmt = struct.unpack("<HHIIHH", body[:16])
        elif cid == b"data":
            data = body
        pos += 8 + size + (size & 1)
    if fmt is None or data is None:
        raise ValueError("%s: no fmt or data chunk" % path)
    tag, nch, rate, _, align, bits = fmt
    if tag != 1 or bits != 16 or rate != 8000 or not 0 <= ch < nch:
        raise ValueError("%s: not 16-bit PCM at 8 kHz with channel %d" % (path, ch))
    enc = encoder(law)
    n = len(data) // align
    return bytes(enc(struct.unpack_from("<h", data, k * align + 2 * ch)[0]) for k in range(n))


def octets(spec, law):
    if spec.endswith((".wav:0", ".wav:1")):
        return wav_channel(spec, law)
    return open(spec, "rb").read()


def main(argv):
    law = ulaw
    if argv and argv[0] == "-a":
        law = alaw
        argv = argv[1:]
    if len(argv) != 3:
        sys.stderr.write("usage: g711pair2rec.py [-a] HEARD SENT OUT\n")
        return 2
    heard = octets(argv[0], law)
    sent = octets(argv[1], law)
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
