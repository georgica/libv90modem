/* sim/v42xid, sim/hstxid and the xid_start modes of sim/hstcall and
 * sim/mnppeer: the Courier that calls for HST through a V.42 XID, as the
 * recording report gives it ([REC]). The library's HDLC receiver
 * (v42/v42_hdlc) checks the peer's bits here; the peer never uses it.
 *
 *   odp            its first 40 characters: DC1 even and odd parity, 8 to 16
 *                  ones between
 *   xid_frame      after two ADPs and our flags: the recorded XID command
 *                  (56 octets), 43 without the set, 38 without V.42 bis
 *   resp_set       a response with our set: got_* read, DM 01 0F at the
 *                  first flag boundary 70 ms after its closing flag, HX_OFF
 *                  113 ms after the DM's; lose_dm: the DM's FCS bad
 *   resp_no_set    no set: SABME, the UA: HX_LAPM_UP; sabme: SABME also
 *                  after a set
 *   mnp_xid_start  mnppeer's first frame LA 05 00 08; idle, LA again at 1850
 *                  and 3700 ms
 *   frx_courier    hc_ftx_courier into hc_frx at code 4: data, 4096 PRBS
 *                  bits right; its 72-symbol AB starts the receiver
 *   back_timer     hstcall xid_start: its back channel at 969 ms
 *   back_on_ab     on our AB: within 100 ms of its start; never without
 * One line per case. */
#include <stdint.h>
#include <math.h>
#include "../sim/v42xid.h"
#include "../sim/hstxid.h"
#include "../sim/mnppeer.h"
#include "../v42/v42_hdlc.h"
#include "test.h"

static double rms_db(double dbm0) { return 32124.0 / sqrt(2.0) * pow(10.0, (dbm0 - 3.17) / 20.0); }

/* ---- the answerer's bits, built here with the library's HDLC sender ---- */
static uint8_t ab[40000];
static int ab_n, ab_i;

static void a_bit(int b) { if (ab_n < (int)sizeof ab) ab[ab_n++] = (uint8_t)b; }
static void a_char(int c)
{
    int i;
    a_bit(0);
    for (i = 0; i < 8; i++) a_bit((c >> i) & 1);
    a_bit(1);
    for (i = 0; i < 8; i++) a_bit(1);
}
static void a_flags(int n)
{
    int i, b;
    for (i = 0; i < n; i++) for (b = 0; b < 8; b++) a_bit((0x7E >> b) & 1);
}
/* a frame with its flags through v42hdlc_tx */
static void a_frame(const uint8_t *f, int n)
{
    v42hdlc_tx_t t;
    int k = 0;
    v42hdlc_tx_init(&t);
    v42hdlc_tx_frame(&t, f, n, 0);
    while (v42hdlc_tx_busy(&t) && k++ < 4000) a_bit(v42hdlc_tx_bit(&t));
}
static int a_next(void) { return ab_i < ab_n ? ab[ab_i++] : 1; }

/* mark, two ADPs, then flags */
static void a_adp_flags(int nflags)
{
    int i;
    ab_n = ab_i = 0;
    for (i = 0; i < 100; i++) a_bit(1);
    for (i = 0; i < 2; i++) { a_char('E'); a_char('C'); }
    a_flags(nflags);
}

static hx_v42_t V;
static v42hdlc_rx_t R;
static uint8_t fr[300];
static long fr_end;                 /* bit (V's clock) the decoded frame ended */
static int fr_r;

/* run until the peer's next frame (or a bad one) is decoded, or max bits;
 * the answerer's bits from ab[], flags after them */
static int next_frame(long max)
{
    long i;
    for (i = 0; i < max; i++) {
        int r;
        hx_v42_rx_bit(&V, ab_i < ab_n ? a_next() : (int)((0x7E >> (i & 7)) & 1));
        r = v42hdlc_rx_bit(&R, hx_v42_tx_bit(&V));
        if ((i & 0x7FF) == 0) hx_v42_tick(&V, 1);
        if (r > 0 || r == V42HDLC_RX_BAD_FCS) {
            fr_r = r;
            if (r > 0) memcpy(fr, R.buf, (size_t)r);
            fr_end = V.txb;
            return r;
        }
    }
    return 0;
}

static void odp(void)
{
    hx_v42_cfg c;
    int i, ch = 0, gap = 0, prev_ok = 1, nch = 0, bad = 0, gap_bad = 0;
    hx_v42_defaults(&c);
    hx_v42_init(&V, &c);
    for (i = 0; i < 40 * 18 + 20 && nch < 40; i++) {
        int b = hx_v42_tx_bit(&V);
        (void)prev_ok;
        if (gap >= 0 && b == 1) { gap++; continue; }
        if (gap >= 0 && b == 0) {
            if (nch > 0 && (gap - 1 < 8 || gap - 1 > 16)) gap_bad++;   /* the stop bit, then the ones */
            gap = -1; ch = 0; prev_ok = 0;
            continue;
        }
        ch |= b << (-gap - 1);
        if (--gap == -9) {
            if (ch != ((nch & 1) ? 0x91 : 0x11)) bad++;
            nch++;
            gap = 0;
        }
    }
    CHECK_EQ_I(nch, 40);
    CHECK_EQ_I(bad, 0);
    CHECK_EQ_I(gap_bad, 0);
    printf("odp: 40 characters, 0x11 and 0x91 alternating (%d wrong), gaps of 8..16 ones (%d not)\n", bad, gap_bad);
}

static int xid_len(int no_set, int no_comp, uint8_t *out)
{
    hx_v42_cfg c;
    int r;
    hx_v42_defaults(&c);
    c.no_set = no_set; c.no_comp = no_comp;
    hx_v42_init(&V, &c);
    v42hdlc_rx_init(&R);
    a_adp_flags(4000);
    r = next_frame(20000);
    if (r > 0 && out) memcpy(out, fr, (size_t)r);
    return r;
}

static void xid_frame(void)
{
    uint8_t f[300];
    int n = xid_len(0, 0, f), n2, n3;
    CHECK_EQ_I(n, HX_XID_LEN);
    CHECK(n == HX_XID_LEN && memcmp(f, hx_xid_rec, HX_XID_LEN) == 0);
    CHECK_EQ_I(hx_v42_state(&V), HX_XID_WAIT);
    n2 = xid_len(1, 0, NULL);
    n3 = xid_len(0, 1, NULL);
    CHECK_EQ_I(n2, 43);
    CHECK_EQ_I(n3, 38);
    printf("xid_frame: the recorded command, %d octets, FCS good; no set %d, no V.42 bis %d\n", n, n2, n3);
}

/* our response with the set (Task 2's recorded_xid), FCS by the test */
static const uint8_t resp_set_f[] = {
    0x03, 0xAF, 0x82, 0x80, 0x00, 0x13, 0x03, 0x03, 0x8A, 0x89, 0x00, 0x05, 0x02, 0x04, 0x00,
    0x06, 0x02, 0x04, 0x00, 0x07, 0x01, 0x0F, 0x08, 0x01, 0x0F,
    0xFF, 0xFF, 0x03, 0x48, 0x53, 0x54, 0xC0, 0x02, 0x07, 0x7C, 0xF1, 0x01, 0x06 };

/* the XID out, then our response; the next frame decoded */
static int after_resp(const hx_v42_cfg *c, const uint8_t *resp, int rn)
{
    hx_v42_init(&V, c);
    v42hdlc_rx_init(&R);
    a_adp_flags(4000);
    if (next_frame(20000) != HX_XID_LEN) return -1;
    ab_n = ab_i = 0;
    a_flags(4);
    a_frame(resp, rn);
    return next_frame(20000);
}

static void resp_set(void)
{
    hx_v42_cfg c;
    int r, i, off_bit = -1;
    long start, due;
    hx_v42_defaults(&c);
    r = after_resp(&c, resp_set_f, (int)sizeof resp_set_f);
    CHECK_EQ_I(V.got_set, 1);
    CHECK_EQ_I(V.got_flags, 0x07);
    CHECK_EQ_I(V.got_rates, 0x7C);
    CHECK_EQ_I(V.got_f1, 0x06);
    CHECK_EQ_I(r, 2);
    CHECK(r == 2 && fr[0] == 0x01 && fr[1] == 0x0F);
    /* the DM's opening flag: at the first flag boundary 70 ms (168 bits) on */
    start = V.dm_end - V.fb_n;
    due = V.resp_end + 168;
    CHECK(start >= due && start < due + 8);
    for (i = 0; i < 2000 && hx_v42_state(&V) != HX_OFF; i++) { (void)hx_v42_tx_bit(&V); if (hx_v42_state(&V) == HX_OFF) off_bit = (int)V.txb; }
    CHECK_EQ_I(hx_v42_state(&V), HX_OFF);
    CHECK_NEAR(off_bit - V.dm_end, 113 * 2.4, 2.4);
    printf("resp_set: set read (flags 0x%02X, rates 0x%02X, f1 0x%02X); DM %ld bits after the response "
           "(70 ms = 168); off %ld bits after the DM\n", V.got_flags, V.got_rates, V.got_f1,
           start - V.resp_end, (long)off_bit - V.dm_end);
    c.lose_dm = 1;
    r = after_resp(&c, resp_set_f, (int)sizeof resp_set_f);
    CHECK_EQ_I(r, V42HDLC_RX_BAD_FCS);
    printf("resp_set: lose_dm: the DM's FCS fails (%d)\n", r);
}

static void resp_no_set(void)
{
    hx_v42_cfg c;
    int r, r2, i;
    static const uint8_t ua[] = { 0x03, 0x73 };
    hx_v42_defaults(&c);
    r = after_resp(&c, resp_set_f, 25);
    CHECK_EQ_I(V.got_set, 0);
    CHECK(r == 2 && fr[0] == 0x03 && fr[1] == 0x7F);
    ab_n = ab_i = 0;
    a_flags(2); a_frame(ua, 2); a_flags(2);
    for (i = 0; i < 400; i++) { hx_v42_rx_bit(&V, a_next()); (void)hx_v42_tx_bit(&V); }
    CHECK_EQ_I(hx_v42_state(&V), HX_LAPM_UP);
    c.sabme = 1;
    r2 = after_resp(&c, resp_set_f, (int)sizeof resp_set_f);
    CHECK_EQ_I(V.got_set, 1);
    CHECK(r2 == 2 && fr[0] == 0x03 && fr[1] == 0x7F);
    printf("resp_no_set: SABME, UA: LAPM up; with sabme, SABME after a set too\n");
}

static mnppeer_t P;

static void mnp_xid_start(void)
{
    mnp_peer_cfg m;
    int ms, b, nfr = 0, ok = 1;
    long at[4];
    memset(&m, 0, sizeof m);
    m.xid_start = 1; m.c0 = 1; m.c0_flags = 0x07; m.c0_rates = 0xFC; m.idle_la_ms = 1850;
    mnppeer_init(&P, &m);
    v42hdlc_rx_init(&R);
    for (ms = 0; ms < 4000; ms++) {
        int r;
        if (ms) mnppeer_tick(&P, 1);
        for (b = 0; b < 10; b++) {
            r = v42hdlc_rx_bit(&R, mnppeer_tx_bit(&P));
            if (r > 0) {
                if (nfr < 4) at[nfr] = (long)P.last_frame_ms;
                if (r != 3 || R.buf[0] != 0x05 || R.buf[1] != 0x00 || R.buf[2] != 0x08) ok = 0;
                nfr++;
            }
        }
    }
    CHECK_EQ_I(mnppeer_state(&P), MNPP_CONNECTED);
    CHECK_EQ_I(nfr, 3);
    CHECK(ok);
    CHECK(nfr >= 3 && at[0] == 0);
    CHECK(nfr >= 3 && labs(at[1] - 1850) <= 1 && labs(at[2] - 3700) <= 1);
    printf("mnp_xid_start: first frame 05 00 08; idle, %d frames, all 05 00 08, at %ld, %ld, %ld ms\n",
           nfr, nfr > 0 ? at[0] : -1, nfr > 1 ? at[1] : -1, nfr > 2 ? at[2] : -1);
}

/* PRBS9 (x^9 + x^5 + 1) for the forward channel's data */
typedef struct { unsigned r; } prbs_t;
static int prbs_bit(void *u)
{
    prbs_t *p = (prbs_t *)u;
    int b = (int)(((p->r >> 8) ^ (p->r >> 4)) & 1);
    p->r = ((p->r << 1) | (unsigned)b) & 0x1FF;
    return b;
}

static hc_ftx FT;
static hc_frx FR;

static void frx_courier(void)
{
    prbs_t pr = { 0x1FF };
    uint8_t h[16] = { 0 };
    long n, nb = 0, err = 0, checked = 0, data_at = -1;
    hc_ftx_init(&FT, rms_db(-12), prbs_bit, &pr);
    hc_ftx_courier(&FT);
    hc_frx_init(&FR, 4);
    hc_frx_ab_ms(&FR, 20);
    hc_ftx_train(&FT, 4, 0, 0);
    for (n = 0; n < 8000 * 3 && checked < 4096; n++) {
        int k, nbits = hc_frx_tick(&FR, hc_ftx_tick(&FT));
        if (data_at < 0 && hc_frx_state(&FR) == HC_FRX_DATA) data_at = n;
        for (k = 0; k < nbits; k++) {
            int b = FR.bits[k], i;
            for (i = 15; i > 0; i--) h[i] = h[i - 1];
            h[0] = (uint8_t)b;
            if (++nb > 300) { checked++; if (b != (h[9] ^ h[5])) err++; }
        }
    }
    CHECK(data_at >= 0);
    CHECK_EQ_I(checked, 4096);
    CHECK_EQ_I(err, 0);
    printf("frx_courier: the 72-symbol AB starts it; data at code 4 after %ld samples; %ld bits checked, %ld wrong\n",
           data_at, checked, err);
}

static hstcall_t HC;

/* hstcall xid_start: the first sample of its back channel (the sample after
 * the tick that started its transmitter); feed from
 * sample feed_from on our courier training at code 4 (-1 nothing) */
static long back_first(int gap_ms, long feed_from, long max)
{
    hstcall_cfg c;
    prbs_t pr = { 0x1FF };
    long n;
    hstcall_defaults(&c);
    c.xid_start = 1; c.xid_gap_ms = gap_ms; c.rates = 0xFC; c.flags = 0x07; c.bpre_syms = 17;
    hstcall_init(&HC, &c);
    hc_ftx_init(&FT, rms_db(-12), prbs_bit, &pr);
    hc_ftx_courier(&FT);
    for (n = 0; n < max; n++) {
        double x = 0;
        int16_t y;
        if (feed_from >= 0 && n == feed_from) hc_ftx_train(&FT, 4, 0, 0);
        if (feed_from >= 0 && n >= feed_from) x = hc_ftx_tick(&FT);
        y = hstcall_tick(&HC, (int16_t)floor(x + 0.5));
        (void)y;
        if (hstcall_state(&HC) == HC_BACK) return n + 1;
    }
    return -1;
}

static void back_timer(void)
{
    long n = back_first(969, -1, 8000 * 2);
    CHECK(n >= 969 * 8 - 1 && n <= 969 * 8 + 1);
    CHECK_EQ_I(hstcall_state(&HC), HC_BACK);
    printf("back_timer: its back channel's first sample at %ld (969 ms = %d)\n", n, 969 * 8);
}

static void back_on_ab(void)
{
    long n = back_first(-1, 4000, 8000 * 2), n2;
    CHECK(n >= 4000 && n <= 4000 + 800);
    n2 = back_first(-1, -1, 8000 * 5);
    CHECK_EQ_I(n2, -1);
    printf("back_on_ab: our AB from sample 4000, its back channel from %ld (%ld ms on); none in 5 s without it\n",
           n, (n - 4000) / 8);
}

/* mnppeer in the streamlined layout with layout_rx_any on (as sim/hstcall
 * sets it): a streamlined LT with N(S) 1, `04 01 data`, is an LT, not an
 * LR (LI 4, type 1), unless it parses as a whole LR with constant
 * parameter 1 of 2 (the line A review's Minor 1); a real LR still is one */
static void lt_ns1(void)
{
    static const uint8_t lt[] = { 0x04, 0x01, 'h', 'e', 'l', 'l', 'o' };
    mnp_peer_cfg m;
    v42hdlc_tx_t t;
    uint8_t got[16];
    size_t n;
    int k = 0;
    memset(&m, 0, sizeof m);
    m.xid_start = 1; m.c0 = 1; m.c0_flags = 0x07; m.c0_rates = 0xFC; m.layout_rx_any = 1;
    mnppeer_init(&P, &m);
    v42hdlc_tx_init(&t);
    v42hdlc_tx_flags(&t, 2);
    v42hdlc_tx_frame(&t, lt, (int)sizeof lt, 0);
    while (v42hdlc_tx_busy(&t) && k++ < 2000) mnppeer_rx_bit(&P, v42hdlc_tx_bit(&t));
    for (k = 0; k < 16; k++) mnppeer_rx_bit(&P, v42hdlc_tx_bit(&t));
    n = mnppeer_read(&P, got, sizeof got);
    CHECK_EQ_I(n, 5);
    CHECK(n == 5 && memcmp(got, "hello", 5) == 0);
    CHECK_EQ_I(P.vr, 2);
    printf("lt_ns1: streamlined, layout_rx_any on: 04 01 \"hello\" taken as an LT (%d octets, V(R) %d)\n", (int)n, P.vr);
}

int main(void)
{
    odp();
    xid_frame();
    resp_set();
    resp_no_set();
    mnp_xid_start();
    frx_courier();
    back_timer();
    back_on_ab();
    lt_ns1();
    T_REPORT("test_hstxid");
}
