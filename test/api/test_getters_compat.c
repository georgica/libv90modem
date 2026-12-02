/* API-I1 (0.8.0, owner D-F3): v90m_get_status, the one versioned status
 * getter, against the 0.7 getters it holds (plan F14, Review Focus 4):
 *   - prefix: a program built against a smaller v90m_status (size cut at
 *     a member, or at size alone) gets exactly that prefix, the octets
 *     after it untouched, s->size the octets filled; a larger size (a
 *     later program) gets the library's own and zeros past it; the return is always the
 *     library's sizeof; NULL m or s, a size under sizeof(size_t):
 *     V90M_EINVAL, nothing written;
 *   - field for field: every member octet for octet as its getter fills it
 *     at the same moment (test/api/statuscheck.h), once a second and at the
 *     call's own moments (the first sample, connected, a second into data,
 *     the cleardown asked, the end) of a V.90 and a V.92 call between two
 *     of the library's modems (test/callpair.h, both ends), an x2 call
 *     (sim/x2call) and a K56flex one (sim/k56call) against the answerer;
 *     HST's in test_answer_hst (once a second of every case).
 * 0.7.7's examples as released (test/fixtures/examples-0.7.7, from the
 * v0.7.7 tag) compile and link against this header (make check's
 * test-examples builds them). */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "v90modem.h"
#include "test.h"
#include "callpair.h"
#include "x2call.h"
#include "k56call.h"
#include "statuscheck.h"

static void prefix(void)
{
    v90m_cfg c; v90m_t *m; int err;
    v90m_status s, full;
    size_t cut[3], k, i;
    printf("prefix\n");
    v90m_cfg_default(&c);
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    memset(&full, 0, sizeof full);
    CHECK_EQ_I(v90m_get_status(m, &full, sizeof full), (int)sizeof full);
    CHECK_EQ_I(full.size, sizeof full);
    cut[0] = sizeof s.size; cut[1] = offsetof(v90m_status, k56); cut[2] = offsetof(v90m_status, negotiation);
    for (k = 0; k < 3; k++) {
        int ok = 1;
        memset(&s, 0xA5, sizeof s);
        CHECK_EQ_I(v90m_get_status(m, &s, cut[k]), (int)sizeof s);
        CHECK_EQ_I(s.size, cut[k]);
        ok = memcmp((const uint8_t *)&s + sizeof s.size, (const uint8_t *)&full + sizeof s.size, cut[k] - sizeof s.size) == 0;
        for (i = cut[k]; i < sizeof s; i++) ok &= ((const uint8_t *)&s)[i] == 0xA5;
        CHECK(ok);
        printf("  size %3lu of %lu: the prefix, the rest untouched: %s\n", (unsigned long)cut[k],
               (unsigned long)sizeof s, ok ? "yes" : "no");
    }
    {
        /* a later program's larger struct: the library's own part filled,
         * the members it does not know zeroed */
        static union { v90m_status s; uint8_t b[sizeof(v90m_status) + 64]; } big;
        int ok = 1;
        memset(&big, 0xA5, sizeof big);
        CHECK_EQ_I(v90m_get_status(m, &big.s, sizeof big.b), (int)sizeof s);
        CHECK_EQ_I(big.s.size, sizeof s);
        for (i = sizeof s; i < sizeof big.b; i++) ok &= big.b[i] == 0;
        CHECK(ok);
    }
    memset(&s, 0xA5, sizeof s);
    CHECK_EQ_I(v90m_get_status(m, &s, sizeof s.size - 1), V90M_EINVAL);
    CHECK_EQ_I(((const uint8_t *)&s)[0], 0xA5);
    CHECK_EQ_I(v90m_get_status(m, NULL, sizeof s), V90M_EINVAL);
    CHECK_EQ_I(v90m_get_status(NULL, &s, sizeof s), V90M_EINVAL);
    CHECK_EQ_I(((const uint8_t *)&s)[0], 0xA5);
    printf("  sizeof(v90m_status) %lu; short size, NULL m, NULL s: V90M_EINVAL\n", (unsigned long)sizeof s);
    v90m_destroy(m);
}

/* a call between two of ours: both ends looked at */
static void pair(const char *name, unsigned mods, v90m_conn conn)
{
    static cpair_t p;
    bearer_cfg bc;
    long n0 = sc_points, b0 = sc_bad, k_end;
    printf("%s\n", name);
    bearer_cfg_clear(&bc);
    if (cp_init(&p, mods, mods, conn, &bc)) { CHECK(0); return; }
    getters_same(p.a.m, "first sample"); getters_same(p.b.m, "first sample");
    while (p.t_data < 0 && p.k < 8000L * 40) {
        if (!cp_step(&p)) break;
        if (p.k % 8000 == 0) { getters_same(p.a.m, "start-up"); getters_same(p.b.m, "start-up"); }
    }
    CHECK(p.t_data >= 0);
    getters_same(p.a.m, "data"); getters_same(p.b.m, "data");
    k_end = p.k + 8000L;
    while (p.k < k_end && cp_step(&p)) ;
    getters_same(p.a.m, "data + 1 s"); getters_same(p.b.m, "data + 1 s");
    CHECK_EQ_I(v90m_cleardown(p.a.m), V90M_OK);
    getters_same(p.a.m, "cleardown"); getters_same(p.b.m, "cleardown");
    k_end = p.k + 8000L * 10;
    while (p.k < k_end && cp_step(&p)) if (p.k % 8000 == 0) { getters_same(p.a.m, "clearing"); getters_same(p.b.m, "clearing"); }
    CHECK(p.a.s.end != V90M_END_NONE || p.b.s.end != V90M_END_NONE);     /* (cp_step stops at the first end) */
    getters_same(p.a.m, "end"); getters_same(p.b.m, "end");
    printf("  %ld moments, both ends, %ld with a member off its getter; ended %d / %d\n",
           sc_points - n0, sc_bad - b0, (int)p.a.s.end, (int)p.b.s.end);
    CHECK(sc_points - n0 >= 12);
    cp_free(&p);
}

static int ones_get(void *u) { (void)u; return 1; }
static void bits_put(void *u, int b) { (void)u; (void)b; }

/* the answerer against a simulated x2 (k56 0) or K56flex (k56 1) client */
static void client(const char *name, int k56)
{
    static x2call_t x;
    static k56call_t kc;
    static uint8_t down[64];
    v90m_cfg c; v90m_state st;
    v90m_t *m; int err;
    long n, n0 = sc_points, b0 = sc_bad, data_at = -1, clear_at = -1;
    uint8_t rx = 0xff, tx;
    printf("%s\n", name);
    v90m_cfg_default(&c);
    c.modulations |= k56 ? V90M_MOD_K56 | V90M_OPT_K56_V2_ONLY : V90M_MOD_X2;
    c.getbit = ones_get; c.putbit = bits_put;
    m = v90m_create(&c, &err);
    CHECK(m != NULL);
    if (!m) return;
    if (k56) {
        k56call_cfg kcf;
        k56call_default(&kcf, 3000);
        kcf.rate = 1; kcf.getbit = ones_get; kcf.putbit = bits_put;
        k56call_init(&kc, &kcf);
        memset(down, 0xff, sizeof down);
    } else {
        x2call_cfg xc;
        memset(&xc, 0, sizeof xc);
        xc.level = 3000; xc.max_index = 1; xc.up_mask = 0x03FE;
        xc.getbit = ones_get; xc.putbit = bits_put;
        x2call_init(&x, &xc);
        memset(down, 0x7f, sizeof down);
    }
    getters_same(m, "first sample");
    for (n = 0; n < 8000L * 40; n++) {
        int16_t s;
        v90m_process_g711(m, &rx, &tx, 1);
        down[n & 63] = tx;
        s = k56 ? k56call_tick(&kc, down[(n - 30) & 63]) : x2call_tick(&x, down[(n - 30) & 63]);
        rx = v90m_g711_encode(0, (int16_t)(s / 2));
        v90m_get_state(m, &st);
        if (n % 8000 == 0) getters_same(m, "once a second");
        if (st.connected && data_at < 0) { data_at = n; getters_same(m, "connected"); }
        if (data_at >= 0 && n == data_at + 8000) {
            getters_same(m, "data + 1 s");
            CHECK_EQ_I(v90m_cleardown(m), V90M_OK);
            clear_at = n;
            getters_same(m, "cleardown");
        }
        if (st.end != V90M_END_NONE) break;
    }
    getters_same(m, "end");
    CHECK(data_at > 0); CHECK(clear_at > 0);
    CHECK_EQ_I(st.modulation, k56 ? V90M_CONN_K56FLEX : V90M_CONN_X2);
    printf("  %ld moments, %ld with a member off its getter; data at %.2f s, end %d\n",
           sc_points - n0, sc_bad - b0, data_at / 8000.0, (int)st.end);
    CHECK(sc_points - n0 >= 6);
    v90m_destroy(m);
}

/* v90m_cfg.options (0.8.0, the controller's addition to F14): the V90M_OPT_*
 * bits in their own field, still taken in .modulations; a bit there that is
 * no option is V90M_EINVAL. The same call with V90M_OPT_NEG_EVENTS in one
 * field or the other: the same events, the same samples sent */
static long neg_ev[2];
static int neg_which;
static void neg_on_event(void *user, v90m_event ev) { (void)user; if (ev == V90M_EV_NEGOTIATION) neg_ev[neg_which]++; }

static uint32_t opt_call(int in_options)
{
    static cpair_t p;
    bearer_cfg bc;
    v90m_cfg c;
    uint32_t h = 2166136261u;
    long k_end;
    bearer_cfg_clear(&bc);
    if (cp_init(&p, V90M_MOD_V90 | V90M_MOD_V34, V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, &bc)) { CHECK(0); return 0; }
    v90m_cfg_default(&c);
    c.role = V90M_ROLE_ANSWER; c.modulations = V90M_MOD_V90 | V90M_MOD_V34;
    if (in_options) c.options = V90M_OPT_NEG_EVENTS; else c.modulations |= V90M_OPT_NEG_EVENTS;
    c.getbit = cp_get; c.putbit = cp_put; c.user = &p.a; c.on_event = neg_on_event;
    CHECK_EQ_I(v90m_reset(p.a.m, &c), V90M_OK);
    neg_which = in_options;
    k_end = 8000L * 12;
    while (p.k < k_end && cp_step(&p)) { h = (h ^ (uint16_t)p.b_rx) * 16777619u; }
    cp_free(&p);
    return h;
}

static void options_field(void)
{
    v90m_cfg c; v90m_t *m; int err;
    static const uint32_t opts[] = { V90M_OPT_V34_TX_CAP, V90M_OPT_K56_V2_ONLY, V90M_OPT_K56_V1, V90M_OPT_HST_XID,
                                     V90M_OPT_NO_QC, V90M_OPT_NEG_EVENTS, V90M_OPT_X2_SERVER_RETRAIN, V90M_OPT_X2_ALAW,
                                     V90M_OPT_X2_UP31200, V90M_OPT_K56_REAL, V90M_OPT_K56_V1_NO_TRN1B, V90M_OPT_K56_ALAW,
                                     V90M_OPT_V23_HALF, V90M_OPT_V23_CALLER_FWD };
    size_t i;
    int ok = 1;
    uint32_t h0, h1;
    printf("options_field\n");
    for (i = 0; i < sizeof opts / sizeof opts[0]; i++) {
        v90m_cfg_default(&c); c.options = opts[i];
        m = v90m_create(&c, &err);
        ok &= m != NULL;
        v90m_destroy(m);
    }
    CHECK(ok);
    v90m_cfg_default(&c); c.options = V90M_MOD_V90;           /* a modulation is no option */
    err = 99; m = v90m_create(&c, &err); CHECK(m == NULL); CHECK_EQ_I(err, V90M_EINVAL); v90m_destroy(m);
    v90m_cfg_default(&c); c.options = 0x8000u;                 /* no option at all (0x80000000 is one since 0.8.0 F19) */
    err = 99; m = v90m_create(&c, &err); CHECK(m == NULL); CHECK_EQ_I(err, V90M_EINVAL); v90m_destroy(m);
    v90m_cfg_default(&c);
    CHECK_EQ_I(c.options, 0);
    h0 = opt_call(0); h1 = opt_call(1);
    printf("  every option valid in .options: %s; a modulation or an unknown bit there: V90M_EINVAL\n", ok ? "yes" : "no");
    printf("  V90M_OPT_NEG_EVENTS in .modulations / in .options: %ld / %ld negotiation events, the caller heard %s\n",
           neg_ev[0], neg_ev[1], h0 == h1 ? "the same" : "something else");
    CHECK(neg_ev[0] > 0); CHECK_EQ_I(neg_ev[0], neg_ev[1]); CHECK(h0 == h1);
}

int main(void)
{
    prefix();
    options_field();
    pair("v90", V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90);
    pair("v92", V90M_MOD_V90 | V90M_MOD_V92 | V90M_MOD_V34, V90M_CONN_V92);
    client("x2", 0);
    client("k56flex", 1);
    printf("every call: %ld moments, %ld with a member off its getter\n", sc_points, sc_bad);
    CHECK(sc_points > 0); CHECK_EQ_I(sc_bad, 0);
    T_REPORT("getters_compat");
}
