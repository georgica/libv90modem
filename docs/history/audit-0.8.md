# Audit 2 (toward 0.8.0): summary, rulings, findings and figures

The owner asked on 2026-11-28 to "audit, refactor and optimize this
library, since we made changes to it": everything 0.6.1 to 0.7.5 added
(MNP and HST, Quick Connect, x2's and K56flex's retrains, the data-end
report, PR #11's negotiation report) had had no audit since 0.6.0. The plan
is `docs/superpowers/specs/2026-11-29-audit2-design.md`; the branch
`audit2`, from main 2dce184 (0.7.5 plus PR #11), with 0.7.6 merged in at
its end. Nothing was tagged or released: it ships with 0.8.0.

## How it went

- **The audit.** Six read-only audits of 2dce184, one per area, each with
  reproducers: the answering modem and its start-ups (ANS-), HST (HST-),
  error control (MNP-), the calling side and the post-0.6.0 queue
  (CALL-), the API, build, tools and docs (API-), and the CPU (CPU-).
  Totals: 0 Critical, 10 Important, 36 Minor, the docs items, about 25
  refactors and 14 CPU candidates. 12 of the 13 items queued at 0.6.0 were
  still open.
- **Phase 1, the fixes,** in four tracks at once (A1 hang-up detection and
  V.90's 9.4.1 limit; A2 retrain and end-code bookkeeping; B HST; C V.42,
  MNP, the API, the build and the tools), each fix test-first, with a CPU
  track D beside them (bit-identical, in files the fixes did not touch).
  Merged in that order, the full gates after each merge.
- **Phase 2, the refactor:** byte-identical; ten commits, nothing
  re-recorded.
- **Phase 3:** V.42's fast paths (the protocol tested first) and the cost
  gate, `make cost-check`.
- **Phase 4:** 0.7.6 merged in, the figures counted again, the docs, this
  file; then a review by a fresh reviewer and the merge into main.

Gates at every commit (x86-64): `make check`, `tools/golden.sh check`,
`tools/replay-proof.sh check`, `tools/bench-hashes.sh check`; `make
check-ubsan` once per task. Other platforms from GitHub CI at the merge.

## Rulings

| # | Ruling |
|---|---|
| R1 | Order: Phase 1 in four tracks plus the CPU track, then the merge, Phase 2 (refactor), Phase 3 (V.42 fast path, cost gate), Phase 4 (docs, review, merge). |
| R2 | ANS-B1: answering refuses the host's `v90m_retrain` at the retrain limit with `V90M_ESTATE` and keeps the call, as calling does (V.90, V.92, V.34). |
| R3 | ANS-C1: V.34 answering's limit (the 5th retrain in a row without data mode) is not changed; the docs say each modulation's rule as the code has it. |
| R4 | ANS-B3: a start-up that never reached data mode ends `V90M_END_FAILED`, also when the retrain limit ended it. |
| R5 | ANS-B4: V.90 9.4.1's limit is counted from INFO1a in every pre-data state; Phase 3's own limits still fail first. |
| R6 | MNP-B4: LAPM keeps releasing on an SABME in the connected state: V.42 8.4.9.1 makes it a termination criterion. Not a bug. |
| R7 | MNP-B1: no code change; MNP's mode 2 FCS is documented as unverified until a recording of an MNP-only caller exists. |
| R8 | ANS-B2 (TONEq under ANSpcm's echo): a 0.8.0 design item; docs/limits.md states the bound. |
| R9 | API-C1: the version macros stay at the last release's (0.7.5; 0.7.6 since Phase 4's merge) until the 0.8.0 release commit; the Unreleased section says ABI-additive, and 0.8.0 gets `.so.0.8`. |
| R10 | Phase 1 commits re-record only the golden and replay outputs their change explains, and list them; Phases 2 and 3 re-record nothing. |
| R11 | The gates per commit are x86-64 only; the cost targets Phase 3 changes run on ARMv5 too. |
| R12 | Author, attribution, test-first commit bodies; clean room; private recordings only through the replay tool. |
| R13 | V.42's fast path waits for Track C's v42.c fixes, and tests the protocol first so that HST's MNP gets no slower. |
| R14 | Of the 0.6.0 queue, fixed here: S-M2 for V.90 and V.92 (CALL-B1, CALL-B2), the v92 Su note, the sres overflow (CALL-B6, 23cc65e); the rest goes to the 0.8.0 list. |

## Findings, per area

"Fixed" names the commit (on `audit2`). Items not listed are checks that
found nothing (ANS-C4, ANS-C5, API-P1) or lists of known gaps (ANS-C6).

### Answering (ANS-)

| ID | what | result |
|---|---|---|
| ANS-B1 | V.90/V.92 answering: the host's retrain at the limit ended the call | fixed, R2 (557041e) |
| ANS-B2 | TONEq missed under the echo of our ANSpcm | deferred to 0.8.0, R8; bound in docs/limits.md |
| ANS-B3 | a never-connected start-up could end RETRAIN_FAILED | fixed, R4 (1d4d4b6) |
| ANS-B4 | 9.4.1's limit only from Ri | fixed, R5 (acbc0e5); P34_SIL and P34_RT outside a renegotiation too (35e66c8) |
| ANS-B5 | after a QC fallback, the HST wait although "decided" | fixed (407cd99) |
| ANS-B6 | x2's client retrain not counted | fixed (ccf50d8) |
| ANS-B7 | `tonedet_t.blocks` not saturated | fixed (acbc0e5) |
| ANS-B8 | `p34_stage` reported P34_SIL / P34_RT as data mode | fixed (acbc0e5) |
| ANS-C1 | the retrain limit described unlike the code | docs, R3 (557041e) |
| ANS-C2 | `answer_v90_cfg` did not clamp `max_tx_code` | fixed (329c655) |
| ANS-C3 | `answer_hst_decided`'s comment | fixed (407cd99) |
| ANS-R1, R3, R5 | one SNR-to-rate rule; the message amplitude; QC1a parsed once | done (f0ad0d9) |
| ANS-R2 | p2d's RTDEd, INFO0a-again and dropped-INFO0d duplicates | done (7b613b7) |
| ANS-R4 | `note_stop` in p34d and v34dx | not done (not in the plan's Phase 2) |
| ANS-P1 | tonedet's guard phase by accumulation | not done (under 0.1 %; 0.8.0 list) |
| ANS-P2 | ANSpcm's `% 301` and `/ 3612` per sample | done (9a916d0) |

### HST (HST-)

| ID | what | result |
|---|---|---|
| HST-B1 | holding back, the watchdog took noise or a tone for the far carrier | fixed (dbd044d) |
| HST-B2 | a pending change blocked our granted reversal for 5 s | fixed (898047a) |
| HST-B3 | an unmade 0x3R unlocked the receiver before the pump dropped it | fixed (898047a) |
| HST-B4 | the SNR held stale outside training and data | fixed (898047a) |
| HST-B5 | a dead guard | removed (898047a) |
| HST-C1..C5 | no HST in docs/answering.md; limits.md's "come later"; hst.h comments | fixed (898047a) |
| HST-R1, R2, R3, R6 | one disarm, one clamp, pending-change and ring helpers, shared slice4 | done (7194c89) |
| HST-R4 | split hst_fwd.c | deferred: after 0.8.0's HST training changes, to avoid churn |
| HST-R5 | the dead guard | done with HST-B5 (898047a) |
| HST-P1, P2 | one sincos; shorter detector moves | done (9a916d0) |

### Error control (MNP-)

| ID | what | result |
|---|---|---|
| MNP-B1 | MNP's mode 2 FCS unverified | R7: documented (7394ae0); a recording of an MNP-only caller is asked of the ISP |
| MNP-B2 | our LN resent on every wrong LNA, uncounted | fixed (f4b6692) |
| MNP-B3 | T401 counted toward N400 during an HST attention hold | fixed (f4b6692) |
| MNP-B4 | LAPM releases on an SABME after data | R6: not a bug; documented (7394ae0) |
| MNP-B5 | NULL data pointers; NULL predicates read as yes | fixed (d5c05d6); `v90m_ec_tx_idle(NULL)` 1, the answer that ends its wait (cf45dbf) |
| MNP-B6 | an XID response above our proposal | changed scope: V.42 bis 5.1 and V.44 7.4 take the lesser value, as the code does; a test pins it (7394ae0) |
| MNP-B7 | `V42_MAX_N401` below 256 broke MNP's LTs | build check (7394ae0) |
| MNP-C1, C2 | MNP's unbounded-by-design waits; the tick's timer list | documented (7394ae0) |
| MNP-C3 | the NULL policy for buffers | with MNP-B5 (d5c05d6) |
| MNP-C4 | V.44 with an 8192-octet history | 0.8.0 list (changes `V90M_EC_MEM_SIZE`) |
| MNP-C5 | `opt` bit 0 agreed overrides `n401` | documented (3281c1f) |
| MNP-C6 | no ASan target for the v42 suite | open |
| MNP-R1, R2, R3, R5, R6 | shared frame sizes, helpers, breaks, LT check, the user's data | done (0d59805) |
| MNP-R4 | MNP's part of v42.c in v42_mnp.c | done (e16ea85) |
| MNP-P1 | HST's per-bit link poll | the bit-identical part done (4738e4d); the full early-out deferred to 0.8.0's HST via XID |

### Calling side and the 0.6.0 queue (CALL-)

| ID | what | result |
|---|---|---|
| CALL-B1 | V.90 answering: our renegotiation completed on Phase 4's stale flags | fixed (9d9998f); S-M2 for V.90 (5561c04) |
| CALL-B2 | V.92 answering: noise or a tone held data mode for good | fixed, S-M2 and T21.10's noise case (3f364e0) |
| CALL-B3, B4 | V.90 calling: our cleardown ended LOST and counted as the far end's | fixed (329c655) |
| CALL-B5 | V.34 calling: Phase 2 retrains on the wrong side, lost on failure | fixed (329c655) |
| CALL-B6 | `sres_symbol`'s int64 overflow on hostile tap growth | fixed after the final review: points held to +-(2^30 - 1) (23cc65e) |
| CALL-C1 | V.22bis counts a retrain when it completes | documented (3281c1f) |
| CALL-C2 | `V90M_CAUSE_RX_ERRORS` also covers an engine-asked V.34 renegotiation | open (internal only: no public renegotiate call) |
| CALL-C3 | docs/limits.md did not list S-M2 | moot: S-M2 fixed; the bound in docs/answering.md |
| CALL-C4 | the v92 Su note | done (3281c1f, v92/README.md) |
| CALL-R1, R3, R4 | orig_tick's legacy wait and V.22 retrains; one V.34 renegotiation cause; v32's rt_why named | done (a646c02) |
| CALL-R2 | v92d_tick split by phase | done (9b02c57) |
| CALL-P1 | as ANS-P1 | not done |

### API, build, tools (API-)

| ID | what | result |
|---|---|---|
| API-B1, B2 | tools, API tests and the dev archive not rebuilt on header changes | fixed, with `make check-deps` (53cda4e) |
| API-B3 | `used_v8` after a QC fallback | fixed (407cd99) |
| API-B4 | rtp2rec took telephone-events for RFC 2198 | fixed (0ef7b9b) |
| API-B5 | silent truncation in the tools; replay's counts wrapped at 120 s | fixed (7e96d6b) |
| API-B6 | `echo_delay`: no upper bound, meaning per modulation | documented (a259359); no bound in code |
| API-B7 | `v90m_ec_get_break` with NULL pointers | fixed (d5c05d6) |
| API-C1 | the version, "0.8.0" and the SONAME disagreed | R9 (a259359; over 0.7.6 since Phase 4's merge) |
| API-C2..C9 | stale version tuple, figures, defaults, destroy, name helpers (`v90m_basis_name`), send_break's ESTATE, the calling JM gap, the event ordering | fixed (a259359) |
| API-R1 | one reader for the recordings (tools/rec.h) | done (6304239) |
| API-R2, R3, R4 | `v90m_conn_name` in the examples; the cause names; one rule for the dev-archive tests | done (2bd99a7) |
| API-R5 | an explicit flag for the `v21mark` coupling | not done: no room in `answer_t` on every target without changing the pinned size |
| API-I1 | consolidate the getters for `.so.0.8` | 0.8.0 list |
| API-T1 | every public struct's size pinned | done (a259359, 28f54b3); by type width, not CPU, so i386 passes (24b5700) |
| API-T2 | `v90m_get_data_end` at the API | in part (S-M2's cases: `reneg_mp`, `signal`); the other stages and stops open |
| API-T3, T4 | the QC fallback with no CM; destroy and retrain from a negotiation callback | done (407cd99, a259359) |
| API-T5 | API outputs not compared across targets | open |
| API-T6 | CI without check-fixed, split-check, the ASan HST link | CI runs them (a259359) |
| API-T7 | a program with 0 checks passes | open |
| API-T8 | build dependencies untested | done (53cda4e) |

### CPU (CPU-)

| ID | what | result |
|---|---|---|
| CPU-B1 = CPU-P4 | V.42 +2.05 M per endpoint since 0.7.0 | fast paths (408b1bd): -1.24 M since 0.7.5 |
| CPU-B2 | Bell 212A calling +1.5 % since 0.7.1 | open (0.8.0 list) |
| CPU-B3 | start-up per-sample cost through the API +16 % in ANSam | open (start-up only) |
| CPU-C1 | stale CPU figures in README and limits.md | Phase 4 (below) |
| CPU-C2 | the heaviest tick "not measured again" | 100 063 at 0.7.5, in docs/limits.md (Phase 4) |
| CPU-C3 | v34_nl.c's "once a call" | comment corrected (3281c1f) |
| CPU-P1, P7 | `div_s64_u32`'s 32-bit path; v34up_scale_in, v90arx's estimate | done (e278d27) |
| CPU-P2 | `divrcp_rcp` in 32-bit digits | done (29a0af2) |
| CPU-P3, E7 | G.711 encode by segment; the Ucode level inline | done (eb8dc88) |
| CPU-P5, P6 | V.92's Table 1 search by segment; divmod3 | done (ad82889) |
| CPU-E2 | HST's link poll | in part, with MNP-P1 (4738e4d) |
| CPU-E1, E3, E4, E5, E6 | the API's per-sample `after()`; the encoder's fix-up; v42ec_t's hot fields; V.92's modulus reciprocals; p34d's test order | not done (estimates only; 0.8.0 list) |
| CPU-R1, R2, R3 | one Ucode guess; isqrt_u32; one link_live test | done (7683ebc) |
| (D.6) | `make cost-v92a`, the answering V.92 modem's cost | added (77e92cb) |
| (Phase 3) | `make cost-check` and test/golden/costs.txt | added (1a43d88) |

## Figures

ARMv5 (Bootlin armv5-eabi uClibc gcc 12.3.0), qemu-arm 10.1.5. 0.7.5 is
the CPU audit's count of 2dce184 (`tools/qprof`). 0.8.0 is
test/golden/costs.txt (recorded at 4738e4d), which `make cost-check`
counted again after 0.7.6 was merged in (0cf476d): COST-CHECK PASS, every
count within 25 ppm of it, the clock-free ones equal. The K56flex heavy
client and the 0x3R line are not in costs.txt: counted at 0cf476d with
qprof (`make cost-k56 K56_ARGS=heavy`; cost-hst's line). M instructions a
second of line in data mode, unless the row says otherwise.

| count | 0.7.5 | 0.8.0 | change |
|---|---:|---:|---:|
| x2 answering, 32000 | 56.70 | 55.25 | -1.45 (-2.6 %) |
| V.90 answering | 31.36 | 30.74 | -0.62 (-2.0 %) |
| V.92 answering, PCM upstream | 29.16 | 28.97 | -0.19 (-0.7 %) |
| V.34 answering | 33.39 | 31.80 | -1.59 (-4.8 %) |
| K56flex answering | 32.11 | 31.52 | -0.59 (-1.8 %) |
| K56flex, a client that ignores our MP | 58.58 | 57.22 | -1.36 (-2.3 %) |
| V.90 downstream receiver, 0 / 100 ppm | 36.45 / 40.91 | 36.32 / 40.75 | -0.13 / -0.16 |
| V.90 calling, 0 / 100 ppm | 46.96 / 50.94 | 46.87 / 50.81 | -0.09 / -0.13 |
| V.92 calling, 0 / 100 ppm | 62.11 / 66.52 | 60.17 / 64.59 | -1.94 / -1.93 (-3.1 / -2.9 %) |
| Bell 103 / 212A, first second | 9.88 / 4.73 | 9.88 / 4.73 | 0 |
| V.42 endpoint: none / V.42bis / V.44 | 7.26 / 11.13 / 11.53 | 6.02 / 9.89 / 10.29 | -1.24 (-17 / -11 / -11 %) |
| x2 + V.42 at 32000: none / V.42bis / V.44 | 60.04 / 70.39 / 90.40 | 57.99 / 68.35 / 88.35 | -2.05 / -2.04 / -2.05 |
| x2 + V.42 at 56000: none / V.42bis / V.44 | 63.04 / 78.72 / 110.32 | 60.82 / 76.51 / 108.10 | -2.22 / -2.21 / -2.22 |
| HST holding forward / back | 14.58 / 29.42 | 13.48 / 28.32 | -1.10 / -1.10 |
| HST forward receiver, 14400 | 19.45 | 19.45 | 0 |
| HST 0x3R decode, the whole modem, 20 ms | 32.11 | 31.01 | -1.10 |
| HST back receivers 450 / 300, net | 2.01 / 2.01 | 2.03 / 2.03 | +0.02 |
| HST back-channel detector 450 / 300, net | 3.89 / 3.89 | 3.91 / 3.90 | +0.02 / +0.01 |

Where the savings came from (ARMv5, M a second, at the commit that made
them):
- CPU-P1, P7 (e278d27): x2 -0.79, V.90 answering -0.60, K56flex -0.58,
  V.34 -0.60; V.90 and V.92 calling and the downstream receiver some
  -0.1 (CPU-P7, by the audit's prototype).
- CPU-P2 (29a0af2): x2 -0.66.
- CPU-P3 (eb8dc88): V.34 -0.97, HST holding -0.97 both ways, and every
  other linear-to-G.711 transmitter.
- CPU-P5, P6 (ad82889): V.92 answering -0.47, V.92 calling -0.52.
- Between Track D's counts and Phase 3's start (Phase 1's V.42 and HST
  fixes, the merge and Phase 2, not split): V.42 -0.18 from 0.7.5's
  7.26, HST holding -0.03 / +0.02.
- Phase 3 (408b1bd, 4738e4d): V.42 -1.07 / -1.06 / -1.06 per endpoint, x2
  with V.42 -0.51 to -0.69, HST holding -0.11 / -0.15 (its +0.07 for the
  fast path's extra test paid back in the same commit).

What Phase 1's fixes cost: V.92 answering's watch on its upstream decisions
(CALL-B2, 3f364e0) +0.52 M a second (cd7b1d3, the official count:
28 419 791 without 3f364e0's v92/ change, 28 942 352 with it); the HST back receivers and detector
+0.02 M, between 0.7.5 and Phase 1's end (not split further). Nothing else
moved by more than the benches' run-to-run noise. (0.8.0 line E12: one table
lookup a symbol and on_bad counted as a window closes win back 0.06 M of
the 0.52 M, qprof: v92a 28 966 352 -> 28 901 744; the target was 0.35 M.)

The counters. `tools/qprof` (qemu's `-d in_asm,exec,nochain`, block sizes
times executions) gives the official count (`-one-insn-per-tb -d
exec,nochain`) to the instruction on the clock-free benches (Phase 3:
cost-v42, cost-hst, cost-hst-fwd, cost-hst-back, cost-v92a and Bell's
first seconds; Bell's start-up counts 13 apart, 0.25 ppm, the
environment), and is some 15 times faster. The benches that read the host's
clock (x2, K56flex, V.34, V.90 answering and calling, V.92 calling, x2 with
V.42) vary from run to run by up to some 30 ppm under either counter;
Bell's start-up counts by some hundreds with the environment's size. Both
are far under `make cost-check`'s 1 %.

## For 0.8.0 proper

From the plan (§6):
- ANS-B2: TONEq robust to the echo of ANSpcm (a notch or a canceller).
- The v90arx DFE's runaway after an impulse (queue item 1).
- The impulse blanking threshold tracking the data-mode level (item 2).
- T21.10 beyond the noise case: the V.92 digital side's quality-driven
  rate drop (item 4).
- The second Su of sim/v92a.c on a 12-symbol boundary (item 9).
- The jitter gap/slip API the ISP asked for (item 10).
- Calling-side echo-delay measurement, if calling over VoIP is a use
  (item 12).
- QC2a during our CRe (V.92 9.2.4.2's "shall"); 9.2.1.2.5/6 recovery.
- Raising the renegotiation ceilings back up when a later measure is good.
- API-I1: one consolidated set of getters for `.so.0.8`.
- V.44 with an 8192-octet history (MNP-C4; `V90M_EC_MEM_SIZE` grows).
- x2's deaf watchdog (no watchdog by the 0.6.0 ruling; revisit beside
  S-M2's fix).
- HST via V.42 XID (a real Courier starts HST after CM, V.22bis and an
  XID; it never reaches our HST wait now).
- CALL-B2's watch, cheaper and byte-identical (the final review's Minor
  1): v92_slice, base_step and on_watch each look up `cidx[i % 12]` per
  symbol (v92_lc twice, v92_point three times); one helper returning lc,
  the point row and the neighbour on e's side, shared by base_step and
  on_watch, and on_bad evaluated once per closed window instead of every
  tick, should win back most of its ~65 instructions a symbol. Measure
  with qprof.

Live tests before 0.8.0:
- S-M2 for V.90 (CALL-B1, the final review's Important 4): verify on a
  live call that callers answer our Rd; otherwise calls drop ~6 s after
  our rate drop. An Rd of ours that no S answers now ends the call
  `V90M_END_LOST` where 0.7.5 retrained (9.6.1); the only real-modem
  evidence is the four x2r replays (USR 56K, 1998), open loop. A live
  V.90 call through a rate drop (the ISP, or the Zoom test), or its log.

Deferred by this audit:
- HST-R4: split hst_fwd.c and hst.h, after 0.8.0's HST training changes.
- API-R5: an explicit flag for the `v21mark` coupling, when `answer_t`
  has room for it on every target.
- MNP-P1's full early-out of `mnp_hst_poll` (some 0.5 M of HST holding):
  its exact condition reads nearly every input of the poll; it goes with
  the HST-via-XID rework of that path.
- CPU-B2: Bell 212A's per-sample retrain bookkeeping (-0.05 M).
- CPU-E1, E3, E4, E5, E6 and ANS-P1: the smaller CPU candidates.
- Test gaps: API-T2's remaining stages, API-T5, API-T7, MNP-C6; the
  answering ones of ANS's list not covered by Phase 1's tests (the QC1a
  tracker's burst cases, `p34d_t.stop_note`).
- MNP-B1: a recording of an MNP-only caller, to settle the mode 2 FCS.
