# libv90modem audit 2 (toward 0.8.0): fixes, refactor and CPU work — design

Date: 2026-11-29. Base: main 2dce184 (0.7.5 plus PR #11). Branch `audit2`,
worktree `/home/georgica/audit2-wt`.

## 1. Intent

The owner asked (2026-11-28) to "audit, refactor and optimize this library,
since we made changes to it". The rulings:
- audit main now, before 0.8.0's HST-via-V.42 work;
- run straight through after this plan, with no approval step;
- commit only: no tag and no release; it ships with 0.8.0 after the live
  Courier test;
- PR #11 is merged first (done: 2dce184).

Six read-only audits of 2dce184 are the evidence, cited by finding id:
`/home/georgica/audit2-wt/build/audit/{answering,hst,mnp,calling,api,cpu}.md`
(ANS-, HST-, MNP-, CALL-, API-, CPU-). Prototypes:
`build/scratch-cpu/dsp_proto.diff`, `build/scratch-cpu/v42_fastpath.diff`.
The reproducers are in `build/scratch-<area>/`.

Totals: 0 Critical, 10 Important, 36 Minor, plus docs items, about 25
refactors and 14 CPU candidates. 12 of the 13 items queued at 0.6.0 are
still open.

## 2. Goals

1. Every Important finding fixed test-first, and the Minor ones fixed or
   ruled on (§5). Each behaviour change goes in CHANGELOG
   "Unreleased (0.8.0)".
2. "No call stays up without the far signal" holds again in every engine.
   That covers V.90 and V.92 answering in data mode and renegotiation, and
   HST while we hold the back channel (CALL-B1, CALL-B2, HST-B1, S-M2).
3. Byte-identical refactors of the duplication added in 0.7.x.
4. Bit-identical CPU work: the V.42 regression won back, the 64-bit
   divisions and the G.711 searches replaced, a cost gate added.
5. Docs and figures true again: the HST docs, the CPU figures, and the
   version/SONAME wording.

## 3. Non-goals

- 0.8.0's HST via V.42 XID, the jitter gap/slip API, SREJ, the v90arx DFE
  redesign, calling-side echo-delay measurement. All are designs for 0.8.0
  proper (§6).
- Output-changing CPU savings.
- Tag, release, or pushes other than the final merge of `audit2` into main
  (commit only).
- Any change of the pinned sizes: `v90m_mem_size()` stays x86-64 106320 /
  32-bit ARM 106016, `V90M_MEM_SIZE` 110592, `V90M_EC_MEM_SIZE` 51200.
  No public struct changes size.

## 4. Rulings (controller, with reasons)

| # | Ruling | Reason |
|---|---|---|
| R1 | Order: Phase 1 fixes in four parallel tracks (A1, A2, B, C) with a CPU track D at the same time (bit-identical work in files the fixes do not touch); then the merge; then Phase 2 refactor (byte-identical); then Phase 3's V.42 fast path and the cost gate; then Phase 4 docs and figures, the final review, and the merge into main. | Fixes change behaviour and are judged one by one. Track D's changes are proven identical at their own commit and touch disjoint files (fixdiv.h, divrcp.h, pcmenc.c, v92_design.c, v92_mod.c, v90arx.c). |
| R2 | ANS-B1: answering refuses the host's `v90m_retrain` at the retrain limit with `V90M_ESTATE`, and keeps the call, as the calling side does. This covers V.90, V.92 and V.34 answering. | One meaning across roles. A host's request must not end its own call. |
| R3 | ANS-C1: V.34 answering's limit (ends at the 5th retrain in a row, "in a row" = no data mode between) is not changed. The docs state each modulation's rule exactly. | Changing it moves replays for no field evidence. The doc was wrong, not the code. |
| R4 | ANS-B3: a start-up that never reached data mode ends `V90M_END_FAILED`, also when the retrain limit ended it. | D3 of 0.6.0: FAILED = no connection made. |
| R5 | ANS-B4: V.90 9.4.1's limit (B1 within 15 s plus 5 round trips of INFO1a, then a retrain of ours) is checked from p34d's start (P34_WAIT_S), not only from P34_RI. Phase 3's own limits still fail the call when they fire first. | The clause counts from INFO1a. Replay changes are expected and must be explained one by one. |
| R6 | MNP-B4: LAPM keeps releasing on a SABME received in the connected state. Docs and code comment cite V.42 8.4.9.1 ("the receipt, while in the connected state, of an SABME" is a termination criterion). Not a bug. | The text of V.42 (2002), checked. |
| R7 | MNP-B1 (MNP start-stop FCS unverified): no code change. docs/limits.md and docs/error-control.md state it as unverified until a recording of an MNP-only caller exists. Request one from the ISP in the final report. | It can't be settled without evidence, and the fallback is clean. |
| R8 | ANS-B2 (TONEq under ANSpcm's echo): a design item, not a fix here. docs/limits.md states the return-loss / TONEq-level bound measured by the auditor. | Fixing it changes the detector (not bit-identical) and needs a design (notch or canceller). Fallback to V.8 is graceful. |
| R9 | API-C1: the version macros stay 0.7.5 until the 0.8.0 release commit. The "Unreleased (0.8.0)" CHANGELOG section says its additions are ABI-additive over 0.7.5 and that the SONAME is set at the 0.8.0 release (`.so.0.8` by the Makefile rule). The false "SONAME stays .so.0.7" line is removed. | The Makefile derives the SONAME from the version, and 0.8.0 is its own release. |
| R10 | Golden re-record rule (D20 of 0.6.0): a Phase 1 commit may re-record only the golden and replay outputs its change explains, and must list them in the commit body. Phase 2 and Phase 3 commits re-record nothing. | Keeps the net honest. |
| R11 | Gates per commit, x86-64 only (owner 2026-11-27): `make check`, `tools/golden.sh check build`, `tools/replay-proof.sh check`, `tools/bench-hashes.sh check`, plus `make check-ubsan` per task. Other platforms come from GitHub CI at the merge. Phase 3 also runs the ARMv5 cost targets it changes. | Owner's rule. |
| R12 | Commits: author George Partene <partene.george@gmail.com>, ending `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Each fix commit says what its test showed before and after. Nothing copied from D-Modem, courier-emu or spandsp. Private recordings only through the replay tool. | Project rules. |
| R13 | Track D's V.42 fast path (CPU-P4) waits for Track C (v42.c fixes), and must test the protocol first so that HST holding gets no slower (CPU-P4's +0.16 M). | Avoids a conflict and the measured HST regression. |
| R14 | The queue items from CALL "Post-0.6.0 queue": fixed here are S-M2 for V.90 (in A1, with CALL-B1), S-M2 for V.92 / T21.10's noise case (CALL-B2, in A1), the v92 Su doc note, and the sres overflow (CALL-B6). Everything else goes to the 0.8.0 list (§6). | As the calling auditor recommends, where the fix is small. |

## 5. Tasks

### Track A1: hang-up detection and the 9.4.1 limit (answering signal path)
Worktree `/home/georgica/a2-a1`, branch `a2-a1`.
- A1.1 CALL-B1: the V.90 digital modem's own renegotiation completes on
  Phase 4's stale flags (p34d). Clear them at the renegotiation's start, so
  it waits for the caller. A caller gone into noise or a reorder tone must
  end the call (LOST) within the documented bound. Also cover the
  300 ms-round-trip double count.
- A1.2 S-M2 for V.90 answering: noise holds data mode up. Use the
  reproducer in calling.md.
- A1.3 CALL-B2: V.92 answerer, noise or a reorder tone holds data mode
  (v92_p34d). Its carrier check must fire on noise. Also the T21.10 noise
  case if it falls out of the same fix (say so either way).
- A1.4 R5 / ANS-B4: the 9.4.1 limit from P34_WAIT_S.
- A1.5 ANS-B8: p34_stage reports a start-up stopped in P34_SIL or P34_RT
  as data mode. Also ANS-B7 (saturate `tonedet_t.blocks`).

### Track A2: retrain and end-code bookkeeping (answering and calling control)
Worktree `/home/georgica/a2-a2`, branch `a2-a2`.
- A2.1 R2 / ANS-B1, plus R3's docs (ANS-C1).
- A2.2 R4 / ANS-B3.
- A2.3 ANS-B5 + ANS-C3 + API-B3: QC fallback state. `used_v8` stays 1, the
  Bell 212A / V.21 fallbacks are skipped after a QC fallback with no CM,
  and the HST wait starts although "decided" was reported.
- A2.4 ANS-B6: count x2's client retrain in restarts and stats.
- A2.5 CALL-B3, CALL-B4, CALL-B5: the V.90 caller's cleardown with the
  downstream gone ends CLEARDOWN_OURS; our cleardowns are not counted as
  the far end's renegotiation; the V.34 caller's Phase 2 retrain is
  attributed to the right side and kept on failure.
- A2.6 ANS-C2: clamp `max_tx_code` in `answer_v90_cfg`.
(A2 must not edit modem/p34d.c or v92/v92_p34d.c; those belong to A1. If a
fix needs them, stop and note it for the merge.)

### Track B: HST
Worktree `/home/georgica/a2-b`, branch `a2-b`.
- B.1 HST-B1: the holding-back watchdog takes noise or a tone for the far
  carrier.
- B.2 HST-B2: our pending change blocks our granted reversal.
- B.3 HST-B3, HST-B4, HST-B5 (remove the dead guard).
- B.4 Docs: HST-C1..C5 (an HST section in docs/answering.md,
  `V90M_MOD_HST` in its table, limits.md's stale "come later", hst.h
  comments).

### Track C: V.42/MNP, the API contract, build and tools
Worktree `/home/georgica/a2-c`, branch `a2-c`.
- C.1 API-B1, API-B2: Makefile dependencies (rec_orig, rec_hst, bench_hst
  on the API headers and V.42 sources; sim/*.h and test/test.h for the
  dev archive and API tests). Proof: `make -n -W <header>` lists them.
- C.2 MNP-B2: count LN resends on a wrong LNA into N400 (bounded).
  MNP-B3: no T401 count toward N400 while an attention holds our LTs (HST).
- C.3 MNP-B5 + API-B7: NULL data pointers with non-zero lengths return
  V90M_EINVAL; `v90m_ec_tx_busy(NULL)` and the other predicates return
  0/false with NULL; `v90m_ec_get_break` with NULL pointers. Header and
  docs per D8.
- C.4 MNP-B6 (XID response above our proposal: refuse or report, per
  V.42), MNP-B7 (`V42_MAX_N401` compile-time check), R6 and R7 docs, and
  MNP-C1 (document MNP's unbounded-by-design waits).
- C.5 API-B4 (rtp2rec telephone-events), API-B5 (replay report and input
  size), API-B6 (echo_delay doc and bound), API-C1 (R9), API-C2..C9 docs.
- C.6 Test gaps for the public promises: API-T1/T2 (pin every struct the
  header says keeps its size within 0.7; v90m_get_data_end's renegotiation
  stages and stops through the API).

### Track D: CPU, bit-identical (in parallel with Phase 1)
Worktree `/home/georgica/a2-d`, branch `a2-d`.
- D.1 CPU-P1, CPU-P7 (div_s64_u32 shortcut; v34up_scale_in and v90arx
  estimate through it).
- D.2 CPU-P2 (divrcp_rcp).
- D.3 CPU-P3 + CPU-E7 (pcm_encode by segment; inline v90_ucode_linear),
  with the exhaustive 131072-input test committed.
- D.4 CPU-P5 (v92_dsn_qvar), CPU-P6 (divmod3), CPU-E5 if cheap.
- D.5 ANS-P1, ANS-P2, HST-P1, HST-P2, CPU-E6 (small).
- D.6 A `cost-v92a` target (V.92 answering data mode, from the auditor's
  scratch bench).
Each: before/after ARMv5 cost from the cost targets it touches, golden,
bench hashes and replay identical. Bit identity proven by an exhaustive or
large differential test where an expression is replaced.

### Merge (controller)
Merge A1, A2, B, C, D into `audit2` in that order. Run the full x86-64
gates after each merge. A replay or golden change at a merge must be the
union of the tracks' explained changes.

### Phase 2: refactor, byte-identical (after the merge)
Worktree `audit2`. ANS-R1 (one SNR→rate helper), ANS-R2, ANS-R3, ANS-R5;
HST-R1, R2, R3, R5, R6 (R4, the hst_fwd.c split: only if the
implementer judges it clean); MNP-R1, R2, R3, R5, R6, and R4 (split v42.c,
the MNP glue into its own file); CALL-R3, CALL-R4 (CALL-R1/R2 function
splits: only if mechanical); API-R1..R5; CPU-R1, R2, R3. No golden or
replay re-record.

### Phase 3: V.42 fast path and the cost gate
- CPU-P4 + MNP-P1 / CPU-E2: V.42 fast paths with the protocol tested first
  (R13); HST holding no slower than before.
- `make cost-check`: every cost target against a stored
  `test/golden/costs.txt`, with a tolerance (+1 %), using the fast counter
  (`tools/qprof` approach from build/scratch-cpu, if its agreement with
  the official count holds: 156 in 56.7 M). Run per phase, not per commit.

### Phase 4: docs, figures, review, merge
- docs/limits.md and README CPU figures re-measured (all cost targets).
  Bring in the regressions' history (V.42 +39 % in 0.7.0, undetected).
- docs/history/audit-0.8.md: the audit summary, rulings, figures, and the
  0.8.0 list.
- CHANGELOG "Unreleased (0.8.0)" complete.
- A final review by a fresh reviewer over `main..audit2`, then fix rounds.
- Merge `audit2` into main via a PR. CI is checked afterwards. No tag.

## 6. For 0.8.0 proper (not in this audit)

ANS-B2 TONEq robust to the ANSpcm echo; the v90arx DFE runaway; the
blanking threshold tracking the data-mode level; T21.10 beyond the noise
case; the second Su in sim/v92a.c; the jitter gap/slip API; calling-side
echo delay; QC2a during our CRe (V.92 9.2.4.2 "shall"); 9.2.1.2.5/6
recovery; raising renegotiation ceilings back up (ANS "not bit-identical");
API-I1, consolidating the getters for `.so.0.8`; V.44 8192 history
(changes `V90M_EC_MEM_SIZE`); x2's deaf watchdog (owner ruled no watchdog
at 0.6.0; revisit with S-M2's fix).
