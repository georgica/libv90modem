# A packet bearer's faults: the facts

2026-12-01 (0.8.0 line E). The single source of the figures the bearer
simulator (`sim/impair.[ch]`) and the slip work rest on. Every fact has a
tag:

- **[REC]**: read from a recording of a real call (through
  `tools/replay-proof.sh` only; nothing past error control up).
- **[DOC]**: written in a standard, a patent or a project's own README.
- **[our run: ...]**: measured by us, on the run named.
- **[FIELD]**: a field report from someone who used the device, not
  measured by us.
- **[GUESS]**: chosen by us with nothing measured behind it.

**No measured Grandstream HT802 V2 clock offset or clock-step size
exists.** Not in the public record, not in our calls. The 40-sample SNTP
jerk of `ht802v2-sntp` and the +-100 ppm slip rate of `drift+100` /
`drift-100` are guesses. Owner's decision D-E3 (2026-12-01): +-100 ppm is
the stress bound, with the acceptance "the call stays up"; a live
measurement (nsdiald's `pll_ppm` and slip count on a 15-minute V.34 call
from a modem on an HT802v2, the jitter report's Stage 0) is a live item
and re-checks this file when it comes.

## The HT802 V2 field report

[FIELD] A softmodem author, 2026-11-22, as nsdiald's README records it
("The Grandstream HT802 V2"):
- the HT802 V2 steps its sample clock at every hourly SNTP sync, in phase
  and/or frequency, not as a drift. The size of the step is not given;
- it loses one RTP packet each time its sequence number wraps: every 65536
  packets, 21.8 min at 20 ms, 10.9 min at 10 ms.

How a step shows on the wire (packets earlier or later, a timestamp jump,
or the codec slipping samples) is not known.

## nsdiald's models of the HT802 V2

[DOC] nsdiald's README ("The Grandstream HT802 V2"; `src/impair.c`
`clkstep`, `periodic_loss`): the three forms above (`timing`, `ts`,
`slip`) tried at steps of +-1, +-8, +-40, +-160 and +-400 samples, and
frequency steps of +-20 and +-100 ppm. These are [GUESS] values in
nsdiald too: a sweep, not a measurement.

[DOC] nsdiald's own path slaves its tick to the ATA's sample clock (a PI
loop, about 20 s time constant, +-500 ppm range) and does not slip in its
tests (+-100 ppm for a simulated hour, +250 ppm with jitter and loss for
10 minutes: zero slips). On the ISP path a sample slip therefore comes
only from the ATA's side (its codec, or its own jitter buffer).

## A live path through a far ATA: -11 to -22 ppm

[REC] The x2 release's upstream report
(`modem-research/k56-release-0.5.0/upstream-report.md`): on live x2 calls
that crossed a far ATA, our timing loop held a steady -11 to -22 ppm for
150 s and through both rate changes (-15 ppm in another call). That is a
constant offset, absorbed by the timing loop, not a slip.

## A caller 58 ppm off on the v90d box

[REC] `v90d/PROGRESS.md`: one V.92 caller on the v90d box whose transmit
clock was 58 ppm off ours (a receiver right again every 2.15 s), where it
was locked in the other calls. PCM upstream could not be received from it;
the retrain to V.90 ended it correctly.

## The literature

[DOC] The jitter report (`modem-research/reports/Modem jitter tolerance
over VoIP.md`):
- unsynchronised gateway clocks differ by under 60 ppm, occasionally up
  to 300 ppm (US 7,949,015);
- a clock slip is unavoidable on a free-running path and costs a modem a
  retrain or a speed shift (US 6,829,244);
- V.152 and ETSI TS 102 929 ask for constant latency, but let a buffer
  adapt on an overflow or underrun: a slip by another name.

## The simulator's profiles (`sim/impair.c`) and what they stand for

| profile | model | tag |
|---|---|---|
| `clean` | nothing | - |
| `loss` | 2 packets lost every 15 s, comfort-noise fill | [GUESS] (a rate, not a measured one) |
| `late` | a 20 ms packet late every 15 s (fill, then the packet: the stream 160 samples later) | [GUESS] |
| `dup` | a 10 ms packet played twice every 15 s | [GUESS] |
| `drift+100`, `drift-100` | one sample repeated / dropped every 10000 (+-100 ppm through a drop/repeat jitter buffer) | [GUESS]; the stress bound by D-E3 |
| `ht802v2-sntp` | 40 samples (5 ms) dropped at once, every hour | the hourly step [FIELD]; its size and form [GUESS] |
| `ht802v2-wrap` | one 10 ms packet lost every 65536 packets | [FIELD] |
| `ht802v2` | the two above together, the wrap 10 s after the first jerk | [FIELD] + [GUESS] |
| `audiocodes` | lateness spikes of 20 to 50 ms every 20 s, re-timed past 35 ms | [GUESS] |

A drop/repeat jitter buffer is one model of how a clock offset reaches a
modem. It is the harshest one; a slaved path (nsdiald) has none.

## The model and what it stands for (0.8.0 line E8)

- `drift+100` / `drift-100` (one sample every 10000) is the stress bound
  (owner's decision D-E3): acceptance under it is "the call stays up", not
  "no retrain".
- `drift+60` / `drift-60` (one every 16667) is the literature's usual worst
  for unsynchronised gateways [DOC].
- `drift+20` (one every 50000) is near the one live path measured (-11 to
  -22 ppm through a far ATA) [REC]; that path did not slip (a constant
  offset the timing loop held), so as slips it is a [GUESS] too.
- `ht802v2-step` is one clock step of N samples at a time (nsdiald's
  model; `ht802v2-step:N`, N > 0 dropped, < 0 repeated). The step size is
  not known: the tests sweep 1, 8, 40 and 160 samples. `ht802v2-sntp`
  keeps its 40.
- A drop/repeat jitter buffer is one model of how a clock offset reaches
  a modem. nsdiald's own path slaves its clock and does not slip [DOC], so
  on the ISP path slips come only from the ATA's side; the tests put them
  on the caller's side of the bearer (B), as line D does.
- `test_impair` checks each drift profile's slips over 60 s against
  ppm x 480000 / 10^6 (within one) and that a step moves the stream by
  exactly N, once.

Live item (for the finish plan's F17; D-E3 (b)): one V.34 call of 15
minutes from a modem on an HT802v2 to the ISP, nsdiald's `pll_ppm` and slip
count read from its status (nothing recorded). It re-checks this file; it
is not a release gate.
