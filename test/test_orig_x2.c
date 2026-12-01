/* The x2 calling side (modem/x2c through orig_t) against the library's own
 * x2 answerer (answer_t, ANS_MODE_X2), closed loop on a digital line: the
 * answerer's octets reach the caller as the codec's values (through the
 * network's pad when a test puts one in, a transcoder, white noise), the
 * caller's samples reach the answerer through the network codec. Data both
 * ways is HDLC frames with their FCS (a V.42 link's framing), counted good
 * or bad at each end. 0.8.0 C2 (Phase 1 and 2), C3 (to data). */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/orig.h"
#include "../modem/answer.h"
#include "../modem/x2c.h"
#include "../modem/v21.h"
#include "../modem/v8msg.h"
#include "../modem/pcmenc.h"
#include "../v90/v90_pcm.h"
#include "../sim/g711.h"

#define DL 8192

static answer_t A;
static orig_t O;

/* ---- HDLC frames as data: 32 octets, a counter, the FCS ---- */
typedef struct {
    /* send */
    uint8_t fb[40 * 8 + 64]; int fn, fpos, ones, flags; uint32_t seq;
    /* receive */
    unsigned sh; int rones, rn; uint8_t rb[64]; int rbits;
    long good, bad, sent;
} hdlc_t;
static hdlc_t HA, HO;          /* the answerer's data, the caller's */

static uint16_t fcs16(const uint8_t *p, int n)
{
    uint16_t f = 0xffff;
    int i, k;
    for (i = 0; i < n; i++) { f ^= p[i]; for (k = 0; k < 8; k++) f = (f & 1) ? (uint16_t)((f >> 1) ^ 0x8408) : (uint16_t)(f >> 1); }
    return f;
}
static void h_frame(hdlc_t *h)
{
    uint8_t oc[34];
    uint16_t f;
    int i, k;
    for (i = 0; i < 32; i++) oc[i] = (uint8_t)(h->seq * 7 + (uint32_t)i * 13);
    oc[0] = (uint8_t)h->seq; oc[1] = (uint8_t)(h->seq >> 8);
    f = (uint16_t)~fcs16(oc, 32);
    oc[32] = (uint8_t)f; oc[33] = (uint8_t)(f >> 8);
    h->fn = 0; h->fpos = 0;
    for (i = 0; i < 34; i++) for (k = 0; k < 8; k++) h->fb[h->fn++] = (uint8_t)((oc[i] >> k) & 1);
    h->seq++; h->sent++;
}
static int h_get(void *u)
{
    hdlc_t *h = (hdlc_t *)u;
    int b;
    if (h->ones == 5) { h->ones = 0; return 0; }       /* the stuffed zero, the frame's last too */
    if (h->fpos >= h->fn) {
        /* a flag between frames, then the next frame */
        if (h->flags < 8) { b = (0x7e >> h->flags) & 1; if (++h->flags == 8) h_frame(h); h->ones = 0; return b; }
        h->flags = 0;
        return h_get(u);
    }
    b = h->fb[h->fpos++];
    h->ones = b ? h->ones + 1 : 0;
    if (h->fpos >= h->fn) h->flags = 0;
    return b;
}
static void h_put(void *u, int bit)
{
    hdlc_t *h = (hdlc_t *)u;
    h->sh = ((h->sh << 1) | (unsigned)(bit & 1)) & 0xff;
    if ((h->sh & 0xff) == 0x7e) {
        /* a flag ends a frame: the bits before its own seven */
        int nb = h->rbits - 7;
        if (nb >= 34 * 8 && nb % 8 == 0 && nb <= 64 * 8) {
            if (fcs16(h->rb, nb / 8) == 0xf0b8) h->good++; else h->bad++;
        } else if (nb > 16) h->bad++;
        h->rbits = 0; h->rones = 0;
        memset(h->rb, 0, sizeof h->rb);
        return;
    }
    if (bit) h->rones++;
    else { if (h->rones == 5) { h->rones = 0; return; } h->rones = 0; }    /* destuff */
    if (h->rones > 6) { h->rbits = 0; return; }                              /* abort / idle */
    if (h->rbits < 64 * 8) h->rb[h->rbits >> 3] |= (uint8_t)((bit & 1) << (h->rbits & 7));
    h->rbits++;
}

/* ---- the line ---- */
typedef struct {
    int alaw, pad, transcode;   /* the line's law; the network's pad on the downstream (mu-law,
                                   0 1 2); an A -> mu -> A transcoder on it */
    double noise;               /* white noise below each direction's level, dB; 0 none */
    int d_ac, d_ca;             /* one-way delays, samples */
    int sw45;                   /* the answerer ends its record 45 ms after its first one,
                                   E heard or not (Review Focus 3: x2tx_go) */
    int corrupt_rstart;         /* the downstream of a rate change's start segment corrupted */
    int mute_up;                /* the caller's upstream muted from data mode (ms; 0 none) */
    unsigned amodes, oopts;
    int up31, max_rx;
} lcfg_t;
static lcfg_t LC;
typedef struct {
    uint8_t down[DL];
    int16_t up[DL];
    long n;
    uint32_t rng;
    long sw_at, sw_done, rec_at;
    int sw_got_e;
    long data_at, mute_until;
} link_t;
static link_t L;
/* the caller's samples as sent, for the V.8 checks */
#define TXN (8000L * 8)
static int16_t otx[TXN];

static double gauss(void)
{
    double u1, u2;
    L.rng = L.rng * 1664525u + 1013904223u; u1 = ((L.rng >> 8) + 1.0) / 16777217.0;
    L.rng = L.rng * 1664525u + 1013904223u; u2 = ((L.rng >> 8) + 1.0) / 16777217.0;
    return sqrt(-2.0 * log(u1)) * cos(6.283185307179586 * u2);
}

static uint8_t pad_of(uint8_t o, int m)
{
    static const int32_t gain[3] = { 32768, 23198, 16423 };
    int32_t v, a;
    if (m <= 0 || m > 2) return o;
    v = ulaw_to_linear(o);
    a = v < 0 ? -v : v;
    a = (int32_t)(((int64_t)a * gain[m] + 16384) >> 15);
    return linear_to_ulaw(v < 0 ? -a : a);
}

static void start(unsigned amodes, unsigned omodes, unsigned oopts, int alaw)
{
    answer_cfg ac;
    orig_cfg oc;
    memset(&L, 0, sizeof L);
    L.rng = 12345u; L.sw_at = L.rec_at = L.data_at = -1;
    LC.alaw = alaw;
    if (!LC.d_ac) LC.d_ac = 40;
    if (!LC.d_ca) LC.d_ca = 44;
    memset(L.down, alaw ? 0xd5 : 0xff, sizeof L.down);
    memset(&HA, 0, sizeof HA); memset(&HO, 0, sizeof HO);
    memset(&A, 0, sizeof A);
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = amodes | LC.amodes; ac.getbit = h_get; ac.putbit = h_put; ac.user = &HA;
    answer_init(&A, &ac);
    if (alaw) { p2d_cfg p = A.p2cfg; p.alaw = 1; answer_v90_cfg(&A, &p); }
    answer_v90_line(&A, 0, 0, 0);
    if (LC.up31) answer_x2_up31200(&A, 1);
    memset(&oc, 0, sizeof oc);
    oc.level = 3000; oc.modes = omodes; oc.opts = oopts | LC.oopts; oc.echo_delay = 0;
    oc.law = alaw ? 2 : 1; oc.max_rx_bps = LC.max_rx;
    oc.getbit = h_get; oc.putbit = h_put; oc.user = &HO;
    orig_init(&O, &oc);
}

static void step(void)
{
    long n = L.n;
    int16_t up = L.up[(n - LC.d_ca) & (DL - 1)], otx_s;
    double v;
    uint8_t arx, atx, d;
    if (LC.noise > 0) up = (int16_t)lround(up + 3000.0 * pow(10.0, -LC.noise / 20) * gauss());
    arx = pcm_encode(LC.alaw, up);
    atx = answer_tick_pcm(&A, arx);
    /* Review Focus 3: the server's switch 45 ms after its first record */
    if (LC.sw45 && A.phase == ANS_X2) {
        if (L.rec_at < 0 && A.u.x2.state == X2D_REC) L.rec_at = n;
        if (L.rec_at >= 0 && !L.sw_done && n >= L.rec_at + 360 && A.u.x2.state == X2D_REC) {
            L.sw_got_e = A.u.x2.got_e;
            x2tx_go(&A.u.x2.tx); A.u.x2.e_sent = 1; L.sw_done = 1; L.sw_at = n;
        }
    }
    d = atx;
    if (LC.pad) d = pad_of(d, LC.pad);
    if (LC.transcode) d = linear_to_alaw(ulaw_to_linear(linear_to_ulaw(alaw_to_linear(d))));
    if (LC.corrupt_rstart && A.phase == ANS_X2 && A.u.x2.tx.seg == X2TX_START && A.u.x2.tx.again && (n & 1))
        d ^= 0x80;
    L.down[n & (DL - 1)] = d;
    v = (double)v90_octet_linear(LC.alaw, L.down[(n - LC.d_ac) & (DL - 1)]);
    if (LC.noise > 0) v += 3772.0 * pow(10.0, -LC.noise / 20) * gauss();
    otx_s = orig_tick(&O, (int16_t)lround(v < -32768 ? -32768 : v > 32767 ? 32767 : v));
    if (O.connected && L.data_at < 0) L.data_at = n;
    if (LC.mute_up && L.data_at >= 0 && L.mute_until == 0) L.mute_until = n + 8L * LC.mute_up;
    /* (until the server begins its retrain: our Tone A must reach it) */
    if (L.mute_until > 0 && n < L.mute_until && !(A.phase == ANS_X2 && A.u.x2.in_rt)) otx_s = 0;
    else if (L.mute_until > 0) L.mute_until = -1;
    L.up[n & (DL - 1)] = otx_s;
    if (n < TXN) otx[n] = otx_s;
    L.n++;
}

static void run(long ms) { long lim = L.n + 8L * ms; while (L.n < lim && O.phase != ORIG_FAILED) step(); }
/* run until both ends move data (or ms), then ms_more of data */
static int to_data(long ms)
{
    long lim = L.n + 8L * ms;
    while (L.n < lim && O.phase != ORIG_FAILED && A.phase != ANS_FAILED && !(orig_moving(&O) && answer_moving(&A))) step();
    return orig_moving(&O) && answer_moving(&A);
}
static void lc_reset(void) { memset(&LC, 0, sizeof LC); }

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
    lc_reset();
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
    lc_reset();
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
    lc_reset();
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


/* ---- C3: to data, the rate change, retrains, A-law ---- */

#define X2A (ANS_MODE_V90 | V8_MOD_V34 | V8_MOD_V22 | V8_MOD_V21 | ANS_MODE_X2)
#define X2O (V8_MOD_V34 | ORIG_MODE_X2)

static void report(const char *what)
{
    printf("  %s: caller phase %d x2 %d err %d, %d down / %d up; answerer %d x2d %d err %d %d/%d; "
           "frames caller %ld/%ld bad, answerer %ld/%ld bad; %.2f s\n", what, (int)O.phase,
           O.phase == ORIG_X2 ? (int)O.e.x2.state : -1, O.phase == ORIG_X2 || O.modulation == ORIG_MOD_X2 ? O.e.x2.error : 0,
           O.rx_bitrate, O.bitrate, (int)A.phase, A.phase == ANS_X2 ? (int)A.u.x2.state : -1,
           A.phase == ANS_X2 ? A.u.x2.error : 0, A.bitrate, A.rx_bitrate, HO.good, HO.bad, HA.good, HA.bad, L.n / 8000.0);
}

/* data for ms: frames counted from here; returns the good frames each way */
static void data_for(long ms, long *good_o, long *good_a, long *bad_o, long *bad_a)
{
    long go = HO.good, ga = HA.good, bo = HO.bad, ba = HA.bad;
    run(ms);
    *good_o = HO.good - go; *good_a = HA.good - ga; *bad_o = HO.bad - bo; *bad_a = HA.bad - ba;
}

/* a call to data and some seconds of it; the frames each way checked */
static int call_ok(const char *what, long ms_data, int want_down, int want_up)
{
    long go, ga, bo, ba;
    int ok = to_data(40000);
    CHECK(ok);
    if (!ok) { report(what); return 0; }
    run(200);                       /* a frame cut by the restart ends here */
    data_for(ms_data, &go, &ga, &bo, &ba);
    report(what);
    printf("    in %ld ms of data: caller got %ld good / %ld bad, answerer %ld good / %ld bad\n", ms_data, go, bo, ga, ba);
    CHECK(orig_moving(&O) && answer_moving(&A));
    CHECK(go >= 100 && ga >= 100);
    CHECK(bo == 0 && ba == 0);
    if (want_down) CHECK_EQ_I(O.rx_bitrate, want_down);
    if (want_up) CHECK_EQ_I(O.bitrate, want_up);
    CHECK_EQ_I(A.bitrate, O.rx_bitrate);
    CHECK_EQ_I(A.rx_bitrate, O.bitrate);
    return 1;
}

static void data_index1(void)
{
    lc_reset(); LC.max_rx = 32000;          /* index 1 and no rate change */
    start(X2A, X2O, 0, 0);
    call_ok("index 1", 3000, 32000, 28800);
    CHECK_EQ_I(O.modulation, ORIG_MOD_X2);
    CHECK_EQ_I(A.modulation, ANS_MOD_X2);
}

static void fall_forward(void)
{
    lc_reset(); LC.max_rx = 54666;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(3000);                               /* our rate change 2 s into data */
    CHECK(to_data(10000));
    call_ok("fall forward", 3000, 54666, 28800);
    CHECK_EQ_I(O.e.x2.renegs, 1);
    CHECK_EQ_I(O.e.x2.index, 14);
}

static void pad3(void)
{
    lc_reset(); LC.pad = 1; LC.max_rx = 48000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000)); run(3000); CHECK(to_data(10000));
    call_ok("pad 3 dB", 3000, 0, 28800);
    CHECK_EQ_I(O.e.x2.pad, 1);
    CHECK_EQ_I(A.u.x2.pad_mode, 1);
}

static void pad6(void)
{
    lc_reset(); LC.pad = 2; LC.max_rx = 48000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000)); run(3000); CHECK(to_data(10000));
    call_ok("pad 6 dB", 3000, 0, 28800);
    CHECK_EQ_I(O.e.x2.pad, 2);
    CHECK_EQ_I(A.u.x2.pad_mode, 2);
}

static void up28800_default(void)
{
    lc_reset(); LC.max_rx = 32000; LC.oopts = X2C_OPT_UP31200;   /* ours asks; the record (F33C) holds it */
    start(X2A, X2O, 0, 0);
    call_ok("F33C, our option", 2000, 32000, 28800);
    CHECK_EQ_I(O.e.x2.rec_up_n, 12);
}

static void up31200(void)
{
    lc_reset(); LC.max_rx = 32000; LC.up31 = 1; LC.oopts = X2C_OPT_UP31200; LC.noise = 42;
    start(X2A, X2O, 0, 0);
    call_ok("F37C, our option, 42 dB", 2000, 32000, 31200);
    printf("    the line by our measure: N %d\n", O.e.x2.line_n);
    lc_reset(); LC.max_rx = 32000; LC.up31 = 1; LC.noise = 42;
    start(X2A, X2O, 0, 0);
    call_ok("F37C, without our option", 2000, 32000, 28800);
    lc_reset(); LC.max_rx = 32000; LC.up31 = 1; LC.oopts = X2C_OPT_UP31200; LC.noise = 35;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    report("F37C, our option, 35 dB");
    printf("    the line by our measure: N %d (%d bit/s)\n", O.e.x2.line_n, O.e.x2.line_n * 2400);
    CHECK(O.bitrate > 0 && O.bitrate <= O.e.x2.line_n * 2400);
    CHECK(O.bitrate < 31200);
}

/* Review Focus 3: a server that ends its record 45 ms after it began,
 * whether it has heard our E or not; 50 ms each way */
static void record_switch(void)
{
    lc_reset(); LC.max_rx = 32000; LC.sw45 = 1; LC.d_ac = 400; LC.d_ca = 400;
    start(X2A, X2O, 0, 0);
    call_ok("the switch without our E", 3000, 32000, 28800);
    CHECK(L.sw_done);
    CHECK_EQ_I(L.sw_got_e, 0);          /* the server had not heard our E */
    printf("    the server switched at %.3f s without our E\n", L.sw_at / 8000.0);
}

static void our_retrain(void)
{
    lc_reset(); LC.max_rx = 32000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(1000);
    CHECK_EQ_I(orig_retrain(&O), 0);
    run(200);
    CHECK(orig_retraining(&O));
    call_ok("after our retrain", 3000, 32000, 28800);
    CHECK_EQ_I(O.e.x2.retrains, 1); CHECK_EQ_I(O.e.x2.retrains_ours, 1);
    CHECK_EQ_I(A.u.x2.rt_far, 1);
}

static void server_retrain(void)
{
    lc_reset(); LC.max_rx = 32000; LC.amodes = ANS_MODE_X2_SERVER_RT; LC.mute_up = 1500;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(4000);
    call_ok("after the server's retrain", 3000, 32000, 28800);
    CHECK_EQ_I(O.e.x2.retrains, 1); CHECK_EQ_I(O.e.x2.retrains_ours, 0);
    CHECK_EQ_I(A.u.x2.rt_ours, 1);
}

static void retrain_third(void)
{
    int k;
    lc_reset(); LC.max_rx = 32000;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    for (k = 0; k < 2; k++) { run(1000); CHECK_EQ_I(orig_retrain(&O), 0); run(200); CHECK(to_data(30000)); }
    run(1000);
    CHECK_EQ_I(orig_retrain(&O), 0);
    run(2000);
    report("the third retrain");
    CHECK_EQ_I(O.phase, ORIG_FAILED);
    CHECK_EQ_I(O.end, ORIG_END_RETRAIN);
    CHECK_EQ_I(O.e.x2.error, X2C_ERR_RETRAINS);
}

static void reneg_bad_b1(void)
{
    lc_reset(); LC.max_rx = 48000; LC.corrupt_rstart = 1;
    start(X2A, X2O, 0, 0);
    CHECK(to_data(40000));
    run(3000);                       /* the rate change, its start corrupted: our retrain */
    LC.corrupt_rstart = 0;
    CHECK(O.e.x2.retrains_ours == 1);
    /* back at index 1, and 2 s later our rate change again, clean now */
    CHECK(to_data(30000));
    run(3000);
    call_ok("after the bad start", 2000, 48000, 28800);
    CHECK_EQ_I(O.e.x2.renegs, 1);
}

/* D-C1, Review Focus 4: A-law at both ends */
static void alaw(void)
{
    long go, ga, bo, ba;
    lc_reset(); LC.max_rx = 48000; LC.amodes = ANS_MODE_X2_ALAW;
    start(X2A, X2O, X2C_OPT_ALAW, 1);
    CHECK(to_data(40000));
    run(3000);
    CHECK(to_data(10000));
    data_for(6000, &go, &ga, &bo, &ba);
    report("A-law");
    printf("    caller got %ld good / %ld bad frames, answerer %ld / %ld\n", go, bo, ga, ba);
    CHECK_EQ_I(O.modulation, ORIG_MOD_X2);
    CHECK(go >= 200 && ga >= 200);
    CHECK(bo == 0 && ba == 0);
    CHECK(O.e.x2.cfg.alaw);
}

/* an A -> mu -> A transcoder: the call ends in bounded time, or never
 * reports data with the downstream undecodable */
static void alaw_transcoded(void)
{
    long go, ga, bo, ba;
    lc_reset(); LC.max_rx = 48000; LC.amodes = ANS_MODE_X2_ALAW; LC.transcode = 1;
    start(X2A, X2O, X2C_OPT_ALAW, 1);
    run(60000);
    report("A-law transcoded");
    if (O.phase == ORIG_FAILED) {
        printf("    ended: %d (x2 error %d)\n", O.end, O.e.x2.error);
        CHECK(O.end == ORIG_END_X2_FAILED || O.end == ORIG_END_LOST || O.end == ORIG_END_RETRAIN);
    } else {
        data_for(2000, &go, &ga, &bo, &ba);
        printf("    still up: %ld good / %ld bad frames down\n", go, bo);
        CHECK(bo == 0);         /* data reported: it must be decodable */
    }
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*fn)(void); } cases[] = {
        { "cm_inverted", cm_inverted }, { "marker", marker }, { "not_x2_server", not_x2_server },
        { "symmetric_only", symmetric_only },
        { "data_index1", data_index1 }, { "fall_forward", fall_forward }, { "pad3", pad3 }, { "pad6", pad6 },
        { "up28800_default", up28800_default }, { "up31200", up31200 }, { "record_switch", record_switch },
        { "our_retrain", our_retrain }, { "server_retrain", server_retrain }, { "retrain_third", retrain_third },
        { "reneg_bad_b1", reneg_bad_b1 }, { "alaw", alaw }, { "alaw_transcoded", alaw_transcoded },
    };
    int ncases = (int)(sizeof cases / sizeof cases[0]), only = t_case_arg(argc, argv, ncases), i;
    for (i = 0; i < ncases; i++) {
        if (!T_CASE(only, i + 1)) continue;
        printf("%s:\n", cases[i].name);
        cases[i].fn();
    }
    T_REPORT("test_orig_x2");
}
