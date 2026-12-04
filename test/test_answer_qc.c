/* V.92 Quick Connect on the answering side: short Phase 1 (9.2.4.1,
 * 9.2.4.3) in the answering modem (modem/answer, ANS_QC: modem/qcd), at its
 * G.711 interface, against the simulated QC caller (sim/v92call with cfg.qc:
 * QC1a ahead of its CM, then sim/qca's QCA1d reader and its own QTS and
 * ANSpcm checks, TONEq, Phase 2), PRBS data both ways:
 *   - qc_full: QCA1d (P 1, LM 10: -15 dBm0, the default since 0.9.0),
 *     75 ms of silence, QTS and QTS\,
 *     ANSpcm until TONEq, 75 ms, Phase 2 (INFO0d with bit 26, as in every
 *     call through short Phase 1; the caller does not ask: full), V.92
 *     data; the 6-symbol
 *     data frame grid from QTS's first symbol (8.3.6) and V.42's ODP/ADP
 *     bypassed by the two P bits (9.2.5);
 *   - lapm_off (P 0), v90_choice (V.34 upstream: V.90's Phase 3 on the
 *     grid), retrain (the grid kept), alaw;
 *   - Review Focus 2: no TONEq, a caller deaf to QCA1d (its CM's 980 Hz
 *     marks are not TONEq), TONEq late (1.90 s: taken) and too late (2.10
 *     s): ANSam again 2 s after QCA1d, V.8, V.92 data;
 *   - ANS-B2: TONEq under the echo of our ANSpcm at 0.7 and 1.0 (it was
 *     missed there before 0.8.0): taken, V.92 data;
 *   - v92_off and ANS_MODE_NO_QC: the QC1a heard, not taken, JM;
 *   - k56_clears_qc: an agreed K56flex client is never offered QC;
 *   - short Phase 2 (9.4.1): Table 18 with DIL N = 0 (and sooner to data
 *     than qc_full), Table 19 on its own carrier (bit 33: high, low; at
 *     3200 and 3000), A-law;
 *   - Review Focus 3, the stale caller: its PCM upstream start-up fails
 *     once (PCM upstream kept, V.92 data) or twice (taken away, V.90);
 *     once after a QC fallback (taken away, V.90, as 0.7.3);
 *     no Tone A reversal (9.4.1.2.2: the full Phase 2);
 *   - plain_v92: no QC1a, INFO0a bit 27: no bit 26, the run unchanged;
 *   - Review Focus 4, K56flex offered (V.8bis first, mu-law), QC after it
 *     (9.2.4.1): k56_no_crd (the caller ignores CRe: ANSam begins on the
 *     same sample as for that caller without QC1a; then QC, V.92 data);
 *     k56_ms_v8 (its MS leaves the modulation to V.8, BinModem's +A8E
 *     21 89 80 80 81 c2 and the revision-1 11 89 ...: ACK(1) received,
 *     ANS_K56_MS_V8, ANSam, QC, V.92 data); k56_agreed (SM56's MS, then
 *     QC1a and CM: K56flex agreed, QC not offered, the QC1a heard and
 *     ignored, the CM's JM);
 *   - V.92 9.2.4.2 (0.8.0 F9): qc2a_after_cre (QC2a answers our CRe: QCA2d,
 *     short Phase 1, V.92 data), qc2a_k56_both (with an NS block after its
 *     identification field: still QC), qc2a_no_qc (Quick Connect off: V.8),
 *     qc2a_then_qc1a (no TONEq after QCA2d: ANSam, then its QC1a and CM get
 *     Quick Connect, 9.2.4.3 and 9.2.4.1), qc2a_onhold (WXYZ 1111: not
 *     taken), qc2a_echo_6 / _10 (under the echo of our CRe: recorded).
 * Times are samples at our port (our tick index); the caller's (C.*_at)
 * are its own, 2 later for what we send (PORT). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../modem/answer.h"
#include "../modem/qc.h"
#include "../modem/qcd.h"
#include "../v90/v90_pcm.h"
#include "../sim/v92call.h"
#include "../sim/k56call.h"
#include "../sim/g711.h"

/* x^7 + x^6 + 1 sent; the receiver predicts each bit from the seven before */
typedef struct { unsigned tx, rx; long n, bad; } prbs_t;
static int p_get(void *u)
{
    prbs_t *p = (prbs_t *)u;
    int b = ((p->tx >> 6) ^ (p->tx >> 5)) & 1;
    p->tx = ((p->tx << 1) | (unsigned)b) & 127;
    return b;
}
static void p_put(void *u, int bit)
{
    prbs_t *p = (prbs_t *)u;
    int want = ((p->rx >> 6) ^ (p->rx >> 5)) & 1;
    if (p->n >= 7 && want != (bit & 1)) p->bad++;
    p->rx = ((p->rx << 1) | (unsigned)(bit & 1)) & 127;
    p->n++;
}

#define BASE (ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21)
#define V92  (BASE | ANS_MODE_V92)
#define RECN (40 * 8000)
#define PORT 2              /* our octet of tick i is the caller's sample i + 2 */
#define ALLF (V8A_QC_HEARD | V8A_QC_ACCEPTED | V8A_QC_TONEQ | V8A_QC_GRID | V8A_QC_BYPASS)
#ifdef TEST_SHORT
#define DATA_S 1
#else
#define DATA_S 3
#endif

static answer_t A; static v92call_t C; static prbs_t UA, UC;
static uint8_t atx;
static long now;
static uint8_t rec[RECN];   /* what we sent, by tick */

typedef struct {
    unsigned modes; int alaw;
    int lapm, pcm_up, deaf, no_toneq, toneq_delay_ms;
    int no_qc;                      /* the caller sends no QC1a */
    double echo;                    /* the hybrid's echo (linear gain; 0: 0.1) */
    int short_p2, t19, sr, hi;      /* INFO0a bit 27; Table 19's INFO1a, its bits 34:36, 33 */
    int dil_n, mute_pcm, no_rev;    /* the caller's DIL-segments; faults */
    const uint8_t *bis; int nbis;   /* its V.8bis MS (sent on our CRe); NULL: CRe ignored */
    const uint8_t *qc2a; int nqc2a; /* its QC2a after our CRe's first 50 ms (needs bis) */
    int qc2a_no_tq;                 /* no TONEq after QCA2d (then QC1a and CM, unless no_qc) */
    int level_db10;                 /* ours: answer_cfg.qc_level_db10 (0 the default) */
    int lm;                         /* the LM it must come to (scen: 2, the default's) */
} qscen;
static int want_lm;

/* what the run saw, by tick (-1 not seen) */
static struct {
    long pre_end;           /* the caller's QC1a (its prefix) fully sent */
    long hand;              /* V.8 handed over to ANS_QC */
    long qca_last;          /* QCA1d's last sample */
    long qts;               /* QTS's first */
    long back;              /* ANS_QC gave up: ANSam from the next tick */
    long toneq;             /* ANS_QC took TONEq */
    long conn;              /* the first tick with connected */
    int  odp_at_back;       /* answer_odp_bypass on the tick of the fallback */
    long v8;                /* V.8bis over: ANS_V8 from the next tick */
    long ansam;             /* after it, the first tick that is not silence */
} W;

static void scen(qscen *s, unsigned modes)
{
    memset(s, 0, sizeof *s);
    s->modes = modes; s->lapm = 1; s->pcm_up = 1; s->lm = 2;
}

static void start(const qscen *s)
{
    answer_cfg ac; v92call_cfg cc;
    memset(&UA, 0, sizeof UA); memset(&UC, 0, sizeof UC); UA.tx = 1; UC.tx = 77;
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = s->modes; ac.getbit = p_get; ac.putbit = p_put; ac.user = &UA;
    ac.qc_level_db10 = (int16_t)s->level_db10; want_lm = s->lm;
    answer_init(&A, &ac);
    if (s->alaw) { p2d_cfg pc = A.p2cfg; pc.alaw = 1; answer_v90_cfg(&A, &pc); }
    answer_v90_line(&A, -1, 0, 0);
    memset(&cc, 0, sizeof cc);
    cc.alaw = s->alaw; cc.v92 = 1; cc.pcm_up = s->pcm_up;
    cc.lapm = s->lapm; cc.qc_lapm = s->lapm;        /* one P for the call (F5) */
    cc.qc = !s->no_qc; cc.qc_wxyz = 5; cc.short_p2 = s->short_p2;
    cc.short_t19 = s->t19; cc.short_sr = s->sr; cc.short_hi = s->hi; cc.short_no_rev = s->no_rev;
    cc.dil_n = s->dil_n; cc.mute_pcm = s->mute_pcm;
    cc.qc_deaf = s->deaf; cc.qc_no_toneq = s->no_toneq; cc.toneq_delay_ms = s->toneq_delay_ms;
    cc.echo_gain = s->echo > 0 ? s->echo : 0.1; cc.echo_delay = 21;
    cc.v8bis_ms = s->bis; cc.v8bis_ms_len = s->nbis;
    cc.v8bis_qc2a = s->qc2a; cc.v8bis_qc2a_len = s->nqc2a;
    cc.qc2a_no_toneq = s->qc2a_no_tq;
    cc.getbit = p_get; cc.putbit = p_put; cc.user = &UC;
    v92call_init(&C, &cc);
    atx = v90_pcm_octet(s->alaw, 0, 1); now = 0;
    memset(&W, 0xff, sizeof W);
}

static void run(long samples)
{
    while (samples-- > 0) {
        ans_phase was = A.phase;
        int before = C.v8.ppos;
        uint8_t from_c = v92call_tick(&C, atx);
        if (before < C.v8.npre && C.v8.ppos == C.v8.npre && W.pre_end < 0) W.pre_end = now;
        atx = answer_tick_pcm(&A, from_c);
        if (now < RECN) rec[now] = atx;
        if (A.phase == ANS_QC && was != ANS_QC) W.hand = now;
        if (A.phase == ANS_QC || was == ANS_QC) {
            if (A.u.qc.state != QCD_QCA && W.qca_last < 0) W.qca_last = now;
            if (A.u.qc.qts_first) W.qts = now;
        }
        if (was == ANS_QC && A.phase == ANS_V8) { W.back = now; W.odp_at_back = answer_odp_bypass(&A); }
        if (was == ANS_QC && A.phase == ANS_P2) W.toneq = now;
        if (A.connected && W.conn < 0) W.conn = now;
        if (was == ANS_V8BIS && A.phase == ANS_V8) W.v8 = now;
        if (W.v8 >= 0 && W.v8 < now && W.ansam < 0 && atx != v90_pcm_octet(0, 0, 1)) W.ansam = now;
        now++;
    }
}

static int moving(void)
{
    if (!A.connected || A.retraining || !v92call_data(&C)) return 0;
    if (A.phase == ANS_V92) return A.u.v92.state == V92D_DATA;
    return A.phase == ANS_V90 && A.p34.state == P34_DATA;
}

static int to_data(int max_ms)
{
    long end = now + 8L * max_ms;
    while (now < end) {
        run(8);
        if (moving()) return 1;
        if (A.phase == ANS_FAILED || C.stage == VCL_FAILED || C.hung) return 0;
    }
    return 0;
}

static void data_ok(const char *what, int mod)
{
    run(400);
    UA.n = UA.bad = UC.n = UC.bad = 0;
    run(8000L * DATA_S);
    CHECK_EQ_I(A.connected, 1); CHECK_EQ_I(A.retraining, 0);
    CHECK_EQ_I(A.modulation, mod);
    CHECK(UA.n > (DATA_S - 1) * (long)A.rx_bitrate + A.rx_bitrate / 2);
    CHECK(UC.n > (DATA_S - 1) * (long)A.bitrate + A.bitrate / 2);
    CHECK_EQ_I(UA.bad, 0); CHECK_EQ_I(UC.bad, 0);
    printf("  %-30s %s: %d bit/s down, %d bit/s up; %ld / %ld bits, %ld / %ld bad\n",
           what, mod == ANS_MOD_V92 ? "V.92" : "V.90", A.bitrate, A.rx_bitrate, UC.n, UA.n, UC.bad, UA.bad);
}

static int tq_ms(void) { return A.v8.qc.tq_lo | A.v8.qc.tq_hi << 8; }

/* the grid: Sd of each Phase 3 on an interval 0 of QTS's */
static void grid_ok(int n)
{
    int i;
    CHECK_EQ_I(C.n_sd, n);
    for (i = 0; i < n && i < 4; i++) {
        CHECK(C.sd_at[i] > C.qts_at);
        CHECK_EQ_I((C.sd_at[i] - C.qts_at) % 6, 0);
    }
}

/* ANSpcm's level as sent (rec, from QTS\'s end, whole 301-codeword periods),
 * in 0.1 dBm0: a full-scale sine is 3.14 dBm0 (A-law), 3.17 (mu-law) */
static double anspcm_db10(int alaw)
{
    double full = v90_ucode_linear(alaw, 127), p = 0;
    long k, from = W.qts + 816, n = C.anspcm_n / 301 * 301;
    if (W.qts < 0 || n < 301 || from + n > RECN) return 0;
    for (k = from; k < from + n; k++) { double v = v90_octet_linear(alaw, rec[k]); p += v * v; }
    return 10 * (10 * log10(2 * p / (double)n / (full * full)) + (alaw ? 3.14 : 3.17));
}

/* short Phase 1 as it went: QCA1d after QC1a, its 600 samples of silence,
 * QTS and ANSpcm the caller's own, TONEq, 75 ms, INFO0d */
static void phase1_ok(const char *what, int alaw, int lapm)
{
    uint8_t sil = v90_pcm_octet(alaw, 0, 1);
    long k, quiet = 0;
    CHECK(W.pre_end > 0 && W.hand > W.pre_end);
    CHECK(W.hand + 1 - W.pre_end <= 250);
    if (want_lm == 1) CHECK_EQ_I(C.qca1d, lapm ? 0x87 : 0x83);
    if (want_lm == 2) CHECK_EQ_I(C.qca1d, lapm ? 0x47 : 0x43);
    CHECK_EQ_I(C.qca1d, qca1d_octet(want_lm, lapm));
    CHECK_EQ_I((A.v8.qc.aux >> V8A_QCX_LM_SHIFT) & 3, want_lm);
    /* what went out, within 0.2 dB of the level LM names */
    CHECK(fabs(anspcm_db10(alaw) - qc_lm_db10(want_lm)) <= 2);
    CHECK(W.qca_last > W.hand && W.qts > W.qca_last);
    CHECK_EQ_I(W.qts - W.qca_last - 1, 600);
    for (k = W.qca_last + 1; k < W.qts; k++) quiet += rec[k] == sil;
    CHECK_EQ_I(quiet, 600);
    CHECK_EQ_I(C.qts_at, W.qts + PORT);
    CHECK_EQ_I(C.qts_ok, 1); CHECK_EQ_I(C.anspcm_ok, 1);
    CHECK(C.toneq_off > 0 && C.info0d_at > C.toneq_off);
    CHECK(C.info0d_at - C.toneq_off >= 560 && C.info0d_at - C.toneq_off <= 640);
    CHECK_EQ_I(C.d_v92, 1);
    CHECK(tq_ms() > 0 && tq_ms() <= 2000);
    CHECK_EQ_I(C.qc_fallbacks, 0);
    printf("  %-30s QCA1d 0x%02X %ld samples after QC1a, 600 silent, QTS at %.3f s, %ld ANSpcm codewords, "
           "TONEq at %d ms, INFO0d %ld samples after ANSpcm\n",
           what, C.qca1d, W.hand + 1 - W.pre_end, W.qts / 8000.0, C.anspcm_n, tq_ms(), C.info0d_at - C.toneq_off);
}

static long full_conn = -1;     /* qc_full's time to connected */

static void qc_full(int alaw)
{
    qscen s;
    const char *name = alaw ? "alaw" : "qc_full";
    printf("%s\n", name);
    scen(&s, V92); s.alaw = alaw;
    start(&s);
    CHECK(A.v8.qc.aux & V8A_QCX_OFFER);
    CHECK_EQ_I(to_data(30000), 1);
    phase1_ok(name, alaw, 1);
    CHECK_EQ_I(A.v8.qc.flags, ALLF);
    CHECK_EQ_I((A.v8.qc.aux >> V8A_QCX_LM_SHIFT) & 3, QC_LM_DEFAULT);
    CHECK_EQ_I(A.v8.selected, V8_SEL_V90); CHECK_EQ_I(A.used_v8, 1);
    CHECK_EQ_I(A.phase, ANS_V92); CHECK_EQ_I(A.modulation, ANS_MOD_V92);
    CHECK_EQ_I(answer_odp_bypass(&A), 1);
    CHECK_EQ_I(answer_hst_decided(&A), 1);
    /* INFO0d is built before INFO0a is heard: bit 26 in every call through
     * short Phase 1; a caller that does not ask has the full Phase 2 */
    CHECK_EQ_I(C.d_short, 1);
    CHECK_EQ_I(A.v8.qc.flags & (V8A_QC_SHORT | V8A_QC_SHORT_FULL), 0);
    CHECK_EQ_I(A.p2.v92 & (P2D_V92_SHORT_RAN | P2D_V92_SHORT_FULL), 0);
    if (!alaw) full_conn = W.conn;
    printf("  %-30s INFO0d bit 26 %d, full Phase 2; connected %.3f s after answering\n", name, C.d_short, W.conn / 8000.0);
    grid_ok(1);
    data_ok(name, ANS_MOD_V92);
}

/* 0.9.0, answer_cfg.qc_level_db10: the ANSpcm level asked for, in QCA1d and
 * on the line; the Phase 2 power and INFO0d's maximum as without it; a level
 * above that maximum (code 23: -12 dBm0) comes to the next lower one; after
 * V.8bis's QC2a too (qc2a_level) */
static void qc_level(const char *name, int alaw, int short_p2, int level_db10, int lm)
{
    qscen s;
    printf("%s\n", name);
    scen(&s, V92); s.alaw = alaw; s.level_db10 = level_db10; s.lm = lm;
    if (short_p2) { s.short_p2 = 1; s.t19 = 1; s.sr = 4; s.hi = 1; s.pcm_up = 0; }
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    phase1_ok(name, alaw, 1);
    CHECK_EQ_I(A.v8.qc.flags, short_p2 ? ALLF | V8A_QC_SHORT : ALLF);
    CHECK_EQ_I(A.p2cfg.tx_dbm0, -12); CHECK_EQ_I(A.p2cfg.max_tx_code, 23);
    CHECK_EQ_I(A.retrains, 0);
    printf("  %-30s asked %d, sent %.1f (0.1 dBm0)\n", name, level_db10, anspcm_db10(alaw));
    data_ok(name, short_p2 ? ANS_MOD_V90 : ANS_MOD_V92);
}

static void lapm_off(void)
{
    qscen s;
    printf("lapm_off\n");
    scen(&s, V92); s.lapm = 0;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    phase1_ok("lapm_off", 0, 0);
    CHECK_EQ_I(A.v8.qc.flags, ALLF & ~V8A_QC_BYPASS);
    CHECK_EQ_I(answer_odp_bypass(&A), 0);
    grid_ok(1);
    data_ok("lapm_off", ANS_MOD_V92);
}

static void v90_choice(void)
{
    qscen s;
    printf("v90_choice\n");
    scen(&s, V92); s.pcm_up = 0;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    phase1_ok("v90_choice", 0, 1);
    CHECK_EQ_I(A.phase, ANS_V90);
    CHECK_EQ_I(C.v90_starts, 1); CHECK_EQ_I(C.pcm_starts, 0);
    grid_ok(1);
    data_ok("v90_choice", ANS_MOD_V90);
}

static void retrain(void)
{
    qscen s;
    printf("retrain\n");
    scen(&s, V92);
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    data_ok("before the caller's retrain", ANS_MOD_V92);
    v92call_retrain(&C);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(A.retrains, 1);
    CHECK(A.v8.qc.flags & V8A_QC_GRID);
    grid_ok(2);
    printf("  Sd of both Phase 3s %ld and %ld samples after QTS (both multiples of 6)\n",
           C.sd_at[0] - C.qts_at, C.sd_at[1] - C.qts_at);
    data_ok("after it", ANS_MOD_V92);
}

/* Review Focus 2: ANSam again 2 s after QCA1d, then V.8 and data */
static void fallback(const char *name, int deaf, int no_toneq, int delay_ms)
{
    qscen s;
    printf("%s\n", name);
    scen(&s, V92); s.deaf = deaf; s.no_toneq = no_toneq; s.toneq_delay_ms = delay_ms;
    start(&s);
    CHECK_EQ_I(to_data(40000), 1);
    CHECK(W.qca_last > 0);
    CHECK_EQ_I(W.back + 1 - (W.qca_last + 1), 16000);
    CHECK_EQ_I(W.toneq, -1);
    CHECK(A.v8.qc.flags & V8A_QC_FALLBACK);
    CHECK(A.v8.qc.flags & V8A_QC_ACCEPTED);
    CHECK_EQ_I(A.v8.qc.flags & V8A_QC_GRID, 0);
    CHECK_EQ_I(A.v8.qc.aux & V8A_QCX_OFFER, 0);
    CHECK_EQ_I(W.odp_at_back, 0);               /* the P bits' bypass is gone with QC */
    if (deaf) CHECK_EQ_I(A.v8.qc.flags & V8A_QC_TONEQ, 0);
    CHECK_EQ_I(A.v8.result, V8A_RES_OK);        /* JM to its CM */
    CHECK_EQ_I(C.qc_fallbacks, deaf ? 0 : 1);
    CHECK_EQ_I(A.v8.selected, V8_SEL_V90);
    CHECK_EQ_I(answer_hst_decided(&A), 1);
    /* V.8's own: both LAPM, V.92 at both ends (9.3.1/V.92), as 0.7.3 */
    CHECK_EQ_I(answer_odp_bypass(&A), 1);
    printf("  ANSam again %ld samples after QCA1d's end; JM, Phase 2; flags 0x%02X\n",
           W.back + 1 - (W.qca_last + 1), A.v8.qc.flags);
    data_ok(name, ANS_MOD_V92);
}

static void late_toneq(void)
{
    qscen s;
    printf("late_toneq\n");
    /* ANSpcm starts 1416 samples after QCA1d's end at our port */
    scen(&s, V92); s.toneq_delay_ms = 1900 - 1416 / 8;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK(W.toneq > W.qca_last + 16000);       /* taken past the 2 s: a run begun before it */
    CHECK_EQ_I(W.back, -1);
    CHECK_EQ_I(A.v8.qc.flags, ALLF);
    CHECK(tq_ms() >= 1895 && tq_ms() <= 1915);
    printf("  TONEq's run from %d ms after QCA1d, taken %ld samples after QCA1d's end\n",
           tq_ms(), W.toneq - W.qca_last);
    grid_ok(1);
    data_ok("late_toneq", ANS_MOD_V92);
}

/* not taken: the QC1a heard, the CM's JM */
/* ANS-B2 (audit R8): TONEq under the hybrid's echo of our ANSpcm at a
 * linear gain of 0.7 (3 dB down) and 1.0, which hid it before 0.8.0 (the
 * call fell back to V.8): taken in short Phase 1, no fallback, V.92 data */
static void toneq_echo(const char *name, double echo)
{
    qscen s;
    printf("%s\n", name);
    scen(&s, V92); s.echo = echo;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(W.back, -1);
    CHECK(W.toneq > W.qca_last);
    CHECK_EQ_I(C.qc_fallbacks, 0);
    CHECK(tq_ms() > 0 && tq_ms() <= 2000);
    printf("  %-30s echo %.1f: TONEq at %d ms, taken %ld samples after QCA1d\n", name, echo, tq_ms(), W.toneq - W.qca_last);
    data_ok(name, ANS_MOD_V92);
}

static void not_taken(const char *name, unsigned modes, int mod)
{
    qscen s;
    printf("%s\n", name);
    scen(&s, modes);
    start(&s);
    CHECK_EQ_I(A.v8.qc.aux & V8A_QCX_OFFER, 0);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(W.hand, -1);
    CHECK(A.v8.qc.flags & V8A_QC_HEARD);
    CHECK_EQ_I(A.v8.qc.flags & ~V8A_QC_HEARD, 0);
    CHECK_EQ_I(A.v8.qc.oct, 0xA4);
    CHECK_EQ_I(A.v8.result, V8A_RES_OK);
    CHECK_EQ_I(C.qca1d, 0);
    CHECK_EQ_I(C.qts_at, -1);
    data_ok(name, mod);
}

/* K56flex agreed: QC is not offered in the call (an agreed client is not a
 * V.92 caller); not agreed (no V.8bis answer): still offered */
static void k56_clears_qc(void)
{
    static k56call_t K;
    int v8bis;
    printf("k56_clears_qc\n");
    for (v8bis = 0; v8bis < 2; v8bis++) {
        answer_cfg ac; k56call_cfg kc;
        uint8_t arx = 0xff;
        long n;
        int offered0;
        memset(&ac, 0, sizeof ac);
        ac.level = 3000; ac.modes = V92 | ANS_MODE_K56; ac.getbit = p_get; ac.putbit = p_put; ac.user = &UA;
        answer_init(&A, &ac);
        offered0 = (A.v8.qc.aux & V8A_QCX_OFFER) != 0;
        k56call_default(&kc, 3000);
        kc.v8bis = v8bis ? K56C_V8BIS_NONE : K56C_V8BIS_FULL;
        kc.getbit = p_get; kc.putbit = p_put; kc.user = &UC;
        k56call_init(&K, &kc);
        for (n = 0; n < 8000L * 10 && A.phase == ANS_V8BIS; n++)
            arx = linear_to_ulaw(k56call_tick(&K, answer_tick_pcm(&A, arx)) / 2);
        CHECK_EQ_I(offered0, 1);
        CHECK_EQ_I(A.phase, ANS_V8);
        CHECK_EQ_I(ANS_K56_AGREED_OF(&A), !v8bis);
        CHECK_EQ_I((A.v8.qc.aux & V8A_QCX_OFFER) != 0, v8bis);
        printf("  K56flex %s: QC %s\n", v8bis ? "not agreed (no V.8bis answer)" : "agreed (SM56's MS)",
               (A.v8.qc.aux & V8A_QCX_OFFER) ? "still offered" : "no longer offered");
    }
}

/* short Phase 2 (9.4.1) after short Phase 1: Table 18 (PCM upstream) or
 * Table 19 (V.34 upstream, its carrier INFO1a's bit 33: there is no INFO1d) */
static void short_p2(const char *name, int alaw, int t19, int sr, int hi)
{
    qscen s;
    printf("%s\n", name);
    scen(&s, V92); s.alaw = alaw; s.short_p2 = 1; s.dil_n = 0;
    s.t19 = t19; s.sr = sr; s.hi = hi;
    if (t19) s.pcm_up = 0;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    phase1_ok(name, alaw, 1);
    CHECK_EQ_I(C.d_short, 1);
    CHECK_EQ_I(A.v8.qc.flags, ALLF | V8A_QC_SHORT);
    CHECK(A.p2.v92 & P2D_V92_SHORT_RAN);
    CHECK_EQ_I(A.p2.v92 & P2D_V92_SHORT_FULL, 0);
    CHECK_EQ_I(C.phase2s, 1); CHECK_EQ_I(A.retrains, 0);
    grid_ok(1);
    if (t19) {
        CHECK_EQ_I(A.phase, ANS_V90); CHECK_EQ_I(A.p2.mode, P2D_MODE_V90);
        CHECK_EQ_I(A.p34.cfg.sym_rate, sr == 3 ? 3000 : 3200);
        CHECK_EQ_I(A.p34.cfg.car_num, sr == 3 ? (hi ? 2 : 3) : (hi ? 3 : 4));
        CHECK_EQ_I(A.p34.cfg.car_den, sr == 3 ? (hi ? 3 : 5) : (hi ? 5 : 7));
        printf("  %-30s Table 19: %d symbols/s, carrier %d/%d of it\n", name, A.p34.cfg.sym_rate, A.p34.cfg.car_num, A.p34.cfg.car_den);
    } else {
        CHECK_EQ_I(A.phase, ANS_V92); CHECK_EQ_I(A.p2.mode, P2D_MODE_V92);
    }
    printf("  %-30s INFO0d bit 26 %d, short Phase 2; connected %.3f s after answering\n", name, C.d_short, W.conn / 8000.0);
    if (!alaw && !t19) {
        CHECK(full_conn > 0 && W.conn > 0 && W.conn < full_conn);
        printf("  %-30s %.3f s sooner than qc_full's %.3f s\n", name, (full_conn - W.conn) / 8000.0, full_conn / 8000.0);
    }
    data_ok(name, t19 ? ANS_MOD_V90 : ANS_MOD_V92);
}

/* Review Focus 3: the caller's stored parameters no longer fit the line
 * (its PCM upstream sends nothing, mute_pcm start-ups): our retrain. The
 * first failed start-up of a QC call keeps PCM upstream (INFO1d bit 70 1),
 * the second takes it away for the rest of the call (0.7.3's rule) */
static void stale(const char *name, int mute)
{
    qscen s;
    int bit70_1;
    printf("%s\n", name);
    scen(&s, V92); s.short_p2 = 1; s.dil_n = 0; s.mute_pcm = mute;
    start(&s);
    while (C.phase2s < 2 && now < 8L * 40000 && A.phase != ANS_FAILED && C.stage != VCL_FAILED) run(8);
    CHECK_EQ_I(C.phase2s, 2);
    bit70_1 = C.d_pcm_up;
    CHECK_EQ_I(bit70_1, 1);
    CHECK_EQ_I(to_data(40000), 1);
    CHECK_EQ_I(A.v8.qc.flags, ALLF | V8A_QC_SHORT);
    CHECK(A.v8.qc.aux & V8A_QCX_SPENT);
    CHECK_EQ_I(A.retrains, mute); CHECK_EQ_I(A.ev.rt_far, 0);     /* ours */
    CHECK_EQ_I(C.phase2s, 1 + mute);
    CHECK_EQ_I(A.v92_both, 1);
    CHECK_EQ_I(C.pcm_starts, 2);
    CHECK_EQ_I(C.v90_starts, mute - 1);
    CHECK_EQ_I(C.d_pcm_up, mute == 1);
    CHECK_EQ_I(A.pcm_up, mute == 1);
    printf("  %-30s %d retrain(s), ours; INFO1d bit 70 %d after the first, %d after the last\n",
           name, A.retrains, bit70_1, C.d_pcm_up);
    data_ok(name, mute == 1 ? ANS_MOD_V92 : ANS_MOD_V90);
}

/* the same fault after a QC fallback (no TONEq: V.8 and the full Phase 2,
 * no stored parameters acted on): 0.7.3's rule, PCM upstream taken away
 * at the first failed start-up */
static void fallback_mute(void)
{
    qscen s;
    printf("fallback_mute\n");
    scen(&s, V92); s.no_toneq = 1; s.mute_pcm = 1;
    start(&s);
    CHECK_EQ_I(to_data(40000), 1);
    CHECK(A.v8.qc.flags & V8A_QC_FALLBACK);
    CHECK_EQ_I(A.v8.qc.flags & (V8A_QC_TONEQ | V8A_QC_SHORT | V8A_QC_SHORT_FULL), 0);
    CHECK_EQ_I(A.v8.qc.aux & V8A_QCX_SPENT, 0);
    CHECK_EQ_I(A.retrains, 1); CHECK_EQ_I(A.ev.rt_far, 0);
    CHECK_EQ_I(C.pcm_starts, 1); CHECK_EQ_I(C.v90_starts, 1);
    CHECK_EQ_I(C.d_pcm_up, 0); CHECK_EQ_I(A.pcm_up, 0);
    printf("  %-30s %d retrain(s), ours; INFO1d bit 70 %d after it\n", "fallback_mute", A.retrains, C.d_pcm_up);
    data_ok("fallback_mute", ANS_MOD_V90);
}

/* no Tone A reversal after ours (9.4.1.2.2): the full Phase 2 */
static void short_no_rev(void)
{
    qscen s;
    printf("short_no_rev\n");
    scen(&s, V92); s.short_p2 = 1; s.no_rev = 1;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    phase1_ok("short_no_rev", 0, 1);
    CHECK_EQ_I(A.v8.qc.flags, ALLF | V8A_QC_SHORT_FULL);
    CHECK(A.p2.v92 & P2D_V92_SHORT_FULL);
    CHECK_EQ_I(A.p2.v92 & P2D_V92_SHORT_RAN, 0);
    CHECK_EQ_I(A.retrains, 0); CHECK_EQ_I(A.phase, ANS_V92);
    printf("  %-30s full Phase 2 after the short one; connected %.3f s after answering\n", "short_no_rev", W.conn / 8000.0);
    grid_ok(1);
    data_ok("short_no_rev", ANS_MOD_V92);
}

/* a V.92 caller without QC1a that asks for short Phase 2 in INFO0a: our
 * INFO0d has no bit 26, so the full Phase 2; what we send is octet for
 * octet what we send to the same caller without bit 27 */
static uint8_t rec0[RECN];
static void plain_v92(void)
{
    qscen s;
    long n0 = 0, k, ndiff = 0;
    int b27;
    printf("plain_v92\n");
    for (b27 = 0; b27 < 2; b27++) {
        scen(&s, V92); s.no_qc = 1; s.short_p2 = b27;
        start(&s);
        if (!b27) {
            CHECK_EQ_I(to_data(30000), 1);
            run(8000);
            n0 = now; memcpy(rec0, rec, (size_t)n0);
        } else {
            run(n0);
            for (k = 0; k < n0; k++) ndiff += rec[k] != rec0[k];
            CHECK(moving());
        }
        CHECK_EQ_I(A.p2.info0a.short_p2, b27);
        CHECK_EQ_I(C.d_short, 0);
        CHECK_EQ_I(A.v8.qc.flags, 0);
        CHECK_EQ_I(A.p2.v92 & (P2D_V92_SHORT_RAN | P2D_V92_SHORT_FULL), 0);
        CHECK_EQ_I(A.phase, ANS_V92);
    }
    CHECK_EQ_I(ndiff, 0);
    printf("  INFO0a bit 27 0 and 1: INFO0d bit 26 0, full Phase 2; %ld octets sent, %ld differ\n", n0, ndiff);
    data_ok("plain_v92", ANS_MOD_V92);
}

/* Review Focus 4: K56flex offered (mu-law), V.8bis before V.8, then QC
 * (9.2.4.1: "even when a previous V.8 bis session has timed out") */
static void k56_no_crd(void)
{
    qscen s;
    long v8[2], ansam[2];
    int qc;
    printf("k56_no_crd\n");
    for (qc = 0; qc < 2; qc++) {
        scen(&s, V92 | ANS_MODE_K56); s.no_qc = !qc;
        start(&s);
        CHECK_EQ_I(A.phase, ANS_V8BIS);
        CHECK(A.v8.qc.aux & V8A_QCX_OFFER);
        CHECK_EQ_I(to_data(30000), 1);
        v8[qc] = W.v8; ansam[qc] = W.ansam;
        CHECK(W.v8 > 0 && W.ansam > W.v8);
        CHECK_EQ_I(A.k56, 0);                       /* no CRd: no CL, nothing agreed */
        CHECK_EQ_I(C.v8bis_got, 0);
        if (qc) {
            phase1_ok("k56_no_crd", 0, 1);
            CHECK_EQ_I(A.v8.qc.flags, ALLF);
            grid_ok(1);
        } else {
            CHECK_EQ_I(A.v8.qc.flags, 0); CHECK_EQ_I(W.hand, -1);
        }
        CHECK_EQ_I(A.phase, ANS_V92);
    }
    CHECK_EQ_I(v8[1], v8[0]); CHECK_EQ_I(ansam[1], ansam[0]);
    printf("  V.8bis over at %.3f s, ANSam from %.3f s, with QC1a and without\n", v8[1] / 8000.0, ansam[1] / 8000.0);
    data_ok("k56_no_crd", ANS_MOD_V92);
}

/* its MS for data, the modulation left to V.8 (V.8bis 9.7, 9.9.1) */
static void k56_ms_v8(const char *name, const uint8_t *ms)
{
    qscen s;
    printf("%s\n", name);
    scen(&s, V92 | ANS_MODE_K56); s.bis = ms; s.nbis = 6;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(C.v8bis_got, 0x14);
    CHECK(A.k56 & ANS_K56_MS_V8);
    CHECK_EQ_I(A.k56, ANS_K56_CL | ANS_K56_MS_V8);
    CHECK(W.v8 > 0 && W.ansam > W.v8);
    phase1_ok(name, 0, 1);
    CHECK_EQ_I(A.v8.qc.flags, ALLF);
    CHECK_EQ_I(A.phase, ANS_V92);
    grid_ok(1);
    printf("  %-30s ACK(1) received (0x%02X), k56 0x%02X, ANSam from %.3f s\n", name, C.v8bis_got, A.k56, W.ansam / 8000.0);
    data_ok(name, ANS_MOD_V92);
}

/* SM56's MS (K56flex's block, its echo 0x03 of our 0x43), then QC1a and CM */
static void k56_agreed(void)
{
    static const uint8_t sm56[13] = { 0x11, 0xc9, 0x80, 0x80, 0x80, 0x07, 0xb5, 0x02, 0x00, 0x94, 0x81, 0x83, 0x03 };
    qscen s;
    printf("k56_agreed\n");
    scen(&s, V92 | ANS_MODE_K56); s.bis = sm56; s.nbis = 13;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(C.v8bis_got, 0x14);
    CHECK(ANS_K56_AGREED_OF(&A));
    CHECK_EQ_I(A.k56 & ANS_K56_MS_V8, 0);
    CHECK_EQ_I(A.v8.qc.aux & V8A_QCX_OFFER, 0);
    CHECK_EQ_I(A.v8.qc.flags, V8A_QC_HEARD);
    CHECK_EQ_I(A.v8.qc.oct, 0xA4);
    CHECK_EQ_I(W.hand, -1); CHECK_EQ_I(C.qca1d, 0); CHECK_EQ_I(C.qts_at, -1);
    CHECK_EQ_I(A.v8.result, V8A_RES_OK);
    CHECK_EQ_I(A.v8.selected, V8_SEL_V90);
    printf("  k56 0x%02X, QC1a heard (0x%02X) and not taken, the CM's JM\n", A.k56, A.v8.qc.oct);
    CHECK_EQ_I(A.phase, ANS_V92);
    data_ok("k56_agreed", ANS_MOD_V92);
}

/* V.92 9.2.4.2 (0.8.0 F9): K56flex offered, so V.8bis and our CRe first;
 * the caller answers it with QC2a (Table 3: octet 0 type 1011 and revision
 * 0100 in the order sent, 0x2D; WXYZ 0101 and P 1, 0x2A), written here, not
 * by the library. qc2a_after_cre: CRe stopped, QCA2d (Table 14: LM 01, P
 * 1: 0x2D 0xE2) on V.21(L), 75 ms, QTS, ANSpcm, TONEq, V.92 data; the
 * record as for a QC1a of the same WXYZ and P (oct 0xA4). k56_both: the
 * same QC2a with a K56flex NS block after its identification field: QC
 * ([OURS]: K56flex is agreed only through CL and MS, which a QC2a ends
 * before). qc2a_no_qc: Quick Connect off: heard, not taken, V.8 and V.92
 * data as for a caller whose CRd never came. (qc2a_absent is k56_no_crd.) */
static void qc2a_case(const char *name, int ns, int qc_off, int level_db10, int lm)
{
    static const uint8_t ms_any[6] = { 0x11, 0x89, 0x80, 0x80, 0x81, 0xc2 };
    static const uint8_t qc2a[2] = { 0x2D, 0x2A };
    static const uint8_t qc2a_ns[12] = { 0x2D, 0x2A, 0x09, 0xb5, 0x02, 0x00, 0x94, 0x81, 0x81, 0x02, 0x47, 0xe0 };
    qscen s;
    printf("%s\n", name);
    scen(&s, V92 | ANS_MODE_K56 | (qc_off ? ANS_MODE_NO_QC : 0)); s.no_qc = 1;
    s.bis = ms_any; s.nbis = 6; s.level_db10 = level_db10; s.lm = lm;
    s.qc2a = ns ? qc2a_ns : qc2a; s.nqc2a = ns ? 12 : 2;
    start(&s);
    CHECK_EQ_I(A.phase, ANS_V8BIS);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(A.k56, 0);                           /* no CL: nothing agreed */
    CHECK_EQ_I(A.v8.qc.oct, 0xA4);
    if (!qc_off) {
        CHECK(W.hand > 0);
        CHECK_EQ_I(C.qca2d[0], 0x2D);
        if (lm == 1) CHECK_EQ_I(C.qca2d[1], 0xE2);
        if (lm == 2) CHECK_EQ_I(C.qca2d[1], 0xE1);     /* its FCS takes one stuffed bit: QTS 3.3 ms later */
        CHECK_EQ_I((C.qca2d[1] & 1) * 2 + ((C.qca2d[1] >> 1) & 1), lm);
        CHECK(fabs(anspcm_db10(0) - qc_lm_db10(lm)) <= 2);
        CHECK_EQ_I(C.qca1d, 0);
        CHECK_EQ_I(A.v8.qc.flags, ALLF);
        CHECK(tq_ms() > 0 && tq_ms() <= 2000);
        CHECK_EQ_I(C.qts_ok, 1); CHECK_EQ_I(C.anspcm_ok, 1);
        CHECK_EQ_I(A.v8.selected, 0); CHECK_EQ_I(A.used_v8, 0);
        printf("  %-30s QCA2d %02X %02X heard by the caller, QTS at %.3f s, TONEq at %d ms\n",
               name, C.qca2d[0], C.qca2d[1], W.qts / 8000.0, tq_ms());
    } else {
        CHECK_EQ_I(W.hand, -1); CHECK_EQ_I(C.qca2d[0], 0);
        CHECK_EQ_I(A.v8.qc.flags, V8A_QC_HEARD);
        CHECK_EQ_I(A.v8.selected, V8_SEL_V90);
        printf("  %-30s QC2a heard, not taken (Quick Connect off); V.8\n", name);
    }
    CHECK_EQ_I(A.phase, ANS_V92);
    data_ok(name, ANS_MOD_V92);
}

/* 9.2.4.3 after QCA2d: no TONEq in 2 s, ANSam and on per 9.2.4.1, where a
 * QC1a is taken: the caller's QC1a and CM then get Quick Connect (QCA1d,
 * TONEq, V.92 data). Before the F9 review the offer was dropped at the
 * fall-back (v8ans_restart_ansam) and the QC1a was not taken */
static void qc2a_then_qc1a(void)
{
    static const uint8_t ms_any[6] = { 0x11, 0x89, 0x80, 0x80, 0x81, 0xc2 };
    static const uint8_t qc2a[2] = { 0x2D, 0x2A };
    qscen s;
    printf("qc2a_then_qc1a\n");
    scen(&s, V92 | ANS_MODE_K56);
    s.bis = ms_any; s.nbis = 6; s.qc2a = qc2a; s.nqc2a = 2; s.qc2a_no_tq = 1;
    start(&s);
    CHECK_EQ_I(to_data(40000), 1);
    CHECK_EQ_I(C.qca2d[0], 0x2D);
    CHECK_EQ_I(C.qc_fallbacks, 1);
    CHECK_EQ_I(C.qca1d, qca1d_octet(2, 1));         /* then QCA1d: the QC1a taken */
    CHECK(A.v8.qc.flags & V8A_QC_FALLBACK);
    CHECK((A.v8.qc.flags & ALLF) == ALLF);
    CHECK_EQ_I(A.v8.selected, V8_SEL_V90);            /* as in qc_full: the QC1a path's */
    printf("  QCA2d, no TONEq, ANSam; QC1a and CM: QCA1d 0x%02X, TONEq at %d ms, flags 0x%02X\n",
           C.qca1d, tq_ms(), A.v8.qc.flags);
    CHECK_EQ_I(A.phase, ANS_V92);
    data_ok("qc2a_then_qc1a", ANS_MOD_V92);
}

/* QC2a asking for modem-on-hold's cleardown (WXYZ 1111): heard, not taken
 * (as a QC1a's, qc-facts.md "Readings" 2), V.8 */
static void qc2a_onhold(void)
{
    static const uint8_t ms_any[6] = { 0x11, 0x89, 0x80, 0x80, 0x81, 0xc2 };
    static const uint8_t qc2a[2] = { 0x2D, 0x2F };
    qscen s;
    printf("qc2a_onhold\n");
    scen(&s, V92 | ANS_MODE_K56); s.no_qc = 1;
    s.bis = ms_any; s.nbis = 6; s.qc2a = qc2a; s.nqc2a = 2;
    start(&s);
    CHECK_EQ_I(to_data(30000), 1);
    CHECK_EQ_I(W.hand, -1); CHECK_EQ_I(C.qca2d[0], 0);
    CHECK_EQ_I(A.v8.qc.flags, V8A_QC_HEARD);
    CHECK(A.v8.qc.aux & V8A_QCX_ONHOLD);
    CHECK_EQ_I(A.v8.selected, V8_SEL_V90);
    printf("  QC2a WXYZ 1111: heard, not taken (on hold); V.8\n");
    CHECK_EQ_I(A.phase, ANS_V92);
    data_ok("qc2a_onhold", ANS_MOD_V92);
}

/* QC2a under the hybrid's echo of our CRe (linear 0.5 and 0.316: -6 and
 * -10 dB): recorded, not required; a QC2a missed is safe (the call goes on
 * through V.8bis or V.8) */
static void qc2a_echo(double echo)
{
    static const uint8_t ms_any[6] = { 0x11, 0x89, 0x80, 0x80, 0x81, 0xc2 };
    static const uint8_t qc2a[2] = { 0x2D, 0x2A };
    qscen s;
    int ok;
    printf("qc2a_echo_%.0f\n", -20 * log10(echo));
    scen(&s, V92 | ANS_MODE_K56); s.no_qc = 1; s.echo = echo;
    s.bis = ms_any; s.nbis = 6; s.qc2a = qc2a; s.nqc2a = 2;
    start(&s);
    ok = to_data(30000);
    CHECK_EQ_I(ok, 1);
    printf("  CRe's echo %.0f dB: QC2a %s; %s\n", 20 * log10(echo), W.hand > 0 ? "taken (QCA2d, Quick Connect)" : "missed",
           ok ? "V.92 data" : "no data");
    if (ok) data_ok(echo > 0.4 ? "qc2a_echo_6" : "qc2a_echo_10", ANS_MOD_V92);
}

int main(void)
{
    qc_full(0);
    lapm_off();
    qc_level("level_150", 0, 0, -150, 2);
    qc_level("level_150_alaw", 1, 0, -150, 2);
    qc_level("level_150_short", 0, 1, -150, 2);
    qc_level("level_150_short_alaw", 1, 1, -150, 2);
    qc_level("level_180_alaw", 1, 0, -180, 3);
    qc_level("level_120", 0, 0, -120, 1);
    qc_level("level_95_at_maximum", 0, 0, -95, 1);
    v90_choice();
    retrain();
    fallback("no_toneq", 0, 1, 0);
    fallback("deaf", 1, 0, 0);
    late_toneq();
    fallback("too_late", 0, 0, 2100 - 1416 / 8);
    toneq_echo("toneq_echo_0.7", 0.7);
    toneq_echo("toneq_echo_1.0", 1.0);
    qc_full(1);
    not_taken("v92_off", BASE, ANS_MOD_V90);
    not_taken("no_qc_option", V92 | ANS_MODE_NO_QC, ANS_MOD_V92);
    k56_clears_qc();
    short_p2("short_t18_dil0", 0, 0, 0, 0);
    short_p2("short_t19", 0, 1, 4, 1);
    short_p2("short_t19_lo", 0, 1, 4, 0);
    short_p2("short_t19_3000", 0, 1, 3, 0);
    short_p2("alaw_short", 1, 0, 0, 0);
    stale("stale_once", 1);
    stale("stale_twice", 2);
    fallback_mute();
    short_no_rev();
    plain_v92();
    {
        static const uint8_t bm[6] = { 0x21, 0x89, 0x80, 0x80, 0x81, 0xc2 };
        static const uint8_t bm1[6] = { 0x11, 0x89, 0x80, 0x80, 0x81, 0xc2 };
        k56_no_crd();
        k56_ms_v8("k56_ms_v8", bm1);
        k56_ms_v8("k56_ms_v8_rev2", bm);
        k56_agreed();
        qc2a_case("qc2a_after_cre", 0, 0, 0, 2);
        qc2a_case("qc2a_k56_both", 1, 0, 0, 2);
        qc2a_case("qc2a_no_qc", 0, 1, 0, 2);
        qc2a_case("qc2a_level", 0, 0, -150, 2);
        qc2a_then_qc1a();
        qc2a_onhold();
        qc2a_echo(0.5);
        qc2a_echo(0.316);
    }
    T_REPORT("test_answer_qc");
}
