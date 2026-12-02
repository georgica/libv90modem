# libv90modem 0.8.0: answering HST started from a V.42 XID (design)

2026-11-26. Status: proposal for the owner. Inputs: `build/hst-recording-report.md`
(the "report"; finding 1 and "Proposed fixes" 5), spec
`docs/superpowers/specs/2026-11-24-hst-mnp-design.md`, V.42 (03/2002) 12.2 and
Table 11c. Clean-room as for 0.7. Every value below is tagged **[REC]** (seen
in the public recording), **[ITU]**, or **[OURS]** (our choice; the owner's
Courier settles it).

## What a real call does, and what we do today

A Courier V.Everything calling a Courier I-Modem: ANSam; CM offering V.22bis
only; V.22bis 2400; ODP/ADP; an LAPM XID exchange in which **both** XIDs carry
a USR "HST" set; the caller sends DM; both carriers stop; 0.93 s of silence;
the answerer starts its forward channel blind with a short training; the
caller's 450 bit/s back channel follows; MNP starts with no LR (the caller's
first frame is LA `05 00 08`) **[REC]**. libv90modem 0.7 answers the same
caller with a 2400 LAPM call: our XID response has no HST set, and a CM
caller never reaches `ANS_HST_WAIT`.

## The HST set in the XID (exact encoding)

The caller's XID command (56 octets before the FCS) **[REC]**:

```
03 AF                      address (command, initiator), XID, P=0
82                         FI general
80 00 13  03 03 8E 89 00   HDLC options (bit 3, single SREJ, requested)
          05 02 07 A0      N401 tx 1952 bits = 244 octets
          06 02 07 A0      N401 rx 244
          07 01 0F  08 01 0F   k 15 both ways
F0 00 0F  00 03 "V42"  01 01 03  02 02 08 00  03 01 20   V.42bis P0 3, P1 2048, P2 32
FF                         user data subfield, no length (runs to the FCS)
          FF 03 48 53 54   PI 0xFF "Manufacturer-ID" (Table 11c), PV "HST"
          C0 02 07 FC      PI 0xC0: flags 0x07, rates 0xFC
          F1 01 06         PI 0xF1: 0x06, meaning unknown
```

The set is a V.42 manufacturer-ID set [ITU]: PI 0xFF with PV "HST" opens it;
the PIs after it (0xC0, 0xF1) belong to it until the next set identifier
(0x40 "V44" or another 0xFF). 0xC0 is the 0.7 MNP 0xC0 parameter: flags bit 0
HST, bit 3 back channel at 300, bits 1-2 unknown; rates bit n = 2400·n bit/s
(0xFC = 4800..16800). The real answerer's response was the same with N401
128 both ways **[REC]**.

**Decisions.**

1. **Parse.** `parse_user` tracks the current set: 0x40 "V44" or 0xFF "HST"
   (exactly 3 octets); 0xC0 (PL 2) and 0xF1 (PL ≥ 1) are read only inside
   the HST set; anything else ignored. Unknown manufacturer IDs stay ignored
   [ITU].
2. **We include our HST set only when** `V90M_OPT_HST_XID` is set, the
   endpoint is linked, the modem connected on V.22bis, the caller's set has
   flags bit 0, and the agreed mask (theirs AND ours) contains the opening
   rate code 4 (9600). Otherwise the response is byte-identical to 0.7.
3. **Our set:** `FF  FF 03 48 53 54  C0 02 <flags> <rates>  F1 01 <theirs>`.
   - flags = theirs AND 0x0F, which echoes bits 1-2 as the real answerer did
     **[OURS]**, and takes bit 3 (300 back) if they asked (0.7's merge rule);
   - rates = theirs AND `offer_rates` (0x7C at the default `max_down_bps`:
     up to 14400; bit 7, 16800, only once the pump has that rate);
   - F1 is echoed **[OURS, REC]**.
4. **No compression set in an HST-bearing response [OURS].** Whether a
   Courier runs V.42bis over MNP-HST is unknown. If we leave the V.42bis and
   V.44 sets out, both ends have agreed "no compression", whichever link
   follows. *Cost:* a caller that stays in LAPM gets 2400 with no V.42bis.
5. **Commit on the caller's DM** (`01 0F` or `01 1F`): a response, after our
   HST-bearing XID response has gone, before any SABME, within 3 s. A backup
   trigger: the caller's V.22bis carrier drops in that same window (in case
   the DM is lost). A SABME instead means the caller stays in LAPM: we carry
   on as 0.7. The DM is the point of no return.

## The switch

| step | ours | source |
|---|---|---|
| on commit | finish the octet in hand, stop the V.22bis transmitter (≤ 100 ms after the DM's closing flag; the real one took ~90) | REC |
| silence | 935 ms from our carrier off (`HST_XID_GAP_MS`), counted on our clock; the caller's carrier loss is expected and is not a failure | REC |
| forward | AB 72, CD 8, the 4 symbols A C C B, TRN 189 (scrambled ones, GPC, V.32 Table 4, the scrambler running on from AB/CD), then data at 9600 (code 4) | REC; needs report fix 4 |
| back receiver | only the agreed lane (450 unless flags bit 3) armed at our first AB symbol; the caller's carrier is expected 50-300 ms later, 110-120 ms of scrambled ones, then scrambled flags | REC; needs report fix 2 |
| no back carrier | 3 s after our AB: `V90M_END_HST_FAILED` (there is no V.22bis left to fall back to) | OURS |
| no retrain after agreement | the rates are agreed by the XID; we stay at 9600 until the caller's LN 0x3R | REC |

The HST detector (`hst_det`) and `ANS_HST_WAIT` are not used: we already
know it is HST. Events: at commit `V90M_EV_DATA_STOPPED` (`retraining` 1,
`modulation` still V.22bis); once our training is out and the back receiver
is locked, `V90M_EV_RATES` (HST, tx 9600, rx 450 or 300), then
`V90M_EV_DATA_MOVING`. `connected` stays 1, so the event order stays legal.
The modem runs the HST engine in `u.hst`, which is free on a V.22bis call.

**MNP after the switch** (no LR; the parameters come from the XID):

- LAPM is never established (no SABME or UA), so nothing is torn down. The
  endpoint copies the XID's HST result out of `v42lapm_t` and starts `mnp_t`
  in the same union through a new entry `mnp_start_xid()`, straight into
  `MNP_S_CONNECTED`.
- Framing mode 3, FCS-16 (the XID had no 32-bit FCS). The streamlined layout
  in both directions (the frames seen are `05 N(R) N(k)` and
  `06 N(SA) code`) **[REC]**.
- `seq_init`: V(S) = V(R) = 1, V(SA) = V(RA) = 1, k = 8, credit 8 **[REC:
  the caller's LA credit; LTs 1-2 were acknowledged first]**.
- N401: we send at most `mnp.n401` (64, decision 23); we accept LTs up to
  256 (the buffer we already have) **[OURS]**. The XID's 244 and 128 are
  LAPM values.
- Our first frame after the training: LA N(R) 0, N(k) 8, as the caller does;
  then LTs. The caller's first frame confirms the link. Nothing from it by
  the end of our training plus 5 s: `NO_EC`, as on the 0.7 path.
- The mailbox: the endpoint writes `agreed`, `agreed_rates` and `back300` at
  commit, plus a new `xid_commit`. The pump acts on it and never asks for
  the post-LA retrain on this path.
- An LN with an unchanged N(SA) and a new code is a new attention (report
  fix 1): a prerequisite, because the real caller sends 0x35, 0x36 and 0x37
  all with N(SA) 1.

## Approaches

**A. Endpoint-led, through the mailbox (recommended).** LAPM parses and
answers the XID, sees the DM and writes `xid_commit`. The answerer's V.22bis
data phase polls the mailbox and carries out the switch. The endpoint
replaces LAPM with MNP in place. *For:* one parser; the decision sits where
the frames are; it reuses 0.7's link, mailbox and HST engine; the host
changes nothing beyond one option bit. *Against:* the link must now span a
V.22bis call, through a new link state; the endpoint gets a second way into
MNP.

**B. Modem-led.** The answerer watches its own V.22bis bits for the XID and
the DM with a small HDLC parser and switches by itself; the endpoint learns
of it from the link state and restarts as MNP. *For:* the switch timing is
entirely in the modem. *Against:* the XID response must still carry our set,
so the endpoint changes anyway. It means two HDLC parsers on one stream, and
the modem can disagree with the endpoint (one CRC fails, the other passes).

**C. Host-led.** A new `v90m_hst_switch(m, params)` API, plus an endpoint
event "HST XID agreed". nsdiald calls the switch and restarts the endpoint
as MNP. *For:* the library pieces stay small and separate. *Against:* the
spec turned this down for 0.7 (decision 8: the protocol coupling would sit
in nsdiald); a timing-critical step (≤ 100 ms to commit) runs in the host;
it adds the most public API; every host has to get it right.

**Recommendation: A.**

## API and ABI

- `V90M_OPT_HST_XID 0x80000u`: an option bit in `.modulations`, off by
  default, answering only, and meaningful only with `V90M_MOD_HST` and a
  linked endpoint (otherwise it changes nothing, like `V90M_OPT_K56_V1`).
  Internally it is `ANS_MODE_HST_XID 0x8000000u` in the `modes` word, so
  `answer_t` does not grow.
- **Both paths coexist.** A caller with no CM and no AA still meets
  `ANS_HST_WAIT` (0.7, unchanged); if nothing is heard and V.22bis follows,
  the XID path is open to it too. A CM caller whose modes reach V.22bis gets
  the XID path. V.32bis and V.34 calls never offer the set in 0.8.
- `hst_link.h`: `HST_LINK_XID` is appended to the enum. It is reported from
  V.22bis `CONNECTED`, when the option is set and the link exists, with the
  mailbox (zeroed there: that is the start of the call for the mailbox's
  rule). With it the endpoint behaves as an unlinked one (T400, ODP,
  LAPM) and may offer the set. At commit, `ON` follows.
- `v90m_ec_link_hst` is unchanged: the same call serves both paths.
- Additive diagnostics: `v90m_ec_get_hst_info(e, &info)` with `via` (0 none,
  1 LR, 2 XID), the caller's flags, rates and F1, ours, and the commit
  trigger (DM or carrier loss). No status struct changes size;
  `v90m_ec_mem_size()` is re-pinned if `v42lapm_t` grows.
- **Anti-goal:** with the bit off, every golden file, bench hash and the
  replay proof stay byte-identical to 0.7.x. With it on, so does every call
  whose caller's XID has no HST set.

## Tests

1. **`sim/hstxid`, a simulated caller written from the report** (start-up
   order, frames and timing; its signals come from the existing `sim/`
   peers, not from `modem/`). It sends the 56-octet XID above, checks our
   set, sends DM, drops carrier, then starts its back channel either on a
   timer of 969 ms from its own carrier off or on hearing our AB (both
   variants). Then: ~115 ms of ones, flags, LA `05 00 08`, LN 0x35/0x36/0x37
   all with N(SA) 1, and an idle LA every 1.85 s.

   Variants:
   - no HST set: the 0.7 bytes;
   - SABME after our set: LAPM;
   - the DM lost: the carrier trigger;
   - no back channel: `HST_FAILED` within bound;
   - flags bit 3: the 300 lane;
   - no rate in common: no set offered;
   - a 0x37 request: refused at the cap.
2. **Replay of the public recording** (`build/tmp/rec/hst-call.rec`, local
   only; its hash in `hst-facts.md`).

   Acceptance:
   - our XID response carries the HST set;
   - commit at the DM (5.815 s in replay time);
   - our carrier is off within 100 ms;
   - the forward channel starts 935 ± 10 ms later, with 72/8/4/189 symbols;
   - the back receiver locks on the recorded back channel before 7.3 s;
   - the endpoint takes LA `05 00 08`, and acts on LN 0x35 and 0x36 with
     N(SA) 1 (0x37 refused).

   From the switch on this is open-loop on our transmit side, and is valid
   on the receive side.
3. **BinModem unaffected:** the BinModem runs (the no-V.8 path) and their
   hashes are unchanged, with the bit off and with it on.
4. **Live:** the owner's Courier V.Everything into a local nsdiald test
   build. Record only up to MNP link up (the first LA), per the privacy rule;
   data-mode behaviour comes from status fields and `v90m_ec_get_hst_info`.

Prerequisites from the report (0.7.3): fix 1 (LN N(SA)), fix 2 (back
detector gain and first lock), fix 4 (the observed training; TRN scrambler
continuity).

## Unknowns the owner's Courier settles

1. Does it put the HST set in its XID when calling us (ANSam, CM with V.22
   only)? Which settings make it do so (`&B`, `B0`/`B1`, S-registers)? Does
   it still offer V.32bis in CM, and if so, does it ever reach V.22bis?
2. Flags bits 1 and 2, and F1 = 0x06: what are they? Does it accept a
   response with flags 0x01 (not echoed) or a different F1?
3. Does it switch when our response has no V.42bis set? Does it compress
   (V.42bis or MNP 5) over MNP-HST when compression was agreed in the XID?
4. Rates 0x7C (no 16800): does it accept them, and does it then stop at
   0x36?
5. Does it start its back channel on hearing our AB, or on a timer? How
   much does our gap (try 700-1200 ms) and our carrier-off delay after DM
   matter?
6. The N401 it sends on MNP-HST (64, 128, 244?), and the longest it
   accepts: can we raise ours from 64?
7. Does it accept our LA and LTs before its first LA? Does it ever send an
   LR on this path?
8. Does its receiver need the TRN scrambler to continue, the four A C C B
   symbols, and the short training? Which opening rate does it expect
   (9600)?
9. Is our 0x3R switch by marks (60-220 ms after the LN in the recording)
   heard correctly by its receiver? How does it treat our refusal of 0x37?
10. Does it ever reverse the channels on this path? At what backlog?
11. Does it still switch if V.22bis fell back to 1200?
