/* V.23 calls: the V.23 engine (modem/v23) end to end, and the library's
 * caller (modem/orig) against its answerer (modem/answer) and against
 * pre-V.8 V.23 ends, over a 2-wire line (sim/v32line). Asymmetric both
 * ways round, half duplex with its turnaround, the backward channel under
 * the forward one's echo, noise and level sweeps, mode 1, and the
 * answer-tone / no-V.8 starts. Text is carried through V.14 start-stop
 * framers and compared. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "test.h"
#include "../modem/v23.h"
#include "../modem/orig.h"
#include "../modem/answer.h"
#include "../modem/v14.h"
#include "v32line.h"

#define FS 8000
#define TWO_PI 6.283185307179586
#define PI 3.141592653589793
#define MS(ms) ((long)(ms) * FS / 1000)

static const char up_text[] = "3615 ULLA";                       /* what a terminal types */
static const char down_text[] = "Bienvenue: 0123456789 abcdefghijklmnopqrstuvwxyz";

static int16_t clip(double x) { long q = lrint(x); return (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : q); }

/* ------------------------------------------------------------------
 * The line: the library's caller (O) or a raw V.23 terminal (PC) on the
 * calling side; on the answering side the library's answerer (A) or a
 * pre-V.8 answerer (ANS, then a raw V.23 end PA). */
enum { C_ORIG, C_RAW };
enum { A_ANSWER, A_RAW_ANS, A_SILENT };
static int ckind, akind, a_ans_ms;
static unsigned g_seed = 7;
static long a_n;
static orig_t O; static answer_t A;
static v23_t PC, PA;
static v14_t c_dte, a_dte;
static v32line_t L;
static long now;
static int16_t c_rx;

static double ans(long n, long ans_ms)
{
    double t = (double)n / FS, ph = TWO_PI * 2100 * t;
    if (n >= MS(ans_ms)) return 0;
    if (((long)(t / 0.45)) % 2) ph += PI;
    return 4243 * cos(ph);
}

static double peer(void *u, double rx)
{
    int16_t r = clip(rx);
    (void)u;
    a_n++;
    switch (akind) {
    case A_ANSWER: return answer_tick(&A, r);
    case A_RAW_ANS:
        /* V.25: the answer tone, 75 ms of silence, then the V.23 end */
        if (a_n < MS(a_ans_ms + 75)) { (void)v23_tick(&PA, 0); PA.t = 0; return ans(a_n, a_ans_ms); }
        return v23_tick(&PA, r);
    default: return 0;
    }
}

static int16_t caller_tick(int16_t rx) { return ckind == C_ORIG ? orig_tick(&O, rx) : v23_tick(&PC, rx); }

static void line_cfg(v32line_cfg *lc, double loss, double noise, double echo_db)
{
    memset(lc, 0, sizeof *lc);
    lc->mulaw = 1; lc->seed = g_seed; lc->delay = 80;
    lc->loss_db = loss;
    lc->noise_a_dbm0 = lc->noise_c_dbm0 = noise;
    lc->near_db = lc->c_near_db = echo_db;
    lc->far_db = lc->c_far_db = echo_db + 6;
    lc->freq_offset = 0; lc->ppm = 0;
}

static void raw_cfg(v23_cfg *c, int plan, int start, int answering, int mode1, v14_t *dte)
{
    memset(c, 0, sizeof *c);
    c->plan = plan; c->start = start; c->answering = answering; c->mode1 = mode1;
    c->amp = 4243; c->wait = (int32_t)MS(30000);
    c->getbit = v14_getbit; c->putbit = v14_putbit; c->user = dte;
}

static void begin(const v32line_cfg *lc)
{
    v32line_init(&L, lc);
    now = 0; c_rx = 0; a_n = 0;
}

static void run(long samples)
{
    while (samples-- > 0) { c_rx = v32line_tick(&L, caller_tick(c_rx), peer, NULL); now++; }
}

static int c_connected(void) { return ckind == C_ORIG ? O.connected : PC.connected; }
static int a_connected(void) { return akind == A_ANSWER ? A.connected : PA.connected; }
static int c_failed(void) { return ckind == C_ORIG ? O.phase == ORIG_FAILED : PC.state == V23S_FAILED; }

static double to_data(long max_ms)
{
    long end = now + MS(max_ms);
    while (now < end) {
        run(8);
        if (c_failed()) return -1;
        if (c_connected() && a_connected()) return now / (double)FS;
    }
    return -1;
}

/* text both ways at once for ms (asymmetric); the counts each way */
static void exchange(const char *what, long ms, int *c_ok, int *a_ok, int quiet)
{
    uint8_t cgot[256], agot[256]; int nc = 0, na = 0, k;
    v14_write(&c_dte, (const uint8_t *)up_text, (int)strlen(up_text));
    v14_write(&a_dte, (const uint8_t *)down_text, (int)strlen(down_text));
    for (k = 0; k < ms / 10; k++) {
        run(MS(10));
        nc += v14_read(&c_dte, cgot + nc, (int)sizeof cgot - 1 - nc);
        na += v14_read(&a_dte, agot + na, (int)sizeof agot - 1 - na);
    }
    *c_ok = nc == (int)strlen(down_text) && !memcmp(cgot, down_text, strlen(down_text));
    *a_ok = na == (int)strlen(up_text) && !memcmp(agot, up_text, strlen(up_text));
    if (!quiet)
        printf("    %s: caller got %d of %d octets%s, answerer got %d of %d%s\n", what, nc, (int)strlen(down_text),
               *c_ok ? "" : " (wrong)", na, (int)strlen(up_text), *a_ok ? "" : " (wrong)");
    if (!quiet && !*c_ok) { cgot[nc] = 0; printf("      caller got \"%s\"\n", (char *)cgot); }
    if (!quiet && !*a_ok) { agot[na] = 0; printf("      answerer got \"%s\"\n", (char *)agot); }
}

static void start_orig(unsigned modes, unsigned v23o)
{
    orig_cfg oc;
    memset(&oc, 0, sizeof oc);
    oc.level = 3000; oc.modes = modes; oc.v23_opts = (uint8_t)v23o; oc.getbit = v14_getbit; oc.putbit = v14_putbit; oc.user = &c_dte;
    orig_init(&O, &oc);
    ckind = C_ORIG;
}

static void start_answer(unsigned modes, unsigned v23o)
{
    answer_cfg ac;
    memset(&ac, 0, sizeof ac);
    ac.level = 3000; ac.modes = modes; ac.v23_opts = (uint8_t)v23o; ac.getbit = v14_getbit; ac.putbit = v14_putbit; ac.user = &a_dte;
    answer_init(&A, &ac);
    akind = A_ANSWER;
}

/* ------------------------------------------------------------------ */
static void v8_calls(void)
{
    v32line_cfg lc;
    double t;
    int c_ok, a_ok;

    printf("V.8 then V.23, the library's caller and answerer\n");
    line_cfg(&lc, 10, -45, 12);
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    start_orig(V8_MOD_V23 | V8_MOD_V21, 0); start_answer(V8_MOD_V23 | V8_MOD_V21 | V8_MOD_V22, 0);
    t = to_data(20000);
    printf("  videotex way: data at %.2f s, caller %d/%d bit/s, answerer %d/%d, modulation %d\n", t, O.bitrate, O.rx_bitrate,
           A.bitrate, A.rx_bitrate, O.modulation);
    CHECK(t > 0); CHECK_EQ_I(O.modulation, ORIG_MOD_V23); CHECK_EQ_I(A.modulation, ANS_MOD_V23);
    CHECK_EQ_I(O.used_v8, 1);
    CHECK_EQ_I(O.bitrate, 75); CHECK_EQ_I(O.rx_bitrate, 1200); CHECK_EQ_I(A.bitrate, 1200); CHECK_EQ_I(A.rx_bitrate, 75);
    exchange("1200 down, 75 up", 3000, &c_ok, &a_ok, 0);
    CHECK(c_ok); CHECK(a_ok);
    /* the caller goes away: the backward carrier is lost */
    ckind = C_RAW; memset(&PC, 0, sizeof PC); PC.state = V23S_FAILED;
    run(MS(1000));
    printf("    the caller silent: answerer phase %d, end %d\n", A.phase, A.end);
    CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(A.end, ANS_END_LOST);

    printf("  the calling end sends forward (ORIG_V23_OPT_REV / ANS_V23_OPT_REV)\n");
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    start_orig(V8_MOD_V23, ORIG_V23_OPT_REV); start_answer(V8_MOD_V23, ANS_V23_OPT_REV);
    t = to_data(20000);
    printf("    data at %.2f s, caller %d/%d bit/s, answerer %d/%d\n", t, O.bitrate, O.rx_bitrate, A.bitrate, A.rx_bitrate);
    CHECK(t > 0); CHECK_EQ_I(O.bitrate, 1200); CHECK_EQ_I(O.rx_bitrate, 75); CHECK_EQ_I(A.bitrate, 75); CHECK_EQ_I(A.rx_bitrate, 1200);
    /* the answerer's text (49 octets) at 75 bit/s takes 6.5 s */
    exchange("1200 up, 75 down", 8000, &c_ok, &a_ok, 0);
    CHECK(c_ok); CHECK(a_ok);

    printf("  mode 1 (ANS_V23_OPT_600 at both ends)\n");
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    start_orig(V8_MOD_V23, ORIG_V23_OPT_600); start_answer(V8_MOD_V23, ANS_V23_OPT_600);
    t = to_data(20000);
    printf("    data at %.2f s, caller %d/%d bit/s\n", t, O.bitrate, O.rx_bitrate);
    CHECK(t > 0); CHECK_EQ_I(O.rx_bitrate, 600); CHECK_EQ_I(A.bitrate, 600);
    exchange("600 down, 75 up", 3000, &c_ok, &a_ok, 0);
    CHECK(c_ok); CHECK(a_ok);

    printf("  V.23 not offered by the answerer: V.21\n");
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    start_orig(V8_MOD_V23 | V8_MOD_V21, 0); start_answer(V8_MOD_V21 | V8_MOD_V22, 0);
    t = to_data(20000);
    printf("    data at %.2f s, modulation %d\n", t, O.modulation);
    CHECK(t > 0); CHECK_EQ_I(O.modulation, ORIG_MOD_V21);
}

/* ------------------------------------------------------------------
 * half duplex: one end at a time, turned round by v23_rts */
static v23_t *c_eng(void) { return ckind == C_ORIG ? &O.e.v23 : &PC; }
static v23_t *a_eng(void) { return akind == A_ANSWER ? &A.u.v23 : &PA; }

/* one turn: `from` raises RTS, sends its text, drops RTS after the last
 * bit has been taken; what the other end got */
static int half_turn(v23_t *from, v14_t *fdte, v14_t *tdte, const char *text, long ms, int *gotn)
{
    uint8_t got[256]; int n = 0, k, sent = 0;
    v14_write(fdte, (const uint8_t *)text, (int)strlen(text));
    v23_rts(from, 1);
    for (k = 0; k < ms; k++) {
        run(MS(1));
        if (!sent && (v14_tx_pending(fdte) == 0)) { v23_rts(from, 0); sent = 1; }
        n += v14_read(tdte, got + n, (int)sizeof got - 1 - n);
    }
    *gotn = n;
    return n == (int)strlen(text) && !memcmp(got, text, strlen(text));
}

static void half_duplex(void)
{
    v32line_cfg lc;
    double t;
    int ok, n, k, turns, seen_tx = 0, seen_rx = 0;

    printf("V.23 half duplex (V.8's V.23 half-duplex mode)\n");
    /* noise under the carrier detector's off threshold (-48 dBm, V.23 8.4):
     * above it the line between turns reads as a carrier (see sweeps) */
    line_cfg(&lc, 10, -55, 12);
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    start_orig(V8_MOD_V23HD, ORIG_V23_OPT_HALF); start_answer(V8_MOD_V23HD | V8_MOD_V21, ANS_V23_OPT_HALF);
    t = to_data(20000);
    printf("  data at %.2f s, %d/%d bit/s both ends, modulation %d\n", t, O.bitrate, O.rx_bitrate, O.modulation);
    CHECK(t > 0); CHECK_EQ_I(O.bitrate, 1200); CHECK_EQ_I(O.rx_bitrate, 1200); CHECK_EQ_I(A.bitrate, 1200);
    CHECK_EQ_I(v23_turn(c_eng()), 0); CHECK_EQ_I(v23_turn(a_eng()), 0);
    run(MS(500));
    CHECK_EQ_I(v23_turn(c_eng()), 0);         /* nobody asked to send: the line is quiet */
    turns = 0;
    for (k = 0; k < 3; k++) {
        ok = half_turn(c_eng(), &c_dte, &a_dte, up_text, 400, &n);
        printf("    turn %d, the caller sends: the answerer got %d of %d%s\n", 2 * k + 1, n, (int)strlen(up_text), ok ? "" : " (wrong)");
        turns += ok;
        ok = half_turn(a_eng(), &a_dte, &c_dte, down_text, 700, &n);
        printf("    turn %d, the answerer sends: the caller got %d of %d%s\n", 2 * k + 2, n, (int)strlen(down_text), ok ? "" : " (wrong)");
        turns += ok;
    }
    CHECK_EQ_I(turns, 6);
    /* both ask at once: the calling end (15 ms of quiet against 60) goes
     * first, the answering end once the line is quiet again */
    {
        uint8_t cg[256], ag[256]; int nc = 0, na = 0, cdone = 0, adone = 0;
        v14_write(&c_dte, (const uint8_t *)up_text, (int)strlen(up_text));
        v14_write(&a_dte, (const uint8_t *)down_text, (int)strlen(down_text));
        v23_rts(c_eng(), 1); v23_rts(a_eng(), 1);
        for (k = 0; k < 1500; k++) {
            run(MS(1));
            if (v23_turn(c_eng()) == 1 && v23_turn(a_eng()) == 2) seen_tx = 1;
            if (v23_turn(a_eng()) == 1 && v23_turn(c_eng()) == 2) seen_rx = 1;
            if (!cdone && (v14_tx_pending(&c_dte) == 0)) { v23_rts(c_eng(), 0); cdone = 1; }
            if (!adone && (v14_tx_pending(&a_dte) == 0)) { v23_rts(a_eng(), 0); adone = 1; }
            nc += v14_read(&c_dte, cg + nc, (int)sizeof cg - 1 - nc);
            na += v14_read(&a_dte, ag + na, (int)sizeof ag - 1 - na);
        }
        printf("    both ask at once: the caller first %d, then the answerer %d; caller got %d, answerer %d\n",
               seen_tx, seen_rx, nc, na);
        CHECK(seen_tx); CHECK(seen_rx);
        CHECK(nc == (int)strlen(down_text) && !memcmp(cg, down_text, strlen(down_text)));
        CHECK(na == (int)strlen(up_text) && !memcmp(ag, up_text, strlen(up_text)));
    }
    /* a half-duplex call has no carrier between turns: it does not end */
    run(MS(3000));
    CHECK(O.connected); CHECK(A.connected);
}

/* ------------------------------------------------------------------
 * no V.8: the answer tone, then V.23 */
static void no_v8(void)
{
    v32line_cfg lc;
    v23_cfg c;
    double t;
    int c_ok, a_ok;
    static const struct { const char *what; unsigned modes; } menus[] = {
        { "V.23 alone", V8_MOD_V23 },
        { "V.22bis, V.22 and V.23: V.23 after 8 s of V.22", V8_MOD_V22 | V8_MOD_V23 },
        { "V.22, V.21 and V.23: V.21 offered 3 s, then V.23", V8_MOD_V22 | V8_MOD_V21 | V8_MOD_V23 },
    };
    unsigned i;

    printf("a pre-V.8 V.23 terminal calls the library's answerer (ANSam, no CM)\n");
    line_cfg(&lc, 10, -45, 12);
    for (i = 0; i < sizeof menus / sizeof menus[0]; i++) {
        v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
        raw_cfg(&c, V23_SEND_BWD, V23_START_LISTEN, 0, 0, &c_dte);
        v23_init(&PC, &c); ckind = C_RAW;
        start_answer(menus[i].modes, 0);
        t = to_data(40000);
        printf("  %s: data at %.2f s, answerer %d/%d bit/s, V.8 %d\n", menus[i].what, t, A.bitrate, A.rx_bitrate, A.used_v8);
        CHECK(t > 0); CHECK_EQ_I(A.modulation, ANS_MOD_V23); CHECK_EQ_I(A.used_v8, 0);
        exchange("text", 3000, &c_ok, &a_ok, 0);
        CHECK(c_ok); CHECK(a_ok);
    }
    begin(&lc);
    ckind = C_RAW; memset(&PC, 0, sizeof PC); PC.state = V23S_FAILED;   /* a caller that never answers */
    start_answer(V8_MOD_V23, 0);
    run(MS(36000));
    printf("  a silent caller, V.23 alone: answerer phase %d, end %d after 36 s\n", A.phase, A.end);
    CHECK_EQ_I(A.phase, ANS_FAILED); CHECK_EQ_I(A.end, ANS_END_FAILED);

    printf("the library's caller calls a pre-V.8 V.23 service (ANS, then 1300 Hz)\n");
    {
        static const struct { const char *what; unsigned modes; } cm[] = {
            { "V.23 alone", V8_MOD_V23 },
            { "V.22, V.21 and V.23", V8_MOD_V22 | V8_MOD_V21 | V8_MOD_V23 },
            { "V.32bis, V.22, V.21 and V.23", V8_MOD_V32 | V8_MOD_V22 | V8_MOD_V21 | V8_MOD_V23 },
        };
        for (i = 0; i < sizeof cm / sizeof cm[0]; i++) {
            v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
            start_orig(cm[i].modes, 0);
            raw_cfg(&c, V23_SEND_FWD, V23_START_MARK, 1, 0, &a_dte);
            v23_init(&PA, &c); akind = A_RAW_ANS; a_ans_ms = 3300;
            t = to_data(30000);
            printf("  %s: data at %.2f s, caller %d/%d bit/s, modulation %d, V.8 %d\n", cm[i].what, t, O.bitrate, O.rx_bitrate,
                   O.modulation, O.used_v8);
            CHECK(t > 0); CHECK_EQ_I(O.modulation, ORIG_MOD_V23); CHECK_EQ_I(O.used_v8, 0);
            exchange("text", 3000, &c_ok, &a_ok, 0);
            CHECK(c_ok); CHECK(a_ok);
        }
    }
    printf("  ... a half-duplex one (ANS, then silence until it has something to say)\n");
    line_cfg(&lc, 10, -55, 12);
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    start_orig(V8_MOD_V23HD, ORIG_V23_OPT_HALF);
    raw_cfg(&c, V23_HALF, V23_START_MARK, 1, 0, &a_dte);
    v23_init(&PA, &c); akind = A_RAW_ANS; a_ans_ms = 3300;
    t = to_data(30000);
    printf("    data at %.2f s, %d/%d bit/s\n", t, O.bitrate, O.rx_bitrate);
    CHECK(t > 0); CHECK(t < 4.0);
    {
        int n, ok = half_turn(&PA, &a_dte, &c_dte, down_text, 700, &n);
        printf("    the service sends: the caller got %d of %d\n", n, (int)strlen(down_text));
        CHECK(ok);
        ok = half_turn(&O.e.v23, &c_dte, &a_dte, up_text, 400, &n);
        printf("    the caller sends: the service got %d of %d\n", n, (int)strlen(up_text));
        CHECK(ok);
    }
    printf("  ... none: an ANS answerer that then stays silent\n");
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    start_orig(V8_MOD_V23, 0);
    raw_cfg(&c, V23_SEND_FWD, V23_START_MARK, 1, 0, &a_dte);
    v23_init(&PA, &c); PA.state = V23S_FAILED; akind = A_RAW_ANS; a_ans_ms = 3300;
    run(MS(40000));
    printf("    caller phase %d, end %d\n", O.phase, O.end);
    CHECK_EQ_I(O.phase, ORIG_FAILED); CHECK_EQ_I(O.end, ORIG_END_NO_CARRIER);
}

/* ------------------------------------------------------------------
 * the engine alone, two raw ends with no V.8 (the start as after an
 * answer tone): receive levels, the backward channel under our own
 * forward channel's echo, and noise, each a call with text both ways */
static int sweep_call(double loss, double noise, double echo, int mode1, int half)
{
    v32line_cfg lc;
    v23_cfg c;
    int c_ok, a_ok, n1, n2;
    line_cfg(&lc, loss, noise, echo);
    v14_init(&c_dte); v14_init(&a_dte); begin(&lc);
    raw_cfg(&c, half ? V23_HALF : V23_SEND_BWD, V23_START_LISTEN, 0, mode1, &c_dte); v23_init(&PC, &c); ckind = C_RAW;
    raw_cfg(&c, half ? V23_HALF : V23_SEND_FWD, V23_START_MARK, 1, mode1, &a_dte); v23_init(&PA, &c); akind = A_RAW_ANS; a_ans_ms = 0;
    if (to_data(5000) < 0) return 0;
    if (half) return half_turn(&PA, &a_dte, &c_dte, down_text, 700, &n1) && half_turn(&PC, &c_dte, &a_dte, up_text, 400, &n2);
    exchange("", 3000, &c_ok, &a_ok, 1);
    return c_ok && a_ok;
}

/* calls out of three line seeds that carried the text whole */
static int of3(double loss, double noise, double echo, int mode1, int half)
{
    int s, ok = 0;
    for (s = 0; s < 3; s++) { g_seed = 7 + 1000u * (unsigned)s; ok += sweep_call(loss, noise, echo, mode1, half); }
    g_seed = 7;
    return ok;
}

static void sweeps(void)
{
    /* our ends send 3000 RMS, -14.5 dBm0 */
    static const double loss[] = { 0, 10, 20, 26, 30, 36, 42 };
    static const double noise[] = { -60, -50, -45, -40, -35, -30 };
    static const double echo[] = { 12, 6, 0 };
    unsigned i;
    int a, m1, h;

    printf("the engine on its own (raw ends, no V.8): calls out of 3 line seeds with all the text\n");
    printf("  line loss (no noise; echo 6 dB below the transmit level, asymmetric):\n");
    for (i = 0; i < sizeof loss / sizeof loss[0]; i++) {
        a = of3(loss[i], -300, 6, 0, 0); m1 = of3(loss[i], -300, 6, 1, 0); h = of3(loss[i], -300, 300, 0, 1);
        printf("    %2.0f dB (received at %5.1f dBm0): mode 2 %d, mode 1 %d, half duplex %d\n", loss[i], -14.5 - loss[i], a, m1, h);
        /* V.23 8.4: on above -43 dBm, off below -48; between, either */
        if (loss[i] <= 26) { CHECK_EQ_I(a, 3); CHECK_EQ_I(m1, 3); CHECK_EQ_I(h, 3); }
        if (loss[i] >= 36) { CHECK_EQ_I(a, 0); CHECK_EQ_I(m1, 0); CHECK_EQ_I(h, 0); }
    }
    printf("  our own signal's echo (20 dB loss: the far end's arrives 20 dB down, plus the echo's own loss):\n");
    for (i = 0; i < sizeof echo / sizeof echo[0]; i++) {
        a = of3(20, -300, echo[i], 0, 0); m1 = of3(20, -300, echo[i], 1, 0);
        printf("    echo %2.0f dB down: mode 2 %d, mode 1 %d\n", echo[i], a, m1);
        CHECK_EQ_I(a, 3); CHECK_EQ_I(m1, 3);
    }
    printf("  noise at each receiver (10 dB loss: the far end at -24.5 dBm0; echo 12 dB down, asymmetric):\n");
    for (i = 0; i < sizeof noise / sizeof noise[0]; i++) {
        a = of3(10, noise[i], 12, 0, 0); m1 = of3(10, noise[i], 12, 1, 0); h = of3(10, noise[i], 300, 0, 1);
        printf("    %3.0f dBm0: mode 2 %d, mode 1 %d, half duplex %d\n", noise[i], a, m1, h);
        if (noise[i] <= -40) { CHECK_EQ_I(a, 3); CHECK_EQ_I(m1, 3); }
        /* half duplex: hiss over the detector's off threshold reads as a
         * carrier between turns */
        if (noise[i] <= -50) CHECK_EQ_I(h, 3);
    }
}

int main(void)
{
    v8_calls();
    half_duplex();
    no_v8();
    sweeps();
    T_REPORT("v23call");
}
