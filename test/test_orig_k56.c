/* The K56flex calling side (V.8bis as the responding station, V.8, V.34's
 * Phase 2 with the client's INFO1c flag; modem/k56c through orig_t)
 * against the library's own K56flex answerer (answer_t, ANS_MODE_K56),
 * closed loop on a digital line (test/origpair.h). 0.8.0 C5 (Phase 1 and
 * 2), C6 (to data), C7 (58000 and 60000). */
#include "test.h"
#include "origpair.h"
#include "../modem/k56c.h"

#define K56A (ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_K56)
#define K56O (V8_MOD_V34 | ORIG_MODE_K56)

static void say(const char *what)
{
    printf("  %s: caller phase %d, V.8bis %d (version %d), modulation %d; answerer phase %d, k56 %02x; %.2f s\n",
           what, (int)O.phase, O.k56_res, O.k56_ver, O.modulation, (int)A.phase, A.k56, L.n / 8000.0);
}

/* ---- C5: V.8bis, V.8, Phase 2 ---- */

/* until the caller's V.8bis has ended (or ms) */
static void to_v8bis_end(long ms)
{
    long lim = L.n + 8L * ms;
    while (L.n < lim && O.phase == ORIG_V8 && O.k56_res == 0) step();
}

static void v8bis(void)
{
    lc_reset();
    start(K56A, K56O, 0, 0);
    to_v8bis_end(10000);
    say("V.8bis");
    CHECK_EQ_I(O.k56_res, V8R_RES_AGREED);
    CHECK_EQ_I(O.k56_ver, 2);
    CHECK(ANS_K56_AGREED_OF(&A));
    CHECK_EQ_I((A.k56 & ANS_K56_VER_MASK) >> ANS_K56_VER_SHIFT, 2);
    CHECK(!O.e.k56r.mre);                       /* our answerer sends CRe (its ruling C1) */
}

/* K8: a gateway mutes the start of our CRd: 40 ms of its pair are left */
static void crd_clipped(void)
{
    lc_reset();
    start(K56A, K56O, 0, 0);
    O.e.k56r.crd_mute = 360 * 8;
    to_v8bis_end(10000);
    say("CRd's first 360 ms muted");
    CHECK_EQ_I(O.k56_res, V8R_RES_AGREED);
    CHECK(ANS_K56_AGREED_OF(&A));
}

static void info1c(void)
{
    lc_reset();
    start(K56A, K56O, 0, 0);
    while (L.n < 8000L * 30 && O.phase != ORIG_K56 && O.phase != ORIG_FAILED && A.phase != ANS_FAILED) step();
    run(100);
    say("Phase 2");
    CHECK_EQ_I(O.phase, ORIG_K56);
    CHECK_EQ_I(A.phase, ANS_K56);
    CHECK_EQ_I(A.v34.p2.info1c.freq_off, K56C_INFO1C_MU);
    CHECK_EQ_I(O.e.k56.cfg.alaw, 0);
    CHECK_EQ_I(O.e.k56.cfg.sym_rate, 3200);
    /* our CM offered V.34 and no PCM, and was not an x2 client's */
    CHECK(!O.v8.cfg.local.has_pcm);
    CHECK(!O.v8.cfg.x2_cm);
}

/* an answerer without K56flex: no CRe; V.8 and V.34 */
static void no_v8bis_server(void)
{
    lc_reset();
    start(K56A & ~ANS_MODE_K56, K56O, 0, 0);
    to_data(30000);
    say("no K56flex answerer");
    CHECK_EQ_I(O.k56_res, V8R_RES_NO_CL);
    CHECK_EQ_I(O.phase, ORIG_V34);
    CHECK(O.connected && O.modulation == ORIG_MOD_V34);
    CHECK(A.connected && A.modulation == ANS_MOD_V34);
}

/* our MS selecting version 1 alone: our answerer (its CL offers 1 and 2)
 * declines it with NAK(3), and V.34 follows; with V90M_OPT_K56_V2_ONLY its
 * CL offers version 2 alone, we have none in common and send no MS, and
 * V.34 follows */
static void v1_only_server(void)
{
    lc_reset();
    start(K56A, K56O, K56C_OPT_V1_ONLY, 0);
    to_v8bis_end(10000);
    say("our MS version 1, answerer's default");
    CHECK_EQ_I(O.k56_res, V8R_RES_NAK);
    CHECK_EQ_I(O.e.k56r.nak, 0x1a);             /* NAK(3) */
    CHECK(A.k56 & ANS_K56_DECLINED);
    to_data(30000);
    CHECK(O.connected && O.modulation == ORIG_MOD_V34);
    lc_reset();
    start(K56A | ANS_MODE_K56_V2_ONLY, K56O, K56C_OPT_V1_ONLY, 0);
    to_v8bis_end(10000);
    say("our MS version 1, answerer version 2 only");
    CHECK_EQ_I(O.k56_res, V8R_RES_NO_COMMON);
    to_data(30000);
    CHECK(O.connected && O.modulation == ORIG_MOD_V34);
    CHECK(!ANS_K56_AGREED_OF(&A));
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } cases[] = {
        { "v8bis", v8bis }, { "crd_clipped", crd_clipped }, { "info1c", info1c },
        { "no_v8bis_server", no_v8bis_server }, { "v1_only_server", v1_only_server },
    };
    int ncases = (int)(sizeof cases / sizeof cases[0]), only = t_case_arg(argc, argv, ncases), i;
    for (i = 0; i < ncases; i++) {
        if (!T_CASE(only, i + 1)) continue;
        printf("%s:\n", cases[i].name);
        cases[i].fn();
    }
    T_REPORT("test_orig_k56");
}
