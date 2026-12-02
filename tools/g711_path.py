#!/usr/bin/env python3
"""g711_path: did the G.711 audio of an RTP stream pass a path unaltered?
For hosts and ISPs who want to show that a path (an SBC, a gateway, a
carrier's network) carries modem calls byte for byte: capture the stream
where it enters and where it leaves, and this compares the codewords.

  tools/g711_path.py [--a SEL] [--b SEL] [--slip N] CAPTURE [CAPTURE2]
  tools/g711_path.py --list CAPTURE
  tools/g711_path.py --self-test

  CAPTURE           one capture holding both ends of the path (both legs of
                    a B2BUA, or a tap on each side of a gateway), or with
                    CAPTURE2: A from the first, B from the second (the
                    capture where the audio enters, then where it leaves)
  --a SEL, --b SEL  which stream is A (as sent) and which B (as received):
                    ADDR:PORT (its source), ADDR:PORT>ADDR:PORT (source and
                    destination) or ssrc=HEX. Without them every pair of
                    G.711 streams (one from each capture, with two) is tried
                    and the pair whose audio matches best is taken
  --slip N          how far (samples, default 800: 100 ms) to look for the
                    audio again after it stops matching: a slip, a re-timed
                    playout, a jitter buffer's re-centre
  --list            list the RTP streams (source, destination, SSRC, payload
                    types, packets, lost and reordered ones) and stop

What it does. Each stream is put on a timeline of 8000 Hz samples by its RTP
timestamps (32-bit, wrapping); its sequence numbers say which packets were
lost, came twice or out of order. Payload types: PCMU (0) and PCMA (8) are
G.711; RFC 2198 redundancy over G.711 (a dynamic type whose blocks are 0 or
8) gives its primary block, and a redundant block fills a lost packet's
place; comfort noise (13) and anything else (RFC 4733 events, other codecs)
is not G.711: where A had G.711 and B has one of those, B did not carry it.
A change of payload type within a stream is listed with its time. The two
timelines are lined up by their content (their timestamp bases, SSRCs,
packet sizes may differ), then every sample both carry is compared, octet
for octet; where they stop matching the audio is searched for again within
--slip samples, and a new alignment is a slip (samples dropped or added on
the way). When B carries the other law, B is turned back into A's law
(through the linear value) to line them up, and the path is not transparent.

The verdict: TRANSPARENT, every G.711 octet of A that B carried arrived
unaltered, at one alignment, in the same law (packets lost on the way are
counted and listed, not held against it: they are a loss, not an
alteration); or NOT TRANSPARENT, with what was found: octets altered (the
first ones shown), slips, a law changed, comfort noise or another payload in
place of G.711. Exit 0 for transparent, 1 for not, 2 for a usage error or
when no two matching streams are found.

Host tool, not installed; Python 3, standard library only (the capture
reading of tools/rtp2rec.py). It reads the captures and writes nothing."""
import importlib.util
import os
import struct
import sys

_spec = importlib.util.spec_from_file_location("rtp2rec", os.path.join(os.path.dirname(os.path.abspath(__file__)), "rtp2rec.py"))
rtp2rec = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(rtp2rec)

LAW = {0: "PCMU", 8: "PCMA"}
WIN = 16                # octets in a fingerprint window


# ---------------------------------------------------------------- streams
class Stream:
    def __init__(self, key, cap):
        self.key = key          # (src, sport, dst, dport, ssrc)
        self.cap = cap          # which capture
        self.pkts = []          # (arrival, seq, ts, pt, payload)

    def name(self):
        s, sp, d, dp, ssrc = self.key
        return "%s:%d -> %s:%d SSRC %08x" % (s, sp, d, dp, ssrc)

    def analyse(self):
        """the sequence numbers' story, the payload types and their changes,
        and the timeline {sample: (octet, law)} with what is not G.711"""
        pk = sorted(self.pkts, key=lambda p: p[0])
        # sequence numbers unwrapped against the one before (by arrival)
        ext, last, seen = [], None, set()
        self.dups = self.reordered = 0
        hi = None
        for t, seq, ts, pt, pl in pk:
            if last is None:
                e = seq
            else:
                d = (seq - (last & 0xFFFF)) & 0xFFFF
                e = last + d if d < 0x8000 else last - (0x10000 - d)
            last = e
            if e in seen:
                self.dups += 1
                continue
            seen.add(e)
            if hi is not None and e < hi:
                self.reordered += 1
            hi = e if hi is None or e > hi else hi
            ext.append((e, t, ts, pt, pl))
        self.lost = (max(seen) - min(seen) + 1 - len(seen)) if seen else 0
        self.lost_seqs = sorted(set(range(min(seen), max(seen) + 1)) - seen) if seen else []
        self.npkts = len(ext)
        # payload types in sequence order, and where they change
        ext.sort()
        self.pts, self.changes, prev = {}, [], None
        for e, t, ts, pt, pl in ext:
            self.pts[pt] = self.pts.get(pt, 0) + 1
            if prev is not None and pt != prev:
                self.changes.append((t, prev, pt))
            prev = pt
        # the timeline, from the first packet's timestamp (the lowest
        # sequence number's)
        self.line, self.other, self.red_used = {}, {}, 0
        if not ext:
            return
        ts0 = ext[0][2]

        def rel(ts):
            r = (ts - ts0) & 0xFFFFFFFF
            return r - 0x100000000 if r >= 0x80000000 else r
        red = []
        for e, t, ts, pt, pl in ext:
            if pt in LAW:
                for i, c in enumerate(pl):
                    self.line[rel(ts) + i] = (c, pt)
                continue
            b = rtp2rec.red_blocks(pl) if 96 <= pt <= 127 else None
            if b and all(x[0] in LAW for x in b) and not (len(b) == 1 and len(b[0][2]) < 80):
                for i, (bpt, off, d) in enumerate(b):
                    if i == len(b) - 1:
                        for j, c in enumerate(d):
                            self.line[rel(ts) + j] = (c, bpt)
                    else:
                        red.append((rel((ts - off) & 0xFFFFFFFF), bpt, d))
                continue
            # not G.711: comfort noise (its length unknown: up to the next
            # packet) or another payload; noted by its timestamp
            self.other[rel(ts)] = pt
        for start, bpt, d in red:
            for j, c in enumerate(d):
                if start + j not in self.line:
                    self.line[start + j] = (c, bpt)
                    self.red_used += 1
        self.laws = set(v[1] for v in self.line.values())
        # the samples another payload stood for: from its timestamp to the
        # next packet's (at most 120 ms), where no G.711 is
        starts = sorted(set(rel(x[2]) for x in ext))
        self.other_cover = set()
        for k, s in enumerate(starts):
            if s in self.other:
                end = starts[k + 1] if k + 1 < len(starts) else s + 160
                self.other_cover.update(x for x in range(s, min(end, s + 960)) if x not in self.line)

    def describe(self):
        pts = ", ".join("%d x%d" % (p, n) for p, n in sorted(self.pts.items()))
        return "%s: %d packets (%d lost, %d twice, %d out of order), payload types %s%s" % (
            self.name(), self.npkts, self.lost, self.dups, self.reordered, pts,
            "; %d samples from RFC 2198 redundancy" % self.red_used if self.red_used else "")


def streams_of(data, cap):
    st = {}
    for t, link, f in rtp2rec.packets(data):
        u = rtp2rec.udp_of(link, f)
        if not u:
            continue
        r = rtp2rec.rtp_of(u[4])
        if not r:
            continue
        pt, seq, ts, ssrc, pl = r
        if 72 <= pt <= 79:                                  # RTCP's range
            continue
        k = (u[0], u[1], u[2], u[3], ssrc)
        if k not in st:
            st[k] = Stream(k, cap)
        st[k].pkts.append((t, seq, ts, pt, pl))
    out = list(st.values())
    for s in out:
        s.analyse()
    return out


def matches(s, sel):
    src, sp, dst, dp, ssrc = s.key
    if sel.startswith("ssrc="):
        return int(sel[5:], 16) == ssrc
    a, _, b = sel.partition(">")
    if "%s:%d" % (src, sp) != a.strip():
        return False
    return not b or "%s:%d" % (dst, dp) == b.strip()


# ---------------------------------------------------------------- the law
def lin2alaw(v):
    s = 0x80 if v >= 0 else 0
    v = min(abs(v) if v >= 0 else abs(v) - 1, 32767) >> 3
    if v < 32:
        c = v >> 1
    else:
        e = v.bit_length() - 5
        c = (e << 4) | ((v >> e) & 15)
    return (s | c) ^ 0x55


def convert_law(c, frm, to):
    if frm == to:
        return c
    if frm == 0:
        return lin2alaw(rtp2rec.ulaw(c))
    return rtp2rec.lin2ulaw(rtp2rec.alaw(c))


# ---------------------------------------------------------------- comparison
def runs(line, law):
    """the timeline's stretches without a gap: [(first sample, octets in law)]"""
    out, start, buf, prev = [], None, bytearray(), None
    for s in sorted(line):
        if prev is None or s != prev + 1:
            if buf:
                out.append((start, bytes(buf)))
            start, buf = s, bytearray()
        c, l = line[s]
        buf.append(convert_law(c, l, law))
        prev = s
    if buf:
        out.append((start, bytes(buf)))
    return out


def fingerprints(a_runs):
    """{window of WIN octets: [start, ...]}, but windows of a few octets
    repeated (silence, idle: they line up anywhere)"""
    fp = {}
    for start, r in a_runs:
        for i in range(len(r) - WIN + 1):
            w = r[i:i + WIN]
            if w.count(w[0]) > WIN - 4:
                continue
            p = fp.get(w)
            if p is None:
                fp[w] = [start + i]
            elif len(p) < 4:
                p.append(start + i)
    return fp


def votes(a_fp, b_runs, lo=None, hi=None, step=7):
    """offsets (b sample - a sample) of B's windows found in A, counted;
    B's windows starting in [lo, hi) when given"""
    v = {}
    for start, r in b_runs:
        i0, i1 = 0, len(r) - WIN + 1
        if lo is not None:
            i0, i1 = max(i0, lo - start), min(i1, hi - start)
        for i in range(i0, i1, step):
            for a in a_fp.get(r[i:i + WIN], ()):
                v[start + i - a] = v.get(start + i - a, 0) + 1
    return v


def compare(A, B, slip):
    law = min(A.laws) if A.laws else 0
    a_fp = fingerprints(runs(A.line, law))
    b_runs = runs(B.line, law)
    v = votes(a_fp, b_runs)
    if not v:
        return None
    off = max(v.items(), key=lambda x: x[1])[0]
    res = {"off0": off, "equal": 0, "diff": 0, "first": [], "slips": [], "a_only": 0, "b_other": 0,
           "law": sorted(LAW[x] for x in A.laws | B.laws), "score": max(v.values())}
    a_keys = sorted(A.line)
    i, run_bad, cool = 0, 0, 0
    while i < len(a_keys):
        s = a_keys[i]
        b = B.line.get(s + off)
        if b is None:
            # B has no G.711 there: lost on the way, or B carried another
            # payload type (comfort noise...) in its place
            if s + off in B.other_cover:
                res["b_other"] += 1
            else:
                res["a_only"] += 1
            run_bad = 0
            i += 1
            continue
        a = A.line[s]
        same = a[0] == b[0] if a[1] == b[1] else convert_law(b[0], b[1], a[1]) == a[0]
        if same:
            res["equal"] += 1
            run_bad = 0
        else:
            res["diff"] += 1
            run_bad += 1
            if len(res["first"]) < 5:
                res["first"].append((s, a, b))
            if run_bad >= 8 and i >= cool:
                # the audio again, within slip samples of here: a new
                # alignment is a slip, and the run of differences it
                # began is compared again at it
                cool = i + 256
                vv = votes(a_fp, b_runs, s + off - slip, s + off + slip + 4 * WIN, step=1)
                vv = {k: n for k, n in vv.items() if k != off and abs(k - off) <= slip}
                if vv:
                    no = max(vv.items(), key=lambda x: x[1])[0]
                    if vv[no] >= 3:
                        start = a_keys[i - run_bad + 1]
                        res["slips"].append((start, no - off))
                        res["diff"] -= run_bad
                        res["first"] = [f for f in res["first"] if f[0] < start]
                        i -= run_bad
                        off, run_bad = no, 0
        i += 1
    res["off"] = off
    return res


def report(A, B, res, out=sys.stdout):
    w = out.write
    w("A (as sent):     %s\n" % A.describe())
    w("B (as received): %s\n" % B.describe())
    for S, n in ((A, "A"), (B, "B")):
        for t, p0, p1 in S.changes[:10]:
            w("  %s: payload type %d -> %d at %.3f s\n" % (n, p0, p1, t))
        if len(S.changes) > 10:
            w("  %s: %d more payload type changes\n" % (n, len(S.changes) - 10))
    w("aligned: B's sample = A's sample %+d\n" % res["off0"])
    w("compared: %d samples both carried as G.711: %d equal, %d different\n" % (res["equal"] + res["diff"], res["equal"], res["diff"]))
    for s, a, b in res["first"]:
        w("  A sample %d (%.4f s): A %02x (%s), B %02x (%s)\n" % (s, s / 8000.0, a[0], LAW[a[1]], b[0], LAW[b[1]]))
    for s, d in res["slips"]:
        w("  slip at A sample %d (%.3f s): B %s %d samples\n" % (s, s / 8000.0, "later by" if d > 0 else "earlier by", abs(d)))
    w("not compared: %d samples A sent that B did not carry (lost on the way)\n" % res["a_only"])
    if res["b_other"]:
        w("  and %d where B carried comfort noise or another payload in place of G.711\n" % res["b_other"])
    bad = []
    if res["diff"]:
        bad.append("%d octets altered" % res["diff"])
    if res["slips"]:
        bad.append("%d slips" % len(res["slips"]))
    if len(A.laws | B.laws) > 1:
        bad.append("the law changed (%s)" % " / ".join(res["law"]))
    if res["b_other"]:
        bad.append("G.711 replaced by another payload (comfort noise?) in %d samples" % res["b_other"])
    if bad:
        w("verdict: NOT TRANSPARENT: %s\n" % "; ".join(bad))
        return 1
    w("verdict: TRANSPARENT: every G.711 octet of A that B carried arrived unaltered (%d compared%s)\n" % (
        res["equal"], ", %d lost on the way" % res["a_only"] if res["a_only"] else ""))
    return 0


def check(caps, sel_a=None, sel_b=None, slip=800, out=sys.stdout):
    """the verdict's exit code; caps: one or two captures' octets"""
    sts = [streams_of(d, i) for i, d in enumerate(caps)]
    pool_a = sts[0]
    pool_b = sts[1] if len(sts) > 1 else sts[0]
    g = lambda s: bool(s.line)
    pool_a = [s for s in pool_a if g(s) and (sel_a is None or matches(s, sel_a))]
    pool_b = [s for s in pool_b if g(s) and (sel_b is None or matches(s, sel_b))]
    best = None
    for A in pool_a:
        for B in pool_b:
            if A is B:
                continue
            r = compare(A, B, slip)
            if r and (best is None or r["score"] > best[2]["score"]):
                best = (A, B, r)
    if best is None:
        out.write("g711_path: no two G.711 streams with the same audio (--list shows the streams)\n")
        return 2
    return report(best[0], best[1], best[2], out)


# ---------------------------------------------------------------- self-test
def self_test(verbose=False):
    """negative controls first: a path that alters must be found out"""
    import random
    rnd = random.Random(711)
    n = 8000 * 4
    audio = bytes(rnd.randrange(256) for _ in range(n))

    def udp4(src, sp, dst, dp, pl):
        u = struct.pack(">HHHH", sp, dp, 8 + len(pl), 0) + pl
        ip = struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(u), 0, 0, 64, 17, 0,
                         bytes(int(x) for x in src.split(".")), bytes(int(x) for x in dst.split(".")))
        return b"\x00" * 12 + b"\x08\x00" + ip + u

    def rtp(pt, seq, ts, ssrc, pl):
        return struct.pack(">BBHII", 0x80, pt, seq & 0xFFFF, ts & 0xFFFFFFFF, ssrc) + pl

    def leg(a, src, dst, ssrc, ptime, ts0, seq0, pt=0, t0=1000.0, lose=(), cn=(), red=None):
        fr, k = [], 0
        for i in range(0, len(a), ptime):
            if k in lose:
                k += 1
                continue
            if k in cn:
                pl, p = bytes([40]), 13
            elif red is not None and k > 0:
                prev = a[i - ptime:i]
                pl = struct.pack(">I", (1 << 31) | (pt << 24) | (ptime << 10) | len(prev)) + bytes([pt]) + prev + a[i:i + ptime]
                p = red
            else:
                pl, p = a[i:i + ptime], pt
            fr.append((t0 + i / 8000.0, udp4(src[0], src[1], dst[0], dst[1], rtp(p, seq0 + k, ts0 + i, ssrc, pl))))
            k += 1
        return fr

    def pcap(fr):
        b = struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1)
        for t, f in sorted(fr, key=lambda x: x[0]):
            b += struct.pack("<IIII", int(t), int(round((t - int(t)) * 1e6)), len(f), len(f)) + f
        return b

    class Null:
        def write(self, s):
            pass

    A = ("10.0.0.1", 5004)
    S = ("10.0.0.9", 7000)
    B = ("10.0.0.2", 6000)
    sent = leg(audio, A, S, 0xA5A5, 160, 0xFFFFF000, 65500)       # timestamps and sequence numbers wrap
    altered = bytearray(audio); altered[12345] ^= 1
    slipped = audio[:20000] + audio[20001:]
    alaw = bytes(convert_law(c, 0, 8) for c in audio)
    cases = (
        # name, B's leg, two captures, expected exit
        ("the same audio, other packets (10 ms), SSRC, timestamps", leg(audio, S, B, 0xB6B6, 80, 1234, 7), False, 0),
        ("in two captures", leg(audio, S, B, 0xB6B6, 80, 1234, 7), True, 0),
        ("packets lost on the way", leg(audio, S, B, 0xB6B6, 80, 1234, 7, lose={5, 6, 300}), False, 0),
        ("RFC 2198 over G.711, a packet lost", leg(audio, S, B, 0xB6B6, 160, 99, 1, red=100, lose={20}), False, 0),
        ("one octet altered (control)", leg(bytes(altered), S, B, 0xB6B6, 160, 1234, 7), False, 1),
        ("a sample dropped (control)", leg(slipped, S, B, 0xB6B6, 160, 1234, 7), False, 1),
        ("transcoded to A-law (control)", leg(alaw, S, B, 0xB6B6, 160, 1234, 7, pt=8), False, 1),
        ("comfort noise in place of audio (control)", leg(audio, S, B, 0xB6B6, 160, 1234, 7, cn={50, 51}), False, 1),
    )
    ok = True
    for name, bleg, two, want in cases:
        caps = [pcap(sent), pcap(bleg)] if two else [pcap(sent + bleg)]
        got = check(caps, sel_a="10.0.0.1:5004" if not two else None, out=sys.stdout if verbose else Null())
        good = got == want
        ok = ok and good
        print("g711_path self-test: %s: %s" % (name, "pass" if good else "FAIL (exit %d, want %d)" % (got, want)))
    return ok


def main(argv):
    args, opts = [], {}
    i = 1
    while i < len(argv):
        a = argv[i]
        if a in ("--list", "--self-test"):
            opts[a] = True
        elif a in ("--a", "--b", "--slip") and i + 1 < len(argv):
            opts[a] = argv[i + 1]
            i += 1
        elif a.startswith("--"):
            return usage()
        else:
            args.append(a)
        i += 1
    if "--self-test" in opts:
        return 0 if self_test(os.environ.get("G711_PATH_VERBOSE") == "1") else 1
    if not 1 <= len(args) <= 2 or ("--list" in opts and len(args) != 1):
        return usage()
    caps = []
    for p in args:
        with open(p, "rb") as f:
            caps.append(f.read())
    try:
        if "--list" in opts:
            for s in streams_of(caps[0], 0):
                print(s.describe())
            return 0
        return check(caps, opts.get("--a"), opts.get("--b"), int(opts.get("--slip", 800)))
    except ValueError as e:
        sys.stderr.write("g711_path: %s\n" % e)
        return 2


def usage():
    sys.stderr.write("usage: tools/g711_path.py [--a SEL] [--b SEL] [--slip N] CAPTURE [CAPTURE2] | --list CAPTURE | --self-test\n")
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
