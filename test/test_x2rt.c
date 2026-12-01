/* x2's retrain, the server's part (modem/x2rt, spec X1), against a scripted
 * client (sim/x2rtc) over a link with a delay each way:
 *   - 560 samples of silence (octets 0xff), then Tone B;
 *   - our reversal 40 ms (320 samples) after the client's at our port, to
 *     within a block (80 samples); Tone B off 80 samples after it;
 *   - our L1 112 samples (14 ms) after the client's second reversal at our
 *     port (within a block), 1280 samples long;
 *   - the marker 0x69 on 2400 Hz: X2RT_DONE, marker 0x69; 0x4d: X2RT_FAILED
 *     (X2RT_ERR_BODY);
 *   - a client that never reverses: X2RT_FAILED within 2000 ms of our Tone
 *     B's start plus the round trip (and a block);
 *   - the same behind a 250 ms round trip (Review Focus 2: timed from what
 *     we hear) and with our own echo at -20 dB;
 * and x2rt_no_false (Review Focus 1): the data-mode Tone A detector of x2d
 * (tonedet, TONEDET_2400) over a client's V.34 upstream at 31200 (3200
 * baud, high carrier; GPA, 64 states, expanded shaping, non-linear) through
 * a mu-law codec, 60 s each of scrambled random data, all ones and V.42
 * flags, 10 seeds each (TEST_SHORT: 2 seeds, 10 s), plus line noise at -30
 * and -40 dBm0 and a click: it never fires, and its longest run of blocks
 * with the tone on stays at or below 3 (of the 6 it needs). */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/x2rt.h"
#include "../modem/tonedet.h"
#include "../modem/pcmenc.h"
#include "../modem/v34mod.h"
#include "../v34/v34.h"
#include "../v90/v90_pcm.h"
#include "../sim/x2rtc.h"
#include "../sim/g711.h"
#include "../sim/noise.h"

#define DL 4096

typedef struct {
    int state, error, marker;
    long tb_on;                 /* our first non-silent sample */
    long rev1_line, rev2_line;  /* the client's reversals at our port */
    long our_rev_line;          /* ours on the line */
    long tb_off;                /* our Tone B's off command */
    long l1_at, l1_n;           /* our L1's first sample, its length */
    long end_at;
    int  sil_ok;                /* the first 560 octets were 0xff */
} rt_out;

static x2rt_t R; static x2rtc_t C;

/* one exchange: one-way delay d samples; echo: our signal back at this
 * gain (0 none) */
static void run(int d, double echo, int marker, int no_rev, rt_out *o)
{
    static int16_t us[DL], them[DL];
    x2rtc_cfg cc;
    long n;
    int prev_l1 = 0;
    memset(us, 0, sizeof us); memset(them, 0, sizeof them);
    memset(o, 0, sizeof *o);
    o->tb_on = o->rev1_line = o->rev2_line = o->our_rev_line = o->tb_off = o->l1_at = o->end_at = -1;
    o->sil_ok = 1;
    x2rt_init(&R, 3000, 2 * d, 0);
    memset(&cc, 0, sizeof cc);
    cc.level = 3000; cc.marker = marker; cc.no_rev = no_rev;
    x2rtc_init(&C, &cc);
    for (n = 0; n < 8000L * 6; n++) {
        int i = (int)(n & (DL - 1));
        int16_t in = (int16_t)(them[(n - d) & (DL - 1)] + (int16_t)lround(echo * us[(n - 2 * d) & (DL - 1)]));
        int st0 = R.state;
        int16_t y = x2rt_tick(&R, in);
        us[i] = y;
        if (n < X2RT_SIL_N && pcm_encode(0, y) != 0xff) o->sil_ok = 0;
        if (o->tb_on < 0 && y != 0) o->tb_on = n;
        if (st0 == X2RT_TONEB && R.state == X2RT_REV_TAIL) o->our_rev_line = n + DPSK_TX_DELAY;
        if (st0 == X2RT_REV_TAIL && R.state == X2RT_WAIT_REV2) o->tb_off = n;
        if (R.state == X2RT_L1 && R.t >= R.l1_at) { if (!prev_l1) o->l1_at = n; o->l1_n++; prev_l1 = 1; }
        {
            int c0 = C.state;
            them[i] = x2rtc_tick(&C, us[(n - d) & (DL - 1)]);
            /* the client's reversals reach our port DPSK_TX_DELAY + d later */
            if (c0 == X2RTC_TONEA && C.state == X2RTC_WAIT_REV) o->rev1_line = n + DPSK_TX_DELAY + d;
            if (c0 == X2RTC_REV2 && C.state == X2RTC_TAIL) o->rev2_line = n + DPSK_TX_DELAY + d;
        }
        if (R.state == X2RT_DONE || R.state == X2RT_FAILED) { o->end_at = n; break; }
    }
    o->state = R.state; o->error = R.error; o->marker = R.marker;    /* (the body received, taken or not) */
}

static void report(const char *what, const rt_out *o)
{
    printf("  %s: state %d error %d marker %#x; our reversal %ld after the client's; Tone B off %ld after it;"
           " L1 %ld after its second, %ld samples\n", what, o->state, o->error, (unsigned)o->marker,
           o->our_rev_line - o->rev1_line, o->tb_off - (o->our_rev_line - DPSK_TX_DELAY),
           o->l1_at - o->rev2_line, o->l1_n);
}

static void exchange_tests(void)
{
    static const struct { int d; double echo; const char *what; } link[] = {
        { 37, 0, "37 samples each way" }, { 1000, 0, "250 ms round trip" }, { 37, 0.1, "our echo at -20 dB" } };
    rt_out o;
    int j;
    for (j = 0; j < 3; j++) {
        run(link[j].d, link[j].echo, 0x69, 0, &o);
        report(link[j].what, &o);
        CHECK(o.sil_ok); CHECK(o.tb_on >= X2RT_SIL_N && o.tb_on <= X2RT_SIL_N + DPSK_TX_DELAY);
        CHECK_EQ_I(o.state, X2RT_DONE); CHECK_EQ_I(o.marker, 0x69); CHECK_EQ_I(x2rt_marker(&R), 0x69);
        CHECK(o.rev1_line > 0 && o.our_rev_line > 0);
        CHECK(o.our_rev_line - o.rev1_line >= 320 - 80 && o.our_rev_line - o.rev1_line <= 320 + 80);
        CHECK_EQ_I(o.tb_off - (o.our_rev_line - DPSK_TX_DELAY), 80);
        CHECK(o.rev2_line > 0 && o.l1_at > 0);
        CHECK(o.l1_at - o.rev2_line >= 112 - 80 && o.l1_at - o.rev2_line <= 112 + 80);
        CHECK_EQ_I(o.l1_n, 1280);
    }
    /* the start-up's marker in a retrain: refused */
    run(37, 0, 0x4d, 0, &o);
    report("marker 0x4d", &o);
    CHECK_EQ_I(o.state, X2RT_FAILED); CHECK_EQ_I(o.error, X2RT_ERR_BODY); CHECK_EQ_I(R.marker, 0x4d);
    CHECK_EQ_I(x2rt_marker(&R), -1);
    /* no first reversal: the bound */
    run(37, 0, 0x69, 1, &o);
    printf("  no reversal: state %d error %d, %.3f s after Tone B began\n", o.state, o.error, (o.end_at + 1 - R.tb_at) / 8000.0);
    CHECK_EQ_I(o.state, X2RT_FAILED); CHECK_EQ_I(o.error, X2RT_ERR_REV1);
    CHECK(o.end_at + 1 - R.tb_at >= X2RT_T_REV1 + 74 && o.end_at + 1 - R.tb_at <= X2RT_T_REV1 + 74 + 80);
}

/* ---- x2rt_no_false: x2d's Tone A detector over a client's upstream ---- */

typedef struct { uint32_t s; int kind; int pos; } src_t;     /* kind 0 random, 1 ones, 2 flags */
static int src_bit(void *u)
{
    src_t *p = (src_t *)u;
    if (p->kind == 1) return 1;
    if (p->kind == 2) { int b = (0x7E >> (p->pos & 7)) & 1; p->pos++; return b; }
    p->s ^= p->s << 13; p->s ^= p->s >> 17; p->s ^= p->s << 5;
    return (int)(p->s & 1);
}

/* the longest run of blocks with the tone on, and whether it fired */
static void detect(tonedet_t *td, int16_t x, int *longest, int *fired)
{
    if (tonedet_tick(td, x)) *fired = 1;
    if (td->blocks > *longest) *longest = td->blocks;
}

static void no_false_tests(void)
{
#ifdef TEST_SHORT
    const int seeds = 2, secs = 10;
#else
    const int seeds = 10, secs = 60;
#endif
    static const char *const kname[3] = { "scrambled data", "all ones", "V.42 flags" };
    int kind, seed, worst = 0, fired_any = 0;
    for (kind = 0; kind < 3; kind++) {
        int kworst = 0;
        for (seed = 0; seed < seeds; seed++) {
            v34_cfg_t vc; v34_params_t par; v34_tx_t tx; v34mod_t mod; tonedet_t td;
            src_t src;
            int32_t g;
            long n;
            int longest = 0, fired = 0;
            double pw = 0;
            memset(&vc, 0, sizeof vc);
            vc.symbol_rate = 3200; vc.data_rate = 31200;
            vc.trellis = V34_TRELLIS_64; vc.expanded = 1; vc.nonlinear = 1; vc.scrambler = V34_GPA;
            CHECK_EQ_I(v34_params_init(&par, &vc), 0);
            g = (int32_t)v34_gain_q14(par.energy_tx_q8);
            src.s = 0x1234567u + 7919u * (uint32_t)seed; src.kind = kind; src.pos = seed;
            v34_tx_init(&tx, &par, src_bit, &src);
            (void)v34mod_init(&mod, 3200, 3, 5, 0, 3000, 0);      /* 1920 Hz, as sim/x2call */
            tonedet_init(&td, TONEDET_2400);
            for (n = 0; n < 8000L * secs; n++) {
                int16_t y;
                if (v34mod_due(&mod)) {
                    v34_pt_t pt;
                    v34_tx_symbol(&tx, &pt, NULL);
                    v34mod_put(&mod, (pt.re * g) >> 9, (pt.im * g) >> 9);
                }
                y = v34mod_tick(&mod);
                y = (int16_t)ulaw_to_linear(linear_to_ulaw(y / 2));       /* the codec, 6 dB down */
                detect(&td, y, &longest, &fired);
                pw += (double)y * y;
            }
            CHECK(sqrt(pw / (8000.0 * secs)) > 300);       /* a signal was there */
            if (longest > kworst) kworst = longest;
            fired_any |= fired;
            CHECK_EQ_I(fired, 0);
            CHECK(longest <= 3);
        }
        printf("  Tone A detector over %s at 31200, %d seeds x %d s: longest run %d blocks\n", kname[kind], seeds, secs, kworst);
        if (kworst > worst) worst = kworst;
    }
    /* line noise at -30 and -40 dBm0 (0 dBm0 = RMS 5664 in mu-law's 8159 scale x 4), and a click */
    {
        static const double dbm0[2] = { -30.0, -40.0 };
        int j;
        for (j = 0; j < 2; j++) {
            tonedet_t td; rng_t rng;
            long n;
            int longest = 0, fired = 0;
            double rms = 5664.0 * pow(10.0, dbm0[j] / 20.0);
            tonedet_init(&td, TONEDET_2400); rng_seed(&rng, 99u + (unsigned)j);
            for (n = 0; n < 8000L * 20; n++) {
                int16_t y = (int16_t)ulaw_to_linear(linear_to_ulaw((int32_t)lround(rms * rng_gauss(&rng))));
                if (n >= 8000L * 10 && n < 8000L * 10 + 6) y = (n & 1) ? 32124 : -32124;      /* the click */
                detect(&td, y, &longest, &fired);
            }
            printf("  Tone A detector over noise at %.0f dBm0 with a click: longest run %d blocks\n", dbm0[j], longest);
            CHECK_EQ_I(fired, 0); CHECK(longest <= 3);
            if (longest > worst) worst = longest;
            fired_any |= fired;
        }
    }
    printf("  x2rt_no_false: fired %d, longest run %d of %d\n", fired_any, worst, TONEDET_BLOCKS);
}

int main(void)
{
    exchange_tests();
    no_false_tests();
    T_REPORT("x2rt");
}
