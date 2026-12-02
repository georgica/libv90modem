# 0.8.0: live runs with D-Modem and BinModem (F16), runbook and results

Status, 2026-12-02: the bridge runs (Part A) and the SIP runs (Part B) are done.
- **D-Modem's V.34 call fails our B1 check** in Phase 4 (`DX_ERR_B1`) every time: on 0.8.0,
  with 3429 off at either end, and on 0.7.8.
- **The replay of a recorded call puts it on D-Modem's side:** its B1 ends about 10 mapping frames
  into a 15-frame data frame ("Part B results", "Replay").
- Every BinModem call reached data with LAPM and V.44.

Library under test: libv90modem 0.8.0, int-080 `ddd59e8`. Its tree is identical to tag `v0.8.0`
(`6f8dd2b`); `git diff ddd59e8 6f8dd2b` is empty.

Rules for every run here:
- Each peer runs only as a separate program. D-Modem (AGPL-3.0) is used only through its
  `README.md`, its `docs/` and its binaries: none of its code is opened, linked or copied.
  BinModem (GPL-3.0) is run from its README and docs, and none of its code is copied.
  courier-emu (no licence) runs as a black box.
- Privacy: only status fields are read. Nothing past error control coming up is recorded or
  analysed: no `--record`, no `DMODEM_REC`, and no data-mode capture is read.
- No workaround for a peer's bug. A failure on the peer's side becomes a note to that peer. A
  failure on our side becomes a failing test first, and it goes to the owner before any change
  to library code.

Tags: `[our run: bridge, 2026-12-02]` marks a harness run on this machine.
`[our run: live, 2026-12-02]` marks a SIP call to the local nsdiald.

## What each peer can be (from their docs)

- **D-Modem's `dmodemd` is only ever the digital end.** D-Modem's `docs/known-issues.md` says:
  "V.90 must have an analogue modem at the other end, because dmodemd is always on the digital
  side of the network. Two digital modems ... connect at V.91 instead". `docs/interop.md` says:
  "In the V.90 and V.92 calls, D-Modem is the 'digital' end".
  - Its x2 support is the USR remote-upgrade host (`docs/x2-upgrade.md`), not an x2 client.
  - It answers K56flex as the digital modem (`docs/interop-details.md`, "K56flex").
  - So dmodemd dialling our answerer (also a digital modem, with no V.91) can reach V.34 and
    below. It cannot reach the x2, K56flex or V.90/V.92 client legs the plan asked of it.
- **D-Modem's analogue clients are its third-party test binaries** in `dsp/test/`. These are
  vendors' drivers, which D-Modem's `LICENSING.md` keeps out of its AGPL terms.
  - The one our harness drives is Motorola's SM56 (`half_sm56`, `tools/k56-peer`). It is
    D-Modem's only K56flex client (`docs/interop-details.md`), and it also does V.90, V.92
    (QC1a) and V.34.
  - None of them has a SIP front end. The harness puts SM56 on a lock-step G.711 bridge.
- **x2 client:** none in D-Modem or BinModem. BinModem is an x2 server only (its README, "U.S.
  Robotics x2"). The only x2 clients we have are USR's Courier firmware in courier-emu
  (`tools/x2-peer`) and, live, the owner's USR modems.
- **BinModem `modem-sip`** dials as the analogue end: V.90, V.92 (QC, PCM upstream), V.34 and
  V.32bis.

## Part A: the bridge runs `[our run: bridge, 2026-12-02]`

### Setup

- **Library and bridges:** `make BUILD=$T/build $T/build/k56-bridge $T/build/x2-bridge`, with
  `T=/home/georgica/tmp-f16` (outside the repository).
- **k56-bridge copy:** a local copy of `tools/k56-peer/bridge.c`, also outside the repository.
  The only addition is a status print at the end of the call: `v90m_get_k56` (all fields),
  `v90m_get_restarts`, `v90m_get_data_end`, `v90m_get_qc` and the connection. It runs through
  the unchanged `tools/k56-peer/run.sh`.
- **Peers:**
  - D-Modem at `c06a380d`: `build/dsp/test/half_sm56`, built 2026-11-21 with `-mstackrealign`.
  - courier-emu at `186d653`: the 403 board image (supervisor 7.4.16, DSP 3.1.2, with x2).
- **Harness defaults:** `LOOP=0`, `RBS=0`, `KB=4`. The k56-bridge offers the library's
  defaults. `MODS=k56` adds `V90M_MOD_K56`. `OPTS=0x20` adds `V90M_MOD_V92` (the bridge ORs
  `OPTS` into `modulations`), which makes the bridge match production (V.92 and K56flex on).
- **Determinism:** the line runs in lock step, so the three repeats of each case match. The
  only differences come from wall-clock AT timing in SM56's own counters.

### Results

| # | Case (×3 each) | Our CONNECT | Peer's report | `v90m_k56` / `v90m_qc` | Data, V.42 | Retrains, renegotiations | Our end | Harness |
|---|---|---|---|---|---|---|---|---|
| A1 | K56flex, defaults: `MODS=k56`, SM56 `AT+MS=K56FLEX,0` | K56flex 52000/28800, V.8 | `CONNECT 52000/LAPM`; V.34 / k56flex; TX 3200 baud; EC bad 0/0 | offered 3, exchanged 1, chosen 2, declined 0, **agreed 1**; profile 0, trn1b 1, js_words 4 | data; LAPM (compression 2); 4096 octets each way identical | 0 / 0 | none | PASS ×3 |
| A2 | SM56 V.90 (`AT+MS=V90`), `MODS=none` | V.90 44000/28800, V.8 | `CONNECT 44000/LAPM`; V.34 / V.90; TX 3200; **EC bad RX 25** each run | all 0 | data; LAPM; identical | 0 / 0 | none | PASS ×3 |
| A3 | SM56 V.90, `MODS=k56` | V.90 44000/28800, V.8 | as A2; EC bad RX 19, 11, 11 | offered 3, exchanged 1, chosen 2, agreed 1, trn1b 0 (SM56's INFO1c did not take K56flex: V.90) | data; LAPM; identical | 0 / 0 | none | PASS ×3 |
| A4 | SM56 V.92 (`AT+MS=V92`), `MODS=k56 OPTS=0x20` (production modes) | V.90 44000/28800, **no V.8** (QC) | `CONNECT 44000/LAPM`; V.34 / V.92; TX 3200; EC bad 0/0 | k56 all 0 (no CRe from it); qc heard 1, **accepted 1**, short_p2 0, fallback 0 | data; LAPM; identical | 0 / 0 | none | PASS ×3 |
| A5 | SM56 V.92, `MODS=k56` (V.92 off) | V.90 53333/28800, V.8 | V.34 / V.90; EC bad 0/0 | qc heard 1, accepted 0 (V.92 not offered: as designed) | data; LAPM; identical | 0 / 0 | none | PASS ×3 |
| A6 | SM56 V.92, `MODS=none` | V.90 **29333**/28800, V.8 | V.34 / V.90; EC bad RX 12, 12, 42 | qc heard 1, accepted 0 | data; LAPM; identical | 0 / 0 | none | PASS ×3 |
| A7 | SM56 V.34 (`AT+MS=V34`), `MODS=k56 OPTS=0x20` | V.34 33600/28800, V.8 | `CONNECT 33600/LAPM`; **TX and RX symbol rate 3429** | n/a | data; LAPM; identical | 0 / 0 | none | PASS ×3 |
| A8 | x2: courier-emu, `MODS=x2` (its rate change, as it comes) | x2 32000/24000 (MP index 1) | `CONNECT 48000/ARQ/x2/LAPM/V42BIS`; ATI11 x2/V.34+, 8000/3200 | (bridge prints the MP indices) | burst 1 at 32000 acknowledged cleanly (33 I frames, none sent again) | Courier's MP index 14 at 42.6 s, to 54666/28800; burst 2 not acknowledged; V.42 disconnected (reason 4) at 57.2 s | none | PASS ×3 (start-up criterion) |
| A9 | x2 retrain: `MODS=x2 RETRAIN=1 COURIER_TICK_MS=3` | x2 32000/24000 | `CONNECT 49333/ARQ/x2/LAPM/V42BIS` | | burst 1 acknowledged cleanly | index 11 (50666/28800) at 38.8 s; Courier's retrain 1 at 45.08 s answered, data at 32000/24000 at 54.08 s (9.0 s); V.42 down 55.06 s; retrain 2 at 60.32 s, `X2D_ERR_B1` at 68.86 s | retrain failed | PASS ×3 |

### Notes

- **3429 baud:** only A7 used it, in both directions (our 33600 down at 3429; SM56 chose 28800
  up at 3429). Every K56flex, V.90, V.92 and x2 call ran its V.34 upstream at 3200, which is
  0.8.0's design (`V90M_OPT_V34_NO_3429`'s comment). No live 3429 result comes from these runs.
- **A8 and A9 are the documented emulator results, unchanged.**
  - A8 is the published courier-emu's failure after an x2 rate change, which every x2 server
    shows, the USR I-modem's own firmware included (`tools/x2-peer/README.md`).
  - A9 matches the reference run in `x2-facts.md`, "Retrain" (2026-12-01): the same times (45.08
    to 54.08 s, `X2D_ERR_B1` at 68.9 s), the same indices and the same end.
  - Neither is new evidence about the rate change on a real Courier.
- **A2, A3 and A6** (observation, not attributed): with V.92 off, SM56's own counters show bad
  LAPM frames on our V.90 downstream (11 to 42 a call). Under `MODS=none` its V.92-mode call
  also settles at 29333 rather than 53333. V.42 recovered every time (data identical), and in
  the production configuration (A4) the count is 0/0.
  - The README's "Known" section already records that SM56's V.90 depends on the line model,
    and this harness only looks at SM56's counters.
  - This is not an acceptance failure and no test was written. To look further, the next step
    is `LOOP` sweeps with A6's modes.
- **A3:** `agreed 1` with a V.90 connection matches the API. The ACK(1) was given, and SM56's
  INFO1c then left K56flex out (`v90m_k56.agreed`: "V90M_CONN_K56FLEX once the client's INFO1c
  and our INFO1a agree").
- The harness leaves `.bin` streams and `call.rec` in its output directory
  (`/home/georgica/tmp-f16/runs/*`). Courier runs leave `courier-serial.txt`. All of it is the
  harness's own synthetic xorshift data, with no member traffic, and none of it was read here.

## Part B: SIP runs against the local nsdiald `[our run: live, 2026-12-02]`

### Target

- **ISP's local F16 nsdiald:** a test instance, not production, on 0.8.0. The dial target is
  `sip:14155550100@127.0.0.1:5090` over UDP, with PCMU or PCMA, no auth, and 127.0.0.0/8 only.
  The SDP answers at 127.0.0.1 with RTP on 17000-17099 and 8 slots, so at most a few calls run
  at once. Every modulation is allowed and 56k is on.
- **The INVITE needs `X-NS-DID: 14155550100`; without it nsdiald answers 403.** Checked
  2026-12-02 from both peers:
  - BinModem `modem-sip` printed `sip: the call failed: 403 Forbidden`;
  - dmodemd printed `sip: call 1: DISCONNECTED (403 Forbidden)`.
  - Neither documents a custom-header option: dmodemd's `docs/reference/environment.md` and
    `docs/reference/dmodemd.md`, and modem-sip's `--help`, `docs/usage.md` and `docs/manual/`
    in 5.10.0.
  - So every call goes through the ISP's rewriting proxy, `sip:14155550100@127.0.0.1:5091`,
    which adds the header and relays to 5090. Mid-call ACK and BYE may go straight to 5090.
  - The A/B instance (below) is `127.0.0.1:5098`, relaying to an nsdiald on 5097 that sets
    `V90M_OPT_V34_NO_3429` on its answerer. Its log is in `logs-no3429/nsdiald.log`.
- **Server log, read only:**
  `/tmp/claude-1000/-home-georgica/f6b4a387-306c-4688-a02b-793a06f44f87/scratchpad/f16/logs/nsdiald.log`.
  Per call, `grep "call <id>"`, then read:
  - `modem: retrains N, rate renegotiations N; LAPM ...`;
  - `error control: ...`;
  - `V.34: the caller asked ...`;
  - `jitter buffer told the modem: ...`;
  - `handshake (1): ...`;
  - `ended: ... <modulation> <down>/<up> LAPM ...`;
  - `caller: ...`;
  - the K56flex, x2 and QC exchange lines.

### BinModem

- **Build:**
  - The binaries in `hst-wt/build/binmodem/` (2026-11-24) were built from BinModem `2a1bfcc`
    (PR #71). They are stale: upstream is now `v5.10.0` (`8343be8`) and carries PR #78, the
    sample-phase fix behind the V.90 drops seen in the 0.7.4 QC runs.
  - Rebuilt from a clean clone, outside `hst-wt`:

        git clone --depth 1 --branch v5.10.0 https://github.com/CasualArclamp/BinModem.git $T/binmodem-5.10.0
        cd $T/binmodem-5.10.0
        CARGO_TARGET_DIR=$T/binmodem-target cargo +1.100.0 build --release -p modem --bin modem-sip --bin modem-loop

  - It needs Rust 1.100. The default stable here is 1.93.1, which fails on
    `isolate_lowest_one` (E0658).
  - Result: `$T/binmodem-target/release/modem-sip`, with the same flags as before.
- **Accounts:** `$T/sip-f16.txt`, two sections:
  - `[f16]`: `registrar = 127.0.0.1:5091`, `register = no`, `local_port = 5094`, `laws = mu`;
  - `[f16a]`: the same with `local_port = 5095` and `laws = a`.
  - The old test account's `local_port = 5090` would collide with nsdiald.
- **Common command**, with `B=$T/binmodem-target/release/modem-sip` and `A=$T/sip-f16.txt`:

      $B --accounts $A --account f16 --type "<MS>" --type "ATD14155550100" --send hello --hold 30 --seconds 150

  - Never `--record`.
  - BinModem has no PPP client: `hello` goes as text, and the goal is the modem and V.42 status.
- **The runs, each 3 times:**

  | Run | `<MS>` and environment | Pass |
  |---|---|---|
  | B1 V.90 | `AT+MS=V90` | V.90 data, LAPM, no retrain loop |
  | B2 V.92 with QC | `BINMODEM_V92_PCM_UP=1`, `AT+MS=V92`, `--memos $T/memos-v92.txt`: the first call writes the memo (full start-up, PCM upstream), the next 3 calls use it | QC: heard 1, accepted 1; short Phase 2 1; V.92 data, LAPM. Optional: `BINMODEM_V92_QC=always` with a fresh memo (`qc-live.md`, run 1) |
  | B3 V.34 | `AT+MS=V34` | V.34 data, LAPM; record the symbol rates (3429 when the line allows it: a release gate) |
  | B4 V.32bis | `AT+MS=V32B`. `AT+MS=V32`, the name in its docs, gives V.32 at 9600 (3 runs, below). | 14400 V.32bis data, LAPM |

  - Repeat B1 with `--account f16a` for A-law if wanted.
  - **BinModem callers are its developers' test calls.** A failure on BinModem's side goes back to
    them as a note, with no workaround on our side.

### D-Modem

- **Build:** the `dmodemd` from D-Modem's README (`cmake -B build && cmake --build build`). It is
  already at `build/dmodemd/dmodemd` (`c06a380d`, built 2026-11-21) and runs as non-root. The
  `/dev/ttyDM*` symlink fails, and the modem is on the `/dev/pts/N` it prints.
- **Driver:** `$T/src/dmodem_call.py`, our own script and outside the repository. It does this:
  - starts `dmodemd -l 0 f16` with `SIP_LOGIN=anonymous`, `SIP_PORT=5096` and no `DMODEM_REC`;
  - types `ATZ`, `ATX3`, `<MS>` and `ATD<uri>` on its pty;
  - holds the call, then sends `+++`, `ATI11` (D-Modem's call statistics: `docs/core.md`) and
    `ATH`.
  - Data that arrives during the hold is read and thrown away, never printed.
  - It was checked against the 403 above.

      python3 -I $T/src/dmodem_call.py /home/georgica/modem-research/D-Modem/build/dmodemd/dmodemd \
          'sip:14155550100@127.0.0.1:5091' '<MS>' 30 5096

- **The runs, each 3 times.** They are limited by what dmodemd is: the digital end only.

  | Run | `<MS>` | Expect |
  |---|---|---|
  | D1 default | `''` (dmodemd's default `+MS=92`: V.91 offered with V.90, as the digital modem) | V.34 (we have no V.91), LAPM; record the rates and symbol rates (3429) |
  | D3 V.32bis | `AT+MS=132` | V.32bis 14400, LAPM |

- **The plan's D-Modem client legs, and where each goes instead:**

  | Leg | Status | Covered instead by |
  |---|---|---|
  | x2 with a rate change | not possible with dmodemd | the owner's USR modem live (F17), and our own client (C8) |
  | K56flex | not possible with dmodemd | SM56 on the bridge (A1), the Zoom 2948 live (F17), and our own client (C8) |
  | V.90/V.92 | not possible with dmodemd | SM56 on the bridge (A2 to A5), and BinModem live (B1, B2) |

### Our own library client (plan C8)

Not prepared here: it needs a second nsdiald-linked server, and that set-up is the ISP's.

### Part B results `[our run: live, 2026-12-02]`

- **Logging:** each row is three calls, one at a time, read from nsdiald's log.
- **Every call:** PCMU 20 ms (A-law where marked), "RTP lost 0", "slips 0 (taken 0)" and
  "resyncs 0".
- **Line events:**
  - The jitter buffer reported "gaps 2 (taken 0)" on every BinModem call and "gaps 3 (taken 0)"
    on every D-Modem call. The modem took none of them.
  - No call had a rate renegotiation.
- **"Ends cleanly"** means the caller hung up with error control still up.

| Run | Peer, `<MS>` | nsdiald `ended:` | V.42 | Retrains, renegotiations | "V.34: the caller asked" | End | Result |
|---|---|---|---|---|---|---|---|
| B1 | BinModem 5.10.0, `AT+MS=V90` | V.90 56000/26400 | LAPM V.44 (N8 rx 6144); 0 bad, 0 sent again | 0 / 0 | n/a | caller hung up | 3 of 3 |
| B2 memo | `AT+MS=V92`, `BINMODEM_V92_PCM_UP=1`, memo written (`uqts=70 law=mu rtd=380 pcm_up=1`) | V.92 56000/42666 (full start-up, 16.7 s online) | LAPM V.44; 0 bad | 0 / 0 | n/a | clean | memo call |
| B2 | the same with the memo | V.92 56000/42666 | LAPM V.44; 0 bad | 0 / 0 | n/a | clean | 3 of 3: QC heard 1, accepted 1, toneq_ms 607, short_p2 1, bypass 1, fallback 0; online 13.1 s |
| B3 | `AT+MS=V34` | V.34 31200/31200 | LAPM V.44; 0 bad | 0 / 0 | 31200, its projection 31200 | clean | 3 of 3 |
| B4a | `AT+MS=V32` | V.32bis 9600/9600 (BinModem: `CONNECT 9600/V32`) | LAPM V.44; 0 bad | 0 / 0 | n/a | clean | 3 of 3 (the wrong AT string: V.32) |
| B4 | `AT+MS=V32B` | V.32bis 14400/14400 | LAPM V.44; **1 damaged frame received** each call, 0 REJ, 0 sent again | 0 / 0 | n/a | clean | 3 of 3 |
| B5 | `AT+MS=V90`, A-law (`f16a`) | V.90 56000/28800, PCMA | LAPM V.44; 0 bad | 0 / 0 | n/a | clean | 1 of 1 |
| D1 | D-Modem `dmodemd`, default (`+MS=92`) | **no carrier: "start-up failed (DX_ERR_B1, phase4, V.34)"** at 13.6 s | never up | 0 / 0 | 33600, its projection 33600 | nsdiald hung up; D-Modem `NO CARRIER`, ATI11 "Line dropped" | **0 of 3** |
| D3 | `AT+MS=132` | V.32bis 14400/14400 | LAPM V.44 (N8 rx 8192); 0 bad | 0 / 0 | n/a | clean | 3 of 3 |

Calls:
- B1: `00d73de0`, `a210e448`, `38144d2b`.
- B2: memo `51233bf3`, then `8a260c66`, `fb143d03`, `7f42b8ac`.
- B3: `080c167a`, `b3279d89`, `5a556d2d`.
- B4a: `6d5f80fe`, `87f6d119`, `35045949`.
- B4: `c5bf8223`, `1887b712`, `2d3c12e8`.
- B5: `59272aaf`.
- D1: `2f8e03d1`, `f482ed17`, `e48da9a2`.
- D3: `f3911f12`, `45a77bbe`, `0c7a915a`.

**3429:**
- Neither nsdiald instance logs the V.34 symbol rate, and D-Modem's ATI11 shows nothing for a
  call that never connected.
- BinModem's V.34 (B3) asked 31200 both ways, so it gives no proof of 3429 either way.
- The D-Modem calls (D1) asked 33600 of us, which only 3429 carries, so 3429 was offered and
  chosen for our transmit (inferred from the rate).

**The D-Modem V.34 failure, and its A/B with 3429 off:**

| Calls | Instance | D-Modem setting | "the caller asked" | Result |
|---|---|---|---|---|
| A: `2f8e03d1`, `f482ed17`, `e48da9a2` | 5091, 0.8.0 defaults (3429 on) | default | 33600 | `DX_ERR_B1`, phase4, V.34: 0 of 3 |
| A': `b2836e39` | 5091 | `DSP_V34_INFO0=7b,c` (its test variable: bits 14 and 19 of its INFO0 cleared, 3429 off at the caller), `AT+MS=34` | 31200 | `DX_ERR_B1`, phase4: 0 of 1 |
| B: `14b05a7f`, `591930f1`, `b6afbab4` | 5098, `V90M_OPT_V34_NO_3429` on our answerer | default | 31200 | `DX_ERR_B1`, phase4, V.34: 0 of 3 |

- **Not 3429-specific.** With 3429 off at either end, the rate asked falls to 31200 and the
  same check fails at the same point. Turning 3429 off in production would not change it.
- **Inferred, not verified:** our receiver does not accept D-Modem's B1 at the end of Phase 4.
  Other peers pass V.34 against the same build: BinModem live (B3), SM56 on the bridge (A7,
  3429 both ways), and a production V.34 call at 33600/31200. So it is D-Modem-specific: either
  its B1 or something our receiver does with D-Modem alone.
- **Not yet reproduced offline.** `dmodemd` runs only on SIP, ALSA or USB lines, so no bridge
  harness can drive it, and no failing test exists yet.
- **Regression check:** the same call against an nsdiald linked to libv90modem 0.7.8 (Netstalgia
  `ba43e93`, the production build of 0.7.8), on `127.0.0.1:5101`, fails 3 of 3 the same way.
  - Calls `5de91f04`, `570f946f`, `014d6143`.
  - The caller asked 31200 (0.7.8 has no 3429), then `DX_ERR_B1`, phase4, V.34.
  - So 0.8.0 did not regress.

**Replay** `[our run: replay, 2026-12-02]`:
- **The call:** D-Modem's default V.34 call `e7573ceb`, recorded by the 0.8.0 test instance on
  `127.0.0.1:5102`.
  - The recording is our own test traffic and stops at the failure, before error control.
  - It was replayed outside the repository, then deleted everywhere (the ISP's folder and our
    copy). Only the findings below are kept.
- **The replay:** `v90m-replay -9 -x -k -B -r 3000 -s 12160` against int-080. It reproduces the
  call exactly: our transmit differs from the recording in 0 samples after the answer.
- **The failure, reproduced:**
  - caller's MP type 1, max 14 both ways, trellis 2, shaping 1;
  - rates: our tx 33600, rx 31200, 3429 baud (J 8, P 15, b 73; a data frame is 1092 bits);
  - `B1 144 errors in 1092 bits`, against the limit of 1/8 (`v34up_data`, `modem/v34up.c`).
- **The decoder is right.** Checked in an instrumented copy outside the repository:
  - At the failure the receiver's error is 11 against a limit of 46.
  - Every other choice makes it worse (290 to 595 wrong): trellis 1 or 2, shaping on, the other
    scrambler, any other superframe phase, and rx 33600 or 28800.
  - Ours, the one our MP asked for (16-state, no shaping, no precoding), is the best.
- **Where the wrong bits fall:**
  - bits 3 to 53: the descrambler settling in (17 bits);
  - bits 54 to 738: all ones;
  - from bit 739 to the window's end: every 18 bits, at offsets 0, 2, 3, 4, 6, 7, 8. That is a
    start bit, then 0x11 (DC1) LSB first, then ones: V.42's detection pattern (ODP).
- **Our start is aligned with D-Modem's first data symbol.** The decode is clean from the first
  symbol. A start in E (4-point) or off the mapping-frame grid would read as garbage.
- **So D-Modem ends B1 early:** about 10 of the data frame's 15 mapping frames (at most 739 of
  1092 bits), then idle marks and its ODP. V.34 has B1 as one whole data frame of scrambled ones.
  - This is inferred from the bit pattern. D-Modem's code was not opened.
- **For comparison:**
  - The Conexant V.34 fixture `v34a` passes its B1 with 92 of 1152 bits wrong. They form a burst
    at 218 to 435, and the bits are clean to the end of the window.
  - SM56 (bridge) and BinModem (live) pass.
- **Disposition: a peer-side note to D-Modem.** Our B1 check stays as it is (coordinator,
  2026-12-02), with no test on our side and no workaround in the library.
  - Our check counts the descrambler's settling bits too. Without them this call would pass (127
    of 1069), but that would loosen the check for one peer's short B1, against the no-workaround
    rule.
  - **Note for D-Modem:** as the caller in V.34 (`dmodemd` `c06a380d`, its default `+MS=92`),
    its B1 lasts about 10 of the 15 mapping frames of one data frame (31200 bit/s at 3429 baud).
    Then its V.42 ODP follows: DC1, once every 18 bits.
    - V.34 has B1 as one whole data frame of scrambled ones.
    - It fails the same way at 31200 with 3429 off (calls `b2836e39`, `14b05a7f`).
    - Seen from the far end's receiver only. D-Modem's code was not opened.

**Notes:**
- **AT string correction:** BinModem's V.32bis is `AT+MS=V32B`. `AT+MS=V32`, the name its usage
  doc gives, connects V.32 at 9600 (B4a).
- nsdiald's `handshake` line prints V.92's upstream as 42600, and its `ended:` line as 42666.
  This is a log rounding difference in nsdiald, not the library.
- BinModem's `--send hello` reached nsdiald's menu (a terminal program, no member data). The
  peer outputs in `$T/live/*.peer` hold the test instance's menu screen, which was not read
  further.

## Acceptance (plan F16, step 2): state on 2026-12-02

- **x2 reaches 56000/28800 and survives a rate change.** Not met by these runs.
  - On the bridge (A8), x2 starts at 32000/24000 and the Courier's rate change reaches
    54666/28800.
  - After that change no x2 server's data gets through on the published emulator.
  - Neither D-Modem nor BinModem is an x2 client.
  - The last real-x2 evidence is the owner's USR 56K FAX EXT on 2026-11-21, on 0.4.0's x2. It
    went 54666 to 56000/28800 with LAPM and 0 retrains. It predates 0.8.0's x2 changes (X1,
    X2), so 0.8.0 needs its own live x2 call.
- **K56flex agrees in V.8bis (exchanged, agreed) and reaches data.** Met on the bridge (A1, 3
  of 3). No live K56flex client exists among these peers.
- **V.90/V.92 reach data with V.42.** Met on the bridge (A2 to A5, 12 of 12, LAPM; QC accepted
  in A4) and live:
  - BinModem V.90 3 of 3 at 56000/26400, plus A-law at 56000/28800;
  - V.92 with QC and short Phase 2, 3 of 3 at 56000/42666;
  - all with LAPM V.44 and 0 retrains.
- **Summary:**
  - K56flex: met (bridge).
  - V.90/V.92: met (bridge, and live with BinModem).
  - x2: not met. It needs a live call from the owner's USR modem (F17).
- **Outside the acceptance list:** D-Modem V.34 fails our B1 check, 0 of 3.
  - It is not 3429-specific, and 0.7.8 fails it too.
  - The replay shows D-Modem's B1 ending about 2/3 of a data frame early: a note for D-Modem.
  - D-Modem's V.32bis passes 3 of 3.

## Open items

- **BinModem V.32bis at 14400:** one damaged frame received per call, 3 of 3 (`c5bf8223`,
  `1887b712`, `2d3c12e8`). LAPM recovered each without a REJ or a resend.
  - None at 9600 (V.32, B4a).
  - None from D-Modem's V.32bis at 14400 (D3).
  - Not attributed: BinModem's 14400 upstream, or our 14400 receiver with that peer. A look would
    start from the status fields of more calls, not a recording past error control.
- **x2 live:** a call from the owner's USR modem on 0.8.0, through the rate change to
  56000/28800 (F17).
- **D-Modem's short B1:** a note to D-Modem's authors, if the owner wants it sent.
- **3429 live:** not shown by these peers. BinModem asked 31200, D-Modem never reached data, and
  neither nsdiald logs the symbol rate.
