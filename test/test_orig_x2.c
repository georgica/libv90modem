/* The x2 calling side (modem/x2c through orig_t) against the library's own
 * x2 answerer (answer_t, ANS_MODE_X2), closed loop on a digital line: the
 * answerer's octets reach the caller as the codec's values (a clean loop,
 * no pad unless a test puts one in), the caller's samples reach the
 * answerer through the network codec. 0.8.0 C2 (Phase 1 and 2), C3 (to
 * data). */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "../modem/orig.h"
#include "../modem/answer.h"
#include "../modem/x2c.h"
#include "../modem/v21.h"
#include "../modem/v8msg.h"
#include "../modem/pcmenc.h"
#include "../v90/v90_pcm.h"

#define D_AC 40                 /* one-way delays, samples: answerer -> caller, */
#define D_CA 44                 /* caller -> answerer */
#define DL 1024

static answer_t A;
static orig_t O;

/* the line */
typedef struct {
    int alaw;
    uint8_t down[DL];           /* octets from the answerer */
    int16_t up[DL];             /* samples from the caller */
    long n;
} link_t;
static link_t L;
/* the caller's samples as sent, for the V.8 checks */
#define TXN (8000L * 8)
static int16_t otx[TXN];

static int d_get(void *u) { (void)u; return 1; }
static void d_put(void *u, int b) { (void)u; (void)b; }

static void start(unsigned amodes, unsigned omodes, unsigned oopts, int alaw)
{
    answer_cfg ac;
    orig_cfg oc;
    memset(&L, 0, sizeof L);
    L.alaw = alaw;
    memset(L.down, alaw ? 0xd5 : 0xff, sizeof L.down);
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = amodes; ac.getbit = d_get; ac.putbit = d_put; ac.user = NULL;
    answer_init(&A, &ac);
    if (alaw) { p2d_cfg p = A.p2cfg; p.alaw = 1; answer_v90_cfg(&A, &p); }
    answer_v90_line(&A, 0, 0, 0);
    memset(&oc, 0, sizeof oc);
    oc.level = 3000; oc.modes = omodes; oc.opts = oopts; oc.echo_delay = 0;
    oc.law = alaw ? 2 : 1;
    oc.getbit = d_get; oc.putbit = d_put; oc.user = NULL;
    orig_init(&O, &oc);
}

static void step(void)
{
    long n = L.n;
    uint8_t arx = pcm_encode(L.alaw, L.up[(n - D_CA) & (DL - 1)]);
    uint8_t atx = answer_tick_pcm(&A, arx);
    int16_t otx_s;
    L.down[n & (DL - 1)] = atx;
    otx_s = orig_tick(&O, (int16_t)v90_octet_linear(L.alaw, L.down[(n - D_AC) & (DL - 1)]));
    L.up[n & (DL - 1)] = otx_s;
    if (n < TXN) otx[n] = otx_s;
    L.n++;
}


/* ---- C2: Phase 1 and Phase 2 ---- */

/* our CM: ten marks of carrier first, then each CM's carrier the opposite
 * of the last one's: the caller's samples against a modulator of the same
 * bits that never inverts (the test's own reference), correlated per CM */
static void cm_inverted(void)
{
    v21mod_t ref;
    long k, at, n_cm;
    int bitn = 0, done, ncm = 0, flips = 0;
    uint8_t cmb[V8O_MAXBITS];
    double corr = 0;
    int prev = 0;
    start(ANS_MODE_V90 | V8_MOD_V34 | ANS_MODE_X2, V8_MOD_V34 | ORIG_MODE_X2, 0, 0);
    while (L.n < TXN && O.v8.state != V8O_CJ && O.phase == ORIG_V8) step();
    CHECK(O.v8.state == V8O_CJ || O.phase != ORIG_V8);
    at = O.v8.at_cm;                    /* our CM's lead begins here (start_cm) */
    {
        /* CM's bits as v8orig frames them (its bits[] hold CJ's by now) */
        uint8_t oct[V8_MAX_OCTETS];
        int no = v8_encode(&O.v8.cfg.local, oct, V8_MAX_OCTETS);
        n_cm = v8_frame(V8_SYNC_CM_JM, oct, no, cmb, (int)sizeof cmb);
    }
    /* the reference: 10 marks, then CM over and over, from the same phase */
    v21mod_init(&ref, V21L_MARK, V21L_SPACE, 8000, 300, (int16_t)(3000 * 181 / 128));
    /* the lead: 10 bits of mark, the same sign as the reference */
    for (k = at; k < TXN; k++) {
        /* each CM after ten marks */
        int j = bitn % (int)(10 + n_cm), bit = j < 10 ? 1 : cmb[j - 10];
        int16_t r = v21mod_tick(&ref, bit, &done);
        corr += (double)r * otx[k];
        if (done) {
            bitn++;
            if (bitn == 10) {
                CHECK(corr > 0);        /* ten marks, the first CM's sign */
                corr = 0;
            } else if (bitn > 10 && bitn % (int)(10 + n_cm) == 0) {
                int sgn = corr > 0 ? 1 : -1;
                /* only whole CMs: CJ cuts the last one short */
                if (k >= O.v8.at_cj) break;
                if (ncm > 0 && sgn != prev) flips++;
                if (ncm == 0) CHECK(sgn == 1);
                prev = sgn; ncm++; corr = 0;
            }
        }
    }
    printf("  CM sent %d times after the 10-mark lead; the carrier turned over %d times\n", ncm, flips);
    CHECK(ncm >= 2);
    CHECK_EQ_I(flips, ncm - 1);
}

static void marker(void)
{
    start(ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_X2, V8_MOD_V34 | ORIG_MODE_X2, 0, 0);
    while (L.n < 8000L * 20 && A.phase != ANS_X2 && A.phase != ANS_FAILED) step();
    printf("  answerer phase %d at %.2f s, marker %02x; caller phase %d (x2 state %d)\n",
           (int)A.phase, L.n / 8000.0, A.v34.p2.x2_marker, (int)O.phase, O.phase == ORIG_X2 ? (int)O.e.x2.state : -1);
    CHECK(O.phase == ORIG_X2);
    CHECK_EQ_I(A.phase, ANS_X2);
    CHECK_EQ_I(A.v34.p2.x2_marker, X2C_MARKER_BODY);
}

static void not_x2_server(void)
{
    start(ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21, V8_MOD_V34 | ORIG_MODE_X2, 0, 0);
    while (L.n < 8000L * 30 && !(O.connected && A.connected)) step();
    printf("  caller phase %d, modulation %d, %d bit/s up, at %.2f s\n", (int)O.phase, O.modulation, O.bitrate, L.n / 8000.0);
    CHECK_EQ_I(O.phase, ORIG_V34);
    CHECK_EQ_I(O.modulation, ORIG_MOD_V34);
    CHECK(A.connected && A.modulation == ANS_MOD_V34);
}

/* the decision on the server's INFO0a [OURS]: bit 24 (CME) needed; bit 23
 * (symmetric) alone is not ours; A-law also bit 21 and our option */
static void symmetric_only(void)
{
    info0_t i;
    memset(&i, 0, sizeof i);
    i.max_sr_diff = 4;                          /* bit 23 alone */
    CHECK_EQ_I(x2c_server_is_x2(&i, 0, 0), 0);
    i.cme = 1;                                  /* and 24: ours */
    CHECK_EQ_I(x2c_server_is_x2(&i, 0, 0), 1);
    i.max_sr_diff = 0;                          /* 24 alone */
    CHECK_EQ_I(x2c_server_is_x2(&i, 0, 0), 1);
    CHECK_EQ_I(x2c_server_is_x2(&i, 1, X2C_OPT_ALAW), 0);    /* A-law: no bit 21 */
    i.max_sr_diff = 5;                          /* 21 and 23 */
    CHECK_EQ_I(x2c_server_is_x2(&i, 1, 0), 0);  /* A-law without the option */
    CHECK_EQ_I(x2c_server_is_x2(&i, 1, X2C_OPT_ALAW), 1);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } cases[] = {
        { "cm_inverted", cm_inverted }, { "marker", marker }, { "not_x2_server", not_x2_server },
        { "symmetric_only", symmetric_only },
    };
    int ncases = (int)(sizeof cases / sizeof cases[0]), only = t_case_arg(argc, argv, ncases), i;
    for (i = 0; i < ncases; i++) {
        if (!T_CASE(only, i + 1)) continue;
        printf("%s:\n", cases[i].name);
        cases[i].fn();
    }
    T_REPORT("test_orig_x2");
}
