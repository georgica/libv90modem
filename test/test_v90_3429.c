/* V.90's and V.92's V.34 upstream at 3429 symbols a second (0.9.0, on by
 * default; V.90 5.2 makes it the digital modem's optional rate, 6.2 the
 * analogue modem's): the library's caller (modem/orig, V.90 offered, its
 * modem/v90a) against the library's answerer (modem/answer, its p2d and
 * p34d) over test/v90link.h's line. INFO0d's bit 40 says our receiver has
 * 3429, INFO0a's bits 14 and 19 that the caller has it and may send it,
 * INFO1d projects the rate for it, INFO1a chooses it.
 *
 *   1, 2  every upstream rate 4800 ... 33600 at 3429 through G.711 mu-law
 *         and A-law (the answerer's ceiling at the rate; 33600, past TRN2d's
 *         rule through the codec, with our MP set to it), every bit right
 *         both ways
 *   3     V.92 at both ends with the V.34 upstream (the answerer's PCM
 *         upstream off), mu-law and A-law
 *   4     lines: the clock 100 ppm either way for 20 s of data, a long
 *         loop, and the p2d + p34d pair (test/v90link.h's other answerer)
 *   5     a renegotiation of either side and a retrain of either side at
 *         3429, which a retrain's Phase 2 keeps (p2d_retrain_3429)
 *   6     the opt-out (ANS_MODE_V34_NO_3429, ORIG_OPT_V34_NO_3429:
 *         V90M_OPT_V34_NO_3429) against the hashes of calls made before
 *         0.9.0 (origin/main 9a2e56b, the same lines and seeds): with both
 *         ends opted out, every sample of either direction the same; with
 *         one end, every sample after the INFO0 exchange (INFO0a's bits 14
 *         and 19, or INFO0d's bit 40, are the difference), and 3200 */
#include <stdio.h>
#include <inttypes.h>
#include "test.h"
#include "v90link.h"

#define MS(x) ((int64_t)(x) * 8)

#define NCASES 6
#define CASE_RATES_MU 1
#define CASE_RATES_A  2
#define CASE_V92      3
#define CASE_LINES    4
#define CASE_RENEG    5
#define CASE_SAME     6

static vl_t L;

/* FNV-1a over 16-bit samples; `after` from the caller's first Tone A
 * reversal (the INFO0 exchange over at both ends) */
typedef struct { uint32_t all, after; int on; } hh_t;
static void hh_init(hh_t *h) { h->all = h->after = 2166136261u; h->on = 0; }
static void hh(hh_t *h, int16_t s)
{
    h->all = (h->all ^ (uint16_t)s) * 16777619u;
    if (h->on) h->after = (h->after ^ (uint16_t)s) * 16777619u;
}

/* what a call came to */
typedef struct { int ok, sr_a, sr_o, up, down; int64_t bu, bd, fu, fd; } res_t;

/* 33600 past the rule: our MP's ceiling set to it (as v34dx's tests set
 * theirs, test_v34_3429 force_n), between TRN2d's measure and the MP's
 * second sequence; 0: the rule's */
static int force_n;

static void tick(vl_t *l, hh_t *ho, hh_t *hr)
{
    vl_tick(l);
    if (force_n && (l->ans.phase == ANS_P3 || l->ans.phase == ANS_V90) && l->ans.p34.state == P34_MP
        && !l->ans.p34.in_reneg && l->ans.p34.mp.max_rate != force_n) {
        l->ans.p34.mp.max_rate = (uint8_t)force_n;
        (void)v90tx_set_mp(&l->ans.p34.tx, &l->ans.p34.mp);
    }
    if (ho) {
        if (!ho->on && l->org.phase == ORIG_V90 && l->org.e.v90.p2.state != P2L_A_INFO0) ho->on = hr->on = 1;   /* (orig_t) */
        hh(ho, l->last_tx); hh(hr, l->last_rx);
    }
}

/* the digital modem in data mode: answer_t, or p2d + p34d (cfg.full 0) */
static int d_moving(vl_t *l) { return l->cfg.full ? answer_moving(&l->ans) : l->dstate == 1 && l->p34.state == P34_DATA; }
static const p34d_t *d_p34(const vl_t *l) { return l->cfg.full ? &l->ans.p34 : &l->p34; }
/* the caller: orig_t (V.8 first), or v90a_t alone (cfg.caller_orig 0: with
 * p2d + p34d, which have no V.8) */
static int c_failed(const vl_t *l) { return l->cfg.caller_orig ? l->org.phase == ORIG_FAILED : l->va.state == V90A_ENDED; }
static int c_moving(vl_t *l) { return l->cfg.caller_orig ? orig_moving(&l->org) && l->org.phase == ORIG_V90 : l->va.state == V90A_DATA; }
static const v90a_t *c_v90(const vl_t *l) { return l->cfg.caller_orig ? &l->org.e.v90 : &l->va; }

static void base(vl_cfg *c, uint32_t seed)
{
    memset(c, 0, sizeof *c);
    c->loop_km = 2; c->noise_dbm0 = -75; c->ppm = 20; c->phase = 0.3; c->echo_db = -16;
    c->up_loss_db = 6; c->up_noise_dbm0 = -70; c->full = 1; c->caller_orig = 1; c->seed = seed;
}

/* c's call to data mode (limit 40 s), then data_ms of data both ways,
 * every bit checked; ans_cfg: the answerer's PCM upstream off (V.92 with
 * the V.34 upstream) when no_pcm_up */
static void call(const vl_cfg *c, int no_pcm_up, int32_t data_ms, res_t *o, hh_t *ho, hh_t *hr)
{
    vl_t *l = &L;
    int64_t d0, u0, f0d, f0u, e;
    memset(o, 0, sizeof *o);
    vl_init(l, c);
    if (no_pcm_up) l->ans.pcm_up = 0;
    if (ho) { hh_init(ho); hh_init(hr); }
    while (l->k < MS(40000) && !(c_moving(l) && d_moving(l)) && !c_failed(l))
        tick(l, ho, hr);
    if (!c_moving(l) || !d_moving(l)) return;
    o->sr_a = d_p34(l)->cfg.sym_rate; o->sr_o = c_v90(l)->p2.sym_rate;
    o->up = c_v90(l)->up_rate; o->down = c_v90(l)->down_rate;
    e = l->k + MS(300); while (l->k < e) tick(l, ho, hr);       /* the first bits settle in */
    d0 = l->down.got; u0 = l->up.got; f0d = l->down.fails; f0u = l->up.fails;
    e = l->k + MS(data_ms); while (l->k < e && !c_failed(l)) tick(l, ho, hr);
    o->bd = l->down.got - d0; o->bu = l->up.got - u0;
    o->fd = l->down.fails - f0d; o->fu = l->up.fails - f0u;
    o->ok = c_moving(l) && d_moving(l);
}

static void print_res(const char *name, const res_t *o)
{
    printf("  %-34s %4d %4d %6d %6d  %8" PRId64 " %3" PRId64 "  %8" PRId64 " %3" PRId64 "\n",
           name, o->sr_o, o->sr_a, o->up, o->down, o->bu, o->fu, o->bd, o->fd);
}

/* data mode at 3429 both ends, every bit right, for data_ms */
static void good_3429(const res_t *o, int32_t data_ms)
{
    CHECK(o->ok);
    CHECK_EQ_I(o->sr_a, 3429);
    CHECK_EQ_I(o->sr_o, 3429);
    CHECK(o->bu > (int64_t)o->up * (data_ms / 1000 - 1));
    CHECK(o->bd > (int64_t)o->down * (data_ms / 1000 - 1));
    CHECK_EQ_I(o->fu, 0);
    CHECK_EQ_I(o->fd, 0);
}

/* ---- 1, 2: every upstream rate ---- */
static void rates(int alaw)
{
    int n;
    printf("every upstream rate at 3429, %s, 3 s of data (sym: caller, answerer)\n", alaw ? "A-law" : "mu-law");
    printf("  %-34s %4s %4s %6s %6s  %8s %3s  %8s %3s\n", "ceiling", "sym", "", "up", "down", "bits up", "bad", "bits dn", "bad");
    for (n = 2; n <= 14; n++) {
        vl_cfg c;
        res_t o;
        char name[48];
        base(&c, (uint32_t)(40 + n));
        c.alaw = alaw;
        c.max_up = n < 14 ? n * 2400 : 0;
        force_n = n == 14 ? 14 : 0;
        call(&c, 0, 3000, &o, NULL, NULL);
        force_n = 0;
        snprintf(name, sizeof name, "%d%s", n * 2400, n == 14 ? " (our MP past the rule)" : "");
        print_res(name, &o);
        good_3429(&o, 3000);
        CHECK_EQ_I(o.up, n * 2400);
    }
}

/* ---- 3: V.92 with the V.34 upstream ---- */
static void v92(void)
{
    int alaw;
    printf("V.92 both ends, the V.34 upstream (the answerer's PCM upstream off), 3 s of data\n");
    for (alaw = 0; alaw <= 1; alaw++) {
        vl_cfg c;
        res_t o;
        base(&c, 61 + (uint32_t)alaw);
        c.alaw = alaw; c.v92 = 1; c.caller_v92 = 1;
        call(&c, 1, 3000, &o, NULL, NULL);
        print_res(alaw ? "A-law" : "mu-law", &o);
        good_3429(&o, 3000);
        CHECK(L.ans.v92_both);
        CHECK(o.up >= 26400);
    }
}

/* ---- 4: lines ---- */
static void lines(void)
{
    vl_cfg c;
    res_t o;
    printf("lines at 3429\n");
    base(&c, 71); c.ppm = 100;
    call(&c, 0, 20000, &o, NULL, NULL);
    print_res("+100 ppm, 20 s of data", &o);
    good_3429(&o, 20000);
    base(&c, 72); c.ppm = -100; c.alaw = 1;
    call(&c, 0, 20000, &o, NULL, NULL);
    print_res("-100 ppm, A-law, 20 s of data", &o);
    good_3429(&o, 20000);
    base(&c, 73); c.loop_km = 6; c.noise_dbm0 = -65;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("6 km, -65 dBm0", &o);
    CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
    CHECK_EQ_I(o.sr_a, o.sr_o);
    /* a line that falls off at the top (sim/v92chan's response, its 3750
     * Hz tone 8.7 dB under the band): INFO1d projects 3429 under 3200
     * (p2d.c, P2D_3429_TILT_DB10), the caller takes 3200, and the call is
     * the opt-out's but for the INFO0 bits and INFO1d's 3429 entry */
    {
        res_t o3;
        base(&c, 76); c.up_line = 1;
        call(&c, 0, 3000, &o, NULL, NULL);
        print_res("v92chan's response up", &o);
        CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
        CHECK_EQ_I(o.sr_a, 3200);
        CHECK(L.ans.p2.info1d.sr[5].max_rate > 0 && L.ans.p2.info1d.sr[5].max_rate < L.ans.p2.info1d.sr[4].max_rate);
        c.no3429 = 3;
        call(&c, 0, 3000, &o3, NULL, NULL);
        print_res("  ... opted out", &o3);
        CHECK_EQ_I(o.up, o3.up); CHECK_EQ_I(o.down, o3.down);
    }
    /* the same top, the line so noisy (-28 dBm0 upstream) that 3000 and
     * 3200 project 1: 3429 projects 0, "cannot be used", where 1 would be
     * a tie the caller breaks for 3429 (review of 0.9.0) */
    {
        vl_t *l = &L;
        base(&c, 77); c.up_line = 1; c.up_noise_dbm0 = -28; c.full = 0; c.caller_orig = 0; c.d3429 = 1;
        vl_init(l, &c);
        while (l->k < MS(30000) && l->p2.state != P2D_DONE && l->p2.state != P2D_FAILED && l->va.state != V90A_ENDED) vl_tick(l);
        printf("  v92chan's response, upstream noise -28 dBm0: INFO1d 3000 %d, 3200 %d, 3429 %d; INFO1a's rate %d\n",
               l->p2.info1d.sr[3].max_rate, l->p2.info1d.sr[4].max_rate, l->p2.info1d.sr[5].max_rate, l->va.p2.sym_rate);
        CHECK_EQ_I(l->p2.state, P2D_DONE);
        CHECK_EQ_I(l->p2.info1d.sr[4].max_rate, 1);
        CHECK_EQ_I(l->p2.info1d.sr[5].max_rate, 0);
        CHECK(l->va.p2.sym_rate == 3000 || l->va.p2.sym_rate == 3200);
    }
    /* the p2d + p34d pair: 3429 offered (d3429), and not (their mask as
     * before 0.9.0: 3000 and 3200, INFO0d's bit 40 0) */
    base(&c, 74); c.full = 0; c.caller_orig = 0; c.d3429 = 1;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("p2d + p34d, 3429 offered", &o);
    good_3429(&o, 3000);
    CHECK_EQ_I(L.va.p2.info0d.up3429, 1);
    CHECK(L.p2.info1d.sr[5].max_rate > 0);
    base(&c, 74); c.full = 0; c.caller_orig = 0;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("p2d + p34d, 3429 not offered", &o);
    CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
    CHECK_EQ_I(o.sr_a, 3200); CHECK_EQ_I(o.sr_o, 3200);
    CHECK_EQ_I(L.va.p2.info0d.up3429, 0);
    CHECK_EQ_I(L.p2.info1d.sr[5].max_rate, 0);
    /* a caller that has 3429 but says neither bit 14 nor 19: INFO1d
     * projects nothing for it, and 3200 */
    base(&c, 75); c.full = 0; c.caller_orig = 0; c.d3429 = 1; c.no3429 = 2;
    call(&c, 0, 3000, &o, NULL, NULL);
    print_res("p2d + p34d, the caller without 3429", &o);
    CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
    CHECK_EQ_I(o.sr_a, 3200);
    CHECK_EQ_I(L.va.p2.info0d.up3429, 1);
    CHECK_EQ_I(L.p2.info1d.sr[5].max_rate, 0);
}

/* ---- 5: renegotiation and retrain at 3429 ---- */
static void renegs(void)
{
    static const char *const what[4] = { "our renegotiation", "the caller's renegotiation",
                                         "our retrain", "the caller's retrain" };
    int k;
    printf("renegotiation and retrain at 3429, 3 s of data after\n");
    for (k = 0; k < 4; k++) {
        vl_cfg c;
        vl_t *l = &L;
        res_t o;
        int64_t t0, d0, u0, f0d, f0u, e;
        base(&c, 81 + (uint32_t)k);
        call(&c, 0, 1000, &o, NULL, NULL);
        CHECK(o.ok);
        CHECK_EQ_I(o.sr_a, 3429);
        switch (k) {
        case 0: CHECK_EQ_I(p34d_renegotiate(&l->ans.p34), 0); break;
        case 1: CHECK_EQ_I(orig_renegotiate(&l->org, 0), 0); break;
        case 2: CHECK_EQ_I(p34d_retrain(&l->ans.p34), 0); break;
        default: CHECK_EQ_I(orig_retrain(&l->org), 0); break;
        }
        t0 = l->k;
        /* out of data mode, and back */
        while (l->k < t0 + MS(2000) && orig_moving(&l->org) && answer_moving(&l->ans)) tick(l, NULL, NULL);
        while (l->k < t0 + MS(40000) && !(orig_moving(&l->org) && answer_moving(&l->ans)) && l->org.phase != ORIG_FAILED)
            tick(l, NULL, NULL);
        e = l->k + MS(300); while (l->k < e) tick(l, NULL, NULL);
        d0 = l->down.got; u0 = l->up.got; f0d = l->down.fails; f0u = l->up.fails;
        e = l->k + MS(3000); while (l->k < e && l->org.phase != ORIG_FAILED) tick(l, NULL, NULL);
        o.ok = orig_moving(&l->org) && answer_moving(&l->ans) && l->org.phase == ORIG_V90;
        o.sr_a = l->ans.p34.cfg.sym_rate; o.sr_o = l->org.e.v90.p2.sym_rate;
        o.up = l->org.bitrate; o.down = l->org.rx_bitrate;
        o.bd = l->down.got - d0; o.bu = l->up.got - u0; o.fd = l->down.fails - f0d; o.fu = l->up.fails - f0u;
        print_res(what[k], &o);
        good_3429(&o, 3000);
        CHECK_EQ_I(orig_retrains(&l->org), k >= 2 ? 1 : 0);
    }
}

/* ---- 6: the opt-out ---- */
/* origin/main 9a2e56b's calls (before 0.9.0) on these lines and seeds:
 * the caller's transmit and what it heard, every sample and after the
 * INFO0 exchange; mu-law, A-law */
static const uint32_t OLD[2][4] = {
    { 0x572d34afu, 0x01676ef2u, 0xfa5d62afu, 0x91eb3220u },
    { 0xb888c764u, 0xd41d7e28u, 0xe1e5fd64u, 0xd6fc2171u },
};

static void same(void)
{
    static const char *const who[4] = { "default (3429)", "the answerer opted out", "the caller opted out", "both opted out" };
    int alaw, w;
    printf("the opt-out against 9a2e56b's calls (hashes: caller tx, heard; all, after INFO0)\n");
    for (alaw = 0; alaw <= 1; alaw++) {
        for (w = 0; w < 4; w++) {
            vl_cfg c;
            res_t o;
            hh_t ho, hr;
            base(&c, 91 + (uint32_t)alaw);
            c.alaw = alaw; c.no3429 = w;
            call(&c, 0, 3000, &o, &ho, &hr);
            printf("  %-6s %-24s %4d %6d %6d  %08" PRIx32 " %08" PRIx32 " %08" PRIx32 " %08" PRIx32 "\n", alaw ? "A-law" : "mu-law",
                   who[w], o.sr_a, o.up, o.down, ho.all, hr.all, ho.after, hr.after);
            CHECK(o.ok); CHECK_EQ_I(o.fu, 0); CHECK_EQ_I(o.fd, 0);
            CHECK_EQ_I(o.sr_a, w ? 3200 : 3429);
            CHECK_EQ_I(o.sr_o, o.sr_a);
            if (w == 0) continue;
            if (w == 3) { CHECK_EQ_I(ho.all, OLD[alaw][0]); CHECK_EQ_I(hr.all, OLD[alaw][1]); }
            else { CHECK(ho.all != OLD[alaw][0] || hr.all != OLD[alaw][1]); }
            CHECK_EQ_I(ho.after, OLD[alaw][2]);
            CHECK_EQ_I(hr.after, OLD[alaw][3]);
        }
    }
}

int main(int argc, char **argv)
{
    const int only = t_case_arg(argc, argv, NCASES);
    if (T_CASE(only, CASE_RATES_MU)) rates(0);
    if (T_CASE(only, CASE_RATES_A)) rates(1);
    if (T_CASE(only, CASE_V92)) v92();
    if (T_CASE(only, CASE_LINES)) lines();
    if (T_CASE(only, CASE_RENEG)) renegs();
    if (T_CASE(only, CASE_SAME)) same();
    T_REPORT("test_v90_3429");
}
